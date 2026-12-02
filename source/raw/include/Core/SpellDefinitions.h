#pragma once
// Declarations read by the `spells` loader from mods/<Mod>/spells/*.json(c).
// Pure validation and process-wide registries; no engine calls, so contract tests can cover it.
//
// {
//   "NewSpells": {
//     "ArcaneRush": {
//       "Name": "Arcane Rush",
//       "Template": "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep",
//       "Cooldown": 12.0,
//       "CastType": "Instant",
//       "RuneCost": [{ "Item": "/Game/.../ITEM_Rune_Air.ITEM_Rune_Air", "Count": 2 }],
//       "StaminaCost": 10.0,
//       "Duration": 8.0,
//       "Effects": [{ "Effect": "/MyMod/GE/GE_Haste.GE_Haste_C", "Target": "SpellOwner" }],
//       "Unlock": { "Skill": "/Game/.../SKILL_Magic.SKILL_Magic", "Level": 10 }
//     }
//   },
//   "UtilitySpells": {
//     "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep": {
//       "Cooldown": 5.0,
//       "RuneCost": []
//     }
//   },
//   "Combinations": [
//     { "Spell1": "...", "Spell2": "...", "CombinationSpell": "...", "TransformType": "Midpoint" }
//   ],
//   "DetectionFX": {
//     "Detection.MyResource": { "Color": [0.2, 0.9, 1.0, 1.0], "DepthStencilValue": 2 }
//   },
//   "RequirementText": {
//     "UtilityMagic.SpecialRequirement.Custom": "Requires a custom focus."
//   }
// }
#include "Core/CookedPakRegistryManifest.h"
#include "Core/SkillDefinitions.h"
#include "Core/VideoReference.h"
#include "Loader/DialogueSaveIdentity.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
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

namespace PS::SpellDefinitions {

inline constexpr std::size_t MaxNewSpellsPerDocument = 64;
inline constexpr std::size_t MaxUtilitySpellPatchesPerDocument = 64;
inline constexpr std::size_t MaxCombinationsPerDocument = 64;
inline constexpr std::size_t MaxDetectionFXPerDocument = 64;
inline constexpr std::size_t MaxRequirementTextsPerDocument = 64;
inline constexpr std::size_t MaxRuneCostEntries = 8;
inline constexpr std::size_t MaxEffectsPerSpell = 8;
inline constexpr std::size_t MaxTagsPerField = 16;

inline constexpr const char* NewSpellRoot = "/Game/RuneSchema/";
inline constexpr const char* DefaultNewSpellTemplate =
    "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep";
inline constexpr const char* DefaultSpellCombinationsAsset =
    "/Game/Gameplay/UtilityMagic/USC_UtilitySpellCombinations.USC_UtilitySpellCombinations";
inline constexpr const char* DefaultSpecialRequirementTextMapAsset =
    "/Game/Gameplay/Character/Data/DA_UtilityMagic_SpecialRequirementsTagToText.DA_UtilityMagic_SpecialRequirementsTagToText";

struct RuneCostEntry {
    std::string Item;
    int Count = 1;
};

struct EffectModule {
    std::string Effect;                    // DominionGameplayEffectData class path (..._C)
    int Target = 2;                        // EGameplayEffectSpellTarget: 0=OverlappedTargets, 1=CollisionTarget, 2=SpellOwner, 3=SpellTargetActors
    int StateTrigger = 0;                  // ESpellStateTrigger: 0=Immediate, 1=FinishedCasting, 2=StartedExpiring, 3=Expired
    bool IgnoreOwner = false;
    bool RemoveOnShutdown = false;
    bool RemoveSameBeforeApply = false;
};

struct SpawnActorModule {
    std::string ActorClass;                // Actor class path (..._C)
    bool Attach = false;
    bool UseTargetTransform = true;
    double Lifespan = 0;                   // >0 uses SpellModule_SpawnActorAsync
};

struct SpawnVFXModule {
    std::string ActorClass;                // Actor class path (..._C)
    bool BlockExpiration = false;
};

struct CastXPEventSpec {
    std::string DataTable;
    std::string RowName;
};

struct SpellUnlockSpec {
    std::string Skill;                     // SkillData object path (vanilla, cooked, or NewSkills)
    int Level = 1;
    std::string PerkName;                  // Defaults to spell Name
    std::string Description;
    std::string Icon;                      // Defaults to spell Icon or SkillDefinitions::DefaultPerkIcon
    std::optional<PS::VideoReference::Spec> Video;
    std::string PerkPath;                  // /Game/RuneSchema/<Owner>/Spells/PERK_Spell_<Id>.PERK_Spell_<Id>
    std::string PerkPersistenceID;
    std::string PerkInternalName;
};

struct NewSpell {
    std::string Owner, Source, Id, Path;
    std::string PersistenceID, InternalName;
    std::string Template = DefaultNewSpellTemplate;
    std::string Name;
    std::string SpecialRequirementsText;
    std::string Icon, TagIcon;
    std::optional<double> Cooldown;
    std::optional<int> CastType;           // EUtilitySpellCastType (0..3)
    std::optional<bool> NeedsUnlocking;
    std::optional<bool> AllowWhileFalling;
    std::optional<bool> BlockInventoryDuringCast;
    std::optional<bool> ContinuouslyCast;
    std::optional<bool> CenterOnCaster;
    std::optional<bool> AlwaysPlaceOnSurface;
    std::optional<bool> RotateVisualizationWithAim;
    std::string PlacementActorClass;
    std::optional<int> PlacementAdjustment; // EUtilitySpellPlacementAdjustmentType (0..3)
    std::optional<double> MaxPlacementDistance;
    std::optional<double> DistanceAboveGround;
    std::vector<std::string> BlockingTags;
    std::vector<std::string> NotifyFailedSpecialRequirements;
    std::string OwningPerk;
    std::optional<SpellUnlockSpec> Unlock;

    // Module configuration:
    // If ReplaceModules is true OR any behavior module (Effects, UtilitySpellClass, BlueprintGraphClass,
    // SpawnActor, SpawnVFX) is declared, the spell's Modules container is rebuilt cleanly.
    // Otherwise, cost/duration/cast-XP overrides patch or append to the cloned template's modules.
    bool ReplaceModules = false;
    std::optional<std::vector<RuneCostEntry>> RuneCost;
    std::optional<double> StaminaCost;
    std::optional<double> Duration;
    std::optional<CastXPEventSpec> CastXPEvent;
    std::vector<EffectModule> Effects;
    std::string UtilitySpellClass;
    std::string BlueprintGraphClass;
    std::optional<SpawnActorModule> SpawnActor;
    std::optional<SpawnVFXModule> SpawnVFX;

    bool RebuildsModules() const {
        return ReplaceModules || !Effects.empty() || !UtilitySpellClass.empty()
            || !BlueprintGraphClass.empty() || SpawnActor.has_value() || SpawnVFX.has_value();
    }
};

struct UtilitySpellPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> Name;
    std::optional<std::string> SpecialRequirementsText;
    std::optional<std::string> Icon, TagIcon;
    std::optional<double> Cooldown;
    std::optional<bool> NeedsUnlocking;
    std::optional<bool> AllowWhileFalling;
    std::optional<bool> BlockInventoryDuringCast;
    std::optional<std::string> OwningPerk;
    std::optional<std::vector<RuneCostEntry>> RuneCost;
    std::optional<double> StaminaCost;
    std::optional<double> Duration;
};

struct SpellCombination {
    std::string Owner, Source;
    std::string Spell1, Spell2, CombinationSpell;
    int TransformType = 0; // ESpellCombinationTransformType: 0=ExistingSpell, 1=NewSpell, 2=Midpoint, 3=TypeOfSpell1, 4=TypeOfSpell2
};

struct DetectionFXEntry {
    std::string Owner, Source, Tag;
    std::array<double, 4> Color{1.0, 1.0, 1.0, 1.0};
    int DepthStencilValue = 1;
};

struct RequirementTextEntry {
    std::string Owner, Source, Tag, Text;
};

inline std::string NewSpellPath(const std::string& owner, const std::string& id) {
    const auto object = "USD_" + id;
    return std::string(NewSpellRoot) + owner + "/Spells/" + object + "." + object;
}

inline std::string NewSpellPerkPath(const std::string& owner, const std::string& id) {
    const auto object = "PERK_Spell_" + id;
    return std::string(NewSpellRoot) + owner + "/Spells/" + object + "." + object;
}

inline bool IsNewSpellPath(const std::string& path) {
    const auto folded = CookedPakRegistryManifest::Detail::Fold(path);
    return folded.starts_with(CookedPakRegistryManifest::Detail::Fold(NewSpellRoot))
        && folded.find("/spells/") != std::string::npos;
}

inline std::string NewSpellPersistenceId(const std::string& owner, const std::string& id) {
    return DragonWilds::DialogueSave::PersistenceIdForSeed("Spells/" + owner + "/" + id);
}

inline std::string NewSpellPerkPersistenceId(const std::string& owner, const std::string& id) {
    return DragonWilds::DialogueSave::PersistenceIdForSeed("Spells/" + owner + "/" + id + "/Perk");
}

namespace Detail {

inline bool GameplayTag(const std::string& value) {
    if (value.empty() || value.size() > 160 || value.front() == '.' || value.back() == '.' || value.find("..") != std::string::npos)
        return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

inline bool ClassPath(const std::string& value) {
    return SkillDefinitions::Detail::ObjectPath(value)
        && (value.starts_with("/Script/") || value.ends_with("_C"));
}

inline double Number(const nlohmann::json& value, double low, double high, const std::string& what) {
    if (!value.is_number() || !std::isfinite(value.get<double>()))
        throw std::runtime_error(what + " must be a finite number");
    const double number = value.get<double>();
    if (number < low || number > high)
        throw std::runtime_error(what + " must be between " + std::to_string(low) + " and " + std::to_string(high));
    return number;
}

inline bool Boolean(const nlohmann::json& value, const std::string& what) {
    if (!value.is_boolean()) throw std::runtime_error(what + " must be true or false");
    return value.get<bool>();
}

inline int ParseEnumString(const nlohmann::json& value,
                           std::initializer_list<std::pair<const char*, int>> table,
                           const std::string& what) {
    if (!value.is_string()) throw std::runtime_error(what + " must be a string");
    const auto text = value.get<std::string>();
    for (const auto& [name, code] : table) if (text == name) return code;
    std::string allowed;
    for (const auto& [name, code] : table) {
        if (!allowed.empty()) allowed += ", ";
        allowed += name;
    }
    throw std::runtime_error(what + " must be one of: " + allowed);
}

inline std::vector<RuneCostEntry> ParseRuneCost(const nlohmann::json& array, const std::string& label) {
    if (!array.is_array() || array.size() > MaxRuneCostEntries)
        throw std::runtime_error(label + ": RuneCost must be an array of at most 8 entries");
    std::vector<RuneCostEntry> result;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < array.size(); ++i) {
        const auto where = label + " RuneCost[" + std::to_string(i) + "]";
        const auto& entry = array[i];
        if (!entry.is_object()) throw std::runtime_error(where + " must be an object");
        SkillDefinitions::Detail::Keys(entry, {"Item", "Count"}, where);
        if (!entry.contains("Item") || !entry["Item"].is_string()
            || !SkillDefinitions::Detail::ObjectPath(entry["Item"].get<std::string>()))
            throw std::runtime_error(where + ": Item must be an ItemData object path (/Mount/Path/Asset.Asset)");
        const auto item = entry["Item"].get<std::string>();
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(item)).second)
            throw std::runtime_error(where + ": duplicate Item '" + item + "'");
        const int count = entry.contains("Count")
            ? SkillDefinitions::Detail::Integer(entry["Count"], 1, 9999, where + ": Count")
            : 1;
        result.push_back({item, count});
    }
    return result;
}

inline std::vector<std::string> ParseTagList(const nlohmann::json& array, const std::string& what) {
    if (!array.is_array() || array.size() > MaxTagsPerField)
        throw std::runtime_error(what + " must be an array of at most 16 gameplay tags");
    std::vector<std::string> result;
    std::set<std::string> seen;
    for (const auto& entry : array) {
        if (!entry.is_string() || !GameplayTag(entry.get<std::string>()))
            throw std::runtime_error(what + " entries must be valid GameplayTag names (e.g. Spell.Blocked)");
        const auto tag = entry.get<std::string>();
        if (seen.insert(CookedPakRegistryManifest::Detail::Fold(tag)).second) result.push_back(tag);
    }
    return result;
}

inline void ValidateTopLevel(const nlohmann::json& document) {
    if (!document.is_object()) throw std::runtime_error("A spells document must be a JSON object");
    SkillDefinitions::Detail::Keys(document, {"NewSpells", "UtilitySpells", "Combinations", "DetectionFX", "RequirementText"}, "Spells document");
    if (!document.contains("NewSpells") && !document.contains("UtilitySpells")
        && !document.contains("Combinations") && !document.contains("DetectionFX")
        && !document.contains("RequirementText"))
        throw std::runtime_error("A spells document must contain at least one of NewSpells, UtilitySpells, Combinations, DetectionFX, or RequirementText");
}

} // namespace Detail

inline std::vector<NewSpell> ParseNewSpells(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateTopLevel(document);
    std::vector<NewSpell> result;
    if (!document.contains("NewSpells")) return result;
    const auto& spells = document["NewSpells"];
    if (!spells.is_object() || spells.empty() || spells.size() > MaxNewSpellsPerDocument)
        throw std::runtime_error("\"NewSpells\" must be an object of 1 to 64 spells keyed by a short spell name");
    if (!SkillDefinitions::Detail::Token(owner, 64) || owner.find('-') != std::string::npos)
        throw std::runtime_error("NewSpells need a mod folder name of letters, digits and '_' (it becomes part of the spell's path)");
    std::set<std::string> seen;
    for (const auto& [id, body] : spells.items()) {
        const auto label = "New spell '" + id + "'";
        if (!SkillDefinitions::Detail::Token(id, 48) || id.find('-') != std::string::npos)
            throw std::runtime_error(label + ": the name must be 1-48 letters, digits or '_'");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(id)).second)
            throw std::runtime_error("Duplicate new spell: " + id);
        if (!body.is_object()) throw std::runtime_error(label + " must map to an object");
        SkillDefinitions::Detail::Keys(body, {
            "Name", "SpecialRequirementsText", "Template", "PersistenceID", "InternalName",
            "Icon", "TagIcon", "Cooldown", "CastType", "NeedsUnlocking", "AllowWhileFalling",
            "BlockInventoryDuringCast", "ContinuouslyCast", "CenterOnCaster", "AlwaysPlaceOnSurface",
            "RotateVisualizationWithAim", "PlacementActorClass", "PlacementAdjustment",
            "MaxPlacementDistance", "DistanceAboveGround", "BlockingTags",
            "NotifyFailedSpecialRequirements", "OwningPerk", "Unlock",
            "ReplaceModules", "RuneCost", "StaminaCost", "Duration", "CastXPEvent",
            "Effects", "UtilitySpellClass", "BlueprintGraphClass", "SpawnActor", "SpawnVFX"
        }, label);
        NewSpell spell;
        spell.Owner = owner;
        spell.Source = source;
        spell.Id = id;
        spell.Path = NewSpellPath(owner, id);
        const auto text = [&](const char* field, std::size_t limit, bool required) {
            if (!body.contains(field)) {
                if (required) throw std::runtime_error(label + ": " + field + " is required");
                return std::string{};
            }
            if (!body[field].is_string() || body[field].get<std::string>().empty() || body[field].get<std::string>().size() > limit)
                throw std::runtime_error(label + ": " + field + " must be text of 1 to " + std::to_string(limit) + " characters");
            return body[field].get<std::string>();
        };
        spell.Name = text("Name", 64, true);
        spell.SpecialRequirementsText = text("SpecialRequirementsText", 256, false);
        spell.Template = body.contains("Template") ? text("Template", 1024, false) : DefaultNewSpellTemplate;
        if (!SkillDefinitions::Detail::ObjectPath(spell.Template) || IsNewSpellPath(spell.Template))
            throw std::runtime_error(label + ": Template must be a cooked UtilitySpellData object path (/Mount/Path/Asset.Asset)");
        if (body.contains("PersistenceID")) {
            if (!body["PersistenceID"].is_string() || !SkillDefinitions::Detail::Identity(body["PersistenceID"].get<std::string>()))
                throw std::runtime_error(label + ": PersistenceID must be a non-empty string without spaces");
            spell.PersistenceID = body["PersistenceID"].get<std::string>();
        } else {
            spell.PersistenceID = NewSpellPersistenceId(owner, id);
        }
        if (body.contains("InternalName")) {
            if (!body["InternalName"].is_string() || !SkillDefinitions::Detail::Identity(body["InternalName"].get<std::string>()))
                throw std::runtime_error(label + ": InternalName must be a non-empty string without spaces");
            spell.InternalName = body["InternalName"].get<std::string>();
        } else {
            std::string name = "spell_" + owner + "_" + id;
            for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            spell.InternalName = std::move(name);
        }
        if (body.contains("Icon")) {
            spell.Icon = text("Icon", 1024, false);
            if (!SkillDefinitions::Detail::ObjectPath(spell.Icon))
                throw std::runtime_error(label + ": Icon must be a cooked texture object path");
        }
        if (body.contains("TagIcon")) {
            spell.TagIcon = text("TagIcon", 1024, false);
            if (!SkillDefinitions::Detail::ObjectPath(spell.TagIcon))
                throw std::runtime_error(label + ": TagIcon must be a cooked texture object path");
        }
        if (body.contains("Cooldown")) spell.Cooldown = Detail::Number(body["Cooldown"], 0.0, 3600.0, label + ": Cooldown");
        if (body.contains("CastType")) {
            spell.CastType = Detail::ParseEnumString(body["CastType"], {
                {"Instant", 0}, {"Placed", 1}, {"Aimed", 2}, {"AllowMovementThenCastInstant", 3}
            }, label + ": CastType");
        }
        if (body.contains("NeedsUnlocking")) spell.NeedsUnlocking = Detail::Boolean(body["NeedsUnlocking"], label + ": NeedsUnlocking");
        if (body.contains("AllowWhileFalling")) spell.AllowWhileFalling = Detail::Boolean(body["AllowWhileFalling"], label + ": AllowWhileFalling");
        if (body.contains("BlockInventoryDuringCast")) spell.BlockInventoryDuringCast = Detail::Boolean(body["BlockInventoryDuringCast"], label + ": BlockInventoryDuringCast");
        if (body.contains("ContinuouslyCast")) spell.ContinuouslyCast = Detail::Boolean(body["ContinuouslyCast"], label + ": ContinuouslyCast");
        if (body.contains("CenterOnCaster")) spell.CenterOnCaster = Detail::Boolean(body["CenterOnCaster"], label + ": CenterOnCaster");
        if (body.contains("AlwaysPlaceOnSurface")) spell.AlwaysPlaceOnSurface = Detail::Boolean(body["AlwaysPlaceOnSurface"], label + ": AlwaysPlaceOnSurface");
        if (body.contains("RotateVisualizationWithAim")) spell.RotateVisualizationWithAim = Detail::Boolean(body["RotateVisualizationWithAim"], label + ": RotateVisualizationWithAim");
        if (body.contains("PlacementActorClass")) {
            spell.PlacementActorClass = text("PlacementActorClass", 1024, false);
            if (!Detail::ClassPath(spell.PlacementActorClass))
                throw std::runtime_error(label + ": PlacementActorClass must be a class path (/Script/... or ..._C)");
        }
        if (body.contains("PlacementAdjustment")) {
            spell.PlacementAdjustment = Detail::ParseEnumString(body["PlacementAdjustment"], {
                {"None", 0}, {"Distance", 1}, {"Rotation", 2}, {"Scale", 3}
            }, label + ": PlacementAdjustment");
        }
        if (body.contains("MaxPlacementDistance")) spell.MaxPlacementDistance = Detail::Number(body["MaxPlacementDistance"], 0.0, 50000.0, label + ": MaxPlacementDistance");
        if (body.contains("DistanceAboveGround")) spell.DistanceAboveGround = Detail::Number(body["DistanceAboveGround"], -1000.0, 10000.0, label + ": DistanceAboveGround");
        if (body.contains("BlockingTags")) spell.BlockingTags = Detail::ParseTagList(body["BlockingTags"], label + ": BlockingTags");
        if (body.contains("NotifyFailedSpecialRequirements"))
            spell.NotifyFailedSpecialRequirements = Detail::ParseTagList(body["NotifyFailedSpecialRequirements"], label + ": NotifyFailedSpecialRequirements");
        if (body.contains("OwningPerk") && body.contains("Unlock"))
            throw std::runtime_error(label + ": OwningPerk and Unlock cannot both be set on the same spell");
        if (body.contains("OwningPerk")) {
            spell.OwningPerk = text("OwningPerk", 1024, false);
            if (!SkillDefinitions::Detail::ObjectPath(spell.OwningPerk))
                throw std::runtime_error(label + ": OwningPerk must be a SkillPerkData object path");
        }
        if (body.contains("Unlock")) {
            const auto& u = body["Unlock"];
            const auto where = label + " Unlock";
            if (!u.is_object()) throw std::runtime_error(where + " must be an object");
            SkillDefinitions::Detail::Keys(u, {"Skill", "Level", "PerkName", "Description", "Icon", "Video"}, where);
            SpellUnlockSpec unlock;
            if (!u.contains("Skill") || !u["Skill"].is_string() || !SkillDefinitions::Detail::ObjectPath(u["Skill"].get<std::string>()))
                throw std::runtime_error(where + ": Skill must be a SkillData object path");
            unlock.Skill = u["Skill"].get<std::string>();
            if (!u.contains("Level")) throw std::runtime_error(where + ": Level is required");
            unlock.Level = SkillDefinitions::Detail::Integer(u["Level"], 1, SkillDefinitions::MaxLevelLimit, where + ": Level");
            unlock.PerkName = u.contains("PerkName") ? [&]() {
                if (!u["PerkName"].is_string() || u["PerkName"].get<std::string>().empty() || u["PerkName"].get<std::string>().size() > 64)
                    throw std::runtime_error(where + ": PerkName must be 1 to 64 characters");
                return u["PerkName"].get<std::string>();
            }() : spell.Name;
            if (u.contains("Description")) {
                if (!u["Description"].is_string() || u["Description"].get<std::string>().empty() || u["Description"].get<std::string>().size() > 1024)
                    throw std::runtime_error(where + ": Description must be 1 to 1024 characters");
                unlock.Description = u["Description"].get<std::string>();
            }
            if (u.contains("Icon")) {
                if (!u["Icon"].is_string() || !SkillDefinitions::Detail::ObjectPath(u["Icon"].get<std::string>()))
                    throw std::runtime_error(where + ": Icon must be a cooked texture object path");
                unlock.Icon = u["Icon"].get<std::string>();
            } else {
                unlock.Icon = !spell.Icon.empty() ? spell.Icon : SkillDefinitions::DefaultPerkIcon;
            }
            if (u.contains("Video"))
                unlock.Video = PS::VideoReference::Parse(u["Video"], true, PS::VideoReference::SoundMode::None, {}, {}, where);
            unlock.PerkPath = NewSpellPerkPath(owner, id);
            unlock.PerkPersistenceID = NewSpellPerkPersistenceId(owner, id);
            unlock.PerkInternalName = "perk_" + spell.InternalName;
            spell.Unlock = std::move(unlock);
            if (!spell.NeedsUnlocking.has_value()) spell.NeedsUnlocking = true;
        }
        if (body.contains("ReplaceModules")) spell.ReplaceModules = Detail::Boolean(body["ReplaceModules"], label + ": ReplaceModules");
        if (body.contains("RuneCost")) spell.RuneCost = Detail::ParseRuneCost(body["RuneCost"], label);
        if (body.contains("StaminaCost")) spell.StaminaCost = Detail::Number(body["StaminaCost"], 0.0, 10000.0, label + ": StaminaCost");
        if (body.contains("Duration")) spell.Duration = Detail::Number(body["Duration"], 0.05, 3600.0, label + ": Duration");
        if (body.contains("CastXPEvent")) {
            const auto& ev = body["CastXPEvent"];
            const auto where = label + " CastXPEvent";
            if (!ev.is_object()) throw std::runtime_error(where + " must be an object");
            SkillDefinitions::Detail::Keys(ev, {"DataTable", "RowName"}, where);
            if (!ev.contains("DataTable") || !ev["DataTable"].is_string()
                || !SkillDefinitions::Detail::ObjectPath(ev["DataTable"].get<std::string>()))
                throw std::runtime_error(where + ": DataTable must be a DataTable object path");
            if (!ev.contains("RowName") || !ev["RowName"].is_string()
                || !SkillDefinitions::Detail::Identity(ev["RowName"].get<std::string>()))
                throw std::runtime_error(where + ": RowName must be 1 to 128 visible characters");
            spell.CastXPEvent = CastXPEventSpec{ev["DataTable"].get<std::string>(), ev["RowName"].get<std::string>()};
        }
        if (body.contains("Effects")) {
            const auto& effects = body["Effects"];
            if (!effects.is_array() || effects.empty() || effects.size() > MaxEffectsPerSpell)
                throw std::runtime_error(label + ": Effects must be an array of 1 to 8 entries");
            for (std::size_t i = 0; i < effects.size(); ++i) {
                const auto where = label + " Effects[" + std::to_string(i) + "]";
                const auto& entry = effects[i];
                EffectModule mod;
                if (entry.is_string()) {
                    mod.Effect = entry.get<std::string>();
                    if (!Detail::ClassPath(mod.Effect))
                        throw std::runtime_error(where + ": Effect must be a DominionGameplayEffectData class path (..._C)");
                } else if (entry.is_object()) {
                    SkillDefinitions::Detail::Keys(entry, {"Effect", "Target", "Trigger", "IgnoreOwner", "RemoveOnShutdown", "RemoveSameBeforeApply"}, where);
                    if (!entry.contains("Effect") || !entry["Effect"].is_string() || !Detail::ClassPath(entry["Effect"].get<std::string>()))
                        throw std::runtime_error(where + ": Effect must be a DominionGameplayEffectData class path (..._C)");
                    mod.Effect = entry["Effect"].get<std::string>();
                    if (entry.contains("Target")) {
                        mod.Target = Detail::ParseEnumString(entry["Target"], {
                            {"OverlappedTargets", 0}, {"CollisionTarget", 1}, {"SpellOwner", 2}, {"SpellTargetActors", 3}
                        }, where + ": Target");
                    }
                    if (entry.contains("Trigger")) {
                        mod.StateTrigger = Detail::ParseEnumString(entry["Trigger"], {
                            {"Immediate", 0}, {"FinishedCasting", 1}, {"StartedExpiring", 2}, {"Expired", 3}
                        }, where + ": Trigger");
                    }
                    if (entry.contains("IgnoreOwner")) mod.IgnoreOwner = Detail::Boolean(entry["IgnoreOwner"], where + ": IgnoreOwner");
                    if (entry.contains("RemoveOnShutdown")) mod.RemoveOnShutdown = Detail::Boolean(entry["RemoveOnShutdown"], where + ": RemoveOnShutdown");
                    if (entry.contains("RemoveSameBeforeApply")) mod.RemoveSameBeforeApply = Detail::Boolean(entry["RemoveSameBeforeApply"], where + ": RemoveSameBeforeApply");
                } else {
                    throw std::runtime_error(where + " must be a gameplay effect class path or object");
                }
                spell.Effects.push_back(std::move(mod));
            }
        }
        if (body.contains("UtilitySpellClass")) {
            spell.UtilitySpellClass = text("UtilitySpellClass", 1024, false);
            if (!Detail::ClassPath(spell.UtilitySpellClass))
                throw std::runtime_error(label + ": UtilitySpellClass must be a class path (/Script/... or ..._C)");
        }
        if (body.contains("BlueprintGraphClass")) {
            spell.BlueprintGraphClass = text("BlueprintGraphClass", 1024, false);
            if (!Detail::ClassPath(spell.BlueprintGraphClass))
                throw std::runtime_error(label + ": BlueprintGraphClass must be a class path (/Script/... or ..._C)");
        }
        if (body.contains("SpawnActor")) {
            const auto& sa = body["SpawnActor"];
            const auto where = label + " SpawnActor";
            if (!sa.is_object()) throw std::runtime_error(where + " must be an object");
            SkillDefinitions::Detail::Keys(sa, {"ActorClass", "Attach", "UseTargetTransform", "Lifespan"}, where);
            SpawnActorModule mod;
            if (!sa.contains("ActorClass") || !sa["ActorClass"].is_string() || !Detail::ClassPath(sa["ActorClass"].get<std::string>()))
                throw std::runtime_error(where + ": ActorClass must be an Actor class path (/Script/... or ..._C)");
            mod.ActorClass = sa["ActorClass"].get<std::string>();
            if (sa.contains("Attach")) mod.Attach = Detail::Boolean(sa["Attach"], where + ": Attach");
            if (sa.contains("UseTargetTransform")) mod.UseTargetTransform = Detail::Boolean(sa["UseTargetTransform"], where + ": UseTargetTransform");
            if (sa.contains("Lifespan")) mod.Lifespan = Detail::Number(sa["Lifespan"], 0.0, 3600.0, where + ": Lifespan");
            spell.SpawnActor = std::move(mod);
        }
        if (body.contains("SpawnVFX")) {
            const auto& sv = body["SpawnVFX"];
            const auto where = label + " SpawnVFX";
            if (!sv.is_object()) throw std::runtime_error(where + " must be an object");
            SkillDefinitions::Detail::Keys(sv, {"ActorClass", "BlockExpiration"}, where);
            SpawnVFXModule mod;
            if (!sv.contains("ActorClass") || !sv["ActorClass"].is_string() || !Detail::ClassPath(sv["ActorClass"].get<std::string>()))
                throw std::runtime_error(where + ": ActorClass must be a VFX Actor class path (/Script/... or ..._C)");
            mod.ActorClass = sv["ActorClass"].get<std::string>();
            if (sv.contains("BlockExpiration")) mod.BlockExpiration = Detail::Boolean(sv["BlockExpiration"], where + ": BlockExpiration");
            spell.SpawnVFX = std::move(mod);
        }
        result.push_back(std::move(spell));
    }
    return result;
}

inline std::vector<UtilitySpellPatch> ParseUtilitySpellPatches(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateTopLevel(document);
    std::vector<UtilitySpellPatch> result;
    if (!document.contains("UtilitySpells")) return result;
    const auto& patches = document["UtilitySpells"];
    if (!patches.is_object() || patches.empty() || patches.size() > MaxUtilitySpellPatchesPerDocument)
        throw std::runtime_error("\"UtilitySpells\" must be an object of 1 to 64 UtilitySpellData patches");
    std::set<std::string> seen;
    for (const auto& [path, body] : patches.items()) {
        if (!SkillDefinitions::Detail::ObjectPath(path))
            throw std::runtime_error("UtilitySpells key '" + path + "' must be a full UtilitySpellData object path (/Mount/Path/Asset.Asset)");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second)
            throw std::runtime_error("UtilitySpells lists '" + path + "' twice");
        if (!body.is_object() || body.empty())
            throw std::runtime_error("UtilitySpells['" + path + "'] must be a non-empty object");
        const auto label = "UtilitySpell '" + path + "'";
        SkillDefinitions::Detail::Keys(body, {
            "Name", "SpecialRequirementsText", "Icon", "TagIcon", "Cooldown",
            "NeedsUnlocking", "AllowWhileFalling", "BlockInventoryDuringCast",
            "OwningPerk", "RuneCost", "StaminaCost", "Duration"
        }, label);
        UtilitySpellPatch patch{owner, source, path};
        if (body.contains("Name")) {
            if (!body["Name"].is_string() || body["Name"].get<std::string>().empty() || body["Name"].get<std::string>().size() > 64)
                throw std::runtime_error(label + ": Name must be 1 to 64 characters");
            patch.Name = body["Name"].get<std::string>();
        }
        if (body.contains("SpecialRequirementsText")) {
            if (!body["SpecialRequirementsText"].is_string() || body["SpecialRequirementsText"].get<std::string>().size() > 256)
                throw std::runtime_error(label + ": SpecialRequirementsText must be a string up to 256 characters");
            patch.SpecialRequirementsText = body["SpecialRequirementsText"].get<std::string>();
        }
        if (body.contains("Icon")) {
            if (!body["Icon"].is_string() || !SkillDefinitions::Detail::ObjectPath(body["Icon"].get<std::string>()))
                throw std::runtime_error(label + ": Icon must be a cooked texture object path");
            patch.Icon = body["Icon"].get<std::string>();
        }
        if (body.contains("TagIcon")) {
            if (!body["TagIcon"].is_string() || !SkillDefinitions::Detail::ObjectPath(body["TagIcon"].get<std::string>()))
                throw std::runtime_error(label + ": TagIcon must be a cooked texture object path");
            patch.TagIcon = body["TagIcon"].get<std::string>();
        }
        if (body.contains("Cooldown")) patch.Cooldown = Detail::Number(body["Cooldown"], 0.0, 3600.0, label + ": Cooldown");
        if (body.contains("NeedsUnlocking")) patch.NeedsUnlocking = Detail::Boolean(body["NeedsUnlocking"], label + ": NeedsUnlocking");
        if (body.contains("AllowWhileFalling")) patch.AllowWhileFalling = Detail::Boolean(body["AllowWhileFalling"], label + ": AllowWhileFalling");
        if (body.contains("BlockInventoryDuringCast")) patch.BlockInventoryDuringCast = Detail::Boolean(body["BlockInventoryDuringCast"], label + ": BlockInventoryDuringCast");
        if (body.contains("OwningPerk")) {
            if (!body["OwningPerk"].is_string() || !SkillDefinitions::Detail::ObjectPath(body["OwningPerk"].get<std::string>()))
                throw std::runtime_error(label + ": OwningPerk must be a SkillPerkData object path");
            patch.OwningPerk = body["OwningPerk"].get<std::string>();
        }
        if (body.contains("RuneCost")) patch.RuneCost = Detail::ParseRuneCost(body["RuneCost"], label);
        if (body.contains("StaminaCost")) patch.StaminaCost = Detail::Number(body["StaminaCost"], 0.0, 10000.0, label + ": StaminaCost");
        if (body.contains("Duration")) patch.Duration = Detail::Number(body["Duration"], 0.05, 3600.0, label + ": Duration");
        if (!patch.Name && !patch.SpecialRequirementsText && !patch.Icon && !patch.TagIcon
            && !patch.Cooldown && !patch.NeedsUnlocking && !patch.AllowWhileFalling
            && !patch.BlockInventoryDuringCast && !patch.OwningPerk
            && !patch.RuneCost && !patch.StaminaCost && !patch.Duration)
            throw std::runtime_error(label + " must specify at least one property to override");
        result.push_back(std::move(patch));
    }
    return result;
}

inline std::vector<SpellCombination> ParseCombinations(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateTopLevel(document);
    std::vector<SpellCombination> result;
    if (!document.contains("Combinations")) return result;
    const auto& list = document["Combinations"];
    if (!list.is_array() || list.empty() || list.size() > MaxCombinationsPerDocument)
        throw std::runtime_error("\"Combinations\" must be an array of 1 to 64 entries");
    for (std::size_t i = 0; i < list.size(); ++i) {
        const auto where = "Combinations[" + std::to_string(i) + "]";
        const auto& entry = list[i];
        if (!entry.is_object()) throw std::runtime_error(where + " must be an object");
        SkillDefinitions::Detail::Keys(entry, {"Spell1", "Spell2", "CombinationSpell", "TransformType"}, where);
        SpellCombination combo{owner, source};
        for (const auto* field : {"Spell1", "Spell2", "CombinationSpell"}) {
            if (!entry.contains(field) || !entry[field].is_string()
                || !SkillDefinitions::Detail::ObjectPath(entry[field].get<std::string>()))
                throw std::runtime_error(where + ": " + field + " must be a UtilitySpellData object path");
        }
        combo.Spell1 = entry["Spell1"].get<std::string>();
        combo.Spell2 = entry["Spell2"].get<std::string>();
        combo.CombinationSpell = entry["CombinationSpell"].get<std::string>();
        if (entry.contains("TransformType")) {
            combo.TransformType = Detail::ParseEnumString(entry["TransformType"], {
                {"ExistingSpell", 0}, {"NewSpell", 1}, {"Midpoint", 2}, {"TypeOfSpell1", 3}, {"TypeOfSpell2", 4}
            }, where + ": TransformType");
        }
        result.push_back(std::move(combo));
    }
    return result;
}

inline std::vector<DetectionFXEntry> ParseDetectionFX(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateTopLevel(document);
    std::vector<DetectionFXEntry> result;
    if (!document.contains("DetectionFX")) return result;
    const auto& map = document["DetectionFX"];
    if (!map.is_object() || map.empty() || map.size() > MaxDetectionFXPerDocument)
        throw std::runtime_error("\"DetectionFX\" must be an object of 1 to 64 GameplayTag entries");
    std::set<std::string> seen;
    for (const auto& [tag, body] : map.items()) {
        if (!Detail::GameplayTag(tag))
            throw std::runtime_error("DetectionFX key '" + tag + "' must be a valid GameplayTag");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(tag)).second)
            throw std::runtime_error("DetectionFX lists tag '" + tag + "' twice");
        const auto where = "DetectionFX['" + tag + "']";
        if (!body.is_object()) throw std::runtime_error(where + " must be an object");
        SkillDefinitions::Detail::Keys(body, {"Color", "DepthStencilValue"}, where);
        DetectionFXEntry entry{owner, source, tag};
        if (!body.contains("Color") || !body["Color"].is_array() || (body["Color"].size() != 3 && body["Color"].size() != 4))
            throw std::runtime_error(where + ": Color must be an array of 3 or 4 numbers [R, G, B] or [R, G, B, A]");
        for (std::size_t c = 0; c < body["Color"].size(); ++c)
            entry.Color[c] = Detail::Number(body["Color"][c], 0.0, 100.0, where + ": Color[" + std::to_string(c) + "]");
        if (body.contains("DepthStencilValue"))
            entry.DepthStencilValue = SkillDefinitions::Detail::Integer(body["DepthStencilValue"], 0, 255, where + ": DepthStencilValue");
        result.push_back(std::move(entry));
    }
    return result;
}

inline std::vector<RequirementTextEntry> ParseRequirementText(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateTopLevel(document);
    std::vector<RequirementTextEntry> result;
    if (!document.contains("RequirementText")) return result;
    const auto& map = document["RequirementText"];
    if (!map.is_object() || map.empty() || map.size() > MaxRequirementTextsPerDocument)
        throw std::runtime_error("\"RequirementText\" must be an object of 1 to 64 GameplayTag entries");
    std::set<std::string> seen;
    for (const auto& [tag, value] : map.items()) {
        if (!Detail::GameplayTag(tag))
            throw std::runtime_error("RequirementText key '" + tag + "' must be a valid GameplayTag");
        if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(tag)).second)
            throw std::runtime_error("RequirementText lists tag '" + tag + "' twice");
        if (!value.is_string() || value.get<std::string>().empty() || value.get<std::string>().size() > 256)
            throw std::runtime_error("RequirementText['" + tag + "'] must be text of 1 to 256 characters");
        result.push_back({owner, source, tag, value.get<std::string>()});
    }
    return result;
}

// Process-wide registries populated by DragonWildsSpellLoader before DragonWildsDataRegistrar runs.
class NewSpellRegistry {
public:
    static NewSpellRegistry& Get() { static NewSpellRegistry value; return value; }
    void Add(const std::vector<NewSpell>& spells) {
        std::lock_guard lock(m_mutex);
        std::set<std::string> paths, ids, names;
        for (const auto& existing : m_spells) {
            paths.insert(CookedPakRegistryManifest::Detail::Fold(existing.Path));
            ids.insert(existing.PersistenceID);
            names.insert(CookedPakRegistryManifest::Detail::Fold(existing.InternalName));
        }
        for (const auto& spell : spells) {
            if (!paths.insert(CookedPakRegistryManifest::Detail::Fold(spell.Path)).second)
                throw std::runtime_error("NewSpell already declared: " + spell.Path);
            if (!ids.insert(spell.PersistenceID).second)
                throw std::runtime_error("NewSpell PersistenceID already declared: " + spell.PersistenceID);
            if (!names.insert(CookedPakRegistryManifest::Detail::Fold(spell.InternalName)).second)
                throw std::runtime_error("NewSpell InternalName already declared: " + spell.InternalName);
        }
        m_spells.insert(m_spells.end(), spells.begin(), spells.end());
    }
    std::vector<NewSpell> Snapshot() const {
        std::lock_guard lock(m_mutex);
        auto copy = m_spells;
        std::sort(copy.begin(), copy.end(), [](const NewSpell& a, const NewSpell& b) {
            return std::make_pair(CookedPakRegistryManifest::Detail::Fold(a.Owner), CookedPakRegistryManifest::Detail::Fold(a.Id))
                 < std::make_pair(CookedPakRegistryManifest::Detail::Fold(b.Owner), CookedPakRegistryManifest::Detail::Fold(b.Id));
        });
        return copy;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_spells.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<NewSpell> m_spells;
};

class UtilitySpellPatchRegistry {
public:
    static UtilitySpellPatchRegistry& Get() { static UtilitySpellPatchRegistry value; return value; }
    void Add(const std::vector<UtilitySpellPatch>& patches) {
        std::lock_guard lock(m_mutex);
        m_patches.insert(m_patches.end(), patches.begin(), patches.end());
    }
    std::vector<UtilitySpellPatch> Snapshot() const { std::lock_guard lock(m_mutex); return m_patches; }
    void Clear() { std::lock_guard lock(m_mutex); m_patches.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<UtilitySpellPatch> m_patches;
};

class CombinationRegistry {
public:
    static CombinationRegistry& Get() { static CombinationRegistry value; return value; }
    void Add(const std::vector<SpellCombination>& entries) {
        std::lock_guard lock(m_mutex);
        m_entries.insert(m_entries.end(), entries.begin(), entries.end());
    }
    std::vector<SpellCombination> Snapshot() const { std::lock_guard lock(m_mutex); return m_entries; }
    void Clear() { std::lock_guard lock(m_mutex); m_entries.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<SpellCombination> m_entries;
};

class DetectionFXRegistry {
public:
    static DetectionFXRegistry& Get() { static DetectionFXRegistry value; return value; }
    void Add(const std::vector<DetectionFXEntry>& entries) {
        std::lock_guard lock(m_mutex);
        m_entries.insert(m_entries.end(), entries.begin(), entries.end());
    }
    std::vector<DetectionFXEntry> Snapshot() const { std::lock_guard lock(m_mutex); return m_entries; }
    void Clear() { std::lock_guard lock(m_mutex); m_entries.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<DetectionFXEntry> m_entries;
};

class RequirementTextRegistry {
public:
    static RequirementTextRegistry& Get() { static RequirementTextRegistry value; return value; }
    void Add(const std::vector<RequirementTextEntry>& entries) {
        std::lock_guard lock(m_mutex);
        m_entries.insert(m_entries.end(), entries.begin(), entries.end());
    }
    std::vector<RequirementTextEntry> Snapshot() const { std::lock_guard lock(m_mutex); return m_entries; }
    void Clear() { std::lock_guard lock(m_mutex); m_entries.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<RequirementTextEntry> m_entries;
};

inline void ClearAllRegistries() {
    NewSpellRegistry::Get().Clear();
    UtilitySpellPatchRegistry::Get().Clear();
    CombinationRegistry::Get().Clear();
    DetectionFXRegistry::Get().Clear();
    RequirementTextRegistry::Get().Clear();
}

} // namespace PS::SpellDefinitions
