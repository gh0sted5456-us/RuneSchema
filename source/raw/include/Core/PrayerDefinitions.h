#pragma once
// Declarations read by the `prayers` loader from mods/<Mod>/prayers/*.json(c).
// Pure validation and process-wide registries; no engine calls, so contract tests can cover it.
//
// {
//   "NewGods": {
//     "Zaros": {
//       "Name": "Zaros",
//       "Icon": "/MyMod/UI/T_Icon_Zaros.T_Icon_Zaros"
//     }
//   },
//   "NewPrayers": {
//     "SoulSplit": {
//       "Name": "Soul Split",
//       "Description": "Siphons life from your foes on hit.",
//       "EffectsDescription": "Heals for {Heal}% of damage dealt.",
//       "EffectsDescriptionFormatArguments": { "Heal": "10" },
//       "PointsCost": 2,
//       "Order": 90,
//       "GameplayEffect": "/MyMod/GE/GE_Prayer_SoulSplit.GE_Prayer_SoulSplit_C",
//       "AssociatedGod": "",
//       "Unlock": { "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Prayer.SKILL_Prayer", "Level": 25 }
//     }
//   },
//   "Prayers": {
//     "/Game/.../DA_Prayer_ProtectFromMelee.DA_Prayer_ProtectFromMelee": {
//       "PointsCost": 1
//     }
//   },
//   "Gods": {
//     "/Game/.../DA_God_Saradomin.DA_God_Saradomin": {
//       "Name": "Saradomin"
//     }
//   }
// }
#include "Core/CookedPakRegistryManifest.h"
#include "Core/SkillDefinitions.h"
#include "Core/VideoReference.h"
#include "Loader/DialogueSaveIdentity.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

namespace PS::PrayerDefinitions {

inline constexpr std::size_t MaxNewPrayersPerDocument = 64;
inline constexpr std::size_t MaxPrayerPatchesPerDocument = 64;
inline constexpr std::size_t MaxNewGodsPerDocument = 32;
inline constexpr std::size_t MaxGodPatchesPerDocument = 32;
inline constexpr std::size_t MaxFormatArguments = 16;

inline constexpr const char* NewPrayerRoot = "/Game/RuneSchema/";

struct PrayerUnlockSpec {
    std::string Skill;                     // SkillData object path (vanilla, cooked, or NewSkills)
    int Level = 1;
    std::string PerkName;                  // Defaults to prayer Name
    std::string Description;
    std::string Icon;                      // Defaults to prayer Icon or SkillDefinitions::DefaultPerkIcon
    std::optional<PS::VideoReference::Spec> Video;
    std::string PerkPath;                  // /Game/RuneSchema/<Owner>/Prayers/PERK_Prayer_<Id>.PERK_Prayer_<Id>
    std::string PerkPersistenceID;
    std::string PerkInternalName;
};

struct NewGod {
    std::string Owner, Source, Id, Path;
    std::string PersistenceID, InternalName;
    std::string Template;                  // Optional GodDataAsset object path (empty = clone first live or construct fresh)
    std::string Name;
    std::string Icon, NotificationIcon;
    std::string UnlockQuest;
    std::string UnlockQuestTag;
    std::string AlignmentAbility;
};

struct GodPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> Name;
    std::optional<std::string> Icon, NotificationIcon;
    std::optional<std::string> UnlockQuest;
    std::optional<std::string> UnlockQuestTag;
    std::optional<std::string> AlignmentAbility;
};

struct NewPrayer {
    std::string Owner, Source, Id, Path;
    std::string PersistenceID, InternalName;
    std::string Template;                  // Optional PrayerDataAsset object path (empty = clone first live vanilla prayer)
    std::string Name;
    std::string Description;
    std::string EffectsDescription;
    std::map<std::string, std::string> EffectsFormatArgs;
    std::string Icon, LockedIcon;
    std::string ActivationSound, EquipUISound;
    std::optional<int> Order;              // PrayerBookOrderNumber (0..10000)
    std::optional<int> PointsCost;         // PrayerPointsCost (0..100)
    std::string ActivatePrayerAbility;     // Optional ModularAbilityData object path
    std::string GameplayEffect;            // Optional PrayerGameplayEffectData / DominionGameplayEffectData class or object path
    std::optional<std::string> AssociatedGod; // std::nullopt = inherit template; "" = BasicPrayer (nullptr); path = GodDataAsset
    std::string OwningPerk;
    std::optional<PrayerUnlockSpec> Unlock;
};

struct PrayerPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> Name;
    std::optional<std::string> Description;
    std::optional<std::string> EffectsDescription;
    std::optional<std::map<std::string, std::string>> EffectsFormatArgs;
    std::optional<std::string> Icon, LockedIcon;
    std::optional<std::string> ActivationSound, EquipUISound;
    std::optional<int> Order;
    std::optional<int> PointsCost;
    std::optional<std::string> ActivatePrayerAbility;
    std::optional<std::string> GameplayEffect;
    std::optional<std::string> AssociatedGod;
    std::optional<std::string> OwningPerk;
};

inline std::string NewPrayerPath(const std::string& owner, const std::string& id) {
    const auto object = "PRAYER_" + id;
    return std::string(NewPrayerRoot) + owner + "/Prayers/" + object + "." + object;
}

inline std::string NewPrayerPerkPath(const std::string& owner, const std::string& id) {
    const auto object = "PERK_Prayer_" + id;
    return std::string(NewPrayerRoot) + owner + "/Prayers/" + object + "." + object;
}

inline std::string NewGodPath(const std::string& owner, const std::string& id) {
    const auto object = "GOD_" + id;
    return std::string(NewPrayerRoot) + owner + "/Prayers/" + object + "." + object;
}

inline bool IsNewPrayerPath(const std::string& path) {
    const auto folded = CookedPakRegistryManifest::Detail::Fold(path);
    return folded.starts_with("/game/runeschema/") && folded.find("/prayers/prayer_") != std::string::npos;
}

inline bool IsNewGodPath(const std::string& path) {
    const auto folded = CookedPakRegistryManifest::Detail::Fold(path);
    return folded.starts_with("/game/runeschema/") && folded.find("/prayers/god_") != std::string::npos;
}

namespace Detail {

inline bool Token(const std::string& value, std::size_t limit) {
    if (value.empty() || value.size() > limit) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_';
    });
}

inline bool Identity(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return c >= 33 && c <= 126;
    });
}

inline bool ObjectPath(const std::string& path) {
    if (path.size() < 4 || path.size() > 1024 || path.front() != '/' || path.find("..") != std::string::npos) return false;
    const auto slash = path.find_last_of('/');
    const auto dot = path.find('.', slash + 1);
    if (dot == std::string::npos || dot == path.size() - 1 || path.find('.', dot + 1) != std::string::npos) return false;
    return std::all_of(path.begin(), path.end(), [](unsigned char c) {
        return c >= 33 && c <= 126 && c != '\\' && c != ':';
    });
}

inline bool GameplayTag(const std::string& value) {
    if (value.empty() || value.size() > 160) return false;
    if (value.front() == '.' || value.back() == '.') return false;
    bool prevDot = false;
    for (unsigned char c : value) {
        if (c == '.') {
            if (prevDot) return false;
            prevDot = true;
            continue;
        }
        prevDot = false;
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    }
    return true;
}

inline void Keys(const nlohmann::json& object, std::initializer_list<const char*> allowed, const std::string& label) {
    for (const auto& [key, unused] : object.items()) {
        (void)unused;
        if (key == "$Comment") continue;
        bool ok = false;
        for (const auto* candidate : allowed) {
            if (key == candidate) { ok = true; break; }
        }
        if (!ok) throw std::runtime_error(label + ": unsupported field '" + key + "'");
    }
}

inline std::string Text(const nlohmann::json& object, const char* field, std::size_t limit, bool required, const std::string& label) {
    if (!object.contains(field)) {
        if (required) throw std::runtime_error(label + ": " + field + " is required");
        return {};
    }
    if (!object[field].is_string()) throw std::runtime_error(label + ": " + field + " must be a string");
    const auto value = object[field].get<std::string>();
    if (value.empty() || value.size() > limit)
        throw std::runtime_error(label + ": " + field + " must be 1 to " + std::to_string(limit) + " characters");
    return value;
}

inline int Integer(const nlohmann::json& value, int low, int high, const std::string& label) {
    if (!value.is_number_integer()) throw std::runtime_error(label + " must be an integer");
    const auto n = value.get<std::int64_t>();
    if (n < low || n > high)
        throw std::runtime_error(label + " must be between " + std::to_string(low) + " and " + std::to_string(high));
    return static_cast<int>(n);
}

inline std::map<std::string, std::string> ParseFormatArgs(const nlohmann::json& value, const std::string& label) {
    if (!value.is_object() || value.size() > MaxFormatArguments)
        throw std::runtime_error(label + ": EffectsDescriptionFormatArguments must be an object with at most 16 entries");
    std::map<std::string, std::string> out;
    for (const auto& [k, v] : value.items()) {
        if (k.empty() || k.size() > 64)
            throw std::runtime_error(label + ": format argument key must be 1 to 64 characters");
        if (!v.is_string() || v.get<std::string>().size() > 256)
            throw std::runtime_error(label + ": format argument '" + k + "' must be a string of at most 256 characters");
        out.emplace(k, v.get<std::string>());
    }
    return out;
}

inline PrayerUnlockSpec ParseUnlock(const nlohmann::json& value, const std::string& owner,
                                    const std::string& prayerId, const std::string& prayerName,
                                    const std::string& prayerIcon, const std::string& label) {
    if (!value.is_object()) throw std::runtime_error(label + ": Unlock must be an object");
    Keys(value, {"Skill", "Level", "PerkName", "Description", "Icon", "Video", "PersistenceID", "InternalName"}, label + ".Unlock");
    PrayerUnlockSpec spec;
    spec.Skill = Text(value, "Skill", 1024, true, label + ".Unlock");
    if (!ObjectPath(spec.Skill)) throw std::runtime_error(label + ".Unlock: Skill must be a SkillData object path");
    if (!value.contains("Level")) throw std::runtime_error(label + ".Unlock: Level is required");
    spec.Level = Integer(value["Level"], 1, 255, label + ".Unlock.Level");
    spec.PerkName = value.contains("PerkName") ? Text(value, "PerkName", 64, true, label + ".Unlock") : prayerName;
    spec.Description = Text(value, "Description", 1024, false, label + ".Unlock");
    spec.Icon = value.contains("Icon") ? Text(value, "Icon", 1024, true, label + ".Unlock")
        : (!prayerIcon.empty() ? prayerIcon : std::string(PS::SkillDefinitions::DefaultPerkIcon));
    if (!ObjectPath(spec.Icon)) throw std::runtime_error(label + ".Unlock: Icon must be a texture object path");
    if (value.contains("Video"))
        spec.Video = PS::VideoReference::Parse(value["Video"], true, PS::VideoReference::SoundMode::None, {}, {}, label + ".Unlock");
    spec.PerkPath = NewPrayerPerkPath(owner, prayerId);
    if (value.contains("PersistenceID")) {
        spec.PerkPersistenceID = Text(value, "PersistenceID", 128, true, label + ".Unlock");
        if (!Identity(spec.PerkPersistenceID)) throw std::runtime_error(label + ".Unlock: PersistenceID must not contain spaces");
    } else {
        spec.PerkPersistenceID = DragonWilds::DialogueSave::PersistenceIdForSeed("Prayers/" + owner + "/" + prayerId + "/Perk");
    }
    if (value.contains("InternalName")) {
        spec.PerkInternalName = Text(value, "InternalName", 128, true, label + ".Unlock");
        if (!Identity(spec.PerkInternalName)) throw std::runtime_error(label + ".Unlock: InternalName must not contain spaces");
    } else {
        spec.PerkInternalName = "perk_prayer_" + owner + "_" + prayerId;
        for (auto& c : spec.PerkInternalName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return spec;
}

inline void ValidateRoot(const nlohmann::json& document) {
    if (!document.is_object()) throw std::runtime_error("A prayers document must be a JSON object");
    Keys(document, {"NewPrayers", "Prayers", "NewGods", "Gods"}, "Prayers document");
    if (!document.contains("NewPrayers") && !document.contains("Prayers")
        && !document.contains("NewGods") && !document.contains("Gods")) {
        throw std::runtime_error("A prayers document must contain at least one of NewPrayers, Prayers, NewGods, or Gods");
    }
}

} // namespace Detail

inline std::vector<NewGod> ParseNewGods(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateRoot(document);
    std::vector<NewGod> result;
    if (!document.contains("NewGods")) return result;
    const auto& gods = document["NewGods"];
    if (!gods.is_object() || gods.empty() || gods.size() > MaxNewGodsPerDocument)
        throw std::runtime_error("\"NewGods\" must be an object of 1 to 32 gods");
    std::set<std::string> seen;
    for (const auto& [id, body] : gods.items()) {
        if (!Detail::Token(id, 48))
            throw std::runtime_error("NewGod '" + id + "': key must be 1-48 letters, digits or '_'");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(id)).second)
            throw std::runtime_error("Duplicate NewGod id (case-insensitive): " + id);
        const auto label = "NewGod '" + id + "'";
        if (!body.is_object()) throw std::runtime_error(label + " must be an object");
        Detail::Keys(body, {"Name", "Template", "Icon", "NotificationIcon", "UnlockQuest",
            "UnlockQuestTag", "UnlockQuest_ConversationEntryTag", "AlignmentAbility", "AlignmentAbilityData",
            "PersistenceID", "InternalName"}, label);
        NewGod god;
        god.Owner = owner;
        god.Source = source;
        god.Id = id;
        god.Path = NewGodPath(owner, id);
        god.Name = Detail::Text(body, "Name", 64, true, label);
        if (body.contains("Template")) {
            god.Template = Detail::Text(body, "Template", 1024, true, label);
            if (!Detail::ObjectPath(god.Template) || IsNewGodPath(god.Template))
                throw std::runtime_error(label + ": Template must be a vanilla or cooked GodDataAsset object path");
        }
        if (body.contains("Icon")) {
            god.Icon = Detail::Text(body, "Icon", 1024, true, label);
            if (!Detail::ObjectPath(god.Icon)) throw std::runtime_error(label + ": Icon must be a texture object path");
        }
        if (body.contains("NotificationIcon")) {
            god.NotificationIcon = Detail::Text(body, "NotificationIcon", 1024, true, label);
            if (!Detail::ObjectPath(god.NotificationIcon)) throw std::runtime_error(label + ": NotificationIcon must be a texture object path");
        }
        if (body.contains("UnlockQuest")) {
            god.UnlockQuest = Detail::Text(body, "UnlockQuest", 1024, true, label);
            if (!Detail::ObjectPath(god.UnlockQuest)) throw std::runtime_error(label + ": UnlockQuest must be a QuestData object path");
        }
        if (body.contains("UnlockQuestTag") || body.contains("UnlockQuest_ConversationEntryTag")) {
            const char* k = body.contains("UnlockQuestTag") ? "UnlockQuestTag" : "UnlockQuest_ConversationEntryTag";
            god.UnlockQuestTag = Detail::Text(body, k, 160, true, label);
            if (!Detail::GameplayTag(god.UnlockQuestTag)) throw std::runtime_error(label + ": " + k + " must be a valid GameplayTag");
        }
        if (body.contains("AlignmentAbility") || body.contains("AlignmentAbilityData")) {
            const char* k = body.contains("AlignmentAbility") ? "AlignmentAbility" : "AlignmentAbilityData";
            god.AlignmentAbility = Detail::Text(body, k, 1024, true, label);
            if (!Detail::ObjectPath(god.AlignmentAbility)) throw std::runtime_error(label + ": " + k + " must be an object path");
        }
        if (body.contains("PersistenceID")) {
            god.PersistenceID = Detail::Text(body, "PersistenceID", 128, true, label);
            if (!Detail::Identity(god.PersistenceID)) throw std::runtime_error(label + ": PersistenceID must not contain spaces");
        } else {
            god.PersistenceID = DragonWilds::DialogueSave::PersistenceIdForSeed("Prayers/" + owner + "/Gods/" + id);
        }
        if (body.contains("InternalName")) {
            god.InternalName = Detail::Text(body, "InternalName", 128, true, label);
            if (!Detail::Identity(god.InternalName)) throw std::runtime_error(label + ": InternalName must not contain spaces");
        } else {
            god.InternalName = "god_" + owner + "_" + id;
            for (auto& c : god.InternalName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        result.push_back(std::move(god));
    }
    return result;
}

inline std::vector<GodPatch> ParseGodPatches(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateRoot(document);
    std::vector<GodPatch> result;
    if (!document.contains("Gods")) return result;
    const auto& gods = document["Gods"];
    if (!gods.is_object() || gods.empty() || gods.size() > MaxGodPatchesPerDocument)
        throw std::runtime_error("\"Gods\" must be an object of 1 to 32 GodDataAsset paths");
    std::set<std::string> seen;
    for (const auto& [path, body] : gods.items()) {
        if (!Detail::ObjectPath(path)) throw std::runtime_error("God patch '" + path + "' must be a full GodDataAsset object path");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second)
            throw std::runtime_error("Duplicate God patch path: " + path);
        const auto label = "God '" + path + "'";
        if (!body.is_object() || body.empty()) throw std::runtime_error(label + " must map to a non-empty object");
        Detail::Keys(body, {"Name", "Icon", "NotificationIcon", "UnlockQuest",
            "UnlockQuestTag", "UnlockQuest_ConversationEntryTag", "AlignmentAbility", "AlignmentAbilityData"}, label);
        GodPatch patch{owner, source, path};
        if (body.contains("Name")) patch.Name = Detail::Text(body, "Name", 64, true, label);
        if (body.contains("Icon")) {
            auto v = Detail::Text(body, "Icon", 1024, true, label);
            if (!Detail::ObjectPath(v)) throw std::runtime_error(label + ": Icon must be a texture object path");
            patch.Icon = std::move(v);
        }
        if (body.contains("NotificationIcon")) {
            auto v = Detail::Text(body, "NotificationIcon", 1024, true, label);
            if (!Detail::ObjectPath(v)) throw std::runtime_error(label + ": NotificationIcon must be a texture object path");
            patch.NotificationIcon = std::move(v);
        }
        if (body.contains("UnlockQuest")) {
            auto v = Detail::Text(body, "UnlockQuest", 1024, true, label);
            if (!Detail::ObjectPath(v)) throw std::runtime_error(label + ": UnlockQuest must be a QuestData object path");
            patch.UnlockQuest = std::move(v);
        }
        if (body.contains("UnlockQuestTag") || body.contains("UnlockQuest_ConversationEntryTag")) {
            const char* k = body.contains("UnlockQuestTag") ? "UnlockQuestTag" : "UnlockQuest_ConversationEntryTag";
            auto v = Detail::Text(body, k, 160, true, label);
            if (!Detail::GameplayTag(v)) throw std::runtime_error(label + ": " + k + " must be a valid GameplayTag");
            patch.UnlockQuestTag = std::move(v);
        }
        if (body.contains("AlignmentAbility") || body.contains("AlignmentAbilityData")) {
            const char* k = body.contains("AlignmentAbility") ? "AlignmentAbility" : "AlignmentAbilityData";
            auto v = Detail::Text(body, k, 1024, true, label);
            if (!Detail::ObjectPath(v)) throw std::runtime_error(label + ": " + k + " must be an object path");
            patch.AlignmentAbility = std::move(v);
        }
        result.push_back(std::move(patch));
    }
    return result;
}

inline std::vector<NewPrayer> ParseNewPrayers(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateRoot(document);
    std::vector<NewPrayer> result;
    if (!document.contains("NewPrayers")) return result;
    const auto& prayers = document["NewPrayers"];
    if (!prayers.is_object() || prayers.empty() || prayers.size() > MaxNewPrayersPerDocument)
        throw std::runtime_error("\"NewPrayers\" must be an object of 1 to 64 prayers");
    std::set<std::string> seen;
    for (const auto& [id, body] : prayers.items()) {
        if (!Detail::Token(id, 48))
            throw std::runtime_error("NewPrayer '" + id + "': key must be 1-48 letters, digits or '_'");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(id)).second)
            throw std::runtime_error("Duplicate NewPrayer id (case-insensitive): " + id);
        const auto label = "NewPrayer '" + id + "'";
        if (!body.is_object()) throw std::runtime_error(label + " must be an object");
        Detail::Keys(body, {
            "Name", "Template", "Description", "EffectsDescription", "EffectsDescriptionFormatArguments",
            "Icon", "LockedIcon", "ActivationSound", "EquipUISound",
            "Order", "PrayerBookOrderNumber", "PointsCost", "PrayerPointsCost",
            "ActivatePrayerAbility", "GameplayEffect", "GameplayEffectData",
            "AssociatedGod", "OwningPerk", "Unlock", "PersistenceID", "InternalName"
        }, label);

        NewPrayer prayer;
        prayer.Owner = owner;
        prayer.Source = source;
        prayer.Id = id;
        prayer.Path = NewPrayerPath(owner, id);
        prayer.Name = Detail::Text(body, "Name", 64, true, label);
        if (body.contains("Template")) {
            prayer.Template = Detail::Text(body, "Template", 1024, true, label);
            if (!Detail::ObjectPath(prayer.Template) || IsNewPrayerPath(prayer.Template))
                throw std::runtime_error(label + ": Template must be a vanilla or cooked PrayerDataAsset object path");
        }
        prayer.Description = Detail::Text(body, "Description", 1024, false, label);
        prayer.EffectsDescription = Detail::Text(body, "EffectsDescription", 1024, false, label);
        if (body.contains("EffectsDescriptionFormatArguments"))
            prayer.EffectsFormatArgs = Detail::ParseFormatArgs(body["EffectsDescriptionFormatArguments"], label);
        for (auto [field, target] : {
            std::pair{"Icon", &prayer.Icon},
            std::pair{"LockedIcon", &prayer.LockedIcon},
            std::pair{"ActivationSound", &prayer.ActivationSound},
            std::pair{"EquipUISound", &prayer.EquipUISound},
            std::pair{"ActivatePrayerAbility", &prayer.ActivatePrayerAbility}
        }) {
            if (!body.contains(field)) continue;
            *target = Detail::Text(body, field, 1024, true, label);
            if (!Detail::ObjectPath(*target))
                throw std::runtime_error(label + ": " + field + " must be a valid Unreal object path");
        }
        if (body.contains("GameplayEffect") || body.contains("GameplayEffectData")) {
            const char* k = body.contains("GameplayEffect") ? "GameplayEffect" : "GameplayEffectData";
            prayer.GameplayEffect = Detail::Text(body, k, 1024, true, label);
            if (!Detail::ObjectPath(prayer.GameplayEffect))
                throw std::runtime_error(label + ": " + k + " must be a valid Unreal object or class path");
        }
        if (body.contains("Order") || body.contains("PrayerBookOrderNumber")) {
            const char* k = body.contains("Order") ? "Order" : "PrayerBookOrderNumber";
            prayer.Order = Detail::Integer(body[k], 0, 10000, label + "." + k);
        }
        if (body.contains("PointsCost") || body.contains("PrayerPointsCost")) {
            const char* k = body.contains("PointsCost") ? "PointsCost" : "PrayerPointsCost";
            prayer.PointsCost = Detail::Integer(body[k], 0, 100, label + "." + k);
        }
        if (body.contains("AssociatedGod")) {
            if (body["AssociatedGod"].is_null()) {
                prayer.AssociatedGod = std::string{};
            } else if (body["AssociatedGod"].is_string()) {
                const auto v = body["AssociatedGod"].get<std::string>();
                if (!v.empty() && !Detail::ObjectPath(v))
                    throw std::runtime_error(label + ": AssociatedGod must be empty or a GodDataAsset object path");
                prayer.AssociatedGod = v;
            } else {
                throw std::runtime_error(label + ": AssociatedGod must be a string or null");
            }
        }
        if (body.contains("OwningPerk") && body.contains("Unlock"))
            throw std::runtime_error(label + ": specify either OwningPerk or Unlock, not both");
        if (body.contains("OwningPerk")) {
            prayer.OwningPerk = Detail::Text(body, "OwningPerk", 1024, true, label);
            if (!Detail::ObjectPath(prayer.OwningPerk))
                throw std::runtime_error(label + ": OwningPerk must be a SkillPerkData object path");
        }
        if (body.contains("Unlock")) {
            prayer.Unlock = Detail::ParseUnlock(body["Unlock"], owner, id, prayer.Name, prayer.Icon, label);
        }
        if (body.contains("PersistenceID")) {
            prayer.PersistenceID = Detail::Text(body, "PersistenceID", 128, true, label);
            if (!Detail::Identity(prayer.PersistenceID)) throw std::runtime_error(label + ": PersistenceID must not contain spaces");
        } else {
            prayer.PersistenceID = DragonWilds::DialogueSave::PersistenceIdForSeed("Prayers/" + owner + "/" + id);
        }
        if (body.contains("InternalName")) {
            prayer.InternalName = Detail::Text(body, "InternalName", 128, true, label);
            if (!Detail::Identity(prayer.InternalName)) throw std::runtime_error(label + ": InternalName must not contain spaces");
        } else {
            prayer.InternalName = "prayer_" + owner + "_" + id;
            for (auto& c : prayer.InternalName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        result.push_back(std::move(prayer));
    }
    return result;
}

inline std::vector<PrayerPatch> ParsePrayerPatches(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateRoot(document);
    std::vector<PrayerPatch> result;
    if (!document.contains("Prayers")) return result;
    const auto& prayers = document["Prayers"];
    if (!prayers.is_object() || prayers.empty() || prayers.size() > MaxPrayerPatchesPerDocument)
        throw std::runtime_error("\"Prayers\" must be an object of 1 to 64 PrayerDataAsset paths");
    std::set<std::string> seen;
    for (const auto& [path, body] : prayers.items()) {
        if (!Detail::ObjectPath(path)) throw std::runtime_error("Prayer patch '" + path + "' must be a full PrayerDataAsset object path");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second)
            throw std::runtime_error("Duplicate Prayer patch path: " + path);
        const auto label = "Prayer '" + path + "'";
        if (!body.is_object() || body.empty()) throw std::runtime_error(label + " must map to a non-empty object");
        Detail::Keys(body, {
            "Name", "Description", "EffectsDescription", "EffectsDescriptionFormatArguments",
            "Icon", "LockedIcon", "ActivationSound", "EquipUISound",
            "Order", "PrayerBookOrderNumber", "PointsCost", "PrayerPointsCost",
            "ActivatePrayerAbility", "GameplayEffect", "GameplayEffectData",
            "AssociatedGod", "OwningPerk"
        }, label);
        PrayerPatch patch{owner, source, path};
        if (body.contains("Name")) patch.Name = Detail::Text(body, "Name", 64, true, label);
        if (body.contains("Description")) patch.Description = Detail::Text(body, "Description", 1024, true, label);
        if (body.contains("EffectsDescription")) patch.EffectsDescription = Detail::Text(body, "EffectsDescription", 1024, true, label);
        if (body.contains("EffectsDescriptionFormatArguments"))
            patch.EffectsFormatArgs = Detail::ParseFormatArgs(body["EffectsDescriptionFormatArguments"], label);
        for (auto [field, target] : {
            std::pair{"Icon", &patch.Icon},
            std::pair{"LockedIcon", &patch.LockedIcon},
            std::pair{"ActivationSound", &patch.ActivationSound},
            std::pair{"EquipUISound", &patch.EquipUISound},
            std::pair{"ActivatePrayerAbility", &patch.ActivatePrayerAbility},
            std::pair{"OwningPerk", &patch.OwningPerk}
        }) {
            if (!body.contains(field)) continue;
            auto v = Detail::Text(body, field, 1024, true, label);
            if (!Detail::ObjectPath(v)) throw std::runtime_error(label + ": " + field + " must be a valid Unreal object path");
            *target = std::move(v);
        }
        if (body.contains("GameplayEffect") || body.contains("GameplayEffectData")) {
            const char* k = body.contains("GameplayEffect") ? "GameplayEffect" : "GameplayEffectData";
            auto v = Detail::Text(body, k, 1024, true, label);
            if (!Detail::ObjectPath(v)) throw std::runtime_error(label + ": " + k + " must be a valid Unreal object or class path");
            patch.GameplayEffect = std::move(v);
        }
        if (body.contains("Order") || body.contains("PrayerBookOrderNumber")) {
            const char* k = body.contains("Order") ? "Order" : "PrayerBookOrderNumber";
            patch.Order = Detail::Integer(body[k], 0, 10000, label + "." + k);
        }
        if (body.contains("PointsCost") || body.contains("PrayerPointsCost")) {
            const char* k = body.contains("PointsCost") ? "PointsCost" : "PrayerPointsCost";
            patch.PointsCost = Detail::Integer(body[k], 0, 100, label + "." + k);
        }
        if (body.contains("AssociatedGod")) {
            if (body["AssociatedGod"].is_null()) {
                patch.AssociatedGod = std::string{};
            } else if (body["AssociatedGod"].is_string()) {
                const auto v = body["AssociatedGod"].get<std::string>();
                if (!v.empty() && !Detail::ObjectPath(v))
                    throw std::runtime_error(label + ": AssociatedGod must be empty or a GodDataAsset object path");
                patch.AssociatedGod = v;
            } else {
                throw std::runtime_error(label + ": AssociatedGod must be a string or null");
            }
        }
        result.push_back(std::move(patch));
    }
    return result;
}

// Process-wide registries populated by DragonWildsPrayerLoader before DragonWildsDataRegistrar runs.
template<typename T>
class RegistryStore {
public:
    static RegistryStore& Get() { static RegistryStore store; return store; }
    void Clear() { std::lock_guard lock(m_mutex); m_items.clear(); }
    void Add(std::vector<T> items) {
        std::lock_guard lock(m_mutex);
        for (auto& item : items) m_items.push_back(std::move(item));
    }
    std::vector<T> Snapshot() const { std::lock_guard lock(m_mutex); return m_items; }
private:
    mutable std::mutex m_mutex;
    std::vector<T> m_items;
};

using NewGodRegistry = RegistryStore<NewGod>;
using GodPatchRegistry = RegistryStore<GodPatch>;
using NewPrayerRegistry = RegistryStore<NewPrayer>;
using PrayerPatchRegistry = RegistryStore<PrayerPatch>;

inline void ClearAllRegistries() {
    NewGodRegistry::Get().Clear();
    GodPatchRegistry::Get().Clear();
    NewPrayerRegistry::Get().Clear();
    PrayerPatchRegistry::Get().Clear();
}

} // namespace PS::PrayerDefinitions
