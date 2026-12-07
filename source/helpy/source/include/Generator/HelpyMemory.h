#pragma once
#include "Generator/AuthoringPanel.h"
#include "Generator/DiagnosticsPanel.h"
#include "Generator/HelpyBackgrounds.h"
#include "Generator/HelpyCachedCatalog.h"
#include "Generator/HelpyMiniMap.h"
#include "Generator/HelpySupportPage.h"
#include "Generator/HelpyWebPane.h"
#include "Generator/ItemDetails.h"
#include "Generator/ItemGridPicker.h"
#include "Generator/ItemIconCache.h"
#include "Generator/LazyCatalog.h"
#include "Generator/LiveLogPanel.h"
#include "Generator/MapPanel.h"
#include "Generator/ModsPanel.h"
#include "Generator/NativeJournalCache.h"
#include "Runtime/HelpyMapCache.h"
#if !defined(HELPY_PREVIEW)
#include "Generator/OfflineSaveEditor.h"
#endif
#include "Generator/PlayerInventoryPanel.h"
#include "Generator/PlayerPortraitPicker.h"
#include "Generator/RecipeStudioPanel.h"
#include "Generator/RecoveryVaultPanel.h"
#include "Generator/SourceBanners.h"
#include "Generator/SpawnStudioPanel.h"
#include "Generator/SpawnToolsPanel.h"
#include "Runtime/HelpyWikiIcons.h"
#include <backends/imgui_impl_dx11.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <malloc.h>
#include <psapi.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>

namespace PS::HelpyMemory {

struct Snapshot {
    uint64_t WorkingSetBytes = 0;
    uint64_t PrivateBytes = 0;
};

struct ActiveRoutes {
    bool Splash = false;
    bool Items = false;
    bool Map = false;
    bool Minimap = false;
    bool Vault = false;
    bool Recipes = false;
    bool Authoring = false;
    bool Diagnostics = false;
    bool LiveLog = false;
    bool Journal = false;
    bool Settings = false;
};

inline std::string LastStatus;

inline Snapshot SampleProcess() noexcept {
    Snapshot out;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        out.WorkingSetBytes = static_cast<uint64_t>(pmc.WorkingSetSize);
        out.PrivateBytes = static_cast<uint64_t>(pmc.PrivateUsage);
    }
    return out;
}

inline void FlushImGuiDestroyedTextures() noexcept {
    if (!ImGui::GetCurrentContext()) return;
    const bool hasBackend = ImGui::GetIO().BackendRendererUserData != nullptr;
    const auto& liveTextures = ImGui::GetPlatformIO().Textures;
    std::vector<ImTextureData*> snapshot(liveTextures.begin(), liveTextures.end());
    for (ImTextureData* tex : snapshot) {
        if (!tex || tex->Status != ImTextureStatus_WantDestroy) continue;
        if (hasBackend && tex->BackendUserData) {
            if (tex->UnusedFrames < 1) tex->UnusedFrames = 1;
            ImGui_ImplDX11_UpdateTexture(tex);
        } else if (!tex->BackendUserData) {
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
    ItemIconCache::detail::ReapRetired(ItemIconCache::detail::State());
    MapPanel::Reap();
    HelpyMiniMap::Reap();
    HelpyWikiIcons::TrimTextures();
}

inline void ReclaimDeviceAndProcess(ID3D11Device* device, ID3D11DeviceContext* context, bool emptyWorkingSet) noexcept {
    if (context) {
        ID3D11ShaderResourceView* nulls[8]{};
        context->PSSetShaderResources(0, 8, nulls);
        context->Flush();
    }
    FlushImGuiDestroyedTextures();
    if (context) context->Flush();
    if (device) {
        Microsoft::WRL::ComPtr<IDXGIDevice3> dxgi3;
        if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi3))) && dxgi3) {
            dxgi3->Trim();
        }
    }
    _heapmin();
#if !defined(HELPY_PREVIEW)
    if (emptyWorkingSet) {
        K32EmptyWorkingSet(GetCurrentProcess());
    }
#else
    (void)emptyWorkingSet;
#endif
}

inline std::string FormatMiB(uint64_t bytes) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.1f MiB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

inline std::string TrimNow(ID3D11Device* device, ID3D11DeviceContext* context, bool hidden, const ActiveRoutes& active, bool emptyWorkingSet = true) noexcept {
    const auto before = SampleProcess();
    if (hidden) {
        HelpySupportPage::Close();
        HelpySupportPage::ReleaseImages();
        HelpyWebPane::Trim(true);
        ItemIconCache::TrimMemory(true);
        HelpyWikiIcons::TrimTextures();
        MapPanel::TrimMemory(active.Minimap);
        if (!active.Minimap) {
            HelpyMiniMap::Poll(false);
            HelpyMapCache::TrimMemory();
        }
        ModsPanel::TrimMemory(true);
        HelpyBackgrounds::TrimMemory(true);
        SourceBanners::TrimMemory(true);
        HelpyCachedCatalog::TrimMemory(true);
        LazyCatalog::TrimMemory(true);
        ItemGridPicker::TrimMemory(true);
        ItemDetails::TrimMemory();
        RecoveryVaultPanel::TrimMemory(true);
#if !defined(HELPY_PREVIEW)
        OfflineSaveEditor::TrimMemory(true);
#endif
        PlayerInventoryPanel::TrimMemory(true);
        NativeJournalCache::TrimMemory(true);
        PlayerPortraitPicker::TrimMemory(true);
        SpawnToolsPanel::TrimMemory(true);
        SpawnStudioPanel::TrimMemory();
        RecipeStudioPanel::TrimMemory(true);
        AuthoringPanel::TrimMemory(true);
        DiagnosticsPanel::TrimMemory(true);
        LiveLogPanel::TrimMemory(true);
        ReclaimDeviceAndProcess(device, context, emptyWorkingSet);
    } else {
        HelpyWebPane::Trim(false);
        ItemIconCache::TrimMemory(false);
        if (!active.Journal) HelpyWikiIcons::TrimTextures();
        if (!active.Map) {
            MapPanel::TrimMemory(active.Minimap);
            if (!active.Minimap) HelpyMapCache::TrimMemory();
        }
        if (!active.Splash && !active.Settings) HelpyBackgrounds::TrimMemory(false);
        SourceBanners::TrimMemory(false);
        if (!active.Items && !active.Vault && !active.Recipes) {
            HelpyCachedCatalog::TrimMemory(false);
            LazyCatalog::TrimMemory(false);
            ItemGridPicker::TrimMemory(false);
            ItemDetails::TrimMemory();
        }
        if (!active.Vault) {
            RecoveryVaultPanel::TrimMemory(false);
#if !defined(HELPY_PREVIEW)
            OfflineSaveEditor::TrimMemory(false);
#endif
        }
        PlayerInventoryPanel::TrimMemory(false);
        PlayerPortraitPicker::TrimMemory(false);
        if (!active.Journal) NativeJournalCache::TrimMemory(false);
        ModsPanel::TrimMemory(false);
        SpawnToolsPanel::TrimMemory(false);
        if (!active.Settings) HelpySupportPage::ReleaseImages();
        if (!active.Recipes) RecipeStudioPanel::TrimMemory(false);
        if (!active.Authoring) AuthoringPanel::TrimMemory(false);
        if (!active.Diagnostics) DiagnosticsPanel::TrimMemory(false);
        if (!active.LiveLog) LiveLogPanel::TrimMemory(false);
        ReclaimDeviceAndProcess(device, context, emptyWorkingSet);
    }
    const auto after = SampleProcess();
    LastStatus = "Memory optimized: working set " + FormatMiB(before.WorkingSetBytes) + " -> " + FormatMiB(after.WorkingSetBytes)
        + " (private " + FormatMiB(before.PrivateBytes) + " -> " + FormatMiB(after.PrivateBytes) + ").";
    return LastStatus;
}

} // namespace PS::HelpyMemory
