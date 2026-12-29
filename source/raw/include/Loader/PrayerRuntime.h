#pragma once
// Runtime construction, patching, and SkillPerkModule_Prayer / OwningPerk back-linking
// for the `prayers` loader and cooked `Prayers` / `Gods` assets.
// Runs on the registrar startup thread (GameInstanceInit) before world entry.
#include "Core/PrayerDefinitions.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/RegistryEnrollment.h"
#include "Loader/BinkVideoResolver.h"
#include "Loader/VendorCategoryText.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FMapProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/Property/NumericPropertyTypes.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Helpers/String.hpp"
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace DragonWilds::PrayerRuntime {

namespace Detail {

inline bool DetailLog() {
    const auto* config = PS::PSConfig::Get();
    return config && config->IsLoaderLoggingEnabled("prayers");
}

inline RC::Unreal::UClass* FindClass(const RC::Unreal::TCHAR* path) {
    return UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path, false);
}

inline RC::Unreal::FProperty* CheckedField(RC::Unreal::UStruct* owner, const RC::StringType& name) {
    using namespace RC::Unreal;
    if (!owner) throw std::runtime_error("Null struct owner for field " + RC::to_string(name));
    auto* property = owner->GetPropertyByNameInChain(name.c_str());
    if (!property) property = owner->FindProperty(FName(name.c_str(), FNAME_Find));
    if (!property || property->GetArrayDim() != 1 || !ReflectedContract::Fits(property, owner->GetPropertiesSize()))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " changed");
    return property;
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

inline void WriteObjectOrClassRef(RC::Unreal::UObject* ownerObj, const RC::StringType& name, const std::string& assetPath) {
    using namespace RC::Unreal;
    auto* type = ownerObj->GetClassPrivate();
    auto* prop = CheckedField(type, name);
    if (assetPath.empty()) {
        if (auto* objProp = CastField<FObjectProperty>(prop)) {
            UObject* nullObj = nullptr;
            std::memcpy(objProp->ContainerPtrToValuePtr<void>(ownerObj), &nullObj, sizeof(nullObj));
            return;
        }
        PropertyHelper::CopyJsonValueToContainer(ownerObj, prop, nlohmann::json(nullptr));
        return;
    }
    if (CastField<FClassProperty>(prop)) {
        PropertyHelper::CopyJsonValueToContainer(ownerObj, prop, assetPath);
        return;
    }
    auto* resolved = ActorHelper::ResolveObject(PS::ToWideSafe(assetPath));
    if (!resolved) {
        UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(PS::ToWideSafe(assetPath))};
        resolved = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
    }
    if (!resolved) throw std::runtime_error(RC::to_string(name) + " asset '" + assetPath + "' could not be loaded");
    if (auto* objProp = CastField<FObjectProperty>(prop)) {
        UObject* target = resolved;
        if (resolved->IsA<UClass>()) {
            auto* cls = static_cast<UClass*>(resolved);
            if (auto* cdo = cls->GetClassDefaultObject().Get()) target = cdo;
        }
        void* ptr = objProp->ContainerPtrToValuePtr<void>(ownerObj);
        std::memcpy(ptr, &target, sizeof(target));
        return;
    }
    PropertyHelper::CopyJsonValueToContainer(ownerObj, prop, assetPath);
}

inline RC::Unreal::UObject* ResolveLoadedTexture(const std::string& path) {
    using namespace RC::Unreal;
    auto* textureClass = FindClass(TEXT("/Script/Engine.Texture2D"));
    UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(PS::ToWideSafe(path))};
    auto* loaded = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
    if (!loaded || (textureClass && !loaded->IsA(textureClass))) return nullptr;
    return loaded;
}

inline RC::Unreal::UObject* FindFirstLiveInstance(const RC::Unreal::TCHAR* classPath) {
    using namespace RC::Unreal;
    auto* cls = FindClass(classPath);
    if (!cls) return nullptr;
    TArray<UObject*> objs;
    UECustom::UObjectGlobals::GetObjectsOfClass(cls, objs, true);
    for (auto* obj : objs) {
        if (!obj || obj->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
            continue;
        const auto path = RC::to_string(obj->GetPathName());
        if (PS::PrayerDefinitions::IsNewPrayerPath(path) || PS::PrayerDefinitions::IsNewGodPath(path)) continue;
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

inline void WriteFormatArgumentsMap(RC::Unreal::UObject* prayerObj, const std::map<std::string, std::string>& args) {
    using namespace RC::Unreal;
    auto* mapProp = CastField<FMapProperty>(CheckedField(prayerObj->GetClassPrivate(), STR("PrayerEffectsDetailedDescriptionFormatArguments")));
    if (!mapProp) throw std::runtime_error("PrayerDataAsset.PrayerEffectsDetailedDescriptionFormatArguments is not a TMap");
    auto* keyProp = mapProp->GetKeyProp();
    auto* valProp = mapProp->GetValueProp();
    if (!keyProp || !valProp) throw std::runtime_error("PrayerEffectsDetailedDescriptionFormatArguments map layout unavailable");
    UECustom::FScriptMapHelper mapHelper(mapProp, mapProp->ContainerPtrToValuePtr<void>(prayerObj));
    mapHelper.Empty();
    for (const auto& [k, v] : args) {
        UECustom::FManagedValue pair;
        mapHelper.InitializePair(pair);
        void* keyContainer = static_cast<std::uint8_t*>(mapHelper.GetKeyPtr(pair.GetData())) - keyProp->GetOffset_Internal();
        void* valContainer = static_cast<std::uint8_t*>(mapHelper.GetValuePtr(pair.GetData())) - valProp->GetOffset_Internal();
        PropertyHelper::CopyJsonValueToContainer(keyContainer, keyProp, k);
        PropertyHelper::CopyJsonValueToContainer(valContainer, valProp, v);
        if (!mapHelper.Update(pair.GetData())) mapHelper.Add(pair);
    }
    mapHelper.Rehash();
}

} // namespace Detail

// Links PrayerDataAsset.OwningPerk to `perkObj` when OwningPerk is empty or forced.
inline bool LinkPrayerOwningPerk(RC::Unreal::UObject* prayerObj, RC::Unreal::UObject* perkObj, bool force = false) {
    using namespace RC::Unreal;
    if (!prayerObj || !perkObj) return false;
    auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
    if (perkClass && !perkObj->IsA(perkClass)) return false;
    auto* type = prayerObj->GetClassPrivate();
    auto* prop = CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(type, TEXT("OwningPerk")));
    if (!prop || prop->GetArrayDim() != 1 || !ReflectedContract::Fits(prop, type->GetPropertiesSize())) return false;
    if (!force) {
        if (auto* existing = prop->GetObjectPropertyValue(prop->ContainerPtrToValuePtr<void>(prayerObj)))
            return existing == perkObj;
    }
    Detail::WriteObjectPointer(prayerObj, type, STR("OwningPerk"), perkObj, perkClass);
    return true;
}

inline bool LinkPrayerOwningPerkByPath(const std::string& prayerPath, RC::Unreal::UObject* perkObj, bool force = false) {
    if (prayerPath.empty() || !perkObj) return false;
    auto* prayerClass = Detail::FindClass(TEXT("/Script/Dominion.PrayerDataAsset"));
    auto* prayerObj = ActorHelper::ResolveObject(PS::ToWideSafe(prayerPath));
    if (!prayerObj || (prayerClass && !prayerObj->IsA(prayerClass))) return false;
    return LinkPrayerOwningPerk(prayerObj, perkObj, force);
}

// Scans enrolled cooked SkillPerkData assets for SkillPerkModule_Prayer and back-links PrayerDataAsset.OwningPerk.
inline void BacklinkCookedSkillPerkPrayers(const std::vector<std::string>& perkPaths) {
    using namespace RC::Unreal;
    auto* modClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkModule_Prayer"));
    if (!modClass) return;
    for (const auto& perkPath : perkPaths) {
        try {
            auto* perkObj = ActorHelper::ResolveObject(PS::ToWideSafe(perkPath));
            if (!perkObj || !perkObj->GetClassPrivate()) continue;
            auto* listProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(perkObj->GetClassPrivate(), TEXT("PerkModules")));
            if (!listProp) continue;
            auto* inner = CastField<FObjectPropertyBase>(listProp->GetInner());
            if (!inner || inner->GetElementSize() != sizeof(UObject*)) continue;
            auto* arr = listProp->ContainerPtrToValuePtr<FScriptArray>(perkObj);
            if (!arr || arr->Num() <= 0 || !arr->GetData()) continue;
            FScriptArrayHelper helper(listProp, arr);
            for (int32 i = 0; i < helper.Num(); ++i) {
                UObject* mod = nullptr;
                std::memcpy(&mod, helper.GetRawPtr(i), sizeof(mod));
                if (!mod || !mod->IsA(modClass)) continue;
                auto* prayerProp = CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(mod->GetClassPrivate(), TEXT("PrayerData")));
                if (!prayerProp) continue;
                if (auto* prayerObj = prayerProp->GetObjectPropertyValue(prayerProp->ContainerPtrToValuePtr<void>(mod)))
                    (void)LinkPrayerOwningPerk(prayerObj, perkObj, false);
            }
        } catch (...) {}
    }
}

inline RC::Unreal::UObject* BuildNewGod(const PS::PrayerDefinitions::NewGod& god, std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* godClass = Detail::FindClass(TEXT("/Script/Dominion.GodDataAsset"));
    if (!godClass) throw std::runtime_error("GodDataAsset class not found");

    UObject* templateObj = nullptr;
    if (!god.Template.empty()) {
        templateObj = ActorHelper::ResolveObject(PS::ToWideSafe(god.Template));
        if (!templateObj || !templateObj->IsA(godClass))
            throw std::runtime_error("Template GodDataAsset '" + god.Template + "' could not be loaded");
    } else {
        templateObj = Detail::FindFirstLiveInstance(TEXT("/Script/Dominion.GodDataAsset"));
    }

    auto* package = Detail::FindOrCreatePackage(god.Path);
    const auto objectName = Detail::LeafName(god.Path);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(godClass, package, objectName.c_str(), true)) {
        if (createdObjects.contains(existing)) return existing;
        throw std::runtime_error("GodDataAsset '" + god.Path + "' already exists");
    }

    FStaticConstructObjectParameters params(godClass, package);
    params.Name = FName(objectName, FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    if (templateObj) params.Template = templateObj;
    auto* obj = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!obj || obj->GetClassPrivate() != godClass || obj->GetOuterPrivate() != package)
        throw std::runtime_error("GodDataAsset could not be constructed");
    obj->SetRootSet();
    createdObjects.insert(obj);
    try {
        auto* type = obj->GetClassPrivate();
        const auto set = [&](const RC::StringType& name, const nlohmann::json& value) {
            PropertyHelper::CopyJsonValueToContainer(obj, Detail::CheckedField(type, name), value);
        };
        const auto writeText = [&](const RC::StringType& name, const std::string& value) {
            auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
            if (!prop) throw std::runtime_error("GodDataAsset." + RC::to_string(name) + " is not FText");
            VendorCategoryText::Write(obj, prop, value);
        };
        set(STR("PersistenceID"), god.PersistenceID);
        set(STR("InternalName"), god.InternalName);
        writeText(STR("GodName"), god.Name);
        if (!god.Icon.empty()) set(STR("Icon"), god.Icon);
        if (!god.NotificationIcon.empty()) set(STR("NotificationIcon"), god.NotificationIcon);
        if (!god.UnlockQuest.empty()) Detail::WriteObjectOrClassRef(obj, STR("UnlockQuest"), god.UnlockQuest);
        if (!god.UnlockQuestTag.empty()) set(STR("UnlockQuest_ConversationEntryTag"), nlohmann::json{{"TagName", god.UnlockQuestTag}});
        if (!god.AlignmentAbility.empty()) Detail::WriteObjectOrClassRef(obj, STR("AlignmentAbilityData"), god.AlignmentAbility);
    } catch (...) {
        createdObjects.erase(obj);
        obj->ClearRootSet();
        throw;
    }
    return obj;
}

inline void ApplyGodPatch(const PS::PrayerDefinitions::GodPatch& patch) {
    using namespace RC::Unreal;
    auto* godClass = Detail::FindClass(TEXT("/Script/Dominion.GodDataAsset"));
    if (!godClass) throw std::runtime_error("GodDataAsset class not found");
    auto* obj = ActorHelper::ResolveObject(PS::ToWideSafe(patch.Path));
    if (!obj || !obj->IsA(godClass))
        throw std::runtime_error("GodDataAsset '" + patch.Path + "' could not be loaded");
    auto* type = obj->GetClassPrivate();
    const auto set = [&](const RC::StringType& name, const nlohmann::json& value) {
        PropertyHelper::CopyJsonValueToContainer(obj, Detail::CheckedField(type, name), value);
    };
    const auto writeText = [&](const RC::StringType& name, const std::string& value) {
        auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
        if (!prop) throw std::runtime_error("GodDataAsset." + RC::to_string(name) + " is not FText");
        VendorCategoryText::Write(obj, prop, value);
    };
    if (patch.Name) writeText(STR("GodName"), *patch.Name);
    if (patch.Icon) set(STR("Icon"), *patch.Icon);
    if (patch.NotificationIcon) set(STR("NotificationIcon"), *patch.NotificationIcon);
    if (patch.UnlockQuest) Detail::WriteObjectOrClassRef(obj, STR("UnlockQuest"), *patch.UnlockQuest);
    if (patch.UnlockQuestTag) set(STR("UnlockQuest_ConversationEntryTag"), nlohmann::json{{"TagName", *patch.UnlockQuestTag}});
    if (patch.AlignmentAbility) Detail::WriteObjectOrClassRef(obj, STR("AlignmentAbilityData"), *patch.AlignmentAbility);
    obj->SetRootSet();
}

inline RC::Unreal::UObject* BuildNewPrayer(const PS::PrayerDefinitions::NewPrayer& prayer, std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* prayerClass = Detail::FindClass(TEXT("/Script/Dominion.PrayerDataAsset"));
    if (!prayerClass) throw std::runtime_error("PrayerDataAsset class not found");

    UObject* templateObj = nullptr;
    if (!prayer.Template.empty()) {
        templateObj = ActorHelper::ResolveObject(PS::ToWideSafe(prayer.Template));
        if (!templateObj || !templateObj->IsA(prayerClass))
            throw std::runtime_error("Template PrayerDataAsset '" + prayer.Template + "' could not be loaded");
    } else {
        templateObj = Detail::FindFirstLiveInstance(TEXT("/Script/Dominion.PrayerDataAsset"));
        if (!templateObj) throw std::runtime_error("No live vanilla PrayerDataAsset available to use as template");
    }

    auto* package = Detail::FindOrCreatePackage(prayer.Path);
    const auto objectName = Detail::LeafName(prayer.Path);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(prayerClass, package, objectName.c_str(), true)) {
        if (createdObjects.contains(existing)) return existing;
        throw std::runtime_error("PrayerDataAsset '" + prayer.Path + "' already exists");
    }

    FStaticConstructObjectParameters params(prayerClass, package);
    params.Name = FName(objectName, FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    params.Template = templateObj;
    auto* obj = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!obj || obj->GetClassPrivate() != prayerClass || obj->GetOuterPrivate() != package)
        throw std::runtime_error("PrayerDataAsset could not be constructed");
    obj->SetRootSet();
    createdObjects.insert(obj);
    try {
        auto* type = obj->GetClassPrivate();
        const auto set = [&](const RC::StringType& name, const nlohmann::json& value) {
            PropertyHelper::CopyJsonValueToContainer(obj, Detail::CheckedField(type, name), value);
        };
        const auto writeText = [&](const RC::StringType& name, const std::string& value) {
            auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
            if (!prop) throw std::runtime_error("PrayerDataAsset." + RC::to_string(name) + " is not FText");
            VendorCategoryText::Write(obj, prop, value);
        };
        set(STR("PersistenceID"), prayer.PersistenceID);
        set(STR("InternalName"), prayer.InternalName);
        // Never inherit the template's OwningPerk; this prayer gets its own Unlock/OwningPerk below.
        Detail::WriteObjectPointer(obj, type, STR("OwningPerk"), nullptr);
        writeText(STR("PrayerName"), prayer.Name);
        if (!prayer.Description.empty()) writeText(STR("PrayerDescription"), prayer.Description);
        if (!prayer.EffectsDescription.empty()) writeText(STR("PrayerEffectsDetailedDescription"), prayer.EffectsDescription);
        if (!prayer.EffectsFormatArgs.empty()) Detail::WriteFormatArgumentsMap(obj, prayer.EffectsFormatArgs);
        if (!prayer.Icon.empty()) set(STR("Icon"), prayer.Icon);
        if (!prayer.LockedIcon.empty()) set(STR("LockedIcon"), prayer.LockedIcon);
        if (!prayer.ActivationSound.empty()) Detail::WriteObjectOrClassRef(obj, STR("ActivationSound"), prayer.ActivationSound);
        if (!prayer.EquipUISound.empty()) Detail::WriteObjectOrClassRef(obj, STR("EquipUISound"), prayer.EquipUISound);
        if (prayer.Order) set(STR("PrayerBookOrderNumber"), *prayer.Order);
        if (prayer.PointsCost) set(STR("PrayerPointsCost"), *prayer.PointsCost);
        if (!prayer.ActivatePrayerAbility.empty()) Detail::WriteObjectOrClassRef(obj, STR("ActivatePrayerAbility"), prayer.ActivatePrayerAbility);
        if (!prayer.GameplayEffect.empty()) Detail::WriteObjectOrClassRef(obj, STR("GameplayEffectData"), prayer.GameplayEffect);
        if (prayer.AssociatedGod) {
            if (prayer.AssociatedGod->empty()) {
                Detail::WriteObjectPointer(obj, type, STR("AssociatedGod"), nullptr);
            } else {
                auto* godClass = Detail::FindClass(TEXT("/Script/Dominion.GodDataAsset"));
                auto* godObj = ActorHelper::ResolveObject(PS::ToWideSafe(*prayer.AssociatedGod));
                if (!godObj || (godClass && !godObj->IsA(godClass)))
                    throw std::runtime_error("AssociatedGod '" + *prayer.AssociatedGod + "' could not be loaded");
                Detail::WriteObjectPointer(obj, type, STR("AssociatedGod"), godObj, godClass);
            }
        }
    } catch (...) {
        createdObjects.erase(obj);
        obj->ClearRootSet();
        throw;
    }
    return obj;
}

inline void ApplyPrayerPatch(const PS::PrayerDefinitions::PrayerPatch& patch) {
    using namespace RC::Unreal;
    auto* prayerClass = Detail::FindClass(TEXT("/Script/Dominion.PrayerDataAsset"));
    if (!prayerClass) throw std::runtime_error("PrayerDataAsset class not found");
    auto* obj = ActorHelper::ResolveObject(PS::ToWideSafe(patch.Path));
    if (!obj || !obj->IsA(prayerClass))
        throw std::runtime_error("PrayerDataAsset '" + patch.Path + "' could not be loaded");
    auto* type = obj->GetClassPrivate();
    const auto set = [&](const RC::StringType& name, const nlohmann::json& value) {
        PropertyHelper::CopyJsonValueToContainer(obj, Detail::CheckedField(type, name), value);
    };
    const auto writeText = [&](const RC::StringType& name, const std::string& value) {
        auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
        if (!prop) throw std::runtime_error("PrayerDataAsset." + RC::to_string(name) + " is not FText");
        VendorCategoryText::Write(obj, prop, value);
    };
    if (patch.Name) writeText(STR("PrayerName"), *patch.Name);
    if (patch.Description) writeText(STR("PrayerDescription"), *patch.Description);
    if (patch.EffectsDescription) writeText(STR("PrayerEffectsDetailedDescription"), *patch.EffectsDescription);
    if (patch.EffectsFormatArgs) Detail::WriteFormatArgumentsMap(obj, *patch.EffectsFormatArgs);
    if (patch.Icon) set(STR("Icon"), *patch.Icon);
    if (patch.LockedIcon) set(STR("LockedIcon"), *patch.LockedIcon);
    if (patch.ActivationSound) Detail::WriteObjectOrClassRef(obj, STR("ActivationSound"), *patch.ActivationSound);
    if (patch.EquipUISound) Detail::WriteObjectOrClassRef(obj, STR("EquipUISound"), *patch.EquipUISound);
    if (patch.Order) set(STR("PrayerBookOrderNumber"), *patch.Order);
    if (patch.PointsCost) set(STR("PrayerPointsCost"), *patch.PointsCost);
    if (patch.ActivatePrayerAbility) Detail::WriteObjectOrClassRef(obj, STR("ActivatePrayerAbility"), *patch.ActivatePrayerAbility);
    if (patch.GameplayEffect) Detail::WriteObjectOrClassRef(obj, STR("GameplayEffectData"), *patch.GameplayEffect);
    if (patch.AssociatedGod) {
        if (patch.AssociatedGod->empty()) {
            Detail::WriteObjectPointer(obj, type, STR("AssociatedGod"), nullptr);
        } else {
            auto* godClass = Detail::FindClass(TEXT("/Script/Dominion.GodDataAsset"));
            auto* godObj = ActorHelper::ResolveObject(PS::ToWideSafe(*patch.AssociatedGod));
            if (!godObj || (godClass && !godObj->IsA(godClass)))
                throw std::runtime_error("AssociatedGod '" + *patch.AssociatedGod + "' could not be loaded");
            Detail::WriteObjectPointer(obj, type, STR("AssociatedGod"), godObj, godClass);
        }
    }
    if (patch.OwningPerk) {
        auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
        auto* perkObj = ActorHelper::ResolveObject(PS::ToWideSafe(*patch.OwningPerk));
        if (!perkObj || (perkClass && !perkObj->IsA(perkClass)))
            throw std::runtime_error("OwningPerk '" + *patch.OwningPerk + "' could not be loaded");
        (void)LinkPrayerOwningPerk(obj, perkObj, true);
    }
    obj->SetRootSet();
}

inline RC::Unreal::UObject* BuildPrayerUnlockPerk(const PS::PrayerDefinitions::NewPrayer& prayer,
                                                  std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    if (!prayer.Unlock) return nullptr;
    const auto& unlock = *prayer.Unlock;
    auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
    auto* skillClass = Detail::FindClass(TEXT("/Script/Dominion.SkillData"));
    auto* prayerClass = Detail::FindClass(TEXT("/Script/Dominion.PrayerDataAsset"));
    auto* modClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkModule_Prayer"));
    if (!perkClass || !skillClass || !prayerClass || !modClass)
        throw std::runtime_error("Required SkillPerkData / SkillPerkModule_Prayer classes not found");

    auto* skillObj = ActorHelper::ResolveObject(PS::ToWideSafe(unlock.Skill));
    if (!skillObj || !skillObj->IsA(skillClass))
        throw std::runtime_error("Unlock Skill '" + unlock.Skill + "' could not be loaded");
    auto* prayerObj = ActorHelper::ResolveObject(PS::ToWideSafe(prayer.Path));
    if (!prayerObj || !prayerObj->IsA(prayerClass))
        throw std::runtime_error("Prayer '" + prayer.Path + "' was not built before unlock perk creation");

    auto* package = Detail::FindOrCreatePackage(unlock.PerkPath);
    const auto objectName = Detail::LeafName(unlock.PerkPath);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(perkClass, package, objectName.c_str(), true)) {
        if (createdObjects.contains(existing)) return existing;
        throw std::runtime_error("Unlock perk '" + unlock.PerkPath + "' already exists");
    }

    FStaticConstructObjectParameters params(perkClass, package);
    params.Name = FName(objectName, FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    auto* perkObj = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!perkObj || perkObj->GetClassPrivate() != perkClass || perkObj->GetOuterPrivate() != package)
        throw std::runtime_error("auto-perk SkillPerkData could not be constructed");
    perkObj->SetRootSet();
    createdObjects.insert(perkObj);
    try {
        auto* type = perkObj->GetClassPrivate();
        const auto set = [&](UObject* target, const RC::StringType& name, const nlohmann::json& value) {
            PropertyHelper::CopyJsonValueToContainer(target, Detail::CheckedField(target->GetClassPrivate(), name), value);
        };
        const auto writeText = [&](const RC::StringType& name, const std::string& value) {
            auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
            if (!prop) throw std::runtime_error("SkillPerkData." + RC::to_string(name) + " is not FText");
            VendorCategoryText::Write(perkObj, prop, value);
        };
        set(perkObj, STR("PersistenceID"), unlock.PerkPersistenceID);
        set(perkObj, STR("InternalName"), unlock.PerkInternalName);
        writeText(STR("PerkName"), unlock.PerkName);
        if (!unlock.Description.empty()) writeText(STR("PerkDescription"), unlock.Description);
        set(perkObj, STR("PerkUnlockInfo"), nlohmann::json{{"AssociatedSkill", RC::to_string(skillObj->GetPathName())}, {"RequiredSkillLevel", unlock.Level}});
        auto icon = unlock.Icon;
        if (!Detail::ResolveLoadedTexture(icon)) icon = PS::SkillDefinitions::DefaultPerkIcon;
        set(perkObj, STR("SkillPerkImage"), icon);
        if (unlock.Video) {
            if (!BinkVideoResolver::ApplyToSkillPerk(perkObj, *unlock.Video, prayer.Owner))
                PS::Log<RC::LogLevel::Warning>(STR("[PRAYERS][UNLOCK] prayer '{}': Video '{}' could not be attached to PerkUsageVideo.\n"),
                    PS::ToWideSafe(prayer.Path), PS::ToWideSafe(unlock.Video->Path));
        }
        FStaticConstructObjectParameters modParams(modClass, perkObj);
        modParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Transactional);
        auto* modObj = UObjectGlobals::StaticConstructObject<UObject*>(modParams);
        if (!modObj || modObj->GetOuterPrivate() != perkObj)
            throw std::runtime_error("SkillPerkModule_Prayer could not be constructed");
        Detail::WriteObjectPointer(modObj, modObj->GetClassPrivate(), STR("PrayerData"), prayerObj, prayerClass);
        set(perkObj, STR("PerkModules"), nlohmann::json::array({RC::to_string(modObj->GetPathName())}));
        (void)LinkPrayerOwningPerk(prayerObj, perkObj, true);
    } catch (...) {
        createdObjects.erase(perkObj);
        perkObj->ClearRootSet();
        throw;
    }
    return perkObj;
}

} // namespace DragonWilds::PrayerRuntime
