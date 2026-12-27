#pragma once
// Declarations read by the `skills` loader from mods/<Mod>/skills/*.json(c).
// Pure validation and a process-wide list; no engine calls, so contract tests can cover it.
//
// {
//   "Skills": {
//     "/<Mod>/Skills/SKILL_X.SKILL_X": {
//       "PersistenceID": "...", "InternalName": "...",   // optional checks against the cooked asset
//       "MaxLevel": 99,                                   // optional override applied before enrollment
//       "SkillType": 40,                                  // optional fixed ESkill value; normally assigned (SkillTypeAllocation.h)
//       "XPSources": [ { "Id": "block", "Function": "/Script/Pkg.Class:Function", "XP": 12,
//                        "Subject": "Self", "Where": { "bFlag": true }, "CooldownSeconds": 0.5 } ]
//     }
//   },
//   "GameSkills": { "/Game/.../SKILL_Y.SKILL_Y": { "XPSources": [ ... ] } }  // XP sources for the game's own skills
// }
#include "Core/CookedPakRegistryManifest.h"
#include "Core/VideoReference.h"
#include "Loader/DialogueSaveIdentity.h"
#include <algorithm>
#include <cctype>
#include <utility>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace PS::SkillDefinitions {

inline constexpr std::size_t MaxSkillsPerDocument = 256;
inline constexpr std::size_t MaxSourcesPerSkill = 32;
inline constexpr std::size_t MaxWhereEntries = 8;
inline constexpr int MaxXPPerAward = 1000000;
inline constexpr int MaxLevelLimit = 200;

struct XPSource {
    std::string Id;
    std::string Function;               // Full UFunction path: /Script/Pkg.Class:Function or /Game/...Class_C:Function
    int XP = 0;
    std::string Subject = "Self";       // "Self" or the name of an object parameter that leads to the player
    nlohmann::json Where = nlohmann::json::object(); // Parameter name -> required bool, integer or string value
    double CooldownSeconds = 0;
    std::string FunctionName() const { return Function.substr(Function.rfind(':') + 1); }
};

struct Skill {
    std::string Owner, Source, Path;
    std::optional<std::string> PersistenceID, InternalName;
    std::optional<int> MaxLevel;
    std::vector<XPSource> XPSources;
    std::optional<int> SkillType;   // Pinned ESkill value (1-255); unset lets RuneSchema assign a free one.
};

namespace Detail {
inline bool Token(const std::string& value, std::size_t limit = 96) {
    return !value.empty() && value.size() <= limit && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}
inline bool Identity(const std::string& value) {
    return !value.empty() && value.size() <= 128 && std::all_of(value.begin(), value.end(), [](unsigned char c) { return c > 32 && c < 127; });
}
// A reflected function path: '/', a package, '.', a class, ':', a function name. No spaces or traversal.
inline bool FunctionPath(const std::string& value) {
    if (value.size() < 6 || value.size() > 512 || value.front() != '/' || value.find("..") != value.npos) return false;
    if (std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 33 || c > 126 || c == '\\'; })) return false;
    const auto colon = value.rfind(':');
    const auto dot = value.find('.');
    return colon != value.npos && dot != value.npos && dot < colon && value.find(':') == colon && Token(value.substr(colon + 1), 128);
}
inline void Keys(const nlohmann::json& object, std::initializer_list<const char*> allowed, const std::string& where) {
    for (const auto& [key, value] : object.items()) {
        if (key == "$Comment") continue;
        if (std::find_if(allowed.begin(), allowed.end(), [&](const char* name) { return key == name; }) == allowed.end())
            throw std::runtime_error(where + ": unknown field '" + key + "'");
    }
}
inline int Integer(const nlohmann::json& value, int low, int high, const std::string& what) {
    if (!value.is_number_integer()) throw std::runtime_error(what + " must be an integer");
    const auto number = value.get<long long>();
    if (number < low || number > high) throw std::runtime_error(what + " must be between " + std::to_string(low) + " and " + std::to_string(high));
    return static_cast<int>(number);
}
// Any full object path (game or mod content); actions may name existing game effects and items.
inline bool ObjectPath(const std::string& value) {
    if (value.size() < 4 || value.size() > 1024 || value.front() != '/' || value.find("..") != value.npos) return false;
    if (std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 33 || c > 126 || c == '\\' || c == ':'; })) return false;
    const auto dot = value.find('.', value.find_last_of('/') + 1);
    return dot != value.npos && dot + 1 < value.size() && value.find('.', dot + 1) == value.npos;
}
} // namespace Detail

inline XPSource ParseSource(const nlohmann::json& body, const std::string& where) {
    if (!body.is_object()) throw std::runtime_error(where + " must be an object");
    Detail::Keys(body, {"Id", "Function", "XP", "Subject", "Where", "CooldownSeconds"}, where);
    XPSource source;
    if (!body.contains("Id") || !body["Id"].is_string() || !Detail::Token(source.Id = body["Id"].get<std::string>()))
        throw std::runtime_error(where + ".Id must be a short name of letters, digits, '_' or '-'");
    const auto label = where + " '" + source.Id + "'";
    if (!body.contains("Function") || !body["Function"].is_string() || !Detail::FunctionPath(source.Function = body["Function"].get<std::string>()))
        throw std::runtime_error(label + ": Function must be a full path such as /Script/Dominion.SomeComponent:SomeFunction");
    if (!body.contains("XP")) throw std::runtime_error(label + ": XP is required");
    source.XP = Detail::Integer(body["XP"], 1, MaxXPPerAward, label + ": XP");
    if (body.contains("Subject")) {
        if (!body["Subject"].is_string() || !Detail::Token(source.Subject = body["Subject"].get<std::string>(), 128))
            throw std::runtime_error(label + ": Subject must be \"Self\" or a parameter name");
    }
    if (body.contains("Where")) {
        const auto& filter = body["Where"];
        if (!filter.is_object() || filter.size() > MaxWhereEntries) throw std::runtime_error(label + ": Where must be an object with at most 8 parameters");
        for (const auto& [name, value] : filter.items()) {
            if (!Detail::Token(name, 128)) throw std::runtime_error(label + ": Where parameter names must be plain identifiers");
            if (!value.is_boolean() && !value.is_number_integer() && !(value.is_string() && value.get<std::string>().size() <= 128))
                throw std::runtime_error(label + ": Where values must be true/false, an integer or a short string");
        }
        source.Where = filter;
    }
    if (body.contains("CooldownSeconds")) {
        const auto& value = body["CooldownSeconds"];
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < 0 || value.get<double>() > 3600)
            throw std::runtime_error(label + ": CooldownSeconds must be between 0 and 3600");
        source.CooldownSeconds = value.get<double>();
    }
    return source;
}

// An XPSources array of at most 32 entries with unique Ids; `required` also refuses an empty array.
inline std::vector<XPSource> ParseSources(const nlohmann::json& sources, const std::string& label, bool required) {
    if (!sources.is_array() || sources.size() > MaxSourcesPerSkill || (required && sources.empty()))
        throw std::runtime_error(label + ": XPSources must be an array of " + (required ? "1 to 32" : "at most 32") + " entries");
    std::vector<XPSource> result;
    std::set<std::string> ids;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        auto parsed = ParseSource(sources[i], label + " XPSources[" + std::to_string(i) + "]");
        if (!ids.insert(parsed.Id).second) throw std::runtime_error(label + ": duplicate XP source Id '" + parsed.Id + "'");
        result.push_back(std::move(parsed));
    }
    return result;
}

// Parses one skills document. Every skill path must be the mod's own cooked asset.
inline std::vector<Skill> Parse(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    if (!document.is_object()) throw std::runtime_error("A skills document must be an object with a \"Skills\" map");
    Detail::Keys(document, {"Skills", "NewSkills", "GameSkills", "Perks", "SpellXP"}, "Skills document");
    if ((document.contains("NewSkills") || document.contains("GameSkills") || document.contains("Perks") || document.contains("SpellXP")) && !document.contains("Skills")) return {};
    if (!document.contains("Skills") || !document["Skills"].is_object())
        throw std::runtime_error("A skills document needs a \"Skills\" object keyed by cooked SkillData path");
    const auto& skills = document["Skills"];
    if (skills.size() > MaxSkillsPerDocument) throw std::runtime_error("A skills document may declare at most 256 skills");
    std::vector<Skill> result;
    std::set<std::string> seen;
    for (const auto& [path, body] : skills.items()) {
        if (!CookedPakRegistryManifest::Detail::OwnedObjectPath(path, owner))
            throw std::runtime_error("Skill '" + path + "' must be a full cooked object path owned by this mod (/" + owner + "/.../Asset.Asset)");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second) throw std::runtime_error("Duplicate skill path: " + path);
        if (!body.is_object()) throw std::runtime_error("Skill '" + path + "' must map to an object");
        Detail::Keys(body, {"PersistenceID", "InternalName", "MaxLevel", "SkillType", "XPSources"}, "Skill '" + path + "'");
        Skill skill{owner, source, path, std::nullopt, std::nullopt, std::nullopt, {}, std::nullopt};
        for (const auto* field : {"PersistenceID", "InternalName"}) {
            if (!body.contains(field)) continue;
            if (!body[field].is_string() || !Detail::Identity(body[field].get<std::string>()))
                throw std::runtime_error("Skill '" + path + "': " + field + " must be a non-empty string without spaces");
            (std::string_view(field) == "PersistenceID" ? skill.PersistenceID : skill.InternalName) = body[field].get<std::string>();
        }
        if (body.contains("MaxLevel")) skill.MaxLevel = Detail::Integer(body["MaxLevel"], 1, MaxLevelLimit, "Skill '" + path + "': MaxLevel");
        if (body.contains("SkillType")) skill.SkillType = Detail::Integer(body["SkillType"], 1, 255, "Skill '" + path + "': SkillType");
        if (body.contains("XPSources")) skill.XPSources = ParseSources(body["XPSources"], "Skill '" + path + "'", false);
        result.push_back(std::move(skill));
    }
    return result;
}

// ---- XP sources for the game's own skills ----------------------------------------------------------
// "GameSkills": { "/Game/Gameplay/Character/Player/Skills/SKILL_Artisan.SKILL_Artisan": { "XPSources": [ ... ] } }
// Adds XP sources to a skill the game already registers (vanilla, or an add-on mount such as /Fishing/).
// Nothing is enrolled and the cooked asset is not changed, so saves are unaffected when the mod is removed.
inline constexpr std::size_t MaxGameSkillsPerDocument = 64;

inline std::vector<Skill> ParseGameSkills(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    std::vector<Skill> result;
    if (!document.is_object() || !document.contains("GameSkills")) return result;
    const auto& skills = document["GameSkills"];
    if (!skills.is_object() || skills.empty() || skills.size() > MaxGameSkillsPerDocument)
        throw std::runtime_error("\"GameSkills\" must be an object of 1 to 64 game skills keyed by SkillData path");
    std::set<std::string> seen;
    for (const auto& [path, body] : skills.items()) {
        const auto label = "Game skill '" + path + "'";
        const auto folded = CookedPakRegistryManifest::Detail::Fold(path);
        if (!Detail::ObjectPath(path) || folded.starts_with("/script/") || folded.starts_with("/engine/"))
            throw std::runtime_error(label + " must be a full SkillData object path (/Mount/Path/Asset.Asset)");
        if (CookedPakRegistryManifest::Detail::OwnedObjectPath(path, owner))
            throw std::runtime_error(label + " is this mod's own asset; declare it under \"Skills\"");
        if (folded.find("/deprecatedskills/") != std::string::npos)
            throw std::runtime_error(label + " is a retired skill the game does not register, so players have no record for it; restore it as a mod-owned copy under \"Skills\"");
        if (!seen.insert(folded).second) throw std::runtime_error("Duplicate game skill path: " + path);
        if (!body.is_object()) throw std::runtime_error(label + " must map to an object");
        for (const auto* field : {"PersistenceID", "InternalName", "MaxLevel"})
            if (body.contains(field)) throw std::runtime_error(label + ": " + field + " is not supported for game skills; GameSkills entries take only XPSources");
        Detail::Keys(body, {"XPSources"}, label);
        if (!body.contains("XPSources")) throw std::runtime_error(label + ": XPSources is required");
        Skill skill{owner, source, path, std::nullopt, std::nullopt, std::nullopt, ParseSources(body["XPSources"], label, true)};
        result.push_back(std::move(skill));
    }
    return result;
}

// ---- Perk triggers -------------------------------------------------------------------------------
// "Perks": { "/<Mod>/Perks/PERK_X.PERK_X": { "Triggers": [ {
//     "Id": "shield-on-block", "Function": "/Script/Pkg.Class:Function", "Where": {...}, "Subject": "Self",
//     "Chance": 0.25, "CooldownSeconds": 10, "Targets": "Self" | "Nearby" | "Others", "Radius": 15,
//     "Action": { "Type": "ApplyEffect", "Effect": "/Pkg/GE_X.GE_X_C", "EndOn": ["Attack", "DamageTaken"] }
//            | { "Type": "RemoveEffect", "Effect": "/Pkg/GE_X.GE_X_C" }
//            | { "Type": "GrantItem", "Item": "/Pkg/ITEM_X.ITEM_X", "Count": 1 }
//            | { "Type": "GrantXP", "Skill": "/Pkg/SKILL_X.SKILL_X", "XP": 10 } } ] } }
// A trigger runs only for a player whose level in the perk's PerkUnlockInfo.AssociatedSkill reaches its
// RequiredSkillLevel. The perk must be the mod's own cooked SkillPerkData, enrolled via NativeRegistries.SkillPerks.
inline constexpr std::size_t MaxPerksPerDocument = 256;
inline constexpr std::size_t MaxTriggersPerPerk = 16;
inline constexpr double MaxTriggerRadiusMeters = 100;

// Events that end an effect applied by a trigger (ApplyEffect "EndOn").
inline constexpr std::array<const char*, 2> EndOnEvents{"Attack", "DamageTaken"};

struct PerkAction {
    std::string Type;   // ApplyEffect, RemoveEffect, GrantItem or GrantXP
    std::string Asset;  // Effect class, item or skill path
    int Count = 1;      // GrantItem
    int XP = 0;         // GrantXP
    std::vector<std::string> EndOn; // ApplyEffect: remove the applied effect when the target attacks or takes damage
};

struct PerkTrigger {
    XPSource Hook;                  // Id, Function, Where, Subject and CooldownSeconds; Hook.XP is unused (0)
    double Chance = 1;              // 0 < Chance <= 1
    std::string Targets = "Self";   // Self, Nearby (the player and others in Radius) or Others (in Radius only)
    double RadiusMeters = 0;
    PerkAction Action;
};

struct Perk {
    std::string Owner, Source, Path;
    std::vector<PerkTrigger> Triggers;
    std::optional<PS::VideoReference::Spec> Video;
};

inline PerkAction ParseAction(const nlohmann::json& body, const std::string& label) {
    if (!body.is_object()) throw std::runtime_error(label + ": Action must be an object");
    if (!body.contains("Type") || !body["Type"].is_string()) throw std::runtime_error(label + ": Action.Type is required");
    PerkAction action{body["Type"].get<std::string>()};
    const auto path = [&](const char* field) {
        if (!body.contains(field) || !body[field].is_string() || !Detail::ObjectPath(body[field].get<std::string>()))
            throw std::runtime_error(label + ": Action." + field + " must be a full object path");
        return body[field].get<std::string>();
    };
    if (action.Type == "ApplyEffect" || action.Type == "RemoveEffect") {
        if (action.Type == "ApplyEffect") Detail::Keys(body, {"Type", "Effect", "EndOn"}, label + " Action");
        else Detail::Keys(body, {"Type", "Effect"}, label + " Action");
        action.Asset = path("Effect");
        if (!action.Asset.ends_with("_C")) throw std::runtime_error(label + ": Action.Effect must be a gameplay effect class path ending in _C");
        if (body.contains("EndOn")) {
            const auto& events = body["EndOn"];
            if (!events.is_array() || events.empty() || events.size() > EndOnEvents.size())
                throw std::runtime_error(label + ": Action.EndOn must be a non-empty array of Attack and/or DamageTaken");
            for (const auto& event : events) {
                const auto name = event.is_string() ? event.get<std::string>() : std::string{};
                if (std::find_if(EndOnEvents.begin(), EndOnEvents.end(), [&](const char* known) { return name == known; }) == EndOnEvents.end())
                    throw std::runtime_error(label + ": Action.EndOn entries must be Attack or DamageTaken");
                if (std::find(action.EndOn.begin(), action.EndOn.end(), name) != action.EndOn.end())
                    throw std::runtime_error(label + ": Action.EndOn lists " + name + " twice");
                action.EndOn.push_back(name);
            }
        }
    } else if (action.Type == "GrantItem") {
        Detail::Keys(body, {"Type", "Item", "Count"}, label + " Action");
        action.Asset = path("Item");
        if (body.contains("Count")) action.Count = Detail::Integer(body["Count"], 1, 999, label + ": Action.Count");
    } else if (action.Type == "GrantXP") {
        Detail::Keys(body, {"Type", "Skill", "XP"}, label + " Action");
        action.Asset = path("Skill");
        if (!body.contains("XP")) throw std::runtime_error(label + ": Action.XP is required");
        action.XP = Detail::Integer(body["XP"], 1, MaxXPPerAward, label + ": Action.XP");
    } else {
        throw std::runtime_error(label + ": Action.Type '" + action.Type + "' is not supported; use ApplyEffect, RemoveEffect, GrantItem or GrantXP");
    }
    return action;
}

inline PerkTrigger ParseTrigger(const nlohmann::json& body, const std::string& where) {
    if (!body.is_object()) throw std::runtime_error(where + " must be an object");
    Detail::Keys(body, {"Id", "Function", "Subject", "Where", "CooldownSeconds", "Chance", "Targets", "Radius", "Action"}, where);
    // Reuse the XP source checks for the shared hook fields.
    auto hookBody = nlohmann::json::object();
    for (const auto* field : {"Id", "Function", "Subject", "Where", "CooldownSeconds"}) if (body.contains(field)) hookBody[field] = body[field];
    hookBody["XP"] = 1;
    PerkTrigger trigger;
    trigger.Hook = ParseSource(hookBody, where);
    trigger.Hook.XP = 0;
    const auto label = where + " '" + trigger.Hook.Id + "'";
    if (body.contains("Chance")) {
        const auto& value = body["Chance"];
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() <= 0 || value.get<double>() > 1)
            throw std::runtime_error(label + ": Chance must be greater than 0 and at most 1");
        trigger.Chance = value.get<double>();
    }
    if (body.contains("Targets")) {
        if (!body["Targets"].is_string()) throw std::runtime_error(label + ": Targets must be Self, Nearby or Others");
        trigger.Targets = body["Targets"].get<std::string>();
        if (trigger.Targets != "Self" && trigger.Targets != "Nearby" && trigger.Targets != "Others")
            throw std::runtime_error(label + ": Targets must be Self, Nearby or Others");
    }
    if (body.contains("Radius")) {
        const auto& value = body["Radius"];
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() <= 0 || value.get<double>() > MaxTriggerRadiusMeters)
            throw std::runtime_error(label + ": Radius must be greater than 0 and at most 100 metres");
        trigger.RadiusMeters = value.get<double>();
    }
    if (trigger.Targets != "Self" && trigger.RadiusMeters <= 0) throw std::runtime_error(label + ": Targets Nearby or Others needs a Radius");
    if (trigger.Targets == "Self" && body.contains("Radius")) throw std::runtime_error(label + ": Radius applies only to Targets Nearby or Others");
    if (!body.contains("Action")) throw std::runtime_error(label + ": Action is required");
    trigger.Action = ParseAction(body["Action"], label);
    return trigger;
}

// Parses the optional "Perks" map of a skills document. Every perk path must be the mod's own cooked asset.
inline std::vector<Perk> ParsePerks(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    std::vector<Perk> result;
    if (!document.is_object() || !document.contains("Perks")) return result;
    const auto& perks = document["Perks"];
    if (!perks.is_object() || perks.size() > MaxPerksPerDocument) throw std::runtime_error("\"Perks\" must be an object of at most 256 perks keyed by cooked SkillPerkData path");
    std::set<std::string> seen;
    for (const auto& [path, body] : perks.items()) {
        if (!CookedPakRegistryManifest::Detail::OwnedObjectPath(path, owner))
            throw std::runtime_error("Perk '" + path + "' must be a full cooked object path owned by this mod (/" + owner + "/.../Asset.Asset)");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second) throw std::runtime_error("Duplicate perk path: " + path);
        if (!body.is_object()) throw std::runtime_error("Perk '" + path + "' must map to an object");
        Detail::Keys(body, {"Triggers", "Video"}, "Perk '" + path + "'");
        Perk perk{owner, source, path, {}, std::nullopt};
        if (body.contains("Video"))
            perk.Video = PS::VideoReference::Parse(body["Video"], true, PS::VideoReference::SoundMode::None, {}, {}, "Perk '" + path + "'");
        if (body.contains("Triggers")) {
            const auto& triggers = body["Triggers"];
            if (!triggers.is_array() || triggers.size() > MaxTriggersPerPerk) throw std::runtime_error("Perk '" + path + "': Triggers must be an array of at most 16 entries");
            std::set<std::string> ids;
            for (std::size_t i = 0; i < triggers.size(); ++i) {
                auto parsed = ParseTrigger(triggers[i], "Perk '" + path + "' Triggers[" + std::to_string(i) + "]");
                if (!ids.insert(parsed.Hook.Id).second) throw std::runtime_error("Perk '" + path + "': duplicate trigger Id '" + parsed.Hook.Id + "'");
                perk.Triggers.push_back(std::move(parsed));
            }
        }
        result.push_back(std::move(perk));
    }
    return result;
}

// ---- Skills made from JSON alone -----------------------------------------------------------------
// "NewSkills": { "Spiritcraft": {
//     "Name": "Spiritcraft", "Description": "...", "MaxLevel": 99,
//     "Icons": { "Icon": "/Game/.../T_X.T_X", "Background": "...", "Tag": "...", "Symbol": "..." },
//     "Template": "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic",
//     "PersistenceID": "...", "InternalName": "...", "SkillType": 40,
//     "XPSources": [ ... ], "XPFromSkills": [ { "Skill": "/Game/.../SKILL_Mining.SKILL_Mining", "Share": 0.5 } ] } }
// RuneSchema builds each SkillData at startup as a copy of the template (the game's Magic by default) at
// /Game/RuneSchema/<Mod>/Skills/SKILL_<Id>.SKILL_<Id>, then enrolls it like a cooked mod skill. Saves keep its XP under
// PersistenceID, which defaults to a stable value derived from the mod and skill name.
inline constexpr std::size_t MaxNewSkillsPerDocument = 64;
inline constexpr std::size_t MaxSharesPerSkill = 16;
inline constexpr const char* DefaultNewSkillTemplate = "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic";
inline constexpr const char* NewSkillRoot = "/Game/RuneSchema/";

struct SkillShare {
    std::string Skill;   // SkillData path whose XP gains are shared
    double Share = 0;    // XP for the new skill per XP gained there
};

// A perk of a NewSkills skill: "Perks": [ { "Id": "SpiritSight", "Level": 5, "Name": "...", "Description": "...",
//   "Icon": "<texture>", "Effects": ["<GameplayEffect class>"], "Spell": "<UtilitySpellData>", "Recipes": ["<RecipeData>"],
//   "Triggers": [ ...RuneSchema perk triggers... ], "PersistenceID": "...", "InternalName": "..." } ]
// Built at startup as a SkillPerkData at /Game/RuneSchema/<Mod>/Skills/PERK_<Skill>_<Id> with one module per kind
// (GameplayEffect, Spell, Recipes); it unlocks at Level of its skill like a cooked perk.
inline constexpr std::size_t MaxPerksPerNewSkill = 64;
inline constexpr std::size_t MaxEffectsPerPerk = 8;
inline constexpr std::size_t MaxRecipesPerPerk = 16;
inline constexpr const char* DefaultPerkIcon = "/Game/Art/UI/Skills/Icons/Unlock/T_Icon_Skills_Abilities_Global.T_Icon_Skills_Abilities_Global";

struct NewPerk {
    std::string Id, Path, Name, Description, Icon, PersistenceID, InternalName, Spell, Prayer;
    int Level = 1;
    std::vector<std::string> Effects, Recipes;
    std::optional<PS::VideoReference::Spec> Video;
    Perk Triggers;                      // Owner, Source, Path and trigger rules for PerkRegistry (may have none)
};

// Minor-perk bands (the Skills panel's per-level stat rows, SkillData.MinorPerkConfigs):
// "MinorPerks": { "Effect": "<GE class with AmountToModify>", "Image": "<texture>",
//                 "Bands": [ { "To": 10, "Amount": 0.01, "Text": "+1% ..." }, ... ] }
// Each band is an instance of Effect owned by the skill, with Data.AmountToModify set to Amount, active up to level To.
inline constexpr std::size_t MaxMinorBands = 20;
struct MinorBand { int To = 1; double Amount = 0; std::string Text; };

struct NewSkill {
    Skill Declared;                     // Path, identity, MaxLevel, XPSources and SkillType pin, as enrolled
    std::string Id, Template, Name, Description, HowToLevel;
    std::map<std::string, std::string> Icons; // SkillData property (Icon, BackgroundIcon, TagIcon, Symbol) -> texture path
    std::vector<SkillShare> XPFromSkills;
    std::vector<NewPerk> Perks;
    std::string MinorEffect, MinorImage; // MinorPerks.Effect / .Image
    std::vector<MinorBand> MinorBands;
    std::string MenuAfter;              // SkillData path: listed right after it in the Skills menu
};

inline std::string NewPerkPath(const std::string& owner, const std::string& skill, const std::string& id) {
    const auto object = "PERK_" + skill + "_" + id;
    return std::string("/Game/RuneSchema/") + owner + "/Skills/" + object + "." + object;
}

inline std::string NewSkillPath(const std::string& owner, const std::string& id) {
    const auto object = "SKILL_" + id;
    return std::string(NewSkillRoot) + owner + "/Skills/" + object + "." + object;
}
inline bool IsNewSkillPath(const std::string& path) {
    return CookedPakRegistryManifest::Detail::Fold(path).starts_with(CookedPakRegistryManifest::Detail::Fold(NewSkillRoot));
}
// RuneSchema's persistence scheme (the one runtime recipes and dialogue state use), seeded by mod and skill name.
inline std::string NewSkillPersistenceId(const std::string& owner, const std::string& id) {
    return DragonWilds::DialogueSave::PersistenceIdForSeed("Skills/" + owner + "/" + id);
}

inline std::vector<NewSkill> ParseNewSkills(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    std::vector<NewSkill> result;
    if (!document.is_object() || !document.contains("NewSkills")) return result;
    const auto& skills = document["NewSkills"];
    if (!skills.is_object() || skills.empty() || skills.size() > MaxNewSkillsPerDocument)
        throw std::runtime_error("\"NewSkills\" must be an object of 1 to 64 skills keyed by a short skill name");
    if (!Detail::Token(owner, 64) || owner.find('-') != std::string::npos)
        throw std::runtime_error("NewSkills need a mod folder name of letters, digits and '_' (it becomes part of the skill's path)");
    std::set<std::string> seen;
    for (const auto& [id, body] : skills.items()) {
        const auto label = "New skill '" + id + "'";
        if (!Detail::Token(id, 48) || id.find('-') != std::string::npos)
            throw std::runtime_error(label + ": the name must be 1-48 letters, digits or '_'");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(id)).second) throw std::runtime_error("Duplicate new skill: " + id);
        if (!body.is_object()) throw std::runtime_error(label + " must map to an object");
        Detail::Keys(body, {"Name", "Description", "HowToLevel", "MaxLevel", "Icons", "Template", "PersistenceID", "InternalName", "SkillType", "XPSources", "XPFromSkills", "Perks", "MinorPerks", "MenuAfter"}, label);
        NewSkill skill;
        skill.Id = id;
        skill.Declared = Skill{owner, source, NewSkillPath(owner, id), std::nullopt, std::nullopt, std::nullopt, {}, std::nullopt};
        const auto text = [&](const char* field, std::size_t limit, bool required) {
            if (!body.contains(field)) { if (required) throw std::runtime_error(label + ": " + field + " is required"); return std::string{}; }
            if (!body[field].is_string() || body[field].get<std::string>().empty() || body[field].get<std::string>().size() > limit)
                throw std::runtime_error(label + ": " + field + " must be text of 1 to " + std::to_string(limit) + " characters");
            return body[field].get<std::string>();
        };
        skill.Name = text("Name", 64, true);
        skill.Description = text("Description", 1024, false);
        // The Skills panel's line under the icon ("Defeat enemies with magic to level this skill" for Magic).
        skill.HowToLevel = text("HowToLevel", 256, false);
        skill.Template = body.contains("Template") ? text("Template", 1024, false) : DefaultNewSkillTemplate;
        if (!Detail::ObjectPath(skill.Template) || IsNewSkillPath(skill.Template))
            throw std::runtime_error(label + ": Template must be a cooked SkillData object path (/Mount/Path/Asset.Asset)");
        for (const auto* field : {"PersistenceID", "InternalName"}) {
            if (!body.contains(field)) continue;
            if (!body[field].is_string() || !Detail::Identity(body[field].get<std::string>()))
                throw std::runtime_error(label + ": " + field + " must be a non-empty string without spaces");
            (std::string_view(field) == "PersistenceID" ? skill.Declared.PersistenceID : skill.Declared.InternalName) = body[field].get<std::string>();
        }
        if (!skill.Declared.PersistenceID) skill.Declared.PersistenceID = NewSkillPersistenceId(owner, id);
        if (!skill.Declared.InternalName) {
            std::string name = "skill_" + owner + "_" + id;
            for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            skill.Declared.InternalName = name;
        }
        skill.Declared.MaxLevel = body.contains("MaxLevel") ? Detail::Integer(body["MaxLevel"], 1, MaxLevelLimit, label + ": MaxLevel") : 99;
        if (body.contains("SkillType")) skill.Declared.SkillType = Detail::Integer(body["SkillType"], 1, 255, label + ": SkillType");
        if (body.contains("XPSources")) skill.Declared.XPSources = ParseSources(body["XPSources"], label, false);
        if (body.contains("Icons")) {
            const auto& icons = body["Icons"];
            if (!icons.is_object()) throw std::runtime_error(label + ": Icons must be an object");
            Detail::Keys(icons, {"Icon", "Background", "Tag", "Symbol"}, label + " Icons");
            static const std::map<std::string, std::string> fields{{"Icon", "Icon"}, {"Background", "BackgroundIcon"}, {"Tag", "TagIcon"}, {"Symbol", "Symbol"}};
            for (const auto& [key, value] : icons.items()) {
                if (key == "$Comment") continue;
                if (!value.is_string() || !Detail::ObjectPath(value.get<std::string>()))
                    throw std::runtime_error(label + ": Icons." + key + " must be a cooked texture object path (/Mount/Path/Texture.Texture)");
                skill.Icons[fields.at(key)] = value.get<std::string>();
            }
        }
        if (body.contains("XPFromSkills")) {
            const auto& shares = body["XPFromSkills"];
            if (!shares.is_array() || shares.empty() || shares.size() > MaxSharesPerSkill)
                throw std::runtime_error(label + ": XPFromSkills must be an array of 1 to 16 entries");
            std::set<std::string> from;
            for (std::size_t i = 0; i < shares.size(); ++i) {
                const auto where = label + " XPFromSkills[" + std::to_string(i) + "]";
                const auto& share = shares[i];
                if (!share.is_object()) throw std::runtime_error(where + " must be an object");
                Detail::Keys(share, {"Skill", "Share"}, where);
                if (!share.contains("Skill") || !share["Skill"].is_string() || !Detail::ObjectPath(share["Skill"].get<std::string>()))
                    throw std::runtime_error(where + ": Skill must be a SkillData object path");
                const auto path = share["Skill"].get<std::string>();
                // A JSON skill never feeds another one, so shares cannot form a loop.
                if (IsNewSkillPath(path)) throw std::runtime_error(where + ": Skill must be a game or cooked skill, not another NewSkills skill");
                if (!from.insert(CookedPakRegistryManifest::Detail::Fold(path)).second) throw std::runtime_error(where + ": " + path + " is listed twice");
                if (!share.contains("Share") || !share["Share"].is_number() || !std::isfinite(share["Share"].get<double>())
                    || share["Share"].get<double>() <= 0 || share["Share"].get<double>() > 100)
                    throw std::runtime_error(where + ": Share must be a number above 0 and at most 100");
                skill.XPFromSkills.push_back({path, share["Share"].get<double>()});
            }
        }
        if (body.contains("Perks")) {
            const auto& perks = body["Perks"];
            if (!perks.is_array() || perks.empty() || perks.size() > MaxPerksPerNewSkill)
                throw std::runtime_error(label + ": Perks must be an array of 1 to 64 perks");
            std::set<std::string> ids;
            for (std::size_t i = 0; i < perks.size(); ++i) {
                const auto& entry = perks[i];
                auto where = label + " Perks[" + std::to_string(i) + "]";
                if (!entry.is_object()) throw std::runtime_error(where + " must be an object");
                Detail::Keys(entry, {"Id", "Level", "Name", "Description", "Icon", "Video", "Effects", "Spell", "Prayer", "Recipes", "Triggers", "PersistenceID", "InternalName"}, where);
                NewPerk perk;
                if (!entry.contains("Id") || !entry["Id"].is_string() || !Detail::Token(perk.Id = entry["Id"].get<std::string>(), 48) || perk.Id.find('-') != std::string::npos)
                    throw std::runtime_error(where + ": Id must be 1-48 letters, digits or '_'");
                if (!ids.insert(CookedPakRegistryManifest::Detail::Fold(perk.Id)).second) throw std::runtime_error(where + ": duplicate perk Id '" + perk.Id + "'");
                where = label + " perk '" + perk.Id + "'";
                const auto ptext = [&](const char* field, std::size_t limit, bool required) {
                    if (!entry.contains(field)) { if (required) throw std::runtime_error(where + ": " + field + " is required"); return std::string{}; }
                    if (!entry[field].is_string() || entry[field].get<std::string>().empty() || entry[field].get<std::string>().size() > limit)
                        throw std::runtime_error(where + ": " + field + " must be text of 1 to " + std::to_string(limit) + " characters");
                    return entry[field].get<std::string>();
                };
                perk.Path = NewPerkPath(owner, id, perk.Id);
                perk.Name = ptext("Name", 64, true);
                perk.Description = ptext("Description", 1024, false);
                if (!entry.contains("Level")) throw std::runtime_error(where + ": Level is required");
                perk.Level = Detail::Integer(entry["Level"], 1, *skill.Declared.MaxLevel, where + ": Level");
                perk.Icon = entry.contains("Icon") ? ptext("Icon", 1024, false) : DefaultPerkIcon;
                if (!Detail::ObjectPath(perk.Icon)) throw std::runtime_error(where + ": Icon must be a cooked texture object path");
                if (entry.contains("Video"))
                    perk.Video = PS::VideoReference::Parse(entry["Video"], true, PS::VideoReference::SoundMode::None, {}, {}, where);
                const auto paths = [&](const char* field, std::size_t limit) {
                    std::vector<std::string> list;
                    if (!entry.contains(field)) return list;
                    const auto& array = entry[field];
                    if (!array.is_array() || array.empty() || array.size() > limit)
                        throw std::runtime_error(where + ": " + field + " must be an array of 1 to " + std::to_string(limit) + " object paths");
                    std::set<std::string> unique;
                    for (const auto& item : array) {
                        if (!item.is_string() || !Detail::ObjectPath(item.get<std::string>()))
                            throw std::runtime_error(where + ": " + field + " entries must be cooked object paths (/Mount/Path/Asset.Asset)");
                        if (!unique.insert(CookedPakRegistryManifest::Detail::Fold(item.get<std::string>())).second)
                            throw std::runtime_error(where + ": " + field + " lists " + item.get<std::string>() + " twice");
                        list.push_back(item.get<std::string>());
                    }
                    return list;
                };
                perk.Effects = paths("Effects", MaxEffectsPerPerk);
                perk.Recipes = paths("Recipes", MaxRecipesPerPerk);
                if (entry.contains("Spell")) {
                    perk.Spell = ptext("Spell", 1024, false);
                    if (!Detail::ObjectPath(perk.Spell)) throw std::runtime_error(where + ": Spell must be a cooked UtilitySpellData object path");
                }
                if (entry.contains("Prayer")) {
                    perk.Prayer = ptext("Prayer", 1024, false);
                    if (!Detail::ObjectPath(perk.Prayer)) throw std::runtime_error(where + ": Prayer must be a PrayerDataAsset object path");
                }
                for (const auto* field : {"PersistenceID", "InternalName"}) {
                    if (!entry.contains(field)) continue;
                    if (!entry[field].is_string() || !Detail::Identity(entry[field].get<std::string>()))
                        throw std::runtime_error(where + ": " + field + " must be a non-empty string without spaces");
                    (std::string_view(field) == "PersistenceID" ? perk.PersistenceID : perk.InternalName) = entry[field].get<std::string>();
                }
                if (perk.PersistenceID.empty()) perk.PersistenceID = DragonWilds::DialogueSave::PersistenceIdForSeed("Skills/" + owner + "/" + id + "/Perks/" + perk.Id);
                if (perk.InternalName.empty()) {
                    perk.InternalName = "perk_" + owner + "_" + id + "_" + perk.Id;
                    for (auto& c : perk.InternalName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                perk.Triggers = Perk{owner, source, perk.Path, {}};
                if (entry.contains("Triggers")) {
                    const auto& triggers = entry["Triggers"];
                    if (!triggers.is_array() || triggers.size() > MaxTriggersPerPerk) throw std::runtime_error(where + ": Triggers must be an array of at most 16 entries");
                    std::set<std::string> triggerIds;
                    for (std::size_t t = 0; t < triggers.size(); ++t) {
                        auto parsed = ParseTrigger(triggers[t], where + " Triggers[" + std::to_string(t) + "]");
                        if (!triggerIds.insert(parsed.Hook.Id).second) throw std::runtime_error(where + ": duplicate trigger Id '" + parsed.Hook.Id + "'");
                        perk.Triggers.Triggers.push_back(std::move(parsed));
                    }
                }
                skill.Perks.push_back(std::move(perk));
            }
        }
        if (body.contains("MinorPerks")) {
            const auto& minor = body["MinorPerks"];
            const auto where = label + " MinorPerks";
            if (!minor.is_object()) throw std::runtime_error(where + " must be an object");
            Detail::Keys(minor, {"Effect", "Image", "Bands"}, where);
            if (!minor.contains("Effect") || !minor["Effect"].is_string() || !Detail::ObjectPath(minor["Effect"].get<std::string>())
                || !minor["Effect"].get<std::string>().ends_with("_C"))
                throw std::runtime_error(where + ": Effect must be a cooked gameplay effect class path ending in _C");
            skill.MinorEffect = minor["Effect"].get<std::string>();
            if (minor.contains("Image")) {
                if (!minor["Image"].is_string() || !Detail::ObjectPath(minor["Image"].get<std::string>()))
                    throw std::runtime_error(where + ": Image must be a cooked texture object path");
                skill.MinorImage = minor["Image"].get<std::string>();
            }
            if (!minor.contains("Bands") || !minor["Bands"].is_array() || minor["Bands"].empty() || minor["Bands"].size() > MaxMinorBands)
                throw std::runtime_error(where + ": Bands must be an array of 1 to 20 bands");
            int last = 0;
            for (std::size_t b = 0; b < minor["Bands"].size(); ++b) {
                const auto& band = minor["Bands"][b];
                const auto at = where + " Bands[" + std::to_string(b) + "]";
                if (!band.is_object()) throw std::runtime_error(at + " must be an object");
                Detail::Keys(band, {"To", "Amount", "Text"}, at);
                MinorBand parsed;
                if (!band.contains("To")) throw std::runtime_error(at + ": To is required");
                parsed.To = Detail::Integer(band["To"], 1, *skill.Declared.MaxLevel, at + ": To");
                if (parsed.To <= last) throw std::runtime_error(at + ": To must be higher than the previous band's");
                last = parsed.To;
                if (!band.contains("Amount") || !band["Amount"].is_number() || !std::isfinite(band["Amount"].get<double>()))
                    throw std::runtime_error(at + ": Amount must be a number");
                parsed.Amount = band["Amount"].get<double>();
                if (!band.contains("Text") || !band["Text"].is_string() || band["Text"].get<std::string>().empty() || band["Text"].get<std::string>().size() > 256)
                    throw std::runtime_error(at + ": Text must be text of 1 to 256 characters");
                parsed.Text = band["Text"].get<std::string>();
                skill.MinorBands.push_back(std::move(parsed));
            }
        }
        if (body.contains("MenuAfter")) {
            if (!body["MenuAfter"].is_string() || !Detail::ObjectPath(body["MenuAfter"].get<std::string>()))
                throw std::runtime_error(label + ": MenuAfter must be a SkillData object path");
            skill.MenuAfter = body["MenuAfter"].get<std::string>();
            if (CookedPakRegistryManifest::Detail::Fold(skill.MenuAfter) == CookedPakRegistryManifest::Detail::Fold(skill.Declared.Path))
                throw std::runtime_error(label + ": MenuAfter names the skill itself");
        }
        result.push_back(std::move(skill));
    }
    return result;
}

// JSON skills from every enabled mod; the matching Skill entries also go into Registry so they enroll and earn XP.
class NewSkillRegistry {
public:
    static NewSkillRegistry& Get() { static NewSkillRegistry value; return value; }
    void Add(const std::vector<NewSkill>& skills) { std::lock_guard lock(m_mutex); m_skills.insert(m_skills.end(), skills.begin(), skills.end()); }
    // Owner then name, so every machine builds them in the same order.
    std::vector<NewSkill> Snapshot() const {
        std::lock_guard lock(m_mutex);
        auto copy = m_skills;
        std::sort(copy.begin(), copy.end(), [](const NewSkill& a, const NewSkill& b) {
            return std::make_pair(CookedPakRegistryManifest::Detail::Fold(a.Declared.Owner), CookedPakRegistryManifest::Detail::Fold(a.Id))
                 < std::make_pair(CookedPakRegistryManifest::Detail::Fold(b.Declared.Owner), CookedPakRegistryManifest::Detail::Fold(b.Id));
        });
        return copy;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_skills.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<NewSkill> m_skills;
};

// "SpellXP": [ { "Id": "shadow-spells",
//                "WhileEquipped": ["/<Mod>/Items/ITEM_X.ITEM_X"],              // the mod's own cooked items; any one worn
//                "XPEvent": { "DataTable": "/<Mod>/Data/DT_X.DT_X", "RowName": "SpellDamage" } } ]
// While a player wears one of the items, their spell-damage XP uses the mod's cooked XP-event row instead of the
// game's, so the row decides which skill earns it. The game's own row comes back when none is worn.
struct SpellXPRule {
    std::string Owner, Source, Id;
    std::vector<std::string> WhileEquipped;
    std::string DataTable, RowName;
};
inline constexpr std::size_t MaxSpellXPRules = 32;
inline constexpr std::size_t MaxEquippedPerRule = 64;

inline std::vector<SpellXPRule> ParseSpellXP(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    std::vector<SpellXPRule> result;
    if (!document.is_object() || !document.contains("SpellXP")) return result;
    const auto& rules = document["SpellXP"];
    if (!rules.is_array() || rules.empty() || rules.size() > MaxSpellXPRules) throw std::runtime_error("\"SpellXP\" must be an array of 1 to 32 rules");
    std::set<std::string> ids;
    for (std::size_t i = 0; i < rules.size(); ++i) {
        const auto where = "SpellXP[" + std::to_string(i) + "]";
        const auto& body = rules[i];
        if (!body.is_object()) throw std::runtime_error(where + " must be an object");
        Detail::Keys(body, {"Id", "WhileEquipped", "XPEvent"}, where);
        SpellXPRule rule{owner, source};
        if (!body.contains("Id") || !body["Id"].is_string() || !Detail::Token(body["Id"].get<std::string>()))
            throw std::runtime_error(where + ": Id must be 1-96 letters, digits, '_' or '-'");
        rule.Id = body["Id"].get<std::string>();
        if (!ids.insert(rule.Id).second) throw std::runtime_error(where + ": duplicate Id '" + rule.Id + "'");
        const auto label = "SpellXP '" + rule.Id + "'";
        const auto owned = [&](const nlohmann::json& value, const std::string& field) {
            if (!value.is_string() || !CookedPakRegistryManifest::Detail::OwnedObjectPath(value.get<std::string>(), owner))
                throw std::runtime_error(label + ": " + field + " must be a full cooked object path owned by this mod (/" + owner + "/.../Asset.Asset)");
            return value.get<std::string>();
        };
        const auto& items = body.contains("WhileEquipped") ? body["WhileEquipped"] : nlohmann::json();
        if (!items.is_array() || items.empty() || items.size() > MaxEquippedPerRule)
            throw std::runtime_error(label + ": WhileEquipped must be an array of 1 to 64 cooked item paths");
        std::set<std::string> seen;
        for (const auto& item : items) {
            auto path = owned(item, "WhileEquipped");
            if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second) throw std::runtime_error(label + ": WhileEquipped lists " + path + " twice");
            rule.WhileEquipped.push_back(std::move(path));
        }
        const auto& event = body.contains("XPEvent") ? body["XPEvent"] : nlohmann::json();
        if (!event.is_object()) throw std::runtime_error(label + ": XPEvent must be an object with DataTable and RowName");
        Detail::Keys(event, {"DataTable", "RowName"}, label + " XPEvent");
        rule.DataTable = owned(event.contains("DataTable") ? event["DataTable"] : nlohmann::json(), "XPEvent.DataTable");
        if (!event.contains("RowName") || !event["RowName"].is_string() || !Detail::Identity(event["RowName"].get<std::string>()))
            throw std::runtime_error(label + ": XPEvent.RowName must be a row name of 1-128 visible characters");
        rule.RowName = event["RowName"].get<std::string>();
        result.push_back(std::move(rule));
    }
    return result;
}

class SpellXPRegistry {
public:
    static SpellXPRegistry& Get() { static SpellXPRegistry value; return value; }
    void Add(const std::vector<SpellXPRule>& rules) {
        std::lock_guard lock(m_mutex);
        std::set<std::string> keys;
        for (const auto& existing : m_rules) keys.insert(existing.Owner + "|" + existing.Id);
        for (const auto& rule : rules)
            if (!keys.insert(rule.Owner + "|" + rule.Id).second) throw std::runtime_error("SpellXP rule '" + rule.Id + "' is already declared by " + rule.Owner);
        m_rules.insert(m_rules.end(), rules.begin(), rules.end());
    }
    std::vector<SpellXPRule> Snapshot() const { std::lock_guard lock(m_mutex); return m_rules; }
    void Clear() { std::lock_guard lock(m_mutex); m_rules.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<SpellXPRule> m_rules;
};

class PerkRegistry {
public:
    static PerkRegistry& Get() { static PerkRegistry value; return value; }
    void Add(const std::vector<Perk>& perks) {
        std::lock_guard lock(m_mutex);
        std::set<std::string> paths;
        for (const auto& existing : m_perks) paths.insert(CookedPakRegistryManifest::Detail::Fold(existing.Path));
        for (const auto& perk : perks)
            if (!paths.insert(CookedPakRegistryManifest::Detail::Fold(perk.Path)).second) throw std::runtime_error("Perk triggers already declared for " + perk.Path);
        m_perks.insert(m_perks.end(), perks.begin(), perks.end());
    }
    std::vector<Perk> Snapshot() const { std::lock_guard lock(m_mutex); return m_perks; }
    void Clear() { std::lock_guard lock(m_mutex); m_perks.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<Perk> m_perks;
};

// Process-wide declarations, filled by the loader before the registrar enrolls them.
class Registry {
public:
    static Registry& Get() { static Registry value; return value; }
    // Adds one document's skills. A path or identity already declared by another document is refused as a whole.
    void Add(const std::vector<Skill>& skills) {
        std::lock_guard lock(m_mutex);
        std::set<std::string> paths, ids, names;
        for (const auto& existing : m_skills) {
            paths.insert(CookedPakRegistryManifest::Detail::Fold(existing.Path));
            if (existing.PersistenceID) ids.insert(*existing.PersistenceID);
            if (existing.InternalName) names.insert(*existing.InternalName);
        }
        for (const auto& skill : skills) {
            if (!paths.insert(CookedPakRegistryManifest::Detail::Fold(skill.Path)).second) throw std::runtime_error("Skill already declared: " + skill.Path);
            if (skill.PersistenceID && !ids.insert(*skill.PersistenceID).second) throw std::runtime_error("PersistenceID already declared by another skill: " + *skill.PersistenceID);
            if (skill.InternalName && !names.insert(*skill.InternalName).second) throw std::runtime_error("InternalName already declared by another skill: " + *skill.InternalName);
        }
        m_skills.insert(m_skills.end(), skills.begin(), skills.end());
    }
    std::vector<Skill> Snapshot() const { std::lock_guard lock(m_mutex); return m_skills; }
    void Clear() { std::lock_guard lock(m_mutex); m_skills.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<Skill> m_skills;
};

// XP sources that mods add to the game's own skills. Never enrolled; the loader only binds their sources.
// Several mods may add sources to one game skill; one mod may list a game skill in only one file.
class GameSkillRegistry {
public:
    static GameSkillRegistry& Get() { static GameSkillRegistry value; return value; }
    void Add(const std::vector<Skill>& skills) {
        std::lock_guard lock(m_mutex);
        std::set<std::string> keys;
        for (const auto& existing : m_skills) keys.insert(existing.Owner + "|" + CookedPakRegistryManifest::Detail::Fold(existing.Path));
        for (const auto& skill : skills)
            if (!keys.insert(skill.Owner + "|" + CookedPakRegistryManifest::Detail::Fold(skill.Path)).second)
                throw std::runtime_error("Game skill " + skill.Path + " already has XP sources from " + skill.Owner);
        m_skills.insert(m_skills.end(), skills.begin(), skills.end());
    }
    std::vector<Skill> Snapshot() const { std::lock_guard lock(m_mutex); return m_skills; }
    void Clear() { std::lock_guard lock(m_mutex); m_skills.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<Skill> m_skills;
};

// True when a captured parameter value satisfies a Where entry.
inline bool Matches(const nlohmann::json& expected, const nlohmann::json& actual) {
    if (expected.is_boolean()) return actual.is_boolean() && actual.get<bool>() == expected.get<bool>();
    if (expected.is_number_integer()) return actual.is_number_integer() && actual.get<long long>() == expected.get<long long>();
    if (expected.is_string()) return actual.is_string() && actual.get<std::string>() == expected.get<std::string>();
    return false;
}

// Per-player, per-source cooldown bookkeeping, keyed by an opaque player key.
class Cooldowns {
public:
    bool Allow(const std::string& key, double now, double cooldown) {
        if (cooldown <= 0) return true;
        std::lock_guard lock(m_mutex);
        // Expired entries are dropped now and then so players who left don't accumulate.
        if (++m_calls % 256 == 0) std::erase_if(m_next, [&](const auto& entry) { return entry.second <= now; });
        auto [at, added] = m_next.emplace(key, now + cooldown);
        if (added) return true;
        if (now < at->second) return false;
        at->second = now + cooldown;
        return true;
    }
private:
    std::mutex m_mutex;
    std::map<std::string, double> m_next;
    std::size_t m_calls = 0;
public:
    std::size_t Size() { std::lock_guard lock(m_mutex); return m_next.size(); }
};

} // namespace PS::SkillDefinitions
