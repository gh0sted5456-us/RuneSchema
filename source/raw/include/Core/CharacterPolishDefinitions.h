#pragma once
// Declarations read by the `emotes`, `statuseffects`, and `runecrafting` loaders:
// - mods/<Mod>/emotes/*.json(c)        -> EmoteData
// - mods/<Mod>/statuseffects/*.json(c) -> StatusEffectData
// - mods/<Mod>/runecrafting/*.json(c)  -> RunecraftingData, RunecraftingDifficultyData, RunecraftingColorData
#include "Core/DataAssetDefinitions.h"

namespace PS::EmoteDefinitions {

namespace D = PS::DataAssetDefinitions;

struct NewEmote {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::string DisplayName;
    std::optional<std::string> Icon, Montage;
    nlohmann::json Properties = nlohmann::json::object();
};

struct EmotePatch {
    std::string Owner, Source, Path;
    std::optional<std::string> DisplayName, Icon, Montage;
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<NewEmote> NewEmotes;
    std::vector<EmotePatch> Emotes;
};

inline std::string NewEmotePath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Emotes", "EMOTE_", id);
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Emotes document must be a JSON object");
    D::Keys(doc, {"NewEmotes", "Emotes"}, "Emotes document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewEmotes"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Emotes.NewEmotes must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Emotes.NewEmotes id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Emotes.NewEmotes." + id + " must be an object");
            const std::string label = "Emotes.NewEmotes." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "DisplayName", "Icon", "Montage", "Properties"}, label);
            NewEmote e;
            e.Owner = owner; e.Source = source; e.Id = id;
            e.Path = NewEmotePath(owner, id);
            D::ParseIdentityOverrides(body, owner, "Emote", "EMOTE", id, e.PersistenceID, e.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) e.Template = *tpl;
            e.DisplayName = D::RequireText(body, "DisplayName", label, 128);
            e.Icon = D::OptionalObjectPath(body, "Icon", label, true);
            e.Montage = D::OptionalObjectPath(body, "Montage", label, true);
            e.Properties = D::OptionalProperties(body, label);
            out.NewEmotes.push_back(std::move(e));
        }
    }

    if (const auto it = doc.find("Emotes"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Emotes.Emotes must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Emotes.Emotes key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Emotes.Emotes entry must be non-empty");
            const std::string label = "Emotes.Emotes['" + path + "']";
            D::Keys(body, {"DisplayName", "Icon", "Montage", "Properties"}, label);
            EmotePatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.DisplayName = D::OptionalText(body, "DisplayName", label, 128);
            p.Icon = D::OptionalObjectPath(body, "Icon", label, true);
            p.Montage = D::OptionalObjectPath(body, "Montage", label, true);
            p.Properties = D::OptionalProperties(body, label);
            out.Emotes.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Emotes document must declare NewEmotes or Emotes");
    return out;
}

inline D::Registry<NewEmote>& NewEmoteRegistry() { static D::Registry<NewEmote> r; return r; }
inline D::Registry<EmotePatch>& EmotePatchRegistry() { static D::Registry<EmotePatch> r; return r; }
inline void ClearAll() { NewEmoteRegistry().Clear(); EmotePatchRegistry().Clear(); }

} // namespace PS::EmoteDefinitions

namespace PS::StatusEffectDefinitions {

namespace D = PS::DataAssetDefinitions;

struct StatusEffectFields {
    std::optional<std::string> EffectTag, EffectName, EffectDescription, HUDIcon, IdlePoseAnimSequence;
    std::optional<bool> ShowOnHUD, ShowProgressBar;
    std::optional<double> DisplayThreshold, IdlePoseAnimAlpha;
    std::optional<std::array<double, 4>> Color1, Color2; // Byte RGBA (0..255)
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewStatusEffect {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    StatusEffectFields Fields;
};

struct StatusEffectPatch {
    std::string Owner, Source, Path;
    StatusEffectFields Fields;
};

struct Document {
    std::vector<NewStatusEffect> NewStatusEffects;
    std::vector<StatusEffectPatch> StatusEffects;
};

inline std::string NewStatusEffectPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "StatusEffects", "STATUS_", id);
}

inline StatusEffectFields ParseFields(const nlohmann::json& body, const std::string& label) {
    StatusEffectFields f;
    f.EffectTag = D::OptionalGameplayTag(body, "EffectTag", label);
    f.EffectName = D::OptionalText(body, "EffectName", label, 128);
    f.EffectDescription = D::OptionalText(body, "EffectDescription", label, 1024, true);
    f.HUDIcon = D::OptionalObjectPath(body, "HUDIcon", label, true);
    f.ShowOnHUD = D::OptionalBool(body, "ShowOnHUD", label);
    f.ShowProgressBar = D::OptionalBool(body, "ShowProgressBar", label);
    f.DisplayThreshold = D::OptionalNumber(body, "DisplayThreshold", 0.0, 100000.0, label);
    f.Color1 = D::OptionalColor(body, "Color1", label, true);
    f.Color2 = D::OptionalColor(body, "Color2", label, true);
    f.IdlePoseAnimSequence = D::OptionalObjectPath(body, "IdlePoseAnimSequence", label, true);
    f.IdlePoseAnimAlpha = D::OptionalNumber(body, "IdlePoseAnimAlpha", 0.0, 1.0, label);
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("StatusEffects document must be a JSON object");
    D::Keys(doc, {"NewStatusEffects", "StatusEffects"}, "StatusEffects document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewStatusEffects"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("StatusEffects.NewStatusEffects must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("StatusEffects.NewStatusEffects id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("StatusEffects.NewStatusEffects." + id + " must be an object");
            const std::string label = "StatusEffects.NewStatusEffects." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "EffectTag", "EffectName",
                           "EffectDescription", "HUDIcon", "ShowOnHUD", "ShowProgressBar", "DisplayThreshold",
                           "Color1", "Color2", "IdlePoseAnimSequence", "IdlePoseAnimAlpha", "Properties"}, label);
            NewStatusEffect s;
            s.Owner = owner; s.Source = source; s.Id = id;
            s.Path = NewStatusEffectPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "StatusEffect", "STATUS", id, s.PersistenceID, s.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) s.Template = *tpl;
            s.Fields = ParseFields(body, label);
            if (!s.Fields.EffectName && s.Template.empty())
                throw std::runtime_error(label + " requires EffectName or Template");
            out.NewStatusEffects.push_back(std::move(s));
        }
    }

    if (const auto it = doc.find("StatusEffects"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("StatusEffects.StatusEffects must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("StatusEffects.StatusEffects key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("StatusEffects.StatusEffects entry must be non-empty");
            const std::string label = "StatusEffects.StatusEffects['" + path + "']";
            D::Keys(body, {"EffectTag", "EffectName", "EffectDescription", "HUDIcon", "ShowOnHUD",
                           "ShowProgressBar", "DisplayThreshold", "Color1", "Color2",
                           "IdlePoseAnimSequence", "IdlePoseAnimAlpha", "Properties"}, label);
            StatusEffectPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Fields = ParseFields(body, label);
            out.StatusEffects.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("StatusEffects document must declare NewStatusEffects or StatusEffects");
    return out;
}

inline D::Registry<NewStatusEffect>& NewStatusEffectRegistry() { static D::Registry<NewStatusEffect> r; return r; }
inline D::Registry<StatusEffectPatch>& StatusEffectPatchRegistry() { static D::Registry<StatusEffectPatch> r; return r; }
inline void ClearAll() { NewStatusEffectRegistry().Clear(); StatusEffectPatchRegistry().Clear(); }

} // namespace PS::StatusEffectDefinitions

namespace PS::RunecraftingDefinitions {

namespace D = PS::DataAssetDefinitions;

struct RunecraftingPatch {
    std::string Owner, Source, Path;
    std::optional<double> AttunementAngleTolerance, InfusionAngleTolerance, AttunementPhaseDuration;
    std::optional<double> XPMultiplierAutoCraft, XPMultiplierAttune;
    std::map<std::string, double> AddBonusXPMultipliers; // Recipe path -> float
    nlohmann::json Properties = nlohmann::json::object();
};

struct RunecraftingDifficultyPatch {
    std::string Owner, Source, Path;
    std::optional<double> BonusReward, BonusRewardOverrideWithPerk, InfusionPhaseDuration;
    std::optional<int> InfusionNumMaxCracks;
    nlohmann::json Properties = nlohmann::json::object();
};

struct RunecraftingColorPatch {
    std::string Owner, Source, Path;
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<RunecraftingPatch> Runecrafting;
    std::vector<RunecraftingDifficultyPatch> Difficulty;
    std::vector<RunecraftingColorPatch> Colors;
};

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Runecrafting document must be a JSON object");
    D::Keys(doc, {"Runecrafting", "Difficulty", "Colors"}, "Runecrafting document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("Runecrafting"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Runecrafting.Runecrafting must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Runecrafting.Runecrafting key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Runecrafting entry must be non-empty");
            const std::string label = "Runecrafting.Runecrafting['" + path + "']";
            D::Keys(body, {"AttunementAngleTolerance", "InfusionAngleTolerance", "AttunementPhaseDuration",
                           "XPMultiplierAutoCraft", "XPMultiplierAttune", "AddBonusXPMultipliers", "Properties"}, label);
            RunecraftingPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.AttunementAngleTolerance = D::OptionalNumber(body, "AttunementAngleTolerance", 0.0, 360.0, label);
            p.InfusionAngleTolerance = D::OptionalNumber(body, "InfusionAngleTolerance", 0.0, 360.0, label);
            p.AttunementPhaseDuration = D::OptionalNumber(body, "AttunementPhaseDuration", 0.1, 3600.0, label);
            p.XPMultiplierAutoCraft = D::OptionalNumber(body, "XPMultiplierAutoCraft", 0.0, 1000.0, label);
            p.XPMultiplierAttune = D::OptionalNumber(body, "XPMultiplierAttune", 0.0, 1000.0, label);
            if (const auto bit = body.find("AddBonusXPMultipliers"); bit != body.end()) {
                if (!bit->is_object() || bit->size() > 128) throw std::runtime_error(label + ": AddBonusXPMultipliers must be an object");
                for (const auto& [rpath, mult] : bit->items()) {
                    if (!D::ObjectPath(rpath) || !mult.is_number() || !std::isfinite(mult.get<double>()))
                        throw std::runtime_error(label + ": invalid recipe XP multiplier for '" + rpath + "'");
                    p.AddBonusXPMultipliers.emplace(rpath, mult.get<double>());
                }
            }
            p.Properties = D::OptionalProperties(body, label);
            out.Runecrafting.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("Difficulty"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Runecrafting.Difficulty must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Runecrafting.Difficulty key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Runecrafting.Difficulty entry must be non-empty");
            const std::string label = "Runecrafting.Difficulty['" + path + "']";
            D::Keys(body, {"BonusReward", "BonusRewardOverrideWithPerk", "InfusionPhaseDuration",
                           "InfusionNumMaxCracks", "Properties"}, label);
            RunecraftingDifficultyPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.BonusReward = D::OptionalNumber(body, "BonusReward", 0.0, 1000.0, label);
            p.BonusRewardOverrideWithPerk = D::OptionalNumber(body, "BonusRewardOverrideWithPerk", 0.0, 1000.0, label);
            p.InfusionPhaseDuration = D::OptionalNumber(body, "InfusionPhaseDuration", 0.1, 3600.0, label);
            p.InfusionNumMaxCracks = D::OptionalInt(body, "InfusionNumMaxCracks", 0, 100, label);
            p.Properties = D::OptionalProperties(body, label);
            out.Difficulty.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("Colors"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Runecrafting.Colors must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Runecrafting.Colors key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Runecrafting.Colors entry must be non-empty");
            const std::string label = "Runecrafting.Colors['" + path + "']";
            D::Keys(body, {"Properties"}, label);
            RunecraftingColorPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Properties = D::OptionalProperties(body, label);
            if (p.Properties.empty()) throw std::runtime_error(label + ": Properties is required");
            out.Colors.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Runecrafting document must declare Runecrafting, Difficulty, or Colors");
    return out;
}

inline D::Registry<RunecraftingPatch>& RunecraftingRegistry() { static D::Registry<RunecraftingPatch> r; return r; }
inline D::Registry<RunecraftingDifficultyPatch>& DifficultyRegistry() { static D::Registry<RunecraftingDifficultyPatch> r; return r; }
inline D::Registry<RunecraftingColorPatch>& ColorRegistry() { static D::Registry<RunecraftingColorPatch> r; return r; }
inline void ClearAll() {
    RunecraftingRegistry().Clear(); DifficultyRegistry().Clear(); ColorRegistry().Clear();
}

} // namespace PS::RunecraftingDefinitions
