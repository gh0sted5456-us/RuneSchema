#include "RegionBridgeRuntime.h"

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
#include "Unreal/Rotator.hpp"
#include "Unreal/Transform.hpp"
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
constexpr const TCHAR* RegionBridgeCoordinatorClassPath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator.BP_RegionBridgeCoordinator_C");
constexpr const TCHAR* RegionWeatherActorClassPath = TEXT("/Script/Dominion.RegionSpecificGlobalWeatherActor");
constexpr const TCHAR* UtilitySpellVisualizerClassPath = TEXT("/Script/Dominion.UtilitySpellPlacementVisualizer");
constexpr const TCHAR* BuildStructureVisualizerClassPath = TEXT("/Script/Dominion.SpellPlacementVisualizer_BuildStructure");
constexpr const TCHAR* CellBuildingManagerClassPath = TEXT("/Script/Dominion.CellBuildingManager");
constexpr const TCHAR* MapBackgroundClassPath = TEXT("/Script/MinimapPlugin.MapBackground");
constexpr const TCHAR* DominionMapBackgroundClassPath = TEXT("/Script/Dominion.DominionMapBackground");
constexpr const TCHAR* DominionMinimapBgBpClassPath = TEXT("/Game/UI/HUD/ModifiedMinimapPlugin/WBP_Dominion_MinimapInternal_Background.WBP_Dominion_MinimapInternal_Background_C");
constexpr const TCHAR* StockLandmassTexturePath = TEXT("/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass");
constexpr const TCHAR* GameplayTagLibraryClassPath = TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary");
constexpr const char* DefaultRegisteredRegionTag = "Location.Region.Brynmoor.Swamp";

constexpr uint8_t SplineSpaceLocal = 0;
constexpr uint8_t SplineSpaceWorld = 1;
constexpr uint8_t SplinePointLinear = 0;
constexpr uint8_t MobilityMovable = 2;
constexpr uint8_t ScaleMethodMultiplyWithRoot = 1;
constexpr uint8_t CollisionAlwaysSpawn = 1;

struct BoolFlagScope {
    bool& Flag;
    bool Prev;
    explicit BoolFlagScope(bool& flag) noexcept : Flag(flag), Prev(flag) { Flag = true; }
    ~BoolFlagScope() noexcept { Flag = Prev; }
};

std::string ToLowerAscii(std::string s) {
    for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

bool IsLiveObject(UObject* object) noexcept {
    return object && !object->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

bool IsGameplayWorld(UWorld* world) {
    if (!IsLiveObject(world)) return false;
    const auto name = ToLowerAscii(RC::to_string(world->GetPathName()));
    if (name.find("frontend") != std::string::npos
        || name.find("mainmenu") != std::string::npos
        || name.find("title") != std::string::npos
        || name.find("entry") != std::string::npos
        || name.find("transition") != std::string::npos) {
        return false;
    }
    return name.find("l_world") != std::string::npos
        || name.find("/game/maps/") != std::string::npos
        || name.find("/game/mods/") != std::string::npos;
}

bool InWorld(UObject* object, UWorld* world) noexcept {
    if (!IsLiveObject(object) || !IsLiveObject(world)) return false;
    for (UObject* outer = object; outer; outer = outer->GetOuterPrivate()) {
        if (outer == world) return true;
    }
    return false;
}

UObject* HostFindObject(const RuneSchemaHostApi* host, const TCHAR* path) noexcept {
    if (!host || !host->FindObject || !path) return nullptr;
    return static_cast<UObject*>(host->FindObject(nullptr, nullptr, path, 0));
}

std::vector<UObject*> HostGetObjectsOfClass(const RuneSchemaHostApi* host, UClass* cls, uint64_t excludeFlags = static_cast<uint64_t>(RF_ClassDefaultObject)) {
    std::vector<UObject*> out;
    if (!host || !host->ForEachObjectOfClass || !cls) return out;
    struct Collector {
        std::vector<UObject*>* Out;
        static int32_t RS_PLUGIN_CALL Visit(void* ctx, void* raw) noexcept {
            auto* self = static_cast<Collector*>(ctx);
            if (raw) self->Out->push_back(static_cast<UObject*>(raw));
            return RS_PLUGIN_OK;
        }
    } collector{&out};
    try {
        host->ForEachObjectOfClass(cls, 1, excludeFlags, 0, &Collector::Visit, &collector);
    } catch (...) {}
    return out;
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
    if (host && host->ForEachObjectOfClass) {
        if (auto* metaClass = UClass::StaticClass()) {
            struct ShortFinder {
                FName Wanted;
                UClass* Found = nullptr;
                static int32_t RS_PLUGIN_CALL Visit(void* ctx, void* raw) noexcept {
                    auto* self = static_cast<ShortFinder*>(ctx);
                    auto* candidate = static_cast<UObject*>(raw);
                    if (candidate && candidate->GetFName() == self->Wanted && candidate->IsA<UClass>()) {
                        self->Found = static_cast<UClass*>(candidate);
                        return 1;
                    }
                    return RS_PLUGIN_OK;
                }
            } finder{wanted, nullptr};
            try {
                host->ForEachObjectOfClass(metaClass, 1, static_cast<uint64_t>(RF_ClassDefaultObject), 0, &ShortFinder::Visit, &finder);
            } catch (...) {}
            return finder.Found;
        }
    }
    return nullptr;
}

FProperty* FindProp(UStruct* type, const TCHAR* name) noexcept {
    if (!type || !name) return nullptr;
    const FName fname(name, FNAME_Find);
    if (fname == NAME_None) return nullptr;
    return type->FindProperty(fname);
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

bool SetBoolProp(UObject* obj, const TCHAR* propName, bool value) noexcept {
    if (!obj || !propName) return false;
    auto* prop = CastField<FBoolProperty>(FindProp(obj->GetClassPrivate(), propName));
    if (!prop) return false;
    prop->SetPropertyValueInContainer(obj, value);
    return true;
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

class FnCall {
public:
    FnCall(UObject* target, UFunction* fn) : m_target(target), m_fn(fn) {
        if (!target || !fn) throw std::runtime_error("Function target or UFunction is null");
        const int32_t size = std::max<int32_t>(1, fn->GetPropertiesSize());
        m_buf.assign(static_cast<size_t>(size), 0);
        for (FProperty* prop : fn->ForEachProperty()) {
            if (!prop || !prop->HasAnyPropertyFlags(CPF_Parm)) continue;
            prop->InitializeValue_InContainer(m_buf.data());
            m_initialized.push_back(prop);
        }
    }

    FnCall(const RuneSchemaHostApi* host, UObject* target, const TCHAR* fnPath)
        : FnCall(target, static_cast<UFunction*>(HostFindObject(host, fnPath))) {}

    ~FnCall() {
        for (auto it = m_initialized.rbegin(); it != m_initialized.rend(); ++it) {
            try { (*it)->DestroyValue_InContainer(m_buf.data()); } catch (...) {}
        }
    }

    FnCall(const FnCall&) = delete;
    FnCall& operator=(const FnCall&) = delete;

    FProperty* TryParam(const TCHAR* name) const noexcept {
        auto* p = FindProp(m_fn, name);
        return (p && p->HasAnyPropertyFlags(CPF_Parm)) ? p : nullptr;
    }

    FProperty* Param(const TCHAR* name) const {
        auto* p = TryParam(name);
        if (!p) throw std::runtime_error("Function parameter not found");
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
        if (!p || p->GetElementSize() != sizeof(FRotator)) throw std::runtime_error("Parameter is not FRotator");
        std::memcpy(p->ContainerPtrToValuePtr<void>(m_buf.data()), &value, sizeof(FRotator));
        return *this;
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
        if (!p || !p->ImportText_Direct(path, p->ContainerPtrToValuePtr<void>(m_buf.data()), m_target, 0, nullptr))
            throw std::runtime_error("Could not assign soft-object reference");
        return *this;
    }

    FnCall& SoftClass(const TCHAR* name, const TCHAR* path) {
        auto* p = CastField<FSoftClassProperty>(Param(name));
        if (!p || !p->ImportText_Direct(path, p->ContainerPtrToValuePtr<void>(m_buf.data()), m_target, 0, nullptr))
            throw std::runtime_error("Could not assign soft-class reference");
        return *this;
    }

    void Invoke() { m_target->ProcessEvent(m_fn, m_buf.data()); }

    bool OutBool(const TCHAR* name) const {
        auto* p = CastField<FBoolProperty>(Param(name));
        if (!p || !p->HasAnyPropertyFlags(CPF_OutParm)) throw std::runtime_error("Parameter is not a bool output");
        return p->GetPropertyValueInContainer(m_buf.data());
    }

    UObject* RetObj() {
        auto* r = CastField<FObjectPropertyBase>(m_fn->GetReturnProperty());
        return r ? ReadObjPtr(r, m_buf.data()) : nullptr;
    }

    bool RetBool() {
        auto* r = CastField<FBoolProperty>(m_fn->GetReturnProperty());
        return r ? r->GetPropertyValueInContainer(m_buf.data()) : false;
    }

    uint8_t RetUInt8() {
        auto* r = m_fn->GetReturnProperty();
        if (auto* bp = CastField<FByteProperty>(r)) return bp->GetPropertyValue(bp->ContainerPtrToValuePtr<void>(m_buf.data()));
        if (auto* ep = CastField<FEnumProperty>(r)) {
            if (auto* u = ep->GetUnderlyingProperty()) {
                return static_cast<uint8_t>(u->GetUnsignedIntPropertyValue(r->ContainerPtrToValuePtr<void>(m_buf.data())));
            }
        }
        return 0;
    }

    int32_t RetInt32() {
        auto* r = CastField<FNumericProperty>(m_fn->GetReturnProperty());
        return r ? static_cast<int32_t>(r->GetSignedIntPropertyValue(r->ContainerPtrToValuePtr<void>(m_buf.data()))) : 0;
    }

    FVector RetVector() {
        auto* r = CastField<FStructProperty>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(FVector)) throw std::runtime_error("Return value is not FVector");
        FVector out{};
        std::memcpy(&out, r->ContainerPtrToValuePtr<void>(m_buf.data()), sizeof(FVector));
        return out;
    }

    FRotator RetRotator() {
        auto* r = CastField<FStructProperty>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(FRotator)) throw std::runtime_error("Return value is not FRotator");
        FRotator out{};
        std::memcpy(&out, r->ContainerPtrToValuePtr<void>(m_buf.data()), sizeof(FRotator));
        return out;
    }

private:
    UObject* m_target;
    UFunction* m_fn;
    std::vector<uint8_t> m_buf;
    std::vector<FProperty*> m_initialized;
};

UClass* LoadClassBlockingSafe(const RuneSchemaHostApi* host, const TCHAR* classPath) {
    if (!classPath) return nullptr;
    if (auto* existing = ResolveClassByPathOrName(host, classPath)) return existing;
    auto* ksl = HostFindObject(host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    if (!ksl) return nullptr;
    try {
        FnCall load(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadClassAsset_Blocking"));
        load.SoftClass(TEXT("AssetClass"), classPath);
        load.Invoke();
        if (auto* obj = load.RetObj(); obj && obj->IsA<UClass>()) {
            return static_cast<UClass*>(obj);
        }
    } catch (...) {}
    return ResolveClassByPathOrName(host, classPath);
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
    const std::function<void(AActor*)>& configure)
{
    if (!world || !actorClass) throw std::runtime_error("SpawnActor called with null world or class");
    auto* gsc = HostFindObject(host, TEXT("/Script/Engine.Default__GameplayStatics"));
    if (!gsc) {
        if (auto* cls = ResolveClassByPathOrName(host, TEXT("/Script/Engine.GameplayStatics"), TEXT("GameplayStatics"))) {
            gsc = cls->GetClassDefaultObject().Get();
        }
    }
    if (!gsc) throw std::runtime_error("Default__GameplayStatics unavailable");

    const FTransform transform(rotation, location, FVector(1.0, 1.0, 1.0));
    FnCall begin(host, gsc, TEXT("/Script/Engine.GameplayStatics:BeginDeferredActorSpawnFromClass"));
    begin.Obj(TEXT("WorldContextObject"), world)
         .Obj(TEXT("ActorClass"), actorClass)
         .Transform(TEXT("SpawnTransform"), transform)
         .UInt8(TEXT("CollisionHandlingOverride"), CollisionAlwaysSpawn)
         .Obj(TEXT("Owner"), nullptr)
         .UInt8(TEXT("TransformScaleMethod"), ScaleMethodMultiplyWithRoot);
    begin.Invoke();

    auto* actor = static_cast<AActor*>(begin.RetObj());
    if (!actor) throw std::runtime_error("BeginDeferredActorSpawnFromClass returned null");

    try {
        if (configure) configure(actor);
        FnCall finish(host, gsc, TEXT("/Script/Engine.GameplayStatics:FinishSpawningActor"));
        finish.Obj(TEXT("Actor"), actor)
              .Transform(TEXT("SpawnTransform"), transform)
              .UInt8(TEXT("TransformScaleMethod"), ScaleMethodMultiplyWithRoot);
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
        if (!ksl) return false;
        FnCall isServer(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:IsServer"));
        isServer.Obj(TEXT("WorldContextObject"), world).Invoke();
        if (isServer.RetBool()) return true;
        FnCall isStandalone(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:IsStandalone"));
        isStandalone.Obj(TEXT("WorldContextObject"), world).Invoke();
        return isStandalone.RetBool();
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

    const FName wanted(RC::to_generic_string(tagName), FNAME_Add);
    bool exists = false;
    UECustom::FScriptArrayHelper helper(arrProp->ContainerPtrToValuePtr<void>(containerPtr), arrProp);
    helper.ForEachElement([&](void* elem) {
        if (exists || !elem) return;
        const FName cur = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem));
        if (cur == wanted) exists = true;
    });
    if (exists) return false;

    UECustom::FManagedValue newElem;
    helper.InitializeValue(newElem);
    nameProp->SetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(newElem.GetData()), wanted);
    helper.Add(newElem);
    return true;
}

bool AppendTagToGameplayTagContainer(UObject* owner, FStructProperty* containerProp, const std::string& tagName) {
    if (!owner || !containerProp || !containerProp->GetStruct() || tagName.empty()) return false;
    void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
    if (!containerPtr) return false;
    bool added = false;
    if (auto* tagsArr = CastField<FArrayProperty>(FindProp(containerProp->GetStruct().Get(), TEXT("GameplayTags")))) {
        added |= AppendUniqueTagToTagArray(containerPtr, tagsArr, tagName);
    }
    if (auto* parentArr = CastField<FArrayProperty>(FindProp(containerProp->GetStruct().Get(), TEXT("ParentTags")))) {
        size_t pos = tagName.rfind('.');
        while (pos != std::string::npos) {
            AppendUniqueTagToTagArray(containerPtr, parentArr, tagName.substr(0, pos));
            pos = tagName.rfind('.', pos - 1);
        }
    }
    return added;
}

bool GameplayTagContainerHasTag(UObject* owner, FStructProperty* containerProp, const std::string& tagName) {
    if (!owner || !containerProp || !containerProp->GetStruct() || tagName.empty()) return false;
    void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
    if (!containerPtr) return false;
    auto* tagsArr = CastField<FArrayProperty>(FindProp(containerProp->GetStruct().Get(), TEXT("GameplayTags")));
    if (!tagsArr) return false;
    auto* innerStructProp = CastField<FStructProperty>(tagsArr->GetInner());
    if (!innerStructProp || !innerStructProp->GetStruct()) return false;
    auto* nameProp = CastField<FNameProperty>(FindProp(innerStructProp->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return false;
    const FName wanted(RC::to_generic_string(tagName), FNAME_Find);
    if (wanted == NAME_None) return false;
    bool found = false;
    UECustom::FScriptArrayHelper helper(tagsArr->ContainerPtrToValuePtr<void>(containerPtr), tagsArr);
    helper.ForEachElement([&](void* elem) {
        if (found || !elem) return;
        if (nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem)) == wanted) found = true;
    });
    return found;
}

bool IsGameplayTagRegisteredUnder(const RuneSchemaHostApi* host, const std::string& tagName, const std::string& parentTag) {
    if (tagName.empty() || parentTag.empty()) return false;
    auto* lib = HostFindObject(host, TEXT("/Script/GameplayTags.Default__BlueprintGameplayTagLibrary"));
    if (!lib) {
        if (auto* cls = ResolveClassByPathOrName(host, GameplayTagLibraryClassPath, TEXT("BlueprintGameplayTagLibrary"))) {
            lib = cls->GetClassDefaultObject().Get();
        }
    }
    if (!lib) return false;
    try {
        FnCall call(host, lib, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary:MatchesTag"));
        call.GameplayTag(TEXT("TagOne"), tagName).GameplayTag(TEXT("TagTwo"), parentTag).Bool(TEXT("bExactMatch"), false).Invoke();
        return call.RetBool();
    } catch (...) {
        return false;
    }
}

std::string ReadGameplayTagProp(UObject* owner, const TCHAR* propName) {
    if (!owner || !propName) return {};
    auto* prop = CastField<FStructProperty>(FindProp(owner->GetClassPrivate(), propName));
    if (!prop || !prop->GetStruct()) return {};
    auto* nameProp = CastField<FNameProperty>(FindProp(prop->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return {};
    void* dst = prop->ContainerPtrToValuePtr<void>(owner);
    const FName fn = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(dst));
    return (fn != NAME_None) ? RC::to_string(fn.ToString()) : std::string{};
}

bool WriteGameplayTagProp(UObject* owner, const TCHAR* propName, const std::string& tagName) {
    if (!owner || !propName || tagName.empty()) return false;
    auto* prop = CastField<FStructProperty>(FindProp(owner->GetClassPrivate(), propName));
    if (!prop || !prop->GetStruct()) return false;
    auto* nameProp = CastField<FNameProperty>(FindProp(prop->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return false;
    void* dst = prop->ContainerPtrToValuePtr<void>(owner);
    const FName fname(RC::to_generic_string(tagName), FNAME_Add);
    nameProp->SetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(dst), fname);
    return true;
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
    if (ToLowerAscii(weatherType) == "rain_storm") {
        if (auto* naturalStorm = matchByType("Rain_LightningStorm")) return naturalStorm;
    }
    if (auto* byFallback = matchByTag(fallbackWeatherTag)) return byFallback;
    if (!weatherTag.empty() || !weatherType.empty() || (!weatherProfile.empty() && weatherProfile != "dynamic")
        || !fallbackWeatherTag.empty()) return nullptr;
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
        if (localVerts.size() == n) std::reverse(localVerts.begin(), localVerts.end());
    }
}

void ApplySplinePoints(const RuneSchemaHostApi* host, UObject* spline, const std::vector<FVector>& points, uint8_t coordinateSpace) {
    FnCall(host, spline, TEXT("/Script/Engine.SplineComponent:ClearSplinePoints")).Bool(TEXT("bUpdateSpline"), false).Invoke();
    UFunction* setPointTypeFn = static_cast<UFunction*>(HostFindObject(host, TEXT("/Script/Engine.SplineComponent:SetSplinePointType")));
    for (size_t i = 0; i < points.size(); ++i) {
        FnCall(host, spline, TEXT("/Script/Engine.SplineComponent:AddSplinePoint"))
            .Vector(TEXT("Position"), points[i])
            .UInt8(TEXT("CoordinateSpace"), coordinateSpace)
            .Bool(TEXT("bUpdateSpline"), false)
            .Invoke();
        if (setPointTypeFn) {
            try {
                FnCall(spline, setPointTypeFn)
                    .Int32(TEXT("PointIndex"), static_cast<int32_t>(i))
                    .UInt8(TEXT("Type"), SplinePointLinear)
                    .Bool(TEXT("bUpdateSpline"), false)
                    .Invoke();
            } catch (...) {}
        }
    }
    FnCall(host, spline, TEXT("/Script/Engine.SplineComponent:SetClosedLoop"))
        .Bool(TEXT("bInClosedLoop"), true)
        .Bool(TEXT("bUpdateSpline"), true)
        .Invoke();
}

UWorld* FindActiveGameplayWorld(const RuneSchemaHostApi* host) {
    auto* worldClass = ResolveClassByPathOrName(host, TEXT("/Script/Engine.World"), TEXT("World"));
    if (!worldClass) return nullptr;
    for (auto* candidate : HostGetObjectsOfClass(host, worldClass)) {
        if (!IsLiveObject(candidate)) continue;
        auto* world = static_cast<UWorld*>(candidate);
        if (!IsGameplayWorld(world)) continue;
        if (!GetObjectProp(world, TEXT("OwningGameInstance")) || !GetObjectProp(world, TEXT("PersistentLevel"))) continue;
        return world;
    }
    return nullptr;
}

UObject* FindWorldSubsystem(const RuneSchemaHostApi* host, UWorld* world, UClass* subsystemClass) {
    if (!world || !subsystemClass) return nullptr;
    try {
        if (auto* lib = HostFindObject(host, TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"))) {
            FnCall call(host, lib, TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetWorldSubsystem"));
            call.Obj(TEXT("ContextObject"), world).Obj(TEXT("Class"), subsystemClass).Invoke();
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
    return (elem && elem->GetElementSize() == sizeof(UObject*)) ? prop : nullptr;
}

bool EnsureRegisteredInMapRegionsSet(UObject* subsystem, UObject* actor) {
    if (!IsLiveObject(subsystem) || !IsLiveObject(actor)) return false;
    auto* prop = GetMapRegionsSetProperty(subsystem);
    if (!prop) return false;
    UECustom::FScriptSetHelper helper(prop, prop->ContainerPtrToValuePtr<void>(subsystem));
    if (helper.Contains(&actor)) return false;
    helper.Add(&actor);
    return true;
}

void RemoveFromMapRegionsSet(UObject* subsystem, UObject* actor) {
    if (!IsLiveObject(subsystem) || !actor) return;
    auto* prop = GetMapRegionsSetProperty(subsystem);
    if (!prop) return;
    try {
        UECustom::FScriptSetHelper helper(prop, prop->ContainerPtrToValuePtr<void>(subsystem));
        helper.Remove(&actor);
    } catch (...) {}
}

bool HasLocalPlayer(const RuneSchemaHostApi* host) {
    auto* localPlayerCls = ResolveClassByPathOrName(host, TEXT("/Script/Engine.LocalPlayer"), TEXT("LocalPlayer"));
    return localPlayerCls && !HostGetObjectsOfClass(host, localPlayerCls).empty();
}

bool IsLocalPlayerStillLoading(const RuneSchemaHostApi* host, UWorld* world) {
    auto* pcClass = ResolveClassByPathOrName(host, TEXT("/Script/Dominion.DominionPlayerController"), TEXT("DominionPlayerController"));
    if (!pcClass) return HasLocalPlayer(host);
    bool sawLocalController = false;
    for (auto* pc : HostGetObjectsOfClass(host, pcClass)) {
        if (!IsLiveObject(pc) || !InWorld(pc, world)) continue;
        try {
            FnCall localCall(host, pc, TEXT("/Script/Engine.Controller:IsLocalController"));
            localCall.Invoke();
            if (!localCall.RetBool()) continue;
            sawLocalController = true;
            FnCall readyCall(host, pc, TEXT("/Script/Dominion.DominionPlayerController:IsPlayerReady"));
            readyCall.Invoke();
            return !readyCall.RetBool();
        } catch (...) {}
    }
    if (!sawLocalController && HasLocalPlayer(host)) {
        return true;
    }
    return false;
}

std::array<bool, 256> CollectUsedRegionIds(const RuneSchemaHostApi* host, UWorld* world, UClass* mapRegionClass) {
    std::array<bool, 256> used{};
    used[0] = true;
    if (!world || !mapRegionClass) return used;
    auto* idProp = CastField<FByteProperty>(FindProp(mapRegionClass, TEXT("RegionID")));
    if (!idProp) return used;
    for (auto* obj : HostGetObjectsOfClass(host, mapRegionClass)) {
        if (!IsLiveObject(obj) || !InWorld(obj, world)) continue;
        used[idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj))] = true;
    }
    return used;
}

uint8_t AllocateRegionId(const PS::MapAreas::Area& area, std::array<bool, 256>& used) {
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
    return 31;
}

bool IsFarBounds(const PS::MapAreas::Area& area) noexcept {
    const double cx = (area.Min.X + area.Max.X) * 0.5;
    const double cy = (area.Min.Y + area.Max.Y) * 0.5;
    return cx < -450000.0 || cx > 350000.0 || cy < -250000.0 || cy > 280000.0;
}

} // namespace

RegionBridgeRuntime::RegionBridgeRuntime(const RuneSchemaHostApi* host) : m_host(host) {
    RefreshVerboseSetting();
}

RegionBridgeRuntime::~RegionBridgeRuntime() {
    Shutdown();
}

void RegionBridgeRuntime::Shutdown() noexcept {
    auto unhook = [](Hook::GlobalCallbackId& id) {
        if (id != Hook::ERROR_ID) {
            try { Hook::UnregisterCallback(id); } catch (...) {}
            id = Hook::ERROR_ID;
        }
    };
    unhook(m_worldTeardownId);
    unhook(m_loadMapPostId);
    unhook(m_processEventId);
    m_hooksInstalled = false;
    ResetWorldState();
}

RegionBridgeRuntime::WeakRef RegionBridgeRuntime::MakeWeak(UObject* obj) const noexcept {
    WeakRef ref;
    if (!obj || !m_host || m_host->StructSize < offsetof(RuneSchemaHostApi, ObjectIdentity) + sizeof(void*)
        || !m_host->ObjectIdentity) {
        return ref;
    }
    int32_t index = -1, serial = 0;
    if (m_host->ObjectIdentity(obj, &index, &serial) == RS_PLUGIN_OK && index >= 0) {
        ref.Index = index;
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
        if ((probe != RS_PLUGIN_BUFFER_TOO_SMALL && probe != RS_PLUGIN_OK) || size == 0 || size > RUNESCHEMA_PLUGIN_MAX_MESSAGE) return;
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
        if ((probe != RS_PLUGIN_BUFFER_TOO_SMALL && probe != RS_PLUGIN_OK) || size == 0 || size > RUNESCHEMA_PLUGIN_MAX_MESSAGE) return false;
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
    if (m_hooksInstalled) return;
    InstallLifecycleHooks();
    m_hooksInstalled = true;
}

void RegionBridgeRuntime::RequestResync() {
    m_oneShotResyncPending.store(true, std::memory_order_release);
}

PS::MapProjection::Json RegionBridgeRuntime::OriginalAtlasProjection(std::string_view world) const {
    const std::lock_guard lock(m_atlasMutex);
    if (world == m_originalAtlasWorld && m_originalAtlas.Valid()) return m_originalAtlas.ToJson();
    return PS::MapProjection::Json::object();
}

void RegionBridgeRuntime::ResetWorldState() noexcept {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    BoolFlagScope spawnScope(m_spawningInternalActor);
    DestroyCoordinator(nullptr);
    DestroyMapLayers(nullptr);
    DestroySpawnedRegions(nullptr);
    m_mountedWorld.Reset();
    m_mountedRequests.clear();
    m_mountedQueued.clear();
    m_adoptedNativeRegions.clear();
    m_mountedTags.clear();
    m_syncedWorld.Reset();
    m_syncedRevision = 0;
    m_syncedAreasSignature.clear();
    m_farBuildCellEnsured = false;
    m_loadMapCompleted = false;
    m_syncTimerArmed = false;
    m_syncRetryRemaining = 0;
    m_syncTimerExpiresAt = {};
    m_nextSyncArmAttemptAt = {};
    m_localPlayerReadyAt = {};
    m_oneShotResyncPending.store(false, std::memory_order_release);
    const std::lock_guard lock(m_atlasMutex);
    m_originalAtlasWorld.clear();
    m_originalAtlas = {};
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
            LogWarn("BP_RegionBridgeCoordinator class is unavailable in RuneSchemaRegionBridge_P.");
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
        return spawned;
    }
    return nullptr;
}

void RegionBridgeRuntime::DestroyCoordinator(UWorld* expectedWorld) noexcept {
    auto* coord = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
    if (IsLiveObject(coord) && (!expectedWorld || InWorld(coord, expectedWorld))) {
        try { DestroyActorSafe(m_host, coord); } catch (...) {}
    }
    m_coordinatorWorld.Reset();
    m_coordinatorActor.Reset();
    m_syncTimerArmed = false;
    m_syncTimerExpiresAt = {};
}

bool RegionBridgeRuntime::ArmCoordinatorTimer(UWorld* world, const wchar_t* fnName, float delaySeconds) {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    if (!fnName) return false;
    UWorld* targetWorld = IsLiveObject(world) ? world : FindActiveGameplayWorld(m_host);
    if (!IsLiveObject(targetWorld)) return false;
    AActor* coord = EnsureCoordinator(targetWorld);
    if (!IsLiveObject(coord)) return false;
    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    if (!ksl) return false;
    try {
        FnCall setTimer(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_SetTimer"));
        setTimer.Obj(TEXT("Object"), coord)
            .Str(TEXT("FunctionName"), fnName)
            .Float(TEXT("Time"), std::max(0.05f, delaySeconds))
            .Bool(TEXT("bLooping"), false);
        if (setTimer.TryParam(TEXT("bMaxOncePerFrame"))) {
            setTimer.Bool(TEXT("bMaxOncePerFrame"), true);
        }
        setTimer.Invoke();
        return true;
    } catch (...) {
        return false;
    }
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
    if (ArmCoordinatorTimer(world, TEXT("RS_OnSyncTimer"), effectiveDelay)) {
        m_syncTimerArmed = true;
        m_syncTimerExpiresAt = now + std::chrono::milliseconds(static_cast<int>(effectiveDelay * 1000.0f) + 2000);
    }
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

    Hook::FCallbackOptions loadMapOpts{};
    loadMapOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    loadMapOpts.HookName = TEXT("RegionBridgeLoadMapPost");
    if (m_loadMapPostId == Hook::ERROR_ID) {
        m_loadMapPostId = Hook::RegisterLoadMapPostCallback(
            [this](Hook::TCallbackIterationData<bool>&, UEngine*, FWorldContext&, FURL, UPendingNetGame*, FString&) {
                BoolFlagScope dispatchGuard(m_inInternalDispatch);
                m_loadMapCompleted = true;
                m_oneShotResyncPending.store(true, std::memory_order_release);
                if (auto* w = FindActiveGameplayWorld(m_host); IsLiveObject(w)) {
                    ArmSyncTimer(w, 0.5f);
                }
            },
            loadMapOpts);
    }

    Hook::FCallbackOptions eventOpts{};
    eventOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    eventOpts.HookName = TEXT("RegionBridgeEvents");
    if (m_processEventId == Hook::ERROR_ID) {
        m_processEventId = Hook::RegisterProcessEventPostCallback(
            [this](Hook::TCallbackIterationData<void>&, UObject* object, UFunction* function, void*) {
                if (!object || !function) return;
                if (m_inInternalDispatch || m_spawningInternalActor || m_inCoordinatorCallback) return;

                if (auto* coord = ResolveWeak(m_coordinatorActor); coord && object == coord) {
                    HandleCoordinatorCallback(function->GetFName());
                    return;
                }

                if (m_loadMapCompleted && !m_syncTimerArmed && m_oneShotResyncPending.load(std::memory_order_relaxed)) {
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= m_nextSyncArmAttemptAt) {
                        m_nextSyncArmAttemptAt = now + std::chrono::milliseconds(500);
                        BoolFlagScope dispatchGuard(m_inInternalDispatch);
                        if (auto* w = FindActiveGameplayWorld(m_host); IsLiveObject(w)) {
                            ArmSyncTimer(w, 0.25f);
                        }
                    }
                }
            },
            eventOpts);
    }
}

bool RegionBridgeRuntime::HandleCoordinatorCallback(const FName& fnName) {
    static const FName syncTimerName(TEXT("RS_OnSyncTimer"), FNAME_Add);
    static const FName levelLoadedName(TEXT("RS_OnStreamedLevelLoaded"), FNAME_Add);
    static const FName levelShownName(TEXT("RS_OnStreamedLevelShown"), FNAME_Add);

    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    BoolFlagScope callbackScope(m_inCoordinatorCallback);

    UWorld* world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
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
            SyncMountedRegions();
        } catch (const std::exception& error) {
            m_oneShotResyncPending.store(false, std::memory_order_release);
            m_syncRetryRemaining = 0;
            LogWarn(std::format("Region mount sync error: {}", error.what()));
        }
        world = static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
        if (!IsLiveObject(world)) world = FindActiveGameplayWorld(m_host);
        if (m_syncRetryRemaining > 0 && IsLiveObject(world)) {
            ArmSyncTimer(world, 0.5f);
        }
        return true;
    }

    if (fnName == levelLoadedName || fnName == levelShownName) {
        if (IsLiveObject(world)) {
            try { AdoptCookedMapRegions(world); } catch (...) {}
        }
        return true;
    }

    return false;
}

void RegionBridgeRuntime::SyncMountedRegions() {
    auto* world = FindActiveGameplayWorld(m_host);
    if (!IsLiveObject(world)) return;

    // Defer all custom pak mounting and blocking asset loads until the player's own spawn
    // area (e.g. Temple Woods) finishes loading and settles into gameplay.
    if (IsLocalPlayerStillLoading(m_host, world)) {
        if (m_syncRetryRemaining < 60) m_syncRetryRemaining = 60;
        ArmSyncTimer(world, 0.35f);
        return;
    }
    if (m_localPlayerReadyAt == std::chrono::steady_clock::time_point{}) {
        m_localPlayerReadyAt = std::chrono::steady_clock::now();
    }
    if (HasLocalPlayer(m_host)) {
        const auto sinceReady = std::chrono::steady_clock::now() - m_localPlayerReadyAt;
        if (sinceReady < std::chrono::milliseconds(1500)) {
            if (m_syncRetryRemaining < 8) m_syncRetryRemaining = 8;
            ArmSyncTimer(world, 0.5f);
            return;
        }
    }

    uint64_t currentRevision = 0;
    std::vector<PS::MapAreas::Area> areas;
    if (!FetchRegisteredAreas(currentRevision, areas)) return;

    m_oneShotResyncPending.store(false, std::memory_order_release);
    m_syncedWorld = MakeWeak(world);
    const auto worldPath = RC::to_string(world->GetPathName());

    // 1. Mount cooked .umap sublevels at normal background priority (0)
    MountPakLevels(world, areas);

    // 2. Collect tag enrollments for all registered areas in this world
    m_mountedTags.clear();
    bool anyFarRegion = false;
    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        if (IsFarBounds(area)) anyFarRegion = true;
        if (!area.RegionTag.empty()) {
            const std::string nativeTag = IsGameplayTagRegisteredUnder(m_host, area.RegionTag, "Location.Region")
                ? area.RegionTag : std::string(DefaultRegisteredRegionTag);
            m_mountedTags.push_back(MountedRegionTag{
                area.Key(), area.RegionTag, nativeTag, area.WeatherTag, area.WeatherType,
                area.EnableFarSystems, area.RegionBridge
            });
        }
    }

    // 3. Adopt cooked AMapRegion actors baked inside streamed .umaps
    AdoptCookedMapRegions(world);

    // 4. Optional transient AMapRegion for regions that set SpawnNativeRegion=true
    SyncFallbackMapRegions(world, currentRevision, areas);

    // 5. Enroll custom Location.Region.* tags into weather & utility magic
    EnrollWeatherTags(world);
    EnrollUtilityMagicTags(world);

    // 6. Ensure a global CellBuildingManager on authority when far regions are mounted
    if (anyFarRegion && WorldHasAuthority(m_host, world)) {
        EnsureGlobalBuildingCell(world);
    }

    // 7. Register cooked MapLayer textures on the world map (clients only)
    if (HasLocalPlayer(m_host)) {
        SyncMapLayers(world, areas);
    }
}

void RegionBridgeRuntime::MountPakLevels(UWorld* world, const std::vector<PS::MapAreas::Area>& areas) {
    const auto worldPath = RC::to_string(world->GetPathName());
    if (ResolveWeak(m_mountedWorld) != world) {
        m_mountedRequests.clear();
        m_mountedQueued.clear();
        m_adoptedNativeRegions.clear();
        m_mountedWorld = MakeWeak(world);
    }

    auto bindStreaming = [&](UObject* streamHandle) {
        if (!IsLiveObject(streamHandle)) return;
        if (auto* coord = EnsureCoordinator(world); IsLiveObject(coord)) {
            if (auto* fn = coord->GetFunctionByNameInChain(TEXT("RS_BindLevelStreaming"))) {
                try {
                    for (FProperty* p : fn->ForEachProperty()) {
                        if (p && p->HasAnyPropertyFlags(CPF_Parm) && !p->HasAnyPropertyFlags(CPF_ReturnParm)) {
                            FnCall(coord, fn).Obj(p->GetName().c_str(), streamHandle).Invoke();
                            break;
                        }
                    }
                } catch (...) {}
            }
        }
    };

    auto streamSingle = [&](const std::string& rawPkg,
                            const std::array<double, 3>& origin,
                            const std::array<double, 3>& rot,
                            const std::string& customInstance) {
        const auto pkg = PS::MapAreas::NormalizeMainlandLevelPackage(rawPkg);
        if (pkg.empty()) return;
        const auto lowerPkg = ToLowerAscii(pkg);
        if (!m_mountedRequests.insert(lowerPkg).second) return;

        try {
            auto* library = HostFindObject(m_host, TEXT("/Script/Engine.Default__LevelStreamingDynamic"));
            FnCall load(m_host, library, TEXT("/Script/Engine.LevelStreamingDynamic:LoadLevelInstanceBySoftObjectPtr"));
            const auto levelName = pkg.substr(pkg.rfind('/') + 1);
            const auto levelObject = RC::to_generic_string(pkg + "." + levelName);
            const auto instance = RC::to_generic_string(customInstance.empty() ? ("RSMainland_" + levelName) : customInstance);
            load.Obj(TEXT("WorldContextObject"), world)
                .SoftObject(TEXT("Level"), levelObject.c_str())
                .Vector(TEXT("Location"), FVector(origin[0], origin[1], origin[2]))
                .Rotator(TEXT("Rotation"), FRotator(rot[0], rot[1], rot[2]))
                .Str(TEXT("OptionalLevelNameOverride"), instance.c_str())
                .Invoke();
            auto* handleObj = load.RetObj();
            if (!load.OutBool(TEXT("bOutSuccess")) || !IsLiveObject(handleObj)) {
                throw std::runtime_error("Unreal rejected the cooked level reference");
            }
            // Normal background priority (0) so vanilla World Partition cells are never preempted.
            try {
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 0).Invoke();
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetShouldBeLoaded")).Bool(TEXT("bInShouldBeLoaded"), true).Invoke();
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetShouldBeVisible")).Bool(TEXT("bInShouldBeVisible"), true).Invoke();
            } catch (...) {}
            bindStreaming(handleObj);
            m_mountedQueued.insert(lowerPkg);
            LogInfo(std::format("Mounted cooked pak level '{}' at ({:.0f}, {:.0f}, {:.0f}) in '{}'.",
                pkg, origin[0], origin[1], origin[2], worldPath));
        } catch (const std::exception& error) {
            LogWarn(std::format("Cooked pak level '{}' could not be mounted: {}", pkg, error.what()));
        }
    };

    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, worldPath) || !area.Mainland) continue;
        const auto& att = *area.Mainland;
        if (!att.Level.empty()) {
            streamSingle(att.Level, att.Origin, {0.0, 0.0, 0.0}, {});
        }
        for (const auto& entry : att.Levels) {
            streamSingle(entry.Level, entry.Origin, entry.Rotation, entry.Instance);
        }
    }
}

size_t RegionBridgeRuntime::AdoptCookedMapRegions(UWorld* world) {
    if (!IsLiveObject(world) || m_mountedQueued.empty()) return 0;
    auto* mapRegionClass = ResolveClassByPathOrName(m_host, MapRegionClassPath, TEXT("MapRegion"));
    auto* subsystemClass = ResolveClassByPathOrName(m_host, WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
    auto* subsystem = FindWorldSubsystem(m_host, world, subsystemClass);
    if (!mapRegionClass || !subsystem) return 0;

    auto* idProp = CastField<FByteProperty>(FindProp(mapRegionClass, TEXT("RegionID")));
    auto usedIds = CollectUsedRegionIds(m_host, world, mapRegionClass);

    size_t adopted = 0;
    for (auto* obj : HostGetObjectsOfClass(m_host, mapRegionClass)) {
        if (!IsLiveObject(obj) || !InWorld(obj, world) || obj->HasAnyFlags(RF_Transient)) continue;
        UObject* outerLevel = obj->GetOuterPrivate();
        UObject* levelPkg = outerLevel ? outerLevel->GetOuterPrivate() : nullptr;
        if (!levelPkg) continue;
        const std::string lowPkg = ToLowerAscii(RC::to_string(levelPkg->GetName()));
        if (!m_mountedQueued.contains(lowPkg) && lowPkg.find("rsmainland_") == std::string::npos) continue;

        const std::string actorPath = ToLowerAscii(RC::to_string(obj->GetPathName()));
        if (!m_adoptedNativeRegions.insert(actorPath).second) continue;

        uint8_t assignedId = 0;
        if (idProp) {
            uint8_t curId = idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj));
            bool collision = (curId == 0);
            if (!collision) {
                for (auto* other : HostGetObjectsOfClass(m_host, mapRegionClass)) {
                    if (other == obj || !IsLiveObject(other) || !InWorld(other, world)) continue;
                    if (idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(other)) == curId) {
                        collision = true;
                        break;
                    }
                }
            }
            if (collision) {
                for (int id = 31; id >= 1; --id) {
                    if (!usedIds[static_cast<size_t>(id)]) {
                        curId = static_cast<uint8_t>(id);
                        usedIds[static_cast<size_t>(id)] = true;
                        idProp->SetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj), curId);
                        break;
                    }
                }
            }
            assignedId = curId;
        }

        if (auto* regFn = subsystem->GetFunctionByNameInChain(TEXT("RegisterMapRegion"))) {
            try { FnCall(subsystem, regFn).Obj(TEXT("MapRegion"), obj).Invoke(); } catch (...) {}
        }
        EnsureRegisteredInMapRegionsSet(subsystem, obj);

        const std::string cookedTag = ReadGameplayTagProp(obj, TEXT("MapRegionTag"));
        if (!cookedTag.empty()) {
            m_mountedTags.push_back(MountedRegionTag{
                actorPath, cookedTag, cookedTag, {}, {}, true, {}
            });
        }
        ++adopted;
        LogInfo(std::format("Adopted cooked MapRegion '{}' (RegionID={}, Tag='{}') from '{}'.",
            RC::to_string(obj->GetName()), static_cast<int>(assignedId), cookedTag, lowPkg));
    }

    if (adopted > 0) {
        EnrollWeatherTags(world);
        EnrollUtilityMagicTags(world);
    }
    return adopted;
}

void RegionBridgeRuntime::DestroySpawnedRegions(UWorld* expectedWorld) {
    auto* subsystemClass = ResolveClassByPathOrName(m_host, WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
    UObject* subsystem = expectedWorld ? FindWorldSubsystem(m_host, expectedWorld, subsystemClass) : nullptr;
    for (const auto& entry : m_spawnedRegions) {
        if (auto* actor = static_cast<AActor*>(ResolveWeak(entry.Actor)); IsLiveObject(actor)) {
            if (subsystem) RemoveFromMapRegionsSet(subsystem, actor);
            if (!expectedWorld || InWorld(actor, expectedWorld)) {
                try { DestroyActorSafe(m_host, actor); } catch (...) {}
            }
        }
    }
    m_spawnedRegions.clear();
}

void RegionBridgeRuntime::SyncFallbackMapRegions(UWorld* world, uint64_t currentRevision, const std::vector<PS::MapAreas::Area>& areas) {
    auto* mapRegionClass = ResolveClassByPathOrName(m_host, MapRegionClassPath, TEXT("MapRegion"));
    auto* subsystemClass = ResolveClassByPathOrName(m_host, WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
    auto* subsystem = FindWorldSubsystem(m_host, world, subsystemClass);
    if (!mapRegionClass || !subsystem) return;

    const auto worldPath = RC::to_string(world->GetPathName());
    std::string signature;
    for (const auto& area : areas) {
        if (!area.SpawnNativeRegion || !PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        signature += area.Key() + "|" + area.Title + "|" + area.RegionTag + "\n";
    }

    if (m_syncedRevision == currentRevision && m_syncedAreasSignature == signature) {
        bool allAlive = true;
        for (const auto& entry : m_spawnedRegions) {
            auto* obj = ResolveWeak(entry.Actor);
            if (!IsLiveObject(obj) || !InWorld(obj, world)) { allAlive = false; break; }
        }
        if (allAlive) return;
    }

    DestroySpawnedRegions(world);
    m_syncedRevision = currentRevision;
    m_syncedAreasSignature = std::move(signature);

    auto usedIds = CollectUsedRegionIds(m_host, world, mapRegionClass);
    auto* idProp = CastField<FByteProperty>(FindProp(mapRegionClass, TEXT("RegionID")));
    auto* powerProp = CastField<FIntProperty>(FindProp(mapRegionClass, TEXT("PowerLevel")));

    BoolFlagScope spawnScope(m_spawningInternalActor);
    for (const auto& area : areas) {
        if (!area.SpawnNativeRegion || !PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        try {
            const double cx = (area.Min.X + area.Max.X) * 0.5;
            const double cy = (area.Min.Y + area.Max.Y) * 0.5;
            const double cz = area.LandingLocation ? (*area.LandingLocation)[2] : (area.MinZ + area.MaxZ) * 0.5;
            const uint8_t regionId = AllocateRegionId(area, usedIds);
            const std::string effectiveTag = area.RegionTag.empty() ? ("Location.Region." + area.Id) : area.RegionTag;
            const std::string nativeTag = IsGameplayTagRegisteredUnder(m_host, effectiveTag, "Location.Region")
                ? effectiveTag : std::string(DefaultRegisteredRegionTag);

            std::vector<FVector> worldVerts, localVerts;
            if (area.Polygon.size() >= 3) {
                for (const auto& pt : area.Polygon) {
                    worldVerts.emplace_back(pt.X, pt.Y, cz);
                    localVerts.emplace_back(pt.X - cx, pt.Y - cy, 0.0);
                }
            } else {
                const std::array<std::pair<double, double>, 4> corners{{
                    {area.Min.X, area.Min.Y}, {area.Max.X, area.Min.Y},
                    {area.Max.X, area.Max.Y}, {area.Min.X, area.Max.Y}
                }};
                for (const auto& [x, y] : corners) {
                    worldVerts.emplace_back(x, y, cz);
                    localVerts.emplace_back(x - cx, y - cy, 0.0);
                }
            }
            EnsureNegativeSignedArea2D(worldVerts, localVerts);

            auto* actor = SpawnActorSafe(m_host, world, mapRegionClass, FVector(cx, cy, cz), FRotator{}, [&](AActor* a) {
                a->SetFlags(RF_Transient);
                SetBoolProp(a, TEXT("bSkipSpudStore"), true);
                SetTextProp(a, TEXT("RegionName"), area.Title);
                WriteGameplayTagProp(a, TEXT("MapRegionTag"), nativeTag);
                if (idProp) idProp->SetPropertyValue(idProp->ContainerPtrToValuePtr<void>(a), regionId);
                if (powerProp) powerProp->SetPropertyValue(powerProp->ContainerPtrToValuePtr<void>(a), area.PowerLevel);
                if (auto* spline = GetObjectProp(a, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                    ApplySplinePoints(m_host, spline, localVerts, SplineSpaceLocal);
                }
            });

            if (auto* regFn = subsystem->GetFunctionByNameInChain(TEXT("RegisterMapRegion"))) {
                try { FnCall(subsystem, regFn).Obj(TEXT("MapRegion"), actor).Invoke(); } catch (...) {}
            }
            EnsureRegisteredInMapRegionsSet(subsystem, actor);
            m_spawnedRegions.push_back(SpawnedRegion{MakeWeak(actor), area.Key(), regionId});
        } catch (const std::exception& err) {
            LogWarn(std::format("Failed to spawn fallback MapRegion '{}': {}", area.Key(), err.what()));
        }
    }

    if (!m_spawnedRegions.empty()) {
        LogInfo(std::format("Registered {} fallback MapRegion actor(s) in WorldMapSubsystem.", m_spawnedRegions.size()));
    }
}

size_t RegionBridgeRuntime::EnrollWeatherTags(UWorld* world) {
    if (!world || m_mountedTags.empty()) return 0;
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
            if (!elem || elemObjProp->GetElementSize() != sizeof(UObject*)) return;
            if (auto* obj = *static_cast<UObject**>(elem); IsLiveObject(obj)) weatherEntries.push_back(obj);
        });
        if (weatherEntries.empty()) continue;

        for (const auto& reg : m_mountedTags) {
            if (!reg.EnableFarSystems || !reg.Bridge.WeatherEnabled || reg.RegionTag.empty()) continue;
            UObject* chosen = FindMatchingWeatherEntry(
                weatherEntries, reg.WeatherTag, reg.Bridge.WeatherProfile,
                reg.WeatherType, reg.Bridge.WeatherFallbackTag);
            if (!chosen) continue;
            auto* tagsProp = CastField<FStructProperty>(FindProp(chosen->GetClassPrivate(), TEXT("RegionTags")));
            if (!tagsProp) continue;
            if (reg.NativeMapRegionTag != reg.RegionTag) {
                if (GameplayTagContainerHasTag(chosen, tagsProp, reg.NativeMapRegionTag)) ++enrolled;
                continue;
            }
            const bool alreadyBound = std::any_of(weatherEntries.begin(), weatherEntries.end(), [&](UObject* other) {
                if (other == chosen) return false;
                auto* tags = CastField<FStructProperty>(FindProp(other->GetClassPrivate(), TEXT("RegionTags")));
                return tags && GameplayTagContainerHasTag(other, tags, reg.RegionTag);
            });
            if (!alreadyBound && (GameplayTagContainerHasTag(chosen, tagsProp, reg.RegionTag)
                || AppendTagToGameplayTagContainer(chosen, tagsProp, reg.RegionTag))) {
                ++enrolled;
            }
        }
    }
    return enrolled;
}

size_t RegionBridgeRuntime::EnrollUtilityMagicTags(UWorld* world) {
    if (!world || m_mountedTags.empty()) return 0;
    auto* visBaseClass = ResolveClassByPathOrName(m_host, UtilitySpellVisualizerClassPath, TEXT("UtilitySpellPlacementVisualizer"));
    if (!visBaseClass) visBaseClass = ResolveClassByPathOrName(m_host, BuildStructureVisualizerClassPath, TEXT("SpellPlacementVisualizer_BuildStructure"));
    if (!visBaseClass) return 0;

    auto enrollTarget = [&](UObject* target) -> size_t {
        if (!target || target->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed | RF_FinishDestroyed))) return 0;
        auto* permProp = CastField<FStructProperty>(FindProp(target->GetClassPrivate(), TEXT("PermittedLocationTagsForPlacement")));
        if (!permProp) return 0;
        size_t added = 0;
        for (const auto& reg : m_mountedTags) {
            if (!reg.EnableFarSystems || !reg.Bridge.UtilityMagicEnabled || reg.RegionTag.empty()) continue;
            if (AppendTagToGameplayTagContainer(target, permProp, reg.RegionTag)) ++added;
        }
        return added;
    };

    size_t total = 0;
    for (auto* candidate : HostGetObjectsOfClass(m_host, UClass::StaticClass())) {
        if (!IsLiveObject(candidate)) continue;
        auto* cls = static_cast<UClass*>(candidate);
        if (!cls->IsChildOf(visBaseClass)) continue;
        if (auto* cdo = cls->GetClassDefaultObject().Get()) total += enrollTarget(cdo);
    }
    for (auto* vis : HostGetObjectsOfClass(m_host, visBaseClass)) {
        if (IsLiveObject(vis) && InWorld(vis, world)) total += enrollTarget(vis);
    }
    return total;
}

void RegionBridgeRuntime::EnsureGlobalBuildingCell(UWorld* world) {
    if (m_farBuildCellEnsured || !IsLiveObject(world)) return;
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
        BoolFlagScope spawnScope(m_spawningInternalActor);
        SpawnActorSafe(m_host, world, cellClass, FVector(0.0, 0.0, 0.0), FRotator{}, [](AActor* cell) {
            cell->SetFlags(RF_Transient);
            SetBoolProp(cell, TEXT("bIsGlobal"), true);
        });
        m_farBuildCellEnsured = true;
        LogVerbose("Ensured global CellBuildingManager (bIsGlobal=true) for far cooked regions.");
    } catch (const std::exception& err) {
        LogWarn(std::format("Failed to ensure global CellBuildingManager: {}", err.what()));
    }
}

void RegionBridgeRuntime::DestroyMapLayers(UWorld* expectedWorld) {
    for (const auto& ref : m_spawnedMapLayers) {
        if (auto* actor = static_cast<AActor*>(ResolveWeak(ref)); IsLiveObject(actor)) {
            if (!expectedWorld || InWorld(actor, expectedWorld)) {
                try { DestroyActorSafe(m_host, actor); } catch (...) {}
            }
        }
    }
    m_spawnedMapLayers.clear();
    m_syncedLayersSignature.clear();
    m_mapLayersRetryCount = 0;
    m_mapLayersWorld.Reset();
}

void RegionBridgeRuntime::SyncMapLayers(UWorld* world, const std::vector<PS::MapAreas::Area>& areas) {
    const auto worldPath = RC::to_string(world->GetPathName());
    if (!PS::MapAreas::SameWorld(PS::MapAreas::DefaultWorld, worldPath)) return;

    struct LayerItem {
        std::string Key;
        PS::MapAreas::MapLayer Layer;
    };
    std::vector<LayerItem> desired;
    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        if (const auto* layer = area.ActiveLayer()) {
            desired.push_back(LayerItem{area.Key(), *layer});
        }
    }
    if (desired.empty()) {
        if (!m_spawnedMapLayers.empty()) DestroyMapLayers(world);
        return;
    }

    std::stable_sort(desired.begin(), desired.end(), [](const LayerItem& a, const LayerItem& b) {
        return a.Layer.Order < b.Layer.Order;
    });

    std::string signature;
    for (const auto& item : desired) {
        signature += std::format("{}|{}|{:.1f},{:.1f},{:.1f},{:.1f}|{}\n",
            item.Key, item.Layer.Texture, item.Layer.Min.X, item.Layer.Min.Y,
            item.Layer.Max.X, item.Layer.Max.Y, item.Layer.Order);
    }
    if (ResolveWeak(m_mapLayersWorld) == world && m_syncedLayersSignature == signature && !m_spawnedMapLayers.empty()) {
        return;
    }

    DestroyMapLayers(world);

    auto* mapBgClass = ResolveClassByPathOrName(m_host, MapBackgroundClassPath, TEXT("MapBackground"));
    if (!mapBgClass) return;

    UObject* stockBg = nullptr;
    FVector stockCenter{}, stockScaledExtent{};
    FRotator stockCaptureRot{};
    int32_t stockPriority = 0, stockZOrder = 0;
    float stockLevelHeight = 0.0f;
    UObject* stockMaterialUMG = nullptr;
    UObject* stockMaterialCanvas = nullptr;

    auto* levelsProp = CastField<FArrayProperty>(FindProp(mapBgClass, TEXT("BackgroundLevels")));
    auto* levelInner = levelsProp ? CastField<FStructProperty>(levelsProp->GetInner()) : nullptr;
    auto* levelTexProp = (levelInner && levelInner->GetStruct())
        ? CastField<FObjectPropertyBase>(FindProp(levelInner->GetStruct().Get(), TEXT("BackgroundTexture")))
        : nullptr;
    auto* levelHeightProp = (levelInner && levelInner->GetStruct())
        ? CastField<FFloatProperty>(FindProp(levelInner->GetStruct().Get(), TEXT("LevelHeight")))
        : nullptr;
    if (!levelsProp || !levelTexProp) return;

    for (auto* candidate : HostGetObjectsOfClass(m_host, mapBgClass)) {
        if (!IsLiveObject(candidate) || !InWorld(candidate, world)) continue;
        UECustom::FScriptArrayHelper helper(levelsProp->ContainerPtrToValuePtr<void>(candidate), levelsProp);
        helper.ForEachElement([&](void* row) {
            if (stockBg || !row) return;
            UObject* tex = ReadObjPtr(levelTexProp, row);
            if (!IsLiveObject(tex) || tex->GetPathName() != StockLandmassTexturePath) return;
            auto* box = GetObjectProp(candidate, TEXT("AreaBounds"));
            auto* capture = GetObjectProp(candidate, TEXT("CaptureComponent2D"));
            if (!IsLiveObject(box) || !IsLiveObject(capture)) return;
            try {
                FnCall loc(m_host, box, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
                loc.Invoke();
                stockCenter = loc.RetVector();
                FnCall ext(m_host, box, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
                ext.Invoke();
                stockScaledExtent = ext.RetVector();
                FnCall rot(m_host, capture, TEXT("/Script/Engine.SceneComponent:K2_GetComponentRotation"));
                rot.Invoke();
                stockCaptureRot = rot.RetRotator();
                if (auto* p = CastField<FIntProperty>(FindProp(candidate->GetClassPrivate(), TEXT("BackgroundPriority")))) {
                    stockPriority = p->GetPropertyValue(p->ContainerPtrToValuePtr<void>(candidate));
                }
                if (auto* z = CastField<FIntProperty>(FindProp(candidate->GetClassPrivate(), TEXT("BackgroundZOrder")))) {
                    stockZOrder = z->GetPropertyValue(z->ContainerPtrToValuePtr<void>(candidate));
                }
                if (levelHeightProp) {
                    stockLevelHeight = levelHeightProp->GetPropertyValue(levelHeightProp->ContainerPtrToValuePtr<void>(row));
                }
                stockMaterialUMG = GetObjectProp(candidate, TEXT("BackgroundMaterial_UMG"));
                stockMaterialCanvas = GetObjectProp(candidate, TEXT("BackgroundMaterial_Canvas"));
                stockBg = candidate;
                try {
                    FnCall rCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:GetRightVector"));
                    rCall.Invoke();
                    const FVector rv = rCall.RetVector();
                    FnCall uCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:GetUpVector"));
                    uCall.Invoke();
                    const FVector uv = uCall.RetVector();
                    FnCall xCall(m_host, box, TEXT("/Script/Engine.SceneComponent:GetForwardVector"));
                    xCall.Invoke();
                    const FVector xv = xCall.RetVector();
                    FnCall yCall(m_host, box, TEXT("/Script/Engine.SceneComponent:GetRightVector"));
                    yCall.Invoke();
                    const FVector yv = yCall.RetVector();
                    if (std::abs(rv.Z()) <= 0.01 && std::abs(uv.Z()) <= 0.01) {
                        const auto proj = [&](const FVector& a) {
                            return std::abs(a.X() * xv.X() + a.Y() * xv.Y()) * stockScaledExtent.X()
                                 + std::abs(a.X() * yv.X() + a.Y() * yv.Y()) * stockScaledExtent.Y();
                        };
                        const PS::MapProjection::Projection liveAtlas{
                            {stockCenter.X(), stockCenter.Y()}, {rv.X(), rv.Y()}, {uv.X(), uv.Y()},
                            proj(rv), proj(uv), stockCenter.Z() - stockScaledExtent.Z(), stockCenter.Z() + stockScaledExtent.Z()};
                        if (liveAtlas.Valid()) {
                            const std::lock_guard lock(m_atlasMutex);
                            m_originalAtlasWorld = worldPath;
                            m_originalAtlas = liveAtlas;
                        }
                    }
                } catch (...) {}
            } catch (...) {
                stockBg = nullptr;
            }
        });
        if (stockBg) break;
    }

    if (!stockBg) {
        if (m_mapLayersRetryCount < 3) {
            ++m_mapLayersRetryCount;
            if (m_syncRetryRemaining < 1) m_syncRetryRemaining = 1;
            ArmSyncTimer(world, 0.5f);
        }
        return;
    }

    UObject* layerMaterialUMG = stockMaterialUMG;
    try {
        bool stockIsOpaque = false;
        if (IsLiveObject(stockMaterialUMG)) {
            FnCall blend(m_host, stockMaterialUMG, TEXT("/Script/Engine.MaterialInterface:GetBlendMode"));
            blend.Invoke();
            stockIsOpaque = (blend.RetUInt8() == 0);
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
                if (auto* bpCls = ResolveClassByPathOrName(m_host, DominionMinimapBgBpClassPath, TEXT("WBP_Dominion_MinimapInternal_Background_C"))) {
                    if (auto* cdo = bpCls->GetClassDefaultObject().Get()) {
                        overlayParent = GetObjectProp(cdo, TEXT("OverlayParentMaterial"));
                    }
                }
            }
            if (IsLiveObject(overlayParent)) layerMaterialUMG = overlayParent;
        }
    } catch (...) {}

    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    auto* textureClass = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.Texture2D"), TEXT("Texture2D"));
    auto* prioProp = CastField<FIntProperty>(FindProp(mapBgClass, TEXT("BackgroundPriority")));
    auto* zOrderProp = CastField<FIntProperty>(FindProp(mapBgClass, TEXT("BackgroundZOrder")));
    if (!ksl || !textureClass) return;

    const double halfZ = std::max(1000.0, stockScaledExtent.Z());
    int32_t spawnedRank = 0;
    BoolFlagScope spawnScope(m_spawningInternalActor);

    for (const auto& item : desired) {
        try {
            const auto assetWide = RC::to_generic_string(item.Layer.Texture);
            UObject* tex = HostFindObject(m_host, assetWide.c_str());
            if (!IsLiveObject(tex)) {
                FnCall loadCall(m_host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                loadCall.SoftObject(TEXT("Asset"), assetWide.c_str()).Invoke();
                tex = loadCall.RetObj();
            }
            if (!IsLiveObject(tex) || !tex->IsA(textureClass)) {
                throw std::runtime_error("cooked Texture2D asset is missing");
            }

            const double halfW = (item.Layer.Max.X - item.Layer.Min.X) * 0.5;
            const double halfH = (item.Layer.Max.Y - item.Layer.Min.Y) * 0.5;
            const FVector targetCenter(item.Layer.Min.X + halfW, item.Layer.Min.Y + halfH, stockCenter.Z());
            const FVector targetHalfExtent(halfW, halfH, halfZ);
            const int32_t layerZOrder = stockZOrder + 1 + spawnedRank;

            auto* spawnedBg = SpawnActorSafe(m_host, world, mapBgClass, targetCenter, FRotator{}, [&](AActor* actor) {
                actor->SetFlags(RF_Transient);
                SetBoolProp(actor, TEXT("bSkipSpudStore"), true);
                try { FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetReplicates")).Bool(TEXT("bInReplicates"), false).Invoke(); } catch (...) {}
                try { FnCall(m_host, actor, TEXT("/Script/Engine.Actor:SetActorEnableCollision")).Bool(TEXT("bNewActorEnableCollision"), false).Invoke(); } catch (...) {}
                SetBoolProp(actor, TEXT("bRenderNavigationMesh"), false);
                SetBoolProp(actor, TEXT("bBackgroundVisible"), true);
                if (prioProp) prioProp->SetPropertyValue(prioProp->ContainerPtrToValuePtr<void>(actor), stockPriority);
                if (zOrderProp) zOrderProp->SetPropertyValue(zOrderProp->ContainerPtrToValuePtr<void>(actor), layerZOrder);
                if (IsLiveObject(layerMaterialUMG)) SetObjectProp(actor, TEXT("BackgroundMaterial_UMG"), layerMaterialUMG);
                if (IsLiveObject(stockMaterialCanvas)) SetObjectProp(actor, TEXT("BackgroundMaterial_Canvas"), stockMaterialCanvas);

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
                    try { FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke(); } catch (...) {}
                    FnCall(m_host, box, TEXT("/Script/Engine.SceneComponent:K2_SetWorldLocation"))
                        .Vector(TEXT("NewLocation"), targetCenter).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                    FnCall(m_host, box, TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
                        .Vector(TEXT("InBoxExtent"), targetHalfExtent).Bool(TEXT("bUpdateOverlaps"), false).Invoke();
                }
                if (auto* capture = GetObjectProp(actor, TEXT("CaptureComponent2D")); IsLiveObject(capture)) {
                    SetBoolProp(capture, TEXT("bCaptureEveryFrame"), false);
                    SetBoolProp(capture, TEXT("bCaptureOnMovement"), false);
                    try { FnCall(m_host, capture, TEXT("/Script/Engine.ActorComponent:SetComponentTickEnabled")).Bool(TEXT("bEnabled"), false).Invoke(); } catch (...) {}
                    try { FnCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:SetMobility")).UInt8(TEXT("NewMobility"), MobilityMovable).Invoke(); } catch (...) {}
                    FnCall(m_host, capture, TEXT("/Script/Engine.SceneComponent:K2_SetWorldRotation"))
                        .Rotator(TEXT("NewRotation"), stockCaptureRot).Bool(TEXT("bSweep"), false).Bool(TEXT("bTeleport"), true).Invoke();
                }
            });

            if (IsLiveObject(spawnedBg)) {
                m_spawnedMapLayers.push_back(MakeWeak(spawnedBg));
                ++spawnedRank;
                LogInfo(std::format("Registered cooked MapLayer '{}' ('{}', zOrder={}).",
                    item.Key, item.Layer.Texture, layerZOrder));
            }
        } catch (const std::exception& err) {
            LogWarn(std::format("Failed to register MapLayer '{}': {}", item.Key, err.what()));
        }
    }

    m_mapLayersWorld = MakeWeak(world);
    m_syncedLayersSignature = std::move(signature);
    m_mapLayersRetryCount = 0;
}

} // namespace RuneSchema::RegionBridge
