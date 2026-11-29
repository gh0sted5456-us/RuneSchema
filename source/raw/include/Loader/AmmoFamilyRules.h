#pragma once
// Equipment "AmmoFamilies": new ranged-ammo families without per-weapon guards.
//
// A family is a gameplay-tag branch such as Item.Equipment.Ammo.BallBearing, carried by the mod's
// ammo items. Bows and crossbows that leave RequiredAmmoCategory empty accept any ranged ammo in
// their loadout slot, so once any family is registered RuneSchema gives every such weapon its
// native family (Arrows -> Item.Equipment.Ammo.Arrow, CrossbowBolts -> Item.Equipment.Ammo.Bolt).
// Weapons that already require a category keep it. Weapons a family lists require that family.
// Tag matching is by parent tag, so Item.Equipment.Ammo.Arrow still accepts Arrow.Iron and so on.
// With no family registered nothing changes.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace DragonWilds::AmmoFamilyRules {
inline constexpr std::size_t MaxFamilies = 32;
inline constexpr std::size_t MaxWeaponsPerFamily = 256;
inline constexpr std::string_view TagRoot = "Item.Equipment.Ammo.";

struct Family {
    std::string tag;
    std::vector<std::string> weapons;
    bool operator==(const Family&) const = default;
};
using Rules = std::map<std::string, Family>;  // by family Id

// The ammo slot a weapon reads (EHeldEquipmentAmmoType). Only ranged slots get a native default.
enum class Slot { Other, Arrows, CrossbowBolts };
inline Slot SlotFromEnumName(std::string_view name) {
    if (const auto colon = name.rfind("::"); colon != std::string_view::npos) name.remove_prefix(colon + 2);
    if (name == "Arrows") return Slot::Arrows;
    if (name == "CrossbowBolts") return Slot::CrossbowBolts;
    return Slot::Other;
}
inline std::string NativeTag(Slot slot) {
    switch (slot) {
    case Slot::Arrows: return "Item.Equipment.Ammo.Arrow";
    case Slot::CrossbowBolts: return "Item.Equipment.Ammo.Bolt";
    default: return {};
    }
}
inline bool IsEmptyTag(std::string_view tag) { return tag.empty() || tag == "None"; }

// The RequiredAmmoCategory to write, or nothing to leave the weapon as it is.
// `listed` is the tag of the family that lists this weapon, if any.
inline std::optional<std::string> Decide(Slot slot, std::string_view required, const std::string* listed) {
    if (listed) return required == *listed ? std::nullopt : std::optional<std::string>(*listed);
    if (!IsEmptyTag(required)) return std::nullopt;
    auto native = NativeTag(slot);
    if (native.empty()) return std::nullopt;
    return native;
}

namespace Detail {
inline bool Identifier(std::string_view value) {
    if (value.empty() || value.size() > 64) return false;
    for (unsigned char c : value)
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    return true;
}
inline void RequireTag(const std::string& tag) {
    if (!tag.starts_with(TagRoot) || tag.size() > 128 || tag.size() == TagRoot.size())
        throw std::runtime_error("AmmoFamilies Tag must be a branch under Item.Equipment.Ammo.");
    std::size_t start = TagRoot.size();
    while (start <= tag.size()) {
        const auto end = tag.find('.', start);
        const auto segment = std::string_view(tag).substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (segment.empty()) throw std::runtime_error("AmmoFamilies Tag has an empty segment: " + tag);
        for (unsigned char c : segment)
            if (!(std::isalnum(c) || c == '_')) throw std::runtime_error("AmmoFamilies Tag may only use letters, digits and _: " + tag);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    const auto family = std::string_view(tag).substr(TagRoot.size(), tag.find('.', TagRoot.size()) - TagRoot.size());
    if (family == "Arrow" || family == "Bolt" || family == "Bait")
        throw std::runtime_error("AmmoFamilies Tag must not reuse a native family (Arrow, Bolt, Bait): " + tag);
}
inline void RequireWeaponPath(const std::string& path) {
    if (!path.starts_with('/') || path.size() > 512 || path.find('.') == std::string::npos
        || path.find_first_of("*?:\\\r\n\t ") != std::string::npos)
        throw std::runtime_error("AmmoFamilies Weapons need exact /Mount/Package.Asset paths: " + path);
    for (unsigned char c : path) if (c < 32) throw std::runtime_error("Invalid control character in weapon path");
}
}

// value: {"<FamilyId>": {"Tag": "Item.Equipment.Ammo.<Family>", "Weapons": ["/Game/.../ITEM_X.ITEM_X", ...]}}
inline void Merge(Rules& current, const nlohmann::json& value) {
    if (!value.is_object() || value.empty() || value.size() > MaxFamilies)
        throw std::runtime_error("AmmoFamilies must be an object of 1 to 32 families keyed by Id");
    auto staged = current;
    for (const auto& [id, body] : value.items()) {
        if (!Detail::Identifier(id)) throw std::runtime_error("AmmoFamilies Id must be 1-64 letters, digits, _ - or .: " + id);
        if (!body.is_object()) throw std::runtime_error("AmmoFamilies '" + id + "' must be an object");
        for (const auto& [key, unused] : body.items())
            if (key != "Tag" && key != "Weapons") throw std::runtime_error("AmmoFamilies '" + id + "' has unsupported field: " + key);
        if (!body.contains("Tag") || !body["Tag"].is_string()) throw std::runtime_error("AmmoFamilies '" + id + "' requires a Tag");
        Family family{body["Tag"].get<std::string>(), {}};
        Detail::RequireTag(family.tag);
        if (body.contains("Weapons")) {
            const auto& weapons = body["Weapons"];
            if (!weapons.is_array() || weapons.size() > MaxWeaponsPerFamily)
                throw std::runtime_error("AmmoFamilies '" + id + "' Weapons must be an array of at most 256 paths");
            for (const auto& weapon : weapons) {
                if (!weapon.is_string()) throw std::runtime_error("AmmoFamilies '" + id + "' Weapons must be strings");
                auto path = weapon.get<std::string>();
                Detail::RequireWeaponPath(path);
                if (std::find(family.weapons.begin(), family.weapons.end(), path) == family.weapons.end())
                    family.weapons.push_back(std::move(path));
            }
        }
        if (const auto found = staged.find(id); found != staged.end()) {
            if (found->second.tag != family.tag)
                throw std::runtime_error("AmmoFamilies '" + id + "' is already registered with Tag " + found->second.tag);
            for (auto& weapon : family.weapons)
                if (std::find(found->second.weapons.begin(), found->second.weapons.end(), weapon) == found->second.weapons.end())
                    found->second.weapons.push_back(std::move(weapon));
            if (found->second.weapons.size() > MaxWeaponsPerFamily)
                throw std::runtime_error("AmmoFamilies '" + id + "' lists more than 256 weapons");
        } else {
            staged.emplace(id, std::move(family));
        }
    }
    if (staged.size() > MaxFamilies) throw std::runtime_error("At most 32 ammo families may be registered");
    // A weapon can require only one category.
    std::map<std::string, std::string> owners;
    for (const auto& [id, family] : staged)
        for (const auto& weapon : family.weapons) {
            const auto [it, inserted] = owners.emplace(weapon, family.tag);
            if (!inserted && it->second != family.tag)
                throw std::runtime_error("Weapon is listed by two ammo families with different tags: " + weapon);
        }
    current = std::move(staged);
}

// Weapon path -> the tag its listing family requires.
inline std::map<std::string, std::string> ListedWeapons(const Rules& rules) {
    std::map<std::string, std::string> listed;
    for (const auto& [id, family] : rules)
        for (const auto& weapon : family.weapons) listed.emplace(weapon, family.tag);
    return listed;
}
}
