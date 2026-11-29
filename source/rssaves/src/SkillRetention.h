#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace saves::native {
// J4SSaves' own per-character record of skill XP whose SkillData is not registered.
inline constexpr std::string_view keptSkillsOwner = "j4ssaves.kept-skills";

struct SkillEntry {
    std::string id;
    std::int64_t xp = 0;
};
struct SkillPass {
    std::string document;        // The document to supply. Equal to the input when nothing changed.
    bool changed = false;
    std::vector<SkillEntry> kept;     // Removed from this load because the skill is not registered.
    std::vector<SkillEntry> restored; // Supplied again because the skill is registered now.
    std::vector<SkillEntry> retired;  // Kept records the save itself now carries.
    std::string problem;              // Set when the kept record could not be stored. The load still proceeds.
};

// Removes GameProgress.Skills.Skills entries whose Id is not in registered, keeps their XP in the
// character's j4ssaves.kept-skills section, and supplies kept XP again once its skill is registered.
// previous is J4SSaves' earlier complete copy of the same character (may be empty); its unregistered
// entries are kept too when another mod already removed them from document.
// An empty registered set means the registry is unknown: the document is returned unchanged.
// Documents that are not a complete character (roster-only, unreadable) are returned unchanged.
SkillPass RetainSkills(const char* sections, std::string_view document, std::string_view previous,
                       const std::unordered_set<std::string>& registered);

// Adds skill XP that another pass removed (RuneSchema's pre-load cleanup) to the character's
// j4ssaves.kept-skills record, keeping the higher XP per Id. Returns a problem, or empty on success.
std::string KeepSkills(const char* sections, std::string_view character, const std::vector<SkillEntry>& entries);
}
