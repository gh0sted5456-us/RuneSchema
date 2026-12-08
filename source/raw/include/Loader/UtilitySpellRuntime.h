#pragma once
// Runtime construction, patching, perk back-linking, and UtilityMagicSettings wiring
// for the `spells` loader and cooked `UtilitySpells` assets.
// Runs on the registrar startup thread (GameInstanceInit) before world entry.
#include "Core/SpellDefinitions.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/RegistryEnrollment.h"
#include "Core/NetworkIdentityPlan.h"
#include "Core/NetworkIdentityState.h"
#include "Loader/BinkVideoResolver.h"
#include "Loader/VendorCategoryText.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FMapProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/Property/NumericPropertyTypes.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Helpers/String.hpp"
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace DragonWilds::UtilitySpellRuntime {

namespace Detail {

inline bool DetailLog() {
    const auto* config = PS::PSConfig::Get();
    return config && config->IsLoaderLoggingEnabled("spells");
}

inline RC::Unreal::UClass* FindClass(const RC::Unreal::TCHAR* path) {
    return UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path, false);
}

inline RC::Unreal::UClass* FindFirstClass(const RC::Unreal::TCHAR* primary, const RC::Unreal::TCHAR* legacy = nullptr) {
    if (auto* found = FindClass(primary)) return found;
    return legacy ? FindClass(legacy) : nullptr;
}

inline RC::Unreal::FProperty* FindStructField(RC::Unreal::UStruct* owner, const RC::Unreal::TCHAR* name) {
    using namespace RC::Unreal;
    if (!owner) return nullptr;
    if (auto* prop = owner->GetPropertyByNameInChain(name)) return prop;
    return owner->FindProperty(FName(name, FNAME_Find));
}

inline RC::Unreal::FProperty* CheckedField(RC::Unreal::UStruct* owner, const RC::StringType& name,
                                           const RC::Unreal::TCHAR* legacyName = nullptr) {
    using namespace RC::Unreal;
    auto* property = FindStructField(owner, name.c_str());
    if (!property && legacyName) property = FindStructField(owner, legacyName);
    if (!property || property->GetArrayDim() != 1 || !ReflectedContract::Fits(property, owner->GetPropertiesSize()))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " changed");
    return property;
}

inline void WriteEnum(void* container, RC::Unreal::UStruct* owner, const RC::StringType& name, std::int64_t value,
                      const RC::Unreal::TCHAR* legacyName = nullptr) {
    using namespace RC::Unreal;
    auto* prop = CheckedField(owner, name, legacyName);
    void* ptr = prop->ContainerPtrToValuePtr<void>(container);
    if (auto* enumProp = CastField<FEnumProperty>(prop)) {
        const auto size = enumProp->GetElementSize();
        if (size == 1) { const auto v = static_cast<std::uint8_t>(value); std::memcpy(ptr, &v, 1); return; }
        if (size == 4) { const auto v = static_cast<std::int32_t>(value); std::memcpy(ptr, &v, 4); return; }
        if (size == 8) { std::memcpy(ptr, &value, 8); return; }
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " has unsupported enum size");
    }
    if (auto* byteProp = CastField<FByteProperty>(prop)) {
        const auto v = static_cast<std::uint8_t>(value);
        std::memcpy(ptr, &v, 1);
        return;
    }
    throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " is not an enum property");
}

inline void WriteObjectPointer(void* container, RC::Unreal::UStruct* owner, const RC::StringType& name,
                               RC::Unreal::UObject* target, RC::Unreal::UClass* expectedClass = nullptr,
                               const RC::Unreal::TCHAR* legacyName = nullptr) {
    using namespace RC::Unreal;
    auto* prop = CastField<FObjectProperty>(CheckedField(owner, name, legacyName));
    if (!prop || prop->GetElementSize() != sizeof(UObject*))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " is not a plain object pointer");
    if (target && expectedClass && !target->IsA(expectedClass))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " target has wrong class");
    void* ptr = prop->ContainerPtrToValuePtr<void>(container);
    std::memcpy(ptr, &target, sizeof(target));
}

inline RC::Unreal::UObject* ReadObjectPointer(void* container, RC::Unreal::UStruct* owner, const RC::StringType& name) {
    using namespace RC::Unreal;
    auto* prop = CastField<FObjectPropertyBase>(FindStructField(owner, name.c_str()));
    if (!prop || prop->GetArrayDim() != 1 || !ReflectedContract::Fits(prop, owner->GetPropertiesSize())) return nullptr;
    return prop->GetObjectPropertyValue(prop->ContainerPtrToValuePtr<void>(container));
}

inline RC::Unreal::UObject* LoadSoftObjectField(RC::Unreal::UObject* owner, const RC::StringType& fieldName,
                                                const char* fallbackPath) {
    using namespace RC::Unreal;
    if (owner) {
        if (auto* prop = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(owner->GetClassPrivate(), fieldName.c_str()));
            prop && prop->GetArrayDim() == 1 && ReflectedContract::Fits(prop, owner->GetClassPrivate()->GetPropertiesSize())) {
            const auto* softPtr = prop->ContainerPtrToValuePtr<UECustom::TSoftObjectPtr<UObject>>(owner);
            if (softPtr) {
                if (auto* loaded = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(*softPtr)) return loaded;
            }
        }
    }
    if (fallbackPath && *fallbackPath) {
        if (auto* resolved = ActorHelper::ResolveObject(PS::ToWideSafe(fallbackPath))) return resolved;
        UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(PS::ToWideSafe(fallbackPath))};
        return UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
    }
    return nullptr;
}

inline RC::Unreal::UObject* ResolveLoadedTexture(const std::string& path) {
    using namespace RC::Unreal;
    auto* textureClass = FindClass(TEXT("/Script/Engine.Texture2D"));
    UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(PS::ToWideSafe(path))};
    auto* loaded = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
    if (!loaded || (textureClass && !loaded->IsA(textureClass))) return nullptr;
    return loaded;
}

inline RC::Unreal::UObject* ConstructModule(RC::Unreal::UObject* outer, const RC::Unreal::TCHAR* classPath,
                                            const RC::Unreal::TCHAR* legacyClassPath = nullptr,
                                            RC::Unreal::UObject* templateObj = nullptr) {
    using namespace RC::Unreal;
    auto* moduleClass = FindFirstClass(classPath, legacyClassPath);
    if (!moduleClass) throw std::runtime_error("spell module class " + RC::to_string(classPath) + " not found");
    FStaticConstructObjectParameters params(moduleClass, outer);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Transactional);
    if (templateObj) params.Template = templateObj;
    auto* instance = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!instance || instance->GetOuterPrivate() != outer)
        throw std::runtime_error("spell module " + RC::to_string(classPath) + " could not be constructed");
    return instance;
}

inline void PopulateCostItemsModule(RC::Unreal::UObject* modObj, const std::vector<PS::SpellDefinitions::RuneCostEntry>& cost) {
    using namespace RC::Unreal;
    auto items = nlohmann::json::array();
    for (const auto& entry : cost) {
        auto* itemObj = ActorHelper::ResolveObject(PS::ToWideSafe(entry.Item));
        if (!itemObj) throw std::runtime_error("RuneCost item '" + entry.Item + "' could not be loaded");
        items.push_back({{"ItemData", RC::to_string(itemObj->GetPathName())}, {"Count", entry.Count}});
    }
    PropertyHelper::CopyJsonValueToContainer(modObj, CheckedField(modObj->GetClassPrivate(), STR("ItemsCostInfo")), items);
}

inline void PopulateCostStaminaModule(RC::Unreal::UObject* modObj, double amount) {
    PropertyHelper::CopyJsonValueToContainer(modObj, CheckedField(modObj->GetClassPrivate(), STR("Amount")), static_cast<float>(amount));
}

inline void PopulateDurationModule(RC::Unreal::UObject* modObj, double duration) {
    PropertyHelper::CopyJsonValueToContainer(modObj, CheckedField(modObj->GetClassPrivate(), STR("Duration")), static_cast<float>(duration));
}

inline void PopulateCastXPEventModule(RC::Unreal::UObject* modObj, const PS::SpellDefinitions::CastXPEventSpec& xp) {
    using namespace RC::Unreal;
    auto* table = ActorHelper::ResolveObject(PS::ToWideSafe(xp.DataTable));
    if (!table) throw std::runtime_error("CastXPEvent DataTable '" + xp.DataTable + "' could not be loaded");
    PropertyHelper::CopyJsonValueToContainer(modObj, CheckedField(modObj->GetClassPrivate(), STR("ActivationXpEvent"), TEXT("CastXpEvent")),
        nlohmann::json{{"DataTable", RC::to_string(table->GetPathName())}, {"RowName", xp.RowName}});
}

inline void WriteModulesArray(RC::Unreal::UObject* spellObject, const std::vector<RC::Unreal::UObject*>& modules) {
    using namespace RC::Unreal;
    auto* modulesStructProp = CastField<FStructProperty>(CheckedField(spellObject->GetClassPrivate(), STR("Modules")));
    auto* innerStruct = modulesStructProp ? modulesStructProp->GetStruct().Get() : nullptr;
    auto* arrayProp = innerStruct ? CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(innerStruct, TEXT("Modules"))) : nullptr;
    auto* wrapperProp = arrayProp ? CastField<FStructProperty>(arrayProp->GetInner()) : nullptr;
    auto* wrapperStruct = wrapperProp ? wrapperProp->GetStruct().Get() : nullptr;
    auto* modulePtrProp = wrapperStruct ? CastField<FObjectProperty>(PropertyHelper::GetPropertyByName(wrapperStruct, TEXT("Module"))) : nullptr;
    if (!modulesStructProp || !arrayProp || !wrapperProp || !modulePtrProp || modulePtrProp->GetElementSize() != sizeof(UObject*))
        throw std::runtime_error("DominionSpellData.Modules.Modules.Module layout changed");

    void* containerPtr = modulesStructProp->ContainerPtrToValuePtr<void>(spellObject);
    auto* scriptArray = arrayProp->ContainerPtrToValuePtr<FScriptArray>(containerPtr);
    UECustom::FScriptArrayHelper helper(scriptArray, arrayProp);
    helper.Empty();
    for (auto* mod : modules) {
        if (!mod) continue;
        UECustom::FManagedValue elem;
        helper.InitializeValue(elem);
        void* fieldPtr = modulePtrProp->ContainerPtrToValuePtr<void>(elem.GetData());
        std::memcpy(fieldPtr, &mod, sizeof(mod));
        helper.Add(elem);
    }
}

inline std::vector<RC::Unreal::UObject*> ReadModulesArray(RC::Unreal::UObject* spellObject) {
    using namespace RC::Unreal;
    std::vector<UObject*> result;
    auto* modulesStructProp = CastField<FStructProperty>(PropertyHelper::GetPropertyByName(spellObject->GetClassPrivate(), TEXT("Modules")));
    auto* innerStruct = modulesStructProp ? modulesStructProp->GetStruct().Get() : nullptr;
    auto* arrayProp = innerStruct ? CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(innerStruct, TEXT("Modules"))) : nullptr;
    auto* wrapperProp = arrayProp ? CastField<FStructProperty>(arrayProp->GetInner()) : nullptr;
    auto* wrapperStruct = wrapperProp ? wrapperProp->GetStruct().Get() : nullptr;
    auto* modulePtrProp = wrapperStruct ? CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(wrapperStruct, TEXT("Module"))) : nullptr;
    if (!modulesStructProp || !arrayProp || !wrapperProp || !modulePtrProp) return result;

    void* containerPtr = modulesStructProp->ContainerPtrToValuePtr<void>(spellObject);
    auto* scriptArray = arrayProp->ContainerPtrToValuePtr<FScriptArray>(containerPtr);
    const auto elemSize = wrapperProp->GetElementSize();
    auto* base = static_cast<std::uint8_t*>(scriptArray->GetData());
    if (!base || elemSize <= 0) return result;
    for (int32 i = 0; i < scriptArray->Num(); ++i) {
        auto* mod = modulePtrProp->GetObjectPropertyValue(modulePtrProp->ContainerPtrToValuePtr<void>(base + static_cast<std::size_t>(i) * elemSize));
        if (mod) result.push_back(mod);
    }
    return result;
}

// Clones any module not already owned by `spellObject` (so patching a cloned spell never mutates its template),
// then applies optional RuneCost / StaminaCost / Duration / CastXPEvent patches cleanly.
inline void PatchSpellModules(RC::Unreal::UObject* spellObject,
                              const std::optional<std::vector<PS::SpellDefinitions::RuneCostEntry>>& runeCost,
                              const std::optional<double>& staminaCost,
                              const std::optional<double>& duration,
                              const std::optional<PS::SpellDefinitions::CastXPEventSpec>& castXpEvent) {
    using namespace RC::Unreal;
    if (!runeCost && !staminaCost && !duration && !castXpEvent) return;
    auto modules = ReadModulesArray(spellObject);
    // Ensure every retained module is owned by spellObject before mutating any of them.
    for (auto*& mod : modules) {
        if (mod && mod->GetOuterPrivate() != spellObject) {
            FStaticConstructObjectParameters dupParams(mod->GetClassPrivate(), spellObject);
            dupParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Transactional);
            dupParams.Template = mod;
            if (auto* copy = UObjectGlobals::StaticConstructObject<UObject*>(dupParams)) mod = copy;
        }
    }
    auto* costItemsClass = FindFirstClass(TEXT("/Script/Dominion.AbilityModule_CostItems"), TEXT("/Script/Dominion.SpellModule_CostItems"));
    auto* costStaminaClass = FindFirstClass(TEXT("/Script/Dominion.AbilityModule_CostStamina"), TEXT("/Script/Dominion.SpellModule_CostStamina"));
    auto* durationClass = FindFirstClass(TEXT("/Script/Dominion.AbilityModule_ExpireAfterDuration"), TEXT("/Script/Dominion.SpellModule_ExpireAfterDuration"));
    auto* castClass = FindFirstClass(TEXT("/Script/Dominion.AbilityModule_Activate"), TEXT("/Script/Dominion.SpellModule_Cast"));

    if (runeCost.has_value()) {
        if (runeCost->empty()) {
            std::erase_if(modules, [&](UObject* m) { return costItemsClass && m && m->IsA(costItemsClass); });
        } else {
            UObject* target = nullptr;
            for (auto* m : modules) if (costItemsClass && m && m->IsA(costItemsClass)) { target = m; break; }
            if (!target) {
                target = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_CostItems"), TEXT("/Script/Dominion.SpellModule_CostItems"));
                modules.push_back(target);
            }
            PopulateCostItemsModule(target, *runeCost);
        }
    }
    if (staminaCost.has_value()) {
        if (*staminaCost <= 0.0) {
            std::erase_if(modules, [&](UObject* m) { return costStaminaClass && m && m->IsA(costStaminaClass); });
        } else {
            UObject* target = nullptr;
            for (auto* m : modules) if (costStaminaClass && m && m->IsA(costStaminaClass)) { target = m; break; }
            if (!target) {
                target = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_CostStamina"), TEXT("/Script/Dominion.SpellModule_CostStamina"));
                modules.push_back(target);
            }
            PopulateCostStaminaModule(target, *staminaCost);
        }
    }
    if (duration.has_value()) {
        UObject* target = nullptr;
        for (auto* m : modules) if (durationClass && m && m->IsA(durationClass)) { target = m; break; }
        if (!target) {
            target = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_ExpireAfterDuration"), TEXT("/Script/Dominion.SpellModule_ExpireAfterDuration"));
            modules.push_back(target);
        }
        PopulateDurationModule(target, *duration);
    }
    if (castXpEvent.has_value()) {
        UObject* target = nullptr;
        for (auto* m : modules) if (castClass && m && m->IsA(castClass)) { target = m; break; }
        if (!target) {
            target = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_Activate"), TEXT("/Script/Dominion.SpellModule_Cast"));
            modules.push_back(target);
        }
        PopulateCastXPEventModule(target, *castXpEvent);
    }
    WriteModulesArray(spellObject, modules);
}

inline void RebuildSpellModules(RC::Unreal::UObject* spellObject, const PS::SpellDefinitions::NewSpell& spell) {
    using namespace RC::Unreal;
    std::vector<UObject*> modules;

    if (spell.RuneCost && !spell.RuneCost->empty()) {
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_CostItems"), TEXT("/Script/Dominion.SpellModule_CostItems"));
        PopulateCostItemsModule(mod, *spell.RuneCost);
        modules.push_back(mod);
    }
    if (spell.StaminaCost && *spell.StaminaCost > 0.0) {
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_CostStamina"), TEXT("/Script/Dominion.SpellModule_CostStamina"));
        PopulateCostStaminaModule(mod, *spell.StaminaCost);
        modules.push_back(mod);
    }
    if (spell.CastXPEvent) {
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_Activate"), TEXT("/Script/Dominion.SpellModule_Cast"));
        PopulateCastXPEventModule(mod, *spell.CastXPEvent);
        modules.push_back(mod);
    }
    if (spell.Duration) {
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_ExpireAfterDuration"), TEXT("/Script/Dominion.SpellModule_ExpireAfterDuration"));
        PopulateDurationModule(mod, *spell.Duration);
        modules.push_back(mod);
    }
    auto* geBase = FindClass(TEXT("/Script/Dominion.DominionGameplayEffectData"));
    for (const auto& eff : spell.Effects) {
        auto* effClass = ActorHelper::ResolveClass(PS::ToWideSafe(eff.Effect));
        if (!effClass || (geBase && !effClass->IsChildOf(geBase)))
            throw std::runtime_error("Effect '" + eff.Effect + "' is not a loaded DominionGameplayEffectData class");
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_GameplayEffect"), TEXT("/Script/Dominion.SpellModule_GameplayEffect"));
        WriteObjectPointer(mod, mod->GetClassPrivate(), STR("GameplayEffect"), effClass);
        WriteEnum(mod, mod->GetClassPrivate(), STR("GameplayEffectAbilityTarget"), eff.Target, TEXT("GameplayEffectSpellTarget"));
        PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("bIgnoreAbilityOwner"), TEXT("bIgnoreSpellOwner")), eff.IgnoreOwner);
        PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("bRemoveEffectsOnShutDown")), eff.RemoveOnShutdown);
        PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("bRemoveEffectsWithSameDataBeforeApplying")), eff.RemoveSameBeforeApply);
        // Set Triggers.bHasStateTrigger = true and Triggers.StateTrigger = eff.StateTrigger
        auto* triggersProp = CastField<FStructProperty>(CheckedField(mod->GetClassPrivate(), STR("Triggers")));
        if (triggersProp && triggersProp->GetStruct().Get()) {
            void* trigPtr = triggersProp->ContainerPtrToValuePtr<void>(mod);
            PropertyHelper::CopyJsonValueToContainer(trigPtr, CheckedField(triggersProp->GetStruct().Get(), STR("bHasStateTrigger")), true);
            WriteEnum(trigPtr, triggersProp->GetStruct().Get(), STR("StateTrigger"), eff.StateTrigger);
        }
        modules.push_back(mod);
    }
    if (!spell.UtilitySpellClass.empty()) {
        auto* utilityBase = FindClass(TEXT("/Script/Dominion.UtilitySpell"));
        auto* utilityCls = ActorHelper::ResolveClass(PS::ToWideSafe(spell.UtilitySpellClass));
        if (!utilityCls || (utilityBase && !utilityCls->IsChildOf(utilityBase)))
            throw std::runtime_error("UtilitySpellClass '" + spell.UtilitySpellClass + "' is not a loaded UtilitySpell class");
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_UtilityMagic"), TEXT("/Script/Dominion.SpellModule_UtilityMagic"));
        PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("UtilitySpellClass")),
            RC::to_string(utilityCls->GetPathName()));
        modules.push_back(mod);
    }
    if (!spell.BlueprintGraphClass.empty()) {
        auto* graphBase = FindFirstClass(TEXT("/Script/Dominion.AbilityModuleBlueprintGraph"), TEXT("/Script/Dominion.SpellModuleBlueprintGraph"));
        auto* graphCls = ActorHelper::ResolveClass(PS::ToWideSafe(spell.BlueprintGraphClass));
        if (!graphCls || (graphBase && !graphCls->IsChildOf(graphBase)))
            throw std::runtime_error("BlueprintGraphClass '" + spell.BlueprintGraphClass + "' is not a loaded AbilityModuleBlueprintGraph class");
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_Blueprint"), TEXT("/Script/Dominion.SpellModule_Blueprint"));
        WriteObjectPointer(mod, mod->GetClassPrivate(), STR("BlueprintGraphClass"), graphCls);
        modules.push_back(mod);
    }
    if (spell.SpawnActor) {
        auto* actorBase = FindClass(TEXT("/Script/Engine.Actor"));
        auto* actorCls = ActorHelper::ResolveClass(PS::ToWideSafe(spell.SpawnActor->ActorClass));
        if (!actorCls || (actorBase && !actorCls->IsChildOf(actorBase)))
            throw std::runtime_error("SpawnActor.ActorClass '" + spell.SpawnActor->ActorClass + "' is not a loaded Actor class");
        if (spell.SpawnActor->Lifespan > 0.0) {
            auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_SpawnActorAsync"), TEXT("/Script/Dominion.SpellModule_SpawnActorAsync"));
            WriteObjectPointer(mod, mod->GetClassPrivate(), STR("ActorClass"), actorCls);
            PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("SpawnActorLifespan")),
                static_cast<float>(spell.SpawnActor->Lifespan));
            modules.push_back(mod);
        } else {
            auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_SpawnActor"), TEXT("/Script/Dominion.SpellModule_SpawnActor"));
            WriteObjectPointer(mod, mod->GetClassPrivate(), STR("ActorClass"), actorCls);
            PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("bShouldAttach")), spell.SpawnActor->Attach);
            PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("bUseAbilityTargetTransform"), TEXT("bUseSpellTargetTransform")), spell.SpawnActor->UseTargetTransform);
            modules.push_back(mod);
        }
    }
    if (spell.SpawnVFX) {
        auto* actorBase = FindClass(TEXT("/Script/Engine.Actor"));
        auto* vfxCls = ActorHelper::ResolveClass(PS::ToWideSafe(spell.SpawnVFX->ActorClass));
        if (!vfxCls || (actorBase && !vfxCls->IsChildOf(actorBase)))
            throw std::runtime_error("SpawnVFX.ActorClass '" + spell.SpawnVFX->ActorClass + "' is not a loaded Actor class");
        auto* mod = ConstructModule(spellObject, TEXT("/Script/Dominion.AbilityModule_SpawnVFX"), TEXT("/Script/Dominion.SpellModule_SpawnVFX"));
        WriteObjectPointer(mod, mod->GetClassPrivate(), STR("ModularAbilityVFXActorClass"), vfxCls, nullptr, TEXT("SpellVFXActorClass"));
        PropertyHelper::CopyJsonValueToContainer(mod, CheckedField(mod->GetClassPrivate(), STR("bShouldBlockExpiration")), spell.SpawnVFX->BlockExpiration);
        modules.push_back(mod);
    }

    WriteModulesArray(spellObject, modules);
}

} // namespace Detail

// Wires UtilitySpellData::OwningPerk -> perkObject when currently unset (or owned by a created perk).
// Returns true if written or already pointing to perkObject.
inline bool LinkSpellOwningPerk(RC::Unreal::UObject* spellObject, RC::Unreal::UObject* perkObject,
                                const std::set<RC::Unreal::UObject*>& createdPerks) {
    using namespace RC::Unreal;
    if (!spellObject || !perkObject) return false;
    auto* spellClass = Detail::FindClass(TEXT("/Script/Dominion.UtilitySpellData"));
    auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
    if (!spellClass || !perkClass || !spellObject->IsA(spellClass) || !perkObject->IsA(perkClass)) return false;
    auto* current = Detail::ReadObjectPointer(spellObject, spellObject->GetClassPrivate(), STR("OwningPerk"));
    if (current == perkObject) return true;
    if (current && !createdPerks.contains(current)) return false;
    try {
        Detail::WriteObjectPointer(spellObject, spellObject->GetClassPrivate(), STR("OwningPerk"), perkObject, perkClass);
        return true;
    } catch (...) {
        return false;
    }
}

// Convenience overload accepting a spell path string.
inline bool LinkSpellOwningPerkByPath(const std::string& spellPath, RC::Unreal::UObject* perkObject,
                                      const std::set<RC::Unreal::UObject*>& createdPerks) {
    if (spellPath.empty() || !perkObject) return false;
    auto* spellObject = ActorHelper::ResolveObject(PS::ToWideSafe(spellPath));
    return LinkSpellOwningPerk(spellObject, perkObject, createdPerks);
}

// Inspects enrolled cooked SkillPerkData assets; if a perk unlocks a UtilitySpellData via
// SkillPerkModule_Spell and that spell has no OwningPerk, back-links it so the Spellbook groups it cleanly.
inline std::size_t BacklinkCookedSkillPerkSpells(const std::vector<std::string>& perkPaths,
                                                 const std::set<RC::Unreal::UObject*>& createdPerks) {
    using namespace RC::Unreal;
    auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
    auto* spellModClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkModule_Spell"));
    if (!perkClass || !spellModClass) return 0;
    std::size_t linked = 0;
    for (const auto& path : perkPaths) {
        auto* perk = ActorHelper::ResolveObject(PS::ToWideSafe(path));
        if (!perk || !perk->IsA(perkClass)) continue;
        auto* listProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(perk->GetClassPrivate(), TEXT("PerkModules")));
        auto* innerObj = listProp ? CastField<FObjectPropertyBase>(listProp->GetInner()) : nullptr;
        if (!listProp || !innerObj || !ReflectedContract::Fits(listProp, perk->GetClassPrivate()->GetPropertiesSize())) continue;
        auto* array = listProp->ContainerPtrToValuePtr<FScriptArray>(perk);
        auto* data = static_cast<std::uint8_t*>(array->GetData());
        const auto elemSize = innerObj->GetElementSize();
        if (!data || elemSize <= 0) continue;
        for (int32 i = 0; i < array->Num(); ++i) {
            auto* mod = innerObj->GetObjectPropertyValue(data + static_cast<std::size_t>(i) * elemSize);
            if (!mod || !mod->IsA(spellModClass)) continue;
            auto* spell = Detail::ReadObjectPointer(mod, mod->GetClassPrivate(), STR("SpellData"));
            if (spell && !Detail::ReadObjectPointer(spell, spell->GetClassPrivate(), STR("OwningPerk"))) {
                if (LinkSpellOwningPerk(spell, perk, createdPerks)) ++linked;
            }
        }
    }
    return linked;
}

// Builds one JSON NewSpell as a cloned UtilitySpellData rooted at /Game/RuneSchema/<Mod>/Spells/USD_<Id>.
inline RC::Unreal::UObject* BuildNewSpell(const PS::SpellDefinitions::NewSpell& spell,
                                          std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* spellClass = Detail::FindClass(TEXT("/Script/Dominion.UtilitySpellData"));
    auto* packageClass = Detail::FindClass(TEXT("/Script/CoreUObject.Package"));
    if (!spellClass || !packageClass) throw std::runtime_error("UtilitySpellData or Package class not found");
    const auto wide = PS::ToWideSafe(spell.Path);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wide.c_str(), false)) {
        if (!createdObjects.contains(existing)) throw std::runtime_error("its path is already used by another object");
        return existing;
    }
    auto* source = ActorHelper::ResolveObject(PS::ToWideSafe(spell.Template));
    if (!source || !source->IsA(spellClass) || source->HasAnyFlags(static_cast<EObjectFlags>(
            RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
        throw std::runtime_error("Template '" + spell.Template + "' is not a loaded UtilitySpellData");

    const auto dot = wide.rfind(TEXT('.'));
    if (dot == RC::StringType::npos) throw std::runtime_error("malformed spell path");
    const auto packagePath = wide.substr(0, dot), objectName = wide.substr(dot + 1);
    auto* package = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, packagePath.c_str(), false);
    if (package && !package->IsA(packageClass)) throw std::runtime_error("its package path is used by a non-package object");
    if (!package) {
        FStaticConstructObjectParameters pkgParams(packageClass, nullptr);
        pkgParams.Name = FName(packagePath, FNAME_Add);
        pkgParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
        package = UObjectGlobals::StaticConstructObject<UObject*>(pkgParams);
        if (!package) throw std::runtime_error("its package could not be created");
        package->SetRootSet();
    }
    FStaticConstructObjectParameters params(spellClass, package);
    params.Name = FName(objectName, FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    params.Template = source;
    auto* object = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!object || object->GetClassPrivate() != spellClass || object->GetOuterPrivate() != package)
        throw std::runtime_error("the UtilitySpellData could not be constructed");
    object->SetRootSet();
    createdObjects.insert(object);
    try {
        auto* type = object->GetClassPrivate();
        const auto set = [&](const RC::StringType& name, const nlohmann::json& value,
                             const RC::Unreal::TCHAR* legacyName = nullptr) {
            PropertyHelper::CopyJsonValueToContainer(object, Detail::CheckedField(type, name, legacyName), value);
        };
        const auto writeText = [&](const RC::StringType& name, const std::string& value) {
            auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
            if (!prop) throw std::runtime_error("UtilitySpellData." + RC::to_string(name) + " is no longer text");
            VendorCategoryText::Write(object, prop, value);
        };
        const auto clearIfPresent = [&](const RC::StringType& name) {
            if (auto* prop = PropertyHelper::GetPropertyByName(type, name.c_str());
                prop && ReflectedContract::Fits(prop, type->GetPropertiesSize()))
                prop->ClearValue(prop->ContainerPtrToValuePtr<void>(object));
        };

        // Never carry the template's perk/modifier ownership onto a new spell.
        clearIfPresent(STR("OwningPerk"));
        clearIfPresent(STR("CooldownModifierPerk"));
        clearIfPresent(STR("SkillPerkRequiredForUpgradedMontage"));
        clearIfPresent(STR("RequiredPerkForMaxPlacementDistanceOverride"));
        if (spell.RebuildsModules()) {
            clearIfPresent(STR("ActivationRequirementsStrategy"));
            clearIfPresent(STR("SpecialRequirementsStrategy"));
            clearIfPresent(STR("SpecialRequirementsText"));
        }

        set(STR("PersistenceID"), spell.PersistenceID);
        set(STR("InternalName"), spell.InternalName);
        writeText(STR("SpellDisplayName"), spell.Name);
        if (!spell.SpecialRequirementsText.empty()) writeText(STR("SpecialRequirementsText"), spell.SpecialRequirementsText);

        if (!spell.Icon.empty()) {
            if (Detail::ResolveLoadedTexture(spell.Icon)) set(STR("SpellIcon"), spell.Icon);
            else PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][NEW] spell '{}': Icon '{}' is not a loaded texture; template icon kept.\n"), wide, PS::ToWideSafe(spell.Icon));
        }
        if (!spell.TagIcon.empty()) {
            if (Detail::ResolveLoadedTexture(spell.TagIcon)) set(STR("SpellTagIcon"), spell.TagIcon);
            else PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][NEW] spell '{}': TagIcon '{}' is not a loaded texture; template tag icon kept.\n"), wide, PS::ToWideSafe(spell.TagIcon));
        }

        if (spell.Cooldown) set(STR("CooldownDuration"), static_cast<float>(*spell.Cooldown));
        if (spell.CastType) Detail::WriteEnum(object, type, STR("CastType"), *spell.CastType);
        if (spell.NeedsUnlocking) set(STR("bNeedsUnlocking"), *spell.NeedsUnlocking);
        if (spell.AllowWhileFalling) set(STR("bAllowActivationWhileFalling"), *spell.AllowWhileFalling, TEXT("bAllowCastingWhileFalling"));
        if (spell.BlockInventoryDuringCast) set(STR("bBlockInventoryDuringExecution"), *spell.BlockInventoryDuringCast, TEXT("bBlockInventoryDuringCast"));
        if (spell.ContinuouslyCast) set(STR("bRepeats"), *spell.ContinuouslyCast, TEXT("bContinuouslyCast"));
        if (spell.CenterOnCaster) set(STR("bCenterOnCaster"), *spell.CenterOnCaster);
        if (spell.AlwaysPlaceOnSurface) set(STR("bAlwaysTryToPlaceOnSurface"), *spell.AlwaysPlaceOnSurface);
        if (spell.RotateVisualizationWithAim) set(STR("bRotateSpellPlacementVisualisationWithAim"), *spell.RotateVisualizationWithAim);
        if (!spell.PlacementActorClass.empty()) {
            auto* visCls = ActorHelper::ResolveClass(PS::ToWideSafe(spell.PlacementActorClass));
            if (!visCls) throw std::runtime_error("PlacementActorClass '" + spell.PlacementActorClass + "' could not be loaded");
            set(STR("PlacementActorClass"), RC::to_string(visCls->GetPathName()));
        }
        if (spell.PlacementAdjustment) Detail::WriteEnum(object, type, STR("PlacementAdjustmentType"), *spell.PlacementAdjustment);
        if (spell.MaxPlacementDistance) {
            set(STR("bOverrideMaxPlacementDistanceFromCamera"), true);
            set(STR("MaxPlacementDistanceFromCamera"), static_cast<float>(*spell.MaxPlacementDistance));
        }
        if (spell.DistanceAboveGround) set(STR("DistanceAboveGroundToPlaceSpell"), static_cast<float>(*spell.DistanceAboveGround));
        if (!spell.BlockingTags.empty()) set(STR("BlockingTags"), spell.BlockingTags);
        if (!spell.NotifyFailedSpecialRequirements.empty()) set(STR("NotifyFailedSpecialRequirements"), spell.NotifyFailedSpecialRequirements);
        if (!spell.OwningPerk.empty()) {
            auto* perk = ActorHelper::ResolveObject(PS::ToWideSafe(spell.OwningPerk));
            auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
            if (perk && perkClass && perk->IsA(perkClass))
                Detail::WriteObjectPointer(object, type, STR("OwningPerk"), perk, perkClass);
            else
                PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][NEW] spell '{}': OwningPerk '{}' is not loaded yet; will retry after perks.\n"),
                    wide, PS::ToWideSafe(spell.OwningPerk));
        }

        if (spell.RebuildsModules()) {
            Detail::RebuildSpellModules(object, spell);
        } else {
            Detail::PatchSpellModules(object, spell.RuneCost, spell.StaminaCost, spell.Duration, spell.CastXPEvent);
        }
    } catch (...) {
        createdObjects.erase(object);
        object->ClearRootSet();
        throw;
    }
    return object;
}

// Builds the auto-generated SkillPerkData for a NewSpell that declared an `Unlock` block,
// and back-links UtilitySpellData::OwningPerk to it.
inline RC::Unreal::UObject* BuildSpellUnlockPerk(const PS::SpellDefinitions::NewSpell& spell,
                                                 std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    if (!spell.Unlock) return nullptr;
    const auto& unlock = *spell.Unlock;
    auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
    auto* packageClass = Detail::FindClass(TEXT("/Script/CoreUObject.Package"));
    auto* skillClass = Detail::FindClass(TEXT("/Script/Dominion.SkillData"));
    if (!perkClass || !packageClass || !skillClass) throw std::runtime_error("SkillPerkData, SkillData, or Package class not found");

    auto* spellObj = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, PS::ToWideSafe(spell.Path).c_str(), false);
    if (!spellObj) throw std::runtime_error("NewSpell '" + spell.Path + "' was not built");
    auto* skillObj = ActorHelper::ResolveObject(PS::ToWideSafe(unlock.Skill));
    if (!skillObj || !skillObj->IsA(skillClass)) throw std::runtime_error("Unlock.Skill '" + unlock.Skill + "' is not a loaded SkillData");

    const auto wide = PS::ToWideSafe(unlock.PerkPath);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wide.c_str(), false)) {
        if (!createdObjects.contains(existing)) throw std::runtime_error("auto-perk path is already used by another object");
        LinkSpellOwningPerk(spellObj, existing, createdObjects);
        return existing;
    }
    const auto dot = wide.rfind(TEXT('.'));
    const auto packagePath = wide.substr(0, dot), objectName = wide.substr(dot + 1);
    auto* package = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, packagePath.c_str(), false);
    if (package && !package->IsA(packageClass)) throw std::runtime_error("auto-perk package path is used by a non-package object");
    if (!package) {
        FStaticConstructObjectParameters pkgParams(packageClass, nullptr);
        pkgParams.Name = FName(packagePath, FNAME_Add);
        pkgParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
        package = UObjectGlobals::StaticConstructObject<UObject*>(pkgParams);
        if (!package) throw std::runtime_error("auto-perk package could not be created");
        package->SetRootSet();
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
            if (!prop) throw std::runtime_error("SkillPerkData." + RC::to_string(name) + " is no longer text");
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
            if (!BinkVideoResolver::ApplyToSkillPerk(perkObj, *unlock.Video, spell.Owner))
                PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][UNLOCK] spell '{}': Video '{}' could not be attached to PerkUsageVideo.\n"),
                    PS::ToWideSafe(spell.Path), PS::ToWideSafe(unlock.Video->Path));
        }
        auto* modClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkModule_Spell"));
        if (!modClass) throw std::runtime_error("SkillPerkModule_Spell class not found");
        FStaticConstructObjectParameters modParams(modClass, perkObj);
        modParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Transactional);
        auto* modObj = UObjectGlobals::StaticConstructObject<UObject*>(modParams);
        if (!modObj || modObj->GetOuterPrivate() != perkObj) throw std::runtime_error("SkillPerkModule_Spell could not be constructed");
        Detail::WriteObjectPointer(modObj, modObj->GetClassPrivate(), STR("SpellData"), spellObj);
        set(perkObj, STR("PerkModules"), nlohmann::json::array({RC::to_string(modObj->GetPathName())}));
        LinkSpellOwningPerk(spellObj, perkObj, createdObjects);
    } catch (...) {
        createdObjects.erase(perkObj);
        perkObj->ClearRootSet();
        throw;
    }
    return perkObj;
}

// Applies a UtilitySpells override patch to an existing cooked or vanilla UtilitySpellData.
inline void ApplyUtilitySpellPatch(const PS::SpellDefinitions::UtilitySpellPatch& patch) {
    using namespace RC::Unreal;
    auto* spellClass = Detail::FindClass(TEXT("/Script/Dominion.UtilitySpellData"));
    if (!spellClass) throw std::runtime_error("UtilitySpellData class not found");
    auto* object = ActorHelper::ResolveObject(PS::ToWideSafe(patch.Path));
    if (!object || !object->IsA(spellClass))
        throw std::runtime_error("UtilitySpellData '" + patch.Path + "' could not be loaded");
    auto* type = object->GetClassPrivate();
    const auto set = [&](const RC::StringType& name, const nlohmann::json& value,
                         const RC::Unreal::TCHAR* legacyName = nullptr) {
        PropertyHelper::CopyJsonValueToContainer(object, Detail::CheckedField(type, name, legacyName), value);
    };
    const auto writeText = [&](const RC::StringType& name, const std::string& value) {
        auto* prop = CastField<FTextProperty>(Detail::CheckedField(type, name));
        if (!prop) throw std::runtime_error("UtilitySpellData." + RC::to_string(name) + " is no longer text");
        VendorCategoryText::Write(object, prop, value);
    };
    if (patch.Name) writeText(STR("SpellDisplayName"), *patch.Name);
    if (patch.SpecialRequirementsText) writeText(STR("SpecialRequirementsText"), *patch.SpecialRequirementsText);
    if (patch.Icon && Detail::ResolveLoadedTexture(*patch.Icon)) set(STR("SpellIcon"), *patch.Icon);
    if (patch.TagIcon && Detail::ResolveLoadedTexture(*patch.TagIcon)) set(STR("SpellTagIcon"), *patch.TagIcon);
    if (patch.Cooldown) set(STR("CooldownDuration"), static_cast<float>(*patch.Cooldown));
    if (patch.NeedsUnlocking) set(STR("bNeedsUnlocking"), *patch.NeedsUnlocking);
    if (patch.AllowWhileFalling) set(STR("bAllowActivationWhileFalling"), *patch.AllowWhileFalling, TEXT("bAllowCastingWhileFalling"));
    if (patch.BlockInventoryDuringCast) set(STR("bBlockInventoryDuringExecution"), *patch.BlockInventoryDuringCast, TEXT("bBlockInventoryDuringCast"));
    if (patch.OwningPerk) {
        auto* perkClass = Detail::FindClass(TEXT("/Script/Dominion.SkillPerkData"));
        auto* perk = ActorHelper::ResolveObject(PS::ToWideSafe(*patch.OwningPerk));
        if (!perk || !perkClass || !perk->IsA(perkClass))
            throw std::runtime_error("OwningPerk '" + *patch.OwningPerk + "' is not a loaded SkillPerkData");
        Detail::WriteObjectPointer(object, type, STR("OwningPerk"), perk, perkClass);
    }
    Detail::PatchSpellModules(object, patch.RuneCost, patch.StaminaCost, patch.Duration, std::nullopt);
}

// Applies Combinations, DetectionFX, and RequirementText to UtilityMagicSettings CDO and its DataAssets.
inline void ApplyUtilityMagicSettings(const std::vector<PS::SpellDefinitions::SpellCombination>& combinations,
                                      const std::vector<PS::SpellDefinitions::DetectionFXEntry>& detectionFX,
                                      const std::vector<PS::SpellDefinitions::RequirementTextEntry>& requirementTexts) {
    using namespace RC::Unreal;
    if (combinations.empty() && detectionFX.empty() && requirementTexts.empty()) return;

    auto* settingsClass = Detail::FindClass(TEXT("/Script/Dominion.UtilityMagicSettings"));
    auto* settingsCdo = settingsClass ? settingsClass->GetClassDefaultObject().Get() : nullptr;
    if (!settingsCdo) {
        PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][SETTINGS] UtilityMagicSettings CDO not found; Combinations/DetectionFX/RequirementText skipped.\n"));
        return;
    }

    // 1. SpellCombinations -> USC_UtilitySpellCombinations.SpellCombinations
    if (!combinations.empty()) {
        try {
            auto* comboAsset = Detail::LoadSoftObjectField(settingsCdo, STR("SpellCombinations"),
                PS::SpellDefinitions::DefaultSpellCombinationsAsset);
            auto* spellClass = Detail::FindClass(TEXT("/Script/Dominion.UtilitySpellData"));
            if (!comboAsset || !spellClass) throw std::runtime_error("UtilitySpellCombinations asset or UtilitySpellData class unavailable");
            auto* arrayProp = CastField<FArrayProperty>(Detail::CheckedField(comboAsset->GetClassPrivate(), STR("SpellCombinations")));
            auto* entryStructProp = arrayProp ? CastField<FStructProperty>(arrayProp->GetInner()) : nullptr;
            auto* entryStruct = entryStructProp ? entryStructProp->GetStruct().Get() : nullptr;
            if (!arrayProp || !entryStruct) throw std::runtime_error("UtilitySpellCombinations.SpellCombinations layout changed");

            auto* scriptArray = arrayProp->ContainerPtrToValuePtr<FScriptArray>(comboAsset);
            UECustom::FScriptArrayHelper helper(scriptArray, arrayProp);
            std::set<std::tuple<UObject*, UObject*, UObject*>> existing;
            const auto elemSize = entryStructProp->GetElementSize();
            if (auto* base = static_cast<std::uint8_t*>(scriptArray->GetData()); base && elemSize > 0) {
                for (int32 i = 0; i < scriptArray->Num(); ++i) {
                    void* elem = base + static_cast<std::size_t>(i) * elemSize;
                    existing.emplace(
                        Detail::ReadObjectPointer(elem, entryStruct, STR("Spell1")),
                        Detail::ReadObjectPointer(elem, entryStruct, STR("Spell2")),
                        Detail::ReadObjectPointer(elem, entryStruct, STR("CombinationSpell")));
                }
            }
            std::size_t added = 0;
            for (const auto& combo : combinations) {
                try {
                    auto* s1 = ActorHelper::ResolveObject(PS::ToWideSafe(combo.Spell1));
                    auto* s2 = ActorHelper::ResolveObject(PS::ToWideSafe(combo.Spell2));
                    auto* out = ActorHelper::ResolveObject(PS::ToWideSafe(combo.CombinationSpell));
                    if (!s1 || !s1->IsA(spellClass)) throw std::runtime_error("Spell1 '" + combo.Spell1 + "' is not a loaded UtilitySpellData");
                    if (!s2 || !s2->IsA(spellClass)) throw std::runtime_error("Spell2 '" + combo.Spell2 + "' is not a loaded UtilitySpellData");
                    if (!out || !out->IsA(spellClass)) throw std::runtime_error("CombinationSpell '" + combo.CombinationSpell + "' is not a loaded UtilitySpellData");
                    if (!existing.emplace(s1, s2, out).second) continue;
                    UECustom::FManagedValue elem;
                    helper.InitializeValue(elem);
                    Detail::WriteObjectPointer(elem.GetData(), entryStruct, STR("Spell1"), s1, spellClass);
                    Detail::WriteObjectPointer(elem.GetData(), entryStruct, STR("Spell2"), s2, spellClass);
                    Detail::WriteObjectPointer(elem.GetData(), entryStruct, STR("CombinationSpell"), out, spellClass);
                    Detail::WriteEnum(elem.GetData(), entryStruct, STR("TransformType"), combo.TransformType);
                    helper.Add(elem);
                    ++added;
                } catch (const std::exception& error) {
                    PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][COMBINATION] owner='{}': skipped: {}.\n"),
                        PS::ToWideSafe(combo.Owner), PS::ToWideSafe(error.what()));
                }
            }
            if (added && Detail::DetailLog())
                PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [SPELLS][COMBINATIONS] added {} spell combination(s) to {}.\n"),
                    added, comboAsset->GetName());
        } catch (const std::exception& error) {
            PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][COMBINATIONS] failed: {}.\n"), PS::ToWideSafe(error.what()));
        }
    }

    // 2. DetectionFX -> UtilityMagicSettings.TargetTagToDetectionSpellFXConfig
    if (!detectionFX.empty()) {
        try {
            auto* mapProp = CastField<FMapProperty>(Detail::CheckedField(settingsCdo->GetClassPrivate(), STR("TargetTagToDetectionSpellFXConfig")));
            auto* keyStructProp = mapProp ? CastField<FStructProperty>(mapProp->GetKeyProp()) : nullptr;
            auto* valStructProp = mapProp ? CastField<FStructProperty>(mapProp->GetValueProp()) : nullptr;
            if (!mapProp || !keyStructProp || !valStructProp || !keyStructProp->GetStruct().Get() || !valStructProp->GetStruct().Get())
                throw std::runtime_error("TargetTagToDetectionSpellFXConfig layout changed");
            UECustom::FScriptMapHelper mapHelper(mapProp, mapProp->ContainerPtrToValuePtr<void>(settingsCdo));
            std::size_t applied = 0;
            for (const auto& entry : detectionFX) {
                try {
                    UECustom::FManagedValue pair;
                    mapHelper.InitializePair(pair);
                    PropertyHelper::CopyJsonValueToContainer(mapHelper.GetKeyPtr(pair.GetData()),
                        Detail::CheckedField(keyStructProp->GetStruct().Get(), STR("TagName")), entry.Tag);
                    void* valPtr = mapHelper.GetValuePtr(pair.GetData());
                    PropertyHelper::CopyJsonValueToContainer(valPtr,
                        Detail::CheckedField(valStructProp->GetStruct().Get(), STR("HighlightColor")),
                        nlohmann::json{{"R", entry.Color[0]}, {"G", entry.Color[1]}, {"B", entry.Color[2]}, {"A", entry.Color[3]}});
                    PropertyHelper::CopyJsonValueToContainer(valPtr,
                        Detail::CheckedField(valStructProp->GetStruct().Get(), STR("DepthStencilValue")), entry.DepthStencilValue);
                    if (!mapHelper.Update(pair.GetData())) mapHelper.Add(pair);
                    ++applied;
                } catch (const std::exception& error) {
                    PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][DETECTION-FX] owner='{}' tag='{}': skipped: {}.\n"),
                        PS::ToWideSafe(entry.Owner), PS::ToWideSafe(entry.Tag), PS::ToWideSafe(error.what()));
                }
            }
            if (applied) {
                mapHelper.Rehash();
                if (Detail::DetailLog())
                    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [SPELLS][DETECTION-FX] registered {} detection FX tag(s).\n"), applied);
            }
        } catch (const std::exception& error) {
            PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][DETECTION-FX] failed: {}.\n"), PS::ToWideSafe(error.what()));
        }
    }

    // 3. RequirementText -> DA_UtilityMagic_SpecialRequirementsTagToText.TagToTextMap
    if (!requirementTexts.empty()) {
        try {
            auto* mapAsset = Detail::LoadSoftObjectField(settingsCdo, STR("SpecialRequirementTextMapDataAsset"),
                PS::SpellDefinitions::DefaultSpecialRequirementTextMapAsset);
            if (!mapAsset) throw std::runtime_error("SpecialRequirementTextMapDataAsset could not be loaded");
            auto* mapProp = CastField<FMapProperty>(Detail::CheckedField(mapAsset->GetClassPrivate(), STR("TagToTextMap")));
            auto* keyStructProp = mapProp ? CastField<FStructProperty>(mapProp->GetKeyProp()) : nullptr;
            auto* valTextProp = mapProp ? CastField<FTextProperty>(mapProp->GetValueProp()) : nullptr;
            if (!mapProp || !keyStructProp || !keyStructProp->GetStruct().Get() || !valTextProp)
                throw std::runtime_error("TagTextMapDataAsset.TagToTextMap layout changed");
            UECustom::FScriptMapHelper mapHelper(mapProp, mapProp->ContainerPtrToValuePtr<void>(mapAsset));
            std::size_t applied = 0;
            for (const auto& entry : requirementTexts) {
                try {
                    UECustom::FManagedValue pair;
                    mapHelper.InitializePair(pair);
                    PropertyHelper::CopyJsonValueToContainer(mapHelper.GetKeyPtr(pair.GetData()),
                        Detail::CheckedField(keyStructProp->GetStruct().Get(), STR("TagName")), entry.Tag);
                    void* textContainer = static_cast<std::uint8_t*>(mapHelper.GetValuePtr(pair.GetData())) - valTextProp->GetOffset_Internal();
                    VendorCategoryText::Write(textContainer, valTextProp, entry.Text);
                    if (!mapHelper.Update(pair.GetData())) mapHelper.Add(pair);
                    ++applied;
                } catch (const std::exception& error) {
                    PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][REQUIREMENT-TEXT] owner='{}' tag='{}': skipped: {}.\n"),
                        PS::ToWideSafe(entry.Owner), PS::ToWideSafe(entry.Tag), PS::ToWideSafe(error.what()));
                }
            }
            if (applied) {
                mapHelper.Rehash();
                if (Detail::DetailLog())
                    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [SPELLS][REQUIREMENT-TEXT] registered {} requirement tag text entry(s).\n"), applied);
            }
        } catch (const std::exception& error) {
            PS::Log<RC::LogLevel::Warning>(STR("[SPELLS][REQUIREMENT-TEXT] failed: {}.\n"), PS::ToWideSafe(error.what()));
        }
    }
}

} // namespace DragonWilds::UtilitySpellRuntime
