#pragma once
#include "Loader/AmmoFamilyRules.h"
#include "Loader/MagicAmmoRules.h"
namespace DragonWilds {
struct EquipmentAmmoFamiliesStatus {
    std::size_t families{};
    std::size_t listedWeapons{};   // listed weapons that resolved
    std::size_t listedAmmo{};      // listed ammo items whose Category was stamped
    std::size_t defaulted{};       // loaded bows/crossbows/staves/wands given their native family at start-up
    std::size_t unresolved{};      // listed weapons or ammo items that did not resolve
    bool guardRanged{};            // standard bows/crossbows require Arrow/Bolt
    bool guardRunes{};             // standard staves/wands require ItemFilter.Type.Equipment.Ammo.Rune
    bool spawnHook{};              // late-loaded weapons are covered when their actor spawns
};
struct EquipmentMagicAmmoStatus {
    std::size_t items{};           // MagicAmmo items configured
    std::size_t collections{};     // PlayerMagicAttackCollection starter-spell entries written
    std::size_t unresolved{};      // MagicAmmo items, templates, spells or collections that did not resolve
};
// Applies the families to loaded weapons/ammo and covers weapons that load later. No-op for empty rules.
EquipmentAmmoFamiliesStatus InitializeEquipmentAmmoFamilies(AmmoFamilyRules::Rules rules);
// Binds custom MagicAmmoData runes/tomes into PlayerMagicAttackCollection starter-spell maps. No-op for empty rules.
EquipmentMagicAmmoStatus InitializeEquipmentMagicAmmo(MagicAmmoRules::Rules rules);
void ShutdownEquipmentAmmoFamilies();
}
