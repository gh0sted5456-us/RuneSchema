#include "RegionBridgeRuntime.h"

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
constexpr const TCHAR* RecastNavMeshClassPath = TEXT("/Script/NavigationSystem.RecastNavMesh");
constexpr const TCHAR* NavigationSystemV1ClassPath = TEXT("/Script/NavigationSystem.NavigationSystemV1");
constexpr const TCHAR* NavMeshBoundsVolumeClassPath = TEXT("/Script/NavigationSystem.NavMeshBoundsVolume");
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

FProperty* FindProp(UStruct* type, const TCHAR* name) noexcept {
    if (!type || !name) return nullptr;
    const FName fname(name, FNAME_Find);
    if (fname == NAME_None) return nullptr;
    return type->FindProperty(fname);
}

bool SetBoolProp(UObject* obj, const TCHAR* propName, bool value) noexcept {
    if (!obj || !propName) return false;
    auto* prop = CastField<FBoolProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop) return false;
    prop->SetPropertyValueInContainer(obj, value);
    return true;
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

    FnCall& SoftObject(const TCHAR* name, const TCHAR* path) {
        auto* p = CastField<FSoftObjectProperty>(Param(name));
        if (!p || !p->ImportText_Direct(path,p->ContainerPtrToValuePtr<void>(m_buf.data()),m_target,0,nullptr))
            throw std::runtime_error("Could not assign the cooked texture reference");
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

    FVector RetVector() {
        auto* r = CastField<FStructProperty>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(FVector)) throw std::runtime_error("Return property is not FVector");
        FVector out{};
        std::memcpy(&out, r->ContainerPtrToValuePtr<void>(m_buf.data()), sizeof(FVector));
        return out;
    }

    void* RawOutStruct(const TCHAR* name, UStruct*& structTypeOut) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || !p->GetStruct()) return nullptr;
        structTypeOut = p->GetStruct().Get();
        return p->ContainerPtrToValuePtr<void>(m_buf.data());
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
    if (area.RegionId.has_value()) {
        used[*area.RegionId] = true;
        return *area.RegionId;
    }
    if (area.JournalRegionId.has_value() && *area.JournalRegionId >= 0 && *area.JournalRegionId <= 255) {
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
    return 31;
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
    if (auto* world = FindActiveGameplayWorld(m_host); IsLiveObject(world)) {
        m_oneShotResyncPending = true;
        m_nextSyncAt = std::chrono::steady_clock::now();
        EnsureMaintenanceTick();
    }
}

void RegionBridgeRuntime::RequestResync() {
    if (IsLiveObject(ResolveWeak(m_syncedWorld)) || IsLiveObject(FindActiveGameplayWorld(m_host))) {
        m_oneShotResyncPending = true;
        m_nextSyncAt = std::chrono::steady_clock::now();
        EnsureMaintenanceTick();
    }
}

void RegionBridgeRuntime::Shutdown() noexcept {
    StopMaintenanceTick();
    if (m_processEventPreId != Hook::ERROR_ID) {
        try { Hook::UnregisterCallback(m_processEventPreId); } catch (...) {}
        m_processEventPreId = Hook::ERROR_ID;
    }
    if (m_processEventId != Hook::ERROR_ID) {
        try { Hook::UnregisterCallback(m_processEventId); } catch (...) {}
        m_processEventId = Hook::ERROR_ID;
    }
    if (m_worldTeardownId != Hook::ERROR_ID) {
        try { Hook::UnregisterCallback(m_worldTeardownId); } catch (...) {}
        m_worldTeardownId = Hook::ERROR_ID;
    }
    ResetWorldState();
}

void RegionBridgeRuntime::ResetWorldState() noexcept {
    StopMaintenanceTick();
    m_spawnedRegions.clear();
    m_farPlayerNavs.clear();
    m_discoveredCharacterGuid.clear();
    m_discoveredRegions.clear();
    ResetMainland();
    m_syncedWorld.Reset();
    m_syncedSubsystem.Reset();
    m_navDonorVolume.Reset();
    m_syncedRevision = 0;
    m_syncedAreasSignature.clear();
    m_eventDrivenActive = false;
    m_oneShotResyncPending = false;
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
    m_groundSafetyHolding = false;
    m_groundSafetyHasPrev = false;
    m_groundSafetyStableTicks = 0;
}

bool RegionBridgeRuntime::NeedsMaintenanceTick() const noexcept {
    return m_oneShotResyncPending
        || !m_spawnedRegions.empty()
        || !m_deferredBannerRegionKey.empty()
        || m_bannerWatchdogActive
        || m_groundSafetyActive
        || !m_farPlayerNavs.empty();
}

void RegionBridgeRuntime::StopMaintenanceTick() noexcept {
    if (m_inMaintenanceTick) {
        m_stopMaintenanceTickRequested = true;
        return;
    }
    m_stopMaintenanceTickRequested = false;
    if (m_maintenanceTickId != Hook::ERROR_ID) {
        try { Hook::UnregisterCallback(m_maintenanceTickId); } catch (...) {}
        m_maintenanceTickId = Hook::ERROR_ID;
    }
}

void RegionBridgeRuntime::EnsureMaintenanceTick() {
    m_stopMaintenanceTickRequested = false;
    if (m_maintenanceTickId != Hook::ERROR_ID) return;
    Hook::FCallbackOptions options{};
    options.OwnerModName = TEXT("RuneSchema.RegionBridge");
    options.HookName = TEXT("RegionBridgeMaintenance");
    m_nextSyncAt = std::chrono::steady_clock::now();
    m_maintenanceTickId = Hook::RegisterEngineTickPostCallback(
        [this](Hook::TCallbackIterationData<void>& iteration, UEngine*, float, bool) {
            struct TickScope {
                bool& Active;
                explicit TickScope(bool& flag) : Active(flag) { Active = true; }
                ~TickScope() { Active = false; }
            } scope(m_inMaintenanceTick);

            const auto now = std::chrono::steady_clock::now();
            auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));

            if ((m_oneShotResyncPending || !m_eventDrivenActive) && now >= m_nextSyncAt) {
                m_nextSyncAt = now + RegionSyncInterval;
                try {
                    SyncNativeRegions();
                } catch (const std::exception& error) {
                    m_oneShotResyncPending = false;
                    LogWarn(std::format("Native MapRegion sync error: {}", error.what()));
                }
                world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
            }

            if (IsLiveObject(world) && !m_deferredBannerRegionKey.empty() && now >= m_deferredBannerAt) {
                try {
                    ProcessDeferredBanner(world);
                } catch (...) {
                    m_deferredBannerRegionKey.clear();
                }
            }

            if (IsLiveObject(world) && m_bannerWatchdogActive && now >= m_bannerWatchdogAt) {
                try {
                    TickBannerDismissWatchdog(world);
                } catch (...) {
                    m_bannerWatchdogActive = false;
                }
            }

            if (IsLiveObject(world) && m_groundSafetyActive && now >= m_groundSafetyNextAt) {
                try {
                    TickGroundSafety(world);
                } catch (...) {
                    m_groundSafetyActive = false;
                }
            }

            if (IsLiveObject(world) && !m_farPlayerNavs.empty() && now >= m_nextFarNavTickAt) {
                m_nextFarNavTickAt = now + FarNavSyncInterval;
                try {
                    SyncFarNavForWorld(world);
                } catch (...) {}
            }

            if (IsLiveObject(world) && !m_spawnedRegions.empty() && now >= m_nextMembershipCheckAt) {
                m_nextMembershipCheckAt = now + std::chrono::milliseconds(1000);
                try {
                    if (auto* localPlayer = FindLocalPlayerActor(m_host, world)) {
                        SyncPlayerRegionMembership(world, localPlayer, true, false);
                    }
                } catch (...) {}
            }

            if (m_stopMaintenanceTickRequested || !NeedsMaintenanceTick()) {
                m_stopMaintenanceTickRequested = false;
                m_maintenanceTickId = Hook::ERROR_ID;
                iteration.RemoveSelf();
            }
        },
        options);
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
                    try {
                        auto* world = object->GetWorld();
                        if (IsGameplayWorld(world)) {
                            m_oneShotResyncPending = true;
                            m_nextSyncAt = std::chrono::steady_clock::now();
                            EnsureMaintenanceTick();
                        }
                    } catch (...) {}
                    return;
                }

                if (m_spawnedRegions.empty()) return;

                if (fnName == receiveBeginPlayName) {
                    static auto* visClass = [&]() -> UClass* {
                        if (auto* base = ResolveClassByPathOrName(m_host, UtilitySpellVisualizerClassPath, TEXT("UtilitySpellPlacementVisualizer"))) return base;
                        return ResolveClassByPathOrName(m_host, BuildStructureVisualizerClassPath, TEXT("SpellPlacementVisualizer_BuildStructure"));
                    }();
                    if (visClass && object->IsA(visClass)) {
                        if (auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld)); IsLiveObject(world)) {
                            try { EnrollRegionsInUtilityMagic(world, object); } catch (...) {}
                        }
                    }
                    return;
                }

                if (fnName == spawnSpellVisName) {
                    static auto* spellCompClass = ResolveClassByPathOrName(m_host, SpellcastingComponentClassPath, TEXT("SpellcastingComponent"));
                    if (spellCompClass && object->IsA(spellCompClass)) {
                        if (auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld)); IsLiveObject(world)) {
                            try { EnrollRegionsInUtilityMagic(world); } catch (...) {}
                        }
                    }
                    return;
                }

                if (!m_inMaintenanceTick && (fnName == k2TeleportToName || fnName == k2SetActorLocName
                    || fnName == k2SetActorLocRotName || fnName == teleportCompleteVfxName)) {
                    static auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
                    if (!playerClass || !IsLiveObject(object) || !object->IsA(playerClass)) return;
                    auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
                    if (!IsLiveObject(world) || !InWorld(object, world)) return;
                    bool isLocal = false;
                    try {
                        FnCall localCall(m_host, object, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                        localCall.Invoke();
                        isLocal = localCall.RetBool();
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
                    static auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
                    if (!playerClass || !overlapping->IsA(playerClass)) return;
                    FnCall localCall(m_host, overlapping, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
                    localCall.Invoke();
                    isLocalPlayer = localCall.RetBool();
                } catch (...) { return; }

                auto* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
                if (!IsLiveObject(world)) return;

                for (auto& entry : m_spawnedRegions) {
                    if (ResolveWeak(entry.BridgeVolume) != object) continue;
                    if (fnName == regionEnteredName) {
                        try {
                            const auto loc = GetActorLocationSafe(m_host, static_cast<AActor*>(overlapping));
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
                        // Guard against spurious Unreal EndOverlap refreshes (collision/equipment/streaming)
                        // while the player is still physically standing inside the region's bounds.
                        bool stillInsideBounds = false;
                        try {
                            const auto loc = GetActorLocationSafe(m_host, static_cast<AActor*>(overlapping));
                            if (std::isfinite(loc.X()) && std::isfinite(loc.Y()) && std::isfinite(loc.Z())) {
                                const bool inBox = loc.X() >= entry.MinX && loc.X() <= entry.MaxX
                                    && loc.Y() >= entry.MinY && loc.Y() <= entry.MaxY
                                    && loc.Z() >= entry.MinZ && loc.Z() <= entry.MaxZ;
                                stillInsideBounds = inBox && (entry.Polygon.size() < 3
                                    || PointInPolygon2D(loc.X(), loc.Y(), entry.Polygon));
                            }
                        } catch (...) {}
                        if (stillInsideBounds) {
                            return;
                        }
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

void RegionBridgeRuntime::DestroySpawnedRegions(UWorld* expectedWorld) {
    auto* subsystem = ResolveWeak(m_syncedSubsystem);
    for (const auto& entry : m_spawnedRegions) {
        if (auto* vol = ResolveWeak(entry.BridgeVolume); IsLiveObject(vol) && vol->IsA<AActor>()) {
            if (!expectedWorld || InWorld(vol, expectedWorld)) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
        }
        auto* obj = ResolveWeak(entry.Actor);
        if (!IsLiveObject(obj) || !obj->IsA<AActor>()) continue;
        if (expectedWorld && !InWorld(obj, expectedWorld)) continue;
        RemoveFromMapRegionsSet(subsystem, obj);
        try { DestroyActorSafe(m_host, static_cast<AActor*>(obj)); } catch (...) {}
    }
    m_spawnedRegions.clear();
}

void RegionBridgeRuntime::ArmBannerDismissWatchdog() {
    m_bannerWatchdogActive = true;
    m_bannerWatchdogAt = std::chrono::steady_clock::now() + BannerDismissWatchdogDelay;
    EnsureMaintenanceTick();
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
    if (!IsLiveObject(primaryFog) || regionId >= 32) return false;
    auto* bitmapProp = CastField<FUInt32Property>(FindProp(primaryFog->GetClassPrivate(), TEXT("RevealedMapRegionsBitmap")));
    if (!bitmapProp) return false;
    const auto* bitmapPtr = bitmapProp->ContainerPtrToValuePtr<uint32_t>(primaryFog);
    return bitmapPtr && ((*bitmapPtr & (1u << regionId)) != 0);
}

void SetRegionBitmapBit(UObject* primaryFog, uint8_t regionId) {
    if (!IsLiveObject(primaryFog) || regionId >= 32) return;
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
    for (auto& region : m_spawnedRegions) {
        const auto normKey = PS::RegionDiscoveryStore::NormalizeKey(region.Key);
        if (m_discoveredRegions.contains(normKey) || ReadRegionBitmapBit(primaryFog, region.RegionId)) {
            region.Discovered = true;
            m_discoveredRegions.insert(normKey);
        }
    }
    LogVerbose(std::format("Loaded {} discovered custom region(s) for character {}.", m_discoveredRegions.size(), guid));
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
    entry.Discovered = true;
    SetRegionBitmapBit(primaryFog, entry.RegionId);
    const auto normKey = PS::RegionDiscoveryStore::NormalizeKey(entry.Key);
    if (!normKey.empty()) {
        const bool inserted = m_discoveredRegions.insert(normKey).second;
        if (inserted && !m_discoveredCharacterGuid.empty()) {
            PS::RegionDiscoveryStore::SaveLive(m_discoveredCharacterGuid, m_discoveredRegions);
        }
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
    if ((IsWorldFading(m_host, world) || m_groundSafetyHolding) && now < m_deferredBannerDeadline) {
        m_deferredBannerAt = now + DeferredBannerRetryInterval;
        EnsureMaintenanceTick();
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
                const bool shouldDefer = deferBanner || entry.IsFar || IsWorldFading(m_host, world) || m_groundSafetyHolding;
                if (shouldDefer) {
                    m_deferredBannerRegionKey = entry.Key;
                    m_deferredBannerAt = now + (deferBanner ? DeferredInitialBannerDelay : DeferredTeleportBannerDelay);
                    m_deferredBannerDeadline = now + DeferredBannerMaxWait;
                    bannerDeferred = true;
                    EnsureMaintenanceTick();
                } else {
                    struct DispatchScope {
                        bool& Flag;
                        explicit DispatchScope(bool& flag) : Flag(flag) { Flag = true; }
                        ~DispatchScope() { Flag = false; }
                    } dispatchGuard(m_dispatchingCustomBanner);
                    bannerTriggered = InvokeRegionRevealed(primaryFog, regionActor, isReReveal);
                    if (bannerTriggered) {
                        entry.HasShownBanner = true;
                        if (!alreadyDiscovered) {
                            MarkRegionDiscovered(world, primaryFog, entry);
                        }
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
                    if (entry.Bridge.GroundSafetyEnabled) enteredFar = true;
                }
            } else if (!inBounds && entry.PlayerWasInsideBounds) {
                HandleRegionExited(world, entry);
                if (entry.IsFar && entry.EnableFarSystems) farChanged = true;
            }
        } else if (inBounds && entry.IsFar && entry.EnableFarSystems) {
            farChanged = true;
        }
    }

    if (farChanged) SyncFarNavForWorld(world);
    if (isLocalPlayer && enteredFar) ArmGroundSafety(loc, world);
}

void RegionBridgeRuntime::CheckInitialOverlaps(UWorld* world) {
    if (!world || m_spawnedRegions.empty()) return;
    if (auto* player = FindLocalPlayerActor(m_host, world)) {
        SyncPlayerRegionMembership(world, player, true, true);
    }
}

void RegionBridgeRuntime::ResetMainland() noexcept {
    m_mainlandWorld.Reset();
    m_mainlandRequests.clear();
    m_mainlandQueued.clear();
    m_mainlandAtlasAttempted=false;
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
    for (const auto& area : areas) {
        if (!area.Mainland) continue;
        const auto& attachment=*area.Mainland;
        if (!m_mainlandRequests.insert(ToLowerAscii(attachment.Level)).second) continue;
        try {
            auto* library=HostFindObject(m_host,TEXT("/Script/Engine.Default__LevelStreamingDynamic"));
            FnCall load(m_host,library,TEXT("/Script/Engine.LevelStreamingDynamic:LoadLevelInstance"));
            const auto package=RC::to_generic_string(attachment.Level);
            const auto instance=RC::to_generic_string("RSMainland_"+attachment.Level.substr(attachment.Level.rfind('/')+1));
            const auto& p=attachment.Origin;
            load.Obj(TEXT("WorldContextObject"),world).Str(TEXT("LevelName"),package.c_str())
                .Vector(TEXT("Location"),FVector(p[0],p[1],p[2])).Rotator(TEXT("Rotation"),FRotator{})
                .Str(TEXT("OptionalLevelNameOverride"),instance.c_str());
            load.Invoke();
            if (!load.OutBool(TEXT("bOutSuccess")) || !IsLiveObject(load.RetObj()))
                throw std::runtime_error("Unreal rejected the cooked map package");
            m_mainlandQueued.insert(ToLowerAscii(attachment.Level));
            LogInfo(std::format("Mainland level '{}' queued at ({}, {}, {}) in '{}'.",attachment.Level,p[0],p[1],p[2],worldPath));
        } catch(const std::exception& error) {
            LogWarn(std::format("Mainland level '{}' could not be queued: {}. Re-enter the world after checking the installed package.",
                attachment.Level,error.what()));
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
                LogInfo(std::format("Mainland atlas '{}' applied with {} × {} cooked pixels.",atlas->Texture,width,height));
                return;
            }
        }
        throw std::runtime_error("The stock Ashenfall background is unavailable");
    } catch(const std::exception& error) {
        LogWarn(std::format("Mainland atlas was skipped: {}",error.what()));
    }
}

void RegionBridgeRuntime::SyncNativeRegions() {
    uint64_t currentRevision = 0;
    std::vector<PS::MapAreas::Area> areas;
    if (!FetchRegisteredAreas(currentRevision, areas)) {
        return;
    }
    if (areas.empty() && m_spawnedRegions.empty()) {
        m_oneShotResyncPending = false;
        return;
    }

    auto* world = FindActiveGameplayWorld(m_host);
    auto* previousWorld = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    if (!world) {
        m_spawnedRegions.clear();
        m_syncedWorld.Reset();
        m_syncedSubsystem.Reset();
        m_syncedRevision = 0;
        return;
    }

    // Dedicated servers need the same level instances even without a local player.
    SyncMainlandLevels(world, areas);
    if (!FindLocalPlayerLocation(m_host, world).has_value()) {
        return;
    }
    SyncMainlandAtlas(world,areas);

    auto* subsystemClass = ResolveClassByPathOrName(m_host, WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
    auto* mapRegionClass = ResolveClassByPathOrName(m_host, MapRegionClassPath, TEXT("MapRegion"));
    auto* subsystem = FindWorldSubsystem(m_host, world, subsystemClass);
    if (!mapRegionClass || !subsystem) {
        if (!m_loggedResolveFailureOnce) {
            m_loggedResolveFailureOnce = true;
            LogVerbose("Waiting for WorldMapSubsystem and MapRegion class before syncing custom regions.");
        }
        return;
    }
    m_loggedResolveFailureOnce = false;

    const auto worldPath = RC::to_string(world->GetPathName());
    std::string areasSignature;
    for (const auto& area : areas) {
        if (!area.SpawnNativeRegion || !PS::MapAreas::SameWorld(area.World, worldPath)) continue;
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
            m_oneShotResyncPending = false;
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
        m_farNavWorldReady = false;
        m_farBuildCellEnsured = false;
        m_farBuildingCheatActive = false;
    }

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
                    auto* volumeClass = ResolveClassByPathOrName(m_host, RegionBridgeVolumeClassPath);
                    if (!volumeClass) volumeClass = LoadClassBlockingSafe(m_host, RegionBridgeVolumeClassPath);
                    if (volumeClass) {
                        const double boxCenterZ = (area.MinZ + area.MaxZ) * 0.5;
                        const FVector boxCenter(centerX, centerY, boxCenterZ);
                        const FVector halfExtent(
                            std::max(100.0, (area.Max.X - area.Min.X) * 0.5),
                            std::max(100.0, (area.Max.Y - area.Min.Y) * 0.5),
                            std::max(100.0, (area.MaxZ - area.MinZ) * 0.5));
                        try {
                            bridgeVolume = SpawnActorSafe(m_host, world, volumeClass, boxCenter, FRotator{}, [&](AActor* vol) {
                                vol->SetFlags(RF_Transient);
                                SetBoolProp(vol, TEXT("bSkipSpudStore"), true);
                                try {
                                    FnCall(m_host, vol, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke();
                                } catch (...) {}
                                try {
                                    FnCall(m_host, vol, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), true).Invoke();
                                } catch (...) {}
                                SetStrProp(vol, TEXT("RegionKey"), area.Key());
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
                        } catch (const std::exception& volErr) {
                            LogWarn(std::format("Failed to spawn BP_RegionBridgeVolume for '{}': {}", area.Key(), volErr.what()));
                            bridgeVolume = nullptr;
                        }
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

    m_oneShotResyncPending = false;
    m_eventDrivenActive = (spawnedCount > 0 && bridgeVolumesCount == spawnedCount);
    if (m_eventDrivenActive) {
        CheckInitialOverlaps(world);
        if (!NeedsMaintenanceTick()) StopMaintenanceTick();
    } else if (spawnedCount > 0) {
        EnsureMaintenanceTick();
    }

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

    if (auto* recastClass = ResolveClassByPathOrName(m_host, RecastNavMeshClassPath, TEXT("RecastNavMesh"))) {
        for (auto* nav : HostGetObjectsOfClass(m_host, recastClass)) {
            if (IsLiveObject(nav) && InWorld(nav, world)) {
                SetBoolProp(nav, TEXT("bFixedTilePoolSize"), true);
            }
        }
    }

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

    SetBoolProp(navSys, TEXT("bGenerateNavigationOnlyAroundNavigationInvokers"), true);
    try {
        FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:SetMaxSimultaneousTileGenerationJobsCount"))
            .Int32(TEXT("MaxNumberOfJobs"), 64)
            .Invoke();
    } catch (...) {}

    m_farNavWorldReady = true;
    LogVerbose("Far-region dynamic NavMesh armed (bFixedTilePoolSize=true, NavigationInvokers=true, maxJobs=64).");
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
        SpawnActorSafe(m_host, world, cellClass, FVector(0.0, 0.0, 0.0), FRotator{}, [](AActor* cell) {
            cell->SetFlags(RF_Transient);
            SetBoolProp(cell, TEXT("bIsGlobal"), true);
        });
        m_farBuildCellEnsured = true;
    } catch (const std::exception& err) {
        LogWarn(std::format("Failed to ensure global CellBuildingManager: {}", err.what()));
    }
}

void RegionBridgeRuntime::UpdateBuildingCheatFlag(UWorld* world, bool anyFarPlayer) {
    if (!world || m_farBuildingCheatActive == anyFarPlayer) return;
    auto* buildingSubClass = ResolveClassByPathOrName(m_host, BuildingSubsystemClassPath, TEXT("BuildingSubsystem"));
    if (!buildingSubClass) return;
    auto* buildingSub = FindWorldSubsystem(m_host, world, buildingSubClass);
    if (!IsLiveObject(buildingSub)) return;
    if (SetBoolProp(buildingSub, TEXT("bCheatAlwaysAllowBuilding"), anyFarPlayer)) {
        m_farBuildingCheatActive = anyFarPlayer;
    }
}

void RegionBridgeRuntime::CleanupFarNavState(UWorld* expectedWorld) {
    for (auto& state : m_farPlayerNavs) {
        if (auto* vol = ResolveWeak(state.NavVolume); IsLiveObject(vol) && vol->IsA<AActor>()) {
            if (!expectedWorld || InWorld(vol, expectedWorld)) {
                try { DestroyActorSafe(m_host, static_cast<AActor*>(vol)); } catch (...) {}
            }
        }
    }
    m_farPlayerNavs.clear();
    if (expectedWorld) UpdateBuildingCheatFlag(expectedWorld, false);
}

void RegionBridgeRuntime::SyncFarNavForWorld(UWorld* world) {
    if (!world) return;
    const bool hasAuthority = WorldHasAuthority(m_host, world);
    auto* playerClass = ResolveClassByPathOrName(m_host, DominionPlayerCharacterClassPath, TEXT("DominionPlayerCharacter"));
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

    if (!hasAuthority) {
        if (const auto localLoc = FindLocalPlayerLocation(m_host, world)) {
            const auto* reg = findRegisteredFarRegion(*localLoc);
            UpdateBuildingCheatFlag(world, reg && reg->Bridge.AllowBuilding);
        }
        return;
    }

    struct FarPlayerEntry {
        AActor* Actor = nullptr;
        FVector Loc{};
        const SpawnedRegion* Region = nullptr;
    };
    std::vector<FarPlayerEntry> farNavPlayers;
    std::vector<std::pair<AActor*, FVector>> allPlayers;
    bool anyFarBuilding = false;
    for (auto* obj : HostGetObjectsOfClass(m_host, playerClass)) {
        if (!IsLiveObject(obj) || !obj->IsA<AActor>() || !InWorld(obj, world)) continue;
        auto* playerActor = static_cast<AActor*>(obj);
        try {
            const auto loc = GetActorLocationSafe(m_host, playerActor);
            if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) continue;
            allPlayers.emplace_back(playerActor, loc);
            if (const auto* reg = findRegisteredFarRegion(loc)) {
                if (reg->Bridge.AllowBuilding) anyFarBuilding = true;
                if (reg->Bridge.NavMeshEnabled) farNavPlayers.push_back({playerActor, loc, reg});
            }
        } catch (...) {}
    }

    const bool anyFar = !farNavPlayers.empty();
    if (anyFarBuilding) EnsureGlobalBuildingCell(world);
    UpdateBuildingCheatFlag(world, anyFarBuilding);

    if (!anyFar && !m_farNavWorldReady && m_farPlayerNavs.empty()) return;
    if (anyFar && !EnsureWorldFarNavReady(world)) return;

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
        const auto* reg = findRegisteredFarRegion(loc);
        const bool far = (reg && reg->Bridge.NavMeshEnabled) || IsFarLocation(loc);
        const float genRadius = reg ? static_cast<float>(reg->Bridge.NavMeshGenRadiusCm)
                                    : (far ? FarNavGenRadiusCm : MainlandNavGenRadiusCm);
        const float remRadius = reg ? static_cast<float>(reg->Bridge.NavMeshRemRadiusCm)
                                    : (far ? FarNavRemRadiusCm : MainlandNavRemRadiusCm);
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
        const bool stillFar = IsLiveObject(playerObj) && std::any_of(
            farNavPlayers.begin(), farNavPlayers.end(),
            [&](const auto& entry) { return static_cast<UObject*>(entry.Actor) == playerObj; });
        if (!stillFar) {
            if (auto* vol = ResolveWeak(it->NavVolume); IsLiveObject(vol) && vol->IsA<AActor>()) {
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

    if (!anyFar) return;

    auto* navVolClass = ResolveClassByPathOrName(m_host, NavMeshBoundsVolumeClassPath, TEXT("NavMeshBoundsVolume"));
    if (!navVolClass) return;

    AActor* donor = static_cast<AActor*>(ResolveWeak(m_navDonorVolume));
    if (!IsLiveObject(donor) || !InWorld(donor, world)) {
        donor = nullptr;
        for (auto* candidate : HostGetObjectsOfClass(m_host, navVolClass)) {
            if (!IsLiveObject(candidate) || !candidate->IsA<AActor>() || !InWorld(candidate, world)) continue;
            if (candidate->HasAnyFlags(RF_Transient)) continue;
            UObject* candBrush = GetObjectProp(candidate, TEXT("Brush"));
            if (!IsLiveObject(candBrush)) {
                if (auto* candBC = GetObjectProp(candidate, TEXT("BrushComponent")); IsLiveObject(candBC)) {
                    candBrush = GetObjectProp(candBC, TEXT("Brush"));
                }
            }
            if (IsLiveObject(candBrush)) {
                donor = static_cast<AActor*>(candidate);
                m_navDonorVolume = MakeWeak(donor);
                break;
            }
        }
    }
    if (!donor) {
        LogWarn("Far NavMesh: no donor ANavMeshBoundsVolume with Brush found.");
        return;
    }

    UObject* srcBrush = GetObjectProp(donor, TEXT("Brush"));
    UObject* srcBodySetup = nullptr;
    if (auto* srcBC = GetObjectProp(donor, TEXT("BrushComponent")); IsLiveObject(srcBC)) {
        if (!IsLiveObject(srcBrush)) srcBrush = GetObjectProp(srcBC, TEXT("Brush"));
        srcBodySetup = GetObjectProp(srcBC, TEXT("BrushBodySetup"));
    }
    if (!IsLiveObject(srcBrush)) return;

    for (const auto& farEntry : farNavPlayers) {
        auto* playerActor = farEntry.Actor;
        const auto& loc = farEntry.Loc;
        const auto* reg = farEntry.Region;
        const bool useRegionBounds = reg && reg->Bridge.NavMeshBoundsMode == "regionBounds";
        const FVector targetCenter = useRegionBounds
            ? FVector((reg->MinX + reg->MaxX) * 0.5, (reg->MinY + reg->MaxY) * 0.5, loc.Z())
            : loc;
        const double hysteresisCm = (reg && reg->Bridge.HasOverrides)
            ? std::max(500.0, reg->Bridge.NavMeshHysteresisM * 100.0)
            : FarNavHysteresisCm;
        const FVector targetScale = useRegionBounds
            ? FVector(
                std::clamp((reg->MaxX - reg->MinX) / 200.0, 200.0, 1500.0),
                std::clamp((reg->MaxY - reg->MinY) / 200.0, 200.0, 1500.0),
                200.0)
            : FVector(250.0, 250.0, 200.0);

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

        auto* navVol = static_cast<AActor*>(ResolveWeak(state->NavVolume));
        if (!IsLiveObject(navVol) || !InWorld(navVol, world)) {
            try {
                navVol = SpawnActorSafe(
                    m_host, world, navVolClass, targetCenter, FRotator{},
                    [&](AActor* spawnedVol) {
                        spawnedVol->SetFlags(RF_Transient);
                        SetBoolProp(spawnedVol, TEXT("bSkipSpudStore"), true);
                        try {
                            FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke();
                        } catch (...) {}
                        try {
                            FnCall(m_host, spawnedVol, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke();
                        } catch (...) {}
                        SetObjectProp(spawnedVol, TEXT("Brush"), srcBrush);
                        if (auto* dstBC = GetObjectProp(spawnedVol, TEXT("BrushComponent")); IsLiveObject(dstBC)) {
                            SetObjectProp(dstBC, TEXT("Brush"), srcBrush);
                            if (IsLiveObject(srcBodySetup)) SetObjectProp(dstBC, TEXT("BrushBodySetup"), srcBodySetup);
                            try {
                                FnCall(m_host, dstBC, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke();
                            } catch (...) {}
                        }
                    },
                    ScaleMethodMultiplyWithRoot, CollisionAlwaysSpawn, targetScale);
                if (IsLiveObject(navVol)) {
                    state->NavVolume = MakeWeak(navVol);
                    state->NavCenter = targetCenter;
                    state->HasNavCenter = true;
                    try {
                        FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"))
                            .Obj(TEXT("NavVolume"), navVol).Invoke();
                    } catch (...) {}
                    LogVerbose(std::format("Spawned far NavMeshBoundsVolume at ({:.0f},{:.0f},{:.0f}) (mode={}).",
                        targetCenter.X(), targetCenter.Y(), targetCenter.Z(),
                        useRegionBounds ? "regionBounds" : "playerFollowing"));
                }
            } catch (const std::exception& err) {
                LogWarn(std::format("Failed to spawn far NavMeshBoundsVolume: {}", err.what()));
            }
        } else if (state->HasNavCenter) {
            const double dx = targetCenter.X() - state->NavCenter.X();
            const double dy = targetCenter.Y() - state->NavCenter.Y();
            const double dz = targetCenter.Z() - state->NavCenter.Z();
            if (dx * dx + dy * dy + dz * dz > hysteresisCm * hysteresisCm) {
                try {
                    FnCall(m_host, navVol, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                        .Vector(TEXT("NewLocation"), targetCenter)
                        .Bool(TEXT("bSweep"), false)
                        .Bool(TEXT("bTeleport"), true)
                        .Invoke();
                    state->NavCenter = targetCenter;
                    FnCall(m_host, navSys, TEXT("/Script/NavigationSystem.NavigationSystemV1:OnNavigationBoundsUpdated"))
                        .Obj(TEXT("NavVolume"), navVol).Invoke();
                } catch (...) {}
            }
        }
    }

    if (!m_farPlayerNavs.empty()) {
        m_nextFarNavTickAt = std::chrono::steady_clock::now() + FarNavSyncInterval;
        EnsureMaintenanceTick();
    }
}

void RegionBridgeRuntime::ArmGroundSafety(const FVector& anchorLoc, UWorld* immediateWorld) {
    const auto now = std::chrono::steady_clock::now();
    m_groundSafetyActive = true;
    m_groundSafetyHolding = false;
    m_groundSafetyHasPrev = false;
    m_groundSafetyStableTicks = 0;
    m_groundSafetyStartedAt = now;
    m_groundSafetyUntil = now + GroundSafetyDuration;
    m_groundSafetyNextAt = now + GroundSafetyStepInterval;
    m_groundSafetyHoldLoc = anchorLoc;
    EnsureMaintenanceTick();
    if (IsLiveObject(immediateWorld)) {
        try { TickGroundSafety(immediateWorld); } catch (...) {}
    }
}

void RegionBridgeRuntime::TickGroundSafety(UWorld* world) {
    const auto now = std::chrono::steady_clock::now();
    auto* player = world ? FindLocalPlayerActor(m_host, world) : nullptr;
    UObject* moveComp = IsLiveObject(player) ? GetObjectProp(player, TEXT("CharacterMovement")) : nullptr;

    auto releaseHolding = [&]() {
        if (m_groundSafetyHolding && IsLiveObject(moveComp)) {
            try {
                FnCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                    .UInt8(TEXT("NewMovementMode"), MoveWalking)
                    .UInt8(TEXT("NewCustomMode"), 0)
                    .Invoke();
            } catch (...) {}
        }
        m_groundSafetyActive = false;
        m_groundSafetyHolding = false;
        m_groundSafetyHasPrev = false;
        m_groundSafetyStableTicks = 0;
    };

    if (!world || now >= m_groundSafetyUntil) {
        releaseHolding();
        return;
    }
    m_groundSafetyNextAt = now + GroundSafetyStepInterval;

    if (!IsLiveObject(player) || !IsLiveObject(moveComp)) return;

    FVector loc{};
    try { loc = GetActorLocationSafe(m_host, player); } catch (...) { return; }
    if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return;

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
        releaseHolding();
        return;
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

    const FVector traceOrigin = m_groundSafetyHolding ? m_groundSafetyHoldLoc : loc;
    const double traceUp = activeFarRegion->Bridge.HasOverrides ? activeFarRegion->Bridge.GroundSafetyTraceUpCm : 600.0;
    const double traceDown = activeFarRegion->Bridge.HasOverrides ? activeFarRegion->Bridge.GroundSafetyTraceDownCm : 4000.0;
    const FVector start(traceOrigin.X(), traceOrigin.Y(), traceOrigin.Z() + traceUp);
    const FVector end(traceOrigin.X(), traceOrigin.Y(), traceOrigin.Z() - traceDown);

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
        }
    }

    auto snapAndLand = [&](const FVector& dest, const char* reason) {
        try {
            FnCall(m_host, player, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                .Vector(TEXT("NewLocation"), dest)
                .Bool(TEXT("bSweep"), false)
                .Bool(TEXT("bTeleport"), true)
                .Invoke();
            try { FnCall(m_host, moveComp, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke(); } catch (...) {}
            FnCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                .UInt8(TEXT("NewMovementMode"), MoveWalking)
                .UInt8(TEXT("NewCustomMode"), 0)
                .Invoke();
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_groundSafetyStartedAt).count();
            LogVerbose(std::format("Ground-safety {} at ({:.0f},{:.0f},{:.1f}) -> Z={:.1f} (floorZ={:.1f}, mode={}, {} ms).",
                reason, dest.X(), dest.Y(), loc.Z(), dest.Z(), impact.Z(), static_cast<int>(moveMode), elapsedMs));
        } catch (...) {}
    };

    if (!hasFloor) {
        if (!m_groundSafetyHolding) {
            m_groundSafetyHolding = true;
            m_groundSafetyHoldLoc = loc;
            LogVerbose(std::format("Ground-safety holding player at ({:.0f},{:.0f},{:.1f}) while far sublevel streams in...",
                loc.X(), loc.Y(), loc.Z()));
        }
        m_groundSafetyStableTicks = 0;
        try { FnCall(m_host, moveComp, TEXT("/Script/Engine.MovementComponent:StopMovementImmediately")).Invoke(); } catch (...) {}
        try {
            if (moveMode != MoveFlying) {
                FnCall(m_host, moveComp, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"))
                    .UInt8(TEXT("NewMovementMode"), MoveFlying)
                    .UInt8(TEXT("NewCustomMode"), 0)
                    .Invoke();
            }
            if (std::abs(loc.Z() - m_groundSafetyHoldLoc.Z()) > 20.0) {
                FnCall(m_host, player, TEXT("/Script/Engine.Actor:K2_SetActorLocation"))
                    .Vector(TEXT("NewLocation"), m_groundSafetyHoldLoc)
                    .Bool(TEXT("bSweep"), false)
                    .Bool(TEXT("bTeleport"), true)
                    .Invoke();
            }
        } catch (...) {}
        return;
    }

    const double targetZ = impact.Z() + halfHeight + 8.0;
    if (m_groundSafetyHolding) {
        m_groundSafetyHolding = false;
        m_groundSafetyStableTicks = 0;
        snapAndLand(FVector(traceOrigin.X(), traceOrigin.Y(), targetZ), "landed on streamed floor");
        return;
    }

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
        snapAndLand(FVector(loc.X(), loc.Y(), targetZ), sunkIntoFloor ? "unstuck floor-penetrating player" : "unstuck hovering/falling player");
        return;
    }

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

} // namespace RuneSchema::RegionBridge
