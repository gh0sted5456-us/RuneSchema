#pragma once
#include "BypassRestore.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace saves::native {
// When the game refuses a character's saved state (its native player-state load fails), everything
// after the failing section is skipped.
// Stage 1 (References): retry with hand, ammo and quick slots (PlayerInventoryItemIndex references)
// unequipped; those items already live in Inventory, and worn armour stays equipped.
// Stage 2 (AllLoadout): if Stage 1 is also refused (or no reference slots were equipped), also move
// worn Loadout equipment into free slots in Inventory first, then PersonalInventory. Any worn piece
// that cannot fit in either is returned in unplaced so a durable manual-splice backup is written
// before removing it from Loadout — nothing is ever straight-up deleted.
struct LoadoutPass {
    std::string document;                         // Equal to the input when nothing changed.
    std::vector<std::string> slots;               // Loadout slot keys that were unequipped or moved.
    std::size_t movedToInventory = 0;             // Worn items moved into free Inventory slots.
    std::size_t movedToPersonal = 0;              // Worn items moved into free PersonalInventory slots.
    std::size_t malformedCleared = 0;             // Malformed/corrupt loadout entries cleared in Stage 2.
    std::vector<UnplacedLoadoutItem> unplaced;    // Worn items that could not fit in either container.
    std::vector<std::string> itemDetails;         // Human-readable slot/ItemData/destination breakdown for diagnostics.
};
// Stage 1: removes GameProgress.Loadout slots that hold only a PlayerInventoryItemIndex. Worn items
// stored in the loadout itself (armour, rings) are kept. Documents without a loadout are unchanged.
LoadoutPass UnequipInventoryLoadout(std::string_view document);

// Stage 2: removes PlayerInventoryItemIndex reference slots AND moves worn Loadout items into free
// Inventory slots first, then PersonalInventory slots. Items that cannot fit in either are collected
// in pass.unplaced (callers must write SaveUnplacedLoadoutBackup before supplying pass.document).
LoadoutPass UnequipAllLoadout(std::string_view document);

enum class RetryStage { None, References, AllLoadout };

// Refusal record, kept in refused-loads.txt beside the sections database so it survives a restart.
// The character is the save's char_guid as written in the document.
void NoteSupplied(std::string_view character, RetryStage stage);
void NoteSupplied(std::string_view character, bool retried);
enum class Refusal { None, Recorded, RetryFailed };
// The game refused the last supplied document. Recorded: its next load is retried at the next stage
// (References first, then AllLoadout). RetryFailed: AllLoadout already failed, so stop retrying.
// None: no document was supplied in this process.
Refusal NoteRefused(const std::string& sections);
RetryStage TakeRefusedStage(const std::string& sections, std::string_view character);
bool TakeRefused(const std::string& sections, std::string_view character); // True once per recorded refusal.
}
