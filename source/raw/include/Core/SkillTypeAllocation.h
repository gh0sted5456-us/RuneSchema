#pragma once
// ESkill values for mod skills. Pure logic; the data registrar reads and writes the live SkillData.
//
// Evidence (docs/experimental/SKILL-REGISTRY.md, "ESkill audit"): every compiled reader of SkillData.SkillType
// compares it for equality with one game skill, copies it, or looks a skill's perk list up by it, taking the
// first skill with that value. So each enrolled skill needs a value no other registered skill uses; 0 (Invalid)
// is skipped by the perk-list lookup; values above ESkill_MAX match nothing they should not. SkillType is not
// saved (saves use PersistenceID) and SkillData is not replicated, so the value is assigned at startup.
//
// Order of decisions, over requests sorted by owner, PersistenceID and path (stable for one mod set):
//   1. a pinned value ("SkillType" in the skills file) is used if no registered or earlier skill has it, or refused;
//   2. otherwise the cooked value is kept if it is non-zero and free. A skill that keeps the PersistenceID of the
//      unregistered game skill with that value (RetiredSkills' Defence, Herblore, Thieving) is taken first, so a
//      mod that merely copied one (an AstralSlayer Slayer cooked from Defence) cannot take Defence's 6;
//   3. otherwise the smallest free value from 17 (the first past the game's ESkill_MAX) is assigned.
#include "Core/CookedPakRegistryManifest.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace PS::SkillTypeAllocation {

inline constexpr int FirstExtended = 17;  // ESkill_MAX in the shipped game: the first value no game skill can have.
inline constexpr int Highest = 255;       // ESkill is a uint8 enum.

struct Request {
    std::string Path;           // SkillData object path (unique key).
    std::string Owner;          // Declaring mod.
    std::string PersistenceID;  // From the cooked asset; orders requests within one owner.
    int Cooked = 0;             // SkillType in the cooked asset.
    std::optional<int> Pinned;  // Declared "SkillType", if any.
    bool Native = false;        // Its PersistenceID is that of the unregistered game skill whose SkillType is Cooked.
};

enum class Decision { Pinned, Kept, Assigned, Refused };

struct Result {
    std::string Path, Owner;
    int Cooked = 0;
    int Value = 0;              // Meaningful unless Refused.
    Decision How = Decision::Refused;
    std::string Problem;        // Why it was refused.
    bool Changed() const { return How != Decision::Refused && Value != Cooked; }
};

inline const char* Describe(Decision how) {
    switch (how) {
        case Decision::Pinned: return "pinned";
        case Decision::Kept: return "kept";
        case Decision::Assigned: return "assigned";
        default: return "refused";
    }
}

// `taken`: SkillType -> description of the registered game skill that has it (never reassigned).
inline std::vector<Result> Allocate(const std::map<int, std::string>& taken, std::vector<Request> requests) {
    namespace D = CookedPakRegistryManifest::Detail;
    std::sort(requests.begin(), requests.end(), [](const Request& a, const Request& b) {
        return std::make_tuple(D::Fold(a.Owner), a.PersistenceID, D::Fold(a.Path)) < std::make_tuple(D::Fold(b.Owner), b.PersistenceID, D::Fold(b.Path));
    });
    std::set<std::string> paths;
    for (const auto& request : requests)
        if (!paths.insert(D::Fold(request.Path)).second) throw std::runtime_error("Skill '" + request.Path + "' is requested twice");

    std::map<int, std::string> used = taken; // value -> who has it
    std::vector<Result> results;
    results.reserve(requests.size());
    for (const auto& request : requests) results.push_back({request.Path, request.Owner, request.Cooked});
    const auto label = [](const Request& request) { return "'" + request.Path + "' (" + request.Owner + ")"; };

    // 1. Pins.
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const auto& request = requests[i];
        if (!request.Pinned) continue;
        const int value = *request.Pinned;
        auto& result = results[i];
        if (value < 1 || value > Highest) result.Problem = "SkillType " + std::to_string(value) + " is outside 1 to 255";
        else if (const auto holder = used.find(value); holder != used.end())
            result.Problem = "SkillType " + std::to_string(value) + " is already used by " + holder->second + "; remove the pin to get a free value";
        else { result.Value = value; result.How = Decision::Pinned; used[value] = label(request); }
    }
    // 2. Cooked values that are free: the game skill's own identity first, then everyone else.
    for (const bool native : {true, false})
        for (std::size_t i = 0; i < requests.size(); ++i) {
            const auto& request = requests[i];
            if (request.Pinned || request.Native != native || results[i].How == Decision::Kept) continue;
            const int value = request.Cooked;
            if (value < 1 || value > Highest || used.contains(value)) continue;
            results[i].Value = value; results[i].How = Decision::Kept; used[value] = label(request);
        }
    // 3. New values past ESkill_MAX.
    int next = FirstExtended;
    for (std::size_t i = 0; i < requests.size(); ++i) {
        auto& result = results[i];
        if (requests[i].Pinned || result.How == Decision::Kept) continue;
        while (next <= Highest && used.contains(next)) ++next;
        if (next > Highest) { result.Problem = "no free ESkill value is left (17 to 255 are all in use)"; continue; }
        result.Value = next; result.How = Decision::Assigned; used[next] = label(requests[i]);
    }
    return results;
}

// The ESkill enumerator name for a mod skill: "ESkill::" + the asset name without a leading "SKILL_", reduced to
// letters, digits and '_'. `existing` holds the enum's current full names in lower case; a clash appends the value.
inline std::string EnumeratorName(const std::string& assetName, int value, const std::set<std::string>& existing) {
    std::string base = assetName;
    if (base.size() > 6 && (base.rfind("SKILL_", 0) == 0 || base.rfind("skill_", 0) == 0)) base = base.substr(6);
    std::string clean;
    for (unsigned char c : base) clean += (std::isalnum(c) || c == '_') ? static_cast<char>(c) : '_';
    if (clean.empty() || std::isdigit(static_cast<unsigned char>(clean.front()))) clean = "Skill_" + clean;
    if (clean.size() > 64) clean.resize(64);
    const auto fold = [](std::string text) { for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return text; };
    std::string name = "ESkill::" + clean;
    if (existing.contains(fold(name)) || fold(clean) == "eskill_max") name = "ESkill::" + clean + "_" + std::to_string(value);
    return name;
}

} // namespace PS::SkillTypeAllocation
