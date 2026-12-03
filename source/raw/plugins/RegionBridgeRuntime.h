#pragma once

#include "MapAreas.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include "Unreal/Hooks.hpp"
#include "Unreal/Transform.hpp"
#include <chrono>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace RC::Unreal {
    class AActor;
    class UObject;
    class UWorld;
}

namespace RuneSchema::RegionBridge {

struct WeakRef {
    int32_t Index = -1;
    int32_t Serial = 0;

    void Reset() noexcept {
        Index = -1;
        Serial = 0;
    }

    bool Empty() const noexcept { return Index < 0; }
};

class RegionBridgeRuntime {
public:
    explicit RegionBridgeRuntime(const RuneSchemaHostApi* host) noexcept;
    ~RegionBridgeRuntime();

    RegionBridgeRuntime(const RegionBridgeRuntime&) = delete;
    RegionBridgeRuntime& operator=(const RegionBridgeRuntime&) = delete;

    void OnUnrealInit();
    void RequestResync();
    void Shutdown() noexcept;

    bool IsEventDrivenActive() const noexcept { return m_eventDrivenActive; }
    size_t SpawnedRegionCount() const noexcept { return m_spawnedRegions.size(); }
    PS::MapProjection::Json OriginalAtlasProjection(std::string_view world) const;

private:
    struct SpawnedRegion {
        WeakRef Actor;
        WeakRef BridgeVolume;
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
        bool Discovered = false;
        bool HasShownBanner = false;
        bool PlayerWasInsideBounds = false;
        std::chrono::steady_clock::time_point ExitedAt{};
    };

    struct FarPlayerNavState {
        WeakRef Player;
        WeakRef NavVolume;
        RC::Unreal::FVector NavCenter{};
        bool HasNavCenter = false;
    };

    const RuneSchemaHostApi* m_host = nullptr;
    bool m_verboseLog = false;

    RC::Unreal::Hook::GlobalCallbackId m_worldTeardownId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_processEventPreId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_processEventId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_maintenanceTickId = RC::Unreal::Hook::ERROR_ID;

    std::chrono::steady_clock::time_point m_nextSyncAt{};
    std::chrono::steady_clock::time_point m_nextMembershipCheckAt{};
    std::chrono::steady_clock::time_point m_nextFarNavTickAt{};

    WeakRef m_syncedWorld;
    WeakRef m_syncedSubsystem;
    // Level instance names must remain stable for all peers until the host world unloads.
    WeakRef m_mainlandWorld;
    std::set<std::string> m_mainlandRequests;
    std::set<std::string> m_mainlandQueued;
    bool m_mainlandAtlasAttempted = false;
    mutable std::mutex m_atlasMutex;
    std::string m_originalAtlasWorld;
    PS::MapProjection::Projection m_originalAtlas;
    WeakRef m_navDonorVolume;
    uint64_t m_syncedRevision = 0;
    std::string m_syncedAreasSignature;

    bool m_eventDrivenActive = false;
    bool m_oneShotResyncPending = false;
    bool m_inMaintenanceTick = false;
    bool m_stopMaintenanceTickRequested = false;
    bool m_dispatchingCustomBanner = false;
    bool m_hasLastRevealedRegion = false;
    uint8_t m_lastRevealedRegionId = 0;
    bool m_farNavWorldReady = false;
    bool m_farBuildCellEnsured = false;
    bool m_farBuildingCheatActive = false;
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
    std::string m_discoveredCharacterGuid;
    std::set<std::string> m_discoveredRegions;

    WeakRef MakeWeak(RC::Unreal::UObject* obj) const noexcept;
    RC::Unreal::UObject* ResolveWeak(const WeakRef& ref) const noexcept;
    void LogInfo(const std::string& msg) const noexcept;
    void LogVerbose(const std::string& msg) const noexcept;
    void LogWarn(const std::string& msg) const noexcept;

    bool FetchRegisteredAreas(uint64_t& revisionOut, std::vector<PS::MapAreas::Area>& areasOut) const;
    void RefreshVerboseSetting() noexcept;

    void InstallLifecycleHooks();
    bool NeedsMaintenanceTick() const noexcept;
    void EnsureMaintenanceTick();
    void StopMaintenanceTick() noexcept;
    void ResetWorldState() noexcept;

    void SyncNativeRegions();
    void SyncMainlandLevels(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas);
    void SyncMainlandAtlas(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas);
    void ResetMainland() noexcept;
    void SyncPlayerRegionMembership(RC::Unreal::UWorld* world, RC::Unreal::AActor* playerActor, bool isLocalPlayer, bool deferBanner);
    void HandleRegionEntered(RC::Unreal::UWorld* world, SpawnedRegion& entry, const RC::Unreal::FVector& playerLoc, bool deferBanner);
    void HandleRegionExited(RC::Unreal::UWorld* world, SpawnedRegion& entry);
    void DispatchRegionBanner(RC::Unreal::UWorld* world, SpawnedRegion& entry);
    void EnsureDiscoveredRegionsLoaded(RC::Unreal::UWorld* world, RC::Unreal::UObject* primaryFog);
    bool IsRegionDiscovered(RC::Unreal::UWorld* world, RC::Unreal::UObject* primaryFog, SpawnedRegion& entry);
    void MarkRegionDiscovered(RC::Unreal::UWorld* world, RC::Unreal::UObject* primaryFog, SpawnedRegion& entry);
    void ProcessDeferredBanner(RC::Unreal::UWorld* world);
    void ArmBannerDismissWatchdog();
    void TickBannerDismissWatchdog(RC::Unreal::UWorld* world);
    void CheckInitialOverlaps(RC::Unreal::UWorld* world);
    void DestroySpawnedRegions(RC::Unreal::UWorld* expectedWorld);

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

} // namespace RuneSchema::RegionBridge
