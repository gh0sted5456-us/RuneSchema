#include "Core/MountDefinitions.h"
#include "Runtime/GameplayTagAutoEnroll.h"
#include "Runtime/GameplayTagsPak.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include "Utility/ModFolderLayout.h"
#include <nlohmann/json.hpp>
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <new>
#include <string>

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr RuneSchemaPluginDescriptor Descriptor{
    sizeof(RuneSchemaPluginDescriptor),
    RUNESCHEMA_PLUGIN_API_VERSION,
    "RuneSchema.RegistryBridge",
    "RuneSchema Registry Bridge",
    RS_REGISTRY_BRIDGE_VERSION
};

constexpr const char* Capabilities[]{
    "bridge.registry-content",
    "bridge.gameplay-tags",
    "bridge.mount-runtime"
};

constexpr const char* MountActorClassPath =
    "/Game/RuneSchema/MountBridge/Blueprints/BP_RuneSchemaMountActor.BP_RuneSchemaMountActor_C";
constexpr const char* MountBridgeComponentClassPath =
    "/Game/RuneSchema/MountBridge/Blueprints/BPC_RuneSchemaMountBridge.BPC_RuneSchemaMountBridge_C";

struct RegistryBridgePluginInstance {
    const RuneSchemaHostApi* Host = nullptr;
    fs::path PluginRoot;
    fs::path RuneSchemaRoot;
    std::map<std::string, std::string> DiscoveredTags;
    bool CoPakSynced = false;
    bool MountBridgePakPresent = false;
    std::size_t RuntimeEnrolled = 0;
};

int32_t Reply(const Json& data, char* out, uint32_t capacity, uint32_t* size) noexcept {
    if (!size) return RS_PLUGIN_INVALID_ARGUMENT;
    try {
        const auto text = data.dump();
        *size = static_cast<uint32_t>(text.size() + 1);
        if (!out || capacity < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
        std::memcpy(out, text.c_str(), *size);
        return RS_PLUGIN_OK;
    } catch (...) {
        return RS_PLUGIN_FAILED;
    }
}

bool ResolveOwnPluginPaths(fs::path& pluginRootOut, fs::path& runeSchemaRootOut) noexcept {
    try {
        HMODULE mod = nullptr;
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&ResolveOwnPluginPaths), &mod) || !mod) {
            return false;
        }
        std::wstring buf(32768, L'\0');
        const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
        if (!len || len >= buf.size()) return false;
        buf.resize(len);
        // .../Mods/RuneSchema/dlls/plugins/RuneSchema.RegistryBridge/dll/RuneSchema.RegistryBridge.dll
        const fs::path dllPath(buf);
        pluginRootOut = dllPath.parent_path().parent_path();
        runeSchemaRootOut = pluginRootOut.parent_path().parent_path().parent_path();
        return fs::is_directory(pluginRootOut);
    } catch (...) {
        return false;
    }
}

bool HasCompleteMountBridgeTriplet(const fs::path& pluginRoot) noexcept {
    std::error_code ec;
    const fs::path dir = pluginRoot / "paks" / "MountBridge";
    return fs::is_regular_file(dir / "RuneSchemaMountBridge_P.pak", ec) && !ec
        && fs::is_regular_file(dir / "RuneSchemaMountBridge_P.ucas", ec) && !ec
        && fs::is_regular_file(dir / "RuneSchemaMountBridge_P.utoc", ec) && !ec;
}

void HarvestContentRootGameplayTags(const fs::path& contentRoot, const std::string& owner,
                                    std::map<std::string, std::string>& outTags) {
    PS::GameplayTagsPak::CollectGameplayTagsFromModPaks(contentRoot, owner, outTags);
    if (const auto eqDir = PS::ModFolderLayout::ResolveLoaderDirectory(contentRoot, "equipment")) {
        PS::GameplayTagsPak::CollectEquipmentGameplayTagsFromFolder(*eqDir, owner, outTags);
    }
    if (const auto mtDir = PS::ModFolderLayout::ResolveLoaderDirectory(contentRoot, "mounts")) {
        PS::MountDefinitions::CollectMountGameplayTagsFromFolder(*mtDir, owner, outTags);
    }
}

void DiscoverModGameplayTags(const fs::path& runeSchemaRoot, std::map<std::string, std::string>& outTags) {
    std::error_code ec;
    const fs::path modsRoot = runeSchemaRoot / "mods";
    if (fs::is_directory(modsRoot, ec)) {
        for (fs::directory_iterator it(modsRoot, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_directory(ec) || it->is_symlink(ec)) continue;
            const auto modDir = it->path();
            const auto owner = modDir.filename().string();
            if (owner.empty() || owner.front() == '.') continue;
            HarvestContentRootGameplayTags(modDir, owner, outTags);
        }
    }
    ec.clear();
    const fs::path helpyPluginsRoot = runeSchemaRoot / "Helpy" / "plugins";
    if (fs::is_directory(helpyPluginsRoot, ec)) {
        for (fs::directory_iterator it(helpyPluginsRoot, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_directory(ec) || it->is_symlink(ec)) continue;
            const auto contentDir = it->path() / "runeschema";
            std::error_code subEc;
            if (!fs::is_directory(contentDir, subEc) || fs::is_symlink(contentDir, subEc)) continue;
            const auto owner = it->path().filename().string();
            if (!owner.empty() && owner.front() != '.') {
                HarvestContentRootGameplayTags(contentDir, owner, outTags);
            }
        }
    }
}

// This plugin shares the host's log through the plugin API.
std::size_t EnrollTags(const RegistryBridgePluginInstance* state, const std::map<std::string, std::string>& tags) {
    return PS::GameplayTagAutoEnroll::EnsureRegistered(tags, [state](const std::string& message) {
        if (state && state->Host && state->Host->Log)
            state->Host->Log(RS_LOG_INFO, Descriptor.Id, message.c_str());
    });
}

int32_t RS_PLUGIN_CALL GameplayTagsService(
    void* context, const char* requestJson, char* response, uint32_t capacity, uint32_t* size) noexcept {
    auto* state = static_cast<RegistryBridgePluginInstance*>(context);
    try {
        if (requestJson && requestJson[0]) {
            const auto req = Json::parse(requestJson, nullptr, false);
            if (req.is_object() && req.value("Action", std::string{}) == "Enroll") {
                std::map<std::string, std::string> extra;
                if (req.contains("Tags")) {
                    PS::GameplayTagsPak::CollectEquipmentGameplayTagsFromJson(
                        Json{{"GameplayTags", req["Tags"]}}, "PluginRequest", extra);
                }
                std::size_t newlyEnrolled = 0;
                if (!extra.empty() && PS::GameplayTagAutoEnroll::IsOnGameThread()) {
                    newlyEnrolled = EnrollTags(state, extra);
                    if (state) {
                        for (const auto& [k, v] : extra) state->DiscoveredTags.try_emplace(k, v);
                        state->RuntimeEnrolled += newlyEnrolled;
                        if (!state->PluginRoot.empty()) {
                            state->CoPakSynced = PS::GameplayTagsPak::SyncCoPakTrio(
                                state->PluginRoot / "paks" / "GameplayTags", state->DiscoveredTags);
                        }
                    }
                }
                return Reply({{"Ok", true}, {"Enrolled", newlyEnrolled}}, response, capacity, size);
            }
        }
        return Reply({
            {"Ok", true},
            {"Plugin", Descriptor.Id},
            {"DiscoveredTagCount", state ? state->DiscoveredTags.size() : 0},
            {"CoPakTrioSynced", state ? state->CoPakSynced : false},
            {"MountBridgePakPresent", state ? state->MountBridgePakPresent : false},
            {"MountActorClass", MountActorClassPath},
            {"MountBridgeComponentClass", MountBridgeComponentClassPath},
            {"RuntimeEnrolledCount", state ? state->RuntimeEnrolled : 0}
        }, response, capacity, size);
    } catch (const std::exception& err) {
        return Reply({{"Ok", false}, {"Error", err.what()}}, response, capacity, size);
    }
}

int32_t RS_PLUGIN_CALL MountBridgeService(
    void* context, const char*, char* response, uint32_t capacity, uint32_t* size) noexcept {
    auto* state = static_cast<RegistryBridgePluginInstance*>(context);
    bool actorLoaded = false;
    bool componentLoaded = false;
    try {
        if (state && state->Host && state->Host->FindObject && PS::GameplayTagAutoEnroll::IsOnGameThread()) {
            actorLoaded = state->Host->FindObject(
                nullptr, nullptr, L"/Game/RuneSchema/MountBridge/Blueprints/BP_RuneSchemaMountActor.BP_RuneSchemaMountActor_C", 0) != nullptr;
            componentLoaded = state->Host->FindObject(
                nullptr, nullptr, L"/Game/RuneSchema/MountBridge/Blueprints/BPC_RuneSchemaMountBridge.BPC_RuneSchemaMountBridge_C", 0) != nullptr;
        }
    } catch (...) {}
    return Reply({
        {"Ok", true},
        {"Plugin", Descriptor.Id},
        {"MountBridgePakPresent", state ? state->MountBridgePakPresent : false},
        {"MountActorClass", MountActorClassPath},
        {"MountBridgeComponentClass", MountBridgeComponentClassPath},
        {"MountActorClassLoaded", actorLoaded},
        {"MountBridgeComponentClassLoaded", componentLoaded}
    }, response, capacity, size);
}

} // namespace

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
    std::unique_ptr<RegistryBridgePluginInstance> state(new (std::nothrow) RegistryBridgePluginInstance{});
    if (!state) return RS_PLUGIN_FAILED;
    state->Host = host;

    for (const auto* cap : Capabilities) {
        // Capabilities may already be declared by plugin.json manifest; ignore duplicate if host pre-registered.
        (void)host->RegisterCapability(Descriptor.Id, cap);
    }
    if (host->RegisterService(Descriptor.Id, "registry.gameplay-tags", GameplayTagsService, state.get()) != RS_PLUGIN_OK) {
        return RS_PLUGIN_DUPLICATE;
    }
    if (host->RegisterService(Descriptor.Id, "registry.mount-bridge", MountBridgeService, state.get()) != RS_PLUGIN_OK) {
        return RS_PLUGIN_DUPLICATE;
    }

    try {
        if (ResolveOwnPluginPaths(state->PluginRoot, state->RuneSchemaRoot)) {
            state->MountBridgePakPresent = HasCompleteMountBridgeTriplet(state->PluginRoot);
            DiscoverModGameplayTags(state->RuneSchemaRoot, state->DiscoveredTags);
            state->CoPakSynced = PS::GameplayTagsPak::SyncCoPakTrio(
                state->PluginRoot / "paks" / "GameplayTags", state->DiscoveredTags);
        }
    } catch (...) {}

    *instance = state.release();
    return RS_PLUGIN_OK;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUnrealInit(void* instance) noexcept {
    if (!instance) return RS_PLUGIN_INVALID_ARGUMENT;
    auto* state = static_cast<RegistryBridgePluginInstance*>(instance);
    try {
        PS::GameplayTagAutoEnroll::BindGameThread();
        if (!state->PluginRoot.empty()) {
            state->MountBridgePakPresent = HasCompleteMountBridgeTriplet(state->PluginRoot);
        }
        if (!state->RuneSchemaRoot.empty()) {
            DiscoverModGameplayTags(state->RuneSchemaRoot, state->DiscoveredTags);
        }
        if (!state->DiscoveredTags.empty()) {
            state->RuntimeEnrolled += EnrollTags(state, state->DiscoveredTags);
        }
        return RS_PLUGIN_OK;
    } catch (...) {
        return RS_PLUGIN_FAILED;
    }
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void* instance) noexcept {
    if (!instance) return;
    std::unique_ptr<RegistryBridgePluginInstance> state(static_cast<RegistryBridgePluginInstance*>(instance));
}
