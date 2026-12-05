#pragma once

#include "MapAreas.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include "Unreal/Hooks.hpp"
#include "Unreal/Rotator.hpp"
#include "Unreal/Transform.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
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
        WeakRef NavVolume;
        WeakRef BuildingBlockerVolume;
        std::vector<WeakRef> InvokerAnchors;
        bool SelfInvokerRegistered = false;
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
        bool FollowsPlayer = false;
    };

    struct SpawnedMapLayer {
        WeakRef Actor;
        WeakRef FogActor;
        WeakRef SourceTexture;
        WeakRef FogRT;
        std::string Key;
        std::string Texture;
        PS::MapProjection::Point Min{};
        PS::MapProjection::Point Max{};
        int32_t Order = 0;
        int32_t ZOrder = 0;
    };

    struct SavedMainlandFogState {
        WeakRef FogActor;
        RC::Unreal::FVector OriginalCenter{};
        RC::Unreal::FVector OriginalUnscaledExtent{};
        float OriginalViewExtentX = 0.0f;
        float OriginalViewExtentY = 0.0f;
        bool HasOriginalViewExtent = false;
        bool BoundsModified = false;
    };

    struct SavedMapPanBounds {
        WeakRef Widget;
        RC::Unreal::FVector MinMoveBounds{};
        RC::Unreal::FVector MaxMoveBounds{};
    };

    struct MainlandGroundPatchState {
        WeakRef Replacement;
        WeakRef Component;
        WeakRef Collision;
        bool Active = false;
    };

    struct SpawnedWaterVolume {
        WeakRef Marker;
        WeakRef Volume;
    };

    struct BoundaryWarningMarker {
        WeakRef Marker;
        double WidthCm = 0.0;
        std::vector<WeakRef> Volumes;
    };

    struct PatrolRuntimeState {
        WeakRef Pawn;
        WeakRef Health;
        bool Spawned = false;
        bool Dead = false;
        bool Complete = false;
        bool Patrolling = false;
        size_t Index = 0;
        int Direction = 1;
        double NextTimeSec = 0.0;
    };

    struct PatrolProximityZone {
        std::string Tag;
        WeakRef Marker;
        WeakRef Volume;
        std::vector<WeakRef> OverlappingPlayers;
    };

    struct CaveRiverBox {
        WeakRef Marker;
        WeakRef Volume;
        RC::Unreal::FVector At{};
        double Fx = 1.0;
        double Fy = 0.0;
        double CosPitch = 1.0;
        double SinPitch = 0.0;
        double Width = 0.0;
        double Length = 0.0;
        double Depth = 0.0;
        double Speed = 0.0;
    };

    struct RegisteredAreaBounds {
        std::string Key;
        double MinX = 0.0;
        double MinY = 0.0;
        double MaxX = 0.0;
        double MaxY = 0.0;
        double MinZ = -90000.0;
        double MaxZ = 90000.0;
        std::vector<std::pair<double, double>> Polygon;
        bool IsFar = false;
        bool GroundSafetyEnabled = true;
        double TraceUpCm = 600.0;
        double TraceDownCm = 4500.0;
    };

    struct PlayerGroundSafetyState {
        WeakRef Player;
        RC::Unreal::FVector AnchorLoc{};
        RC::Unreal::FVector HoldLoc{};
        RC::Unreal::FVector PrevLoc{};
        bool Holding = false;
        bool HasPrev = false;
        int StableTicks = 0;
        double TraceUpCm = 600.0;
        double TraceDownCm = 4500.0;
        std::chrono::steady_clock::time_point StartedAt{};
        std::chrono::steady_clock::time_point Until{};
    };

    const RuneSchemaHostApi* m_host = nullptr;
    bool m_verboseLog = false;
    std::atomic<bool> m_unrealReady{false};
    mutable std::mutex m_tickHookMutex;

    RC::Unreal::Hook::GlobalCallbackId m_worldTeardownId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_worldInitPostId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_loadMapPostId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_actorBeginPlayPostId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_actorEndPlayPreId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_processEventPreId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_processEventId = RC::Unreal::Hook::ERROR_ID;

    WeakRef m_coordinatorWorld;
    WeakRef m_coordinatorActor;
    bool m_loggedMissingCoordinatorOnce = false;
    bool m_inInternalDispatch = false;
    bool m_inCoordinatorCallback = false;
    bool m_syncTimerArmed = false;
    bool m_groundSafetyTimerArmed = false;
    bool m_farNavTimerArmed = false;
    bool m_membershipTimerArmed = false;
    bool m_patrolTimerArmed = false;
    bool m_caveRiverTimerArmed = false;
    std::chrono::steady_clock::time_point m_syncTimerExpiresAt{};
    std::chrono::steady_clock::time_point m_nextSyncArmAttemptAt{};

    std::chrono::steady_clock::time_point m_nextSyncAt{};
    std::chrono::steady_clock::time_point m_nextMembershipCheckAt{};
    std::chrono::steady_clock::time_point m_nextFarNavTickAt{};

    WeakRef m_syncedWorld;
    WeakRef m_syncedSubsystem;
    // Level instance names must remain stable for all peers until the host world unloads.
    WeakRef m_mainlandWorld;
    std::set<std::string> m_mainlandRequests;
    std::set<std::string> m_mainlandQueued;
    std::map<std::string, WeakRef> m_mainlandStreamHandles;
    std::vector<PS::MapAreas::MainlandAttachment> m_activeMainlandAttachments;
    std::set<std::string> m_mainlandTargetActorPaths;
    bool m_mainlandHasGroundSwaps = false;
    bool m_mainlandHasBoundaryOpenings = false;
    std::map<std::string, WeakRef> m_erasedInstanceComponents;
    std::map<std::string, MainlandGroundPatchState> m_groundPatchStates;
    std::map<std::string, WeakRef> m_suppressedActors;
    std::set<std::string> m_openedBoundaries;
    std::vector<WeakRef> m_spawnedBoundarySegments;
    std::chrono::steady_clock::time_point m_nextMainlandCellEditAt{};
    bool m_mainlandCellEditDirty = false;
    bool m_mainlandPendingStreamLoad = false;
    WeakRef m_lastStreamedBeginLevel;
    WeakRef m_lastStreamedEndLevel;
    bool m_mainlandAtlasAttempted = false;
    SavedMainlandFogState m_savedMainlandFog{};
    WeakRef m_mainlandAtlasReplacementTex;
    WeakRef m_mainlandFogRT;
    WeakRef m_fogAlphaScratchRT;
    bool m_mainlandFogActive = false;
    mutable std::mutex m_atlasMutex;
    std::string m_originalAtlasWorld;
    PS::MapProjection::Projection m_originalAtlas;
    WeakRef m_navDonorVolume;
    WeakRef m_buildingBlockerDonorVolume;
    uint64_t m_syncedRevision = 0;
    std::string m_syncedAreasSignature;

    bool m_eventDrivenActive = false;
    std::atomic<bool> m_oneShotResyncPending{false};
    int m_syncRetryRemaining = 0;
    bool m_pendingMapLayersRetry = false;
    bool m_spawningInternalActor = false;
    bool m_dispatchingCustomBanner = false;
    bool m_hasLastRevealedRegion = false;
    uint8_t m_lastRevealedRegionId = 0;
    bool m_farNavWorldReady = false;
    bool m_farBuildCellEnsured = false;
    bool m_farBuildingCheatActive = false;
    bool m_loggedResolveFailureOnce = false;
    std::set<std::string> m_localPlayerInPolygonVolumeKeys;

    std::string m_deferredBannerRegionKey;
    std::chrono::steady_clock::time_point m_deferredBannerAt{};
    std::chrono::steady_clock::time_point m_deferredBannerDeadline{};

    bool m_bannerWatchdogActive = false;
    std::chrono::steady_clock::time_point m_bannerWatchdogAt{};

    bool m_groundSafetyActive = false;
    bool m_applyingGroundSafety = false;
    std::chrono::steady_clock::time_point m_groundSafetyNextAt{};
    WeakRef m_boundsSyncedWorld;
    uint64_t m_boundsSyncedRevision = 0;
    std::vector<RegisteredAreaBounds> m_worldAreaBounds;
    std::vector<PlayerGroundSafetyState> m_groundSafetyStates;
    std::map<int32_t, RC::Unreal::FVector> m_lastObservedPlayerLocs;

    std::vector<SpawnedRegion> m_spawnedRegions;
    std::vector<FarPlayerNavState> m_farPlayerNavs;
    WeakRef m_mapLayersWorld;
    std::string m_syncedLayersSignature;
    int m_mapLayersRetryCount = 0;
    std::vector<SpawnedMapLayer> m_spawnedMapLayers;
    std::vector<SavedMapPanBounds> m_savedMapPanBounds;
    std::string m_discoveredCharacterGuid;
    std::set<std::string> m_discoveredRegions;

    WeakRef m_auxRuntimeWorld;
    WeakRef m_initialMarkerScanWorld;
    std::chrono::steady_clock::time_point m_nextMarkerScanAt{};
    std::chrono::steady_clock::time_point m_nextBoundaryWarnCheckAt{};
    std::chrono::steady_clock::time_point m_nextBoundaryWarnToastAt{};
    std::chrono::steady_clock::time_point m_nextPatrolTickAt{};
    std::chrono::steady_clock::time_point m_nextPatrolMarkerScanAt{};
    std::chrono::steady_clock::time_point m_nextCaveRiverTickAt{};
    size_t m_lastMarkerTargetPointCount = static_cast<size_t>(-1);
    bool m_mainlandCellEditsSettled = false;
    std::map<std::string, WeakRef> m_patrolMarkerCache;
    std::vector<PatrolProximityZone> m_patrolZones;
    std::vector<SpawnedWaterVolume> m_waterVolumes;
    std::set<std::string> m_missingWaterClasses;
    std::vector<BoundaryWarningMarker> m_warningMarkers;
    std::vector<PS::MapAreas::RegionPatrol> m_activePatrolDefs;
    std::map<std::string, PatrolRuntimeState> m_patrolStates;
    std::set<std::string> m_retiredPatrols;
    std::vector<CaveRiverBox> m_caveRivers;
    std::vector<WeakRef> m_playersInCaveRivers;
    std::map<int, RC::Unreal::FVector> m_oakTargets;
    std::map<int, WeakRef> m_cavePrimaryOaks;
    std::set<std::string> m_exportedMapTextures;
    uint64_t m_cachedModMapsRevision = 0;

    WeakRef MakeWeak(RC::Unreal::UObject* obj) const noexcept;
    RC::Unreal::UObject* ResolveWeak(const WeakRef& ref) const noexcept;
    void LogInfo(const std::string& msg) const noexcept;
    void LogVerbose(const std::string& msg) const noexcept;
    void LogWarn(const std::string& msg) const noexcept;

    bool FetchRegisteredAreas(uint64_t& revisionOut, std::vector<PS::MapAreas::Area>& areasOut) const;
    void RefreshVerboseSetting() noexcept;

    void InstallLifecycleHooks();
    bool NeedsFarNavTick() const noexcept;
    bool NeedsPatrolTick() const noexcept;
    RC::Unreal::AActor* EnsureCoordinator(RC::Unreal::UWorld* world);
    bool ArmCoordinatorTimer(RC::Unreal::UWorld* world, const wchar_t* fnName, float delaySeconds, bool looping);
    void ClearCoordinatorTimer(RC::Unreal::UWorld* world, const wchar_t* fnName) noexcept;
    void ArmSyncTimer(RC::Unreal::UWorld* world = nullptr, float delaySeconds = 0.0f);
    void SyncPeriodicTimers(RC::Unreal::UWorld* world);
    void DestroyCoordinator(RC::Unreal::UWorld* expectedWorld) noexcept;
    void RegisterManagedObject(RC::Unreal::UWorld* world, RC::Unreal::UObject* obj);
    void UnregisterManagedObject(RC::Unreal::UObject* obj) noexcept;
    bool HandleCoordinatorCallback(const RC::Unreal::FName& fnName);
    bool IsMainlandCellEditRelevantActor(RC::Unreal::AActor* actor) const;
    void ArmMainlandCellEdits(std::chrono::milliseconds delay = std::chrono::milliseconds(50));
    void ResetWorldState() noexcept;

    RC::Unreal::AActor* SpawnBridgeVolume(
        RC::Unreal::UWorld* world,
        const RC::Unreal::FVector& center,
        const RC::Unreal::FRotator& rotation,
        const RC::Unreal::FVector& halfExtent,
        const std::string& regionKey);
    void OnActorBeginPlay(RC::Unreal::AActor* actor);
    void OnActorEndPlay(RC::Unreal::AActor* actor);
    void ProcessTargetPointMarker(RC::Unreal::UWorld* world, RC::Unreal::AActor* point, bool checkRivers, bool checkOaks);
    void ReconcileCaveOakActor(RC::Unreal::UWorld* world, RC::Unreal::AActor* tree);
    void EnsurePatrolProximityZones(RC::Unreal::UWorld* world);
    void FireBoundaryWarningToast(RC::Unreal::AActor* player);
    void RefreshDynamicZoneOverlapsForActor(RC::Unreal::UWorld* world, RC::Unreal::AActor* playerActor, bool isLocalPlayer);
    bool HandleDynamicVolumeOverlap(RC::Unreal::UWorld* world, RC::Unreal::UObject* volumeObj, RC::Unreal::AActor* playerActor, bool isLocalPlayer, bool entered);

    void SyncNativeRegions();
    void SyncMainlandLevels(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas);
    void TickMainlandCellEdits(RC::Unreal::UWorld* world);
    void SyncMainlandAtlas(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas);
    void SyncMapLayers(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas);
    void CacheModMapTexturesAndAreas(RC::Unreal::UWorld* world, uint64_t revision, const std::vector<PS::MapAreas::Area>& areas);
    void RefreshMapLayerPresentation(RC::Unreal::UWorld* world);
    void DestroyMapLayers(RC::Unreal::UWorld* expectedWorld);
    void ResetMainland() noexcept;
    void ResetAuxWorldState(RC::Unreal::UWorld* expectedWorld) noexcept;
    void SyncWorldBuilderMarkers(RC::Unreal::UWorld* world);
    void TickBoundaryWarnings(RC::Unreal::UWorld* world);
    void TickPatrols(RC::Unreal::UWorld* world);
    void TickCaveRivers(RC::Unreal::UWorld* world);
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
    void SyncRegionNavAndBuilding(RC::Unreal::UWorld* world);
    void RefreshStreamedSublevelNav(RC::Unreal::UWorld* world);
    void SyncFarNavForWorld(RC::Unreal::UWorld* world);
    void CleanupFarNavState(RC::Unreal::UWorld* expectedWorld);
    RC::Unreal::UObject* CreateFogMaskRenderTarget(RC::Unreal::UWorld* world, int32_t width, int32_t height);
    void ReleaseFogRenderTarget(RC::Unreal::UObject* rt) noexcept;
    RC::Unreal::UObject* FindStockMainlandMapFog(RC::Unreal::UWorld* world) const;
    void SyncFogOfWar(RC::Unreal::UWorld* world);
    void RefreshFogPresentation(RC::Unreal::UWorld* world);
    void ResetMainlandFog(RC::Unreal::UWorld* expectedWorld) noexcept;
    void EnsureWorldAreasLoaded(RC::Unreal::UWorld* world);
    const RegisteredAreaBounds* FindRegisteredAreaForLocation(const RC::Unreal::FVector& loc, double zSlackCm = 6000.0) const noexcept;
    bool BoostAndCheckPendingDynamicStreams(RC::Unreal::UWorld* world);
    void ArmPlayerGroundSafety(RC::Unreal::UWorld* world, RC::Unreal::AActor* player, const RC::Unreal::FVector& anchorLoc);
    void ArmGroundSafety(const RC::Unreal::FVector& anchorLoc, RC::Unreal::UWorld* immediateWorld = nullptr);
    void TickGroundSafety(RC::Unreal::UWorld* world);
};

} // namespace RuneSchema::RegionBridge
