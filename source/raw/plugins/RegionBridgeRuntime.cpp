#include "RegionBridgeRuntime.h"

#include "Core/FogPolygonTriangulator.h"
#include "Core/ModMapCacheStore.h"
#include "Core/RegionDiscoveryStore.h"
#include "Helpers/String.hpp"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptSetHelper.h"
#include "Unreal/AActor.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/FText.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/Transform.hpp"
#include "Unreal/Rotator.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/UnrealFlags.hpp"
#include "Unreal/World.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <optional>
#include <stdexcept>
#include <unordered_map>

using namespace RC;
using namespace RC::Unreal;

namespace RuneSchema::RegionBridge {
namespace {

constexpr const char* PluginId = "RuneSchema.RegionBridge";

constexpr const TCHAR* MapRegionClassPath = TEXT("/Script/Dominion.MapRegion");
constexpr const TCHAR* WorldMapSubsystemClassPath = TEXT("/Script/Dominion.WorldMapSubsystem");
constexpr const TCHAR* RevealedMapFogComponentClassPath = TEXT("/Script/Dominion.RevealedMapFogComponent");
constexpr const TCHAR* DominionPlayerCharacterClassPath = TEXT("/Script/Dominion.DominionPlayerCharacter");
constexpr const TCHAR* RegionBridgeVolumeClassPath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume.BP_RegionBridgeVolume_C");
constexpr const TCHAR* RegionBridgeCoordinatorClassPath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator.BP_RegionBridgeCoordinator_C");
constexpr const TCHAR* RecastNavMeshClassPath = TEXT("/Script/NavigationSystem.RecastNavMesh");
constexpr const TCHAR* NavigationSystemV1ClassPath = TEXT("/Script/NavigationSystem.NavigationSystemV1");
constexpr const TCHAR* NavMeshBoundsVolumeClassPath = TEXT("/Script/NavigationSystem.NavMeshBoundsVolume");
constexpr const TCHAR* BuildingBlockingVolumeClassPath = TEXT("/Script/Dominion.BuildingBlockingVolume");
constexpr const TCHAR* RegionWeatherActorClassPath = TEXT("/Script/Dominion.RegionSpecificGlobalWeatherActor");
constexpr const TCHAR* UtilitySpellVisualizerClassPath = TEXT("/Script/Dominion.UtilitySpellPlacementVisualizer");
constexpr const TCHAR* BuildStructureVisualizerClassPath = TEXT("/Script/Dominion.SpellPlacementVisualizer_BuildStructure");
constexpr const TCHAR* SpellcastingComponentClassPath = TEXT("/Script/Dominion.SpellcastingComponent");
constexpr const TCHAR* NotificationQueueClassPath = TEXT("/Script/Dominion.NotificationQueue");
constexpr const TCHAR* PrimaryUnlockNotificationDataClassPath = TEXT("/Script/Dominion.PrimaryUnlockNotificationData");
constexpr const TCHAR* FadeSubsystemClassPath = TEXT("/Script/Dominion.FadeSubsystem");
constexpr const TCHAR* GameplayTagLibraryClassPath = TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary");
constexpr const TCHAR* BuildingSubsystemClassPath = TEXT("/Script/Dominion.BuildingSubsystem");
constexpr const TCHAR* CellBuildingManagerClassPath = TEXT("/Script/Dominion.CellBuildingManager");
constexpr const TCHAR* MapBackgroundClassPath = TEXT("/Script/MinimapPlugin.MapBackground");
constexpr const TCHAR* RegionalMapFogClassPath = TEXT("/Script/Dominion.RegionalMapFog");
constexpr const TCHAR* BpMapFogClassPath = TEXT("/Game/Gameplay/Map/BP_MapFog.BP_MapFog_C");
constexpr const TCHAR* DominionMapBackgroundClassPath = TEXT("/Script/Dominion.DominionMapBackground");
constexpr const TCHAR* DominionMinimapBpClassPath = TEXT("/Game/UI/HUD/ModifiedMinimapPlugin/WBP_DominionMinimap.WBP_DominionMinimap_C");
constexpr const TCHAR* DominionMinimapBgBpClassPath = TEXT("/Game/UI/HUD/ModifiedMinimapPlugin/WBP_Dominion_MinimapInternal_Background.WBP_Dominion_MinimapInternal_Background_C");
constexpr const TCHAR* DominionMinimapFogBpClassPath = TEXT("/Game/UI/HUD/ModifiedMinimapPlugin/WBP_Dominion_MinimapInternalFog.WBP_Dominion_MinimapInternalFog_C");
constexpr const TCHAR* MapPanWidgetClassPath = TEXT("/Script/Dominion.MapPanWidget");
constexpr const TCHAR* StockLandmassTexturePath = TEXT("/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass");
constexpr const TCHAR* StockRegionsPaintedTexturePath = TEXT("/Game/Art/UI/Map/T_Map_Regions_painted.T_Map_Regions_painted");
constexpr const TCHAR* RegionalMapFogMaterialPath = TEXT("/Game/Materials/UI/UI_Library_MM/M_UI_RegionalMapFog.M_UI_RegionalMapFog");
constexpr const char* DefaultRegisteredRegionTag = "Location.Region.Brynmoor.Swamp";

constexpr uint8_t SplineSpaceLocal = 0;  // ESplineCoordinateSpace::Local
constexpr uint8_t SplineSpaceWorld = 1;  // ESplineCoordinateSpace::World
constexpr uint8_t SplinePointLinear = 0; // ESplinePointType::Linear
constexpr uint8_t MoveWalking = 1;       // EMovementMode::MOVE_Walking
constexpr uint8_t MoveFalling = 3;       // EMovementMode::MOVE_Falling
constexpr uint8_t MoveFlying = 5;        // EMovementMode::MOVE_Flying
constexpr uint8_t MobilityMovable = 2;   // EComponentMobility::Movable
constexpr uint8_t CollisionQueryOnly = 1;     // ECollisionEnabled::QueryOnly
constexpr uint8_t CollisionResponseOverlap = 1; // ECollisionResponse::ECR_Overlap
constexpr uint8_t SlateVisibilityCollapsed = 1; // ESlateVisibility::Collapsed
constexpr uint8_t SlateVisibilityHitTestInvisible = 3; // ESlateVisibility::HitTestInvisible
constexpr uint8_t PrimaryNotifAreaDiscovered = 1;   // EPrimaryNotificationType::AreaDiscovered
constexpr uint8_t PrimaryNotifAreaRediscovered = 2; // EPrimaryNotificationType::AreaRediscovered
constexpr uint8_t ScaleMethodMultiplyWithRoot = 1;  // ESpawnActorScaleMethod::MultiplyWithRoot
constexpr uint8_t CollisionAlwaysSpawn = 1;         // ESpawnActorCollisionHandlingMethod::AlwaysSpawn

constexpr auto RegionSyncInterval = std::chrono::milliseconds(500);
constexpr auto FarNavSyncInterval = std::chrono::milliseconds(2000);
constexpr auto GroundSafetyStepInterval = std::chrono::milliseconds(150);
constexpr auto GroundSafetyDuration = std::chrono::seconds(30);
constexpr auto DeferredInitialBannerDelay = std::chrono::milliseconds(3000);
constexpr auto DeferredTeleportBannerDelay = std::chrono::milliseconds(1200);
constexpr auto DeferredBannerRetryInterval = std::chrono::milliseconds(400);
constexpr auto DeferredBannerMaxWait = std::chrono::seconds(12);
constexpr auto BannerDismissWatchdogDelay = std::chrono::seconds(9);
constexpr double FarNavHysteresisCm = 4500.0;
constexpr float MainlandNavGenRadiusCm = 20000.0f;
constexpr float MainlandNavRemRadiusCm = 30000.0f;
constexpr float FarNavGenRadiusCm = 9500.0f;
constexpr float FarNavRemRadiusCm = 12500.0f;

bool IsFarLocation(const FVector& loc) noexcept {
    return loc.X() < -450000.0 || loc.X() > 350000.0
        || loc.Y() < -250000.0 || loc.Y() > 280000.0;
}

std::string ToLowerAscii(std::string s) {
    for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

bool IsLiveObject(UObject* object) noexcept {
    return object && !object->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

bool InWorld(UObject* object, UWorld* world) noexcept {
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

UObject* HostFindObject(const RuneSchemaHostApi* host, const TCHAR* path) noexcept {
    if (!host || !host->FindObject || !path) return nullptr;
    try {
        return static_cast<UObject*>(host->FindObject(nullptr, nullptr, path, 0));
    } catch (...) {
        return nullptr;
    }
}

std::vector<UObject*> HostGetObjectsOfClass(const RuneSchemaHostApi* host, UClass* cls) {
    std::vector<UObject*> result;
    if (!host || !host->ForEachObjectOfClass || !cls) return result;
    struct Collector {
        std::vector<UObject*>* Out;
        static int32_t RS_PLUGIN_CALL Visit(void* ctx, void* obj) noexcept {
            if (obj) static_cast<Collector*>(ctx)->Out->push_back(static_cast<UObject*>(obj));
            return RS_PLUGIN_OK;
        }
    } collector{&result};
    try {
        host->ForEachObjectOfClass(cls, 1, static_cast<uint64_t>(RF_ClassDefaultObject), 0, &Collector::Visit, &collector);
    } catch (...) {}
    return result;
}

UClass* ResolveClassByPathOrName(const RuneSchemaHostApi* host, const TCHAR* preferredPath, const TCHAR* shortName = nullptr) {
    if (preferredPath) {
        if (auto* obj = HostFindObject(host, preferredPath); obj && obj->IsA<UClass>()) {
            return static_cast<UClass*>(obj);
        }
        if (auto* obj = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, preferredPath, false)) {
            return obj;
        }
    }
    if (!shortName) return nullptr;

    struct CachedShortClass {
        int32_t Index = -1;
        int32_t Serial = 0;
        std::chrono::steady_clock::time_point RetryAt{};
    };
    static std::mutex cacheMutex;
    static std::unordered_map<std::string, CachedShortClass> shortClassCache;

    const std::string cacheKey = RC::to_string(RC::StringType(shortName));
    const auto now = std::chrono::steady_clock::now();
    const bool hasWeakApi = host
        && host->StructSize >= offsetof(RuneSchemaHostApi, ResolveObjectIdentity) + sizeof(void*)
        && host->ObjectIdentity
        && host->ResolveObjectIdentity;
    if (hasWeakApi) {
        std::lock_guard lock(cacheMutex);
        if (const auto it = shortClassCache.find(cacheKey); it != shortClassCache.end()) {
            if (it->second.Index >= 0) {
                auto* cached = static_cast<UObject*>(host->ResolveObjectIdentity(it->second.Index, it->second.Serial));
                if (IsLiveObject(cached) && cached->IsA<UClass>()) {
                    return static_cast<UClass*>(cached);
                }
                it->second.Index = -1;
                it->second.Serial = 0;
            } else if (now < it->second.RetryAt) {
                return nullptr;
            }
        }
    }

    const FName wanted(shortName, FNAME_Find);
    if (wanted == NAME_None) {
        std::lock_guard lock(cacheMutex);
        shortClassCache[cacheKey] = {-1, 0, now + std::chrono::seconds(4)};
        return nullptr;
    }

    UClass* found = nullptr;
    // Use UE4SS's O(1) hash-table class bucket (~0.2 ms) instead of linearly scanning all 1.5M UObjects (~40-60 ms).
    if (host && host->ForEachObjectOfClass) {
        auto* metaClass = UClass::StaticClass();
        if (metaClass) {
            struct ShortFinder {
                FName Wanted;
                UClass* Found = nullptr;
                static int32_t RS_PLUGIN_CALL Visit(void* ctx, void* raw) noexcept {
                    auto* self = static_cast<ShortFinder*>(ctx);
                    auto* candidate = static_cast<UObject*>(raw);
                    if (candidate && candidate->GetFName() == self->Wanted && candidate->IsA<UClass>()) {
                        self->Found = static_cast<UClass*>(candidate);
                        return 1; // stop iteration early
                    }
                    return RS_PLUGIN_OK;
                }
            } finder{wanted, nullptr};
            try {
                host->ForEachObjectOfClass(metaClass, 1, static_cast<uint64_t>(RF_ClassDefaultObject), 0, &ShortFinder::Visit, &finder);
            } catch (...) {}
            found = finder.Found;
        }
    } else {
        UObjectGlobals::ForEachUObject([&](UObject* candidate, int32_t, int32_t) -> LoopAction {
            if (!candidate || !candidate->IsA<UClass>()) return LoopAction::Continue;
            if (candidate->GetFName() == wanted) {
                found = static_cast<UClass*>(candidate);
                return LoopAction::Break;
            }
            return LoopAction::Continue;
        });
    }

    if (hasWeakApi) {
        std::lock_guard lock(cacheMutex);
        int32_t idx = -1, ser = 0;
        if (found && host->ObjectIdentity(found, &idx, &ser) == RS_PLUGIN_OK && idx >= 0) {
            shortClassCache[cacheKey] = {idx, ser, {}};
        } else {
            shortClassCache[cacheKey] = {-1, 0, now + std::chrono::seconds(4)};
        }
    }
    return found;
}

FProperty* FindProp(UStruct* type, const TCHAR* name) noexcept {
    if (!type || !name) return nullptr;
    const FName fname(name, FNAME_Find);
    if (fname == NAME_None) return nullptr;
    return type->FindProperty(fname);
}

bool GetBoolProp(UObject* obj, const TCHAR* propName, bool fallback = false) noexcept {
    if (!obj || !propName) return fallback;
    auto* prop = CastField<FBoolProperty>(FindProp(obj->GetClassPrivate(), propName));
    return prop ? prop->GetPropertyValueInContainer(obj) : fallback;
}

bool SetBoolProp(UObject* obj, const TCHAR* propName, bool value) noexcept {
    if (!obj || !propName) return false;
    auto* prop = CastField<FBoolProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop) return false;
    prop->SetPropertyValueInContainer(obj, value);
    return true;
}

bool SetFloatProp(UObject* obj, const TCHAR* propName, float value) noexcept {
    if (!obj || !propName) return false;
    auto* prop = CastField<FNumericProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop || !prop->IsFloatingPoint()) return false;
    prop->SetFloatingPointPropertyValue(prop->ContainerPtrToValuePtr<void>(obj), static_cast<double>(value));
    return true;
}

std::vector<std::string> ReadActorTags(AActor* actor) {
    std::vector<std::string> result;
    if (!IsLiveObject(actor)) return result;
    auto* arrProp = CastField<FArrayProperty>(FindProp(actor->GetClassPrivate(), TEXT("Tags")));
    if (!arrProp) return result;
    auto* nameProp = CastField<FNameProperty>(arrProp->GetInner());
    if (!nameProp) return result;
    void* rawArr = arrProp->ContainerPtrToValuePtr<void>(actor);
    if (!rawArr) return result;
    try {
        UECustom::FScriptArrayHelper helper(rawArr, arrProp);
        helper.ForEachElement([&](void* elem) {
            if (!elem) return;
            result.push_back(RC::to_string(nameProp->GetPropertyValue(elem).ToString()));
        });
    } catch (...) {}
    return result;
}

UObject* ReadObjPtr(FObjectPropertyBase* prop, void* container) noexcept {
    if (!prop || !container || prop->GetElementSize() != sizeof(UObject*)) return nullptr;
    return *prop->ContainerPtrToValuePtr<UObject*>(container);
}

bool WriteObjPtr(FObjectPropertyBase* prop, void* container, UObject* value) noexcept {
    if (!prop || !container || prop->GetElementSize() != sizeof(UObject*)) return false;
    *prop->ContainerPtrToValuePtr<UObject*>(container) = value;
    return true;
}

UObject* GetObjectProp(UObject* obj, const TCHAR* propName) noexcept {
    if (!obj || !propName) return nullptr;
    auto* prop = CastField<FObjectPropertyBase>(FindProp(obj->GetClassPrivate(), propName));
    return ReadObjPtr(prop, obj);
}

bool SetObjectProp(UObject* obj, const TCHAR* propName, UObject* value) noexcept {
    if (!obj || !propName) return false;
    auto* prop = CastField<FObjectPropertyBase>(FindProp(obj->GetClassPrivate(), propName));
    return WriteObjPtr(prop, obj, value);
}

bool SetTextProp(UObject* obj, const TCHAR* propName, const std::string& text) {
    if (!obj || !propName) return false;
    auto* prop = CastField<FTextProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop) return false;
    const auto wide = RC::to_generic_string(text);
    FText value(wide.c_str());
    prop->SetPropertyValue(prop->ContainerPtrToValuePtr<void>(obj), value);
    return true;
}

bool SetStrProp(UObject* obj, const TCHAR* propName, const std::string& text) {
    if (!obj || !propName) return false;
    auto* prop = CastField<FStrProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop) return false;
    const auto wide = RC::to_generic_string(text);
    FString value(wide.c_str());
    prop->SetPropertyValue(prop->ContainerPtrToValuePtr<void>(obj), value);
    return true;
}

bool SetGameplayTagProp(UObject* obj, const TCHAR* propName, const std::string& tagName) {
    if (!obj || !propName) return false;
    auto* structProp = CastField<FStructProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!structProp || !structProp->GetStruct()) return false;
    auto* nameProp = CastField<FNameProperty>(FindProp(structProp->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return false;
    void* structPtr = structProp->ContainerPtrToValuePtr<void>(obj);
    if (!structPtr) return false;
    const FName fname(RC::to_generic_string(tagName), FNAME_Add);
    nameProp->SetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(structPtr), fname);
    return true;
}

// Safe RAII UFunction parameter buffer + ProcessEvent caller.
class FnCall {
public:
    FnCall(UObject* target, UFunction* fn) : m_target(target), m_fn(fn) {
        if (!m_target || !m_fn) throw std::runtime_error("Null UObject or UFunction");
        m_buf.assign(m_fn->GetParmsSize(), 0);
        for (auto* prop : TFieldRange<FProperty>(m_fn, EFieldIterationFlags::Default)) {
            if (!prop || !prop->HasAnyPropertyFlags(CPF_Parm)) continue;
            prop->InitializeValue_InContainer(m_buf.data());
            m_initialized.push_back(prop);
        }
    }

    FnCall(const RuneSchemaHostApi* host, UObject* target, const TCHAR* fnPath)
        : FnCall(target, ResolveFunction(host, target, fnPath)) {}

    ~FnCall() {
        for (auto it = m_initialized.rbegin(); it != m_initialized.rend(); ++it) {
            try { (*it)->DestroyValue_InContainer(m_buf.data()); } catch (...) {}
        }
    }

    FnCall(const FnCall&) = delete;
    FnCall& operator=(const FnCall&) = delete;

    FProperty* Param(const TCHAR* name) const {
        auto* p = FindProp(m_fn, name);
        if (!p || !p->HasAnyPropertyFlags(CPF_Parm)) {
            throw std::runtime_error("Function parameter not found");
        }
        return p;
    }

    FnCall& Obj(const TCHAR* name, UObject* value) {
        auto* p = CastField<FObjectPropertyBase>(Param(name));
        if (!WriteObjPtr(p, m_buf.data(), value)) throw std::runtime_error("Parameter is not an object property");
        return *this;
    }

    FnCall& Bool(const TCHAR* name, bool value) {
        auto* p = CastField<FBoolProperty>(Param(name));
        if (!p) throw std::runtime_error("Parameter is not a bool property");
        p->SetPropertyValueInContainer(m_buf.data(), value);
        return *this;
    }

    FnCall& UInt8(const TCHAR* name, uint8_t value) {
        auto* p = Param(name);
        if (auto* bp = CastField<FByteProperty>(p)) {
            bp->SetPropertyValue(bp->ContainerPtrToValuePtr<void>(m_buf.data()), value);
        } else if (auto* ep = CastField<FEnumProperty>(p)) {
            if (auto* u = ep->GetUnderlyingProperty()) {
                u->SetIntPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), static_cast<uint64_t>(value));
            }
        } else if (auto* np = CastField<FNumericProperty>(p)) {
            np->SetIntPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), static_cast<uint64_t>(value));
        } else {
            throw std::runtime_error("Parameter is not a byte/enum property");
        }
        return *this;
    }

    FnCall& Int32(const TCHAR* name, int32_t value) {
        auto* p = CastField<FNumericProperty>(Param(name));
        if (!p) throw std::runtime_error("Parameter is not a numeric property");
        p->SetIntPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), static_cast<int64_t>(value));
        return *this;
    }

    FnCall& Float(const TCHAR* name, float value) {
        auto* p = CastField<FNumericProperty>(Param(name));
        if (!p) throw std::runtime_error("Parameter is not a floating property");
        p->SetFloatingPointPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), static_cast<double>(value));
        return *this;
    }

    FnCall& Vector(const TCHAR* name, const FVector& value) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(FVector)) throw std::runtime_error("Parameter is not FVector");
        std::memcpy(p->ContainerPtrToValuePtr<void>(m_buf.data()), &value, sizeof(FVector));
        return *this;
    }

    FnCall& Rotator(const TCHAR* name, const FRotator& value) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || !p->GetStruct() || p->GetStruct()->GetName()!=TEXT("Rotator") || p->GetElementSize()!=sizeof(FRotator))
            throw std::runtime_error("Parameter is not FRotator");
        std::memcpy(p->ContainerPtrToValuePtr<void>(m_buf.data()), &value, sizeof(value));
        return *this;
    }

    bool OutBool(const TCHAR* name) const {
        auto* p = CastField<FBoolProperty>(Param(name));
        if (!p || !p->HasAnyPropertyFlags(CPF_OutParm)) throw std::runtime_error("Parameter is not a bool output");
        return p->GetPropertyValueInContainer(m_buf.data());
    }

    FnCall& Transform(const TCHAR* name, const FTransform& value) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(FTransform)) throw std::runtime_error("Parameter is not FTransform");
        std::memcpy(p->ContainerPtrToValuePtr<void>(m_buf.data()), &value, sizeof(FTransform));
        return *this;
    }

    FnCall& GameplayTag(const TCHAR* name, const std::string& tagName) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || !p->GetStruct()) throw std::runtime_error("Parameter is not FGameplayTag");
        auto* nameProp = CastField<FNameProperty>(FindProp(p->GetStruct().Get(), TEXT("TagName")));
        if (!nameProp) throw std::runtime_error("FGameplayTag missing TagName");
        void* dst = p->ContainerPtrToValuePtr<void>(m_buf.data());
        const FName fname(RC::to_generic_string(tagName), FNAME_Add);
        nameProp->SetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(dst), fname);
        return *this;
    }

    FnCall& Str(const TCHAR* name, const TCHAR* value) {
        auto* p = CastField<FStrProperty>(Param(name));
        if (!p) throw std::runtime_error("Parameter is not an FString property");
        FString s(value ? value : TEXT(""));
        p->SetPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), s);
        return *this;
    }

    FnCall& Name(const TCHAR* name, const FName& value) {
        auto* p = CastField<FNameProperty>(Param(name));
        if (!p) throw std::runtime_error("Parameter is not an FName property");
        p->SetPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), value);
        return *this;
    }

    FnCall& TextVal(const TCHAR* name, const FText& value) {
        auto* p = CastField<FTextProperty>(Param(name));
        if (!p) throw std::runtime_error("Parameter is not an FText property");
        p->SetPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()), value);
        return *this;
    }

    FnCall& Int32Array(const TCHAR* name, const std::vector<int32_t>& values) {
        auto* p = CastField<FArrayProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(TArray<int32_t>)) throw std::runtime_error("Parameter is not TArray<int32>");
        auto* arr = static_cast<TArray<int32_t>*>(p->ContainerPtrToValuePtr<void>(m_buf.data()));
        for (int32_t v : values) arr->Add(v);
        return *this;
    }

    FVector OutVector(const TCHAR* name) const {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(FVector)) throw std::runtime_error("Out parameter is not FVector");
        FVector out{};
        std::memcpy(&out, p->ContainerPtrToValuePtr<void>(const_cast<uint8_t*>(m_buf.data())), sizeof(FVector));
        return out;
    }

    FTransform OutTransform(const TCHAR* name) const {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(FTransform)) throw std::runtime_error("Out parameter is not FTransform");
        FTransform out{};
        std::memcpy(&out, p->ContainerPtrToValuePtr<void>(const_cast<uint8_t*>(m_buf.data())), sizeof(FTransform));
        return out;
    }

    FnCall& SoftObject(const TCHAR* name, const TCHAR* path) {
        auto* p = CastField<FSoftObjectProperty>(Param(name));
        if (!p || !p->ImportText_Direct(path,p->ContainerPtrToValuePtr<void>(m_buf.data()),m_target,0,nullptr))
            throw std::runtime_error("Could not assign the cooked soft-object reference");
        return *this;
    }

    FnCall& CopyParamFrom(const TCHAR* name, FProperty* srcProp, void* srcValuePtr) {
        auto* dstProp = Param(name);
        if (!srcProp || !srcValuePtr || dstProp->GetElementSize() != srcProp->GetElementSize()) {
            throw std::runtime_error("Parameter type/size mismatch");
        }
        dstProp->CopyCompleteValue(dstProp->ContainerPtrToValuePtr<void>(m_buf.data()), srcValuePtr);
        return *this;
    }

    void* RawReturn(FProperty*& retPropOut) {
        retPropOut = m_fn->GetReturnProperty();
        return retPropOut ? retPropOut->ContainerPtrToValuePtr<void>(m_buf.data()) : nullptr;
    }

    FnCall& ActorArray(const TCHAR* name, const std::vector<AActor*>& actors) {
        auto* p = CastField<FArrayProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(TArray<AActor*>)) throw std::runtime_error("Parameter is not TArray<AActor*>");
        auto* arr = static_cast<TArray<AActor*>*>(p->ContainerPtrToValuePtr<void>(m_buf.data()));
        for (auto* a : actors) {
            if (a) arr->Add(a);
        }
        return *this;
    }

    void Invoke() { m_target->ProcessEvent(m_fn, m_buf.data()); }

    UObject* RetObj() {
        auto* r = CastField<FObjectPropertyBase>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(UObject*)) throw std::runtime_error("Return property is not UObject*");
        return ReadObjPtr(r, m_buf.data());
    }

    bool RetBool() {
        auto* r = CastField<FBoolProperty>(m_fn->GetReturnProperty());
        if (!r) throw std::runtime_error("Return property is not bool");
        return r->GetPropertyValueInContainer(m_buf.data());
    }

    uint8_t RetUInt8() {
        auto* r = m_fn->GetReturnProperty();
        if (auto* bp = CastField<FByteProperty>(r)) {
            return bp->GetPropertyValue(bp->ContainerPtrToValuePtr<void>(m_buf.data()));
        }
        if (auto* ep = CastField<FEnumProperty>(r)) {
            if (auto* u = ep->GetUnderlyingProperty()) {
                return static_cast<uint8_t>(u->GetUnsignedIntPropertyValue(r->ContainerPtrToValuePtr<void>(m_buf.data())));
            }
        }
        throw std::runtime_error("Return property is not uint8/enum");
    }

    int32_t RetInt32() {
        auto* r = CastField<FNumericProperty>(m_fn->GetReturnProperty());
        if (!r) throw std::runtime_error("Return property is not int32");
        return static_cast<int32_t>(r->GetSignedIntPropertyValue(r->ContainerPtrToValuePtr<void>(m_buf.data())));
    }

    float RetFloat() {
        auto* r = CastField<FNumericProperty>(m_fn->GetReturnProperty());
        if (!r) throw std::runtime_error("Return property is not float");
        return static_cast<float>(r->GetFloatingPointPropertyValue(r->ContainerPtrToValuePtr<void>(m_buf.data())));
    }

    FVector RetVector() {
        auto* r = CastField<FStructProperty>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(FVector)) throw std::runtime_error("Return property is not FVector");
        FVector out{};
        std::memcpy(&out, r->ContainerPtrToValuePtr<void>(m_buf.data()), sizeof(FVector));
        return out;
    }

    FRotator RetRotator() {
        auto* r = CastField<FStructProperty>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(FRotator)) throw std::runtime_error("Return property is not FRotator");
        FRotator out{};
        std::memcpy(&out, r->ContainerPtrToValuePtr<void>(m_buf.data()), sizeof(FRotator));
        return out;
    }

    void* RawOutStruct(const TCHAR* name, UStruct*& structTypeOut) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || !p->GetStruct()) return nullptr;
        structTypeOut = p->GetStruct().Get();
        return p->ContainerPtrToValuePtr<void>(m_buf.data());
    }

    void* ParamPtr(const TCHAR* name) {
        return Param(name)->ContainerPtrToValuePtr<void>(m_buf.data());
    }

    UObject* OutObj(const TCHAR* name) {
        auto* p = CastField<FObjectPropertyBase>(Param(name));
        return ReadObjPtr(p, m_buf.data());
    }

private:
    static UFunction* ResolveFunction(const RuneSchemaHostApi* host, UObject* target, const TCHAR* fnPath) {
        if (!fnPath) return nullptr;
        if (auto* obj = HostFindObject(host, fnPath); obj && obj->IsA<UFunction>()) {
            return static_cast<UFunction*>(obj);
        }
        if (auto* fn = UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, fnPath, false)) {
            return fn;
        }
        if (target) {
            if (const auto* colon = std::wcschr(fnPath, L':'); colon && colon[1] != L'\0') {
                return target->GetFunctionByNameInChain(colon + 1);
            }
            return target->GetFunctionByNameInChain(fnPath);
        }
        return nullptr;
    }

    UObject* m_target = nullptr;
    UFunction* m_fn = nullptr;
    std::vector<uint8_t> m_buf;
    std::vector<FProperty*> m_initialized;
};

UClass* LoadClassBlockingSafe(const RuneSchemaHostApi* host, const TCHAR* classPath) {
    if (!classPath || classPath[0] == L'\0') return nullptr;
    try {
        auto* ksl = HostFindObject(host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
        if (!ksl) return nullptr;
        FnCall makePath(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:MakeSoftClassPath"));
        makePath.Str(TEXT("PathString"), classPath);
        makePath.Invoke();
        FProperty* pathRetProp = nullptr;
        void* pathRet = makePath.RawReturn(pathRetProp);
        if (!pathRet || !pathRetProp) return nullptr;

        FnCall toRef(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:Conv_SoftClassPathToSoftClassRef"));
        toRef.CopyParamFrom(TEXT("SoftClassPath"), pathRetProp, pathRet);
        toRef.Invoke();
        FProperty* refRetProp = nullptr;
        void* refRet = toRef.RawReturn(refRetProp);
        if (!refRet || !refRetProp) return nullptr;

        FnCall loadCls(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadClassAsset_Blocking"));
        loadCls.CopyParamFrom(TEXT("AssetClass"), refRetProp, refRet);
        loadCls.Invoke();
        if (auto* loaded = loadCls.RetObj(); loaded && loaded->IsA<UClass>()) {
            return static_cast<UClass*>(loaded);
        }
    } catch (...) {}
    return nullptr;
}

FVector GetActorLocationSafe(const RuneSchemaHostApi* host, AActor* actor) {
    FnCall call(host, actor, TEXT("/Script/Engine.Actor:K2_GetActorLocation"));
    call.Invoke();
    return call.RetVector();
}

void DestroyActorSafe(const RuneSchemaHostApi* host, AActor* actor) {
    if (!IsLiveObject(actor)) return;
    FnCall call(host, actor, TEXT("/Script/Engine.Actor:K2_DestroyActor"));
    call.Invoke();
}

AActor* SpawnActorSafe(
    const RuneSchemaHostApi* host,
    UWorld* world,
    UClass* actorClass,
    const FVector& location,
    const FRotator& rotation,
    const std::function<void(AActor*)>& configure,
    uint8_t scaleMethod = ScaleMethodMultiplyWithRoot,
    uint8_t collisionMethod = CollisionAlwaysSpawn,
    const FVector& scale = FVector(1.0, 1.0, 1.0))
{
    if (!world || !actorClass) throw std::runtime_error("SpawnActor called with null world or class");
    auto* gsc = HostFindObject(host, TEXT("/Script/Engine.Default__GameplayStatics"));
    if (!gsc) {
        if (auto* cls = ResolveClassByPathOrName(host, TEXT("/Script/Engine.GameplayStatics"), TEXT("GameplayStatics"))) {
            gsc = cls->GetClassDefaultObject().Get();
        }
    }
    if (!gsc) throw std::runtime_error("Default__GameplayStatics unavailable");

    const FTransform transform(rotation, location, scale);
    FnCall begin(host, gsc, TEXT("/Script/Engine.GameplayStatics:BeginDeferredActorSpawnFromClass"));
    begin.Obj(TEXT("WorldContextObject"), world)
         .Obj(TEXT("ActorClass"), actorClass)
         .Transform(TEXT("SpawnTransform"), transform)
         .UInt8(TEXT("CollisionHandlingOverride"), collisionMethod)
         .Obj(TEXT("Owner"), nullptr)
         .UInt8(TEXT("TransformScaleMethod"), scaleMethod);
    begin.Invoke();

    auto* actor = static_cast<AActor*>(begin.RetObj());
    if (!actor) throw std::runtime_error("BeginDeferredActorSpawnFromClass returned null");

    try {
        if (configure) configure(actor);
        FnCall finish(host, gsc, TEXT("/Script/Engine.GameplayStatics:FinishSpawningActor"));
        finish.Obj(TEXT("Actor"), actor)
              .Transform(TEXT("SpawnTransform"), transform)
              .UInt8(TEXT("TransformScaleMethod"), scaleMethod);
        finish.Invoke();
        auto* spawned = static_cast<AActor*>(finish.RetObj());
        if (!spawned) throw std::runtime_error("FinishSpawningActor returned null");
        return spawned;
    } catch (...) {
        try { DestroyActorSafe(host, actor); } catch (...) {}
        throw;
    }
}

bool WorldHasAuthority(const RuneSchemaHostApi* host, UWorld* world) noexcept {
    if (!IsLiveObject(world)) return false;
    try {
        auto* ksl = HostFindObject(host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
        if (!ksl) {
            if (auto* cls = ResolveClassByPathOrName(host, TEXT("/Script/Engine.KismetSystemLibrary"), TEXT("KismetSystemLibrary"))) {
                ksl = cls->GetClassDefaultObject().Get();
            }
        }
        if (ksl) {
            FnCall isServer(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:IsServer"));
            isServer.Obj(TEXT("WorldContextObject"), world);
            isServer.Invoke();
            if (isServer.RetBool()) return true;

            FnCall isStandalone(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:IsStandalone"));
            isStandalone.Obj(TEXT("WorldContextObject"), world);
            isStandalone.Invoke();
            return isStandalone.RetBool();
        }
    } catch (...) {}
    return false;
}

bool LineTraceGroundSafe(
    const RuneSchemaHostApi* host,
    UWorld* world,
    const FVector& start,
    const FVector& end,
    const std::vector<AActor*>& ignored,
    FVector& impactOut,
    bool traceComplex,
    FVector& normalOut,
    bool& startPenetratingOut)
{
    try {
        auto* ksl = HostFindObject(host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
        if (!ksl) {
            if (auto* cls = ResolveClassByPathOrName(host, TEXT("/Script/Engine.KismetSystemLibrary"), TEXT("KismetSystemLibrary"))) {
                ksl = cls->GetClassDefaultObject().Get();
            }
        }
        if (!ksl) return false;
        FnCall call(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LineTraceSingle"));
        call.Obj(TEXT("WorldContextObject"), world)
            .Vector(TEXT("Start"), start)
            .Vector(TEXT("End"), end)
            .UInt8(TEXT("TraceChannel"), 0)
            .Bool(TEXT("bTraceComplex"), traceComplex)
            .ActorArray(TEXT("ActorsToIgnore"), ignored)
            .UInt8(TEXT("DrawDebugType"), 0)
            .Bool(TEXT("bIgnoreSelf"), false);
        call.Invoke();
        if (!call.RetBool()) return false;

        UStruct* hitStruct = nullptr;
        void* hitData = call.RawOutStruct(TEXT("OutHit"), hitStruct);
        if (!hitData || !hitStruct) return false;

        auto* impactProp = CastField<FStructProperty>(FindProp(hitStruct, TEXT("ImpactPoint")));
        if (!impactProp || impactProp->GetElementSize() != sizeof(FVector)) return false;
        std::memcpy(&impactOut, impactProp->ContainerPtrToValuePtr<void>(hitData), sizeof(FVector));

        if (auto* normalProp = CastField<FStructProperty>(FindProp(hitStruct, TEXT("ImpactNormal")));
            normalProp && normalProp->GetElementSize() == sizeof(FVector)) {
            std::memcpy(&normalOut, normalProp->ContainerPtrToValuePtr<void>(hitData), sizeof(FVector));
        }
        if (auto* penProp = CastField<FBoolProperty>(FindProp(hitStruct, TEXT("bStartPenetrating")))) {
            startPenetratingOut = penProp->GetPropertyValueInContainer(hitData);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool AppendUniqueTagToTagArray(void* containerPtr, FArrayProperty* arrProp, const std::string& tagName) {
    if (!containerPtr || !arrProp || tagName.empty()) return false;
    auto* innerStructProp = CastField<FStructProperty>(arrProp->GetInner());
    if (!innerStructProp || !innerStructProp->GetStruct()) return false;
    auto* nameProp = CastField<FNameProperty>(FindProp(innerStructProp->GetStruct().Get(), TEXT("TagName")));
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
        if (existing == needle) found = true;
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
        auto* arrProp = CastField<FArrayProperty>(FindProp(structType, fieldName));
        if (!arrProp) continue;
        auto* innerStructProp = CastField<FStructProperty>(arrProp->GetInner());
        if (!innerStructProp || !innerStructProp->GetStruct()) continue;
        auto* nameProp = CastField<FNameProperty>(FindProp(innerStructProp->GetStruct().Get(), TEXT("TagName")));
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
    auto* tagsArr = CastField<FArrayProperty>(FindProp(structType, TEXT("GameplayTags")));
    auto* parentsArr = CastField<FArrayProperty>(FindProp(structType, TEXT("ParentTags")));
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

bool IsGameplayTagRegisteredUnder(const RuneSchemaHostApi* host, const std::string& tagName, const std::string& parentTag) {
    if (tagName.empty() || parentTag.empty()) return false;
    auto* libClass = ResolveClassByPathOrName(host, GameplayTagLibraryClassPath, TEXT("BlueprintGameplayTagLibrary"));
    UObject* libCdo = libClass ? libClass->GetClassDefaultObject().Get() : nullptr;
    if (!libCdo) return false;
    try {
        FnCall call(host, libCdo, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary:MatchesTag"));
        call.GameplayTag(TEXT("TagOne"), tagName)
            .GameplayTag(TEXT("TagTwo"), parentTag)
            .Bool(TEXT("bExactMatch"), false);
        call.Invoke();
        return call.RetBool();
    } catch (...) {
        return false;
    }
}

std::string FirstRegisteredRegionTagInContainer(const RuneSchemaHostApi* host, UObject* owner, FStructProperty* containerProp) {
    if (!owner || !containerProp || !containerProp->GetStruct()) return {};
    void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
    if (!containerPtr) return {};
    auto* tagsArr = CastField<FArrayProperty>(FindProp(containerProp->GetStruct().Get(), TEXT("GameplayTags")));
    if (!tagsArr) return {};
    auto* innerStructProp = CastField<FStructProperty>(tagsArr->GetInner());
    if (!innerStructProp || !innerStructProp->GetStruct()) return {};
    auto* nameProp = CastField<FNameProperty>(FindProp(innerStructProp->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return {};

    std::string found;
    UECustom::FScriptArrayHelper helper(tagsArr->ContainerPtrToValuePtr<void>(containerPtr), tagsArr);
    helper.ForEachElement([&](void* elem) {
        if (!found.empty() || !elem) return;
        const auto candidate = RC::to_string(
            nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem)).ToString());
        if (IsGameplayTagRegisteredUnder(host, candidate, "Location.Region")) {
            found = candidate;
        }
    });
    return found;
}

std::string MapWeatherProfileToEnumName(const std::string& profile) {
    if (profile == "clear") return "Sunny";
    if (profile == "overcast") return "Cloudy";
    if (profile == "rain") return "Rain_Heavy";
    if (profile == "storm") return "Rain_LightningStorm";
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
            auto* tagsProp = CastField<FStructProperty>(FindProp(w->GetClassPrivate(), TEXT("RegionTags")));
            if (tagsProp && GameplayTagContainerHasTag(w, tagsProp, tag)) return w;
        }
        return nullptr;
    };
    auto matchByType = [&](const std::string& wantedRaw) -> UObject* {
        if (wantedRaw.empty()) return nullptr;
        const auto wantedType = ToLowerAscii(wantedRaw);
        for (auto* w : weatherEntries) {
            auto* typeProp = FindProp(w->GetClassPrivate(), TEXT("WeatherType"));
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
    if (ToLowerAscii(weatherType)=="rain_storm") {
        if (auto* naturalStorm=matchByType("Rain_LightningStorm")) return naturalStorm;
    }
    if (auto* byFallback = matchByTag(fallbackWeatherTag)) return byFallback;
    if (!weatherTag.empty() || !weatherType.empty() || (!weatherProfile.empty() && weatherProfile!="dynamic") ||
        !fallbackWeatherTag.empty()) return nullptr;
    return weatherEntries.front();
}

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

bool PointInPolygon2D(double x, double y, const std::vector<std::pair<double, double>>& poly) noexcept {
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

UWorld* FindActiveGameplayWorld(const RuneSchemaHostApi* host) {
    auto* worldClass = ResolveClassByPathOrName(host, TEXT("/Script/Engine.World"), TEXT("World"));
    if (!worldClass) return nullptr;
    for (auto* candidate : HostGetObjectsOfClass(host, worldClass)) {
        if (!IsLiveObject(candidate)) continue;
        auto* world = static_cast<UWorld*>(candidate);
        if (!IsGameplayWorld(world)) continue;
        if (!GetObjectProp(world, TEXT("OwningGameInstance")) || !GetObjectProp(world, TEXT("PersistentLevel"))) {
            continue;
        }
        return world;
    }
    return nullptr;
}

UObject* FindWorldSubsystem(const RuneSchemaHostApi* host, UWorld* world, UClass* subsystemClass) {
    if (!world || !subsystemClass) return nullptr;
    try {
        if (auto* lib = HostFindObject(host, TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"))) {
            FnCall call(host, lib, TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetWorldSubsystem"));
            call.Obj(TEXT("ContextObject"), world).Obj(TEXT("Class"), subsystemClass);
            call.Invoke();
            if (auto* sub = call.RetObj(); IsLiveObject(sub)) return sub;
        }
    } catch (...) {}

    for (auto* candidate : HostGetObjectsOfClass(host, subsystemClass)) {
        if (IsLiveObject(candidate) && InWorld(candidate, world)) return candidate;
    }
    return nullptr;
}

FSetProperty* GetMapRegionsSetProperty(UObject* subsystem) {
    if (!IsLiveObject(subsystem)) return nullptr;
    auto* prop = CastField<FSetProperty>(FindProp(subsystem->GetClassPrivate(), TEXT("MapRegions")));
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
    if (helper.Contains(&actorObj)) return false;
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

std::optional<FVector> GetSplinePointWorldLocation(const RuneSchemaHostApi* host, UObject* spline, int32_t index) {
    if (!IsLiveObject(spline)) return std::nullopt;
    try {
        FnCall call(host, spline, TEXT("/Script/Engine.SplineComponent:GetLocationAtSplinePoint"));
        call.Int32(TEXT("PointIndex"), index).UInt8(TEXT("CoordinateSpace"), SplineSpaceWorld);
        call.Invoke();
        return call.RetVector();
    } catch (...) {
        return std::nullopt;
    }
}

void ApplySplinePoints(const RuneSchemaHostApi* host, UObject* spline, const std::vector<FVector>& points, uint8_t coordinateSpace, UFunction* setPointTypeFn) {
    {
        FnCall clearCall(host, spline, TEXT("/Script/Engine.SplineComponent:ClearSplinePoints"));
        clearCall.Bool(TEXT("bUpdateSpline"), false);
        clearCall.Invoke();
    }
    for (size_t i = 0; i < points.size(); ++i) {
        FnCall addCall(host, spline, TEXT("/Script/Engine.SplineComponent:AddSplinePoint"));
        addCall.Vector(TEXT("Position"), points[i])
               .UInt8(TEXT("CoordinateSpace"), coordinateSpace)
               .Bool(TEXT("bUpdateSpline"), false);
        addCall.Invoke();
        if (setPointTypeFn) {
            try {
                FnCall ptCall(spline, setPointTypeFn);
                ptCall.Int32(TEXT("PointIndex"), static_cast<int32_t>(i))
                      .UInt8(TEXT("Type"), SplinePointLinear)
                      .Bool(TEXT("bUpdateSpline"), false);
                ptCall.Invoke();
            } catch (...) {}
        }
    }
    {
        FnCall closeCall(host, spline, TEXT("/Script/Engine.SplineComponent:SetClosedLoop"));
        closeCall.Bool(TEXT("bInClosedLoop"), true).Bool(TEXT("bUpdateSpline"), true);
        closeCall.Invoke();
    }
}

AActor* FindLocalPlayerActor(const RuneSchemaHostApi* host, UWorld* world) {
    auto* playerClass = ResolveClassByPathOrName(host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
    if (!playerClass) return nullptr;
    for (auto* player : HostGetObjectsOfClass(host, playerClass)) {
        if (!IsLiveObject(player) || !player->IsA<AActor>() || !InWorld(player, world)) continue;
        try {
            FnCall localCall(host, player, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
            localCall.Invoke();
            if (localCall.RetBool()) return static_cast<AActor*>(player);
        } catch (...) {}
    }
    return nullptr;
}

std::optional<FVector> FindLocalPlayerLocation(const RuneSchemaHostApi* host, UWorld* world) {
    auto* player = FindLocalPlayerActor(host, world);
    if (!player) return std::nullopt;
    try {
        const auto loc = GetActorLocationSafe(host, player);
        if (std::isfinite(loc.X()) && std::isfinite(loc.Y()) && std::isfinite(loc.Z())) return loc;
    } catch (...) {}
    return std::nullopt;
}

std::array<bool, 256> CollectUsedRegionIds(const RuneSchemaHostApi* host, UWorld* world, UClass* mapRegionClass) {
    std::array<bool, 256> used{};
    if (!world || !mapRegionClass) return used;
    auto* idProp = CastField<FByteProperty>(FindProp(mapRegionClass, TEXT("RegionID")));
    if (!idProp) return used;
    for (auto* obj : HostGetObjectsOfClass(host, mapRegionClass)) {
        if (!IsLiveObject(obj) || !InWorld(obj, world)) continue;
        const auto val = idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj));
        used[val] = true;
    }
    return used;
}

uint8_t AllocateRegionId(const PS::MapAreas::Area& area, std::array<bool, 256>& used) {
    // RegionId 0 is reserved exclusively for RegionBridge's GPU Fog-of-War undiscovered mask bucket.
    used[0] = true;
    if (area.RegionId.has_value() && *area.RegionId != 0) {
        used[*area.RegionId] = true;
        return *area.RegionId;
    }
    if (area.JournalRegionId.has_value() && *area.JournalRegionId >= 1 && *area.JournalRegionId <= 255) {
        const auto id = static_cast<uint8_t>(*area.JournalRegionId);
        used[id] = true;
        return id;
    }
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
    return 32;
}

bool InvokeObjectParamFunction(UObject* target, const TCHAR* fnName, const TCHAR* paramName, UObject* argObj) {
    if (!IsLiveObject(target) || !IsLiveObject(argObj)) return false;
    auto* fn = target->GetFunctionByNameInChain(fnName);
    if (!fn) return false;
    auto* param = CastField<FObjectPropertyBase>(FindProp(fn, paramName));
    if (!param || !param->HasAnyPropertyFlags(CPF_Parm) || param->GetSize() != sizeof(UObject*)) return false;
    try {
        FnCall call(target, fn);
        call.Obj(paramName, argObj);
        call.Invoke();
        return true;
    } catch (...) {
        return false;
    }
}

bool InvokeSingleObjectFunction(UObject* target, const TCHAR* fnName, UObject* argObj) {
    if (!IsLiveObject(target) || !IsLiveObject(argObj)) return false;
    auto* fn = target->GetFunctionByNameInChain(fnName);
    if (!fn) return false;
    FObjectPropertyBase* targetParam = nullptr;
    for (auto* prop : TFieldRange<FProperty>(fn, EFieldIterationFlags::Default)) {
        if (!prop || !prop->HasAnyPropertyFlags(CPF_Parm) || prop->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
        if (auto* objProp = CastField<FObjectPropertyBase>(prop); objProp && objProp->GetElementSize() == sizeof(UObject*)) {
            targetParam = objProp;
            break;
        }
    }
    if (!targetParam) return false;
    try {
        const auto paramName = targetParam->GetName();
        FnCall call(target, fn);
        call.Obj(paramName.c_str(), argObj);
        call.Invoke();
        return true;
    } catch (...) {
        return false;
    }
}

bool ReadVectorProp(UObject* obj, const TCHAR* propName, FVector& out) noexcept {
    if (!IsLiveObject(obj) || !propName) return false;
    auto* prop = CastField<FStructProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop || prop->GetElementSize() != sizeof(FVector)) return false;
    const void* src = prop->ContainerPtrToValuePtr<void>(obj);
    if (!src) return false;
    std::memcpy(&out, src, sizeof(FVector));
    return true;
}

bool WriteVectorProp(UObject* obj, const TCHAR* propName, const FVector& val) noexcept {
    if (!IsLiveObject(obj) || !propName) return false;
    auto* prop = CastField<FStructProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop || prop->GetElementSize() != sizeof(FVector)) return false;
    void* dst = prop->ContainerPtrToValuePtr<void>(obj);
    if (!dst) return false;
    std::memcpy(dst, &val, sizeof(FVector));
    return true;
}

bool InvokeRegionRevealed(UObject* fog, UObject* regionActor, bool isReReveal) {
    if (!IsLiveObject(fog) || !IsLiveObject(regionActor)) return false;
    auto* fn = fog->GetFunctionByNameInChain(TEXT("Client_OnRegionRevealed"));
    if (!fn) return false;
    auto* regParam = CastField<FObjectPropertyBase>(FindProp(fn, TEXT("RevealedRegion")));
    auto* reParam = CastField<FBoolProperty>(FindProp(fn, TEXT("bIsReReveal")));
    if (!regParam || !regParam->HasAnyPropertyFlags(CPF_Parm) || regParam->GetSize() != sizeof(UObject*)
        || !reParam || !reParam->HasAnyPropertyFlags(CPF_Parm)) {
        return false;
    }
    try {
        FnCall call(fog, fn);
        call.Obj(TEXT("RevealedRegion"), regionActor).Bool(TEXT("bIsReReveal"), isReReveal);
        call.Invoke();
        return true;
    } catch (...) {
        return false;
    }
}

std::string ReadAudioRegionTag(const RuneSchemaHostApi* host, UWorld* world) {
    auto* audioCls = ResolveClassByPathOrName(host, TEXT("/Script/Dominion.WorldAudioStateSubsystem"), TEXT("WorldAudioStateSubsystem"));
    if (!audioCls) return {};
    auto* audioSub = FindWorldSubsystem(host, world, audioCls);
    if (!IsLiveObject(audioSub)) return {};
    auto* tagProp = CastField<FStructProperty>(FindProp(audioSub->GetClassPrivate(), TEXT("CurrentMapRegionTag")));
    if (!tagProp || !tagProp->GetStruct()) return {};
    auto* nameProp = CastField<FNameProperty>(FindProp(tagProp->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return {};
    void* tagPtr = tagProp->ContainerPtrToValuePtr<void>(audioSub);
    if (!tagPtr) return {};
    const auto name = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(tagPtr));
    return RC::to_string(name.ToString());
}

void SyncAudioRegionState(const RuneSchemaHostApi* host, UWorld* world, UObject* regionActor, const std::string& regionTag) {
    if (!world || !IsLiveObject(regionActor) || regionTag.empty()) return;
    auto* audioCls = ResolveClassByPathOrName(host, TEXT("/Script/Dominion.WorldAudioStateSubsystem"), TEXT("WorldAudioStateSubsystem"));
    if (!audioCls) return;
    auto* audioSub = FindWorldSubsystem(host, world, audioCls);
    if (!IsLiveObject(audioSub)) return;
    SetObjectProp(audioSub, TEXT("CachedMapRegion"), regionActor);
    SetGameplayTagProp(audioSub, TEXT("CurrentMapRegionTag"), regionTag);
}

std::pair<UObject*, UObject*> FindLocalMapUIAndFog(const RuneSchemaHostApi* host, UWorld* world, const std::vector<UObject*>& fogComponents) {
    UObject* bestUIAPI = nullptr;
    UObject* bestFog = nullptr;

    if (auto* uiApiClass = ResolveClassByPathOrName(host, TEXT("/Script/Dominion.MapUIAPI"), TEXT("MapUIAPI"))) {
        for (auto* api : HostGetObjectsOfClass(host, uiApiClass)) {
            if (!IsLiveObject(api)) continue;
            if (auto* localFog = GetObjectProp(api, TEXT("LocalPlayerRevealedMapFogComponent"));
                IsLiveObject(localFog) && InWorld(localFog, world)) {
                bestUIAPI = api;
                bestFog = localFog;
                break;
            }
            if (!bestUIAPI && InWorld(api, world)) {
                bestUIAPI = api;
            }
        }
    }

    if (!bestFog) {
        for (auto* fog : fogComponents) {
            if (!IsLiveObject(fog) || !InWorld(fog, world)) continue;
            bestFog = fog;
            try {
                FnCall ownerCall(host, fog, TEXT("/Script/Engine.ActorComponent:GetOwner"));
                ownerCall.Invoke();
                if (auto* owner = ownerCall.RetObj(); IsLiveObject(owner)) {
                    if (auto* isLocalFn = owner->GetFunctionByNameInChain(TEXT("IsLocalPlayerController"))) {
                        FnCall lc(owner, isLocalFn);
                        lc.Invoke();
                        if (lc.RetBool()) break;
                    }
                }
            } catch (...) {}
        }
    }
    return {bestUIAPI, bestFog};
}

bool IsWorldFading(const RuneSchemaHostApi* host, UWorld* world) {
    if (!world) return false;
    auto* fadeCls = ResolveClassByPathOrName(host, FadeSubsystemClassPath, TEXT("FadeSubsystem"));
    if (!fadeCls) return false;
    for (auto* fade : HostGetObjectsOfClass(host, fadeCls)) {
        if (!IsLiveObject(fade)) continue;
        try {
            if (auto* statusFn = fade->GetFunctionByNameInChain(TEXT("GetFadeStatus"))) {
                FnCall call(fade, statusFn);
                call.Invoke();
                if (call.RetUInt8() != 0) return true;
            }
        } catch (...) {}
        try {
            if (auto* isFadingFn = fade->GetFunctionByNameInChain(TEXT("IsFading"))) {
                FnCall call(fade, isFadingFn);
                call.Invoke();
                if (call.RetBool()) return true;
            }
        } catch (...) {}
    }
    return false;
}

bool IsRegionDiscoveryNotificationData(UObject* notifData, UClass* primaryUnlockClass) {
    if (!IsLiveObject(notifData) || !primaryUnlockClass || !notifData->IsA(primaryUnlockClass)) return false;
    auto* typeProp = FindProp(notifData->GetClassPrivate(), TEXT("UnlockType"));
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

struct BoolFlagScope {
    bool& Flag;
    bool Prev;
    explicit BoolFlagScope(bool& f) noexcept : Flag(f), Prev(f) { Flag = true; }
    ~BoolFlagScope() noexcept { Flag = Prev; }
};

} // namespace

RegionBridgeRuntime::RegionBridgeRuntime(const RuneSchemaHostApi* host) noexcept : m_host(host) {}

RegionBridgeRuntime::~RegionBridgeRuntime() {
    Shutdown();
}

WeakRef RegionBridgeRuntime::MakeWeak(UObject* obj) const noexcept {
    WeakRef ref;
    if (!obj || !m_host || m_host->StructSize < offsetof(RuneSchemaHostApi, ResolveObjectIdentity) + sizeof(void*)
        || !m_host->ObjectIdentity) {
        return ref;
    }
    int32_t idx = -1, serial = 0;
    if (m_host->ObjectIdentity(obj, &idx, &serial) == RS_PLUGIN_OK && idx >= 0) {
        ref.Index = idx;
        ref.Serial = serial;
    }
    return ref;
}

UObject* RegionBridgeRuntime::ResolveWeak(const WeakRef& ref) const noexcept {
    if (ref.Empty() || !m_host || m_host->StructSize < offsetof(RuneSchemaHostApi, ResolveObjectIdentity) + sizeof(void*)
        || !m_host->ResolveObjectIdentity) {
        return nullptr;
    }
    return static_cast<UObject*>(m_host->ResolveObjectIdentity(ref.Index, ref.Serial));
}

void RegionBridgeRuntime::LogInfo(const std::string& msg) const noexcept {
    if (m_host && m_host->Log) m_host->Log(RS_LOG_INFO, PluginId, msg.c_str());
}

void RegionBridgeRuntime::LogVerbose(const std::string& msg) const noexcept {
    if (m_verboseLog && m_host && m_host->Log) m_host->Log(RS_LOG_INFO, PluginId, msg.c_str());
}

void RegionBridgeRuntime::LogWarn(const std::string& msg) const noexcept {
    if (m_host && m_host->Log) m_host->Log(RS_LOG_WARNING, PluginId, msg.c_str());
}

void RegionBridgeRuntime::RefreshVerboseSetting() noexcept {
    if (!m_host || !m_host->CallService) return;
    try {
        constexpr const char* req = R"({"Action":"SettingsRead"})";
        uint32_t size = 0;
        const auto probe = m_host->CallService(PluginId, "runeschema.tools", req, nullptr, 0, &size);
        if ((probe != RS_PLUGIN_BUFFER_TOO_SMALL && probe != RS_PLUGIN_OK) || size == 0 || size > RUNESCHEMA_PLUGIN_MAX_MESSAGE) {
            return;
        }
        std::string buf(size, '\0');
        if (m_host->CallService(PluginId, "runeschema.tools", req, buf.data(), size, &size) != RS_PLUGIN_OK) return;
        if (size > 0 && buf[size - 1] == '\0') --size;
        const auto doc = nlohmann::json::parse(buf.data(), buf.data() + size);
        if (doc.contains("Settings") && doc["Settings"].is_object()) {
            const auto& s = doc["Settings"];
            m_verboseLog = s.value("advancedLogging", false) || s.value("logRegions", false);
        }
    } catch (...) {}
}

bool RegionBridgeRuntime::FetchRegisteredAreas(uint64_t& revisionOut, std::vector<PS::MapAreas::Area>& areasOut) const {
    revisionOut = 0;
    areasOut.clear();
    if (!m_host || !m_host->CallService) return false;
    try {
        constexpr const char* req = R"({"Action":"MapRegistry","Op":"Read"})";
        uint32_t size = 0;
        const auto probe = m_host->CallService(PluginId, "runeschema.tools", req, nullptr, 0, &size);
        if ((probe != RS_PLUGIN_BUFFER_TOO_SMALL && probe != RS_PLUGIN_OK) || size == 0 || size > RUNESCHEMA_PLUGIN_MAX_MESSAGE) {
            return false;
        }
        std::string buf(size, '\0');
        if (m_host->CallService(PluginId, "runeschema.tools", req, buf.data(), size, &size) != RS_PLUGIN_OK) return false;
        if (size > 0 && buf[size - 1] == '\0') --size;
        const auto doc = nlohmann::json::parse(buf.data(), buf.data() + size);
        revisionOut = doc.value("Revision", uint64_t{0});
        if (doc.contains("Areas") && doc["Areas"].is_array()) {
            areasOut.reserve(doc["Areas"].size());
            for (const auto& row : doc["Areas"]) {
                if (!row.is_object()) continue;
                const auto owner = row.value("Owner", std::string{});
                if (owner.empty()) continue;
                try {
                    areasOut.push_back(PS::MapAreas::ParseArea(row, owner));
                } catch (...) {}
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

void RegionBridgeRuntime::OnUnrealInit() {
    RefreshVerboseSetting();
    InstallLifecycleHooks();
    m_unrealReady.store(true, std::memory_order_release);
    if (auto* world = FindActiveGameplayWorld(m_host); IsLiveObject(world)) {
        m_oneShotResyncPending.store(true, std::memory_order_release);
        m_nextSyncAt = std::chrono::steady_clock::now();
        ArmSyncTimer(world, 0.05f);
    }
}

void RegionBridgeRuntime::RequestResync() {
    m_oneShotResyncPending.store(true, std::memory_order_release);
}

void RegionBridgeRuntime::Shutdown() noexcept {
    m_unrealReady.store(false, std::memory_order_release);
    auto unhook = [](Hook::GlobalCallbackId& id) noexcept {
        if (id != Hook::ERROR_ID) {
            try { Hook::UnregisterCallback(id); } catch (...) {}
            id = Hook::ERROR_ID;
        }
    };
    unhook(m_processEventPreId);
    unhook(m_processEventId);
    unhook(m_actorBeginPlayPostId);
    unhook(m_actorEndPlayPreId);
    unhook(m_loadMapPostId);
    unhook(m_worldInitPostId);
    unhook(m_worldTeardownId);
    try { DestroyMapLayers(nullptr); } catch (...) {}
    ResetWorldState();
}

void RegionBridgeRuntime::ResetWorldState() noexcept {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    BoolFlagScope destroyScope(m_spawningInternalActor);
    DestroyCoordinator(nullptr);
    ResetMainlandFog(nullptr);
    m_spawnedRegions.clear();
    m_localPlayerInPolygonVolumeKeys.clear();
    m_farPlayerNavs.clear();
    m_mapLayersWorld.Reset();
    m_syncedLayersSignature.clear();
    m_mapLayersRetryCount = 0;
    m_pendingMapLayersRetry = false;
    m_spawnedMapLayers.clear();
    m_savedMapPanBounds.clear();
    m_discoveredCharacterGuid.clear();
    m_discoveredRegions.clear();
    ResetAuxWorldState(nullptr);
    ResetMainland();
    m_syncedWorld.Reset();
    m_syncedSubsystem.Reset();
    m_navDonorVolume.Reset();
    m_buildingBlockerDonorVolume.Reset();
    m_syncedRevision = 0;
    m_syncedAreasSignature.clear();
    m_eventDrivenActive = false;
    m_oneShotResyncPending.store(false, std::memory_order_release);
    m_syncTimerArmed = false;
    m_syncTimerExpiresAt = {};
    m_nextSyncArmAttemptAt = {};
    m_syncRetryRemaining = 0;
    m_dispatchingCustomBanner = false;
    m_hasLastRevealedRegion = false;
    m_lastRevealedRegionId = 0;
    m_farNavWorldReady = false;
    m_farBuildCellEnsured = false;
    m_farBuildingCheatActive = false;
    m_loggedResolveFailureOnce = false;
    m_deferredBannerRegionKey.clear();
    m_bannerWatchdogActive = false;
    m_groundSafetyActive = false;
    m_applyingGroundSafety = false;
    m_boundsSyncedWorld.Reset();
    m_boundsSyncedRevision = 0;
    m_worldAreaBounds.clear();
    m_groundSafetyStates.clear();
    m_lastObservedPlayerLocs.clear();
}

bool RegionBridgeRuntime::NeedsFarNavTick() const noexcept {
    return std::any_of(m_farPlayerNavs.begin(), m_farPlayerNavs.end(),
        [](const FarPlayerNavState& s) { return s.FollowsPlayer; });
}

bool RegionBridgeRuntime::NeedsPatrolTick() const noexcept {
    if (m_activePatrolDefs.empty()) return false;
    for (const auto& zone : m_patrolZones) {
        if (!zone.OverlappingPlayers.empty()) return true;
    }
    for (const auto& [tag, st] : m_patrolStates) {
        if (m_retiredPatrols.contains(tag)) continue;
        if (st.Spawned && !st.Dead && !st.Complete) return true;
    }
    return false;
}

AActor* RegionBridgeRuntime::EnsureCoordinator(UWorld* world) {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    if (!IsLiveObject(world) || !IsGameplayWorld(world)) return nullptr;
    if (ResolveWeak(m_coordinatorWorld) == world) {
        if (auto* existing = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
            IsLiveObject(existing) && InWorld(existing, world)) {
            return existing;
        }
    }

    DestroyCoordinator(nullptr);

    auto* coordClass = ResolveClassByPathOrName(m_host, RegionBridgeCoordinatorClassPath);
    if (!coordClass) coordClass = LoadClassBlockingSafe(m_host, RegionBridgeCoordinatorClassPath);
    if (!coordClass) {
        if (!m_loggedMissingCoordinatorOnce) {
            m_loggedMissingCoordinatorOnce = true;
            LogWarn("BP_RegionBridgeCoordinator class is unavailable in RuneSchemaRegionBridge_P; coordinator timers disabled.");
        }
        return nullptr;
    }

    BoolFlagScope spawnScope(m_spawningInternalActor);

    AActor* spawned = nullptr;
    try {
        spawned = SpawnActorSafe(m_host, world, coordClass, FVector(0.0, 0.0, 0.0), FRotator{}, [&](AActor* actor) {
            actor->SetFlags(RF_Transient);
            SetBoolProp(actor, TEXT("bSkipSpudStore"), true);
            try { FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke(); } catch (...) {}
            try { FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetActorHiddenInGame")).Bool(TEXT("bNewHidden"), true).Invoke(); } catch (...) {}
            try { FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke(); } catch (...) {}
        });
    } catch (...) {
        spawned = nullptr;
    }

    if (IsLiveObject(spawned)) {
        m_coordinatorWorld = MakeWeak(world);
        m_coordinatorActor = MakeWeak(spawned);
        m_syncTimerArmed = false;
        m_syncTimerExpiresAt = {};
        m_groundSafetyTimerArmed = false;
        m_farNavTimerArmed = false;
        m_membershipTimerArmed = false;
        m_patrolTimerArmed = false;
        m_caveRiverTimerArmed = false;
        return spawned;
    }
    return nullptr;
}

bool RegionBridgeRuntime::ArmCoordinatorTimer(UWorld* world, const wchar_t* fnName, float delaySeconds, bool looping) {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    if (!fnName) return false;
    UWorld* targetWorld = IsLiveObject(world) ? world : static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!IsLiveObject(targetWorld)) targetWorld = static_cast<UWorld*>(ResolveWeak(m_auxRuntimeWorld));
    if (!IsLiveObject(targetWorld)) targetWorld = FindActiveGameplayWorld(m_host);
    if (!IsLiveObject(targetWorld)) return false;

    AActor* coord = EnsureCoordinator(targetWorld);
    if (!IsLiveObject(coord)) return false;

    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    if (!ksl) return false;

    try {
        if (!looping && delaySeconds <= 0.001f) {
            FnCall nextTick(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_SetTimerForNextTick"));
            nextTick.Obj(TEXT("Object"), coord).Str(TEXT("FunctionName"), fnName).Invoke();
            return true;
        }
        FnCall setTimer(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_SetTimer"));
        setTimer.Obj(TEXT("Object"), coord)
            .Str(TEXT("FunctionName"), fnName)
            .Float(TEXT("Time"), std::max(0.01f, delaySeconds))
            .Bool(TEXT("bLooping"), looping);
        if (setTimer.Param(TEXT("bMaxOncePerFrame"))) {
            setTimer.Bool(TEXT("bMaxOncePerFrame"), true);
        }
        setTimer.Invoke();
        return true;
    } catch (...) {
        return false;
    }
}

void RegionBridgeRuntime::ClearCoordinatorTimer(UWorld* world, const wchar_t* fnName) noexcept {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    if (!fnName) return;
    auto* coord = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
    if (!IsLiveObject(coord)) return;
    if (IsLiveObject(world) && !InWorld(coord, world)) return;
    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    if (!ksl) return;
    try {
        FnCall clearTimer(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_ClearTimer"));
        clearTimer.Obj(TEXT("Object"), coord).Str(TEXT("FunctionName"), fnName).Invoke();
    } catch (...) {}
}

void RegionBridgeRuntime::ArmSyncTimer(UWorld* world, float delaySeconds) {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    const auto now = std::chrono::steady_clock::now();
    if (m_syncTimerArmed && now <= m_syncTimerExpiresAt) {
        if (auto* coord = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
            IsLiveObject(coord) && (!IsLiveObject(world) || InWorld(coord, world))) {
            return;
        }
    }
    m_syncTimerArmed = false;
    const float effectiveDelay = std::max(0.05f, delaySeconds);
    if (ArmCoordinatorTimer(world, TEXT("RS_OnSyncTimer"), effectiveDelay, false)) {
        m_syncTimerArmed = true;
        m_syncTimerExpiresAt = now + std::chrono::milliseconds(static_cast<int>(effectiveDelay * 1000.0f) + 2000);
    }
}

void RegionBridgeRuntime::SyncPeriodicTimers(UWorld* world) {
    UWorld* activeWorld = IsLiveObject(world) ? world : static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!IsLiveObject(activeWorld)) activeWorld = static_cast<UWorld*>(ResolveWeak(m_auxRuntimeWorld));
    if (!IsLiveObject(activeWorld)) return;

    const bool wantFarNav = NeedsFarNavTick();
    if (wantFarNav != m_farNavTimerArmed) {
        if (wantFarNav) {
            m_farNavTimerArmed = ArmCoordinatorTimer(activeWorld, TEXT("RS_OnFarNavTimer"), 2.0f, true);
        } else {
            ClearCoordinatorTimer(activeWorld, TEXT("RS_OnFarNavTimer"));
            m_farNavTimerArmed = false;
        }
    }

    const bool wantMembership = (!m_eventDrivenActive && !m_spawnedRegions.empty())
        || !m_localPlayerInPolygonVolumeKeys.empty();
    if (wantMembership != m_membershipTimerArmed) {
        if (wantMembership) {
            m_membershipTimerArmed = ArmCoordinatorTimer(activeWorld, TEXT("RS_OnMembershipTimer"), 0.5f, true);
        } else {
            ClearCoordinatorTimer(activeWorld, TEXT("RS_OnMembershipTimer"));
            m_membershipTimerArmed = false;
        }
    }

    const bool wantPatrol = NeedsPatrolTick();
    if (wantPatrol != m_patrolTimerArmed) {
        if (wantPatrol) {
            m_patrolTimerArmed = ArmCoordinatorTimer(activeWorld, TEXT("RS_OnPatrolTimer"), 0.5f, true);
        } else {
            ClearCoordinatorTimer(activeWorld, TEXT("RS_OnPatrolTimer"));
            m_patrolTimerArmed = false;
        }
    }

    const bool wantCaveRiver = !m_playersInCaveRivers.empty();
    if (wantCaveRiver != m_caveRiverTimerArmed) {
        if (wantCaveRiver) {
            m_caveRiverTimerArmed = ArmCoordinatorTimer(activeWorld, TEXT("RS_OnCaveRiverTimer"), 0.1f, true);
        } else {
            ClearCoordinatorTimer(activeWorld, TEXT("RS_OnCaveRiverTimer"));
            m_caveRiverTimerArmed = false;
        }
    }
}

void RegionBridgeRuntime::DestroyCoordinator(UWorld* expectedWorld) noexcept {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    auto* coord = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
    if (IsLiveObject(coord) && (!expectedWorld || InWorld(coord, expectedWorld))) {
        auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
        if (ksl) {
            for (const wchar_t* fn : {
                TEXT("RS_OnSyncTimer"),
                TEXT("RS_OnGroundSafetyTimer"),
                TEXT("RS_OnBannerTimer"),
                TEXT("RS_OnBannerWatchdogTimer"),
                TEXT("RS_OnFarNavTimer"),
                TEXT("RS_OnMembershipTimer"),
                TEXT("RS_OnCellEditTimer"),
                TEXT("RS_OnPatrolTimer"),
                TEXT("RS_OnCaveRiverTimer")
            }) {
                try {
                    FnCall(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_ClearTimer"))
                        .Obj(TEXT("Object"), coord).Str(TEXT("FunctionName"), fn).Invoke();
                } catch (...) {}
            }
        }
        if (auto* managedProp = CastField<FArrayProperty>(FindProp(coord->GetClassPrivate(), TEXT("ManagedObjects")))) {
            try {
                UECustom::FScriptArrayHelper helper(managedProp->ContainerPtrToValuePtr<void>(coord), managedProp);
                helper.Empty();
            } catch (...) {}
        }
        BoolFlagScope destroyScope(m_spawningInternalActor);
        try { DestroyActorSafe(m_host, coord); } catch (...) {}
    }
    if (!expectedWorld || ResolveWeak(m_coordinatorWorld) == expectedWorld || !IsLiveObject(coord)) {
        m_coordinatorWorld.Reset();
        m_coordinatorActor.Reset();
        m_syncTimerArmed = false;
        m_syncTimerExpiresAt = {};
        m_groundSafetyTimerArmed = false;
        m_farNavTimerArmed = false;
        m_membershipTimerArmed = false;
        m_patrolTimerArmed = false;
        m_caveRiverTimerArmed = false;
    }
}

void RegionBridgeRuntime::RegisterManagedObject(UWorld* world, UObject* obj) {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    if (!IsLiveObject(world) || !IsLiveObject(obj)) return;
    AActor* coord = EnsureCoordinator(world);
    if (!IsLiveObject(coord)) return;
    auto* managedProp = CastField<FArrayProperty>(FindProp(coord->GetClassPrivate(), TEXT("ManagedObjects")));
    auto* innerObjProp = managedProp ? CastField<FObjectPropertyBase>(managedProp->GetInner()) : nullptr;
    if (!managedProp || !innerObjProp || innerObjProp->GetElementSize() != sizeof(UObject*)) return;
    try {
        UECustom::FScriptArrayHelper helper(managedProp->ContainerPtrToValuePtr<void>(coord), managedProp);
        bool exists = false;
        helper.ForEachElement([&](void* elem) {
            if (!exists && elem && ReadObjPtr(innerObjProp, elem) == obj) exists = true;
        });
        if (!exists) {
            UECustom::FManagedValue val;
            helper.InitializeValue(val);
            WriteObjPtr(innerObjProp, val.GetData(), obj);
            helper.Add(val);
        }
    } catch (...) {}
}

void RegionBridgeRuntime::UnregisterManagedObject(UObject* obj) noexcept {
    if (!obj) return;
    auto* coord = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
    if (!IsLiveObject(coord)) return;
    auto* managedProp = CastField<FArrayProperty>(FindProp(coord->GetClassPrivate(), TEXT("ManagedObjects")));
    auto* innerObjProp = managedProp ? CastField<FObjectPropertyBase>(managedProp->GetInner()) : nullptr;
    if (!managedProp || !innerObjProp || innerObjProp->GetElementSize() != sizeof(UObject*)) return;
    try {
        UECustom::FScriptArrayHelper helper(managedProp->ContainerPtrToValuePtr<void>(coord), managedProp);
        std::vector<UObject*> kept;
        bool removed = false;
        helper.ForEachElement([&](void* elem) {
            if (!elem) return;
            UObject* cur = ReadObjPtr(innerObjProp, elem);
            if (cur == obj) {
                removed = true;
            } else if (IsLiveObject(cur)) {
                kept.push_back(cur);
            }
        });
        if (removed) {
            helper.Empty();
            for (UObject* k : kept) {
                UECustom::FManagedValue val;
                helper.InitializeValue(val);
                WriteObjPtr(innerObjProp, val.GetData(), k);
                helper.Add(val);
            }
        }
    } catch (...) {}
}

bool RegionBridgeRuntime::IsMainlandCellEditRelevantActor(AActor* actor) const {
    if (!actor || m_activeMainlandAttachments.empty() || actor->HasAnyFlags(RF_Transient)) return false;
    auto* mlWorld = static_cast<UWorld*>(ResolveWeak(m_mainlandWorld));
    if (!IsLiveObject(mlWorld) || !InWorld(actor, mlWorld)) return false;

    UClass* cls = actor->GetClassPrivate();
    if (!cls) return false;
    const std::string clsName = RC::to_string(cls->GetName());

    // 1. Actors inside our custom streamed mainland levels (e.g. replacement ground StaticMeshActors)
    if (UObject* outerLevel = actor->GetOuterPrivate()) {
        if (UObject* levelPkg = outerLevel->GetOuterPrivate()) {
            const std::string lowPkg = ToLowerAscii(RC::to_string(levelPkg->GetName()));
            if (m_mainlandQueued.contains(lowPkg) || lowPkg.find("rsmainland_") != std::string::npos) {
                return true;
            }
        }
    }

    // 2. Boundary actors when boundary openings are configured
    if (m_mainlandHasBoundaryOpenings && (clsName == "BP_WorldBoundary_C" || clsName == "BuildingBlockingVolume")) {
        return true;
    }

    // 3. Landscape streaming proxies when ground swaps are configured
    if (m_mainlandHasGroundSwaps && clsName.find("Landscape") != std::string::npos) {
        return true;
    }

    // 4. Exact target actors referenced in attachment.Instances / Ground / Removals
    if (!m_mainlandTargetActorPaths.empty()) {
        const std::string lowPath = ToLowerAscii(RC::to_string(actor->GetPathName()));
        if (m_mainlandTargetActorPaths.contains(lowPath)) return true;
    }

    return false;
}

void RegionBridgeRuntime::ArmMainlandCellEdits(std::chrono::milliseconds delay) {
    if (m_activeMainlandAttachments.empty()) return;
    auto* mlWorld = static_cast<UWorld*>(ResolveWeak(m_mainlandWorld));
    if (!IsLiveObject(mlWorld)) return;
    const auto due = std::chrono::steady_clock::now() + delay;
    if (!m_mainlandCellEditDirty || due < m_nextMainlandCellEditAt) {
        m_nextMainlandCellEditAt = due;
    }
    m_mainlandCellEditDirty = true;
    const float sec = std::max(0.01f, static_cast<float>(delay.count()) / 1000.0f);
    ArmCoordinatorTimer(mlWorld, TEXT("RS_OnCellEditTimer"), sec, false);
}

bool RegionBridgeRuntime::HandleCoordinatorCallback(const FName& fnName) {
    static const FName syncTimerName(TEXT("RS_OnSyncTimer"), FNAME_Add);
    static const FName groundTimerName(TEXT("RS_OnGroundSafetyTimer"), FNAME_Add);
    static const FName bannerTimerName(TEXT("RS_OnBannerTimer"), FNAME_Add);
    static const FName watchdogTimerName(TEXT("RS_OnBannerWatchdogTimer"), FNAME_Add);
    static const FName farNavTimerName(TEXT("RS_OnFarNavTimer"), FNAME_Add);
    static const FName membershipTimerName(TEXT("RS_OnMembershipTimer"), FNAME_Add);
    static const FName cellEditTimerName(TEXT("RS_OnCellEditTimer"), FNAME_Add);
    static const FName patrolTimerName(TEXT("RS_OnPatrolTimer"), FNAME_Add);
    static const FName caveRiverTimerName(TEXT("RS_OnCaveRiverTimer"), FNAME_Add);
    static const FName levelLoadedName(TEXT("RS_OnStreamedLevelLoaded"), FNAME_Add);
    static const FName levelShownName(TEXT("RS_OnStreamedLevelShown"), FNAME_Add);
    static const FName levelHiddenName(TEXT("RS_OnStreamedLevelHidden"), FNAME_Add);

    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    BoolFlagScope callbackScope(m_inCoordinatorCallback);

    UWorld* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!IsLiveObject(world)) world = static_cast<UWorld*>(ResolveWeak(m_auxRuntimeWorld));
    if (!IsLiveObject(world)) world = static_cast<UWorld*>(ResolveWeak(m_coordinatorWorld));
    if (!IsLiveObject(world)) world = FindActiveGameplayWorld(m_host);

    if (fnName == syncTimerName) {
        m_syncTimerArmed = false;
        m_syncTimerExpiresAt = {};
        const bool oneShotDue = m_oneShotResyncPending.load(std::memory_order_acquire);
        if (!oneShotDue && m_syncRetryRemaining > 0) {
            --m_syncRetryRemaining;
        }
        try {
            SyncNativeRegions();
        } catch (const std::exception& error) {
            m_oneShotResyncPending.store(false, std::memory_order_release);
            m_syncRetryRemaining = 0;
            LogWarn(std::format("Native MapRegion sync error: {}", error.what()));
        }
        world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
        if (!IsLiveObject(world)) world = FindActiveGameplayWorld(m_host);
        if (m_syncRetryRemaining > 0 && IsLiveObject(world)) {
            ArmSyncTimer(world, 0.5f);
        }
        return true;
    }

    if (fnName == groundTimerName) {
        if (IsLiveObject(world) && m_groundSafetyActive) {
            try {
                TickGroundSafety(world);
            } catch (...) {
                m_groundSafetyStates.clear();
                m_groundSafetyActive = false;
            }
        }
        if (!m_groundSafetyActive) {
            ClearCoordinatorTimer(world, TEXT("RS_OnGroundSafetyTimer"));
            m_groundSafetyTimerArmed = false;
        }
        return true;
    }

    if (fnName == bannerTimerName) {
        if (IsLiveObject(world) && !m_deferredBannerRegionKey.empty()) {
            try { ProcessDeferredBanner(world); } catch (...) { m_deferredBannerRegionKey.clear(); }
        }
        return true;
    }

    if (fnName == watchdogTimerName) {
        if (IsLiveObject(world) && m_bannerWatchdogActive) {
            try { TickBannerDismissWatchdog(world); } catch (...) { m_bannerWatchdogActive = false; }
        }
        return true;
    }

    if (fnName == farNavTimerName) {
        if (IsLiveObject(world) && NeedsFarNavTick()) {
            try { SyncFarNavForWorld(world); } catch (...) {}
        }
        SyncPeriodicTimers(world);
        return true;
    }

    if (fnName == membershipTimerName) {
        const bool needCheck = (!m_eventDrivenActive && !m_spawnedRegions.empty())
            || !m_localPlayerInPolygonVolumeKeys.empty();
        if (IsLiveObject(world) && needCheck) {
            try {
                if (auto* localPlayer = FindLocalPlayerActor(m_host, world)) {
                    SyncPlayerRegionMembership(world, localPlayer, true, false);
                }
            } catch (...) {}
        }
        SyncPeriodicTimers(world);
        return true;
    }

    if (fnName == cellEditTimerName) {
        m_mainlandCellEditDirty = false;
        if (IsLiveObject(world)) {
            try { TickMainlandCellEdits(world); } catch (...) { m_mainlandPendingStreamLoad = false; }
            if (m_mainlandPendingStreamLoad) {
                ArmCoordinatorTimer(world, TEXT("RS_OnCellEditTimer"), 0.75f, false);
            }
        }
        return true;
    }

    if (fnName == patrolTimerName) {
        if (IsLiveObject(world) && NeedsPatrolTick()) {
            try { TickPatrols(world); } catch (...) {}
        }
        SyncPeriodicTimers(world);
        return true;
    }

    if (fnName == caveRiverTimerName) {
        if (IsLiveObject(world) && !m_playersInCaveRivers.empty()) {
            try { TickCaveRivers(world); } catch (...) {}
        }
        SyncPeriodicTimers(world);
        return true;
    }

    if (fnName == levelLoadedName || fnName == levelShownName || fnName == levelHiddenName) {
        if (IsLiveObject(world)) {
            if (fnName == levelShownName) {
                try { RefreshStreamedSublevelNav(world); } catch (...) {}
                try { SyncWorldBuilderMarkers(world); } catch (...) {}
            }
            if (!m_activeMainlandAttachments.empty()) {
                ArmMainlandCellEdits(std::chrono::milliseconds(25));
            }
        }
        return true;
    }

    return false;
}

AActor* RegionBridgeRuntime::SpawnBridgeVolume(
    UWorld* world,
    const FVector& center,
    const FRotator& rotation,
    const FVector& halfExtent,
    const std::string& regionKey)
{
    if (!IsLiveObject(world)) return nullptr;
    auto* volumeClass = ResolveClassByPathOrName(m_host, RegionBridgeVolumeClassPath);
    if (!volumeClass) volumeClass = LoadClassBlockingSafe(m_host, RegionBridgeVolumeClassPath);
    if (!volumeClass) return nullptr;

    struct InternalSpawnScope {
        bool& Flag;
        bool Prev;
        explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~InternalSpawnScope() { Flag = Prev; }
    } spawnScope(m_spawningInternalActor);

    AActor* bridgeVolume = SpawnActorSafe(m_host, world, volumeClass, center, rotation, [&](AActor* vol) {
        vol->SetFlags(RF_Transient);
        SetBoolProp(vol, TEXT("bSkipSpudStore"), true);
        try {
            FnCall(m_host, vol, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke();
        } catch (...) {}
        try {
            FnCall(m_host, vol, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), true).Invoke();
        } catch (...) {}
        SetStrProp(vol, TEXT("RegionKey"), regionKey);
        if (auto* box = GetObjectProp(vol, TEXT("CollisionComponent")); IsLiveObject(box)) {
            try {
                FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
            } catch (...) {}
            try {
                FnCall(m_host, box, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionEnabled")).UInt8(TEXT("NewType"), CollisionQueryOnly).Invoke();
                FnCall(m_host, box, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionResponseToAllChannels")).UInt8(TEXT("NewResponse"), CollisionResponseOverlap).Invoke();
                FnCall(m_host, box, TEXT("/Script/Engine.PrimitiveComponent:SetGenerateOverlapEvents")).Bool(TEXT("bInGenerateOverlapEvents"), true).Invoke();
            } catch (...) {}
            FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                .Vector(TEXT("InBoxExtent"), halfExtent)
                .Bool(TEXT("bUpdateOverlaps"), false)
                .Invoke();
        }
    });
    if (IsLiveObject(bridgeVolume)) {
        if (auto* box = GetObjectProp(bridgeVolume, TEXT("CollisionComponent")); IsLiveObject(box)) {
            FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                .Vector(TEXT("InBoxExtent"), halfExtent)
                .Bool(TEXT("bUpdateOverlaps"), true)
                .Invoke();
        }
    }
    return bridgeVolume;
}

void RegionBridgeRuntime::InstallLifecycleHooks() {
    Hook::FCallbackOptions teardownOpts{};
    teardownOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    teardownOpts.HookName = TEXT("RegionBridgeWorldTeardown");
    if (m_worldTeardownId == Hook::ERROR_ID) {
        m_worldTeardownId = Hook::RegisterInitGameStatePreCallback(
            [this](Hook::TCallbackIterationData<void>&, AGameModeBase*) {
                ResetWorldState();
            },
            teardownOpts);
    }

    Hook::FCallbackOptions initPostOpts{};
    initPostOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    initPostOpts.HookName = TEXT("RegionBridgeWorldInitPost");
    if (m_worldInitPostId == Hook::ERROR_ID) {
        m_worldInitPostId = Hook::RegisterInitGameStatePostCallback(
            [this](Hook::TCallbackIterationData<void>&, AGameModeBase*) {
                // Defer spawning the coordinator actor until LoadMapPost / BeginPlay so we never
                // spawn actors or queue streaming levels while UEngine::LoadMap is mid-init.
                m_oneShotResyncPending.store(true, std::memory_order_release);
            },
            initPostOpts);
    }

    Hook::FCallbackOptions loadMapOpts{};
    loadMapOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    loadMapOpts.HookName = TEXT("RegionBridgeLoadMapPost");
    if (m_loadMapPostId == Hook::ERROR_ID) {
        m_loadMapPostId = Hook::RegisterLoadMapPostCallback(
            [this](Hook::TCallbackIterationData<bool>&, UEngine*, FWorldContext&, FURL, UPendingNetGame*, FString&) {
                BoolFlagScope dispatchGuard(m_inInternalDispatch);
                m_oneShotResyncPending.store(true, std::memory_order_release);
                if (auto* w = FindActiveGameplayWorld(m_host); IsLiveObject(w)) {
                    ArmSyncTimer(w, 0.05f);
                }
            },
            loadMapOpts);
    }

    Hook::FCallbackOptions beginPlayOpts{};
    beginPlayOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    beginPlayOpts.HookName = TEXT("RegionBridgeActorBeginPlay");
    if (m_actorBeginPlayPostId == Hook::ERROR_ID) {
        m_actorBeginPlayPostId = Hook::RegisterBeginPlayPostCallback(
            [this](Hook::TCallbackIterationData<void>&, AActor* actor) {
                OnActorBeginPlay(actor);
            },
            beginPlayOpts);
    }

    Hook::FCallbackOptions endPlayOpts{};
    endPlayOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    endPlayOpts.HookName = TEXT("RegionBridgeActorEndPlay");
    if (m_actorEndPlayPreId == Hook::ERROR_ID) {
        m_actorEndPlayPreId = Hook::RegisterEndPlayPreCallback(
            [this](auto&, AActor* actor, auto) {
                OnActorEndPlay(actor);
            },
            endPlayOpts);
    }

    Hook::FCallbackOptions revealGuardOpts{};
    revealGuardOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    revealGuardOpts.HookName = TEXT("RegionBridgeRevealGuard");
    if (m_processEventPreId == Hook::ERROR_ID) {
        m_processEventPreId = Hook::RegisterProcessEventPreCallback(
            [this](Hook::TCallbackIterationData<void>&, UObject* object, UFunction* function, void* params) {
                if (!object || !function || !params) return;
                static const FName clientOnRegionRevealedName(TEXT("Client_OnRegionRevealed"), FNAME_Add);
                if (function->GetFName() != clientOnRegionRevealedName) return;

                auto* regParam = CastField<FObjectPropertyBase>(FindProp(function, TEXT("RevealedRegion")));
                auto* reParam = CastField<FBoolProperty>(FindProp(function, TEXT("bIsReReveal")));
                if (!regParam || !reParam || regParam->GetSize() != sizeof(UObject*)) return;

                UObject* revealedRegion = ReadObjPtr(regParam, params);
                if (!IsLiveObject(revealedRegion)) return;

                auto* regionIdProp = CastField<FByteProperty>(FindProp(revealedRegion->GetClassPrivate(), TEXT("RegionID")));
                if (!regionIdProp) return;
                const uint8_t regionId = regionIdProp->GetPropertyValue(regionIdProp->ContainerPtrToValuePtr<void>(revealedRegion));
                const bool isReReveal = reParam->GetPropertyValueInContainer(params);

                // Only guard the local player's fog component so remote clients on a listen server are unaffected.
                bool isLocal = m_dispatchingCustomBanner;
                if (!isLocal) {
                    BoolFlagScope dispatchGuard(m_inInternalDispatch);
                    try {
                        FnCall ownerCall(m_host, object, TEXT("/Script/Engine.ActorComponent:GetOwner"));
                        ownerCall.Invoke();
                        if (auto* owner = ownerCall.RetObj(); IsLiveObject(owner)) {
                            if (auto* isLocalFn = owner->GetFunctionByNameInChain(TEXT("IsLocalPlayerController"))) {
                                FnCall lc(owner, isLocalFn);
                                lc.Invoke();
                                isLocal = lc.RetBool();
                            }
                        }
                    } catch (...) { return; }
                }
                if (!isLocal) return;

                // Vanilla URevealedMapFogComponent::UpdateRegion nulls CurrentMapRegion if FindCurrentRegion
                // briefly misses on a single frame or while World Partition cells refresh, then re-fires
                // Client_OnRegionRevealed(SameRegion, bIsReReveal=true) after ReRevealWaitDuration (30s)
                // even while standing completely idle. Suppress duplicate re-reveals for the same RegionID
                // when the player has not entered any other region in between.
                if (isReReveal && !m_dispatchingCustomBanner
                    && m_hasLastRevealedRegion && m_lastRevealedRegionId == regionId) {
                    WriteObjPtr(regParam, params, nullptr);
                    LogVerbose(std::format("Suppressed idle duplicate region re-reveal (RegionID={}).", static_cast<int>(regionId)));
                    return;
                }

                m_hasLastRevealedRegion = true;
                m_lastRevealedRegionId = regionId;
            },
            revealGuardOpts);
    }

    Hook::FCallbackOptions eventOpts{};
    eventOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    eventOpts.HookName = TEXT("RegionBridgeEvents");
    if (m_processEventId == Hook::ERROR_ID) {
        m_processEventId = Hook::RegisterProcessEventPostCallback(
            [this](Hook::TCallbackIterationData<void>&, UObject* object, UFunction* function, void* params) {
                if (!object || !function) return;
                if (m_inInternalDispatch || m_spawningInternalActor || m_inCoordinatorCallback) return;

                const FName fnName = function->GetFName();

                if (auto* coord = ResolveWeak(m_coordinatorActor); coord && object == coord) {
                    HandleCoordinatorCallback(fnName);
                    return;
                }

                if (!m_syncTimerArmed && m_oneShotResyncPending.load(std::memory_order_relaxed)) {
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= m_nextSyncArmAttemptAt) {
                        m_nextSyncArmAttemptAt = now + std::chrono::milliseconds(250);
                        BoolFlagScope dispatchGuard(m_inInternalDispatch);
                        if (auto* w = FindActiveGameplayWorld(m_host); IsLiveObject(w)) {
                            ArmSyncTimer(w, 0.05f);
                        }
                    }
                }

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
                    BoolFlagScope dispatchGuard(m_inInternalDispatch);
                    try {
                        auto* world = object->GetWorld();
                        if (IsGameplayWorld(world)) {
                            EnsureWorldAreasLoaded(world);
                            AActor* pawnActor = nullptr;
                            static auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
                            if (playerClass && object->IsA(playerClass)) {
                                pawnActor = static_cast<AActor*>(object);
                            } else if (auto* p = GetObjectProp(object, TEXT("Pawn")); IsLiveObject(p) && p->IsA<AActor>()) {
                                if (!playerClass || p->IsA(playerClass)) pawnActor = static_cast<AActor*>(p);
                            } else if (auto* lp = FindLocalPlayerActor(m_host, world); IsLiveObject(lp)) {
                                pawnActor = lp;
                            }
                            if (IsLiveObject(pawnActor)) {
                                const auto loc = GetActorLocationSafe(m_host, pawnActor);
                                if (const auto* reg = FindRegisteredAreaForLocation(loc)) {
                                    if (reg->GroundSafetyEnabled) {
                                        ArmPlayerGroundSafety(world, pawnActor, loc);
                                    }
                                }
                            }
                            m_oneShotResyncPending.store(true, std::memory_order_release);
                            ArmSyncTimer(world, 0.05f);
                        }
                    } catch (...) {}
                    return;
                }

                static const FName constructName(TEXT("Construct"), FNAME_Add);
                static const FName onInitializedName(TEXT("OnInitialized"), FNAME_Add);
                static const FName initMapName(TEXT("InitMap"), FNAME_Add);
                static const FName addMapBackgroundName(TEXT("AddMapBackground"), FNAME_Add);
                static const FName addMapFogName(TEXT("AddMapFog"), FNAME_Add);
                static const FName resetMapName(TEXT("ResetMap"), FNAME_Add);
                static const FName updateMaterialName(TEXT("UpdateMaterial"), FNAME_Add);
                if ((!m_spawnedMapLayers.empty() || m_mainlandFogActive)
                    && (fnName == constructName || fnName == onInitializedName || fnName == initMapName
                        || fnName == addMapBackgroundName || fnName == addMapFogName
                        || fnName == resetMapName || fnName == updateMaterialName)) {
                    static bool s_inMapLayerRefresh = false;
                    if (!s_inMapLayerRefresh && IsLiveObject(object)) {
                        BoolFlagScope dispatchGuard(m_inInternalDispatch);
                        UWorld* mapWorld = static_cast<UWorld*>(ResolveWeak(m_mapLayersWorld));
                        if (!IsLiveObject(mapWorld)) mapWorld = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
                        if (IsLiveObject(mapWorld) && InWorld(object, mapWorld)) {
                            auto* mapPanCls = ResolveClassByPathOrName(m_host, MapPanWidgetClassPath, TEXT("MapPanWidget"));
                            auto* domBgCls = ResolveClassByPathOrName(m_host, DominionMapBackgroundClassPath, TEXT("DominionMapBackground"));
                            auto* minimapCls = ResolveClassByPathOrName(m_host, DominionMinimapBpClassPath, TEXT("WBP_DominionMinimap_C"));
                            auto* fogWidgetCls = ResolveClassByPathOrName(m_host, DominionMinimapFogBpClassPath, TEXT("WBP_Dominion_MinimapInternalFog_C"));
                            if ((mapPanCls && object->IsA(mapPanCls))
                                || (domBgCls && object->IsA(domBgCls))
                                || (minimapCls && object->IsA(minimapCls))
                                || (fogWidgetCls && object->IsA(fogWidgetCls))) {
                                BoolFlagScope guard(s_inMapLayerRefresh);
                                if (!m_spawnedMapLayers.empty()) {
                                    try { RefreshMapLayerPresentation(mapWorld); } catch (...) {}
                                }
                                if (m_mainlandFogActive || !m_spawnedMapLayers.empty()) {
                                    try { RefreshFogPresentation(mapWorld); } catch (...) {}
                                }
                            }
                        }
                    }
                }

                if (fnName == receiveBeginPlayName) {
                    if (!m_spawnedRegions.empty()) {
                        BoolFlagScope dispatchGuard(m_inInternalDispatch);
                        static auto* visClass = [&]() -> UClass* {
                            if (auto* base = ResolveClassByPathOrName(m_host, UtilitySpellVisualizerClassPath, TEXT("UtilitySpellPlacementVisualizer"))) return base;
                            return ResolveClassByPathOrName(m_host, BuildStructureVisualizerClassPath, TEXT("SpellPlacementVisualizer_BuildStructure"));
                        }();
                        if (visClass && object->IsA(visClass)) {
                            if (auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld)); IsLiveObject(world)) {
                                try { EnrollRegionsInUtilityMagic(world, object); } catch (...) {}
                            }
                        }
                    }
                    return;
                }

                if (fnName == spawnSpellVisName) {
                    if (!m_spawnedRegions.empty()) {
                        BoolFlagScope dispatchGuard(m_inInternalDispatch);
                        static auto* spellCompClass = ResolveClassByPathOrName(m_host, SpellcastingComponentClassPath, TEXT("SpellcastingComponent"));
                        if (spellCompClass && object->IsA(spellCompClass)) {
                            if (auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld)); IsLiveObject(world)) {
                                try { EnrollRegionsInUtilityMagic(world); } catch (...) {}
                            }
                        }
                    }
                    return;
                }

                if (!m_applyingGroundSafety && (fnName == k2TeleportToName || fnName == k2SetActorLocName
                    || fnName == k2SetActorLocRotName || fnName == teleportCompleteVfxName)) {
                    BoolFlagScope dispatchGuard(m_inInternalDispatch);
                    static auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
                    if (!playerClass || !IsLiveObject(object) || !object->IsA(playerClass)) return;
                    UWorld* world = object->GetWorld();
                    if (!IsGameplayWorld(world)) {
                        world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
                        if (!IsLiveObject(world)) world = static_cast<UWorld*>(ResolveWeak(m_auxRuntimeWorld));
                    }
                    if (!IsLiveObject(world) || !InWorld(object, world)) return;
                    bool isLocal = false;
                    try {
                        FnCall localCall(m_host, object, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                        localCall.Invoke();
                        isLocal = localCall.RetBool();
                    } catch (...) {}
                    try {
                        auto* playerActor = static_cast<AActor*>(object);
                        EnsureWorldAreasLoaded(world);
                        const auto loc = GetActorLocationSafe(m_host, playerActor);
                        if (std::isfinite(loc.X()) && std::isfinite(loc.Y()) && std::isfinite(loc.Z())) {
                            const auto weak = MakeWeak(playerActor);
                            bool bigJump = (fnName == k2TeleportToName || fnName == teleportCompleteVfxName);
                            if (weak.Index >= 0) {
                                auto prevIt = m_lastObservedPlayerLocs.find(weak.Index);
                                if (prevIt == m_lastObservedPlayerLocs.end()) {
                                    bigJump = true;
                                } else {
                                    const double dx = loc.X() - prevIt->second.X();
                                    const double dy = loc.Y() - prevIt->second.Y();
                                    const double dz = loc.Z() - prevIt->second.Z();
                                    if (dx * dx + dy * dy + dz * dz >= 1200.0 * 1200.0) bigJump = true;
                                }
                                m_lastObservedPlayerLocs[weak.Index] = loc;
                            }
                            if (bigJump && (isLocal || WorldHasAuthority(m_host, world))) {
                                if (const auto* reg = FindRegisteredAreaForLocation(loc)) {
                                    if (reg->GroundSafetyEnabled) {
                                        ArmPlayerGroundSafety(world, playerActor, loc);
                                    }
                                }
                            }
                        }
                        if (!m_spawnedRegions.empty()) {
                            SyncPlayerRegionMembership(world, playerActor, isLocal, false);
                        }
                        RefreshDynamicZoneOverlapsForActor(world, playerActor, isLocal);
                    } catch (...) {}
                    return;
                }

                if (fnName != regionEnteredName && fnName != regionExitedName) return;
                if (!params || function->GetParmsSize() != sizeof(UObject*)) return;

                BoolFlagScope dispatchGuard(m_inInternalDispatch);

                auto* overlapping = *static_cast<UObject**>(params);
                if (!IsLiveObject(overlapping) || !overlapping->IsA<AActor>()) return;

                bool isLocalPlayer = false;
                try {
                    static auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
                    if (!playerClass || !overlapping->IsA(playerClass)) return;
                    FnCall localCall(m_host, overlapping, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                    localCall.Invoke();
                    isLocalPlayer = localCall.RetBool();
                } catch (...) { return; }

                UWorld* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
                if (!IsLiveObject(world)) world = static_cast<UWorld*>(ResolveWeak(m_auxRuntimeWorld));
                if (!IsLiveObject(world)) return;

                const bool entered = (fnName == regionEnteredName);
                if (HandleDynamicVolumeOverlap(world, object, static_cast<AActor*>(overlapping), isLocalPlayer, entered)) {
                    return;
                }

                if (!m_eventDrivenActive || m_spawnedRegions.empty()) return;

                for (auto& entry : m_spawnedRegions) {
                    if (ResolveWeak(entry.BridgeVolume) != object) continue;
                    if (entered) {
                        try {
                            if (isLocalPlayer && entry.Polygon.size() >= 3) {
                                m_localPlayerInPolygonVolumeKeys.insert(entry.Key);
                                SyncPeriodicTimers(world);
                            }
                            const auto loc = GetActorLocationSafe(m_host, static_cast<AActor*>(overlapping));
                            if (entry.Polygon.size() >= 3 && !PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon)) {
                                return;
                            }
                            if (entry.EnableFarSystems) {
                                SyncFarNavForWorld(world);
                            }
                            const bool needGroundSafety = entry.EnableFarSystems
                                && entry.Bridge.GroundSafetyEnabled
                                && (entry.IsFar || !m_activeMainlandAttachments.empty());
                            if (isLocalPlayer) {
                                HandleRegionEntered(world, entry, loc, false);
                                if (needGroundSafety) {
                                    ArmPlayerGroundSafety(world, static_cast<AActor*>(overlapping), loc);
                                }
                            } else if (needGroundSafety && WorldHasAuthority(m_host, world)) {
                                ArmPlayerGroundSafety(world, static_cast<AActor*>(overlapping), loc);
                            }
                        } catch (...) {}
                    } else {
                        // Guard against spurious Unreal EndOverlap refreshes (collision/equipment/streaming)
                        // while the player is still physically standing inside the region's bounds.
                        bool stillInsideBox = false;
                        bool stillInsideBounds = false;
                        try {
                            const auto loc = GetActorLocationSafe(m_host, static_cast<AActor*>(overlapping));
                            if (std::isfinite(loc.X()) && std::isfinite(loc.Y()) && std::isfinite(loc.Z())) {
                                stillInsideBox = loc.X() >= entry.MinX && loc.X() <= entry.MaxX
                                    && loc.Y() >= entry.MinY && loc.Y() <= entry.MaxY
                                    && loc.Z() >= entry.MinZ && loc.Z() <= entry.MaxZ;
                                stillInsideBounds = stillInsideBox && (entry.Polygon.size() < 3
                                    || PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon));
                            }
                        } catch (...) {}
                        if (isLocalPlayer && !stillInsideBox) {
                            m_localPlayerInPolygonVolumeKeys.erase(entry.Key);
                            SyncPeriodicTimers(world);
                        }
                        if (stillInsideBounds) {
                            return;
                        }
                        if (isLocalPlayer) {
                            HandleRegionExited(world, entry);
                        }
                        if (entry.EnableFarSystems) {
                            try { SyncFarNavForWorld(world); } catch (...) {}
                        }
                    }
                    break;
                }
            },
            eventOpts);
    }
}

void RegionBridgeRuntime::DestroySpawnedRegions(UWorld* expectedWorld) {
    struct InternalDestroyScope {
        bool& Flag;
        bool Prev;
        explicit InternalDestroyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~InternalDestroyScope() { Flag = Prev; }
    } destroyScope(m_spawningInternalActor);

    UObject* navSys = nullptr;
    if (UWorld* navWorld = expectedWorld ? expectedWorld : static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
        IsLiveObject(navWorld)) {
        if (auto* navSysClass = ResolveClassByPathOrName(m_host, NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"))) {
            if (auto* navSysCdo = navSysClass->GetClassDefaultObject().Get()) {
                try {
                    FnCall getNav(m_host, navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
                    getNav.Obj(TEXT("WorldContextObject"), navWorld);
                    getNav.Invoke();
                    navSys = getNav.RetObj();
                } catch (...) {}
            }
        }
    }

    auto destroyWeakActor = [&](const WeakRef& ref, bool unregInvoker = false) {
        if (auto* obj = ResolveWeak(ref); IsLiveObject(obj) && obj->IsA<AActor>()) {
            if (!expectedWorld || InWorld(obj, expectedWorld)) {
                if (unregInvoker && IsLiveObject(navSys)) {
                    try {
                        FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:UnregisterNavigationInvoker"))
                            .Obj(TEXT("Invoker"), obj)
                            .Invoke();
                    } catch (...) {}
                }
                try { DestroyActorSafe(m_host, static_cast<AActor*>(obj)); } catch (...) {}
            }
        }
    };

    auto* subsystem = ResolveWeak(m_syncedSubsystem);
    for (const auto& entry : m_spawnedRegions) {
        for (const auto& anchorRef : entry.InvokerAnchors) {
            destroyWeakActor(anchorRef, true);
        }
        destroyWeakActor(entry.NavVolume, false);
        destroyWeakActor(entry.BuildingBlockerVolume, false);
        destroyWeakActor(entry.BridgeVolume, false);

        auto* obj = ResolveWeak(entry.Actor);
        if (!IsLiveObject(obj) || !obj->IsA<AActor>()) continue;
        if (expectedWorld && !InWorld(obj, expectedWorld)) continue;
        if (entry.SelfInvokerRegistered && IsLiveObject(navSys)) {
            try {
                FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:UnregisterNavigationInvoker"))
                    .Obj(TEXT("Invoker"), obj)
                    .Invoke();
            } catch (...) {}
        }
        RemoveFromMapRegionsSet(subsystem, obj);
        try { DestroyActorSafe(m_host, static_cast<AActor*>(obj)); } catch (...) {}
    }
    m_spawnedRegions.clear();
}

void RegionBridgeRuntime::ArmBannerDismissWatchdog() {
    m_bannerWatchdogActive = true;
    m_bannerWatchdogAt = std::chrono::steady_clock::now() + BannerDismissWatchdogDelay;
    const float delaySec = static_cast<float>(std::chrono::duration<double>(BannerDismissWatchdogDelay).count());
    ArmCoordinatorTimer(nullptr, TEXT("RS_OnBannerWatchdogTimer"), delaySec, false);
}

void RegionBridgeRuntime::TickBannerDismissWatchdog(UWorld* world) {
    m_bannerWatchdogActive = false;
    if (!world) return;

    auto* queueCls = ResolveClassByPathOrName(m_host, NotificationQueueClassPath, TEXT("NotificationQueue"));
    auto* unlockDataCls = ResolveClassByPathOrName(m_host, PrimaryUnlockNotificationDataClassPath, TEXT("PrimaryUnlockNotificationData"));
    if (!queueCls || !unlockDataCls) return;

    auto* onDisplayProp = CastField<FArrayProperty>(FindProp(queueCls, TEXT("NotificationWidgetsOnDisplay")));
    auto* elemStructProp = onDisplayProp ? CastField<FStructProperty>(onDisplayProp->GetInner()) : nullptr;
    auto* elemStruct = elemStructProp ? elemStructProp->GetStruct().Get() : nullptr;
    auto* widgetField = elemStruct ? CastField<FObjectPropertyBase>(FindProp(elemStruct, TEXT("NotificationWidget"))) : nullptr;
    auto* dataField = elemStruct ? CastField<FObjectPropertyBase>(FindProp(elemStruct, TEXT("NotificationData"))) : nullptr;
    if (!onDisplayProp || !widgetField) return;

    size_t dismissedCount = 0;
    for (auto* queue : HostGetObjectsOfClass(m_host, queueCls)) {
        if (!IsLiveObject(queue) || !InWorld(queue, world)) continue;
        std::vector<UObject*> stuckWidgets;
        try {
            UECustom::FScriptArrayHelper helper(onDisplayProp->ContainerPtrToValuePtr<void>(queue), onDisplayProp);
            helper.ForEachElement([&](void* elem) {
                if (!elem) return;
                UObject* widget = ReadObjPtr(widgetField, elem);
                if (!IsLiveObject(widget)) return;
                UObject* data = dataField ? ReadObjPtr(dataField, elem) : nullptr;
                if (!IsLiveObject(data)) {
                    data = GetObjectProp(widget, TEXT("NotificationData"));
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
                    FnCall(widget, hideFn).Invoke();
                }
            } catch (...) {}
            InvokeObjectParamFunction(queue, TEXT("RemoveWidgetFromQueue"), TEXT("Widget"), widget);
            try {
                if (auto* visFn = widget->GetFunctionByNameInChain(TEXT("SetVisibility"))) {
                    FnCall call(widget, visFn);
                    call.UInt8(TEXT("InVisibility"), SlateVisibilityCollapsed);
                    call.Invoke();
                }
            } catch (...) {}
            ++dismissedCount;
        }
    }

    if (dismissedCount > 0) {
        LogVerbose(std::format("Banner watchdog dismissed {} stalled Region Discovered notification(s).", dismissedCount));
    }
}

std::string ReadCharacterGuidFromController(const RuneSchemaHostApi* host, UObject* controller) {
    if (!IsLiveObject(controller)) return {};
    try {
        FnCall guidCall(host, controller, TEXT("/Script/Dominion.DominionPlayerControllerBase:GetCharacterGuid"));
        guidCall.Invoke();
        FProperty* retProp = nullptr;
        void* retPtr = guidCall.RawReturn(retProp);
        if (!retPtr || !retProp || retProp->GetElementSize() != 16) return {};
        uint32_t lanes[4]{};
        std::memcpy(lanes, retPtr, sizeof(lanes));
        if (!(lanes[0] | lanes[1] | lanes[2] | lanes[3])) return {};
        return std::format("{:08X}{:08X}{:08X}{:08X}", lanes[0], lanes[1], lanes[2], lanes[3]);
    } catch (...) {
        return {};
    }
}

std::string FindLocalCharacterGuid(const RuneSchemaHostApi* host, UWorld* world, UObject* primaryFog) {
    if (IsLiveObject(primaryFog)) {
        try {
            FnCall ownerCall(host, primaryFog, TEXT("/Script/Engine.ActorComponent:GetOwner"));
            ownerCall.Invoke();
            if (auto guid = ReadCharacterGuidFromController(host, ownerCall.RetObj()); !guid.empty()) return guid;
        } catch (...) {}
    }
    if (auto* player = FindLocalPlayerActor(host, world)) {
        try {
            FnCall ctrlCall(host, player, TEXT("/Script/Engine.Pawn:GetController"));
            ctrlCall.Invoke();
            if (auto guid = ReadCharacterGuidFromController(host, ctrlCall.RetObj()); !guid.empty()) return guid;
        } catch (...) {}
    }
    return {};
}

bool ReadRegionBitmapBit(UObject* primaryFog, uint8_t regionId) {
    // Bit 0 is reserved for RegionBridge's GPU Fog-of-War undiscovered mask bucket.
    if (!IsLiveObject(primaryFog) || regionId == 0 || regionId >= 32) return false;
    auto* bitmapProp = CastField<FUInt32Property>(FindProp(primaryFog->GetClassPrivate(), TEXT("RevealedMapRegionsBitmap")));
    if (!bitmapProp) return false;
    const auto* bitmapPtr = bitmapProp->ContainerPtrToValuePtr<uint32_t>(primaryFog);
    return bitmapPtr && ((*bitmapPtr & (1u << regionId)) != 0);
}

void SetRegionBitmapBit(UObject* primaryFog, uint8_t regionId) {
    // Never set bit 0 so RegionId 0 in dynamic Region Texture masks always evaluates as fogged.
    if (!IsLiveObject(primaryFog) || regionId == 0 || regionId >= 32) return;
    auto* bitmapProp = CastField<FUInt32Property>(FindProp(primaryFog->GetClassPrivate(), TEXT("RevealedMapRegionsBitmap")));
    if (!bitmapProp) return;
    if (auto* bitmapPtr = bitmapProp->ContainerPtrToValuePtr<uint32_t>(primaryFog)) {
        *bitmapPtr |= (1u << regionId);
    }
}

void RegionBridgeRuntime::EnsureDiscoveredRegionsLoaded(UWorld* world, UObject* primaryFog) {
    const auto guid = FindLocalCharacterGuid(m_host, world, primaryFog);
    if (guid.empty() || guid == m_discoveredCharacterGuid) return;
    m_discoveredCharacterGuid = guid;
    m_discoveredRegions = PS::RegionDiscoveryStore::LoadLive(guid);
    bool anyNewlyMarked = false;
    for (auto& region : m_spawnedRegions) {
        const auto normKey = PS::RegionDiscoveryStore::NormalizeKey(region.Key);
        if (m_discoveredRegions.contains(normKey) || ReadRegionBitmapBit(primaryFog, region.RegionId)) {
            if (!region.Discovered) {
                region.Discovered = true;
                anyNewlyMarked = true;
            }
            m_discoveredRegions.insert(normKey);
        }
    }
    LogVerbose(std::format("Loaded {} discovered custom region(s) for character {}.", m_discoveredRegions.size(), guid));
    if (anyNewlyMarked && IsLiveObject(world) && (m_mainlandFogActive || !m_spawnedMapLayers.empty())) {
        try { SyncFogOfWar(world); } catch (...) {}
    }
}

bool RegionBridgeRuntime::IsRegionDiscovered(UWorld* world, UObject* primaryFog, SpawnedRegion& entry) {
    EnsureDiscoveredRegionsLoaded(world, primaryFog);
    if (entry.Discovered) return true;
    const auto normKey = PS::RegionDiscoveryStore::NormalizeKey(entry.Key);
    if (m_discoveredRegions.contains(normKey)) {
        entry.Discovered = true;
        return true;
    }
    if (ReadRegionBitmapBit(primaryFog, entry.RegionId)) {
        entry.Discovered = true;
        if (m_discoveredRegions.insert(normKey).second && !m_discoveredCharacterGuid.empty()) {
            PS::RegionDiscoveryStore::SaveLive(m_discoveredCharacterGuid, m_discoveredRegions);
        }
        return true;
    }
    return false;
}

void RegionBridgeRuntime::MarkRegionDiscovered(UWorld* world, UObject* primaryFog, SpawnedRegion& entry) {
    EnsureDiscoveredRegionsLoaded(world, primaryFog);
    const bool wasDiscovered = entry.Discovered;
    entry.Discovered = true;
    SetRegionBitmapBit(primaryFog, entry.RegionId);
    const auto normKey = PS::RegionDiscoveryStore::NormalizeKey(entry.Key);
    if (!normKey.empty()) {
        const bool inserted = m_discoveredRegions.insert(normKey).second;
        if (inserted && !m_discoveredCharacterGuid.empty()) {
            PS::RegionDiscoveryStore::SaveLive(m_discoveredCharacterGuid, m_discoveredRegions);
        }
    }
    if (!wasDiscovered && IsLiveObject(world)) {
        try { SyncFogOfWar(world); } catch (...) {}
    }
}

void RegionBridgeRuntime::DispatchRegionBanner(UWorld* world, SpawnedRegion& entry) {
    if (!world || !entry.ShowBanner) return;
    auto* regionActor = ResolveWeak(entry.Actor);
    if (!IsLiveObject(regionActor)) return;

    auto* fogClass = ResolveClassByPathOrName(m_host, RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
    const auto fogComponents = fogClass ? HostGetObjectsOfClass(m_host, fogClass) : std::vector<UObject*>{};
    auto [mapUIAPI, primaryFog] = FindLocalMapUIAndFog(m_host, world, fogComponents);
    if (!primaryFog) return;

    const auto now = std::chrono::steady_clock::now();
    const bool cooldownReady = !entry.HasShownBanner
        || (entry.BannerOnEveryEntry
            && std::chrono::duration<double>(now - entry.ExitedAt).count() >= entry.BannerCooldownSeconds);
    if (!cooldownReady) return;

    const bool alreadyDiscovered = IsRegionDiscovered(world, primaryFog, entry);
    const bool isReReveal = alreadyDiscovered;
    struct DispatchScope {
        bool& Flag;
        explicit DispatchScope(bool& flag) : Flag(flag) { Flag = true; }
        ~DispatchScope() { Flag = false; }
    } dispatchGuard(m_dispatchingCustomBanner);
    if (InvokeRegionRevealed(primaryFog, regionActor, isReReveal)) {
        entry.HasShownBanner = true;
        if (!alreadyDiscovered) {
            MarkRegionDiscovered(world, primaryFog, entry);
        }
        ArmBannerDismissWatchdog();
        LogVerbose(std::format("Banner displayed for '{}' ('{}') ({}).",
            entry.Key, entry.Title, isReReveal ? "re-entry" : "discover"));
    }
}

void RegionBridgeRuntime::ProcessDeferredBanner(UWorld* world) {
    if (!world || m_deferredBannerRegionKey.empty()) {
        m_deferredBannerRegionKey.clear();
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const bool anyHolding = std::any_of(m_groundSafetyStates.begin(), m_groundSafetyStates.end(),
        [](const auto& s) { return s.Holding; });
    if ((IsWorldFading(m_host, world) || anyHolding) && now < m_deferredBannerDeadline) {
        m_deferredBannerAt = now + DeferredBannerRetryInterval;
        const float retrySec = static_cast<float>(std::chrono::duration<double>(DeferredBannerRetryInterval).count());
        ArmCoordinatorTimer(world, TEXT("RS_OnBannerTimer"), retrySec, false);
        return;
    }
    const auto targetKey = std::move(m_deferredBannerRegionKey);
    m_deferredBannerRegionKey.clear();
    const auto playerLoc = FindLocalPlayerLocation(m_host, world);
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

void RegionBridgeRuntime::HandleRegionEntered(UWorld* world, SpawnedRegion& entry, const FVector& playerLoc, bool deferBanner) {
    if (!world || entry.PlayerWasInsideBounds) return;
    entry.PlayerWasInsideBounds = true;

    auto* regionActor = ResolveWeak(entry.Actor);
    if (!IsLiveObject(regionActor)) return;

    auto* fogClass = ResolveClassByPathOrName(m_host, RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
    auto* currentRegionProp = fogClass ? CastField<FObjectPropertyBase>(FindProp(fogClass, TEXT("CurrentMapRegion"))) : nullptr;

    const auto fogComponents = fogClass ? HostGetObjectsOfClass(m_host, fogClass) : std::vector<UObject*>{};
    auto [mapUIAPI, primaryFog] = FindLocalMapUIAndFog(m_host, world, fogComponents);
    const auto now = std::chrono::steady_clock::now();

    UObject* curReg = (primaryFog && currentRegionProp)
        ? ReadObjPtr(currentRegionProp, primaryFog)
        : nullptr;
    const bool nativeAlreadyMatched = (curReg && curReg == regionActor);

    bool changedOk = nativeAlreadyMatched;
    bool uiNotifiedOk = false;
    bool bannerTriggered = false;
    bool bannerDeferred = false;
    const bool alreadyDiscovered = primaryFog ? IsRegionDiscovered(world, primaryFog, entry) : entry.Discovered;
    const bool isReReveal = alreadyDiscovered;

    if (!alreadyDiscovered && !entry.ShowBanner && primaryFog) {
        MarkRegionDiscovered(world, primaryFog, entry);
    }

    if (!nativeAlreadyMatched && primaryFog) {
        changedOk = InvokeObjectParamFunction(primaryFog, TEXT("Client_OnRegionChanged"), TEXT("NewRegion"), regionActor);
        if (mapUIAPI) {
            uiNotifiedOk = InvokeObjectParamFunction(mapUIAPI, TEXT("NotifyRegionChange"), TEXT("MapRegion"), regionActor);
        }
        SyncAudioRegionState(m_host, world, regionActor, entry.NativeMapRegionTag.empty() ? entry.RegionTag : entry.NativeMapRegionTag);

        if (entry.ShowBanner) {
            const bool cooldownReady = !entry.HasShownBanner
                || (entry.BannerOnEveryEntry
                    && std::chrono::duration<double>(now - entry.ExitedAt).count() >= entry.BannerCooldownSeconds);
            if (cooldownReady) {
                if (!alreadyDiscovered) {
                    // Reveal Fog of War immediately upon entering the region, even if the UI banner waits for fade/hold.
                    MarkRegionDiscovered(world, primaryFog, entry);
                }
                const bool anyHolding = std::any_of(m_groundSafetyStates.begin(), m_groundSafetyStates.end(),
                    [](const auto& s) { return s.Holding; });
                const bool shouldDefer = deferBanner || entry.IsFar || IsWorldFading(m_host, world) || anyHolding;
                if (shouldDefer) {
                    m_deferredBannerRegionKey = entry.Key;
                    const auto delayDur = deferBanner ? DeferredInitialBannerDelay : DeferredTeleportBannerDelay;
                    m_deferredBannerAt = now + delayDur;
                    m_deferredBannerDeadline = now + DeferredBannerMaxWait;
                    bannerDeferred = true;
                    const float delaySec = static_cast<float>(std::chrono::duration<double>(delayDur).count());
                    ArmCoordinatorTimer(world, TEXT("RS_OnBannerTimer"), delaySec, false);
                } else {
                    struct DispatchScope {
                        bool& Flag;
                        explicit DispatchScope(bool& flag) : Flag(flag) { Flag = true; }
                        ~DispatchScope() { Flag = false; }
                    } dispatchGuard(m_dispatchingCustomBanner);
                    bannerTriggered = InvokeRegionRevealed(primaryFog, regionActor, isReReveal);
                    if (bannerTriggered) {
                        entry.HasShownBanner = true;
                        ArmBannerDismissWatchdog();
                    }
                }
            }
        }
    }

    if (m_verboseLog) {
        UObject* postReg = (primaryFog && currentRegionProp)
            ? ReadObjPtr(currentRegionProp, primaryFog)
            : nullptr;
        const auto audioTag = ReadAudioRegionTag(m_host, world);
        LogVerbose(std::format(
            "Entered '{}' ('{}') at ({:.0f},{:.0f},{:.0f}) | mode={} changed={} ui={} banner={}({}) currentRegion='{}' audioTag='{}'.",
            entry.Key, entry.Title, playerLoc.X(), playerLoc.Y(), playerLoc.Z(),
            m_eventDrivenActive ? "event" : "fallback",
            changedOk ? "ok" : "skip",
            uiNotifiedOk ? "ok" : "skip",
            bannerDeferred ? "deferred" : (bannerTriggered ? "ok" : "skip"),
            isReReveal ? "re-entry" : "discover",
            IsLiveObject(postReg) ? RC::to_string(postReg->GetName()) : "<null>",
            audioTag.empty() ? "<none>" : audioTag));
    }
}

void RegionBridgeRuntime::HandleRegionExited(UWorld* /*world*/, SpawnedRegion& entry) {
    if (!entry.PlayerWasInsideBounds) return;
    entry.PlayerWasInsideBounds = false;
    entry.ExitedAt = std::chrono::steady_clock::now();

    // Never clear RevealedMapRegionsBitmap or LastRevealTimestamp on exit:
    // keeping RevealedMapRegionsBitmap preserves discovery state (bIsReReveal=true on re-entry),
    // and leaving LastRevealTimestamp intact preserves vanilla ReRevealWaitDuration cooldowns.
    if (m_hasLastRevealedRegion && m_lastRevealedRegionId == entry.RegionId) {
        m_hasLastRevealedRegion = false;
    }

    LogVerbose(std::format("Exited '{}' (mode={}).", entry.Key, m_eventDrivenActive ? "event" : "fallback"));
}

void RegionBridgeRuntime::SyncPlayerRegionMembership(UWorld* world, AActor* playerActor, bool isLocalPlayer, bool deferBanner) {
    if (!world || !IsLiveObject(playerActor) || m_spawnedRegions.empty()) return;
    FVector loc{};
    try {
        loc = GetActorLocationSafe(m_host, playerActor);
    } catch (...) { return; }
    if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return;

    bool navChanged = false;
    bool needGroundSafety = false;
    for (auto& entry : m_spawnedRegions) {
        const bool inBox = loc.X() >= entry.MinX && loc.X() <= entry.MaxX
            && loc.Y() >= entry.MinY && loc.Y() <= entry.MaxY
            && loc.Z() >= entry.MinZ && loc.Z() <= entry.MaxZ;
        const bool inBounds = inBox && (entry.Polygon.size() < 3
            || PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon));

        if (isLocalPlayer) {
            if (inBounds && !entry.PlayerWasInsideBounds) {
                HandleRegionEntered(world, entry, loc, deferBanner);
                if (entry.EnableFarSystems) {
                    navChanged = true;
                    if (entry.Bridge.GroundSafetyEnabled && (entry.IsFar || !m_activeMainlandAttachments.empty())) {
                        needGroundSafety = true;
                    }
                }
            } else if (!inBounds && entry.PlayerWasInsideBounds) {
                HandleRegionExited(world, entry);
                if (entry.EnableFarSystems) navChanged = true;
            }
        } else if (inBounds && entry.EnableFarSystems) {
            navChanged = true;
        }
    }

    if (navChanged) SyncFarNavForWorld(world);
    if (needGroundSafety && (isLocalPlayer || WorldHasAuthority(m_host, world))) {
        ArmPlayerGroundSafety(world, playerActor, loc);
    }
}

void RegionBridgeRuntime::CheckInitialOverlaps(UWorld* world) {
    if (!world) return;
    EnsureWorldAreasLoaded(world);
    if (auto* player = FindLocalPlayerActor(m_host, world)) {
        try {
            const auto loc = GetActorLocationSafe(m_host, player);
            if (const auto* reg = FindRegisteredAreaForLocation(loc)) {
                if (reg->GroundSafetyEnabled) {
                    ArmPlayerGroundSafety(world, player, loc);
                }
            }
        } catch (...) {}
        if (!m_spawnedRegions.empty()) {
            SyncPlayerRegionMembership(world, player, true, true);
        }
        RefreshDynamicZoneOverlapsForActor(world, player, true);
    }
}

void RegionBridgeRuntime::ResetMainland() noexcept {
    ResetMainlandFog(nullptr);
    for (const auto& segRef : m_spawnedBoundarySegments) {
        if (auto* seg = ResolveWeak(segRef); IsLiveObject(seg) && seg->IsA<AActor>()) {
            try { DestroyActorSafe(m_host, static_cast<AActor*>(seg)); } catch (...) {}
        }
    }
    m_spawnedBoundarySegments.clear();
    m_mainlandWorld.Reset();
    m_mainlandRequests.clear();
    m_mainlandQueued.clear();
    m_mainlandStreamHandles.clear();
    m_activeMainlandAttachments.clear();
    m_mainlandTargetActorPaths.clear();
    m_mainlandHasGroundSwaps = false;
    m_mainlandHasBoundaryOpenings = false;
    m_erasedInstanceComponents.clear();
    m_groundPatchStates.clear();
    m_suppressedActors.clear();
    m_openedBoundaries.clear();
    m_mainlandCellEditDirty = false;
    m_mainlandPendingStreamLoad = false;
    m_lastStreamedBeginLevel.Reset();
    m_lastStreamedEndLevel.Reset();
    m_mainlandCellEditsSettled = false;
    m_mainlandAtlasAttempted=false;
    m_mainlandAtlasReplacementTex.Reset();
    const std::lock_guard lock(m_atlasMutex);
    m_originalAtlasWorld.clear();
    m_originalAtlas={};
}

PS::MapProjection::Json RegionBridgeRuntime::OriginalAtlasProjection(std::string_view world) const {
    const std::lock_guard lock(m_atlasMutex);
    if (world==m_originalAtlasWorld && m_originalAtlas.Valid()) return m_originalAtlas.ToJson();
    return PS::MapProjection::Json::object();
}

void RegionBridgeRuntime::SyncMainlandLevels(UWorld* world, const std::vector<PS::MapAreas::Area>& areas) {
    const auto worldPath=RC::to_string(world->GetPathName());
    if (!PS::MapAreas::SameWorld(PS::MapAreas::DefaultWorld,worldPath)) return;
    if (ResolveWeak(m_mainlandWorld)!=world) {
        ResetMainland();
        m_mainlandWorld=MakeWeak(world);
    }

    m_activeMainlandAttachments.clear();
    m_mainlandTargetActorPaths.clear();
    m_mainlandHasGroundSwaps = false;
    m_mainlandHasBoundaryOpenings = false;

    auto bindCoordinatorStreaming = [&](UObject* streamHandle) {
        if (!IsLiveObject(streamHandle)) return;
        if (auto* coord = EnsureCoordinator(world); IsLiveObject(coord)) {
            InvokeSingleObjectFunction(coord, TEXT("RS_BindLevelStreaming"), streamHandle);
        }
    };

    auto streamSingleLevel = [&](const std::string& rawPkg,
                                 const std::array<double,3>& p,
                                 const std::array<double,3>& r,
                                 const std::string& customInstance) {
        const auto pkg = PS::MapAreas::NormalizeMainlandLevelPackage(rawPkg);
        if (pkg.empty()) return;
        const auto lowerPkg = ToLowerAscii(pkg);
        if (!m_mainlandRequests.insert(lowerPkg).second) return;
        try {
            auto* library=HostFindObject(m_host,TEXT("/Script/Engine.Default__LevelStreamingDynamic"));
            FnCall load(m_host,library,TEXT("/Script/Engine.LevelStreamingDynamic:LoadLevelInstanceBySoftObjectPtr"));
            const auto levelName=pkg.substr(pkg.rfind('/')+1);
            // Mounted IoStore maps can resolve by object reference even when by-name streaming rejects the package.
            const auto levelObject=RC::to_generic_string(pkg+"."+levelName);
            const auto instance=RC::to_generic_string(customInstance.empty() ? ("RSMainland_"+levelName) : customInstance);
            load.Obj(TEXT("WorldContextObject"),world).SoftObject(TEXT("Level"),levelObject.c_str())
                .Vector(TEXT("Location"),FVector(p[0],p[1],p[2]))
                .Rotator(TEXT("Rotation"),FRotator(r[0],r[1],r[2]))
                .Str(TEXT("OptionalLevelNameOverride"),instance.c_str());
            load.Invoke();
            auto* handleObj = load.RetObj();
            if (!load.OutBool(TEXT("bOutSuccess")) || !IsLiveObject(handleObj)) {
                // If an existing LevelStreamingDynamic instance already loaded this package/override in `world`, adopt it cleanly.
                UObject* adopted = nullptr;
                if (auto* lsCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.LevelStreaming"), TEXT("LevelStreaming"))) {
                    const std::string wantedOverride = customInstance.empty() ? ("RSMainland_" + levelName) : customInstance;
                    const std::string lowOverride = ToLowerAscii(wantedOverride);
                    for (auto* cand : HostGetObjectsOfClass(m_host, lsCls)) {
                        if (!IsLiveObject(cand) || !InWorld(cand, world)) continue;
                        const auto candPath = ToLowerAscii(RC::to_string(cand->GetPathName()));
                        if (candPath.find(lowerPkg) != std::string::npos || candPath.find(lowOverride) != std::string::npos) {
                            adopted = cand;
                            break;
                        }
                    }
                }
                if (adopted) {
                    try {
                        FnCall(m_host, adopted, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 100).Invoke();
                        FnCall(m_host, adopted, TEXT("/Script/Engine.LevelStreaming:SetShouldBeLoaded")).Bool(TEXT("bInShouldBeLoaded"), true).Invoke();
                        FnCall(m_host, adopted, TEXT("/Script/Engine.LevelStreaming:SetShouldBeVisible")).Bool(TEXT("bInShouldBeVisible"), true).Invoke();
                    } catch (...) {}
                    bindCoordinatorStreaming(adopted);
                    m_mainlandQueued.insert(lowerPkg);
                    m_mainlandStreamHandles[lowerPkg] = MakeWeak(adopted);
                    LogInfo(std::format("Mainland level '{}' adopted existing stream in '{}'.", pkg, worldPath));
                    return;
                }
                throw std::runtime_error("Unreal rejected the cooked world reference");
            }
            try {
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 100).Invoke();
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetShouldBeLoaded")).Bool(TEXT("bInShouldBeLoaded"), true).Invoke();
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetShouldBeVisible")).Bool(TEXT("bInShouldBeVisible"), true).Invoke();
            } catch (...) {}
            bindCoordinatorStreaming(handleObj);
            m_mainlandQueued.insert(lowerPkg);
            m_mainlandStreamHandles[lowerPkg] = MakeWeak(handleObj);
            LogInfo(std::format("Mainland level '{}' queued at ({}, {}, {}) in '{}'.",pkg,p[0],p[1],p[2],worldPath));
        } catch(const std::exception& error) {
            LogWarn(std::format("Mainland level '{}' could not be queued: {}. Re-enter the world after checking the installed package.",
                pkg,error.what()));
        }
    };

    auto recordComponentOwnerActorPath = [&](const std::string& compOrActorPath) {
        if (compOrActorPath.empty()) return;
        const std::string low = ToLowerAscii(compOrActorPath);
        m_mainlandTargetActorPaths.insert(low);
        const auto colon = low.find(':');
        if (colon == std::string::npos) return;
        // Component path format: /Game/Maps/World/L_World.L_World:PersistentLevel.ActorName.CompName
        const auto levelDot = low.find('.', colon + 1);
        if (levelDot == std::string::npos) return;
        const auto compDot = low.find('.', levelDot + 1);
        if (compDot != std::string::npos) {
            m_mainlandTargetActorPaths.insert(low.substr(0, compDot));
        }
    };

    for (const auto& area : areas) {
        if (!area.Mainland) continue;
        const auto& attachment=*area.Mainland;
        if (!attachment.Level.empty()) {
            streamSingleLevel(attachment.Level, attachment.Origin, {0.0, 0.0, 0.0}, {});
        }
        for (const auto& entry : attachment.Levels) {
            streamSingleLevel(entry.Level, entry.Origin, entry.Rotation, entry.Instance);
        }
        if (!attachment.Instances.empty() || !attachment.Ground.empty()
            || !attachment.Removals.empty() || !attachment.BoundaryOpenings.empty()) {
            m_activeMainlandAttachments.push_back(attachment);
            for (const auto& row : attachment.Instances) recordComponentOwnerActorPath(row.Path);
            for (const auto& row : attachment.Ground) {
                m_mainlandHasGroundSwaps = true;
                recordComponentOwnerActorPath(row.Path);
                recordComponentOwnerActorPath(row.Collision);
            }
            for (const auto& row : attachment.Removals) recordComponentOwnerActorPath(row.Path);
            if (!attachment.BoundaryOpenings.empty()) {
                m_mainlandHasBoundaryOpenings = true;
            }
        }
    }
    if (!m_activeMainlandAttachments.empty()) {
        try { TickMainlandCellEdits(world); } catch (...) {}
        if (m_mainlandPendingStreamLoad) {
            m_nextMainlandCellEditAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
            ArmCoordinatorTimer(world, TEXT("RS_OnCellEditTimer"), 0.75f, false);
        }
    }
}

void RegionBridgeRuntime::SyncMainlandAtlas(UWorld* world, const std::vector<PS::MapAreas::Area>& areas) {
    if (m_mainlandAtlasAttempted || ResolveWeak(m_mainlandWorld)!=world) return;
    const PS::MapAreas::MainlandAtlas* atlas=nullptr;
    for (const auto& area : areas) {
        if (!area.Mainland || !area.Mainland->Atlas || !m_mainlandQueued.contains(ToLowerAscii(area.Mainland->Level))) continue;
        if (atlas) {
            m_mainlandAtlasAttempted=true;
            LogWarn("Multiple mainland atlases are enabled. Keep one combined mainland atlas active per world.");
            return;
        }
        atlas=&*area.Mainland->Atlas;
    }
    if (!atlas) return;
    m_mainlandAtlasAttempted=true;
    try {
        auto* type=ResolveClassByPathOrName(m_host,TEXT("/Script/MinimapPlugin.MapBackground"),TEXT("MapBackground"));
        if (!type) throw std::runtime_error("The native map background class is unavailable");
        constexpr const TCHAR* original=TEXT("/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass");
        for (auto* background : HostGetObjectsOfClass(m_host,type)) {
            if (!IsLiveObject(background) || !InWorld(background,world)) continue;
            auto* list=CastField<FArrayProperty>(FindProp(background->GetClassPrivate(),TEXT("BackgroundLevels")));
            auto* inner=list?CastField<FStructProperty>(list->GetInner()):nullptr;
            auto* prop=inner&&inner->GetStruct()?CastField<FObjectPropertyBase>(
                FindProp(inner->GetStruct().Get(),TEXT("BackgroundTexture"))):nullptr;
            if (!prop || prop->GetElementSize()!=sizeof(UObject*) || prop->GetOffset_Internal()<0 ||
                prop->GetOffset_Internal()+prop->GetSize()>inner->GetElementSize()) continue;
            auto* data=list->ContainerPtrToValuePtr<FScriptArray>(background);
            if (!data || data->Num()<1 || data->Num()>16 || !data->GetData()) continue;
            for (int i=0;i<data->Num();++i) {
                auto* row=static_cast<uint8_t*>(data->GetData())+i*inner->GetElementSize();
                auto* image=ReadObjPtr(prop,row);
                if (!IsLiveObject(image) || image->GetPathName()!=original) continue;
                auto* box=GetObjectProp(background,TEXT("AreaBounds"));
                auto* capture=GetObjectProp(background,TEXT("CaptureComponent2D"));
                const auto vector=[&](UObject* object,const TCHAR* function) {
                    FnCall call(m_host,object,function); call.Invoke(); return call.RetVector();
                };
                const auto center=vector(box,TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                const auto old=vector(box,TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                const auto raw=vector(box,TEXT("/Script/Engine.BoxComponent:GetUnscaledBoxExtent"));
                const auto x=vector(box,TEXT("/Script/Engine.SceneComponent:GetForwardVector"));
                const auto y=vector(box,TEXT("/Script/Engine.SceneComponent:GetRightVector"));
                const auto right=vector(capture,TEXT("/Script/Engine.SceneComponent:GetRightVector"));
                const auto up=vector(capture,TEXT("/Script/Engine.SceneComponent:GetUpVector"));
                if (x.X()<.999 || y.Y()<.999 || right.X()<.999 || up.Y()>-.999 ||
                    std::abs(right.Y())>.001 || std::abs(up.X())>.001 || raw.X()<=0 || raw.Y()<=0 || old.X()<=0 || old.Y()<=0)
                    throw std::runtime_error("The native atlas axes or map bounds changed");
                const PS::MapProjection::Projection base{{center.X(),center.Y()},{right.X(),right.Y()},{up.X(),up.Y()},
                    old.X(),old.Y(),center.Z()-old.Z(),center.Z()+old.Z()};
                if (!base.Valid() || atlas->Min.X>center.X()-old.X()+1 || atlas->Min.Y>center.Y()-old.Y()+1 ||
                    atlas->Max.X<center.X()+old.X()-1 || atlas->Max.Y<center.Y()+old.Y()-1)
                    throw std::runtime_error("The replacement atlas must cover all original Ashenfall bounds");

                const auto asset=RC::to_generic_string(atlas->Texture);
                auto* library=HostFindObject(m_host,TEXT("/Script/Engine.Default__KismetSystemLibrary"));
                FnCall load(m_host,library,TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                load.SoftObject(TEXT("Asset"),asset.c_str()).Invoke();
                auto* replacement=load.RetObj();
                auto* textureClass=ResolveClassByPathOrName(m_host,TEXT("/Script/Engine.Texture2D"),TEXT("Texture2D"));
                if (!textureClass || !IsLiveObject(replacement) || !replacement->IsA(textureClass))
                    throw std::runtime_error("The replacement is missing or is not a cooked Texture2D");
                const auto dimension=[&](const TCHAR* fn) { FnCall get(m_host,replacement,fn);get.Invoke();return get.RetInt32(); };
                const auto width=dimension(TEXT("/Script/Engine.Texture2D:Blueprint_GetSizeX"));
                const auto height=dimension(TEXT("/Script/Engine.Texture2D:Blueprint_GetSizeY"));
                const auto hw=(atlas->Max.X-atlas->Min.X)/2, hh=(atlas->Max.Y-atlas->Min.Y)/2;
                if (width<1 || height<1 || width>4096 || height>4096 ||
                    std::abs(double(width)/height/(hw/hh)-1)>std::max(.003,1.0/std::min(width,height)))
                    throw std::runtime_error("The cooked atlas dimensions disagree with its world aspect ratio");

                FnCall move(m_host,box,TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"));
                FnCall size(m_host,box,TEXT("/Script/Engine.BoxComponent:SetBoxExtent"));
                const auto update=[&](const FVector& location,const FVector& extent) {
                    move.Vector(TEXT("NewLocation"),location).Bool(TEXT("bSweep"),false).Bool(TEXT("bTeleport"),true).Invoke();
                    size.Vector(TEXT("InBoxExtent"),extent).Bool(TEXT("bUpdateOverlaps"),true).Invoke();
                };
                const FVector target(atlas->Min.X+hw,atlas->Min.Y+hh,center.Z());
                try {
                    update(target,FVector(hw*raw.X()/old.X(),hh*raw.Y()/old.Y(),raw.Z()));
                    const auto actual=vector(box,TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                    const auto half=vector(box,TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                    if (std::abs(actual.X()-target.X())>1 || std::abs(actual.Y()-target.Y())>1 ||
                        std::abs(half.X()-hw)>1 || std::abs(half.Y()-hh)>1 || !WriteObjPtr(prop,row,replacement) ||
                        ReadObjPtr(prop,row)!=replacement)
                        throw std::runtime_error("The native atlas or bounds failed readback");
                } catch (...) {
                    WriteObjPtr(prop,row,image);
                    update(center,raw);
                    throw;
                }
                {
                    const std::lock_guard lock(m_atlasMutex);
                    m_originalAtlasWorld=RC::to_string(world->GetPathName());
                    m_originalAtlas=base;
                }
                m_mainlandAtlasReplacementTex = MakeWeak(replacement);
                LogInfo(std::format("Mainland atlas '{}' applied with {} × {} cooked pixels.",atlas->Texture,width,height));
                return;
            }
        }
        throw std::runtime_error("The stock Ashenfall background is unavailable");
    } catch(const std::exception& error) {
        LogWarn(std::format("Mainland atlas was skipped: {}",error.what()));
    }
}

void RegionBridgeRuntime::DestroyMapLayers(UWorld* expectedWorld) {
    struct InternalDestroyScope {
        bool& Flag;
        bool Prev;
        explicit InternalDestroyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~InternalDestroyScope() { Flag = Prev; }
    } destroyScope(m_spawningInternalActor);

    std::vector<SavedMapPanBounds> keptBounds;
    for (const auto& saved : m_savedMapPanBounds) {
        auto* widget = ResolveWeak(saved.Widget);
        if (!IsLiveObject(widget)) continue;
        if (expectedWorld && !InWorld(widget, expectedWorld)) {
            keptBounds.push_back(saved);
            continue;
        }
        WriteVectorProp(widget, TEXT("MinMoveBounds"), saved.MinMoveBounds);
        WriteVectorProp(widget, TEXT("MaxMoveBounds"), saved.MaxMoveBounds);
    }
    m_savedMapPanBounds = std::move(keptBounds);

    std::vector<UObject*> destroyedBgActors;
    std::vector<UObject*> destroyedFogActors;
    std::vector<SpawnedMapLayer> keptLayers;
    for (const auto& entry : m_spawnedMapLayers) {
        auto* obj = ResolveWeak(entry.Actor);
        if (expectedWorld && IsLiveObject(obj) && !InWorld(obj, expectedWorld)) {
            keptLayers.push_back(entry);
            continue;
        }
        if (auto* rt = ResolveWeak(entry.FogRT); IsLiveObject(rt)) {
            ReleaseFogRenderTarget(rt);
        }
        if (auto* fogObj = ResolveWeak(entry.FogActor); IsLiveObject(fogObj) && fogObj->IsA<AActor>()) {
            destroyedFogActors.push_back(fogObj);
            try { DestroyActorSafe(m_host, static_cast<AActor*>(fogObj)); } catch (...) {}
        }
        if (IsLiveObject(obj) && obj->IsA<AActor>()) {
            destroyedBgActors.push_back(obj);
            try { DestroyActorSafe(m_host, static_cast<AActor*>(obj)); } catch (...) {}
        }
    }

    if (!destroyedBgActors.empty()) {
        if (auto* domBgCls = ResolveClassByPathOrName(m_host, DominionMapBackgroundClassPath, TEXT("DominionMapBackground"))) {
            for (auto* widget : HostGetObjectsOfClass(m_host, domBgCls)) {
                if (!IsLiveObject(widget)) continue;
                auto* linked = GetObjectProp(widget, TEXT("MapBackground"));
                if (std::find(destroyedBgActors.begin(), destroyedBgActors.end(), linked) == destroyedBgActors.end()) continue;
                try {
                    if (auto* rmFn = widget->GetFunctionByNameInChain(TEXT("RemoveFromParent"))) {
                        FnCall(widget, rmFn).Invoke();
                    }
                } catch (...) {}
            }
        }
    }

    if (!destroyedFogActors.empty()) {
        if (auto* fogWidgetCls = ResolveClassByPathOrName(m_host, DominionMinimapFogBpClassPath, TEXT("WBP_Dominion_MinimapInternalFog_C"))) {
            for (auto* widget : HostGetObjectsOfClass(m_host, fogWidgetCls)) {
                if (!IsLiveObject(widget)) continue;
                auto* linked = GetObjectProp(widget, TEXT("MapFog"));
                if (std::find(destroyedFogActors.begin(), destroyedFogActors.end(), linked) == destroyedFogActors.end()) continue;
                try {
                    if (auto* rmFn = widget->GetFunctionByNameInChain(TEXT("RemoveFromParent"))) {
                        FnCall(widget, rmFn).Invoke();
                    }
                } catch (...) {}
            }
        }
    }

    m_spawnedMapLayers = std::move(keptLayers);
    if (m_spawnedMapLayers.empty()) {
        m_syncedLayersSignature.clear();
        m_mapLayersWorld.Reset();
        m_mapLayersRetryCount = 0;
    }
}

void RegionBridgeRuntime::RefreshMapLayerPresentation(UWorld* world) {
    if (!IsLiveObject(world)) return;

    m_spawnedMapLayers.erase(
        std::remove_if(m_spawnedMapLayers.begin(), m_spawnedMapLayers.end(), [&](const SpawnedMapLayer& entry) {
            auto* obj = ResolveWeak(entry.Actor);
            return !IsLiveObject(obj) || !InWorld(obj, world);
        }),
        m_spawnedMapLayers.end());

    if (m_spawnedMapLayers.empty()) {
        if (!m_savedMapPanBounds.empty()) DestroyMapLayers(world);
        return;
    }

    double unionMinX = m_spawnedMapLayers.front().Min.X;
    double unionMinY = m_spawnedMapLayers.front().Min.Y;
    double unionMaxX = m_spawnedMapLayers.front().Max.X;
    double unionMaxY = m_spawnedMapLayers.front().Max.Y;
    for (const auto& entry : m_spawnedMapLayers) {
        unionMinX = std::min(unionMinX, entry.Min.X);
        unionMinY = std::min(unionMinY, entry.Min.Y);
        unionMaxX = std::max(unionMaxX, entry.Max.X);
        unionMaxY = std::max(unionMaxY, entry.Max.Y);
    }

    if (auto* minimapCls = ResolveClassByPathOrName(m_host, DominionMinimapBpClassPath, TEXT("WBP_DominionMinimap_C"))) {
        auto* backgroundsProp = CastField<FArrayProperty>(FindProp(minimapCls, TEXT("Backgrounds")));
        auto* elemObjProp = backgroundsProp ? CastField<FObjectPropertyBase>(backgroundsProp->GetInner()) : nullptr;
        for (auto* minimap : HostGetObjectsOfClass(m_host, minimapCls)) {
            if (!IsLiveObject(minimap) || !InWorld(minimap, world)) continue;
            std::vector<std::pair<UObject*, UObject*>> existingWidgets;
            if (backgroundsProp && elemObjProp && elemObjProp->GetElementSize() == sizeof(UObject*)) {
                try {
                    UECustom::FScriptArrayHelper helper(backgroundsProp->ContainerPtrToValuePtr<void>(minimap), backgroundsProp);
                    helper.ForEachElement([&](void* elem) {
                        if (!elem) return;
                        UObject* w = ReadObjPtr(elemObjProp, elem);
                        if (!IsLiveObject(w)) return;
                        existingWidgets.emplace_back(GetObjectProp(w, TEXT("MapBackground")), w);
                    });
                } catch (...) {}
            }
            for (const auto& entry : m_spawnedMapLayers) {
                auto* layerActor = ResolveWeak(entry.Actor);
                if (!IsLiveObject(layerActor)) continue;
                size_t matchCount = 0;
                for (const auto& [bgObj, bgWidget] : existingWidgets) {
                    if (bgObj != layerActor) continue;
                    ++matchCount;
                    if (matchCount > 1 && IsLiveObject(bgWidget)) {
                        try {
                            if (auto* rmFn = bgWidget->GetFunctionByNameInChain(TEXT("RemoveFromParent"))) {
                                FnCall(bgWidget, rmFn).Invoke();
                            }
                        } catch (...) {}
                    }
                }
                if (matchCount == 0) {
                    InvokeSingleObjectFunction(minimap, TEXT("AddMapBackground"), layerActor);
                }
            }
        }
    }

    if (auto* domBgCls = ResolveClassByPathOrName(m_host, DominionMapBackgroundClassPath, TEXT("DominionMapBackground"))) {
        for (auto* bgWidget : HostGetObjectsOfClass(m_host, domBgCls)) {
            if (!IsLiveObject(bgWidget) || !InWorld(bgWidget, world)) continue;
            auto* linkedActor = GetObjectProp(bgWidget, TEXT("MapBackground"));
            if (!IsLiveObject(linkedActor)) continue;
            for (const auto& entry : m_spawnedMapLayers) {
                if (ResolveWeak(entry.Actor) != linkedActor) continue;
                if (auto* slot = GetObjectProp(bgWidget, TEXT("Slot")); IsLiveObject(slot)) {
                    try {
                        FnCall(m_host, slot, TEXT("/Script/UMG.CanvasPanelSlot:SetZOrder"))
                            .Int32(TEXT("InZOrder"), entry.ZOrder)
                            .Invoke();
                    } catch (...) {}
                }
                try {
                    FnCall(m_host, bgWidget, TEXT("/Script/UMG.Widget:SetVisibility"))
                        .UInt8(TEXT("InVisibility"), SlateVisibilityHitTestInvisible)
                        .Invoke();
                } catch (...) {}
                if (auto* imgBg = GetObjectProp(bgWidget, TEXT("ImageBackground")); IsLiveObject(imgBg)) {
                    try {
                        FnCall(m_host, imgBg, TEXT("/Script/UMG.Widget:SetVisibility"))
                            .UInt8(TEXT("InVisibility"), SlateVisibilityHitTestInvisible)
                            .Invoke();
                    } catch (...) {}
                }
                break;
            }
        }
    }

    {
        std::vector<SavedMapPanBounds> liveSaved;
        liveSaved.reserve(m_savedMapPanBounds.size());
        for (const auto& s : m_savedMapPanBounds) {
            if (IsLiveObject(ResolveWeak(s.Widget))) liveSaved.push_back(s);
        }
        m_savedMapPanBounds = std::move(liveSaved);
    }

    if (auto* mapPanCls = ResolveClassByPathOrName(m_host, MapPanWidgetClassPath, TEXT("MapPanWidget"))) {
        for (auto* panWidget : HostGetObjectsOfClass(m_host, mapPanCls)) {
            if (!IsLiveObject(panWidget) || !InWorld(panWidget, world)) continue;
            SavedMapPanBounds* savedPtr = nullptr;
            for (auto& s : m_savedMapPanBounds) {
                if (ResolveWeak(s.Widget) == panWidget) {
                    savedPtr = &s;
                    break;
                }
            }
            if (!savedPtr) {
                FVector curMin{}, curMax{};
                if (!ReadVectorProp(panWidget, TEXT("MinMoveBounds"), curMin)
                    || !ReadVectorProp(panWidget, TEXT("MaxMoveBounds"), curMax)) {
                    continue;
                }
                m_savedMapPanBounds.push_back(SavedMapPanBounds{MakeWeak(panWidget), curMin, curMax});
                savedPtr = &m_savedMapPanBounds.back();
            }
            const FVector extMin(
                std::min(savedPtr->MinMoveBounds.X(), unionMinX),
                std::min(savedPtr->MinMoveBounds.Y(), unionMinY),
                savedPtr->MinMoveBounds.Z());
            const FVector extMax(
                std::max(savedPtr->MaxMoveBounds.X(), unionMaxX),
                std::max(savedPtr->MaxMoveBounds.Y(), unionMaxY),
                savedPtr->MaxMoveBounds.Z());
            WriteVectorProp(panWidget, TEXT("MinMoveBounds"), extMin);
            WriteVectorProp(panWidget, TEXT("MaxMoveBounds"), extMax);
        }
    }
}

void RegionBridgeRuntime::SyncMapLayers(UWorld* world, const std::vector<PS::MapAreas::Area>& areas) {
    if (!IsLiveObject(world)) {
        DestroyMapLayers(nullptr);
        return;
    }

    const auto worldPath = RC::to_string(world->GetPathName());
    std::vector<std::string> warnings;
    const auto desired = PS::MapAreas::CollectMapLayers(areas, worldPath, &warnings);

    std::string signature;
    for (const auto& item : desired) {
        signature += std::format("{}|{}|{:.2f},{:.2f}|{:.2f},{:.2f}|{}\n",
            item.Key, item.Layer.Texture,
            item.Layer.Min.X, item.Layer.Min.Y,
            item.Layer.Max.X, item.Layer.Max.Y,
            item.Layer.Order);
    }
    for (const auto& warn : warnings) {
        signature += "W:" + warn + "\n";
    }

    if (ResolveWeak(m_mapLayersWorld) != world) {
        DestroyMapLayers(nullptr);
        m_mapLayersWorld = MakeWeak(world);
    }

    if (desired.empty()) {
        if (m_syncedLayersSignature != signature) {
            for (const auto& warn : warnings) LogWarn(warn);
            m_syncedLayersSignature = std::move(signature);
        }
        if (!m_spawnedMapLayers.empty() || !m_savedMapPanBounds.empty()) {
            DestroyMapLayers(world);
        }
        m_mapLayersRetryCount = 0;
        return;
    }

    if (m_syncedLayersSignature == signature && m_mapLayersRetryCount == 0) {
        bool allAlive = true;
        for (const auto& entry : m_spawnedMapLayers) {
            auto* obj = ResolveWeak(entry.Actor);
            if (!IsLiveObject(obj) || !InWorld(obj, world)) {
                allAlive = false;
                break;
            }
        }
        if (allAlive) {
            RefreshMapLayerPresentation(world);
            return;
        }
    }

    DestroyMapLayers(world);
    m_mapLayersWorld = MakeWeak(world);
    for (const auto& warn : warnings) LogWarn(warn);

    auto* mapBgClass = ResolveClassByPathOrName(m_host, MapBackgroundClassPath, TEXT("MapBackground"));
    if (!mapBgClass) {
        LogWarn("Landmass map layers were skipped: MapBackground class is unavailable.");
        m_syncedLayersSignature = std::move(signature);
        return;
    }

    UObject* stockBg = nullptr;
    FVector stockCenter{};
    FVector stockScaledExtent{};
    FRotator stockCaptureRot{};
    int32_t stockPriority = 0;
    int32_t stockZOrder = 0;
    float stockLevelHeight = 100000.0f;
    UObject* stockMaterialUMG = nullptr;
    UObject* stockMaterialCanvas = nullptr;

    for (auto* candidate : HostGetObjectsOfClass(m_host, mapBgClass)) {
        if (!IsLiveObject(candidate) || !InWorld(candidate, world)) continue;
        auto* list = CastField<FArrayProperty>(FindProp(candidate->GetClassPrivate(), TEXT("BackgroundLevels")));
        auto* inner = list ? CastField<FStructProperty>(list->GetInner()) : nullptr;
        auto* texProp = (inner && inner->GetStruct())
            ? CastField<FObjectPropertyBase>(FindProp(inner->GetStruct().Get(), TEXT("BackgroundTexture")))
            : nullptr;
        if (!texProp || texProp->GetElementSize() != sizeof(UObject*)) continue;
        auto* data = list->ContainerPtrToValuePtr<FScriptArray>(candidate);
        if (!data || data->Num() < 1 || data->Num() > 16 || !data->GetData()) continue;
        for (int i = 0; i < data->Num(); ++i) {
            auto* row = static_cast<uint8_t*>(data->GetData()) + i * inner->GetElementSize();
            auto* img = ReadObjPtr(texProp, row);
            if (!IsLiveObject(img) || img->GetPathName() != StockLandmassTexturePath) continue;

            auto* box = GetObjectProp(candidate, TEXT("AreaBounds"));
            auto* capture = GetObjectProp(candidate, TEXT("CaptureComponent2D"));
            if (!IsLiveObject(box) || !IsLiveObject(capture)) continue;

            try {
                const auto readVec = [&](UObject* obj, const TCHAR* fn) {
                    FnCall call(m_host, obj, fn);
                    call.Invoke();
                    return call.RetVector();
                };
                stockCenter = readVec(box, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                stockScaledExtent = readVec(box, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                const auto right = readVec(capture, TEXT("/Script/Engine.SceneComponent:GetRightVector"));
                const auto up = readVec(capture, TEXT("/Script/Engine.SceneComponent:GetUpVector"));
                FnCall rotCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:K2_GetComponentRotation"));
                rotCall.Invoke();
                stockCaptureRot = rotCall.RetRotator();

                if (stockScaledExtent.X() <= 0.0 || stockScaledExtent.Y() <= 0.0
                    || right.X() < 0.999 || up.Y() > -0.999
                    || std::abs(right.Y()) > 0.001 || std::abs(up.X()) > 0.001) {
                    continue;
                }

                const PS::MapProjection::Projection base{
                    {stockCenter.X(), stockCenter.Y()},
                    {right.X(), right.Y()},
                    {up.X(), up.Y()},
                    stockScaledExtent.X(),
                    stockScaledExtent.Y(),
                    stockCenter.Z() - stockScaledExtent.Z(),
                    stockCenter.Z() + stockScaledExtent.Z()};
                if (base.Valid()) {
                    const std::lock_guard lock(m_atlasMutex);
                    if (m_originalAtlasWorld.empty() || !m_originalAtlas.Valid()) {
                        m_originalAtlasWorld = worldPath;
                        m_originalAtlas = base;
                    }
                }

                if (auto* prioProp = CastField<FIntProperty>(FindProp(candidate->GetClassPrivate(), TEXT("BackgroundPriority")))) {
                    stockPriority = prioProp->GetPropertyValue(prioProp->ContainerPtrToValuePtr<void>(candidate));
                }
                if (auto* zProp = CastField<FIntProperty>(FindProp(candidate->GetClassPrivate(), TEXT("BackgroundZOrder")))) {
                    stockZOrder = zProp->GetPropertyValue(zProp->ContainerPtrToValuePtr<void>(candidate));
                }
                if (auto* lhProp = CastField<FFloatProperty>(FindProp(inner->GetStruct().Get(), TEXT("LevelHeight")))) {
                    stockLevelHeight = lhProp->GetPropertyValue(lhProp->ContainerPtrToValuePtr<void>(row));
                }
                stockMaterialUMG = GetObjectProp(candidate, TEXT("BackgroundMaterial_UMG"));
                stockMaterialCanvas = GetObjectProp(candidate, TEXT("BackgroundMaterial_Canvas"));
                stockBg = candidate;
            } catch (...) {
                stockBg = nullptr;
            }
            break;
        }
        if (stockBg) break;
    }

    if (!stockBg) {
        m_pendingMapLayersRetry = true;
        if (m_mapLayersRetryCount < 3) {
            ++m_mapLayersRetryCount;
            if (m_syncRetryRemaining < 1) m_syncRetryRemaining = 1;
            m_nextSyncAt = std::chrono::steady_clock::now() + RegionSyncInterval;
            ArmSyncTimer(world, 0.5f);
            return;
        }
        return;
    }
    m_pendingMapLayersRetry = false;

    UObject* layerMaterialUMG = stockMaterialUMG;
    try {
        bool stockIsOpaque = false;
        if (IsLiveObject(stockMaterialUMG)) {
            FnCall blendCall(m_host, stockMaterialUMG, TEXT("/Script/Engine.MaterialInterface:GetBlendMode"));
            blendCall.Invoke();
            stockIsOpaque = (blendCall.RetUInt8() == 0);
        }
        if (!IsLiveObject(layerMaterialUMG) || stockIsOpaque) {
            UObject* overlayParent = nullptr;
            if (auto* domBgCls = ResolveClassByPathOrName(m_host, DominionMapBackgroundClassPath, TEXT("DominionMapBackground"))) {
                for (auto* w : HostGetObjectsOfClass(m_host, domBgCls)) {
                    if (!IsLiveObject(w)) continue;
                    if (auto* m = GetObjectProp(w, TEXT("OverlayParentMaterial")); IsLiveObject(m)) {
                        overlayParent = m;
                        break;
                    }
                }
            }
            if (!overlayParent) {
                auto* bpCls = ResolveClassByPathOrName(m_host, DominionMinimapBgBpClassPath, TEXT("WBP_Dominion_MinimapInternal_Background_C"));
                if (!bpCls) bpCls = LoadClassBlockingSafe(m_host, DominionMinimapBgBpClassPath);
                if (bpCls) {
                    if (auto* cdo = bpCls->GetClassDefaultObject().Get()) {
                        overlayParent = GetObjectProp(cdo, TEXT("OverlayParentMaterial"));
                    }
                }
            }
            if (IsLiveObject(overlayParent)) {
                layerMaterialUMG = overlayParent;
            }
        }
    } catch (...) {}

    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    auto* textureClass = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.Texture2D"), TEXT("Texture2D"));
    auto* prioProp = CastField<FIntProperty>(FindProp(mapBgClass, TEXT("BackgroundPriority")));
    auto* zOrderProp = CastField<FIntProperty>(FindProp(mapBgClass, TEXT("BackgroundZOrder")));
    auto* levelsProp = CastField<FArrayProperty>(FindProp(mapBgClass, TEXT("BackgroundLevels")));
    auto* levelInner = levelsProp ? CastField<FStructProperty>(levelsProp->GetInner()) : nullptr;
    auto* levelTexProp = (levelInner && levelInner->GetStruct())
        ? CastField<FObjectPropertyBase>(FindProp(levelInner->GetStruct().Get(), TEXT("BackgroundTexture")))
        : nullptr;
    auto* levelHeightProp = (levelInner && levelInner->GetStruct())
        ? CastField<FFloatProperty>(FindProp(levelInner->GetStruct().Get(), TEXT("LevelHeight")))
        : nullptr;

    if (!ksl || !textureClass || !levelsProp || !levelTexProp) {
        LogWarn("Landmass map layers were skipped: required Engine/MinimapPlugin reflection fields are unavailable.");
        m_mapLayersRetryCount = 0;
        m_syncedLayersSignature = std::move(signature);
        return;
    }

    const double halfZ = std::max(1000.0, stockScaledExtent.Z());
    int32_t spawnedRank = 0;
    for (const auto& item : desired) {
        try {
            const auto assetWide = RC::to_generic_string(item.Layer.Texture);
            FnCall loadCall(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
            loadCall.SoftObject(TEXT("Asset"), assetWide.c_str());
            loadCall.Invoke();
            auto* tex = loadCall.RetObj();
            if (!IsLiveObject(tex) || !tex->IsA(textureClass)) {
                throw std::runtime_error("cooked Texture2D asset is missing or failed to load");
            }

            const auto readDim = [&](const TCHAR* fn) {
                FnCall get(m_host, tex, fn);
                get.Invoke();
                return get.RetInt32();
            };
            const int32_t width = readDim(TEXT("/Script/Engine.Texture2D:Blueprint_GetSizeX"));
            const int32_t height = readDim(TEXT("/Script/Engine.Texture2D:Blueprint_GetSizeY"));
            std::string dimReason;
            if (!PS::MapAreas::ValidateLayerTextureDimensions(width, height, item.Layer.Min, item.Layer.Max, &dimReason)) {
                throw std::runtime_error(dimReason);
            }

            const double halfW = (item.Layer.Max.X - item.Layer.Min.X) * 0.5;
            const double halfH = (item.Layer.Max.Y - item.Layer.Min.Y) * 0.5;
            const FVector targetCenter(item.Layer.Min.X + halfW, item.Layer.Min.Y + halfH, stockCenter.Z());
            const FVector targetHalfExtent(halfW, halfH, halfZ);
            const int32_t layerZOrder = stockZOrder + 1 + spawnedRank;

            auto* spawnedBg = SpawnActorSafe(m_host, world, mapBgClass, targetCenter, FRotator{}, [&](AActor* actor) {
                actor->SetFlags(RF_Transient);
                SetBoolProp(actor, TEXT("bSkipSpudStore"), true);
                try {
                    FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke();
                } catch (...) {}
                try {
                    FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke();
                } catch (...) {}

                SetBoolProp(actor, TEXT("bRenderNavigationMesh"), false);
                SetBoolProp(actor, TEXT("bBackgroundVisible"), true);
                if (prioProp) {
                    prioProp->SetPropertyValue(prioProp->ContainerPtrToValuePtr<void>(actor), stockPriority);
                }
                if (zOrderProp) {
                    zOrderProp->SetPropertyValue(zOrderProp->ContainerPtrToValuePtr<void>(actor), layerZOrder);
                }
                if (IsLiveObject(layerMaterialUMG)) {
                    SetObjectProp(actor, TEXT("BackgroundMaterial_UMG"), layerMaterialUMG);
                }
                if (IsLiveObject(stockMaterialCanvas)) {
                    SetObjectProp(actor, TEXT("BackgroundMaterial_Canvas"), stockMaterialCanvas);
                }

                UECustom::FScriptArrayHelper arrHelper(levelsProp->ContainerPtrToValuePtr<void>(actor), levelsProp);
                arrHelper.Empty();
                UECustom::FManagedValue rowVal;
                arrHelper.InitializeValue(rowVal);
                WriteObjPtr(levelTexProp, rowVal.GetData(), tex);
                if (levelHeightProp) {
                    levelHeightProp->SetPropertyValue(levelHeightProp->ContainerPtrToValuePtr<void>(rowVal.GetData()), stockLevelHeight);
                }
                arrHelper.Add(rowVal);

                if (auto* box = GetObjectProp(actor, TEXT("AreaBounds")); IsLiveObject(box)) {
                    try {
                        FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                            .UInt8(TEXT("NewMobility"), MobilityMovable)
                            .Invoke();
                    } catch (...) {}
                    FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                        .Vector(TEXT("NewLocation"), targetCenter)
                        .Bool(TEXT("bSweep"), false)
                        .Bool(TEXT("bTeleport"), true)
                        .Invoke();
                    FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                        .Vector(TEXT("InBoxExtent"), targetHalfExtent)
                        .Bool(TEXT("bUpdateOverlaps"), false)
                        .Invoke();
                }

                if (auto* capture = GetObjectProp(actor, TEXT("CaptureComponent2D")); IsLiveObject(capture)) {
                    SetBoolProp(capture, TEXT("bCaptureEveryFrame"), false);
                    SetBoolProp(capture, TEXT("bCaptureOnMovement"), false);
                    try {
                        FnCall(m_host, capture, TEXT("/Script/Engine.ActorComponent:SetComponentTickEnabled"))
                            .Bool(TEXT("bEnabled"), false)
                            .Invoke();
                    } catch (...) {}
                    try {
                        FnCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                            .UInt8(TEXT("NewMobility"), MobilityMovable)
                            .Invoke();
                    } catch (...) {}
                    FnCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:K2_SetWorldRotation"))
                        .Rotator(TEXT("NewRotation"), stockCaptureRot)
                        .Bool(TEXT("bSweep"), false)
                        .Bool(TEXT("bTeleport"), true)
                        .Invoke();
                }
            });

            if (!IsLiveObject(spawnedBg)) {
                throw std::runtime_error("SpawnActorSafe returned null MapBackground");
            }

            auto* box = GetObjectProp(spawnedBg, TEXT("AreaBounds"));
            auto* capture = GetObjectProp(spawnedBg, TEXT("CaptureComponent2D"));
            if (!IsLiveObject(box) || !IsLiveObject(capture)) {
                DestroyActorSafe(m_host, spawnedBg);
                throw std::runtime_error("spawned MapBackground is missing AreaBounds or CaptureComponent2D");
            }

            const auto readVec = [&](UObject* obj, const TCHAR* fn) {
                FnCall call(m_host, obj, fn);
                call.Invoke();
                return call.RetVector();
            };
            auto actualCenter = readVec(box, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
            auto actualScaled = readVec(box, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
            if (std::abs(actualCenter.X() - targetCenter.X()) > 1.0
                || std::abs(actualCenter.Y() - targetCenter.Y()) > 1.0
                || std::abs(actualScaled.X() - halfW) > 1.0
                || std::abs(actualScaled.Y() - halfH) > 1.0) {
                const auto rawExt = readVec(box, TEXT("/Script/Engine.BoxComponent:GetUnscaledBoxExtent"));
                const double scaleX = (actualScaled.X() > 0.0 && rawExt.X() > 0.0) ? (rawExt.X() / actualScaled.X()) : 1.0;
                const double scaleY = (actualScaled.Y() > 0.0 && rawExt.Y() > 0.0) ? (rawExt.Y() / actualScaled.Y()) : 1.0;
                FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                    .Vector(TEXT("NewLocation"), targetCenter)
                    .Bool(TEXT("bSweep"), false)
                    .Bool(TEXT("bTeleport"), true)
                    .Invoke();
                FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                    .Vector(TEXT("InBoxExtent"), FVector(halfW * scaleX, halfH * scaleY, halfZ))
                    .Bool(TEXT("bUpdateOverlaps"), true)
                    .Invoke();
                FnCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:K2_SetWorldRotation"))
                    .Rotator(TEXT("NewRotation"), stockCaptureRot)
                    .Bool(TEXT("bSweep"), false)
                    .Bool(TEXT("bTeleport"), true)
                    .Invoke();
                actualCenter = readVec(box, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                actualScaled = readVec(box, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
            }

            if (std::abs(actualCenter.X() - targetCenter.X()) > 1.0
                || std::abs(actualCenter.Y() - targetCenter.Y()) > 1.0
                || std::abs(actualScaled.X() - halfW) > 1.0
                || std::abs(actualScaled.Y() - halfH) > 1.0) {
                DestroyActorSafe(m_host, spawnedBg);
                throw std::runtime_error("spawned MapBackground bounds failed post-spawn readback");
            }

            AActor* spawnedFog = nullptr;
            try {
                UClass* fogCls = ResolveClassByPathOrName(m_host, BpMapFogClassPath);
                if (!fogCls) fogCls = LoadClassBlockingSafe(m_host, BpMapFogClassPath);
                if (!fogCls) fogCls = ResolveClassByPathOrName(m_host, RegionalMapFogClassPath, TEXT("RegionalMapFog"));

                UObject* fogMat = nullptr;
                if (ksl) {
                    try {
                        FnCall loadFogMat(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                        loadFogMat.SoftObject(TEXT("Asset"), RegionalMapFogMaterialPath).Invoke();
                        fogMat = loadFogMat.RetObj();
                    } catch (...) {}
                }

                if (fogCls) {
                    struct InternalFogSpawnScope {
                        bool& Flag;
                        bool Prev;
                        explicit InternalFogSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
                        ~InternalFogSpawnScope() { Flag = Prev; }
                    } fogSpawnScope(m_spawningInternalActor);

                    FRotator bgBoxRot{};
                    if (auto* bgBox = GetObjectProp(spawnedBg, TEXT("AreaBounds")); IsLiveObject(bgBox)) {
                        try {
                            FnCall rCall(m_host, bgBox, TEXT("/Script/Engine.SceneComponent:K2_GetComponentRotation"));
                            rCall.Invoke();
                            bgBoxRot = rCall.RetRotator();
                        } catch (...) {}
                    }
                    FRotator bgViewRot{};
                    bool haveBgViewRot = false;
                    if (auto* bgView = GetObjectProp(spawnedBg, TEXT("AreaMapView")); IsLiveObject(bgView)) {
                        try {
                            FnCall rCall(m_host, bgView, TEXT("/Script/Engine.SceneComponent:K2_GetComponentRotation"));
                            rCall.Invoke();
                            bgViewRot = rCall.RetRotator();
                            haveBgViewRot = true;
                        } catch (...) {}
                    }

                    spawnedFog = SpawnActorSafe(m_host, world, fogCls, targetCenter, FRotator{}, [&](AActor* fogActor) {
                        fogActor->SetFlags(RF_Transient);
                        SetBoolProp(fogActor, TEXT("bSkipSpudStore"), true);
                        try {
                            FnCall(m_host, fogActor, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke();
                        } catch (...) {}
                        try {
                            FnCall(m_host, fogActor, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke();
                        } catch (...) {}
                        if (IsLiveObject(fogMat)) {
                            SetObjectProp(fogActor, TEXT("FogMaterial"), fogMat);
                        }
                        if (auto* fogBox = GetObjectProp(fogActor, TEXT("AreaBounds")); IsLiveObject(fogBox)) {
                            try {
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                                    .UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                            } catch (...) {}
                            try {
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:K2_SetWorldRotation"))
                                    .Rotator(TEXT("NewRotation"), bgBoxRot).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                            } catch (...) {}
                            FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                                .Vector(TEXT("NewLocation"), targetCenter).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                            FnCall(m_host, fogBox, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                                .Vector(TEXT("InBoxExtent"), targetHalfExtent).Bool(TEXT("bUpdateOverlaps"), false).Invoke();
                        }
                    });

                    if (IsLiveObject(spawnedFog)) {
                        if (auto* fogBox = GetObjectProp(spawnedFog, TEXT("AreaBounds")); IsLiveObject(fogBox)) {
                            try {
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:K2_SetWorldRotation"))
                                    .Rotator(TEXT("NewRotation"), bgBoxRot).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                            } catch (...) {}
                            auto fogCenter = readVec(fogBox, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                            auto fogScaled = readVec(fogBox, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                            if (std::abs(fogCenter.X() - targetCenter.X()) > 1.0
                                || std::abs(fogCenter.Y() - targetCenter.Y()) > 1.0
                                || std::abs(fogScaled.X() - halfW) > 1.0
                                || std::abs(fogScaled.Y() - halfH) > 1.0) {
                                const auto rawExt = readVec(fogBox, TEXT("/Script/Engine.BoxComponent:GetUnscaledBoxExtent"));
                                const double sx = (fogScaled.X() > 0.0 && rawExt.X() > 0.0) ? (rawExt.X() / fogScaled.X()) : 1.0;
                                const double sy = (fogScaled.Y() > 0.0 && rawExt.Y() > 0.0) ? (rawExt.Y() / fogScaled.Y()) : 1.0;
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                                    .Vector(TEXT("NewLocation"), targetCenter).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                                    .Vector(TEXT("InBoxExtent"), FVector(halfW * sx, halfH * sy, halfZ))
                                    .Bool(TEXT("bUpdateOverlaps"), true).Invoke();
                            }
                        }
                        if (auto* fogView = GetObjectProp(spawnedFog, TEXT("AreaMapView")); IsLiveObject(fogView)) {
                            try {
                                FnCall(m_host, fogView, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                                    .UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                            } catch (...) {}
                            try {
                                FnCall(m_host, fogView, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                                    .Vector(TEXT("NewLocation"), targetCenter).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                            } catch (...) {}
                            if (haveBgViewRot) {
                                try {
                                    FnCall(m_host, fogView, TEXT("/Script/Engine.SceneComponent:K2_SetWorldRotation"))
                                        .Rotator(TEXT("NewRotation"), bgViewRot).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                                } catch (...) {}
                            }
                            if (auto* bgView = GetObjectProp(spawnedBg, TEXT("AreaMapView")); IsLiveObject(bgView)) {
                                try {
                                    float vx = static_cast<float>(halfW), vy = static_cast<float>(halfH);
                                    if (auto* getVe = bgView->GetFunctionByNameInChain(TEXT("GetViewExtent"))) {
                                        FnCall gv(bgView, getVe);
                                        gv.Invoke();
                                        for (auto* p : TFieldRange<FProperty>(getVe, EFieldIterationFlags::Default)) {
                                            if (!p || !p->HasAnyPropertyFlags(CPF_Parm)) continue;
                                            if (auto* np = CastField<FNumericProperty>(p)) {
                                                const auto nm = p->GetName();
                                                if (nm.find(STR("X")) != RC::StringType::npos) vx = static_cast<float>(np->GetFloatingPointPropertyValue(gv.ParamPtr(nm.c_str())));
                                                else if (nm.find(STR("Y")) != RC::StringType::npos) vy = static_cast<float>(np->GetFloatingPointPropertyValue(gv.ParamPtr(nm.c_str())));
                                            }
                                        }
                                    }
                                    if (auto* setVe = fogView->GetFunctionByNameInChain(TEXT("SetViewExtent"))) {
                                        FnCall sv(fogView, setVe);
                                        for (auto* p : TFieldRange<FProperty>(setVe, EFieldIterationFlags::Default)) {
                                            if (!p || !p->HasAnyPropertyFlags(CPF_Parm) || p->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
                                            const auto nm = p->GetName();
                                            if (nm.find(STR("X")) != RC::StringType::npos) sv.Float(nm.c_str(), vx);
                                            else if (nm.find(STR("Y")) != RC::StringType::npos) sv.Float(nm.c_str(), vy);
                                        }
                                        sv.Invoke();
                                    }
                                } catch (...) {}
                            }
                        }
                    }
                }
            } catch (const std::exception& fogErr) {
                LogVerbose(std::format("Fog actor spawn skipped for map layer '{}': {}", item.Key, fogErr.what()));
                spawnedFog = nullptr;
            }

            SpawnedMapLayer layerRec;
            layerRec.Actor = MakeWeak(spawnedBg);
            if (IsLiveObject(spawnedFog)) layerRec.FogActor = MakeWeak(spawnedFog);
            layerRec.SourceTexture = MakeWeak(tex);
            layerRec.Key = item.Key;
            layerRec.Texture = item.Layer.Texture;
            layerRec.Min = item.Layer.Min;
            layerRec.Max = item.Layer.Max;
            layerRec.Order = item.Layer.Order;
            layerRec.ZOrder = layerZOrder;
            m_spawnedMapLayers.push_back(std::move(layerRec));
            ++spawnedRank;

            LogInfo(std::format(
                "Landmass map layer '{}' ('{}', {}x{} px, order={}, zOrder={}) registered over [{:.0f}, {:.0f}]..[{:.0f}, {:.0f}].",
                item.Key, item.Layer.Texture, width, height, item.Layer.Order, layerZOrder,
                item.Layer.Min.X, item.Layer.Min.Y, item.Layer.Max.X, item.Layer.Max.Y));
        } catch (const std::exception& err) {
            LogWarn(std::format("Landmass map layer '{}' ('{}') was skipped: {}",
                item.Key, item.Layer.Texture, err.what()));
        }
    }

    m_mapLayersRetryCount = 0;
    m_syncedLayersSignature = std::move(signature);
    RefreshMapLayerPresentation(world);
    if (!m_spawnedRegions.empty()) {
        try { SyncFogOfWar(world); } catch (...) {}
    }
}

namespace {

uint8_t ResolveReflectedEnumByte(FProperty* prop, std::string_view wanted, uint8_t fallback) {
    UEnum* e = nullptr;
    if (auto* ep = CastField<FEnumProperty>(prop)) e = ep->GetEnum();
    else if (auto* bp = CastField<FByteProperty>(prop)) e = bp->GetEnum().Get();
    if (e) {
        const auto lowWanted = ToLowerAscii(std::string(wanted));
        for (const auto& pair : e->GetEnumNames()) {
            auto nm = ToLowerAscii(RC::to_string(pair.Key.ToString()));
            if (const auto sep = nm.rfind("::"); sep != std::string::npos) nm = nm.substr(sep + 2);
            if (nm == lowWanted) return static_cast<uint8_t>(pair.Value);
        }
    }
    return fallback;
}

void SetObjectEnumByteProp(UObject* obj, const TCHAR* propName, std::string_view enumEntryName, uint8_t fallback) noexcept {
    if (!obj || !propName) return;
    auto* prop = FindProp(obj->GetClassPrivate(), propName);
    if (!prop) return;
    const uint8_t val = ResolveReflectedEnumByte(prop, enumEntryName, fallback);
    if (auto* bp = CastField<FByteProperty>(prop)) {
        bp->SetPropertyValue(bp->ContainerPtrToValuePtr<void>(obj), val);
    } else if (auto* ep = CastField<FEnumProperty>(prop)) {
        if (auto* u = ep->GetUnderlyingProperty()) {
            u->SetIntPropertyValue(prop->ContainerPtrToValuePtr<void>(obj), static_cast<uint64_t>(val));
        }
    }
}

void WriteStructVec2(UStruct* st, void* ptr, double x, double y) noexcept {
    if (!st || !ptr) return;
    if (auto* px = CastField<FNumericProperty>(FindProp(st, TEXT("X")))) {
        px->SetFloatingPointPropertyValue(px->ContainerPtrToValuePtr<void>(ptr), x);
    }
    if (auto* py = CastField<FNumericProperty>(FindProp(st, TEXT("Y")))) {
        py->SetFloatingPointPropertyValue(py->ContainerPtrToValuePtr<void>(ptr), y);
    }
}

void WriteStructLinearColor(UStruct* st, void* ptr, double r, double g, double b, double a) noexcept {
    if (!st || !ptr) return;
    for (const auto& [cn, cv] : std::array<std::pair<const TCHAR*, double>, 4>{{{TEXT("R"), r}, {TEXT("G"), g}, {TEXT("B"), b}, {TEXT("A"), a}}}) {
        if (auto* pc = CastField<FNumericProperty>(FindProp(st, cn))) {
            pc->SetFloatingPointPropertyValue(pc->ContainerPtrToValuePtr<void>(ptr), cv);
        }
    }
}

} // namespace

UObject* RegionBridgeRuntime::CreateFogMaskRenderTarget(UWorld* world, int32_t width, int32_t height) {
    if (!IsLiveObject(world) || width < 4 || height < 4) return nullptr;
    auto* renderLib = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetRenderingLibrary"));
    if (!renderLib) return nullptr;

    try {
        FnCall createRt(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:CreateRenderTarget2D"));
        createRt.Obj(TEXT("WorldContextObject"), world)
                .Int32(TEXT("Width"), 4)
                .Int32(TEXT("Height"), 4);
        if (auto* fmtProp = createRt.Param(TEXT("Format"))) {
            createRt.UInt8(TEXT("Format"), ResolveReflectedEnumByte(fmtProp, "RTF_RGBA8", 2));
        }
        if (FindProp(renderLib->GetFunctionByNameInChain(TEXT("CreateRenderTarget2D")), TEXT("ClearColor"))) {
            UStruct* ccSt = nullptr;
            if (void* ccPtr = createRt.RawOutStruct(TEXT("ClearColor"), ccSt)) {
                WriteStructLinearColor(ccSt, ccPtr, 0.0, 0.0, 0.0, 0.0);
            }
        }
        if (FindProp(renderLib->GetFunctionByNameInChain(TEXT("CreateRenderTarget2D")), TEXT("bAutoGenerateMipMaps"))) {
            createRt.Bool(TEXT("bAutoGenerateMipMaps"), false);
        }
        if (FindProp(renderLib->GetFunctionByNameInChain(TEXT("CreateRenderTarget2D")), TEXT("bSupportUAVs"))) {
            createRt.Bool(TEXT("bSupportUAVs"), false);
        }
        createRt.Invoke();
        UObject* rt = createRt.RetObj();
        if (!IsLiveObject(rt)) return nullptr;

        // Configure exact linear point-sampled clamped sampler state so RegionId*8/255 values never gamma-shift or blur.
        SetBoolProp(rt, TEXT("SRGB"), false);
        SetBoolProp(rt, TEXT("bForceLinearGamma"), true);
        SetFloatProp(rt, TEXT("TargetGamma"), 1.0f);
        SetObjectEnumByteProp(rt, TEXT("Filter"), "TF_Nearest", 0);
        SetObjectEnumByteProp(rt, TEXT("AddressX"), "TA_Clamp", 2);
        SetObjectEnumByteProp(rt, TEXT("AddressY"), "TA_Clamp", 2);

        FnCall resizeRt(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ResizeRenderTarget2D"));
        resizeRt.Obj(TEXT("TextureRenderTarget"), rt)
                .Int32(TEXT("Width"), width)
                .Int32(TEXT("Height"), height)
                .Invoke();

        RegisterManagedObject(world, rt);
        return rt;
    } catch (...) {
        return nullptr;
    }
}

void RegionBridgeRuntime::ReleaseFogRenderTarget(UObject* rt) noexcept {
    if (!rt) return;
    UnregisterManagedObject(rt);
    if (!IsLiveObject(rt)) return;
    if (auto* renderLib = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetRenderingLibrary"))) {
        try {
            FnCall(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ReleaseRenderTarget2D"))
                .Obj(TEXT("TextureRenderTarget"), rt).Invoke();
        } catch (...) {}
    }
}

UObject* RegionBridgeRuntime::FindStockMainlandMapFog(UWorld* world) const {
    if (!IsLiveObject(world)) return nullptr;
    auto* fogCls = ResolveClassByPathOrName(m_host, RegionalMapFogClassPath, TEXT("RegionalMapFog"));
    if (!fogCls) fogCls = ResolveClassByPathOrName(m_host, BpMapFogClassPath, TEXT("BP_MapFog_C"));
    if (!fogCls) return nullptr;

    for (auto* cand : HostGetObjectsOfClass(m_host, fogCls)) {
        if (!IsLiveObject(cand) || !InWorld(cand, world)) continue;
        if (cand->HasAnyFlags(RF_Transient)) continue;
        const bool isCustomLayerFog = std::any_of(m_spawnedMapLayers.begin(), m_spawnedMapLayers.end(),
            [&](const SpawnedMapLayer& l) { return ResolveWeak(l.FogActor) == cand; });
        if (isCustomLayerFog) continue;
        return cand;
    }
    return nullptr;
}

void RegionBridgeRuntime::ResetMainlandFog(UWorld* expectedWorld) noexcept {
    if (auto* fogActor = ResolveWeak(m_savedMainlandFog.FogActor);
        IsLiveObject(fogActor) && (!expectedWorld || InWorld(fogActor, expectedWorld))) {
        if (m_savedMainlandFog.BoundsModified) {
            if (auto* box = GetObjectProp(fogActor, TEXT("AreaBounds")); IsLiveObject(box)) {
                try {
                    FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                        .Vector(TEXT("NewLocation"), m_savedMainlandFog.OriginalCenter)
                        .Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                    FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                        .Vector(TEXT("InBoxExtent"), m_savedMainlandFog.OriginalUnscaledExtent)
                        .Bool(TEXT("bUpdateOverlaps"), true).Invoke();
                } catch (...) {}
            }
            if (m_savedMainlandFog.HasOriginalViewExtent) {
                if (auto* fogView = GetObjectProp(fogActor, TEXT("AreaMapView")); IsLiveObject(fogView)) {
                    try {
                        FnCall(m_host, fogView, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                            .Vector(TEXT("NewLocation"), m_savedMainlandFog.OriginalCenter)
                            .Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                        if (auto* setVe = fogView->GetFunctionByNameInChain(TEXT("SetViewExtent"))) {
                            FnCall sv(fogView, setVe);
                            for (auto* p : TFieldRange<FProperty>(setVe, EFieldIterationFlags::Default)) {
                                if (!p || !p->HasAnyPropertyFlags(CPF_Parm) || p->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
                                const auto nm = p->GetName();
                                if (nm.find(STR("X")) != RC::StringType::npos) sv.Float(nm.c_str(), m_savedMainlandFog.OriginalViewExtentX);
                                else if (nm.find(STR("Y")) != RC::StringType::npos) sv.Float(nm.c_str(), m_savedMainlandFog.OriginalViewExtentY);
                            }
                            sv.Invoke();
                        }
                    } catch (...) {}
                }
            }
        }

        // Restore stock T_Map_Regions_painted on any live mainland fog widget MID.
        if (auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"))) {
            try {
                FnCall loadPainted(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                loadPainted.SoftObject(TEXT("Asset"), StockRegionsPaintedTexturePath).Invoke();
                if (UObject* stockTex = loadPainted.RetObj(); IsLiveObject(stockTex)) {
                    if (auto* fogWidgetCls = ResolveClassByPathOrName(m_host, DominionMinimapFogBpClassPath, TEXT("WBP_Dominion_MinimapInternalFog_C"))) {
                        const FName regionTexParam(TEXT("Region Texture"), FNAME_Add);
                        for (auto* w : HostGetObjectsOfClass(m_host, fogWidgetCls)) {
                            if (!IsLiveObject(w) || GetObjectProp(w, TEXT("MapFog")) != fogActor) continue;
                            if (auto* mid = GetObjectProp(w, TEXT("FogMatInst")); IsLiveObject(mid)) {
                                FnCall(m_host, mid, TEXT("/Script/Engine.MaterialInstanceDynamic:SetTextureParameterValue"))
                                    .Name(TEXT("ParameterName"), regionTexParam)
                                    .Obj(TEXT("Value"), stockTex)
                                    .Invoke();
                            }
                        }
                    }
                }
            } catch (...) {}
        }
    }

    if (auto* rt = ResolveWeak(m_mainlandFogRT); IsLiveObject(rt) && (!expectedWorld || InWorld(rt, expectedWorld) || true)) {
        ReleaseFogRenderTarget(rt);
    }
    if (auto* scratch = ResolveWeak(m_fogAlphaScratchRT); IsLiveObject(scratch)) {
        ReleaseFogRenderTarget(scratch);
    }
    m_mainlandFogRT.Reset();
    m_fogAlphaScratchRT.Reset();
    m_savedMainlandFog = {};
    m_mainlandFogActive = false;
}

void RegionBridgeRuntime::RefreshFogPresentation(UWorld* world) {
    if (!IsLiveObject(world)) return;

    UObject* stockFog = m_mainlandFogActive ? FindStockMainlandMapFog(world) : nullptr;
    UObject* mainlandRT = m_mainlandFogActive ? ResolveWeak(m_mainlandFogRT) : nullptr;

    std::vector<std::pair<UObject*, UObject*>> desiredBindings;
    if (IsLiveObject(stockFog) && IsLiveObject(mainlandRT)) {
        desiredBindings.emplace_back(stockFog, mainlandRT);
    }
    for (const auto& layer : m_spawnedMapLayers) {
        UObject* fogActor = ResolveWeak(layer.FogActor);
        UObject* fogRT = ResolveWeak(layer.FogRT);
        if (IsLiveObject(fogActor) && InWorld(fogActor, world) && IsLiveObject(fogRT)) {
            desiredBindings.emplace_back(fogActor, fogRT);
        }
    }
    if (desiredBindings.empty()) return;

    if (auto* minimapCls = ResolveClassByPathOrName(m_host, DominionMinimapBpClassPath, TEXT("WBP_DominionMinimap_C"))) {
        auto* fogsProp = CastField<FArrayProperty>(FindProp(minimapCls, TEXT("Fogs")));
        auto* elemObjProp = fogsProp ? CastField<FObjectPropertyBase>(fogsProp->GetInner()) : nullptr;
        for (auto* minimap : HostGetObjectsOfClass(m_host, minimapCls)) {
            if (!IsLiveObject(minimap) || !InWorld(minimap, world)) continue;
            std::vector<std::pair<UObject*, UObject*>> existingWidgets;
            if (fogsProp && elemObjProp && elemObjProp->GetElementSize() == sizeof(UObject*)) {
                try {
                    UECustom::FScriptArrayHelper helper(fogsProp->ContainerPtrToValuePtr<void>(minimap), fogsProp);
                    helper.ForEachElement([&](void* elem) {
                        if (!elem) return;
                        UObject* w = ReadObjPtr(elemObjProp, elem);
                        if (!IsLiveObject(w)) return;
                        existingWidgets.emplace_back(GetObjectProp(w, TEXT("MapFog")), w);
                    });
                } catch (...) {}
            }
            for (const auto& [fogActor, _] : desiredBindings) {
                size_t matchCount = 0;
                for (const auto& [existingFog, fogWidget] : existingWidgets) {
                    if (existingFog != fogActor) continue;
                    ++matchCount;
                    if (matchCount > 1 && IsLiveObject(fogWidget)) {
                        try {
                            if (auto* rmFn = fogWidget->GetFunctionByNameInChain(TEXT("RemoveFromParent"))) {
                                FnCall(fogWidget, rmFn).Invoke();
                            }
                        } catch (...) {}
                    }
                }
                if (matchCount == 0) {
                    InvokeSingleObjectFunction(minimap, TEXT("AddMapFog"), fogActor);
                }
            }
        }
    }

    if (auto* fogWidgetCls = ResolveClassByPathOrName(m_host, DominionMinimapFogBpClassPath, TEXT("WBP_Dominion_MinimapInternalFog_C"))) {
        const FName regionTexParam(TEXT("Region Texture"), FNAME_Add);
        for (auto* fogWidget : HostGetObjectsOfClass(m_host, fogWidgetCls)) {
            if (!IsLiveObject(fogWidget) || !InWorld(fogWidget, world)) continue;
            UObject* linkedFog = GetObjectProp(fogWidget, TEXT("MapFog"));
            if (!IsLiveObject(linkedFog)) continue;
            UObject* mid = GetObjectProp(fogWidget, TEXT("FogMatInst"));
            if (!IsLiveObject(mid)) continue;
            for (const auto& [fogActor, fogRT] : desiredBindings) {
                if (fogActor != linkedFog) continue;
                try {
                    FnCall(m_host, mid, TEXT("/Script/Engine.MaterialInstanceDynamic:SetTextureParameterValue"))
                        .Name(TEXT("ParameterName"), regionTexParam)
                        .Obj(TEXT("Value"), fogRT)
                        .Invoke();
                } catch (...) {}
                break;
            }
        }
    }
}

void RegionBridgeRuntime::SyncFogOfWar(UWorld* world) {
    if (!IsLiveObject(world)) return;
    if (!FindLocalPlayerLocation(m_host, world).has_value()) return;

    // Ensure persisted discovery state is loaded for the local character before rendering fog masks.
    {
        auto* fogClass = ResolveClassByPathOrName(m_host, RevealedMapFogComponentClassPath, TEXT("RevealedMapFogComponent"));
        const auto fogComponents = fogClass ? HostGetObjectsOfClass(m_host, fogClass) : std::vector<UObject*>{};
        auto [_, primaryFog] = FindLocalMapUIAndFog(m_host, world, fogComponents);
        if (primaryFog) {
            EnsureDiscoveredRegionsLoaded(world, primaryFog);
        }
    }

    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    auto* renderLib = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetRenderingLibrary"));
    if (!ksl || !renderLib) return;

    auto ensureScratchRT = [&](int32_t w, int32_t h) -> UObject* {
        UObject* scratch = ResolveWeak(m_fogAlphaScratchRT);
        if (!IsLiveObject(scratch)) {
            scratch = CreateFogMaskRenderTarget(world, w, h);
            if (IsLiveObject(scratch)) m_fogAlphaScratchRT = MakeWeak(scratch);
            return scratch;
        }
        try {
            FnCall(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ResizeRenderTarget2D"))
                .Obj(TEXT("TextureRenderTarget"), scratch)
                .Int32(TEXT("Width"), w)
                .Int32(TEXT("Height"), h)
                .Invoke();
        } catch (...) {}
        return scratch;
    };

    auto clearRT = [&](UObject* rt, double r, double g, double b, double a) {
        FnCall clearCall(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ClearRenderTarget2D"));
        clearCall.Obj(TEXT("WorldContextObject"), world).Obj(TEXT("TextureRenderTarget"), rt);
        if (FindProp(renderLib->GetFunctionByNameInChain(TEXT("ClearRenderTarget2D")), TEXT("ClearColor"))) {
            UStruct* ccSt = nullptr;
            if (void* ccPtr = clearCall.RawOutStruct(TEXT("ClearColor"), ccSt)) {
                WriteStructLinearColor(ccSt, ccPtr, r, g, b, a);
            }
        }
        clearCall.Invoke();
    };

    auto drawCanvasPass = [&](UObject* rt, const std::function<void(UObject* canvas)>& body) {
        FnCall beginDraw(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:BeginDrawCanvasToRenderTarget"));
        beginDraw.Obj(TEXT("WorldContextObject"), world).Obj(TEXT("TextureRenderTarget"), rt).Invoke();
        UObject* canvas = beginDraw.OutObj(TEXT("Canvas"));
        UStruct* ctxStruct = nullptr;
        void* srcCtx = beginDraw.RawOutStruct(TEXT("Context"), ctxStruct);
        auto* srcCtxProp = CastField<FStructProperty>(beginDraw.Param(TEXT("Context")));

        FnCall endDraw(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:EndDrawCanvasToRenderTarget"));
        endDraw.Obj(TEXT("WorldContextObject"), world);
        UStruct* dstCtxStruct = nullptr;
        void* dstCtx = endDraw.RawOutStruct(TEXT("Context"), dstCtxStruct);
        auto* dstCtxProp = CastField<FStructProperty>(endDraw.Param(TEXT("Context")));
        if (!srcCtx || !dstCtx || !srcCtxProp || !dstCtxProp || srcCtxProp->GetElementSize() != dstCtxProp->GetElementSize()) {
            throw std::runtime_error("DrawToRenderTargetContext layout mismatch");
        }
        std::memcpy(dstCtx, srcCtx, static_cast<size_t>(srcCtxProp->GetElementSize()));
        std::memset(srcCtx, 0, static_cast<size_t>(srcCtxProp->GetElementSize()));

        try {
            if (IsLiveObject(canvas)) body(canvas);
        } catch (...) {
            try { endDraw.Invoke(); } catch (...) {}
            throw;
        }
        endDraw.Invoke();
    };

    auto drawQuadTexture = [&](UObject* canvas, UObject* tex, double sx, double sy, double sw, double sh, std::string_view blendName, uint8_t blendFallback) {
        FnCall draw(m_host, canvas, TEXT("/Script/Engine.Canvas:K2_DrawTexture"));
        draw.Obj(TEXT("RenderTexture"), tex);
        UStruct* st = nullptr;
        WriteStructVec2(st, draw.RawOutStruct(TEXT("ScreenPosition"), st), sx, sy);
        WriteStructVec2(st, draw.RawOutStruct(TEXT("ScreenSize"), st), sw, sh);
        WriteStructVec2(st, draw.RawOutStruct(TEXT("CoordinatePosition"), st), 0.0, 0.0);
        WriteStructVec2(st, draw.RawOutStruct(TEXT("CoordinateSize"), st), 1.0, 1.0);
        WriteStructLinearColor(st, draw.RawOutStruct(TEXT("RenderColor"), st), 1.0, 1.0, 1.0, 1.0);
        if (auto* bmProp = draw.Param(TEXT("BlendMode"))) {
            draw.UInt8(TEXT("BlendMode"), ResolveReflectedEnumByte(bmProp, blendName, blendFallback));
        }
        draw.Float(TEXT("Rotation"), 0.0f);
        WriteStructVec2(st, draw.RawOutStruct(TEXT("PivotPoint"), st), 0.5, 0.5);
        draw.Invoke();
    };

    auto drawRegionTriangles = [&](
        UObject* canvas,
        const std::vector<FogMath::Triangle2D>& worldTris,
        double boundsMinX, double boundsMinY, double boundsMaxX, double boundsMaxY,
        int32_t rtW, int32_t rtH,
        double r, double g, double b, double a)
    {
        if (worldTris.empty()) return;
        FnCall drawTri(m_host, canvas, TEXT("/Script/Engine.Canvas:K2_DrawTriangle"));
        drawTri.Obj(TEXT("RenderTexture"), nullptr);
        auto* trisProp = CastField<FArrayProperty>(drawTri.Param(TEXT("Triangles")));
        auto* triStructProp = trisProp ? CastField<FStructProperty>(trisProp->GetInner()) : nullptr;
        UStruct* triStruct = triStructProp ? triStructProp->GetStruct().Get() : nullptr;
        if (!trisProp || !triStruct) return;

        auto* v0Pos = CastField<FStructProperty>(FindProp(triStruct, TEXT("V0_Pos")));
        auto* v0Uv  = CastField<FStructProperty>(FindProp(triStruct, TEXT("V0_UV")));
        auto* v0Col = CastField<FStructProperty>(FindProp(triStruct, TEXT("V0_Color")));
        auto* v1Pos = CastField<FStructProperty>(FindProp(triStruct, TEXT("V1_Pos")));
        auto* v1Uv  = CastField<FStructProperty>(FindProp(triStruct, TEXT("V1_UV")));
        auto* v1Col = CastField<FStructProperty>(FindProp(triStruct, TEXT("V1_Color")));
        auto* v2Pos = CastField<FStructProperty>(FindProp(triStruct, TEXT("V2_Pos")));
        auto* v2Uv  = CastField<FStructProperty>(FindProp(triStruct, TEXT("V2_UV")));
        auto* v2Col = CastField<FStructProperty>(FindProp(triStruct, TEXT("V2_Color")));
        if (!v0Pos || !v0Col || !v1Pos || !v1Col || !v2Pos || !v2Col) return;

        UECustom::FScriptArrayHelper helper(drawTri.ParamPtr(TEXT("Triangles")), trisProp);
        for (const auto& tri : worldTris) {
            UECustom::FManagedValue elem;
            helper.InitializeValue(elem);
            void* raw = elem.GetData();

            const auto uv0 = FogMath::WorldToBoundsUV(tri[0].first, tri[0].second, boundsMinX, boundsMinY, boundsMaxX, boundsMaxY);
            const auto uv1 = FogMath::WorldToBoundsUV(tri[1].first, tri[1].second, boundsMinX, boundsMinY, boundsMaxX, boundsMaxY);
            const auto uv2 = FogMath::WorldToBoundsUV(tri[2].first, tri[2].second, boundsMinX, boundsMinY, boundsMaxX, boundsMaxY);

            WriteStructVec2(v0Pos->GetStruct().Get(), v0Pos->ContainerPtrToValuePtr<void>(raw), uv0.first * rtW, uv0.second * rtH);
            WriteStructVec2(v1Pos->GetStruct().Get(), v1Pos->ContainerPtrToValuePtr<void>(raw), uv1.first * rtW, uv1.second * rtH);
            WriteStructVec2(v2Pos->GetStruct().Get(), v2Pos->ContainerPtrToValuePtr<void>(raw), uv2.first * rtW, uv2.second * rtH);
            if (v0Uv) WriteStructVec2(v0Uv->GetStruct().Get(), v0Uv->ContainerPtrToValuePtr<void>(raw), 0.5, 0.5);
            if (v1Uv) WriteStructVec2(v1Uv->GetStruct().Get(), v1Uv->ContainerPtrToValuePtr<void>(raw), 0.5, 0.5);
            if (v2Uv) WriteStructVec2(v2Uv->GetStruct().Get(), v2Uv->ContainerPtrToValuePtr<void>(raw), 0.5, 0.5);
            WriteStructLinearColor(v0Col->GetStruct().Get(), v0Col->ContainerPtrToValuePtr<void>(raw), r, g, b, a);
            WriteStructLinearColor(v1Col->GetStruct().Get(), v1Col->ContainerPtrToValuePtr<void>(raw), r, g, b, a);
            WriteStructLinearColor(v2Col->GetStruct().Get(), v2Col->ContainerPtrToValuePtr<void>(raw), r, g, b, a);

            helper.Add(elem);
        }
        drawTri.Invoke();
    };

    auto prepareInvertedAlphaScratch = [&](UObject* alphaSourceTex, int32_t rtW, int32_t rtH) -> UObject* {
        if (!IsLiveObject(alphaSourceTex)) return nullptr;
        UObject* scratch = ensureScratchRT(rtW, rtH);
        if (!IsLiveObject(scratch)) return nullptr;
        // Clear to A=1, then BLEND_AlphaHoldout multiplies Dst.A by (1 - Src.A) -> Scratch.A = 1 - SourceAlpha.
        clearRT(scratch, 0.0, 0.0, 0.0, 1.0);
        drawCanvasPass(scratch, [&](UObject* canvas) {
            drawQuadTexture(canvas, alphaSourceTex, 0.0, 0.0, static_cast<double>(rtW), static_cast<double>(rtH), "BLEND_AlphaHoldout", 7);
        });
        return scratch;
    };

    auto regionCoveredByCustomLayer = [&](const SpawnedRegion& reg) -> bool {
        const double cx = (reg.MinX + reg.MaxX) * 0.5;
        const double cy = (reg.MinY + reg.MaxY) * 0.5;
        for (const auto& layer : m_spawnedMapLayers) {
            if (!IsLiveObject(ResolveWeak(layer.FogActor))) continue;
            if (cx >= layer.Min.X && cx <= layer.Max.X && cy >= layer.Min.Y && cy <= layer.Max.Y) {
                return true;
            }
        }
        return false;
    };

    // 1. Custom Landmass MapLayers Fog of War
    for (auto& layer : m_spawnedMapLayers) {
        UObject* fogActor = ResolveWeak(layer.FogActor);
        if (!IsLiveObject(fogActor) || !InWorld(fogActor, world)) continue;

        std::vector<FogMath::Triangle2D> undiscTris;
        std::vector<FogMath::Triangle2D> discTris;
        for (const auto& reg : m_spawnedRegions) {
            if (reg.MaxX <= layer.Min.X || reg.MinX >= layer.Max.X
                || reg.MaxY <= layer.Min.Y || reg.MinY >= layer.Max.Y) {
                continue;
            }
            auto tris = FogMath::BuildRegionWorldTriangles(reg.MinX, reg.MinY, reg.MaxX, reg.MaxY, reg.Polygon);
            auto& bucket = reg.Discovered ? discTris : undiscTris;
            bucket.insert(bucket.end(), tris.begin(), tris.end());
        }

        const double spanX = std::max(1.0, layer.Max.X - layer.Min.X);
        const double spanY = std::max(1.0, layer.Max.Y - layer.Min.Y);
        constexpr int32_t kLayerFogMaxRes = 1024;
        const int32_t rtW = (spanX >= spanY)
            ? kLayerFogMaxRes
            : std::clamp(static_cast<int32_t>(std::lround(kLayerFogMaxRes * (spanX / spanY))), 64, kLayerFogMaxRes);
        const int32_t rtH = (spanY >= spanX)
            ? kLayerFogMaxRes
            : std::clamp(static_cast<int32_t>(std::lround(kLayerFogMaxRes * (spanY / spanX))), 64, kLayerFogMaxRes);

        UObject* fogRT = ResolveWeak(layer.FogRT);
        if (!IsLiveObject(fogRT)) {
            fogRT = CreateFogMaskRenderTarget(world, rtW, rtH);
            if (!IsLiveObject(fogRT)) continue;
            layer.FogRT = MakeWeak(fogRT);
        }

        try {
            clearRT(fogRT, 0.0, 0.0, 0.0, 0.0);
            if (!undiscTris.empty()) {
                UObject* scratch = prepareInvertedAlphaScratch(ResolveWeak(layer.SourceTexture), rtW, rtH);
                drawCanvasPass(fogRT, [&](UObject* canvas) {
                    drawRegionTriangles(canvas, undiscTris, layer.Min.X, layer.Min.Y, layer.Max.X, layer.Max.Y, rtW, rtH, 0.0, 0.0, 1.0, 1.0);
                    if (!discTris.empty()) {
                        drawRegionTriangles(canvas, discTris, layer.Min.X, layer.Min.Y, layer.Max.X, layer.Max.Y, rtW, rtH, 0.0, 0.0, 0.0, 1.0);
                    }
                    if (IsLiveObject(scratch)) {
                        drawQuadTexture(canvas, scratch, 0.0, 0.0, static_cast<double>(rtW), static_cast<double>(rtH), "BLEND_AlphaHoldout", 7);
                    }
                });
            }
        } catch (const std::exception& err) {
            LogVerbose(std::format("Failed rendering Fog of War mask for layer '{}': {}", layer.Key, err.what()));
        }
    }

    // 2. Mainland Stock BP_MapFog_C Fog of War (for custom regions inside or extending Ashenfall)
    UObject* stockFog = FindStockMainlandMapFog(world);
    if (IsLiveObject(stockFog)) {
        auto* fogBox = GetObjectProp(stockFog, TEXT("AreaBounds"));
        if (IsLiveObject(fogBox)) {
            try {
                const auto readVec = [&](UObject* o, const TCHAR* fn) {
                    FnCall c(m_host, o, fn); c.Invoke(); return c.RetVector();
                };
                if (ResolveWeak(m_savedMainlandFog.FogActor) != stockFog) {
                    m_savedMainlandFog = {};
                    m_savedMainlandFog.FogActor = MakeWeak(stockFog);
                    m_savedMainlandFog.OriginalCenter = readVec(fogBox, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                    m_savedMainlandFog.OriginalUnscaledExtent = readVec(fogBox, TEXT("/Script/Engine.BoxComponent:GetUnscaledBoxExtent"));
                    if (auto* fogView = GetObjectProp(stockFog, TEXT("AreaMapView")); IsLiveObject(fogView)) {
                        if (auto* getVe = fogView->GetFunctionByNameInChain(TEXT("GetViewExtent"))) {
                            FnCall gv(fogView, getVe);
                            gv.Invoke();
                            for (auto* p : TFieldRange<FProperty>(getVe, EFieldIterationFlags::Default)) {
                                if (!p || !p->HasAnyPropertyFlags(CPF_Parm)) continue;
                                if (auto* np = CastField<FNumericProperty>(p)) {
                                    const auto nm = p->GetName();
                                    if (nm.find(STR("X")) != RC::StringType::npos) m_savedMainlandFog.OriginalViewExtentX = static_cast<float>(np->GetFloatingPointPropertyValue(gv.ParamPtr(nm.c_str())));
                                    else if (nm.find(STR("Y")) != RC::StringType::npos) m_savedMainlandFog.OriginalViewExtentY = static_cast<float>(np->GetFloatingPointPropertyValue(gv.ParamPtr(nm.c_str())));
                                    m_savedMainlandFog.HasOriginalViewExtent = true;
                                }
                            }
                        }
                    }
                }

                // If SyncMainlandAtlas expanded the stock MapBackground bounds, expand stockFog's bounds identically.
                UObject* atlasTex = ResolveWeak(m_mainlandAtlasReplacementTex);
                PS::MapProjection::Projection origProj{};
                bool hasExpandedAtlas = false;
                {
                    const std::lock_guard lock(m_atlasMutex);
                    if (m_originalAtlas.Valid() && m_originalAtlasWorld == RC::to_string(world->GetPathName()) && IsLiveObject(atlasTex)) {
                        origProj = m_originalAtlas;
                        hasExpandedAtlas = true;
                    }
                }

                if (hasExpandedAtlas) {
                    if (auto* mapBgCls = ResolveClassByPathOrName(m_host, MapBackgroundClassPath, TEXT("MapBackground"))) {
                        for (auto* bgCand : HostGetObjectsOfClass(m_host, mapBgCls)) {
                            if (!IsLiveObject(bgCand) || !InWorld(bgCand, world) || bgCand->HasAnyFlags(RF_Transient)) continue;
                            auto* bgBox = GetObjectProp(bgCand, TEXT("AreaBounds"));
                            if (!IsLiveObject(bgBox)) continue;
                            const auto bgCenter = readVec(bgBox, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                            const auto bgScaled = readVec(bgBox, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                            const auto fogScaled = readVec(fogBox, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                            const auto fogRaw = readVec(fogBox, TEXT("/Script/Engine.BoxComponent:GetUnscaledBoxExtent"));
                            if (bgScaled.X() > 0.0 && bgScaled.Y() > 0.0 && fogScaled.X() > 0.0 && fogScaled.Y() > 0.0) {
                                try {
                                    FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                                        .UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                                } catch (...) {}
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                                    .Vector(TEXT("NewLocation"), FVector(bgCenter.X(), bgCenter.Y(), m_savedMainlandFog.OriginalCenter.Z()))
                                    .Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                                FnCall(m_host, fogBox, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                                    .Vector(TEXT("InBoxExtent"), FVector(
                                        bgScaled.X() * fogRaw.X() / fogScaled.X(),
                                        bgScaled.Y() * fogRaw.Y() / fogScaled.Y(),
                                        fogRaw.Z()))
                                    .Bool(TEXT("bUpdateOverlaps"), true).Invoke();
                                if (auto* fogView = GetObjectProp(stockFog, TEXT("AreaMapView")); IsLiveObject(fogView)) {
                                    try {
                                        FnCall(m_host, fogView, TEXT("/Script/Engine.SceneComponent:SetMobility"))
                                            .UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                                        FnCall(m_host, fogView, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                                            .Vector(TEXT("NewLocation"), FVector(bgCenter.X(), bgCenter.Y(), m_savedMainlandFog.OriginalCenter.Z()))
                                            .Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                                        if (auto* setVe = fogView->GetFunctionByNameInChain(TEXT("SetViewExtent"))) {
                                            FnCall sv(fogView, setVe);
                                            for (auto* p : TFieldRange<FProperty>(setVe, EFieldIterationFlags::Default)) {
                                                if (!p || !p->HasAnyPropertyFlags(CPF_Parm) || p->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
                                                const auto nm = p->GetName();
                                                if (nm.find(STR("X")) != RC::StringType::npos) sv.Float(nm.c_str(), static_cast<float>(bgScaled.X()));
                                                else if (nm.find(STR("Y")) != RC::StringType::npos) sv.Float(nm.c_str(), static_cast<float>(bgScaled.Y()));
                                            }
                                            sv.Invoke();
                                        }
                                    } catch (...) {}
                                }
                                m_savedMainlandFog.BoundsModified = true;
                            }
                            break;
                        }
                    }
                }

                const auto fogCenter = readVec(fogBox, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                const auto fogScaled = readVec(fogBox, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                const double fogMinX = fogCenter.X() - fogScaled.X();
                const double fogMaxX = fogCenter.X() + fogScaled.X();
                const double fogMinY = fogCenter.Y() - fogScaled.Y();
                const double fogMaxY = fogCenter.Y() + fogScaled.Y();

                std::vector<FogMath::Triangle2D> undiscMainlandTris;
                std::vector<FogMath::Triangle2D> clearMainlandTris;
                for (const auto& reg : m_spawnedRegions) {
                    if (reg.MaxX <= fogMinX || reg.MinX >= fogMaxX
                        || reg.MaxY <= fogMinY || reg.MinY >= fogMaxY) {
                        continue;
                    }
                    auto tris = FogMath::BuildRegionWorldTriangles(reg.MinX, reg.MinY, reg.MaxX, reg.MaxY, reg.Polygon);
                    if (regionCoveredByCustomLayer(reg) || reg.Discovered) {
                        clearMainlandTris.insert(clearMainlandTris.end(), tris.begin(), tris.end());
                    } else {
                        undiscMainlandTris.insert(undiscMainlandTris.end(), tris.begin(), tris.end());
                    }
                }

                if (hasExpandedAtlas || !undiscMainlandTris.empty() || !clearMainlandTris.empty()) {
                    FnCall loadPainted(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                    loadPainted.SoftObject(TEXT("Asset"), StockRegionsPaintedTexturePath).Invoke();
                    UObject* paintedTex = loadPainted.RetObj();
                    if (IsLiveObject(paintedTex)) {
                        constexpr int32_t kMainlandFogRes = 2048;
                        UObject* mainlandRT = ResolveWeak(m_mainlandFogRT);
                        if (!IsLiveObject(mainlandRT)) {
                            mainlandRT = CreateFogMaskRenderTarget(world, kMainlandFogRes, kMainlandFogRes);
                            if (IsLiveObject(mainlandRT)) m_mainlandFogRT = MakeWeak(mainlandRT);
                        }
                        if (IsLiveObject(mainlandRT)) {
                            double subX = 0.0, subY = 0.0, subW = kMainlandFogRes, subH = kMainlandFogRes;
                            if (hasExpandedAtlas) {
                                const auto uvMin = FogMath::WorldToBoundsUV(
                                    origProj.Center.X - origProj.HalfWidth,
                                    origProj.Center.Y - origProj.HalfHeight,
                                    fogMinX, fogMinY, fogMaxX, fogMaxY);
                                const auto uvMax = FogMath::WorldToBoundsUV(
                                    origProj.Center.X + origProj.HalfWidth,
                                    origProj.Center.Y + origProj.HalfHeight,
                                    fogMinX, fogMinY, fogMaxX, fogMaxY);
                                subX = uvMin.first * kMainlandFogRes;
                                subY = uvMin.second * kMainlandFogRes;
                                subW = (uvMax.first - uvMin.first) * kMainlandFogRes;
                                subH = (uvMax.second - uvMin.second) * kMainlandFogRes;
                            }

                            UObject* atlasScratch = (hasExpandedAtlas && !undiscMainlandTris.empty())
                                ? prepareInvertedAlphaScratch(atlasTex, kMainlandFogRes, kMainlandFogRes)
                                : nullptr;

                            clearRT(mainlandRT, 0.0, 0.0, 0.0, 0.0);
                            drawCanvasPass(mainlandRT, [&](UObject* canvas) {
                                drawQuadTexture(canvas, paintedTex, subX, subY, subW, subH, "BLEND_Opaque", 0);
                                if (!undiscMainlandTris.empty()) {
                                    drawRegionTriangles(canvas, undiscMainlandTris, fogMinX, fogMinY, fogMaxX, fogMaxY, kMainlandFogRes, kMainlandFogRes, 0.0, 0.0, 1.0, 1.0);
                                }
                                if (!clearMainlandTris.empty()) {
                                    drawRegionTriangles(canvas, clearMainlandTris, fogMinX, fogMinY, fogMaxX, fogMaxY, kMainlandFogRes, kMainlandFogRes, 0.0, 0.0, 0.0, 1.0);
                                }
                                if (IsLiveObject(atlasScratch)) {
                                    drawQuadTexture(canvas, atlasScratch, 0.0, 0.0, kMainlandFogRes, kMainlandFogRes, "BLEND_AlphaHoldout", 7);
                                }
                            });
                            m_mainlandFogActive = true;
                        }
                    }
                }
            } catch (const std::exception& err) {
                LogVerbose(std::format("Mainland Fog of War sync skipped: {}", err.what()));
            }
        }
    }

    RefreshFogPresentation(world);
}

void RegionBridgeRuntime::SyncNativeRegions() {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    const bool explicitResync = m_oneShotResyncPending.exchange(false, std::memory_order_acq_rel);
    uint64_t currentRevision = 0;
    std::vector<PS::MapAreas::Area> areas;
    if (!FetchRegisteredAreas(currentRevision, areas)) {
        return;
    }
    if (areas.empty() && m_spawnedRegions.empty() && m_spawnedMapLayers.empty() && m_savedMapPanBounds.empty()) {
        m_eventDrivenActive = true;
        m_syncRetryRemaining = 0;
        return;
    }

    auto* world = FindActiveGameplayWorld(m_host);
    auto* previousWorld = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!world) {
        DestroyMapLayers(nullptr);
        ResetMainlandFog(nullptr);
        ResetAuxWorldState(nullptr);
        m_spawnedRegions.clear();
        m_localPlayerInPolygonVolumeKeys.clear();
        m_syncedWorld.Reset();
        m_syncedSubsystem.Reset();
        m_syncedRevision = 0;
        m_syncRetryRemaining = 0;
        return;
    }

    if (ResolveWeak(m_auxRuntimeWorld) != world) {
        ResetAuxWorldState(nullptr);
        m_auxRuntimeWorld = MakeWeak(world);
    }

    const auto activeWorldPath = RC::to_string(world->GetPathName());
    m_activePatrolDefs.clear();
    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, activeWorldPath)) continue;
        for (const auto& p : area.Patrols) {
            const bool dup = std::any_of(m_activePatrolDefs.begin(), m_activePatrolDefs.end(),
                [&](const auto& ex) { return ToLowerAscii(ex.Tag) == ToLowerAscii(p.Tag); });
            if (!dup) m_activePatrolDefs.push_back(p);
        }
    }

    // Dedicated servers and clients share level instances, cell edits, water/river/warning/patrol volumes.
    EnsureWorldAreasLoaded(world);
    SyncMainlandLevels(world, areas);
    if (explicitResync || ResolveWeak(m_initialMarkerScanWorld) != world) {
        try { SyncWorldBuilderMarkers(world); } catch (...) {}
        m_initialMarkerScanWorld = MakeWeak(world);
    }
    if (!m_activePatrolDefs.empty()) {
        try { EnsurePatrolProximityZones(world); } catch (...) {}
        if (NeedsPatrolTick()) {
            try { TickPatrols(world); } catch (...) {}
        }
    }

    const bool hasLocalPlayer = FindLocalPlayerLocation(m_host, world).has_value();
    if (hasLocalPlayer) {
        SyncMainlandAtlas(world, areas);
        SyncMapLayers(world, areas);
        try { CacheModMapTexturesAndAreas(world, currentRevision, areas); } catch (...) {}
    }

    auto* subsystemClass = ResolveClassByPathOrName(m_host, WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
    auto* mapRegionClass = ResolveClassByPathOrName(m_host, MapRegionClassPath, TEXT("MapRegion"));
    auto* subsystem = FindWorldSubsystem(m_host, world, subsystemClass);
    if (!mapRegionClass || !subsystem) {
        if (!m_loggedResolveFailureOnce) {
            m_loggedResolveFailureOnce = true;
            LogVerbose("Waiting for WorldMapSubsystem and MapRegion class before syncing custom regions.");
        }
        if (explicitResync && m_syncRetryRemaining < 8) {
            m_syncRetryRemaining = 8;
        }
        if (m_syncRetryRemaining > 0) {
            ArmSyncTimer(world, 0.5f);
        }
        return;
    }
    m_loggedResolveFailureOnce = false;

    const auto worldPath = RC::to_string(world->GetPathName());
    std::string areasSignature;
    size_t desiredNativeCount = 0;
    size_t desiredOverlapCount = 0;
    for (const auto& area : areas) {
        if (!area.SpawnNativeRegion || !PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        ++desiredNativeCount;
        if (area.RegionBridge.EventOverlapEnabled) ++desiredOverlapCount;
        areasSignature += PS::MapAreas::ToJson(area).dump();
        areasSignature.push_back('\n');
    }

    const bool sameWorld = (previousWorld == world);
    if (sameWorld && (m_syncedRevision == currentRevision || m_syncedAreasSignature == areasSignature)) {
        bool allAlive = true;
        for (const auto& entry : m_spawnedRegions) {
            auto* obj = ResolveWeak(entry.Actor);
            if (!IsLiveObject(obj) || !InWorld(obj, world)) {
                allAlive = false;
                break;
            }
        }
        if (allAlive) {
            m_syncedRevision = currentRevision;
            try { SyncRegionNavAndBuilding(world); } catch (...) {}
            if (hasLocalPlayer) {
                try { SyncFogOfWar(world); } catch (...) {}
                CheckInitialOverlaps(world);
            }
            SyncPeriodicTimers(world);
            return;
        }
    }

    struct PreservedRegionState {
        std::string Key;
        bool Discovered = false;
        bool HasShownBanner = false;
        bool PlayerWasInsideBounds = false;
        std::chrono::steady_clock::time_point ExitedAt{};
    };
    std::vector<PreservedRegionState> preservedStates;
    if (sameWorld) {
        preservedStates.reserve(m_spawnedRegions.size());
        for (const auto& entry : m_spawnedRegions) {
            preservedStates.push_back({entry.Key, entry.Discovered, entry.HasShownBanner, entry.PlayerWasInsideBounds, entry.ExitedAt});
        }
        DestroySpawnedRegions(world);
        CleanupFarNavState(world);
    } else {
        m_spawnedRegions.clear();
        m_farPlayerNavs.clear();
        m_navDonorVolume.Reset();
        m_buildingBlockerDonorVolume.Reset();
        m_farNavWorldReady = false;
        m_farBuildCellEnsured = false;
        m_farBuildingCheatActive = false;
    }
    m_localPlayerInPolygonVolumeKeys.clear();

    m_syncedWorld = MakeWeak(world);
    m_syncedSubsystem = MakeWeak(subsystem);
    m_syncedRevision = currentRevision;
    m_syncedAreasSignature = std::move(areasSignature);

    const int32_t setCountBefore = GetMapRegionsSetCount(subsystem);
    auto usedIds = CollectUsedRegionIds(m_host, world, mapRegionClass);

    auto* regionIdProp = CastField<FByteProperty>(FindProp(mapRegionClass, TEXT("RegionID")));
    auto* powerLevelProp = CastField<FIntProperty>(FindProp(mapRegionClass, TEXT("PowerLevel")));
    auto* setPointTypeFn = static_cast<UFunction*>(HostFindObject(m_host, TEXT("/Script/Engine.SplineComponent:SetSplinePointType")));

    std::vector<UObject*> worldWeatherEntries;
    if (auto* weatherActorClass = ResolveClassByPathOrName(m_host, RegionWeatherActorClassPath, TEXT("RegionSpecificGlobalWeatherActor"))) {
        auto* weathersProp = CastField<FArrayProperty>(FindProp(weatherActorClass, TEXT("Weathers")));
        auto* elemObjProp = weathersProp ? CastField<FObjectPropertyBase>(weathersProp->GetInner()) : nullptr;
        if (weathersProp && elemObjProp) {
            for (auto* wa : HostGetObjectsOfClass(m_host, weatherActorClass)) {
                if (!IsLiveObject(wa) || !InWorld(wa, world)) continue;
                UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(wa), weathersProp);
                helper.ForEachElement([&](void* elem) {
                    if (!elem) return;
                    if (elemObjProp->GetElementSize() == sizeof(UObject*)) {
                        if (auto* obj = *static_cast<UObject**>(elem); IsLiveObject(obj)) {
                            worldWeatherEntries.push_back(obj);
                        }
                    }
                });
            }
        }
    }

    auto resolveNativeGameplayTag = [&](const PS::MapAreas::Area& area, const std::string& customTag) -> std::string {
        if (!area.EnableFarSystems || (!area.RegionBridge.UtilityMagicEnabled && !area.RegionBridge.WeatherEnabled)) {
            return customTag;
        }
        if (IsGameplayTagRegisteredUnder(m_host, customTag, "Location.Region")) return customTag;
        if (!area.WeatherTag.empty() && IsGameplayTagRegisteredUnder(m_host, area.WeatherTag, "Location.Region")) {
            return area.WeatherTag;
        }
        if (auto* chosenWeather = FindMatchingWeatherEntry(
                worldWeatherEntries, area.WeatherTag, area.RegionBridge.WeatherProfile,
                area.WeatherType, area.RegionBridge.WeatherFallbackTag)) {
            if (auto* tagsProp = CastField<FStructProperty>(FindProp(chosenWeather->GetClassPrivate(), TEXT("RegionTags")))) {
                const auto regTag = FirstRegisteredRegionTagInContainer(m_host, chosenWeather, tagsProp);
                if (!regTag.empty()) return regTag;
            }
        }
        return DefaultRegisteredRegionTag;
    };

    struct InternalSpawnScope {
        bool& Flag;
        bool Prev;
        explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~InternalSpawnScope() { Flag = Prev; }
    } spawnScope(m_spawningInternalActor);

    size_t spawnedCount = 0;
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
            auto* actor = SpawnActorSafe(m_host, world, mapRegionClass, center, FRotator{}, [&](AActor* spawned) {
                spawned->SetFlags(RF_Transient);
                SetBoolProp(spawned, TEXT("bSkipSpudStore"), true);
                try {
                    FnCall rep(m_host, spawned, TEXT("/Script/Engine.Actor:SetReplicates"));
                    rep.Bool(TEXT("bInReplicates"), false);
                    rep.Invoke();
                } catch (...) {}

                SetTextProp(spawned, TEXT("RegionName"), area.Title);
                SetGameplayTagProp(spawned, TEXT("MapRegionTag"), nativeMapRegionTag);
                if (regionIdProp) {
                    regionIdProp->SetPropertyValue(regionIdProp->ContainerPtrToValuePtr<void>(spawned), regionId);
                }
                if (powerLevelProp) {
                    powerLevelProp->SetPropertyValue(powerLevelProp->ContainerPtrToValuePtr<void>(spawned), area.PowerLevel);
                }
                if (auto* spline = GetObjectProp(spawned, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                    ApplySplinePoints(m_host, spline, localVertices, SplineSpaceLocal, setPointTypeFn);
                }
            });

            if (actor && IsLiveObject(actor)) {
                if (auto* spline = GetObjectProp(actor, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                    const auto pt0 = GetSplinePointWorldLocation(m_host, spline, 0);
                    if (!pt0
                        || std::abs(pt0->X() - worldVertices[0].X()) > 10.0
                        || std::abs(pt0->Y() - worldVertices[0].Y()) > 10.0) {
                        ApplySplinePoints(m_host, spline, worldVertices, SplineSpaceWorld, setPointTypeFn);
                    }
                }

                if (subsystem) {
                    if (auto* regFn = subsystem->GetFunctionByNameInChain(TEXT("RegisterMapRegion"))) {
                        try {
                            FnCall(subsystem, regFn).Obj(TEXT("MapRegion"), actor).Invoke();
                        } catch (...) {}
                    }
                    EnsureRegisteredInMapRegionsSet(subsystem, actor);
                }

                AActor* bridgeVolume = nullptr;
                if (area.RegionBridge.EventOverlapEnabled) {
                    const double boxCenterZ = (area.MinZ + area.MaxZ) * 0.5;
                    const FVector boxCenter(centerX, centerY, boxCenterZ);
                    const FVector halfExtent(
                        std::max(100.0, (area.Max.X - area.Min.X) * 0.5),
                        std::max(100.0, (area.Max.Y - area.Min.Y) * 0.5),
                        std::max(100.0, (area.MaxZ - area.MinZ) * 0.5));
                    try {
                        bridgeVolume = SpawnBridgeVolume(world, boxCenter, FRotator{}, halfExtent, area.Key());
                    } catch (const std::exception& volErr) {
                        LogWarn(std::format("Failed to spawn BP_RegionBridgeVolume for '{}': {}", area.Key(), volErr.what()));
                        bridgeVolume = nullptr;
                    }
                }

                SpawnedRegion record;
                record.Actor = MakeWeak(actor);
                if (IsLiveObject(bridgeVolume)) record.BridgeVolume = MakeWeak(bridgeVolume);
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
                for (const auto& pt : area.Polygon) record.Polygon.emplace_back(pt.X, pt.Y);
                record.ShowBanner = area.ShowBanner;
                record.BannerOnEveryEntry = area.BannerOnEveryEntry;
                record.BannerCooldownSeconds = area.BannerCooldownSeconds;
                record.EnableFarSystems = area.EnableFarSystems;
                record.Bridge = area.RegionBridge;
                record.IsFar = IsFarLocation(center);
                for (const auto& prev : preservedStates) {
                    if (prev.Key == record.Key) {
                        record.Discovered = prev.Discovered;
                        record.HasShownBanner = prev.HasShownBanner;
                        record.PlayerWasInsideBounds = prev.PlayerWasInsideBounds;
                        record.ExitedAt = prev.ExitedAt;
                        break;
                    }
                }
                m_spawnedRegions.push_back(std::move(record));
                ++spawnedCount;
            }
        } catch (const std::exception& error) {
            LogWarn(std::format("Failed to spawn native MapRegion '{}': {}", area.Key(), error.what()));
        }
    }

    size_t bridgeVolumesCount = 0;
    for (const auto& entry : m_spawnedRegions) {
        if (IsLiveObject(ResolveWeak(entry.BridgeVolume))) ++bridgeVolumesCount;
    }
    const size_t weatherEnrolled = EnrollRegionsInWeather(world);
    const size_t utilityMagicEnrolled = EnrollRegionsInUtilityMagic(world);
    try { SyncRegionNavAndBuilding(world); } catch (const std::exception& navErr) {
        LogWarn(std::format("Region NavMesh/building sync error: {}", navErr.what()));
    }

    m_eventDrivenActive = (desiredNativeCount == 0)
        || (spawnedCount == desiredNativeCount && desiredOverlapCount == desiredNativeCount && bridgeVolumesCount == spawnedCount);
    if (!m_pendingMapLayersRetry) {
        m_syncRetryRemaining = 0;
    }
    if (hasLocalPlayer) {
        try { SyncFogOfWar(world); } catch (const std::exception& fogErr) {
            LogVerbose(std::format("Fog of War sync error: {}", fogErr.what()));
        }
        CheckInitialOverlaps(world);
    }
    try { SyncFarNavForWorld(world); } catch (...) {}
    SyncPeriodicTimers(world);

    const int32_t setCountAfter = GetMapRegionsSetCount(subsystem);
    LogVerbose(std::format(
        "Synced {} native MapRegion actor(s) (MapRegions: {} -> {}, volumes={}, weather={}, utilityMagic={}, mode={}).",
        spawnedCount, setCountBefore, setCountAfter, bridgeVolumesCount, weatherEnrolled, utilityMagicEnrolled,
        m_eventDrivenActive ? "event-driven" : "polling-fallback"));
}

size_t RegionBridgeRuntime::EnrollRegionsInWeather(UWorld* world) {
    if (!world || m_spawnedRegions.empty()) return 0;
    auto* weatherActorClass = ResolveClassByPathOrName(m_host, RegionWeatherActorClassPath, TEXT("RegionSpecificGlobalWeatherActor"));
    if (!weatherActorClass) return 0;
    auto* weathersProp = CastField<FArrayProperty>(FindProp(weatherActorClass, TEXT("Weathers")));
    auto* elemObjProp = weathersProp ? CastField<FObjectPropertyBase>(weathersProp->GetInner()) : nullptr;
    if (!weathersProp || !elemObjProp) return 0;

    size_t enrolled = 0;
    for (auto* actor : HostGetObjectsOfClass(m_host, weatherActorClass)) {
        if (!IsLiveObject(actor) || !InWorld(actor, world)) continue;
        std::vector<UObject*> weatherEntries;
        UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(actor), weathersProp);
        helper.ForEachElement([&](void* elem) {
            if (!elem) return;
            if (elemObjProp->GetElementSize() == sizeof(UObject*)) {
                if (auto* obj = *static_cast<UObject**>(elem); IsLiveObject(obj)) {
                    weatherEntries.push_back(obj);
                }
            }
        });
        if (weatherEntries.empty()) continue;

        for (const auto& region : m_spawnedRegions) {
            if (!region.EnableFarSystems || !region.Bridge.WeatherEnabled || region.RegionTag.empty()) continue;
            UObject* chosenWeather = FindMatchingWeatherEntry(
                weatherEntries, region.WeatherTag, region.Bridge.WeatherProfile,
                region.WeatherType, region.Bridge.WeatherFallbackTag);
            if (!chosenWeather) {
                if (!region.WeatherType.empty() || !region.WeatherTag.empty() || !region.Bridge.WeatherProfile.empty())
                    LogVerbose(std::format("No loaded weather entry matched region '{}'.",region.Key));
                continue;
            }
            if (auto* tagsProp = CastField<FStructProperty>(FindProp(chosenWeather->GetClassPrivate(), TEXT("RegionTags")))) {
                // Borrowed vanilla tags already occur on their source profile. Adding them to a different
                // entry changes native weather outside the authored region.
                if (region.NativeMapRegionTag!=region.RegionTag) {
                    if (GameplayTagContainerHasTag(chosenWeather,tagsProp,region.NativeMapRegionTag)) ++enrolled;
                    continue;
                }
                const bool alreadyBound=std::any_of(weatherEntries.begin(),weatherEntries.end(),[&](UObject* other) {
                    if (other==chosenWeather) return false;
                    auto* tags=CastField<FStructProperty>(FindProp(other->GetClassPrivate(),TEXT("RegionTags")));
                    return tags && GameplayTagContainerHasTag(other,tags,region.RegionTag);
                });
                if (!alreadyBound && (GameplayTagContainerHasTag(chosenWeather,tagsProp,region.RegionTag) ||
                    AppendTagToGameplayTagContainer(chosenWeather,tagsProp,region.RegionTag))) ++enrolled;
            }
        }
    }
    return enrolled;
}

size_t RegionBridgeRuntime::EnrollRegionsInUtilityMagic(UWorld* world, UObject* specificVisualizer) {
    if (!world || m_spawnedRegions.empty()) return 0;
    auto* visBaseClass = ResolveClassByPathOrName(m_host, UtilitySpellVisualizerClassPath, TEXT("UtilitySpellPlacementVisualizer"));
    if (!visBaseClass) visBaseClass = ResolveClassByPathOrName(m_host, BuildStructureVisualizerClassPath, TEXT("SpellPlacementVisualizer_BuildStructure"));
    if (!visBaseClass) return 0;

    auto enrollTarget = [&](UObject* target) -> size_t {
        if (!target || target->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed | RF_FinishDestroyed))) return 0;
        auto* permProp = CastField<FStructProperty>(FindProp(target->GetClassPrivate(), TEXT("PermittedLocationTagsForPlacement")));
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
            if (auto* cdo = cls->GetClassDefaultObject().Get()) totalAdded += enrollTarget(cdo);
        }
        return totalAdded;
    }

    UObjectGlobals::ForEachUObject([&](UObject* candidate, int32_t, int32_t) -> LoopAction {
        if (!candidate || !candidate->IsA<UClass>()) return LoopAction::Continue;
        auto* cls = static_cast<UClass*>(candidate);
        if (!cls->IsChildOf(visBaseClass)) return LoopAction::Continue;
        if (auto* cdo = cls->GetClassDefaultObject().Get()) totalAdded += enrollTarget(cdo);
        return LoopAction::Continue;
    });

    for (auto* vis : HostGetObjectsOfClass(m_host, visBaseClass)) {
        if (IsLiveObject(vis) && InWorld(vis, world)) totalAdded += enrollTarget(vis);
    }
    return totalAdded;
}

bool RegionBridgeRuntime::EnsureWorldFarNavReady(UWorld* world) {
    if (!world) return false;
    if (m_farNavWorldReady) return true;
    if (!WorldHasAuthority(m_host, world)) return false;

    auto* navSysClass = ResolveClassByPathOrName(m_host, NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"));
    UObject* navSysCdo = navSysClass ? navSysClass->GetClassDefaultObject().Get() : nullptr;
    if (!navSysCdo) return false;

    UObject* navSys = nullptr;
    try {
        FnCall getNav(m_host, navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
        getNav.Obj(TEXT("WorldContextObject"), world);
        getNav.Invoke();
        navSys = getNav.RetObj();
    } catch (...) {}
    if (!IsLiveObject(navSys)) return false;

    // Keep vanilla RecastNavMesh & NavigationSystemV1 defaults intact:
    // - bFixedTilePoolSize MUST remain false so Detour dynamically sizes MaxTiles up to TileNumberHardLimit (1,048,576)
    //   instead of clamping the entire world to 1024 tiles.
    // - bGenerateNavigationOnlyAroundNavigationInvokers MUST remain false so InclusionBounds dirtying works normally,
    //   while L_World's bIsWorldPartitioned=true still populates ActiveTiles from registered NavigationInvokers.
    // - MaxSimultaneousTileGenerationJobsCount stays at 1024 for fast sublevel NavMesh generation.
    m_farNavWorldReady = true;
    LogVerbose("Custom-region dynamic NavMesh verified (preserving dynamic Detour tile pool and InclusionBounds dirtying).");
    return true;
}

void RegionBridgeRuntime::EnsureGlobalBuildingCell(UWorld* world) {
    if (!world || m_farBuildCellEnsured || !WorldHasAuthority(m_host, world)) return;
    auto* cellClass = ResolveClassByPathOrName(m_host, CellBuildingManagerClassPath, TEXT("CellBuildingManager"));
    if (!cellClass) return;

    auto* globalProp = CastField<FBoolProperty>(FindProp(cellClass, TEXT("bIsGlobal")));
    for (auto* obj : HostGetObjectsOfClass(m_host, cellClass)) {
        if (!IsLiveObject(obj) || !InWorld(obj, world)) continue;
        if (globalProp && globalProp->GetPropertyValueInContainer(obj)) {
            m_farBuildCellEnsured = true;
            return;
        }
    }

    try {
        struct InternalSpawnScope {
            bool& Flag;
            bool Prev;
            explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
            ~InternalSpawnScope() { Flag = Prev; }
        } spawnScope(m_spawningInternalActor);

        SpawnActorSafe(m_host, world, cellClass, FVector(0.0, 0.0, 0.0), FRotator{}, [](AActor* cell) {
            cell->SetFlags(RF_Transient);
            SetBoolProp(cell, TEXT("bIsGlobal"), true);
        });
        m_farBuildCellEnsured = true;
        LogVerbose("Spawned global fallback CellBuildingManager (bIsGlobal=true) for custom region building placement.");
    } catch (const std::exception& err) {
        LogWarn(std::format("Failed to ensure global CellBuildingManager: {}", err.what()));
    }
}

void RegionBridgeRuntime::SyncRegionNavAndBuilding(UWorld* world) {
    if (!IsLiveObject(world) || m_spawnedRegions.empty()) return;
    if (!WorldHasAuthority(m_host, world)) return;

    bool anyAllowBuilding = false;
    bool anyNeedVolumesOrNav = false;
    for (const auto& entry : m_spawnedRegions) {
        if (entry.Bridge.AllowBuilding) {
            anyAllowBuilding = true;
        } else {
            anyNeedVolumesOrNav = true;
        }
        if (entry.EnableFarSystems && entry.Bridge.NavMeshEnabled) {
            anyNeedVolumesOrNav = true;
        }
    }

    if (anyAllowBuilding) {
        EnsureGlobalBuildingCell(world);
    }
    if (!anyNeedVolumesOrNav) return;

    auto* navVolClass = ResolveClassByPathOrName(m_host, NavMeshBoundsVolumeClassPath, TEXT("NavMeshBoundsVolume"));
    auto* blockerVolClass = ResolveClassByPathOrName(m_host, BuildingBlockingVolumeClassPath, TEXT("BuildingBlockingVolume"));
    auto* targetPointCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.TargetPoint"), TEXT("TargetPoint"));

    UObject* navSys = nullptr;
    if (EnsureWorldFarNavReady(world)) {
        if (auto* navSysClass = ResolveClassByPathOrName(m_host, NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"))) {
            if (auto* navSysCdo = navSysClass->GetClassDefaultObject().Get()) {
                try {
                    FnCall getNav(m_host, navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
                    getNav.Obj(TEXT("WorldContextObject"), world);
                    getNav.Invoke();
                    navSys = getNav.RetObj();
                } catch (...) {}
            }
        }
    }

    // Resolve a clean axis-aligned box Brush donor (preferring unit 100x100x100 NavMeshBoundsVolume in L_World).
    AActor* donor = static_cast<AActor*>(ResolveWeak(m_navDonorVolume));
    if (!IsLiveObject(donor) || !InWorld(donor, world)) {
        donor = nullptr;
        AActor* fallbackDonor = nullptr;
        if (navVolClass) {
            for (auto* candidate : HostGetObjectsOfClass(m_host, navVolClass)) {
                if (!IsLiveObject(candidate) || !candidate->IsA<AActor>() || !InWorld(candidate, world)) continue;
                if (candidate->HasAnyFlags(RF_Transient)) continue;
                UObject* candBrush = GetObjectProp(candidate, TEXT("Brush"));
                if (!IsLiveObject(candBrush)) {
                    if (auto* candBC = GetObjectProp(candidate, TEXT("BrushComponent")); IsLiveObject(candBC)) {
                        candBrush = GetObjectProp(candBC, TEXT("Brush"));
                    }
                }
                if (!IsLiveObject(candBrush)) continue;
                auto* candActor = static_cast<AActor*>(candidate);
                if (!fallbackDonor) fallbackDonor = candActor;
                try {
                    FnCall rotCall(m_host, candActor, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                    rotCall.Invoke();
                    const auto rot = rotCall.RetRotator();
                    if (std::abs(rot.GetPitch()) > 0.5 || std::abs(rot.GetYaw()) > 0.5 || std::abs(rot.GetRoll()) > 0.5) continue;

                    FnCall scCall(m_host, candActor, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                    scCall.Invoke();
                    const auto sc = scCall.RetVector();
                    FnCall bCall(m_host, candActor, TEXT("/Script/Engine.Actor:GetActorBounds"));
                    bCall.Bool(TEXT("bOnlyCollidingComponents"), false);
                    if (FindProp(candActor->GetFunctionByNameInChain(TEXT("GetActorBounds")), TEXT("bIncludeFromChildActors"))) {
                        bCall.Bool(TEXT("bIncludeFromChildActors"), false);
                    }
                    bCall.Invoke();
                    const auto ext = bCall.OutVector(TEXT("BoxExtent"));
                    if (sc.X() > 0.01 && sc.Y() > 0.01 && sc.Z() > 0.01) {
                        const double ux = ext.X() / sc.X();
                        const double uy = ext.Y() / sc.Y();
                        const double uz = ext.Z() / sc.Z();
                        if (ux >= 90.0 && ux <= 110.0 && uy >= 90.0 && uy <= 110.0 && uz >= 90.0 && uz <= 110.0) {
                            donor = candActor;
                            break;
                        }
                    }
                } catch (...) {}
            }
        }
        if (!donor) donor = fallbackDonor;
        if (donor) m_navDonorVolume = MakeWeak(donor);
    }

    UObject* srcBrush = donor ? GetObjectProp(donor, TEXT("Brush")) : nullptr;
    UObject* srcBodySetup = nullptr;
    if (donor) {
        if (auto* srcBC = GetObjectProp(donor, TEXT("BrushComponent")); IsLiveObject(srcBC)) {
            if (!IsLiveObject(srcBrush)) srcBrush = GetObjectProp(srcBC, TEXT("Brush"));
            srcBodySetup = GetObjectProp(srcBC, TEXT("BrushBodySetup"));
        }
    }

    UObject* stockBlockerBC = nullptr;
    if (blockerVolClass) {
        AActor* blockerDonor = static_cast<AActor*>(ResolveWeak(m_buildingBlockerDonorVolume));
        if (!IsLiveObject(blockerDonor) || !InWorld(blockerDonor, world)) {
            blockerDonor = nullptr;
            for (auto* cand : HostGetObjectsOfClass(m_host, blockerVolClass)) {
                if (!IsLiveObject(cand) || !cand->IsA<AActor>() || !InWorld(cand, world) || cand->HasAnyFlags(RF_Transient)) continue;
                blockerDonor = static_cast<AActor*>(cand);
                m_buildingBlockerDonorVolume = MakeWeak(blockerDonor);
                break;
            }
        }
        if (blockerDonor) {
            stockBlockerBC = GetObjectProp(blockerDonor, TEXT("BrushComponent"));
        }
    }

    struct InternalSpawnScope {
        bool& Flag;
        bool Prev;
        explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~InternalSpawnScope() { Flag = Prev; }
    } spawnScope(m_spawningInternalActor);

    auto spawnSizedBrushVolume = [&](UClass* volumeClass, const FVector& desiredCenter, const FVector& desiredHalfExt, bool enableQueryCollision) -> AActor* {
        if (!volumeClass || !IsLiveObject(srcBrush)) return nullptr;
        AActor* spawnedVol = SpawnActorSafe(
            m_host, world, volumeClass, desiredCenter, FRotator{},
            [&](AActor* v) {
                v->SetFlags(RF_Transient);
                SetBoolProp(v, TEXT("bSkipSpudStore"), true);
                try { FnCall(m_host, v, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke(); } catch (...) {}
                try { FnCall(m_host, v, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), enableQueryCollision).Invoke(); } catch (...) {}
                SetObjectProp(v, TEXT("Brush"), srcBrush);
                if (auto* dstBC = GetObjectProp(v, TEXT("BrushComponent")); IsLiveObject(dstBC)) {
                    SetObjectProp(dstBC, TEXT("Brush"), srcBrush);
                    if (IsLiveObject(srcBodySetup)) SetObjectProp(dstBC, TEXT("BrushBodySetup"), srcBodySetup);
                    try {
                        FnCall(m_host, dstBC, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                    } catch (...) {}
                    if (enableQueryCollision) {
                        try {
                            FnCall(m_host, dstBC, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionEnabled")).UInt8(TEXT("NewType"), CollisionQueryOnly).Invoke();
                            if (IsLiveObject(stockBlockerBC)) {
                                try {
                                    FnCall getObjType(m_host, stockBlockerBC, TEXT("/Script/Engine.PrimitiveComponent:GetCollisionObjectType"));
                                    getObjType.Invoke();
                                    FnCall(m_host, dstBC, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionObjectType"))
                                        .UInt8(TEXT("Channel"), getObjType.RetUInt8()).Invoke();
                                } catch (...) {}
                                for (uint8_t ch = 0; ch < 32; ++ch) {
                                    try {
                                        FnCall getResp(m_host, stockBlockerBC, TEXT("/Script/Engine.PrimitiveComponent:GetCollisionResponseToChannel"));
                                        getResp.UInt8(TEXT("Channel"), ch).Invoke();
                                        FnCall(m_host, dstBC, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionResponseToChannel"))
                                            .UInt8(TEXT("Channel"), ch).UInt8(TEXT("NewResponse"), getResp.RetUInt8()).Invoke();
                                    } catch (...) { break; }
                                }
                            } else {
                                FnCall(m_host, dstBC, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionResponseToAllChannels"))
                                    .UInt8(TEXT("NewResponse"), CollisionResponseOverlap).Invoke();
                            }
                        } catch (...) {}
                    }
                }
            });
        if (!IsLiveObject(spawnedVol)) return nullptr;

        try {
            auto readBounds = [&](FVector& originOut, FVector& extentOut) {
                FnCall bCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:GetActorBounds"));
                bCall.Bool(TEXT("bOnlyCollidingComponents"), false);
                if (FindProp(spawnedVol->GetFunctionByNameInChain(TEXT("GetActorBounds")), TEXT("bIncludeFromChildActors"))) {
                    bCall.Bool(TEXT("bIncludeFromChildActors"), false);
                }
                bCall.Invoke();
                originOut = bCall.OutVector(TEXT("Origin"));
                extentOut = bCall.OutVector(TEXT("BoxExtent"));
            };
            FVector origin{}, extent{};
            readBounds(origin, extent);
            FnCall curScaleCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:GetActorScale3D"));
            curScaleCall.Invoke();
            const auto curScale = curScaleCall.RetVector();
            const FVector newScale(
                extent.X() > 1.0 ? curScale.X() * desiredHalfExt.X() / extent.X() : std::max(1.0, desiredHalfExt.X() / 100.0),
                extent.Y() > 1.0 ? curScale.Y() * desiredHalfExt.Y() / extent.Y() : std::max(1.0, desiredHalfExt.Y() / 100.0),
                extent.Z() > 1.0 ? curScale.Z() * desiredHalfExt.Z() / extent.Z() : std::max(1.0, desiredHalfExt.Z() / 100.0));
            FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:SetActorScale3D"))
                .Vector(TEXT("NewScale3D"), newScale).Invoke();
            readBounds(origin, extent);
            const auto curAt = GetActorLocationSafe(m_host, spawnedVol);
            FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                .Vector(TEXT("NewLocation"), FVector(
                    curAt.X() + desiredCenter.X() - origin.X(),
                    curAt.Y() + desiredCenter.Y() - origin.Y(),
                    curAt.Z() + desiredCenter.Z() - origin.Z()))
                .Bool(TEXT("bSweep"), false)
                .Bool(TEXT("bTeleport"), true)
                .Invoke();
        } catch (...) {}
        return spawnedVol;
    };

    for (auto& entry : m_spawnedRegions) {
        const double spanX = std::max(200.0, entry.MaxX - entry.MinX);
        const double spanY = std::max(200.0, entry.MaxY - entry.MinY);
        const double spanZ = std::clamp(entry.MaxZ - entry.MinZ, 2000.0, 180000.0);
        const FVector regCenter(
            (entry.MinX + entry.MaxX) * 0.5,
            (entry.MinY + entry.MaxY) * 0.5,
            (entry.MinZ + entry.MaxZ) * 0.5);
        const FVector regHalfExt(spanX * 0.5 + 640.0, spanY * 0.5 + 640.0, spanZ * 0.5);

        // 1. Enforce AllowBuilding = false via per-region ABuildingBlockingVolume
        if (!entry.Bridge.AllowBuilding && blockerVolClass && !IsLiveObject(ResolveWeak(entry.BuildingBlockerVolume))) {
            try {
                if (AActor* blocker = spawnSizedBrushVolume(blockerVolClass, regCenter, regHalfExt, true)) {
                    entry.BuildingBlockerVolume = MakeWeak(blocker);
                    LogVerbose(std::format("Spawned BuildingBlockingVolume for non-buildable region '{}'.", entry.Key));
                }
            } catch (const std::exception& err) {
                LogWarn(std::format("Failed to spawn BuildingBlockingVolume for '{}': {}", entry.Key, err.what()));
            }
        }

        // 2. Pre-arm region-wide NavMeshBoundsVolume + NavigationInvoker(s) so AI spawn points & patrols
        //    build walkable tiles immediately on sublevel load (unless huge >250 km2 ocean region in playerFollowing mode).
        if (!entry.EnableFarSystems || !entry.Bridge.NavMeshEnabled || !IsLiveObject(navSys) || !navVolClass) {
            continue;
        }
        const bool isHugeOceanRegion = (spanX > 250000.0 || spanY > 250000.0)
            && entry.Bridge.NavMeshBoundsMode == "playerFollowing";
        if (isHugeOceanRegion) {
            continue;
        }

        if (!IsLiveObject(ResolveWeak(entry.NavVolume))) {
            try {
                if (AActor* navVol = spawnSizedBrushVolume(navVolClass, regCenter, regHalfExt, false)) {
                    entry.NavVolume = MakeWeak(navVol);
                    try {
                        FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"))
                            .Obj(TEXT("NavVolume"), navVol).Invoke();
                    } catch (...) {}
                }
            } catch (const std::exception& err) {
                LogWarn(std::format("Failed to spawn region NavMeshBoundsVolume for '{}': {}", entry.Key, err.what()));
            }
        }

        // Populate ActiveTiles on L_World's bIsWorldPartitioned=true RecastNavMeshes via NavigationInvokers.
        const double halfDiag = std::hypot(regHalfExt.X(), regHalfExt.Y());
        if (halfDiag <= 28000.0) {
            if (!entry.SelfInvokerRegistered) {
                if (auto* regActor = ResolveWeak(entry.Actor); IsLiveObject(regActor)) {
                    const float genR = static_cast<float>(std::clamp(halfDiag + 2560.0, 9500.0, 32000.0));
                    const float remR = genR + 5120.0f;
                    try {
                        FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:RegisterNavigationInvoker"))
                            .Obj(TEXT("Invoker"), regActor)
                            .Float(TEXT("TileGenerationRadius"), genR)
                            .Float(TEXT("TileRemovalRadius"), remR)
                            .Invoke();
                        entry.SelfInvokerRegistered = true;
                    } catch (...) {}
                }
            }
        } else if (entry.InvokerAnchors.empty() && targetPointCls) {
            // Tile large custom islands/regions with lightweight transient TargetPoint invoker anchors (up to 4x4 grid).
            const int gridX = std::clamp(static_cast<int>(std::ceil(spanX / 36000.0)), 1, 4);
            const int gridY = std::clamp(static_cast<int>(std::ceil(spanY / 36000.0)), 1, 4);
            const double cellW = spanX / gridX;
            const double cellH = spanY / gridY;
            const float cellGenR = static_cast<float>(std::clamp(std::hypot(cellW * 0.5, cellH * 0.5) + 2560.0, 12000.0, 36000.0));
            const float cellRemR = cellGenR + 5120.0f;
            const double anchorZ = IsLiveObject(ResolveWeak(entry.Actor))
                ? GetActorLocationSafe(m_host, static_cast<AActor*>(ResolveWeak(entry.Actor))).Z()
                : regCenter.Z();

            for (int gx = 0; gx < gridX; ++gx) {
                for (int gy = 0; gy < gridY; ++gy) {
                    const double ax = entry.MinX + (gx + 0.5) * cellW;
                    const double ay = entry.MinY + (gy + 0.5) * cellH;
                    if (entry.Polygon.size() >= 3 && !PointInPolygon2D(ax, ay, entry.Polygon)) {
                        continue;
                    }
                    try {
                        AActor* anchor = SpawnActorSafe(m_host, world, targetPointCls, FVector(ax, ay, anchorZ), FRotator{}, [](AActor* a) {
                            a->SetFlags(RF_Transient);
                            SetBoolProp(a, TEXT("bSkipSpudStore"), true);
                        });
                        if (IsLiveObject(anchor)) {
                            FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:RegisterNavigationInvoker"))
                                .Obj(TEXT("Invoker"), anchor)
                                .Float(TEXT("TileGenerationRadius"), cellGenR)
                                .Float(TEXT("TileRemovalRadius"), cellRemR)
                                .Invoke();
                            entry.InvokerAnchors.push_back(MakeWeak(anchor));
                        }
                    } catch (...) {}
                }
            }
        }
    }
}

void RegionBridgeRuntime::RefreshStreamedSublevelNav(UWorld* world) {
    if (!IsLiveObject(world) || !WorldHasAuthority(m_host, world)) return;
    SyncRegionNavAndBuilding(world);

    auto* navSysClass = ResolveClassByPathOrName(m_host, NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"));
    UObject* navSysCdo = navSysClass ? navSysClass->GetClassDefaultObject().Get() : nullptr;
    if (!navSysCdo) return;

    UObject* navSys = nullptr;
    try {
        FnCall getNav(m_host, navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
        getNav.Obj(TEXT("WorldContextObject"), world);
        getNav.Invoke();
        navSys = getNav.RetObj();
    } catch (...) {}
    if (!IsLiveObject(navSys)) return;

    for (const auto& entry : m_spawnedRegions) {
        if (auto* navVol = ResolveWeak(entry.NavVolume); IsLiveObject(navVol) && InWorld(navVol, world)) {
            try {
                FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"))
                    .Obj(TEXT("NavVolume"), navVol).Invoke();
            } catch (...) {}
        }
    }
}

void RegionBridgeRuntime::CleanupFarNavState(UWorld* expectedWorld) {
    struct InternalDestroyScope {
        bool& Flag;
        bool Prev;
        explicit InternalDestroyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~InternalDestroyScope() { Flag = Prev; }
    } destroyScope(m_spawningInternalActor);

    for (auto& state : m_farPlayerNavs) {
        if (auto* vol = ResolveWeak(state.NavVolume); IsLiveObject(vol) && vol->IsA<AActor>()) {
            if (!expectedWorld || InWorld(vol, expectedWorld)) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
        }
    }
    m_farPlayerNavs.clear();
}

void RegionBridgeRuntime::SyncFarNavForWorld(UWorld* world) {
    if (!world || !WorldHasAuthority(m_host, world)) return;
    auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
    if (!playerClass) return;

    auto findRegisteredCustomRegion = [&](const FVector& loc) -> const SpawnedRegion* {
        for (const auto& entry : m_spawnedRegions) {
            if (!entry.EnableFarSystems) continue;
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

    struct FollowingNavPlayerEntry {
        AActor* Actor = nullptr;
        FVector Loc{};
        const SpawnedRegion* Region = nullptr;
    };
    std::vector<FollowingNavPlayerEntry> followingNavPlayers;
    std::vector<std::pair<AActor*, FVector>> allPlayers;
    bool anyAllowBuilding = false;
    bool anyCustomNavPlayer = false;
    for (auto* obj : HostGetObjectsOfClass(m_host, playerClass)) {
        if (!IsLiveObject(obj) || !obj->IsA<AActor>() || !InWorld(obj, world)) continue;
        auto* playerActor = static_cast<AActor*>(obj);
        try {
            const auto loc = GetActorLocationSafe(m_host, playerActor);
            if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) continue;
            allPlayers.emplace_back(playerActor, loc);
            if (const auto* reg = findRegisteredCustomRegion(loc)) {
                if (reg->Bridge.AllowBuilding) anyAllowBuilding = true;
                if (reg->Bridge.NavMeshEnabled) {
                    anyCustomNavPlayer = true;
                    // Only spawn a player-following NavMeshBoundsVolume if the region does not already own a static NavVolume.
                    if (!IsLiveObject(ResolveWeak(reg->NavVolume))) {
                        followingNavPlayers.push_back({playerActor, loc, reg});
                    }
                }
            }
        } catch (...) {}
    }

    if (anyAllowBuilding) EnsureGlobalBuildingCell(world);

    if (!anyCustomNavPlayer && !m_farNavWorldReady && m_farPlayerNavs.empty()) return;
    if (anyCustomNavPlayer && !EnsureWorldFarNavReady(world)) return;

    auto* navSysClass = ResolveClassByPathOrName(m_host, NavigationSystemV1ClassPath, TEXT("NavigationSystemV1"));
    UObject* navSysCdo = navSysClass ? navSysClass->GetClassDefaultObject().Get() : nullptr;
    UObject* navSys = nullptr;
    if (navSysCdo) {
        try {
            FnCall getNav(m_host, navSysCdo, TEXT("/Script/NavigationSystem.NavigationSystemV1:GetNavigationSystem"));
            getNav.Obj(TEXT("WorldContextObject"), world);
            getNav.Invoke();
            navSys = getNav.RetObj();
        } catch (...) {}
    }
    if (!IsLiveObject(navSys)) return;

    for (const auto& [playerActor, loc] : allPlayers) {
        const auto* reg = findRegisteredCustomRegion(loc);
        const bool inCustom = (reg && reg->Bridge.NavMeshEnabled) || IsFarLocation(loc);
        const float genRadius = reg ? static_cast<float>(reg->Bridge.NavMeshGenRadiusCm)
                                    : (inCustom ? FarNavGenRadiusCm : MainlandNavGenRadiusCm);
        const float remRadius = reg ? static_cast<float>(reg->Bridge.NavMeshRemRadiusCm)
                                    : (inCustom ? FarNavRemRadiusCm : MainlandNavRemRadiusCm);
        try {
            FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:RegisterNavigationInvoker"))
                .Obj(TEXT("Invoker"), playerActor)
                .Float(TEXT("TileGenerationRadius"), genRadius)
                .Float(TEXT("TileRemovalRadius"), remRadius)
                .Invoke();
        } catch (...) {}
    }

    for (auto it = m_farPlayerNavs.begin(); it != m_farPlayerNavs.end();) {
        auto* playerObj = ResolveWeak(it->Player);
        const bool stillFollowing = IsLiveObject(playerObj) && std::any_of(
            followingNavPlayers.begin(), followingNavPlayers.end(),
            [&](const auto& entry) { return static_cast<UObject*>(entry.Actor) == playerObj; });
        if (!stillFollowing) {
            if (auto* vol = ResolveWeak(it->NavVolume); IsLiveObject(vol) && vol->IsA<AActor>()) {
                struct InternalDestroyScope {
                    bool& Flag;
                    bool Prev;
                    explicit InternalDestroyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
                    ~InternalDestroyScope() { Flag = Prev; }
                } destroyScope(m_spawningInternalActor);
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
            it = m_farPlayerNavs.erase(it);
        } else {
            ++it;
        }
    }

    if (auto* localPlayer = FindLocalPlayerActor(m_host, world)) {
        try {
            const auto localLoc = GetActorLocationSafe(m_host, localPlayer);
            if (std::isfinite(localLoc.X()) && std::isfinite(localLoc.Y()) && std::isfinite(localLoc.Z())) {
                for (auto& entry : m_spawnedRegions) {
                    if (!entry.PlayerWasInsideBounds) continue;
                    const bool inBox = localLoc.X() >= entry.MinX && localLoc.X() <= entry.MaxX
                        && localLoc.Y() >= entry.MinY && localLoc.Y() <= entry.MaxY
                        && localLoc.Z() >= entry.MinZ && localLoc.Z() <= entry.MaxZ;
                    const bool inBounds = inBox && (entry.Polygon.size() < 3
                        || PointInPolygon2D(localLoc.X(), localLoc.Y(), entry.Polygon));
                    if (!inBounds) HandleRegionExited(world, entry);
                }
            }
        } catch (...) {}
    }

    if (!followingNavPlayers.empty()) {
        auto* navVolClass = ResolveClassByPathOrName(m_host, NavMeshBoundsVolumeClassPath, TEXT("NavMeshBoundsVolume"));
        AActor* donor = static_cast<AActor*>(ResolveWeak(m_navDonorVolume));
        UObject* srcBrush = donor ? GetObjectProp(donor, TEXT("Brush")) : nullptr;
        UObject* srcBodySetup = nullptr;
        if (donor) {
            if (auto* srcBC = GetObjectProp(donor, TEXT("BrushComponent")); IsLiveObject(srcBC)) {
                if (!IsLiveObject(srcBrush)) srcBrush = GetObjectProp(srcBC, TEXT("Brush"));
                srcBodySetup = GetObjectProp(srcBC, TEXT("BrushBodySetup"));
            }
        }

        if (navVolClass && IsLiveObject(srcBrush)) {
            for (const auto& farEntry : followingNavPlayers) {
                auto* playerActor = farEntry.Actor;
                const auto& loc = farEntry.Loc;
                const auto* reg = farEntry.Region;
                const double hysteresisCm = (reg && reg->Bridge.HasOverrides)
                    ? std::max(500.0, reg->Bridge.NavMeshHysteresisM * 100.0)
                    : FarNavHysteresisCm;

                FarPlayerNavState* state = nullptr;
                for (auto& existingState : m_farPlayerNavs) {
                    if (ResolveWeak(existingState.Player) == playerActor) {
                        state = &existingState;
                        break;
                    }
                }
                if (!state) {
                    FarPlayerNavState created;
                    created.Player = MakeWeak(playerActor);
                    m_farPlayerNavs.push_back(std::move(created));
                    state = &m_farPlayerNavs.back();
                }
                state->FollowsPlayer = true;

                auto* navVol = static_cast<AActor*>(ResolveWeak(state->NavVolume));
                if (!IsLiveObject(navVol) || !InWorld(navVol, world)) {
                    try {
                        struct InternalSpawnScope {
                            bool& Flag;
                            bool Prev;
                            explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
                            ~InternalSpawnScope() { Flag = Prev; }
                        } spawnScope(m_spawningInternalActor);
                        navVol = SpawnActorSafe(
                            m_host, world, navVolClass, loc, FRotator{},
                            [&](AActor* spawnedVol) {
                                spawnedVol->SetFlags(RF_Transient);
                                SetBoolProp(spawnedVol, TEXT("bSkipSpudStore"), true);
                                try { FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke(); } catch (...) {}
                                try { FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke(); } catch (...) {}
                                SetObjectProp(spawnedVol, TEXT("Brush"), srcBrush);
                                if (auto* dstBC = GetObjectProp(spawnedVol, TEXT("BrushComponent")); IsLiveObject(dstBC)) {
                                    SetObjectProp(dstBC, TEXT("Brush"), srcBrush);
                                    if (IsLiveObject(srcBodySetup)) SetObjectProp(dstBC, TEXT("BrushBodySetup"), srcBodySetup);
                                    try { FnCall(m_host, dstBC, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke(); } catch (...) {}
                                }
                            },
                            ScaleMethodMultiplyWithRoot, CollisionAlwaysSpawn, FVector(250.0, 250.0, 200.0));
                        if (IsLiveObject(navVol)) {
                            state->NavVolume = MakeWeak(navVol);
                            state->NavCenter = loc;
                            state->HasNavCenter = true;
                            try {
                                FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"))
                                    .Obj(TEXT("NavVolume"), navVol).Invoke();
                            } catch (...) {}
                        }
                    } catch (const std::exception& err) {
                        LogWarn(std::format("Failed to spawn player-following NavMeshBoundsVolume: {}", err.what()));
                    }
                } else if (state->HasNavCenter) {
                    const double dx = loc.X() - state->NavCenter.X();
                    const double dy = loc.Y() - state->NavCenter.Y();
                    const double dz = loc.Z() - state->NavCenter.Z();
                    if (dx * dx + dy * dy + dz * dz > hysteresisCm * hysteresisCm) {
                        try {
                            FnCall(m_host, navVol, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                                .Vector(TEXT("NewLocation"), loc)
                                .Bool(TEXT("bSweep"), false)
                                .Bool(TEXT("bTeleport"), true)
                                .Invoke();
                            state->NavCenter = loc;
                            FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"))
                                .Obj(TEXT("NavVolume"), navVol).Invoke();
                        } catch (...) {}
                    }
                }
            }
        }
    }

    SyncPeriodicTimers(world);
}

void RegionBridgeRuntime::EnsureWorldAreasLoaded(UWorld* world) {
    if (!IsGameplayWorld(world)) return;
    uint64_t rev = 0;
    std::vector<PS::MapAreas::Area> areas;
    if (!FetchRegisteredAreas(rev, areas)) return;
    if (ResolveWeak(m_boundsSyncedWorld) == world && m_boundsSyncedRevision == rev) return;

    m_boundsSyncedWorld = MakeWeak(world);
    m_boundsSyncedRevision = rev;
    m_worldAreaBounds.clear();

    const auto worldPath = RC::to_string(world->GetPathName());
    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        RegisteredAreaBounds rec;
        rec.Key = area.Key();
        rec.MinX = area.Min.X;
        rec.MinY = area.Min.Y;
        rec.MaxX = area.Max.X;
        rec.MaxY = area.Max.Y;
        rec.MinZ = area.MinZ;
        rec.MaxZ = area.MaxZ;
        for (const auto& pt : area.Polygon) rec.Polygon.emplace_back(pt.X, pt.Y);
        const FVector center((area.Min.X + area.Max.X) * 0.5, (area.Min.Y + area.Max.Y) * 0.5, (area.MinZ + area.MaxZ) * 0.5);
        rec.IsFar = IsFarLocation(center);
        rec.GroundSafetyEnabled = area.RegionBridge.GroundSafetyEnabled;
        rec.TraceUpCm = area.RegionBridge.HasOverrides ? std::max(250.0, area.RegionBridge.GroundSafetyTraceUpCm) : 600.0;
        rec.TraceDownCm = area.RegionBridge.HasOverrides ? std::max(1500.0, area.RegionBridge.GroundSafetyTraceDownCm) : 4500.0;
        m_worldAreaBounds.push_back(std::move(rec));
    }

    if (ResolveWeak(m_mainlandWorld) != world && !areas.empty()) {
        SyncMainlandLevels(world, areas);
    }
}

const RegionBridgeRuntime::RegisteredAreaBounds* RegionBridgeRuntime::FindRegisteredAreaForLocation(
    const FVector& loc,
    double zSlackCm) const noexcept
{
    if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return nullptr;
    for (const auto& entry : m_worldAreaBounds) {
        if (loc.X() < entry.MinX || loc.X() > entry.MaxX
            || loc.Y() < entry.MinY || loc.Y() > entry.MaxY
            || loc.Z() < entry.MinZ - zSlackCm || loc.Z() > entry.MaxZ + zSlackCm) {
            continue;
        }
        if (entry.Polygon.size() >= 3 && !PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon)) {
            continue;
        }
        return &entry;
    }
    return nullptr;
}

bool RegionBridgeRuntime::BoostAndCheckPendingDynamicStreams(UWorld* world) {
    if (!IsLiveObject(world)) return false;
    bool anyPending = false;
    auto* lsDynCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.LevelStreamingDynamic"), TEXT("LevelStreamingDynamic"));
    if (!lsDynCls) lsDynCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.LevelStreaming"), TEXT("LevelStreaming"));
    if (!lsDynCls) return false;

    for (auto* cand : HostGetObjectsOfClass(m_host, lsDynCls)) {
        if (!IsLiveObject(cand) || !InWorld(cand, world)) continue;
        try {
            FnCall shouldLoad(m_host, cand, TEXT("/Script/Engine.LevelStreaming:ShouldBeLoaded"));
            shouldLoad.Invoke();
            if (!shouldLoad.RetBool()) continue;

            FnCall isVis(m_host, cand, TEXT("/Script/Engine.LevelStreaming:IsLevelVisible"));
            isVis.Invoke();
            if (!isVis.RetBool()) {
                anyPending = true;
                try {
                    FnCall(m_host, cand, TEXT("/Script/Engine.LevelStreaming:SetPriority"))
                        .Int32(TEXT("NewPriority"), 100)
                        .Invoke();
                } catch (...) {}
            }
        } catch (...) {}
    }
    return anyPending;
}

void RegionBridgeRuntime::ArmPlayerGroundSafety(UWorld* world, AActor* player, const FVector& anchorLoc) {
    if (!IsLiveObject(world) || !IsLiveObject(player)) return;
    if (!std::isfinite(anchorLoc.X()) || !std::isfinite(anchorLoc.Y()) || !std::isfinite(anchorLoc.Z())) return;

    EnsureWorldAreasLoaded(world);
    if (ResolveWeak(m_auxRuntimeWorld) != world && !IsLiveObject(ResolveWeak(m_syncedWorld))) {
        m_auxRuntimeWorld = MakeWeak(world);
    }

    const auto* areaBounds = FindRegisteredAreaForLocation(anchorLoc);
    const double traceUp = areaBounds ? areaBounds->TraceUpCm : 600.0;
    const double traceDown = areaBounds ? areaBounds->TraceDownCm : 4500.0;

    const auto now = std::chrono::steady_clock::now();
    PlayerGroundSafetyState* target = nullptr;
    for (auto& existing : m_groundSafetyStates) {
        if (ResolveWeak(existing.Player) == player) {
            target = &existing;
            break;
        }
    }

    if (target) {
        const double dx = anchorLoc.X() - target->AnchorLoc.X();
        const double dy = anchorLoc.Y() - target->AnchorLoc.Y();
        if (dx * dx + dy * dy <= 1500.0 * 1500.0) {
            // Preserve the highest observed birth/arrival Z so an early BeginPlay capture
            // is never overwritten by a fallen Z from a later ClientRestart/overlap callback.
            if (anchorLoc.Z() > target->AnchorLoc.Z()) {
                target->AnchorLoc = anchorLoc;
                target->HoldLoc = anchorLoc;
            }
            target->Until = now + GroundSafetyDuration;
            target->StableTicks = 0;
        } else {
            target->AnchorLoc = anchorLoc;
            target->HoldLoc = anchorLoc;
            target->Holding = false;
            target->HasPrev = false;
            target->StableTicks = 0;
            target->StartedAt = now;
            target->Until = now + GroundSafetyDuration;
            target->TraceUpCm = traceUp;
            target->TraceDownCm = traceDown;
        }
    } else {
        PlayerGroundSafetyState created;
        created.Player = MakeWeak(player);
        created.AnchorLoc = anchorLoc;
        created.HoldLoc = anchorLoc;
        created.StartedAt = now;
        created.Until = now + GroundSafetyDuration;
        created.TraceUpCm = traceUp;
        created.TraceDownCm = traceDown;
        m_groundSafetyStates.push_back(std::move(created));
    }

    const auto weak = MakeWeak(player);
    if (weak.Index >= 0) {
        m_lastObservedPlayerLocs[weak.Index] = anchorLoc;
    }

    m_groundSafetyActive = true;
    m_groundSafetyNextAt = now;
    if (!m_groundSafetyTimerArmed) {
        m_groundSafetyTimerArmed = ArmCoordinatorTimer(world, TEXT("RS_OnGroundSafetyTimer"), 0.15f, true);
    }
    try { TickGroundSafety(world); } catch (...) {}
}

void RegionBridgeRuntime::ArmGroundSafety(const FVector& anchorLoc, UWorld* immediateWorld) {
    UWorld* world = IsLiveObject(immediateWorld)
        ? immediateWorld
        : static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!IsLiveObject(world)) world = FindActiveGameplayWorld(m_host);
    if (!IsLiveObject(world)) return;
    if (auto* player = FindLocalPlayerActor(m_host, world)) {
        ArmPlayerGroundSafety(world, player, anchorLoc);
    }
}

void RegionBridgeRuntime::TickGroundSafety(UWorld* world) {
    struct ApplyScope {
        bool& Flag;
        bool Prev;
        explicit ApplyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
        ~ApplyScope() { Flag = Prev; }
    } applyScope(m_applyingGroundSafety);

    const auto now = std::chrono::steady_clock::now();
    if (!IsLiveObject(world) || m_groundSafetyStates.empty()) {
        for (auto& st : m_groundSafetyStates) {
            if (!st.Holding) continue;
            if (auto* p = ResolveWeak(st.Player); IsLiveObject(p)) {
                if (auto* mc = GetObjectProp(p, TEXT("CharacterMovement")); IsLiveObject(mc)) {
                    try {
                        FnCall(m_host, mc, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                            .UInt8(TEXT("NewMovementMode"), MoveWalking)
                            .UInt8(TEXT("NewCustomMode"), 0)
                            .Invoke();
                    } catch (...) {}
                }
            }
        }
        m_groundSafetyStates.clear();
        m_groundSafetyActive = false;
        return;
    }

    EnsureWorldAreasLoaded(world);
    m_groundSafetyNextAt = now + GroundSafetyStepInterval;
    const bool anyDynamicStreamPending = BoostAndCheckPendingDynamicStreams(world);

    for (auto it = m_groundSafetyStates.begin(); it != m_groundSafetyStates.end();) {
        auto& st = *it;
        auto* playerObj = ResolveWeak(st.Player);
        auto* player = (IsLiveObject(playerObj) && playerObj->IsA<AActor>() && InWorld(playerObj, world))
            ? static_cast<AActor*>(playerObj)
            : nullptr;
        UObject* moveComp = player ? GetObjectProp(player, TEXT("CharacterMovement")) : nullptr;

        auto releasePlayerHold = [&]() {
            if (st.Holding && IsLiveObject(moveComp)) {
                try {
                    FnCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                        .UInt8(TEXT("NewMovementMode"), MoveWalking)
                        .UInt8(TEXT("NewCustomMode"), 0)
                        .Invoke();
                } catch (...) {}
            }
        };

        if (!player || !IsLiveObject(moveComp) || now >= st.Until) {
            releasePlayerHold();
            it = m_groundSafetyStates.erase(it);
            continue;
        }

        FVector loc{};
        try { loc = GetActorLocationSafe(m_host, player); } catch (...) { ++it; continue; }
        if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) {
            ++it;
            continue;
        }

        const auto* areaBounds = FindRegisteredAreaForLocation(st.Holding ? st.HoldLoc : loc, 8000.0);
        if (!areaBounds || !areaBounds->GroundSafetyEnabled) {
            releasePlayerHold();
            it = m_groundSafetyStates.erase(it);
            continue;
        }

        uint8_t moveMode = 0;
        if (auto* modeProp = FindProp(moveComp->GetClassPrivate(), TEXT("MovementMode"))) {
            if (auto* enumProp = CastField<FEnumProperty>(modeProp)) {
                if (auto* underlying = enumProp->GetUnderlyingProperty()) {
                    moveMode = static_cast<uint8_t>(underlying->GetUnsignedIntPropertyValue(modeProp->ContainerPtrToValuePtr<void>(moveComp)));
                }
            } else if (auto* byteProp = CastField<FByteProperty>(modeProp)) {
                moveMode = byteProp->GetPropertyValue(modeProp->ContainerPtrToValuePtr<void>(moveComp));
            }
        }

        double halfHeight = 88.0;
        if (auto* capsule = GetObjectProp(player, TEXT("CapsuleComponent")); IsLiveObject(capsule)) {
            if (auto* hhProp = CastField<FFloatProperty>(FindProp(capsule->GetClassPrivate(), TEXT("CapsuleHalfHeight")))) {
                const float hh = hhProp->GetPropertyValueInContainer(capsule);
                if (std::isfinite(hh) && hh > 10.0f && hh < 500.0f) halfHeight = hh;
            }
        }

        const double traceX = st.Holding ? st.HoldLoc.X() : loc.X();
        const double traceY = st.Holding ? st.HoldLoc.Y() : loc.Y();
        const double topRefZ = std::max(loc.Z(), st.AnchorLoc.Z());
        const double botRefZ = std::min(loc.Z(), st.AnchorLoc.Z());
        const double upOffset = std::clamp(st.TraceUpCm, 220.0, 650.0);
        const double downOffset = std::max(st.TraceDownCm, 4500.0);
        const FVector start(traceX, traceY, topRefZ + upOffset);
        const FVector end(traceX, traceY, botRefZ - downOffset);

        FVector impact{}, normal{};
        bool penetrating = false;
        bool hasFloor = LineTraceGroundSafe(m_host, world, start, end, {player}, impact, false, normal, penetrating);
        if (!hasFloor || penetrating || (std::isfinite(normal.Z()) && normal.Z() < 0.35)) {
            FVector cImpact{}, cNormal{};
            bool cPen = false;
            if (LineTraceGroundSafe(m_host, world, start, end, {player}, cImpact, true, cNormal, cPen)
                && !cPen && (!std::isfinite(cNormal.Z()) || cNormal.Z() >= 0.35)) {
                impact = cImpact;
                normal = cNormal;
                penetrating = cPen;
                hasFloor = true;
            } else {
                hasFloor = false;
            }
        }

        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - st.StartedAt).count();
        const double anchorFeetZ = st.AnchorLoc.Z() - halfHeight;

        // While dynamic sublevels (e.g. L_RedCastleVillage, AstralPocket*) are still streaming or queued by
        // companion timers (<5s), ignore distant stock terrain far underneath an unstreamed elevated floor.
        if (hasFloor && (anyDynamicStreamPending || elapsedMs < 5000) && impact.Z() < anchorFeetZ - 450.0) {
            hasFloor = false;
        }

        // Ensure mainland ground-swap meshes (SM_Ground_*) enable collision before releasing hold.
        if (!m_activeMainlandAttachments.empty() && (m_mainlandCellEditDirty || !m_mainlandCellEditsSettled)) {
            try { TickMainlandCellEdits(world); } catch (...) {}
            m_mainlandCellEditDirty = false;
        }

        auto snapAndLand = [&](const FVector& dest, const char* reason) {
            try {
                FnCall(m_host, player, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                    .Vector(TEXT("NewLocation"), dest)
                    .Bool(TEXT("bSweep"), false)
                    .Bool(TEXT("bTeleport"), true)
                    .Invoke();
                if (st.Player.Index >= 0) {
                    m_lastObservedPlayerLocs[st.Player.Index] = dest;
                }
                try { FnCall(m_host, moveComp, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke(); } catch (...) {}
                FnCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                    .UInt8(TEXT("NewMovementMode"), MoveWalking)
                    .UInt8(TEXT("NewCustomMode"), 0)
                    .Invoke();
                LogVerbose(std::format("Ground-safety {} at ({:.0f},{:.0f},{:.1f}) -> Z={:.1f} (floorZ={:.1f}, mode={}, {} ms).",
                    reason, dest.X(), dest.Y(), loc.Z(), dest.Z(), impact.Z(), static_cast<int>(moveMode), elapsedMs));
            } catch (...) {}
        };

        if (!hasFloor) {
            if (!st.Holding) {
                st.Holding = true;
                // Anchor at the higher of AnchorLoc and current loc so early freefall never drags HoldLoc below the floor.
                st.HoldLoc = (st.AnchorLoc.Z() >= loc.Z()) ? st.AnchorLoc : loc;
                LogVerbose(std::format("Ground-safety holding player at ({:.0f},{:.0f},{:.1f}) while region sublevel streams in...",
                    st.HoldLoc.X(), st.HoldLoc.Y(), st.HoldLoc.Z()));
            }
            st.StableTicks = 0;
            try { FnCall(m_host, moveComp, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke(); } catch (...) {}
            try {
                if (moveMode != MoveFlying) {
                    FnCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                        .UInt8(TEXT("NewMovementMode"), MoveFlying)
                        .UInt8(TEXT("NewCustomMode"), 0)
                        .Invoke();
                }
                if (std::abs(loc.X() - st.HoldLoc.X()) > 10.0
                    || std::abs(loc.Y() - st.HoldLoc.Y()) > 10.0
                    || std::abs(loc.Z() - st.HoldLoc.Z()) > 10.0) {
                    FnCall(m_host, player, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                        .Vector(TEXT("NewLocation"), st.HoldLoc)
                        .Bool(TEXT("bSweep"), false)
                        .Bool(TEXT("bTeleport"), true)
                        .Invoke();
                }
            } catch (...) {}
            ++it;
            continue;
        }

        const double targetZ = impact.Z() + halfHeight + 6.0;
        if (st.Holding) {
            st.Holding = false;
            st.StableTicks = 0;
            snapAndLand(FVector(st.HoldLoc.X(), st.HoldLoc.Y(), targetZ), "landed on streamed floor");
            ++it;
            continue;
        }

        const double feetZ = loc.Z() - halfHeight;
        // Because start.Z begins just above AnchorLoc (not thousands of cm up in a cave ceiling),
        // any floor above feetZ is the player's actual floor — snap up regardless of how far they fell.
        const bool fellBelowFloor = (impact.Z() > feetZ + 6.0);
        bool stuckFalling = false;
        if (moveMode == MoveFalling && st.HasPrev) {
            const double dx = loc.X() - st.PrevLoc.X();
            const double dy = loc.Y() - st.PrevLoc.Y();
            const double dz = loc.Z() - st.PrevLoc.Z();
            stuckFalling = (dx * dx + dy * dy + dz * dz) < (25.0 * 25.0);
        }
        st.PrevLoc = loc;
        st.HasPrev = true;

        if (fellBelowFloor || stuckFalling) {
            st.StableTicks = 0;
            snapAndLand(FVector(loc.X(), loc.Y(), targetZ), fellBelowFloor ? "recovered fallen/penetrating player onto floor" : "unstuck hovering/falling player");
            ++it;
            continue;
        }

        if (moveMode == MoveWalking && std::abs(feetZ - impact.Z()) < 50.0) {
            if (++st.StableTicks >= 4) {
                it = m_groundSafetyStates.erase(it);
                continue;
            }
        } else {
            st.StableTicks = 0;
        }
        ++it;
    }

    m_groundSafetyActive = !m_groundSafetyStates.empty();
}

void RegionBridgeRuntime::ResetAuxWorldState(UWorld* expectedWorld) noexcept {
    auto destroyWeakActor = [&](const WeakRef& ref) noexcept {
        if (auto* obj = ResolveWeak(ref); IsLiveObject(obj) && obj->IsA<AActor>()) {
            if (!expectedWorld || InWorld(obj, expectedWorld)) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(obj)); } catch (...) {}
            }
        }
    };
    for (const auto& wv : m_waterVolumes) destroyWeakActor(wv.Volume);
    for (const auto& wm : m_warningMarkers) {
        for (const auto& vol : wm.Volumes) destroyWeakActor(vol);
    }
    for (const auto& cr : m_caveRivers) destroyWeakActor(cr.Volume);
    for (const auto& pz : m_patrolZones) destroyWeakActor(pz.Volume);
    for (const auto& [_, st] : m_patrolStates) destroyWeakActor(st.Pawn);
    m_waterVolumes.clear();
    m_warningMarkers.clear();
    m_patrolZones.clear();
    m_patrolStates.clear();
    m_retiredPatrols.clear();
    m_caveRivers.clear();
    m_playersInCaveRivers.clear();
    m_oakTargets.clear();
    m_cavePrimaryOaks.clear();
    m_patrolMarkerCache.clear();
    m_lastMarkerTargetPointCount = static_cast<size_t>(-1);
    m_initialMarkerScanWorld.Reset();
    m_auxRuntimeWorld.Reset();
}

void RegionBridgeRuntime::TickMainlandCellEdits(UWorld* world) {
    if (!IsLiveObject(world) || ResolveWeak(m_mainlandWorld) != world || m_activeMainlandAttachments.empty()) return;

    const auto nearVec = [](const FVector& a, const std::array<double, 3>& b, double tol = 5.0) noexcept {
        return std::abs(a.X() - b[0]) < tol && std::abs(a.Y() - b[1]) < tol && std::abs(a.Z() - b[2]) < tol;
    };
    const auto exactObj = [&](const std::string& path, const std::string& expectedClass) -> UObject* {
        if (path.empty()) return nullptr;
        const auto wide = RC::to_generic_string(path);
        auto* obj = HostFindObject(m_host, wide.c_str());
        if (!IsLiveObject(obj) || !obj->GetClassPrivate()) return nullptr;
        if (!expectedClass.empty() && RC::to_string(obj->GetClassPrivate()->GetName()) != expectedClass) return nullptr;
        return obj;
    };

    const bool hasAuthority = WorldHasAuthority(m_host, world);
    std::vector<UObject*> cachedMeshActors;
    bool meshActorsCollected = false;
    auto getMeshActors = [&]() -> const std::vector<UObject*>& {
        if (!meshActorsCollected) {
            meshActorsCollected = true;
            if (auto* smaCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.StaticMeshActor"), TEXT("StaticMeshActor"))) {
                cachedMeshActors = HostGetObjectsOfClass(m_host, smaCls);
            }
        }
        return cachedMeshActors;
    };

    for (const auto& attachment : m_activeMainlandAttachments) {
        // 1. Stock Foliage / ISM instance erasures
        for (const auto& row : attachment.Instances) {
            auto* comp = exactObj(row.Path, row.Type);
            if (!comp) {
                m_erasedInstanceComponents.erase(row.Path);
                continue;
            }
            if (auto it = m_erasedInstanceComponents.find(row.Path); it != m_erasedInstanceComponents.end() && ResolveWeak(it->second) == comp) {
                continue;
            }
            m_erasedInstanceComponents[row.Path] = MakeWeak(comp);
            try {
                auto* meshObj = GetObjectProp(comp, TEXT("StaticMesh"));
                if (!IsLiveObject(meshObj) || RC::to_string(meshObj->GetPathName()) != row.Mesh) continue;
                FnCall countCall(m_host, comp, TEXT("/Script/Engine.InstancedStaticMeshComponent:GetInstanceCount"));
                countCall.Invoke();
                if (countCall.RetInt32() != row.Count) continue;

                std::vector<int32_t> indices;
                indices.reserve(row.Points.size());
                bool allMatched = true;
                for (const auto& pt : row.Points) {
                    FnCall tfCall(m_host, comp, TEXT("/Script/Engine.InstancedStaticMeshComponent:GetInstanceTransform"));
                    tfCall.Int32(TEXT("InstanceIndex"), pt.Index).Bool(TEXT("bWorldSpace"), true);
                    tfCall.Invoke();
                    if (!tfCall.RetBool()) { allMatched = false; break; }
                    auto tf = tfCall.OutTransform(TEXT("OutInstanceTransform"));
                    if (!nearVec(tf.GetTranslation(), pt.At)) { allMatched = false; break; }
                    indices.push_back(pt.Index);
                }
                if (!allMatched || indices.empty()) continue;

                FnCall remCall(m_host, comp, TEXT("/Script/Engine.InstancedStaticMeshComponent:RemoveInstances"));
                remCall.Int32Array(TEXT("InstancesToRemove"), indices);
                remCall.Invoke();
                if (remCall.RetBool()) {
                    LogVerbose(std::format("Erased {} foliage/ISM instance(s) from '{}'.", indices.size(), row.Path));
                }
            } catch (...) {}
        }

        // 2. Stock LandscapeComponent ground swaps
        for (const auto& row : attachment.Ground) {
            auto& state = m_groundPatchStates[row.Path];
            auto* replacement = static_cast<AActor*>(ResolveWeak(state.Replacement));
            if (!IsLiveObject(replacement) || !InWorld(replacement, world)) {
                replacement = nullptr;
                for (auto* cand : getMeshActors()) {
                    if (!IsLiveObject(cand) || !cand->IsA<AActor>() || !InWorld(cand, world)) continue;
                    auto* actor = static_cast<AActor*>(cand);
                    const auto tags = ReadActorTags(actor);
                    if (std::find(tags.begin(), tags.end(), row.Tag) == tags.end()) continue;
                    auto* smc = GetObjectProp(actor, TEXT("StaticMeshComponent"));
                    auto* meshObj = IsLiveObject(smc) ? GetObjectProp(smc, TEXT("StaticMesh")) : nullptr;
                    if (IsLiveObject(meshObj) && RC::to_string(meshObj->GetPathName()) == row.Mesh) {
                        replacement = actor;
                        state.Replacement = MakeWeak(actor);
                        break;
                    }
                }
            }
            if (!IsLiveObject(replacement)) continue;

            auto* comp = exactObj(row.Path, "LandscapeComponent");
            auto* coll = exactObj(row.Collision, row.Type);
            bool cellReady = false;
            if (comp && coll) {
                try {
                    FnCall locCall(m_host, comp, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                    locCall.Invoke();
                    const auto compLoc = locCall.RetVector();
                    auto* linkedColl = GetObjectProp(comp, TEXT("CollisionComponentRef"));
                    cellReady = nearVec(compLoc, row.At) && (!IsLiveObject(linkedColl) || linkedColl == coll);
                } catch (...) { cellReady = false; }
            }

            if (!cellReady) {
                if (state.Active) {
                    try {
                        FnCall(m_host, replacement, TEXT("/Script/Engine.Actor:SetActorHiddenInGame")).Bool(TEXT("bNewHidden"), true).Invoke();
                        FnCall(m_host, replacement, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke();
                    } catch (...) {}
                    state.Component.Reset();
                    state.Collision.Reset();
                    state.Active = false;
                }
                continue;
            }

            if (state.Active && ResolveWeak(state.Component) == comp && ResolveWeak(state.Collision) == coll) {
                continue;
            }
            try {
                FnCall(m_host, replacement, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), true).Invoke();
                FnCall(m_host, replacement, TEXT("/Script/Engine.Actor:SetActorHiddenInGame")).Bool(TEXT("bNewHidden"), false).Invoke();
                FnCall(m_host, coll, TEXT("/Script/Engine.PrimitiveComponent:SetCollisionEnabled")).UInt8(TEXT("NewType"), 0).Invoke();
                FnCall(m_host, comp, TEXT("/Script/Engine.SceneComponent:SetVisibility"))
                    .Bool(TEXT("bNewVisibility"), false)
                    .Bool(TEXT("bPropagateToChildren"), false)
                    .Invoke();
                state.Component = MakeWeak(comp);
                state.Collision = MakeWeak(coll);
                state.Active = true;
                LogInfo(std::format("Mainland ground patch '{}' swapped stock landscape cell '{}'.", row.Tag, row.Path));
            } catch (...) {}
        }

        // 3. Stock StaticMeshActor suppressions
        for (const auto& row : attachment.Removals) {
            auto* obj = exactObj(row.Path, "StaticMeshActor");
            if (!obj || !obj->IsA<AActor>()) {
                m_suppressedActors.erase(row.Path);
                continue;
            }
            if (auto it = m_suppressedActors.find(row.Path); it != m_suppressedActors.end() && ResolveWeak(it->second) == obj) {
                continue;
            }
            m_suppressedActors[row.Path] = MakeWeak(obj);
            try {
                auto* actor = static_cast<AActor*>(obj);
                auto* smc = GetObjectProp(actor, TEXT("StaticMeshComponent"));
                auto* meshObj = IsLiveObject(smc) ? GetObjectProp(smc, TEXT("StaticMesh")) : nullptr;
                if (!IsLiveObject(meshObj) || RC::to_string(meshObj->GetPathName()) != row.Mesh) continue;
                if (!nearVec(GetActorLocationSafe(m_host, actor), row.At)) continue;
                FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetActorHiddenInGame")).Bool(TEXT("bNewHidden"), true).Invoke();
                FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke();
                LogVerbose(std::format("Suppressed stock StaticMeshActor '{}'.", row.Path));
            } catch (...) {}
        }

        // 4. Stock BP_WorldBoundary_C openings
        if (hasAuthority && !attachment.BoundaryOpenings.empty()) {
            for (const auto& bo : attachment.BoundaryOpenings) {
                const std::string bndKey = bo.ActorMatch + std::format(":{:.0f}:{:.0f}:{:.0f}", bo.At.X, bo.At.Y, bo.HalfWidthCm);
                if (m_openedBoundaries.contains(bndKey)) continue;

                if (!bo.WaitForLevel.empty()) {
                    const auto it = m_mainlandStreamHandles.find(ToLowerAscii(bo.WaitForLevel));
                    auto* streamObj = (it != m_mainlandStreamHandles.end()) ? ResolveWeak(it->second) : nullptr;
                    if (!IsLiveObject(streamObj)) continue;
                    bool loaded = false;
                    try {
                        FnCall isLoaded(m_host, streamObj, TEXT("/Script/Engine.LevelStreaming:IsLevelLoaded"));
                        isLoaded.Invoke();
                        loaded = isLoaded.RetBool();
                    } catch (...) { loaded = false; }
                    if (!loaded) continue;
                }

                auto* bndCls = ResolveClassByPathOrName(m_host, nullptr, TEXT("BP_WorldBoundary_C"));
                if (!bndCls) continue;
                AActor* boundary = nullptr;
                for (auto* cand : HostGetObjectsOfClass(m_host, bndCls)) {
                    if (!IsLiveObject(cand) || !cand->IsA<AActor>() || !InWorld(cand, world)) continue;
                    if (cand->HasAnyFlags(RF_Transient)) continue;
                    if (!bo.ActorMatch.empty()) {
                        const auto pathStr = RC::to_string(cand->GetPathName());
                        if (pathStr.find(bo.ActorMatch) == std::string::npos) continue;
                    }
                    boundary = static_cast<AActor*>(cand);
                    break;
                }
                if (!boundary) continue;
                auto* box = GetObjectProp(boundary, TEXT("Box"));
                if (!IsLiveObject(box)) continue;

                try {
                    const auto readVec = [&](UObject* o, const TCHAR* fn) {
                        FnCall c(m_host, o, fn); c.Invoke(); return c.RetVector();
                    };
                    const auto here = readVec(box, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                    const auto base = GetActorLocationSafe(m_host, boundary);
                    FnCall rotCall(m_host, boundary, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                    rotCall.Invoke();
                    const auto rot = rotCall.RetRotator();
                    const auto scale = readVec(boundary, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                    const auto inner = readVec(box, TEXT("/Script/Engine.BoxComponent:GetUnscaledBoxExtent"));
                    const auto scaled = readVec(box, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));

                    const bool xAxis = scaled.X() > scaled.Y();
                    const auto tangent = xAxis
                        ? readVec(box, TEXT("/Script/Engine.SceneComponent:GetForwardVector"))
                        : readVec(box, TEXT("/Script/Engine.SceneComponent:GetRightVector"));
                    const double extent = xAxis ? scaled.X() : scaled.Y();
                    const double localExtent = xAxis ? inner.X() : inner.Y();
                    if (extent <= 1500.0 || std::abs(here.X() - bo.At.X) > 15000.0 || std::abs(here.Y() - bo.At.Y) > 15000.0) {
                        continue;
                    }
                    const double position = (bo.At.X - here.X()) * tangent.X() + (bo.At.Y - here.Y()) * tangent.Y();
                    const double low = position - bo.HalfWidthCm;
                    const double high = position + bo.HalfWidthCm;
                    if (!(low > -extent + 75.0 && high < extent - 75.0 && std::abs(tangent.Z()) < 0.05)) {
                        m_openedBoundaries.insert(bndKey);
                        LogWarn(std::format("Boundary opening at ({:.0f}, {:.0f}) does not fit stock boundary extent {:.0f}.", bo.At.X, bo.At.Y, extent));
                        continue;
                    }

                    const double lengthA = low + extent;
                    const double lengthB = extent - high;
                    const double centerA = (-extent + low) * 0.5;
                    const double centerB = (high + extent) * 0.5;
                    const auto moved = [&](double dist) {
                        return FVector(base.X() + tangent.X() * dist, base.Y() + tangent.Y() * dist, base.Z() + tangent.Z() * dist);
                    };
                    const auto resized = [&](double len) {
                        const double half = localExtent * len / (2.0 * extent);
                        return FVector(xAxis ? half : inner.X(), xAxis ? inner.Y() : half, inner.Z());
                    };

                    auto* other = SpawnActorSafe(m_host, world, boundary->GetClassPrivate(), moved(centerB), rot, [&](AActor* seg) {
                        seg->SetFlags(RF_Transient);
                        SetBoolProp(seg, TEXT("bSkipSpudStore"), true);
                    });
                    if (!IsLiveObject(other)) continue;
                    auto* otherBox = GetObjectProp(other, TEXT("Box"));
                    if (!IsLiveObject(otherBox)) {
                        DestroyActorSafe(m_host, other);
                        continue;
                    }
                    FnCall(m_host, other, TEXT("/Script/Engine.Actor:SetActorScale3D")).Vector(TEXT("NewScale3D"), scale).Invoke();
                    FnCall(m_host, otherBox, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                        .Vector(TEXT("InBoxExtent"), resized(lengthB)).Bool(TEXT("bUpdateOverlaps"), true).Invoke();
                    FnCall(m_host, boundary, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                        .Vector(TEXT("NewLocation"), moved(centerA)).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                    FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                        .Vector(TEXT("InBoxExtent"), resized(lengthA)).Bool(TEXT("bUpdateOverlaps"), true).Invoke();

                    m_spawnedBoundarySegments.push_back(MakeWeak(other));
                    m_openedBoundaries.insert(bndKey);
                    LogInfo(std::format("Opened {:.1f}m passage in stock world boundary at ({:.0f}, {:.0f}).",
                        bo.HalfWidthCm * 2.0 / 100.0, bo.At.X, bo.At.Y));
                } catch (const std::exception& err) {
                    LogWarn(std::format("Failed to open stock world boundary at ({:.0f}, {:.0f}): {}", bo.At.X, bo.At.Y, err.what()));
                }
            }
        }
    }

    bool allSettled = true;
    bool pendingStreamLoad = false;
    for (const auto& attachment : m_activeMainlandAttachments) {
        for (const auto& row : attachment.Ground) {
            const auto it = m_groundPatchStates.find(row.Path);
            if (it == m_groundPatchStates.end() || !it->second.Active) { allSettled = false; break; }
        }
        if (hasAuthority) {
            for (const auto& bo : attachment.BoundaryOpenings) {
                const std::string bndKey = bo.ActorMatch + std::format(":{:.0f}:{:.0f}:{:.0f}", bo.At.X, bo.At.Y, bo.HalfWidthCm);
                if (!m_openedBoundaries.contains(bndKey)) {
                    allSettled = false;
                    if (!bo.WaitForLevel.empty()) {
                        const auto it = m_mainlandStreamHandles.find(ToLowerAscii(bo.WaitForLevel));
                        auto* streamObj = (it != m_mainlandStreamHandles.end()) ? ResolveWeak(it->second) : nullptr;
                        if (IsLiveObject(streamObj)) {
                            bool loaded = false;
                            try {
                                FnCall isLoaded(m_host, streamObj, TEXT("/Script/Engine.LevelStreaming:IsLevelLoaded"));
                                isLoaded.Invoke();
                                loaded = isLoaded.RetBool();
                            } catch (...) { loaded = false; }
                            if (!loaded) pendingStreamLoad = true;
                        }
                    }
                }
            }
        }
    }
    m_mainlandCellEditsSettled = allSettled;
    m_mainlandPendingStreamLoad = pendingStreamLoad;
}

void RegionBridgeRuntime::OnActorBeginPlay(AActor* actor) {
    if (m_spawningInternalActor || m_inInternalDispatch || !IsLiveObject(actor)) return;
    BoolFlagScope dispatchGuard(m_inInternalDispatch);

    UClass* cls = actor->GetClassPrivate();
    if (!cls) return;

    if (m_pendingMapLayersRetry) {
        if (auto* mapBgClass = ResolveClassByPathOrName(m_host, MapBackgroundClassPath, TEXT("MapBackground"));
            mapBgClass && actor->IsA(mapBgClass)) {
            m_oneShotResyncPending.store(true, std::memory_order_release);
            ArmSyncTimer(actor->GetWorld(), 0.05f);
        }
    }

    if (auto* playerCls = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
        playerCls && actor->IsA(playerCls)) {
        UWorld* pWorld = actor->GetWorld();
        if (IsGameplayWorld(pWorld)) {
            bool isLocal = false;
            try {
                FnCall lc(m_host, actor, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                lc.Invoke();
                isLocal = lc.RetBool();
            } catch (...) {}
            if (isLocal || WorldHasAuthority(m_host, pWorld)) {
                try {
                    EnsureWorldAreasLoaded(pWorld);
                    const auto loc = GetActorLocationSafe(m_host, actor);
                    if (const auto* reg = FindRegisteredAreaForLocation(loc)) {
                        if (reg->GroundSafetyEnabled) {
                            ArmPlayerGroundSafety(pWorld, actor, loc);
                        }
                    }
                } catch (...) {}
            }
            m_oneShotResyncPending.store(true, std::memory_order_release);
            ArmSyncTimer(pWorld, 0.05f);
        }
        return;
    }

    UWorld* activeWorld = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!IsLiveObject(activeWorld)) activeWorld = static_cast<UWorld*>(ResolveWeak(m_auxRuntimeWorld));

    if (IsLiveObject(activeWorld) && InWorld(actor, activeWorld) && !actor->HasAnyFlags(RF_Transient)) {
        if (auto* targetPointCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.TargetPoint"), TEXT("TargetPoint"));
            targetPointCls && actor->IsA(targetPointCls)) {
            const bool hasAuthority = WorldHasAuthority(m_host, activeWorld);
            const bool checkRivers = hasAuthority && !IsLiveObject(HostFindObject(m_host, TEXT("/Game/Mods/AstralGate/BP_AstralGateRelay.BP_AstralGateRelay_C:GrenadierWorldBuilderRiverTick")));
            const bool checkOaks = hasAuthority && !IsLiveObject(HostFindObject(m_host, TEXT("/Game/Mods/AstralGate/BP_AstralGateRelay.BP_AstralGateRelay_C:GrenadierWorldBuilderMoveCaveOak")));
            try {
                ProcessTargetPointMarker(activeWorld, actor, checkRivers, checkOaks);
            } catch (...) {}
            return;
        }

        if (!m_oakTargets.empty()) {
            static const FName oakName(TEXT("BP_BuildableTree_Oak_C"), FNAME_Add);
            if (cls->GetFName() == oakName) {
                try { ReconcileCaveOakActor(activeWorld, actor); } catch (...) {}
            }
        }
    }

    if (IsMainlandCellEditRelevantActor(actor)) {
        UObject* outerLevel = actor->GetOuterPrivate();
        if (!m_mainlandCellEditDirty || outerLevel != ResolveWeak(m_lastStreamedBeginLevel)) {
            m_lastStreamedBeginLevel = MakeWeak(outerLevel);
            ArmMainlandCellEdits();
        }
    }
}

void RegionBridgeRuntime::OnActorEndPlay(AActor* actor) {
    if (m_spawningInternalActor || m_inInternalDispatch || !actor) return;

    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    BoolFlagScope destroyScope(m_spawningInternalActor);

    for (auto it = m_waterVolumes.begin(); it != m_waterVolumes.end();) {
        if (ResolveWeak(it->Marker) == actor) {
            if (auto* vol = ResolveWeak(it->Volume); IsLiveObject(vol) && vol->IsA<AActor>()) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
            it = m_waterVolumes.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = m_warningMarkers.begin(); it != m_warningMarkers.end();) {
        if (ResolveWeak(it->Marker) == actor) {
            for (const auto& volRef : it->Volumes) {
                if (auto* vol = ResolveWeak(volRef); IsLiveObject(vol) && vol->IsA<AActor>()) {
                    try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
                }
            }
            it = m_warningMarkers.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = m_caveRivers.begin(); it != m_caveRivers.end();) {
        if (ResolveWeak(it->Marker) == actor) {
            if (auto* vol = ResolveWeak(it->Volume); IsLiveObject(vol) && vol->IsA<AActor>()) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
            it = m_caveRivers.erase(it);
        } else {
            ++it;
        }
    }
    if (m_caveRivers.empty()) {
        m_playersInCaveRivers.clear();
    } else {
        m_playersInCaveRivers.erase(
            std::remove_if(m_playersInCaveRivers.begin(), m_playersInCaveRivers.end(),
                [&](const WeakRef& r) { return ResolveWeak(r) == actor || !IsLiveObject(ResolveWeak(r)); }),
            m_playersInCaveRivers.end());
    }

    for (auto it = m_patrolZones.begin(); it != m_patrolZones.end();) {
        if (ResolveWeak(it->Marker) == actor) {
            if (auto* vol = ResolveWeak(it->Volume); IsLiveObject(vol) && vol->IsA<AActor>()) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
            it = m_patrolZones.erase(it);
        } else {
            it->OverlappingPlayers.erase(
                std::remove_if(it->OverlappingPlayers.begin(), it->OverlappingPlayers.end(),
                    [&](const WeakRef& r) { return ResolveWeak(r) == actor || !IsLiveObject(ResolveWeak(r)); }),
                it->OverlappingPlayers.end());
            ++it;
        }
    }

    for (auto it = m_patrolMarkerCache.begin(); it != m_patrolMarkerCache.end();) {
        if (ResolveWeak(it->second) == actor) it = m_patrolMarkerCache.erase(it);
        else ++it;
    }

    m_groundSafetyStates.erase(
        std::remove_if(m_groundSafetyStates.begin(), m_groundSafetyStates.end(),
            [&](const PlayerGroundSafetyState& s) { return ResolveWeak(s.Player) == actor || !IsLiveObject(ResolveWeak(s.Player)); }),
        m_groundSafetyStates.end());
    m_groundSafetyActive = !m_groundSafetyStates.empty();
    const auto deadWeak = MakeWeak(actor);
    if (deadWeak.Index >= 0) {
        m_lastObservedPlayerLocs.erase(deadWeak.Index);
    }

    if (IsMainlandCellEditRelevantActor(actor)) {
        UObject* outerLevel = actor->GetOuterPrivate();
        if (!m_mainlandCellEditDirty || outerLevel != ResolveWeak(m_lastStreamedEndLevel)) {
            m_lastStreamedEndLevel = MakeWeak(outerLevel);
            ArmMainlandCellEdits();
        }
    }
}

void RegionBridgeRuntime::ReconcileCaveOakActor(UWorld* world, AActor* tree) {
    if (!IsLiveObject(world) || !IsLiveObject(tree) || m_oakTargets.empty()) return;
    if (!WorldHasAuthority(m_host, world)) return;
    if (IsLiveObject(HostFindObject(m_host, TEXT("/Game/Mods/AstralGate/BP_AstralGateRelay.BP_AstralGateRelay_C:GrenadierWorldBuilderMoveCaveOak")))) {
        return;
    }

    int matchedIdx = -1;
    for (const auto& tag : ReadActorTags(tree)) {
        if (tag.starts_with("AstralIsleCaveCampTree")) {
            try { matchedIdx = std::stoi(tag.substr(22)); break; } catch (...) {}
        }
    }
    const auto targetIt = m_oakTargets.find(matchedIdx);
    if (targetIt == m_oakTargets.end()) return;

    auto* primary = static_cast<AActor*>(ResolveWeak(m_cavePrimaryOaks[matchedIdx]));
    if (!IsLiveObject(primary) || !InWorld(primary, world)) {
        m_cavePrimaryOaks[matchedIdx] = MakeWeak(tree);
        primary = tree;
    }
    if (auto* relayCls = ResolveClassByPathOrName(m_host, nullptr, TEXT("BP_AstralGateRelay_C"))) {
        const auto donePropWide = RC::to_generic_string("AstralIsleDone_CaveCampTree" + std::to_string(matchedIdx));
        for (auto* relay : HostGetObjectsOfClass(m_host, relayCls)) {
            if (IsLiveObject(relay) && InWorld(relay, world)) {
                SetBoolProp(relay, donePropWide.c_str(), true);
            }
        }
    }
    if (tree != primary) {
        struct InternalDestroyScope {
            bool& Flag;
            bool Prev;
            explicit InternalDestroyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
            ~InternalDestroyScope() { Flag = Prev; }
        } destroyScope(m_spawningInternalActor);
        try { DestroyActorSafe(m_host, tree); } catch (...) {}
    } else {
        try {
            const auto curLoc = GetActorLocationSafe(m_host, tree);
            const auto& dst = targetIt->second;
            const double dx = curLoc.X() - dst.X(), dy = curLoc.Y() - dst.Y(), dz = curLoc.Z() - dst.Z();
            if (dx * dx + dy * dy + dz * dz > 4.0) {
                auto* root = GetObjectProp(tree, TEXT("RootComponent"));
                if (IsLiveObject(root)) {
                    FnCall(m_host, root, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                    FnCall(m_host, tree, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                        .Vector(TEXT("NewLocation"), dst).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                }
            }
        } catch (...) {}
    }
}

void RegionBridgeRuntime::ProcessTargetPointMarker(UWorld* world, AActor* point, bool checkRivers, bool checkOaks) {
    if (!IsLiveObject(world) || !IsLiveObject(point)) return;
    const auto tags = ReadActorTags(point);
    if (tags.empty()) return;

    bool isWater = false;
    std::string wbClassPkg;
    double warningWidthCm = 0.0;
    bool isRiver = false;
    int oakIndex = -1;
    bool addedPatrolSpawn = false;

    for (const auto& tag : tags) {
        if (tag == "WorldBuilder_WaterVolume") {
            isWater = true;
        } else if (tag.starts_with("WBClass:/Game/")) {
            wbClassPkg = tag.substr(8);
        } else if (tag.starts_with("WBWarningCm:")) {
            try { warningWidthCm = std::stod(tag.substr(12)); } catch (...) {}
        } else if (tag == "WorldBuilder_RiverCurrent") {
            isRiver = true;
        } else if (tag.starts_with("WorldBuilder_AstralIsleCaveCampTree")) {
            try { oakIndex = std::stoi(tag.substr(35)); } catch (...) {}
        } else if (tag.starts_with("WorldBuilderPatrol_")) {
            m_patrolMarkerCache[tag] = MakeWeak(point);
            if (tag.ends_with("_0")) addedPatrolSpawn = true;
        }
    }

    if (warningWidthCm > 0.0) {
        const bool alreadyWarn = std::any_of(m_warningMarkers.begin(), m_warningMarkers.end(),
            [&](const BoundaryWarningMarker& ex) { return ResolveWeak(ex.Marker) == point; });
        if (!alreadyWarn) {
            BoundaryWarningMarker wm{MakeWeak(point), warningWidthCm, {}};
            try {
                const auto centre = GetActorLocationSafe(m_host, point);
                FnCall scaleCall(m_host, point, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                scaleCall.Invoke();
                const auto half = scaleCall.RetVector();
                if (half.X() > 10.0 && half.Y() > 10.0 && half.Z() > 10.0) {
                    const double w = std::clamp(warningWidthCm, 25.0, std::min(half.X(), half.Y()));
                    const double hz = std::max(50.0, half.Z());
                    auto addStrip = [&](const FVector& stripCenter, const FVector& stripHalf) {
                        if (auto* vol = SpawnBridgeVolume(world, stripCenter, FRotator{}, stripHalf, "__rs_warn")) {
                            wm.Volumes.push_back(MakeWeak(vol));
                        }
                    };
                    addStrip(FVector(centre.X() + half.X() - w * 0.5, centre.Y(), centre.Z()), FVector(w * 0.5, half.Y(), hz));
                    addStrip(FVector(centre.X() - half.X() + w * 0.5, centre.Y(), centre.Z()), FVector(w * 0.5, half.Y(), hz));
                    const double innerHalfX = std::max(25.0, half.X() - w);
                    addStrip(FVector(centre.X(), centre.Y() + half.Y() - w * 0.5, centre.Z()), FVector(innerHalfX, w * 0.5, hz));
                    addStrip(FVector(centre.X(), centre.Y() - half.Y() + w * 0.5, centre.Z()), FVector(innerHalfX, w * 0.5, hz));
                }
            } catch (...) {}
            m_warningMarkers.push_back(std::move(wm));
        }
    }

    if (isWater) {
        const bool alreadyHandled = std::any_of(m_waterVolumes.begin(), m_waterVolumes.end(),
            [&](const SpawnedWaterVolume& ex) { return ResolveWeak(ex.Marker) == point; });
        if (!alreadyHandled) {
            AActor* spawnedVol = nullptr;
            if (!wbClassPkg.empty()) {
                const auto slash = wbClassPkg.rfind('/');
                const auto shortName = (slash != std::string::npos) ? wbClassPkg.substr(slash + 1) : wbClassPkg;
                const auto fullClsPath = wbClassPkg + "." + shortName + "_C";
                const auto wideClsPath = RC::to_generic_string(fullClsPath);
                UClass* volCls = ResolveClassByPathOrName(m_host, wideClsPath.c_str());
                if (!volCls) volCls = LoadClassBlockingSafe(m_host, wideClsPath.c_str());
                if (!volCls) {
                    if (m_missingWaterClasses.insert(wbClassPkg).second) {
                        LogWarn(std::format("Water volume class '{}' was not found.", wbClassPkg));
                    }
                } else {
                    const bool hasAuthority = WorldHasAuthority(m_host, world);
                    UObject* cdo = volCls->GetClassDefaultObject().Get();
                    const bool replicates = IsLiveObject(cdo) && GetBoolProp(cdo, TEXT("bReplicates"), false);
                    if (hasAuthority || !replicates) {
                        try {
                            struct InternalSpawnScope {
                                bool& Flag;
                                bool Prev;
                                explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
                                ~InternalSpawnScope() { Flag = Prev; }
                            } spawnScope(m_spawningInternalActor);

                            const auto at = GetActorLocationSafe(m_host, point);
                            FnCall rotCall(m_host, point, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                            rotCall.Invoke();
                            const auto rot = rotCall.RetRotator();
                            FnCall scaleCall(m_host, point, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                            scaleCall.Invoke();
                            const auto boxHalf = scaleCall.RetVector();

                            spawnedVol = SpawnActorSafe(m_host, world, volCls, at, FRotator(0.0, rot.GetYaw(), 0.0), [](AActor* v) {
                                v->SetFlags(RF_Transient);
                                SetBoolProp(v, TEXT("bSkipSpudStore"), true);
                            });
                            if (IsLiveObject(spawnedVol)) {
                                auto getBounds = [&](FVector& originOut, FVector& extentOut) {
                                    FnCall bCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:GetActorBounds"));
                                    bCall.Bool(TEXT("bOnlyCollidingComponents"), false);
                                    if (FindProp(spawnedVol->GetFunctionByNameInChain(TEXT("GetActorBounds")), TEXT("bIncludeFromChildActors"))) {
                                        bCall.Bool(TEXT("bIncludeFromChildActors"), false);
                                    }
                                    bCall.Invoke();
                                    originOut = bCall.OutVector(TEXT("Origin"));
                                    extentOut = bCall.OutVector(TEXT("BoxExtent"));
                                };
                                FVector origin{}, extent{};
                                getBounds(origin, extent);
                                FnCall curScaleCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                                curScaleCall.Invoke();
                                const auto curScale = curScaleCall.RetVector();
                                const FVector newScale(
                                    extent.X() > 1.0 ? curScale.X() * boxHalf.X() / extent.X() : 1.0,
                                    extent.Y() > 1.0 ? curScale.Y() * boxHalf.Y() / extent.Y() : 1.0,
                                    extent.Z() > 1.0 ? curScale.Z() * boxHalf.Z() / extent.Z() : 1.0);
                                FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:SetActorScale3D"))
                                    .Vector(TEXT("NewScale3D"), newScale).Invoke();
                                getBounds(origin, extent);
                                const auto curAt = GetActorLocationSafe(m_host, spawnedVol);
                                FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                                    .Vector(TEXT("NewLocation"), FVector(
                                        curAt.X() + at.X() - origin.X(),
                                        curAt.Y() + at.Y() - origin.Y(),
                                        curAt.Z() + at.Z() - origin.Z()))
                                    .Bool(TEXT("bSweep"), false)
                                    .Bool(TEXT("bTeleport"), true)
                                    .Invoke();
                            }
                        } catch (const std::exception& err) {
                            LogWarn(std::format("Failed to spawn water volume '{}': {}", wbClassPkg, err.what()));
                        }
                    }
                }
            }
            m_waterVolumes.push_back({MakeWeak(point), MakeWeak(spawnedVol)});
        }
    }

    if (checkRivers && isRiver) {
        const bool alreadyRiver = std::any_of(m_caveRivers.begin(), m_caveRivers.end(),
            [&](const CaveRiverBox& ex) { return ResolveWeak(ex.Marker) == point; });
        if (!alreadyRiver) {
            try {
                const auto at = GetActorLocationSafe(m_host, point);
                FnCall rotCall(m_host, point, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                rotCall.Invoke();
                const auto r = rotCall.RetRotator();
                FnCall scaleCall(m_host, point, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                scaleCall.Invoke();
                const auto s = scaleCall.RetVector();
                const double roll = r.GetRoll();
                if (std::isfinite(roll) && std::abs(roll) <= 5.001) {
                    constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
                    const double yawRad = r.GetYaw() * kDegToRad;
                    const double pitchRad = r.GetPitch() * kDegToRad;
                    const FVector halfExt(
                        std::max(100.0, s.X() + 150.0),
                        std::max(100.0, s.Y() + 150.0),
                        std::max(150.0, s.Z() + 250.0));
                    AActor* riverVol = nullptr;
                    try {
                        riverVol = SpawnBridgeVolume(world, at, FRotator(r.GetPitch(), r.GetYaw(), 0.0), halfExt, "__rs_river");
                    } catch (...) {}
                    m_caveRivers.push_back(CaveRiverBox{
                        MakeWeak(point), MakeWeak(riverVol),
                        at, std::cos(yawRad), std::sin(yawRad),
                        std::cos(pitchRad), std::sin(pitchRad),
                        s.Y(), s.X(), s.Z(), roll
                    });
                }
            } catch (...) {}
        }
    }

    if (checkOaks && oakIndex >= 0) {
        try {
            m_oakTargets[oakIndex] = GetActorLocationSafe(m_host, point);
            if (auto* oakCls = ResolveClassByPathOrName(m_host, nullptr, TEXT("BP_BuildableTree_Oak_C"))) {
                for (auto* tObj : HostGetObjectsOfClass(m_host, oakCls)) {
                    if (IsLiveObject(tObj) && tObj->IsA<AActor>() && InWorld(tObj, world)) {
                        ReconcileCaveOakActor(world, static_cast<AActor*>(tObj));
                    }
                }
            }
        } catch (...) {}
    }

    if (addedPatrolSpawn && !m_activePatrolDefs.empty()) {
        EnsurePatrolProximityZones(world);
    }
}

void RegionBridgeRuntime::SyncWorldBuilderMarkers(UWorld* world) {
    if (!IsLiveObject(world)) return;
    if (ResolveWeak(m_auxRuntimeWorld) != world) {
        ResetAuxWorldState(nullptr);
        m_auxRuntimeWorld = MakeWeak(world);
    }

    auto* targetPointCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.TargetPoint"), TEXT("TargetPoint"));
    if (!targetPointCls) return;

    const bool hasAuthority = WorldHasAuthority(m_host, world);
    const bool checkRivers = hasAuthority && !IsLiveObject(HostFindObject(m_host, TEXT("/Game/Mods/AstralGate/BP_AstralGateRelay.BP_AstralGateRelay_C:GrenadierWorldBuilderRiverTick")));
    const bool checkOaks = hasAuthority && !IsLiveObject(HostFindObject(m_host, TEXT("/Game/Mods/AstralGate/BP_AstralGateRelay.BP_AstralGateRelay_C:GrenadierWorldBuilderMoveCaveOak")));

    const auto allTargetPoints = HostGetObjectsOfClass(m_host, targetPointCls);
    size_t inWorldPoints = 0;
    for (auto* obj : allTargetPoints) {
        if (!IsLiveObject(obj) || !obj->IsA<AActor>() || !InWorld(obj, world) || obj->HasAnyFlags(RF_Transient)) continue;
        ++inWorldPoints;
        try {
            ProcessTargetPointMarker(world, static_cast<AActor*>(obj), checkRivers, checkOaks);
        } catch (...) {}
    }
    m_lastMarkerTargetPointCount = inWorldPoints;

    if (auto* playerCls = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"))) {
        for (auto* pObj : HostGetObjectsOfClass(m_host, playerCls)) {
            if (!IsLiveObject(pObj) || !pObj->IsA<AActor>() || !InWorld(pObj, world)) continue;
            bool isLocal = false;
            try {
                FnCall lc(m_host, pObj, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                lc.Invoke();
                isLocal = lc.RetBool();
            } catch (...) {}
            RefreshDynamicZoneOverlapsForActor(world, static_cast<AActor*>(pObj), isLocal);
        }
    }
}

void RegionBridgeRuntime::EnsurePatrolProximityZones(UWorld* world) {
    if (!IsLiveObject(world) || m_activePatrolDefs.empty() || !WorldHasAuthority(m_host, world)) return;
    for (const auto& patrol : m_activePatrolDefs) {
        const auto markerIt = m_patrolMarkerCache.find(patrol.Tag + "_0");
        auto* spawnMarker = (markerIt != m_patrolMarkerCache.end())
            ? static_cast<AActor*>(ResolveWeak(markerIt->second))
            : nullptr;
        if (!IsLiveObject(spawnMarker) || !InWorld(spawnMarker, world)) continue;

        const bool exists = std::any_of(m_patrolZones.begin(), m_patrolZones.end(),
            [&](const PatrolProximityZone& z) {
                return z.Tag == patrol.Tag && IsLiveObject(ResolveWeak(z.Volume));
            });
        if (exists) continue;

        m_patrolZones.erase(
            std::remove_if(m_patrolZones.begin(), m_patrolZones.end(),
                [&](const PatrolProximityZone& z) { return z.Tag == patrol.Tag; }),
            m_patrolZones.end());

        try {
            const auto center = GetActorLocationSafe(m_host, spawnMarker);
            const FVector halfExt(6200.0, 6200.0, 6200.0);
            if (auto* vol = SpawnBridgeVolume(world, center, FRotator{}, halfExt, "__rs_patrol:" + patrol.Tag)) {
                PatrolProximityZone zone;
                zone.Tag = patrol.Tag;
                zone.Marker = MakeWeak(spawnMarker);
                zone.Volume = MakeWeak(vol);
                m_patrolZones.push_back(std::move(zone));
            }
        } catch (...) {}
    }
}

void RegionBridgeRuntime::FireBoundaryWarningToast(AActor* player) {
    if (!IsLiveObject(player)) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < m_nextBoundaryWarnToastAt) return;
    try {
        FnCall ctrlCall(m_host, player, TEXT("/Script/Engine.Pawn:GetController"));
        ctrlCall.Invoke();
        auto* controller = ctrlCall.RetObj();
        if (!IsLiveObject(controller)) return;
        auto* notifFn = controller->GetFunctionByNameInChain(TEXT("Client_DisplayTextNotification"));
        if (!notifFn) return;

        FnCall notify(controller, notifFn);
        for (auto* prop : TFieldRange<FProperty>(notifFn, EFieldIterationFlags::Default)) {
            if (!prop || !prop->HasAnyPropertyFlags(CPF_Parm) || prop->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
            const auto pName = prop->GetName();
            if (CastField<FTextProperty>(prop)) {
                notify.TextVal(pName.c_str(), FText(TEXT("An unknown force pushes you back.")));
            } else if (auto* sp = CastField<FStructProperty>(prop); sp && sp->GetStruct()) {
                if (FindProp(sp->GetStruct().Get(), TEXT("TagName"))) {
                    notify.GameplayTag(pName.c_str(), "None");
                }
            }
        }
        notify.Invoke();
        m_nextBoundaryWarnToastAt = now + std::chrono::seconds(8);
    } catch (...) {}
}

void RegionBridgeRuntime::TickBoundaryWarnings(UWorld* world) {
    if (!IsLiveObject(world) || m_warningMarkers.empty()) return;
    if (auto* player = FindLocalPlayerActor(m_host, world)) {
        RefreshDynamicZoneOverlapsForActor(world, player, true);
    }
}

void RegionBridgeRuntime::RefreshDynamicZoneOverlapsForActor(UWorld* world, AActor* playerActor, bool isLocalPlayer) {
    if (!IsLiveObject(world) || !IsLiveObject(playerActor)) return;
    FVector at{};
    try { at = GetActorLocationSafe(m_host, playerActor); } catch (...) { return; }
    if (!std::isfinite(at.X()) || !std::isfinite(at.Y()) || !std::isfinite(at.Z())) return;

    if (isLocalPlayer && !m_warningMarkers.empty()) {
        for (const auto& row : m_warningMarkers) {
            auto* marker = static_cast<AActor*>(ResolveWeak(row.Marker));
            if (!IsLiveObject(marker) || !InWorld(marker, world)) continue;
            try {
                const auto centre = GetActorLocationSafe(m_host, marker);
                FnCall scaleCall(m_host, marker, TEXT("/Script/Engine.Actor:GetActorScale3D"));
                scaleCall.Invoke();
                const auto half = scaleCall.RetVector();
                const double edge = std::min(half.X() - std::abs(at.X() - centre.X()), half.Y() - std::abs(at.Y() - centre.Y()));
                if (std::abs(at.Z() - centre.Z()) <= half.Z() && edge >= 0.0 && edge <= row.WidthCm) {
                    FireBoundaryWarningToast(playerActor);
                    break;
                }
            } catch (...) {}
        }
    }

    if (WorldHasAuthority(m_host, world)) {
        bool inAnyRiver = false;
        for (const auto& r : m_caveRivers) {
            const double dx = at.X() - r.At.X();
            const double dy = at.Y() - r.At.Y();
            const double dz = at.Z() - r.At.Z();
            const double along = dx * r.Fx + dy * r.Fy;
            const double x = along * r.CosPitch + dz * r.SinPitch;
            if (std::abs(x) <= r.Length + 200.0 && std::abs(dy * r.Fx - dx * r.Fy) <= r.Width + 200.0
                && std::abs(dz) <= r.Depth + 350.0) {
                inAnyRiver = true;
                break;
            }
        }
        if (inAnyRiver) {
            const bool already = std::any_of(m_playersInCaveRivers.begin(), m_playersInCaveRivers.end(),
                [&](const WeakRef& ref) { return ResolveWeak(ref) == playerActor; });
            if (!already) m_playersInCaveRivers.push_back(MakeWeak(playerActor));
            SyncPeriodicTimers(world);
        }

        for (auto& zone : m_patrolZones) {
            auto* marker = static_cast<AActor*>(ResolveWeak(zone.Marker));
            if (!IsLiveObject(marker) || !InWorld(marker, world)) continue;
            try {
                const auto mc = GetActorLocationSafe(m_host, marker);
                const bool inside = std::abs(at.X() - mc.X()) <= 6200.0
                    && std::abs(at.Y() - mc.Y()) <= 6200.0
                    && std::abs(at.Z() - mc.Z()) <= 6200.0;
                auto existing = std::find_if(zone.OverlappingPlayers.begin(), zone.OverlappingPlayers.end(),
                    [&](const WeakRef& ref) { return ResolveWeak(ref) == playerActor; });
                if (inside && existing == zone.OverlappingPlayers.end()) {
                    zone.OverlappingPlayers.push_back(MakeWeak(playerActor));
                    SyncPeriodicTimers(world);
                } else if (!inside && existing != zone.OverlappingPlayers.end()) {
                    zone.OverlappingPlayers.erase(existing);
                }
            } catch (...) {}
        }
    }
}

bool RegionBridgeRuntime::HandleDynamicVolumeOverlap(
    UWorld* world,
    UObject* volumeObj,
    AActor* playerActor,
    bool isLocalPlayer,
    bool entered)
{
    for (const auto& wm : m_warningMarkers) {
        for (const auto& volRef : wm.Volumes) {
            if (ResolveWeak(volRef) == volumeObj) {
                if (entered && isLocalPlayer) {
                    FireBoundaryWarningToast(playerActor);
                }
                return true;
            }
        }
    }

    for (const auto& r : m_caveRivers) {
        if (ResolveWeak(r.Volume) == volumeObj) {
            if (entered && WorldHasAuthority(m_host, world)) {
                const bool already = std::any_of(m_playersInCaveRivers.begin(), m_playersInCaveRivers.end(),
                    [&](const WeakRef& ref) { return ResolveWeak(ref) == playerActor; });
                if (!already) m_playersInCaveRivers.push_back(MakeWeak(playerActor));
                SyncPeriodicTimers(world);
            }
            return true;
        }
    }

    for (auto& zone : m_patrolZones) {
        if (ResolveWeak(zone.Volume) == volumeObj) {
            auto existing = std::find_if(zone.OverlappingPlayers.begin(), zone.OverlappingPlayers.end(),
                [&](const WeakRef& ref) { return ResolveWeak(ref) == playerActor; });
            if (entered) {
                if (existing == zone.OverlappingPlayers.end()) {
                    zone.OverlappingPlayers.push_back(MakeWeak(playerActor));
                }
                SyncPeriodicTimers(world);
            } else if (existing != zone.OverlappingPlayers.end()) {
                bool stillInside = false;
                if (auto* marker = static_cast<AActor*>(ResolveWeak(zone.Marker)); IsLiveObject(marker)) {
                    try {
                        const auto at = GetActorLocationSafe(m_host, playerActor);
                        const auto mc = GetActorLocationSafe(m_host, marker);
                        stillInside = std::abs(at.X() - mc.X()) <= 6000.0
                            && std::abs(at.Y() - mc.Y()) <= 6000.0
                            && std::abs(at.Z() - mc.Z()) <= 6000.0;
                    } catch (...) {}
                }
                if (!stillInside) {
                    zone.OverlappingPlayers.erase(existing);
                }
            }
            return true;
        }
    }

    return false;
}

void RegionBridgeRuntime::TickPatrols(UWorld* world) {
    if (!IsLiveObject(world) || m_activePatrolDefs.empty() || !WorldHasAuthority(m_host, world)) return;

    auto* healthCls = ResolveClassByPathOrName(m_host, TEXT("/Script/Dominion.HealthComponent"), TEXT("HealthComponent"));
    auto* playerCls = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
    auto* aiLib = HostFindObject(m_host, TEXT("/Script/AIModule.Default__AIBlueprintHelperLibrary"));
    if (!aiLib) {
        if (auto* aiCls = ResolveClassByPathOrName(m_host, TEXT("/Script/AIModule.AIBlueprintHelperLibrary"), TEXT("AIBlueprintHelperLibrary"))) {
            aiLib = aiCls->GetClassDefaultObject().Get();
        }
    }
    if (!healthCls || !playerCls || !aiLib) return;

    const double nowSec = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();

    std::map<std::string, AActor*> markers;
    for (auto it = m_patrolMarkerCache.begin(); it != m_patrolMarkerCache.end();) {
        auto* pt = static_cast<AActor*>(ResolveWeak(it->second));
        if (IsLiveObject(pt) && InWorld(pt, world)) {
            markers[it->first] = pt;
            ++it;
        } else {
            it = m_patrolMarkerCache.erase(it);
        }
    }
    if (markers.empty()) return;

    auto isLiving = [&](AActor* pawn, UObject* healthComp) -> bool {
        if (!IsLiveObject(pawn)) return false;
        if (!IsLiveObject(healthComp)) return true;
        try {
            FnCall deadCall(m_host, healthComp, TEXT("/Script/Dominion.HealthComponent:IsDead"));
            deadCall.Invoke();
            return !deadCall.RetBool();
        } catch (...) {
            return true;
        }
    };

    std::vector<std::pair<AActor*, FVector>> livingPlayers;
    bool playersCollected = false;
    auto playerNear = [&](AActor* refActor, double radiusCm) -> bool {
        if (radiusCm <= 0.0 || !IsLiveObject(refActor)) return false;
        if (!playersCollected) {
            playersCollected = true;
            for (auto* pObj : HostGetObjectsOfClass(m_host, playerCls)) {
                if (!IsLiveObject(pObj) || !pObj->IsA<AActor>() || !InWorld(pObj, world)) continue;
                auto* pa = static_cast<AActor*>(pObj);
                UObject* hc = nullptr;
                try {
                    FnCall getComp(m_host, pa, TEXT("/Script/Engine.Actor:GetComponentByClass"));
                    getComp.Obj(TEXT("ComponentClass"), healthCls).Invoke();
                    hc = getComp.RetObj();
                } catch (...) {}
                if (!isLiving(pa, hc)) continue;
                try { livingPlayers.emplace_back(pa, GetActorLocationSafe(m_host, pa)); } catch (...) {}
            }
        }
        if (livingPlayers.empty()) return false;
        FVector at{};
        try { at = GetActorLocationSafe(m_host, refActor); } catch (...) { return false; }
        const double r2 = radiusCm * radiusCm;
        for (const auto& [_, pl] : livingPlayers) {
            const double dx = pl.X() - at.X(), dy = pl.Y() - at.Y(), dz = pl.Z() - at.Z();
            if (dx * dx + dy * dy + dz * dz < r2) return true;
        }
        return false;
    };

    for (const auto& patrol : m_activePatrolDefs) {
        const auto spawnIt = markers.find(patrol.Tag + "_0");
        AActor* spawnMarker = (spawnIt != markers.end()) ? spawnIt->second : nullptr;
        auto stateIt = m_patrolStates.find(patrol.Tag);

        if (!IsLiveObject(spawnMarker)) {
            if (stateIt != m_patrolStates.end()) {
                auto* pawn = static_cast<AActor*>(ResolveWeak(stateIt->second.Pawn));
                auto* hc = ResolveWeak(stateIt->second.Health);
                if (isLiving(pawn, hc)) {
                    struct InternalDestroyScope {
                        bool& Flag;
                        bool Prev;
                        explicit InternalDestroyScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
                        ~InternalDestroyScope() { Flag = Prev; }
                    } destroyScope(m_spawningInternalActor);
                    try { DestroyActorSafe(m_host, pawn); } catch (...) {}
                }
                m_patrolStates.erase(stateIt);
            }
            continue;
        }
        if (m_retiredPatrols.contains(patrol.Tag)) continue;

        if (stateIt == m_patrolStates.end()) {
            if (!playerNear(spawnMarker, 6000.0)) continue;
            PatrolRuntimeState init{};
            init.Index = 0;
            init.Direction = 1;
            init.NextTimeSec = nowSec + patrol.Delay;
            stateIt = m_patrolStates.emplace(patrol.Tag, init).first;
        }

        auto& st = stateIt->second;
        auto* pawn = static_cast<AActor*>(ResolveWeak(st.Pawn));
        auto* hc = ResolveWeak(st.Health);

        if (st.Spawned && !st.Dead && !isLiving(pawn, hc)) {
            st.Dead = true;
            st.NextTimeSec = nowSec + patrol.Seconds;
            if (patrol.Respawn == "none") {
                m_retiredPatrols.insert(patrol.Tag);
                continue;
            }
        }
        if (st.Dead && patrol.Respawn == "onReentry" && !playerNear(spawnMarker, 6000.0)) {
            m_patrolStates.erase(stateIt);
            continue;
        }

        if (nowSec >= st.NextTimeSec && (!st.Spawned || (st.Dead && patrol.Respawn == "timer" && playerNear(spawnMarker, 6000.0)))) {
            st.NextTimeSec = nowSec + 1.2;
            const auto wideCls = RC::to_generic_string(patrol.Class);
            UClass* aiCls = ResolveClassByPathOrName(m_host, wideCls.c_str());
            if (!aiCls) aiCls = LoadClassBlockingSafe(m_host, wideCls.c_str());
            if (aiCls) {
                try {
                    struct InternalSpawnScope {
                        bool& Flag;
                        bool Prev;
                        explicit InternalSpawnScope(bool& f) : Flag(f), Prev(f) { Flag = true; }
                        ~InternalSpawnScope() { Flag = Prev; }
                    } spawnScope(m_spawningInternalActor);

                    auto at = GetActorLocationSafe(m_host, spawnMarker);
                    FVector floorImpact{}, floorNormal{};
                    bool floorPen = false;
                    bool haveFloor = LineTraceGroundSafe(
                        m_host, world,
                        FVector(at.X(), at.Y(), at.Z() + 350.0),
                        FVector(at.X(), at.Y(), at.Z() - 1800.0),
                        {spawnMarker}, floorImpact, false, floorNormal, floorPen);
                    if (!haveFloor || floorPen || (std::isfinite(floorNormal.Z()) && floorNormal.Z() < 0.35)) {
                        FVector cImpact{}, cNormal{};
                        bool cPen = false;
                        if (LineTraceGroundSafe(
                                m_host, world,
                                FVector(at.X(), at.Y(), at.Z() + 350.0),
                                FVector(at.X(), at.Y(), at.Z() - 1800.0),
                                {spawnMarker}, cImpact, true, cNormal, cPen)
                            && !cPen && (!std::isfinite(cNormal.Z()) || cNormal.Z() >= 0.35)) {
                            floorImpact = cImpact;
                            haveFloor = true;
                        } else {
                            haveFloor = false;
                        }
                    }
                    if (!haveFloor) {
                        // Sublevel ground collision is still streaming in; wait until solid ground exists.
                        st.NextTimeSec = nowSec + 0.75;
                        continue;
                    }
                    at = FVector(at.X(), at.Y(), std::max(at.Z(), floorImpact.Z()) + 92.0);
                    FnCall spawnAi(m_host, aiLib, TEXT("/Script/AIModule.AIBlueprintHelperLibrary:SpawnAIFromClass"));
                    spawnAi.Obj(TEXT("WorldContextObject"), spawnMarker)
                           .Obj(TEXT("PawnClass"), aiCls)
                           .Obj(TEXT("BehaviorTree"), nullptr)
                           .Vector(TEXT("Location"), at)
                           .Rotator(TEXT("Rotation"), FRotator{})
                           .Bool(TEXT("bNoCollisionFail"), true);
                    if (FindProp(aiLib->GetFunctionByNameInChain(TEXT("SpawnAIFromClass")), TEXT("Owner"))) {
                        spawnAi.Obj(TEXT("Owner"), nullptr);
                    }
                    spawnAi.Invoke();
                    if (auto* spawnedObj = spawnAi.RetObj(); IsLiveObject(spawnedObj) && spawnedObj->IsA<AActor>()) {
                        pawn = static_cast<AActor*>(spawnedObj);
                        SetBoolProp(pawn, TEXT("bSkipSpudStore"), true);
                        UObject* newHc = nullptr;
                        try {
                            FnCall getComp(m_host, pawn, TEXT("/Script/Engine.Actor:GetComponentByClass"));
                            getComp.Obj(TEXT("ComponentClass"), healthCls).Invoke();
                            newHc = getComp.RetObj();
                        } catch (...) {}
                        st.Pawn = MakeWeak(pawn);
                        st.Health = MakeWeak(newHc);
                        st.Spawned = true;
                        st.Dead = false;
                        st.Complete = false;
                        st.Patrolling = false;
                        st.Index = 0;
                        st.Direction = 1;
                        st.NextTimeSec = nowSec + 1.2;
                    }
                } catch (const std::exception& err) {
                    LogWarn(std::format("Failed to spawn patrol '{}': {}", patrol.Tag, err.what()));
                }
            }
        }

        if (st.Spawned && !st.Dead && IsLiveObject(pawn)) {
            UObject* ctrl = nullptr;
            try {
                FnCall getCtrl(m_host, pawn, TEXT("/Script/Engine.Pawn:GetController"));
                getCtrl.Invoke();
                ctrl = getCtrl.RetObj();
            } catch (...) {}
            const bool engaged = playerNear(pawn, patrol.Aggro);
            if (IsLiveObject(ctrl)) {
                if (auto* brainComp = GetObjectProp(ctrl, TEXT("BrainComponent")); IsLiveObject(brainComp)) {
                    try {
                        if (!engaged && !st.Patrolling) {
                            FnCall(m_host, brainComp, TEXT("/Script/AIModule.BrainComponent:StopLogic"))
                                .Str(TEXT("Reason"), TEXT("RegionBridge patrol")).Invoke();
                            FnCall(m_host, ctrl, TEXT("/Script/Engine.Controller:StopMovement")).Invoke();
                            st.Patrolling = true;
                        } else if (engaged && st.Patrolling) {
                            FnCall(m_host, ctrl, TEXT("/Script/Engine.Controller:StopMovement")).Invoke();
                            FnCall(m_host, brainComp, TEXT("/Script/AIModule.BrainComponent:RestartLogic")).Invoke();
                            st.Patrolling = false;
                        }
                    } catch (...) {}
                }
            }

            const size_t waypointCount = patrol.Waits.size();
            if (!engaged && !st.Complete && waypointCount > 0 && nowSec >= st.NextTimeSec && IsLiveObject(ctrl)) {
                // Waypoints in WorldBuilder are 1-indexed (WorldBuilderPatrol_<id>_1 .. _N)
                const auto wpIt = markers.find(patrol.Tag + "_" + std::to_string(st.Index + 1));
                AActor* wpMarker = (wpIt != markers.end()) ? wpIt->second : nullptr;
                if (IsLiveObject(wpMarker)) {
                    try {
                        const auto dst = GetActorLocationSafe(m_host, wpMarker);
                        const auto here = GetActorLocationSafe(m_host, pawn);
                        const double dx = here.X() - dst.X(), dy = here.Y() - dst.Y();
                        if (dx * dx + dy * dy <= 120.0 * 120.0 && std::abs(here.Z() - dst.Z()) <= 350.0) {
                            const double waitSec = st.Index < waypointCount ? patrol.Waits[st.Index] : 0.25;
                            st.NextTimeSec = nowSec + std::max(waitSec, 0.25);
                            if (patrol.Mode == "oneWay" && st.Index + 1 >= waypointCount) {
                                st.Complete = true;
                            } else if (patrol.Mode == "pingPong" && waypointCount > 1) {
                                if (st.Index + 1 >= waypointCount) st.Direction = -1;
                                if (st.Index == 0) st.Direction = 1;
                                st.Index = static_cast<size_t>(static_cast<int>(st.Index) + st.Direction);
                            } else {
                                st.Index = (st.Index + 1) % waypointCount;
                            }
                        } else {
                            uint8_t moveStatus = 0;
                            try {
                                FnCall ms(m_host, ctrl, TEXT("/Script/AIModule.AIController:GetMoveStatus"));
                                ms.Invoke();
                                moveStatus = ms.RetUInt8();
                            } catch (...) {}
                            if (moveStatus != 3) {
                                if (auto* moveComp = GetObjectProp(pawn, TEXT("CharacterMovement")); IsLiveObject(moveComp)) {
                                    SetFloatProp(moveComp, TEXT("MaxWalkSpeed"), patrol.Speed == "run" ? 385.0f : 175.0f);
                                }
                                FnCall moveCall(m_host, ctrl, TEXT("/Script/AIModule.AIController:MoveToLocation"));
                                moveCall.Vector(TEXT("Dest"), dst)
                                        .Float(TEXT("AcceptanceRadius"), 70.0f)
                                        .Bool(TEXT("bStopOnOverlap"), false)
                                        .Bool(TEXT("bUsePathfinding"), true)
                                        .Bool(TEXT("bProjectDestinationToNavigation"), true)
                                        .Bool(TEXT("bCanStrafe"), false)
                                        .Obj(TEXT("FilterClass"), nullptr)
                                        .Bool(TEXT("bAllowPartialPath"), false)
                                        .Invoke();
                                st.NextTimeSec = nowSec + 0.75;
                            }
                        }
                    } catch (...) {}
                }
            }
        }
    }

    for (auto& zone : m_patrolZones) {
        zone.OverlappingPlayers.erase(
            std::remove_if(zone.OverlappingPlayers.begin(), zone.OverlappingPlayers.end(),
                [&](const WeakRef& ref) {
                    auto* pa = static_cast<AActor*>(ResolveWeak(ref));
                    auto* mk = static_cast<AActor*>(ResolveWeak(zone.Marker));
                    if (!IsLiveObject(pa) || !InWorld(pa, world) || !IsLiveObject(mk)) return true;
                    try {
                        const auto at = GetActorLocationSafe(m_host, pa);
                        const auto mc = GetActorLocationSafe(m_host, mk);
                        return std::abs(at.X() - mc.X()) > 6300.0
                            || std::abs(at.Y() - mc.Y()) > 6300.0
                            || std::abs(at.Z() - mc.Z()) > 6300.0;
                    } catch (...) { return true; }
                }),
            zone.OverlappingPlayers.end());
    }
}

void RegionBridgeRuntime::TickCaveRivers(UWorld* world) {
    if (!IsLiveObject(world) || m_caveRivers.empty() || m_playersInCaveRivers.empty() || !WorldHasAuthority(m_host, world)) {
        m_playersInCaveRivers.clear();
        return;
    }

    for (auto it = m_playersInCaveRivers.begin(); it != m_playersInCaveRivers.end();) {
        auto* obj = ResolveWeak(*it);
        if (!IsLiveObject(obj) || !obj->IsA<AActor>() || !InWorld(obj, world)) {
            it = m_playersInCaveRivers.erase(it);
            continue;
        }
        auto* pawn = static_cast<AActor*>(obj);
        auto* moveComp = GetObjectProp(pawn, TEXT("CharacterMovement"));
        auto* capsule = GetObjectProp(pawn, TEXT("CapsuleComponent"));
        if (!IsLiveObject(moveComp) || !IsLiveObject(capsule)) {
            it = m_playersInCaveRivers.erase(it);
            continue;
        }

        bool nearAnyRiverVolume = false;
        try {
            FnCall hhCall(m_host, capsule, TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
            hhCall.Invoke();
            const double halfHeight = hhCall.RetFloat();
            auto at = GetActorLocationSafe(m_host, pawn);
            const double feetZ = at.Z() - halfHeight;

            FnCall groundCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:IsMovingOnGround"));
            groundCall.Invoke();
            const bool onGround = groundCall.RetBool();

            for (const auto& r : m_caveRivers) {
                const double dx = at.X() - r.At.X();
                const double dy = at.Y() - r.At.Y();
                const double dz = feetZ - r.At.Z();
                const double along = dx * r.Fx + dy * r.Fy;
                const double x = along * r.CosPitch + dz * r.SinPitch;
                const double cross = std::abs(dy * r.Fx - dx * r.Fy);
                const double z = dz * r.CosPitch - along * r.SinPitch;
                if (std::abs(x) <= r.Length + 250.0 && cross <= r.Width + 250.0 && std::abs(z) <= r.Depth + 350.0) {
                    nearAnyRiverVolume = true;
                }
                if (onGround && std::abs(x) <= r.Length && cross <= r.Width
                    && z <= -10.0 && z >= -std::min(r.Depth, 120.0)) {
                    FnCall(m_host, pawn, TEXT("/Script/Engine.Actor:K2_AddActorWorldOffset"))
                        .Vector(TEXT("DeltaLocation"), FVector(r.Fx * r.Speed * 10.0, r.Fy * r.Speed * 10.0, 0.0))
                        .Bool(TEXT("bSweep"), true)
                        .Bool(TEXT("bTeleport"), false)
                        .Invoke();
                    break;
                }
            }
        } catch (...) {}

        if (!nearAnyRiverVolume) {
            it = m_playersInCaveRivers.erase(it);
        } else {
            ++it;
        }
    }
}

void RegionBridgeRuntime::CacheModMapTexturesAndAreas(
    UWorld* world,
    uint64_t revision,
    const std::vector<PS::MapAreas::Area>& areas)
{
    if (!IsLiveObject(world) || areas.empty()) return;
    const auto cacheDir = PS::ModMapCacheStore::ResolveProcessCacheDirectory();
    if (cacheDir.empty()) return;

    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    auto* renderLib = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetRenderingLibrary"));
    auto* textureClass = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.Texture2D"), TEXT("Texture2D"));

    bool exportedAnyPng = false;
    if (ksl && renderLib && textureClass) {
        auto resolveEnumByte = [](FProperty* prop, std::string_view wanted, uint8_t fallback) -> uint8_t {
            UEnum* e = nullptr;
            if (auto* ep = CastField<FEnumProperty>(prop)) e = ep->GetEnum();
            else if (auto* bp = CastField<FByteProperty>(prop)) e = bp->GetEnum().Get();
            if (e) {
                const auto lowWanted = ToLowerAscii(std::string(wanted));
                for (const auto& pair : e->GetEnumNames()) {
                    auto nm = ToLowerAscii(RC::to_string(pair.Key.ToString()));
                    if (const auto sep = nm.rfind("::"); sep != std::string::npos) nm = nm.substr(sep + 2);
                    if (nm == lowWanted) return static_cast<uint8_t>(pair.Value);
                }
            }
            return fallback;
        };

        for (const auto& area : areas) {
            const std::string cookedTex = PS::ModMapCacheStore::PrimaryCookedTextureForArea(area);
            if (cookedTex.empty()) continue;
            const std::string attemptKey = ToLowerAscii(area.Key() + "|" + cookedTex);
            if (PS::ModMapCacheStore::HasCachedImage(cacheDir, area.Owner, area.Id)) {
                m_exportedMapTextures.insert(attemptKey);
                continue;
            }
            if (!m_exportedMapTextures.insert(attemptKey).second) continue;

            UObject* renderTarget = nullptr;
            try {
                const auto assetWide = RC::to_generic_string(cookedTex);
                FnCall loadCall(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                loadCall.SoftObject(TEXT("Asset"), assetWide.c_str()).Invoke();
                auto* tex = loadCall.RetObj();
                if (!IsLiveObject(tex) || !tex->IsA(textureClass)) continue;

                const auto readDim = [&](const TCHAR* fn) {
                    FnCall g(m_host, tex, fn); g.Invoke(); return g.RetInt32();
                };
                const int32_t srcW = readDim(TEXT("/Script/Engine.Texture2D:Blueprint_GetSizeX"));
                const int32_t srcH = readDim(TEXT("/Script/Engine.Texture2D:Blueprint_GetSizeY"));
                if (srcW < 4 || srcH < 4 || srcW > 8192 || srcH > 8192) continue;

                constexpr int32_t kMaxEdge = 1024;
                int32_t capW = srcW, capH = srcH;
                if (capW > kMaxEdge || capH > kMaxEdge) {
                    if (capW >= capH) {
                        capH = std::max(4, static_cast<int32_t>(std::lround(double(capH) * kMaxEdge / capW)));
                        capW = kMaxEdge;
                    } else {
                        capW = std::max(4, static_cast<int32_t>(std::lround(double(capW) * kMaxEdge / capH)));
                        capH = kMaxEdge;
                    }
                }

                FnCall createRt(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:CreateRenderTarget2D"));
                createRt.Obj(TEXT("WorldContextObject"), world)
                        .Int32(TEXT("Width"), capW)
                        .Int32(TEXT("Height"), capH);
                if (auto* fmtProp = createRt.Param(TEXT("Format"))) {
                    createRt.UInt8(TEXT("Format"), resolveEnumByte(fmtProp, "RTF_RGBA8_SRGB", 2));
                }
                if (FindProp(renderLib->GetFunctionByNameInChain(TEXT("CreateRenderTarget2D")), TEXT("bAutoGenerateMipMaps"))) {
                    createRt.Bool(TEXT("bAutoGenerateMipMaps"), false);
                }
                if (FindProp(renderLib->GetFunctionByNameInChain(TEXT("CreateRenderTarget2D")), TEXT("bSupportUAVs"))) {
                    createRt.Bool(TEXT("bSupportUAVs"), false);
                }
                createRt.Invoke();
                renderTarget = createRt.RetObj();
                if (!IsLiveObject(renderTarget)) continue;

                auto drawAndReadPass = [&](std::string_view blendName, uint8_t blendFallback) -> std::vector<uint8_t> {
                    FnCall clearRt(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ClearRenderTarget2D"));
                    clearRt.Obj(TEXT("WorldContextObject"), world).Obj(TEXT("TextureRenderTarget"), renderTarget).Invoke();

                    FnCall beginDraw(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:BeginDrawCanvasToRenderTarget"));
                    beginDraw.Obj(TEXT("WorldContextObject"), world).Obj(TEXT("TextureRenderTarget"), renderTarget).Invoke();
                    UObject* canvas = beginDraw.OutObj(TEXT("Canvas"));
                    UStruct* ctxStruct = nullptr;
                    void* srcCtx = beginDraw.RawOutStruct(TEXT("Context"), ctxStruct);
                    auto* srcCtxProp = CastField<FStructProperty>(beginDraw.Param(TEXT("Context")));

                    FnCall endDraw(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:EndDrawCanvasToRenderTarget"));
                    endDraw.Obj(TEXT("WorldContextObject"), world);
                    UStruct* dstCtxStruct = nullptr;
                    void* dstCtx = endDraw.RawOutStruct(TEXT("Context"), dstCtxStruct);
                    auto* dstCtxProp = CastField<FStructProperty>(endDraw.Param(TEXT("Context")));
                    if (!srcCtx || !dstCtx || !srcCtxProp || !dstCtxProp || srcCtxProp->GetElementSize() != dstCtxProp->GetElementSize()) {
                        throw std::runtime_error("DrawToRenderTargetContext layout mismatch");
                    }
                    std::memcpy(dstCtx, srcCtx, static_cast<size_t>(srcCtxProp->GetElementSize()));
                    std::memset(srcCtx, 0, static_cast<size_t>(srcCtxProp->GetElementSize()));

                    try {
                        if (!IsLiveObject(canvas)) throw std::runtime_error("BeginDrawCanvasToRenderTarget returned null Canvas");
                        FnCall draw(m_host, canvas, TEXT("/Script/Engine.Canvas:K2_DrawTexture"));
                        draw.Obj(TEXT("RenderTexture"), tex);
                        auto setVec2 = [&](const TCHAR* pname, double vx, double vy) {
                            UStruct* st = nullptr;
                            void* ptr = draw.RawOutStruct(pname, st);
                            if (!ptr || !st) return;
                            if (auto* px = CastField<FNumericProperty>(FindProp(st, TEXT("X")))) px->SetFloatingPointPropertyValue(px->ContainerPtrToValuePtr<void>(ptr), vx);
                            if (auto* py = CastField<FNumericProperty>(FindProp(st, TEXT("Y")))) py->SetFloatingPointPropertyValue(py->ContainerPtrToValuePtr<void>(ptr), vy);
                        };
                        auto setColor = [&](const TCHAR* pname, double r, double g, double b, double a) {
                            UStruct* st = nullptr;
                            void* ptr = draw.RawOutStruct(pname, st);
                            if (!ptr || !st) return;
                            for (const auto& [cn, cv] : std::array<std::pair<const TCHAR*, double>, 4>{{{TEXT("R"), r}, {TEXT("G"), g}, {TEXT("B"), b}, {TEXT("A"), a}}}) {
                                if (auto* pc = CastField<FNumericProperty>(FindProp(st, cn))) pc->SetFloatingPointPropertyValue(pc->ContainerPtrToValuePtr<void>(ptr), cv);
                            }
                        };
                        setVec2(TEXT("ScreenPosition"), 0.0, 0.0);
                        setVec2(TEXT("ScreenSize"), static_cast<double>(capW), static_cast<double>(capH));
                        setVec2(TEXT("CoordinatePosition"), 0.0, 0.0);
                        setVec2(TEXT("CoordinateSize"), 1.0, 1.0);
                        setColor(TEXT("RenderColor"), 1.0, 1.0, 1.0, 1.0);
                        if (auto* bmProp = draw.Param(TEXT("BlendMode"))) {
                            draw.UInt8(TEXT("BlendMode"), resolveEnumByte(bmProp, blendName, blendFallback));
                        }
                        draw.Float(TEXT("Rotation"), 0.0f);
                        setVec2(TEXT("PivotPoint"), 0.5, 0.5);
                        draw.Invoke();
                    } catch (...) {
                        try { endDraw.Invoke(); } catch (...) {}
                        throw;
                    }
                    endDraw.Invoke();

                    FnCall readRt(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ReadRenderTarget"));
                    readRt.Obj(TEXT("WorldContextObject"), world)
                          .Obj(TEXT("TextureRenderTarget"), renderTarget)
                          .Bool(TEXT("bNormalize"), false)
                          .Invoke();
                    if (!readRt.RetBool()) return {};

                    auto* arrProp = CastField<FArrayProperty>(readRt.Param(TEXT("OutSamples")));
                    auto* inner = arrProp ? CastField<FStructProperty>(arrProp->GetInner()) : nullptr;
                    auto* colorStruct = inner ? inner->GetStruct().Get() : nullptr;
                    auto* scriptArr = arrProp ? static_cast<FScriptArray*>(readRt.ParamPtr(TEXT("OutSamples"))) : nullptr;
                    const int32_t expectedCount = capW * capH;
                    if (!scriptArr || !colorStruct || scriptArr->Num() != expectedCount || !scriptArr->GetData()) return {};

                    const auto stride = inner->GetElementSize();
                    auto* rProp = CastField<FNumericProperty>(FindProp(colorStruct, TEXT("R")));
                    auto* gProp = CastField<FNumericProperty>(FindProp(colorStruct, TEXT("G")));
                    auto* bProp = CastField<FNumericProperty>(FindProp(colorStruct, TEXT("B")));
                    auto* aProp = CastField<FNumericProperty>(FindProp(colorStruct, TEXT("A")));
                    if (!rProp || !gProp || !bProp || !aProp || stride < 4 || stride > 64) return {};

                    const int32_t rOff = rProp->GetOffset_Internal();
                    const int32_t gOff = gProp->GetOffset_Internal();
                    const int32_t bOff = bProp->GetOffset_Internal();
                    const int32_t aOff = aProp->GetOffset_Internal();
                    const auto* rawBytes = static_cast<const uint8_t*>(scriptArr->GetData());
                    std::vector<uint8_t> rgba(static_cast<size_t>(expectedCount) * 4u);
                    if (rProp->GetElementSize() == 1 && gProp->GetElementSize() == 1
                        && bProp->GetElementSize() == 1 && aProp->GetElementSize() == 1
                        && rOff >= 0 && gOff >= 0 && bOff >= 0 && aOff >= 0
                        && std::max({rOff, gOff, bOff, aOff}) < stride) {
                        for (int32_t i = 0; i < expectedCount; ++i) {
                            const uint8_t* px = rawBytes + static_cast<size_t>(i) * static_cast<size_t>(stride);
                            rgba[static_cast<size_t>(i) * 4u + 0u] = px[rOff];
                            rgba[static_cast<size_t>(i) * 4u + 1u] = px[gOff];
                            rgba[static_cast<size_t>(i) * 4u + 2u] = px[bOff];
                            rgba[static_cast<size_t>(i) * 4u + 3u] = px[aOff];
                        }
                    } else {
                        for (int32_t i = 0; i < expectedCount; ++i) {
                            void* px = const_cast<uint8_t*>(rawBytes) + static_cast<size_t>(i) * static_cast<size_t>(stride);
                            rgba[static_cast<size_t>(i) * 4u + 0u] = static_cast<uint8_t>(std::clamp<int64_t>(rProp->GetUnsignedIntPropertyValue(rProp->ContainerPtrToValuePtr<void>(px)), 0, 255));
                            rgba[static_cast<size_t>(i) * 4u + 1u] = static_cast<uint8_t>(std::clamp<int64_t>(gProp->GetUnsignedIntPropertyValue(gProp->ContainerPtrToValuePtr<void>(px)), 0, 255));
                            rgba[static_cast<size_t>(i) * 4u + 2u] = static_cast<uint8_t>(std::clamp<int64_t>(bProp->GetUnsignedIntPropertyValue(bProp->ContainerPtrToValuePtr<void>(px)), 0, 255));
                            rgba[static_cast<size_t>(i) * 4u + 3u] = static_cast<uint8_t>(std::clamp<int64_t>(aProp->GetUnsignedIntPropertyValue(aProp->ContainerPtrToValuePtr<void>(px)), 0, 255));
                        }
                    }
                    return rgba;
                };

                auto opaquePass = drawAndReadPass("BLEND_Opaque", 0);
                auto alphaPass = drawAndReadPass("BLEND_Translucent", 2);
                if (opaquePass.size() == static_cast<size_t>(capW) * static_cast<size_t>(capH) * 4u) {
                    size_t nonZeroRgb = 0;
                    const bool haveAlpha = (alphaPass.size() == opaquePass.size());
                    for (size_t i = 0; i + 3 < opaquePass.size(); i += 4) {
                        const uint8_t a = haveAlpha ? alphaPass[i + 3] : opaquePass[i + 3];
                        opaquePass[i + 3] = a;
                        if (a == 0) {
                            opaquePass[i + 0] = 0;
                            opaquePass[i + 1] = 0;
                            opaquePass[i + 2] = 0;
                        } else if (opaquePass[i] != 0 || opaquePass[i + 1] != 0 || opaquePass[i + 2] != 0) {
                            ++nonZeroRgb;
                        }
                    }
                    if (nonZeroRgb > 0) {
                        if (PS::ModMapCacheStore::WriteCachedRgbaPng(
                                cacheDir, area.Owner, area.Id,
                                static_cast<uint32_t>(capW), static_cast<uint32_t>(capH),
                                opaquePass.data(), opaquePass.size())) {
                            exportedAnyPng = true;
                            LogInfo(std::format("Cached cooked map texture '{}' for '{}' ({}x{} PNG).",
                                cookedTex, area.Key(), capW, capH));
                        }
                    } else {
                        // Texture wasn't streamed in yet; allow retry on a later sync
                        m_exportedMapTextures.erase(attemptKey);
                    }
                }
            } catch (const std::exception& err) {
                LogVerbose(std::format("Cooked map texture cache skipped for '{}': {}", area.Key(), err.what()));
            }
            if (IsLiveObject(renderTarget)) {
                try {
                    FnCall(m_host, renderLib, TEXT("/Script/Engine.KismetRenderingLibrary:ReleaseRenderTarget2D"))
                        .Obj(TEXT("TextureRenderTarget"), renderTarget).Invoke();
                } catch (...) {}
            }
        }
    }

    if (exportedAnyPng || m_cachedModMapsRevision != revision) {
        m_cachedModMapsRevision = revision;
        PS::ModMapCacheStore::Upsert(cacheDir, areas);
    }
}

} // namespace RuneSchema::RegionBridge
