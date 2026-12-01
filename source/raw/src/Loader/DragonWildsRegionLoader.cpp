#include "Loader/DragonWildsRegionLoader.h"
#include "Helpers/String.hpp"
#include "RegionDefinitions.h"
#include "Runtime/MapRegistry.h"
#include "Runtime/NetworkContext.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptSetHelper.h"
#include "Unreal/AActor.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/World.hpp"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include <algorithm>
#include <array>
#include <cctype>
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
        constexpr const TCHAR* RegionBridgeVolumeClassPath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume.BP_RegionBridgeVolume_C");
        constexpr const TCHAR* RecastNavMeshClassPath = TEXT("/Script/NavigationSystem.RecastNavMesh");
        constexpr const TCHAR* NavigationSystemV1ClassPath = TEXT("/Script/NavigationSystem.NavigationSystemV1");
        constexpr const TCHAR* NavMeshBoundsVolumeClassPath = TEXT("/Script/NavigationSystem.NavMeshBoundsVolume");
        constexpr const TCHAR* RegionWeatherActorClassPath = TEXT("/Script/Dominion.RegionSpecificGlobalWeatherActor");
        constexpr const TCHAR* BuildStructureVisualizerClassPath = TEXT("/Script/Dominion.SpellPlacementVisualizer_BuildStructure");
        constexpr const TCHAR* SpellcastingComponentClassPath = TEXT("/Script/Dominion.SpellcastingComponent");
        constexpr const TCHAR* NotificationQueueClassPath = TEXT("/Script/Dominion.NotificationQueue");
        constexpr const TCHAR* PrimaryUnlockNotificationDataClassPath = TEXT("/Script/Dominion.PrimaryUnlockNotificationData");
        constexpr const TCHAR* FadeSubsystemClassPath = TEXT("/Script/Dominion.FadeSubsystem");
        constexpr const TCHAR* GameplayTagLibraryClassPath = TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary");
        constexpr const char* DefaultRegisteredRegionTag = "Location.Region.Brynmoor.Swamp";
        constexpr const TCHAR* BuildingSubsystemClassPath = TEXT("/Script/Dominion.BuildingSubsystem");
        constexpr const TCHAR* CellBuildingManagerClassPath = TEXT("/Script/Dominion.CellBuildingManager");
        constexpr uint8_t SplineSpaceLocal = 0;  // ESplineCoordinateSpace::Local
        constexpr uint8_t SplineSpaceWorld = 1;  // ESplineCoordinateSpace::World
        constexpr uint8_t SplinePointLinear = 0; // ESplinePointType::Linear
        constexpr uint8_t MoveWalking = 1;            // EMovementMode::MOVE_Walking
        constexpr uint8_t MoveFalling = 3;            // EMovementMode::MOVE_Falling
        constexpr uint8_t MoveFlying = 5;             // EMovementMode::MOVE_Flying
        constexpr uint8_t MobilityMovable = 2;        // EComponentMobility::Movable
        constexpr uint8_t CollisionQueryOnly = 1;     // ECollisionEnabled::QueryOnly
        constexpr uint8_t CollisionResponseOverlap = 1; // ECollisionResponse::ECR_Overlap
        constexpr uint8_t SlateVisibilityCollapsed = 1; // ESlateVisibility::Collapsed
        constexpr uint8_t PrimaryNotifAreaDiscovered = 1;   // EPrimaryNotificationType::AreaDiscovered
        constexpr uint8_t PrimaryNotifAreaRediscovered = 2; // EPrimaryNotificationType::AreaRediscovered
        constexpr auto RegionSyncInterval = std::chrono::milliseconds(500);
        constexpr auto FarNavSyncInterval = std::chrono::milliseconds(2000);
        constexpr auto GroundSafetyStepInterval = std::chrono::milliseconds(150);
        constexpr auto GroundSafetyDuration = std::chrono::seconds(30);
        constexpr auto DeferredInitialBannerDelay = std::chrono::milliseconds(3000);
        constexpr auto DeferredTeleportBannerDelay = std::chrono::milliseconds(1200);
        constexpr auto DeferredBannerRetryInterval = std::chrono::milliseconds(400);
        constexpr auto DeferredBannerMaxWait = std::chrono::seconds(12);
        constexpr auto BannerDismissWatchdogDelay = std::chrono::seconds(9);
        constexpr double FarNavHysteresisCm = 4500.0; // 45 m
        constexpr float MainlandNavGenRadiusCm = 20000.0f;
        constexpr float MainlandNavRemRadiusCm = 30000.0f;
        constexpr float FarNavGenRadiusCm = 9500.0f;
        constexpr float FarNavRemRadiusCm = 12500.0f;

        bool IsFarLocation(const FVector& loc) {
            return loc.X() < -450000.0 || loc.X() > 350000.0
                || loc.Y() < -250000.0 || loc.Y() > 280000.0;
        }

        std::string ToLowerAscii(std::string s) {
            for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return s;
        }

        bool SetBoolPropIfPresent(UObject* obj, const TCHAR* propName, bool value) {
            if (!obj || !propName) return false;
            auto* prop = CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), propName));
            if (!prop) return false;
            prop->SetPropertyValueInContainer(obj, value);
            return true;
        }

        bool AppendUniqueTagToTagArray(void* containerPtr, FArrayProperty* arrProp, const std::string& tagName) {
            if (!containerPtr || !arrProp || tagName.empty()) return false;
            auto* innerStructProp = CastField<FStructProperty>(arrProp->GetInner());
            if (!innerStructProp || !innerStructProp->GetStruct()) return false;
            auto* nameProp = CastField<FNameProperty>(
                PropertyHelper::GetPropertyByName(innerStructProp->GetStruct().Get(), TEXT("TagName")));
            if (!nameProp) return false;

            const auto needle = ToLowerAscii(tagName);
            void* rawArray = arrProp->ContainerPtrToValuePtr<void>(containerPtr);
            if (!rawArray) return false;
            UECustom::FScriptArrayHelper helper(rawArray, arrProp);

            bool found = false;
            helper.ForEachElement([&](void* elem) {
                if (found || !elem) return;
                const auto existing = ToLowerAscii(RC::to_string(
                    nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem)).ToString()));
                if (existing == needle) {
                    found = true;
                }
            });
            if (found) return false;

            UECustom::FManagedValue managed;
            helper.InitializeValue(managed);
            const FName newName(RC::to_generic_string(tagName), FNAME_Add);
            nameProp->SetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(managed.GetData()), newName);
            helper.Add(managed);
            return true;
        }

        bool GameplayTagContainerHasTag(UObject* owner, FStructProperty* containerProp, const std::string& tagName) {
            if (!owner || !containerProp || !containerProp->GetStruct() || tagName.empty()) return false;
            void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
            if (!containerPtr) return false;
            auto* structType = containerProp->GetStruct().Get();
            const auto needle = ToLowerAscii(tagName);
            for (const TCHAR* fieldName : {TEXT("GameplayTags"), TEXT("ParentTags")}) {
                auto* arrProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(structType, fieldName));
                if (!arrProp) continue;
                auto* innerStructProp = CastField<FStructProperty>(arrProp->GetInner());
                if (!innerStructProp || !innerStructProp->GetStruct()) continue;
                auto* nameProp = CastField<FNameProperty>(
                    PropertyHelper::GetPropertyByName(innerStructProp->GetStruct().Get(), TEXT("TagName")));
                if (!nameProp) continue;
                UECustom::FScriptArrayHelper helper(arrProp->ContainerPtrToValuePtr<void>(containerPtr), arrProp);
                bool found = false;
                helper.ForEachElement([&](void* elem) {
                    if (found || !elem) return;
                    const auto existing = ToLowerAscii(RC::to_string(
                        nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem)).ToString()));
                    if (existing == needle) found = true;
                });
                if (found) return true;
            }
            return false;
        }

        bool AppendTagToGameplayTagContainer(UObject* owner, FStructProperty* containerProp, const std::string& tagName) {
            if (!owner || !containerProp || !containerProp->GetStruct() || tagName.empty()) return false;
            void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
            if (!containerPtr) return false;
            auto* structType = containerProp->GetStruct().Get();
            auto* tagsArr = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(structType, TEXT("GameplayTags")));
            auto* parentsArr = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(structType, TEXT("ParentTags")));
            if (!tagsArr) return false;

            const bool added = AppendUniqueTagToTagArray(containerPtr, tagsArr, tagName);
            if (parentsArr) {
                size_t dot = tagName.rfind('.');
                while (dot != std::string::npos && dot > 0) {
                    AppendUniqueTagToTagArray(containerPtr, parentsArr, tagName.substr(0, dot));
                    dot = tagName.rfind('.', dot - 1);
                }
            }
            return added;
        }

        // Uses Unreal's own UGameplayTagsManager via BlueprintGameplayTagLibrary::MatchesTag
        // to test whether `tagName` is genuinely registered under `parentTag`.
        // Unregistered custom FNames fail FGameplayTag::MatchesTag / MatchesAny (GetSingleTagContainer == nullptr),
        // which causes native Utility Magic placement checks to reject every custom region.
        bool IsGameplayTagRegisteredUnder(const std::string& tagName, const std::string& parentTag) {
            if (tagName.empty() || parentTag.empty()) return false;
            auto* libClass = ActorHelper::ResolveClass(GameplayTagLibraryClassPath);
            UObject* libCdo = libClass ? libClass->GetClassDefaultObject().Get() : nullptr;
            if (!libCdo) return false;
            try {
                ActorHelper::FunctionCall call(libCdo, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary:MatchesTag"));
                call.JsonArg(TEXT("TagOne"), nlohmann::json{{"TagName", tagName}})
                    .JsonArg(TEXT("TagTwo"), nlohmann::json{{"TagName", parentTag}})
                    .Arg(TEXT("bExactMatch"), false)
                    .Invoke();
                return call.Result<bool>();
            } catch (...) {
                return false;
            }
        }

        std::string FirstRegisteredRegionTagInContainer(UObject* owner, FStructProperty* containerProp) {
            if (!owner || !containerProp || !containerProp->GetStruct()) return {};
            void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
            if (!containerPtr) return {};
            auto* tagsArr = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(containerProp->GetStruct().Get(), TEXT("GameplayTags")));
            if (!tagsArr) return {};
            auto* innerStructProp = CastField<FStructProperty>(tagsArr->GetInner());
            if (!innerStructProp || !innerStructProp->GetStruct()) return {};
            auto* nameProp = CastField<FNameProperty>(
                PropertyHelper::GetPropertyByName(innerStructProp->GetStruct().Get(), TEXT("TagName")));
            if (!nameProp) return {};

            std::string found;
            UECustom::FScriptArrayHelper helper(tagsArr->ContainerPtrToValuePtr<void>(containerPtr), tagsArr);
            helper.ForEachElement([&](void* elem) {
                if (!found.empty() || !elem) return;
                const auto candidate = RC::to_string(
                    nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem)).ToString());
                if (IsGameplayTagRegisteredUnder(candidate, "Location.Region")) {
                    found = candidate;
                }
            });
            return found;
        }

        std::string MapWeatherProfileToEnumName(const std::string& profile) {
            if (profile == "clear") return "Sunny";
            if (profile == "overcast") return "Cloudy";
            if (profile == "rain") return "Rain_Heavy";
            if (profile == "storm") return "Rain_Storm";
            if (profile == "snow") return "Snow";
            return {};
        }

        UObject* FindMatchingWeatherEntry(
            const std::vector<UObject*>& weatherEntries,
            const std::string& weatherTag,
            const std::string& weatherProfile,
            const std::string& weatherType,
            const std::string& fallbackWeatherTag)
        {
            if (weatherEntries.empty()) return nullptr;
            auto matchByTag = [&](const std::string& tag) -> UObject* {
                if (tag.empty()) return nullptr;
                for (auto* w : weatherEntries) {
                    auto* tagsProp = CastField<FStructProperty>(PropertyHelper::GetPropertyByName(w->GetClassPrivate(), TEXT("RegionTags")));
                    if (tagsProp && GameplayTagContainerHasTag(w, tagsProp, tag)) return w;
                }
                return nullptr;
            };
            auto matchByType = [&](const std::string& wantedRaw) -> UObject* {
                if (wantedRaw.empty()) return nullptr;
                const auto wantedType = ToLowerAscii(wantedRaw);
                for (auto* w : weatherEntries) {
                    auto* typeProp = PropertyHelper::GetPropertyByName(w->GetClassPrivate(), TEXT("WeatherType"));
                    if (!typeProp) continue;
                    UEnum* enumObj = nullptr;
                    int64_t val = -1;
                    if (auto* enumProp = CastField<FEnumProperty>(typeProp)) {
                        enumObj = enumProp->GetEnum();
                        if (auto* numProp = enumProp->GetUnderlyingProperty()) {
                            val = numProp->GetSignedIntPropertyValue(typeProp->ContainerPtrToValuePtr<void>(w));
                        }
                    } else if (auto* byteProp = CastField<FByteProperty>(typeProp)) {
                        enumObj = byteProp->GetEnum();
                        val = byteProp->GetPropertyValue(typeProp->ContainerPtrToValuePtr<void>(w));
                    }
                    if (enumObj && val >= 0) {
                        for (const auto& pair : enumObj->GetEnumNames()) {
                            if (pair.Value == val) {
                                auto nameStr = ToLowerAscii(RC::to_string(pair.Key.ToString()));
                                if (const auto sep = nameStr.rfind("::"); sep != std::string::npos) {
                                    nameStr = nameStr.substr(sep + 2);
                                }
                                if (nameStr == wantedType) return w;
                                break;
                            }
                        }
                    }
                }
                return nullptr;
            };

            if (auto* byTag = matchByTag(weatherTag)) return byTag;
            if (!weatherProfile.empty() && weatherProfile != "dynamic") {
                if (auto* byProf = matchByType(MapWeatherProfileToEnumName(weatherProfile))) return byProf;
            }
            if (auto* byType = matchByType(weatherType)) return byType;
            if (auto* byFallback = matchByTag(fallbackWeatherTag)) return byFallback;
            return weatherEntries.front();
        }

        // Vanilla BP_MapRegion splines use negative 2D signed-area winding;
        // Utility Magic placement validation checks against this winding.
        void EnsureNegativeSignedArea2D(std::vector<FVector>& worldVerts, std::vector<FVector>& localVerts) {
            const size_t n = worldVerts.size();
            if (n < 3) return;
            double area2 = 0.0;
            for (size_t i = 0; i < n; ++i) {
                const auto& a = worldVerts[i];
                const auto& b = worldVerts[(i + 1) % n];
                area2 += a.X() * b.Y() - b.X() * a.Y();
            }
            if (area2 > 0.0) {
                std::reverse(worldVerts.begin(), worldVerts.end());
                if (localVerts.size() == n) {
                    std::reverse(localVerts.begin(), localVerts.end());
                }
            }
        }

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

        AActor* FindLocalPlayerActor(UWorld* world) {
            auto* playerClass = ActorHelper::ResolveClass(DominionPlayerCharacterClassPath);
            if (!playerClass) return nullptr;
            TArray<UObject*> players;
            UECustom::UObjectGlobals::GetObjectsOfClass(playerClass, players, true);
            for (auto* player : players) {
                if (!IsLiveObject(player) || !player->IsA<AActor>() || !InWorld(player, world)) continue;
                try {
                    ActorHelper::FunctionCall localCall(player, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                    localCall.Invoke();
                    if (!localCall.Result<bool>()) continue;
                    return static_cast<AActor*>(player);
                } catch (...) {}
            }
            return nullptr;
        }

        std::optional<FVector> FindLocalPlayerLocation(UWorld* world) {
            auto* player = FindLocalPlayerActor(world);
            if (!player) return std::nullopt;
            try {
                const auto loc = ActorHelper::GetActorLocation(player);
                if (std::isfinite(loc.X()) && std::isfinite(loc.Y()) && std::isfinite(loc.Z())) {
                    return loc;
                }
            } catch (...) {}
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
        StopFallbackTick();
        if (m_processEventId != Hook::ERROR_ID) {
            Hook::UnregisterCallback(m_processEventId);
            m_processEventId = Hook::ERROR_ID;
        }
        if (m_worldTeardownId != Hook::ERROR_ID) {
            Hook::UnregisterCallback(m_worldTeardownId);
            m_worldTeardownId = Hook::ERROR_ID;
        }
    }

    bool DragonWildsRegionLoader::CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) {
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsRegionLoader::OnInitialize() {
        InstallLifecycleHooks();
        PS::Log<LogLevel::Verbose>(STR("[regions] Region Loader initialized (event-driven).\n"));
        return true;
    }

    void DragonWildsRegionLoader::ResetWorldState() {
        StopFallbackTick();
        m_spawnedRegions.clear();
        m_farPlayerNavs.clear();
        m_syncedWorld = {};
        m_syncedSubsystem = {};
        m_navDonorVolume = {};
        m_syncedRevision = 0;
        m_eventDrivenActive = false;
        m_oneShotResyncPending = false;
        m_farNavWorldReady = false;
        m_farBuildCellEnsured = false;
        m_farBuildingCheatActive = false;
        m_loggedResolveFailureOnce = false;
        m_deferredBannerRegionKey.clear();
        m_bannerWatchdogActive = false;
        m_groundSafetyActive = false;
        m_groundSafetyHolding = false;
        m_groundSafetyHasPrev = false;
        m_groundSafetyStableTicks = 0;
    }

    bool DragonWildsRegionLoader::NeedsMaintenanceTick() const {
        return m_oneShotResyncPending
            || !m_spawnedRegions.empty()
            || !m_deferredBannerRegionKey.empty()
            || m_bannerWatchdogActive
            || m_groundSafetyActive
            || !m_farPlayerNavs.empty();
    }

    void DragonWildsRegionLoader::StopFallbackTick() {
        if (m_inFallbackTick) {
            m_stopFallbackTickRequested = true;
            return;
        }
        m_stopFallbackTickRequested = false;
        if (m_fallbackTickId != Hook::ERROR_ID) {
            Hook::UnregisterCallback(m_fallbackTickId);
            m_fallbackTickId = Hook::ERROR_ID;
        }
    }

    void DragonWildsRegionLoader::EnsureFallbackTick() {
        m_stopFallbackTickRequested = false;
        if (m_fallbackTickId != Hook::ERROR_ID) return;
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("RegionLoaderWorldSync");
        m_nextSyncAt = std::chrono::steady_clock::now();
        m_fallbackTickId = Hook::RegisterEngineTickPostCallback(
            [this](Hook::TCallbackIterationData<void>& iteration, UEngine*, float, bool) {
                struct TickScope {
                    bool& Active;
                    explicit TickScope(bool& flag) : Active(flag) { Active = true; }
                    ~TickScope() { Active = false; }
                } scope(m_inFallbackTick);

                const auto now = std::chrono::steady_clock::now();
                auto* world = static_cast<UWorld*>(m_syncedWorld.Get());

                // 1. One-shot world sync (on ClientRestart / hot-reload) or polling fallback when bridge pak is absent.
                //    Note: SyncNativeRegions() clears m_oneShotResyncPending only once the world, player, and
                //    WorldMapSubsystem are actually ready so an early ClientRestart tick never aborts sync forever.
                if ((m_oneShotResyncPending || !m_eventDrivenActive) && now >= m_nextSyncAt) {
                    m_nextSyncAt = now + RegionSyncInterval;
                    try {
                        SyncNativeRegions();
                    } catch (const std::exception& error) {
                        m_oneShotResyncPending = false;
                        PS::Log<LogLevel::Warning>(STR("[regions] Native MapRegion sync error: {}\n"),
                            RC::to_generic_string(error.what()));
                    }
                    world = static_cast<UWorld*>(m_syncedWorld.Get());
                }

                // 2. Deferred initial-spawn / teleport banner (waits past fades & ground-safety so HUD animations never stall).
                if (IsLiveObject(world) && !m_deferredBannerRegionKey.empty() && now >= m_deferredBannerAt) {
                    try {
                        ProcessDeferredBanner(world);
                    } catch (...) {
                        m_deferredBannerRegionKey.clear();
                    }
                }

                // 2b. Guaranteed Region Discovered popup dismissal watchdog (recovers if Fade/Menu stalled OutAnimation).
                if (IsLiveObject(world) && m_bannerWatchdogActive && now >= m_bannerWatchdogAt) {
                    try {
                        TickBannerDismissWatchdog(world);
                    } catch (...) {
                        m_bannerWatchdogActive = false;
                    }
                }

                // 3. Bounded sublevel load ground-safety check (prevents save-load floor penetration).
                if (IsLiveObject(world) && m_groundSafetyActive && now >= m_groundSafetyNextAt) {
                    try {
                        TickGroundSafety(world);
                    } catch (...) {
                        m_groundSafetyActive = false;
                    }
                }

                // 4. Far-region NavMesh hysteresis (active ONLY while at least one player is in a far region).
                if (IsLiveObject(world) && !m_farPlayerNavs.empty() && now >= m_nextFarNavTickAt) {
                    m_nextFarNavTickAt = now + FarNavSyncInterval;
                    try {
                        SyncFarNavForWorld(world);
                    } catch (...) {}
                }

                // 5. Lightweight 1s teleport/membership check so any teleport method (AstralGate K2_TeleportTo,
                //    Helpy TeleportationSubsystem, lodestones, console) always enters/exits custom regions cleanly.
                if (IsLiveObject(world) && !m_spawnedRegions.empty() && now >= m_nextMembershipCheckAt) {
                    m_nextMembershipCheckAt = now + std::chrono::milliseconds(1000);
                    try {
                        if (auto* localPlayer = FindLocalPlayerActor(world)) {
                            SyncPlayerRegionMembership(world, localPlayer, true, false);
                        }
                    } catch (...) {}
                }

                if (m_stopFallbackTickRequested || !NeedsMaintenanceTick()) {
                    m_stopFallbackTickRequested = false;
                    m_fallbackTickId = Hook::ERROR_ID;
                    iteration.RemoveSelf();
                }
            },
            options);
    }

    void DragonWildsRegionLoader::InstallLifecycleHooks() {
        Hook::FCallbackOptions teardownOpts{};
        teardownOpts.OwnerModName = TEXT("RuneSchema");
        teardownOpts.HookName = TEXT("RegionLoaderWorldTeardown");
        if (m_worldTeardownId == Hook::ERROR_ID) {
            m_worldTeardownId = Hook::RegisterInitGameStatePreCallback(
                [this](Hook::TCallbackIterationData<void>&, AGameModeBase*) {
                    ResetWorldState();
                },
                teardownOpts);
        }

        Hook::FCallbackOptions eventOpts{};
        eventOpts.OwnerModName = TEXT("RuneSchema");
        eventOpts.HookName = TEXT("RegionLoaderEvents");
        if (m_processEventId == Hook::ERROR_ID) {
            m_processEventId = Hook::RegisterProcessEventPostCallback(
                [this](Hook::TCallbackIterationData<void>&, UObject* object, UFunction* function, void* params) {
                    if (!object || !function) return;
                    const FName fnName = function->GetFName();

                    static const FName clientRestartName(TEXT("ClientRestart"), FNAME_Add);
                    static const FName regionEnteredName(TEXT("RS_OnRegionEntered"), FNAME_Add);
                    static const FName regionExitedName(TEXT("RS_OnRegionExited"), FNAME_Add);
                    static const FName receiveBeginPlayName(TEXT("ReceiveBeginPlay"), FNAME_Add);
                    static const FName spawnSpellVisName(TEXT("Server_SpawnSpellPlacementVisualizer"), FNAME_Add);
                    static const FName k2TeleportToName(TEXT("K2_TeleportTo"), FNAME_Add);
                    static const FName k2SetActorLocName(TEXT("K2_SetActorLocation"), FNAME_Add);
                    static const FName k2SetActorLocRotName(TEXT("K2_SetActorLocationAndRotation"), FNAME_Add);
                    static const FName teleportCompleteVfxName(TEXT("Multicast_NotifyPlayTeleportCompleteVFX"), FNAME_Add);

                    if (fnName == clientRestartName) {
                        // Local player finished spawning into a world: sync once without continuous polling.
                        try {
                            auto* world = object->GetWorld();
                            if (IsGameplayWorld(world)) {
                                m_oneShotResyncPending = true;
                                m_nextSyncAt = std::chrono::steady_clock::now();
                                EnsureFallbackTick();
                            }
                        } catch (...) {}
                        return;
                    }

                    if (m_spawnedRegions.empty()) return;

                    // Lazily-loaded Utility Magic placement visualizers (e.g. BP_SpellPlacementVisualizer_BuildStructure):
                    // enroll custom region tags as soon as the visualizer actor initializes or spawns.
                    if (fnName == receiveBeginPlayName) {
                        static auto* visClass = ActorHelper::ResolveClass(BuildStructureVisualizerClassPath);
                        if (visClass && object->IsA(visClass)) {
                            if (auto* world = static_cast<UWorld*>(m_syncedWorld.Get()); IsLiveObject(world)) {
                                try {
                                    EnrollRegionsInUtilityMagic(world, object);
                                } catch (...) {}
                            }
                        }
                        return;
                    }
                    if (fnName == spawnSpellVisName) {
                        static auto* spellCompClass = ActorHelper::ResolveClass(SpellcastingComponentClassPath);
                        if (spellCompClass && object->IsA(spellCompClass)) {
                            if (auto* world = static_cast<UWorld*>(m_syncedWorld.Get()); IsLiveObject(world)) {
                                try {
                                    EnrollRegionsInUtilityMagic(world);
                                } catch (...) {}
                            }
                        }
                        return;
                    }

                    // Event-driven teleport / long-jump region sync (AstralGate dialer, Helpy Map Travel,
                    // lodestones, etc.): ensures immediate entry/exit + ground-safety hold even across 67 km jumps.
                    if (!m_inFallbackTick && (fnName == k2TeleportToName || fnName == k2SetActorLocName || fnName == k2SetActorLocRotName || fnName == teleportCompleteVfxName)) {
                        static auto* playerClass = ActorHelper::ResolveClass(DominionPlayerCharacterClassPath);
                        if (!playerClass || !IsLiveObject(object) || !object->IsA(playerClass)) return;
                        auto* world = static_cast<UWorld*>(m_syncedWorld.Get());
                        if (!IsLiveObject(world) || !InWorld(object, world)) return;
                        bool isLocal = false;
                        try {
                            ActorHelper::FunctionCall localCall(object, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                            localCall.Invoke();
                            isLocal = localCall.Result<bool>();
                        } catch (...) {}
                        try {
                            SyncPlayerRegionMembership(world, static_cast<AActor*>(object), isLocal, false);
                        } catch (...) {}
                        return;
                    }

                    if (!m_eventDrivenActive) return;
                    if (fnName != regionEnteredName && fnName != regionExitedName) return;
                    if (!params || function->GetParmsSize() != sizeof(UObject*)) return;

                    auto* overlapping = *static_cast<UObject**>(params);
                    if (!IsLiveObject(overlapping) || !overlapping->IsA<AActor>()) return;

                    bool isLocalPlayer = false;
                    try {
                        static auto* playerClass = ActorHelper::ResolveClass(DominionPlayerCharacterClassPath);
                        if (!playerClass || !overlapping->IsA(playerClass)) return;
                        ActorHelper::FunctionCall localCall(overlapping, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                        localCall.Invoke();
                        isLocalPlayer = localCall.Result<bool>();
                    } catch (...) { return; }

                    auto* world = static_cast<UWorld*>(m_syncedWorld.Get());
                    if (!IsLiveObject(world)) return;

                    for (auto& entry : m_spawnedRegions) {
                        if (entry.BridgeVolume.Get() != object) continue;
                        if (fnName == regionEnteredName) {
                            try {
                                const auto loc = ActorHelper::GetActorLocation(static_cast<AActor*>(overlapping));
                                if (entry.Polygon.size() >= 3 && !PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon)) {
                                    return;
                                }
                                if (entry.IsFar && entry.EnableFarSystems) {
                                    SyncFarNavForWorld(world);
                                }
                                if (isLocalPlayer) {
                                    HandleRegionEntered(world, entry, loc, false);
                                    if (entry.IsFar && entry.EnableFarSystems && entry.Bridge.GroundSafetyEnabled) {
                                        ArmGroundSafety(loc, world);
                                    }
                                }
                            } catch (...) {}
                        } else {
                            if (isLocalPlayer) {
                                HandleRegionExited(world, entry);
                            }
                            if (entry.IsFar && entry.EnableFarSystems) {
                                try { SyncFarNavForWorld(world); } catch (...) {}
                            }
                        }
                        break;
                    }
                },
                eventOpts);
        }
    }

    void DragonWildsRegionLoader::DestroySpawnedRegions(UWorld* expectedWorld) {
        auto* subsystem = m_syncedSubsystem.Get();
        for (const auto& entry : m_spawnedRegions) {
            if (auto* vol = entry.BridgeVolume.Get(); IsLiveObject(vol) && vol->IsA<AActor>()) {
                if (!expectedWorld || InWorld(vol, expectedWorld)) {
                    try { ActorHelper::DestroyActor(static_cast<AActor*>(vol)); } catch (...) {}
                }
            }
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
                ActorHelper::SetObjectRef(audioSub, TEXT("CachedMapRegion"), regionActor);
            } catch (...) {}
            try {
                if (auto* tagProp = PropertyHelper::GetPropertyByName(audioSub->GetClassPrivate(), TEXT("CurrentMapRegionTag"))) {
                    PropertyHelper::CopyJsonValueToContainer(audioSub, tagProp, nlohmann::json{{"TagName", regionTag}});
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

        bool IsWorldFading(UWorld* world) {
            if (!world) return false;
            auto* fadeCls = ResolveClassByPathOrName(FadeSubsystemClassPath, TEXT("FadeSubsystem"));
            if (!fadeCls) return false;
            TArray<UObject*> fades;
            UECustom::UObjectGlobals::GetObjectsOfClass(fadeCls, fades, true);
            for (auto* fade : fades) {
                if (!IsLiveObject(fade)) continue;
                try {
                    if (auto* statusFn = fade->GetFunctionByNameInChain(TEXT("GetFadeStatus"))) {
                        ActorHelper::FunctionCall call(fade, statusFn);
                        call.Invoke();
                        if (call.Result<uint8_t>() != 0) return true;
                    }
                } catch (...) {}
                try {
                    if (auto* isFadingFn = fade->GetFunctionByNameInChain(TEXT("IsFading"))) {
                        ActorHelper::FunctionCall call(fade, isFadingFn);
                        call.Invoke();
                        if (call.Result<bool>()) return true;
                    }
                } catch (...) {}
            }
            return false;
        }

        bool IsRegionDiscoveryNotificationData(UObject* notifData, UClass* primaryUnlockClass) {
            if (!IsLiveObject(notifData) || !primaryUnlockClass || !notifData->IsA(primaryUnlockClass)) return false;
            auto* typeProp = PropertyHelper::GetPropertyByName(notifData->GetClassPrivate(), TEXT("UnlockType"));
            if (!typeProp) return false;
            uint8_t unlockType = 0;
            if (auto* byteProp = CastField<FByteProperty>(typeProp)) {
                unlockType = byteProp->GetPropertyValue(typeProp->ContainerPtrToValuePtr<void>(notifData));
            } else if (auto* enumProp = CastField<FEnumProperty>(typeProp)) {
                if (auto* underlying = enumProp->GetUnderlyingProperty()) {
                    unlockType = static_cast<uint8_t>(underlying->GetUnsignedIntPropertyValue(typeProp->ContainerPtrToValuePtr<void>(notifData)));
                }
            }
            return unlockType == PrimaryNotifAreaDiscovered || unlockType == PrimaryNotifAreaRediscovered;
        }
    }

    void DragonWildsRegionLoader::ArmBannerDismissWatchdog() {
        m_bannerWatchdogActive = true;
        m_bannerWatchdogAt = std::chrono::steady_clock::now() + BannerDismissWatchdogDelay;
        EnsureFallbackTick();
    }

    void DragonWildsRegionLoader::TickBannerDismissWatchdog(UWorld* world) {
        m_bannerWatchdogActive = false;
        if (!world) return;

        auto* queueCls = ResolveClassByPathOrName(NotificationQueueClassPath, TEXT("NotificationQueue"));
        auto* unlockDataCls = ResolveClassByPathOrName(PrimaryUnlockNotificationDataClassPath, TEXT("PrimaryUnlockNotificationData"));
        if (!queueCls || !unlockDataCls) return;

        auto* onDisplayProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(queueCls, TEXT("NotificationWidgetsOnDisplay")));
        auto* elemStructProp = onDisplayProp ? CastField<FStructProperty>(onDisplayProp->GetInner()) : nullptr;
        auto* elemStruct = elemStructProp ? elemStructProp->GetStruct().Get() : nullptr;
        auto* widgetField = elemStruct ? CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(elemStruct, TEXT("NotificationWidget"))) : nullptr;
        auto* dataField = elemStruct ? CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(elemStruct, TEXT("NotificationData"))) : nullptr;
        if (!onDisplayProp || !widgetField) return;

        TArray<UObject*> queues;
        UECustom::UObjectGlobals::GetObjectsOfClass(queueCls, queues, true);

        size_t dismissedCount = 0;
        for (auto* queue : queues) {
            if (!IsLiveObject(queue) || !InWorld(queue, world)) continue;
            std::vector<UObject*> stuckWidgets;
            try {
                UECustom::FScriptArrayHelper helper(onDisplayProp->ContainerPtrToValuePtr<void>(queue), onDisplayProp);
                helper.ForEachElement([&](void* elem) {
                    if (!elem) return;
                    UObject* widget = widgetField->GetObjectPropertyValue(widgetField->ContainerPtrToValuePtr<void>(elem));
                    if (!IsLiveObject(widget)) return;
                    UObject* data = dataField
                        ? dataField->GetObjectPropertyValue(dataField->ContainerPtrToValuePtr<void>(elem))
                        : nullptr;
                    if (!IsLiveObject(data)) {
                        try { data = ActorHelper::GetObjectRef(widget, TEXT("NotificationData")); } catch (...) {}
                    }
                    if (IsRegionDiscoveryNotificationData(data, unlockDataCls)) {
                        stuckWidgets.push_back(widget);
                    }
                });
            } catch (...) { continue; }

            for (auto* widget : stuckWidgets) {
                if (!IsLiveObject(widget)) continue;
                try {
                    if (auto* hideFn = widget->GetFunctionByNameInChain(TEXT("HideCompleted"))) {
                        ActorHelper::FunctionCall(widget, hideFn).Invoke();
                    }
                } catch (...) {}
                InvokeObjectParamFunction(queue, TEXT("RemoveWidgetFromQueue"), TEXT("Widget"), widget);
                try {
                    if (auto* visFn = widget->GetFunctionByNameInChain(TEXT("SetVisibility"))) {
                        ActorHelper::FunctionCall(widget, visFn)
                            .Arg(TEXT("InVisibility"), SlateVisibilityCollapsed)
                            .Invoke();
                    }
                } catch (...) {}
                ++dismissedCount;
            }
        }

        if (dismissedCount > 0) {
            PS::RoutineLog("regions",
                STR("Banner watchdog dismissed {} stalled Region Discovered notification(s).\n"),
                dismissedCount);
        }
    }

    void DragonWildsRegionLoader::DispatchRegionBanner(UWorld* world, SpawnedRegion& entry) {
        if (!world || !entry.ShowBanner) return;
        auto* regionActor = entry.Actor.Get();
        if (!IsLiveObject(regionActor)) return;

        auto* fogClass = ResolveClassByPathOrName(RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
        auto* lastRevealProp = fogClass ? CastField<FDoubleProperty>(PropertyHelper::GetPropertyByName(fogClass, TEXT("LastRevealTimestamp"))) : nullptr;
        TArray<UObject*> fogComponents;
        if (fogClass) {
            UECustom::UObjectGlobals::GetObjectsOfClass(fogClass, fogComponents, true);
        }
        auto [mapUIAPI, primaryFog] = FindLocalMapUIAndFog(world, fogComponents);
        if (!primaryFog) return;

        const auto now = std::chrono::steady_clock::now();
        const bool cooldownReady = !entry.HasShownBanner
            || (entry.BannerOnEveryEntry
                && std::chrono::duration<double>(now - entry.ExitedAt).count() >= entry.BannerCooldownSeconds);
        if (!cooldownReady) return;

        const bool isReReveal = entry.HasShownBanner;
        if (lastRevealProp) {
            if (auto* tsPtr = lastRevealProp->ContainerPtrToValuePtr<double>(primaryFog)) {
                *tsPtr = 0.0;
            }
        }
        if (InvokeRegionRevealed(primaryFog, regionActor, isReReveal)) {
            entry.HasShownBanner = true;
            ArmBannerDismissWatchdog();
            PS::RoutineLog("regions",
                STR("Banner displayed for '{}' ('{}') ({}).\n"),
                RC::to_generic_string(entry.Key),
                RC::to_generic_string(entry.Title),
                isReReveal ? STR("re-entry") : STR("discover"));
        }
    }

    void DragonWildsRegionLoader::ProcessDeferredBanner(UWorld* world) {
        if (!world || m_deferredBannerRegionKey.empty()) {
            m_deferredBannerRegionKey.clear();
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if ((IsWorldFading(world) || m_groundSafetyHolding) && now < m_deferredBannerDeadline) {
            m_deferredBannerAt = now + DeferredBannerRetryInterval;
            EnsureFallbackTick();
            return;
        }
        const auto targetKey = std::move(m_deferredBannerRegionKey);
        m_deferredBannerRegionKey.clear();
        const auto playerLoc = FindLocalPlayerLocation(world);
        if (!playerLoc) return;
        for (auto& entry : m_spawnedRegions) {
            if (entry.Key != targetKey || !entry.PlayerWasInsideBounds) continue;
            const bool inBox = playerLoc->X() >= entry.MinX && playerLoc->X() <= entry.MaxX
                && playerLoc->Y() >= entry.MinY && playerLoc->Y() <= entry.MaxY
                && playerLoc->Z() >= entry.MinZ && playerLoc->Z() <= entry.MaxZ;
            const bool inBounds = inBox && (entry.Polygon.size() < 3
                || PointInPolygon2D(playerLoc->X(), playerLoc->Y(), entry.Polygon));
            if (inBounds) {
                DispatchRegionBanner(world, entry);
            }
            break;
        }
    }

    void DragonWildsRegionLoader::HandleRegionEntered(UWorld* world, SpawnedRegion& entry, const FVector& playerLoc, bool deferBanner) {
        if (!world || entry.PlayerWasInsideBounds) return;
        entry.PlayerWasInsideBounds = true;

        auto* regionActor = entry.Actor.Get();
        if (!IsLiveObject(regionActor)) return;

        auto* fogClass = ResolveClassByPathOrName(RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
        auto* currentRegionProp = fogClass ? CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(fogClass, TEXT("CurrentMapRegion"))) : nullptr;
        auto* lastRevealProp = fogClass ? CastField<FDoubleProperty>(PropertyHelper::GetPropertyByName(fogClass, TEXT("LastRevealTimestamp"))) : nullptr;

        TArray<UObject*> fogComponents;
        if (fogClass) {
            UECustom::UObjectGlobals::GetObjectsOfClass(fogClass, fogComponents, true);
        }

        auto [mapUIAPI, primaryFog] = FindLocalMapUIAndFog(world, fogComponents);
        const auto now = std::chrono::steady_clock::now();

        UObject* curReg = (primaryFog && currentRegionProp)
            ? currentRegionProp->GetObjectPropertyValue(currentRegionProp->ContainerPtrToValuePtr<void>(primaryFog))
            : nullptr;
        const bool nativeAlreadyMatched = (curReg && curReg == regionActor);

        bool changedOk = nativeAlreadyMatched;
        bool uiNotifiedOk = false;
        bool bannerTriggered = false;
        bool bannerDeferred = false;
        const bool isReReveal = entry.HasShownBanner;

        if (!nativeAlreadyMatched && primaryFog) {
            changedOk = InvokeObjectParamFunction(primaryFog, TEXT("Client_OnRegionChanged"), TEXT("NewRegion"), regionActor);
            if (mapUIAPI) {
                uiNotifiedOk = InvokeObjectParamFunction(mapUIAPI, TEXT("NotifyRegionChange"), TEXT("MapRegion"), regionActor);
            }
            SyncAudioRegionState(world, regionActor, entry.NativeMapRegionTag.empty() ? entry.RegionTag : entry.NativeMapRegionTag);

            if (entry.ShowBanner) {
                const bool cooldownReady = !entry.HasShownBanner
                    || (entry.BannerOnEveryEntry
                        && std::chrono::duration<double>(now - entry.ExitedAt).count() >= entry.BannerCooldownSeconds);
                if (cooldownReady) {
                    const bool shouldDefer = deferBanner || entry.IsFar || IsWorldFading(world) || m_groundSafetyHolding;
                    if (shouldDefer) {
                        // Delay initial-spawn / far-teleport banner past fades & portal transitions so
                        // WBP_PrimaryNotificationQueue's fade-out animation never stalls.
                        m_deferredBannerRegionKey = entry.Key;
                        m_deferredBannerAt = now + (deferBanner ? DeferredInitialBannerDelay : DeferredTeleportBannerDelay);
                        m_deferredBannerDeadline = now + DeferredBannerMaxWait;
                        bannerDeferred = true;
                        EnsureFallbackTick();
                    } else {
                        if (lastRevealProp) {
                            if (auto* tsPtr = lastRevealProp->ContainerPtrToValuePtr<double>(primaryFog)) {
                                *tsPtr = 0.0;
                            }
                        }
                        bannerTriggered = InvokeRegionRevealed(primaryFog, regionActor, isReReveal);
                        if (bannerTriggered) {
                            entry.HasShownBanner = true;
                            ArmBannerDismissWatchdog();
                        }
                    }
                }
            }
        }

        UObject* postReg = (primaryFog && currentRegionProp)
            ? currentRegionProp->GetObjectPropertyValue(currentRegionProp->ContainerPtrToValuePtr<void>(primaryFog))
            : nullptr;
        const auto audioTag = ReadAudioRegionTag(world);

        PS::RoutineLog("regions",
            STR("Entered '{}' ('{}') at ({:.0f},{:.0f},{:.0f}) | mode={} changed={} ui={} banner={}({}) currentRegion='{}' audioTag='{}'.\n"),
            RC::to_generic_string(entry.Key),
            RC::to_generic_string(entry.Title),
            playerLoc.X(), playerLoc.Y(), playerLoc.Z(),
            m_eventDrivenActive ? STR("event") : STR("fallback"),
            changedOk ? STR("ok") : STR("skip"),
            uiNotifiedOk ? STR("ok") : STR("skip"),
            bannerDeferred ? STR("deferred") : (bannerTriggered ? STR("ok") : STR("skip")),
            isReReveal ? STR("re-entry") : STR("discover"),
            IsLiveObject(postReg) ? postReg->GetName() : STR("<null>"),
            RC::to_generic_string(audioTag.empty() ? "<none>" : audioTag));
    }

    void DragonWildsRegionLoader::HandleRegionExited(UWorld* world, SpawnedRegion& entry) {
        if (!entry.PlayerWasInsideBounds) return;
        entry.PlayerWasInsideBounds = false;
        entry.PlayerWasInside = false;
        entry.ExitedAt = std::chrono::steady_clock::now();
        entry.RearmPending = entry.BannerOnEveryEntry;

        if (world && entry.BannerOnEveryEntry && entry.RegionId < 32) {
            if (auto* fogClass = ResolveClassByPathOrName(RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"))) {
                auto* bitmapProp = CastField<FUInt32Property>(PropertyHelper::GetPropertyByName(fogClass, TEXT("RevealedMapRegionsBitmap")));
                auto* lastRevealProp = CastField<FDoubleProperty>(PropertyHelper::GetPropertyByName(fogClass, TEXT("LastRevealTimestamp")));
                TArray<UObject*> fogComponents;
                UECustom::UObjectGlobals::GetObjectsOfClass(fogClass, fogComponents, true);
                const uint32_t bit = 1u << entry.RegionId;
                for (auto* fog : fogComponents) {
                    if (!IsLiveObject(fog) || !InWorld(fog, world)) continue;
                    if (bitmapProp) {
                        if (auto* bitmapPtr = bitmapProp->ContainerPtrToValuePtr<uint32_t>(fog)) {
                            *bitmapPtr &= ~bit;
                        }
                    }
                    if (lastRevealProp) {
                        if (auto* tsPtr = lastRevealProp->ContainerPtrToValuePtr<double>(fog)) {
                            *tsPtr = 0.0;
                        }
                    }
                }
            }
        }

        PS::RoutineLog("regions", STR("Exited '{}' (mode={}).\n"),
            RC::to_generic_string(entry.Key),
            m_eventDrivenActive ? STR("event") : STR("fallback"));
    }

    void DragonWildsRegionLoader::SyncPlayerRegionMembership(UWorld* world, AActor* playerActor, bool isLocalPlayer, bool deferBanner) {
        if (!world || !IsLiveObject(playerActor) || m_spawnedRegions.empty()) return;
        FVector loc{};
        try {
            loc = ActorHelper::GetActorLocation(playerActor);
        } catch (...) { return; }
        if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return;

        bool farChanged = false;
        bool enteredFar = false;
        for (auto& entry : m_spawnedRegions) {
            const bool inBox = loc.X() >= entry.MinX && loc.X() <= entry.MaxX
                && loc.Y() >= entry.MinY && loc.Y() <= entry.MaxY
                && loc.Z() >= entry.MinZ && loc.Z() <= entry.MaxZ;
            const bool inBounds = inBox && (entry.Polygon.size() < 3
                || PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon));

            if (isLocalPlayer) {
                if (inBounds && !entry.PlayerWasInsideBounds) {
                    HandleRegionEntered(world, entry, loc, deferBanner);
                    if (entry.IsFar && entry.EnableFarSystems) {
                        farChanged = true;
                        if (entry.Bridge.GroundSafetyEnabled) {
                            enteredFar = true;
                        }
                    }
                } else if (!inBounds && entry.PlayerWasInsideBounds) {
                    HandleRegionExited(world, entry);
                    if (entry.IsFar && entry.EnableFarSystems) {
                        farChanged = true;
                    }
                }
            } else if (inBounds && entry.IsFar && entry.EnableFarSystems) {
                farChanged = true;
            }
        }

        if (farChanged) {
            SyncFarNavForWorld(world);
        }
        if (isLocalPlayer && enteredFar) {
            ArmGroundSafety(loc, world);
        }
    }

    void DragonWildsRegionLoader::CheckInitialOverlaps(UWorld* world) {
        if (!world || m_spawnedRegions.empty()) return;
        if (auto* player = FindLocalPlayerActor(world)) {
            SyncPlayerRegionMembership(world, player, true, true);
        }
    }

    void DragonWildsRegionLoader::MaintainBannerReEntry(UWorld* world) {
        if (!world || m_spawnedRegions.empty()) return;

        // Fallback geometric entry/exit tracking used ONLY when RuneSchema.RegionBridge
        // cooked volume content is not mounted.
        if (auto* player = FindLocalPlayerActor(world)) {
            SyncPlayerRegionMembership(world, player, true, false);
        }

        auto* fogClass = ResolveClassByPathOrName(RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
        auto* currentRegionProp = fogClass ? CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(fogClass, TEXT("CurrentMapRegion"))) : nullptr;
        auto* bitmapProp = fogClass ? CastField<FUInt32Property>(PropertyHelper::GetPropertyByName(fogClass, TEXT("RevealedMapRegionsBitmap"))) : nullptr;
        auto* lastRevealProp = fogClass ? CastField<FDoubleProperty>(PropertyHelper::GetPropertyByName(fogClass, TEXT("LastRevealTimestamp"))) : nullptr;
        if (!fogClass || !currentRegionProp || !bitmapProp) return;
        bool anyReEntry = false;
        for (const auto& entry : m_spawnedRegions) {
            if (entry.BannerOnEveryEntry) { anyReEntry = true; break; }
        }
        if (!anyReEntry) return;

        TArray<UObject*> fogComponents;
        UECustom::UObjectGlobals::GetObjectsOfClass(fogClass, fogComponents, true);
        const auto now = std::chrono::steady_clock::now();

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
            m_oneShotResyncPending = false;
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
                PS::RoutineLog("regions", STR("[diag] Waiting in {} | mapRegionClass={} subsystemClass={} subsystem={}\n"),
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
                m_oneShotResyncPending = false;
                MaintainBannerReEntry(world);
                return;
            }
        }

        if (sameWorld) {
            DestroySpawnedRegions(world);
            CleanupFarNavState(world);
        } else {
            m_spawnedRegions.clear();
            m_farPlayerNavs.clear();
            m_navDonorVolume = {};
            m_farNavWorldReady = false;
            m_farBuildCellEnsured = false;
            m_farBuildingCheatActive = false;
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

        // Collect live RegionalWeather entries once so unregistered custom RegionTags can map
        // onto a genuine UGameplayTagsManager-registered Location.Region.* tag matching their weather profile.
        std::vector<UObject*> worldWeatherEntries;
        if (auto* weatherActorClass = ResolveClassByPathOrName(RegionWeatherActorClassPath, TEXT("RegionSpecificGlobalWeatherActor"))) {
            auto* weathersProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(weatherActorClass, TEXT("Weathers")));
            auto* elemObjProp = weathersProp ? CastField<FObjectPropertyBase>(weathersProp->GetInner()) : nullptr;
            if (weathersProp && elemObjProp) {
                TArray<UObject*> weatherActors;
                UECustom::UObjectGlobals::GetObjectsOfClass(weatherActorClass, weatherActors, true);
                for (auto* wa : weatherActors) {
                    if (!IsLiveObject(wa) || !InWorld(wa, world)) continue;
                    UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(wa), weathersProp);
                    helper.ForEachElement([&](void* elem) {
                        if (!elem) return;
                        if (auto* obj = elemObjProp->GetObjectPropertyValue(elem); IsLiveObject(obj)) {
                            worldWeatherEntries.push_back(obj);
                        }
                    });
                }
            }
        }

        auto resolveNativeGameplayTag = [&](const PS::MapAreas::Area& area, const std::string& customTag) -> std::string {
            if (!area.EnableFarSystems || (!area.RegionBridge.UtilityMagicEnabled && !area.RegionBridge.WeatherEnabled)) {
                return customTag;
            }
            if (IsGameplayTagRegisteredUnder(customTag, "Location.Region")) {
                return customTag;
            }
            if (!area.WeatherTag.empty() && IsGameplayTagRegisteredUnder(area.WeatherTag, "Location.Region")) {
                return area.WeatherTag;
            }
            if (!area.RegionBridge.WeatherFallbackTag.empty()
                && IsGameplayTagRegisteredUnder(area.RegionBridge.WeatherFallbackTag, "Location.Region")) {
                return area.RegionBridge.WeatherFallbackTag;
            }
            if (auto* chosenWeather = FindMatchingWeatherEntry(
                    worldWeatherEntries, area.WeatherTag, area.RegionBridge.WeatherProfile,
                    area.WeatherType, area.RegionBridge.WeatherFallbackTag)) {
                if (auto* tagsProp = CastField<FStructProperty>(
                        PropertyHelper::GetPropertyByName(chosenWeather->GetClassPrivate(), TEXT("RegionTags")))) {
                    const auto regTag = FirstRegisteredRegionTagInContainer(chosenWeather, tagsProp);
                    if (!regTag.empty()) return regTag;
                }
            }
            return DefaultRegisteredRegionTag;
        };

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
                // Default rectangle in negative 2D signed-area winding matching vanilla BP_MapRegion.
                worldVertices = {
                    FVector(area.Min.X, area.Min.Y, centerZ),
                    FVector(area.Min.X, area.Max.Y, centerZ),
                    FVector(area.Max.X, area.Max.Y, centerZ),
                    FVector(area.Max.X, area.Min.Y, centerZ),
                };
                localVertices = {
                    FVector(area.Min.X - centerX, area.Min.Y - centerY, 0.0),
                    FVector(area.Min.X - centerX, area.Max.Y - centerY, 0.0),
                    FVector(area.Max.X - centerX, area.Max.Y - centerY, 0.0),
                    FVector(area.Max.X - centerX, area.Min.Y - centerY, 0.0),
                };
            }
            EnsureNegativeSignedArea2D(worldVertices, localVertices);

            const uint8_t regionId = AllocateRegionId(area, usedIds);
            const std::string effectiveTag = area.RegionTag.empty()
                ? ("Location.Region." + area.Id)
                : area.RegionTag;
            const std::string nativeMapRegionTag = resolveNativeGameplayTag(area, effectiveTag);

            try {
                auto* actor = ActorHelper::SpawnActor(world, mapRegionClass, center, FRotator{}, [&](AActor* spawned) {
                    spawned->SetFlags(RF_Transient);
                    SetBoolPropIfPresent(spawned, TEXT("bSkipSpudStore"), true);
                    try {
                        ActorHelper::FunctionCall replicate(spawned, TEXT("/Script/Engine.Actor:SetReplicates"));
                        replicate.Arg(TEXT("bInReplicates"), false).Invoke();
                    } catch (...) {}

                    if (regionNameProp) {
                        PropertyHelper::CopyJsonValueToContainer(spawned, regionNameProp, area.Title);
                    }
                    if (regionTagProp) {
                        PropertyHelper::CopyJsonValueToContainer(spawned, regionTagProp, nlohmann::json{{"TagName", nativeMapRegionTag}});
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

                    AActor* bridgeVolume = nullptr;
                    if (area.RegionBridge.EventOverlapEnabled)
                    if (auto* volumeClass = ActorHelper::ResolveClass(RegionBridgeVolumeClassPath)) {
                        const double boxCenterZ = (area.MinZ + area.MaxZ) * 0.5;
                        const FVector boxCenter(centerX, centerY, boxCenterZ);
                        const FVector halfExtent(
                            std::max(100.0, (area.Max.X - area.Min.X) * 0.5),
                            std::max(100.0, (area.Max.Y - area.Min.Y) * 0.5),
                            std::max(100.0, (area.MaxZ - area.MinZ) * 0.5));
                        try {
                            bridgeVolume = ActorHelper::SpawnActor(world, volumeClass, boxCenter, FRotator{}, [&](AActor* vol) {
                                vol->SetFlags(RF_Transient);
                                SetBoolPropIfPresent(vol, TEXT("bSkipSpudStore"), true);
                                try {
                                    ActorHelper::FunctionCall rep(vol, TEXT("/Script/Engine.Actor:SetReplicates"));
                                    rep.Arg(TEXT("bInReplicates"), false).Invoke();
                                } catch (...) {}
                                try {
                                    ActorHelper::FunctionCall col(vol, TEXT("/Script/Engine.Actor:SetActorEnableCollision"));
                                    col.Arg(TEXT("bNewActorEnableCollision"), true).Invoke();
                                } catch (...) {}
                                if (auto* keyProp = PropertyHelper::GetPropertyByName(volumeClass, TEXT("RegionKey"))) {
                                    PropertyHelper::CopyJsonValueToContainer(vol, keyProp, area.Key());
                                }
                                if (auto* box = ActorHelper::GetObjectRef(vol, TEXT("CollisionComponent")); IsLiveObject(box)) {
                                    try {
                                        ActorHelper::FunctionCall(box, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                                            .Arg(TEXT("NewMobility"), MobilityMovable).Invoke();
                                    } catch (...) {}
                                    try {
                                        ActorHelper::FunctionCall(box, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionEnabled"))
                                            .Arg(TEXT("NewType"), CollisionQueryOnly).Invoke();
                                        ActorHelper::FunctionCall(box, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionResponseToAllChannels"))
                                            .Arg(TEXT("NewResponse"), CollisionResponseOverlap).Invoke();
                                        ActorHelper::FunctionCall(box, TEXT("/Script/Engine.PrimitiveComponent:SetGenerateOverlapEvents"))
                                            .Arg(TEXT("bInGenerateOverlapEvents"), true).Invoke();
                                    } catch (...) {}
                                    ActorHelper::FunctionCall(box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                                        .Arg(TEXT("InBoxExtent"), halfExtent)
                                        .Arg(TEXT("bUpdateOverlaps"), false)
                                        .Invoke();
                                }
                            });
                            if (IsLiveObject(bridgeVolume)) {
                                if (auto* box = ActorHelper::GetObjectRef(bridgeVolume, TEXT("CollisionComponent")); IsLiveObject(box)) {
                                    ActorHelper::FunctionCall(box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                                        .Arg(TEXT("InBoxExtent"), halfExtent)
                                        .Arg(TEXT("bUpdateOverlaps"), true)
                                        .Invoke();
                                }
                            }
                        } catch (const std::exception& volErr) {
                            PS::Log<LogLevel::Warning>(STR("[regions] Failed to spawn BP_RegionBridgeVolume for '{}': {}\n"),
                                RC::to_generic_string(area.Key()), RC::to_generic_string(volErr.what()));
                            bridgeVolume = nullptr;
                        }
                    }

                    SpawnedRegion record;
                    record.Actor = PS::WeakObject(actor);
                    if (IsLiveObject(bridgeVolume)) {
                        record.BridgeVolume = PS::WeakObject(bridgeVolume);
                    }
                    record.Key = area.Key();
                    record.Title = area.Title;
                    record.RegionTag = effectiveTag;
                    record.NativeMapRegionTag = nativeMapRegionTag;
                    record.WeatherTag = area.WeatherTag;
                    record.WeatherType = area.WeatherType;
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
                    record.ShowBanner = area.ShowBanner;
                    record.BannerOnEveryEntry = area.BannerOnEveryEntry;
                    record.BannerCooldownSeconds = area.BannerCooldownSeconds;
                    record.EnableFarSystems = area.EnableFarSystems;
                    record.Bridge = area.RegionBridge;
                    record.IsFar = IsFarLocation(center);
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

                    PS::RoutineLog("regions", STR("Spawned native MapRegion '{}' ('{}', tag='{}', nativeTag='{}', RegionID={}, PowerLevel={}, points={}, explicitSetAdd={}, bannerEveryEntry={}) in {}.\n"),
                        RC::to_generic_string(area.Key()),
                        RC::to_generic_string(area.Title),
                        RC::to_generic_string(effectiveTag),
                        RC::to_generic_string(nativeMapRegionTag),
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

        size_t bridgeVolumesCount = 0;
        for (const auto& entry : m_spawnedRegions) {
            if (IsLiveObject(entry.BridgeVolume.Get())) ++bridgeVolumesCount;
        }
        const size_t weatherEnrolled = EnrollRegionsInWeather(world);
        const size_t utilityMagicEnrolled = EnrollRegionsInUtilityMagic(world);

        m_oneShotResyncPending = false;
        m_eventDrivenActive = (spawnedCount > 0 && bridgeVolumesCount == spawnedCount);
        if (m_eventDrivenActive) {
            CheckInitialOverlaps(world);
            if (!NeedsMaintenanceTick()) {
                StopFallbackTick();
            }
        } else if (spawnedCount > 0) {
            EnsureFallbackTick();
        }

        const int32_t setCountAfter = GetMapRegionsSetCount(subsystem);
        PS::RoutineLog("regions", STR("Synced {} native MapRegion actor(s) in {} (WorldMapSubsystem.MapRegions: {} -> {}, volumes={}, weather={}, utilityMagic={}, mode={}, sample: {}).\n"),
            spawnedCount,
            RC::to_generic_string(worldPath),
            setCountBefore,
            setCountAfter,
            bridgeVolumesCount,
            weatherEnrolled,
            utilityMagicEnrolled,
            m_eventDrivenActive ? STR("event-driven") : STR("polling-fallback"),
            RC::to_generic_string(sampleDiag.empty() ? "none" : sampleDiag));
    }

    size_t DragonWildsRegionLoader::EnrollRegionsInWeather(UWorld* world) {
        if (!world || m_spawnedRegions.empty()) return 0;
        auto* weatherActorClass = ResolveClassByPathOrName(RegionWeatherActorClassPath, TEXT("RegionSpecificGlobalWeatherActor"));
        if (!weatherActorClass) return 0;
        auto* weathersProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(weatherActorClass, TEXT("Weathers")));
        auto* elemObjProp = weathersProp ? CastField<FObjectPropertyBase>(weathersProp->GetInner()) : nullptr;
        if (!weathersProp || !elemObjProp) return 0;

        TArray<UObject*> weatherActors;
        UECustom::UObjectGlobals::GetObjectsOfClass(weatherActorClass, weatherActors, true);

        size_t enrolled = 0;
        for (auto* actor : weatherActors) {
            if (!IsLiveObject(actor) || !InWorld(actor, world)) continue;
            std::vector<UObject*> weatherEntries;
            UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(actor), weathersProp);
            helper.ForEachElement([&](void* elem) {
                if (!elem) return;
                if (auto* obj = elemObjProp->GetObjectPropertyValue(elem); IsLiveObject(obj)) {
                    weatherEntries.push_back(obj);
                }
            });
            if (weatherEntries.empty()) continue;

            for (const auto& region : m_spawnedRegions) {
                if (!region.EnableFarSystems || !region.Bridge.WeatherEnabled || region.RegionTag.empty()) continue;

                UObject* chosenWeather = FindMatchingWeatherEntry(
                    weatherEntries,
                    region.WeatherTag,
                    region.Bridge.WeatherProfile,
                    region.WeatherType,
                    region.Bridge.WeatherFallbackTag);
                if (!chosenWeather) continue;

                auto* tagsProp = CastField<FStructProperty>(
                    PropertyHelper::GetPropertyByName(chosenWeather->GetClassPrivate(), TEXT("RegionTags")));
                if (tagsProp) {
                    bool added = false;
                    if (!region.NativeMapRegionTag.empty()
                        && AppendTagToGameplayTagContainer(chosenWeather, tagsProp, region.NativeMapRegionTag)) {
                        added = true;
                    }
                    if (AppendTagToGameplayTagContainer(chosenWeather, tagsProp, region.RegionTag)) {
                        added = true;
                    }
                    if (added) ++enrolled;
                }
            }
        }
        return enrolled;
    }

    size_t DragonWildsRegionLoader::EnrollRegionsInUtilityMagic(UWorld* world, UObject* specificVisualizer) {
        if (!world || m_spawnedRegions.empty()) return 0;
        auto* visBaseClass = ResolveClassByPathOrName(BuildStructureVisualizerClassPath, TEXT("SpellPlacementVisualizer_BuildStructure"));
        if (!visBaseClass) return 0;

        auto enrollTarget = [&](UObject* target) -> size_t {
            if (!target || target->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed | RF_FinishDestroyed))) return 0;
            auto* permProp = CastField<FStructProperty>(
                PropertyHelper::GetPropertyByName(target->GetClassPrivate(), TEXT("PermittedLocationTagsForPlacement")));
            if (!permProp) return 0;
            size_t added = 0;
            for (const auto& region : m_spawnedRegions) {
                if (!region.EnableFarSystems || !region.Bridge.UtilityMagicEnabled || region.RegionTag.empty()) continue;
                bool enrolledOne = false;
                if (!region.NativeMapRegionTag.empty()
                    && AppendTagToGameplayTagContainer(target, permProp, region.NativeMapRegionTag)) {
                    enrolledOne = true;
                }
                if (AppendTagToGameplayTagContainer(target, permProp, region.RegionTag)) {
                    enrolledOne = true;
                }
                if (enrolledOne) ++added;
            }
            return added;
        };

        size_t totalAdded = 0;
        if (specificVisualizer) {
            totalAdded += enrollTarget(specificVisualizer);
            if (auto* cls = specificVisualizer->GetClassPrivate()) {
                if (auto* cdo = cls->GetClassDefaultObject().Get()) {
                    totalAdded += enrollTarget(cdo);
                }
            }
            return totalAdded;
        }

        // Enroll all loaded BuildStructure visualizer CDOs (SummonShelter, DivineRock, PileEmUp, etc.).
        UObjectGlobals::ForEachUObject([&](UObject* candidate, int32_t, int32_t) -> LoopAction {
            if (!candidate || !candidate->IsA<UClass>()) return LoopAction::Continue;
            auto* cls = static_cast<UClass*>(candidate);
            if (!cls->IsChildOf(visBaseClass)) return LoopAction::Continue;
            if (auto* cdo = cls->GetClassDefaultObject().Get()) {
                totalAdded += enrollTarget(cdo);
            }
            return LoopAction::Continue;
        });

        // Also enroll any already-spawned live instances in this world.
        TArray<UObject*> liveVisualizers;
        UECustom::UObjectGlobals::GetObjectsOfClass(visBaseClass, liveVisualizers, true);
        for (auto* vis : liveVisualizers) {
            if (IsLiveObject(vis) && InWorld(vis, world)) {
                totalAdded += enrollTarget(vis);
            }
        }
        return totalAdded;
    }

    bool DragonWildsRegionLoader::EnsureWorldFarNavReady(UWorld* world) {
        if (!world) return false;
        if (m_farNavWorldReady) return true;

        try {
            if (!PS::Network::OwnsGameplay(PS::Network::Detect(world).Mode)) return false;
        } catch (...) {
            return false;
        }

        // 1. Lock bFixedTilePoolSize=true on all ARecastNavMesh BEFORE enabling NavigationInvokers
        //    so mainland dtNavMesh is never wiped or rebuilt.
        if (auto* recastClass = ResolveClassByPathOrName(RecastNavMeshClassPath, TEXT("RecastNavMesh"))) {
            TArray<UObject*> navMeshes;
            UECustom::UObjectGlobals::GetObjectsOfClass(recastClass, navMeshes, true);
            for (auto* nav : navMeshes) {
                if (!IsLiveObject(nav) || !InWorld(nav, world)) continue;
                SetBoolPropIfPresent(nav, TEXT("bFixedTilePoolSize"), true);
            }
        }

        // 2. Enable NavigationInvokers + tile job budget on UNavigationSystemV1.
        auto* navSysClass = ResolveClassByPathOrName(NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"));
        UObject* navSysCdo = navSysClass ? navSysClass->GetClassDefaultObject().Get() : nullptr;
        if (!navSysClass || !navSysCdo) return false;

        UObject* navSys = nullptr;
        try {
            ActorHelper::FunctionCall getNav(navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
            getNav.Arg(TEXT("WorldContextObject"), static_cast<UObject*>(world)).Invoke();
            navSys = getNav.Result<UObject*>();
        } catch (...) {}
        if (!IsLiveObject(navSys)) return false;

        SetBoolPropIfPresent(navSys, TEXT("bGenerateNavigationOnlyAroundNavigationInvokers"), true);
        try {
            ActorHelper::FunctionCall setJobs(navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:SetMaxSimultaneousTileGenerationJobsCount"));
            setJobs.Arg(TEXT("MaxNumberOfJobs"), static_cast<int32>(64)).Invoke();
        } catch (...) {}

        m_farNavWorldReady = true;
        PS::RoutineLog("regions",
            STR("Far-region dynamic NavMesh armed (bFixedTilePoolSize=true, NavigationInvokers=true, maxJobs=64).\n"));
        return true;
    }

    void DragonWildsRegionLoader::EnsureGlobalBuildingCell(UWorld* world) {
        if (!world || m_farBuildCellEnsured) return;
        try {
            if (!PS::Network::OwnsGameplay(PS::Network::Detect(world).Mode)) return;
        } catch (...) { return; }

        auto* cellClass = ResolveClassByPathOrName(CellBuildingManagerClassPath, TEXT("CellBuildingManager"));
        if (!cellClass) return;

        auto* globalProp = CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(cellClass, TEXT("bIsGlobal")));
        TArray<UObject*> existing;
        UECustom::UObjectGlobals::GetObjectsOfClass(cellClass, existing, true);
        for (auto* obj : existing) {
            if (!IsLiveObject(obj) || !InWorld(obj, world)) continue;
            if (globalProp && globalProp->GetPropertyValueInContainer(obj)) {
                m_farBuildCellEnsured = true;
                return;
            }
        }

        try {
            ActorHelper::SpawnActor(world, cellClass, FVector(0.0, 0.0, 0.0), FRotator{}, [&](AActor* cell) {
                cell->SetFlags(RF_Transient);
                SetBoolPropIfPresent(cell, TEXT("bIsGlobal"), true);
            });
            m_farBuildCellEnsured = true;
        } catch (const std::exception& err) {
            PS::Log<LogLevel::Warning>(STR("[regions] Failed to ensure global CellBuildingManager: {}\n"),
                RC::to_generic_string(err.what()));
        }
    }

    void DragonWildsRegionLoader::UpdateBuildingCheatFlag(UWorld* world, bool anyFarPlayer) {
        if (!world || m_farBuildingCheatActive == anyFarPlayer) return;
        auto* buildingSubClass = ResolveClassByPathOrName(BuildingSubsystemClassPath, TEXT("BuildingSubsystem"));
        if (!buildingSubClass) return;
        auto* buildingSub = FindWorldMapSubsystemForWorld(world, buildingSubClass);
        if (!IsLiveObject(buildingSub)) return;
        if (SetBoolPropIfPresent(buildingSub, TEXT("bCheatAlwaysAllowBuilding"), anyFarPlayer)) {
            m_farBuildingCheatActive = anyFarPlayer;
        }
    }

    void DragonWildsRegionLoader::CleanupFarNavState(UWorld* expectedWorld) {
        for (auto& state : m_farPlayerNavs) {
            if (auto* vol = state.NavVolume.Get(); IsLiveObject(vol) && vol->IsA<AActor>()) {
                if (!expectedWorld || InWorld(vol, expectedWorld)) {
                    try { ActorHelper::DestroyActor(static_cast<AActor*>(vol)); } catch (...) {}
                }
            }
        }
        m_farPlayerNavs.clear();
        if (expectedWorld) {
            UpdateBuildingCheatFlag(expectedWorld, false);
        }
    }

    void DragonWildsRegionLoader::SyncFarNavForWorld(UWorld* world) {
        if (!world) return;
        bool hasAuthority = false;
        try {
            hasAuthority = PS::Network::OwnsGameplay(PS::Network::Detect(world).Mode);
        } catch (...) { return; }

        auto* playerClass = ResolveClassByPathOrName(DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
        if (!playerClass) return;

        auto findRegisteredFarRegion = [&](const FVector& loc) -> const SpawnedRegion* {
            for (const auto& entry : m_spawnedRegions) {
                if (!entry.IsFar || !entry.EnableFarSystems) continue;
                if (loc.X() >= entry.MinX && loc.X() <= entry.MaxX
                    && loc.Y() >= entry.MinY && loc.Y() <= entry.MaxY
                    && loc.Z() >= entry.MinZ && loc.Z() <= entry.MaxZ) {
                    if (entry.Polygon.size() < 3 || PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon)) {
                        return &entry;
                    }
                }
            }
            return nullptr;
        };

        // Client-side: keep local building placement flag synced when standing in a far custom region.
        if (!hasAuthority) {
            if (const auto localLoc = FindLocalPlayerLocation(world)) {
                const auto* reg = findRegisteredFarRegion(*localLoc);
                UpdateBuildingCheatFlag(world, reg && reg->Bridge.AllowBuilding);
            }
            return;
        }

        TArray<UObject*> players;
        UECustom::UObjectGlobals::GetObjectsOfClass(playerClass, players, true);

        struct FarPlayerEntry {
            AActor* Actor = nullptr;
            FVector Loc{};
            const SpawnedRegion* Region = nullptr;
        };
        std::vector<FarPlayerEntry> farNavPlayers;
        std::vector<std::pair<AActor*, FVector>> allPlayers;
        bool anyFarBuilding = false;
        for (auto* obj : players) {
            if (!IsLiveObject(obj) || !obj->IsA<AActor>() || !InWorld(obj, world)) continue;
            auto* playerActor = static_cast<AActor*>(obj);
            try {
                const auto loc = ActorHelper::GetActorLocation(playerActor);
                if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) continue;
                allPlayers.emplace_back(playerActor, loc);
                if (const auto* reg = findRegisteredFarRegion(loc)) {
                    if (reg->Bridge.AllowBuilding) anyFarBuilding = true;
                    if (reg->Bridge.NavMeshEnabled) {
                        farNavPlayers.push_back({playerActor, loc, reg});
                    }
                }
            } catch (...) {}
        }

        const bool anyFar = !farNavPlayers.empty();
        if (anyFarBuilding) {
            EnsureGlobalBuildingCell(world);
        }
        UpdateBuildingCheatFlag(world, anyFarBuilding);

        if (!anyFar && !m_farNavWorldReady && m_farPlayerNavs.empty()) {
            return;
        }

        if (anyFar && !EnsureWorldFarNavReady(world)) {
            return;
        }

        auto* navSysClass = ResolveClassByPathOrName(NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"));
        UObject* navSysCdo = navSysClass ? navSysClass->GetClassDefaultObject().Get() : nullptr;
        UObject* navSys = nullptr;
        if (navSysCdo) {
            try {
                ActorHelper::FunctionCall getNav(navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
                getNav.Arg(TEXT("WorldContextObject"), static_cast<UObject*>(world)).Invoke();
                navSys = getNav.Result<UObject*>();
            } catch (...) {}
        }
        if (!IsLiveObject(navSys)) return;

        // Register all players with appropriate NavigationInvoker radii.
        for (const auto& [playerActor, loc] : allPlayers) {
            const auto* reg = findRegisteredFarRegion(loc);
            const bool far = (reg && reg->Bridge.NavMeshEnabled) || IsFarLocation(loc);
            const float genRadius = reg ? static_cast<float>(reg->Bridge.NavMeshGenRadiusCm)
                                        : (far ? FarNavGenRadiusCm : MainlandNavGenRadiusCm);
            const float remRadius = reg ? static_cast<float>(reg->Bridge.NavMeshRemRadiusCm)
                                        : (far ? FarNavRemRadiusCm : MainlandNavRemRadiusCm);
            try {
                ActorHelper::FunctionCall regCall(navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:RegisterNavigationInvoker"));
                regCall.Arg(TEXT("Invoker"), static_cast<UObject*>(playerActor))
                    .Arg(TEXT("TileGenerationRadius"), genRadius)
                    .Arg(TEXT("TileRemovalRadius"), remRadius)
                    .Invoke();
            } catch (...) {}
        }

        // Clean up NavMeshBoundsVolumes for players who left far regions or disconnected.
        for (auto it = m_farPlayerNavs.begin(); it != m_farPlayerNavs.end();) {
            auto* playerObj = it->Player.Get();
            const bool stillFar = IsLiveObject(playerObj) && std::any_of(
                farNavPlayers.begin(), farNavPlayers.end(),
                [&](const auto& entry) { return static_cast<UObject*>(entry.Actor) == playerObj; });
            if (!stillFar) {
                if (auto* vol = it->NavVolume.Get(); IsLiveObject(vol) && vol->IsA<AActor>()) {
                    try { ActorHelper::DestroyActor(static_cast<AActor*>(vol)); } catch (...) {}
                }
                it = m_farPlayerNavs.erase(it);
            } else {
                ++it;
            }
        }

        // Keep local region exit state synced if the player teleported out of a far region.
        if (auto* localPlayer = FindLocalPlayerActor(world)) {
            try {
                const auto localLoc = ActorHelper::GetActorLocation(localPlayer);
                if (std::isfinite(localLoc.X()) && std::isfinite(localLoc.Y()) && std::isfinite(localLoc.Z())) {
                    for (auto& entry : m_spawnedRegions) {
                        if (!entry.PlayerWasInsideBounds) continue;
                        const bool inBox = localLoc.X() >= entry.MinX && localLoc.X() <= entry.MaxX
                            && localLoc.Y() >= entry.MinY && localLoc.Y() <= entry.MaxY
                            && localLoc.Z() >= entry.MinZ && localLoc.Z() <= entry.MaxZ;
                        const bool inBounds = inBox && (entry.Polygon.size() < 3
                            || PointInPolygon2D(localLoc.X(), localLoc.Y(), entry.Polygon));
                        if (!inBounds) {
                            HandleRegionExited(world, entry);
                        }
                    }
                }
            } catch (...) {}
        }

        if (!anyFar) {
            return;
        }

        // Locate a mainland donor ANavMeshBoundsVolume to clone Brush + BrushBodySetup.
        auto* navVolClass = ResolveClassByPathOrName(NavMeshBoundsVolumeClassPath, TEXT("NavMeshBoundsVolume"));
        if (!navVolClass) return;

        AActor* donor = static_cast<AActor*>(m_navDonorVolume.Get());
        int32_t scannedVols = 0;
        if (!IsLiveObject(donor) || !InWorld(donor, world)) {
            donor = nullptr;
            TArray<UObject*> existingVols;
            UECustom::UObjectGlobals::GetObjectsOfClass(navVolClass, existingVols, true);
            scannedVols = existingVols.Num();
            for (auto* candidate : existingVols) {
                if (!IsLiveObject(candidate) || !candidate->IsA<AActor>() || !InWorld(candidate, world)) continue;
                if (candidate->HasAnyFlags(RF_Transient)) continue;
                try {
                    UObject* candBrush = ActorHelper::GetObjectRef(candidate, TEXT("Brush"));
                    if (!IsLiveObject(candBrush)) {
                        if (auto* candBC = ActorHelper::GetObjectRef(candidate, TEXT("BrushComponent")); IsLiveObject(candBC)) {
                            candBrush = ActorHelper::GetObjectRef(candBC, TEXT("Brush"));
                        }
                    }
                    if (IsLiveObject(candBrush)) {
                        donor = static_cast<AActor*>(candidate);
                        m_navDonorVolume = PS::WeakObject(donor);
                        break;
                    }
                } catch (...) {}
            }
        }
        if (!donor) {
            PS::Log<LogLevel::Warning>(STR("[regions] Far NavMesh: no donor ANavMeshBoundsVolume with Brush found (scanned={}).\n"), scannedVols);
            return;
        }

        UObject* srcBrush = nullptr;
        UObject* srcBodySetup = nullptr;
        try {
            srcBrush = ActorHelper::GetObjectRef(donor, TEXT("Brush"));
            if (auto* srcBC = ActorHelper::GetObjectRef(donor, TEXT("BrushComponent")); IsLiveObject(srcBC)) {
                if (!IsLiveObject(srcBrush)) srcBrush = ActorHelper::GetObjectRef(srcBC, TEXT("Brush"));
                srcBodySetup = ActorHelper::GetObjectRef(srcBC, TEXT("BrushBodySetup"));
            }
        } catch (...) {}
        if (!IsLiveObject(srcBrush)) return;

        // Ensure or move one transient ANavMeshBoundsVolume per far player (or centered on regionBounds).
        for (const auto& farEntry : farNavPlayers) {
            auto* playerActor = farEntry.Actor;
            const auto& loc = farEntry.Loc;
            const auto* reg = farEntry.Region;
            const bool useRegionBounds = reg && reg->Bridge.NavMeshBoundsMode == "regionBounds";
            const FVector targetCenter = useRegionBounds
                ? FVector((reg->MinX + reg->MaxX) * 0.5, (reg->MinY + reg->MaxY) * 0.5, loc.Z())
                : loc;
            const FVector targetScale = useRegionBounds
                ? FVector(
                    std::clamp((reg->MaxX - reg->MinX) / 6000.0, 3.0, 20.0),
                    std::clamp((reg->MaxY - reg->MinY) / 5500.0, 3.0, 20.0),
                    7.0)
                : FVector(3.0, 3.0, 7.0);
            const double hysteresisCm = reg ? (reg->Bridge.NavMeshHysteresisM * 100.0) : FarNavHysteresisCm;

            FarPlayerNavState* state = nullptr;
            for (auto& existingState : m_farPlayerNavs) {
                if (existingState.Player.Get() == playerActor) {
                    state = &existingState;
                    break;
                }
            }
            if (!state) {
                FarPlayerNavState created;
                created.Player = PS::WeakObject(playerActor);
                m_farPlayerNavs.push_back(std::move(created));
                state = &m_farPlayerNavs.back();
            }

            auto* navVol = static_cast<AActor*>(state->NavVolume.Get());
            if (!IsLiveObject(navVol) || !InWorld(navVol, world)) {
                try {
                    navVol = ActorHelper::SpawnActor(
                        world, navVolClass, targetCenter, FRotator{},
                        [&](AActor* spawnedVol) {
                            spawnedVol->SetFlags(RF_Transient);
                            SetBoolPropIfPresent(spawnedVol, TEXT("bSkipSpudStore"), true);
                            try {
                                ActorHelper::FunctionCall rep(spawnedVol, TEXT("/Script/Engine.Actor:SetReplicates"));
                                rep.Arg(TEXT("bInReplicates"), false).Invoke();
                            } catch (...) {}
                            try {
                                ActorHelper::FunctionCall col(spawnedVol, TEXT("/Script/Engine.Actor:SetActorEnableCollision"));
                                col.Arg(TEXT("bNewActorEnableCollision"), false).Invoke();
                            } catch (...) {}
                            try { ActorHelper::SetObjectRef(spawnedVol, TEXT("Brush"), srcBrush); } catch (...) {}
                            try {
                                if (auto* dstBC = ActorHelper::GetObjectRef(spawnedVol, TEXT("BrushComponent")); IsLiveObject(dstBC)) {
                                    ActorHelper::SetObjectRef(dstBC, TEXT("Brush"), srcBrush);
                                    if (IsLiveObject(srcBodySetup)) {
                                        ActorHelper::SetObjectRef(dstBC, TEXT("BrushBodySetup"), srcBodySetup);
                                    }
                                    ActorHelper::FunctionCall mob(dstBC, TEXT("/Script/Engine.SceneComponent:SetMobility"));
                                    mob.Arg(TEXT("NewMobility"), MobilityMovable).Invoke();
                                }
                            } catch (...) {}
                        },
                        ESpawnActorScaleMethod::MultiplyWithRoot,
                        ESpawnActorCollisionHandlingMethod::AlwaysSpawn,
                        targetScale);
                    if (IsLiveObject(navVol)) {
                        state->NavVolume = PS::WeakObject(navVol);
                        state->NavCenter = targetCenter;
                        state->HasNavCenter = true;
                        try {
                            ActorHelper::FunctionCall upd(navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"));
                            upd.Arg(TEXT("NavVolume"), static_cast<UObject*>(navVol)).Invoke();
                        } catch (...) {}
                        PS::RoutineLog("regions",
                            STR("Spawned far NavMeshBoundsVolume at ({:.0f},{:.0f},{:.0f}) from donor '{}' (bodySetup={}, mode={}).\n"),
                            targetCenter.X(), targetCenter.Y(), targetCenter.Z(),
                            donor->GetName(),
                            IsLiveObject(srcBodySetup) ? STR("yes") : STR("no"),
                            useRegionBounds ? STR("regionBounds") : STR("playerFollowing"));
                    }
                } catch (const std::exception& err) {
                    PS::Log<LogLevel::Warning>(STR("[regions] Failed to spawn far NavMeshBoundsVolume: {}\n"),
                        RC::to_generic_string(err.what()));
                }
            } else if (state->HasNavCenter) {
                const double dx = targetCenter.X() - state->NavCenter.X();
                const double dy = targetCenter.Y() - state->NavCenter.Y();
                const double dz = targetCenter.Z() - state->NavCenter.Z();
                const double distSq = dx * dx + dy * dy + dz * dz;
                if (distSq > hysteresisCm * hysteresisCm) {
                    try {
                        ActorHelper::FunctionCall moveCall(navVol, TEXT("/Script/Engine.Actor:K2_SetActorLocation"));
                        moveCall.Arg(TEXT("NewLocation"), targetCenter)
                            .Arg(TEXT("bSweep"), false)
                            .InitializeOutput(TEXT("SweepHitResult"))
                            .Arg(TEXT("bTeleport"), true)
                            .Invoke();
                        state->NavCenter = targetCenter;
                        ActorHelper::FunctionCall upd(navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"));
                        upd.Arg(TEXT("NavVolume"), static_cast<UObject*>(navVol)).Invoke();
                    } catch (...) {}
                }
            }
        }

        if (!m_farPlayerNavs.empty()) {
            m_nextFarNavTickAt = std::chrono::steady_clock::now() + FarNavSyncInterval;
            EnsureFallbackTick();
        }
    }

    void DragonWildsRegionLoader::ArmGroundSafety(const FVector& anchorLoc, UWorld* immediateWorld) {
        const auto now = std::chrono::steady_clock::now();
        m_groundSafetyActive = true;
        m_groundSafetyHolding = false;
        m_groundSafetyHasPrev = false;
        m_groundSafetyStableTicks = 0;
        m_groundSafetyStartedAt = now;
        m_groundSafetyUntil = now + GroundSafetyDuration;
        m_groundSafetyNextAt = now + GroundSafetyStepInterval;
        m_groundSafetyHoldLoc = anchorLoc;
        EnsureFallbackTick();
        if (IsLiveObject(immediateWorld)) {
            try {
                TickGroundSafety(immediateWorld);
            } catch (...) {}
        }
    }

    void DragonWildsRegionLoader::TickGroundSafety(UWorld* world) {
        const auto now = std::chrono::steady_clock::now();
        auto* player = world ? FindLocalPlayerActor(world) : nullptr;
        UObject* moveComp = nullptr;
        if (IsLiveObject(player)) {
            try { moveComp = ActorHelper::GetObjectRef(player, TEXT("CharacterMovement")); } catch (...) {}
        }

        if (!world || now >= m_groundSafetyUntil) {
            if (m_groundSafetyHolding && IsLiveObject(moveComp)) {
                try {
                    ActorHelper::FunctionCall(moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                        .Arg(TEXT("NewMovementMode"), MoveWalking)
                        .Arg(TEXT("NewCustomMode"), static_cast<uint8_t>(0))
                        .Invoke();
                } catch (...) {}
            }
            m_groundSafetyActive = false;
            m_groundSafetyHolding = false;
            m_groundSafetyHasPrev = false;
            m_groundSafetyStableTicks = 0;
            return;
        }
        m_groundSafetyNextAt = now + GroundSafetyStepInterval;

        if (!IsLiveObject(player) || !IsLiveObject(moveComp)) return;

        FVector loc{};
        try {
            loc = ActorHelper::GetActorLocation(player);
        } catch (...) { return; }
        if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return;

        // If the player left all far custom regions while safety was active, release cleanly.
        const SpawnedRegion* activeFarRegion = nullptr;
        for (const auto& entry : m_spawnedRegions) {
            if (!entry.IsFar || !entry.EnableFarSystems || !entry.Bridge.GroundSafetyEnabled) continue;
            if (loc.X() >= entry.MinX && loc.X() <= entry.MaxX
                && loc.Y() >= entry.MinY && loc.Y() <= entry.MaxY
                && loc.Z() >= entry.MinZ && loc.Z() <= entry.MaxZ) {
                activeFarRegion = &entry;
                break;
            }
        }
        if (!activeFarRegion) {
            if (m_groundSafetyHolding) {
                try {
                    ActorHelper::FunctionCall(moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                        .Arg(TEXT("NewMovementMode"), MoveWalking)
                        .Arg(TEXT("NewCustomMode"), static_cast<uint8_t>(0))
                        .Invoke();
                } catch (...) {}
            }
            m_groundSafetyActive = false;
            m_groundSafetyHolding = false;
            m_groundSafetyHasPrev = false;
            m_groundSafetyStableTicks = 0;
            return;
        }

        uint8_t moveMode = 0;
        if (auto* modeProp = PropertyHelper::GetPropertyByName(moveComp->GetClassPrivate(), TEXT("MovementMode"))) {
            if (auto* enumProp = CastField<FEnumProperty>(modeProp)) {
                if (auto* underlying = enumProp->GetUnderlyingProperty()) {
                    moveMode = static_cast<uint8_t>(underlying->GetUnsignedIntPropertyValue(modeProp->ContainerPtrToValuePtr<void>(moveComp)));
                }
            } else if (auto* byteProp = CastField<FByteProperty>(modeProp)) {
                moveMode = byteProp->GetPropertyValue(modeProp->ContainerPtrToValuePtr<void>(moveComp));
            }
        }

        double halfHeight = 88.0;
        try {
            if (auto* capsule = ActorHelper::GetObjectRef(player, TEXT("CapsuleComponent")); IsLiveObject(capsule)) {
                if (auto* hhProp = CastField<FFloatProperty>(PropertyHelper::GetPropertyByName(capsule->GetClassPrivate(), TEXT("CapsuleHalfHeight")))) {
                    const float hh = hhProp->GetPropertyValueInContainer(capsule);
                    if (std::isfinite(hh) && hh > 10.0f && hh < 500.0f) halfHeight = hh;
                }
            }
        } catch (...) {}

        // Use LineTraceGround (hits ANY StaticMesh or Landscape floor, not Landscape-only).
        const FVector traceOrigin = m_groundSafetyHolding ? m_groundSafetyHoldLoc : loc;
        const double traceUp = activeFarRegion->Bridge.HasOverrides ? activeFarRegion->Bridge.GroundSafetyTraceUpCm : 600.0;
        const double traceDown = activeFarRegion->Bridge.HasOverrides ? activeFarRegion->Bridge.GroundSafetyTraceDownCm : 4000.0;
        const FVector start(traceOrigin.X(), traceOrigin.Y(), traceOrigin.Z() + traceUp);
        const FVector end(traceOrigin.X(), traceOrigin.Y(), traceOrigin.Z() - traceDown);
        FVector impact{};
        FVector normal{};
        bool penetrating = false;
        std::string traceErr;
        bool hasFloor = UECustom::UKismetSystemLibrary::LineTraceGround(
            world, start, end, {player}, impact, traceErr, nullptr, false, &normal, &penetrating);
        if (!hasFloor || penetrating || (std::isfinite(normal.Z()) && normal.Z() < 0.35)) {
            FVector complexImpact{};
            FVector complexNormal{};
            bool complexPen = false;
            std::string complexErr;
            if (UECustom::UKismetSystemLibrary::LineTraceGround(
                    world, start, end, {player}, complexImpact, complexErr, nullptr, true, &complexNormal, &complexPen)
                && !complexPen && (!std::isfinite(complexNormal.Z()) || complexNormal.Z() >= 0.35)) {
                impact = complexImpact;
                normal = complexNormal;
                penetrating = complexPen;
                hasFloor = true;
            }
        }

        auto snapAndLand = [&](const FVector& dest, const TCHAR* reason) {
            try {
                ActorHelper::FunctionCall(player, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                    .Arg(TEXT("NewLocation"), dest)
                    .Arg(TEXT("bSweep"), false)
                    .InitializeOutput(TEXT("SweepHitResult"))
                    .Arg(TEXT("bTeleport"), true)
                    .Invoke();
                try {
                    ActorHelper::FunctionCall(moveComp, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke();
                } catch (...) {}
                ActorHelper::FunctionCall(moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                    .Arg(TEXT("NewMovementMode"), MoveWalking)
                    .Arg(TEXT("NewCustomMode"), static_cast<uint8_t>(0))
                    .Invoke();
                const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_groundSafetyStartedAt).count();
                PS::RoutineLog("regions",
                    STR("Ground-safety {} at ({:.0f},{:.0f},{:.1f}) -> Z={:.1f} (floorZ={:.1f}, mode={}, {} ms).\n"),
                    reason, dest.X(), dest.Y(), loc.Z(), dest.Z(), impact.Z(), static_cast<int>(moveMode), elapsedMs);
            } catch (...) {}
        };

        // Case 1: Sublevel collision has not streamed in beneath the player yet — hold safely in air so they cannot fall to death.
        if (!hasFloor) {
            if (!m_groundSafetyHolding) {
                m_groundSafetyHolding = true;
                m_groundSafetyHoldLoc = loc;
                PS::RoutineLog("regions",
                    STR("Ground-safety holding player at ({:.0f},{:.0f},{:.1f}) while far sublevel collision streams in...\n"),
                    loc.X(), loc.Y(), loc.Z());
            }
            m_groundSafetyStableTicks = 0;
            try {
                ActorHelper::FunctionCall(moveComp, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke();
            } catch (...) {}
            try {
                if (moveMode != MoveFlying) {
                    ActorHelper::FunctionCall(moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                        .Arg(TEXT("NewMovementMode"), MoveFlying)
                        .Arg(TEXT("NewCustomMode"), static_cast<uint8_t>(0))
                        .Invoke();
                }
                if (std::abs(loc.Z() - m_groundSafetyHoldLoc.Z()) > 20.0) {
                    ActorHelper::FunctionCall(player, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                        .Arg(TEXT("NewLocation"), m_groundSafetyHoldLoc)
                        .Arg(TEXT("bSweep"), false)
                        .InitializeOutput(TEXT("SweepHitResult"))
                        .Arg(TEXT("bTeleport"), true)
                        .Invoke();
                }
            } catch (...) {}
            return;
        }

        // Case 2: Solid floor just appeared while we were holding the player — land gently with zero fall damage!
        const double targetZ = impact.Z() + halfHeight + 8.0;
        if (m_groundSafetyHolding) {
            m_groundSafetyHolding = false;
            m_groundSafetyStableTicks = 0;
            snapAndLand(FVector(traceOrigin.X(), traceOrigin.Y(), targetZ), STR("landed on streamed floor"));
            return;
        }

        // Case 3: Floor is present, check if pawn is sunk/penetrating inside floor OR stuck floating in MOVE_Falling.
        const double feetZ = loc.Z() - halfHeight;
        const bool sunkIntoFloor = (impact.Z() > feetZ + 8.0 && impact.Z() < loc.Z() + 250.0);
        bool stuckFalling = false;
        if (moveMode == MoveFalling && m_groundSafetyHasPrev) {
            const double dx = loc.X() - m_groundSafetyPrevLoc.X();
            const double dy = loc.Y() - m_groundSafetyPrevLoc.Y();
            const double dz = loc.Z() - m_groundSafetyPrevLoc.Z();
            stuckFalling = (dx * dx + dy * dy + dz * dz) < (25.0 * 25.0);
        }
        m_groundSafetyPrevLoc = loc;
        m_groundSafetyHasPrev = true;

        if (sunkIntoFloor || stuckFalling) {
            m_groundSafetyStableTicks = 0;
            snapAndLand(FVector(loc.X(), loc.Y(), targetZ), sunkIntoFloor ? STR("unstuck floor-penetrating player") : STR("unstuck hovering/falling player"));
            return;
        }

        // Require 4 consecutive ticks (~600 ms) of clean MOVE_Walking on solid ground before disarming.
        if (moveMode == MoveWalking && std::abs(feetZ - impact.Z()) < 45.0) {
            if (++m_groundSafetyStableTicks >= 4) {
                m_groundSafetyActive = false;
                m_groundSafetyHasPrev = false;
                m_groundSafetyStableTicks = 0;
            }
        } else {
            m_groundSafetyStableTicks = 0;
        }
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

    void DragonWildsRegionLoader::ApplyCookedRegionsDocument(const std::string& owner, const std::string& sourceKey, const nlohmann::json& data) {
        if (!data.is_object() || data.empty()) return;
        try {
            ApplyDocument(owner, std::filesystem::path(sourceKey), data);
        } catch (...) {
            ++m_errorCount;
            throw;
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
            if (m_syncedWorld.Get()) {
                m_oneShotResyncPending = true;
                EnsureFallbackTick();
            }
            return;
        }
        const auto owner = RC::to_string(modName);
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            ApplyDocument(owner, modFilePath, data);
        });
        if (m_syncedWorld.Get()) {
            m_oneShotResyncPending = true;
            EnsureFallbackTick();
        }
    }
}
