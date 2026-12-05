#pragma once
#include "Loader/SurgeEvadeRules.h"
#include "Loader/ShadowveilRules.h"
#include "Loader/EquipmentEffectRules.h"
#include "Loader/EquipmentItemRules.h"
#include "Loader/AmmoFamilyRules.h"
#include "Loader/MagicAmmoRules.h"
namespace DragonWilds::EquipmentRules {
struct Rules {
    SurgeEvadeRules::Rules surge;
    ShadowveilRules::Rules shadowveil;
    EquipmentEffectRules::Rules effects;
    EquipmentItemRules::Rules items;
    AmmoFamilyRules::Rules ammo;
    MagicAmmoRules::Rules magicAmmo;
    MagicAmmoRules::GameplayTagRules gameplayTags;
};
inline void Merge(Rules& current, const nlohmann::json& document) {
    if (!document.is_object() || document.empty()) throw std::runtime_error("Expected equipment behavior rules");
    auto staged = current;
    if (document.contains("ShadowveilWearables") && document.contains("ShadowveilAttackEvadeWearables"))
        throw std::runtime_error("Use one Shadowveil rule format per document");
    bool hasRule = false;
    for (const auto& [key, value] : document.items()) {
        if (key == "$Comment") {
            if (!value.is_string()) throw std::runtime_error("Equipment $Comment must be a string");
            continue;
        }
        hasRule = true;
        if (key == "SurgeEvadeLegs") SurgeEvadeRules::Merge(staged.surge, {{key, value}});
        else if (key == "ShadowveilAttackEvadeWearables" || key == "ShadowveilWearables") ShadowveilRules::Merge(staged.shadowveil, {{key, value}});
        else if (key == "GrantedEffects") EquipmentEffectRules::Merge(staged.effects, value);
        else if (key == "Items") EquipmentItemRules::Merge(staged.items, value);
        else if (key == "AmmoFamilies") AmmoFamilyRules::Merge(staged.ammo, value);
        else if (key == "MagicAmmo") MagicAmmoRules::Merge(staged.magicAmmo, value);
        else if (key == "GameplayTags") MagicAmmoRules::MergeGameplayTags(staged.gameplayTags, value);
        else throw std::runtime_error("Unsupported equipment behavior: " + key);
    }
    if (!hasRule) throw std::runtime_error("Expected at least one equipment rule");
    current = std::move(staged);
}
}
