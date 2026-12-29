#pragma once
// Shared Unreal reflection, rooted UObject construction, template cloning, and atomic
// property writing utilities for RuneSchema's extended native DataAsset loaders.
// Runs synchronously during startup (GameInstanceInit / PostEngineInit) — zero ticking.
#include "Core/CookedPakRegistryManifest.h"
#include "Loader/VendorCategoryText.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftClassPtr.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FMapProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/Property/NumericPropertyTypes.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Helpers/String.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace DragonWilds::DataAssetRuntime {

inline RC::Unreal::UClass* FindClass(const RC::Unreal::TCHAR* path) {
    return path ? UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path, false) : nullptr;
}

inline RC::Unreal::UObject* ResolveAsset(const std::string& path) {
    using namespace RC::Unreal;
    if (path.empty()) return nullptr;
    const auto wide = PS::ToWideSafe(path);
    if (auto* found = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wide.c_str(), false))
        return found;
    if (auto* resolved = ActorHelper::ResolveObject(wide)) return resolved;
    UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(wide)};
    return UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
}

inline RC::Unreal::UClass* ResolveClass(const std::string& path) {
    using namespace RC::Unreal;
    if (path.empty()) return nullptr;
    const auto wide = PS::ToWideSafe(path);
    if (auto* found = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, wide.c_str(), false))
        return found;
    if (auto* resolved = ActorHelper::ResolveClass(wide)) return resolved;
    if (auto* obj = ResolveAsset(path)) {
        if (obj->IsA<UClass>()) return static_cast<UClass*>(obj);
        return obj->GetClassPrivate();
    }
    return nullptr;
}

inline RC::Unreal::FProperty* CheckedField(RC::Unreal::UStruct* owner, const RC::StringType& name) {
    using namespace RC::Unreal;
    if (!owner) throw std::runtime_error("Null struct owner for field " + RC::to_string(name));
    auto* property = owner->GetPropertyByNameInChain(name.c_str());
    if (!property) property = owner->FindProperty(FName(name.c_str(), FNAME_Find));
    if (!property || property->GetArrayDim() != 1 || !ReflectedContract::Fits(property, owner->GetPropertiesSize()))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " is unavailable or layout changed");
    return property;
}

inline RC::Unreal::UObject* FindFirstLiveInstance(const RC::Unreal::TCHAR* classPath,
                                                  const std::set<RC::Unreal::UObject*>& exclude = {}) {
    using namespace RC::Unreal;
    auto* cls = FindClass(classPath);
    if (!cls) return nullptr;
    TArray<UObject*> objs;
    UECustom::UObjectGlobals::GetObjectsOfClass(cls, objs, true);
    for (auto* obj : objs) {
        if (!obj || exclude.contains(obj) || obj->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed
                | RF_NeedLoad | RF_NeedPostLoad)))
            continue;
        const auto path = PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(obj->GetPathName()));
        if (path.starts_with("/game/runeschema/")) continue;
        return obj;
    }
    return nullptr;
}

inline RC::Unreal::UObject* FindOrCreatePackage(const std::string& assetPath) {
    using namespace RC::Unreal;
    const auto dot = assetPath.find_last_of('.');
    const auto pkgPath = PS::ToWideSafe(dot == std::string::npos ? assetPath : assetPath.substr(0, dot));
    auto* pkgClass = FindClass(TEXT("/Script/CoreUObject.Package"));
    if (!pkgClass) throw std::runtime_error("CoreUObject.Package class not found");
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(pkgClass, nullptr, pkgPath.c_str(), false))
        return existing;
    FStaticConstructObjectParameters params(pkgClass, nullptr);
    params.Name = FName(pkgPath, FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone);
    auto* pkg = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!pkg) throw std::runtime_error("Package '" + RC::to_string(pkgPath) + "' could not be constructed");
    pkg->SetRootSet();
    return pkg;
}

inline RC::StringType LeafName(const std::string& assetPath) {
    const auto dot = assetPath.find_last_of('.');
    const auto leaf = dot == std::string::npos ? assetPath : assetPath.substr(dot + 1);
    return PS::ToWideSafe(leaf);
}

// Constructs or clones a rooted DataAsset at `assetPath`. When `allowFresh` is false, a template
// (explicit or first live vanilla instance) is required.
inline RC::Unreal::UObject* ConstructDataAsset(const RC::Unreal::TCHAR* classPath,
                                               const std::string& assetPath,
                                               const std::string& templatePath,
                                               std::set<RC::Unreal::UObject*>& createdObjects,
                                               bool allowFresh = true) {
    using namespace RC::Unreal;
    auto* cls = FindClass(classPath);
    if (!cls) throw std::runtime_error(std::string("Class not found: ") + RC::to_string(classPath));

    UObject* templateObj = nullptr;
    if (!templatePath.empty()) {
        templateObj = ResolveAsset(templatePath);
        if (!templateObj || !templateObj->IsA(cls))
            throw std::runtime_error("Template '" + templatePath + "' could not be loaded or has wrong class");
    } else {
        templateObj = FindFirstLiveInstance(classPath, createdObjects);
        if (!templateObj && !allowFresh)
            throw std::runtime_error(std::string("No live vanilla ") + RC::to_string(classPath) + " template available");
    }

    // If cloning a concrete subclass of `cls`, construct with the template's exact class so Blueprint/native subclass fields survive.
    UClass* constructClass = templateObj ? templateObj->GetClassPrivate() : cls;
    auto* package = FindOrCreatePackage(assetPath);
    const auto objectName = LeafName(assetPath);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(cls, package, objectName.c_str(), true)) {
        if (createdObjects.contains(existing)) return existing;
        throw std::runtime_error("Asset '" + assetPath + "' already exists");
    }

    FStaticConstructObjectParameters params(constructClass, package);
    params.Name = FName(objectName, FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    if (templateObj) params.Template = templateObj;
    auto* obj = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!obj || !obj->IsA(cls) || obj->GetOuterPrivate() != package)
        throw std::runtime_error("Asset '" + assetPath + "' could not be constructed");
    obj->SetRootSet();
    createdObjects.insert(obj);
    return obj;
}

inline void WriteJsonField(RC::Unreal::UObject* obj, const RC::StringType& name, const nlohmann::json& value) {
    auto* prop = CheckedField(obj->GetClassPrivate(), name);
    PropertyHelper::CopyJsonValueToContainer(obj, prop, value);
}

inline void WriteText(RC::Unreal::UObject* obj, const RC::StringType& name, const std::string& text) {
    using namespace RC::Unreal;
    auto* prop = CastField<FTextProperty>(CheckedField(obj->GetClassPrivate(), name));
    if (!prop) throw std::runtime_error(RC::to_string(obj->GetClassPrivate()->GetName()) + "." + RC::to_string(name) + " is not FText");
    VendorCategoryText::Write(obj, prop, text);
}

inline void WriteObjectPointer(void* container, RC::Unreal::UStruct* owner, const RC::StringType& name,
                               RC::Unreal::UObject* target, RC::Unreal::UClass* expectedClass = nullptr) {
    using namespace RC::Unreal;
    auto* prop = CastField<FObjectProperty>(CheckedField(owner, name));
    if (!prop || prop->GetElementSize() != sizeof(UObject*))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " is not a plain object pointer");
    if (target && expectedClass && !target->IsA(expectedClass))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " target has wrong class");
    void* ptr = prop->ContainerPtrToValuePtr<void>(container);
    std::memcpy(ptr, &target, sizeof(target));
}

inline void WriteObjectOrClassRef(RC::Unreal::UObject* obj, const RC::StringType& name, const std::string& assetPath) {
    using namespace RC::Unreal;
    auto* type = obj->GetClassPrivate();
    auto* prop = CheckedField(type, name);
    if (assetPath.empty()) {
        if (auto* objProp = CastField<FObjectProperty>(prop)) {
            UObject* nullObj = nullptr;
            std::memcpy(objProp->ContainerPtrToValuePtr<void>(obj), &nullObj, sizeof(nullObj));
            return;
        }
        PropertyHelper::CopyJsonValueToContainer(obj, prop, std::string{});
        return;
    }
    auto* resolved = ResolveAsset(assetPath);
    if (!resolved) throw std::runtime_error(RC::to_string(name) + " asset '" + assetPath + "' could not be loaded");
    if (auto* classProp = CastField<FClassProperty>(prop)) {
        UClass* cls = resolved->IsA<UClass>() ? static_cast<UClass*>(resolved) : resolved->GetClassPrivate();
        if (!cls) throw std::runtime_error(RC::to_string(name) + " requires a valid UClass");
        std::memcpy(classProp->ContainerPtrToValuePtr<void>(obj), &cls, sizeof(cls));
        return;
    }
    if (auto* objProp = CastField<FObjectProperty>(prop)) {
        UObject* target = resolved;
        if (resolved->IsA<UClass>()) {
            auto* cls = static_cast<UClass*>(resolved);
            if (objProp->GetPropertyClass() && !cls->IsA(objProp->GetPropertyClass().Get())) {
                if (auto* cdo = cls->GetClassDefaultObject().Get()) target = cdo;
            }
        }
        std::memcpy(objProp->ContainerPtrToValuePtr<void>(obj), &target, sizeof(target));
        return;
    }
    PropertyHelper::CopyJsonValueToContainer(obj, prop, assetPath);
}

inline void WriteGameplayTag(RC::Unreal::UObject* obj, const RC::StringType& name, const std::string& tag) {
    WriteJsonField(obj, name, nlohmann::json{{"TagName", tag}});
}

inline void WriteGameplayTagContainer(RC::Unreal::UObject* obj, const RC::StringType& name, const std::vector<std::string>& tags) {
    nlohmann::json list = nlohmann::json::array();
    for (const auto& t : tags) list.push_back(nlohmann::json{{"TagName", t}});
    WriteJsonField(obj, name, nlohmann::json{{"GameplayTags", std::move(list)}});
}

inline void WriteLinearColor(RC::Unreal::UObject* obj, const RC::StringType& name, const std::array<double, 4>& rgba) {
    WriteJsonField(obj, name, nlohmann::json{{"R", rgba[0]}, {"G", rgba[1]}, {"B", rgba[2]}, {"A", rgba[3]}});
}

inline void WriteColor(RC::Unreal::UObject* obj, const RC::StringType& name, const std::array<double, 4>& rgba) {
    WriteJsonField(obj, name, nlohmann::json{
        {"R", static_cast<int>(rgba[0])},
        {"G", static_cast<int>(rgba[1])},
        {"B", static_cast<int>(rgba[2])},
        {"A", static_cast<int>(rgba[3])}
    });
}

inline void WriteEffectSpec(RC::Unreal::UObject* obj, const RC::StringType& name, const std::string& effectClassPath) {
    WriteJsonField(obj, name, nlohmann::json{{"Effect", effectClassPath}});
}

inline void WriteIdentity(RC::Unreal::UObject* obj, const std::string& persistenceId, const std::string& internalName) {
    WriteJsonField(obj, STR("PersistenceID"), persistenceId);
    WriteJsonField(obj, STR("InternalName"), internalName);
}

// Atomically validates all reflected fields in `properties` before writing any of them.
inline void ApplyReflectedProperties(RC::Unreal::UObject* obj, const nlohmann::json& properties) {
    using namespace RC::Unreal;
    if (!obj || !properties.is_object() || properties.empty()) return;
    auto* cls = obj->GetClassPrivate();
    std::vector<std::pair<FProperty*, const nlohmann::json*>> fields;
    fields.reserve(properties.size());
    for (const auto& [name, value] : properties.items()) {
        auto* prop = CheckedField(cls, PS::ToWideSafe(name));
        fields.emplace_back(prop, &value);
    }
    for (const auto& [prop, value] : fields) {
        if (auto* textProp = CastField<FTextProperty>(prop); textProp && value->is_string()) {
            VendorCategoryText::Write(obj, textProp, value->get<std::string>());
        } else {
            PropertyHelper::CopyJsonValueToContainer(obj, prop, *value);
        }
    }
}

} // namespace DragonWilds::DataAssetRuntime
