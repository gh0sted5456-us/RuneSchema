#include "Runtime/RuneSchemaPluginApi.h"
#include <nlohmann/json.hpp>
#include <cstring>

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
    "regions.event-overlap",
    "regions.far-navmesh",
    "regions.weather-enrollment",
    "regions.utility-magic",
    "regions.ground-safety"
};

constexpr const char* VolumeClassPath =
    "/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume.BP_RegionBridgeVolume_C";

int32_t Reply(const Json& document, char* response, uint32_t capacity, uint32_t* size) {
    if (!size) return RS_PLUGIN_INVALID_ARGUMENT;
    const auto text = document.dump();
    if (text.size() >= RUNESCHEMA_PLUGIN_MAX_MESSAGE) return RS_PLUGIN_FAILED;
    *size = static_cast<uint32_t>(text.size() + 1);
    if (!response || capacity < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
    std::memcpy(response, text.c_str(), *size);
    return RS_PLUGIN_OK;
}

int32_t RS_PLUGIN_CALL RegionBridgeService(void*, const char*, char* response,
                                           uint32_t capacity, uint32_t* size) {
    try {
        return Reply({
            {"Ok", true},
            {"BridgeVersion", 2},
            {"EventDriven", true},
            {"FarSystems", {"navmesh", "weather", "utility-magic", "followers", "ground-safety"}},
            {"VolumeClass", VolumeClassPath},
            {"EnterFunction", "RS_OnRegionEntered"},
            {"ExitFunction", "RS_OnRegionExited"}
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
    *instance = nullptr;
    for (const auto* capability : Capabilities) {
        if (host->RegisterCapability(Descriptor.Id, capability) != RS_PLUGIN_OK) {
            return RS_PLUGIN_DUPLICATE;
        }
    }
    if (host->RegisterService(Descriptor.Id, "regions.bridge", RegionBridgeService, nullptr) != RS_PLUGIN_OK) {
        return RS_PLUGIN_DUPLICATE;
    }
    return RS_PLUGIN_OK;
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void*) noexcept {}
