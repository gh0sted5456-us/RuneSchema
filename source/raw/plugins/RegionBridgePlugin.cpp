#include "RegionBridgeRuntime.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#if defined(_WIN32)
#include <Windows.h>
#endif

namespace {
using Json = nlohmann::json;

constexpr RuneSchemaPluginDescriptor Descriptor{
    sizeof(RuneSchemaPluginDescriptor),
    RUNESCHEMA_PLUGIN_API_VERSION,
    "RuneSchema.RegionBridge",
    "RuneSchema Region Bridge",
    RS_REGION_BRIDGE_VERSION
};

constexpr const char* Capabilities[]{
    "regions.bridge-content",
    "regions.pak-mount",
    "regions.native-coordinator",
    "regions.weather-enrollment",
    "regions.utility-magic",
    "regions.far-spell-payload"
};

constexpr const char* CoordinatorClassPath =
    "/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator.BP_RegionBridgeCoordinator_C";

// FSpellCastingMoverPayload::GetMaxBitSize(bool bStart):
//   push rbx; sub rsp, 20h; mov rax, [rcx]; movzx ebx, dl; call [rax+8];
//   mov ecx, eax; add eax, 0xA7; test bl, bl; cmove eax, ecx; add rsp, 20h; pop rbx; ret
// Vanilla GetMinBitSize(true) = 19 (0x13), so 19 + 0xA7 (167) = 186 bits.
// UE5 WritePackedVector<1> writes 7 + 3*(floor(log2(|coord|)) + 2) bits for TargetLocation,
// which reaches 188 bits once any coordinate crosses +/-1,048,576 cm (2^20), causing
// ValidateActionPayloadBitSize() to reject every Spell Casting Mover action even though
// the underlying FBitWriter and ActionNetSerialize GamePayload buffer already hold 256 bits (32 bytes).
// Raising 0xA7 -> 0xED sets GetMaxBitSize(true) = 19 + 237 = 256 bits (exact wire-buffer cap,
// supporting coordinates up to +/-4.39e12 cm with zero wire-format change).
// Pre-Luminance GetMinBitSize(true) = 19 (0x13), so 19 + 0xA7 (167) = 186 bits -> extended 0xED (19 + 237 = 256 bits).
// Luminance (CL-267676+) GetMinBitSize(true) = 28 (0x1C), so 28 + 0xC7 (199) = 227 bits -> extended 0xE4 (28 + 228 = 256 bits).
struct SpellBitProfile {
    uint8_t OriginalDelta;
    uint8_t ExtendedDelta;
    uint32_t MinBits;
};
constexpr std::array<SpellBitProfile, 2> kSpellBitProfiles{{
    {0xC7, 0xE4, 28},
    {0xA7, 0xED, 19},
}};

struct RegionBridgeInstance {
    const RuneSchemaHostApi* Host = nullptr;
    std::unique_ptr<RuneSchema::RegionBridge::RegionBridgeRuntime> Runtime;
    uint8_t* SpellBitDeltaPatchAddr = nullptr;
    uintptr_t SpellBitDeltaRva = 0;
    uint8_t OriginalSpellBitDelta = 0xC7;
    uint32_t EffectiveSpellBitLimit = 227;
    bool SpellPatchApplied = false;
    bool SpellPatchAlreadyPresent = false;
    const char* SpellPatchStatus = "not_attempted";
};

#if defined(_WIN32)
bool FindMainExecutableCodeSection(const uint8_t*& baseOut, const uint8_t*& codeStartOut, size_t& codeSizeOut) noexcept {
    const HMODULE exeModule = GetModuleHandleW(nullptr);
    if (!exeModule) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(exeModule);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const IMAGE_SECTION_HEADER* sections = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const auto& sec = sections[i];
        const bool isCode = (sec.Characteristics & IMAGE_SCN_CNT_CODE) != 0
            || std::memcmp(sec.Name, ".text", 5) == 0;
        if (!isCode || sec.Misc.VirtualSize == 0) continue;
        baseOut = base;
        codeStartOut = base + sec.VirtualAddress;
        codeSizeOut = sec.Misc.VirtualSize;
        return true;
    }
    return false;
}

void ApplyFarSpellBitLimitPatch(RegionBridgeInstance& state) noexcept {
    // Exact 33-byte position-independent signature of FSpellCastingMoverPayload::GetMaxBitSize.
    // Byte index 18 is the imm8 of `add eax, 0x000000XX` (05 XX 00 00 00).
    static constexpr std::array<uint8_t, 33> kExactSig{
        0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B,
        0x01, 0x0F, 0xB6, 0xDA, 0xFF, 0x50, 0x08, 0x8B,
        0xC8, 0x05, 0x00, 0x00, 0x00, 0x00,
        0x84, 0xDB, 0x0F, 0x44, 0xC1, 0x48, 0x83, 0xC4,
        0x20, 0x5B, 0xC3
    };
    static constexpr size_t kDeltaOffsetInExactSig = 18;

    const uint8_t* imageBase = nullptr;
    const uint8_t* codeStart = nullptr;
    size_t codeSize = 0;
    if (!FindMainExecutableCodeSection(imageBase, codeStart, codeSize) || codeSize < kExactSig.size()) {
        state.SpellPatchStatus = "no_code_section";
        return;
    }

    auto logMsg = [&](RuneSchemaPluginLogLevel level, const char* msg) {
        if (state.Host && state.Host->Log) {
            state.Host->Log(level, Descriptor.Id, msg);
        }
    };

    const auto matchProfile = [](uint8_t imm0) -> const SpellBitProfile* {
        for (const auto& p : kSpellBitProfiles) {
            if (imm0 == p.OriginalDelta || imm0 == p.ExtendedDelta) return &p;
        }
        return nullptr;
    };

    // Tier 1: Exact 33-byte match (accepts Luminance 0xC7/0xE4 or pre-Luminance 0xA7/0xED).
    const uint8_t* matchedPatchByte = nullptr;
    const SpellBitProfile* matchedProfile = nullptr;
    size_t matchCount = 0;
    const size_t scanLimit = codeSize - kExactSig.size();
    for (size_t i = 0; i <= scanLimit; ++i) {
        if (codeStart[i] != kExactSig[0] || codeStart[i + 17] != 0x05) continue;
        const auto* prof = matchProfile(codeStart[i + kDeltaOffsetInExactSig]);
        if (!prof) continue;
        if (std::memcmp(codeStart + i, kExactSig.data(), kDeltaOffsetInExactSig) != 0) continue;
        if (std::memcmp(codeStart + i + kDeltaOffsetInExactSig + 1,
                        kExactSig.data() + kDeltaOffsetInExactSig + 1,
                        kExactSig.size() - (kDeltaOffsetInExactSig + 1)) != 0) {
            continue;
        }
        matchedPatchByte = codeStart + i + kDeltaOffsetInExactSig;
        matchedProfile = prof;
        ++matchCount;
        if (matchCount > 1) break;
    }

    // Tier 2 fallback (only if Tier 1 found nothing): `call [rax+8]` (FF 50 08) within 8 bytes
    // before `add eax, 0x000000XX` (05 XX 00 00 00), followed within 16 bytes by `ret` (C3).
    if (matchCount == 0 && codeSize > 32) {
        for (size_t i = 16; i + 20 < codeSize; ++i) {
            if (codeStart[i] != 0x05 || codeStart[i + 2] != 0x00 || codeStart[i + 3] != 0x00 || codeStart[i + 4] != 0x00) continue;
            const auto* prof = matchProfile(codeStart[i + 1]);
            if (!prof || codeStart[i + 1] != prof->OriginalDelta) continue;
            bool hasVcall = false;
            for (size_t back = 3; back <= 8; ++back) {
                if (codeStart[i - back] == 0xFF && codeStart[i - back + 1] == 0x50
                    && codeStart[i - back + 2] == 0x08) {
                    hasVcall = true;
                    break;
                }
            }
            if (!hasVcall) continue;
            bool hasRet = false;
            for (size_t fwd = 5; fwd <= 16; ++fwd) {
                if (codeStart[i + fwd] == 0xC3) {
                    hasRet = true;
                    break;
                }
            }
            if (!hasRet) continue;
            matchedPatchByte = codeStart + i + 1;
            matchedProfile = prof;
            ++matchCount;
            if (matchCount > 1) break;
        }
    }

    if (matchCount != 1 || !matchedPatchByte || !matchedProfile) {
        state.SpellPatchStatus = (matchCount == 0) ? "signature_not_found" : "signature_ambiguous";
        char buf[192];
        std::snprintf(buf, sizeof(buf),
            "Far-region spell payload patch skipped (%s, matches=%zu).",
            state.SpellPatchStatus, matchCount);
        logMsg(RS_LOG_WARNING, buf);
        return;
    }

    const uint32_t originalMaxBits = matchedProfile->MinBits + matchedProfile->OriginalDelta;
    const uint32_t extendedMaxBits = matchedProfile->MinBits + matchedProfile->ExtendedDelta;
    state.EffectiveSpellBitLimit = originalMaxBits;
    const uintptr_t rva = static_cast<uintptr_t>(matchedPatchByte - imageBase);
    if (*matchedPatchByte == matchedProfile->ExtendedDelta) {
        state.SpellBitDeltaRva = rva;
        state.OriginalSpellBitDelta = matchedProfile->OriginalDelta;
        state.EffectiveSpellBitLimit = extendedMaxBits;
        state.SpellPatchApplied = true;
        state.SpellPatchAlreadyPresent = true;
        state.SpellPatchStatus = "already_patched";
        char buf[192];
        std::snprintf(buf, sizeof(buf),
            "Far-region spell payload bit limit already extended (%u bits) at +0x%llX.",
            extendedMaxBits, static_cast<unsigned long long>(rva));
        logMsg(RS_LOG_INFO, buf);
        return;
    }

    uint8_t* patchAddr = const_cast<uint8_t*>(matchedPatchByte);
    DWORD oldProtect = 0;
    if (!VirtualProtect(patchAddr, 1, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        state.SpellPatchStatus = "virtual_protect_failed";
        logMsg(RS_LOG_WARNING, "Far-region spell payload patch failed: VirtualProtect rejected write access.");
        return;
    }
    *patchAddr = matchedProfile->ExtendedDelta;
    FlushInstructionCache(GetCurrentProcess(), patchAddr, 1);
    DWORD unusedProtect = 0;
    VirtualProtect(patchAddr, 1, oldProtect, &unusedProtect);

    state.SpellBitDeltaPatchAddr = patchAddr;
    state.SpellBitDeltaRva = rva;
    state.OriginalSpellBitDelta = matchedProfile->OriginalDelta;
    state.EffectiveSpellBitLimit = extendedMaxBits;
    state.SpellPatchApplied = true;
    state.SpellPatchStatus = "applied";

    char buf[224];
    std::snprintf(buf, sizeof(buf),
        "Far-region spell payload bit limit extended (%u -> %u bits) at +0x%llX; magic enabled beyond +/-1,048,576 cm.",
        originalMaxBits, extendedMaxBits, static_cast<unsigned long long>(rva));
    logMsg(RS_LOG_INFO, buf);
}

void RestoreFarSpellBitLimitPatch(RegionBridgeInstance& state) noexcept {
    if (!state.SpellBitDeltaPatchAddr || state.SpellPatchAlreadyPresent) return;
    DWORD oldProtect = 0;
    if (VirtualProtect(state.SpellBitDeltaPatchAddr, 1, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        *state.SpellBitDeltaPatchAddr = state.OriginalSpellBitDelta;
        FlushInstructionCache(GetCurrentProcess(), state.SpellBitDeltaPatchAddr, 1);
        DWORD unusedProtect = 0;
        VirtualProtect(state.SpellBitDeltaPatchAddr, 1, oldProtect, &unusedProtect);
    }
    state.SpellBitDeltaPatchAddr = nullptr;
    state.SpellPatchApplied = false;
}
#endif

int32_t Reply(const Json& document, char* response, uint32_t capacity, uint32_t* size) {
    if (!size) return RS_PLUGIN_INVALID_ARGUMENT;
    const auto text = document.dump();
    if (text.size() >= RUNESCHEMA_PLUGIN_MAX_MESSAGE) return RS_PLUGIN_FAILED;
    *size = static_cast<uint32_t>(text.size() + 1);
    if (!response || capacity < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
    std::memcpy(response, text.c_str(), *size);
    return RS_PLUGIN_OK;
}

int32_t RS_PLUGIN_CALL RegionBridgeService(void* context, const char* requestJson, char* response,
                                           uint32_t capacity, uint32_t* size) {
    try {
        auto* state = static_cast<RegionBridgeInstance*>(context);
        if (requestJson && requestJson[0] != '\0') {
            const auto req = Json::parse(requestJson);
            if (req.is_object() && req.value("Op", std::string{}) == "OriginalAtlasProjection") {
                return Reply(state && state->Runtime ? state->Runtime->OriginalAtlasProjection(req.value("World", std::string{}))
                                                     : Json::object(), response, capacity, size);
            }
            if (req.is_object() && req.value("Op", std::string{}) == "Resync") {
                if (state && state->Runtime) {
                    state->Runtime->RequestResync();
                }
                return Reply({{"Ok", true}, {"ResyncQueued", state && state->Runtime}}, response, capacity, size);
            }
        }
        return Reply({
            {"Ok", true},
            {"BridgeVersion", 5},
            {"PakRegionMountGlue", true},
            {"EventDriven", true},
            {"ZeroEngineTick", true},
            {"LuaFreeRegionRuntime", true},
            {"EventDrivenActive", (state && state->Runtime) ? state->Runtime->IsEventDrivenActive() : false},
            {"SpawnedRegions", (state && state->Runtime) ? state->Runtime->SpawnedRegionCount() : 0},
            {"Systems", {"pak-level-mount", "cooked-mapregion-adopt", "weather-tags", "utility-magic-tags", "global-building-cell", "map-layers", "far-spell-payload"}},
            {"CoordinatorClass", CoordinatorClassPath},
            {"FarSpellPatchApplied", state ? state->SpellPatchApplied : false},
            {"FarSpellPatchStatus", state ? state->SpellPatchStatus : "unavailable"},
            {"FarSpellBitLimit", state ? state->EffectiveSpellBitLimit : 227u}
        }, response, capacity, size);
    } catch (const std::exception& error) {
        return Reply({{"Ok", false}, {"Status", error.what()}}, response, capacity, size);
    }
}
}

extern "C" __declspec(dllexport) const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() noexcept {
    return &Descriptor;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(
    const RuneSchemaHostApi* host, void** instance) noexcept {
    if (!host || !instance || host->ApiVersion != RUNESCHEMA_PLUGIN_API_VERSION
        || host->StructSize < offsetof(RuneSchemaHostApi, FindObject)
        || !host->RegisterService || !host->RegisterCapability) {
        return RS_PLUGIN_INCOMPATIBLE_API;
    }
    std::unique_ptr<RegionBridgeInstance> state(new (std::nothrow) RegionBridgeInstance{});
    if (!state) return RS_PLUGIN_FAILED;
    state->Host = host;
    state->Runtime.reset(new (std::nothrow) RuneSchema::RegionBridge::RegionBridgeRuntime(host));
    if (!state->Runtime) return RS_PLUGIN_FAILED;
#if defined(_WIN32)
    ApplyFarSpellBitLimitPatch(*state);
#endif
    for (const auto* capability : Capabilities) {
        if (host->RegisterCapability(Descriptor.Id, capability) != RS_PLUGIN_OK) {
#if defined(_WIN32)
            RestoreFarSpellBitLimitPatch(*state);
#endif
            return RS_PLUGIN_DUPLICATE;
        }
    }
    if (host->RegisterService(Descriptor.Id, "regions.bridge", RegionBridgeService, state.get()) != RS_PLUGIN_OK) {
#if defined(_WIN32)
        RestoreFarSpellBitLimitPatch(*state);
#endif
        return RS_PLUGIN_DUPLICATE;
    }
    *instance = state.release();
    return RS_PLUGIN_OK;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUnrealInit(void* instance) noexcept {
    if (!instance) return RS_PLUGIN_INVALID_ARGUMENT;
    auto* state = static_cast<RegionBridgeInstance*>(instance);
    if (!state->Runtime) return RS_PLUGIN_FAILED;
    try {
        state->Runtime->OnUnrealInit();
        return RS_PLUGIN_OK;
    } catch (...) {
        return RS_PLUGIN_FAILED;
    }
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void* instance) noexcept {
    if (!instance) return;
    std::unique_ptr<RegionBridgeInstance> state(static_cast<RegionBridgeInstance*>(instance));
    if (state->Runtime) {
        state->Runtime->Shutdown();
        state->Runtime.reset();
    }
#if defined(_WIN32)
    RestoreFarSpellBitLimitPatch(*state);
#endif
}
