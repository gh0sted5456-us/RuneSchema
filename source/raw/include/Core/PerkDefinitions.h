#pragma once
// Declarations read by the `perks` loader from mods/<Mod>/perks/*.json(c).
// Creates or patches standalone SkillPerkData entries attachable to ANY vanilla or mod skill,
// supporting all 9 native SkillPerkModule_* subclasses.
#include "Core/DataAssetDefinitions.h"
#include "Core/VideoReference.h"

namespace PS::PerkDefinitions {

namespace D = PS::DataAssetDefinitions;

struct StatBuffSpec {
    std::string GameplayEffectData;        // SkillPerkModule_StatBuff.GameplayEffectData
    double ModifierAmount = 0.0;
    std::string ModifierOperation = "Add"; // Add / Multiply / Override (or raw byte name)
    bool ShowInPassiveList = true;
    bool ShowInTooltip = true;
};

struct GameplayTagsSpec {
    std::vector<std::string> ServerOnlyTags;
    std::vector<std::string> ReplicatedTags;
};

struct WeightReductionSpec {
    std::string Tag;
    double Multiplier = 1.0;
};

struct PerkModulesSpec {
    std::vector<StatBuffSpec> StatBuffs;
    std::vector<std::string> GameplayEffects;         // SkillPerkModule_GameplayEffect
    std::optional<GameplayTagsSpec> GameplayTags;     // SkillPerkModule_GameplayTags
    std::vector<WeightReductionSpec> WeightReductions;// SkillPerkModule_ItemWeightReduction
    std::vector<std::string> Recipes;                 // SkillPerkModule_Recipes
    std::vector<std::string> BuildingPieces;          // SkillPerkModule_BuildingPieces
    std::vector<std::string> ProcessingEffects;       // SkillPerkModule_ProcessingStationEffect
    std::string Spell;                                // SkillPerkModule_Spell
    std::string Prayer;                               // SkillPerkModule_Prayer

    bool Empty() const {
        return StatBuffs.empty() && GameplayEffects.empty() && !GameplayTags
            && WeightReductions.empty() && Recipes.empty() && BuildingPieces.empty()
            && ProcessingEffects.empty() && Spell.empty() && Prayer.empty();
    }
};

struct NewPerk {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::string Name;
    std::string Description;
    std::string Skill;                     // AssociatedSkill path (vanilla, cooked, or NewSkills)
    int Level = 1;                         // RequiredSkillLevel
    std::string Icon;
    std::optional<PS::VideoReference::Spec> Video;
    std::optional<std::string> FeatureTag;
    std::optional<bool> ActivateIfFeatureDisabled;
    PerkModulesSpec Modules;
    nlohmann::json Properties = nlohmann::json::object();
};

struct PerkPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> Name, Description, Skill, Icon, FeatureTag;
    std::optional<int> Level;
    std::optional<bool> ActivateIfFeatureDisabled;
    std::optional<PS::VideoReference::Spec> Video;
    PerkModulesSpec AddModules;            // Additive: appends new modules to PerkModules
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<NewPerk> NewPerks;
    std::vector<PerkPatch> Perks;
};

inline std::string NewPerkPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Perks", "PERK_", id);
}

inline PerkModulesSpec ParseModules(const nlohmann::json& body, const std::string& label) {
    PerkModulesSpec m;
    if (const auto it = body.find("StatBuffs"); it != body.end()) {
        if (!it->is_array() || it->size() > 16) throw std::runtime_error(label + ": StatBuffs must be an array (max 16)");
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string rLabel = label + ".StatBuffs[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(rLabel + " must be an object");
            D::Keys(row, {"GameplayEffectData", "ModifierAmount", "ModifierOperation", "ShowInPassiveList", "ShowInTooltip"}, rLabel);
            StatBuffSpec sb;
            sb.GameplayEffectData = D::RequireObjectPath(row, "GameplayEffectData", rLabel);
            if (auto amt = D::OptionalNumber(row, "ModifierAmount", -1e6, 1e6, rLabel)) sb.ModifierAmount = *amt;
            else throw std::runtime_error(rLabel + ": ModifierAmount is required");
            if (auto op = D::OptionalText(row, "ModifierOperation", rLabel, 64)) sb.ModifierOperation = *op;
            if (auto b = D::OptionalBool(row, "ShowInPassiveList", rLabel)) sb.ShowInPassiveList = *b;
            if (auto b = D::OptionalBool(row, "ShowInTooltip", rLabel)) sb.ShowInTooltip = *b;
            m.StatBuffs.push_back(std::move(sb));
        }
    }
    if (auto ge = D::OptionalPathList(body, "GameplayEffects", label, 16)) m.GameplayEffects = std::move(*ge);
    if (const auto it = body.find("GameplayTags"); it != body.end()) {
        if (!it->is_object()) throw std::runtime_error(label + ": GameplayTags must be an object");
        D::Keys(*it, {"ServerOnly", "Replicated"}, label + ".GameplayTags");
        GameplayTagsSpec gt;
        if (auto s = D::OptionalTagList(*it, "ServerOnly", label + ".GameplayTags", 32)) gt.ServerOnlyTags = std::move(*s);
        if (auto r = D::OptionalTagList(*it, "Replicated", label + ".GameplayTags", 32)) gt.ReplicatedTags = std::move(*r);
        if (gt.ServerOnlyTags.empty() && gt.ReplicatedTags.empty())
            throw std::runtime_error(label + ".GameplayTags requires ServerOnly or Replicated tags");
        m.GameplayTags = std::move(gt);
    }
    if (const auto it = body.find("WeightReductions"); it != body.end()) {
        if (!it->is_array() || it->size() > 16) throw std::runtime_error(label + ": WeightReductions must be an array (max 16)");
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string rLabel = label + ".WeightReductions[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(rLabel + " must be an object");
            D::Keys(row, {"Tag", "Multiplier"}, rLabel);
            WeightReductionSpec wr;
            auto tag = D::OptionalGameplayTag(row, "Tag", rLabel);
            if (!tag) throw std::runtime_error(rLabel + ": Tag is required");
            wr.Tag = *tag;
            auto mult = D::OptionalNumber(row, "Multiplier", 0.0, 10.0, rLabel);
            if (!mult) throw std::runtime_error(rLabel + ": Multiplier is required");
            wr.Multiplier = *mult;
            m.WeightReductions.push_back(std::move(wr));
        }
    }
    if (auto r = D::OptionalPathList(body, "Recipes", label, 64)) m.Recipes = std::move(*r);
    if (auto b = D::OptionalPathList(body, "BuildingPieces", label, 64)) m.BuildingPieces = std::move(*b);
    if (auto pe = D::OptionalPathList(body, "ProcessingEffects", label, 16)) m.ProcessingEffects = std::move(*pe);
    if (auto sp = D::OptionalObjectPath(body, "Spell", label)) m.Spell = *sp;
    if (auto pr = D::OptionalObjectPath(body, "Prayer", label)) m.Prayer = *pr;
    return m;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Perks document must be a JSON object");
    D::Keys(doc, {"NewPerks", "Perks"}, "Perks document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewPerks"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Perks.NewPerks must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Perks.NewPerks id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Perks.NewPerks." + id + " must be an object");
            const std::string label = "Perks.NewPerks." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "Name", "Description", "Skill", "Level",
                           "Icon", "Video", "FeatureTag", "ActivateIfFeatureDisabled", "StatBuffs",
                           "GameplayEffects", "GameplayTags", "WeightReductions", "Recipes", "BuildingPieces",
                           "ProcessingEffects", "Spell", "Prayer", "Properties"}, label);
            NewPerk p;
            p.Owner = owner; p.Source = source; p.Id = id;
            p.Path = NewPerkPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "SkillPerk", "PERK", id, p.PersistenceID, p.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) p.Template = *tpl;
            p.Name = D::RequireText(body, "Name", label, 128);
            if (auto desc = D::OptionalText(body, "Description", label, 1024, true)) p.Description = *desc;
            p.Skill = D::RequireObjectPath(body, "Skill", label);
            auto lvl = D::OptionalInt(body, "Level", 1, 200, label);
            if (!lvl) throw std::runtime_error(label + ": Level is required (1..200)");
            p.Level = *lvl;
            if (auto icon = D::OptionalObjectPath(body, "Icon", label)) p.Icon = *icon;
            if (const auto vit = body.find("Video"); vit != body.end())
                p.Video = PS::VideoReference::Parse(*vit, true, PS::VideoReference::SoundMode::None, {}, {}, label + ".Video");
            p.FeatureTag = D::OptionalGameplayTag(body, "FeatureTag", label, true);
            p.ActivateIfFeatureDisabled = D::OptionalBool(body, "ActivateIfFeatureDisabled", label);
            p.Modules = ParseModules(body, label);
            p.Properties = D::OptionalProperties(body, label);
            out.NewPerks.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("Perks"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Perks.Perks must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Perks.Perks key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Perks.Perks entry must be non-empty");
            const std::string label = "Perks.Perks['" + path + "']";
            D::Keys(body, {"Name", "Description", "Skill", "Level", "Icon", "Video", "FeatureTag",
                           "ActivateIfFeatureDisabled", "StatBuffs", "GameplayEffects", "GameplayTags",
                           "WeightReductions", "Recipes", "BuildingPieces", "ProcessingEffects",
                           "Spell", "Prayer", "Properties"}, label);
            PerkPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Name = D::OptionalText(body, "Name", label, 128);
            p.Description = D::OptionalText(body, "Description", label, 1024, true);
            p.Skill = D::OptionalObjectPath(body, "Skill", label);
            p.Level = D::OptionalInt(body, "Level", 1, 200, label);
            p.Icon = D::OptionalObjectPath(body, "Icon", label);
            if (const auto vit = body.find("Video"); vit != body.end())
                p.Video = PS::VideoReference::Parse(*vit, true, PS::VideoReference::SoundMode::None, {}, {}, label + ".Video");
            p.FeatureTag = D::OptionalGameplayTag(body, "FeatureTag", label, true);
            p.ActivateIfFeatureDisabled = D::OptionalBool(body, "ActivateIfFeatureDisabled", label);
            p.AddModules = ParseModules(body, label);
            p.Properties = D::OptionalProperties(body, label);
            out.Perks.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Perks document must declare NewPerks or Perks");
    return out;
}

inline D::Registry<NewPerk>& NewPerkRegistry() { static D::Registry<NewPerk> r; return r; }
inline D::Registry<PerkPatch>& PerkPatchRegistry() { static D::Registry<PerkPatch> r; return r; }
inline void ClearAll() { NewPerkRegistry().Clear(); PerkPatchRegistry().Clear(); }

} // namespace PS::PerkDefinitions
