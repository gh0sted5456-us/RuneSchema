#pragma once
// Declarations read by the `followers` and `ai` loaders:
// - mods/<Mod>/followers/*.json(c) -> FollowerDataAsset
// - mods/<Mod>/ai/*.json(c)        -> AIDataAsset
#include "Core/DataAssetDefinitions.h"

namespace PS::FollowerDefinitions {

namespace D = PS::DataAssetDefinitions;

struct FollowerFields {
    std::optional<std::string> FollowerClass;
    std::optional<double> Lifetime, Cooldown;
    std::optional<int> PowerLevel;
    std::optional<std::string> EffectDuringSummon;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewFollower {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    FollowerFields Fields;
};

struct FollowerPatch {
    std::string Owner, Source, Path;
    FollowerFields Fields;
};

struct Document {
    std::vector<NewFollower> NewFollowers;
    std::vector<FollowerPatch> Followers;
};

inline std::string NewFollowerPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Followers", "FOLLOWER_", id);
}

inline FollowerFields ParseFields(const nlohmann::json& body, const std::string& label) {
    FollowerFields f;
    f.FollowerClass = D::OptionalObjectPath(body, "FollowerClass", label, true);
    f.Lifetime = D::OptionalNumber(body, "Lifetime", 0.0, 86400.0, label);
    f.Cooldown = D::OptionalNumber(body, "Cooldown", 0.0, 86400.0, label);
    f.PowerLevel = D::OptionalInt(body, "PowerLevel", 0, 1000, label);
    f.EffectDuringSummon = D::OptionalObjectPath(body, "EffectDuringSummon", label, true);
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Followers document must be a JSON object");
    D::Keys(doc, {"NewFollowers", "Followers"}, "Followers document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewFollowers"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Followers.NewFollowers must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Followers.NewFollowers id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Followers.NewFollowers." + id + " must be an object");
            const std::string label = "Followers.NewFollowers." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "FollowerClass", "Lifetime",
                           "Cooldown", "PowerLevel", "EffectDuringSummon", "Properties"}, label);
            NewFollower n;
            n.Owner = owner; n.Source = source; n.Id = id;
            n.Path = NewFollowerPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "Follower", "FOLLOWER", id, n.PersistenceID, n.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) n.Template = *tpl;
            n.Fields = ParseFields(body, label);
            if (n.Template.empty() && (!n.Fields.FollowerClass || n.Fields.FollowerClass->empty()))
                throw std::runtime_error(label + " requires Template or FollowerClass");
            out.NewFollowers.push_back(std::move(n));
        }
    }

    if (const auto it = doc.find("Followers"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Followers.Followers must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Followers.Followers key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Followers.Followers entry must be non-empty");
            const std::string label = "Followers.Followers['" + path + "']";
            D::Keys(body, {"FollowerClass", "Lifetime", "Cooldown", "PowerLevel", "EffectDuringSummon", "Properties"}, label);
            FollowerPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Fields = ParseFields(body, label);
            out.Followers.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Followers document must declare NewFollowers or Followers");
    return out;
}

inline D::Registry<NewFollower>& NewFollowerRegistry() { static D::Registry<NewFollower> r; return r; }
inline D::Registry<FollowerPatch>& FollowerPatchRegistry() { static D::Registry<FollowerPatch> r; return r; }
inline void ClearAll() { NewFollowerRegistry().Clear(); FollowerPatchRegistry().Clear(); }

} // namespace PS::FollowerDefinitions

namespace PS::AIDefinitions {

namespace D = PS::DataAssetDefinitions;

struct AIFields {
    std::optional<std::string> AIName;
    std::optional<std::map<std::string, std::string>> VariantAINames;
    std::optional<std::string> Archetype;   // Aggressive, Defensive, Passive, Bird, NeutralUntilAttacked
    std::optional<std::string> CombatStyle; // Melee, Ranged
    std::optional<bool> IsBoss, IsColossal, Magical, IgnoreDifficultyScaling;
    std::optional<double> DamageMultiplier;
    std::optional<std::vector<std::string>> GameplayTags;
    std::optional<std::string> DifficultyScalingCategoryTag;
    std::optional<std::string> AudioAIIdentifier;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewAI {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    AIFields Fields;
};

struct AIPatch {
    std::string Owner, Source, Path;
    AIFields Fields;
};

struct Document {
    std::vector<NewAI> NewAI;
    std::vector<AIPatch> AI;
};

inline std::string NewAIPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "AI", "AI_", id);
}

inline AIFields ParseFields(const nlohmann::json& body, const std::string& label) {
    AIFields f;
    f.AIName = D::OptionalText(body, "AIName", label, 128);
    if (const auto it = body.find("VariantAINames"); it != body.end()) {
        if (!it->is_object() || it->size() > 32) throw std::runtime_error(label + ": VariantAINames must be an object (max 32)");
        std::map<std::string, std::string> m;
        for (const auto& [tag, val] : it->items()) {
            if (!D::GameplayTag(tag) || !val.is_string() || val.get_ref<const std::string&>().size() > 128)
                throw std::runtime_error(label + ": VariantAINames entries must map GameplayTag -> string");
            m.emplace(tag, val.get<std::string>());
        }
        f.VariantAINames = std::move(m);
    }
    if (auto a = D::OptionalText(body, "Archetype", label, 64)) {
        static constexpr std::array<const char*, 5> Valid{"Aggressive", "Defensive", "Passive", "Bird", "NeutralUntilAttacked"};
        bool ok = false;
        for (const auto* v : Valid) if (*a == v || *a == std::string("AI_ARCHETYPE::") + v) ok = true;
        if (!ok) throw std::runtime_error(label + ": unknown AI_ARCHETYPE '" + *a + "'");
        f.Archetype = *a;
    }
    if (auto c = D::OptionalText(body, "CombatStyle", label, 64)) {
        if (*c != "Melee" && *c != "Ranged" && *c != "AI_COMBAT_STYLE::Melee" && *c != "AI_COMBAT_STYLE::Ranged")
            throw std::runtime_error(label + ": CombatStyle must be 'Melee' or 'Ranged'");
        f.CombatStyle = *c;
    }
    f.IsBoss = D::OptionalBool(body, "IsBoss", label);
    f.IsColossal = D::OptionalBool(body, "IsColossal", label);
    f.Magical = D::OptionalBool(body, "Magical", label);
    f.IgnoreDifficultyScaling = D::OptionalBool(body, "IgnoreDifficultyScaling", label);
    f.DamageMultiplier = D::OptionalNumber(body, "DamageMultiplier", 0.0, 1000.0, label);
    f.GameplayTags = D::OptionalTagList(body, "GameplayTags", label, 64);
    f.DifficultyScalingCategoryTag = D::OptionalGameplayTag(body, "DifficultyScalingCategoryTag", label, true);
    f.AudioAIIdentifier = D::OptionalGameplayTag(body, "AudioAIIdentifier", label, true);
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("AI document must be a JSON object");
    D::Keys(doc, {"NewAI", "AI"}, "AI document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewAI"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("AI.NewAI must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("AI.NewAI id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("AI.NewAI." + id + " must be an object");
            const std::string label = "AI.NewAI." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "AIName", "VariantAINames", "Archetype",
                           "CombatStyle", "IsBoss", "IsColossal", "Magical", "IgnoreDifficultyScaling",
                           "DamageMultiplier", "GameplayTags", "DifficultyScalingCategoryTag",
                           "AudioAIIdentifier", "Properties"}, label);
            NewAI a;
            a.Owner = owner; a.Source = source; a.Id = id;
            a.Path = NewAIPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "AIData", "AI", id, a.PersistenceID, a.InternalName, label);
            a.Template = D::RequireObjectPath(body, "Template", label);
            a.Fields = ParseFields(body, label);
            out.NewAI.push_back(std::move(a));
        }
    }

    if (const auto it = doc.find("AI"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("AI.AI must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("AI.AI key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("AI.AI entry must be non-empty");
            const std::string label = "AI.AI['" + path + "']";
            D::Keys(body, {"AIName", "VariantAINames", "Archetype", "CombatStyle", "IsBoss", "IsColossal",
                           "Magical", "IgnoreDifficultyScaling", "DamageMultiplier", "GameplayTags",
                           "DifficultyScalingCategoryTag", "AudioAIIdentifier", "Properties"}, label);
            AIPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Fields = ParseFields(body, label);
            out.AI.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("AI document must declare NewAI or AI");
    return out;
}

inline D::Registry<NewAI>& NewAIRegistry() { static D::Registry<NewAI> r; return r; }
inline D::Registry<AIPatch>& AIPatchRegistry() { static D::Registry<AIPatch> r; return r; }
inline void ClearAll() { NewAIRegistry().Clear(); AIPatchRegistry().Clear(); }

} // namespace PS::AIDefinitions
