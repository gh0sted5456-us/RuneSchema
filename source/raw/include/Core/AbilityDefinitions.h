#pragma once
// Declarations read by the `abilities` loader from mods/<Mod>/abilities/*.json(c).
// Covers ModularAbilityData (combat spells, weapon specials, tool abilities)
// and targeted edits on cloned AbilityModule_Static subobjects.
#include "Core/DataAssetDefinitions.h"

namespace PS::AbilityDefinitions {

namespace D = PS::DataAssetDefinitions;

struct ModulePatch {
    std::optional<int> Index;              // 0-based module index inside Modules.Modules
    std::optional<std::string> ClassName;  // Substring or exact AbilityModule_Static class name match
    nlohmann::json Properties = nlohmann::json::object();
};

struct AbilityFields {
    std::optional<std::string> AbilityTag;
    std::optional<std::string> ActivationRequirementsStrategy;
    std::optional<bool> BlockInventoryDuringExecution;
    std::optional<bool> KeepPlayerActionActiveAfterActivation;
    std::optional<bool> AllowActivationWhileFalling;
    std::optional<bool> AllowActivationWhileInteracting;
    std::vector<ModulePatch> ModulePatches;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewAbility {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    AbilityFields Fields;
};

struct AbilityPatch {
    std::string Owner, Source, Path;
    AbilityFields Fields;
};

struct Document {
    std::vector<NewAbility> NewAbilities;
    std::vector<AbilityPatch> Abilities;
};

inline std::string NewAbilityPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Abilities", "ABILITY_", id);
}

inline AbilityFields ParseFields(const nlohmann::json& body, const std::string& label) {
    AbilityFields f;
    f.AbilityTag = D::OptionalGameplayTag(body, "AbilityTag", label, true);
    f.ActivationRequirementsStrategy = D::OptionalObjectPath(body, "ActivationRequirementsStrategy", label, true);
    f.BlockInventoryDuringExecution = D::OptionalBool(body, "BlockInventoryDuringExecution", label);
    f.KeepPlayerActionActiveAfterActivation = D::OptionalBool(body, "KeepPlayerActionActiveAfterActivation", label);
    f.AllowActivationWhileFalling = D::OptionalBool(body, "AllowActivationWhileFalling", label);
    f.AllowActivationWhileInteracting = D::OptionalBool(body, "AllowActivationWhileInteracting", label);
    if (const auto it = body.find("ModulePatches"); it != body.end()) {
        if (!it->is_array() || it->size() > 32) throw std::runtime_error(label + ": ModulePatches must be an array (max 32)");
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string rLabel = label + ".ModulePatches[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(rLabel + " must be an object");
            D::Keys(row, {"Index", "ClassName", "Properties"}, rLabel);
            ModulePatch mp;
            mp.Index = D::OptionalInt(row, "Index", 0, 128, rLabel);
            mp.ClassName = D::OptionalText(row, "ClassName", rLabel, 128);
            if (!mp.Index && !mp.ClassName)
                throw std::runtime_error(rLabel + " requires Index or ClassName");
            mp.Properties = D::OptionalProperties(row, rLabel, {});
            if (mp.Properties.empty()) throw std::runtime_error(rLabel + ": Properties must be non-empty");
            f.ModulePatches.push_back(std::move(mp));
        }
    }
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Abilities document must be a JSON object");
    D::Keys(doc, {"NewAbilities", "Abilities"}, "Abilities document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewAbilities"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Abilities.NewAbilities must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Abilities.NewAbilities id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Abilities.NewAbilities." + id + " must be an object");
            const std::string label = "Abilities.NewAbilities." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "AbilityTag",
                           "ActivationRequirementsStrategy", "BlockInventoryDuringExecution",
                           "KeepPlayerActionActiveAfterActivation", "AllowActivationWhileFalling",
                           "AllowActivationWhileInteracting", "ModulePatches", "Properties"}, label);
            NewAbility a;
            a.Owner = owner; a.Source = source; a.Id = id;
            a.Path = NewAbilityPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "ModularAbility", "ABILITY", id, a.PersistenceID, a.InternalName, label);
            a.Template = D::RequireObjectPath(body, "Template", label);
            a.Fields = ParseFields(body, label);
            out.NewAbilities.push_back(std::move(a));
        }
    }

    if (const auto it = doc.find("Abilities"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Abilities.Abilities must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Abilities.Abilities key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Abilities.Abilities entry must be non-empty");
            const std::string label = "Abilities.Abilities['" + path + "']";
            D::Keys(body, {"AbilityTag", "ActivationRequirementsStrategy", "BlockInventoryDuringExecution",
                           "KeepPlayerActionActiveAfterActivation", "AllowActivationWhileFalling",
                           "AllowActivationWhileInteracting", "ModulePatches", "Properties"}, label);
            AbilityPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Fields = ParseFields(body, label);
            out.Abilities.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Abilities document must declare NewAbilities or Abilities");
    return out;
}

inline D::Registry<NewAbility>& NewAbilityRegistry() { static D::Registry<NewAbility> r; return r; }
inline D::Registry<AbilityPatch>& AbilityPatchRegistry() { static D::Registry<AbilityPatch> r; return r; }
inline void ClearAll() { NewAbilityRegistry().Clear(); AbilityPatchRegistry().Clear(); }

} // namespace PS::AbilityDefinitions
