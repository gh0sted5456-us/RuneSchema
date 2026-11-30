#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace saves::native {
// Save Bypass enters a character whose saved state the game refused. The game has then skipped the
// failing section and every section after it, so the character runs with defaults there, and its next
// save would write those defaults over the real progress.
//
// RSSaves keeps the document it supplied to that refused load ("before") and merges it into the next
// save of the same character, so only the affected data is lost:
// - the loadout keeps the save's (possibly emptied) equipment, because re-equipping is what failed;
// - Character, Spellcasting and every value the save already holds stay as saved;
// - lists of unlocked/seen things (recipes, buildings, journal entries, landmarks, pins, picked-up items,
//   quest locations, killed-once AIs...) become the union of both;
// - each quest keeps the further-along state; revealed fog regions are OR-ed; skills keep the higher XP;
// - inventory items from before whose GUID is nowhere in the save (inventory, personal inventory,
//   loadout) are put back, at their old slot when it is free.
// IDs the game no longer knows are still removed by RuneSchema's load-time pruner.
struct BypassMerge {
    std::string document;               // Equal to current when nothing was restored.
    std::vector<std::string> restored;  // What was brought back, for the log.
};
BypassMerge RestoreAfterBypass(std::string_view current, std::string_view before);

// Bypass record: bypassed-<char_guid>.json beside the sections database, so it survives a restart.
// NoteBypassed keeps the document last supplied to the game (see NoteSuppliedDocument); an existing
// record is kept, so repeated bypasses restore from the oldest complete copy.
void NoteSuppliedDocument(std::string_view character, std::string_view document);
std::string NoteBypassed(const std::string& sections);   // Returns the character, or empty when nothing was supplied.
std::optional<std::string> PendingBypass(const std::string& sections, std::string_view character);
void ClearBypass(const std::string& sections, std::string_view character);
}
