#pragma once
// Declarations read by the `skills` loader from mods/<Mod>/skills/*.json(c).
// Pure validation and a process-wide list; no engine calls, so contract tests can cover it.
//
// {
//   "Skills": {
//     "/<Mod>/Skills/SKILL_X.SKILL_X": {
//       "PersistenceID": "...", "InternalName": "...",   // optional checks against the cooked asset
//       "MaxLevel": 99,                                   // optional override applied before enrollment
//       "XPSources": [ { "Id": "block", "Function": "/Script/Pkg.Class:Function", "XP": 12,
//                        "Subject": "Self", "Where": { "bFlag": true }, "CooldownSeconds": 0.5 } ]
//     }
//   }
// }
#include "Core/CookedPakRegistryManifest.h"
#include <algorithm>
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

// Parses one skills document. Every skill path must be the mod's own cooked asset.
inline std::vector<Skill> Parse(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    if (!document.is_object()) throw std::runtime_error("A skills document must be an object with a \"Skills\" map");
    Detail::Keys(document, {"Skills"}, "Skills document");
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
        Detail::Keys(body, {"PersistenceID", "InternalName", "MaxLevel", "XPSources"}, "Skill '" + path + "'");
        Skill skill{owner, source, path, std::nullopt, std::nullopt, std::nullopt, {}};
        for (const auto* field : {"PersistenceID", "InternalName"}) {
            if (!body.contains(field)) continue;
            if (!body[field].is_string() || !Detail::Identity(body[field].get<std::string>()))
                throw std::runtime_error("Skill '" + path + "': " + field + " must be a non-empty string without spaces");
            (std::string_view(field) == "PersistenceID" ? skill.PersistenceID : skill.InternalName) = body[field].get<std::string>();
        }
        if (body.contains("MaxLevel")) skill.MaxLevel = Detail::Integer(body["MaxLevel"], 1, MaxLevelLimit, "Skill '" + path + "': MaxLevel");
        if (body.contains("XPSources")) {
            const auto& sources = body["XPSources"];
            if (!sources.is_array() || sources.size() > MaxSourcesPerSkill) throw std::runtime_error("Skill '" + path + "': XPSources must be an array of at most 32 entries");
            std::set<std::string> ids;
            for (std::size_t i = 0; i < sources.size(); ++i) {
                auto parsed = ParseSource(sources[i], "Skill '" + path + "' XPSources[" + std::to_string(i) + "]");
                if (!ids.insert(parsed.Id).second) throw std::runtime_error("Skill '" + path + "': duplicate XP source Id '" + parsed.Id + "'");
                skill.XPSources.push_back(std::move(parsed));
            }
        }
        result.push_back(std::move(skill));
    }
    return result;
}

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
        auto [at, added] = m_next.emplace(key, now + cooldown);
        if (added) return true;
        if (now < at->second) return false;
        at->second = now + cooldown;
        return true;
    }
private:
    std::mutex m_mutex;
    std::map<std::string, double> m_next;
};

} // namespace PS::SkillDefinitions
