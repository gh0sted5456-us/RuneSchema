#pragma once
// Live runtime auto-enrollment of custom FGameplayTag entries in UGameplayTagsManager.
// Appends missing FGameplayTagTableRow entries to UGameplayTagsSettings::GameplayTagList via
// UE4SS reflection, then invokes UGameplayTagsManager::DestroyGameplayTagTree + ConstructGameplayTagTree
// resolved dynamically from the string-anchored UGameplayTagsManager::InitializeManager routine
// (portable across Steam Win64, Game Pass WinGDK, Epic, and Dedicated Server with zero hardcoded RVAs).

#include "Runtime/GameplayTagsPak.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Utility/Logging.h"
#include "Helpers/Casting.hpp"
#include "Helpers/String.hpp"
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

namespace PS::GameplayTagAutoEnroll {

namespace Detail {

using namespace RC;
using namespace RC::Unreal;

using TreeMethodFn = void(__fastcall*)(UObject*);

struct ResolvedTreeApi {
    bool Attempted = false;
    UObject** SingletonPtr = nullptr;
    TreeMethodFn DestroyTree = nullptr;
    TreeMethodFn ConstructTree = nullptr;
};

inline std::mutex EnrollMutex;
inline ResolvedTreeApi CachedTreeApi;
inline std::atomic<DWORD> BoundGameThreadId{0};
inline std::unordered_set<std::string> KnownRegisteredTags;

inline bool IsMatchesTagTrue(const std::string& tagName, bool* checkAvailableOut = nullptr) {
    if (checkAvailableOut) *checkAvailableOut = false;
    auto* libClass = UObjectGlobals::StaticFindObject<UClass*>(
        nullptr, nullptr, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary"), false);
    auto* fn = UObjectGlobals::StaticFindObject<UFunction*>(
        nullptr, nullptr, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary:MatchesTag"), false);
    UObject* cdo = libClass ? libClass->GetClassDefaultObject().Get() : nullptr;
    if (!cdo || !fn || fn->GetParmsSize() <= 0 || fn->GetParmsSize() > 256) return true;

    auto* tagOneProp = CastField<FStructProperty>(fn->GetPropertyByNameInChain(TEXT("TagOne")));
    auto* tagTwoProp = CastField<FStructProperty>(fn->GetPropertyByNameInChain(TEXT("TagTwo")));
    auto* exactProp = CastField<FBoolProperty>(fn->GetPropertyByNameInChain(TEXT("bExactMatch")));
    auto* retProp = CastField<FBoolProperty>(fn->GetPropertyByNameInChain(TEXT("ReturnValue")));
    if (!tagOneProp || !tagTwoProp || !exactProp || !retProp
        || tagOneProp->GetElementSize() != static_cast<int32>(sizeof(FName))
        || tagTwoProp->GetElementSize() != static_cast<int32>(sizeof(FName))) {
        return true;
    }

    if (checkAvailableOut) *checkAvailableOut = true;
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(fn->GetParmsSize()), 0);
    const FName fnTag(to_generic_string(tagName).c_str(), FNAME_Add);
    *tagOneProp->ContainerPtrToValuePtr<FName>(buf.data()) = fnTag;
    *tagTwoProp->ContainerPtrToValuePtr<FName>(buf.data()) = fnTag;
    exactProp->SetPropertyValueInContainer(buf.data(), false);
    cdo->ProcessEvent(fn, buf.data());
    return retProp->GetPropertyValueInContainer(buf.data());
}

inline bool IsReadableCommittedRange(std::uintptr_t addr, std::size_t len) noexcept {
    if (!addr || !len) return false;
    std::uintptr_t cur = addr;
    const std::uintptr_t end = addr + len;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const DWORD prot = mbi.Protect & 0xFF;
        if (prot != PAGE_READONLY && prot != PAGE_READWRITE && prot != PAGE_WRITECOPY
            && prot != PAGE_EXECUTE_READ && prot != PAGE_EXECUTE_READWRITE && prot != PAGE_EXECUTE_WRITECOPY) {
            return false;
        }
        const std::uintptr_t regionEnd = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return true;
}

inline bool ResolveTreeMethods(UClass* managerClass, ResolvedTreeApi& api, int* failStepOut = nullptr) noexcept {
    if (api.Attempted) return api.SingletonPtr && *api.SingletonPtr && api.DestroyTree && api.ConstructTree;
    api.Attempted = true;
    if (failStepOut) *failStepOut = 1;
    if (!managerClass) return false;

    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!base) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return false;

    const std::uintptr_t imageEnd = base + nt->OptionalHeader.SizeOfImage;
    const auto* sec = IMAGE_FIRST_SECTION(nt);

    struct SectionSpan {
        const std::uint8_t* ptr;
        std::size_t size;
    };
    std::vector<SectionSpan> execSpans;

    static constexpr wchar_t kAnchor[] = L"UGameplayTagsManager::InitializeManager";
    constexpr std::size_t kAnchorBytes = sizeof(kAnchor);
    std::uintptr_t anchorVa = 0;

    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const std::size_t vs = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (!vs || base + sec[i].VirtualAddress + vs > imageEnd) continue;
        const std::uintptr_t sVa = base + sec[i].VirtualAddress;
        if (!IsReadableCommittedRange(sVa, vs)) continue;
        const auto* sPtr = reinterpret_cast<const std::uint8_t*>(sVa);
        if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            execSpans.push_back({sPtr, vs});
        }
        if (!anchorVa && vs >= kAnchorBytes) {
            const auto* anchorRaw = reinterpret_cast<const std::uint8_t*>(kAnchor);
            const auto* found = std::search(sPtr, sPtr + vs, anchorRaw, anchorRaw + kAnchorBytes);
            if (found != sPtr + vs) {
                anchorVa = reinterpret_cast<std::uintptr_t>(found);
            }
        }
    }
    if (failStepOut) *failStepOut = 2;
    if (execSpans.empty() || !anchorVa) return false;

    auto isInExec = [&](std::uintptr_t va) noexcept -> bool {
        for (const auto& sp : execSpans) {
            const auto sBegin = reinterpret_cast<std::uintptr_t>(sp.ptr);
            if (va >= sBegin && va < sBegin + sp.size) return true;
        }
        return false;
    };

    // 1. Find LEA in executable sections referencing L"UGameplayTagsManager::InitializeManager".
    std::uintptr_t leaVa = 0;
    SectionSpan leaSection{};
    for (const auto& sp : execSpans) {
        for (std::size_t i = 0; i + 7 <= sp.size; ++i) {
            const std::uint8_t b0 = sp.ptr[i];
            if ((b0 == 0x48 || b0 == 0x4C) && sp.ptr[i + 1] == 0x8D && (sp.ptr[i + 2] & 0xC7) == 0x05) {
                std::int32_t disp = 0;
                std::memcpy(&disp, sp.ptr + i + 3, 4);
                const std::uintptr_t va = reinterpret_cast<std::uintptr_t>(sp.ptr + i);
                if (static_cast<std::uintptr_t>(static_cast<std::intptr_t>(va + 7) + disp) == anchorVa) {
                    leaVa = va;
                    leaSection = sp;
                    break;
                }
            }
        }
        if (leaVa) break;
    }
    if (failStepOut) *failStepOut = 3;
    if (!leaVa) return false;

    // 2. Obtain exact function bounds of InitializeManager from Win64 .pdata unwind metadata.
    DWORD64 lookupBase = 0;
    PRUNTIME_FUNCTION rtFn = RtlLookupFunctionEntry(static_cast<DWORD64>(leaVa), &lookupBase, nullptr);
    const auto secBegin = reinterpret_cast<std::uintptr_t>(leaSection.ptr);
    const auto secEnd = secBegin + leaSection.size;
    std::uintptr_t fnStart = leaVa > 192 ? std::max<std::uintptr_t>(secBegin, leaVa - 192) : secBegin;
    std::uintptr_t fnEnd = std::min<std::uintptr_t>(secEnd, leaVa + 1024);
    if (rtFn && lookupBase == base) {
        fnStart = base + rtFn->BeginAddress;
        fnEnd = base + rtFn->EndAddress;
    }
    if (!IsReadableCommittedRange(fnStart, fnEnd > fnStart ? (fnEnd - fnStart) : 0)) return false;

    // 3. Safely locate live UGameplayTagsManager instance(s) via GUObjectArray, then inside
    //    InitializeManager find the RIP-relative MOV whose global slot equals a live manager pointer
    //    (never call IsA() on arbitrary global pointers — non-UObject globals will access-violate).
    std::vector<UObject*> liveManagers;
    UObjectGlobals::FindAllOf(STR("GameplayTagsManager"), liveManagers);
    std::erase_if(liveManagers, [&](UObject* obj) {
        return !obj || !obj->IsA(managerClass) || obj->HasAnyFlags(RF_ClassDefaultObject);
    });
    if (liveManagers.empty()) {
        if (failStepOut) *failStepOut = 4;
        return false;
    }

    UObject** foundSingleton = nullptr;
    std::vector<std::uintptr_t> callCandidates;
    const auto* p = reinterpret_cast<const std::uint8_t*>(fnStart);
    const std::size_t fnLen = fnEnd > fnStart ? (fnEnd - fnStart) : 0;
    for (std::size_t i = 0; i + 5 <= fnLen; ++i) {
        if (i + 7 <= fnLen && (p[i] == 0x48 || p[i] == 0x4C) && (p[i + 1] == 0x8B || p[i + 1] == 0x89) && (p[i + 2] & 0xC7) == 0x05) {
            std::int32_t globalDisp = 0;
            std::memcpy(&globalDisp, p + i + 3, 4);
            const std::uintptr_t movVa = fnStart + i;
            const std::uintptr_t globalVa = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(movVa + 7) + globalDisp);
            if (globalVa >= base && globalVa + sizeof(void*) <= imageEnd && (globalVa & 0x7) == 0
                && IsReadableCommittedRange(globalVa, sizeof(void*))) {
                auto** candidatePtr = reinterpret_cast<UObject**>(globalVa);
                UObject* mgr = *candidatePtr;
                if (mgr && std::find(liveManagers.begin(), liveManagers.end(), mgr) != liveManagers.end()) {
                    foundSingleton = candidatePtr;
                }
            }
        }
        if ((p[i] == 0xE8 || p[i] == 0xE9) && (fnStart + i) >= leaVa) {
            std::int32_t callRel = 0;
            std::memcpy(&callRel, p + i + 1, 4);
            const std::uintptr_t callVa = fnStart + i;
            const std::uintptr_t targetVa = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(callVa + 5) + callRel);
            if (isInExec(targetVa) && std::find(callCandidates.begin(), callCandidates.end(), targetVa) == callCandidates.end()) {
                callCandidates.push_back(targetVa);
            }
        }
    }
    if (failStepOut) *failStepOut = 4;
    if (!foundSingleton || callCandidates.empty()) return false;

    // 4. Identify (DestroyGameplayTagTree, ConstructGameplayTagTree) by finding which call target from InitializeManager
    //    has a rebuild caller of the form:
    //    `mov rcx, reg; call DestroyTree; ... (<=24B, including mov rcx, reg) ...; call/jmp ConstructTree`.
    //    Require translation-unit locality (<= 512 KiB of InitializeManager) and exact .pdata function entry points
    //    so generic helpers (TArray/FMemory/etc.) elsewhere in .text can never false-match on Dedicated Server.
    constexpr std::uintptr_t kLocalWindow = 512u * 1024u;
    auto isLocalExactFunction = [&](std::uintptr_t va) noexcept -> bool {
        if (!isInExec(va) || va == fnStart) return false;
        const std::uintptr_t dist = va >= fnStart ? (va - fnStart) : (fnStart - va);
        if (dist > kLocalWindow) return false;
        DWORD64 fnBase = 0;
        PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(static_cast<DWORD64>(va), &fnBase, nullptr);
        return entry && fnBase == base && (base + entry->BeginAddress) == va;
    };
    std::erase_if(callCandidates, [&](std::uintptr_t cand) { return !isLocalExactFunction(cand); });
    if (failStepOut) *failStepOut = 4;
    if (callCandidates.empty()) return false;

    std::uintptr_t constructVa = 0;
    std::uintptr_t destroyVa = 0;
    const std::uintptr_t scanLo = fnStart > kLocalWindow ? (fnStart - kLocalWindow) : base;
    const std::uintptr_t scanHi = fnStart + kLocalWindow;
    for (const auto& sp : execSpans) {
        const std::uintptr_t spBegin = reinterpret_cast<std::uintptr_t>(sp.ptr);
        const std::uintptr_t spEnd = spBegin + sp.size;
        if (spEnd <= scanLo || spBegin >= scanHi) continue;
        const std::size_t iStart = std::max<std::size_t>(11, scanLo > spBegin ? static_cast<std::size_t>(scanLo - spBegin) : 0);
        const std::size_t iEnd = std::min<std::size_t>(sp.size, scanHi < spEnd ? static_cast<std::size_t>(scanHi - spBegin) : sp.size);
        for (std::size_t i = iStart; i + 5 <= iEnd && !destroyVa; ++i) {
            if (sp.ptr[i] != 0xE8 && sp.ptr[i] != 0xE9) continue;
            std::int32_t rel = 0;
            std::memcpy(&rel, sp.ptr + i + 1, 4);
            const std::uintptr_t callVa = reinterpret_cast<std::uintptr_t>(sp.ptr + i);
            const std::uintptr_t targetConstruct = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(callVa + 5) + rel);
            if (std::find(callCandidates.begin(), callCandidates.end(), targetConstruct) == callCandidates.end()) continue;

            const std::size_t windowBack = std::min<std::size_t>(i, 28);
            for (std::size_t back = 8; back + 3 <= windowBack; ++back) {
                const std::size_t prevCallIdx = i - back;
                if (sp.ptr[prevCallIdx] != 0xE8) continue;
                const std::uint8_t rex1 = sp.ptr[prevCallIdx - 3];
                const std::uint8_t op1 = sp.ptr[prevCallIdx - 2];
                const std::uint8_t mod1 = sp.ptr[prevCallIdx - 1];
                if (!((rex1 == 0x48 || rex1 == 0x49) && op1 == 0x8B && (mod1 & 0xF8) == 0xC8)) continue;

                // Confirm `mov rcx, same_reg` also appears between prevCallEnd and i.
                bool sameRegReloaded = false;
                for (std::size_t m = prevCallIdx + 5; m + 3 <= i; ++m) {
                    if (sp.ptr[m] == rex1 && sp.ptr[m + 1] == 0x8B && sp.ptr[m + 2] == mod1) {
                        sameRegReloaded = true;
                        break;
                    }
                }
                if (!sameRegReloaded) continue;

                std::int32_t prevRel = 0;
                std::memcpy(&prevRel, sp.ptr + prevCallIdx + 1, 4);
                const std::uintptr_t prevCallVa = reinterpret_cast<std::uintptr_t>(sp.ptr + prevCallIdx);
                const std::uintptr_t candDestroy = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(prevCallVa + 5) + prevRel);
                if (isLocalExactFunction(candDestroy) && candDestroy != targetConstruct) {
                    constructVa = targetConstruct;
                    destroyVa = candDestroy;
                    break;
                }
            }
        }
        if (destroyVa) break;
    }
    if (failStepOut) *failStepOut = 5;
    if (!destroyVa || !constructVa) return false;

    if (failStepOut) *failStepOut = 0;
    api.SingletonPtr = foundSingleton;
    api.DestroyTree = reinterpret_cast<TreeMethodFn>(destroyVa);
    api.ConstructTree = reinterpret_cast<TreeMethodFn>(constructVa);
    return true;
}

inline std::size_t AppendRowsToGameplayTagsSettings(const std::map<std::string, std::string>& missingTags) {
    auto* settingsClass = UObjectGlobals::StaticFindObject<UClass*>(
        nullptr, nullptr, TEXT("/Script/GameplayTags.GameplayTagsSettings"), false);
    UObject* settingsCdo = settingsClass ? settingsClass->GetClassDefaultObject().Get() : nullptr;
    if (!settingsClass || !settingsCdo) return 0;

    auto* listProp = CastField<FArrayProperty>(settingsClass->FindProperty(FName(TEXT("GameplayTagList"), FNAME_Find)));
    auto* rowStructProp = listProp ? CastField<FStructProperty>(listProp->GetInner()) : nullptr;
    UStruct* rowStruct = rowStructProp ? rowStructProp->GetStruct().Get() : nullptr;
    if (!listProp || !rowStruct) return 0;

    auto* tagField = CastField<FNameProperty>(rowStruct->FindProperty(FName(TEXT("Tag"), FNAME_Find)));
    auto* commentField = CastField<FStrProperty>(rowStruct->FindProperty(FName(TEXT("DevComment"), FNAME_Find)));
    if (!tagField) return 0;

    void* rawList = listProp->ContainerPtrToValuePtr<void>(settingsCdo);
    if (!rawList) return 0;

    UECustom::FScriptArrayHelper helper(rawList, listProp);
    std::set<std::string> existing;
    helper.ForEachElement([&](void* elem) {
        if (!elem) return;
        existing.insert(to_string(tagField->GetPropertyValue(tagField->ContainerPtrToValuePtr<void>(elem)).ToString()));
    });

    std::size_t added = 0;
    for (const auto& [tag, comment] : missingTags) {
        if (existing.contains(tag)) continue;
        UECustom::FManagedValue row;
        helper.InitializeValue(row);
        const auto wideTag = to_generic_string(tag);
        tagField->SetPropertyValue(tagField->ContainerPtrToValuePtr<void>(row.GetData()), FName(wideTag.c_str(), FNAME_Add));
        // DevComment is editor-only; leaving it empty avoids cross-allocator FString allocation at runtime.
        (void)commentField;
        (void)comment;
        helper.Add(row);
        existing.insert(tag);
        ++added;
    }
    return added;
}

} // namespace Detail

inline void BindGameThread() noexcept {
    Detail::BoundGameThreadId.store(GetCurrentThreadId(), std::memory_order_release);
}

inline bool IsOnGameThread() noexcept {
    const DWORD tid = Detail::BoundGameThreadId.load(std::memory_order_acquire);
    return tid != 0 && GetCurrentThreadId() == tid;
}

inline bool IsRegistered(const std::string& tagName) {
    if (!GameplayTagsPak::Detail::IsValidGameplayTag(tagName)) return true;
    {
        std::lock_guard lock(Detail::EnrollMutex);
        if (Detail::KnownRegisteredTags.contains(tagName)) return true;
    }
    bool checkAvailable = false;
    const bool ok = Detail::IsMatchesTagTrue(tagName, &checkAvailable);
    if (checkAvailable && ok) {
        std::lock_guard lock(Detail::EnrollMutex);
        Detail::KnownRegisteredTags.insert(tagName);
    }
    return ok;
}

// Ensures every valid custom gameplay tag in `tags` (tag -> devComment) is registered in UGameplayTagsManager
// right now in memory, rebuilding the tag tree once if any tag was missing. Returns count of newly registered tags.
template<class Report>
inline std::size_t EnsureRegistered(const std::map<std::string, std::string>& tags, Report report) {
    if (tags.empty()) return 0;
    std::lock_guard lock(Detail::EnrollMutex);

    std::map<std::string, std::string> missing;
    for (const auto& [tag, comment] : tags) {
        if (!GameplayTagsPak::Detail::IsValidGameplayTag(tag)) continue;
        if (Detail::KnownRegisteredTags.contains(tag)) continue;
        bool checkAvailable = false;
        const bool registered = Detail::IsMatchesTagTrue(tag, &checkAvailable);
        if (!checkAvailable) return 0;
        if (registered) {
            Detail::KnownRegisteredTags.insert(tag);
        } else {
            missing.try_emplace(tag, comment);
        }
    }
    if (missing.empty()) return 0;

    auto* managerClass = RC::Unreal::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(
        nullptr, nullptr, TEXT("/Script/GameplayTags.GameplayTagsManager"), false);
    int failStep = 0;
    const bool alreadyAttempted = Detail::CachedTreeApi.Attempted;
    if (!Detail::ResolveTreeMethods(managerClass, Detail::CachedTreeApi, &failStep)) {
        if (!alreadyAttempted && failStep != 0) {
            report(std::format("Runtime tree resolver unavailable at step {}.", failStep));
        }
        return 0;
    }
    RC::Unreal::UObject* manager = Detail::CachedTreeApi.SingletonPtr ? *Detail::CachedTreeApi.SingletonPtr : nullptr;
    if (!manager || !manager->IsA(managerClass)) {
        return 0;
    }

    Detail::AppendRowsToGameplayTagsSettings(missing);
    Detail::CachedTreeApi.DestroyTree(manager);
    Detail::CachedTreeApi.ConstructTree(manager);

    std::size_t confirmed = 0;
    for (const auto& [tag, _] : missing) {
        if (Detail::IsMatchesTagTrue(tag)) {
            Detail::KnownRegisteredTags.insert(tag);
            ++confirmed;
        }
    }
    if (confirmed > 0) {
        report(std::format("Auto-enrolled {} custom gameplay tag(s) in GameplayTagsManager at runtime.", confirmed));
    }
    return confirmed;
}

inline std::size_t EnsureRegistered(const std::map<std::string, std::string>& tags) {
    return EnsureRegistered(tags, [](const std::string& message) {
        PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [equipment.gameplay-tags] {}\n"), PS::ToWideSafe(message));
    });
}

inline bool EnsureSingleTagRegistered(const std::string& tagName, std::string_view devComment = "RuneSchema auto-enrolled tag") {
    if (tagName.empty() || tagName == "None" || !GameplayTagsPak::Detail::IsValidGameplayTag(tagName)) return true;
    {
        std::lock_guard lock(Detail::EnrollMutex);
        if (Detail::KnownRegisteredTags.contains(tagName)) return true;
    }
    EnsureRegistered({{tagName, std::string(devComment)}});
    return IsRegistered(tagName);
}

} // namespace PS::GameplayTagAutoEnroll
