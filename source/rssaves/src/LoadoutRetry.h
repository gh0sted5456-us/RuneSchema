#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace saves::native {
// When the game refuses a character's saved state (its native player-state load fails), everything
// after the failing section is skipped. A refusal seen so far comes from re-equipping the loadout, so the
// next load of that character is supplied with its hand, ammo and quick slots unequipped.
// Nothing is deleted: those loadout slots only point at inventory entries, which stay in the inventory.
struct LoadoutPass {
    std::string document;              // Equal to the input when nothing changed.
    std::vector<std::string> slots;    // Loadout slot keys that were unequipped.
};
// Removes GameProgress.Loadout slots that hold only a PlayerInventoryItemIndex. Worn items stored in the
// loadout itself (armour, rings) are kept. Documents without a loadout are returned unchanged.
LoadoutPass UnequipInventoryLoadout(std::string_view document);

// Refusal record, kept in refused-loads.txt beside the sections database so it survives a restart.
// The character is the save's char_guid as written in the document.
// A document for this character went to the game; retried is true when it was the unequipped retry.
void NoteSupplied(std::string_view character, bool retried);
enum class Refusal { None, Recorded, RetryFailed };
// The game refused the last supplied document. Recorded: its next load is retried unequipped.
// RetryFailed: that document already was the unequipped retry, so nothing more is recorded.
// None: no document was supplied in this process.
Refusal NoteRefused(const std::string& sections);
bool TakeRefused(const std::string& sections, std::string_view character); // True once per recorded refusal.
}
