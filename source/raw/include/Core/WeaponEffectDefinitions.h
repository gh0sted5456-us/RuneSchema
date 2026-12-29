#pragma once
// Declarations read by the `weaponeffects` loader from mods/<Mod>/weaponeffects/*.json(c).
// Covers HeldEquipmentEffectData (weapon oils, imbues, enchants, on-hit/crit/equip GEs).
#include "Core/DataAssetDefinitions.h"

namespace PS::WeaponEffectDefinitions {

namespace D = PS::DataAssetDefinitions;

struct WeaponEffectFields {
    std::optional<std::string> EffectCategory; // Magical, Physical
    std::optional<bool> RemoveOnUnequip;
    std::optional<bool> HasTimeLimit;
    std::optional<double> TimeLimitSeconds;
    std::optional<double> AdditiveDamageMultiplier;
    std::optional<double> ForceMultiplier;
    std::optional<std::vector<std::string>> AdditiveDamageTypes;
    std::optional<int> AdditiveAttackProperties;
    std::optional<bool> AdditionalDamageEvent;
    std::optional<double> AdditionalDamageFraction;
    std::optional<std::vector<std::string>> AdditionalDamageTypes;
    std::optional<std::string> OnHitEffect;
    std::optional<std::string> OnCriticalHitEffect;
    std::optional<std::string> OnEquipEffect;
    std::optional<std::string> Icon;
    std::optional<std::string> AudioOverrideTag;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewWeaponEffect {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::string Name;
    WeaponEffectFields Fields;
};

struct WeaponEffectPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> Name;
    WeaponEffectFields Fields;
};

struct Document {
    std::vector<NewWeaponEffect> NewEffects;
    std::vector<WeaponEffectPatch> Effects;
};

inline std::string NewEffectPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "WeaponEffects", "HEED_", id);
}

inline WeaponEffectFields ParseFields(const nlohmann::json& body, const std::string& label) {
    WeaponEffectFields f;
    if (auto cat = D::OptionalText(body, "EffectCategory", label, 64)) {
        if (*cat != "Magical" && *cat != "Physical" && *cat != "EHeldEquipmentEffectCategory::Magical" && *cat != "EHeldEquipmentEffectCategory::Physical")
            throw std::runtime_error(label + ": EffectCategory must be 'Magical' or 'Physical'");
        f.EffectCategory = *cat;
    }
    f.RemoveOnUnequip = D::OptionalBool(body, "RemoveOnUnequip", label);
    f.HasTimeLimit = D::OptionalBool(body, "HasTimeLimit", label);
    f.TimeLimitSeconds = D::OptionalNumber(body, "TimeLimitSeconds", 0.0, 86400.0, label);
    if (f.TimeLimitSeconds && !f.HasTimeLimit) f.HasTimeLimit = (*f.TimeLimitSeconds > 0.0);
    f.AdditiveDamageMultiplier = D::OptionalNumber(body, "AdditiveDamageMultiplier", -10.0, 100.0, label);
    f.ForceMultiplier = D::OptionalNumber(body, "ForceMultiplier", 0.0, 100.0, label);
    f.AdditiveDamageTypes = D::OptionalTagList(body, "AdditiveDamageTypes", label, 32);
    f.AdditiveAttackProperties = D::OptionalInt(body, "AdditiveAttackProperties", 0, 1000000, label);
    f.AdditionalDamageEvent = D::OptionalBool(body, "AdditionalDamageEvent", label);
    f.AdditionalDamageFraction = D::OptionalNumber(body, "AdditionalDamageFraction", 0.0, 100.0, label);
    f.AdditionalDamageTypes = D::OptionalTagList(body, "AdditionalDamageTypes", label, 32);
    f.OnHitEffect = D::OptionalObjectPath(body, "OnHitEffect", label, true);
    f.OnCriticalHitEffect = D::OptionalObjectPath(body, "OnCriticalHitEffect", label, true);
    f.OnEquipEffect = D::OptionalObjectPath(body, "OnEquipEffect", label, true);
    f.Icon = D::OptionalObjectPath(body, "Icon", label, true);
    f.AudioOverrideTag = D::OptionalGameplayTag(body, "AudioOverrideTag", label, true);
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("WeaponEffects document must be a JSON object");
    D::Keys(doc, {"NewEffects", "Effects"}, "WeaponEffects document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewEffects"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("WeaponEffects.NewEffects must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("WeaponEffects.NewEffects id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("WeaponEffects.NewEffects." + id + " must be an object");
            const std::string label = "WeaponEffects.NewEffects." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "Name", "EffectCategory", "RemoveOnUnequip",
                           "HasTimeLimit", "TimeLimitSeconds", "AdditiveDamageMultiplier", "ForceMultiplier",
                           "AdditiveDamageTypes", "AdditiveAttackProperties", "AdditionalDamageEvent",
                           "AdditionalDamageFraction", "AdditionalDamageTypes", "OnHitEffect", "OnCriticalHitEffect",
                           "OnEquipEffect", "Icon", "AudioOverrideTag", "Properties"}, label);
            NewWeaponEffect e;
            e.Owner = owner; e.Source = source; e.Id = id;
            e.Path = NewEffectPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "WeaponEffect", "HEED", id, e.PersistenceID, e.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) e.Template = *tpl;
            e.Name = D::RequireText(body, "Name", label, 128);
            e.Fields = ParseFields(body, label);
            out.NewEffects.push_back(std::move(e));
        }
    }

    if (const auto it = doc.find("Effects"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("WeaponEffects.Effects must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("WeaponEffects.Effects key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("WeaponEffects.Effects entry must be non-empty");
            const std::string label = "WeaponEffects.Effects['" + path + "']";
            D::Keys(body, {"Name", "EffectCategory", "RemoveOnUnequip", "HasTimeLimit", "TimeLimitSeconds",
                           "AdditiveDamageMultiplier", "ForceMultiplier", "AdditiveDamageTypes",
                           "AdditiveAttackProperties", "AdditionalDamageEvent", "AdditionalDamageFraction",
                           "AdditionalDamageTypes", "OnHitEffect", "OnCriticalHitEffect", "OnEquipEffect",
                           "Icon", "AudioOverrideTag", "Properties"}, label);
            WeaponEffectPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Name = D::OptionalText(body, "Name", label, 128);
            p.Fields = ParseFields(body, label);
            out.Effects.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("WeaponEffects document must declare NewEffects or Effects");
    return out;
}

inline D::Registry<NewWeaponEffect>& NewEffectRegistry() { static D::Registry<NewWeaponEffect> r; return r; }
inline D::Registry<WeaponEffectPatch>& EffectPatchRegistry() { static D::Registry<WeaponEffectPatch> r; return r; }
inline void ClearAll() { NewEffectRegistry().Clear(); EffectPatchRegistry().Clear(); }

} // namespace PS::WeaponEffectDefinitions
