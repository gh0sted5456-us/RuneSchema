#pragma once
// Equipment "AmmoFamilies": isolated ranged and magic-rune ammo families without per-weapon patch lists.
//
// A family is a gameplay-tag branch such as Item.Equipment.Ammo.BallBearing or
// Item.Equipment.Ammo.WarlockGrimoire, carried by the mod's ammo items (or stamped automatically via "Ammo").
// Weapons that leave RequiredAmmoCategory empty accept any ammo in their loadout slot, so once a family is
// registered for that domain:
//   - Ranged families give empty Bows/Crossbows their native family:
//       Arrows        -> Item.Equipment.Ammo.Arrow
//       CrossbowBolts -> Item.Equipment.Ammo.Bolt
//   - Runes families give empty Staves/Wands their native rune category:
//       Runes         -> ItemFilter.Type.Equipment.Ammo.Rune
// Weapons that already require a category keep it. Weapons a family lists require that family's Tag.
// Tag matching is hierarchical, so Item.Equipment.Ammo.Arrow still accepts Arrow.Iron and
// ItemFilter.Type.Equipment.Ammo.Rune still accepts child rune tags. With no family registered nothing changes.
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
inline constexpr std::size_t MaxAmmoPerFamily = 256;
inline constexpr std::string_view TagRoot = "Item.Equipment.Ammo.";

enum class FamilyKind { Auto, Ranged, Arrows, CrossbowBolts, Runes };

inline FamilyKind ParseFamilyKind(std::string_view value) {
    if (const auto colon = value.rfind("::"); colon != std::string_view::npos) value.remove_prefix(colon + 2);
    if (value == "Auto") return FamilyKind::Auto;
    if (value == "Ranged") return FamilyKind::Ranged;
    if (value == "Arrows") return FamilyKind::Arrows;
    if (value == "CrossbowBolts") return FamilyKind::CrossbowBolts;
    if (value == "Runes" || value == "Magic") return FamilyKind::Runes;
    throw std::runtime_error("AmmoFamilies AmmoType must be Auto, Ranged, Arrows, CrossbowBolts or Runes: " + std::string(value));
}

struct Family {
    std::string tag;
    std::vector<std::string> weapons;
    std::vector<std::string> ammo;
    FamilyKind kind = FamilyKind::Auto;
    bool operator==(const Family&) const = default;
};
using Rules = std::map<std::string, Family>;  // by family Id

// The ammo slot a weapon reads (EHeldEquipmentAmmoType).
enum class Slot { Other, Arrows, CrossbowBolts, Runes };
inline Slot SlotFromEnumName(std::string_view name) {
    if (const auto colon = name.rfind("::"); colon != std::string_view::npos) name.remove_prefix(colon + 2);
    if (name == "Arrows") return Slot::Arrows;
    if (name == "CrossbowBolts") return Slot::CrossbowBolts;
    if (name == "Runes") return Slot::Runes;
    return Slot::Other;
}
inline std::string NativeTag(Slot slot) {
    switch (slot) {
    case Slot::Arrows: return "Item.Equipment.Ammo.Arrow";
    case Slot::CrossbowBolts: return "Item.Equipment.Ammo.Bolt";
    case Slot::Runes: return "ItemFilter.Type.Equipment.Ammo.Rune";
    default: return {};
    }
}
inline bool IsEmptyTag(std::string_view tag) { return tag.empty() || tag == "None"; }

// The RequiredAmmoCategory to write, or nothing to leave the weapon as it is.
// `listed` is the tag of the family that lists this weapon, if any.
// `guardRanged` guards empty Arrows/CrossbowBolts weapons; `guardRunes` guards empty Runes weapons (Staves/Wands).
inline std::optional<std::string> Decide(Slot slot, std::string_view required, const std::string* listed,
    bool guardRanged = true, bool guardRunes = false) {
    if (listed) return required == *listed ? std::nullopt : std::optional<std::string>(*listed);
    if (!IsEmptyTag(required)) return std::nullopt;
    if (slot == Slot::Runes) {
        if (!guardRunes) return std::nullopt;
        return NativeTag(slot);
    }
    if (slot == Slot::Arrows || slot == Slot::CrossbowBolts) {
        if (!guardRanged) return std::nullopt;
        return NativeTag(slot);
    }
    return std::nullopt;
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
inline void RequireAssetPath(const std::string& path, const char* what) {
    if (!path.starts_with('/') || path.size() > 512 || path.find('.') == std::string::npos
        || path.find("..") != std::string::npos
        || path.find_first_of("*?:\\\r\n\t ") != std::string::npos)
        throw std::runtime_error(std::string("AmmoFamilies ") + what + " need exact /Mount/Package.Asset paths: " + path);
    for (unsigned char c : path) if (c < 32) throw std::runtime_error(std::string("Invalid control character in ") + what + " path");
}
}

// value: {"<FamilyId>": {"Tag": "Item.Equipment.Ammo.<Family>", "AmmoType": "Runes"|"Ranged"|..., "Weapons": [...], "Ammo": [...]}}
inline void Merge(Rules& current, const nlohmann::json& value) {
    if (!value.is_object() || value.empty() || value.size() > MaxFamilies)
        throw std::runtime_error("AmmoFamilies must be an object of 1 to 32 families keyed by Id");
    auto staged = current;
    for (const auto& [id, body] : value.items()) {
        if (!Detail::Identifier(id)) throw std::runtime_error("AmmoFamilies Id must be 1-64 letters, digits, _ - or .: " + id);
        if (!body.is_object()) throw std::runtime_error("AmmoFamilies '" + id + "' must be an object");
        for (const auto& [key, unused] : body.items()) {
            (void)unused;
            if (key != "Tag" && key != "AmmoType" && key != "Weapons" && key != "Ammo" && key != "$Comment")
                throw std::runtime_error("AmmoFamilies '" + id + "' has unsupported field: " + key);
        }
        if (body.contains("$Comment") && !body["$Comment"].is_string())
            throw std::runtime_error("AmmoFamilies '" + id + "' $Comment must be a string");
        if (!body.contains("Tag") || !body["Tag"].is_string())
            throw std::runtime_error("AmmoFamilies '" + id + "' requires a Tag");
        Family family{body["Tag"].get<std::string>(), {}, {}, FamilyKind::Auto};
        Detail::RequireTag(family.tag);
        if (body.contains("AmmoType")) {
            if (!body["AmmoType"].is_string())
                throw std::runtime_error("AmmoFamilies '" + id + "' AmmoType must be a string");
            family.kind = ParseFamilyKind(body["AmmoType"].get<std::string>());
        }
        if (body.contains("Weapons")) {
            const auto& weapons = body["Weapons"];
            if (!weapons.is_array() || weapons.size() > MaxWeaponsPerFamily)
                throw std::runtime_error("AmmoFamilies '" + id + "' Weapons must be an array of at most 256 paths");
            for (const auto& weapon : weapons) {
                if (!weapon.is_string()) throw std::runtime_error("AmmoFamilies '" + id + "' Weapons must be strings");
                auto path = weapon.get<std::string>();
                Detail::RequireAssetPath(path, "Weapons");
                if (std::find(family.weapons.begin(), family.weapons.end(), path) == family.weapons.end())
                    family.weapons.push_back(std::move(path));
            }
        }
        if (body.contains("Ammo")) {
            const auto& ammoList = body["Ammo"];
            if (!ammoList.is_array() || ammoList.size() > MaxAmmoPerFamily)
                throw std::runtime_error("AmmoFamilies '" + id + "' Ammo must be an array of at most 256 paths");
            for (const auto& item : ammoList) {
                if (!item.is_string()) throw std::runtime_error("AmmoFamilies '" + id + "' Ammo must be strings");
                auto path = item.get<std::string>();
                Detail::RequireAssetPath(path, "Ammo");
                if (std::find(family.ammo.begin(), family.ammo.end(), path) == family.ammo.end())
                    family.ammo.push_back(std::move(path));
            }
        }
        if (const auto found = staged.find(id); found != staged.end()) {
            if (found->second.tag != family.tag)
                throw std::runtime_error("AmmoFamilies '" + id + "' is already registered with Tag " + found->second.tag);
            if (family.kind != FamilyKind::Auto) {
                if (found->second.kind != FamilyKind::Auto && found->second.kind != family.kind)
                    throw std::runtime_error("AmmoFamilies '" + id + "' has conflicting AmmoType declarations");
                found->second.kind = family.kind;
            }
            for (auto& weapon : family.weapons)
                if (std::find(found->second.weapons.begin(), found->second.weapons.end(), weapon) == found->second.weapons.end())
                    found->second.weapons.push_back(std::move(weapon));
            if (found->second.weapons.size() > MaxWeaponsPerFamily)
                throw std::runtime_error("AmmoFamilies '" + id + "' lists more than 256 weapons");
            for (auto& item : family.ammo)
                if (std::find(found->second.ammo.begin(), found->second.ammo.end(), item) == found->second.ammo.end())
                    found->second.ammo.push_back(std::move(item));
            if (found->second.ammo.size() > MaxAmmoPerFamily)
                throw std::runtime_error("AmmoFamilies '" + id + "' lists more than 256 ammo items");
        } else {
            staged.emplace(id, std::move(family));
        }
    }
    if (staged.size() > MaxFamilies) throw std::runtime_error("At most 32 ammo families may be registered");
    // A weapon or ammo item can belong to only one category tag.
    std::map<std::string, std::string> weaponOwners;
    std::map<std::string, std::string> ammoOwners;
    for (const auto& [id, family] : staged) {
        (void)id;
        for (const auto& weapon : family.weapons) {
            const auto [it, inserted] = weaponOwners.emplace(weapon, family.tag);
            if (!inserted && it->second != family.tag)
                throw std::runtime_error("Weapon is listed by two ammo families with different tags: " + weapon);
        }
        for (const auto& item : family.ammo) {
            const auto [it, inserted] = ammoOwners.emplace(item, family.tag);
            if (!inserted && it->second != family.tag)
                throw std::runtime_error("Ammo item is listed by two ammo families with different tags: " + item);
        }
    }
    current = std::move(staged);
}

// Weapon path -> the tag its listing family requires.
inline std::map<std::string, std::string> ListedWeapons(const Rules& rules) {
    std::map<std::string, std::string> listed;
    for (const auto& [id, family] : rules) {
        (void)id;
        for (const auto& weapon : family.weapons) listed.emplace(weapon, family.tag);
    }
    return listed;
}

// Ammo item path -> the family tag to stamp onto UItemData::Category.
inline std::map<std::string, std::string> ListedAmmo(const Rules& rules) {
    std::map<std::string, std::string> listed;
    for (const auto& [id, family] : rules) {
        (void)id;
        for (const auto& item : family.ammo) listed.emplace(item, family.tag);
    }
    return listed;
}
}
