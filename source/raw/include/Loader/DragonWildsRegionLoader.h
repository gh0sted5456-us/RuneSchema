#pragma once

#include "Loader/DragonWildsModLoaderBase.h"
#include "SDK/WeakObjectHandle.h"
#include "Unreal/Hooks.hpp"
#include "nlohmann/json.hpp"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace RC::Unreal {
    class UWorld;
    class UObject;
}

namespace DragonWilds {
    class DragonWildsRegionLoader : public DragonWildsModLoaderBase {
    public:
        DragonWildsRegionLoader();
        ~DragonWildsRegionLoader() override;

    protected:
        bool WantsPhase(const EEngineLifecyclePhase& phase) const override {
            return phase == EEngineLifecyclePhase::PostEngineInit;
        }
        bool CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        bool OnInitialize() override final;
        void OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        void OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        void OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath) override final;

    private:
        struct FileRegistrations {
            std::string Owner;
            std::vector<std::string> AreaIds;
            std::vector<std::string> MarkerIds;
        };

        std::mutex m_filesMutex;
        std::unordered_map<std::string, FileRegistrations> m_loadedFiles;
        std::size_t m_loadedRegions = 0;
        std::size_t m_errorCount = 0;

        struct SpawnedRegion {
            PS::WeakObjectHandle Actor;
            std::string Key;
            std::string Title;
            std::string RegionTag;
            uint8_t RegionId = 0;
            double MinX = 0.0;
            double MinY = 0.0;
            double MaxX = 0.0;
            double MaxY = 0.0;
            double MinZ = -90000.0;
            double MaxZ = 90000.0;
            std::vector<std::pair<double, double>> Polygon;
            bool BannerOnEveryEntry = false;
            double BannerCooldownSeconds = 0.0;
            bool HasShownBanner = false;
            bool PlayerWasInside = false;
            bool PlayerWasInsideBounds = false;
            bool RearmPending = false;
            std::chrono::steady_clock::time_point ExitedAt{};
        };

        // Game-thread only: syncs registered regions into live /Script/Dominion.MapRegion
        // spline actors registered with /Script/Dominion.WorldMapSubsystem.
        RC::Unreal::Hook::GlobalCallbackId m_worldSyncTickId = RC::Unreal::Hook::ERROR_ID;
        std::chrono::steady_clock::time_point m_nextSyncAt{};
        PS::WeakObjectHandle m_syncedWorld;
        PS::WeakObjectHandle m_syncedSubsystem;
        uint64_t m_syncedRevision = 0;
        bool m_loggedReflectionOnce = false;
        bool m_loggedResolveFailureOnce = false;
        std::vector<SpawnedRegion> m_spawnedRegions;

        static std::string FileKey(const std::filesystem::path& filePath);
        void ApplyDocument(const std::string& owner, const std::filesystem::path& filePath, const nlohmann::json& data);
        void ClearFile(const std::filesystem::path& filePath);

        void StartWorldSyncTick();
        void SyncNativeRegions();
        void MaintainBannerReEntry(RC::Unreal::UWorld* world);
        void DestroySpawnedRegions(RC::Unreal::UWorld* expectedWorld);
    };
}
