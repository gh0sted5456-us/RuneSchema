#pragma once
#include "Loader/AmmoFamilyRules.h"
namespace DragonWilds {
struct EquipmentAmmoFamiliesStatus {
    std::size_t families{};
    std::size_t listedWeapons{};   // listed weapons that resolved
    std::size_t defaulted{};       // loaded bows/crossbows given their native family at start-up
    std::size_t unresolved{};      // listed weapons that did not resolve
    bool spawnHook{};              // late-loaded weapons are covered when their actor spawns
};
// Applies the families to loaded weapons and covers weapons that load later. No-op for empty rules.
EquipmentAmmoFamiliesStatus InitializeEquipmentAmmoFamilies(AmmoFamilyRules::Rules rules);
void ShutdownEquipmentAmmoFamilies();
}
