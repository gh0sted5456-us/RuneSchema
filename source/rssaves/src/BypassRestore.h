#pragma once
#include <functional>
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
// - the loadout keeps the save's (possibly emptied) equipment slots, because re-equipping is what failed,
//   while worn equipment pieces from before whose GUID is missing are moved into a free slot in Inventory
//   first or PersonalInventory second; any piece that cannot fit in either is returned in unplacedLoadout
//   so SaveUnplacedLoadoutBackup can keep a durable backup for manual splicing instead of deleting it;
// - Character, Spellcasting and every value the save already holds stay as saved;
// - lists of unlocked/seen things (recipes, buildings, journal entries, landmarks, pins, picked-up items,
//   quest locations, killed-once AIs...) become the union of both;
// - each quest keeps the further-along state; revealed fog regions are OR-ed; skills keep the higher XP;
// - inventory and personal storage items from before whose GUID is nowhere in the save are put back,
//   at their old slot when free or another free slot.
// IDs the game no longer knows are still removed by RuneSchema's load-time pruner.
struct UnplacedLoadoutItem {
    std::string slot;    // Original GameProgress.Loadout slot key.
    std::string record;  // Serialized JSON object of the original equipped item.
};
struct BypassMerge {
    std::string document;                         // Equal to current when nothing was restored.
    std::vector<std::string> restored;            // What was brought back, for the log.
    std::vector<UnplacedLoadoutItem> unplacedLoadout; // Worn items that could not fit in Inventory or PersonalInventory.
    std::vector<std::string> loadoutDetails;      // Per-item worn loadout rescue breakdown (slot, ItemData, destination).
};
BypassMerge RestoreAfterBypass(std::string_view current, std::string_view before);

// Keeps unplaced equipped items (and optionally the full pre-bypass character document) beside the sections
// database for future manual splicing: unplaced-loadout-<char_guid>.json (merged by GUID/record so earlier
// backups are never lost) and bypassed-<char_guid>.splice-backup.json. Returns the written backup path.
std::string SaveUnplacedLoadoutBackup(const std::string& sections, std::string_view character,
                                      const std::vector<UnplacedLoadoutItem>& items,
                                      std::string_view beforeDocument = {});

// Bypass record: bypassed-<char_guid>.json beside the sections database, so it survives a restart.
// NoteBypassed keeps the document last supplied to the game (see NoteSuppliedDocument); an existing
// record is kept, so repeated bypasses restore from the oldest complete copy.
void NoteSuppliedDocument(std::string_view character, std::string_view document);
bool CanNoteBypassed();                                  // Read-only check: true when a complete supplied document is held in memory.
std::string NoteBypassed(const std::string& sections);   // Returns the character, or empty when nothing was supplied.
std::optional<std::string> PendingBypass(const std::string& sections, std::string_view character);
void ClearBypass(const std::string& sections, std::string_view character);

struct AppliedBypassRestore {
    std::string document;          // Restored JSON document, or empty when nothing changed.
    std::string bypassGuidToClear; // Character GUID whose bypass record may be cleared once write/commit succeeds.
};
// Shared Save Bypass restore + unplaced-loadout backup helper used by Steam and Game Pass save paths.
AppliedBypassRestore ApplyPendingBypassRestore(const std::string& sections, std::string_view character,
                                               std::string_view raw,
                                               const std::function<void(const std::string&)>& log,
                                               std::string_view label = {});
}
