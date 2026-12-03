// RuneSchema.RecoveryVault: Registers the unified Vault workspace tab inside Helpy.
// Helpy's native ImGui host intercepts Route ("RuneSchema.RecoveryVault.vault") and renders
// RecoveryVaultPanel::Render() (Vault & Recovery, Worlds & Backups, Character & Saves, Live Players).
#include "Core/HelpyBranding.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <memory>
#include <string>

namespace {
using Json = nlohmann::json;

constexpr RuneSchemaPluginDescriptor Descriptor{
    sizeof(RuneSchemaPluginDescriptor), RUNESCHEMA_PLUGIN_API_VERSION,
    "RuneSchema.RecoveryVault", "Vault", PS::HelpyBranding::Version};
constexpr const char* Route = "RuneSchema.RecoveryVault.vault";

struct State {
    const RuneSchemaHostApi* Host = nullptr;
};

int32_t RS_PLUGIN_CALL Draw(void*, const RuneSchemaNavUiV1* ui) noexcept {
    if (!ui || ui->StructSize < sizeof(RuneSchemaNavUiV1) || !ui->Text) return RS_PLUGIN_INVALID_ARGUMENT;
    ui->Text(ui->Context, "Vault is rendered natively by Helpy's unified Vault workspace.");
    return RS_PLUGIN_OK;
}
} // namespace

extern "C" __declspec(dllexport) const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() noexcept {
    return &Descriptor;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(
    const RuneSchemaHostApi* host, void** instance) noexcept {
    if (!host || !instance || host->StructSize < offsetof(RuneSchemaHostApi, RegisterNavTab) + sizeof(host->RegisterNavTab)
        || host->ApiVersion != RUNESCHEMA_PLUGIN_API_VERSION
        || !host->RegisterCapability || !host->CallService || !host->RegisterNavTab)
        return RS_PLUGIN_INCOMPATIBLE_API;
    *instance = nullptr;
    try {
        char identity[256]{};
        uint32_t size = 0;
        if (host->CallService(Descriptor.Id, "helpy.host", "{}", identity, sizeof(identity), &size) != RS_PLUGIN_OK
            || Json::parse(identity).value("Process", std::string{}) != "Helpy")
            return RS_PLUGIN_INCOMPATIBLE_API;

        auto state = std::make_unique<State>();
        state->Host = host;
        if (host->RegisterCapability(Descriptor.Id, "helpy.nav-tab") != RS_PLUGIN_OK) {
            return RS_PLUGIN_DUPLICATE;
        }
        static const RuneSchemaNavTabV1 tab{
            sizeof(RuneSchemaNavTabV1), Route, "Vault", "V", Draw, nullptr,
            "PC-wide Vault, Recovery, Portable Worlds, Save Backups, Character & Save Editor, and Live Players in one workspace.",
            "vault.png", RS_NAV_ICON_FULL_COLOR, nullptr};
        if (host->RegisterNavTab(Descriptor.Id, &tab) != RS_PLUGIN_OK) {
            return RS_PLUGIN_FAILED;
        }
        *instance = state.release();
        return RS_PLUGIN_OK;
    } catch (...) {
        return RS_PLUGIN_FAILED;
    }
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void* instance) noexcept {
    delete static_cast<State*>(instance);
}
