#include "RegionBridgeRuntime.h"
#include "RegionDiscoverySlots.h"
#include "Core/CustomZoneEntry.h"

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
#include "Unreal/UnrealInitializer.hpp"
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
#include <Windows.h>

using namespace RC;
using namespace RC::Unreal;

namespace RuneSchema::RegionBridge {
namespace {

constexpr const char* PluginId = "RuneSchema.RegionBridge";

constexpr const TCHAR* MapRegionClassPath = TEXT("/Script/Dominion.MapRegion");
constexpr const TCHAR* WorldMapSubsystemClassPath = TEXT("/Script/Dominion.WorldMapSubsystem");
constexpr const TCHAR* RegionBridgeVolumeClassPath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume.BP_RegionBridgeVolume_C");
constexpr const TCHAR* RegionBridgeCoordinatorClassPath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator.BP_RegionBridgeCoordinator_C");
constexpr const TCHAR* RegionWeatherActorClassPath = TEXT("/Script/Dominion.RegionSpecificGlobalWeatherActor");
constexpr const TCHAR* WeatherSubsystemClassPath = TEXT("/Script/Dominion.WeatherSubsystem");
constexpr const TCHAR* DynamicRegionalWeatherClassPath = TEXT("/Script/Dominion.DynamicRegionalWeather");
constexpr const TCHAR* StaticRegionalWeatherClassPath = TEXT("/Script/Dominion.StaticRegionalWeather");
constexpr const TCHAR* DynamicWeatherProfileClassPath = TEXT("/Script/Dominion.DynamicWeatherProfile");
constexpr const TCHAR* UtilitySpellVisualizerClassPath = TEXT("/Script/Dominion.UtilitySpellPlacementVisualizer");
constexpr const TCHAR* BuildStructureVisualizerClassPath = TEXT("/Script/Dominion.SpellPlacementVisualizer_BuildStructure");
constexpr const TCHAR* CellBuildingManagerClassPath = TEXT("/Script/Dominion.CellBuildingManager");
constexpr const TCHAR* MapBackgroundClassPath = TEXT("/Script/MinimapPlugin.MapBackground");
constexpr const TCHAR* StockLandmassTexturePath = TEXT("/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass");
constexpr const TCHAR* GameplayTagLibraryClassPath = TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary");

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

// Game-thread cache for immutable /Script/* native UFunctions so hot paths
// (such as HUD minimap UpdateCanvas) avoid StaticFindObject hash-table locks.
UFunction* CachedNativeFunction(const RuneSchemaHostApi* host, const TCHAR* fnPath) noexcept {
    if (!host || !fnPath) return nullptr;
    if (fnPath[0] == TEXT('/') && fnPath[1] == TEXT('S') && IsInGameThreadRaw()) {
        static std::unordered_map<std::wstring, UFunction*> cache;
        const std::wstring key(fnPath);
        if (const auto it = cache.find(key); it != cache.end() && IsLiveObject(it->second)) {
            return it->second;
        }
        auto* resolved = static_cast<UFunction*>(HostFindObject(host, fnPath));
        if (IsLiveObject(resolved)) {
            if (cache.size() >= 256) cache.clear();
            cache[key] = resolved;
        }
        return resolved;
    }
    return static_cast<UFunction*>(HostFindObject(host, fnPath));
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
    struct SmallBuf {
        alignas(16) uint8_t Inline[256]{};
        std::vector<uint8_t> Heap;
        uint8_t* Ptr = Inline;
        void Init(size_t size) {
            if (size <= sizeof(Inline)) {
                std::memset(Inline, 0, size);
                Ptr = Inline;
            } else {
                Heap.assign(size, 0);
                Ptr = Heap.data();
            }
        }
        uint8_t* data() noexcept { return Ptr; }
        const uint8_t* data() const noexcept { return Ptr; }
    };
public:
    FnCall(UObject* target, UFunction* fn) : m_target(target), m_fn(fn) {
        if (!target || !fn) throw std::runtime_error("Function target or UFunction is null");
        const int32_t size = std::max<int32_t>(1, fn->GetPropertiesSize());
        m_buf.Init(static_cast<size_t>(size));
        for (FProperty* prop : fn->ForEachProperty()) {
            if (!prop || !prop->HasAnyPropertyFlags(CPF_Parm)) continue;
            prop->InitializeValue_InContainer(m_buf.data());
            if (m_initCount < m_inlineInit.size()) m_inlineInit[m_initCount++] = prop;
            else m_overflowInit.push_back(prop);
        }
    }

    FnCall(const RuneSchemaHostApi* host, UObject* target, const TCHAR* fnPath)
        : FnCall(target, CachedNativeFunction(host, fnPath)) {}

    ~FnCall() {
        for (auto it = m_overflowInit.rbegin(); it != m_overflowInit.rend(); ++it) {
            try { (*it)->DestroyValue_InContainer(m_buf.data()); } catch (...) {}
        }
        for (size_t i = m_initCount; i > 0; --i) {
            try { m_inlineInit[i - 1]->DestroyValue_InContainer(m_buf.data()); } catch (...) {}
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

    FnCall& TimerHandle(const TCHAR* name, uint64_t handle) {
        auto* p = CastField<FStructProperty>(Param(name));
        if (!p || p->GetElementSize() != sizeof(uint64_t)) throw std::runtime_error("Parameter is not FTimerHandle");
        std::memcpy(p->ContainerPtrToValuePtr<void>(m_buf.data()), &handle, sizeof(uint64_t));
        return *this;
    }

    // UMapViewComponent exposes a vector, a shape flag and two real out parameters.
    // Use reflected types because the real parameters can be floats or doubles.
    MapCanvas::Point Coordinates(const FVector& point,bool circular) {
        if(!m_coordResolved){
            size_t count=0;
            const auto inspect=[&](FProperty* p){
                if(p->HasAnyPropertyFlags(CPF_ReturnParm))return;
                if(auto* v=CastField<FStructProperty>(p);v && v->GetElementSize()==sizeof(FVector) && !m_coordLocation)m_coordLocation=v;
                else if(auto* flag=CastField<FBoolProperty>(p);flag && !m_coordShape)m_coordShape=flag;
                else if(auto* n=CastField<FNumericProperty>(p);n && n->IsFloatingPoint() && p->HasAnyPropertyFlags(CPF_OutParm) && count<2)m_coordOut[count++]=n;
                else throw std::runtime_error("Unexpected map coordinate parameter");
            };
            for(size_t i=0;i<m_initCount;++i)inspect(m_inlineInit[i]);
            for(auto* p:m_overflowInit)inspect(p);
            if(!m_coordLocation||!m_coordShape||count!=2)throw std::runtime_error("Map coordinate function is incomplete");
            m_coordResolved=true;
        }
        auto* shape=m_coordShape;
        std::memcpy(m_coordLocation->ContainerPtrToValuePtr<void>(m_buf.data()),&point,sizeof(point));
        shape->SetPropertyValueInContainer(m_buf.data(),circular);
        Invoke();
        const auto read=[&](FNumericProperty* p){return p->GetFloatingPointPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()));};
        return {read(m_coordOut[0]),read(m_coordOut[1])};
    }

    void SetAnchors(const MapCanvas::Tile& tile){
        auto* anchors=CastField<FStructProperty>(Param(TEXT("InAnchors")));
        const std::array<double,4> values{tile.Min.X,tile.Min.Y,tile.Max.X,tile.Max.Y};
        if(!anchors||anchors->GetElementSize()!=sizeof(values))throw std::runtime_error("Unexpected UMG anchor layout");
        std::memcpy(anchors->ContainerPtrToValuePtr<void>(m_buf.data()),values.data(),sizeof(values));
        Invoke();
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

    FnCall& Profile() {
        auto* p=CastField<FNameProperty>(Param(TEXT("ProfileName")));
        if (!p) throw std::runtime_error("Expected trace profile name");
        p->SetPropertyValue(p->ContainerPtrToValuePtr<void>(m_buf.data()),FName(TEXT("Pawn"),FNAME_Add));
        return *this;
    }
    bool CheckedBool() {
        if (!CastField<FBoolProperty>(m_fn->GetReturnProperty())) throw std::runtime_error("Expected bool result");
        return RetBool();
    }
    FVector Projected() {
        auto* p=CastField<FStructProperty>(Param(TEXT("ProjectedLocation")));
        if(!p || !p->HasAnyPropertyFlags(CPF_OutParm) || p->GetElementSize()!=sizeof(FVector))
            throw std::runtime_error("Expected projected FVector");
        FVector result{};
        std::memcpy(&result,p->ContainerPtrToValuePtr<void>(m_buf.data()),sizeof(result));
        return result;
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

    uint64_t RetTimerHandle() {
        auto* r = CastField<FStructProperty>(m_fn->GetReturnProperty());
        if (!r || r->GetElementSize() != sizeof(uint64_t)) throw std::runtime_error("Return value is not FTimerHandle");
        uint64_t out = 0;
        std::memcpy(&out, r->ContainerPtrToValuePtr<void>(m_buf.data()), sizeof(uint64_t));
        return out;
    }

private:
    UObject* m_target;
    UFunction* m_fn;
    SmallBuf m_buf;
    std::array<FProperty*, 16> m_inlineInit{};
    size_t m_initCount = 0;
    std::vector<FProperty*> m_overflowInit;
    bool m_coordResolved = false;
    FStructProperty* m_coordLocation = nullptr;
    FBoolProperty* m_coordShape = nullptr;
    std::array<FNumericProperty*, 2> m_coordOut{};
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
    const auto p = ToLowerAscii(profile);
    if (p == "clear" || p == "sunny") return "Sunny";
    if (p == "overcast" || p == "cloudy") return "Cloudy";
    if (p == "rain_light") return "Rain_Light";
    if (p == "rain" || p == "rain_heavy") return "Rain_Heavy";
    if (p == "rain_storm") return "Rain_Storm";
    if (p == "storm" || p == "lightning" || p == "rain_lightningstorm") return "Rain_LightningStorm";
    if (p == "fog") return "Fog";
    if (p == "sandstorm") return "Sandstorm";
    return {};
}

std::string ReadEnumBareName(void* container, FProperty* prop) {
    if (!container || !prop) return {};
    UEnum* enumObj = nullptr;
    int64_t val = -1;
    if (auto* enumProp = CastField<FEnumProperty>(prop)) {
        enumObj = enumProp->GetEnum();
        if (auto* numProp = enumProp->GetUnderlyingProperty()) {
            val = numProp->GetSignedIntPropertyValue(prop->ContainerPtrToValuePtr<void>(container));
        }
    } else if (auto* byteProp = CastField<FByteProperty>(prop)) {
        enumObj = byteProp->GetEnum();
        val = byteProp->GetPropertyValue(prop->ContainerPtrToValuePtr<void>(container));
    }
    if (!enumObj || val < 0) return {};
    for (const auto& pair : enumObj->GetEnumNames()) {
        if (pair.Value != val) continue;
        auto nameStr = ToLowerAscii(RC::to_string(pair.Key.ToString()));
        if (const auto sep = nameStr.rfind("::"); sep != std::string::npos) {
            nameStr = nameStr.substr(sep + 2);
        }
        return nameStr;
    }
    return {};
}

bool WriteEnumByBareName(void* container, FProperty* prop, const std::string& wantedRaw) {
    if (!container || !prop || wantedRaw.empty()) return false;
    const auto wanted = ToLowerAscii(wantedRaw);
    UEnum* enumObj = nullptr;
    if (auto* enumProp = CastField<FEnumProperty>(prop)) enumObj = enumProp->GetEnum();
    else if (auto* byteProp = CastField<FByteProperty>(prop)) enumObj = byteProp->GetEnum();
    if (!enumObj) return false;
    for (const auto& pair : enumObj->GetEnumNames()) {
        auto nameStr = ToLowerAscii(RC::to_string(pair.Key.ToString()));
        if (const auto sep = nameStr.rfind("::"); sep != std::string::npos) {
            nameStr = nameStr.substr(sep + 2);
        }
        if (nameStr != wanted) continue;
        if (auto* enumProp = CastField<FEnumProperty>(prop)) {
            if (auto* numProp = enumProp->GetUnderlyingProperty()) {
                numProp->SetIntPropertyValue(prop->ContainerPtrToValuePtr<void>(container), static_cast<int64_t>(pair.Value));
                return true;
            }
        } else if (auto* byteProp = CastField<FByteProperty>(prop)) {
            byteProp->SetPropertyValue(prop->ContainerPtrToValuePtr<void>(container), static_cast<uint8_t>(pair.Value));
            return true;
        }
    }
    return false;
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
    std::string matched;
    UECustom::FScriptArrayHelper helper(tagsArr->ContainerPtrToValuePtr<void>(containerPtr), tagsArr);
    helper.ForEachElement([&](void* elem) {
        if (!matched.empty() || !elem) return;
        const FName fn = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem));
        if (fn == NAME_None) return;
        const auto tag = RC::to_string(fn.ToString());
        if (IsGameplayTagRegisteredUnder(host, tag, "Location.Region")) matched = tag;
    });
    return matched;
}

void RemoveTagFromGameplayTagContainer(UObject* owner, FStructProperty* containerProp, const std::string& tagName) {
    if (!owner || !containerProp || !containerProp->GetStruct() || tagName.empty()) return;
    void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(owner);
    if (!containerPtr) return;
    auto* tagsArr = CastField<FArrayProperty>(FindProp(containerProp->GetStruct().Get(), TEXT("GameplayTags")));
    if (!tagsArr) return;
    auto* innerStructProp = CastField<FStructProperty>(tagsArr->GetInner());
    if (!innerStructProp || !innerStructProp->GetStruct()) return;
    auto* nameProp = CastField<FNameProperty>(FindProp(innerStructProp->GetStruct().Get(), TEXT("TagName")));
    if (!nameProp) return;
    const FName wanted(RC::to_generic_string(tagName), FNAME_Find);
    if (wanted == NAME_None) return;
    std::vector<FName> kept;
    bool removed = false;
    UECustom::FScriptArrayHelper helper(tagsArr->ContainerPtrToValuePtr<void>(containerPtr), tagsArr);
    helper.ForEachElement([&](void* elem) {
        if (!elem) return;
        const FName cur = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem));
        if (cur == wanted) removed = true;
        else kept.push_back(cur);
    });
    if (!removed) return;
    helper.Empty();
    for (const FName& tag : kept) {
        UECustom::FManagedValue newElem;
        helper.InitializeValue(newElem);
        nameProp->SetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(newElem.GetData()), tag);
        helper.Add(newElem);
    }
}

int64_t ScoreDynamicWeatherProfile(UObject* profile, const std::string& wantedLower, int64_t baseScore, int64_t scale) {
    if (!IsLiveObject(profile) || wantedLower.empty()) return 0;
    auto* entriesProp = CastField<FArrayProperty>(FindProp(profile->GetClassPrivate(), TEXT("WeatherEntries")));
    if (!entriesProp) return 0;
    auto* elemStruct = CastField<FStructProperty>(entriesProp->GetInner());
    if (!elemStruct || !elemStruct->GetStruct()) return 0;
    auto* provideProp = FindProp(elemStruct->GetStruct().Get(), TEXT("WeatherToProvide"));
    auto* weightProp = CastField<FNumericProperty>(FindProp(elemStruct->GetStruct().Get(), TEXT("WeightedProbability")));
    if (!provideProp) return 0;
    int64_t matchWeight = 0;
    int64_t totalWeight = 0;
    UECustom::FScriptArrayHelper helper(entriesProp->ContainerPtrToValuePtr<void>(profile), entriesProp);
    helper.ForEachElement([&](void* elem) {
        if (!elem) return;
        const int64_t weight = weightProp
            ? std::max<int64_t>(1, weightProp->GetSignedIntPropertyValue(weightProp->ContainerPtrToValuePtr<void>(elem)))
            : 1;
        totalWeight += weight;
        if (ReadEnumBareName(elem, provideProp) == wantedLower) matchWeight += weight;
    });
    if (matchWeight <= 0 || totalWeight <= 0) return 0;
    return baseScore + (matchWeight * scale) / totalWeight;
}

int64_t ScoreWeatherEntryForType(UObject* w, const std::string& wantedLower) {
    if (!IsLiveObject(w) || wantedLower.empty()) return 0;
    // Dynamic entries are scored strictly from their authored WeatherProfile / AlternativeWeatherProfile
    // simulation tables — never from transient current WeatherType state.
    if (FindProp(w->GetClassPrivate(), TEXT("WeatherProfile")) != nullptr) {
        if (auto* profile = GetObjectProp(w, TEXT("WeatherProfile")); IsLiveObject(profile)) {
            if (const int64_t primaryScore = ScoreDynamicWeatherProfile(profile, wantedLower, 10000, 10000); primaryScore > 0) {
                return primaryScore;
            }
        }
        double altChance = 0.0;
        if (auto* chanceProp = CastField<FNumericProperty>(FindProp(w->GetClassPrivate(), TEXT("DailyChanceOfUsingAlternativeProfile")))) {
            altChance = chanceProp->GetFloatingPointPropertyValue(chanceProp->ContainerPtrToValuePtr<void>(w));
        }
        if (altChance > 0.0) {
            if (auto* altProfile = GetObjectProp(w, TEXT("AlternativeWeatherProfile")); IsLiveObject(altProfile)) {
                return ScoreDynamicWeatherProfile(altProfile, wantedLower, 1000, 1000);
            }
        }
        return 0;
    }
    // Static entries have a fixed authored WeatherType.
    if (auto* typeProp = FindProp(w->GetClassPrivate(), TEXT("WeatherType"))) {
        if (ReadEnumBareName(w, typeProp) == wantedLower) return 100000;
    }
    return 0;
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
        const auto wantedLower = ToLowerAscii(wantedRaw);
        UObject* best = nullptr;
        int64_t bestScore = 0;
        for (auto* w : weatherEntries) {
            const int64_t s = ScoreWeatherEntryForType(w, wantedLower);
            if (s > bestScore) {
                bestScore = s;
                best = w;
            }
        }
        return best;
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

std::string ResolveNativeRegionTag(
    const RuneSchemaHostApi* host,
    UWorld* world,
    const std::string& effectiveTag,
    const std::string& weatherTag,
    const std::string& weatherProfile,
    const std::string& weatherType,
    const std::string& fallbackWeatherTag,
    const std::string& weatherProfileAsset)
{
    if (!effectiveTag.empty() && IsGameplayTagRegisteredUnder(host, effectiveTag, "Location.Region"))
        return effectiveTag;
    // An explicit static forecast must keep its own exact tag, even when runtime
    // tag registration is unavailable. A matching dynamic provider can change at
    // any moment. MapRegionTag and RegionTags both store the same FName.
    const bool exactStatic = !weatherType.empty() && weatherTag.empty() &&
        fallbackWeatherTag.empty() && weatherProfileAsset.empty() &&
        ToLowerAscii(MapWeatherProfileToEnumName(weatherProfile)) == ToLowerAscii(weatherType);
    if (exactStatic && effectiveTag.starts_with("Location.Region.") &&
        effectiveTag.size() > sizeof("Location.Region.") - 1)
        return effectiveTag;
    // A region with its own cooked UDynamicWeatherProfile keeps its own tag so EnrollWeatherTags
    // can construct a dedicated UDynamicRegionalWeather and match RegionTags by exact FName.
    if (!effectiveTag.empty() && !weatherProfileAsset.empty())
        return effectiveTag;
    if (!weatherTag.empty() && IsGameplayTagRegisteredUnder(host, weatherTag, "Location.Region"))
        return weatherTag;
    if (!fallbackWeatherTag.empty() && IsGameplayTagRegisteredUnder(host, fallbackWeatherTag, "Location.Region"))
        return fallbackWeatherTag;
    // If a specific weather profile/type was requested (e.g. "storm" -> Stormtouched Highlands),
    // borrow that matching weather entry's registered vanilla Location.Region.* tag.
    if (world && (!weatherType.empty() || (!weatherProfile.empty() && weatherProfile != "dynamic"))) {
        if (auto* weatherActorClass = ResolveClassByPathOrName(host, RegionWeatherActorClassPath, TEXT("RegionSpecificGlobalWeatherActor"))) {
            auto* weathersProp = CastField<FArrayProperty>(FindProp(weatherActorClass, TEXT("Weathers")));
            auto* elemObjProp = weathersProp ? CastField<FObjectPropertyBase>(weathersProp->GetInner()) : nullptr;
            if (weathersProp && elemObjProp) {
                for (auto* actor : HostGetObjectsOfClass(host, weatherActorClass)) {
                    if (!IsLiveObject(actor) || !InWorld(actor, world)) continue;
                    std::vector<UObject*> entries;
                    UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(actor), weathersProp);
                    helper.ForEachElement([&](void* elem) {
                        if (!elem || elemObjProp->GetElementSize() != sizeof(UObject*)) return;
                        if (auto* obj = *static_cast<UObject**>(elem); IsLiveObject(obj)) entries.push_back(obj);
                    });
                    if (auto* match = FindMatchingWeatherEntry(entries, weatherTag, weatherProfile, weatherType, fallbackWeatherTag)) {
                        if (auto* tagsProp = CastField<FStructProperty>(FindProp(match->GetClassPrivate(), TEXT("RegionTags")))) {
                            const auto tag = FirstRegisteredRegionTagInContainer(host, match, tagsProp);
                            if (!tag.empty()) return tag;
                        }
                    }
                }
            }
        }
    }
    // No registered tag or matching weather entry found: leave MapRegionTag empty so the world's
    // neutral default weather applies rather than borrowing an unrelated vanilla biome.
    return {};
}

UObject* LoadAssetObjectSafe(const RuneSchemaHostApi* host, const std::string& objectPath) {
    if (objectPath.empty()) return nullptr;
    const auto wide = RC::to_generic_string(objectPath);
    if (auto* existing = HostFindObject(host, wide.c_str()); IsLiveObject(existing)) return existing;
    auto* ksl = HostFindObject(host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    if (!ksl) return nullptr;
    try {
        FnCall load(host, ksl, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
        load.SoftObject(TEXT("Asset"), wide.c_str()).Invoke();
        if (auto* obj = load.RetObj(); IsLiveObject(obj)) return obj;
    } catch (...) {}
    return HostFindObject(host, wide.c_str());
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

bool IsLocalPlayerStillLoading(const RuneSchemaHostApi* host, UWorld* world, std::optional<FVector>& spawn) {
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
            if (auto* pawn = GetObjectProp(pc, TEXT("Pawn")); IsLiveObject(pawn) && InWorld(pawn,world)) {
                try {
                    FnCall location(host,pawn,TEXT("/Script/Engine.Actor:K2_GetActorLocation"));
                    location.Invoke();
                    spawn = location.RetVector();
                } catch (...) {}
            }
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

// Returns false only when the local player's pawn explicitly exposes bWorldLoadedAroundCharacter == false,
// indicating initial mainland World Partition / building-cell streaming is still finishing.
bool IsMainlandWorldLoadedAroundLocalPawn(const RuneSchemaHostApi* host, UWorld* world) {
    if (!IsLiveObject(world)) return true;
    auto* pcClass = ResolveClassByPathOrName(host, TEXT("/Script/Dominion.DominionPlayerController"), TEXT("DominionPlayerController"));
    if (!pcClass) return true;
    for (auto* pc : HostGetObjectsOfClass(host, pcClass)) {
        if (!IsLiveObject(pc) || !InWorld(pc, world)) continue;
        try {
            FnCall localCall(host, pc, TEXT("/Script/Engine.Controller:IsLocalController"));
            localCall.Invoke();
            if (!localCall.RetBool()) continue;
            auto* pawn = GetObjectProp(pc, TEXT("Pawn"));
            if (!IsLiveObject(pawn) || !InWorld(pawn, world)) return false;
            auto* cls = pawn->GetClassPrivate();
            if (!cls) return true;
            auto* prop = CastField<FBoolProperty>(cls->GetPropertyByNameInChain(TEXT("bWorldLoadedAroundCharacter")));
            if (!prop) return true;
            return prop->GetPropertyValueInContainer(pawn);
        } catch (...) {
            return true;
        }
    }
    return true;
}

std::vector<FVector> CollectLivePlayerPositions(const RuneSchemaHostApi* host, UWorld* world, const std::optional<FVector>& localSpawn) {
    std::vector<FVector> positions;
    if (localSpawn) positions.push_back(*localSpawn);
    auto* charClass = ResolveClassByPathOrName(host, TEXT("/Script/Dominion.DominionPlayerCharacter"), TEXT("DominionPlayerCharacter"));
    if (!charClass) return positions;
    for (auto* pawn : HostGetObjectsOfClass(host, charClass)) {
        if (!IsLiveObject(pawn) || !InWorld(pawn, world)) continue;
        try {
            FnCall location(host, pawn, TEXT("/Script/Engine.Actor:K2_GetActorLocation"));
            location.Invoke();
            const auto pos = location.RetVector();
            const bool duplicate = std::any_of(positions.begin(), positions.end(), [&](const FVector& existing) {
                return std::abs(existing.X() - pos.X()) <= 50.0 &&
                       std::abs(existing.Y() - pos.Y()) <= 50.0 &&
                       std::abs(existing.Z() - pos.Z()) <= 50.0;
            });
            if (!duplicate) positions.push_back(pos);
        } catch (...) {}
    }
    return positions;
}

int RequestedDiscoveryId(const PS::MapAreas::Area& area) {
    if (area.RegionId && *area.RegionId != 0) return *area.RegionId;
    if (area.JournalRegionId && *area.JournalRegionId != 0) {
        if (*area.JournalRegionId >= Discovery::Bits) return -1;
        return static_cast<int>(*area.JournalRegionId);
    }
    return 0;
}

bool HasZeroParams(UFunction* fn) noexcept {
    if (!fn) return false;
    for (FProperty* prop : fn->ForEachProperty()) {
        if (prop && prop->HasAnyPropertyFlags(CPF_Parm)) return false;
    }
    return true;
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

bool RegionBridgeRuntime::FetchRegisteredAreas(uint64_t& revisionOut, std::vector<PS::MapAreas::Area>& areasOut, bool* parsedAll) const {
    if (parsedAll) *parsedAll=false;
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
            // A partial snapshot can still drive ordinary mounting. Never report
            // every landing ready after silently skipping a malformed row.
            if (parsedAll) *parsedAll=areasOut.size()==doc["Areas"].size();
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
    if (m_hooksInstalled && m_loadMapCompleted && IsInGameThreadRaw()) {
        EnsureProcessEventHook();
    }
}

PS::MapProjection::Json RegionBridgeRuntime::OriginalAtlasProjection(std::string_view world) const {
    const std::lock_guard lock(m_atlasMutex);
    if (world == m_originalAtlasWorld && m_originalAtlas.Valid()) return m_originalAtlas.ToJson();
    return PS::MapProjection::Json::object();
}

void RegionBridgeRuntime::ResetWorldState() noexcept {
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    BoolFlagScope spawnScope(m_spawningInternalActor);
    ClearWatches();
    m_earlySources.clear();
    DestroyCoordinator(nullptr);
    DestroyMapLayers(nullptr);
    DestroySpawnedRegions(nullptr);
    m_mountedWorld.Reset();
    m_mountedRequests.clear();
    m_mountedQueued.clear();
    m_reportedVisible.clear();
    m_sanitizedSpudLevels.clear();
    m_streamHandles.clear();
    m_hasPendingStreams.store(false, std::memory_order_release);
    m_syncTimerFireAt = {};
    m_discoveryWarnings.clear();
    m_adoptedNativeRegions.clear();
    m_mountedTags.clear();
    m_entryProbeWorld.Reset();
    m_entryProbe.reset();
    m_entryProbeRevision = 0;
    m_syncedWorld.Reset();
    m_syncedRevision = 0;
    m_admission.Invalidate(); // retain the launch deadline and terminal state across world resets
    m_farBuildCells.clear();
    m_loadMapCompleted = false;
    m_syncTimerArmed = false;
    m_syncRetry = {};
    m_syncTimerExpiresAt = {};
    m_nextSyncArmAttemptAt = {};
    m_localPlayerReadyAt = {};
    m_oneShotResyncPending.store(false, std::memory_order_release);
    UnregisterProcessEventHook();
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
    m_timerPrewarmWorld.Reset();
    m_timerPrewarmObjects.clear();
    m_timerPrewarmFunctions.clear();
    m_timerPoolPrewarmedForWorld = false;
    m_syncTimerArmed = false;
    m_syncTimerExpiresAt = {};
}

size_t RegionBridgeRuntime::PrewarmTimerPoolHeadroom(UWorld* world, size_t minFreeSlots) {
    if (!IsInGameThreadRaw() || !IsLiveObject(world) || !IsGameplayWorld(world) || minFreeSlots == 0) return 0;
    BoolFlagScope dispatchGuard(m_inInternalDispatch);
    AActor* coord = EnsureCoordinator(world);
    if (!IsLiveObject(coord)) return 0;
    auto* ksl = HostFindObject(m_host, TEXT("/Script/Engine.Default__KismetSystemLibrary"));
    auto* setTimerFn = CachedNativeFunction(m_host, TEXT("/Script/Engine.KismetSystemLibrary:K2_SetTimer"));
    auto* clearTimerFn = CachedNativeFunction(m_host, TEXT("/Script/Engine.KismetSystemLibrary:K2_ClearAndInvalidateTimerHandle"));
    auto* compClass = ResolveClassByPathOrName(m_host, TEXT("/Script/Engine.ActorComponent"), TEXT("ActorComponent"));
    if (!ksl || !setTimerFn || !clearTimerFn || !compClass) return 0;

    if (ResolveWeak(m_timerPrewarmWorld) != world) {
        m_timerPrewarmWorld = MakeWeak(world);
        m_timerPrewarmObjects.clear();
        m_timerPrewarmFunctions.clear();
        m_timerPoolPrewarmedForWorld = false;
    }

    std::vector<UObject*> liveObjects;
    std::vector<WeakRef> keptRefs;
    keptRefs.reserve(m_timerPrewarmObjects.size());
    liveObjects.reserve(m_timerPrewarmObjects.size());
    for (const auto& ref : m_timerPrewarmObjects) {
        if (auto* obj = ResolveWeak(ref); IsLiveObject(obj) && InWorld(obj, world)) {
            keptRefs.push_back(ref);
            liveObjects.push_back(obj);
        }
    }
    m_timerPrewarmObjects = std::move(keptRefs);

    auto spawnPrewarmObject = [&]() -> UObject* {
        BoolFlagScope spawnScope(m_spawningInternalActor);
        try {
            FStaticConstructObjectParameters params(compClass, coord);
            params.SetFlags = RF_Transient;
            auto* obj = UObjectGlobals::StaticConstructObject<UObject*>(params);
            if (!IsLiveObject(obj)) return nullptr;
            if (const auto weak = MakeWeak(obj); !weak.Empty()) {
                m_timerPrewarmObjects.push_back(weak);
                liveObjects.push_back(obj);
                return obj;
            }
        } catch (...) {}
        return nullptr;
    };

    auto armOne = [&](UObject* obj, const wchar_t* fnName) -> uint64_t {
        try {
            FnCall setTimer(ksl, setTimerFn);
            setTimer.Obj(TEXT("Object"), obj)
                    .Str(TEXT("FunctionName"), fnName)
                    .Float(TEXT("Time"), Streaming::TimerPoolPrewarmDelaySeconds)
                    .Bool(TEXT("bLooping"), false);
            if (setTimer.TryParam(TEXT("bMaxOncePerFrame"))) {
                setTimer.Bool(TEXT("bMaxOncePerFrame"), false);
            }
            setTimer.Invoke();
            return setTimer.RetTimerHandle();
        } catch (...) {
            return 0;
        }
    };

    auto clearOne = [&](uint64_t handle) {
        if (handle == 0) return;
        try {
            FnCall clear(ksl, clearTimerFn);
            clear.Obj(TEXT("WorldContextObject"), world)
                 .TimerHandle(TEXT("Handle"), handle)
                 .Invoke();
        } catch (...) {}
    };

    if (liveObjects.empty() && !spawnPrewarmObject()) return 0;

    if (m_timerPrewarmFunctions.empty()) {
        // Probe safe zero-parameter UActorComponent UFunctions on a single transient
        // unregistered component so we only use functions accepted by K2_SetTimer in this build.
        static constexpr const wchar_t* Candidates[] = {
            TEXT("Deactivate"),
            TEXT("ToggleActive"),
            TEXT("OnRep_IsActive"),
            TEXT("ReceiveBeginPlay"),
        };
        UObject* probeObj = liveObjects.front();
        for (const wchar_t* candidate : Candidates) {
            auto* fn = probeObj->GetFunctionByNameInChain(candidate);
            if (!HasZeroParams(fn)) continue;
            if (const uint64_t probeHandle = armOne(probeObj, candidate); probeHandle != 0) {
                clearOne(probeHandle);
                m_timerPrewarmFunctions.emplace_back(candidate);
            }
        }
    }
    if (m_timerPrewarmFunctions.empty()) return 0;

    const size_t neededObjects = Streaming::TimerPoolObjectCount(minFreeSlots, m_timerPrewarmFunctions.size());
    liveObjects.reserve(neededObjects);
    m_timerPrewarmObjects.reserve(neededObjects);
    while (liveObjects.size() < neededObjects) {
        if (!spawnPrewarmObject()) break;
    }
    if (liveObjects.empty()) return 0;

    // Hold all dummy timers simultaneously so FTimerManager::Timers (TSparseArray) grows to
    // >= live + minFreeSlots outside TFunction execution, then clear every handle unconditionally.
    std::vector<uint64_t> handles;
    handles.reserve(minFreeSlots);
    struct HandleCleaner {
        decltype(clearOne)& Clear;
        std::vector<uint64_t>& Handles;
        ~HandleCleaner() {
            for (uint64_t h : Handles) Clear(h);
        }
    } cleaner{clearOne, handles};

    for (UObject* obj : liveObjects) {
        for (const auto& fnName : m_timerPrewarmFunctions) {
            if (handles.size() >= minFreeSlots) break;
            if (const uint64_t h = armOne(obj, fnName.c_str()); h != 0) {
                handles.push_back(h);
            }
        }
        if (handles.size() >= minFreeSlots) break;
    }

    const size_t warmed = handles.size();
    if (warmed > 0) {
        m_timerPoolPrewarmedForWorld = true;
        LogVerbose(std::format("Pre-warmed {} FTimerManager headroom slot(s) using {} transient component(s) x {} function(s).",
            warmed, liveObjects.size(), m_timerPrewarmFunctions.size()));
    }
    return warmed;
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
    const float effectiveDelay = std::max(0.05f, delaySeconds);
    const auto desiredFireAt = now + std::chrono::milliseconds(static_cast<int>(effectiveDelay * 1000.0f));
    if (m_syncTimerArmed && now <= m_syncTimerExpiresAt &&
        desiredFireAt + std::chrono::milliseconds(50) >= m_syncTimerFireAt) {
        if (auto* coord = static_cast<AActor*>(ResolveWeak(m_coordinatorActor));
            IsLiveObject(coord) && (!IsLiveObject(world) || InWorld(coord, world))) {
            return;
        }
    }
    m_syncTimerArmed = false;
    if (ArmCoordinatorTimer(world, TEXT("RS_OnSyncTimer"), effectiveDelay)) {
        m_syncTimerArmed = true;
        m_syncTimerFireAt = desiredFireAt;
        m_syncTimerExpiresAt = desiredFireAt + std::chrono::milliseconds(2000);
        EnsureProcessEventHook();
    }
}

bool RegionBridgeRuntime::NeedsProcessEventHook() const noexcept {
    return m_hasWatches.load(std::memory_order_acquire)
        || m_hasPendingStreams.load(std::memory_order_acquire)
        || m_hasCanvasLayers.load(std::memory_order_relaxed)
        || m_syncTimerArmed
        || m_admission.active
        || (m_loadMapCompleted && m_oneShotResyncPending.load(std::memory_order_relaxed));
}

void RegionBridgeRuntime::UnregisterProcessEventHook() noexcept {
    m_processEventActive.store(false, std::memory_order_release);
    if (m_processEventId != Hook::ERROR_ID && !m_inCoordinatorCallback) {
        try { Hook::UnregisterCallback(m_processEventId); } catch (...) {}
        m_processEventId = Hook::ERROR_ID;
    }
}

void RegionBridgeRuntime::EnsureProcessEventHook() {
    if (!m_hooksInstalled) return;
    if (m_processEventId != Hook::ERROR_ID) {
        m_processEventActive.store(true, std::memory_order_release);
        return;
    }
    m_processEventActive.store(true, std::memory_order_release);
    Hook::FCallbackOptions eventOpts{};
    eventOpts.OwnerModName = TEXT("RuneSchema.RegionBridge");
    eventOpts.HookName = TEXT("RegionBridgeEvents");
    m_processEventId = Hook::RegisterProcessEventPostCallback(
        [this](Hook::TCallbackIterationData<void>&, UObject* object, UFunction* function, void* args) {
            if (!m_processEventActive.load(std::memory_order_relaxed)) return;
            if (!object || !function) return;
            if (m_inInternalDispatch || m_spawningInternalActor || m_inCoordinatorCallback) return;

            if (m_hasWatches.load(std::memory_order_acquire) ||
                m_hasPendingStreams.load(std::memory_order_acquire) ||
                (m_loadMapCompleted && m_oneShotResyncPending.load(std::memory_order_relaxed))) {
                try { HandleDemand(object,function,args); }
                catch (const std::exception& e) { LogWarn(std::format("Region demand event failed: {}",e.what())); }
            }
            if (m_hasCanvasLayers.load(std::memory_order_relaxed)) {
                static const FName tick(TEXT("Tick"),FNAME_Add);
                static const FName mapClass(TEXT("WBP_DominionMinimap_C"),FNAME_Add);
                if(function->GetFName()==tick && object->GetClassPrivate()->GetFName()==mapClass && IsInGameThreadRaw()){
                    BoolFlagScope dispatchGuard(m_inInternalDispatch);
                    UpdateCanvas(object);
                    return;
                }
            }
            if (auto* coord = ResolveWeak(m_coordinatorActor); coord && object == coord) {
                HandleCoordinatorCallback(function->GetFName());
                if (!NeedsProcessEventHook()) {
                    m_processEventActive.store(false, std::memory_order_release);
                }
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
            if (!NeedsProcessEventHook()) {
                m_processEventActive.store(false, std::memory_order_release);
            }
        },
        eventOpts);
    if (m_processEventId == Hook::ERROR_ID) {
        m_processEventActive.store(false, std::memory_order_release);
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
                if (auto* w = FindActiveGameplayWorld(m_host); IsLiveObject(w)) {
                    m_loadMapCompleted = true;
                    m_oneShotResyncPending.store(true, std::memory_order_release);
                    EnsureProcessEventHook();
                    ArmSyncTimer(w, 0.05f);
                } else {
                    m_loadMapCompleted = false;
                    m_oneShotResyncPending.store(false, std::memory_order_release);
                    UnregisterProcessEventHook();
                }
            },
            loadMapOpts);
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
        m_syncTimerFireAt = {};
        // Consume only this notification. A registry change during the pass stays queued.
        if (!m_oneShotResyncPending.exchange(false,std::memory_order_acq_rel)) {
            ProbeAdmission(world);
            return true;
        }
        if (m_admission.active) m_admission.Invalidate();
        try {
            SyncMountedRegions();
        } catch (const std::exception& error) {
            LogWarn(std::format("Region mount sync error: {}", error.what()));
            RetrySync(world,false);
        }
        return true;
    }

    if (fnName == levelLoadedName || fnName == levelShownName) {
        if (IsLiveObject(world)) {
            if (fnName == levelShownName) PrewarmTimerPoolHeadroom(world);
            // Loaded and shown may arrive before the registry is ready. Coalesce
            // them into the ordinary, bounded sync with a fresh area snapshot.
            RequestResync();
            ArmSyncTimer(world,0.05f);
        }
        return true;
    }

    return false;
}

void RegionBridgeRuntime::ClearWatches() noexcept {
    m_hasWatches.store(false, std::memory_order_release);
    for (auto& [key, watch] : m_watches) {
        try { DestroyActorSafe(m_host, static_cast<AActor*>(ResolveWeak(watch.volume))); } catch (...) {}
    }
    m_watches.clear();
}

bool RegionBridgeRuntime::WatchApproach(UWorld* world, const std::string& key, Streaming::Window w) {
    if (const auto it=m_watches.find(key); it!=m_watches.end()) {
        if (it->second.window==w && InWorld(ResolveWeak(it->second.volume),world))
            return !it->second.requested;
        return false; // Changed layout or expired trigger. Prefer loading the terrain.
    }
    BoolFlagScope spawning(m_spawningInternalActor);
    AActor* volume=nullptr;
    try {
        auto* type=LoadClassBlockingSafe(m_host, RegionBridgeVolumeClassPath);
        if (!type) throw std::runtime_error("missing cooked approach trigger");
        volume=SpawnActorSafe(m_host,world,type,FVector(w.x,w.y,0),FRotator{},[](AActor* a) {
            a->SetFlags(RF_Transient);
            SetBoolProp(a,TEXT("bSkipSpudStore"),true);
        });
        auto* box=GetObjectProp(volume,TEXT("RootComponent"));
        if (!IsLiveObject(box) || !volume->GetFunctionByNameInChain(TEXT("RS_OnRegionEntered")))
            throw std::runtime_error("incomplete approach trigger");
        auto* overlaps=CastField<FBoolProperty>(FindProp(box->GetClassPrivate(),TEXT("bGenerateOverlapEvents")));
        if (!overlaps || !overlaps->GetPropertyValueInContainer(box))
            throw std::runtime_error("approach overlaps unavailable");
        FnCall(m_host,box,TEXT("/Script/Engine.BoxComponent:SetBoxExtent"))
            .Vector(TEXT("InBoxExtent"),FVector(w.halfX,w.halfY,200000.0))
            .Bool(TEXT("bUpdateOverlaps"),true).Invoke();
        FnCall extent(m_host,box,TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
        extent.Invoke();
        const auto v=extent.RetVector();
        if (!(v.X()+1>=w.halfX && v.Y()+1>=w.halfY && v.Z()>=199999))
            throw std::runtime_error("approach extent unavailable");
        const auto weak=MakeWeak(volume);
        if (weak.Empty()) throw std::runtime_error("invalid approach trigger");
        m_watches.emplace(key,Watch{weak,w});
        m_hasWatches.store(true,std::memory_order_release);
        LogVerbose(std::format("Deferred distant terrain '{}' until approach or travel.",key));
        return true;
    } catch (const std::exception& e) {
        try { DestroyActorSafe(m_host,volume); } catch (...) {}
        LogWarn(std::format("Loading '{}' immediately because its approach trigger failed: {}",key,e.what()));
        return false;
    }
}

void RegionBridgeRuntime::PrioritizePendingStreams(UWorld* world) {
    if (!IsLiveObject(world) || ResolveWeak(m_mountedWorld) != world) return;
    size_t boosted = 0;
    for (const auto& [pkg, ref] : m_streamHandles) {
        if (m_reportedVisible.contains(pkg)) continue;
        auto* existing = ResolveWeak(ref);
        if (!IsLiveObject(existing)) continue;
        try {
            FnCall(m_host, existing, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 100).Invoke();
            ++boosted;
        } catch (...) {}
    }
    if (boosted > 0) {
        LogVerbose(std::format("Elevated {} pending far-region stream(s) to high priority (100).", boosted));
    }
}

void RegionBridgeRuntime::HandleDemand(UObject* object, UFunction* fn, void* args) {
    static const FName entered(TEXT("RS_OnRegionEntered"),FNAME_Add);
    static const FName overlap(TEXT("ReceiveActorBeginOverlap"),FNAME_Add);
    static const FName enabled(TEXT("EnableStreamingSource"),FNAME_Add);
    // Native Astral Gate / Portal / Lodestone / Teleportation events: wake deferred
    // distant regions and elevate any in-flight background streams immediately.
    static const FName tryUsePortal(TEXT("TryUsePortal"),FNAME_Add);
    static const FName openPortal(TEXT("OpenPortal"),FNAME_Add);
    static const FName interactTeleport(TEXT("OnInteractTeleportationObject"),FNAME_Add);
    static const FName lodestoneClicked(TEXT("HandleLodestoneIconClicked"),FNAME_Add);
    static const FName serverTryTeleport(TEXT("Server_TryTeleport"),FNAME_Add);
    static const FName serverTeleport(TEXT("Server_Teleport"),FNAME_Add);
    static const FName teleportWithParams(TEXT("TeleportWithParams"),FNAME_Add);
    static const FName teleportNamed(TEXT("TeleportToNamedLocation"),FNAME_Add);
    static const FName loadingTeleport(TEXT("Client_NotifyTeleportWithLoadingScreenBegin"),FNAME_Add);
    const auto name=fn->GetFName();
    const bool isNativeTeleport = (name==tryUsePortal || name==openPortal || name==interactTeleport
        || name==lodestoneClicked || name==serverTryTeleport || name==serverTeleport
        || name==teleportWithParams || name==teleportNamed || name==loadingTeleport);
    if ((name!=entered && name!=overlap && name!=enabled && !isNativeTeleport) || !IsInGameThreadRaw()) return;
    BoolFlagScope guard(m_inInternalDispatch);
    auto* world=static_cast<UWorld*>(ResolveWeak(m_syncedWorld));
    bool changed=false;
    if (isNativeTeleport) {
        if (IsLiveObject(world)) {
            for (auto& [key, watch] : m_watches) {
                if (!watch.requested) {
                    watch.requested=true;
                    changed=true;
                }
            }
            PrioritizePendingStreams(world);
        }
    } else if (name!=enabled) {
        if (m_watches.empty() || !InWorld(object,world)) return;
        for (auto& [key, watch] : m_watches) {
            if (watch.requested || ResolveWeak(watch.volume)!=object) continue;
            auto* prop=CastField<FObjectPropertyBase>(FindProp(fn,name==entered ? TEXT("OverlappingActor") : TEXT("OtherActor")));
            auto* actor=prop && prop->HasAnyPropertyFlags(CPF_Parm) ? ReadObjPtr(prop,args) : nullptr;
            auto* player=ResolveClassByPathOrName(m_host,TEXT("/Script/Dominion.DominionPlayerCharacter"),TEXT("DominionPlayerCharacter"));
            if (!player || !InWorld(actor,world) || !actor->IsA(player)) return;
            watch.requested=true;
            changed=true;
        }
    } else {
        // Helpy activates its destination anchor before probing for a walkable floor.
        if (fn!=HostFindObject(m_host,TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:EnableStreamingSource"))) return;
        FnCall owner(m_host,object,TEXT("/Script/Engine.ActorComponent:GetOwner"));
        owner.Invoke();
        auto* anchor=owner.RetObj();
        if (!IsLiveObject(anchor) || (world && !InWorld(anchor,world))) return;
        FnCall location(m_host,anchor,TEXT("/Script/Engine.Actor:K2_GetActorLocation"));
        location.Invoke();
        const auto p=location.RetVector();
        if (!world) {
            // Travel can start between LoadMap and registration. Keep only live,
            // same-world destinations for the initial pass, never an old world.
            if (m_earlySources.size()==8) m_earlySources.erase(m_earlySources.begin());
            m_earlySources.push_back({MakeWeak(anchor),p.X(),p.Y()});
            return;
        }
        for (auto& [key, watch] : m_watches) {
            if (!watch.requested && watch.window.Near(p.X(),p.Y())) {
                watch.requested=true;
                changed=true;
            }
        }
        if (m_hasPendingStreams.load(std::memory_order_acquire)) {
            PrioritizePendingStreams(world);
        }
    }
    if (changed) {
        // Leave the overlap/streaming callback before spawning or destroying actors.
        LogVerbose(isNativeTeleport ? "Region load requested by native portal/teleport."
            : (name!=enabled ? "Region load requested by approach." : "Region load requested by travel anchor."));
        RequestResync();
        ArmSyncTimer(world,0.05f);
    }
}

// Dedicated startup diagnostics use the existing coordinator timer. Only the
// opt-in launcher's event can notify a transport controller.
void RegionBridgeRuntime::StageAdmission(UWorld* world,
    const std::vector<PS::MapAreas::Area>& areas, bool complete) {
    auto& gate=m_admission;
    if (gate.configured && !gate.active) return;
    if (!gate.configured) {
        wchar_t token[33]{};
        const bool external=GetEnvironmentVariableW(L"RUNESCHEMA_ISLES_GATE",token,33)==32 &&
                            AdmissionGate::ValidToken(token);
        if (!external && m_mountedQueued.empty()) return;
        auto* lib=HostFindObject(m_host,TEXT("/Script/Engine.Default__KismetSystemLibrary"));
        FnCall dedicated(m_host,lib,TEXT("/Script/Engine.KismetSystemLibrary:IsDedicatedServer"));
        dedicated.Obj(TEXT("WorldContextObject"),world).Invoke();
        if (!dedicated.RetBool()) { gate.configured=true; return; }
        if (external) gate.eventName=std::wstring(L"Local\\RuneSchema.Isles.")+token;
    }
    const auto path=Discovery::WorldPath(RC::to_string(world->GetPathName()));
    auto plan=Streaming::PlanLandings(areas,path);
    if (!gate.configured) {
        if (gate.eventName.empty() && plan.sites.empty() && plan.error.empty()) return;
        gate.configured=true;
        gate.Begin(AdmissionGate::Clock::now());
    }
    // A different mod alone must never satisfy a legacy Outer Isles launcher.
    if (!gate.eventName.empty() && std::none_of(plan.sites.begin(),plan.sites.end(),[](const auto& site){
        return std::find(site.packages.begin(),site.packages.end(),
            "/game/mods/outerisles/world/l_gladearchipelago")!=site.packages.end();
    }) && plan.error.empty()) plan.error="waiting for launcher terrain";
    if (!complete || !plan.error.empty()) {
        gate.Invalidate();
        if (!plan.error.empty() && gate.reason!=plan.error) {
            LogWarn("[ISLES][WAIT] "+plan.error);
            gate.reason=plan.error;
        }
    } else {
        if (plan.sites!=gate.sites && !plan.sites.empty())
            LogInfo(std::format("[ISLES][CHECKING] Verifying {} registered landings. Native join timing is unchanged.",plan.sites.size()));
        gate.SetSites(std::move(plan.sites));
    }
    ProbeAdmission(world);
}

void RegionBridgeRuntime::ProbeAdmission(UWorld* world) {
    auto& gate=m_admission;
    if (!gate.active || !IsLiveObject(world) || ResolveWeak(m_syncedWorld)!=world) return;
    std::string reason;
    const bool worldReady=!gate.sites.empty() && ResolveWeak(m_mountedWorld)==world;
    std::string_view checking;
    try {
        if (!worldReady) reason="region registration";
        else for (const auto& pkg:gate.sites.at(gate.cursor).packages) {
            checking=pkg;
            const auto it=m_streamHandles.find(pkg);
            auto* stream=it==m_streamHandles.end() ? nullptr : ResolveWeak(it->second);
            if (!m_mountedQueued.contains(pkg) || !IsLiveObject(stream)) {
                reason="missing stream "+pkg;
                break;
            }
            FnCall visible(m_host,stream,TEXT("/Script/Engine.LevelStreaming:IsLevelVisible"));
            visible.Invoke();
            FnCall loaded(m_host,stream,TEXT("/Script/Engine.LevelStreaming:IsLevelLoaded"));
            loaded.Invoke();
            if (!loaded.CheckedBool() || !visible.CheckedBool()) {
                reason="stream not visible "+pkg;
                break;
            }
            checking={};
        }
        if (reason.empty()) {
            auto* lib=HostFindObject(m_host,TEXT("/Script/Engine.Default__KismetSystemLibrary"));
            auto* nav=HostFindObject(m_host,TEXT("/Script/NavigationSystem.Default__NavigationSystemV1"));
            // The world-wide navigation build flag can stay set for unrelated cells.
            // Query this landing directly; a failed projection or route stays pending.
            do {
                const auto& site=gate.sites.at(gate.cursor);
                const auto& p=site.at;
                const FVector landing(p[0],p[1],p[2]);
                auto trace=[&](bool clearance){
                    FnCall f(m_host,lib,clearance ?
                        TEXT("/Script/Engine.KismetSystemLibrary:CapsuleTraceSingleByProfile"):
                        TEXT("/Script/Engine.KismetSystemLibrary:LineTraceSingleByProfile"));
                    f.Obj(TEXT("WorldContextObject"),world).Profile().Vector(TEXT("Start"),landing)
                     .Vector(TEXT("End"),FVector(p[0],p[1],p[2]+(clearance?10.0:-165.0)));
                    if (clearance) f.Float(TEXT("Radius"),36.f).Float(TEXT("HalfHeight"),90.f);
                    f.Invoke();
                    return f.CheckedBool();
                };
                if (!trace(false) || trace(true)) {reason="ground or capsule "+site.key;break;}
                auto project=[&](const FVector& target,FVector& out){
                    FnCall f(m_host,nav,TEXT("/Script/NavigationSystem.NavigationSystemV1:K2_ProjectPointToNavigation"));
                    f.Obj(TEXT("WorldContextObject"),world).Vector(TEXT("Point"),target)
                     .Vector(TEXT("QueryExtent"),FVector(85,85,120)).Invoke();
                    if (!f.CheckedBool()) return false;
                    out=f.Projected();
                    return AdmissionGate::Near({target.X(),target.Y(),target.Z()},{out.X(),out.Y(),out.Z()});
                };
                FVector start{};
                if (!project(FVector(p[0],p[1],p[2]-100.),start)) {reason="nav projection "+site.key;break;}
                bool connected=false;
                for (int i=0;i<4 && !connected;++i) {
                    FVector dest{};
                    if (!project(FVector(p[0]+(i==0?400:i==1?-400:0),
                             p[1]+(i==2?400:i==3?-400:0),start.Z()),dest)) continue;
                    FnCall path(m_host,nav,TEXT("/Script/NavigationSystem.NavigationSystemV1:FindPathToLocationSynchronously"));
                    path.Obj(TEXT("WorldContextObject"),world).Vector(TEXT("PathStart"),start)
                        .Vector(TEXT("PathEnd"),dest).Invoke();
                    auto* route=path.RetObj();
                    if (!IsLiveObject(route)) continue;
                    FnCall valid(m_host,route,TEXT("/Script/NavigationSystem.NavigationPath:IsValid"));
                    FnCall partial(m_host,route,TEXT("/Script/NavigationSystem.NavigationPath:IsPartial"));
                    valid.Invoke();partial.Invoke();
                    connected=valid.CheckedBool() && !partial.CheckedBool();
                }
                if (!connected) reason="local path "+site.key;
            } while(false);
        }
    } catch(const std::exception& e) {
        reason=std::string("probe error ")+(worldReady ? gate.sites.at(gate.cursor).key+" " : "")+e.what();
    }
    if (!checking.empty()) gate.StreamLost(std::string(checking));
    if (m_oneShotResyncPending.load(std::memory_order_acquire)) {
        gate.Invalidate();
        ArmSyncTimer(world,0.05f);
        return;
    }
    const auto now=AdmissionGate::Clock::now();
    const auto action=gate.Step(now,worldReady,reason);
    if (action==AdmissionGate::Action::Wait && gate.cursor==0) {
        const bool confirming=worldReady && gate.Passed()==gate.sites.size();
        const auto progress=worldReady ? gate.Progress() : reason;
        if (progress!=gate.reason && (confirming || now>=gate.nextReport)) {
            gate.reason=progress;
            gate.nextReport=now+std::chrono::seconds(3);
            if (confirming) LogInfo("[ISLES][CHECKING] "+progress+" once. Confirming stability.");
            else LogInfo("[ISLES][WAIT] "+progress);
        }
    }
    switch(action) {
    case AdmissionGate::Action::Wait:
        ArmSyncTimer(world,worldReady ? (gate.sites.size()>32 ? 0.05f : 0.1f) : 1.f);
        if (!m_syncTimerArmed) {
            gate.Invalidate();
            RequestResync();
        }
        break;
    case AdmissionGate::Action::Expired:
        LogWarn("[ISLES][TIMEOUT] Could not confirm all registered landings twice. "+
                (worldReady ? gate.Progress() : reason));
        break;
    case AdmissionGate::Action::Release: {
        if (!gate.eventName.empty() && !gate.Signal())
            LogWarn("[ISLES][SIGNAL FAILED] No startup release sent.");
        else LogInfo("[ISLES][READY] "+gate.Progress()+" twice. Terrain, clearance, navigation and local paths verified.");
        break;
    }
    default:break;
    }
}


void RegionBridgeRuntime::RetrySync(UWorld* world, bool complete) {
    if (const auto delay=m_syncRetry.Next(complete); delay>0) {
        RequestResync();
        ArmSyncTimer(world,delay);
    } else if (!complete) {
        for (auto& [key,watch]:m_watches) watch.requested=false;
        m_earlySources.clear();
        LogWarn("Region registration still incomplete after three retries. Waiting for the next region event.");
        m_syncRetry={};
    }
}

void RegionBridgeRuntime::SyncMountedRegions() {
    auto* world = FindActiveGameplayWorld(m_host);
    if (!IsLiveObject(world)) return; // Menu teardown has no region work.

    // A saved offshore pawn needs its own floor before gameplay can settle.
    // Start only that async load early. Keep weather, artwork, actor adoption
    // and unrelated levels on the ordinary deferred path.
    std::optional<FVector> spawn;
    const bool loading = IsLocalPlayerStillLoading(m_host, world, spawn);
    const auto worldPath = Discovery::WorldPath(RC::to_string(world->GetPathName()));
    const bool initial=ResolveWeak(m_syncedWorld)!=world;
    const auto earlyTarget=[&](const auto& area,const auto& candidates) {
        if (m_earlySources.empty()) return false;
        const auto window=Streaming::DistantWindow(area,candidates);
        return window && std::any_of(m_earlySources.begin(),m_earlySources.end(),[&](const auto& source) {
            return InWorld(ResolveWeak(source.anchor),world) && window->Near(source.x,source.y);
        });
    };
    // Travel may itself be the reason IsPlayerReady is false. Start just the
    // destination floor before waiting for the normal registration pass.
    const auto playerPositions = initial ? CollectLivePlayerPositions(m_host, world, spawn) : std::vector<FVector>{};
    const bool hasEarlyPositions = initial && !playerPositions.empty();
    const bool duringTravel=loading && !initial && std::any_of(m_watches.begin(),m_watches.end(),
        [](const auto& item){return item.second.requested;});
    if (hasEarlyPositions || !m_earlySources.empty() || duringTravel) {
        uint64_t revision = 0;
        std::vector<PS::MapAreas::Area> candidates,nearby;
        if (!FetchRegisteredAreas(revision, candidates)) { RetrySync(world,false); return; }
        const bool sameWorldProbe = ResolveWeak(m_entryProbeWorld) == world && m_entryProbeRevision == revision;
        // An active travel watch can request terrain after the initial spawn list has gone away.
        const bool checkPositions = hasEarlyPositions && (!sameWorldProbe || !m_entryProbe || playerPositions.size() > 1 ||
            std::abs((*m_entryProbe)[0] - playerPositions.front().X()) > 50.0 ||
            std::abs((*m_entryProbe)[1] - playerPositions.front().Y()) > 50.0 ||
            std::abs((*m_entryProbe)[2] - playerPositions.front().Z()) > 50.0);
        // Keep the full snapshot intact while resolving shared terrain, independent of row order.
        for (const auto& area:candidates) {
            if (!PS::CustomEntry::HasTerrain(area) || !PS::MapAreas::SameWorld(area.World,worldPath)) continue;
            const auto it=duringTravel ? m_watches.find(area.Key()) : m_watches.end();
            const bool coversPlayer = checkPositions && std::any_of(playerPositions.begin(), playerPositions.end(),
                [&](const FVector& p) { return PS::CustomEntry::Covers(area,worldPath,{p.X(),p.Y()},p.Z(),candidates); });
            if (earlyTarget(area,candidates) || (it!=m_watches.end() && it->second.requested) || coversPlayer)
                nearby.push_back(area);
        }
        if (!nearby.empty() && !MountPakLevels(world,nearby,true)) { RetrySync(world,false); return; }
        if (!nearby.empty() && WorldHasAuthority(m_host, world)) {
            EnsureFarBuildingCells(world, nearby, playerPositions);
        }
        if (checkPositions && playerPositions.size() == 1) {
            m_entryProbeWorld = MakeWeak(world);
            m_entryProbe = std::array<double,3>{playerPositions.front().X(),playerPositions.front().Y(),playerPositions.front().Z()};
            m_entryProbeRevision = revision;
        }
        m_earlySources.clear();
        if (duringTravel) {
            for (auto& [key,watch]:m_watches) watch.requested=false;
        }
    }
    if (loading) {
        RequestResync();
        ArmSyncTimer(world, 0.1f);
        return;
    }
    if (m_localPlayerReadyAt == std::chrono::steady_clock::time_point{}) {
        m_localPlayerReadyAt = std::chrono::steady_clock::now();
    }
    if (HasLocalPlayer(m_host)) {
        const auto sinceReady = std::chrono::steady_clock::now() - m_localPlayerReadyAt;
        if (sinceReady < std::chrono::milliseconds(1500)) {
            RequestResync();
            ArmSyncTimer(world, 0.2f);
            return;
        }
    }

    uint64_t currentRevision = 0;
    std::vector<PS::MapAreas::Area> areas;
    bool parsedAll=false;
    if (!FetchRegisteredAreas(currentRevision, areas, &parsedAll)) { RetrySync(world,false); return; }

    if (ResolveWeak(m_syncedWorld)!=world) ClearWatches();
    m_syncedWorld = MakeWeak(world);

    // 1. Mount cooked .umap sublevels at normal background priority (0)
    const bool local=HasLocalPlayer(m_host);
    const bool sameMountWorld=ResolveWeak(m_mountedWorld)==world;
    bool solo=false;
    if (local && spawn) {
        // A remote client may never see the server's travel anchor. Match the
        // authority's background loads unless standalone mode is confirmed.
        try {
            auto* ksl=HostFindObject(m_host,TEXT("/Script/Engine.Default__KismetSystemLibrary"));
            FnCall standalone(m_host,ksl,TEXT("/Script/Engine.KismetSystemLibrary:IsStandalone"));
            standalone.Obj(TEXT("WorldContextObject"),world).Invoke();
            solo=standalone.RetBool();
        } catch (...) {}
    }
    // On solo worlds, initial world entry defers distant regions so mainland loading stays fast,
    // then gently pre-mounts them ONE AT A TIME at background priority (0) once the player has
    // settled (~8s) and mainland world streaming around the pawn has completed, so Astral Gates
    // and teleports connect immediately without competing with initial mainland entry.
    const auto readyElapsed = (m_localPlayerReadyAt != std::chrono::steady_clock::time_point{})
        ? (std::chrono::steady_clock::now() - m_localPlayerReadyAt)
        : std::chrono::steady_clock::duration::zero();
    const bool mainlandWorldLoaded = !local
        || readyElapsed >= std::chrono::seconds(30)
        || IsMainlandWorldLoadedAroundLocalPawn(m_host, world);
    const bool settledForBackgroundWarmup = local
        && m_localPlayerReadyAt != std::chrono::steady_clock::time_point{}
        && readyElapsed >= std::chrono::seconds(8)
        && mainlandWorldLoaded;
    bool backgroundStreamInFlight = sameMountWorld && (m_reportedVisible.size() < m_mountedQueued.size());
    bool moreBackgroundAreasDeferred = false;
    std::set<std::string> waiting;
    std::vector<PS::MapAreas::Area> immediate, prioritized;
    for (const auto& area:areas) {
        if (!area.Mainland || !PS::MapAreas::SameWorld(area.World,worldPath)) continue;
        const auto window=Streaming::DistantWindow(area,areas);
        const auto key=area.Key();
        const auto watch=m_watches.find(key);
        const bool requested=watch!=m_watches.end() && watch->second.requested;
        auto pending=[&](const auto& level) {
            return !level.empty() && (!sameMountWorld ||
                !m_mountedQueued.contains(ToLowerAscii(PS::MapAreas::NormalizeMainlandLevelPackage(level))));
        };
        const auto& att=*area.Mainland;
        if (!pending(att.Level) && std::none_of(att.Levels.begin(),att.Levels.end(),
                [&](const auto& entry){ return pending(entry.Level); })) continue;
        const bool wouldWait = spawn && window && Streaming::WaitForVisit(*window,solo,requested,spawn->X(),spawn->Y());
        if (wouldWait && (!settledForBackgroundWarmup || backgroundStreamInFlight) && WatchApproach(world,key,*window)) {
            waiting.insert(key);
            if (settledForBackgroundWarmup && backgroundStreamInFlight) moreBackgroundAreasDeferred = true;
        } else if (requested) {
            prioritized.push_back(area);
        } else {
            immediate.push_back(area);
            if (wouldWait && settledForBackgroundWarmup) backgroundStreamInFlight = true;
        }
    }
    bool mounted=true;
    if (!prioritized.empty()) mounted = MountPakLevels(world, prioritized, true) && mounted;
    if (!immediate.empty() || prioritized.empty()) mounted = MountPakLevels(world, immediate) && mounted;
    std::erase_if(m_watches,[&](const auto& item) {
        if (waiting.contains(item.first) || (!mounted && item.second.requested)) return false;
        try { DestroyActorSafe(m_host,static_cast<AActor*>(ResolveWeak(item.second.volume))); } catch (...) {}
        return true;
    });
    m_hasWatches.store(!m_watches.empty(),std::memory_order_release);
    if (!waiting.empty() && local && m_localPlayerReadyAt != std::chrono::steady_clock::time_point{}) {
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - m_localPlayerReadyAt).count();
        const float waitSec = !mainlandWorldLoaded
            ? 1.0f
            : (moreBackgroundAreasDeferred
                ? 8.0f
                : std::max(0.25f, static_cast<float>(8000 - elapsedMs) / 1000.0f));
        RequestResync();
        ArmSyncTimer(world, waitSec);
    }

    // 2. Collect tag enrollments for all registered areas in this world
    m_mountedTags.clear();
    bool anyFarRegion = false;
    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, worldPath)) continue;
        if (IsFarBounds(area)) anyFarRegion = true;
        if (!area.RegionTag.empty() || !area.RegionBridge.WeatherProfileAsset.empty()) {
            const std::string effectiveTag = area.RegionTag.empty() ? ("Location.Region." + area.Id) : area.RegionTag;
            const std::string nativeTag = ResolveNativeRegionTag(
                m_host, world, effectiveTag, area.WeatherTag,
                area.RegionBridge.WeatherProfile, area.WeatherType,
                area.RegionBridge.WeatherFallbackTag, area.RegionBridge.WeatherProfileAsset);
            m_mountedTags.push_back(MountedRegionTag{
                area.Key(), effectiveTag, nativeTag, area.WeatherTag, area.WeatherType,
                area.EnableFarSystems, area.RegionBridge
            });
        }
    }

    // 3Ã¢â‚¬â€œ4. Use one reservation plan for cooked and fallback actors.
    const bool registered=SyncMapRegions(world, currentRevision, areas);

    // 5. Enroll custom Location.Region.* tags into weather & utility magic
    EnrollWeatherTags(world);
    EnrollUtilityMagicTags(world);

    // 6. Ensure spatial CellBuildingManager(s) (bIsGlobal=false) for mounted far regions on authority.
    // Never spawn bIsGlobal=true in World Partition maps (L_World): GlobalBuildingManager feeds ALL
    // mainland building pieces to a global cell in addition to every spatial cell, causing duplicate
    // ownership and permanent PieceIDToPendingSpawn deadlocks (e.g. Temple Woods starting-cell freeze).
    if (anyFarRegion && !m_mountedQueued.empty() && WorldHasAuthority(m_host, world)) {
        const auto livePositions = CollectLivePlayerPositions(m_host, world, spawn);
        EnsureFarBuildingCells(world, areas, livePositions);
    }

    // 7. Register cooked MapLayer textures on the world map (clients only)
    if (local) SyncMapLayers(world, areas);
    const bool complete=mounted && registered;
    RetrySync(world,complete);
    StageAdmission(world,areas,complete && parsedAll);
}

bool RegionBridgeRuntime::MountPakLevels(UWorld* world, const std::vector<PS::MapAreas::Area>& areas, bool prioritize) {
    const auto worldPath = Discovery::WorldPath(RC::to_string(world->GetPathName()));
    if (ResolveWeak(m_mountedWorld) != world) {
        m_mountedRequests.clear();
        m_mountedQueued.clear();
        m_reportedVisible.clear();
        m_streamHandles.clear();
        m_hasPendingStreams.store(false, std::memory_order_release);
        m_discoveryWarnings.clear();
        m_adoptedNativeRegions.clear();
        m_farBuildCells.clear();
        m_mountedWorld = MakeWeak(world);
    }

    bool complete=true;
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
        if (!m_mountedRequests.insert(lowerPkg).second) {
            // If an active player enters or teleports into an already-queued level
            // before it finishes streaming, elevate its priority to accelerate arrival.
            if (prioritize && !m_reportedVisible.contains(lowerPkg)) {
                if (const auto it = m_streamHandles.find(lowerPkg); it != m_streamHandles.end()) {
                    if (auto* existing = ResolveWeak(it->second); IsLiveObject(existing)) {
                        try {
                            FnCall(m_host, existing, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 100).Invoke();
                        } catch (...) {}
                    }
                }
            }
            return;
        }

        try {
            if (!m_timerPoolPrewarmedForWorld) {
                PrewarmTimerPoolHeadroom(world);
            }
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
            // Normal background priority (0) so vanilla World Partition cells are never preempted;
            // elevate priority when a live player is actively spawning or travelling into this zone.
            try {
                if (prioritize) {
                    FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 100).Invoke();
                } else {
                    FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetPriority")).Int32(TEXT("NewPriority"), 0).Invoke();
                }
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetShouldBeLoaded")).Bool(TEXT("bInShouldBeLoaded"), true).Invoke();
                FnCall(m_host, handleObj, TEXT("/Script/Engine.LevelStreaming:SetShouldBeVisible")).Bool(TEXT("bInShouldBeVisible"), true).Invoke();
            } catch (...) {}
            m_streamHandles[lowerPkg] = MakeWeak(handleObj);
            bindStreaming(handleObj);
            m_mountedQueued.insert(lowerPkg);
            LogInfo(std::format("Mounted cooked pak level '{}' at ({:.0f}, {:.0f}, {:.0f}) in '{}'.",
                pkg, origin[0], origin[1], origin[2], worldPath));
        } catch (const std::exception& error) {
            complete=false;
            // A rejected early request must not consume the later normal attempt.
            if (!m_mountedQueued.contains(lowerPkg)) m_mountedRequests.erase(lowerPkg);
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
    // Loaded/shown delegates already resync this world. Report the first
    // confirmed visibility separately from Unreal accepting the request.
    for (const auto& [pkg,ref] : m_streamHandles) {
        auto* stream=ResolveWeak(ref);
        if (!IsLiveObject(stream)) continue;
        const bool alreadyReported = m_reportedVisible.contains(pkg);
        const bool alreadySanitized = m_sanitizedSpudLevels.contains(pkg);
        if (alreadyReported && alreadySanitized) continue;
        try {
            FnCall visible(m_host,stream,TEXT("/Script/Engine.LevelStreaming:IsLevelVisible"));
            visible.Invoke();
            if (visible.RetBool()) {
                if (!alreadyReported && m_reportedVisible.insert(pkg).second)
                    LogInfo(std::format("Cooked level visible '{}' in '{}'.",pkg,worldPath));
                if (!alreadySanitized) {
                    const auto sanitized = SanitizeStreamedLevelSpudActors(world, stream, pkg);
                    m_sanitizedSpudLevels.insert(pkg);
                    if (sanitized > 0) {
                        LogInfo(std::format("Marked {} runtime-spawned child actor(s) transient in non-persistent streamed level '{}' for clean SPUD saves.", sanitized, pkg));
                    }
                }
            }
        } catch (const std::exception&) {
            // Optional observation cannot fail the mount or schedule retries.
        }
    }
    m_hasPendingStreams.store(m_reportedVisible.size() < m_mountedQueued.size(), std::memory_order_release);
    return complete;
}

size_t RegionBridgeRuntime::SanitizeStreamedLevelSpudActors(UWorld* world, UObject* streamObj, const std::string& pkg) {
    if (!m_host || !m_host->ForEachObjectOfClass || !IsLiveObject(world) || !IsLiveObject(streamObj)) return 0;
    auto* loadedLevel = GetObjectProp(streamObj, TEXT("LoadedLevel"));
    if (!IsLiveObject(loadedLevel)) return 0;
    if (auto* persistentLevel = GetObjectProp(world, TEXT("PersistentLevel")); persistentLevel == loadedLevel) return 0;

    auto* actorClass = AActor::StaticClass();
    if (!actorClass) return 0;
    auto* parentCompProp = CastField<FObjectPropertyBase>(FindProp(actorClass, TEXT("ParentComponent")));
    auto* childActorCompClass = ResolveClassByPathOrName(
        m_host, TEXT("/Script/Engine.ChildActorComponent"), TEXT("ChildActorComponent"));

    // Runtime-spawned actors inside a non-persistent cooked sublevel (such as ChildActorComponent's
    // TransferTemplate_* actors under BP_InteractablePlayerTeleporter) do not carry RF_WasLoaded,
    // causing SPUD's StoreLevel to emit "Spawned actor found in non-persistent level" on every save.
    // ChildActorComponent always recreates its child actor when the sublevel loads, so marking
    // these runtime-spawned child actors RF_Transient + bSkipSpudStore keeps world saves clean.
    struct Sanitizer {
        UObject* Level = nullptr;
        FObjectPropertyBase* ParentCompProp = nullptr;
        UClass* ChildActorCompClass = nullptr;
        size_t Count = 0;

        static int32_t RS_PLUGIN_CALL Visit(void* ctx, void* raw) noexcept {
            auto* self = static_cast<Sanitizer*>(ctx);
            auto* actor = static_cast<AActor*>(raw);
            if (!IsLiveObject(actor) || actor->GetOuterPrivate() != self->Level) return RS_PLUGIN_OK;

            bool isRuntimeChild = false;
            if (self->ParentCompProp) {
                try {
                    if (UObject* parentComp = self->ParentCompProp->GetObjectPropertyValue(
                            self->ParentCompProp->ContainerPtrToValuePtr<void>(actor));
                        IsLiveObject(parentComp)
                        && (!self->ChildActorCompClass || parentComp->IsA(self->ChildActorCompClass))) {
                        isRuntimeChild = true;
                    }
                } catch (...) {}
            }
            if (!isRuntimeChild) {
                try {
                    const auto name = actor->GetName();
                    if (name.starts_with(TEXT("TransferTemplate"))) isRuntimeChild = true;
                } catch (...) {}
            }
            if (!isRuntimeChild) return RS_PLUGIN_OK;

            try {
                actor->SetFlags(RF_Transient);
                SetBoolProp(actor, TEXT("bSkipSpudStore"), true);
                ++self->Count;
            } catch (...) {}
            return RS_PLUGIN_OK;
        }
    } sanitizer{loadedLevel, parentCompProp, childActorCompClass, 0};

    constexpr uint64_t excludeFlags = static_cast<uint64_t>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed
        | RF_Transient | RF_WasLoaded);
    try {
        m_host->ForEachObjectOfClass(actorClass, 1, excludeFlags, 0, &Sanitizer::Visit, &sanitizer);
    } catch (const std::exception& error) {
        LogWarn(std::format("Could not sanitize streamed SPUD child actors for '{}': {}", pkg, error.what()));
    } catch (...) {}
    return sanitizer.Count;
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

bool RegionBridgeRuntime::SyncMapRegions(UWorld* world, uint64_t currentRevision, const std::vector<PS::MapAreas::Area>& areas) {
    auto* mapRegionClass = ResolveClassByPathOrName(m_host, MapRegionClassPath, TEXT("MapRegion"));
    auto* subsystemClass = ResolveClassByPathOrName(m_host, WorldMapSubsystemClassPath, TEXT("WorldMapSubsystem"));
    auto* subsystem = FindWorldSubsystem(m_host, world, subsystemClass);
    if (!mapRegionClass || !subsystem) {
        return m_mountedQueued.empty() && std::none_of(areas.begin(),areas.end(),[&](const auto& area) {
            return area.SpawnNativeRegion && PS::MapAreas::SameWorld(area.World,Discovery::WorldPath(RC::to_string(world->GetPathName())));
        });
    }

    const auto worldPath = Discovery::WorldPath(RC::to_string(world->GetPathName()));
    auto* idProp = CastField<FByteProperty>(FindProp(mapRegionClass, TEXT("RegionID")));
    auto warnOnce = [&](std::string message) {
        if (m_discoveryWarnings.insert(message).second) LogWarn(message);
    };
    if (!idProp || idProp->GetArrayDim()!=1 || idProp->GetElementSize()!=1 ||
        !GetMapRegionsSetProperty(subsystem)) {
        warnOnce("Cannot verify MapRegion.RegionID or MapRegions. Deferring discovery registration.");
        return false;
    }
    auto readId = [&](UObject* obj) {
        return idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj));
    };

    // Only an exact LoadedLevel from a stream we requested is writable.
    // A streamed ULevel's outer is its package world, not necessarily OwningWorld.
    std::map<UObject*,std::string> levels;
    if (ResolveWeak(m_mountedWorld)==world) {
        for (const auto& [pkg,ref] : m_streamHandles) {
            auto* stream = ResolveWeak(ref);
            if (!IsLiveObject(stream)) continue;
            auto* level = GetObjectProp(stream,TEXT("LoadedLevel"));
            if (IsLiveObject(level) && GetObjectProp(level,TEXT("OwningWorld"))==world)
                levels.emplace(level,pkg);
        }
    }

    Discovery::Requests declared, streamed;
    using Binding = std::pair<std::string,std::string>;
    std::map<Binding,std::string> cookedKeys;
    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World,worldPath)) continue;
        if (area.SpawnNativeRegion) {
            declared.emplace(area.Key(),RequestedDiscoveryId(area));
        } else if (area.NativePak && area.Mainland && !area.RegionTag.empty() && area.RegionId && *area.RegionId) {
            // A cooked pin can be reserved even on a client that has not visited
            // the level. Tag alone is ambiguous (e.g. the two Luminance actors).
            auto bind = [&](const std::string& level) {
                if (level.empty()) return;
                auto pkg = ToLowerAscii(PS::MapAreas::NormalizeMainlandLevelPackage(level));
                auto [it,added] = cookedKeys.emplace(Binding{pkg,area.RegionTag},area.Key());
                if (!added) it->second.clear();
                declared.emplace(area.Key(),RequestedDiscoveryId(area));
            };
            bind(area.Mainland->Level);
            for (const auto& part : area.Mainland->Levels) bind(part.Level);
        }
    }

    Discovery::Used occupied{};
    std::set<UObject*> ours;
    for (const auto& entry : m_spawnedRegions)
        if (auto* actor = ResolveWeak(entry.Actor)) ours.insert(actor);
    struct Cooked {
        UObject* actor;
        std::string tag, key;
        int authored;
    };
    std::map<std::string,Cooked> cooked;
    std::map<std::string,int> matches;
    for (auto* obj : HostGetObjectsOfClass(m_host,mapRegionClass)) {
        if (!IsLiveObject(obj) || ours.contains(obj)) continue;
        auto* level = obj->GetOuterPrivate();
        if (!IsLiveObject(level)) continue;
        auto stream = levels.find(level);
        if (stream==levels.end() || obj->HasAnyFlags(RF_Transient)) {
            if (InWorld(obj,world) || GetObjectProp(level,TEXT("OwningWorld"))==world)
                occupied[readId(obj)] = true;
            continue;
        }
        auto path = stream->second + ":" + ToLowerAscii(RC::to_string(obj->GetName()));
        auto tag = ReadGameplayTagProp(obj,TEXT("MapRegionTag"));
        const auto previous = m_adoptedNativeRegions.find(path);
        const int authored = previous!=m_adoptedNativeRegions.end() && ResolveWeak(previous->second.Actor)==obj
            ? previous->second.AuthoredId : readId(obj);
        const auto binding = cookedKeys.find({stream->second,tag});
        std::string key = binding==cookedKeys.end() ? std::string{} : binding->second;
        if (!key.empty()) ++matches[key];
        cooked.emplace(path,Cooked{obj,tag,key,authored});
    }
    for (auto& [path,item] : cooked) {
        if (item.key.empty() || matches[item.key]!=1) {
            item.key = "@cooked:" + path;
            streamed.emplace(item.key,Discovery::Valid(item.authored) ? item.authored : 0);
        }
    }
    const auto plan = Discovery::Plan(occupied,declared,streamed);
    for (const auto& [key,choice] : plan) {
        if (choice.result==Discovery::Result::Assigned) continue;
        const auto request = declared.contains(key) ? declared.at(key) : streamed.at(key);
        if (choice.id) {
            warnOnce(std::format("Discovery '{}' requested occupied ID {}. Using {} for this roster. Saved reveal bits unchanged.",
                                 key,request,choice.id));
        } else {
            const auto reason = choice.result==Discovery::Result::Duplicate ? "duplicate pin" :
                choice.result==Discovery::Result::Invalid ? "outside 1..63" : "no free discovery bit";
            warnOnce(std::format("Discovery '{}' requested ID {} ({}). Registration skipped.",key,request,reason));
        }
    }

    // Remove only outdated fallbacks, before a different owner takes the slot.
    // A previous conflict is reconsidered on each sync even at the same revision.
    BoolFlagScope spawnScope(m_spawningInternalActor);
    std::set<std::string> live;
    std::erase_if(m_spawnedRegions,[&](const SpawnedRegion& entry) {
        auto* actor = static_cast<AActor*>(ResolveWeak(entry.Actor));
        if (!IsLiveObject(actor) || !InWorld(actor,world)) return true;
        const auto found = plan.find(entry.Key);
        if (currentRevision==m_syncedRevision && found!=plan.end() &&
            found->second.id==entry.RegionId && readId(actor)==entry.RegionId) {
            live.insert(entry.Key);
            EnsureRegisteredInMapRegionsSet(subsystem,actor);
            return false;
        }
        RemoveFromMapRegionsSet(subsystem,actor);
        DestroyActorSafe(m_host,actor);
        return true;
    });
    m_syncedRevision = currentRevision;
    bool complete=true;

    // Forget stale instances even when a reloaded package reuses an actor name.
    std::erase_if(m_adoptedNativeRegions,[&](const auto& pair) {
        const auto it = cooked.find(pair.first);
        auto* previous = ResolveWeak(pair.second.Actor);
        if (it!=cooked.end() && it->second.actor==previous) return false;
        if (IsLiveObject(previous)) RemoveFromMapRegionsSet(subsystem,previous);
        return true;
    });
    for (const auto& [path,item] : cooked) {
        auto* obj = item.actor;
        const int id = plan.at(item.key).id;
        if (!id) {
            // Never destroy a map-owned actor or register a colliding bit.
            RemoveFromMapRegionsSet(subsystem,obj);
            continue;
        }
        const auto previous = m_adoptedNativeRegions.find(path);
        if (previous==m_adoptedNativeRegions.end() || previous->second.AssignedId!=id || readId(obj)!=id) {
            const auto ref = MakeWeak(obj);
            if (ResolveWeak(ref)!=obj) { complete=false; continue; }
            if (readId(obj)!=id)
                idProp->SetPropertyValue(idProp->ContainerPtrToValuePtr<void>(obj),static_cast<uint8_t>(id));
            if (auto* fn = subsystem->GetFunctionByNameInChain(TEXT("RegisterMapRegion"))) {
                try { FnCall(subsystem,fn).Obj(TEXT("MapRegion"),obj).Invoke(); } catch (...) {}
            }
            m_adoptedNativeRegions.insert_or_assign(path,Adopted{ref,item.authored,id});
            LogInfo(std::format("Adopted cooked MapRegion '{}' (RegionID={}, Tag='{}').",path,id,item.tag));
        }
        EnsureRegisteredInMapRegionsSet(subsystem,obj);
        if (!item.tag.empty() && std::none_of(m_mountedTags.begin(),m_mountedTags.end(),
                [&](const auto& row){ return row.RegionTag==item.tag; }))
            m_mountedTags.push_back(MountedRegionTag{path,item.tag,item.tag,{},{},true,{}});
    }
    const auto retained = m_spawnedRegions.size();
    auto* powerProp = CastField<FIntProperty>(FindProp(mapRegionClass, TEXT("PowerLevel")));

    // Stock actors in L_World use this loaded BP subclass. Never load a map or
    // another mod synchronously to resolve it. Keep the base on other worlds.
    UClass* spawnClass = mapRegionClass;
    if (PS::MapAreas::SameWorld(PS::MapAreas::DefaultWorld,worldPath)) {
        auto* bp = ResolveClassByPathOrName(m_host, TEXT("/Game/Gameplay/Map/BP_MapRegion.BP_MapRegion_C"));
        if (bp && bp->IsChildOf(mapRegionClass)) spawnClass = bp;
    }
    for (const auto& area : areas) {
        if (!area.SpawnNativeRegion || !PS::MapAreas::SameWorld(area.World,worldPath)) continue;
        const auto& choice = plan.at(area.Key());
        if (!choice.id || live.contains(area.Key())) continue;
        const auto regionId = static_cast<uint8_t>(choice.id);
        try {
            const double cx = (area.Min.X + area.Max.X) * 0.5;
            const double cy = (area.Min.Y + area.Max.Y) * 0.5;
            // L_World authors map splines on a common plane above play space.
            // LandingLocation continues to control arrival, never the discovery plane.
            const double cz = spawnClass != mapRegionClass ? 100000.0 :
                (area.LandingLocation ? (*area.LandingLocation)[2] : (area.MinZ + area.MaxZ) * 0.5);
            const std::string effectiveTag = area.RegionTag.empty() ? ("Location.Region." + area.Id) : area.RegionTag;
            const std::string nativeTag = ResolveNativeRegionTag(
                m_host, world, effectiveTag, area.WeatherTag,
                area.RegionBridge.WeatherProfile, area.WeatherType,
                area.RegionBridge.WeatherFallbackTag, area.RegionBridge.WeatherProfileAsset);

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

            auto* actor = SpawnActorSafe(m_host, world, spawnClass, FVector(cx, cy, cz), FRotator{}, [&](AActor* a) {
                a->SetFlags(RF_Transient);
                SetBoolProp(a, TEXT("bSkipSpudStore"), true);
                SetTextProp(a, TEXT("RegionName"), area.Title);
                if (!nativeTag.empty()) WriteGameplayTagProp(a, TEXT("MapRegionTag"), nativeTag);
                if (idProp) idProp->SetPropertyValue(idProp->ContainerPtrToValuePtr<void>(a), regionId);
                if (powerProp) powerProp->SetPropertyValue(powerProp->ContainerPtrToValuePtr<void>(a), area.PowerLevel);
                if (auto* spline = GetObjectProp(a, TEXT("BoundarySpline")); IsLiveObject(spline)) {
                    ApplySplinePoints(m_host, spline, localVerts, SplineSpaceLocal);
                }
            });

            const auto ref = MakeWeak(actor);
            if (!IsLiveObject(actor) || ResolveWeak(ref)!=actor || readId(actor)!=regionId) {
                if (IsLiveObject(actor)) {
                    RemoveFromMapRegionsSet(subsystem,actor);
                    DestroyActorSafe(m_host,actor);
                }
                complete=false;
                continue;
            }
            if (auto* regFn = subsystem->GetFunctionByNameInChain(TEXT("RegisterMapRegion"))) {
                try { FnCall(subsystem, regFn).Obj(TEXT("MapRegion"), actor).Invoke(); } catch (...) {}
            }
            EnsureRegisteredInMapRegionsSet(subsystem, actor);
            m_spawnedRegions.push_back(SpawnedRegion{ref, area.Key(), regionId});
        } catch (const std::exception& err) {
            complete=false;
            LogWarn(std::format("Failed to spawn fallback MapRegion '{}': {}", area.Key(), err.what()));
        }
    }

    if (m_spawnedRegions.size()>retained) {
        LogInfo(std::format("Registered {} fallback MapRegion actor(s) in WorldMapSubsystem.", m_spawnedRegions.size()));
    }
    return complete;
}

size_t RegionBridgeRuntime::EnrollWeatherTags(UWorld* world) {
    if (!world) return 0;
    auto* weatherActorClass = ResolveClassByPathOrName(m_host, RegionWeatherActorClassPath, TEXT("RegionSpecificGlobalWeatherActor"));
    if (!weatherActorClass) return 0;
    auto* weathersProp = CastField<FArrayProperty>(FindProp(weatherActorClass, TEXT("Weathers")));
    auto* elemObjProp = weathersProp ? CastField<FObjectPropertyBase>(weathersProp->GetInner()) : nullptr;
    if (!weathersProp || !elemObjProp || elemObjProp->GetElementSize() != sizeof(UObject*)) return 0;

    // Collect LoadedLevel objects belonging to our mounted cooked .umap streams so we
    // recognize cooked weather actors baked directly inside mod levels.
    std::set<UObject*> mountedLevels;
    if (ResolveWeak(m_mountedWorld) == world) {
        for (const auto& [pkg, ref] : m_streamHandles) {
            if (auto* stream = ResolveWeak(ref); IsLiveObject(stream)) {
                if (auto* lvl = GetObjectProp(stream, TEXT("LoadedLevel")); IsLiveObject(lvl)) {
                    mountedLevels.insert(lvl);
                }
            }
        }
    }

    auto readEntries = [&](UObject* actor) {
        std::vector<UObject*> entries;
        UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(actor), weathersProp);
        helper.ForEachElement([&](void* elem) {
            if (!elem) return;
            if (auto* obj = *static_cast<UObject**>(elem); IsLiveObject(obj)) entries.push_back(obj);
        });
        return entries;
    };

    // Pass 1: Discover cooked weather actors inside mounted mod levels, ensure they are
    // registered with UWeatherSubsystem, and record any tags they already own so mainland
    // weather enrollment never clobbers cooked region weather.
    std::set<std::string> cookedOwnedTags;
    std::vector<UObject*> targetWeatherActors;
    auto* weatherSubClass = ResolveClassByPathOrName(m_host, WeatherSubsystemClassPath, TEXT("WeatherSubsystem"));
    UObject* weatherSub = weatherSubClass ? FindWorldSubsystem(m_host, world, weatherSubClass) : nullptr;
    auto* providersSetProp = weatherSub ? CastField<FSetProperty>(FindProp(weatherSub->GetClassPrivate(), TEXT("WeatherProviders"))) : nullptr;
    for (auto* actor : HostGetObjectsOfClass(m_host, weatherActorClass)) {
        if (!IsLiveObject(actor)) continue;
        UObject* outerLevel = actor->GetOuterPrivate();
        const bool fromMountedMod = IsLiveObject(outerLevel) && mountedLevels.contains(outerLevel);
        if (!fromMountedMod && !InWorld(actor, world)) continue;
        if (fromMountedMod) {
            // Ensure cooked mod ARegionSpecificGlobalWeatherActor is registered with UWeatherSubsystem.
            if (weatherSub && providersSetProp) {
                try {
                    UECustom::FScriptSetHelper providers(providersSetProp, providersSetProp->ContainerPtrToValuePtr<void>(weatherSub));
                    if (!providers.Contains(&actor)) {
                        providers.Add(&actor);
                        LogInfo(std::format("Registered cooked RegionSpecificGlobalWeatherActor '{}' with WeatherSubsystem.",
                            RC::to_string(actor->GetName())));
                    }
                } catch (...) {}
            }
            for (auto* w : readEntries(actor)) {
                auto* tagsProp = CastField<FStructProperty>(FindProp(w->GetClassPrivate(), TEXT("RegionTags")));
                if (!tagsProp || !tagsProp->GetStruct()) continue;
                void* containerPtr = tagsProp->ContainerPtrToValuePtr<void>(w);
                auto* tagsArr = CastField<FArrayProperty>(FindProp(tagsProp->GetStruct().Get(), TEXT("GameplayTags")));
                auto* innerStruct = tagsArr ? CastField<FStructProperty>(tagsArr->GetInner()) : nullptr;
                auto* nameProp = (innerStruct && innerStruct->GetStruct())
                    ? CastField<FNameProperty>(FindProp(innerStruct->GetStruct().Get(), TEXT("TagName"))) : nullptr;
                if (!tagsArr || !nameProp) continue;
                UECustom::FScriptArrayHelper helper(tagsArr->ContainerPtrToValuePtr<void>(containerPtr), tagsArr);
                helper.ForEachElement([&](void* elem) {
                    if (!elem) return;
                    const FName fn = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(elem));
                    if (fn != NAME_None) cookedOwnedTags.insert(RC::to_string(fn.ToString()));
                });
            }
        } else {
            targetWeatherActors.push_back(actor);
        }
    }

    if (m_mountedTags.empty() || targetWeatherActors.empty()) return cookedOwnedTags.size();

    auto* dynWeatherClass = ResolveClassByPathOrName(m_host, DynamicRegionalWeatherClassPath, TEXT("DynamicRegionalWeather"));
    auto* staticWeatherClass = ResolveClassByPathOrName(m_host, StaticRegionalWeatherClassPath, TEXT("StaticRegionalWeather"));
    auto* dynProfileClass = ResolveClassByPathOrName(m_host, DynamicWeatherProfileClassPath, TEXT("DynamicWeatherProfile"));

    size_t enrolled = 0;
    for (auto* actor : targetWeatherActors) {
        auto weatherEntries = readEntries(actor);
        if (weatherEntries.empty()) continue;

        auto appendWeatherObject = [&](UObject* obj) {
            UECustom::FScriptArrayHelper helper(weathersProp->ContainerPtrToValuePtr<void>(actor), weathersProp);
            UECustom::FManagedValue newElem;
            helper.InitializeValue(newElem);
            *reinterpret_cast<UObject**>(newElem.GetData()) = obj;
            helper.Add(newElem);
            const auto updated=readEntries(actor);
            if (std::find(updated.begin(),updated.end(),obj)==updated.end())
                throw std::runtime_error("weather entry was not retained");
            weatherEntries.push_back(obj);
        };

        auto detachTagFromOthers = [&](const std::string& tag, UObject* keep) {
            for (auto* other : weatherEntries) {
                if (other == keep) continue;
                if (auto* tags = CastField<FStructProperty>(FindProp(other->GetClassPrivate(), TEXT("RegionTags")))) {
                    RemoveTagFromGameplayTagContainer(other, tags, tag);
                }
            }
        };

        for (const auto& reg : m_mountedTags) {
            if (!reg.EnableFarSystems || !reg.Bridge.WeatherEnabled || reg.RegionTag.empty()) continue;
            if (cookedOwnedTags.contains(reg.RegionTag)) {
                ++enrolled;
                continue;
            }
            if (reg.NativeMapRegionTag.empty()) {
                continue;
            }
            if (reg.NativeMapRegionTag != reg.RegionTag) {
                // RegionTag is not in UGameplayTagsManager; MapRegionTag already carries the
                // resolved native weather tag (WeatherTag / WeatherProfile match / Fallback).
                if (UObject* chosen = FindMatchingWeatherEntry(
                        weatherEntries, reg.WeatherTag, reg.Bridge.WeatherProfile,
                        reg.WeatherType, reg.Bridge.WeatherFallbackTag)) {
                    auto* tagsProp = CastField<FStructProperty>(FindProp(chosen->GetClassPrivate(), TEXT("RegionTags")));
                    if (tagsProp && GameplayTagContainerHasTag(chosen, tagsProp, reg.NativeMapRegionTag)) ++enrolled;
                }
                continue;
            }

            // 1. Cooked UDynamicWeatherProfile asset -> construct a dedicated UDynamicRegionalWeather
            //    so cooked content gets its own independent weather simulation like Stormtouched Highlands.
            if (!reg.Bridge.WeatherProfileAsset.empty() && dynWeatherClass && dynProfileClass) {
                auto* profileObj = LoadAssetObjectSafe(m_host, reg.Bridge.WeatherProfileAsset);
                if (IsLiveObject(profileObj) && profileObj->IsA(dynProfileClass)) {
                    UObject* existing = nullptr;
                    for (auto* w : weatherEntries) {
                        if (!w->IsA(dynWeatherClass)) continue;
                        auto* tags = CastField<FStructProperty>(FindProp(w->GetClassPrivate(), TEXT("RegionTags")));
                        if (tags && GameplayTagContainerHasTag(w, tags, reg.RegionTag) &&
                            GetObjectProp(w, TEXT("WeatherProfile")) == profileObj) {
                            existing = w;
                            break;
                        }
                    }
                    if (existing) {
                        ++enrolled;
                        continue;
                    }
                    try {
                        FStaticConstructObjectParameters params(dynWeatherClass, actor);
                        params.SetFlags = RF_Transient;
                        auto* dyn = UObjectGlobals::StaticConstructObject<UObject*>(params);
                        if (IsLiveObject(dyn)) {
                            SetObjectProp(dyn, TEXT("WeatherProfile"), profileObj);
                            if (!reg.Bridge.WeatherAlternativeProfileAsset.empty()) {
                                if (auto* altObj = LoadAssetObjectSafe(m_host, reg.Bridge.WeatherAlternativeProfileAsset);
                                    IsLiveObject(altObj) && altObj->IsA(dynProfileClass)) {
                                    SetObjectProp(dyn, TEXT("AlternativeWeatherProfile"), altObj);
                                }
                            }
                            if (auto* chanceProp = CastField<FNumericProperty>(FindProp(dyn->GetClassPrivate(), TEXT("DailyChanceOfUsingAlternativeProfile")))) {
                                chanceProp->SetFloatingPointPropertyValue(
                                    chanceProp->ContainerPtrToValuePtr<void>(dyn), reg.Bridge.WeatherAlternativeChance);
                            }
                            if (auto* minDayProp = CastField<FNumericProperty>(FindProp(dyn->GetClassPrivate(), TEXT("MinWeatherDayNumToUseAlternativeProfile")))) {
                                minDayProp->SetIntPropertyValue(
                                    minDayProp->ContainerPtrToValuePtr<void>(dyn), static_cast<int64_t>(reg.Bridge.WeatherAlternativeMinDay));
                            }
                            if (auto* persistProp = CastField<FStrProperty>(FindProp(dyn->GetClassPrivate(), TEXT("PersistenceName")))) {
                                const auto persistStr = RC::to_generic_string("RSWeather_" + reg.Key);
                                FString fs(persistStr.c_str());
                                persistProp->SetPropertyValue(persistProp->ContainerPtrToValuePtr<void>(dyn), fs);
                            }
                            // Seed initial WeatherType from the profile's first simulation entry if available.
                            if (auto* entriesProp = CastField<FArrayProperty>(FindProp(profileObj->GetClassPrivate(), TEXT("WeatherEntries")))) {
                                if (auto* elemStruct = CastField<FStructProperty>(entriesProp->GetInner()); elemStruct && elemStruct->GetStruct()) {
                                    auto* provideProp = FindProp(elemStruct->GetStruct().Get(), TEXT("WeatherToProvide"));
                                    auto* wtProp = FindProp(dyn->GetClassPrivate(), TEXT("WeatherType"));
                                    if (provideProp && wtProp) {
                                        std::string initialType;
                                        UECustom::FScriptArrayHelper eh(entriesProp->ContainerPtrToValuePtr<void>(profileObj), entriesProp);
                                        eh.ForEachElement([&](void* elem) {
                                            if (initialType.empty() && elem) initialType = ReadEnumBareName(elem, provideProp);
                                        });
                                        if (!initialType.empty()) WriteEnumByBareName(dyn, wtProp, initialType);
                                    }
                                }
                            }
                            auto* tagsProp = CastField<FStructProperty>(FindProp(dyn->GetClassPrivate(), TEXT("RegionTags")));
                            if (!tagsProp) throw std::runtime_error("weather tags unavailable");
                            AppendTagToGameplayTagContainer(dyn, tagsProp, reg.RegionTag);
                            if (!GameplayTagContainerHasTag(dyn, tagsProp, reg.RegionTag))
                                throw std::runtime_error("weather tag was not retained");
                            appendWeatherObject(dyn);
                            detachTagFromOthers(reg.RegionTag, dyn);
                            ++enrolled;
                            LogInfo(std::format("Enrolled custom UDynamicRegionalWeather for '{}' using profile '{}'.",
                                reg.RegionTag, reg.Bridge.WeatherProfileAsset));
                            continue;
                        }
                    } catch (const std::exception& e) {
                        LogWarn(std::format("Could not create custom UDynamicRegionalWeather for '{}': {}", reg.RegionTag, e.what()));
                    }
                } else {
                    LogWarn(std::format("WeatherProfileAsset '{}' for '{}' could not be loaded as UDynamicWeatherProfile.",
                        reg.Bridge.WeatherProfileAsset, reg.RegionTag));
                }
            }

            // 2. Explicit static weather type (without a dynamic vanilla WeatherTag override) ->
            //    construct a dedicated UStaticRegionalWeather if no existing entry matches cleanly.
            const std::string staticEnum = !reg.WeatherType.empty()
                ? reg.WeatherType
                : ((!reg.Bridge.WeatherProfile.empty() && reg.Bridge.WeatherProfile != "dynamic")
                    ? MapWeatherProfileToEnumName(reg.Bridge.WeatherProfile) : std::string{});
            if (reg.WeatherTag.empty() && !staticEnum.empty() && staticWeatherClass) {
                UObject* existingStatic = nullptr;
                for (auto* w : weatherEntries) {
                    if (!w->IsA(staticWeatherClass)) continue;
                    auto* wtProp = FindProp(w->GetClassPrivate(), TEXT("WeatherType"));
                    auto* tags = CastField<FStructProperty>(FindProp(w->GetClassPrivate(), TEXT("RegionTags")));
                    if (wtProp && tags && ReadEnumBareName(w, wtProp) == ToLowerAscii(staticEnum) &&
                        GameplayTagContainerHasTag(w, tags, reg.RegionTag)) {
                        existingStatic = w;
                        break;
                    }
                }
                if (existingStatic) {
                    ++enrolled;
                    continue;
                }
                // Prefer enrolling into a matching dynamic vanilla profile if WeatherFallbackTag was
                // explicitly set to a vanilla region; otherwise create a dedicated static weather entry.
                if (reg.Bridge.WeatherFallbackTag.empty()) {
                    try {
                        FStaticConstructObjectParameters params(staticWeatherClass, actor);
                        params.SetFlags = RF_Transient;
                        auto* stat = UObjectGlobals::StaticConstructObject<UObject*>(params);
                        auto* wtProp = IsLiveObject(stat) ? FindProp(stat->GetClassPrivate(), TEXT("WeatherType")) : nullptr;
                        auto* tagsProp = IsLiveObject(stat) ? CastField<FStructProperty>(FindProp(stat->GetClassPrivate(), TEXT("RegionTags"))) : nullptr;
                        if (wtProp && tagsProp && WriteEnumByBareName(stat, wtProp, staticEnum) &&
                            AppendTagToGameplayTagContainer(stat, tagsProp, reg.RegionTag) &&
                            GameplayTagContainerHasTag(stat, tagsProp, reg.RegionTag)) {
                            appendWeatherObject(stat);
                            detachTagFromOthers(reg.RegionTag, stat);
                            ++enrolled;
                            LogInfo(std::format("Enrolled custom UStaticRegionalWeather ({}) for '{}'.", staticEnum, reg.RegionTag));
                            continue;
                        }
                    } catch (...) {}
                    LogWarn(std::format("Static weather creation failed for '{}' ({}).", reg.RegionTag, staticEnum));
                }
            }

            // 3. Share an existing vanilla regional weather entry (e.g. WeatherTag="Location.Region.StormtouchedHighlands").
            UObject* chosen = FindMatchingWeatherEntry(
                weatherEntries, reg.WeatherTag, reg.Bridge.WeatherProfile,
                reg.WeatherType, reg.Bridge.WeatherFallbackTag);
            if (!chosen) continue;
            auto* tagsProp = CastField<FStructProperty>(FindProp(chosen->GetClassPrivate(), TEXT("RegionTags")));
            if (!tagsProp) continue;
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
    const bool anyUtilityMagicRegions = std::any_of(m_mountedTags.begin(), m_mountedTags.end(),
        [](const auto& reg) { return reg.EnableFarSystems && reg.Bridge.UtilityMagicEnabled && !reg.RegionTag.empty(); });
    if (!anyUtilityMagicRegions) return 0;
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

void RegionBridgeRuntime::EnsureFarBuildingCells(UWorld* world,
                                                 const std::vector<PS::MapAreas::Area>& areas,
                                                 const std::vector<FVector>& playerPositions) {
    if (!IsLiveObject(world) || !WorldHasAuthority(m_host, world)) return;
    constexpr double kBuildingCellSize = 25200.0;
    constexpr int kMaxDirectAreaCells = 36;
    auto isFarPoint = [](double x, double y) noexcept {
        return x < -450000.0 || x > 350000.0 || y < -250000.0 || y > 280000.0;
    };
    auto packCell = [](int32_t gx, int32_t gy) noexcept -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(gx)) << 32) | static_cast<uint32_t>(gy);
    };
    auto cellCoord = [](double v) noexcept -> int32_t {
        return static_cast<int32_t>(std::floor(v / kBuildingCellSize));
    };

    const auto worldPath = Discovery::WorldPath(RC::to_string(world->GetPathName()));
    std::vector<std::pair<int32_t, int32_t>> needed;
    std::set<uint64_t> queued;
    auto addCell = [&](int32_t gx, int32_t gy) {
        const double cx = static_cast<double>(gx) * kBuildingCellSize + kBuildingCellSize * 0.5;
        const double cy = static_cast<double>(gy) * kBuildingCellSize + kBuildingCellSize * 0.5;
        if (!isFarPoint(cx, cy)) return;
        const uint64_t key = packCell(gx, gy);
        if (m_farBuildCells.contains(key) || !queued.insert(key).second) return;
        needed.emplace_back(gx, gy);
    };
    auto addNeighborhood = [&](double x, double y) {
        const int32_t gx = cellCoord(x);
        const int32_t gy = cellCoord(y);
        for (int32_t dx = -1; dx <= 1; ++dx)
            for (int32_t dy = -1; dy <= 1; ++dy)
                addCell(gx + dx, gy + dy);
    };

    auto areaIsMounted = [&](const PS::MapAreas::Area& area) {
        if (!area.Mainland) return false;
        const auto& att = *area.Mainland;
        auto isQueued = [&](const std::string& level) {
            return !level.empty() && m_mountedQueued.contains(ToLowerAscii(PS::MapAreas::NormalizeMainlandLevelPackage(level)));
        };
        if (isQueued(att.Level)) return true;
        return std::any_of(att.Levels.begin(), att.Levels.end(), [&](const auto& e) { return isQueued(e.Level); });
    };

    for (const auto& area : areas) {
        if (!PS::MapAreas::SameWorld(area.World, worldPath) || !IsFarBounds(area) || !area.RegionBridge.AllowBuilding) continue;
        if (!areaIsMounted(area)) continue;
        const int32_t gxMin = cellCoord(area.Min.X);
        const int32_t gxMax = cellCoord(area.Max.X);
        const int32_t gyMin = cellCoord(area.Min.Y);
        const int32_t gyMax = cellCoord(area.Max.Y);
        const int64_t count = static_cast<int64_t>(gxMax - gxMin + 1) * static_cast<int64_t>(gyMax - gyMin + 1);
        if (count > 0 && count <= kMaxDirectAreaCells) {
            for (int32_t gx = gxMin; gx <= gxMax; ++gx)
                for (int32_t gy = gyMin; gy <= gyMax; ++gy)
                    addCell(gx, gy);
        } else {
            addNeighborhood((area.Min.X + area.Max.X) * 0.5, (area.Min.Y + area.Max.Y) * 0.5);
            if (area.Mainland && isFarPoint(area.Mainland->Origin[0], area.Mainland->Origin[1])) {
                addNeighborhood(area.Mainland->Origin[0], area.Mainland->Origin[1]);
            }
        }
    }
    for (const auto& pos : playerPositions) {
        if (isFarPoint(pos.X(), pos.Y())) addNeighborhood(pos.X(), pos.Y());
    }
    if (needed.empty()) return;

    auto* cellClass = ResolveClassByPathOrName(m_host, CellBuildingManagerClassPath, TEXT("CellBuildingManager"));
    if (!cellClass) return;
    auto* globalProp = CastField<FBoolProperty>(FindProp(cellClass, TEXT("bIsGlobal")));
    for (auto* obj : HostGetObjectsOfClass(m_host, cellClass)) {
        if (!IsLiveObject(obj) || !InWorld(obj, world)) continue;
        if (globalProp && globalProp->GetPropertyValueInContainer(obj)) continue;
        try {
            FnCall location(m_host, obj, TEXT("/Script/Engine.Actor:K2_GetActorLocation"));
            location.Invoke();
            const auto loc = location.RetVector();
            if (isFarPoint(loc.X(), loc.Y())) {
                m_farBuildCells.insert(packCell(cellCoord(loc.X()), cellCoord(loc.Y())));
            }
        } catch (...) {}
    }

    size_t spawned = 0;
    for (const auto& [gx, gy] : needed) {
        const uint64_t key = packCell(gx, gy);
        if (m_farBuildCells.contains(key)) continue;
        const FVector center(
            static_cast<double>(gx) * kBuildingCellSize + kBuildingCellSize * 0.5,
            static_cast<double>(gy) * kBuildingCellSize + kBuildingCellSize * 0.5,
            0.0);
        try {
            BoolFlagScope spawnScope(m_spawningInternalActor);
            SpawnActorSafe(m_host, world, cellClass, center, FRotator{}, [](AActor* cell) {
                cell->SetFlags(RF_Transient);
                SetBoolProp(cell, TEXT("bIsGlobal"), false);
            });
            m_farBuildCells.insert(key);
            ++spawned;
        } catch (const std::exception& err) {
            LogWarn(std::format("Failed to ensure far CellBuildingManager at ({},{}): {}", gx, gy, err.what()));
        }
    }
    if (spawned > 0) {
        LogInfo(std::format("Ensured {} spatial CellBuildingManager(s) (bIsGlobal=false) for mounted far regions.", spawned));
    }
}

namespace {
// Access only the two reflected FVector fields on this live UMG instance.
struct MapPanFields {
    FVector *Min,*Max;
    static FVector* Field(UObject* pan,const TCHAR* name) {
        auto* p=CastField<FStructProperty>(FindProp(pan->GetClassPrivate(),name));
        static const FName vectorName(TEXT("Vector"),FNAME_Add);
        if(!p || !p->GetStruct() || p->GetStruct()->GetFName()!=vectorName ||
           p->GetElementSize()!=sizeof(FVector) || p->GetArrayDim()!=1)return nullptr;
        return p->ContainerPtrToValuePtr<FVector>(pan);
    }
    static std::optional<MapPanFields> Resolve(UObject* pan) {
        if(!IsLiveObject(pan))return {};
        MapPanFields fields{Field(pan,TEXT("MinMoveBounds")),Field(pan,TEXT("MaxMoveBounds"))};
        if(!fields.Min || !fields.Max || fields.Min==fields.Max)return {};
        return fields;
    }
    MapCanvas::PanBounds Read() const {
        return {{Min->X(),Min->Y()},{Max->X(),Max->Y()}};
    }
    void Write(const MapCanvas::PanBounds& bounds) const {
        const FVector lo(bounds.Min.X,bounds.Min.Y,Min->Z());
        const FVector hi(bounds.Max.X,bounds.Max.Y,Max->Z());
        std::memcpy(Min,&lo,sizeof(lo));
        std::memcpy(Max,&hi,sizeof(hi));
    }
};
}

void RegionBridgeRuntime::ExtendMapPan(UObject* widget,CanvasState& state) {
    // TopNav's full map and the HUD minimap share the same widget class.
    static const FName fullMap(TEXT("Map"),FNAME_Add);
    state.FullMap=widget->GetFName()==fullMap;
    if(!state.FullMap)return;
    auto* pan=GetObjectProp(widget,TEXT("MapPan"));
    auto fields=MapPanFields::Resolve(pan);
    if(!fields || !fields->Read().Valid()){
        if(!state.Reported)LogWarn("World map pan bounds unavailable. Keeping native movement limits.");
        state.Reported=true;
        return;
    }
    const auto original=fields->Read();
    auto expanded=original;
    for(const auto& item:m_mapLayers)expanded.Include({item.Layer.Min,item.Layer.Max});
    if(expanded==original)return;
    state.PanWidget=MakeWeak(pan);
    if(state.PanWidget.Empty())return;
    state.OriginalPan=original;
    state.AppliedPan=expanded;
    fields->Write(expanded);
    LogInfo(std::format("World map pan bounds [{},{}]-[{},{}] expanded to [{},{}]-[{},{}].",
        original.Min.X,original.Min.Y,original.Max.X,original.Max.Y,
        expanded.Min.X,expanded.Min.Y,expanded.Max.X,expanded.Max.Y));
}

void RegionBridgeRuntime::RemoveCanvas(CanvasState& state) {
    if(auto fields=MapPanFields::Resolve(ResolveWeak(state.PanWidget))){
        auto current=fields->Read();
        current.Restore(state.OriginalPan,state.AppliedPan);
        if(current.Valid() && current!=fields->Read())fields->Write(current);
    }
    state.PanWidget.Reset();
    if(auto* panel=ResolveWeak(state.Panel);IsLiveObject(panel)){
        try{FnCall(m_host,panel,TEXT("/Script/UMG.Widget:RemoveFromParent")).Invoke();}catch(...){}
    }
    state.Panel.Reset();
    state.Tiles.clear();
}

void RegionBridgeRuntime::DestroyMapLayers(UWorld*) {
    m_hasCanvasLayers.store(false,std::memory_order_relaxed);
    m_hasMapLayersBounds=false;
    for(auto& state:m_canvases)RemoveCanvas(state);
    m_canvases.clear();
    m_mapLayers.clear();
    m_syncedLayersSignature.clear();
    m_mapLayersWorld.Reset();
}

// Both WBP_TopNav_Map and NativeMinimap own a WBP_DominionMinimap. Attach
// only to its background canvas, below fog, pins and input, never to the tracker.
void RegionBridgeRuntime::UpdateCanvas(UObject* widget) {
    auto* view=GetObjectProp(widget,TEXT("MapViewComp"));
    auto* canvas=GetObjectProp(widget,TEXT("Canvas_Backgrounds"));
    auto* world=static_cast<UWorld*>(ResolveWeak(m_mapLayersWorld));
    if(!IsLiveObject(canvas)||!InWorld(view,world))return;
    std::erase_if(m_canvases,[&](CanvasState& state){
        if(IsLiveObject(ResolveWeak(state.Canvas)))return false;
        RemoveCanvas(state);
        return true;
    });
    auto it=std::find_if(m_canvases.begin(),m_canvases.end(),[&](const auto& s){return ResolveWeak(s.Canvas)==canvas;});
    if(it==m_canvases.end()){
        it=m_canvases.emplace(it);
        it->Canvas=MakeWeak(canvas);
    }
    auto& state=*it;
    const auto now=std::chrono::steady_clock::now();
    if(now<state.Retry)return;
    try{
        auto* panel=ResolveWeak(state.Panel);
        // ResetState can clear the parent without immediately collecting the old panel.
        if(!state.Panel.Empty() && (!IsLiveObject(panel) || !GetObjectProp(panel,TEXT("Slot")))){
            RemoveCanvas(state);
            panel=nullptr;
        }
        const auto create=[&](const TCHAR* path){
            auto* type=static_cast<UClass*>(HostFindObject(m_host,path));
            if(!type||!type->IsA<UClass>())throw std::runtime_error("UMG layer class unavailable");
            FStaticConstructObjectParameters params(type,canvas->GetOuterPrivate());
            params.SetFlags=RF_Transient;
            auto* child=UObjectGlobals::StaticConstructObject<UObject*>(params);
            if(!IsLiveObject(child))throw std::runtime_error("Could not create map overlay");
            // HitTestInvisible includes all descendants and preserves native map input.
            FnCall(m_host,child,TEXT("/Script/UMG.Widget:SetVisibility")).UInt8(TEXT("InVisibility"),3).Invoke();
            return child;
        };
        const auto attach=[&](UObject* parent,UObject* child,int32_t order){
            FnCall add(m_host,parent,TEXT("/Script/UMG.CanvasPanel:AddChildToCanvas"));
            add.Obj(TEXT("Content"),child).Invoke();
            auto* slot=add.RetObj();
            if(!IsLiveObject(slot))throw std::runtime_error("Could not add region to map canvas");
            FnCall(m_host,slot,TEXT("/Script/UMG.CanvasPanelSlot:SetOffsets")).Invoke(); // zero margins
            FnCall(m_host,slot,TEXT("/Script/UMG.CanvasPanelSlot:SetZOrder")).Int32(TEXT("InZOrder"),order).Invoke();
            return slot;
        };
        const bool attaching=!panel;
        if(attaching){
            panel=create(TEXT("/Script/UMG.CanvasPanel"));
            state.Panel=MakeWeak(panel);
            FnCall(m_host,panel,TEXT("/Script/UMG.Widget:SetClipping")).UInt8(TEXT("InClipping"),1).Invoke();
            auto* slot=attach(canvas,panel,1);
            FnCall(m_host,slot,TEXT("/Script/UMG.CanvasPanelSlot:SetAnchors")).SetAnchors({{0,0},{1,1},0});
            state.Tiles.assign(m_mapLayers.size(),{});
            ExtendMapPan(widget,state);
        }

        FnCall location(m_host,view,TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
        location.Invoke();
        const auto origin=location.RetVector();
        // Fast path for the HUD minimap when far outside every custom map layer:
        // avoid 3x GetViewCoordinates ProcessEvents and per-layer projections every frame.
        if(!attaching && !state.FullMap && m_hasMapLayersBounds){
            constexpr double kMinimapApron = 500000.0; // 5 km (HUD minimap radius is ~100-300 m)
            if(origin.X() < m_mapLayersMinX - kMinimapApron || origin.X() > m_mapLayersMaxX + kMinimapApron ||
               origin.Y() < m_mapLayersMinY - kMinimapApron || origin.Y() > m_mapLayersMaxY + kMinimapApron){
                if(std::none_of(state.Tiles.begin(), state.Tiles.end(), [](const CanvasTile& t){ return t.Layout.has_value(); })){
                    return;
                }
            }
        }
        FnCall project(m_host,view,TEXT("/Script/MinimapPlugin.MapViewComponent:GetViewCoordinates"));
        // WBP_DominionMinimap.AddMapIcon forwards this per-widget flag to
        // InternalTickIcon. A constant here puts rectangular maps on the
        // circular icon scale, even when both artwork projections agree.
        auto* shape=CastField<FBoolProperty>(FindProp(widget->GetClassPrivate(),TEXT("bIsCircular")));
        if(!shape || shape->GetArrayDim()!=1)throw std::runtime_error("Missing map shape flag");
        const bool circular=shape->GetPropertyValueInContainer(widget);
        const auto toUV=[&](const FVector& point){return project.Coordinates(point,circular);};
        const auto step=MapCanvas::View::Step;
        const MapCanvas::View transform{{origin.X(),origin.Y()},toUV(origin),
            toUV(FVector(origin.X()+step,origin.Y(),origin.Z())),
            toUV(FVector(origin.X(),origin.Y()+step,origin.Z()))};
        if(attaching && state.FullMap && !circular && std::abs(transform.X.X-transform.UV.X)>1e-12){
            // One comparison on attach, independent of the number of regions.
            const auto oldUV=project.Coordinates(origin,true);
            const auto oldX=project.Coordinates(FVector(origin.X()+step,origin.Y(),origin.Z()),true);
            LogInfo(std::format("Map pin projection circular=false previous_to_pin_x={:.4f}.",
                (oldX.X-oldUV.X)/(transform.X.X-transform.UV.X)));
        }
        for(size_t i=0;i<m_mapLayers.size();++i){
            const auto& item=m_mapLayers[i];
            const auto& layer=item.Layer;
            auto& tile=state.Tiles[i];
            if(now<tile.Retry)continue;
            auto next=transform.Project(layer.Min,layer.Max);
            auto* image=ResolveWeak(tile.Image);
            auto* slot=ResolveWeak(tile.Slot);
            if(next && image && slot && tile.Layout && next==tile.LastProjection)continue;
            tile.LastProjection=next;
            // Extrapolating a 128 cm baseline to a multi-km image amplifies
            // rounding as the view changes. Anchor both edges directly instead.
            if(next && state.FullMap && std::abs(next->Degrees)<0.001){
                const auto lo=toUV(FVector(layer.Min.X,layer.Min.Y,origin.Z()));
                const auto hi=toUV(FVector(layer.Max.X,layer.Max.Y,origin.Z()));
                const auto direct=MapCanvas::NativeRectangle(layer.Min,layer.Max,transform.Origin,transform.UV,lo,hi);
                if(state.ProjectionReports<3 && (!tile.Layout ||
                   std::abs((next->Max.X-next->Min.X)-(tile.Layout->Max.X-tile.Layout->Min.X))>0.02 ||
                   std::abs(next->Min.X-tile.Layout->Min.X)>0.02)){
                    ++state.ProjectionReports;
                    LogInfo(std::format("Map projection '{}' direct={} edge_delta_uv=({:.6f},{:.6f},{:.6f},{:.6f}).",
                        item.Key,bool(direct),lo.X-next->Min.X,lo.Y-next->Min.Y,hi.X-next->Max.X,hi.Y-next->Max.Y));
                }
                if(direct)next=direct;
            }
            if(!next){
                if(tile.Layout&&image)FnCall(m_host,image,TEXT("/Script/UMG.Widget:SetVisibility")).UInt8(TEXT("InVisibility"),1).Invoke();
                tile.Layout.reset();
                continue;
            }
            if(!image||!slot){
                const auto path=RC::to_generic_string(layer.Texture);
                auto* texture=HostFindObject(m_host,path.c_str());
                if(!IsLiveObject(texture)){
                    FnCall load(m_host,HostFindObject(m_host,TEXT("/Script/Engine.Default__KismetSystemLibrary")),TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"));
                    load.SoftObject(TEXT("Asset"),path.c_str()).Invoke();
                    texture=load.RetObj();
                }
                auto* type=static_cast<UClass*>(HostFindObject(m_host,TEXT("/Script/Engine.Texture2D")));
                if(!IsLiveObject(texture)||!type||!texture->IsA(type)){
                    if(!state.Reported)LogWarn("Skipped missing canvas texture for "+item.Key);
                    state.Reported=true;
                    tile.Retry=now+std::chrono::seconds(30);
                    continue;
                }
                image=create(TEXT("/Script/UMG.Image"));
                FnCall(m_host,image,TEXT("/Script/UMG.Image:SetBrushFromTexture")).Obj(TEXT("Texture"),texture).Bool(TEXT("bMatchSize"),false).Invoke();
                slot=attach(panel,image,static_cast<int32_t>(i));
                tile.Image=MakeWeak(image);
                tile.Slot=MakeWeak(slot);
                tile.Layout.reset();
                LogInfo(std::format("Attached MapLayer '{}' to '{}' (order={}).",item.Key,RC::to_string(widget->GetName()),layer.Order));
            }
            if(tile.Layout==next)continue;
            FnCall(m_host,slot,TEXT("/Script/UMG.CanvasPanelSlot:SetAnchors")).SetAnchors(*next);
            if(!tile.Layout||tile.Layout->Degrees!=next->Degrees)
                FnCall(m_host,image,TEXT("/Script/UMG.Widget:SetRenderTransformAngle")).Float(TEXT("Angle"),float(next->Degrees)).Invoke();
            if(!tile.Layout)FnCall(m_host,image,TEXT("/Script/UMG.Widget:SetVisibility")).UInt8(TEXT("InVisibility"),3).Invoke();
            tile.Layout=next;
        }
    }catch(const std::exception& e){
        RemoveCanvas(state);
        if(!state.Reported)LogWarn(std::format("Map canvas overlay unavailable: {}",e.what()));
        state.Reported=true;
        state.Retry=now+std::chrono::seconds(5);
    }
}

void RegionBridgeRuntime::SyncMapLayers(UWorld* world, const std::vector<PS::MapAreas::Area>& areas) {
    const auto worldPath = Discovery::WorldPath(RC::to_string(world->GetPathName()));
    auto desired=PS::MapAreas::CollectMapLayers(areas,worldPath);
    if(desired.empty()){
        if(!m_mapLayers.empty())DestroyMapLayers(world);
        return;
    }
    std::string signature;
    for (const auto& item : desired) {
        signature += std::format("{}|{}|{:.1f},{:.1f},{:.1f},{:.1f}|{}\n",
            item.Key, item.Layer.Texture, item.Layer.Min.X, item.Layer.Min.Y,
            item.Layer.Max.X, item.Layer.Max.Y, item.Layer.Order);
    }
    if (ResolveWeak(m_mapLayersWorld) == world && m_syncedLayersSignature == signature && !m_mapLayers.empty()) {
        return;
    }

    DestroyMapLayers(world);
    m_mapLayersWorld=MakeWeak(world);
    m_mapLayers=std::move(desired);
    m_hasMapLayersBounds=false;
    for(const auto& item : m_mapLayers){
        if(!m_hasMapLayersBounds){
            m_mapLayersMinX=item.Layer.Min.X; m_mapLayersMinY=item.Layer.Min.Y;
            m_mapLayersMaxX=item.Layer.Max.X; m_mapLayersMaxY=item.Layer.Max.Y;
            m_hasMapLayersBounds=true;
        }else{
            m_mapLayersMinX=std::min(m_mapLayersMinX, item.Layer.Min.X);
            m_mapLayersMinY=std::min(m_mapLayersMinY, item.Layer.Min.Y);
            m_mapLayersMaxX=std::max(m_mapLayersMaxX, item.Layer.Max.X);
            m_mapLayersMaxY=std::max(m_mapLayersMaxY, item.Layer.Max.Y);
        }
    }
    m_syncedLayersSignature=std::move(signature);
    m_hasCanvasLayers.store(true,std::memory_order_relaxed);
    EnsureProcessEventHook();
    LogInfo(std::format("Prepared {} cooked MapLayer(s) for native map canvases.",m_mapLayers.size()));

    // Retain the original atlas calibration service for existing consumers.
    auto* mapBgClass = ResolveClassByPathOrName(m_host, MapBackgroundClassPath, TEXT("MapBackground"));
    if (!mapBgClass) return;

    UObject* stockBg = nullptr;
    FVector stockCenter{}, stockScaledExtent{};
    auto* levelsProp = CastField<FArrayProperty>(FindProp(mapBgClass, TEXT("BackgroundLevels")));
    auto* levelInner = levelsProp ? CastField<FStructProperty>(levelsProp->GetInner()) : nullptr;
    auto* levelTexProp = (levelInner && levelInner->GetStruct())
        ? CastField<FObjectPropertyBase>(FindProp(levelInner->GetStruct().Get(), TEXT("BackgroundTexture")))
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

}

} // namespace RuneSchema::RegionBridge
