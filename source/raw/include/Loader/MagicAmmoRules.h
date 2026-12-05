#pragma once
// Equipment "MagicAmmo" & "GameplayTags":
//   - "MagicAmmo" binds custom UMagicAmmoData items (e.g. $Clone'd or cooked runes, grimoires, or tomes)
//     into UPlayerMagicAttackCollection starter-spell maps (EquippedMagicAmmoToPrimaryStarterSpell and
//     EquippedMagicAmmoToSecondaryStarterSpell) so staves and wands can fire spells when the rune is equipped
//     in MagicAmmo1, and optionally stamps Category / AmmoVfxElementValue on the rune item.
//   - "GameplayTags" declares custom gameplay tags (e.g. custom projectile/rune sub-tags or damage tags)
//     that RuneSchema synthesizes into its startup GameplayTags pak automatically.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace DragonWilds::MagicAmmoRules {
inline constexpr std::size_t MaxItems = 256;
inline constexpr std::size_t MaxTargetsPerItem = 128;
inline constexpr std::size_t MaxGameplayTags = 256;

struct Binding {
    std::optional<std::string> templateAmmo;
    std::optional<std::string> primarySpell;
    std::optional<std::string> secondarySpell;
    std::optional<std::string> category;
    std::optional<std::string> ammoVfxElement;
    std::vector<std::string> attackCollections;
    std::vector<std::string> weapons;
    bool operator==(const Binding&) const = default;
};

using Rules = std::map<std::string, Binding>;               // MagicAmmoData asset path -> Binding
using GameplayTagRules = std::map<std::string, std::string>; // Tag -> DevComment

namespace Detail {
inline void RequireAssetPath(const std::string& path, const char* what) {
    if (!path.starts_with('/') || path.size() > 1024 || path.find('.') == std::string::npos
        || path.find("..") != std::string::npos
        || path.find_first_of("*?:\\\r\n\t ") != std::string::npos)
        throw std::runtime_error(std::string("MagicAmmo ") + what + " requires an exact /Mount/Package.Asset path: " + path);
    for (unsigned char c : path)
        if (c < 32) throw std::runtime_error(std::string("Invalid control character in MagicAmmo ") + what + " path");
}

inline void RequireGameplayTag(const std::string& tag, const char* context) {
    if (tag.empty() || tag.size() > 128 || tag.front() == '.' || tag.back() == '.')
        throw std::runtime_error(std::string(context) + " requires a valid GameplayTag: " + tag);
    bool prevDot = false;
    for (unsigned char c : tag) {
        if (c == '.') {
            if (prevDot) throw std::runtime_error(std::string(context) + " has an empty tag segment: " + tag);
            prevDot = true;
            continue;
        }
        prevDot = false;
        if (!(std::isalnum(c) || c == '_' || c == '-'))
            throw std::runtime_error(std::string(context) + " may only use letters, digits, _, - and .: " + tag);
    }
}

inline std::string NormalizeVfxElement(std::string_view raw) {
    if (const auto colon = raw.rfind("::"); colon != std::string_view::npos) raw.remove_prefix(colon + 2);
    if (raw == "None" || raw == "Air" || raw == "Fire" || raw == "Water") return std::string(raw);
    throw std::runtime_error("MagicAmmo AmmoVfxElement must be None, Air, Fire or Water: " + std::string(raw));
}

inline std::vector<std::string> ParsePathList(const nlohmann::json& arr, const std::string& itemKey, const char* fieldName) {
    if (!arr.is_array() || arr.empty() || arr.size() > MaxTargetsPerItem)
        throw std::runtime_error("MagicAmmo '" + itemKey + "' " + fieldName + " must be a non-empty array of at most 128 paths");
    std::vector<std::string> out;
    out.reserve(arr.size());
    for (const auto& entry : arr) {
        if (!entry.is_string())
            throw std::runtime_error("MagicAmmo '" + itemKey + "' " + fieldName + " entries must be strings");
        auto path = entry.get<std::string>();
        RequireAssetPath(path, fieldName);
        if (std::find(out.begin(), out.end(), path) == out.end()) out.push_back(std::move(path));
    }
    return out;
}
} // namespace Detail

inline void Merge(Rules& current, const nlohmann::json& value) {
    if (!value.is_object() || value.empty() || value.size() > MaxItems)
        throw std::runtime_error("MagicAmmo must be an object of 1 to 256 MagicAmmoData item rules");
    auto staged = current;
    for (const auto& [path, body] : value.items()) {
        Detail::RequireAssetPath(path, "item key");
        if (!body.is_object() || body.empty())
            throw std::runtime_error("MagicAmmo '" + path + "' must be a non-empty object");
        bool entryHasAction = false;
        for (const auto& [key, unused] : body.items()) {
            (void)unused;
            if (key == "$Comment") continue;
            if (key != "TemplateAmmo" && key != "PrimarySpell" && key != "SecondarySpell"
                && key != "Category" && key != "AmmoVfxElement"
                && key != "AttackCollections" && key != "Weapons")
                throw std::runtime_error("MagicAmmo '" + path + "' has unsupported field: " + key);
            entryHasAction = true;
        }
        if (body.contains("$Comment") && !body["$Comment"].is_string())
            throw std::runtime_error("MagicAmmo '" + path + "' $Comment must be a string");
        if (!entryHasAction)
            throw std::runtime_error("MagicAmmo '" + path + "' must specify at least one rule field");

        Binding binding = staged.contains(path) ? staged.at(path) : Binding{};
        if (body.contains("TemplateAmmo")) {
            if (!body["TemplateAmmo"].is_string())
                throw std::runtime_error("MagicAmmo '" + path + "' TemplateAmmo must be a string");
            auto tpl = body["TemplateAmmo"].get<std::string>();
            Detail::RequireAssetPath(tpl, "TemplateAmmo");
            binding.templateAmmo = std::move(tpl);
        }
        if (body.contains("PrimarySpell")) {
            if (!body["PrimarySpell"].is_string())
                throw std::runtime_error("MagicAmmo '" + path + "' PrimarySpell must be a string");
            auto sp = body["PrimarySpell"].get<std::string>();
            Detail::RequireAssetPath(sp, "PrimarySpell");
            binding.primarySpell = std::move(sp);
        }
        if (body.contains("SecondarySpell")) {
            if (!body["SecondarySpell"].is_string())
                throw std::runtime_error("MagicAmmo '" + path + "' SecondarySpell must be a string");
            auto sp = body["SecondarySpell"].get<std::string>();
            Detail::RequireAssetPath(sp, "SecondarySpell");
            binding.secondarySpell = std::move(sp);
        }
        if (body.contains("Category")) {
            std::string cat;
            if (body["Category"].is_string()) cat = body["Category"].get<std::string>();
            else if (body["Category"].is_object() && body["Category"].size() == 1
                     && body["Category"].contains("TagName") && body["Category"]["TagName"].is_string())
                cat = body["Category"]["TagName"].get<std::string>();
            else throw std::runtime_error("MagicAmmo '" + path + "' Category must be a GameplayTag string or {TagName}");
            Detail::RequireGameplayTag(cat, "MagicAmmo Category");
            binding.category = std::move(cat);
        }
        if (body.contains("AmmoVfxElement")) {
            if (!body["AmmoVfxElement"].is_string())
                throw std::runtime_error("MagicAmmo '" + path + "' AmmoVfxElement must be a string");
            binding.ammoVfxElement = Detail::NormalizeVfxElement(body["AmmoVfxElement"].get<std::string>());
        }
        if (body.contains("AttackCollections")) {
            auto cols = Detail::ParsePathList(body["AttackCollections"], path, "AttackCollections");
            for (auto& c : cols)
                if (std::find(binding.attackCollections.begin(), binding.attackCollections.end(), c) == binding.attackCollections.end())
                    binding.attackCollections.push_back(std::move(c));
            if (binding.attackCollections.size() > MaxTargetsPerItem)
                throw std::runtime_error("MagicAmmo '" + path + "' lists more than 128 AttackCollections");
        }
        if (body.contains("Weapons")) {
            auto wps = Detail::ParsePathList(body["Weapons"], path, "Weapons");
            for (auto& w : wps)
                if (std::find(binding.weapons.begin(), binding.weapons.end(), w) == binding.weapons.end())
                    binding.weapons.push_back(std::move(w));
            if (binding.weapons.size() > MaxTargetsPerItem)
                throw std::runtime_error("MagicAmmo '" + path + "' lists more than 128 Weapons");
        }

        const bool hasSpells = binding.templateAmmo.has_value() || binding.primarySpell.has_value() || binding.secondarySpell.has_value();
        const bool hasItemEdits = binding.category.has_value() || binding.ammoVfxElement.has_value();
        if (!hasSpells && !hasItemEdits)
            throw std::runtime_error("MagicAmmo '" + path + "' must specify at least one of TemplateAmmo, PrimarySpell, SecondarySpell, Category or AmmoVfxElement");
        if ((!binding.attackCollections.empty() || !binding.weapons.empty()) && !hasSpells)
            throw std::runtime_error("MagicAmmo '" + path + "' specifies AttackCollections/Weapons without TemplateAmmo, PrimarySpell or SecondarySpell");

        staged.insert_or_assign(path, std::move(binding));
    }
    if (staged.size() > MaxItems) throw std::runtime_error("At most 256 MagicAmmo items may be registered");
    current = std::move(staged);
}

inline void MergeGameplayTags(GameplayTagRules& current, const nlohmann::json& value) {
    auto staged = current;
    if (value.is_array()) {
        if (value.empty() || value.size() > MaxGameplayTags)
            throw std::runtime_error("GameplayTags array must contain 1 to 256 entries");
        for (const auto& entry : value) {
            if (entry.is_string()) {
                const auto tag = entry.get<std::string>();
                Detail::RequireGameplayTag(tag, "GameplayTags");
                staged.try_emplace(tag, std::string{});
            } else if (entry.is_object()) {
                for (const auto& [k, unused] : entry.items()) {
                    (void)unused;
                    if (k != "Tag" && k != "DevComment" && k != "$Comment")
                        throw std::runtime_error("GameplayTags entry has unsupported field: " + k);
                }
                if (!entry.contains("Tag") || !entry["Tag"].is_string())
                    throw std::runtime_error("GameplayTags object entry requires a string Tag");
                const auto tag = entry["Tag"].get<std::string>();
                Detail::RequireGameplayTag(tag, "GameplayTags");
                std::string comment;
                if (entry.contains("DevComment")) {
                    if (!entry["DevComment"].is_string()) throw std::runtime_error("GameplayTags DevComment must be a string");
                    comment = entry["DevComment"].get<std::string>();
                }
                staged.insert_or_assign(tag, std::move(comment));
            } else {
                throw std::runtime_error("GameplayTags entries must be tag strings or {Tag, DevComment} objects");
            }
        }
    } else if (value.is_object()) {
        if (value.empty() || value.size() > MaxGameplayTags)
            throw std::runtime_error("GameplayTags object must contain 1 to 256 entries");
        for (const auto& [tag, comment] : value.items()) {
            Detail::RequireGameplayTag(tag, "GameplayTags");
            if (!comment.is_string())
                throw std::runtime_error("GameplayTags '" + tag + "' description must be a string");
            staged.insert_or_assign(tag, comment.get<std::string>());
        }
    } else {
        throw std::runtime_error("GameplayTags must be an array or object of GameplayTag declarations");
    }
    if (staged.size() > MaxGameplayTags)
        throw std::runtime_error("At most 256 GameplayTags may be declared in equipment rules");
    current = std::move(staged);
}

} // namespace DragonWilds::MagicAmmoRules
