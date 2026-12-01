#include "Loader/DragonWildsRegionLoader.h"
#include "Helpers/String.hpp"
#include "RegionDefinitions.h"
#include "Runtime/MapRegistry.h"
#include "Runtime/NetworkContext.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Structs/Custom/FScriptSetHelper.h"
#include "Unreal/AActor.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/World.hpp"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include <array>
#include <cmath>
#include <format>
#include <optional>

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
    namespace {
        constexpr const TCHAR* MapRegionClassPath = TEXT("/Script/Dominion.MapRegion");
        constexpr const TCHAR* WorldMapSubsystemClassPath = TEXT("/Script/Dominion.WorldMapSubsystem");
        constexpr const TCHAR* RevealedMapFogComponentClassPath = TEXT("/Script/Dominion.RevealedMapFogComponent");
        constexpr const TCHAR* DominionPlayerCharacterClassPath = TEXT("/Script/Dominion.DominionPlayerCharacter");
        constexpr uint8_t SplineSpaceLocal = 0;  // ESplineCoordinateSpace::Local
        constexpr uint8_t SplineSpaceWorld = 1;  // ESplineCoordinateSpace::World
        constexpr uint8_t SplinePointLinear = 0; // ESplinePointType::Linear
        constexpr auto RegionSyncInterval = std::chrono::milliseconds(500);

        bool IsLiveObject(UObject* object) {
            return object && !object->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
        }

        UClass* ResolveClassByPathOrName(const TCHAR* preferredPath, const TCHAR* shortName) {
            if (preferredPath) {
                if (auto* direct = ActorHelper::ResolveClass(preferredPath)) {
                    return direct;
                }
            }
            if (!shortName) return nullptr;
            const FName wanted(shortName, FNAME_Find);
            if (wanted == NAME_None) return nullptr;
            UClass* found = nullptr;
            UObjectGlobals::ForEachUObject([&](UObject* candidate, int32_t, int32_t) -> LoopAction {
                if (!candidate || !candidate->IsA<UClass>()) return LoopAction::Continue;
                if (candidate->GetFName() == wanted) {
                    found = static_cast<UClass*>(candidate);
                    return LoopAction::Break;
                }
                return LoopAction::Continue;
            });
            return found;
        }

        bool InWorld(UObject* object, UWorld* world) {
            if (!object || !world) return false;
            if (object->GetWorld() == world) return true;
            for (int depth = 0; object && depth < 32; ++depth, object = object->GetOuterPrivate()) {
                if (object == world) return true;
            }
            return false;
        }

        bool IsGameplayWorld(UWorld* world) {
            if (!IsLiveObject(world)) return false;
            const auto name = world->GetName();
            if (name.find(STR("FrontEnd")) != RC::StringType::npos
                || name.find(STR("MainMenu")) != RC::StringType::npos
                || name.find(STR("Untitled")) != RC::StringType::npos) {
                return false;
            }
            return true;
        }

        UWorld* FindActiveGameplayWorld() {
            try {
                const auto ctx = PS::Network::Detect();
                if (ctx.World && IsGameplayWorld(static_cast<UWorld*>(ctx.World))) {
                    return static_cast<UWorld*>(ctx.World);
                }
            } catch (...) {}

            static auto* worldClass = ActorHelper::ResolveClass(TEXT("/Script/Engine.World"));
            if (!worldClass) return nullptr;
            TArray<UObject*> worlds;
            UECustom::UObjectGlobals::GetObjectsOfClass(worldClass, worlds, true);
            for (auto* candidate : worlds) {
                if (!IsLiveObject(candidate)) continue;
                auto* world = static_cast<UWorld*>(candidate);
                if (!IsGameplayWorld(world)) continue;
                try {
                    if (!ActorHelper::GetObjectRef(world, TEXT("OwningGameInstance"))
                        || !ActorHelper::GetObjectRef(world, TEXT("PersistentLevel"))) {
                        continue;
                    }
                } catch (...) { continue; }
                return world;
            }
            return nullptr;
        }

        UObject* FindWorldMapSubsystemForWorld(UWorld* world, UClass* subsystemClass) {
            if (!world || !subsystemClass) return nullptr;
            // Method 1: Official UE5 SubsystemBlueprintLibrary:GetWorldSubsystem.
            try {
                if (auto* lib = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                        nullptr, nullptr, TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"), false)) {
                    ActorHelper::FunctionCall call(lib, TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetWorldSubsystem"));
                    call.Arg(TEXT("ContextObject"), static_cast<UObject*>(world))
                        .Arg(TEXT("Class"), subsystemClass)
                        .Invoke();
                    if (auto* sub = call.Result<UObject*>(); IsLiveObject(sub)) {
                        return sub;
                    }
                }
            } catch (...) {}

            // Method 2: Enumerate UWorldSubsystem instances belonging to this world.
            TArray<UObject*> subsystems;
            UECustom::UObjectGlobals::GetObjectsOfClass(subsystemClass, subsystems, true);
            for (auto* candidate : subsystems) {
                if (!IsLiveObject(candidate)) continue;
                if (InWorld(candidate, world)) return candidate;
            }
            return nullptr;
        }

        FSetProperty* GetMapRegionsSetProperty(UObject* subsystem) {
            if (!IsLiveObject(subsystem)) return nullptr;
            auto* prop = CastField<FSetProperty>(
                PropertyHelper::GetPropertyByName(subsystem->GetClassPrivate(), TEXT("MapRegions")));
            if (!prop) return nullptr;
            auto* elem = CastField<FObjectPropertyBase>(prop->GetElementProp());
            if (!elem || elem->GetElementSize() != sizeof(UObject*)) return nullptr;
            return prop;
        }

        int32_t GetMapRegionsSetCount(UObject* subsystem) {
            auto* prop = GetMapRegionsSetProperty(subsystem);
            if (!prop) return -1;
            auto* scriptSet = prop->ContainerPtrToValuePtr<FScriptSet>(subsystem);
            return scriptSet ? scriptSet->Num() : -1;
        }

        // Returns true if we had to explicitly insert into WorldMapSubsystem->MapRegions.
        bool EnsureRegisteredInMapRegionsSet(UObject* subsystem, AActor* actor) {
            if (!IsLiveObject(subsystem) || !IsLiveObject(actor)) return false;
            auto* prop = GetMapRegionsSetProperty(subsystem);
            if (!prop) return false;
            auto* elem = CastField<FObjectPropertyBase>(prop->GetElementProp());
            if (auto* expectedClass = elem ? elem->GetPropertyClass().Get() : nullptr;
                expectedClass && !actor->IsA(expectedClass)) {
                return false;
            }
            UECustom::FScriptSetHelper helper(prop, prop->ContainerPtrToValuePtr<void>(subsystem));
            UObject* actorObj = actor;
            if (helper.Contains(&actorObj)) {
                return false;
            }
            helper.Add(&actorObj);
            return true;
        }

        void RemoveFromMapRegionsSet(UObject* subsystem, UObject* actorObj) {
            if (!IsLiveObject(subsystem) || !actorObj) return;
            auto* prop = GetMapRegionsSetProperty(subsystem);
            if (!prop) return;
            try {
                UECustom::FScriptSetHelper helper(prop, prop->ContainerPtrToValuePtr<void>(subsystem));
                helper.Remove(&actorObj);
            } catch (...) {}
        }

        std::optional<FVector> GetSplinePointWorldLocation(UObject* spline, int32_t index) {
            if (!IsLiveObject(spline)) return std::nullopt;
            try {
                ActorHelper::FunctionCall call(spline, TEXT("/Script/Engine.SplineComponent:GetLocationAtSplinePoint"));
                call.Arg(TEXT("PointIndex"), index)
                    .Arg(TEXT("CoordinateSpace"), SplineSpaceWorld)
                    .Invoke();
                return call.Result<FVector>();
            } catch (...) {
                return std::nullopt;
            }
        }

        int32_t GetSplinePointCount(UObject* spline) {
            if (!IsLiveObject(spline)) return -1;
            try {
                ActorHelper::FunctionCall call(spline, TEXT("/Script/Engine.SplineComponent:GetNumberOfSplinePoints"));
                call.Invoke();
                return call.Result<int32_t>();
            } catch (...) {
                return -1;
            }
        }

        void ApplySplinePoints(UObject* spline, const std::vector<FVector>& points, uint8_t coordinateSpace, UFunction* setPointTypeFn) {
            ActorHelper::FunctionCall(spline, TEXT("/Script/Engine.SplineComponent:ClearSplinePoints"))
                .Arg(TEXT("bUpdateSpline"), false).Invoke();

            for (size_t i = 0; i < points.size(); ++i) {
                ActorHelper::FunctionCall(spline, TEXT("/Script/Engine.SplineComponent:AddSplinePoint"))
                    .Arg(TEXT("Position"), points[i])
                    .Arg(TEXT("CoordinateSpace"), coordinateSpace)
                    .Arg(TEXT("bUpdateSpline"), false).Invoke();
                if (setPointTypeFn) {
                    try {
                        ActorHelper::FunctionCall(spline, setPointTypeFn)
                            .Arg(TEXT("PointIndex"), static_cast<int32>(i))
                            .Arg(TEXT("Type"), SplinePointLinear)
                            .Arg(TEXT("bUpdateSpline"), false).Invoke();
                    } catch (...) {}
                }
            }

            ActorHelper::FunctionCall(spline, TEXT("/Script/Engine.SplineComponent:SetClosedLoop"))
                .Arg(TEXT("bInClosedLoop"), true)
                .Arg(TEXT("bUpdateSpline"), true).Invoke();
        }

        std::string SummarizeClassFunctions(UClass* cls) {
            if (!cls) return "<missing>";
            std::string out;
            size_t count = 0;
            for (auto* fn : TFieldRange<UFunction>(cls, EFieldIterationFlags::Default)) {
                if (!fn) continue;
                if (count++ > 0) out += ", ";
                out += RC::to_string(fn->GetName());
                out += "(";
                size_t pcount = 0;
                for (auto* param : TFieldRange<FProperty>(fn, EFieldIterationFlags::Default)) {
                    if (!param || !param->HasAnyPropertyFlags(CPF_Parm)) continue;
                    if (pcount++ > 0) out += ", ";
                    if (param->HasAnyPropertyFlags(CPF_ReturnParm)) out += "ret:";
                    out += RC::to_string(param->GetName());
                }
                out += ")";
                if (count >= 24) {
                    out += ", ...";
                    break;
                }
            }
            return out.empty() ? "<none>" : out;
        }

        void LogRegionSubsystemDiagnosticsOnce(UWorld* world, UObject* subsystem, UClass* mapRegionClass) {
            if (!PS::PSConfig::Get()->IsRoutineNotificationEnabled("regions")) return;
            const std::array<std::pair<const TCHAR*, const TCHAR*>, 7> inspectTargets = {{
                {TEXT("/Script/Dominion.WorldMapSubsystem"), TEXT("WorldMapSubsystem")},
                {TEXT("/Script/Dominion.MapRegion"), TEXT("MapRegion")},
                {TEXT("/Script/Dominion.RevealedMapFogComponent"), TEXT("RevealedMapFogComponent")},
                {TEXT("/Script/Dominion.MapUIAPI"), TEXT("MapUIAPI")},
                {TEXT("/Script/Dominion.NotificationsSubsystem"), TEXT("NotificationsSubsystem")},
                {TEXT("/Script/Dominion.NotificationUIAPI"), TEXT("NotificationUIAPI")},
                {TEXT("/Script/Dominion.AchievementNotificationItem"), TEXT("AchievementNotificationItem")},
            }};
            for (const auto& [path, shortName] : inspectTargets) {
                auto* cls = ResolveClassByPathOrName(path, shortName);
                PS::RoutineLog("regions", STR("[diag] {} (resolved={}) UFunctions: {}\n"),
                    RC::StringType(shortName),
                    cls ? cls->GetPathName() : STR("<null>"),
                    RC::to_generic_string(SummarizeClassFunctions(cls)));
            }

            // Inspect PlayerHUD->RegionTextWidget class if live.
            if (auto* hudClass = ResolveClassByPathOrName(TEXT("/Script/Dominion.PlayerHUD"), TEXT("PlayerHUD"))) {
                TArray<UObject*> huds;
                UECustom::UObjectGlobals::GetObjectsOfClass(hudClass, huds, true);
                for (auto* hud : huds) {
                    if (!IsLiveObject(hud) || !InWorld(hud, world)) continue;
                    try {
                        if (auto* widget = ActorHelper::GetObjectRef(hud, TEXT("RegionTextWidget")); IsLiveObject(widget)) {
                            auto* wClass = widget->GetClassPrivate();
                            PS::RoutineLog("regions", STR("[diag] PlayerHUD.RegionTextWidget={} UFunctions: {}\n"),
                                wClass ? wClass->GetPathName() : STR("<null>"),
                                RC::to_generic_string(SummarizeClassFunctions(wClass)));
                        }
                    } catch (...) {}
                    break;
                }
            }

            // Inspect one vanilla MapRegion actor to confirm native spline Z, RegionID, and MapRegions membership.
            if (mapRegionClass) {
                TArray<UObject*> actors;
                UECustom::UObjectGlobals::GetObjectsOfClass(mapRegionClass, actors, true);
                auto* idProp = CastField<FByteProperty>(PropertyHelper::GetPropertyByName(mapRegionClass, TEXT("RegionID")));
                for (auto* obj : actors) {
                    if (!IsLiveObject(obj) || !InWorld(obj, world) || !obj->IsA<AActor>()) continue;
                    if (obj->HasAnyFlags(RF_Transient)) continue;
                    const auto loc = ActorHelper::GetActorLocation(static_cast<AActor*>(obj));
                    const int id = idProp ? static_cast<int>(idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj))) : -1;
                    int32_t pts = -1;
                    std::optional<FVector> pt0;
                    try {
                        if (auto* spline = ActorHelper::GetObjectRef(obj, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                            pts = GetSplinePointCount(spline);
                            if (pts > 0) pt0 = GetSplinePointWorldLocation(spline, 0);
                        }
                    } catch (...) {}
                    bool inSet = false;
                    if (auto* setProp = GetMapRegionsSetProperty(subsystem)) {
                        try {
                            UECustom::FScriptSetHelper helper(setProp, setProp->ContainerPtrToValuePtr<void>(subsystem));
                            inSet = helper.Contains(&obj);
                        } catch (...) {}
                    }
                    PS::RoutineLog("regions", STR("[diag] Vanilla MapRegion='{}' RegionID={} inSet={} actorLoc=({:.1f},{:.1f},{:.1f}) splinePts={} pt0=({:.1f},{:.1f},{:.1f})\n"),
                        obj->GetName(),
                        id,
                        inSet ? STR("true") : STR("false"),
                        loc.X(), loc.Y(), loc.Z(),
                        pts,
                        pt0 ? pt0->X() : 0.0, pt0 ? pt0->Y() : 0.0, pt0 ? pt0->Z() : 0.0);
                    break;
                }
            }
        }

        std::optional<FVector> FindLocalPlayerLocation(UWorld* world) {
            auto* playerClass = ActorHelper::ResolveClass(DominionPlayerCharacterClassPath);
            if (!playerClass) return std::nullopt;
            TArray<UObject*> players;
            UECustom::UObjectGlobals::GetObjectsOfClass(playerClass, players, true);
            for (auto* player : players) {
                if (!IsLiveObject(player) || !player->IsA<AActor>() || !InWorld(player, world)) continue;
                try {
                    ActorHelper::FunctionCall localCall(player, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                    localCall.Invoke();
                    if (!localCall.Result<bool>()) continue;
                    const auto loc = ActorHelper::GetActorLocation(static_cast<AActor*>(player));
                    if (std::isfinite(loc.X()) && std::isfinite(loc.Y()) && std::isfinite(loc.Z())) {
                        return loc;
                    }
                } catch (...) {}
            }
            return std::nullopt;
        }

        bool PointInPolygon2D(double x, double y, const std::vector<std::pair<double, double>>& poly) {
            bool inside = false;
            const size_t n = poly.size();
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                const double xi = poly[i].first, yi = poly[i].second;
                const double xj = poly[j].first, yj = poly[j].second;
                const bool intersect = ((yi > y) != (yj > y))
                    && (x < (xj - xi) * (y - yi) / ((yj - yi) != 0.0 ? (yj - yi) : 1e-12) + xi);
                if (intersect) inside = !inside;
            }
            return inside;
        }

        std::array<bool, 256> CollectUsedRegionIds(UWorld* world, UClass* mapRegionClass) {
            std::array<bool, 256> used{};
            if (!world || !mapRegionClass) return used;
            auto* idProp = CastField<FByteProperty>(PropertyHelper::GetPropertyByName(mapRegionClass, TEXT("RegionID")));
            if (!idProp) return used;
            TArray<UObject*> actors;
            UECustom::UObjectGlobals::GetObjectsOfClass(mapRegionClass, actors, true);
            for (auto* obj : actors) {
                if (!IsLiveObject(obj) || !InWorld(obj, world)) continue;
                const auto val = idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj));
                used[val] = true;
            }
            return used;
        }

        uint8_t AllocateRegionId(const PS::MapAreas::Area& area, std::array<bool, 256>& used) {
            if (area.RegionId.has_value()) {
                used[*area.RegionId] = true;
                return *area.RegionId;
            }
            if (area.JournalRegionId.has_value() && *area.JournalRegionId >= 0 && *area.JournalRegionId <= 255) {
                const auto id = static_cast<uint8_t>(*area.JournalRegionId);
                used[id] = true;
                return id;
            }
            // Prefer the highest unused bit in 1..31 so RevealedMapRegionsBitmap (UInt32) never collides
            // with vanilla's low region IDs. Fall back to 32..255 only if all 31 bits are taken.
            for (int id = 31; id >= 1; --id) {
                if (!used[static_cast<size_t>(id)]) {
                    used[static_cast<size_t>(id)] = true;
                    return static_cast<uint8_t>(id);
                }
            }
            for (int id = 32; id <= 255; ++id) {
                if (!used[static_cast<size_t>(id)]) {
                    used[static_cast<size_t>(id)] = true;
                    return static_cast<uint8_t>(id);
                }
            }
            return 31;
        }
    }

    DragonWildsRegionLoader::DragonWildsRegionLoader() : DragonWildsModLoaderBase("regions") {
        SetDisplayName(TEXT("Regions Loader"));
    }

    DragonWildsRegionLoader::~DragonWildsRegionLoader() {
        if (m_worldSyncTickId != Hook::ERROR_ID) {
            Hook::UnregisterCallback(m_worldSyncTickId);
            m_worldSyncTickId = Hook::ERROR_ID;
        }
    }

    bool DragonWildsRegionLoader::CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) {
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsRegionLoader::OnInitialize() {
        StartWorldSyncTick();
        PS::Log<LogLevel::Verbose>(STR("[regions] Region Loader initialized.\n"));
        return true;
    }

    void DragonWildsRegionLoader::StartWorldSyncTick() {
        if (m_worldSyncTickId != Hook::ERROR_ID) return;
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("RegionLoaderWorldSync");
        m_nextSyncAt = std::chrono::steady_clock::now();
        m_worldSyncTickId = Hook::RegisterEngineTickPostCallback(
            [this](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
                const auto now = std::chrono::steady_clock::now();
                if (now < m_nextSyncAt) return;
                m_nextSyncAt = now + RegionSyncInterval;
                try {
                    SyncNativeRegions();
                } catch (const std::exception& error) {
                    PS::Log<LogLevel::Warning>(STR("[regions] Native MapRegion sync error: {}\n"),
                        RC::to_generic_string(error.what()));
                }
            },
            options);
        if (m_worldSyncTickId == Hook::ERROR_ID) {
            PS::Log<LogLevel::Warning>(STR("[regions] Failed to register RegionLoaderWorldSync tick callback.\n"));
        }
    }

    void DragonWildsRegionLoader::DestroySpawnedRegions(UWorld* expectedWorld) {
        auto* subsystem = m_syncedSubsystem.Get();
        for (const auto& entry : m_spawnedRegions) {
            auto* obj = entry.Actor.Get();
            if (!IsLiveObject(obj) || !obj->IsA<AActor>()) continue;
            if (expectedWorld && !InWorld(obj, expectedWorld)) continue;
            RemoveFromMapRegionsSet(subsystem, obj);
            try {
                ActorHelper::DestroyActor(static_cast<AActor*>(obj));
            } catch (...) {}
        }
        m_spawnedRegions.clear();
    }

    namespace {
        bool InvokeObjectParamFunction(UObject* target, const TCHAR* fnName, const TCHAR* paramName, UObject* argObj) {
            if (!IsLiveObject(target) || !IsLiveObject(argObj)) return false;
            auto* fn = target->GetFunctionByNameInChain(fnName);
            if (!fn) return false;
            auto* param = CastField<FObjectPropertyBase>(fn->FindProperty(FName(paramName, FNAME_Find)));
            if (!param || !param->HasAnyPropertyFlags(CPF_Parm) || param->GetSize() != sizeof(UObject*)) return false;
            try {
                ActorHelper::FunctionCall(target, fn)
                    .Arg(paramName, argObj)
                    .Invoke();
                return true;
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR("[regions] {} call failed: {}\n"),
                    RC::StringType(fnName), RC::to_generic_string(error.what()));
                return false;
            }
        }

        bool InvokeRegionRevealed(UObject* fog, UObject* regionActor, bool isReReveal) {
            if (!IsLiveObject(fog) || !IsLiveObject(regionActor)) return false;
            auto* fn = fog->GetFunctionByNameInChain(TEXT("Client_OnRegionRevealed"));
            if (!fn) return false;
            auto* regParam = CastField<FObjectPropertyBase>(fn->FindProperty(FName(TEXT("RevealedRegion"), FNAME_Find)));
            auto* reParam = CastField<FBoolProperty>(fn->FindProperty(FName(TEXT("bIsReReveal"), FNAME_Find)));
            if (!regParam || !regParam->HasAnyPropertyFlags(CPF_Parm) || regParam->GetSize() != sizeof(UObject*)
                || !reParam || !reParam->HasAnyPropertyFlags(CPF_Parm)) {
                return false;
            }
            try {
                ActorHelper::FunctionCall(fog, fn)
                    .Arg(TEXT("RevealedRegion"), regionActor)
                    .Arg(TEXT("bIsReReveal"), isReReveal)
                    .Invoke();
                return true;
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR("[regions] Client_OnRegionRevealed call failed: {}\n"),
                    RC::to_generic_string(error.what()));
                return false;
            }
        }

        std::string ReadAudioRegionTag(UWorld* world) {
            auto* audioCls = ResolveClassByPathOrName(TEXT("/Script/Dominion.WorldAudioStateSubsystem"), TEXT("WorldAudioStateSubsystem"));
            if (!audioCls) return {};
            auto* audioSub = FindWorldMapSubsystemForWorld(world, audioCls);
            if (!IsLiveObject(audioSub)) return {};
            auto* tagProp = CastField<FStructProperty>(PropertyHelper::GetPropertyByName(audioSub->GetClassPrivate(), TEXT("CurrentMapRegionTag")));
            if (!tagProp || !tagProp->GetStruct()) return {};
            auto* nameProp = CastField<FNameProperty>(PropertyHelper::GetPropertyByName(tagProp->GetStruct().Get(), TEXT("TagName")));
            if (!nameProp) return {};
            void* tagPtr = tagProp->ContainerPtrToValuePtr<void>(audioSub);
            if (!tagPtr) return {};
            const auto name = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(tagPtr));
            return RC::to_string(name.ToString());
        }

        void SyncAudioRegionState(UWorld* world, UObject* regionActor, const std::string& regionTag) {
            if (!world || !IsLiveObject(regionActor) || regionTag.empty()) return;
            auto* audioCls = ResolveClassByPathOrName(TEXT("/Script/Dominion.WorldAudioStateSubsystem"), TEXT("WorldAudioStateSubsystem"));
            if (!audioCls) return;
            auto* audioSub = FindWorldMapSubsystemForWorld(world, audioCls);
            if (!IsLiveObject(audioSub)) return;
            try {
                if (auto* cachedProp = CastField<FObjectPropertyBase>(
                        PropertyHelper::GetPropertyByName(audioSub->GetClassPrivate(), TEXT("CachedMapRegion")))) {
                    cachedProp->SetObjectPropertyValue(cachedProp->ContainerPtrToValuePtr<void>(audioSub), regionActor);
                }
                if (auto* tagProp = CastField<FStructProperty>(
                        PropertyHelper::GetPropertyByName(audioSub->GetClassPrivate(), TEXT("CurrentMapRegionTag")));
                    tagProp && tagProp->GetStruct()) {
                    if (auto* nameProp = CastField<FNameProperty>(
                            PropertyHelper::GetPropertyByName(tagProp->GetStruct().Get(), TEXT("TagName")))) {
                        if (void* tagPtr = tagProp->ContainerPtrToValuePtr<void>(audioSub)) {
                            nameProp->SetPropertyValue(
                                nameProp->ContainerPtrToValuePtr<void>(tagPtr),
                                FName(RC::to_generic_string(regionTag), FNAME_Add));
                        }
                    }
                }
            } catch (...) {}
        }

        void EnsureQuestRegionEnumValue(const std::string& questRegion) {
            if (questRegion.empty() || questRegion.find(':') != std::string::npos) return;
            auto* questEnum = UECustom::UObjectGlobals::StaticFindObject<UEnum*>(
                nullptr, nullptr, TEXT("/Script/Dominion.EQuestRegion"), false);
            if (!questEnum) return;

            const auto toLower = [](std::string s) {
                for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                return s;
            };
            const auto needleBare = toLower(questRegion);
            const auto needleQualified = toLower("EQuestRegion::" + questRegion);

            for (const auto& pair : questEnum->GetEnumNames()) {
                const auto existing = toLower(RC::to_string(pair.Key.ToString()));
                if (existing == needleBare || existing == needleQualified) {
                    return;
                }
            }

            const int32 indexToInsertAt = questEnum->NumEnums() - 1;
            if (indexToInsertAt <= 0 || indexToInsertAt >= 255) {
                PS::Log<LogLevel::Warning>(STR("[regions] Cannot expand EQuestRegion with '{}': enum has {} entries (byte limit 255).\n"),
                    RC::to_generic_string(questRegion), questEnum->NumEnums());
                return;
            }

            const auto qualifiedWide = std::format(STR("EQuestRegion::{}"), RC::to_generic_string(questRegion));
            FEnumNamePair pair{};
            pair.Key = FName(qualifiedWide, FNAME_Add);
            pair.Value = indexToInsertAt;
            const auto inserted = questEnum->InsertIntoNames(pair, indexToInsertAt, true);
            if (inserted >= 0) {
                PS::RoutineLog("regions", STR("Expanded /Script/Dominion.EQuestRegion with '{}' (value={}).\n"),
                    RC::to_generic_string(questRegion), indexToInsertAt);
            }
        }

        std::pair<UObject*, UObject*> FindLocalMapUIAndFog(UWorld* world, const TArray<UObject*>& fogComponents) {
            UObject* bestUIAPI = nullptr;
            UObject* bestFog = nullptr;

            if (auto* uiApiClass = ResolveClassByPathOrName(TEXT("/Script/Dominion.MapUIAPI"), TEXT("MapUIAPI"))) {
                TArray<UObject*> apis;
                UECustom::UObjectGlobals::GetObjectsOfClass(uiApiClass, apis, true);
                for (auto* api : apis) {
                    if (!IsLiveObject(api)) continue;
                    try {
                        if (auto* localFog = ActorHelper::GetObjectRef(api, TEXT("LocalPlayerRevealedMapFogComponent"));
                            IsLiveObject(localFog) && InWorld(localFog, world)) {
                            bestUIAPI = api;
                            bestFog = localFog;
                            break;
                        }
                        if (!bestUIAPI && InWorld(api, world)) {
                            bestUIAPI = api;
                        }
                    } catch (...) {}
                }
            }

            if (!bestFog) {
                for (auto* fog : fogComponents) {
                    if (!IsLiveObject(fog) || !InWorld(fog, world)) continue;
                    bestFog = fog;
                    try {
                        ActorHelper::FunctionCall ownerCall(fog, TEXT("/Script/Engine.ActorComponent:GetOwner"));
                        ownerCall.Invoke();
                        if (auto* owner = ownerCall.Result<UObject*>(); IsLiveObject(owner)) {
                            if (auto* isLocalFn = owner->GetFunctionByNameInChain(TEXT("IsLocalPlayerController"))) {
                                ActorHelper::FunctionCall lc(owner, isLocalFn);
                                lc.Invoke();
                                if (lc.Result<bool>()) break;
                            }
                        }
                    } catch (...) {}
                }
            }

            return {bestUIAPI, bestFog};
        }
    }

    void DragonWildsRegionLoader::MaintainBannerReEntry(UWorld* world) {
        if (!world || m_spawnedRegions.empty()) return;

        auto* fogClass = ResolveClassByPathOrName(RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
        auto* currentRegionProp = fogClass ? CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(fogClass, TEXT("CurrentMapRegion"))) : nullptr;
        auto* bitmapProp = fogClass ? CastField<FUInt32Property>(PropertyHelper::GetPropertyByName(fogClass, TEXT("RevealedMapRegionsBitmap"))) : nullptr;
        auto* lastRevealProp = fogClass ? CastField<FDoubleProperty>(PropertyHelper::GetPropertyByName(fogClass, TEXT("LastRevealTimestamp"))) : nullptr;

        TArray<UObject*> fogComponents;
        if (fogClass) {
            UECustom::UObjectGlobals::GetObjectsOfClass(fogClass, fogComponents, true);
        }

        auto [mapUIAPI, primaryFog] = FindLocalMapUIAndFog(world, fogComponents);
        const auto now = std::chrono::steady_clock::now();

        // Geometric entry/exit tracking against the local player pawn.
        // Vanilla WorldMapSubsystem's baked mainland lookup texture stops at mainland bounds,
        // so for custom regions outside mainland (or RegionID >= 32) we dispatch the native
        // RevealedMapFogComponent + MapUIAPI region-change and banner RPCs directly.
        if (const auto playerLoc = FindLocalPlayerLocation(world)) {
            for (auto& entry : m_spawnedRegions) {
                const bool inBox = playerLoc->X() >= entry.MinX && playerLoc->X() <= entry.MaxX
                    && playerLoc->Y() >= entry.MinY && playerLoc->Y() <= entry.MaxY
                    && playerLoc->Z() >= entry.MinZ && playerLoc->Z() <= entry.MaxZ;
                const bool inBounds = inBox && (entry.Polygon.size() < 3
                    || PointInPolygon2D(playerLoc->X(), playerLoc->Y(), entry.Polygon));
                if (inBounds == entry.PlayerWasInsideBounds) continue;
                entry.PlayerWasInsideBounds = inBounds;

                auto* regionActor = entry.Actor.Get();
                if (!IsLiveObject(regionActor)) continue;

                if (!inBounds) {
                    entry.ExitedAt = now;
                    entry.RearmPending = entry.BannerOnEveryEntry;
                    PS::RoutineLog("regions", STR("Exited '{}' at ({:.1f},{:.1f},{:.1f}).\n"),
                        RC::to_generic_string(entry.Key), playerLoc->X(), playerLoc->Y(), playerLoc->Z());
                    continue;
                }

                UObject* curReg = (primaryFog && currentRegionProp)
                    ? currentRegionProp->GetObjectPropertyValue(currentRegionProp->ContainerPtrToValuePtr<void>(primaryFog))
                    : nullptr;
                const bool nativeAlreadyMatched = (curReg && curReg == regionActor);

                bool changedOk = nativeAlreadyMatched;
                bool uiNotifiedOk = false;
                bool bannerTriggered = false;
                bool isReReveal = entry.HasShownBanner;

                if (!nativeAlreadyMatched && primaryFog) {
                    changedOk = InvokeObjectParamFunction(primaryFog, TEXT("Client_OnRegionChanged"), TEXT("NewRegion"), regionActor);
                    if (mapUIAPI) {
                        uiNotifiedOk = InvokeObjectParamFunction(mapUIAPI, TEXT("NotifyRegionChange"), TEXT("MapRegion"), regionActor);
                    }
                    SyncAudioRegionState(world, regionActor, entry.RegionTag);

                    const bool cooldownReady = !entry.HasShownBanner
                        || (entry.BannerOnEveryEntry
                            && std::chrono::duration<double>(now - entry.ExitedAt).count() >= entry.BannerCooldownSeconds);
                    if (cooldownReady) {
                        if (lastRevealProp) {
                            if (auto* tsPtr = lastRevealProp->ContainerPtrToValuePtr<double>(primaryFog)) {
                                *tsPtr = 0.0;
                            }
                        }
                        bannerTriggered = InvokeRegionRevealed(primaryFog, regionActor, isReReveal);
                        if (bannerTriggered) {
                            entry.HasShownBanner = true;
                        }
                    }
                }

                UObject* postReg = (primaryFog && currentRegionProp)
                    ? currentRegionProp->GetObjectPropertyValue(currentRegionProp->ContainerPtrToValuePtr<void>(primaryFog))
                    : nullptr;
                const auto audioTag = ReadAudioRegionTag(world);

                PS::ConsolidatedLog<RC::LogLevel::Normal>(
                    STR("[RuneSchema] [regions] Entered '{}' ('{}') at ({:.0f},{:.0f},{:.0f}) | changed={} ui={} banner={}({}) currentRegion='{}' audioTag='{}'\n"),
                    RC::to_generic_string(entry.Key),
                    RC::to_generic_string(entry.Title),
                    playerLoc->X(), playerLoc->Y(), playerLoc->Z(),
                    changedOk ? STR("ok") : STR("skip"),
                    uiNotifiedOk ? STR("ok") : STR("skip"),
                    bannerTriggered ? STR("ok") : STR("skip"),
                    isReReveal ? STR("re-entry") : STR("discover"),
                    IsLiveObject(postReg) ? postReg->GetName() : STR("<null>"),
                    RC::to_generic_string(audioTag.empty() ? "<none>" : audioTag));
            }
        }

        if (!fogClass || !currentRegionProp || !bitmapProp) return;
        bool anyReEntry = false;
        for (const auto& entry : m_spawnedRegions) {
            if (entry.BannerOnEveryEntry) { anyReEntry = true; break; }
        }
        if (!anyReEntry) return;

        for (auto* fog : fogComponents) {
            if (!IsLiveObject(fog) || !InWorld(fog, world)) continue;
            auto* currentRegion = currentRegionProp->GetObjectPropertyValue(currentRegionProp->ContainerPtrToValuePtr<void>(fog));
            auto* bitmapPtr = bitmapProp->ContainerPtrToValuePtr<uint32_t>(fog);
            if (!bitmapPtr) continue;

            uint32_t bitmap = *bitmapPtr;
            bool resetTimestamp = false;

            for (auto& entry : m_spawnedRegions) {
                if (!entry.BannerOnEveryEntry) continue;
                auto* regionActor = entry.Actor.Get();
                if (!IsLiveObject(regionActor)) continue;

                const bool inside = (currentRegion == regionActor) || entry.PlayerWasInsideBounds;
                if (inside) {
                    entry.PlayerWasInside = true;
                    entry.RearmPending = false;
                    continue;
                }

                if (entry.PlayerWasInside) {
                    entry.PlayerWasInside = false;
                    entry.ExitedAt = now;
                    entry.RearmPending = true;
                }

                const double elapsed = entry.RearmPending
                    ? std::chrono::duration<double>(now - entry.ExitedAt).count()
                    : entry.BannerCooldownSeconds;
                if (elapsed >= entry.BannerCooldownSeconds) {
                    if (entry.RegionId < 32) {
                        const uint32_t bit = 1u << entry.RegionId;
                        if ((bitmap & bit) != 0) {
                            bitmap &= ~bit;
                            resetTimestamp = true;
                        }
                    }
                    if (entry.RearmPending) {
                        entry.RearmPending = false;
                        resetTimestamp = true;
                    }
                }
            }

            if (bitmap != *bitmapPtr) {
                *bitmapPtr = bitmap;
            }
            if (resetTimestamp && lastRevealProp) {
                if (auto* tsPtr = lastRevealProp->ContainerPtrToValuePtr<double>(fog)) {
                    *tsPtr = 0.0;
                }
            }
        }
    }

    void DragonWildsRegionLoader::SyncNativeRegions() {
        const auto currentRevision = PS::MapRegistry::Revision.load();
        const auto areas = PS::MapRegistry::SnapshotAreas();

        if (areas.empty() && m_spawnedRegions.empty()) {
            return;
        }

        auto* world = FindActiveGameplayWorld();
        auto* previousWorld = static_cast<UWorld*>(m_syncedWorld.Get());

        if (!world) {
            if (!m_spawnedRegions.empty()) {
                m_spawnedRegions.clear();
            }
            m_syncedWorld = {};
            m_syncedSubsystem = {};
            m_syncedRevision = 0;
            return;
        }

        // Wait until the local player character has spawned in the gameplay world before
        // spawning custom MapRegion actors so world load / ClientRestart settles cleanly first.
        if (!FindLocalPlayerLocation(world).has_value()) {
            return;
        }

        auto* subsystemClass = ResolveClassByPathOrName(WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
        auto* mapRegionClass = ResolveClassByPathOrName(MapRegionClassPath, TEXT("MapRegion"));
        auto* subsystem = FindWorldMapSubsystemForWorld(world, subsystemClass);

        if (!mapRegionClass || !subsystem) {
            if (!m_loggedResolveFailureOnce) {
                m_loggedResolveFailureOnce = true;
                PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [regions][diag] Waiting in {} | mapRegionClass={} subsystemClass={} subsystem={}\n"),
                    world->GetPathName(),
                    mapRegionClass ? mapRegionClass->GetPathName() : STR("<null>"),
                    subsystemClass ? subsystemClass->GetPathName() : STR("<null>"),
                    subsystem ? subsystem->GetPathName() : STR("<null>"));
            }
            return;
        }
        m_loggedResolveFailureOnce = false;

        const bool sameWorld = (previousWorld == world);
        if (sameWorld && m_syncedRevision == currentRevision) {
            bool allAlive = true;
            for (const auto& entry : m_spawnedRegions) {
                auto* obj = entry.Actor.Get();
                if (!IsLiveObject(obj) || !InWorld(obj, world)) {
                    allAlive = false;
                    break;
                }
            }
            if (allAlive) {
                MaintainBannerReEntry(world);
                return;
            }
        }

        if (sameWorld) {
            DestroySpawnedRegions(world);
        } else {
            m_spawnedRegions.clear();
        }

        m_syncedWorld = PS::WeakObject(world);
        m_syncedSubsystem = PS::WeakObject(subsystem);
        m_syncedRevision = currentRevision;

        if (!m_loggedReflectionOnce) {
            m_loggedReflectionOnce = true;
            LogRegionSubsystemDiagnosticsOnce(world, subsystem, mapRegionClass);
        }

        const auto worldPath = RC::to_string(world->GetPathName());
        const int32_t setCountBefore = GetMapRegionsSetCount(subsystem);
        auto usedIds = CollectUsedRegionIds(world, mapRegionClass);

        auto* regionNameProp = PropertyHelper::GetPropertyByName(mapRegionClass, TEXT("RegionName"));
        auto* regionTagProp = PropertyHelper::GetPropertyByName(mapRegionClass, TEXT("MapRegionTag"));
        auto* regionIdProp = CastField<FByteProperty>(PropertyHelper::GetPropertyByName(mapRegionClass, TEXT("RegionID")));
        auto* powerLevelProp = CastField<FIntProperty>(PropertyHelper::GetPropertyByName(mapRegionClass, TEXT("PowerLevel")));
        auto* setPointTypeFn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
            nullptr, nullptr, TEXT("/Script/Engine.SplineComponent:SetSplinePointType"), false);

        size_t spawnedCount = 0;
        size_t addedToSetCount = 0;
        std::string sampleDiag;

        for (const auto& area : areas) {
            if (!area.SpawnNativeRegion || !PS::MapAreas::SameWorld(area.World, worldPath)) continue;

            const double centerX = (area.Min.X + area.Max.X) * 0.5;
            const double centerY = (area.Min.Y + area.Max.Y) * 0.5;
            const double centerZ = area.LandingLocation
                ? (*area.LandingLocation)[2]
                : (area.MinZ + area.MaxZ) * 0.5;
            const FVector center(centerX, centerY, centerZ);

            std::vector<FVector> worldVertices;
            std::vector<FVector> localVertices;
            if (area.Polygon.size() >= 3) {
                worldVertices.reserve(area.Polygon.size());
                localVertices.reserve(area.Polygon.size());
                for (const auto& pt : area.Polygon) {
                    worldVertices.emplace_back(pt.X, pt.Y, centerZ);
                    localVertices.emplace_back(pt.X - centerX, pt.Y - centerY, 0.0);
                }
            } else {
                worldVertices = {
                    FVector(area.Min.X, area.Min.Y, centerZ),
                    FVector(area.Max.X, area.Min.Y, centerZ),
                    FVector(area.Max.X, area.Max.Y, centerZ),
                    FVector(area.Min.X, area.Max.Y, centerZ),
                };
                localVertices = {
                    FVector(area.Min.X - centerX, area.Min.Y - centerY, 0.0),
                    FVector(area.Max.X - centerX, area.Min.Y - centerY, 0.0),
                    FVector(area.Max.X - centerX, area.Max.Y - centerY, 0.0),
                    FVector(area.Min.X - centerX, area.Max.Y - centerY, 0.0),
                };
            }

            const uint8_t regionId = AllocateRegionId(area, usedIds);
            const std::string effectiveTag = area.RegionTag.empty()
                ? ("Location.Region." + area.Id)
                : area.RegionTag;

            try {
                auto* actor = ActorHelper::SpawnActor(world, mapRegionClass, center, FRotator{}, [&](AActor* spawned) {
                    spawned->SetFlags(RF_Transient);
                    try {
                        ActorHelper::FunctionCall replicate(spawned, TEXT("/Script/Engine.Actor:SetReplicates"));
                        replicate.Arg(TEXT("bInReplicates"), false).Invoke();
                    } catch (...) {}

                    if (regionNameProp) {
                        PropertyHelper::CopyJsonValueToContainer(spawned, regionNameProp, area.Title);
                    }
                    if (regionTagProp) {
                        PropertyHelper::CopyJsonValueToContainer(spawned, regionTagProp, nlohmann::json{{"TagName", effectiveTag}});
                    }
                    if (regionIdProp) {
                        regionIdProp->SetPropertyValue(regionIdProp->ContainerPtrToValuePtr<void>(spawned), regionId);
                    }
                    if (powerLevelProp) {
                        powerLevelProp->SetPropertyValue(powerLevelProp->ContainerPtrToValuePtr<void>(spawned), area.PowerLevel);
                    }

                    // Populate spline in LOCAL space before FinishSpawningActor so BeginPlay sees
                    // exact polygon geometry once the actor transform is finalized at `center`.
                    if (auto* spline = ActorHelper::GetObjectRef(spawned, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                        ApplySplinePoints(spline, localVertices, SplineSpaceLocal, setPointTypeFn);
                    }
                });

                if (actor && IsLiveObject(actor)) {
                    // Verify post-spawn world coordinates of spline point 0; if BoundarySpline had
                    // a non-zero relative offset, re-apply in World space now that transform is live.
                    std::optional<FVector> verifiedPt0;
                    if (auto* spline = ActorHelper::GetObjectRef(actor, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                        verifiedPt0 = GetSplinePointWorldLocation(spline, 0);
                        if (!verifiedPt0
                            || std::abs(verifiedPt0->X() - worldVertices[0].X()) > 10.0
                            || std::abs(verifiedPt0->Y() - worldVertices[0].Y()) > 10.0) {
                            ApplySplinePoints(spline, worldVertices, SplineSpaceWorld, setPointTypeFn);
                            verifiedPt0 = GetSplinePointWorldLocation(spline, 0);
                        }
                    }

                    bool addedExplicitly = false;
                    if (subsystem) {
                        if (auto* regFn = subsystem->GetFunctionByNameInChain(TEXT("RegisterMapRegion"))) {
                            try {
                                ActorHelper::FunctionCall(subsystem, regFn)
                                    .Arg(TEXT("MapRegion"), static_cast<UObject*>(actor)).Invoke();
                            } catch (...) {}
                        }
                        addedExplicitly = EnsureRegisteredInMapRegionsSet(subsystem, actor);
                        if (addedExplicitly) ++addedToSetCount;
                    }

                    SpawnedRegion record;
                    record.Actor = PS::WeakObject(actor);
                    record.Key = area.Key();
                    record.Title = area.Title;
                    record.RegionTag = effectiveTag;
                    record.RegionId = regionId;
                    record.MinX = area.Min.X;
                    record.MinY = area.Min.Y;
                    record.MaxX = area.Max.X;
                    record.MaxY = area.Max.Y;
                    record.MinZ = area.MinZ;
                    record.MaxZ = area.MaxZ;
                    for (const auto& pt : area.Polygon) {
                        record.Polygon.emplace_back(pt.X, pt.Y);
                    }
                    record.BannerOnEveryEntry = area.BannerOnEveryEntry;
                    record.BannerCooldownSeconds = area.BannerCooldownSeconds;
                    m_spawnedRegions.push_back(std::move(record));
                    ++spawnedCount;

                    if (sampleDiag.empty() || area.Id == "RuinedTemples") {
                        sampleDiag = std::format("{} RegionID={} explicitAdd={} pt0=({:.0f},{:.0f},{:.0f})",
                            area.Key(),
                            static_cast<int>(regionId),
                            addedExplicitly ? "true" : "false",
                            verifiedPt0 ? verifiedPt0->X() : 0.0,
                            verifiedPt0 ? verifiedPt0->Y() : 0.0,
                            verifiedPt0 ? verifiedPt0->Z() : 0.0);
                    }

                    PS::RoutineLog("regions", STR("Spawned native MapRegion '{}' ('{}', tag='{}', RegionID={}, PowerLevel={}, points={}, explicitSetAdd={}, bannerEveryEntry={}) in {}.\n"),
                        RC::to_generic_string(area.Key()),
                        RC::to_generic_string(area.Title),
                        RC::to_generic_string(effectiveTag),
                        static_cast<int>(regionId),
                        area.PowerLevel,
                        worldVertices.size(),
                        addedExplicitly ? STR("true") : STR("false"),
                        area.BannerOnEveryEntry ? STR("true") : STR("false"),
                        RC::to_generic_string(worldPath));
                }
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR("[regions] Failed to spawn native MapRegion '{}': {}\n"),
                    RC::to_generic_string(area.Key()), RC::to_generic_string(error.what()));
            }
        }

        const int32_t setCountAfter = GetMapRegionsSetCount(subsystem);
        PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [regions] Synced {} native MapRegion actor(s) in {} (WorldMapSubsystem.MapRegions: {} -> {}, explicitSetAdds={}; sample: {}).\n"),
            spawnedCount,
            RC::to_generic_string(worldPath),
            setCountBefore,
            setCountAfter,
            addedToSetCount,
            RC::to_generic_string(sampleDiag.empty() ? "none" : sampleDiag));
    }

    std::string DragonWildsRegionLoader::FileKey(const std::filesystem::path& filePath) {
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(filePath, ec);
        return (ec ? filePath : canonical).lexically_normal().generic_string();
    }

    void DragonWildsRegionLoader::ClearFile(const std::filesystem::path& filePath) {
        FileRegistrations previous;
        {
            std::lock_guard lock(m_filesMutex);
            const auto it = m_loadedFiles.find(FileKey(filePath));
            if (it == m_loadedFiles.end()) return;
            previous = std::move(it->second);
            m_loadedFiles.erase(it);
        }
        const auto removed = PS::MapRegistry::RemoveBatch(previous.Owner, previous.AreaIds, previous.MarkerIds);
        if (removed > 0) {
            PS::Log<LogLevel::Normal>(STR("[regions] Removed {} region/marker registration(s) from '{}'.\n"),
                removed, RC::to_generic_string(filePath.filename().string()));
        }
    }

    void DragonWildsRegionLoader::ApplyDocument(const std::string& owner, const std::filesystem::path& filePath, const nlohmann::json& data) {
        // Parse & validate the entire file before mutating the live registry so a malformed reload
        // keeps previously valid regions intact.
        auto parsed = PS::RegionDefinitions::ParseDocument(data, owner);

        FileRegistrations previous;
        const auto key = FileKey(filePath);
        {
            std::lock_guard lock(m_filesMutex);
            if (const auto it = m_loadedFiles.find(key); it != m_loadedFiles.end()) {
                previous = it->second;
            }
        }

        if (!previous.AreaIds.empty() || !previous.MarkerIds.empty()) {
            PS::MapRegistry::RemoveBatch(previous.Owner, previous.AreaIds, previous.MarkerIds);
        }

        FileRegistrations current;
        current.Owner = owner;
        current.AreaIds.reserve(parsed.Areas.size());
        current.MarkerIds.reserve(parsed.Markers.size());

        try {
            for (auto& area : parsed.Areas) {
                auto id = area.Id;
                auto title = area.Title;
                if (!area.QuestRegion.empty()) {
                    EnsureQuestRegionEnumValue(area.QuestRegion);
                }
                PS::MapRegistry::RegisterParsedArea(std::move(area));
                current.AreaIds.push_back(std::move(id));
                ++m_loadedRegions;
                PS::RoutineLog("regions", STR("Registered region '{}/{}' ({}).\n"),
                    RC::to_generic_string(owner), RC::to_generic_string(current.AreaIds.back()), RC::to_generic_string(title));
            }
            if (!parsed.Markers.empty()) {
                for (const auto& marker : parsed.Markers) current.MarkerIds.push_back(marker.Id);
                PS::MapRegistry::RegisterParsedMarkers(std::move(parsed.Markers), owner);
                PS::Log<LogLevel::Verbose>(STR("[regions] Registered {} marker(s) for mod '{}'.\n"),
                    current.MarkerIds.size(), RC::to_generic_string(owner));
            }
        } catch (...) {
            // Roll back any partial registrations from this file before rethrowing.
            PS::MapRegistry::RemoveBatch(owner, current.AreaIds, current.MarkerIds);
            throw;
        }

        {
            std::lock_guard lock(m_filesMutex);
            m_loadedFiles[key] = std::move(current);
        }
    }

    void DragonWildsRegionLoader::OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) {
        if (engineLifecyclePhase != EEngineLifecyclePhase::PostEngineInit) return;
        const auto owner = RC::to_string(modName);
        PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
            try {
                ApplyDocument(owner, loaderPath / relative, data);
            } catch (...) {
                ++m_errorCount;
                throw;
            }
        });
    }

    void DragonWildsRegionLoader::OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) {
        if (engineLifecyclePhase != EEngineLifecyclePhase::PostEngineInit) return;
        if (m_loadedRegions || m_errorCount)
            PS::LoaderSummary("regions", m_loadedRegions, m_loadedRegions, 0, 0, m_errorCount);
    }

    void DragonWildsRegionLoader::OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath) {
        if (!PS::JsonHelpers::IsJsonDefinition(modFilePath) || PS::JsonHelpers::IsIgnoredDefinitionName(modFilePath)) return;
        std::error_code ec;
        if (!std::filesystem::exists(modFilePath, ec) || ec) {
            ClearFile(modFilePath);
            return;
        }
        const auto owner = RC::to_string(modName);
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            ApplyDocument(owner, modFilePath, data);
        });
    }
}
