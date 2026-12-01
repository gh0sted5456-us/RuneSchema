#pragma once

#include "Loader/DragonWildsModLoaderBase.h"
#include "MapAreas.h"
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

        // Ingest a pre-parsed /regions JSON document from a cooked WorldBuilder config table.
        // Loose /regions/*.json(c) files loaded afterwards override matching Owner/Id entries.
        void ApplyCookedRegionsDocument(const std::string& owner, const std::string& sourceKey, const nlohmann::json& data);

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
            PS::WeakObjectHandle BridgeVolume;
            std::string Key;
            std::string Title;
            std::string RegionTag;
            std::string NativeMapRegionTag;
            std::string WeatherTag;
            std::string WeatherType;
            uint8_t RegionId = 0;
            double MinX = 0.0;
            double MinY = 0.0;
            double MaxX = 0.0;
            double MaxY = 0.0;
            double MinZ = -90000.0;
            double MaxZ = 90000.0;
            std::vector<std::pair<double, double>> Polygon;
            bool ShowBanner = true;
            bool BannerOnEveryEntry = false;
            double BannerCooldownSeconds = 0.0;
            bool EnableFarSystems = true;
            PS::MapAreas::RegionBridgeConfig Bridge;
            bool IsFar = false;
            bool HasShownBanner = false;
            bool PlayerWasInside = false;
            bool PlayerWasInsideBounds = false;
            bool RearmPending = false;
            std::chrono::steady_clock::time_point ExitedAt{};
        };

        struct FarPlayerNavState {
            PS::WeakObjectHandle Player;
            PS::WeakObjectHandle NavVolume;
            RC::Unreal::FVector NavCenter{};
            bool HasNavCenter = false;
        };

        // Game-thread event-driven hooks: syncs registered regions into live
        // /Script/Dominion.MapRegion + BP_RegionBridgeVolume overlap volumes with zero polling
        // on the mainland. A bounded maintenance tick activates only while waiting on a deferred
        // initial banner, ground-safety recovery, far-region NavMesh hysteresis, or polling fallback.
        RC::Unreal::Hook::GlobalCallbackId m_worldTeardownId = RC::Unreal::Hook::ERROR_ID;
        RC::Unreal::Hook::GlobalCallbackId m_processEventId = RC::Unreal::Hook::ERROR_ID;
        RC::Unreal::Hook::GlobalCallbackId m_fallbackTickId = RC::Unreal::Hook::ERROR_ID;
        std::chrono::steady_clock::time_point m_nextSyncAt{};
        std::chrono::steady_clock::time_point m_nextMembershipCheckAt{};
        std::chrono::steady_clock::time_point m_nextFarNavTickAt{};
        PS::WeakObjectHandle m_syncedWorld;
        PS::WeakObjectHandle m_syncedSubsystem;
        PS::WeakObjectHandle m_navDonorVolume;
        uint64_t m_syncedRevision = 0;
        bool m_eventDrivenActive = false;
        bool m_oneShotResyncPending = false;
        bool m_inFallbackTick = false;
        bool m_stopFallbackTickRequested = false;
        bool m_farNavWorldReady = false;
        bool m_farBuildCellEnsured = false;
        bool m_farBuildingCheatActive = false;
        bool m_loggedReflectionOnce = false;
        bool m_loggedResolveFailureOnce = false;
        std::string m_deferredBannerRegionKey;
        std::chrono::steady_clock::time_point m_deferredBannerAt{};
        std::chrono::steady_clock::time_point m_deferredBannerDeadline{};
        bool m_bannerWatchdogActive = false;
        std::chrono::steady_clock::time_point m_bannerWatchdogAt{};
        bool m_groundSafetyActive = false;
        bool m_groundSafetyHolding = false;
        bool m_groundSafetyHasPrev = false;
        int m_groundSafetyStableTicks = 0;
        std::chrono::steady_clock::time_point m_groundSafetyStartedAt{};
        std::chrono::steady_clock::time_point m_groundSafetyUntil{};
        std::chrono::steady_clock::time_point m_groundSafetyNextAt{};
        RC::Unreal::FVector m_groundSafetyHoldLoc{};
        RC::Unreal::FVector m_groundSafetyPrevLoc{};
        std::vector<SpawnedRegion> m_spawnedRegions;
        std::vector<FarPlayerNavState> m_farPlayerNavs;

        static std::string FileKey(const std::filesystem::path& filePath);
        void ApplyDocument(const std::string& owner, const std::filesystem::path& filePath, const nlohmann::json& data);
        void ClearFile(const std::filesystem::path& filePath);

        void InstallLifecycleHooks();
        bool NeedsMaintenanceTick() const;
        void EnsureFallbackTick();
        void StopFallbackTick();
        void ResetWorldState();
        void SyncNativeRegions();
        void SyncPlayerRegionMembership(RC::Unreal::UWorld* world, RC::Unreal::AActor* playerActor, bool isLocalPlayer, bool deferBanner);
        void HandleRegionEntered(RC::Unreal::UWorld* world, SpawnedRegion& entry, const RC::Unreal::FVector& playerLoc, bool deferBanner);
        void HandleRegionExited(RC::Unreal::UWorld* world, SpawnedRegion& entry);
        void DispatchRegionBanner(RC::Unreal::UWorld* world, SpawnedRegion& entry);
        void ProcessDeferredBanner(RC::Unreal::UWorld* world);
        void ArmBannerDismissWatchdog();
        void TickBannerDismissWatchdog(RC::Unreal::UWorld* world);
        void CheckInitialOverlaps(RC::Unreal::UWorld* world);
        void MaintainBannerReEntry(RC::Unreal::UWorld* world);
        void DestroySpawnedRegions(RC::Unreal::UWorld* expectedWorld);

        // Universal far-region native systems (Sections 2A-2E):
        // AI NavMesh, Weather table enrollment, Utility Magic tag enrollment,
        // global building cell / follower support, and sublevel load ground-safety.
        size_t EnrollRegionsInWeather(RC::Unreal::UWorld* world);
        size_t EnrollRegionsInUtilityMagic(RC::Unreal::UWorld* world, RC::Unreal::UObject* specificVisualizer = nullptr);
        bool EnsureWorldFarNavReady(RC::Unreal::UWorld* world);
        void EnsureGlobalBuildingCell(RC::Unreal::UWorld* world);
        void UpdateBuildingCheatFlag(RC::Unreal::UWorld* world, bool anyFarPlayer);
        void SyncFarNavForWorld(RC::Unreal::UWorld* world);
        void CleanupFarNavState(RC::Unreal::UWorld* expectedWorld);
        void ArmGroundSafety(const RC::Unreal::FVector& anchorLoc, RC::Unreal::UWorld* immediateWorld = nullptr);
        void TickGroundSafety(RC::Unreal::UWorld* world);
    };
}
