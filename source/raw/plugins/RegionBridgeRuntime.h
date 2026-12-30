#pragma once

#include "Core/MapProjection.h"
#include "Core/MapCanvas.h"
#include "MapAreas.h"
#include "RegionStreamPolicy.h"
#include "DedicatedAdmission.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include "Unreal/Hooks.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace RC::Unreal {
class AActor;
class FName;
class UObject;
class UWorld;
class UFunction;
}

namespace RuneSchema::RegionBridge {

// Lean, event-driven cooked-pak region mount glue.
// Responsibilities:
//   1. Mount cooked .umap sublevels declared in /regions (or pak-bundled RuneSchema/regions/)
//      into L_World at normal priority. Request the saved zone before waiting for local readiness.
//   2. Adopt cooked AMapRegion actors baked inside streamed .umaps (ensuring non-colliding
//      RegionID bits 1..63 and registering them with WorldMapSubsystem).
//   3. Optionally spawn a lightweight transient AMapRegion for regions that set
//      SpawnNativeRegion=true without baking one into their .umap.
//   4. Enroll custom Location.Region.* GameplayTags into RegionSpecificGlobalWeatherActor
//      and UtilitySpellPlacementVisualizer CDOs, and ensure spatial CellBuildingManager
//      actors (bIsGlobal=false) for mounted far-coordinate regions without hijacking mainland cells.
//   5. Register optional cooked MapLayer Texture2D overlays on the world map without
//      touching T_WorldMap_Landmass or performing GPU ReadRenderTarget stalls.
class RegionBridgeRuntime {
public:
    explicit RegionBridgeRuntime(const RuneSchemaHostApi* host);
    ~RegionBridgeRuntime();

    RegionBridgeRuntime(const RegionBridgeRuntime&) = delete;
    RegionBridgeRuntime& operator=(const RegionBridgeRuntime&) = delete;

    void OnUnrealInit();
    void Shutdown() noexcept;
    void RequestResync();
    size_t SpawnedRegionCount() const noexcept {
        return m_adoptedNativeRegions.size() + m_spawnedRegions.size();
    }
    bool IsEventDrivenActive() const noexcept { return m_coordinatorActor.Index >= 0; }
    PS::MapProjection::Json OriginalAtlasProjection(std::string_view world) const;

private:
    struct WeakRef {
        int32_t Index = -1;
        int32_t Serial = 0;
        bool Empty() const noexcept { return Index < 0; }
        void Reset() noexcept { Index = -1; Serial = 0; }
    };

    struct MountedRegionTag {
        std::string Key;
        std::string RegionTag;
        std::string NativeMapRegionTag;
        std::string WeatherTag;
        std::string WeatherType;
        bool EnableFarSystems = true;
        PS::MapAreas::RegionBridgeConfig Bridge;
    };

    struct SpawnedRegion {
        WeakRef Actor;
        std::string Key;
        uint8_t RegionId = 0;
    };

    const RuneSchemaHostApi* m_host = nullptr;
    bool m_verboseLog = false;
    bool m_hooksInstalled = false;
    std::atomic<bool> m_oneShotResyncPending{false};

    RC::Unreal::Hook::GlobalCallbackId m_worldTeardownId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_loadMapPostId = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_processEventId = RC::Unreal::Hook::ERROR_ID;

    WeakRef m_coordinatorWorld;
    WeakRef m_coordinatorActor;
    WeakRef m_timerPrewarmWorld;
    std::vector<WeakRef> m_timerPrewarmObjects;
    std::vector<std::wstring> m_timerPrewarmFunctions;
    bool m_timerPoolPrewarmedForWorld = false;
    bool m_loggedMissingCoordinatorOnce = false;
    bool m_inInternalDispatch = false;
    bool m_inCoordinatorCallback = false;
    bool m_spawningInternalActor = false;
    bool m_loadMapCompleted = false;
    bool m_syncTimerArmed = false;
    Streaming::Retry m_syncRetry;
    AdmissionGate m_admission;
    void StageAdmission(RC::Unreal::UWorld*,const std::vector<PS::MapAreas::Area>&,bool);
    void ProbeAdmission(RC::Unreal::UWorld*);
    struct Watch {
        WeakRef volume;
        Streaming::Window window;
        bool requested = false;
    };
    std::map<std::string, Watch> m_watches;
    struct EarlySource {
        WeakRef anchor;
        double x, y;
    };
    std::vector<EarlySource> m_earlySources;
    std::atomic_bool m_hasWatches{false};
    std::atomic_bool m_hasPendingStreams{false};
    void ClearWatches() noexcept;
    void HandleDemand(RC::Unreal::UObject*, RC::Unreal::UFunction*, void*);
    void PrioritizePendingStreams(RC::Unreal::UWorld* world);
    bool WatchApproach(RC::Unreal::UWorld*, const std::string&, Streaming::Window);
    void RetrySync(RC::Unreal::UWorld*, bool complete);
    std::chrono::steady_clock::time_point m_syncTimerExpiresAt{};
    std::chrono::steady_clock::time_point m_syncTimerFireAt{};
    std::chrono::steady_clock::time_point m_nextSyncArmAttemptAt{};
    std::chrono::steady_clock::time_point m_localPlayerReadyAt{};

    WeakRef m_entryProbeWorld;
    std::optional<std::array<double,3>> m_entryProbe;
    uint64_t m_entryProbeRevision = 0;
    WeakRef m_syncedWorld;
    uint64_t m_syncedRevision = 0;

    WeakRef m_mountedWorld;
    std::set<std::string> m_mountedRequests;
    std::set<std::string> m_mountedQueued;
    std::set<std::string> m_reportedVisible;
    std::set<std::string> m_sanitizedSpudLevels;
    std::map<std::string, WeakRef> m_streamHandles;
    size_t SanitizeStreamedLevelSpudActors(RC::Unreal::UWorld* world, RC::Unreal::UObject* streamObj, const std::string& pkg);
    struct Adopted {
        WeakRef Actor;
        int AuthoredId;
        int AssignedId;
    };
    std::map<std::string, Adopted> m_adoptedNativeRegions;
    std::set<std::string> m_discoveryWarnings;
    std::vector<SpawnedRegion> m_spawnedRegions;
    std::vector<MountedRegionTag> m_mountedTags;
    std::set<uint64_t> m_farBuildCells;

    WeakRef m_mapLayersWorld;
    std::string m_syncedLayersSignature;
    std::atomic_bool m_hasCanvasLayers{false};
    struct CanvasTile {
        WeakRef Image,Slot;
        std::chrono::steady_clock::time_point Retry{};
        std::optional<MapCanvas::Tile> Layout,LastProjection;
    };
    struct CanvasState {
        WeakRef Canvas,Panel;
        WeakRef PanWidget;
        MapCanvas::PanBounds OriginalPan{},AppliedPan{};
        bool FullMap=false;
        unsigned ProjectionReports=0;
        std::vector<CanvasTile> Tiles;
        std::chrono::steady_clock::time_point Retry{};
        bool Reported=false;
    };
    std::vector<PS::MapAreas::ResolvedMapLayer> m_mapLayers;
    bool m_hasMapLayersBounds = false;
    double m_mapLayersMinX = 0.0, m_mapLayersMinY = 0.0;
    double m_mapLayersMaxX = 0.0, m_mapLayersMaxY = 0.0;
    std::vector<CanvasState> m_canvases;
    void UpdateCanvas(RC::Unreal::UObject* widget);
    void ExtendMapPan(RC::Unreal::UObject* widget, CanvasState& state);
    void RemoveCanvas(CanvasState& state);

    mutable std::mutex m_atlasMutex;
    std::string m_originalAtlasWorld;
    PS::MapProjection::Projection m_originalAtlas{};

    WeakRef MakeWeak(RC::Unreal::UObject* obj) const noexcept;
    RC::Unreal::UObject* ResolveWeak(const WeakRef& ref) const noexcept;
    void LogInfo(const std::string& msg) const noexcept;
    void LogVerbose(const std::string& msg) const noexcept;
    void LogWarn(const std::string& msg) const noexcept;

    void RefreshVerboseSetting() noexcept;
    bool FetchRegisteredAreas(uint64_t& revisionOut, std::vector<PS::MapAreas::Area>& areasOut, bool* parsedAll=nullptr) const;

    void InstallLifecycleHooks();
    bool NeedsProcessEventHook() const noexcept;
    void EnsureProcessEventHook();
    void UnregisterProcessEventHook() noexcept;
    std::atomic<bool> m_processEventActive{false};
    void ResetWorldState() noexcept;
    RC::Unreal::AActor* EnsureCoordinator(RC::Unreal::UWorld* world);
    void DestroyCoordinator(RC::Unreal::UWorld* expectedWorld) noexcept;
    size_t PrewarmTimerPoolHeadroom(RC::Unreal::UWorld* world, size_t minFreeSlots = Streaming::TimerPoolHeadroom);
    bool ArmCoordinatorTimer(RC::Unreal::UWorld* world, const wchar_t* fnName, float delaySeconds);
    void ArmSyncTimer(RC::Unreal::UWorld* world, float delaySeconds);
    bool HandleCoordinatorCallback(const RC::Unreal::FName& fnName);

    void SyncMountedRegions();
    bool MountPakLevels(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas, bool prioritize = false);
    bool SyncMapRegions(RC::Unreal::UWorld* world, uint64_t currentRevision, const std::vector<PS::MapAreas::Area>& areas);
    void DestroySpawnedRegions(RC::Unreal::UWorld* expectedWorld);
    size_t EnrollWeatherTags(RC::Unreal::UWorld* world);
    size_t EnrollUtilityMagicTags(RC::Unreal::UWorld* world);
    void EnsureFarBuildingCells(RC::Unreal::UWorld* world,
                                const std::vector<PS::MapAreas::Area>& areas,
                                const std::vector<RC::Unreal::FVector>& playerPositions = {});
    void SyncMapLayers(RC::Unreal::UWorld* world, const std::vector<PS::MapAreas::Area>& areas);
    void DestroyMapLayers(RC::Unreal::UWorld* expectedWorld);
};

} // namespace RuneSchema::RegionBridge
