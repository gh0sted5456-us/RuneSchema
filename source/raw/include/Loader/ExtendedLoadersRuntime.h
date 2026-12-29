#pragma once
// Unified zero-stutter startup runtime for RuneSchema's 16 extended native loaders:
//   farming, trees, loot, containers, perks, weaponeffects, abilities,
//   followers, ai, weather, notifications, hooks, difficulty, emotes,
//   statuseffects, runecrafting.
// Every build, patch, enrollment, and additive DataTable merge runs synchronously
// once at startup (GameInstanceInit) — zero EngineTick hooks, zero polling.
#include "Core/FarmingDefinitions.h"
#include "Core/TreeDefinitions.h"
#include "Core/LootDefinitions.h"
#include "Core/ContainerDefinitions.h"
#include "Core/PerkDefinitions.h"
#include "Core/WeaponEffectDefinitions.h"
#include "Core/AbilityDefinitions.h"
#include "Core/FollowerAndAIDefinitions.h"
#include "Core/WorldEnvironmentDefinitions.h"
#include "Core/CharacterPolishDefinitions.h"
#include "Core/NativeDataFamilies.h"
#include "Core/SkillDefinitions.h"
#include "Loader/BinkVideoResolver.h"
#include "Loader/DataAssetRuntime.h"
#include "Loader/PrayerRuntime.h"
#include "Loader/SkillPerkIndex.h"
#include "Loader/UtilitySpellRuntime.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "Unreal/Engine/UDataTable.hpp"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace DragonWilds::ExtendedLoadersRuntime {

namespace RT = DragonWilds::DataAssetRuntime;

struct FamilyBatch {
    std::string Owner;
    std::string Source;
    std::string Lane;
    std::vector<std::string> Paths;
};

struct LoaderCounts {
    std::size_t Created = 0;
    std::size_t Patched = 0;
    std::size_t Errors = 0;
};

struct StartupArtifacts {
    std::vector<FamilyBatch> NativeFamilyBatches; // Enrolled via DragonWildsDataRegistrar::EnrollNativeFamily
    std::vector<RC::Unreal::UObject*> NewCompostAssets;
    std::vector<RC::Unreal::UObject*> NewWaterAssets;
    std::vector<RC::Unreal::UObject*> NewDifficultyAssets;
    std::vector<RC::Unreal::UObject*> NewAIAssets;
    std::map<std::string, LoaderCounts> Counts;
};

namespace Detail {

inline void RollbackFailedAsset(RC::Unreal::UObject* obj, std::set<RC::Unreal::UObject*>& createdObjects) {
    if (!obj) return;
    createdObjects.erase(obj);
    if (obj->IsRootSet()) obj->ClearRootSet();
}

inline bool DetailLog(const char* loader) {
    const auto* cfg = PS::PSConfig::Get();
    return cfg && cfg->IsLoaderLoggingEnabled(loader);
}

inline void RecordFamilyPath(std::vector<FamilyBatch>& batches, const std::string& owner,
                             const std::string& source, const char* lane, const std::string& path) {
    for (auto& b : batches) {
        if (b.Owner == owner && b.Lane == lane) {
            b.Paths.push_back(path);
            return;
        }
    }
    batches.push_back({owner, source, lane, {path}});
}

inline void ApplyPlantFields(RC::Unreal::UObject* obj, const auto& src) {
    if constexpr (requires { src.DisplayName.has_value(); }) {
        if (src.DisplayName) RT::WriteText(obj, STR("DisplayName"), *src.DisplayName);
    } else {
        RT::WriteText(obj, STR("DisplayName"), src.DisplayName);
    }
    if (src.Tier) RT::WriteJsonField(obj, STR("Tier"), static_cast<float>(*src.Tier));
    if (src.Stages) RT::WriteJsonField(obj, STR("Stages"), *src.Stages);
    if (src.StageDisplayTexts) RT::WriteJsonField(obj, STR("StageDisplayTexts"), *src.StageDisplayTexts);
    if (src.BaseYield) RT::WriteJsonField(obj, STR("BaseYield"), *src.BaseYield);
    if (src.DiseaseChance) RT::WriteJsonField(obj, STR("DiseaseChance"), static_cast<float>(*src.DiseaseChance));
    if (src.DiseaseChanceNotPreferred) RT::WriteJsonField(obj, STR("DiseaseChanceNotPreferred"), static_cast<float>(*src.DiseaseChanceNotPreferred));
    if (src.HarvestableItem) RT::WriteObjectOrClassRef(obj, STR("HarvestableItem"), *src.HarvestableItem);
    if (src.SeedDropPerHarvestableItem) RT::WriteJsonField(obj, STR("SeedDropPerHarvestableItem"), *src.SeedDropPerHarvestableItem);
    if (src.HarvestVFX) RT::WriteSoftRef(obj, STR("HarvestVFX"), *src.HarvestVFX);
    if (src.HarvestSFX) RT::WriteSoftRef(obj, STR("HarvestSFX"), *src.HarvestSFX);
    if (src.PlantableIn) RT::WriteGameplayTagContainer(obj, STR("PlantableIn"), *src.PlantableIn);
    if (src.IsBerryBush) RT::WriteJsonField(obj, STR("bIsBerryBush"), *src.IsBerryBush);
    if (src.HarvestXpFactor) RT::WriteJsonField(obj, STR("HarvestXpFactor"), static_cast<float>(*src.HarvestXpFactor));
    RT::ApplyReflectedProperties(obj, src.Properties);
}

inline void ApplyStageFields(RC::Unreal::UObject* obj, const auto& src) {
    if (src.CyclesToGrow) RT::WriteJsonField(obj, STR("CyclesToGrow"), static_cast<float>(*src.CyclesToGrow));
    if (src.CyclesToGrowNotPreferred) RT::WriteJsonField(obj, STR("CyclesToGrowNotPreferred"), static_cast<float>(*src.CyclesToGrowNotPreferred));
    if (src.DiseaseChance) RT::WriteJsonField(obj, STR("DiseaseChance"), static_cast<float>(*src.DiseaseChance));
    if (src.DiseaseChanceNotPreferred) RT::WriteJsonField(obj, STR("DiseaseChanceNotPreferred"), static_cast<float>(*src.DiseaseChanceNotPreferred));
    if (src.MeshBase) RT::WriteSoftRef(obj, STR("MeshBase"), *src.MeshBase);
    RT::ApplyReflectedProperties(obj, src.Properties);
}

inline void ApplyTreatmentFields(RC::Unreal::UObject* obj, const auto& src) {
    if (src.DiseaseChance) RT::WriteJsonField(obj, STR("DiseaseChance"), static_cast<float>(*src.DiseaseChance));
    if (src.YieldMultiplier) RT::WriteJsonField(obj, STR("YieldMultiplier"), static_cast<float>(*src.YieldMultiplier));
    if (src.VFX) RT::WriteSoftRef(obj, src.IsWater ? STR("WaterVFX") : STR("CompostVFX"), *src.VFX);
    if (src.SFX) RT::WriteSoftRef(obj, src.IsWater ? STR("WaterSFX") : STR("CompostSFX"), *src.SFX);
    if (src.StatusText) RT::WriteText(obj, STR("StatusText"), *src.StatusText);
    if (src.Material) RT::WriteSoftRef(obj, STR("Material"), *src.Material);
    if (src.Icon) RT::WriteSoftRef(obj, STR("Icon"), *src.Icon);
    RT::ApplyReflectedProperties(obj, src.Properties);
}

inline void ApplyTreeFields(RC::Unreal::UObject* obj, const auto& src) {
    if (src.MaxInitialToppleForce) RT::WriteJsonField(obj, STR("MaxInitialToppleForce"), static_cast<float>(*src.MaxInitialToppleForce));
    if (src.FelledTreeActorClass) RT::WriteSoftRef(obj, STR("FelledTreeActorClass"), *src.FelledTreeActorClass);
    if (src.SplittableLogActorClass) RT::WriteSoftRef(obj, STR("SplittableLogActorClass"), *src.SplittableLogActorClass);
    if (src.NonSplittableLogActorClass) RT::WriteSoftRef(obj, STR("NonSplittableLogActorClass"), *src.NonSplittableLogActorClass);
    if (src.WholeTreeMesh) RT::WriteSoftRef(obj, STR("WholeTreeMesh"), *src.WholeTreeMesh);
    RT::ApplyReflectedProperties(obj, src.Properties);
}

inline void ApplyTreeGrowthFields(RC::Unreal::UObject* obj, const auto& src) {
    if (src.FullyGrownActorMinScale) RT::WriteJsonField(obj, STR("FullyGrownActorMinScale"), static_cast<float>(*src.FullyGrownActorMinScale));
    if (src.FullyGrownActorMaxScale) RT::WriteJsonField(obj, STR("FullyGrownActorMaxScale"), static_cast<float>(*src.FullyGrownActorMaxScale));
    if (src.GrowStages) RT::WriteJsonField(obj, STR("GrowStages"), *src.GrowStages);
    if (src.FullyGrownActorClass) RT::WriteJsonField(obj, STR("FullyGrownActorClass"), *src.FullyGrownActorClass);
    RT::ApplyReflectedProperties(obj, src.Properties);
}

inline void ApplyContainerFields(RC::Unreal::UObject* obj, const auto& src) {
    if constexpr (requires { src.Name.has_value(); }) {
        if (src.Name) RT::WriteText(obj, STR("Name"), *src.Name);
    } else {
        RT::WriteText(obj, STR("Name"), src.Name);
    }
    if (src.Description) RT::WriteText(obj, STR("Description"), *src.Description);
    if (src.FillColor) RT::WriteLinearColor(obj, STR("FillColor"), *src.FillColor);
    if (src.BorderColor) RT::WriteLinearColor(obj, STR("BorderColor"), *src.BorderColor);
    if (src.Icon) RT::WriteSoftRef(obj, STR("Icon"), *src.Icon);
    if (src.LargeIcon) RT::WriteSoftRef(obj, STR("LargeIcon"), *src.LargeIcon);
    if (src.IconTint) RT::WriteLinearColor(obj, STR("IconTint"), *src.IconTint);
    if (src.InventorySlotIcon) RT::WriteSoftRef(obj, STR("InventorySlotIcon"), *src.InventorySlotIcon);
    if (src.InventorySlotIconTint) RT::WriteLinearColor(obj, STR("InventorySlotIconTint"), *src.InventorySlotIconTint);
    if (src.LevelGaugeMaterial) RT::WriteSoftRef(obj, STR("LevelGaugeMaterial"), *src.LevelGaugeMaterial);
    if (src.NoContainerNotificationTag) RT::WriteGameplayTag(obj, STR("NoContainerItemToHoldContentNotificationTag"), *src.NoContainerNotificationTag);
    RT::ApplyReflectedProperties(obj, src.Properties);
}

inline void AttachPerkModules(RC::Unreal::UObject* perkObj, const PS::PerkDefinitions::PerkModulesSpec& spec, bool append) {
    using namespace RC::Unreal;
    if (spec.Empty()) return;
    nlohmann::json createdPaths = nlohmann::json::array();
    const auto makeModule = [&](const TCHAR* classPath) -> UObject* {
        auto* modClass = RT::FindClass(classPath);
        if (!modClass) throw std::runtime_error(std::string("Perk module class not found: ") + RC::to_string(classPath));
        FStaticConstructObjectParameters params(modClass, perkObj);
        params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Transactional);
        auto* mod = UObjectGlobals::StaticConstructObject<UObject*>(params);
        if (!mod || mod->GetOuterPrivate() != perkObj)
            throw std::runtime_error(std::string("Failed to construct perk module: ") + RC::to_string(classPath));
        return mod;
    };

    for (const auto& sb : spec.StatBuffs) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_StatBuff"));
        RT::WriteObjectOrClassRef(mod, STR("GameplayEffectData"), sb.GameplayEffectData);
        RT::WriteJsonField(mod, STR("ModifierAmount"), static_cast<float>(sb.ModifierAmount));
        RT::WriteJsonField(mod, STR("ModifierOperation"), sb.ModifierOperation);
        RT::WriteJsonField(mod, STR("bShowInUnlockedPassiveSkillList"), sb.ShowInPassiveList);
        RT::WriteJsonField(mod, STR("bShowInSkillPerkTooltip"), sb.ShowInTooltip);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    if (!spec.GameplayEffects.empty()) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_GameplayEffect"));
        RT::WriteJsonField(mod, STR("GameplayEffectsToApply"), spec.GameplayEffects);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    if (spec.GameplayTags) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_GameplayTags"));
        if (!spec.GameplayTags->ServerOnlyTags.empty())
            RT::WriteGameplayTagContainer(mod, STR("ServerOnlyGameplayTags"), spec.GameplayTags->ServerOnlyTags);
        if (!spec.GameplayTags->ReplicatedTags.empty())
            RT::WriteGameplayTagContainer(mod, STR("ReplicatedGameplayTags"), spec.GameplayTags->ReplicatedTags);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    for (const auto& wr : spec.WeightReductions) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_ItemWeightReduction"));
        RT::WriteGameplayTag(mod, STR("ItemWeightReductionTag"), wr.Tag);
        RT::WriteJsonField(mod, STR("ItemWeightReductionMultiplier"), static_cast<float>(wr.Multiplier));
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    if (!spec.Recipes.empty()) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_Recipes"));
        RT::WriteJsonField(mod, STR("RecipesToUnlock"), spec.Recipes);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    if (!spec.BuildingPieces.empty()) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_BuildingPieces"));
        RT::WriteJsonField(mod, STR("BuildingPiecesToUnlock"), spec.BuildingPieces);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    for (const auto& pe : spec.ProcessingEffects) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_ProcessingStationEffect"));
        RT::WriteObjectOrClassRef(mod, STR("ProcessingStationEffect"), pe);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
    }
    if (!spec.Spell.empty()) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_Spell"));
        RT::WriteObjectOrClassRef(mod, STR("SpellData"), spec.Spell);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
        std::set<UObject*> emptySet;
        (void)UtilitySpellRuntime::LinkSpellOwningPerkByPath(spec.Spell, perkObj, emptySet);
    }
    if (!spec.Prayer.empty()) {
        auto* mod = makeModule(TEXT("/Script/Dominion.SkillPerkModule_Prayer"));
        RT::WriteObjectOrClassRef(mod, STR("PrayerData"), spec.Prayer);
        createdPaths.push_back(RC::to_string(mod->GetPathName()));
        (void)PrayerRuntime::LinkPrayerOwningPerkByPath(spec.Prayer, perkObj, false);
    }
    if (createdPaths.empty()) return;
    auto* listProp = CastField<FArrayProperty>(RT::CheckedField(perkObj->GetClassPrivate(), STR("PerkModules")));
    if (!listProp) throw std::runtime_error("SkillPerkData.PerkModules is not an array");
    const auto payload = append ? PropertyHelper::BuildAppendValue(listProp, createdPaths) : createdPaths;
    PropertyHelper::CopyJsonValueToContainer(perkObj, listProp, payload);
}

inline void ApplyWeaponEffectFields(RC::Unreal::UObject* obj, const PS::WeaponEffectDefinitions::WeaponEffectFields& f) {
    if (f.EffectCategory) RT::WriteJsonField(obj, STR("EffectCategory"), *f.EffectCategory);
    if (f.RemoveOnUnequip) RT::WriteJsonField(obj, STR("bRemoveOnUnequip"), *f.RemoveOnUnequip);
    if (f.HasTimeLimit) RT::WriteJsonField(obj, STR("bHasTimeLimit"), *f.HasTimeLimit);
    if (f.TimeLimitSeconds) RT::WriteJsonField(obj, STR("TimeLimitSeconds"), static_cast<float>(*f.TimeLimitSeconds));
    if (f.AdditiveDamageMultiplier) RT::WriteJsonField(obj, STR("AdditiveDamageMultiplier"), static_cast<float>(*f.AdditiveDamageMultiplier));
    if (f.ForceMultiplier) RT::WriteJsonField(obj, STR("ForceMultiplier"), static_cast<float>(*f.ForceMultiplier));
    if (f.AdditiveDamageTypes) RT::WriteGameplayTagContainer(obj, STR("AdditiveDamageTypes"), *f.AdditiveDamageTypes);
    if (f.AdditiveAttackProperties) RT::WriteJsonField(obj, STR("AdditiveAttackProperties"), *f.AdditiveAttackProperties);
    if (f.AdditionalDamageEvent) RT::WriteJsonField(obj, STR("bAdditionalDamageEvent"), *f.AdditionalDamageEvent);
    if (f.AdditionalDamageFraction) RT::WriteJsonField(obj, STR("AdditionalDamageFraction"), static_cast<float>(*f.AdditionalDamageFraction));
    if (f.AdditionalDamageTypes) RT::WriteGameplayTagContainer(obj, STR("AdditionalDamageTypes"), *f.AdditionalDamageTypes);
    if (f.OnHitEffect) RT::WriteEffectSpec(obj, STR("GameplayEffectToApplyOnHit"), *f.OnHitEffect);
    if (f.OnCriticalHitEffect) RT::WriteEffectSpec(obj, STR("GameplayEffectToApplyOnCriticalHit"), *f.OnCriticalHitEffect);
    if (f.OnEquipEffect) RT::WriteEffectSpec(obj, STR("GameplayEffectToApplyToEquippingPlayer"), *f.OnEquipEffect);
    if (f.Icon) RT::WriteSoftRef(obj, STR("Icon"), *f.Icon);
    if (f.AudioOverrideTag) RT::WriteGameplayTag(obj, STR("AudioOverrideTag"), *f.AudioOverrideTag);
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline void ApplyAbilityFields(RC::Unreal::UObject* obj, const PS::AbilityDefinitions::AbilityFields& f, bool cloneModulesOnWrite) {
    using namespace RC::Unreal;
    if (f.AbilityTag) RT::WriteGameplayTag(obj, STR("AbilityTag"), *f.AbilityTag);
    if (f.ActivationRequirementsStrategy) RT::WriteObjectOrClassRef(obj, STR("ActivationRequirementsStrategy"), *f.ActivationRequirementsStrategy);
    if (f.BlockInventoryDuringExecution) RT::WriteJsonField(obj, STR("bBlockInventoryDuringExecution"), *f.BlockInventoryDuringExecution);
    if (f.KeepPlayerActionActiveAfterActivation) RT::WriteJsonField(obj, STR("bKeepPlayerActionActiveAfterActivation"), *f.KeepPlayerActionActiveAfterActivation);
    if (f.AllowActivationWhileFalling) RT::WriteJsonField(obj, STR("bAllowActivationWhileFalling"), *f.AllowActivationWhileFalling);
    if (f.AllowActivationWhileInteracting) RT::WriteJsonField(obj, STR("bAllowActivationWhileInteracting"), *f.AllowActivationWhileInteracting);
    if (!f.ModulePatches.empty()) {
        auto* containerProp = CastField<FStructProperty>(RT::CheckedField(obj->GetClassPrivate(), STR("Modules")));
        auto* containerStruct = containerProp ? containerProp->GetStruct().Get() : nullptr;
        auto* arrayProp = containerStruct ? CastField<FArrayProperty>(RT::CheckedField(containerStruct, STR("Modules"))) : nullptr;
        auto* wrapperProp = arrayProp ? CastField<FStructProperty>(arrayProp->GetInner()) : nullptr;
        auto* wrapperStruct = wrapperProp ? wrapperProp->GetStruct().Get() : nullptr;
        auto* modObjProp = wrapperStruct ? CastField<FObjectProperty>(RT::CheckedField(wrapperStruct, STR("Module"))) : nullptr;
        if (containerProp && arrayProp && wrapperProp && modObjProp) {
            void* containerPtr = containerProp->ContainerPtrToValuePtr<void>(obj);
            auto* arr = arrayProp->ContainerPtrToValuePtr<FScriptArray>(containerPtr);
            if (arr && arr->Num() > 0 && arr->GetData()) {
                FScriptArrayHelper helper(arrayProp, arr);
                for (const auto& mp : f.ModulePatches) {
                    for (int32 i = 0; i < helper.Num(); ++i) {
                        if (mp.Index && *mp.Index != i) continue;
                        void* wrapperPtr = helper.GetRawPtr(i);
                        UObject* mod = nullptr;
                        std::memcpy(&mod, modObjProp->ContainerPtrToValuePtr<void>(wrapperPtr), sizeof(mod));
                        if (!mod || !mod->GetClassPrivate()) continue;
                        if (mp.ClassName) {
                            const auto cname = RC::to_string(mod->GetClassPrivate()->GetName());
                            if (cname.find(*mp.ClassName) == std::string::npos) continue;
                        }
                        if (cloneModulesOnWrite && mod->GetOuterPrivate() != obj) {
                            FStaticConstructObjectParameters cparams(mod->GetClassPrivate(), obj);
                            cparams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Transactional);
                            cparams.Template = mod;
                            if (auto* cloned = UObjectGlobals::StaticConstructObject<UObject*>(cparams)) {
                                std::memcpy(modObjProp->ContainerPtrToValuePtr<void>(wrapperPtr), &cloned, sizeof(cloned));
                                mod = cloned;
                            }
                        }
                        RT::ApplyReflectedProperties(mod, mp.Properties);
                    }
                }
            }
        }
    }
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline void ApplyFollowerFields(RC::Unreal::UObject* obj, const PS::FollowerDefinitions::FollowerFields& f) {
    if (f.FollowerClass) RT::WriteSoftRef(obj, STR("FollowerClass"), *f.FollowerClass);
    if (f.Lifetime) RT::WriteJsonField(obj, STR("FollowerLifetime"), static_cast<float>(*f.Lifetime));
    if (f.Cooldown) RT::WriteJsonField(obj, STR("FollowerCooldown"), static_cast<float>(*f.Cooldown));
    if (f.PowerLevel) RT::WriteJsonField(obj, STR("FollowerPowerLevel"), *f.PowerLevel);
    if (f.EffectDuringSummon) RT::WriteObjectOrClassRef(obj, STR("EffectToApplyDuringSummon"), *f.EffectDuringSummon);
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline void ApplyAIFields(RC::Unreal::UObject* obj, const PS::AIDefinitions::AIFields& f) {
    if (f.AIName) RT::WriteText(obj, STR("AIName"), *f.AIName);
    if (f.VariantAINames) {
        nlohmann::json mapJson = nlohmann::json::object();
        for (const auto& [k, v] : *f.VariantAINames) mapJson[k] = v;
        RT::WriteMapField(obj, STR("VariantAINames"), mapJson, true);
    }
    if (f.Archetype) RT::WriteJsonField(obj, STR("Archetype"), *f.Archetype);
    if (f.CombatStyle) RT::WriteJsonField(obj, STR("AiCombatStyle"), *f.CombatStyle);
    if (f.IsBoss) RT::WriteJsonField(obj, STR("bIsBoss"), *f.IsBoss);
    if (f.IsColossal) RT::WriteJsonField(obj, STR("bIsColossal"), *f.IsColossal);
    if (f.Magical) RT::WriteJsonField(obj, STR("bMagical"), *f.Magical);
    if (f.IgnoreDifficultyScaling) RT::WriteJsonField(obj, STR("bIgnoreDifficultyScaling"), *f.IgnoreDifficultyScaling);
    if (f.DamageMultiplier) RT::WriteJsonField(obj, STR("DamageMultiplier"), static_cast<float>(*f.DamageMultiplier));
    if (f.GameplayTags) RT::WriteGameplayTagContainer(obj, STR("GameplayTags"), *f.GameplayTags);
    if (f.DifficultyScalingCategoryTag) RT::WriteGameplayTag(obj, STR("AIDifficultyScalingCategoryTag"), *f.DifficultyScalingCategoryTag);
    if (f.AudioAIIdentifier) RT::WriteGameplayTag(obj, STR("AudioAIIdentifier"), *f.AudioAIIdentifier);
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline nlohmann::json WeatherEntryToJson(const PS::WeatherDefinitions::WeatherEntrySpec& e) {
    nlohmann::json row = {
        {"WeightedProbability", e.WeightedProbability},
        {"WeatherToProvide", e.WeatherType}
    };
    if (e.MinActiveMinutes) row["MinimumActiveTime"] = {{"Ticks", static_cast<std::int64_t>(*e.MinActiveMinutes * 600000000.0)}};
    if (e.MaxActiveMinutes) row["MaximumActiveTime"] = {{"Ticks", static_cast<std::int64_t>(*e.MaxActiveMinutes * 600000000.0)}};
    if (e.ConstrainStartTime) row["bConstrainStartTime"] = *e.ConstrainStartTime;
    if (e.MinTimeOfDay) row["MinTimeOfDayToStart"] = static_cast<float>(*e.MinTimeOfDay);
    if (e.MaxTimeOfDay) row["MaxTimeOfDayToStart"] = static_cast<float>(*e.MaxTimeOfDay);
    if (e.MinWeatherDayNum) row["MinWeatherDayNum"] = *e.MinWeatherDayNum;
    return row;
}

inline void ApplyDifficultyFields(RC::Unreal::UObject* obj, const PS::DifficultyDefinitions::DifficultyFields& f) {
    if (f.SettingName) RT::WriteText(obj, STR("SettingName"), *f.SettingName);
    if (f.SettingTag) RT::WriteGameplayTag(obj, STR("SettingTag"), *f.SettingTag);
    if (f.PlayerAdjustable) RT::WriteJsonField(obj, STR("PlayerAdjustable"), *f.PlayerAdjustable);
    if (f.CanBeChangedAfterWorldCreation) RT::WriteJsonField(obj, STR("bCanBeChangedAfterWorldCreation"), *f.CanBeChangedAfterWorldCreation);
    if (f.SettingsSection) RT::WriteText(obj, STR("SettingsSection"), *f.SettingsSection);
    if (f.DigitalValue) RT::WriteJsonField(obj, STR("bDigitalValue"), *f.DigitalValue);
    if (f.Slider) {
        nlohmann::json s = nlohmann::json::object();
        if (f.Slider->MinValue) s["MinValue"] = static_cast<float>(*f.Slider->MinValue);
        if (f.Slider->MaxValue) s["MaxValue"] = static_cast<float>(*f.Slider->MaxValue);
        if (f.Slider->GamepadSteps) s["AmountGamepadSteps"] = *f.Slider->GamepadSteps;
        if (f.Slider->DecimalPlaces) s["AmountDecimalPlaces"] = *f.Slider->DecimalPlaces;
        if (f.Slider->Postfix) s["Postfix"] = *f.Slider->Postfix;
        if (!s.empty()) RT::WriteJsonField(obj, STR("FrontEndSliderData"), s);
    }
    if (f.PresetDefaults) {
        nlohmann::json m = nlohmann::json::object();
        for (const auto& [k, v] : *f.PresetDefaults) m[k] = static_cast<float>(v);
        RT::WriteMapField(obj, STR("PresetDefaults"), m, true);
    }
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline void ApplyFTUEFields(RC::Unreal::UObject* obj, const PS::NotificationDefinitions::FTUEFields& f) {
    if (f.Type) RT::WriteJsonField(obj, STR("Type"), *f.Type);
    if (f.Title) RT::WriteText(obj, STR("Title"), *f.Title);
    if (f.Text) RT::WriteText(obj, STR("Text"), *f.Text);
    if (f.InputActionDescription) RT::WriteText(obj, STR("InputActionDescription"), *f.InputActionDescription);
    if (f.InputAction) RT::WriteObjectOrClassRef(obj, STR("InputAction"), *f.InputAction);
    if (f.InputMappingContext) RT::WriteObjectOrClassRef(obj, STR("InputMappingContext"), *f.InputMappingContext);
    if (f.Video) RT::WriteObjectOrClassRef(obj, STR("Video"), *f.Video);
    if (f.NextFTUE) RT::WriteObjectOrClassRef(obj, STR("FTUEToDispatchWhenVideoCompletes"), *f.NextFTUE);
    if (f.ShowForLonger) RT::WriteJsonField(obj, STR("bShowForLonger"), *f.ShowForLonger);
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline void ApplyStatusEffectFields(RC::Unreal::UObject* obj, const PS::StatusEffectDefinitions::StatusEffectFields& f) {
    if (f.EffectTag) RT::WriteGameplayTag(obj, STR("EffectTag"), *f.EffectTag);
    if (f.EffectName) RT::WriteText(obj, STR("EffectName"), *f.EffectName);
    if (f.EffectDescription) RT::WriteText(obj, STR("EffectDescription"), *f.EffectDescription);
    if (f.HUDIcon) RT::WriteObjectOrClassRef(obj, STR("EffectHUDIconObject"), *f.HUDIcon);
    if (f.ShowOnHUD) RT::WriteJsonField(obj, STR("bShowOnHUD"), *f.ShowOnHUD);
    if (f.ShowProgressBar) RT::WriteJsonField(obj, STR("bShowProgressBar"), *f.ShowProgressBar);
    if (f.DisplayThreshold) RT::WriteJsonField(obj, STR("DisplayThreshold"), static_cast<float>(*f.DisplayThreshold));
    if (f.Color1) RT::WriteColor(obj, STR("Color1"), *f.Color1);
    if (f.Color2) RT::WriteColor(obj, STR("Color2"), *f.Color2);
    if (f.IdlePoseAnimSequence) RT::WriteObjectOrClassRef(obj, STR("IdlePoseAnimSequence"), *f.IdlePoseAnimSequence);
    if (f.IdlePoseAnimAlpha) RT::WriteJsonField(obj, STR("IdlePoseAnimAlpha"), static_cast<float>(*f.IdlePoseAnimAlpha));
    RT::ApplyReflectedProperties(obj, f.Properties);
}

inline void AppendDataTableArray(RC::Unreal::UDataTable* table, const std::string& rowName,
                                 const RC::Unreal::TCHAR* fieldName, const nlohmann::json& items) {
    using namespace RC::Unreal;
    if (!table || items.empty()) return;
    auto* rowStruct = table->GetRowStruct().Get();
    if (!rowStruct) throw std::runtime_error("DataTable has no RowStruct");
    const FName fn(PS::ToWideSafe(rowName).c_str(), FNAME_Add);
    auto* rowPtr = table->FindRowUnchecked(fn);
    if (!rowPtr) throw std::runtime_error("DataTable row '" + rowName + "' not found");
    auto* prop = CastField<FArrayProperty>(RT::CheckedField(rowStruct, fieldName));
    if (!prop) throw std::runtime_error(std::string("Field is not an array: ") + RC::to_string(fieldName));
    const auto merged = PropertyHelper::BuildAppendValue(prop, items);
    PropertyHelper::CopyJsonValueToContainer(rowPtr, prop, merged);
}

inline void WriteDataTableRowField(RC::Unreal::UDataTable* table, const std::string& rowName,
                                   const RC::Unreal::TCHAR* fieldName, const nlohmann::json& value) {
    using namespace RC::Unreal;
    if (!table) return;
    auto* rowStruct = table->GetRowStruct().Get();
    if (!rowStruct) throw std::runtime_error("DataTable has no RowStruct");
    const FName fn(PS::ToWideSafe(rowName).c_str(), FNAME_Add);
    auto* rowPtr = table->FindRowUnchecked(fn);
    if (!rowPtr) throw std::runtime_error("DataTable row '" + rowName + "' not found");
    auto* prop = RT::CheckedField(rowStruct, fieldName);
    PropertyHelper::CopyJsonValueToContainer(rowPtr, prop, value);
}

} // namespace Detail

// Phase 1 (Pre-Scan): constructs all JSON-declared new DataAssets so RegistryBindings
// and EnrollNativeFamily discover and enroll them with deterministic NetIds.
inline StartupArtifacts BuildDeclaredDataAssets(std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    StartupArtifacts out;
    const auto* cfg = PS::PSConfig::Get();

    // 1. weaponeffects -> HeldEquipmentEffectData (auto-enrolled by RegistryBindings)
    if (!cfg || cfg->IsLoaderEnabled("weaponeffects")) {
        for (const auto& def : PS::WeaponEffectDefinitions::NewEffectRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.HeldEquipmentEffectData"), def.Path, def.Template, createdObjects, true);
                RT::WriteIdentity(obj, def.PersistenceID, def.InternalName);
                RT::WriteText(obj, STR("Name"), def.Name);
                Detail::ApplyWeaponEffectFields(obj, def.Fields);
                ++out.Counts["weaponeffects"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["weaponeffects"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[WEAPONEFFECTS][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(def.Owner), PS::ToWideSafe(def.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 2. abilities -> ModularAbilityData (auto-enrolled by RegistryBindings)
    if (!cfg || cfg->IsLoaderEnabled("abilities")) {
        for (const auto& def : PS::AbilityDefinitions::NewAbilityRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.ModularAbilityData"), def.Path, def.Template, createdObjects, false);
                RT::WriteIdentity(obj, def.PersistenceID, def.InternalName);
                Detail::ApplyAbilityFields(obj, def.Fields, true);
                ++out.Counts["abilities"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["abilities"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[ABILITIES][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(def.Owner), PS::ToWideSafe(def.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 3. farming -> Stages, Compost, Water, then Plants (Plants reference Stages)
    if (!cfg || cfg->IsLoaderEnabled("farming")) {
        for (const auto& st : PS::FarmingDefinitions::NewStageRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.FarmPlantStageData"), st.Path, st.Template, createdObjects, true);
                RT::WriteIdentity(obj, st.PersistenceID, st.InternalName);
                Detail::ApplyStageFields(obj, st);
                ++out.Counts["farming"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][NEW-STAGE] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(st.Owner), PS::ToWideSafe(st.Id), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& tr : PS::FarmingDefinitions::NewTreatmentRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                const auto* clsPath = tr.IsWater ? TEXT("/Script/Dominion.FarmWaterData") : TEXT("/Script/Dominion.FarmCompostData");
                obj = RT::ConstructDataAsset(clsPath, tr.Path, tr.Template, createdObjects, true);
                RT::WriteIdentity(obj, tr.PersistenceID, tr.InternalName);
                Detail::ApplyTreatmentFields(obj, tr);
                if (tr.IsWater) out.NewWaterAssets.push_back(obj);
                else out.NewCompostAssets.push_back(obj);
                ++out.Counts["farming"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][NEW-TREATMENT] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(tr.Owner), PS::ToWideSafe(tr.Id), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& pl : PS::FarmingDefinitions::NewPlantRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.FarmPlantDataAsset"), pl.Path, pl.Template, createdObjects, true);
                RT::WriteIdentity(obj, pl.PersistenceID, pl.InternalName);
                Detail::ApplyPlantFields(obj, pl);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, pl.Owner, pl.Source, "FarmPlants", pl.Path);
                ++out.Counts["farming"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][NEW-PLANT] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(pl.Owner), PS::ToWideSafe(pl.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 4. trees -> TreeData, TreeGrowStagesDataAsset
    if (!cfg || cfg->IsLoaderEnabled("trees")) {
        for (const auto& tr : PS::TreeDefinitions::NewTreeRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.TreeData"), tr.Path, tr.Template, createdObjects, true);
                RT::WriteIdentity(obj, tr.PersistenceID, tr.InternalName);
                Detail::ApplyTreeFields(obj, tr);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, tr.Owner, tr.Source, "Trees", tr.Path);
                ++out.Counts["trees"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["trees"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[TREES][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(tr.Owner), PS::ToWideSafe(tr.Id), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& tg : PS::TreeDefinitions::NewTreeGrowthRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.TreeGrowStagesDataAsset"), tg.Path, tg.Template, createdObjects, true);
                RT::WriteIdentity(obj, tg.PersistenceID, tg.InternalName);
                Detail::ApplyTreeGrowthFields(obj, tg);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, tg.Owner, tg.Source, "TreeGrowth", tg.Path);
                ++out.Counts["trees"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["trees"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[TREES][NEW-GROWTH] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(tg.Owner), PS::ToWideSafe(tg.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 5. containers -> ContainerContentDataAsset
    if (!cfg || cfg->IsLoaderEnabled("containers")) {
        for (const auto& c : PS::ContainerDefinitions::NewContainerRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.ContainerContentDataAsset"), c.Path, c.Template, createdObjects, true);
                RT::WriteIdentity(obj, c.PersistenceID, c.InternalName);
                Detail::ApplyContainerFields(obj, c);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, c.Owner, c.Source, "ContainerContents", c.Path);
                ++out.Counts["containers"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["containers"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[CONTAINERS][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(c.Owner), PS::ToWideSafe(c.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 6. perks -> standalone SkillPerkData for any vanilla or mod skill
    // Note: perks targeting JSON-created NewSkills skills are deferred until CreateDeclaredNewSkills() runs.
    if (!cfg || cfg->IsLoaderEnabled("perks")) {
        for (const auto& pk : PS::PerkDefinitions::NewPerkRegistry().Snapshot()) {
            const auto foldedSkill = PS::CookedPakRegistryManifest::Detail::Fold(pk.Skill);
            if (foldedSkill.starts_with("/game/runeschema/")) continue; // Built after CreateDeclaredNewSkills()
            UObject* obj = nullptr;
            try {
                auto* skillObj = RT::ResolveAsset(pk.Skill);
                auto* skillClass = RT::FindClass(TEXT("/Script/Dominion.SkillData"));
                if (!skillObj || (skillClass && !skillObj->IsA(skillClass)))
                    throw std::runtime_error("Skill '" + pk.Skill + "' could not be loaded");
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.SkillPerkData"), pk.Path, pk.Template, createdObjects, true);
                RT::WriteIdentity(obj, pk.PersistenceID, pk.InternalName);
                RT::WriteText(obj, STR("PerkName"), pk.Name);
                if (!pk.Description.empty()) RT::WriteText(obj, STR("PerkDescription"), pk.Description);
                RT::WriteJsonField(obj, STR("PerkUnlockInfo"), nlohmann::json{
                    {"AssociatedSkill", RC::to_string(skillObj->GetPathName())},
                    {"RequiredSkillLevel", pk.Level}
                });
                const auto icon = pk.Icon.empty() ? std::string(PS::SkillDefinitions::DefaultPerkIcon) : pk.Icon;
                RT::WriteSoftRef(obj, STR("SkillPerkImage"), icon);
                if (pk.Video) (void)BinkVideoResolver::ApplyToSkillPerk(obj, *pk.Video, pk.Owner);
                if (pk.FeatureTag) RT::WriteGameplayTag(obj, STR("FeatureTag"), *pk.FeatureTag);
                if (pk.ActivateIfFeatureDisabled) RT::WriteJsonField(obj, STR("bShouldBeActivatedIfOwningFeatureDisabled"), *pk.ActivateIfFeatureDisabled);
                Detail::AttachPerkModules(obj, pk.Modules, false);
                RT::ApplyReflectedProperties(obj, pk.Properties);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, pk.Owner, pk.Source, "SkillPerks", pk.Path);
                ++out.Counts["perks"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["perks"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[PERKS][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(pk.Owner), PS::ToWideSafe(pk.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 7. followers -> FollowerDataAsset
    if (!cfg || cfg->IsLoaderEnabled("followers")) {
        for (const auto& fl : PS::FollowerDefinitions::NewFollowerRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.FollowerDataAsset"), fl.Path, fl.Template, createdObjects, true);
                RT::WriteIdentity(obj, fl.PersistenceID, fl.InternalName);
                Detail::ApplyFollowerFields(obj, fl.Fields);
                ++out.Counts["followers"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["followers"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FOLLOWERS][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(fl.Owner), PS::ToWideSafe(fl.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 8. ai -> AIDataAsset
    if (!cfg || cfg->IsLoaderEnabled("ai")) {
        for (const auto& ai : PS::AIDefinitions::NewAIRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                UObject* tplObj = ai.Template.empty() ? nullptr : RT::ResolveAIDataAsset(ai.Template);
                if (!ai.Template.empty() && !tplObj)
                    throw std::runtime_error("AI Template '" + ai.Template + "' could not be loaded (try /Path/Asset.Default__Asset_C)");
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.AIDataAsset"), ai.Path, ai.Template, createdObjects, false, tplObj);
                RT::WriteIdentity(obj, ai.PersistenceID, ai.InternalName);
                Detail::ApplyAIFields(obj, ai.Fields);
                out.NewAIAssets.push_back(obj);
                ++out.Counts["ai"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["ai"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[AI][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(ai.Owner), PS::ToWideSafe(ai.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 9. weather -> DynamicWeatherProfile
    if (!cfg || cfg->IsLoaderEnabled("weather")) {
        for (const auto& wp : PS::WeatherDefinitions::NewProfileRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.DynamicWeatherProfile"), wp.Path, wp.Template, createdObjects, true);
                if (!wp.Entries.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& e : wp.Entries) arr.push_back(Detail::WeatherEntryToJson(e));
                    RT::WriteJsonField(obj, STR("WeatherEntries"), arr);
                }
                RT::ApplyReflectedProperties(obj, wp.Properties);
                ++out.Counts["weather"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["weather"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[WEATHER][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(wp.Owner), PS::ToWideSafe(wp.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 10. difficulty -> DifficultySettingData
    if (!cfg || cfg->IsLoaderEnabled("difficulty")) {
        for (const auto& ds : PS::DifficultyDefinitions::NewSettingRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.DifficultySettingData"), ds.Path, ds.Template, createdObjects, true);
                RT::WriteIdentity(obj, ds.PersistenceID, ds.InternalName);
                Detail::ApplyDifficultyFields(obj, ds.Fields);
                out.NewDifficultyAssets.push_back(obj);
                ++out.Counts["difficulty"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["difficulty"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[DIFFICULTY][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(ds.Owner), PS::ToWideSafe(ds.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 11. notifications -> FTUENotificationData, FixedTextNotificationData
    if (!cfg || cfg->IsLoaderEnabled("notifications")) {
        for (const auto& ft : PS::NotificationDefinitions::NewFTUERegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.FTUENotificationData"), ft.Path, ft.Template, createdObjects, true);
                RT::WriteIdentity(obj, ft.PersistenceID, ft.InternalName);
                Detail::ApplyFTUEFields(obj, ft.Fields);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, ft.Owner, ft.Source, "FTUENotifications", ft.Path);
                ++out.Counts["notifications"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["notifications"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[NOTIFICATIONS][NEW-FTUE] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(ft.Owner), PS::ToWideSafe(ft.Id), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& fx : PS::NotificationDefinitions::NewFixedTextRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.FixedTextNotificationData"), fx.Path, fx.Template, createdObjects, true);
                RT::WriteIdentity(obj, fx.PersistenceID, fx.InternalName);
                nlohmann::json mapJson = nlohmann::json::object();
                for (const auto& [tag, txt] : fx.TagToText) mapJson[tag] = txt;
                RT::WriteMapField(obj, STR("TagToTextMap"), mapJson, false);
                RT::ApplyReflectedProperties(obj, fx.Properties);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, fx.Owner, fx.Source, "FixedTextNotifications", fx.Path);
                ++out.Counts["notifications"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["notifications"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[NOTIFICATIONS][NEW-FIXEDTEXT] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(fx.Owner), PS::ToWideSafe(fx.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 12. hooks -> PlayerHook (+ subclasses) & WorldHook
    if (!cfg || cfg->IsLoaderEnabled("hooks")) {
        for (const auto& ph : PS::HookDefinitions::NewPlayerHookRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                const TCHAR* clsPath = TEXT("/Script/Dominion.PlayerHook");
                if (ph.HookType == "AddItemsAndSkills") clsPath = TEXT("/Script/Dominion.AddItemsAndSkillsPlayerHook");
                else if (ph.HookType == "TextNotifications") clsPath = TEXT("/Script/Dominion.TextNotificationsPlayerHook");
                else if (ph.HookType == "TextNotificationsAndJournal") clsPath = TEXT("/Script/Dominion.TextNotificationsAndJournalPlayerHook");
                else if (ph.HookType == "FTUENotification") clsPath = TEXT("/Script/Dominion.FTUENotificationPlayerHook");
                else if (ph.HookType == "NarrativeIntro") clsPath = TEXT("/Script/Dominion.NarrativeIntroPlayerHook");
                obj = RT::ConstructDataAsset(clsPath, ph.Path, ph.Template, createdObjects, true);
                RT::WriteIdentity(obj, ph.PersistenceID, ph.InternalName);
                if (ph.CanBeTriggeredMultipleTimes) RT::WriteJsonField(obj, STR("bCanBeTriggeredMultipleTimes"), *ph.CanBeTriggeredMultipleTimes);
                if (!ph.Notifications.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& n : ph.Notifications) arr.push_back({{"Tag", {{"TagName", n.Tag}}}, {"Text", n.Text}});
                    RT::WriteJsonField(obj, STR("Notifications"), arr);
                }
                if (ph.JournalEntry) RT::WriteSoftRef(obj, STR("JournalEntry"), *ph.JournalEntry);
                if (ph.DelayBeforeJournalSecs) RT::WriteJsonField(obj, STR("DelayBeforeJournalEntrySecs"), static_cast<float>(*ph.DelayBeforeJournalSecs));
                if (!ph.FTUENotifications.empty()) RT::WriteJsonField(obj, STR("FTUENotifications"), ph.FTUENotifications);
                RT::ApplyReflectedProperties(obj, ph.Properties);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, ph.Owner, ph.Source, "PlayerHooks", ph.Path);
                ++out.Counts["hooks"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["hooks"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[HOOKS][NEW-PLAYER] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(ph.Owner), PS::ToWideSafe(ph.Id), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& wh : PS::HookDefinitions::NewWorldHookRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.WorldHook"), wh.Path, wh.Template, createdObjects, true);
                RT::WriteIdentity(obj, wh.PersistenceID, wh.InternalName);
                if (wh.CanBeTriggeredMultipleTimes) RT::WriteJsonField(obj, STR("bCanBeTriggeredMultipleTimes"), *wh.CanBeTriggeredMultipleTimes);
                RT::ApplyReflectedProperties(obj, wh.Properties);
                Detail::RecordFamilyPath(out.NativeFamilyBatches, wh.Owner, wh.Source, "WorldHooks", wh.Path);
                ++out.Counts["hooks"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["hooks"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[HOOKS][NEW-WORLD] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(wh.Owner), PS::ToWideSafe(wh.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 13. emotes -> EmoteData
    if (!cfg || cfg->IsLoaderEnabled("emotes")) {
        for (const auto& em : PS::EmoteDefinitions::NewEmoteRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.EmoteData"), em.Path, em.Template, createdObjects, true);
                RT::WriteIdentity(obj, em.PersistenceID, em.InternalName);
                RT::WriteText(obj, STR("EmoteDisplayName"), em.DisplayName);
                if (em.Icon) RT::WriteObjectOrClassRef(obj, STR("EmoteIcon"), *em.Icon);
                if (em.Montage) RT::WriteObjectOrClassRef(obj, STR("EmoteMontage"), *em.Montage);
                RT::ApplyReflectedProperties(obj, em.Properties);
                ++out.Counts["emotes"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["emotes"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[EMOTES][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(em.Owner), PS::ToWideSafe(em.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    // 14. statuseffects -> StatusEffectData
    if (!cfg || cfg->IsLoaderEnabled("statuseffects")) {
        for (const auto& se : PS::StatusEffectDefinitions::NewStatusEffectRegistry().Snapshot()) {
            UObject* obj = nullptr;
            try {
                obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.StatusEffectData"), se.Path, se.Template, createdObjects, true);
                RT::WriteIdentity(obj, se.PersistenceID, se.InternalName);
                Detail::ApplyStatusEffectFields(obj, se.Fields);
                ++out.Counts["statuseffects"].Created;
            } catch (const std::exception& e) {
                Detail::RollbackFailedAsset(obj, createdObjects);
                ++out.Counts["statuseffects"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[STATUSEFFECTS][NEW] owner='{}' id='{}': {}.\n"),
                    PS::ToWideSafe(se.Owner), PS::ToWideSafe(se.Id), PS::ToWideSafe(e.what()));
            }
        }
    }

    return out;
}

// Registers custom compost & water soft-object references on Default__FarmingSettings
// (CompostDataRef / WaterDataRef) so native UFarmingSubsystem loads them automatically on
// every world start and any UI/settings reader sees them immediately.
inline void RegisterFarmingSettingsTreatments(const std::vector<RC::Unreal::UObject*>& compostAssets,
                                              const std::vector<RC::Unreal::UObject*>& waterAssets) {
    using namespace RC::Unreal;
    if (compostAssets.empty() && waterAssets.empty()) return;
    auto* settingsCls = RT::FindClass(TEXT("/Script/Dominion.FarmingSettings"));
    auto* settingsCdo = settingsCls ? settingsCls->GetClassDefaultObject().Get() : nullptr;
    if (!settingsCdo) return;

    const auto appendSoftRefs = [&](const TCHAR* propName, const std::vector<UObject*>& assets) {
        if (assets.empty()) return;
        try {
            auto* prop = CastField<FArrayProperty>(RT::CheckedField(settingsCdo->GetClassPrivate(), propName));
            if (!prop) return;
            nlohmann::json paths = nlohmann::json::array();
            for (auto* obj : assets) {
                if (obj) paths.push_back(RC::to_string(obj->GetPathName()));
            }
            if (!paths.empty()) {
                PropertyHelper::CopyJsonValueToContainer(settingsCdo, prop, PropertyHelper::BuildAppendValue(prop, paths));
            }
        } catch (const std::exception& e) {
            PS::Log<RC::LogLevel::Warning>(STR("[FARMING][SETTINGS] failed to append {} on FarmingSettings: {}.\n"),
                propName, PS::ToWideSafe(e.what()));
        }
    };
    appendSoftRefs(TEXT("CompostDataRef"), compostAssets);
    appendSoftRefs(TEXT("WaterDataRef"), waterAssets);
}

// Enrolls DifficultySettingData assets into every live DifficultyDataSubsystem across all 6
// containers: PersistenceIDToDataMap, InternalNameToDataMap, AssetNameToDataMap,
// CachedSettingTagToSettingData, and deterministic NetIdToData / DataToNetIdMap.
inline void EnrollDifficultySubsystemAssets(std::vector<RC::Unreal::UObject*> assets) {
    using namespace RC::Unreal;
    if (assets.empty()) return;
    auto* subClass = RT::FindClass(TEXT("/Script/Dominion.DifficultyDataSubsystem"));
    if (!subClass) return;

    // Sort deterministically by (PersistenceID, PathName) for server/client NetId parity.
    const auto sortKey = [](UObject* obj) -> std::pair<std::string, std::string> {
        std::string pid;
        if (obj && obj->GetClassPrivate()) {
            if (auto* pField = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), TEXT("PersistenceID")))) {
                const auto* fs = pField->ContainerPtrToValuePtr<FString>(obj);
                if (fs && fs->GetCharArray().Num() > 1 && fs->GetCharArray().GetData())
                    pid = RC::to_string(RC::StringType(fs->GetCharArray().GetData(), fs->GetCharArray().Num() - 1));
            }
        }
        return {pid, obj ? PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(obj->GetPathName())) : std::string{}};
    };
    std::ranges::sort(assets, [&](UObject* a, UObject* b) { return sortKey(a) < sortKey(b); });

    TArray<UObject*> subs;
    UECustom::UObjectGlobals::GetObjectsOfClass(subClass, subs, true);
    for (auto* sub : subs) {
        if (!sub || sub->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) continue;
        auto* subCls = sub->GetClassPrivate();
        auto* pidProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subCls, TEXT("PersistenceIDToDataMap")));
        auto* inProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subCls, TEXT("InternalNameToDataMap")));
        auto* anProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subCls, TEXT("AssetNameToDataMap")));
        auto* tagMapProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subCls, TEXT("CachedSettingTagToSettingData")));
        auto* netArrProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(subCls, TEXT("NetIdToData")));
        auto* netMapProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subCls, TEXT("DataToNetIdMap")));

        const auto insertStrMap = [](FMapProperty* prop, UObject* owner, const FString& key, UObject* val) {
            if (!prop) return;
            UECustom::FScriptMapHelper map(prop, prop->ContainerPtrToValuePtr<void>(owner));
            if (!map.FindValue(&key)) {
                UECustom::FManagedValue pair;
                map.InitializePair(pair);
                *static_cast<FString*>(map.GetKeyPtr(pair.GetData())) = key;
                *static_cast<UObject**>(map.GetValuePtr(pair.GetData())) = val;
                map.Add(pair);
                map.Rehash();
            }
        };

        for (auto* obj : assets) {
            if (!obj || !obj->GetClassPrivate()) continue;
            if (auto* pField = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), TEXT("PersistenceID"))))
                insertStrMap(pidProp, sub, *pField->ContainerPtrToValuePtr<FString>(obj), obj);
            if (auto* iField = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), TEXT("InternalName"))))
                insertStrMap(inProp, sub, *iField->ContainerPtrToValuePtr<FString>(obj), obj);
            insertStrMap(anProp, sub, FString(obj->GetName().c_str()), obj);

            if (tagMapProp) {
                auto* settingTagField = CastField<FStructProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), TEXT("SettingTag")));
                auto* mapKeyProp = CastField<FStructProperty>(tagMapProp->GetKeyProp());
                auto* mapValProp = CastField<FObjectProperty>(tagMapProp->GetValueProp());
                if (settingTagField && mapKeyProp && mapValProp && settingTagField->GetSize() == mapKeyProp->GetSize()) {
                    UECustom::FScriptMapHelper tagMap(tagMapProp, tagMapProp->ContainerPtrToValuePtr<void>(sub));
                    void* srcTag = settingTagField->ContainerPtrToValuePtr<void>(obj);
                    UECustom::FManagedValue pair;
                    tagMap.InitializePair(pair);
                    mapKeyProp->CopySingleValue(tagMap.GetKeyPtr(pair.GetData()), srcTag);
                    std::memcpy(tagMap.GetValuePtr(pair.GetData()), &obj, sizeof(obj));
                    if (!tagMap.Update(pair.GetData())) tagMap.Add(pair);
                    tagMap.Rehash();
                }
            }

            if (netArrProp && netMapProp
                && netArrProp->GetInner()->GetSize() == sizeof(UObject*)
                && netMapProp->GetKeyProp()->GetSize() == sizeof(UObject*)
                && netMapProp->GetValueProp()->GetSize() == sizeof(std::uint16_t)) {
                UECustom::FScriptMapHelper revMap(netMapProp, netMapProp->ContainerPtrToValuePtr<void>(sub));
                if (!revMap.FindValue(&obj)) {
                    auto* arr = netArrProp->ContainerPtrToValuePtr<FScriptArray>(sub);
                    if (arr && arr->Num() >= 0 && arr->Num() < 65535) {
                        const auto netId = static_cast<std::uint16_t>(arr->Num());
                        UECustom::FScriptArrayHelper arrHelper(arr, netArrProp);
                        UECustom::FManagedValue arrVal;
                        arrHelper.InitializeValue(arrVal);
                        std::memcpy(arrVal.GetData(), &obj, sizeof(obj));
                        arrHelper.Add(arrVal);

                        UECustom::FManagedValue revPair;
                        revMap.InitializePair(revPair);
                        std::memcpy(revMap.GetKeyPtr(revPair.GetData()), &obj, sizeof(obj));
                        std::memcpy(revMap.GetValuePtr(revPair.GetData()), &netId, sizeof(netId));
                        revMap.Add(revPair);
                        revMap.Rehash();
                    }
                }
            }
        }
    }
}

// Appends custom compost & water DataAssets into every live UFarmingSubsystem's
// CachedCompostData / CachedWaterData arrays (deduplicated by UObject*).
// FarmingSubsystem is a UTickableWorldSubsystem created on gameplay world load,
// so this runs once on world entry (LoadMapPost / ClientRestart) — zero ticking.
inline std::size_t SyncFarmingTreatments(const std::vector<RC::Unreal::UObject*>& compostAssets,
                                         const std::vector<RC::Unreal::UObject*>& waterAssets) {
    using namespace RC::Unreal;
    if (compostAssets.empty() && waterAssets.empty()) return 0;
    auto* fsClass = RT::FindClass(TEXT("/Script/Dominion.FarmingSubsystem"));
    if (!fsClass) return 0;

    TArray<UObject*> subs;
    UECustom::UObjectGlobals::GetObjectsOfClass(fsClass, subs, true);
    std::size_t addedTotal = 0;

    const auto appendUnique = [&](UObject* sub, const TCHAR* propName, const std::vector<UObject*>& assets) -> std::size_t {
        if (assets.empty()) return 0;
        auto* prop = CastField<FArrayProperty>(RT::CheckedField(sub->GetClassPrivate(), propName));
        auto* inner = prop ? CastField<FObjectProperty>(prop->GetInner()) : nullptr;
        if (!prop || !inner || inner->GetElementSize() != sizeof(UObject*))
            throw std::runtime_error(std::string("FarmingSubsystem.") + RC::to_string(propName) + " layout changed");
        auto* arr = prop->ContainerPtrToValuePtr<FScriptArray>(sub);
        if (!arr) return 0;
        std::set<UObject*> existing;
        {
            FScriptArrayHelper reader(prop, arr);
            for (int32 i = 0; i < reader.Num(); ++i) {
                UObject* cur = nullptr;
                std::memcpy(&cur, reader.GetRawPtr(i), sizeof(cur));
                if (cur) existing.insert(cur);
            }
        }
        UECustom::FScriptArrayHelper writer(arr, prop);
        std::size_t added = 0;
        for (auto* obj : assets) {
            if (!obj || existing.contains(obj)) continue;
            UECustom::FManagedValue slot;
            writer.InitializeValue(slot);
            std::memcpy(slot.GetData(), &obj, sizeof(obj));
            writer.Add(slot);
            existing.insert(obj);
            ++added;
        }
        return added;
    };

    for (auto* sub : subs) {
        if (!sub || sub->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
            continue;
        try {
            const auto addedCompost = appendUnique(sub, TEXT("CachedCompostData"), compostAssets);
            const auto addedWater = appendUnique(sub, TEXT("CachedWaterData"), waterAssets);
            addedTotal += addedCompost + addedWater;
            if ((addedCompost + addedWater) > 0 && Detail::DetailLog("farming")) {
                PS::ConsolidatedLog<RC::LogLevel::Normal>(
                    STR("[RuneSchema] [FARMING][SUBSYSTEM] synced compost={} water={} into FarmingSubsystem.\n"),
                    addedCompost, addedWater);
            }
        } catch (const std::exception& e) {
            PS::Log<RC::LogLevel::Warning>(STR("[FARMING][SUBSYSTEM] failed to register compost/water assets: {}.\n"),
                PS::ToWideSafe(e.what()));
        }
    }
    return addedTotal;
}

// Phase 2 (Post-Enrollment): applies all patches, bindings, additive loot merges,
// specialized non-standard subsystem cache syncs, and emits accurate per-loader summaries.
inline void ApplyDeclaredPatchesAndMerges(StartupArtifacts& artifacts) {
    using namespace RC::Unreal;
    const auto* cfg = PS::PSConfig::Get();
    auto& counts = artifacts.Counts;

    // Farming patches & bindings
    if (!cfg || cfg->IsLoaderEnabled("farming")) {
        for (const auto& p : PS::FarmingDefinitions::PlantPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("FarmPlantDataAsset could not be loaded");
                Detail::ApplyPlantFields(obj, p);
                RT::RootPatchedAsset(obj);
                ++counts["farming"].Patched;
            } catch (const std::exception& e) {
                ++counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][PATCH-PLANT] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::FarmingDefinitions::StagePatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("FarmPlantStageData could not be loaded");
                Detail::ApplyStageFields(obj, p);
                RT::RootPatchedAsset(obj);
                ++counts["farming"].Patched;
            } catch (const std::exception& e) {
                ++counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][PATCH-STAGE] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::FarmingDefinitions::TreatmentPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("Farm treatment DataAsset could not be loaded");
                Detail::ApplyTreatmentFields(obj, p);
                RT::RootPatchedAsset(obj);
                ++counts["farming"].Patched;
            } catch (const std::exception& e) {
                ++counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][PATCH-TREATMENT] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& sb : PS::FarmingDefinitions::SeedBindingRegistry().Snapshot()) {
            try {
                auto* seed = RT::ResolveAsset(sb.Path);
                if (!seed) throw std::runtime_error("SeedHeldEquipmentData could not be loaded");
                RT::WriteObjectOrClassRef(seed, STR("FarmPlantData"), sb.FarmPlantData);
                RT::RootPatchedAsset(seed);
                ++counts["farming"].Patched;
            } catch (const std::exception& e) {
                ++counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][SEED] '{}': {}.\n"), PS::ToWideSafe(sb.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& cb : PS::FarmingDefinitions::CompostChargeRegistry().Snapshot()) {
            try {
                auto* charge = RT::ResolveAsset(cb.Path);
                if (!charge) throw std::runtime_error("CompostChargeData could not be loaded");
                RT::WriteJsonField(charge, STR("CompostLevel"), cb.CompostLevel);
                RT::RootPatchedAsset(charge);
                ++counts["farming"].Patched;
            } catch (const std::exception& e) {
                ++counts["farming"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FARMING][COMPOST-CHARGE] '{}': {}.\n"), PS::ToWideSafe(cb.Path), PS::ToWideSafe(e.what()));
            }
        }
        // Register soft refs on Default__FarmingSettings AND sync into any already-live FarmingSubsystem.
        RegisterFarmingSettingsTreatments(artifacts.NewCompostAssets, artifacts.NewWaterAssets);
        (void)SyncFarmingTreatments(artifacts.NewCompostAssets, artifacts.NewWaterAssets);
    }

    // Trees patches & seed bindings
    if (!cfg || cfg->IsLoaderEnabled("trees")) {
        for (const auto& p : PS::TreeDefinitions::TreePatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("TreeData could not be loaded");
                Detail::ApplyTreeFields(obj, p);
                RT::RootPatchedAsset(obj);
                ++counts["trees"].Patched;
            } catch (const std::exception& e) {
                ++counts["trees"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[TREES][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::TreeDefinitions::TreeGrowthPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("TreeGrowStagesDataAsset could not be loaded");
                Detail::ApplyTreeGrowthFields(obj, p);
                RT::RootPatchedAsset(obj);
                ++counts["trees"].Patched;
            } catch (const std::exception& e) {
                ++counts["trees"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[TREES][PATCH-GROWTH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& sb : PS::TreeDefinitions::TreeSeedRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(sb.Path);
                if (!obj) throw std::runtime_error("HeldTreeSeedData could not be loaded");
                if (sb.TreeGrowStagesData) RT::WriteObjectOrClassRef(obj, STR("TreeGrowStagesData"), *sb.TreeGrowStagesData);
                if (sb.ValidPlantingRegions) RT::WriteGameplayTagContainer(obj, STR("ValidPlantingRegions"), *sb.ValidPlantingRegions);
                RT::RootPatchedAsset(obj);
                ++counts["trees"].Patched;
            } catch (const std::exception& e) {
                ++counts["trees"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[TREES][SEED] '{}': {}.\n"), PS::ToWideSafe(sb.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Loot conflict-free additive DataTable merges
    if (!cfg || cfg->IsLoaderEnabled("loot")) {
        auto* dtClass = RT::FindClass(TEXT("/Script/Engine.DataTable"));
        const auto resolveTable = [&](const std::string& path) -> UDataTable* {
            auto* obj = RT::ResolveAsset(path);
            if (!obj || (dtClass && !obj->IsA(dtClass))) throw std::runtime_error("DataTable '" + path + "' could not be loaded");
            return static_cast<UDataTable*>(obj);
        };
        for (const auto& m : PS::LootDefinitions::LootTableRegistry().Snapshot()) {
            try {
                auto* table = resolveTable(m.Table);
                if (m.DropChance) Detail::WriteDataTableRowField(table, m.Row, TEXT("DropChance"), static_cast<float>(*m.DropChance));
                if (m.Conditions) Detail::WriteDataTableRowField(table, m.Row, TEXT("Conditions"), *m.Conditions);
                if (!m.AddResources.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& r : m.AddResources) arr.push_back(r.ToUnrealJson());
                    Detail::AppendDataTableArray(table, m.Row, TEXT("Resources"), arr);
                }
                if (!m.AddRecipes.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& r : m.AddRecipes) arr.push_back(r.ToUnrealJson());
                    Detail::AppendDataTableArray(table, m.Row, TEXT("Recipes"), arr);
                }
                RT::RootPatchedAsset(table);
                ++counts["loot"].Patched;
            } catch (const std::exception& e) {
                ++counts["loot"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[LOOT][TABLE] '{}':{} -> {}.\n"),
                    PS::ToWideSafe(m.Table), PS::ToWideSafe(m.Row), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& m : PS::LootDefinitions::EnemyLootRegistry().Snapshot()) {
            try {
                auto* table = resolveTable(m.Table);
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& pl : m.AddPowerLevelTables) {
                    nlohmann::json handles = nlohmann::json::array();
                    for (const auto& h : pl.TableHandles) handles.push_back(h.ToUnrealJson());
                    arr.push_back({{"MinimumPowerLevel", pl.MinimumPowerLevel}, {"TableHandles", std::move(handles)}});
                }
                Detail::AppendDataTableArray(table, m.Row, TEXT("TablesByPowerLevel"), arr);
                RT::RootPatchedAsset(table);
                ++counts["loot"].Patched;
            } catch (const std::exception& e) {
                ++counts["loot"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[LOOT][ENEMY] '{}':{} -> {}.\n"),
                    PS::ToWideSafe(m.Table), PS::ToWideSafe(m.Row), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& m : PS::LootDefinitions::ItemSetRegistry().Snapshot()) {
            try {
                auto* table = resolveTable(m.Table);
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& r : m.AddItems) arr.push_back(r.ToUnrealJson());
                Detail::AppendDataTableArray(table, m.Row, TEXT("SpawnableItems"), arr);
                RT::RootPatchedAsset(table);
                ++counts["loot"].Patched;
            } catch (const std::exception& e) {
                ++counts["loot"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[LOOT][ITEMSET] '{}':{} -> {}.\n"),
                    PS::ToWideSafe(m.Table), PS::ToWideSafe(m.Row), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& m : PS::LootDefinitions::ItemSetRollRegistry().Snapshot()) {
            try {
                auto* table = resolveTable(m.Table);
                if (!m.AddGuaranteedItemSets.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& h : m.AddGuaranteedItemSets) arr.push_back(h.ToUnrealJson());
                    Detail::AppendDataTableArray(table, m.Row, TEXT("GuaranteedItemSets"), arr);
                }
                if (!m.AddGuaranteedStandaloneItems.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& r : m.AddGuaranteedStandaloneItems) arr.push_back(r.ToUnrealJson());
                    Detail::AppendDataTableArray(table, m.Row, TEXT("GuaranteedStandaloneItems"), arr);
                }
                if (!m.AddAdditionalItemSets.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& s : m.AddAdditionalItemSets) arr.push_back(s.ToUnrealJson());
                    Detail::AppendDataTableArray(table, m.Row, TEXT("AdditionalItemSets"), arr);
                }
                if (m.MinAdditionalSetRolls) Detail::WriteDataTableRowField(table, m.Row, TEXT("MinAdditionalSetRolls"), *m.MinAdditionalSetRolls);
                if (m.MaxAdditionalSetRolls) Detail::WriteDataTableRowField(table, m.Row, TEXT("MaxAdditionalSetRolls"), *m.MaxAdditionalSetRolls);
                RT::RootPatchedAsset(table);
                ++counts["loot"].Patched;
            } catch (const std::exception& e) {
                ++counts["loot"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[LOOT][ROLL] '{}':{} -> {}.\n"),
                    PS::ToWideSafe(m.Table), PS::ToWideSafe(m.Row), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Containers patches
    if (!cfg || cfg->IsLoaderEnabled("containers")) {
        for (const auto& p : PS::ContainerDefinitions::ContainerPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("ContainerContentDataAsset could not be loaded");
                Detail::ApplyContainerFields(obj, p);
                RT::RootPatchedAsset(obj);
                ++counts["containers"].Patched;
            } catch (const std::exception& e) {
                ++counts["containers"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[CONTAINERS][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Perks patches
    if (!cfg || cfg->IsLoaderEnabled("perks")) {
        bool touchedPerks = false;
        for (const auto& p : PS::PerkDefinitions::PerkPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("SkillPerkData could not be loaded");
                if (p.Name) RT::WriteText(obj, STR("PerkName"), *p.Name);
                if (p.Description) RT::WriteText(obj, STR("PerkDescription"), *p.Description);
                if (p.Skill || p.Level) {
                    nlohmann::json unlock = nlohmann::json::object();
                    if (p.Skill) unlock["AssociatedSkill"] = *p.Skill;
                    if (p.Level) unlock["RequiredSkillLevel"] = *p.Level;
                    RT::WriteJsonField(obj, STR("PerkUnlockInfo"), unlock);
                }
                if (p.Icon) RT::WriteJsonField(obj, STR("SkillPerkImage"), *p.Icon);
                if (p.Video) (void)BinkVideoResolver::ApplyToSkillPerk(obj, *p.Video, p.Owner);
                if (p.FeatureTag) RT::WriteGameplayTag(obj, STR("FeatureTag"), *p.FeatureTag);
                if (p.ActivateIfFeatureDisabled) RT::WriteJsonField(obj, STR("bShouldBeActivatedIfOwningFeatureDisabled"), *p.ActivateIfFeatureDisabled);
                Detail::AttachPerkModules(obj, p.AddModules, true);
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                touchedPerks = true;
                ++counts["perks"].Patched;
            } catch (const std::exception& e) {
                ++counts["perks"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[PERKS][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        if (touchedPerks) (void)PS::SkillPerkIndex::Refresh();
    }

    // WeaponEffects patches
    if (!cfg || cfg->IsLoaderEnabled("weaponeffects")) {
        for (const auto& p : PS::WeaponEffectDefinitions::EffectPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("HeldEquipmentEffectData could not be loaded");
                if (p.Name) RT::WriteText(obj, STR("Name"), *p.Name);
                Detail::ApplyWeaponEffectFields(obj, p.Fields);
                RT::RootPatchedAsset(obj);
                ++counts["weaponeffects"].Patched;
            } catch (const std::exception& e) {
                ++counts["weaponeffects"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[WEAPONEFFECTS][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Abilities patches
    if (!cfg || cfg->IsLoaderEnabled("abilities")) {
        for (const auto& p : PS::AbilityDefinitions::AbilityPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("ModularAbilityData could not be loaded");
                Detail::ApplyAbilityFields(obj, p.Fields, false);
                RT::RootPatchedAsset(obj);
                ++counts["abilities"].Patched;
            } catch (const std::exception& e) {
                ++counts["abilities"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[ABILITIES][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Followers patches
    if (!cfg || cfg->IsLoaderEnabled("followers")) {
        for (const auto& p : PS::FollowerDefinitions::FollowerPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("FollowerDataAsset could not be loaded");
                Detail::ApplyFollowerFields(obj, p.Fields);
                RT::RootPatchedAsset(obj);
                ++counts["followers"].Patched;
            } catch (const std::exception& e) {
                ++counts["followers"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[FOLLOWERS][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // AI patches + AIDataAssetSubsystem AssetNameToDataMap registration
    if (!cfg || cfg->IsLoaderEnabled("ai")) {
        for (const auto& p : PS::AIDefinitions::AIPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAIDataAsset(p.Path);
                if (!obj) throw std::runtime_error("AIDataAsset could not be loaded (try /Path/Asset.Default__Asset_C)");
                Detail::ApplyAIFields(obj, p.Fields);
                // Pin both the CDO and its Blueprint UClass so GC cannot unload and reset patches.
                RT::RootPatchedAsset(obj);
                ++counts["ai"].Patched;
            } catch (const std::exception& e) {
                ++counts["ai"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[AI][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        if (!artifacts.NewAIAssets.empty()) {
            if (auto* subClass = RT::FindClass(TEXT("/Script/Dominion.AIDataAssetSubsystem"))) {
                TArray<UObject*> subs;
                UECustom::UObjectGlobals::GetObjectsOfClass(subClass, subs, true);
                for (auto* sub : subs) {
                    if (!sub || sub->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) continue;
                    auto* mapProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(sub->GetClassPrivate(), TEXT("AssetNameToDataMap")));
                    if (!mapProp) continue;
                    UECustom::FScriptMapHelper map(mapProp, mapProp->ContainerPtrToValuePtr<void>(sub));
                    for (auto* obj : artifacts.NewAIAssets) {
                        const FString key(obj->GetName().c_str());
                        if (!map.FindValue(&key)) {
                            UECustom::FManagedValue pair;
                            map.InitializePair(pair);
                            *static_cast<FString*>(map.GetKeyPtr(pair.GetData())) = key;
                            *static_cast<UObject**>(map.GetValuePtr(pair.GetData())) = obj;
                            map.Add(pair);
                        }
                    }
                    map.Rehash();
                }
            }
        }
    }

    // Weather patches
    if (!cfg || cfg->IsLoaderEnabled("weather")) {
        for (const auto& p : PS::WeatherDefinitions::ProfilePatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("DynamicWeatherProfile could not be loaded");
                if (p.ReplaceEntries) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& e : *p.ReplaceEntries) arr.push_back(Detail::WeatherEntryToJson(e));
                    RT::WriteJsonField(obj, STR("WeatherEntries"), arr);
                }
                if (!p.AddEntries.empty()) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& e : p.AddEntries) arr.push_back(Detail::WeatherEntryToJson(e));
                    auto* prop = CastField<FArrayProperty>(RT::CheckedField(obj->GetClassPrivate(), STR("WeatherEntries")));
                    if (prop) PropertyHelper::CopyJsonValueToContainer(obj, prop, PropertyHelper::BuildAppendValue(prop, arr));
                }
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["weather"].Patched;
            } catch (const std::exception& e) {
                ++counts["weather"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[WEATHER][PATCH-PROFILE] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::WeatherDefinitions::RegionalWeatherRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("RegionalWeather could not be loaded");
                if (p.WeatherProfile) RT::WriteObjectOrClassRef(obj, STR("WeatherProfile"), *p.WeatherProfile);
                if (p.AlternativeWeatherProfile) RT::WriteObjectOrClassRef(obj, STR("AlternativeWeatherProfile"), *p.AlternativeWeatherProfile);
                if (p.DailyChanceOfAlternative) RT::WriteJsonField(obj, STR("DailyChanceOfUsingAlternativeProfile"), static_cast<float>(*p.DailyChanceOfAlternative));
                if (p.MinDayForAlternative) RT::WriteJsonField(obj, STR("MinWeatherDayNumToUseAlternativeProfile"), *p.MinDayForAlternative);
                if (p.WeatherType) RT::WriteJsonField(obj, STR("WeatherType"), *p.WeatherType);
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["weather"].Patched;
            } catch (const std::exception& e) {
                ++counts["weather"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[WEATHER][PATCH-REGIONAL] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Difficulty patches + DifficultyDataSubsystem cache enrollment
    if (!cfg || cfg->IsLoaderEnabled("difficulty")) {
        for (const auto& p : PS::DifficultyDefinitions::SettingPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("DifficultySettingData could not be loaded");
                Detail::ApplyDifficultyFields(obj, p.Fields);
                RT::RootPatchedAsset(obj);
                ++counts["difficulty"].Patched;
            } catch (const std::exception& e) {
                ++counts["difficulty"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[DIFFICULTY][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        if (!artifacts.NewDifficultyAssets.empty()) {
            EnrollDifficultySubsystemAssets(artifacts.NewDifficultyAssets);
        }
    }

    // Notifications patches
    if (!cfg || cfg->IsLoaderEnabled("notifications")) {
        for (const auto& p : PS::NotificationDefinitions::FTUEPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("FTUENotificationData could not be loaded");
                Detail::ApplyFTUEFields(obj, p.Fields);
                RT::RootPatchedAsset(obj);
                ++counts["notifications"].Patched;
            } catch (const std::exception& e) {
                ++counts["notifications"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[NOTIFICATIONS][PATCH-FTUE] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::NotificationDefinitions::FixedTextPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("FixedTextNotificationData could not be loaded");
                if (!p.AddTagToText.empty()) {
                    nlohmann::json mapJson = nlohmann::json::object();
                    for (const auto& [tag, txt] : p.AddTagToText) mapJson[tag] = txt;
                    RT::WriteMapField(obj, STR("TagToTextMap"), mapJson, true);
                }
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["notifications"].Patched;
            } catch (const std::exception& e) {
                ++counts["notifications"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[NOTIFICATIONS][PATCH-FIXEDTEXT] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Hooks patches
    if (!cfg || cfg->IsLoaderEnabled("hooks")) {
        for (const auto& p : PS::HookDefinitions::HookPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("Hook DataAsset could not be loaded");
                if (p.CanBeTriggeredMultipleTimes) RT::WriteJsonField(obj, STR("bCanBeTriggeredMultipleTimes"), *p.CanBeTriggeredMultipleTimes);
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["hooks"].Patched;
            } catch (const std::exception& e) {
                ++counts["hooks"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[HOOKS][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Emotes patches
    if (!cfg || cfg->IsLoaderEnabled("emotes")) {
        for (const auto& p : PS::EmoteDefinitions::EmotePatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("EmoteData could not be loaded");
                if (p.DisplayName) RT::WriteText(obj, STR("EmoteDisplayName"), *p.DisplayName);
                if (p.Icon) RT::WriteObjectOrClassRef(obj, STR("EmoteIcon"), *p.Icon);
                if (p.Montage) RT::WriteObjectOrClassRef(obj, STR("EmoteMontage"), *p.Montage);
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["emotes"].Patched;
            } catch (const std::exception& e) {
                ++counts["emotes"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[EMOTES][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // StatusEffects patches
    if (!cfg || cfg->IsLoaderEnabled("statuseffects")) {
        for (const auto& p : PS::StatusEffectDefinitions::StatusEffectPatchRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("StatusEffectData could not be loaded");
                Detail::ApplyStatusEffectFields(obj, p.Fields);
                RT::RootPatchedAsset(obj);
                ++counts["statuseffects"].Patched;
            } catch (const std::exception& e) {
                ++counts["statuseffects"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[STATUSEFFECTS][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Runecrafting patches
    if (!cfg || cfg->IsLoaderEnabled("runecrafting")) {
        for (const auto& p : PS::RunecraftingDefinitions::RunecraftingRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("RunecraftingData could not be loaded");
                if (p.AttunementAngleTolerance) RT::WriteJsonField(obj, STR("AttunementAngleTolerance"), static_cast<float>(*p.AttunementAngleTolerance));
                if (p.InfusionAngleTolerance) RT::WriteJsonField(obj, STR("InfusionAngleTolerance"), static_cast<float>(*p.InfusionAngleTolerance));
                if (p.AttunementPhaseDuration) RT::WriteJsonField(obj, STR("AttunementPhaseDuration"), static_cast<float>(*p.AttunementPhaseDuration));
                if (p.XPMultiplierAutoCraft) RT::WriteJsonField(obj, STR("XPMultiplierAutoCraft"), static_cast<float>(*p.XPMultiplierAutoCraft));
                if (p.XPMultiplierAttune) RT::WriteJsonField(obj, STR("XPMultiplierAttune"), static_cast<float>(*p.XPMultiplierAttune));
                if (!p.AddBonusXPMultipliers.empty()) {
                    nlohmann::json mapJson = nlohmann::json::object();
                    for (const auto& [rpath, mult] : p.AddBonusXPMultipliers) mapJson[rpath] = static_cast<float>(mult);
                    RT::WriteMapField(obj, STR("RecipeDataToBonusXPMultiplier"), mapJson, true);
                }
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["runecrafting"].Patched;
            } catch (const std::exception& e) {
                ++counts["runecrafting"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[RUNECRAFTING][PATCH] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::RunecraftingDefinitions::DifficultyRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("RunecraftingDifficultyData could not be loaded");
                if (p.BonusReward) RT::WriteJsonField(obj, STR("BonusReward"), static_cast<float>(*p.BonusReward));
                if (p.BonusRewardOverrideWithPerk) RT::WriteJsonField(obj, STR("BonusRewardOverrideWithPerk"), static_cast<float>(*p.BonusRewardOverrideWithPerk));
                if (p.InfusionPhaseDuration) RT::WriteJsonField(obj, STR("InfusionPhaseDuration"), static_cast<float>(*p.InfusionPhaseDuration));
                if (p.InfusionNumMaxCracks) RT::WriteJsonField(obj, STR("InfusionNumMaxCracks"), *p.InfusionNumMaxCracks);
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["runecrafting"].Patched;
            } catch (const std::exception& e) {
                ++counts["runecrafting"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[RUNECRAFTING][DIFFICULTY] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
        for (const auto& p : PS::RunecraftingDefinitions::ColorRegistry().Snapshot()) {
            try {
                auto* obj = RT::ResolveAsset(p.Path);
                if (!obj) throw std::runtime_error("RunecraftingColorData could not be loaded");
                RT::ApplyReflectedProperties(obj, p.Properties);
                RT::RootPatchedAsset(obj);
                ++counts["runecrafting"].Patched;
            } catch (const std::exception& e) {
                ++counts["runecrafting"].Errors;
                PS::Log<RC::LogLevel::Warning>(STR("[RUNECRAFTING][COLORS] '{}': {}.\n"), PS::ToWideSafe(p.Path), PS::ToWideSafe(e.what()));
            }
        }
    }

    // Emit accurate post-execution summaries reflecting real created, patched, and failed counts.
    for (const auto& [loader, c] : counts) {
        const auto total = c.Created + c.Patched + c.Errors;
        if (total > 0) PS::LoaderSummary(loader, total, c.Created, c.Patched, 0, c.Errors);
    }
}

// Builds deferred standalone NewPerks that reference JSON-created NewSkills skills
// (must run after CreateDeclaredNewSkills()).
inline std::vector<FamilyBatch> BuildDeferredNewPerks(std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    std::vector<FamilyBatch> batches;
    const auto* cfg = PS::PSConfig::Get();
    if (cfg && !cfg->IsLoaderEnabled("perks")) return batches;
    std::size_t created = 0, errors = 0;
    for (const auto& pk : PS::PerkDefinitions::NewPerkRegistry().Snapshot()) {
        const auto foldedSkill = PS::CookedPakRegistryManifest::Detail::Fold(pk.Skill);
        if (!foldedSkill.starts_with("/game/runeschema/")) continue;
        UObject* obj = nullptr;
        try {
            auto* skillObj = RT::ResolveAsset(pk.Skill);
            auto* skillClass = RT::FindClass(TEXT("/Script/Dominion.SkillData"));
            if (!skillObj || (skillClass && !skillObj->IsA(skillClass)))
                throw std::runtime_error("Skill '" + pk.Skill + "' could not be loaded");
            obj = RT::ConstructDataAsset(TEXT("/Script/Dominion.SkillPerkData"), pk.Path, pk.Template, createdObjects, true);
            RT::WriteIdentity(obj, pk.PersistenceID, pk.InternalName);
            RT::WriteText(obj, STR("PerkName"), pk.Name);
            if (!pk.Description.empty()) RT::WriteText(obj, STR("PerkDescription"), pk.Description);
            RT::WriteJsonField(obj, STR("PerkUnlockInfo"), nlohmann::json{
                {"AssociatedSkill", RC::to_string(skillObj->GetPathName())},
                {"RequiredSkillLevel", pk.Level}
            });
            const auto icon = pk.Icon.empty() ? std::string(PS::SkillDefinitions::DefaultPerkIcon) : pk.Icon;
            RT::WriteSoftRef(obj, STR("SkillPerkImage"), icon);
            if (pk.Video) (void)BinkVideoResolver::ApplyToSkillPerk(obj, *pk.Video, pk.Owner);
            if (pk.FeatureTag) RT::WriteGameplayTag(obj, STR("FeatureTag"), *pk.FeatureTag);
            if (pk.ActivateIfFeatureDisabled) RT::WriteJsonField(obj, STR("bShouldBeActivatedIfOwningFeatureDisabled"), *pk.ActivateIfFeatureDisabled);
            Detail::AttachPerkModules(obj, pk.Modules, false);
            RT::ApplyReflectedProperties(obj, pk.Properties);
            Detail::RecordFamilyPath(batches, pk.Owner, pk.Source, "SkillPerks", pk.Path);
            ++created;
        } catch (const std::exception& e) {
            Detail::RollbackFailedAsset(obj, createdObjects);
            ++errors;
            PS::Log<RC::LogLevel::Warning>(STR("[PERKS][NEW] owner='{}' id='{}': {}.\n"),
                PS::ToWideSafe(pk.Owner), PS::ToWideSafe(pk.Id), PS::ToWideSafe(e.what()));
        }
    }
    if (created + errors > 0) PS::LoaderSummary("perks", created + errors, created, 0, 0, errors);
    return batches;
}

// Loads, roots, and enrolls cooked PAK assets declared under the 7 extended NativeRegistries lanes:
// AIDataAssets, DifficultySettings, Emotes, Followers, Runecrafting, StatusEffects, WeatherProfiles.
inline bool EnrollCookedExtendedLanes(std::set<std::string>& reported) {
    using namespace RC::Unreal;
    bool mutated = false;

    const auto enrollAI = [](const std::vector<UObject*>& assets) {
        if (assets.empty()) return;
        if (auto* subClass = RT::FindClass(TEXT("/Script/Dominion.AIDataAssetSubsystem"))) {
            TArray<UObject*> subs;
            UECustom::UObjectGlobals::GetObjectsOfClass(subClass, subs, true);
            for (auto* sub : subs) {
                if (!sub || sub->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) continue;
                auto* mapProp = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(sub->GetClassPrivate(), TEXT("AssetNameToDataMap")));
                if (!mapProp) continue;
                UECustom::FScriptMapHelper map(mapProp, mapProp->ContainerPtrToValuePtr<void>(sub));
                for (auto* obj : assets) {
                    const FString key(obj->GetName().c_str());
                    if (!map.FindValue(&key)) {
                        UECustom::FManagedValue pair;
                        map.InitializePair(pair);
                        *static_cast<FString*>(map.GetKeyPtr(pair.GetData())) = key;
                        *static_cast<UObject**>(map.GetValuePtr(pair.GetData())) = obj;
                        map.Add(pair);
                    }
                }
                map.Rehash();
            }
        }
    };

    for (const auto& manifest : PS::CookedPakRegistryManifest::ReadPublished()) {
        for (const auto& lane : manifest.AssetLanes) {
            const auto& name = lane.Name;
            const bool isExtended = (name == "AIDataAssets" || name == "DifficultySettings"
                || name == "Emotes" || name == "Followers" || name == "Runecrafting"
                || name == "StatusEffects" || name == "WeatherProfiles");
            if (!isExtended || lane.Paths.empty()) continue;

            const auto reportKey = "cooked-extended:" + manifest.Source + ":" + name;
            std::vector<UObject*> resolved;
            std::size_t failed = 0;
            for (const auto& path : lane.Paths) {
                UObject* obj = (name == "AIDataAssets") ? RT::ResolveAIDataAsset(path) : RT::ResolveAsset(path);
                if (!obj) { ++failed; continue; }
                bool classOk = true;
                if (name == "DifficultySettings") { auto* c = RT::FindClass(TEXT("/Script/Dominion.DifficultySettingData")); classOk = !c || obj->IsA(c); }
                else if (name == "Emotes") { auto* c = RT::FindClass(TEXT("/Script/Dominion.EmoteData")); classOk = !c || obj->IsA(c); }
                else if (name == "Followers") { auto* c = RT::FindClass(TEXT("/Script/Dominion.FollowerDataAsset")); classOk = !c || obj->IsA(c); }
                else if (name == "StatusEffects") { auto* c = RT::FindClass(TEXT("/Script/Dominion.StatusEffectData")); classOk = !c || obj->IsA(c); }
                else if (name == "WeatherProfiles") {
                    auto* c1 = RT::FindClass(TEXT("/Script/Dominion.DynamicWeatherProfile"));
                    auto* c2 = RT::FindClass(TEXT("/Script/Dominion.RegionalWeather"));
                    classOk = (!c1 && !c2) || (c1 && obj->IsA(c1)) || (c2 && obj->IsA(c2));
                } else if (name == "Runecrafting") {
                    auto* c1 = RT::FindClass(TEXT("/Script/Dominion.RunecraftingData"));
                    auto* c2 = RT::FindClass(TEXT("/Script/Dominion.RunecraftingDifficultyData"));
                    auto* c3 = RT::FindClass(TEXT("/Script/Dominion.RunecraftingColorData"));
                    classOk = (!c1 && !c2 && !c3) || (c1 && obj->IsA(c1)) || (c2 && obj->IsA(c2)) || (c3 && obj->IsA(c3));
                }
                if (!classOk) { ++failed; continue; }
                RT::RootPatchedAsset(obj);
                resolved.push_back(obj);
            }
            if (!resolved.empty()) {
                if (name == "AIDataAssets") enrollAI(resolved);
                else if (name == "DifficultySettings") EnrollDifficultySubsystemAssets(resolved);
                mutated = true;
                if (reported.insert(reportKey + ":ready").second) {
                    PS::Log<RC::LogLevel::Normal>(
                        STR("[NATIVE-REGISTRY][ENROLLED] owner='{}' lane='{}' assets={} rejected={}.\n"),
                        PS::ToWideSafe(manifest.Owner), PS::ToWideSafe(name), resolved.size(), failed);
                }
            } else if (failed > 0 && reported.insert(reportKey + ":rejected").second) {
                PS::Log<RC::LogLevel::Warning>(
                    STR("[NATIVE-REGISTRY][REJECTED] owner='{}' lane='{}': {} asset(s) could not be resolved or had wrong class.\n"),
                    PS::ToWideSafe(manifest.Owner), PS::ToWideSafe(name), failed);
            }
        }
    }
    return mutated;
}

} // namespace DragonWilds::ExtendedLoadersRuntime
