#pragma once
// Possession and stuck-movement recovery. Never manufacture completion events.
// An orphaned World Partition freeze needs independent cell activation and
// sustained collision at this character before attempting a targeted repair.
#include "Core/CustomZoneEntry.h"
#include "Runtime/GroundReset.h"
#include "Utility/Config.h"
#include <atomic>
#include <ranges>
#include "Core/LocalWorldReadiness.h"
#include "Runtime/NetworkContext.h"
#include "Loader/NpcCollisionArguments.h"
#include "Runtime/MapRegistry.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Unreal/UnrealInitializer.hpp"
#include "Core/CharacterLoadAudit.h"
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/Storefront.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/WeakObjectHandle.h"
#include "Utility/Logging.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Hooks.hpp"
#include "Unreal/NameTypes.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/World.hpp"
#include "Helpers/String.hpp"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::PlayerControlRecovery {
namespace Detail {
using namespace RC;
using namespace RC::Unreal;
namespace AH = DragonWilds::ActorHelper;

inline std::mutex g_mutex;
inline ProcessEventDispatch::Route g_route;
inline Hook::GlobalCallbackId g_tick = Hook::ERROR_ID;
inline Hook::GlobalCallbackId g_freezeGuardTick = Hook::ERROR_ID;
inline WeakObjectHandle g_pendingController;
inline WeakObjectHandle g_pendingPawn;
inline WeakObjectHandle g_watchedController;
inline WeakObjectHandle g_watchedPawn;
inline uint64_t g_armedAtMs = 0;
inline std::atomic<uint64_t> g_lastFreezeCheckMs{0};
inline uint64_t g_frozenSinceMs = 0;
inline uint64_t g_nextSampleMs = 0;
inline uint64_t g_generation = 0;
inline bool g_watchdogOnly = false;
inline EntryGround::RecoveryGate g_ground;
inline WeakObjectHandle g_pendingWorld;

inline bool Usable(UObject* obj) noexcept {
    return obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

inline UObject* TryGetObjectRef(UObject* obj, const TCHAR* propName) noexcept {
    if (!Usable(obj)) return nullptr;
    try {
        auto* cls = obj->GetClassPrivate();
        if (!cls || !DragonWilds::PropertyHelper::GetPropertyByName(cls, propName)) return nullptr;
        return AH::GetObjectRef(obj, propName);
    } catch (...) {
        return nullptr;
    }
}

inline std::string ToLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

inline UObject* FindObj(const TCHAR* path) noexcept {
    try { return UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, path, false); }
    catch (...) { return nullptr; }
}

inline bool IsGameplayWorld(UWorld* world) noexcept {
    if (!Usable(world)) return false;
    try {
        const auto name = ToLower(RC::to_string(world->GetName()));
        return !name.empty() && name != "entry" && name != "empty" && name != "transition"
            && name.find("frontend") == std::string::npos && name.find("mainmenu") == std::string::npos;
    } catch (...) { return false; }
}

inline bool IsLocalGameplayController(UObject* controller) noexcept {
    if (!Usable(controller)) return false;
    auto* world = controller->GetWorld();
    if (!IsGameplayWorld(world)) return false;
    if (auto* menuClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.DominionPlayerControllerMenu")));
        menuClass && controller->IsA(menuClass)) {
        return false;
    }
    try {
        AH::FunctionCall local(controller, TEXT("/Script/Engine.Controller:IsLocalController"));
        local.Invoke();
        return local.Result<bool>();
    } catch (...) { return false; }
}

inline std::string ReadInputModeTag(UObject* controller) noexcept {
    try {
        if (auto* modeObj = AH::GetObjectRef(controller, TEXT("CurrentInputMode")); Usable(modeObj)) {
            return RC::to_string(modeObj->GetName());
        }
        auto* prop = CastField<FStructProperty>(
            DragonWilds::PropertyHelper::GetPropertyByName(controller->GetClassPrivate(), TEXT("CurrentInputMode")));
        if (!prop || !prop->GetStruct()) return {};
        auto* tagStruct = prop->GetStruct().Get();
        void* container = prop->ContainerPtrToValuePtr<void>(controller);
        if (auto* tagNameProp = CastField<FNameProperty>(tagStruct->GetPropertyByNameInChain(TEXT("TagName")))) {
            const FName fname = tagNameProp->GetPropertyValue(tagNameProp->ContainerPtrToValuePtr<void>(container));
            return RC::to_string(fname.ToString());
        }
    } catch (...) {}
    return {};
}

inline std::optional<bool> IsPlayerReady(UObject* controller) noexcept {
    if (!Usable(controller)) return {};
    try {
        auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
            nullptr, nullptr, TEXT("/Script/Dominion.DominionPlayerController:IsPlayerReady"), false);
        if (!fn) return {};
        AH::FunctionCall call(controller, fn);
        call.Invoke();
        return call.Result<bool>();
    } catch (...) { return {}; }
}

inline bool IsGameplayInputMode(const std::string& modeLower) noexcept {
    return modeLower.find("gameplay") != std::string::npos
        || modeLower.find("mounted") != std::string::npos
        || modeLower.find("pilotable") != std::string::npos
        || modeLower.find("occupant") != std::string::npos;
}

inline bool IsLegitimateUiInputMode(const std::string& modeLower) noexcept {
    if (modeLower.empty() || modeLower == "none") return false;
    if (IsGameplayInputMode(modeLower)) return false;
    if (modeLower.find("narrativeintro") != std::string::npos) return false;
    for (const char* allowed : {
        "inventory", "build", "crafting", "map", "chat", "conversation", "radial",
        "emotes", "splitstack", "death", "resting", "focussed", "fullscreen", "repair",
        "spell", "fishing", "agility"
    }) {
        if (modeLower.find(allowed) != std::string::npos) return true;
    }
    return false;
}

inline bool ReadBool(UObject* obj, const TCHAR* name, bool fallback = false) noexcept {
    if (!Usable(obj)) return fallback;
    try {
        if (auto* prop = CastField<FBoolProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            prop && prop->GetArrayDim() == 1) {
            return prop->GetPropertyValueInContainer(obj);
        }
    } catch (...) {}
    return fallback;
}

inline void WriteBool(UObject* obj, const TCHAR* name, bool value) noexcept {
    if (!Usable(obj)) return;
    try {
        if (auto* prop = CastField<FBoolProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            prop && prop->GetArrayDim() == 1) {
            prop->SetPropertyValueInContainer(obj, value);
        }
    } catch (...) {}
}

inline bool IsMoveOrLookIgnored(UObject* controller, const TCHAR* fnPath) noexcept {
    try {
        AH::FunctionCall call(controller, fnPath);
        call.Invoke();
        return call.Result<bool>();
    } catch (...) { return false; }
}

inline bool HasStalledNarrativeIntroWidget(UWorld* world, std::vector<UObject*>& outWidgets) noexcept {
    try {
        auto* widgetClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.NarrativeIntroWidget")));
        if (!widgetClass) return false;
        TArray<UObject*> objects;
        UECustom::UObjectGlobals::GetObjectsOfClass(widgetClass, objects, true);
        for (auto* w : objects) {
            if (!Usable(w) || w->GetWorld() != world) continue;
            try {
                AH::FunctionCall inViewport(w, TEXT("/Script/UMG.UserWidget:IsInViewport"));
                inViewport.Invoke();
                if (inViewport.Result<bool>()) outWidgets.push_back(w);
            } catch (...) {}
        }
    } catch (...) {}
    return !outWidgets.empty();
}

inline void DismissStuckLoadingOverlays(UWorld* world, std::vector<std::string>* clearedOut) noexcept {
    try {
        if (auto* alsLib = FindObj(TEXT("/Script/AsyncLoadingScreen.Default__AsyncLoadingScreenLibrary"))) {
            AH::FunctionCall stopScreen(alsLib, TEXT("/Script/AsyncLoadingScreen.AsyncLoadingScreenLibrary:StopLoadingScreen"));
            stopScreen.Invoke();
            if (clearedOut) clearedOut->push_back("async_loading_screen");
        }
    } catch (...) {}
    try {
        if (auto* fadeClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.FadeSubsystem")))) {
            TArray<UObject*> fadeSubsystems;
            UECustom::UObjectGlobals::GetObjectsOfClass(fadeClass, fadeSubsystems, true);
            bool clearedFadeSub = false;
            for (auto* sub : fadeSubsystems) {
                if (!Usable(sub) || sub->GetWorld() != world) continue;
                bool needsFadeIn = false;
                try {
                    AH::FunctionCall statusCall(sub, TEXT("/Script/Dominion.FadeSubsystem:GetFadeStatus"));
                    statusCall.Invoke();
                    needsFadeIn = (statusCall.Result<uint8>() != 0); // 0 = Clear, 1 = Fading, 2 = Opaque
                } catch (...) {
                    needsFadeIn = true;
                }
                if (!needsFadeIn) continue;
                for (const uint8 src : {uint8{0}, uint8{3}}) { // EnteringLevel=0, Teleport=3
                    try {
                        AH::FunctionCall fadeIn(sub, TEXT("/Script/Dominion.FadeSubsystem:FadeIn"));
                        fadeIn.Arg(TEXT("Duration"), 0.25f).Arg(TEXT("Source"), src).Invoke();
                        clearedFadeSub = true;
                    } catch (...) {}
                }
            }
            if (clearedFadeSub && clearedOut) clearedOut->push_back("fade_subsystem");
        }
    } catch (...) {}
    try {
        if (auto* blockerClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.LoadingBlockerWidget")))) {
            TArray<UObject*> blockers;
            UECustom::UObjectGlobals::GetObjectsOfClass(blockerClass, blockers, true);
            bool removedBlocker = false;
            for (auto* w : blockers) {
                if (!Usable(w) || w->GetWorld() != world) continue;
                try {
                    AH::FunctionCall inVp(w, TEXT("/Script/UMG.UserWidget:IsInViewport"));
                    inVp.Invoke();
                    if (!inVp.Result<bool>()) continue;
                    AH::FunctionCall rem(w, TEXT("/Script/UMG.Widget:RemoveFromParent"));
                    rem.Invoke();
                    removedBlocker = true;
                } catch (...) {}
            }
            if (removedBlocker && clearedOut) clearedOut->push_back("loading_blocker_widget");
        }
    } catch (...) {}
}

inline std::int64_t ReadMovementMode(UObject* charMove) noexcept {
    if (!Usable(charMove)) return -1;
    try {
        if (auto* mp = DragonWilds::PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("MovementMode"))) {
            void* ptr = mp->ContainerPtrToValuePtr<void>(charMove);
            if (auto* ep = CastField<FEnumProperty>(mp); ep && ep->GetUnderlyingProperty()) {
                return ep->GetUnderlyingProperty()->GetSignedIntPropertyValue(ptr);
            }
            if (auto* np = CastField<FNumericProperty>(mp)) return np->GetSignedIntPropertyValue(ptr);
        }
    } catch (...) {}
    return -1;
}

using EntryGround::Path;
using EntryGround::Readiness;

// The authority may have no UI tag during death or respawn. Use the same
// native fatal-damage marker as PlayerRules rather than inferring life from a floor hit.
inline bool FatalDamagePending(UObject* pawn) {
    auto* damage = AH::GetObjectRef(pawn, TEXT("BP_Components_PlayerDamage"));
    if (!Usable(damage)) return false;
    auto* fatal = CastField<FStructProperty>(DragonWilds::PropertyHelper::GetPropertyByName(
        damage->GetClassPrivate(), TEXT("FatalDamageInfo")));
    if (!fatal || !fatal->GetStruct()) return false;
    auto* flag = CastField<FBoolProperty>(DragonWilds::PropertyHelper::GetPropertyByName(
        fatal->GetStruct().Get(), TEXT("bIsSet")));
    return flag && flag->GetPropertyValueInContainer(fatal->ContainerPtrToValuePtr<void>(damage));
}

// Collect only transitions from existing local observations. No new hooks,
// traces or world scans. An unavailable observation is not a false ready bit.
inline EntryGround::BorderTrace g_borderTrace;
inline std::atomic<uint64_t> g_lastPartitionDiagMs{0};

struct StuckCellPendingSpawn {
    WeakObjectHandle cell;
    int count = 0;
    uint64_t firstKey = 0;
    uint64_t firstSeenMs = 0;
};
inline std::vector<StuckCellPendingSpawn> g_stuckPendingSpawns;

inline void ObserveStuckCellPendingSpawn(UObject* cell, int count, uint64_t firstKey, uint64_t now) noexcept {
    std::erase_if(g_stuckPendingSpawns, [](const StuckCellPendingSpawn& e) { return !Usable(e.cell.Get()); });
    for (auto& e : g_stuckPendingSpawns) {
        if (e.cell.Get() == cell) {
            if (e.count != count || e.firstKey != firstKey) {
                e.count = count;
                e.firstKey = firstKey;
                e.firstSeenMs = now;
            }
            return;
        }
    }
    g_stuckPendingSpawns.push_back({WeakObject(cell), count, firstKey, now});
}

// Heals a permanent Dominion deadlock where a global CellBuildingManager evicts a spatial cell's
// SpawnService callbacks (SpawnService::EnqueueSpawn deduplicates by PieceID across all cells),
// leaving PieceIDToPendingSpawn permanently non-empty and re-freezing the player on every border crossing.
// Only clears entries on a spatial cell whose (count, firstKey) has been 100% unchanged for >= 400 ms
// while World Partition, StreamingLevels, SPUD, Landscape async tasks, and all PieceIDToPendingLoad are idle.
inline void HealOrphanedCellPendingSpawns(UObject* pawn, UWorld* world, uint64_t now) noexcept {
    if (!Usable(pawn) || !Usable(world) || Storefront::IsDedicatedServer()) return;
    try {
        namespace Contract = DragonWilds::ReflectedContract;
        // Gate 1: WorldPartition streaming complete and zero pending StreamingLevels
        bool wpComplete = false;
        if (auto* aware = AH::GetObjectRef(pawn, TEXT("WorldPartitionAwareComponent")); Usable(aware)) {
            if (auto* wpSub = AH::GetObjectRef(aware, TEXT("WorldPartitionSubsystem")); Usable(wpSub)) {
                if (auto* fn = wpSub->GetFunctionByNameInChain(TEXT("IsAllStreamingCompleted"))) {
                    AH::FunctionCall call(wpSub, fn);
                    call.Invoke();
                    wpComplete = call.Result<bool>();
                }
            }
        }
        if (!wpComplete) return;
        if (auto* slProp = CastField<FArrayProperty>(world->GetClassPrivate()->GetPropertyByNameInChain(TEXT("StreamingLevels")));
            slProp && Contract::Fits(slProp, world->GetClassPrivate()->GetPropertiesSize())) {
            if (auto* inner = CastField<FObjectProperty>(slProp->GetInner()); inner && inner->GetElementSize() == sizeof(UObject*)) {
                FScriptArrayHelper arr(slProp, slProp->ContainerPtrToValuePtr<void>(world));
                for (int i = 0; i < arr.Num() && i < 4096; ++i) {
                    auto* st = inner->GetObjectPropertyValue(arr.GetRawPtr(i));
                    if (!Usable(st)) continue;
                    const bool wantLoad = ReadBool(st, TEXT("bShouldBeLoaded"), false);
                    const bool wantVis = ReadBool(st, TEXT("bShouldBeVisible"), false);
                    auto* lvl = AH::GetObjectRef(st, TEXT("LoadedLevel"));
                    const bool isVis = Usable(lvl) && ReadBool(lvl, TEXT("bIsVisible"), false);
                    if ((wantLoad && !Usable(lvl)) || (wantVis && !isVis)) return;
                }
            }
        }
        // Gate 2: SPUD idle and all monitored streaming levels restored
        if (auto* lib = FindObj(TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"))) {
            if (auto* spudClass = AH::ResolveClass(TEXT("/Script/SPUD.SpudSubsystem"))) {
                AH::FunctionCall get(lib, TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetGameInstanceSubsystem"));
                get.Arg(TEXT("ContextObject"), pawn).Arg(TEXT("Class"), spudClass).Invoke();
                if (auto* spud = get.Result<UObject*>(); Usable(spud)) {
                    if (ReadBool(spud, TEXT("IsRestoringState"), false)) return;
                    if (auto* mapProp = CastField<FMapProperty>(spud->GetClassPrivate()->GetPropertyByNameInChain(TEXT("MonitoredStreamingLevels")));
                        mapProp && Contract::Fits(mapProp, spud->GetClassPrivate()->GetPropertiesSize())) {
                        auto* valProp = CastField<FObjectPropertyBase>(mapProp->GetValueProp());
                        if (valProp) {
                            bool anyUnrestored = false;
                            UECustom::FScriptMapHelper helper(mapProp, mapProp->ContainerPtrToValuePtr<void>(spud));
                            helper.ForEachPair([&](void*, void* vPtr) {
                                if (anyUnrestored) return;
                                auto* wrap = valProp->GetObjectPropertyValue(vPtr);
                                if (!Usable(wrap)) { anyUnrestored = true; return; }
                                auto* wc = wrap->GetClassPrivate();
                                if (auto* lsProp = wc->GetPropertyByNameInChain(TEXT("LevelStreaming"))) {
                                    const int off = lsProp->GetOffset_Internal() + static_cast<int>(sizeof(UObject*));
                                    if (wc->GetPropertiesSize() >= off + 1
                                        && *(reinterpret_cast<const uint8_t*>(wrap) + off) == 0) {
                                        anyUnrestored = true;
                                    }
                                }
                            });
                            if (anyUnrestored) return;
                        }
                    }
                }
            }
        }
        // Gate 3: Inspect all CellBuildingManagers in this world
        auto* cellClass = AH::ResolveClass(TEXT("/Script/Dominion.CellBuildingManager"));
        if (!cellClass) return;
        TArray<UObject*> cells;
        UECustom::UObjectGlobals::GetObjectsOfClass(cellClass, cells, true);
        struct Candidate { UObject* cell; UObject* arc; FMapProperty* spawnProp; int count; uint64_t firstKey; };
        std::vector<Candidate> candidates;
        bool globalCellDrained = false;
        for (auto* c : cells) {
            if (!Usable(c) || c->GetWorld() != world) continue;
            bool begun = true;
            try {
                AH::FunctionCall bp(c, TEXT("/Script/Engine.Actor:HasActorBegunPlay"));
                bp.Invoke();
                begun = bp.Result<bool>();
            } catch (...) {}
            if (!begun) return;
            const bool isGlobal = ReadBool(c, TEXT("bIsGlobal"), false);
            auto* arc = AH::GetObjectRef(c, TEXT("ActorRepresentationComponent"));
            if (!Usable(arc)) continue;
            int pLoad = 0, pSpawn = 0;
            uint64_t firstKey = 0;
            FMapProperty* spawnProp = nullptr;
            if (auto* mp = CastField<FMapProperty>(arc->GetClassPrivate()->GetPropertyByNameInChain(TEXT("PieceIDToPendingLoad")));
                mp && Contract::Fits(mp, arc->GetClassPrivate()->GetPropertiesSize())) {
                UECustom::FScriptMapHelper h(mp, mp->ContainerPtrToValuePtr<void>(arc));
                h.ForEachPair([&](void*, void*) { ++pLoad; });
            }
            if (pLoad > 0) return; // Active async piece loading still in progress
            if (auto* mp = CastField<FMapProperty>(arc->GetClassPrivate()->GetPropertyByNameInChain(TEXT("PieceIDToPendingSpawn")));
                mp && Contract::Fits(mp, arc->GetClassPrivate()->GetPropertiesSize())) {
                spawnProp = mp;
                auto* kp = CastField<FNumericProperty>(mp->GetKeyProp());
                UECustom::FScriptMapHelper h(mp, mp->ContainerPtrToValuePtr<void>(arc));
                h.ForEachPair([&](void* kPtr, void*) {
                    ++pSpawn;
                    if (pSpawn == 1 && kp) firstKey = kp->GetUnsignedIntPropertyValue(kPtr);
                });
            }
            if (isGlobal) {
                if (pSpawn == 0) globalCellDrained = true;
            } else if (pSpawn > 0 && spawnProp) {
                candidates.push_back({c, arc, spawnProp, pSpawn, firstKey});
            }
        }
        if (candidates.empty()) return;
        for (const auto& cand : candidates) {
            ObserveStuckCellPendingSpawn(cand.cell, cand.count, cand.firstKey, now);
            uint64_t stuckMs = 0;
            for (const auto& e : g_stuckPendingSpawns) {
                if (e.cell.Get() == cand.cell && e.count == cand.count && e.firstKey == cand.firstKey) {
                    stuckMs = now >= e.firstSeenMs ? (now - e.firstSeenMs) : 0;
                    break;
                }
            }
            if (stuckMs < 400) continue;
            UECustom::FScriptMapHelper helper(cand.spawnProp, cand.spawnProp->ContainerPtrToValuePtr<void>(cand.arc));
            helper.Empty();
            const auto cloc = AH::GetActorLocation(static_cast<AActor*>(cand.cell));
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][CELL-DEADLOCK-HEALED] cell='{}'@({:.0f},{:.0f}) cleared_orphaned_spawn={} first_id={} stuck_ms={} global_cell_drained={}\n"),
                cand.cell->GetName(), cloc.X(), cloc.Y(), cand.count, cand.firstKey, stuckMs, globalCellDrained ? 1 : 0);
            std::erase_if(g_stuckPendingSpawns, [&](const StuckCellPendingSpawn& e) { return e.cell.Get() == cand.cell; });
        }
    } catch (...) {}
}

inline std::string ReadStreamingPackageName(UObject* stream) noexcept {
    if (!Usable(stream)) return {};
    try {
        auto* cls = stream->GetClassPrivate();
        if (auto* pkg = CastField<FNameProperty>(cls->GetPropertyByNameInChain(TEXT("PackageNameToLoad")));
            pkg && DragonWilds::ReflectedContract::Fits(pkg, cls->GetPropertiesSize()) && pkg->GetElementSize() == sizeof(FName)) {
            auto name = RC::to_string(pkg->ContainerPtrToValuePtr<FName>(stream)->ToString());
            if (!name.empty() && name != "None") return name;
        }
        if (auto* fn = stream->GetFunctionByNameInChain(TEXT("GetWorldAssetPackageFName"))) {
            AH::FunctionCall getPkg(stream, fn);
            getPkg.Invoke();
            return RC::to_string(getPkg.Result<FName>().ToString());
        }
    } catch (...) {}
    return {};
}

// Read-only diagnostic for all 4 native gates of UWorldPartitionAwareComponent::CheckLocalCells
// (WorldPartition streaming, SPUD MonitoredStreamingLevels, BuildingSubsystem/CellBuildingManager,
// and LandscapeProxy async tasks). Runs only when partition_wait is already logged (throttled).
inline void LogPartitionBlocker(UObject* pawn, UWorld* world, uint64_t now) noexcept {
    if (!Usable(pawn) || !Usable(world) || Storefront::IsDedicatedServer()) return;
    const uint64_t prev = g_lastPartitionDiagMs.load(std::memory_order_relaxed);
    if (prev && now - prev < 2000) return;
    g_lastPartitionDiagMs.store(now, std::memory_order_relaxed);
    try {
        namespace Contract = DragonWilds::ReflectedContract;
        // Gate 1: WorldPartition streaming + StreamingLevels
        int wpAllComplete = -1;
        if (auto* aware = AH::GetObjectRef(pawn, TEXT("WorldPartitionAwareComponent")); Usable(aware)) {
            if (auto* wpSub = AH::GetObjectRef(aware, TEXT("WorldPartitionSubsystem")); Usable(wpSub)) {
                if (auto* fn = wpSub->GetFunctionByNameInChain(TEXT("IsAllStreamingCompleted"))) {
                    AH::FunctionCall call(wpSub, fn);
                    call.Invoke();
                    wpAllComplete = call.Result<bool>() ? 1 : 0;
                }
            }
        }
        int slTotal = 0, slPending = 0;
        std::string slPendingNames;
        if (auto* slProp = CastField<FArrayProperty>(world->GetClassPrivate()->GetPropertyByNameInChain(TEXT("StreamingLevels")));
            slProp && Contract::Fits(slProp, world->GetClassPrivate()->GetPropertiesSize())) {
            if (auto* inner = CastField<FObjectProperty>(slProp->GetInner()); inner && inner->GetElementSize() == sizeof(UObject*)) {
                FScriptArrayHelper arr(slProp, slProp->ContainerPtrToValuePtr<void>(world));
                slTotal = arr.Num();
                for (int i = 0; i < slTotal && i < 4096; ++i) {
                    auto* st = inner->GetObjectPropertyValue(arr.GetRawPtr(i));
                    if (!Usable(st)) continue;
                    const bool wantLoad = ReadBool(st, TEXT("bShouldBeLoaded"), false);
                    const bool wantVis = ReadBool(st, TEXT("bShouldBeVisible"), false);
                    auto* lvl = AH::GetObjectRef(st, TEXT("LoadedLevel"));
                    const bool isVis = Usable(lvl) && ReadBool(lvl, TEXT("bIsVisible"), false);
                    if ((wantLoad && !Usable(lvl)) || (wantVis && !isVis)) {
                        ++slPending;
                        if (slPending <= 5) {
                            auto pn = ReadStreamingPackageName(st);
                            if (!slPendingNames.empty()) slPendingNames += ", ";
                            slPendingNames += pn + "(lvl=" + (Usable(lvl) ? "1" : "0") + ",vis=" + (isVis ? "1" : "0") + ")";
                        }
                    }
                }
            }
        }

        // Gate 2: SPUD MonitoredStreamingLevels
        int spudRestoring = -1, spudTotal = 0, spudUnrestored = 0, spudWrapSize = -1;
        std::string spudUnrestoredNames;
        if (auto* lib = FindObj(TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"))) {
            if (auto* spudClass = AH::ResolveClass(TEXT("/Script/SPUD.SpudSubsystem"))) {
                AH::FunctionCall get(lib, TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetGameInstanceSubsystem"));
                get.Arg(TEXT("ContextObject"), pawn).Arg(TEXT("Class"), spudClass).Invoke();
                if (auto* spud = get.Result<UObject*>(); Usable(spud)) {
                    spudRestoring = ReadBool(spud, TEXT("IsRestoringState"), false) ? 1 : 0;
                    if (auto* mapProp = CastField<FMapProperty>(spud->GetClassPrivate()->GetPropertyByNameInChain(TEXT("MonitoredStreamingLevels")));
                        mapProp && Contract::Fits(mapProp, spud->GetClassPrivate()->GetPropertiesSize())) {
                        auto* keyProp = CastField<FObjectPropertyBase>(mapProp->GetKeyProp());
                        auto* valProp = CastField<FObjectPropertyBase>(mapProp->GetValueProp());
                        if (keyProp && valProp) {
                            UECustom::FScriptMapHelper helper(mapProp, mapProp->ContainerPtrToValuePtr<void>(spud));
                            helper.ForEachPair([&](void* kPtr, void* vPtr) {
                                ++spudTotal;
                                auto* ls = keyProp->GetObjectPropertyValue(kPtr);
                                auto* wrap = valProp->GetObjectPropertyValue(vPtr);
                                bool restored = true;
                                if (!Usable(wrap)) {
                                    restored = false;
                                } else {
                                    auto* wc = wrap->GetClassPrivate();
                                    spudWrapSize = wc->GetPropertiesSize();
                                    if (auto* lsProp = wc->GetPropertyByNameInChain(TEXT("LevelStreaming"))) {
                                        const int off = lsProp->GetOffset_Internal() + static_cast<int>(sizeof(UObject*));
                                        if (spudWrapSize >= off + 1) {
                                            restored = (*(reinterpret_cast<const uint8_t*>(wrap) + off) != 0);
                                        }
                                    }
                                }
                                if (!restored) {
                                    ++spudUnrestored;
                                    if (spudUnrestored <= 6) {
                                        auto pn = ReadStreamingPackageName(ls);
                                        auto* lvl = Usable(ls) ? AH::GetObjectRef(ls, TEXT("LoadedLevel")) : nullptr;
                                        const bool vis = Usable(lvl) && ReadBool(lvl, TEXT("bIsVisible"), false);
                                        if (!spudUnrestoredNames.empty()) spudUnrestoredNames += ", ";
                                        spudUnrestoredNames += (pn.empty() ? std::string("<unnamed>") : pn)
                                            + "(lvl=" + (Usable(lvl) ? "1" : "0") + ",vis=" + (vis ? "1" : "0") + ")";
                                    }
                                }
                            });
                        }
                    }
                }
            }
        }

        // Gate 3: BuildingSubsystem / GlobalBuildingManager / CellBuildingManager
        int bldgCells = 0, bldgNotBegun = 0, bldgPendingLoad = 0, bldgPendingSpawn = 0, gbmRepActive = -1;
        std::string bldgDetail;
        if (auto* lib = FindObj(TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"))) {
            if (auto* bsubClass = AH::ResolveClass(TEXT("/Script/Dominion.BuildingSubsystem"))) {
                AH::FunctionCall get(lib, TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetWorldSubsystem"));
                get.Arg(TEXT("ContextObject"), pawn).Arg(TEXT("Class"), bsubClass).Invoke();
                if (auto* bsub = get.Result<UObject*>(); Usable(bsub)) {
                    if (auto* gbm = AH::GetObjectRef(bsub, TEXT("GlobalBuildingManager")); Usable(gbm)) {
                        if (auto* rep = AH::GetObjectRef(gbm, TEXT("ReplicationComponent")); Usable(rep)) {
                            try {
                                AH::FunctionCall active(rep, TEXT("/Script/Engine.ActorComponent:IsActive"));
                                active.Invoke();
                                gbmRepActive = active.Result<bool>() ? 1 : 0;
                            } catch (...) {}
                        }
                    }
                }
            }
        }
        if (auto* cellClass = AH::ResolveClass(TEXT("/Script/Dominion.CellBuildingManager"))) {
            TArray<UObject*> cells;
            UECustom::UObjectGlobals::GetObjectsOfClass(cellClass, cells, true);
            for (auto* c : cells) {
                if (!Usable(c) || c->GetWorld() != world) continue;
                ++bldgCells;
                bool begun = true;
                try {
                    AH::FunctionCall bp(c, TEXT("/Script/Engine.Actor:HasActorBegunPlay"));
                    bp.Invoke();
                    begun = bp.Result<bool>();
                } catch (...) {}
                if (!begun) ++bldgNotBegun;
                int pLoad = 0, pSpawn = 0;
                uint64_t firstSpawnKey = 0;
                std::string pIds;
                const bool isGlobal = ReadBool(c, TEXT("bIsGlobal"), false);
                if (auto* arc = AH::GetObjectRef(c, TEXT("ActorRepresentationComponent")); Usable(arc)) {
                    auto countMap = [&](const TCHAR* propName, int& outCount, bool collectIds, bool trackFirst) {
                        if (auto* mp = CastField<FMapProperty>(arc->GetClassPrivate()->GetPropertyByNameInChain(propName));
                            mp && Contract::Fits(mp, arc->GetClassPrivate()->GetPropertiesSize())) {
                            auto* kp = CastField<FNumericProperty>(mp->GetKeyProp());
                            UECustom::FScriptMapHelper h(mp, mp->ContainerPtrToValuePtr<void>(arc));
                            h.ForEachPair([&](void* kPtr, void*) {
                                ++outCount;
                                if (trackFirst && outCount == 1 && kp)
                                    firstSpawnKey = kp->GetUnsignedIntPropertyValue(kPtr);
                                if (collectIds && kp && outCount <= 6) {
                                    if (!pIds.empty()) pIds += ",";
                                    pIds += std::to_string(kp->GetUnsignedIntPropertyValue(kPtr));
                                }
                            });
                        }
                    };
                    countMap(TEXT("PieceIDToPendingLoad"), pLoad, true, false);
                    countMap(TEXT("PieceIDToPendingSpawn"), pSpawn, true, true);
                }
                if (!isGlobal && begun && pLoad == 0 && pSpawn > 0) {
                    ObserveStuckCellPendingSpawn(c, pSpawn, firstSpawnKey, now);
                }
                bldgPendingLoad += pLoad;
                bldgPendingSpawn += pSpawn;
                if (!begun || pLoad > 0 || pSpawn > 0) {
                    const auto cloc = AH::GetActorLocation(static_cast<AActor*>(c));
                    if (!bldgDetail.empty()) bldgDetail += "; ";
                    bldgDetail += RC::to_string(c->GetName()) + "@(" + std::to_string(static_cast<int>(cloc.X())) + ","
                        + std::to_string(static_cast<int>(cloc.Y())) + ")[g=" + (isGlobal ? "1" : "0")
                        + ",begun=" + (begun ? "1" : "0")
                        + ",load=" + std::to_string(pLoad) + ",spawn=" + std::to_string(pSpawn)
                        + (pIds.empty() ? "" : (",ids=" + pIds)) + "]";
                }
            }
        }

        // Gate 4: LandscapeProxy async tasks (+0x558) & component mismatch
        int lsTotal = 0, lsAsyncBusy = 0, lsColMismatch = 0, lsPropSize = -1;
        std::string lsDetail;
        if (auto* lsClass = AH::ResolveClass(TEXT("/Script/Landscape.LandscapeProxy"))) {
            TArray<UObject*> proxies;
            UECustom::UObjectGlobals::GetObjectsOfClass(lsClass, proxies, true);
            for (auto* p : proxies) {
                if (!Usable(p) || p->GetWorld() != world) continue;
                ++lsTotal;
                const int sz = p->GetClassPrivate()->GetPropertiesSize();
                if (lsPropSize < 0) lsPropSize = sz;
                int32_t asyncNum = 0;
                if (sz >= 0x560) {
                    asyncNum = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(p) + 0x558);
                    if (asyncNum != 0) ++lsAsyncBusy;
                }
                int lcNum = -1, ccNum = -1;
                if (auto* lcProp = CastField<FArrayProperty>(p->GetClassPrivate()->GetPropertyByNameInChain(TEXT("LandscapeComponents")));
                    lcProp && Contract::Fits(lcProp, sz)) {
                    lcNum = FScriptArrayHelper(lcProp, lcProp->ContainerPtrToValuePtr<void>(p)).Num();
                }
                if (auto* ccProp = CastField<FArrayProperty>(p->GetClassPrivate()->GetPropertyByNameInChain(TEXT("CollisionComponents")));
                    ccProp && Contract::Fits(ccProp, sz)) {
                    ccNum = FScriptArrayHelper(ccProp, ccProp->ContainerPtrToValuePtr<void>(p)).Num();
                }
                if (lcNum >= 0 && ccNum >= 0 && lcNum != ccNum) ++lsColMismatch;
                if (asyncNum != 0 || (lcNum >= 0 && ccNum >= 0 && lcNum != ccNum)) {
                    if (lsDetail.size() < 260) {
                        if (!lsDetail.empty()) lsDetail += "; ";
                        lsDetail += RC::to_string(p->GetName()) + "(async=" + std::to_string(asyncNum)
                            + ",lc=" + std::to_string(lcNum) + ",cc=" + std::to_string(ccNum) + ")";
                    }
                }
            }
        }

        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][PARTITION-DIAG] wp_complete={} sl={}/{} spud_restoring={} spud_mon={}/{} wrap_sz={} gbm_rep={} bldg_cells={} not_begun={} pend_load={} pend_spawn={} ls={} ls_async={} ls_col_mis={} ls_sz={}\n"),
            wpAllComplete, slPending, slTotal, spudRestoring, spudUnrestored, spudTotal, spudWrapSize,
            gbmRepActive, bldgCells, bldgNotBegun, bldgPendingLoad, bldgPendingSpawn,
            lsTotal, lsAsyncBusy, lsColMismatch, lsPropSize);
        if (!slPendingNames.empty() || !spudUnrestoredNames.empty() || !bldgDetail.empty() || !lsDetail.empty()) {
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][PARTITION-DIAG-DETAIL] sl=[{}] spud=[{}] bldg=[{}] ls=[{}]\n"),
                PS::ToWideSafe(slPendingNames), PS::ToWideSafe(spudUnrestoredNames),
                PS::ToWideSafe(bldgDetail), PS::ToWideSafe(lsDetail));
        }
    } catch (...) {}
}

inline void TraceBorder(UObject* pawn, uint64_t now, EntryGround::Block reason,
                        const std::string& input, int ready = -1, int frozen = -1) noexcept {
    if (!now || !g_borderTrace.Record(now,reason)) return;
    try {
        auto* component = AH::GetObjectRef(pawn,TEXT("WorldPartitionAwareComponent"));
        double timeout = -1;
        int restored = -1;
        if (Usable(component)) {
            if (auto* prop = CastField<FNumericProperty>(DragonWilds::PropertyHelper::GetPropertyByName(
                    component->GetClassPrivate(),TEXT("TeleportQueryTimeout")));
                    prop && prop->GetArrayDim()==1 && prop->IsFloatingPoint())
                timeout = prop->GetFloatingPointPropertyValue(prop->ContainerPtrToValuePtr<void>(component));
            const auto check = TEXT("bCheckForRestoredCells");
            if (CastField<FBoolProperty>(DragonWilds::PropertyHelper::GetPropertyByName(component->GetClassPrivate(),check)))
                restored = ReadBool(component,check) ? 1 : 0;
        }
        const auto loc = AH::GetActorLocation(static_cast<AActor*>(pawn));
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][BORDER] elapsed_ms={} reason={} input={} player_ready={} frozen={} world_loaded={} pos=({:.0f},{:.0f},{:.0f}) restored_check={} query_timeout={}\n"),
            now-g_borderTrace.since, PS::ToWideSafe(EntryGround::BlockName(reason)), PS::ToWideSafe(input),
            ready, frozen, ReadBool(pawn,TEXT("bWorldLoadedAroundCharacter"),false),
            loc.X(),loc.Y(),loc.Z(),restored,timeout);
        if (reason == EntryGround::Block::Partition) {
            LogPartitionBlocker(pawn, pawn->GetWorld(), now);
        }
    } catch (...) {}
}

inline std::optional<Readiness> ObservePlayer(UObject* controller, UObject* pawn, UWorld* world, bool local,
                                               uint64_t traceNow = 0) noexcept {
    try {
        if (!Usable(controller) || !Usable(pawn) || !IsGameplayWorld(world) || !pawn->IsA<AActor>() ||
            controller->GetWorld() != world || pawn->GetWorld() != world ||
            AH::GetObjectRef(controller, TEXT("Pawn")) != pawn ||
            AH::GetObjectRef(pawn, TEXT("Controller")) != controller ||
            !Usable(AH::GetObjectRef(controller, TEXT("PlayerState")))) return {};
        if ((local && !IsLocalGameplayController(controller)) || FatalDamagePending(pawn)) return {};
        const auto input = ToLower(ReadInputModeTag(controller));
        const bool missing = input.empty() || input == "none";
        const bool ui = !missing && (IsLegitimateUiInputMode(input) ||
            (!IsGameplayInputMode(input) && input.find("narrativeintro") == std::string::npos));
        if (ui && !traceNow) return {};
        auto* movement = AH::GetObjectRef(pawn, TEXT("CharacterMovement"));
        const auto mode = ReadMovementMode(movement);
        using EntryGround::Block;
        if (mode != 0) {
            if (traceNow) g_borderTrace.Record(traceNow,Block::None);
            traceNow = 0;
        }
        if (ui) {
            if (traceNow) TraceBorder(pawn,traceNow,Block::Input,input);
            return {};
        }
        if (mode != 0 && mode != 1 && mode != 2) return {};
        auto* frozen = movement->GetFunctionByNameInChain(TEXT("IsCharacterFrozen"));
        auto* teleporting = pawn->GetFunctionByNameInChain(TEXT("IsTeleporting"));
        const auto player = IsPlayerReady(controller);
        auto* loaded = CastField<FBoolProperty>(DragonWilds::PropertyHelper::GetPropertyByName(
            pawn->GetClassPrivate(), TEXT("bWorldLoadedAroundCharacter")));
        if (!player || !frozen || !teleporting || !loaded || loaded->GetArrayDim() != 1) {
            if (traceNow) TraceBorder(pawn,traceNow,Block::Unavailable,input);
            return {};
        }
        AH::FunctionCall travel(pawn, teleporting);
        travel.Invoke();
        if (travel.Result<bool>()) {
            if (traceNow) TraceBorder(pawn,traceNow,Block::Travel,input,*player);
            return {};
        }
        AH::FunctionCall freezeQuery(movement, frozen);
        freezeQuery.Invoke();
        const Readiness state{*player, loaded->GetPropertyValueInContainer(pawn), freezeQuery.Result<bool>(),
                              mode == 0, local && missing, IsGameplayInputMode(input)};
        if (traceNow) TraceBorder(pawn,traceNow,state.PartitionWait() ? Block::Partition :
            (!state.player ? Block::Player : Block::Movement),input,state.player,state.frozen);
        return state;
    } catch (...) { return {}; }
}

inline std::optional<EntryGround::Sample> ProbeGroundBelowPawn(UObject* pawn, UWorld* world, double drop = EntryGround::MaxDrop,
                                                        double lift = 10.0, UObject** component = nullptr,
                                                        bool centreOnly = false, double* outRadius = nullptr) noexcept {
    if (component) *component=nullptr;
    if (outRadius) *outRadius=0.0;
    try {
        auto* capsule = AH::GetObjectRef(pawn, TEXT("CapsuleComponent"));
        if (!Usable(capsule)) return {};
        AH::FunctionCall hh(capsule, TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
        hh.Invoke();
        const double h = hh.Result<float>();
        AH::FunctionCall rr(capsule, TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleRadius"));
        rr.Invoke();
        const double actualRadius = rr.Result<float>();
        if (!(h >= 10 && h <= 500 && actualRadius >= 1 && actualRadius <= h)) return {};
        if (outRadius) *outRadius = actualRadius;
        const double radius = centreOnly ? (std::min)(actualRadius,2.0) : actualRadius;

        auto* actor = static_cast<AActor*>(pawn);
        const auto loc = AH::GetActorLocation(actor);
        if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return {};
        const FVector start(loc.X(), loc.Y(), loc.Z() + lift);
        const FVector end(loc.X(), loc.Y(), loc.Z() - drop);
        FVector hit{}, normal{};
        bool penetrating = true;
        if (!UECustom::UKismetSystemLibrary::SweepPlayerFloor(
                world, start, end, {actor}, radius, h, hit, normal, penetrating, component)) return {};
        // On slopes the contact point is above the bottom of the capsule hemisphere.
        const double floor = hit.Z() - radius * (1.0 - normal.Z());
        return EntryGround::Sample{loc.X(), loc.Y(), loc.Z() - h, floor, normal.Z(), penetrating};
    } catch (...) { return {}; }
}

// A full capsule at the saved pose can start inside nearby props. Query
// the same cooked surface as map travel, then check its Pawn response.
// Require a real blocker in this world directly underneath the player.
inline std::optional<EntryGround::Sample> ProbeIslandFloor(UObject* pawn, UWorld* world,
                                                           UObject** surface = nullptr) noexcept {
    try {
        auto* capsule = AH::GetObjectRef(pawn,TEXT("CapsuleComponent"));
        if (!Usable(capsule)) return {};
        AH::FunctionCall half(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
        half.Invoke();
        const double h = half.Result<float>();
        if (!(h >= 10 && h <= 500)) return {};
        auto* actor = static_cast<AActor*>(pawn);
        const auto p = AH::GetActorLocation(actor);
        const double feet = p.Z()-h;
        FVector hit{}, normal{};
        bool penetrating = true;
        UObject* component = nullptr;
        std::string error;
        if (!UECustom::UKismetSystemLibrary::LineTraceGround(world,p,
                FVector(p.X(),p.Y(),feet-CustomEntry::LandingDrop),{actor},hit,error,
                &component,true,&normal,&penetrating) || !Usable(component) || component->GetWorld()!=world) return {};
        const auto pawnResponse = DragonWilds::NpcCollision::PawnResponse(true);
        AH::FunctionCall response(component,TEXT("/Script/Engine.PrimitiveComponent:GetCollisionResponseToChannel"));
        response.Arg(TEXT("Channel"),pawnResponse.Channel).Invoke();
        if (response.Result<uint8_t>() != pawnResponse.NewResponse) return {};
        if (surface) *surface = component;
        return EntryGround::Sample{p.X(),p.Y(),feet,hit.Z(),normal.Z(),penetrating};
    } catch (...) { return {}; }
}

// Ask the movement component for a fresh floor using the character's own
// collision channel, edge tolerance and walkability rules. Never use CurrentFloor
// from a previous level or move the real capsule to make the query.
inline std::optional<EntryGround::Sample> ProbeWalkingFloor(UObject* actor,UObject* move,
                                                          const FVector& loc, double lift=CustomEntry::LandingRise,
                                                          UObject** floorComponent=nullptr) noexcept {
    if (floorComponent) *floorComponent=nullptr;
    namespace Contract = DragonWilds::ReflectedContract;
    try {
        auto* capsule=AH::GetObjectRef(actor,TEXT("CapsuleComponent"));
        if (!Usable(capsule) || AH::GetObjectRef(move,TEXT("UpdatedComponent"))!=capsule) return {};
        auto* fn=move->GetFunctionByNameInChain(TEXT("K2_FindFloor"));
        if (!fn || fn->GetPathName()!=TEXT("/Script/Engine.CharacterMovementComponent:K2_FindFloor") ||
            fn->GetParmsSize()>1024 || Contract::Count(fn)!=2) return {};
        auto* pos=CastField<FStructProperty>(fn->FindProperty(FName(TEXT("CapsuleLocation"),FNAME_Find)));
        auto* result=CastField<FStructProperty>(fn->FindProperty(FName(TEXT("FloorResult"),FNAME_Find)));
        if (!Contract::Input(pos,fn) || !pos->GetStruct() || pos->GetSize()!=sizeof(FVector) ||
            pos->GetStruct()->GetFName()!=FName(TEXT("Vector"),FNAME_Find) ||
            !Contract::Fits(result,fn->GetParmsSize()) || !result->HasAnyPropertyFlags(CPF_OutParm) ||
            !result->GetStruct() || result->GetStruct()->GetFName()!=FName(TEXT("FindFloorResult"),FNAME_Find)) return {};
        auto* type=result->GetStruct().Get();
        auto* block=CastField<FBoolProperty>(type->FindProperty(FName(TEXT("bBlockingHit"),FNAME_Find)));
        auto* walk=CastField<FBoolProperty>(type->FindProperty(FName(TEXT("bWalkableFloor"),FNAME_Find)));
        auto* line=CastField<FBoolProperty>(type->FindProperty(FName(TEXT("bLineTrace"),FNAME_Find)));
        auto* hit=CastField<FStructProperty>(type->FindProperty(FName(TEXT("HitResult"),FNAME_Find)));
        const auto size=result->GetSize();
        if (!Contract::Fits(block,size) || !Contract::Fits(walk,size) || !Contract::Fits(line,size) ||
            !Contract::Fits(hit,size) || !hit->GetStruct()) return {};
        auto* overlap=CastField<FBoolProperty>(hit->GetStruct()->FindProperty(FName(TEXT("bStartPenetrating"),FNAME_Find)));
        auto* normal=CastField<FStructProperty>(hit->GetStruct()->FindProperty(FName(TEXT("ImpactNormal"),FNAME_Find)));
        if (!Contract::Fits(overlap,hit->GetSize()) || !Contract::Fits(normal,hit->GetSize()) ||
            normal->GetSize()!=sizeof(FVector)) return {};
        AH::FunctionCall half(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
        half.Invoke();
        const double h=half.Result<float>();
        if (!(h>=10 && h<=500)) return {};
        alignas(16) std::array<uint8_t,1024> frame{};
        const FVector start(loc.X(),loc.Y(),loc.Z()+lift);
        std::memcpy(pos->ContainerPtrToValuePtr<void>(frame.data()),&start,sizeof(start));
        result->InitializeValue_InContainer(frame.data());
        struct Cleanup {
            FStructProperty* property;
            void* buffer;
            ~Cleanup(){ property->DestroyValue_InContainer(buffer); }
        } cleanup{result,frame.data()};
        move->ProcessEvent(fn,frame.data());
        auto* floor=result->ContainerPtrToValuePtr<void>(frame.data());
        auto* contact=hit->ContainerPtrToValuePtr<void>(floor);
        auto* dist=CastField<FFloatProperty>(type->FindProperty(FName(
            line->GetPropertyValueInContainer(floor)?TEXT("LineDist"):TEXT("FloorDist"),FNAME_Find)));
        if (!Contract::Fits(dist,size)) return {};
        if (floorComponent) {
            auto* component=CastField<FObjectPropertyBase>(
                hit->GetStruct()->FindProperty(FName(TEXT("Component"),FNAME_Find)));
            if (!Contract::Fits(component,hit->GetSize())) return {};
            *floorComponent=component->GetObjectPropertyValue(component->ContainerPtrToValuePtr<void>(contact));
        }
        return CustomEntry::WalkingFloor(loc.X(),loc.Y(),loc.Z()-h,
            dist->GetFloatingPointPropertyValue(dist->ContainerPtrToValuePtr<void>(floor)),
            normal->ContainerPtrToValuePtr<FVector>(contact)->Z(),
            block->GetPropertyValueInContainer(floor),walk->GetPropertyValueInContainer(floor),
            overlap->GetPropertyValueInContainer(contact),lift);
    } catch (...) { return {}; }
}

namespace LocalReady {
inline std::vector<std::string> LocalLevels(UObject* pawn, const std::string& path);
inline std::vector<std::string> LocalLevelsAt(const std::string& path, double x, double y, std::optional<double> z = {});
inline bool Visible(UWorld* world, std::vector<std::string> required, UObject* surface = nullptr);
inline bool LoadedFloor(UWorld* world, std::vector<std::string> required, UObject* surface);
}

// Transient per-pawn entry protection. Game thread only. No persistent
// world scan and no changes to gravity, damage, teleport or readiness flags.
struct CustomArrival {
    WeakObjectHandle controller, pawn, world, movement, locker;
    uint64_t armed = 0, next = 0, acquired = 0, teleportSeenAt = 0;
    CustomEntry::Support support{};
    bool reported = false, releasing = false, sawTeleport = false;
    CustomEntry::Support terrain{};
    CustomEntry::Support walking{};
    CustomEntry::Coverage coverage{};
    CustomEntry::StreamedSupport raised{};
    WeakObjectHandle floorComponent;
    uint64_t nextVisibility = 0;

    CustomEntry::SurfaceSupport contact{};
    WeakObjectHandle contactComponent;
    uint64_t nextContactVisibility=0;
    EntryGround::LocalSupport deepSupport{};
    WeakObjectHandle deepHit;
    uint64_t nextLocalVisibility=0, readbackAt=0;
    bool checkRelease=false;

    bool LocalVisible(uint64_t now,UWorld* level,UObject* actor,UObject* surface = nullptr) {
        if (now<nextLocalVisibility) return false;
        nextLocalVisibility=now+500;
        auto required=LocalReady::LocalLevels(actor,RC::to_string(level->GetPathName()));
        if (required.empty()) return false;
        if (surface && LocalReady::LoadedFloor(level,required,surface)) return true;
        return LocalReady::Visible(level,std::move(required));
    }

    // One observation after native movement has had time to resolve the overlap.
    // No locker survives into this phase. Never reacquire or change movement.
    void ReportRelease() const {
        auto* ctrl=controller.Get();
        auto* actor=pawn.Get();
        auto* level=static_cast<UWorld*>(world.Get());
        auto* move=movement.Get();
        if (!Usable(ctrl) || !Usable(actor) || !Usable(level) || !Usable(move) ||
            ctrl->GetWorld()!=level || actor->GetWorld()!=level ||
            AH::GetObjectRef(ctrl,TEXT("Pawn"))!=actor ||
            AH::GetObjectRef(actor,TEXT("Controller"))!=ctrl ||
            AH::GetObjectRef(actor,TEXT("CharacterMovement"))!=move ||
            !IsLocalGameplayController(ctrl)) return;
        const auto net=Network::Detect(ctrl);
        if (net.World!=level || !Network::HasLocalPresentation(net.Mode)) return;
        UObject* surface=nullptr;
        const auto floor=ProbeGroundBelowPawn(actor,level,EntryGround::MaxDrop,0.0,&surface);
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Saved floor readback mode={} hit={} same_component={} overlap={} gap_cm={}.\n"),
            ReadMovementMode(move),bool(floor),surface && surface==deepHit.Get(),
            floor && floor->penetrating,floor ? floor->feet-floor->floor : 0.0);
    }

    EntryGround::Gate platform{};
    CustomEntry::BuildingGrace buildingGrace{};
    uint64_t buildingDelayMs=0;
    static bool BuildingFloor(UObject* component,UWorld* level) {
        AH::FunctionCall owner(component,TEXT("/Script/Engine.ActorComponent:GetOwner"));
        owner.Invoke();
        auto* actor=owner.Result<UObject*>();
        auto* building=AH::ResolveClass(TEXT("/Script/Dominion.BaseBuildingActor"));
        return building && Usable(actor) && actor->GetWorld()==level && actor->IsA(building) &&
            !ReadBool(actor,TEXT("bIsPreview")) && !ReadBool(actor,TEXT("bIsGhosted")) &&
            !ReadBool(actor,TEXT("bIsBeingDestroyed"));
    }
    const TCHAR* surfaceWait=TEXT("unsampled");

    static bool UsableSurface(UObject* component,UWorld* level) {
        if (!Usable(component) || component->GetWorld()!=level) return false;
        AH::FunctionCall owner(component,TEXT("/Script/Engine.ActorComponent:GetOwner"));
        owner.Invoke();
        auto* actor=owner.Result<UObject*>();
        if (!Usable(actor) || actor->GetWorld()!=level ||
            ReadBool(actor,TEXT("bIsPreview")) || ReadBool(actor,TEXT("bIsGhosted"))) return false;
        AH::FunctionCall velocity(component,TEXT("/Script/Engine.SceneComponent:GetComponentVelocity"));
        velocity.Invoke();
        const auto v=velocity.Result<FVector>();
        return CustomEntry::StableMotion(v.X(),v.Y(),v.Z());
    }

    bool StableSurface(uint64_t now,UWorld* level,UObject* actor,const std::string& path,
                       bool loaded, const std::optional<EntryGround::Sample>& full, UObject* fullHit,
                       double radius = 0.0) noexcept {
        try {
            // The saved pose may overlap a surface or miss on the visibility
            // channel. Require two fresh, nonpenetrating Pawn contacts instead.
            const auto reset=[&](const TCHAR* reason) {
                surfaceWait=reason;
                contact={}; platform={}; contactComponent.Reset(); return false;
            };
            if (!full) return reset(TEXT("raised_miss"));
            if (full->penetrating) return reset(TEXT("raised_overlap"));
            const auto lift=CustomEntry::PlatformLift(*full);
            if (!lift) return reset(TEXT("rise_or_slope"));
            if (!Usable(fullHit)) return reset(TEXT("component"));
            if (!UsableSurface(fullHit,level)) return reset(TEXT("moving_or_invalid"));
            const bool same=contactComponent.Get()==fullHit;
            if (!same) {
                platform={};
                contactComponent.Assign(fullHit);
                if (contactComponent.Get()!=fullHit) return reset(TEXT("component_changed"));
            }
            UObject* centreHit=nullptr;
            const auto centre=CustomEntry::RaisedContact(*full)
                ? ProbeGroundBelowPawn(actor,level,0.0,CustomEntry::RetryLift,&centreHit,true)
                : std::optional<EntryGround::Sample>{};
            const bool paired=centre && centreHit==fullHit && CustomEntry::RaisedContact(*centre) &&
                EntryGround::SlopeConsistent(*centre,*full,radius,2.0);
            bool ready=false;
            if (paired) {
                platform={};
                ready=contact.Ready(now,true,true,contactComponent.Get()==fullHit,same,centre,full);
                surfaceWait=TEXT("centre_samples");
            } else {
                contact={};
                // A narrow sweep can miss a seam. Only use a fresh walkable
                // movement result on the very same stationary component.
                auto* move=movement.Get();
                if (!Usable(move) || contactComponent.Get()!=fullHit) return reset(TEXT("movement_changed"));
                UObject* walked=nullptr;
                const auto loc=AH::GetActorLocation(static_cast<AActor*>(actor));
                const auto floor=ProbeWalkingFloor(actor,move,loc,*lift,&walked);
                if (!floor) return reset(TEXT("walk_miss"));
                if (walked!=fullHit || contactComponent.Get()!=fullHit) return reset(TEXT("walk_component"));
                if (!CustomEntry::PlatformPair(*full,*floor)) return reset(TEXT("walk_disagreement"));
                ready=platform.Observe(now,floor,0,0,CustomEntry::RetryLift-1.0);
                surfaceWait=TEXT("walk_samples");
            }
            if (!ready) return false;
            // A placed structure has independent collision. Local terrain may
            // still be streaming well below it. Never release on time alone.
            if (contactComponent.Get()!=fullHit || !Usable(fullHit)) return reset(TEXT("component_changed"));
            if (loaded && buildingGrace.Allows(now,buildingDelayMs,ready,[&]{return BuildingFloor(fullHit,level);})) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Stable building floor after {} ms (world_ready_ms={}, grace_ms={}, probe={}). Releasing entry hold.\n"),
                    now-acquired,now-*buildingGrace.since,buildingDelayMs,paired ? TEXT("centre") : TEXT("walking"));
                return true;
            }
            surfaceWait=TEXT("level_visibility");
            if (now<nextContactVisibility) return false;
            nextContactVisibility=now+1000;
            // Require the region to be visible without requiring it to own the floor.
            if (!LocalReady::Visible(level,LocalReady::LocalLevels(actor,path)) ||
                contactComponent.Get()!=fullHit || !Usable(fullHit)) return false;
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Stable surface after {} ms (rise_cm={}, probe={}). Releasing entry hold.\n"),
                now-acquired,full->floor-full->feet,paired ? TEXT("centre") : TEXT("walking"));
            return true;
        } catch (...) {
            surfaceWait=TEXT("surface_query_error");
            contact={}; platform={}; contactComponent.Reset(); return false;
        }
    }

    // RegionBridge owns streaming. Only hand back our token when the actual
    // blocking surface belongs to a currently visible registered attachment.
    bool StreamedFloor(uint64_t now, UWorld* level, UObject* actor, const std::string& path,
                       UObject* surface, const std::optional<EntryGround::Sample>& line,
                       const std::optional<EntryGround::Sample>& retry, double radius = 0.0) noexcept {
        try {
            if (!Usable(surface) || !line || !CustomEntry::RaisedContact(*line)) {
                raised = {};
                floorComponent.Reset();
                return false;
            }
            if (floorComponent.Get() != surface) {
                raised = {};
                floorComponent.Assign(surface);
                if (floorComponent.Get() != surface) return false;
            }
            if (!raised.Ready(now,line,retry,radius) || now < nextVisibility) return false;
            nextVisibility = now + 1000;
            return floorComponent.Get() == surface &&
                   LocalReady::Visible(level,LocalReady::LocalLevels(actor,path),surface);
        } catch (...) { raised = {}; return false; }
    }

    bool Release() noexcept {
        auto* token = locker.Get();
        if (!Usable(token)) return true;
        try {
            if (auto* move = movement.Get(); Usable(move)) {
                auto* fn = move->GetFunctionByNameInChain(TEXT("UnFreezeCharacter"));
                if (!fn) return false;
                AH::FunctionCall(move, fn).Arg(TEXT("LockerObject"), token).Invoke();
            }
            locker = {};
            AH::DestroyActor(static_cast<AActor*>(token));
            return true;
        } catch (...) { return false; }
    }

    bool Acquire(UObject* move, UWorld* level, const FVector& loc, uint64_t now) {
        auto* freeze = move->GetFunctionByNameInChain(TEXT("FreezeCharacter"));
        auto* thaw = move->GetFunctionByNameInChain(TEXT("UnFreezeCharacter"));
        auto* type = AH::ResolveClass(TEXT("/Script/Engine.TargetPoint"));
        if (!freeze || !thaw || !type) return false;
        for (auto* fn : {freeze, thaw}) {
            auto* param = CastField<FObjectPropertyBase>(fn->FindProperty(FName(TEXT("LockerObject"), FNAME_Find)));
            if (!DragonWilds::ReflectedContract::Input(param,fn) || param->GetSize() != sizeof(UObject*)) return false;
        }
        auto* token = AH::SpawnActor(level, type, loc, FRotator{}, [](AActor* actor) {
            actor->SetFlags(RF_Transient);
            AH::FunctionCall(actor, TEXT("/Script/Engine.Actor:SetReplicates")).Arg(TEXT("bInReplicates"), false).Invoke();
        });
        if (!Usable(token)) return false;
        locker = WeakObject(token);
        movement = WeakObject(move);
        if (locker.Get() != token || movement.Get() != move) {
            locker = {};
            AH::DestroyActor(token);
            return false;
        }
        buildingDelayMs=static_cast<uint64_t>(PSConfig::Get()->GetSettings().playerControl.buildingPieceGraceSeconds*1000.0+0.5);
        acquired = now;
        AH::FunctionCall(move, freeze).Arg(TEXT("LockerObject"), static_cast<UObject*>(token)).Invoke();
        AH::FunctionCall(move, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke();
        PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Holding for streamed terrain.\n"));
        return true;
    }

    bool Pending(uint64_t now) {
        if (now < next) return true;
        if (releasing) return false;
        auto* ctrl = controller.Get();
        auto* actor = pawn.Get();
        auto* level = static_cast<UWorld*>(world.Get());
        if (!Usable(ctrl) || !Usable(actor) || !Usable(level) ||
            ctrl->GetWorld() != level || actor->GetWorld() != level ||
            AH::GetObjectRef(ctrl, TEXT("Pawn")) != actor ||
            AH::GetObjectRef(actor, TEXT("Controller")) != ctrl) return false;
        auto* move = AH::GetObjectRef(actor, TEXT("CharacterMovement"));
        if (!Usable(move) || (acquired && (movement.Get() != move || !Usable(locker.Get())))) return false;
        const auto mode = ReadMovementMode(move);
        if (mode < 0 || mode > 3 || FatalDamagePending(actor)) return false;
        auto* teleport = actor->GetFunctionByNameInChain(TEXT("IsTeleporting"));
        if (!teleport) return false;
        AH::FunctionCall travel(actor, teleport);
        travel.Invoke();
        if (travel.Result<bool>()) {
            // Never hold our entry locker while a native teleport is active.
            // If we haven't acquired yet (e.g. mid-session travel from the mainland into
            // a custom island), keep monitoring passively until travel finishes.
            if (acquired || now - armed >= 60000) return false;
            sawTeleport = true;
            teleportSeenAt = now;
            next = now + EntryGround::IntervalMs;
            return true;
        }
        const auto loc = AH::GetActorLocation(static_cast<AActor*>(actor));
        const bool inside = coverage.Contains(MapRegistry::Revision.load(),loc.X(),loc.Y(),loc.Z(),[&] {
            const auto path = RC::to_string(level->GetPathName());
            std::lock_guard lock(MapRegistry::Lock);
            for (const auto& [key,area] : MapRegistry::Areas) {
                if (CustomEntry::Covers(area, path, {loc.X(), loc.Y()}, loc.Z(),std::views::values(MapRegistry::Areas))) return true;
            }
            return false;
        });
        if (!inside) {
            // Possession or departure freeze may precede placement at the island coordinates.
            if (acquired || now - armed >= 60000) return false;
            bool frozen = false;
            if (auto* frozenFn = move->GetFunctionByNameInChain(TEXT("IsCharacterFrozen"))) {
                try {
                    AH::FunctionCall fq(move, frozenFn);
                    fq.Invoke();
                    frozen = fq.Result<bool>();
                } catch (...) {}
            }
            const uint64_t searchAnchor = sawTeleport ? teleportSeenAt : armed;
            return now - searchAnchor < CustomEntry::SearchMs &&
                (mode == 0 || frozen || !ReadBool(actor, TEXT("bWorldLoadedAroundCharacter"), true));
        }
        UObject* sweepHit=nullptr;
        double capsuleRadius=0.0;
        auto sample = ProbeGroundBelowPawn(actor, level, CustomEntry::LandingDrop,CustomEntry::LandingRise,&sweepHit,false,&capsuleRadius);
        if (!acquired) {
            if (sample && sample->Supported(EntryGround::MaxDrop, CustomEntry::LandingRise) && mode == 1) return false;
            if (!Acquire(move, level, loc, now)) {
                PS::Log<LogLevel::Warning>(STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Cannot acquire native entry lock.\n"));
                return false;
            }
        }
        const bool loaded = ReadBool(actor,TEXT("bWorldLoadedAroundCharacter"),false);
        buildingGrace.Observe(now,loaded);
        UObject* surface = nullptr;
        const auto line = ProbeIslandFloor(actor,level,&surface);
        const auto elapsed = now-acquired;
        using LocalSupport=EntryGround::LocalSupport;
        const bool lineBelowFloor = line && !line->penetrating && line->floor > line->feet + 1.0;
        const bool buriedOrHiddenFloor = sample && sample->penetrating && (!line || line->penetrating);
        const bool embedded = lineBelowFloor || buriedOrHiddenFloor;
        // When a newly streamed custom level spawns around an embedded capsule,
        // locate the solid walkable floor above it (slope-aware, up to full height),
        // confirm level visibility + 3 spaced samples, and seat on authority before release.
        if (embedded) {
            UObject *wideHit=nullptr, *coreHit=nullptr;
            std::optional<EntryGround::Sample> wide;
            double probeLift=0.0;
            if (line && !line->penetrating && line->floor > line->feet &&
                line->floor - line->feet <= LocalSupport::EntryLimit) {
                probeLift = (line->floor - line->feet) +
                            EntryGround::SlopeRise(capsuleRadius, line->normalZ) +
                            LocalSupport::Clearance;
                wide = ProbeGroundBelowPawn(actor,level,0.0,probeLift,&wideHit);
            }
            if (!wide || wide->penetrating) {
                // Start clear of the maximum supported slope at the depth limit.
                const double lastLift = LocalSupport::EntryLimit + EntryGround::SlopeRise(capsuleRadius,0.71) + LocalSupport::Clearance;
                for (const double stepLift : {24.0, 64.0, 120.0, lastLift}) {
                    if (stepLift <= probeLift) continue;
                    wideHit = nullptr;
                    auto candidate = ProbeGroundBelowPawn(actor,level,0.0,stepLift,&wideHit);
                    if (candidate && !candidate->penetrating) {
                        probeLift = stepLift;
                        wide = candidate;
                        break;
                    }
                }
            }
            const bool usableWide = wide && !wide->penetrating && UsableSurface(wideHit,level);
            if (!usableWide || deepHit.Get()!=wideHit) {
                deepSupport={};
                deepHit.Reset();
                if (usableWide) deepHit.Assign(wideHit);
            }
            if (usableWide && deepHit.Get()==wideHit) {
                const auto core = ProbeGroundBelowPawn(actor,level,0.0,probeLift,&coreHit,true);
                const bool usableCore = core && !core->penetrating && coreHit==wideHit && UsableSurface(coreHit,level);
                if (!usableCore) deepSupport={};
                const bool stable = usableCore &&
                    deepSupport.ReadyEmbedded(now,wide,core,capsuleRadius,LocalSupport::EntryLimit);
                surfaceWait = stable ? TEXT("local_level_visibility") : TEXT("embedded_floor");
                const bool levelReady = stable && (LocalVisible(now,level,actor,wideHit) ||
                    (loaded && buildingGrace.Allows(now,buildingDelayMs,stable,[&]{return BuildingFloor(wideHit,level);})));
                if (levelReady && deepHit.Get()==wideHit && UsableSurface(wideHit,level)) {
                    const bool seated = PS::GroundReset::SeatCustomEntryPawn(ctrl,actor,*wide,*core,wideHit,capsuleRadius);
                    PS::ConsolidatedLog<LogLevel::Normal>(
                        STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Stable embedded floor after {} ms (rise_cm={:.1f}, probe_lift_cm={:.1f}, seated={}, loaded={}). Releasing entry hold.\n"),
                        elapsed,wide->floor-wide->feet,probeLift,seated,loaded);
                    checkRelease=true;
                    return false;
                }
            } else {
                surfaceWait = TEXT("embedded_probe");
            }
        } else {
            deepSupport={};
            deepHit.Reset();
        }
        const bool swept = !embedded && support.Ready(now,sample);
        const bool traced = !embedded && terrain.Ready(now,line);
        const auto native = !embedded && loaded && !swept && !traced && elapsed>=1000 &&
            !sample.value_or(EntryGround::Sample{}).penetrating && !line.value_or(EntryGround::Sample{}).penetrating
            ? ProbeWalkingFloor(actor,move,loc) : std::optional<EntryGround::Sample>{};
        const bool walkable = !embedded && walking.Ready(now,native);
        const auto* hit=swept ? &*sample : traced ? &*line : walkable ? &*native : nullptr;
        const bool distant=hit && LocalSupport::Distant(*hit);
        bool accept=hit != nullptr;
        if (accept && distant) {
            accept=swept && traced && sweepHit==surface &&
                   LocalSupport::AgreeBelow(*sample,*line,capsuleRadius) && UsableSurface(surface,level) &&
                   LocalVisible(now,level,actor,surface);
        }
        if (accept) {
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Stable terrain after {} ms (capsule={}, terrain={}, walking_floor={}, loaded={}, rise_cm={}).\n"),
                elapsed,swept,traced,walkable,loaded,hit->floor-hit->feet);
            return false;
        }
        // Both gates need the same raised full capsule in this sample. Keep
        // the centre sweep and the independent visibility trace separate.
        const auto path = RC::to_string(level->GetPathName());
        UObject* fullHit = nullptr;
        const auto retry = !embedded && (loaded || (Usable(surface) && line && CustomEntry::RaisedContact(*line)))
            ? ProbeGroundBelowPawn(actor,level,0.0,CustomEntry::RetryLift,&fullHit)
            : std::optional<EntryGround::Sample>{};
        if (!embedded && StreamedFloor(now,level,actor,path,surface,line,retry,capsuleRadius)) {
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Visible RegionBridge floor confirmed after {} ms (rise_cm={}, loaded={}). Releasing entry hold.\n"),
                elapsed,line->floor-line->feet,loaded);
            return false;
        }
        if (embedded) {
            contact={};
            platform={};
            contactComponent.Reset();
        } else if (StableSurface(now,level,actor,path,loaded,retry,fullHit,capsuleRadius)) return false;
        if (!reported && elapsed >= 6000) {
            reported = true;
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Waiting. loaded={} mode={} capsule={} drop_cm={} normal={} overlap={} terrain={} terrain_drop_cm={} walking_floor={} raised_rise_cm={} surface_wait={}.\n"),
                loaded,mode,bool(sample),sample ? sample->feet-sample->floor : 0.0,
                sample ? sample->normalZ : 0.0,sample && sample->penetrating,bool(line),line ? line->feet-line->floor : 0.0,bool(native),retry ? retry->floor-retry->feet : 0.0,surfaceWait);
        }
        if (elapsed >= EntryGround::TimeoutMs) {
            PS::Log<LogLevel::Warning>(STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Terrain check expired (surface_wait={}, raised_rise_cm={}). Returning movement to the game without changing its locks.\n"),
                surfaceWait,retry ? retry->floor-retry->feet : 0.0);
            return false;
        }
        next = now + EntryGround::IntervalMs;
        return true;
    }
};
inline std::vector<CustomArrival> g_arrivals;
inline Hook::GlobalCallbackId g_arrivalTick = Hook::ERROR_ID;
inline bool g_processingArrival = false;

inline bool HoldingArrival(UObject* pawn) noexcept {
    return std::any_of(g_arrivals.begin(),g_arrivals.end(),[&](const auto& a) {
        return a.pawn.Get() == pawn && Usable(a.locker.Get());
    });
}

inline void WatchArrival(UObject* controller, UObject* pawn) {
    if (!IsInGameThreadRaw() || g_processingArrival || !Usable(controller) || !Usable(pawn) ||
        !pawn->IsA<AActor>() || !IsGameplayWorld(pawn->GetWorld())) return;
    {
        std::lock_guard lock(MapRegistry::Lock);
        if (MapRegistry::Areas.empty()) return;
    }
    for (const auto& entry : g_arrivals)
        if (!entry.readbackAt && entry.pawn.Get() == pawn && entry.controller.Get() == controller) return;
    if (Storefront::IsDedicatedServer() || !IsLocalGameplayController(controller)) {
        AH::FunctionCall authority(pawn, TEXT("/Script/Engine.Actor:HasAuthority"));
        authority.Invoke();
        if (!authority.Result<bool>()) return;
    }
    // Skip registering CustomRegionEntry Pre-EngineTick when the pawn is already
    // loaded, walking, not teleporting, not frozen, and outside every custom region.
    try {
        auto* move = AH::GetObjectRef(pawn, TEXT("CharacterMovement"));
        const auto mode = Usable(move) ? ReadMovementMode(move) : -1;
        const bool loaded = ReadBool(pawn, TEXT("bWorldLoadedAroundCharacter"), false);
        bool teleporting = false;
        if (auto* tpFn = pawn->GetFunctionByNameInChain(TEXT("IsTeleporting"))) {
            AH::FunctionCall tp(pawn, tpFn);
            tp.Invoke();
            teleporting = tp.Result<bool>();
        }
        bool frozen = false;
        if (Usable(move)) {
            if (auto* frFn = move->GetFunctionByNameInChain(TEXT("IsCharacterFrozen"))) {
                AH::FunctionCall fr(move, frFn);
                fr.Invoke();
                frozen = fr.Result<bool>();
            }
        }
        if (mode == 1 && loaded && !teleporting && !frozen) {
            const auto loc = AH::GetActorLocation(static_cast<AActor*>(pawn));
            const auto path = RC::to_string(pawn->GetWorld()->GetPathName());
            bool insideCustom = false;
            {
                std::lock_guard lock(MapRegistry::Lock);
                for (const auto& [key, area] : MapRegistry::Areas) {
                    if (CustomEntry::Covers(area, path, {loc.X(), loc.Y()}, loc.Z(), std::views::values(MapRegistry::Areas))) {
                        insideCustom = true;
                        break;
                    }
                }
            }
            if (!insideCustom) return;
        }
    } catch (...) {}
    if (g_arrivalTick == Hook::ERROR_ID) {
        Hook::FCallbackOptions opt{};
        opt.OwnerModName = TEXT("RuneSchema");
        opt.HookName = TEXT("CustomRegionEntry");
        g_arrivalTick = Hook::RegisterEngineTickPreCallback([](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
            PS::DeferredHookCleanup::Scope cleanupScope;
            if (g_arrivalTick == Hook::ERROR_ID || !IsInGameThreadRaw() || g_processingArrival) return;
            g_processingArrival = true;
            const auto now = GetTickCount64();
            std::erase_if(g_arrivals,[now](CustomArrival& entry) {
                if (entry.readbackAt) {
                    if (now<entry.readbackAt) return false;
                    try { entry.ReportRelease(); } catch (...) {}
                    return true;
                }
                try { if (entry.Pending(now)) return false; }
                catch (...) {
                    PS::Log<LogLevel::Warning>(STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY] Entry check unavailable. Restoring native handling.\n"));
                }
                entry.releasing = true;
                // Retain the token for a failed thaw without retrying every frame.
                entry.next = now + EntryGround::IntervalMs;
                if (!entry.Release()) return false;
                if (!entry.checkRelease) return true;
                entry.readbackAt=now+500;
                return false;
            });
            g_processingArrival = false;
            if (g_arrivals.empty()) {
                PS::DeferredHookCleanup::Retire(std::exchange(g_arrivalTick, Hook::ERROR_ID));
            }
        }, opt);
    }
    if (g_arrivalTick == Hook::ERROR_ID) return;
    CustomArrival entry{};
    entry.controller = WeakObject(controller);
    entry.pawn = WeakObject(pawn);
    entry.world = WeakObject(pawn->GetWorld());
    entry.armed = GetTickCount64();
    g_arrivals.push_back(entry);
}

// A temporary non-replicated source asks World Partition about the current
// location, independently of the potentially stuck character flags. Same
// activation contract as Helpy map travel, but never move the player.
struct CellProbe {
    WeakObjectHandle anchor, source;
    bool attempted = false;
    bool reportedWait = false;

    bool Activated(UWorld* world, UObject* pawn,
                   float lifespan = static_cast<float>(EntryGround::TimeoutMs) / 1000.f + 2.f) noexcept {
        try {
            const auto loc = AH::GetActorLocation(static_cast<AActor*>(pawn));
            if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return false;
            if (!attempted) {
                attempted = true;
                auto* type = AH::ResolveClass(TEXT("/Script/Engine.TargetPoint"));
                auto* component = AH::ResolveClass(TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent"));
                if (!type || !component) return false;
                auto* point = AH::SpawnActor(world, type, loc, FRotator{}, [](AActor* actor) {
                    actor->SetFlags(RF_Transient);
                    AH::FunctionCall(actor, TEXT("/Script/Engine.Actor:SetReplicates")).Arg(TEXT("bInReplicates"), false).Invoke();
                });
                if (!Usable(point)) return false;
                // Also retire on cancellation/rearm, including a lost weak handle.
                try {
                    AH::FunctionCall(point, TEXT("/Script/Engine.Actor:SetLifeSpan")).Arg(TEXT("InLifespan"), lifespan).Invoke();
                } catch (...) { AH::DestroyActor(point); return false; }
                anchor = WeakObject(point);
                AH::FunctionCall add(point, TEXT("/Script/Engine.Actor:AddComponentByClass"));
                add.Arg(TEXT("Class"), component).Arg(TEXT("bManualAttachment"), true)
                   .Arg(TEXT("RelativeTransform"), FTransform{}).Arg(TEXT("bDeferredFinish"), true).Invoke();
                auto* src = add.Result<UObject*>();
                if (!Usable(src) || !src->IsA(component) || src->GetOuterPrivate() != point) return false;
                src->SetFlags(RF_Transient);
                auto* state = DragonWilds::PropertyHelper::GetPropertyByName(src->GetClassPrivate(), TEXT("TargetState"));
                if (!CastField<FEnumProperty>(state)) return false;
                DragonWilds::PropertyHelper::CopyJsonValueToContainer(src, state, "Activated");
                AH::FunctionCall finish(point, TEXT("/Script/Engine.Actor:FinishAddComponent"));
                finish.Arg(TEXT("Component"), src).Arg(TEXT("bManualAttachment"), true)
                      .Arg(TEXT("RelativeTransform"), FTransform{}).Invoke();
                AH::FunctionCall(src, TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:EnableStreamingSource")).Invoke();
                source = WeakObject(src);
                return false; // allow a streaming update before the first query
            }
            auto* point = anchor.Get();
            auto* src = source.Get();
            if (!Usable(point) || !Usable(src) || point->GetWorld() != world || src->GetOuterPrivate() != point) return false;
            AH::FunctionCall owner(src, TEXT("/Script/Engine.ActorComponent:GetOwner"));
            owner.Invoke();
            if (owner.Result<UObject*>() != point) return false;
            const auto at = AH::GetActorLocation(static_cast<AActor*>(point));
            if (!(std::abs(at.X()-loc.X()) <= 8 && std::abs(at.Y()-loc.Y()) <= 8 && std::abs(at.Z()-loc.Z()) <= 4)) {
                // Early sampling can precede final placement. A previous cell cannot
                // attest to the new location. Discard it and recheck next sample.
                const bool reported = reportedWait;
                Retire();
                reportedWait = reported;
                return false;
            }
            AH::FunctionCall enabled(src, TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:IsStreamingSourceEnabled"));
            enabled.Invoke();
            if (!enabled.Result<bool>()) return false;
            AH::FunctionCall completed(src, TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:IsStreamingCompleted"));
            completed.Invoke();
            return completed.Result<bool>();
        } catch (...) { return false; }
    }

    void Retire() noexcept {
        try {
            if (auto* point = anchor.Get(); Usable(point)) AH::DestroyActor(static_cast<AActor*>(point));
        } catch (...) {}
        *this = {};
    }
};
inline CellProbe g_cells;

inline Path PollRecovery(EntryGround::RecoveryGate& gate, CellProbe& cells, uint64_t now, uint64_t elapsed,
                         UObject* controller, UObject* pawn, UWorld* world, bool local, Readiness& observed, uint64_t normalDelay = 0) noexcept {
    if (HoldingArrival(pawn)) { gate = {}; return Path::Wait; }
    const auto state = ObservePlayer(controller, pawn, world, local, local ? now : 0);
    // One snapshot per slow local check. Do not start extra traces, streaming
    // queries or any input repair merely to collect diagnostic information.
    const bool report = local && !cells.reportedWait && elapsed >= 18000;
    if (report) cells.reportedWait = true;
    if (report && (!state || state->Route() == Path::Wait)) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][WAIT] elapsed_ms={} state_valid={} player_ready={} world_loaded={} input_mode='{}' movement_mode={}\n"),
            elapsed,bool(state),state ? int(state->player) : -1,ReadBool(pawn,TEXT("bWorldLoadedAroundCharacter"),false),
            PS::ToWideSafe(ReadInputModeTag(controller)),ReadMovementMode(TryGetObjectRef(pawn,TEXT("CharacterMovement"))));
    }
    if (!state || state->Route() == Path::Wait ||
        (state->Route() == Path::Normal && elapsed < normalDelay) ||
        (state->Route() == Path::Stalled && !state->CanProbe(elapsed)) ||
        (state->PartitionWait() && (ReadBool(controller,TEXT("bCinematicMode"),false) ||
            (local && !IsGameplayInputMode(ToLower(ReadInputModeTag(controller))))))) {
        gate = {};
        return Path::Wait;
    }
    observed = *state;
    // A request can outlive the server-side lock. Do not start a new streaming
    // source for a player who has already regained control.
    if (!local && !state->movementNone && !state->frozen) return Path::Wait;
    const auto floor = ProbeGroundBelowPawn(pawn, world);
    const bool activated = state->Route() == Path::Stalled && floor && floor->Supported() && cells.Activated(world, pawn);
    const auto decision = gate.Observe(now, elapsed, observed, floor, activated);
    if (report && decision == Path::Wait) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][WAIT] elapsed_ms={} player_ready={} world_loaded={} frozen={} movement_none={} no_input={} hit={} supported={} rise_cm={} normal={} overlap={} probe_attempted={} cells_activated={}\n"),
            elapsed,state->player,state->world,state->frozen,state->movementNone,state->noInput,bool(floor),
            floor && floor->Supported(),floor ? floor->floor-floor->feet : 0.0,
            floor ? floor->normalZ : 0.0,floor && floor->penetrating,cells.attempted,activated);
    }
    return decision;
}

// A stale freeze can coexist with other gameplay locks. Never enumerate
// candidates or clear a teleport, cutscene, death or other mod's locker.
inline bool RepairPartitionFreeze(UObject* controller, UObject* pawn, UWorld* world, bool local) noexcept {
    try {
        auto* locker = AH::GetObjectRef(pawn, TEXT("WorldPartitionAwareComponent"));
        auto* movement = AH::GetObjectRef(pawn, TEXT("CharacterMovement"));
        if (!Usable(locker) || !Usable(movement) || locker->GetWorld() != world) return false;
        AH::FunctionCall owner(locker, TEXT("/Script/Engine.ActorComponent:GetOwner"));
        owner.Invoke();
        if (owner.Result<UObject*>() != pawn) return false;
        auto* fn = movement->GetFunctionByNameInChain(TEXT("UnFreezeCharacter"));
        if (!fn) return false;
        AH::FunctionCall(movement, fn).Arg(TEXT("LockerObject"), locker).Invoke();
        const auto after = ObservePlayer(controller, pawn, world, local);
        return after && !after->frozen && after->Route() != Path::Wait;
    } catch (...) { return false; }
}

// Client -> server movement unlock. The transport is the owning-player RuneSchema bridge
// (RegistryBridge::RequestAuthority); it is bound by the main loader at startup.
using ServerUnlockTransport = std::function<bool(const std::string&, const std::string&)>;
inline std::mutex g_unlockMutex;
inline ServerUnlockTransport g_serverUnlockTransport;
inline WeakObjectHandle g_serverUnlockPawn;
inline uint64_t g_lastServerUnlockMs = 0;
inline int g_serverUnlockRequests = 0;
inline constexpr uint64_t ServerUnlockIntervalMs = 5000;
inline constexpr int ServerUnlockMaxRequestsPerPawn = 12;

inline void RequestServerUnlock(UObject* pawn, const std::vector<std::string>& cleared) noexcept {
    if (Storefront::IsDedicatedServer() || !Usable(pawn) || !pawn->IsA<AActor>()) return;
    try {
        AH::FunctionCall authority(pawn, TEXT("/Script/Engine.Actor:HasAuthority"));
        authority.Invoke();
        if (authority.Result<bool>()) return; // Standalone/listen host already owns these gates.
    } catch (...) { return; }
    ServerUnlockTransport transport;
    int attempt = 0;
    {
        std::lock_guard lock(g_unlockMutex);
        if (g_serverUnlockPawn.Get() != pawn) {
            g_serverUnlockPawn = WeakObjectHandle(pawn);
            g_serverUnlockRequests = 0;
            g_lastServerUnlockMs = 0;
        }
        const uint64_t now = GetTickCount64();
        if (g_serverUnlockRequests >= ServerUnlockMaxRequestsPerPawn) return;
        if (g_lastServerUnlockMs && now - g_lastServerUnlockMs < ServerUnlockIntervalMs) return;
        g_lastServerUnlockMs = now;
        attempt = ++g_serverUnlockRequests;
        transport = g_serverUnlockTransport;
    }
    if (!transport) return;
    std::string summary;
    for (const auto& item : cleared) {
        if (summary.size() > 200) break;
        bool safe = true;
        for (const unsigned char c : item) if (!(std::isalnum(c) || c == '_' || c == ':')) { safe = false; break; }
        if (safe) summary += (summary.empty() ? "" : ",") + item;
    }
    bool sent = false;
    try { sent = transport("UnlockMovement", R"({"Action":"UnlockMovement","Cleared":")" + summary + R"("})"); } catch (...) {}
    const auto who = PS::CharacterLoadAudit::Current.Character.empty()
        ? std::string("(local)") : PS::CharacterLoadAudit::Current.Character;
    if (sent) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][SERVER-UNLOCK][REQUESTED] character='{}' attempt={}/{} local=[{}]\n"),
            PS::ToWideSafe(who), attempt, ServerUnlockMaxRequestsPerPawn, PS::ToWideSafe(summary));
    } else if (attempt == 1 || attempt == ServerUnlockMaxRequestsPerPawn) {
        PS::ConsolidatedLog<LogLevel::Warning>(
            STR("[RuneSchema] [PLAYER-CONTROL][SERVER-UNLOCK][WAITING] character='{}' attempt={}/{}: the owning-player bridge is not ready, so the server could not be asked to release movement yet.\n"),
            PS::ToWideSafe(who), attempt, ServerUnlockMaxRequestsPerPawn);
    }
}

inline void InspectAndRestore(UObject* controller, UObject* pawn, bool allowLateMovementRestore,
                              Path path, const Readiness& observed, bool& released) noexcept {
    if (!IsLocalGameplayController(controller) || !Usable(pawn)) return;
    auto* world = controller->GetWorld();
    if (!world || pawn->GetWorld() != world) return;
    if (TryGetObjectRef(controller, TEXT("Pawn")) != pawn) return;

    const auto inputMode = ReadInputModeTag(controller);
    const auto modeLower = ToLower(inputMode);
    if (IsLegitimateUiInputMode(modeLower)) return;

    std::vector<UObject*> introWidgets;
    const bool hasIntroWidget = HasStalledNarrativeIntroWidget(world, introWidgets);
    const bool stuckIntroMode = modeLower.find("narrativeintro") != std::string::npos;
    const bool stalled = path == Path::Stalled;
    if (path == Path::Wait || observed.Route() != path || ObservePlayer(controller, pawn, world, true) != observed) return;
    const bool partitionOnly = observed.PartitionWait();
    if (partitionOnly && (hasIntroWidget || !IsGameplayInputMode(modeLower) ||
                          ReadBool(controller,TEXT("bCinematicMode"),false))) return;
    if (observed.frozen && (!stalled || !RepairPartitionFreeze(controller, pawn, world, true))) return;
    released = partitionOnly;
    if (partitionOnly) HealOrphanedCellPendingSpawns(pawn, world, GetTickCount64());
    if (stalled) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][STALLED-ENTRY] cells=activated floor=stable player_ready={} world_loaded={} frozen={} movement_none={} no_input={}\n"),
            observed.player, observed.world, observed.frozen, observed.movementNone, observed.noInput);
    }
    const bool stuckInput = stalled && observed.noInput;
    const bool stuckCinematic = ReadBool(controller, TEXT("bCinematicMode"), false);
    const bool stuckMove = IsMoveOrLookIgnored(controller, TEXT("/Script/Engine.Controller:IsMoveInputIgnored"));
    const bool stuckLook = IsMoveOrLookIgnored(controller, TEXT("/Script/Engine.Controller:IsLookInputIgnored"));

    bool stuckFade = false;
    auto* camera = TryGetObjectRef(controller, TEXT("PlayerCameraManager"));
    if (Usable(camera) && ReadBool(camera, TEXT("bEnableFading"), false)) {
        try {
            if (auto* fp = CastField<FNumericProperty>(
                    DragonWilds::PropertyHelper::GetPropertyByName(camera->GetClassPrivate(), TEXT("FadeAmount")));
                fp && fp->GetArrayDim() == 1) {
                stuckFade = fp->GetFloatingPointPropertyValue(fp->ContainerPtrToValuePtr<void>(camera)) > 0.05;
            }
        } catch (...) {}
    }

    auto* charMove = TryGetObjectRef(pawn, TEXT("CharacterMovement"));
    const bool stuckMovementNone = ReadMovementMode(charMove) == 0;

    bool stuckViewTarget = false;
    const bool mountedMode = modeLower.find("mounted") != std::string::npos
        || modeLower.find("pilotable") != std::string::npos
        || modeLower.find("occupant") != std::string::npos;
    if (!mountedMode) {
        try {
            AH::FunctionCall getVt(controller, TEXT("/Script/Engine.Controller:GetViewTarget"));
            getVt.Invoke();
            auto* vt = getVt.Result<UObject*>();
            if (Usable(vt) && vt != pawn && vt != controller) {
                stuckViewTarget = true;
            }
        } catch (...) {}
    }

    const bool hasExplicitLockout = stuckInput || observed.frozen || hasIntroWidget || stuckIntroMode || stuckCinematic || stuckMove || stuckLook || stuckViewTarget;
    const bool inGameplayMode = stuckInput || IsGameplayInputMode(modeLower);
    const bool actionableMovementNone = stuckMovementNone && allowLateMovementRestore && inGameplayMode;

    if (!hasExplicitLockout && !stuckFade && !actionableMovementNone) {
        if (allowLateMovementRestore && inGameplayMode) {
            std::vector<std::string> lateCleared;
            DismissStuckLoadingOverlays(world, &lateCleared);
            const bool clearedRealOverlay = std::any_of(lateCleared.begin(), lateCleared.end(),
                [](const std::string& s) { return s != "async_loading_screen"; });
            if (clearedRealOverlay) {
                std::string summary;
                for (const auto& item : lateCleared) summary += (summary.empty() ? "" : ", ") + item;
                const auto who = PS::CharacterLoadAudit::Current.Character.empty()
                    ? std::string("(local)") : PS::CharacterLoadAudit::Current.Character;
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PLAYER-CONTROL][RESTORED] character='{}' cleared=[{}] (input_mode='{}')\n"),
                    PS::ToWideSafe(who), PS::ToWideSafe(summary), PS::ToWideSafe(inputMode.empty() ? "None" : inputMode));
            }
        }
        return;
    }

    std::vector<std::string> cleared;
    if (observed.frozen) cleared.push_back("partition_freeze");
    if (stuckInput) cleared.push_back("entry_input");
    if (hasIntroWidget) {
        for (auto* w : introWidgets) {
            try {
                if (auto* fn = w->GetFunctionByNameInChain(TEXT("DeactivateWidget"))) {
                    AH::FunctionCall deact(w, fn);
                    deact.Invoke();
                }
            } catch (...) {}
            try {
                AH::FunctionCall rem(w, TEXT("/Script/UMG.Widget:RemoveFromParent"));
                rem.Invoke();
            } catch (...) {}
        }
        cleared.push_back("narrative_intro_widget");
    }
    if (stuckIntroMode) cleared.push_back("narrative_intro_mode");
    if (stuckCinematic) {
        try {
            AH::FunctionCall cin(controller, TEXT("/Script/Engine.PlayerController:SetCinematicMode"));
            cin.Arg(TEXT("bInCinematicMode"), false)
               .Arg(TEXT("bHidePlayer"), false)
               .Arg(TEXT("bAffectsHUD"), false)
               .Arg(TEXT("bAffectsMovement"), true)
               .Arg(TEXT("bAffectsTurning"), true)
               .Invoke();
        } catch (...) {}
        cleared.push_back("cinematic_mode");
    }
    if (!partitionOnly && (stuckMove || stuckLook)) {
        try {
            AH::FunctionCall resetAll(controller, TEXT("/Script/Engine.Controller:ResetIgnoreInputFlags"));
            resetAll.Invoke();
        } catch (...) {}
        try {
            AH::FunctionCall resetMove(controller, TEXT("/Script/Engine.Controller:ResetIgnoreMoveInput"));
            resetMove.Invoke();
        } catch (...) {}
        try {
            AH::FunctionCall resetLook(controller, TEXT("/Script/Engine.Controller:ResetIgnoreLookInput"));
            resetLook.Invoke();
        } catch (...) {}
        if (stuckMove) cleared.push_back("ignore_move_input");
        if (stuckLook) cleared.push_back("ignore_look_input");
    }
    // Recover only a missing input context. Pushing the pawn onto the
    // controller's input stack again can consume the controller's menu binds.
    if (stuckInput || stuckIntroMode || hasIntroWidget) {
        try {
            if (auto* wbl = FindObj(TEXT("/Script/UMG.Default__WidgetBlueprintLibrary"))) {
                AH::FunctionCall gameOnly(wbl, TEXT("/Script/UMG.WidgetBlueprintLibrary:SetInputMode_GameOnly"));
                gameOnly.Arg(TEXT("PlayerController"), controller).Arg(TEXT("bInFlushInput"), false).Invoke();
                AH::FunctionCall focus(wbl, TEXT("/Script/UMG.WidgetBlueprintLibrary:SetFocusToGameViewport"));
                focus.Invoke();
            }
        } catch (...) {}
        WriteBool(controller, TEXT("bShowMouseCursor"), false);
        try {
            AH::FunctionCall flush(controller, TEXT("/Script/Engine.PlayerController:FlushPressedKeys"));
            flush.Invoke();
        } catch (...) {}
        try {
            AH::FunctionCall enable(pawn, TEXT("/Script/Engine.Actor:EnableInput"));
            enable.Arg(TEXT("PlayerController"), controller).Invoke();
        } catch (...) {}
        try {
            if (auto* fn = pawn->GetFunctionByNameInChain(TEXT("EnablePlayerInput"))) {
                AH::FunctionCall enableDom(pawn, fn);
                enableDom.Invoke();
                cleared.push_back("dom_player_input");
            }
        } catch (...) {}
    }
    const auto current = ObservePlayer(controller, pawn, world, true);
    if (actionableMovementNone && current && !current->frozen && current->Route() != Path::Wait &&
        (stalled || current->Route() == Path::Normal) &&
        AH::GetObjectRef(pawn, TEXT("CharacterMovement")) == charMove && ReadMovementMode(charMove) == 0) {
        try {
            const uint8 walking = 1; // EMovementMode::MOVE_Walking
            const uint8 custom = 0;
            AH::FunctionCall setMode(charMove, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
            setMode.Arg(TEXT("NewMovementMode"), walking).Arg(TEXT("NewCustomMode"), custom).Invoke();
            cleared.push_back("movement_none");
        } catch (...) {}
    }
    if (allowLateMovementRestore && inGameplayMode) DismissStuckLoadingOverlays(world, &cleared);
    // Give Dominion the last word after a loading overlay releases focus.
    // Do not take focus away from a menu opened during the handoff.
    if ((!partitionOnly || ReadBool(pawn,TEXT("bWorldLoadedAroundCharacter"),false)) &&
        !IsLegitimateUiInputMode(ToLower(ReadInputModeTag(controller)))) {
        try {
            if (auto* fn = controller->GetFunctionByNameInChain(TEXT("RefreshInputMode"))) {
                AH::FunctionCall refresh(controller, fn);
                refresh.Invoke();
            }
        } catch (...) {}
        try {
            if (auto* fn = controller->GetFunctionByNameInChain(TEXT("UpdateInputMode"))) {
                AH::FunctionCall update(controller, fn);
                update.Invoke();
            }
        } catch (...) {}
    }
    if (observed.frozen || std::find(cleared.begin(), cleared.end(), "movement_none") != cleared.end())
        RequestServerUnlock(pawn, cleared);
    if (stuckFade && Usable(camera)) {
        try {
            AH::FunctionCall fade(camera, TEXT("/Script/Engine.PlayerCameraManager:SetManualCameraFade"));
            fade.Arg(TEXT("InFadeAmount"), 0.0f)
                .JsonArg(TEXT("Color"), {{"R", 0.f}, {"G", 0.f}, {"B", 0.f}, {"A", 1.f}})
                .Arg(TEXT("bInFadeAudio"), false)
                .Invoke();
            cleared.push_back("camera_fade");
        } catch (...) {}
    }
    if (!partitionOnly && stuckViewTarget) {
        try {
            AH::FunctionCall vt(controller, TEXT("/Script/Engine.PlayerController:SetViewTargetWithBlend"));
            vt.Arg(TEXT("NewViewTarget"), pawn)
              .Arg(TEXT("BlendTime"), 0.0f)
              .Arg(TEXT("BlendFunc"), static_cast<uint8>(0))
              .Arg(TEXT("BlendExp"), 0.0f)
              .Arg(TEXT("bLockOutgoing"), false)
              .Invoke();
            cleared.push_back("view_target");
        } catch (...) {}
    }

    std::string summary;
    for (const auto& item : cleared) summary += (summary.empty() ? "" : ", ") + item;
    const auto who = PS::CharacterLoadAudit::Current.Character.empty()
        ? std::string("(local)") : PS::CharacterLoadAudit::Current.Character;
    PS::ConsolidatedLog<LogLevel::Normal>(
        STR("[RuneSchema] [PLAYER-CONTROL][RESTORED] character='{}' cleared=[{}] (input_mode='{}')\n"),
        PS::ToWideSafe(who), PS::ToWideSafe(summary), PS::ToWideSafe(inputMode.empty() ? "None" : inputMode));
}

// Local game thread only. Streaming sources have a native three-second
// lifespan, even if this pawn is replaced or the game enters another map.
inline EntryGround::WorldReadiness g_worldReadiness;
inline WeakObjectHandle g_readinessWorld;

// A local controller may miss the mainland ready transition even after
// streaming and support have been verified. Never change the GameState,
// dispatch a restore/replication callback, or grant another pawn readiness.
namespace LocalReady {
namespace Contract = DragonWilds::ReflectedContract;
inline EntryGround::LocalLanding landing;
inline CellProbe retrySource;

inline FBoolProperty* Bit(UObject* object, const TCHAR* key) {
    if (!Usable(object)) return nullptr;
    auto* type = object->GetClassPrivate();
    auto* field = CastField<FBoolProperty>(type->GetPropertyByNameInChain(key));
    return Contract::Fits(field,type->GetPropertiesSize()) ? field : nullptr;
}

inline bool SaveIdle(UObject* pawn, Network::Role role) {
    auto* library = FindObj(TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"));
    auto* type = AH::ResolveClass(TEXT("/Script/SPUD.SpudSubsystem"));
    if (!library || !type) return false;
    AH::FunctionCall get(library,TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetGameInstanceSubsystem"));
    get.Arg(TEXT("ContextObject"),pawn).Arg(TEXT("Class"),type).Invoke();
    auto* spud = get.Result<UObject*>();
    // Remote clients can lack a local world save. Do not require the server's
    // ActiveState on a client, but never write during a known restore/teardown.
    if (!spud) return role == Network::Role::Client;
    if (!Usable(spud) || !spud->IsA(type) || spud->GetWorld()!=pawn->GetWorld()) return false;
    auto* restoring = Bit(spud,TEXT("IsRestoringState"));
    auto* teardown = Bit(spud,TEXT("bIsTearingDown"));
    return restoring && teardown && !restoring->GetPropertyValueInContainer(spud) &&
        !teardown->GetPropertyValueInContainer(spud) &&
        (role==Network::Role::Client || Usable(AH::GetObjectRef(spud,TEXT("ActiveState"))));
}

inline bool Completed(UObject* pawn, UWorld* world) {
    auto* aware = AH::GetObjectRef(pawn,TEXT("WorldPartitionAwareComponent"));
    if (!Usable(aware) || aware->GetWorld()!=world) return false;
    AH::FunctionCall owner(aware,TEXT("/Script/Engine.ActorComponent:GetOwner"));
    owner.Invoke();
    if (owner.Result<UObject*>()!=pawn) return false;
    auto* subsystem = AH::GetObjectRef(aware,TEXT("WorldPartitionSubsystem"));
    if (!Usable(subsystem) || subsystem->GetWorld()!=world) return false;
    auto* query = subsystem->GetFunctionByNameInChain(TEXT("IsAllStreamingCompleted"));
    auto* result = query ? CastField<FBoolProperty>(query->GetReturnProperty()) : nullptr;
    if (!result || query->GetPathName()!=TEXT("/Script/Engine.WorldPartitionSubsystem:IsAllStreamingCompleted") ||
        Contract::Count(query)!=1 || !Contract::Output(result,query) || !result->IsNativeBool() ||
        result->GetSize()!=sizeof(bool)) return false;
    AH::FunctionCall complete(subsystem,query);
    complete.Invoke();
    return complete.Result<bool>();
}

// Work on a value snapshot. Never call engine functions under the registry lock.
inline std::vector<std::string> LocalLevelsAt(const std::string& path, double x, double y, std::optional<double> z) {
    std::vector<std::string> packages;
    std::lock_guard lock(MapRegistry::Lock);
    for (const auto& [key,area] : MapRegistry::Areas) {
        bool covered = false;
        if (z) {
            covered = CustomEntry::Covers(area,path,{x,y},*z,std::views::values(MapRegistry::Areas));
        } else if (CustomEntry::HasTerrain(area) && !path.empty() && MapAreas::SameWorld(area.World,path)) {
            if (area.Contains({x,y})) covered = true;
            else if (area.Mainland->Layer && !area.Group.empty()) {
                for (const auto& member : std::views::values(MapRegistry::Areas)) {
                    if (member.Contains({x,y}) && CustomEntry::SharesFloor(area,member,std::views::values(MapRegistry::Areas))) {
                        covered = true;
                        break;
                    }
                }
            }
        }
        if (!covered) continue;
        const auto& region = *area.Mainland;
        if (!region.Level.empty()) packages.push_back(ToLower(MapAreas::NormalizeMainlandLevelPackage(region.Level)));
        for (const auto& item : region.Levels)
            packages.push_back(ToLower(MapAreas::NormalizeMainlandLevelPackage(item.Level)));
    }
    return packages;
}

inline std::vector<std::string> LocalLevels(UObject* pawn, const std::string& path) {
    const auto pos = AH::GetActorLocation(static_cast<AActor*>(pawn));
    return LocalLevelsAt(path, pos.X(), pos.Y(), pos.Z());
}

// Fast path during incremental AddToWorld: when the blocking floor component
// directly supporting the player already belongs to the requested custom
// level's LoadedLevel (with bShouldBeVisible=true), we do not need to hold the
// player waiting for unrelated distant actors/foliage to finish registering.
inline bool LoadedFloor(UWorld* world, std::vector<std::string> required, UObject* surface) {
    if (!Usable(surface) || required.empty() || required.size()>128) return false;
    auto* type = world->GetClassPrivate();
    auto* field = CastField<FArrayProperty>(type->GetPropertyByNameInChain(TEXT("StreamingLevels")));
    if (!Contract::Fits(field,type->GetPropertiesSize())) return false;
    auto* inner = CastField<FObjectProperty>(field->GetInner());
    if (!inner || inner->GetElementSize()!=sizeof(UObject*) || !inner->GetPropertyClass() ||
        inner->GetPropertyClass()->GetPathName()!=TEXT("/Script/Engine.LevelStreaming")) return false;
    FScriptArrayHelper levels(field,field->ContainerPtrToValuePtr<void>(world));
    if (levels.Num()<1 || levels.Num()>4096) return false;
    for (int i=0; i<levels.Num(); ++i) {
        auto* stream = inner->GetObjectPropertyValue(levels.GetRawPtr(i));
        if (!Usable(stream) || !stream->IsA(inner->GetPropertyClass().Get())) continue;
        auto* cls = stream->GetClassPrivate();
        auto* pkg = CastField<FNameProperty>(cls->GetPropertyByNameInChain(TEXT("PackageNameToLoad")));
        if (!Contract::Fits(pkg,cls->GetPropertiesSize()) || pkg->GetElementSize()!=sizeof(FName)) continue;
        std::string name = ToLower(RC::to_string(pkg->ContainerPtrToValuePtr<FName>(stream)->ToString()));
        if (name.empty() || name == "none") {
            try {
                if (auto* fn = stream->GetFunctionByNameInChain(TEXT("GetWorldAssetPackageFName"))) {
                    AH::FunctionCall getPkg(stream, fn);
                    getPkg.Invoke();
                    name = ToLower(RC::to_string(getPkg.Result<FName>().ToString()));
                }
            } catch (...) {}
        }
        if (std::find(required.begin(),required.end(),name)==required.end()) continue;
        auto* wanted = Bit(stream,TEXT("bShouldBeVisible"));
        auto* level = AH::GetObjectRef(stream,TEXT("LoadedLevel"));
        if (!wanted || !wanted->GetPropertyValueInContainer(stream) || !Usable(level)) continue;
        auto* owner = surface;
        for (int depth=0; depth<8 && Usable(owner); ++depth) {
            if (owner==level) return true;
            owner=owner->GetOuterPrivate();
        }
    }
    return false;
}

// World Partition completion by itself says nothing about explicitly mounted
// sublevels. Require every declared local package to be loaded and visible.
// Run only at a potential handoff, never per tick or on the normal walking path.
inline bool Visible(UWorld* world, std::vector<std::string> required, UObject* surface) {
    bool matched = !surface;
    if (required.empty() || required.size()>128) return false;
    auto* type = world->GetClassPrivate();
    auto* field = CastField<FArrayProperty>(type->GetPropertyByNameInChain(TEXT("StreamingLevels")));
    if (!Contract::Fits(field,type->GetPropertiesSize())) return false;
    auto* inner = CastField<FObjectProperty>(field->GetInner());
    if (!inner || inner->GetElementSize()!=sizeof(UObject*) || !inner->GetPropertyClass() ||
        inner->GetPropertyClass()->GetPathName()!=TEXT("/Script/Engine.LevelStreaming")) return false;
    FScriptArrayHelper levels(field,field->ContainerPtrToValuePtr<void>(world));
    if (levels.Num()<1 || levels.Num()>4096) return false;
    for (int i=0; i<levels.Num(); ++i) {
        auto* stream = inner->GetObjectPropertyValue(levels.GetRawPtr(i));
        if (!Usable(stream) || !stream->IsA(inner->GetPropertyClass().Get())) continue;
        auto* cls = stream->GetClassPrivate();
        auto* pkg = CastField<FNameProperty>(cls->GetPropertyByNameInChain(TEXT("PackageNameToLoad")));
        if (!Contract::Fits(pkg,cls->GetPropertiesSize()) || pkg->GetElementSize()!=sizeof(FName)) continue;
        std::string name = ToLower(RC::to_string(pkg->ContainerPtrToValuePtr<FName>(stream)->ToString()));
        if (name.empty() || name == "none") {
            try {
                if (auto* fn = stream->GetFunctionByNameInChain(TEXT("GetWorldAssetPackageFName"))) {
                    AH::FunctionCall getPkg(stream, fn);
                    getPkg.Invoke();
                    name = ToLower(RC::to_string(getPkg.Result<FName>().ToString()));
                }
            } catch (...) {}
        }
        if (std::find(required.begin(),required.end(),name)==required.end()) continue;
        auto* level = AH::GetObjectRef(stream,TEXT("LoadedLevel"));
        auto* visible = Bit(level,TEXT("bIsVisible"));
        auto* wanted = Bit(stream,TEXT("bShouldBeVisible"));
        if (!visible || !wanted || !visible->GetPropertyValueInContainer(level) ||
            !wanted->GetPropertyValueInContainer(stream)) continue;
        // An unrelated island or a persistent-world prop is not evidence for
        // this entry. Follow the hit component through its owner to the level.
        if (surface && !matched) {
            auto* owner = surface;
            for (int depth=0; depth<8 && Usable(owner); ++depth) {
                if (owner==level) { matched=true; break; }
                owner=owner->GetOuterPrivate();
            }
        }
        std::erase(required,name);
        if (required.empty()) return matched;
    }
    return false;
}

inline const char* Commit(UObject* ctrl, UObject* pawn, UWorld* world, uint64_t serial) {
    if (!IsInGameThreadRaw() || Storefront::IsDedicatedServer() || serial!=g_generation ||
        !IsGameplayWorld(world) || !Usable(ctrl) || !Usable(pawn) || HoldingArrival(pawn) ||
        pawn->GetWorld()!=world || ctrl->GetWorld()!=world || !IsLocalGameplayController(ctrl))
        return "context";
    const auto path = RC::to_string(world->GetPathName());
    if (path!="/Game/Maps/World/L_World.L_World") return "other-map";
    const auto local = LocalLevels(pawn,path);
    if (!local.empty()) {
        if (!Visible(world,local)) return "region-streaming";
        const auto terrain = ProbeIslandFloor(pawn,world);
        if (!terrain || !terrain->Supported(10.0)) return "region-ground";
    }
    const auto net = Network::Detect(ctrl);
    if (net.World!=world || !Network::HasLocalPresentation(net.Mode)) return "network";
    if (ReadBool(ctrl,TEXT("bCinematicMode"),false)) return "cinematic";
    for (auto* name : {TEXT("/Script/Engine.Controller:IsMoveInputIgnored"),
                       TEXT("/Script/Engine.Controller:IsLookInputIgnored")}) {
        AH::FunctionCall ignored(ctrl,name);
        ignored.Invoke();
        if (ignored.Result<bool>()) return "input-held";
    }
    const bool complete = Completed(pawn,world);
    if (!complete) return "streaming";
    const bool idle = SaveIdle(pawn,net.Mode);
    if (!idle) return "save-busy";
    const auto current = ObservePlayer(ctrl,pawn,world,true);
    const bool same = serial==g_generation && g_watchedPawn.Get()==pawn &&
        g_watchedController.Get()==ctrl && g_readinessWorld.Get()==world;
    if (!current || !EntryGround::LocalLanding::Allows(net.Mode,complete,idle,same,*current))
        return "changed";
    auto* ready = Bit(pawn,TEXT("bWorldLoadedAroundCharacter"));
    if (!ready || ready->HasAnyPropertyFlags(CPF_Net) || ready->GetPropertyValueInContainer(pawn))
        return "field";
    ready->SetPropertyValueInContainer(pawn,true);
    return ready->GetPropertyValueInContainer(pawn) ? "confirmed" : "readback-failed";
}

inline void Apply(UObject* ctrl,UObject* pawn,UWorld* world,uint64_t serial,const TCHAR* via) noexcept {
    try {
        const auto result = Commit(ctrl,pawn,world,serial);
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][LOCAL-READY] via={} result={} first_player_unchanged=true\n"),
            via,PS::ToWideSafe(result));
    } catch (...) {
        PS::ConsolidatedLog<LogLevel::Warning>(
            STR("[RuneSchema] [PLAYER-CONTROL][LOCAL-READY] Readiness checks unavailable. Native handling retained.\n"));
    }
}

inline void Arm(const CellProbe& request,UObject* pawn,UWorld* world,uint64_t now,uint64_t serial) noexcept {
    if (serial!=g_generation || !Usable(request.source.Get()) || !Usable(pawn) || pawn->GetWorld()!=world) return;
    retrySource = request;
    landing.Begin(now,serial,ProbeGroundBelowPawn(pawn,world));
}

// Reuse only the two streaming requests already budgeted by WorldReadiness.
// A UI, travel, rearm, changed ground or an expired source discards the proof.
inline void CheckRetry(UObject* ctrl,UObject* pawn,UWorld* world,
                       const std::optional<Readiness>& state,uint64_t now) noexcept {
    if (!landing.active) return;
    if (!state || !EntryGround::LocalLanding::Walking(*state) || landing.generation!=g_generation ||
        HoldingArrival(pawn) || g_readinessWorld.Get()!=world || now-landing.started>=3000) {
        landing = {};
        return;
    }
    const auto serial = landing.generation;
    const auto floor = ProbeGroundBelowPawn(pawn,world);
    const bool activated = retrySource.attempted && retrySource.Activated(world,pawn);
    if (landing.Confirm(now,g_generation,*state,floor,activated))
        Apply(ctrl,pawn,world,serial,TEXT("stream-recheck"));
}
} // namespace LocalReady

inline void FollowWorldReadiness(UObject* ctrl, UObject* pawn, UWorld* world,
                                 const Readiness& state, uint64_t now) noexcept {
    using EntryGround::FollowUp;
    if (!g_worldReadiness.pending && state.world) return;
    if (!Usable(world) || g_readinessWorld.Get() != world || Storefront::IsDedicatedServer()) return;
    const auto started = g_worldReadiness.started;
    const auto attempts = g_worldReadiness.attempts;
    const auto action = g_worldReadiness.Observe(now, state);
    if (action == FollowUp::None) return;
    if (action == FollowUp::Exhausted) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][WORLD-WAIT] stream attempts={} stopped after {} ms. Awaiting native readiness.\n"),
            attempts, now - started);
        return;
    }
    // Do not replace a cinematic, an open UI, a travel or an island hold.
    if (HoldingArrival(pawn) || ReadBool(ctrl,TEXT("bCinematicMode"),false) ||
        IsMoveOrLookIgnored(ctrl,TEXT("/Script/Engine.Controller:IsMoveInputIgnored")) ||
        IsMoveOrLookIgnored(ctrl,TEXT("/Script/Engine.Controller:IsLookInputIgnored"))) return;
    try {
        if (action == FollowUp::Stream) {
            const auto attempt = g_worldReadiness.attempts;
            CellProbe request;
            const auto serial = g_generation;
            request.Activated(world,pawn,3.f);
            const bool queued = Usable(request.source.Get());
            if (!queued) request.Retire();
            else LocalReady::Arm(request,pawn,world,now,serial);
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][WORLD-STREAM] attempt={} queued={} duration_s=3\n"),
                attempt, queued);
            return;
        }
        bool refreshed = false;
        auto* fn = ctrl->GetFunctionByNameInChain(TEXT("RefreshInputMode"));
        if (fn && DragonWilds::ReflectedContract::Count(fn) == 0) {
            AH::FunctionCall(ctrl,fn).Invoke();
            refreshed = true;
        }
        if (action == FollowUp::RefreshAfterLanding) {
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][LANDING-INPUT] elapsed_ms={} world_loaded=false input_refreshed={}\n"),
                now - started, refreshed);
            return;
        }
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][WORLD-READY] elapsed_ms={} attempts={} input_refreshed={}\n"),
            now - started, attempts, refreshed);
    } catch (...) {
        PS::ConsolidatedLog<LogLevel::Warning>(
            STR("[RuneSchema] [PLAYER-CONTROL][WORLD-WAIT] Native follow-up unavailable. Retaining game handling.\n"));
    }
}

inline void ArmSettleCheck(UObject* controller, UObject* pawn, bool freezeWatchdogOnly = false) noexcept;

// Both cooked actors send a deferred notification. Its only effect is to
// bring forward a check for this client's current pawn. Old paks, a missed
// overlap or an unloaded coordinator still have the normal native watchdog.
inline void OnRegionReadiness(UObject* source, UFunction* fn) {
    if (Storefront::IsDedicatedServer() || !Usable(source) ||
        fn->GetOuterPrivate()!=source->GetClassPrivate()) return;
    const auto cls = source->GetClassPrivate()->GetPathName();
    const bool volume = cls==TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume.BP_RegionBridgeVolume_C");
    if (!volume && cls!=TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator.BP_RegionBridgeCoordinator_C")) return;
    auto* world = source->GetWorld();
    auto* ctrl = g_watchedController.Get();
    auto* pawn = g_watchedPawn.Get();
    if (!Usable(ctrl) || !Usable(pawn) || !pawn->IsA<AActor>() || world!=g_readinessWorld.Get() ||
        ctrl->GetWorld()!=world || pawn->GetWorld()!=world || HoldingArrival(pawn) ||
        ReadBool(pawn,TEXT("bWorldLoadedAroundCharacter"),true) ||
        DragonWilds::ReflectedContract::Count(fn)!=0) return;
    const auto serial = g_generation;
    if (volume) {
        AH::FunctionCall overlap(source,TEXT("/Script/Engine.Actor:IsOverlappingActor"));
        overlap.Arg(TEXT("Other"),pawn).Invoke();
        if (!overlap.Result<bool>()) return;
    } else {
        const auto path = RC::to_string(world->GetPathName());
        if (LocalReady::LocalLevels(pawn,path).empty()) return;
    }
    const auto state = ObservePlayer(ctrl,pawn,world,true);
    if (!state || state->world || !state->gameplay || serial!=g_generation ||
        ctrl!=g_watchedController.Get() || pawn!=g_watchedPawn.Get() || world!=g_readinessWorld.Get()) return;
    // Never restart a running settle pass or replenish a consumed retry.
    if (g_tick!=Hook::ERROR_ID) return;
    if (state->PartitionWait()) ArmSettleCheck(ctrl,pawn,true);
    else if (!g_worldReadiness.RequestRegionCheck(GetTickCount64(),*state)) return;
    PS::ConsolidatedLog<LogLevel::Normal>(
        STR("[RuneSchema] [PLAYER-CONTROL][REGION-CHECK] event={} queued local verification.\n"),
        volume ? TEXT("overlap") : TEXT("shown"));
}

inline void EnsureMidSessionFreezeGuard(UObject* controller, UObject* pawn) noexcept {
    if (Storefront::IsDedicatedServer() || !IsLocalGameplayController(controller) || !Usable(pawn)) return;
    auto* world = controller->GetWorld();
    std::lock_guard lock(g_mutex);
    if (g_watchedController.Get() != controller || g_watchedPawn.Get() != pawn || g_readinessWorld.Get() != world) {
        g_borderTrace = {};
        g_worldReadiness = {};
        LocalReady::landing = {};
        g_readinessWorld = WeakObject(world);
    }
    g_watchedController = WeakObject(controller);
    g_watchedPawn = WeakObject(pawn);
    g_frozenSinceMs = 0;
    if (g_freezeGuardTick != Hook::ERROR_ID) return;
    Hook::FCallbackOptions options{};
    options.OwnerModName = TEXT("RuneSchema");
    options.HookName = TEXT("PlayerControlFreezeGuard");
    g_freezeGuardTick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
        PS::DeferredHookCleanup::Scope cleanupScope;
        const uint64_t now = GetTickCount64();
        if (now - g_lastFreezeCheckMs.load(std::memory_order_relaxed) < 1000) return;
        UObject* ctrl = nullptr;
        UObject* pwn = nullptr;
        {
            std::lock_guard lk(g_mutex);
            if (g_freezeGuardTick == Hook::ERROR_ID) return;
            if (now - g_lastFreezeCheckMs.load(std::memory_order_relaxed) < 1000) return;
            g_lastFreezeCheckMs.store(now,std::memory_order_relaxed);
            // Skip while the initial entry settle check is actively managing this pawn.
            if (g_tick != Hook::ERROR_ID) return;
            ctrl = g_watchedController.Get();
            pwn = g_watchedPawn.Get();
            if (!Usable(ctrl) || !Usable(pwn) || !IsGameplayWorld(ctrl->GetWorld())) {
                g_watchedController = {};
                g_watchedPawn = {};
                g_frozenSinceMs = 0;
                PS::DeferredHookCleanup::Retire(std::exchange(g_freezeGuardTick, Hook::ERROR_ID));
                return;
            }
        }
        if (!IsLocalGameplayController(ctrl)) return;
        if (TryGetObjectRef(ctrl, TEXT("Pawn")) != pwn) return;
        auto* world = ctrl->GetWorld();
        const auto state = ObservePlayer(ctrl, pwn, world, true, now);
        LocalReady::CheckRetry(ctrl,pwn,world,state,now);
        if (state) FollowWorldReadiness(ctrl, pwn, world, *state, now);
        if (!state || (!state->movementNone && !state->frozen && !state->noInput)) {
            std::lock_guard lk(g_mutex);
            g_frozenSinceMs = 0;
            return;
        }
        uint64_t frozenDuration = 0;
        {
            std::lock_guard lk(g_mutex);
            if (g_frozenSinceMs == 0) g_frozenSinceMs = now;
            frozenDuration = now - g_frozenSinceMs;
        }
        if (state->PartitionWait() || frozenDuration >= 2500) ArmSettleCheck(ctrl, pwn, true);
    }, options);
}

inline void ArmSettleCheck(UObject* controller, UObject* pawn, bool freezeWatchdogOnly) noexcept {
    if (Storefront::IsDedicatedServer() || !IsLocalGameplayController(controller) || !Usable(pawn)) return;
    EnsureMidSessionFreezeGuard(controller, pawn);
    std::lock_guard lock(g_mutex);
    if (freezeWatchdogOnly && g_tick != Hook::ERROR_ID) {
        // A border crossing can interrupt the scheduled six-second follow-up.
        // Sample the new freeze immediately, with no old ground evidence.
        g_nextSampleMs = GetTickCount64();
        g_ground = {};
        ++g_generation;
        return;
    }
    g_pendingController = WeakObject(controller);
    g_pendingPawn = WeakObject(pawn);
    g_pendingWorld = WeakObject(controller->GetWorld());
    g_cells = {};
    g_armedAtMs = GetTickCount64();
    g_watchdogOnly = freezeWatchdogOnly;
    g_nextSampleMs = g_armedAtMs;
    g_ground = {};
    ++g_generation;
    if (g_tick != Hook::ERROR_ID) return;
    Hook::FCallbackOptions options{};
    options.OwnerModName = TEXT("RuneSchema");
    options.HookName = TEXT("PlayerControlSettleCheck");
    g_tick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
        PS::DeferredHookCleanup::Scope cleanupScope;
        const auto now = GetTickCount64();
        UObject *ctrl, *pwn;
        UWorld* world;
        uint64_t generation, elapsed, normalDelay;
        EntryGround::RecoveryGate gate;
        CellProbe cells;
        const auto finish = [&] {
            g_pendingController = {};
            g_pendingPawn = {};
            g_pendingWorld = {};
            PS::DeferredHookCleanup::Retire(std::exchange(g_tick, Hook::ERROR_ID));
        };
        {
            std::unique_lock lk(g_mutex);
            if (g_tick == Hook::ERROR_ID) return;
            if (now - g_armedAtMs >= EntryGround::TimeoutMs) {
                const bool report = !g_watchdogOnly;
                cells = g_cells;
                g_cells = {};
                finish();
                lk.unlock();
                cells.Retire();
                if (report) PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PLAYER-CONTROL][DEFERRED] Entry readiness and stable ground were not confirmed. Native locks retained.\n"));
                return;
            }
            if (now < g_nextSampleMs) return;
            g_nextSampleMs = now + EntryGround::IntervalMs;
            ctrl = g_pendingController.Get();
            pwn = g_pendingPawn.Get();
            world = static_cast<UWorld*>(g_pendingWorld.Get());
            if (!Usable(ctrl) || !Usable(pwn) || !Usable(world)) return finish();
            if (HoldingArrival(pwn)) {
                g_armedAtMs = now;
                return;
            }
            generation = g_generation;
            elapsed = now - g_armedAtMs;
            normalDelay = g_watchdogOnly ? 3000 : 1500;
            gate = g_ground;
            cells = g_cells;
        }
        // Reflected calls can synchronously arm another check. Never hold g_mutex across them.
        Readiness observed{};
        const auto path = PollRecovery(gate, cells, now, elapsed, ctrl, pwn, world, true, observed, normalDelay);
        bool late;
        {
            std::lock_guard lk(g_mutex);
            if (generation != g_generation) return;
            g_ground = gate;
            g_cells = cells;
            if (path == Path::Wait) return;
            late = observed.PartitionWait() || g_watchdogOnly || elapsed >= 6000;
            if (late) {
                g_cells = {};
                finish();
            } else {
                g_ground = {};
                g_nextSampleMs = g_armedAtMs + 6000;
            }
        }
        if (observed.PartitionWait()) {
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][GROUND-CONFIRMED] elapsed_ms={} cells=activated floor=stable\n"), elapsed);
        }
        bool released = false;
        InspectAndRestore(ctrl, pwn, late, path, observed, released);
        if (observed.PartitionWait() && Usable(ctrl) && Usable(pwn) && TryGetObjectRef(ctrl,TEXT("Pawn")) == pwn) {
            const auto mode = ReadMovementMode(TryGetObjectRef(pwn,TEXT("CharacterMovement")));
            const bool loaded = ReadBool(pwn,TEXT("bWorldLoadedAroundCharacter"),false);
            if (!loaded && (mode == 1 || mode == 2) && g_watchedPawn.Get() == pwn &&
                g_watchedController.Get() == ctrl && g_readinessWorld.Get() == world && generation == g_generation) {
                g_worldReadiness.AfterLanding(now);
                // The partition release required three stable capsule samples. Recheck
                // this same source after unfreezing, before retiring its anchor.
                if (released && cells.attempted && cells.Activated(world,pwn)) {
                    const auto floor = ProbeGroundBelowPawn(pwn,world);
                    if (floor && floor->Supported(10.0))
                        LocalReady::Apply(ctrl,pwn,world,generation,TEXT("partition-release"));
                }
            }
            PS::ConsolidatedLog<LogLevel::Normal>(
                STR("[RuneSchema] [PLAYER-CONTROL][GROUND-RESULT] movement_mode={} world_loaded={} input_mode='{}'\n"),
                mode,ReadBool(pwn,TEXT("bWorldLoadedAroundCharacter"),false),PS::ToWideSafe(ReadInputModeTag(ctrl)));
        }
        if (late) cells.Retire();
    }, options);
}

// Only active while a remote player has requested a residual MOVE_None repair.
// Each player must establish support independently on the authority's own ticks.
struct AuthorityCheck {
    WeakObjectHandle controller, pawn, world;
    uint64_t started, next;
    EntryGround::RecoveryGate ground{};
    CellProbe cells{};

    bool Pending(uint64_t now) noexcept {
        if (now - started >= EntryGround::TimeoutMs) return false;
        if (now < next) return true;
        next = now + EntryGround::IntervalMs;
        auto* ctrl = controller.Get();
        auto* actor = pawn.Get();
        auto* level = static_cast<UWorld*>(world.Get());
        try {
            if (!Usable(ctrl) || !Usable(actor) || !Usable(level) ||
                ctrl->GetWorld() != level || actor->GetWorld() != level ||
                AH::GetObjectRef(ctrl, TEXT("Pawn")) != actor) return false;
            auto* movement = AH::GetObjectRef(actor, TEXT("CharacterMovement"));
            Readiness observed{};
            const auto path = PollRecovery(ground, cells, now, now - started, ctrl, actor, level, false, observed);
            if (observed.Route() != Path::Wait && !observed.movementNone && !observed.frozen) return false;
            if (path == Path::Wait) return true;
            AH::FunctionCall authority(actor, TEXT("/Script/Engine.Actor:HasAuthority"));
            authority.Invoke();
            if (!authority.Result<bool>() || ObservePlayer(ctrl, actor, level, false) != observed ||
                AH::GetObjectRef(actor, TEXT("CharacterMovement")) != movement) return false;
            if (observed.frozen && (path != Path::Stalled || !RepairPartitionFreeze(ctrl, actor, level, false))) return false;
            if (observed.frozen)
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PLAYER-CONTROL][SERVER-UNLOCK][RELEASED] cleared=[partition_freeze]\n"));
            if (ReadMovementMode(movement) != 0) return false;
            AH::FunctionCall setMode(movement, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
            setMode.Arg(TEXT("NewMovementMode"), std::uint8_t{1}).Arg(TEXT("NewCustomMode"), std::uint8_t{0}).Invoke();
            if (ReadMovementMode(movement) == 1)
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PLAYER-CONTROL][SERVER-UNLOCK][RELEASED] cleared=[movement_none]\n"));
        } catch (...) {}
        return false;
    }
};
inline std::vector<AuthorityCheck> g_authorityChecks;
inline Hook::GlobalCallbackId g_authorityTick = Hook::ERROR_ID;

inline void QueueAuthorityCheck(UObject* controller, UObject* pawn, UWorld* world) {
    std::lock_guard lock(g_mutex);
    for (const auto& check : g_authorityChecks)
        if (check.controller.Get() == controller && check.pawn.Get() == pawn && check.world.Get() == world) return;
    if (g_authorityTick == Hook::ERROR_ID) {
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("PlayerControlAuthorityCheck");
        g_authorityTick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
            PS::DeferredHookCleanup::Scope cleanupScope;
            std::vector<AuthorityCheck> checks;
            {
                std::lock_guard lk(g_mutex);
                if (g_authorityTick == Hook::ERROR_ID) return;
                checks.swap(g_authorityChecks);
            }
            const auto now = GetTickCount64();
            std::erase_if(checks, [now](AuthorityCheck& pending) {
                if (pending.Pending(now)) return false;
                pending.cells.Retire();
                return true;
            });
            std::lock_guard lk(g_mutex);
            if (g_authorityTick == Hook::ERROR_ID) return;
            if (g_authorityChecks.empty()) checks.swap(g_authorityChecks);
            else g_authorityChecks.insert(g_authorityChecks.end(), checks.begin(), checks.end());
            if (g_authorityChecks.empty()) {
                PS::DeferredHookCleanup::Retire(std::exchange(g_authorityTick, Hook::ERROR_ID));
            }
        }, options);
        if (g_authorityTick == Hook::ERROR_ID) throw std::runtime_error("Server movement check unavailable.");
    }
    g_authorityChecks.push_back({WeakObject(controller), WeakObject(pawn), WeakObject(world), GetTickCount64(), 0});
}
} // namespace Detail

inline void OnPossessionObserved(RC::Unreal::UObject* controller, RC::Unreal::UObject* pawn) noexcept {
    try { Detail::WatchArrival(controller, pawn); } catch (...) {}
    Detail::ArmSettleCheck(controller, pawn);
}

inline void Start() noexcept {
    if (Detail::g_route) return;
    Detail::g_route = ProcessEventDispatch::Add(
        ProcessEventDispatch::Phase::Post,
        {TEXT("HandlePossessedPawnChanged"), TEXT("ClientRestart"), TEXT("OnRep_Controller"), TEXT("ReceivePossessed"), TEXT("BP_OnPlayerControllerReady"), TEXT("FreezeCharacter"), TEXT("RS_RequestLocalReadiness")},
        "PlayerControlRecovery",
        [](RC::Unreal::Hook::TCallbackIterationData<void>&, RC::Unreal::UObject* source,
           RC::Unreal::UFunction* fn, void* params) {
            // Possession-like menu events can precede the first UGameEngine tick.
            if (!fn || !RC::Unreal::IsInGameThreadRaw() || Detail::g_processingArrival ||
                !Detail::Usable(source) || !Detail::IsGameplayWorld(source->GetWorld())) return;
            try {
                using namespace RC::Unreal;
                static const FName fnLocalReadiness(TEXT("RS_RequestLocalReadiness"), FNAME_Add);
                static const FName fnFreezeChar(TEXT("FreezeCharacter"), FNAME_Add);
                static const FName fnPossessedChanged(TEXT("HandlePossessedPawnChanged"), FNAME_Add);
                const FName fnName = fn->GetFName();
                if (fnName == fnLocalReadiness) {
                    Detail::OnRegionReadiness(source,fn);
                    return;
                }
                const bool isFreeze = (fnName == fnFreezeChar);
                RC::Unreal::UObject* ctrl = nullptr;
                RC::Unreal::UObject* pawn = nullptr;
                static PS::WeakObjectHandle cachedPcClass;
                static PS::WeakObjectHandle cachedPawnClass;
                auto* pcClass = static_cast<RC::Unreal::UClass*>(cachedPcClass.Get());
                if (!pcClass) {
                    pcClass = static_cast<RC::Unreal::UClass*>(Detail::FindObj(TEXT("/Script/Engine.PlayerController")));
                    if (pcClass) cachedPcClass.Assign(pcClass);
                }
                auto* pawnClass = static_cast<RC::Unreal::UClass*>(cachedPawnClass.Get());
                if (!pawnClass) {
                    pawnClass = static_cast<RC::Unreal::UClass*>(Detail::FindObj(TEXT("/Script/Dominion.DominionPlayerCharacter")));
                    if (pawnClass) cachedPawnClass.Assign(pawnClass);
                }
                if (params && fnName == fnPossessedChanged &&
                    fn->GetPathName() == TEXT("/Script/Dominion.SkillPerkComponent:HandlePossessedPawnChanged")) {
                    using namespace RC::Unreal;
                    auto* next = CastField<FObjectPropertyBase>(fn->FindProperty(FName(TEXT("NewPawn"),FNAME_Find)));
                    if (!DragonWilds::ReflectedContract::Input(next,fn)) return;
                    pawn = next->GetObjectPropertyValue(next->ContainerPtrToValuePtr<void>(params));
                    if (Detail::Usable(pawn)) ctrl = DragonWilds::ActorHelper::GetObjectRef(pawn,TEXT("Controller"));
                } else if (pcClass && source->IsA(pcClass)) {
                    ctrl = source;
                    pawn = DragonWilds::ActorHelper::GetObjectRef(ctrl, TEXT("Pawn"));
                } else if (pawnClass && source->IsA(pawnClass)) {
                    pawn = source;
                    ctrl = DragonWilds::ActorHelper::GetObjectRef(pawn, TEXT("Controller"));
                } else if (auto* outer = source->GetOuterPrivate(); Detail::Usable(outer) && pawnClass && outer->IsA(pawnClass)) {
                    pawn = outer;
                    ctrl = DragonWilds::ActorHelper::GetObjectRef(pawn, TEXT("Controller"));
                }
                if (Detail::Usable(ctrl) && Detail::Usable(pawn)) {
                    if (!pcClass || !pawnClass || !ctrl->IsA(pcClass) || !pawn->IsA(pawnClass)) return;
                    Detail::WatchArrival(ctrl, pawn);
                    if (!Storefront::IsDedicatedServer()) {
                        bool guardWatching = false;
                        if (isFreeze) {
                            std::lock_guard lock(Detail::g_mutex);
                            guardWatching = Detail::g_freezeGuardTick != RC::Unreal::Hook::ERROR_ID
                                && Detail::g_watchedController.Get() == ctrl
                                && Detail::g_watchedPawn.Get() == pawn;
                        }
                        if (isFreeze && guardWatching) {
                            // PlayerControlFreezeGuard is already monitoring this pawn; only arm an immediate
                            // settle tick if this freeze is an actual World Partition wait, avoiding hook churn
                            // on normal brief freezes (menus, dialogues, interactions, mount transitions).
                            const auto observed = Detail::ObservePlayer(ctrl, pawn, pawn->GetWorld(), true);
                            if (observed && observed->PartitionWait()) Detail::ArmSettleCheck(ctrl, pawn, true);
                        } else {
                            Detail::ArmSettleCheck(ctrl, pawn, isFreeze);
                        }
                    }
                }
            } catch (...) {}
        });
}

inline void SetServerUnlockTransport(Detail::ServerUnlockTransport transport) noexcept {
    std::lock_guard lock(Detail::g_unlockMutex);
    Detail::g_serverUnlockTransport = std::move(transport);
}

// Authority side of the client request: releases only the requesting player's own pawn.
// Throws with a player-facing reason when the server cannot safely release it yet.
inline std::string ServerUnlockOwnedPawn(RC::Unreal::UObject* controller, RC::Unreal::UObject* pawn) {
    using namespace RC::Unreal;
    namespace AH = DragonWilds::ActorHelper;
    if (!Detail::Usable(controller) || !Detail::Usable(pawn) || !pawn->IsA<AActor>())
        throw std::runtime_error("Movement unlock requires a live owned character.");
    auto* world = pawn->GetWorld();
    if (!world || controller->GetWorld() != world || AH::GetObjectRef(controller, TEXT("Pawn")) != pawn)
        throw std::runtime_error("Movement unlock is limited to the requester's current character.");
    {
        AH::FunctionCall authority(pawn, TEXT("/Script/Engine.Actor:HasAuthority"));
        authority.Invoke();
        if (!authority.Result<bool>()) throw std::runtime_error("Movement unlock must run on the server.");
    }
    const auto state = Detail::ObservePlayer(controller, pawn, world, false);
    if (!state || (!state->movementNone && !state->frozen)) return "No server movement repair available.";
    Detail::QueueAuthorityCheck(controller, pawn, world);
    return "Server is checking character readiness and terrain support.";
}

inline void Shutdown() noexcept {
    ProcessEventDispatch::Remove(Detail::g_route);
    if (Detail::g_arrivalTick != RC::Unreal::Hook::ERROR_ID)
        RC::Unreal::Hook::UnregisterCallback(std::exchange(Detail::g_arrivalTick, RC::Unreal::Hook::ERROR_ID));
    for (auto& entry : Detail::g_arrivals) entry.Release();
    Detail::g_arrivals.clear();
    RC::Unreal::Hook::GlobalCallbackId activeTick = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId authorityTick = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId activeGuard = RC::Unreal::Hook::ERROR_ID;
    {
        std::lock_guard lock(Detail::g_mutex);
        authorityTick = std::exchange(Detail::g_authorityTick, RC::Unreal::Hook::ERROR_ID);
        Detail::g_authorityChecks.clear();
        Detail::g_cells = {};
        ++Detail::g_generation;
        Detail::g_pendingWorld = {};
        activeTick = std::exchange(Detail::g_tick, RC::Unreal::Hook::ERROR_ID);
        activeGuard = std::exchange(Detail::g_freezeGuardTick, RC::Unreal::Hook::ERROR_ID);
        Detail::g_pendingController = {};
        Detail::g_pendingPawn = {};
        Detail::g_borderTrace = {};
        Detail::g_worldReadiness = {};
        Detail::LocalReady::landing = {};
        Detail::g_readinessWorld = {};
        Detail::g_watchedController = {};
        Detail::g_watchedPawn = {};
        Detail::g_frozenSinceMs = 0;
        Detail::g_stuckPendingSpawns.clear();
    }
    if (authorityTick != RC::Unreal::Hook::ERROR_ID) RC::Unreal::Hook::UnregisterCallback(authorityTick);
    if (activeTick != RC::Unreal::Hook::ERROR_ID) RC::Unreal::Hook::UnregisterCallback(activeTick);
    if (activeGuard != RC::Unreal::Hook::ERROR_ID) RC::Unreal::Hook::UnregisterCallback(activeGuard);
}
} // namespace PS::PlayerControlRecovery
