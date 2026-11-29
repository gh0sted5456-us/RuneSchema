#pragma once
#include <string>
#include <string_view>
#include <unordered_set>
namespace RC::Unreal { class FStrProperty; class FBoolProperty; }
namespace j4s {
enum class PrimaryLoad { Unchanged, Supplied, Recovered };
using LoadLogger = void (*)(const std::string&);
// Pair every native prehook with this posthook, including unchanged/failed loads.
void RestorePrimaryLoad(void* frame);
// Skill entries whose SkillData is not registered never reach the native load; their XP is kept
// by J4SSaves and supplied again once the skill is registered. log receives kept/restored notes.
PrimaryLoad ApplyPrimaryLoad(void* frame, RC::Unreal::FStrProperty* text, RC::Unreal::FBoolProperty* success,
                             const std::string& journal, const std::string& sections, bool companion,
                             std::string_view onlyCharacter = {}, LoadLogger log = nullptr);
// PersistenceIDs in the live /Script/Dominion.SkillSubsystem PersistenceIDToDataMap. Empty when the
// registry cannot be read; callers then leave skill entries unchanged.
std::unordered_set<std::string> RegisteredSkills();
}
