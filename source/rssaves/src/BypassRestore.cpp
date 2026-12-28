#include "BypassRestore.h"
#include "NativeSaveJson.h"
#include "MapSaveData.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <unordered_set>

namespace saves::native {
namespace {
using Json = nlohmann::ordered_json;

bool ValidCharacter(std::string_view character) {
    return !character.empty() && character.size() <= 64 &&
           std::all_of(character.begin(), character.end(), [](unsigned char c) { return std::isalnum(c) != 0; });
}
std::string Fold(std::string_view character) {
    std::string out(character);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}
std::string Guid(const Json& document) {
    const auto meta = document.find("meta_data");
    if (meta == document.end() || !meta->is_object()) return {};
    const auto guid = meta->find("char_guid");
    return guid != meta->end() && guid->is_string() ? Fold(guid->get<std::string>()) : std::string{};
}
Json* Child(Json& parent, const char* key) {
    if (!parent.is_object()) return nullptr;
    const auto found = parent.find(key);
    return found == parent.end() ? nullptr : &*found;
}
const Json* Child(const Json& parent, const char* key) {
    if (!parent.is_object()) return nullptr;
    const auto found = parent.find(key);
    return found == parent.end() ? nullptr : &*found;
}

// Appends elements of before missing from current (compared by value). Returns how many were added.
std::size_t Union(Json& current, const Json& before) {
    if (!current.is_array() || !before.is_array()) return 0;
    std::set<std::string> seen;
    for (const auto& element : current) seen.insert(element.dump());
    std::size_t added = 0;
    for (const auto& element : before)
        if (seen.insert(element.dump()).second) { current.push_back(element); ++added; }
    return added;
}
// Arrays become unions, missing keys are copied, nested objects recurse; current scalars stay.
std::size_t MergeObject(Json& current, const Json& before) {
    if (!current.is_object() || !before.is_object()) return 0;
    std::size_t added = 0;
    for (auto it = before.begin(); it != before.end(); ++it) {
        if (it.key() == "WaypointLocation") {
            added += PS::MapSaveData::MergeWaypoint(current,before);
            continue;
        }
        auto* mine = Child(current, it.key().c_str());
        if (!mine) { current[it.key()] = it.value(); ++added; continue; }
        if (mine->is_array()) added += Union(*mine, it.value());
        else if (mine->is_object()) added += MergeObject(*mine, it.value());
    }
    return added;
}
std::size_t Variables(const Json& quest) {
    std::size_t count = 0;
    for (const char* key : {"QuestInts", "QuestBools"})
        if (const auto* list = Child(quest, key); list && list->is_array()) count += list->size();
    return count;
}
std::int64_t State(const Json& quest) {
    const auto* state = Child(quest, "QuestState");
    return state && state->is_number_integer() ? state->get<std::int64_t>() : -1;
}
// Per QuestId: the further-along entry (higher QuestState, then more recorded variables) wins.
std::size_t MergeQuests(Json& current, const Json& before) {
    if (!current.is_array() || !before.is_array()) return 0;
    std::size_t changed = 0;
    for (const auto& old : before) {
        const auto* id = Child(old, "QuestId");
        if (!id || !id->is_string()) continue;
        auto match = std::find_if(current.begin(), current.end(), [&](const Json& quest) {
            const auto* other = Child(quest, "QuestId");
            return other && *other == *id;
        });
        if (match == current.end()) { current.push_back(old); ++changed; continue; }
        if (State(old) > State(*match) || (State(old) == State(*match) && Variables(old) > Variables(*match))) {
            *match = old;
            ++changed;
        }
    }
    return changed;
}
std::size_t MergeLocations(Json& current, const Json& before) {
    if (!current.is_array() || !before.is_array()) return 0;
    std::size_t changed = 0;
    for (const auto& old : before) {
        const auto* id = Child(old, "QuestLocationId");
        if (!id) continue;
        auto match = std::find_if(current.begin(), current.end(), [&](const Json& entry) {
            const auto* other = Child(entry, "QuestLocationId");
            return other && *other == *id;
        });
        if (match == current.end()) { current.push_back(old); ++changed; }
        else if (const auto* state = Child(old, "QuestLocationsState"); state && *state == true) {
            if (auto* mine = Child(*match, "QuestLocationsState"); mine && *mine != true) { *mine = true; ++changed; }
        }
    }
    return changed;
}
// Preserves dismissed notification state for RecipesNew, BuildingPiecesNew, and SpellsNew on already-unlocked
// entries (mirroring MergeJournal's UnreadEntries rule) and annotates restored inventory/loadout items in ItemsPickedUp.
std::size_t MergeProgress(Json& current, const Json& before, const std::set<std::string>& heldItemIds) {
    if (!current.is_object() || !before.is_object()) return 0;
    std::size_t changed = 0;
    auto mergeUnlockPair = [&](const char* unlockedKey, const char* newKey) {
        auto* curNew = Child(current, newKey);
        const auto* oldUnlocked = Child(before, unlockedKey);
        const auto* oldNew = Child(before, newKey);
        if (curNew && oldUnlocked && oldNew && curNew->is_array() && oldUnlocked->is_array() && oldNew->is_array()) {
            std::set<std::string> knownOld;
            for (const auto& entry : *oldUnlocked) knownOld.insert(entry.dump());
            Json kept = Json::array();
            for (const auto& entry : *curNew)
                if (!knownOld.count(entry.dump())) kept.push_back(entry);
            Union(kept, *oldNew);
            if (kept != *curNew) { *curNew = std::move(kept); ++changed; }
        }
        if (auto* curUnl = Child(current, unlockedKey); curUnl && oldUnlocked)
            changed += Union(*curUnl, *oldUnlocked);
    };
    mergeUnlockPair("RecipesUnlocked", "RecipesNew");
    mergeUnlockPair("BuildingsUnlocked", "BuildingPiecesNew");
    mergeUnlockPair("SpellsUnlocked", "SpellsNew");

    for (auto it = before.begin(); it != before.end(); ++it) {
        const auto& k = it.key();
        if (k == "RecipesNew" || k == "BuildingPiecesNew" || k == "SpellsNew") {
            if (!Child(current, k.c_str())) { current[k] = it.value(); ++changed; }
            continue;
        }
        auto* mine = Child(current, k.c_str());
        if (!mine) { current[k] = it.value(); ++changed; continue; }
        if (mine->is_array()) changed += Union(*mine, it.value());
        else if (mine->is_object()) changed += MergeObject(*mine, it.value());
    }

    if (!heldItemIds.empty()) {
        if (!Child(current, "ItemsPickedUp")) current["ItemsPickedUp"] = Json::array();
        if (auto* picked = Child(current, "ItemsPickedUp"); picked && picked->is_array()) {
            Json heldArr = Json::array();
            for (const auto& id : heldItemIds) heldArr.push_back(id);
            changed += Union(*picked, heldArr);
        }
    }
    return changed;
}
// Unread stays as it was before for entries that existed before; new entries keep the save's state.
std::size_t MergeJournal(Json& current, const Json& before) {
    std::size_t changed = 0;
    auto* unlocked = Child(current, "UnlockedEntries");
    auto* unread = Child(current, "UnreadEntries");
    const auto* oldUnlocked = Child(before, "UnlockedEntries");
    const auto* oldUnread = Child(before, "UnreadEntries");
    if (unlocked && oldUnlocked && unread && oldUnread && unread->is_array() && oldUnread->is_array()) {
        std::set<std::string> known;
        if (oldUnlocked->is_array()) for (const auto& entry : *oldUnlocked) known.insert(entry.dump());
        Json kept = Json::array();
        for (const auto& entry : *unread) if (!known.count(entry.dump())) kept.push_back(entry);
        Union(kept, *oldUnread);
        if (kept != *unread) { *unread = std::move(kept); ++changed; }
    }
    if (unlocked && oldUnlocked) changed += Union(*unlocked, *oldUnlocked);
    // RuneSchema's ownership record is one JSON string; the fuller one is kept.
    auto* owner = Child(current, "RuneSchemaOwnership");
    const auto* oldOwner = Child(before, "RuneSchemaOwnership");
    if (owner && oldOwner && owner->is_array() && oldOwner->is_array() && oldOwner->dump().size() > owner->dump().size()) {
        *owner = *oldOwner;
        ++changed;
    }
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!Child(current, it.key().c_str())) { current[it.key()] = it.value(); ++changed; }
    return changed;
}
std::size_t MergeSkills(Json& current, const Json& before) {
    auto* list = Child(current, "Skills");
    const auto* oldList = Child(before, "Skills");
    if (!list || !oldList || !list->is_array() || !oldList->is_array()) return 0;
    std::size_t changed = 0;
    for (const auto& old : *oldList) {
        const auto* id = Child(old, "Id");
        const auto* xp = Child(old, "Xp");
        if (!id || !xp || !xp->is_number()) continue;
        auto match = std::find_if(list->begin(), list->end(), [&](const Json& skill) {
            const auto* other = Child(skill, "Id");
            return other && *other == *id;
        });
        if (match == list->end()) { list->push_back(old); ++changed; continue; }
        auto* mine = Child(*match, "Xp");
        if (mine && mine->is_number() && xp->get<double>() > mine->get<double>()) { *mine = *xp; ++changed; }
    }
    return changed;
}
std::size_t MergeSelectedSpells(Json& current, const Json& before) {
    auto* curSlots = Child(current, "SelectedSpells");
    const auto* oldSlots = Child(before, "SelectedSpells");
    if (!curSlots || !oldSlots || !curSlots->is_array() || !oldSlots->is_array()) return 0;
    std::set<std::string> alreadyBound;
    for (const auto& s : *curSlots)
        if (s.is_string() && !s.get<std::string>().empty()) alreadyBound.insert(s.get<std::string>());
    std::size_t changed = 0;
    const std::size_t count = std::min(curSlots->size(), oldSlots->size());
    for (std::size_t i = 0; i < count; ++i) {
        if (!(*curSlots)[i].is_string() || !(*curSlots)[i].get<std::string>().empty()) continue;
        if (!(*oldSlots)[i].is_string()) continue;
        const auto id = (*oldSlots)[i].get<std::string>();
        if (id.empty() || !alreadyBound.insert(id).second) continue;
        (*curSlots)[i] = id;
        ++changed;
    }
    return changed;
}
std::size_t MergeMounts(Json& current, const Json& before) {
    const auto* oldMount = Child(before, "Mount");
    if (!oldMount || !oldMount->is_object()) return 0;
    auto* curMount = Child(current, "Mount");
    if (!curMount) {
        current["Mount"] = *oldMount;
        return 1;
    }
    if (!curMount->is_object()) return 0;
    std::size_t changed = 0;
    if (const auto* oldUnlocked = Child(*oldMount, "MountsUnlockedList"); oldUnlocked && oldUnlocked->is_array()) {
        if (!Child(*curMount, "MountsUnlockedList")) (*curMount)["MountsUnlockedList"] = Json::array();
        if (auto* curUnlocked = Child(*curMount, "MountsUnlockedList"); curUnlocked && curUnlocked->is_array())
            changed += Union(*curUnlocked, *oldUnlocked);
    }
    if (const auto* oldEquipped = Child(*oldMount, "MountEquipped"); oldEquipped && oldEquipped->is_string()) {
        const auto oldId = oldEquipped->get<std::string>();
        auto* curEquipped = Child(*curMount, "MountEquipped");
        const std::string curId = (curEquipped && curEquipped->is_string()) ? curEquipped->get<std::string>() : std::string{};
        const bool curDefault = curId.empty() || curId == "Mount_Terrorbird";
        if (!oldId.empty() && oldId != curId && curDefault) {
            (*curMount)["MountEquipped"] = oldId;
            ++changed;
        }
    }
    return changed;
}
void CollectGuids(const Json& container, std::set<std::string>& guids) {
    if (!container.is_object()) return;
    for (const auto& [key, value] : container.items())
        if (const auto* guid = Child(value, "GUID"); guid && guid->is_string()) guids.insert(guid->get<std::string>());
}
void OrderContainerSlots(Json& container, std::int64_t highest) {
    // Keep MaxSlotIndex last, as the game writes it.
    Json ordered = Json::object();
    std::vector<std::pair<std::int64_t, std::string>> keys;
    for (const auto& [key, value] : container.items())
        if (key != "MaxSlotIndex") try { keys.emplace_back(std::stoll(key), key); } catch (...) { keys.emplace_back(INT64_MAX, key); }
    std::sort(keys.begin(), keys.end());
    for (const auto& [number, key] : keys) ordered[key] = container[key];
    ordered["MaxSlotIndex"] = highest;
    container = std::move(ordered);
}
std::int64_t ContainerMaxSlot(const Json& container) {
    std::int64_t highest = -1;
    if (const auto* max = Child(container, "MaxSlotIndex"); max && max->is_number_integer())
        highest = max->get<std::int64_t>();
    for (const auto& [key, value] : container.items())
        if (key != "MaxSlotIndex") try { highest = std::max<std::int64_t>(highest, std::stoll(key)); } catch (...) {}
    return highest;
}
// Places an item strictly inside an existing free slot [0..MaxSlotIndex] so container capacity is never exceeded.
bool PlaceIntoFreeSlot(Json& container, const Json& item) {
    if (!container.is_object()) return false;
    const auto* max = Child(container, "MaxSlotIndex");
    if (!max || !max->is_number_integer()) return false;
    const auto limit = max->get<std::int64_t>();
    if (limit < 0 || limit > 4096) return false;
    for (std::int64_t slot = 0; slot <= limit; ++slot) {
        const auto key = std::to_string(slot);
        if (!Child(container, key.c_str())) {
            container[key] = item;
            OrderContainerSlots(container, ContainerMaxSlot(container));
            return true;
        }
    }
    return false;
}
bool IsInventoryReferenceOnly(const Json& item) {
    return item.is_object() && item.size() == 1 && Child(item, "PlayerInventoryItemIndex") != nullptr;
}
// Items from before whose GUID is nowhere in the save go back, at their old slot when free.
std::size_t MergeContainer(Json& progress, const Json& oldProgress, const char* section, std::set<std::string>& present) {
    auto* container = Child(progress, section);
    const auto* oldContainer = Child(oldProgress, section);
    if (!container || !oldContainer || !container->is_object() || !oldContainer->is_object()) return 0;
    std::int64_t highest = ContainerMaxSlot(*container);
    std::size_t restored = 0;
    for (const auto& [key, value] : oldContainer->items()) {
        if (key == "MaxSlotIndex") continue;
        const auto* guid = Child(value, "GUID");
        if (!guid || !guid->is_string() || present.count(guid->get<std::string>())) continue;
        std::string slot = key;
        if (Child(*container, slot.c_str())) slot = std::to_string(++highest);
        else try { highest = std::max<std::int64_t>(highest, std::stoll(slot)); } catch (...) { continue; }
        (*container)[slot] = value;
        present.insert(guid->get<std::string>());
        ++restored;
    }
    if (restored) OrderContainerSlots(*container, highest);
    return restored;
}
std::string BypassLoadoutSlotLabel(const std::string& key) {
    static constexpr const char* kSlotNames[12] = {
        "Head", "Body", "Legs", "Cape", "Trinket", "Trinket2",
        "Ammo", "MagicAmmo1", "HeldRight", "HeldLeft", "CrossbowBolts", "FishingBait"
    };
    try {
        const auto idx = std::stoll(key);
        if (idx >= 0 && idx < 12) return std::string(kSlotNames[idx]) + " (#" + key + ")";
    } catch (...) {}
    return "Slot #" + key;
}
bool ContainerHasExactRecord(const Json* container, const Json& value) {
    if (!container || !container->is_object()) return false;
    for (const auto& [k, v] : container->items())
        if (k != "MaxSlotIndex" && v == value) return true;
    return false;
}
// Restores missing worn Loadout items into their original Loadout slot first when free (so armor
// is never needlessly stripped on bypass), falling back to a free Inventory slot, then PersonalInventory,
// and finally a durable manual-splice backup if all containers are full.
void RescueLoadoutEquipment(Json& progress, const Json& oldProgress, std::set<std::string>& present,
                            std::size_t& keptInLoadout,
                            std::size_t& movedToInventory, std::size_t& movedToPersonal,
                            std::vector<UnplacedLoadoutItem>& unplaced,
                            std::vector<std::string>& loadoutDetails) {
    const auto* oldLoadout = Child(oldProgress, "Loadout");
    if (!oldLoadout || !oldLoadout->is_object()) return;
    auto* inventory = Child(progress, "Inventory");
    auto* personal = Child(progress, "PersonalInventory");
    if (!Child(progress, "Loadout")) progress["Loadout"] = Json{{"MaxSlotIndex", 11}};
    auto* currentLoadout = Child(progress, "Loadout");
    if (currentLoadout && !currentLoadout->is_object()) currentLoadout = nullptr;
    std::vector<std::pair<std::int64_t, std::string>> slots;
    for (const auto& [key, value] : oldLoadout->items()) {
        if (key == "MaxSlotIndex") continue;
        try { slots.emplace_back(std::stoll(key), key); } catch (...) { slots.emplace_back(INT64_MAX, key); }
    }
    std::sort(slots.begin(), slots.end());
    for (const auto& [number, key] : slots) {
        const auto& value = (*oldLoadout)[key];
        if (!value.is_object() || IsInventoryReferenceOnly(value)) continue;
        const auto* itemData = Child(value, "ItemData");
        if (!itemData || !itemData->is_string() || itemData->get<std::string>().empty()) continue;
        const std::string itemId = itemData->get<std::string>();
        const auto* guid = Child(value, "GUID");
        const std::string itemGuid = guid && guid->is_string() ? guid->get<std::string>() : std::string{};
        if (!itemGuid.empty()) {
            if (present.count(itemGuid)) continue;
        } else if (ContainerHasExactRecord(inventory, value) || ContainerHasExactRecord(personal, value) || ContainerHasExactRecord(currentLoadout, value)) {
            continue;
        }
        if (currentLoadout && !Child(*currentLoadout, key.c_str()) && number >= 0 && number <= 64) {
            (*currentLoadout)[key] = value;
            OrderContainerSlots(*currentLoadout, std::max<std::int64_t>(ContainerMaxSlot(*currentLoadout), number));
            if (!itemGuid.empty()) present.insert(itemGuid);
            ++keptInLoadout;
            loadoutDetails.push_back(BypassLoadoutSlotLabel(key) + " (" + itemId + ") -> Loadout");
        } else if (inventory && PlaceIntoFreeSlot(*inventory, value)) {
            if (!itemGuid.empty()) present.insert(itemGuid);
            ++movedToInventory;
            loadoutDetails.push_back(BypassLoadoutSlotLabel(key) + " (" + itemId + ") -> Inventory");
        } else if (personal && PlaceIntoFreeSlot(*personal, value)) {
            if (!itemGuid.empty()) present.insert(itemGuid);
            ++movedToPersonal;
            loadoutDetails.push_back(BypassLoadoutSlotLabel(key) + " (" + itemId + ") -> Personal Storage");
        } else {
            unplaced.push_back({key, value.dump()});
            loadoutDetails.push_back(BypassLoadoutSlotLabel(key) + " (" + itemId + ") -> Recovery Vault backup");
        }
    }
}
std::size_t MergePrayer(Json& current, const Json& before) {
    if (!current.is_object() || !before.is_object()) return 0;
    std::size_t changed = 0;
    if (const auto* oldSelected = Child(before, "SelectedPrayers"); oldSelected && oldSelected->is_array()) {
        if (!Child(current, "SelectedPrayers")) current["SelectedPrayers"] = Json::array();
        if (auto* curSelected = Child(current, "SelectedPrayers"); curSelected && curSelected->is_array())
            changed += Union(*curSelected, *oldSelected);
    }
    for (const char* key : {"EquippedPrayer", "AlignedGod"}) {
        const auto* oldVal = Child(before, key);
        if (!oldVal || !oldVal->is_string() || oldVal->get<std::string>().empty()) continue;
        auto* curVal = Child(current, key);
        if (!curVal || (curVal->is_string() && curVal->get<std::string>().empty())) {
            current[key] = *oldVal;
            ++changed;
        }
    }
    return changed;
}

std::mutex gate;
std::string lastCharacter, lastDocument;
std::unordered_set<std::string> knownNoBypass;

std::filesystem::path RecordPath(const std::string& sections, std::string_view character) {
    return std::filesystem::u8path(sections).parent_path() / ("bypassed-" + Fold(character) + ".json");
}
std::filesystem::path UnplacedPath(const std::string& sections, std::string_view character) {
    return std::filesystem::u8path(sections).parent_path() / ("unplaced-loadout-" + Fold(character) + ".json");
}
std::filesystem::path SpliceSavePath(const std::string& sections, std::string_view character) {
    return std::filesystem::u8path(sections).parent_path() / ("bypassed-" + Fold(character) + ".splice-backup.json");
}
void WriteAtomic(const std::filesystem::path& path, std::string_view contents, const char* label) {
    const auto temporary = path.string() + ".incoming";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        Require(static_cast<bool>(out), label);
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::filesystem::remove(path, error);
        error.clear();
        std::filesystem::rename(temporary, path, error);
    }
    Require(!error, label);
}
}

BypassMerge RestoreAfterBypass(std::string_view current, std::string_view before) {
    BypassMerge merge{std::string(current), {}, {}};
    auto now = Json::parse(current.begin(), current.end(), nullptr, false);
    const auto old = Json::parse(before.begin(), before.end(), nullptr, false);
    if (now.is_discarded() || old.is_discarded() || Guid(now).empty() || Guid(now) != Guid(old)) return merge;
    auto* progress = Child(now, "GameProgress");
    const auto* oldProgress = Child(old, "GameProgress");
    if (!progress || !oldProgress || !progress->is_object() || !oldProgress->is_object()) return merge;
    const auto note = [&](const char* what, std::size_t count) {
        if (count) merge.restored.push_back(std::string(what) + " " + std::to_string(count));
    };
    std::set<std::string> present;
    if (const auto* inventory = Child(*progress, "Inventory")) CollectGuids(*inventory, present);
    if (const auto* personal = Child(*progress, "PersonalInventory")) CollectGuids(*personal, present);
    if (const auto* loadout = Child(*progress, "Loadout")) CollectGuids(*loadout, present);
    note("inventory items", MergeContainer(*progress, *oldProgress, "Inventory", present));
    note("personal storage items", MergeContainer(*progress, *oldProgress, "PersonalInventory", present));
    std::size_t keptInLoadout = 0, movedToInventory = 0, movedToPersonal = 0;
    RescueLoadoutEquipment(*progress, *oldProgress, present, keptInLoadout, movedToInventory, movedToPersonal, merge.unplacedLoadout, merge.loadoutDetails);
    note("equipped items kept in loadout", keptInLoadout);
    note("equipped items moved to inventory", movedToInventory);
    note("equipped items moved to personal storage", movedToPersonal);
    std::set<std::string> heldItemIds;
    for (const char* sec : {"Inventory", "PersonalInventory", "Loadout"}) {
        if (const auto* container = Child(*progress, sec); container && container->is_object()) {
            for (const auto& [slot, rec] : container->items()) {
                if (slot == "MaxSlotIndex" || !rec.is_object() || IsInventoryReferenceOnly(rec)) continue;
                if (const auto* id = Child(rec, "ItemData"); id && id->is_string() && !id->get<std::string>().empty())
                    heldItemIds.insert(id->get<std::string>());
            }
        }
    }
    if (auto* mine = Child(*progress, "Progress")) {
        if (const auto* theirs = Child(*oldProgress, "Progress")) note("Progress", MergeProgress(*mine, *theirs, heldItemIds));
        else if (!heldItemIds.empty()) note("Progress", MergeProgress(*mine, Json::object(), heldItemIds));
    }
    for (const char* section : {"RevealedLandmarks", "MapCustomization"})
        if (auto* mine = Child(*progress, section)) {
            if (const auto* theirs = Child(*oldProgress, section)) note(section, MergeObject(*mine, *theirs));
        }
    if (auto* quests = Child(*progress, "QuestProgress"); quests && Child(*oldProgress, "QuestProgress")) {
        const auto& oldQuests = *Child(*oldProgress, "QuestProgress");
        std::size_t count = 0;
        if (auto* list = Child(*quests, "Quests"); list && Child(oldQuests, "Quests")) count += MergeQuests(*list, *Child(oldQuests, "Quests"));
        if (auto* list = Child(*quests, "QuestLocations"); list && Child(oldQuests, "QuestLocations"))
            count += MergeLocations(*list, *Child(oldQuests, "QuestLocations"));
        note("quest entries", count);
    }
    if (auto* journal = Child(*progress, "Journal"); journal && Child(*oldProgress, "Journal"))
        note("journal entries", MergeJournal(*journal, *Child(*oldProgress, "Journal")));
    if (auto* fog = Child(*progress, "RevealedFog"); fog && Child(*oldProgress, "RevealedFog")) {
        auto* bits = Child(*fog, "RevealedRegionsBitmap");
        const auto* oldBits = Child(*Child(*oldProgress, "RevealedFog"), "RevealedRegionsBitmap");
        if (bits && oldBits && bits->is_number_integer() && oldBits->is_number_integer()) {
            const auto joined = bits->get<std::int64_t>() | oldBits->get<std::int64_t>();
            if (joined != bits->get<std::int64_t>()) { *bits = joined; note("fog regions", 1); }
        }
    }
    if (auto* skills = Child(*progress, "Skills"); skills && Child(*oldProgress, "Skills"))
        note("skills", MergeSkills(*skills, *Child(*oldProgress, "Skills")));
    if (auto* spellcasting = Child(*progress, "Spellcasting"); spellcasting && Child(*oldProgress, "Spellcasting"))
        note("selected spells", MergeSelectedSpells(*spellcasting, *Child(*oldProgress, "Spellcasting")));
    if (auto* prayer = Child(*progress, "Prayer"); prayer && Child(*oldProgress, "Prayer"))
        note("prayers", MergePrayer(*prayer, *Child(*oldProgress, "Prayer")));
    if (auto* character = Child(*progress, "Character"); character && Child(*oldProgress, "Character"))
        note("mounts", MergeMounts(*character, *Child(*oldProgress, "Character")));
    // Sections the save does not have at all come back whole, except the loadout.
    for (auto it = oldProgress->begin(); it != oldProgress->end(); ++it)
        if (it.key() != "Loadout" && !Child(*progress, it.key().c_str())) {
            if (it.key()=="MapCustomization" && it.value().is_object()) {
                (*progress)[it.key()]=Json::object();
                note(it.key().c_str(),MergeObject((*progress)[it.key()],it.value()));
            } else {
                (*progress)[it.key()] = it.value();
                note(it.key().c_str(), 1);
            }
        }
    if (!merge.restored.empty()) merge.document = now.dump();
    return merge;
}

void NoteSuppliedDocument(std::string_view character, std::string_view document) {
    std::lock_guard lock(gate);
    if (!ValidCharacter(character) || document.empty() || document.size() > maxDocument) {
        lastCharacter.clear();
        lastDocument.clear();
        return;
    }
    lastCharacter = Fold(character);
    lastDocument.assign(document);
}

bool CanNoteBypassed() {
    std::lock_guard lock(gate);
    return !lastCharacter.empty() && !lastDocument.empty();
}

std::string NoteBypassed(const std::string& sections) {
    std::lock_guard lock(gate);
    if (lastCharacter.empty() || lastDocument.empty()) return {};
    const auto path = RecordPath(sections, lastCharacter);
    std::error_code error;
    if (std::filesystem::exists(path, error)) return lastCharacter; // keep the oldest complete copy
    const auto temporary = path.string() + ".incoming";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(lastDocument.data(), static_cast<std::streamsize>(lastDocument.size()));
        Require(static_cast<bool>(out), "bypass record could not be written");
    }
    std::filesystem::rename(temporary, path, error);
    Require(!error, "bypass record could not be stored");
    knownNoBypass.clear();
    return lastCharacter;
}

std::optional<std::string> PendingBypass(const std::string& sections, std::string_view character) {
    if (!ValidCharacter(character)) return std::nullopt;
    std::lock_guard lock(gate);
    const auto key = sections + '\n' + Fold(character);
    if (knownNoBypass.contains(key)) return std::nullopt;
    std::ifstream in(RecordPath(sections, character), std::ios::binary);
    if (!in) {
        knownNoBypass.insert(key);
        return std::nullopt;
    }
    std::ostringstream text;
    text << in.rdbuf();
    auto document = text.str();
    if (document.empty() || document.size() > maxDocument) return std::nullopt;
    return document;
}

void ClearBypass(const std::string& sections, std::string_view character) {
    if (!ValidCharacter(character)) return;
    std::lock_guard lock(gate);
    std::error_code error;
    std::filesystem::remove(RecordPath(sections, character), error);
    knownNoBypass.insert(sections + '\n' + Fold(character));
}

AppliedBypassRestore ApplyPendingBypassRestore(const std::string& sections, std::string_view character,
                                               std::string_view raw,
                                               const std::function<void(const std::string&)>& log,
                                               std::string_view label) {
    AppliedBypassRestore out;
    const std::string prefix = label.empty()
        ? std::string("Save Bypass restore")
        : std::string("Save Bypass restore (") + std::string(label) + ")";
    try {
        const auto before = PendingBypass(sections, character);
        if (!before) return out;
        auto merge = RestoreAfterBypass(raw, *before);
        std::string what;
        for (const auto& item : merge.restored) what += (what.empty() ? "" : ", ") + item;
        std::string unplacedBackup;
        bool backupOk = true;
        if (!merge.unplacedLoadout.empty()) {
            try {
                unplacedBackup = SaveUnplacedLoadoutBackup(sections, character, merge.unplacedLoadout, *before);
            } catch (const std::exception& e) {
                backupOk = false;
                if (log) log(prefix + ": could not write manual-splice backup for " +
                             std::to_string(merge.unplacedLoadout.size()) + " unplaced equipped item(s) (" + e.what() +
                             "); keeping the full bypass record on disk.");
            }
        }
        std::string loadoutDetailText;
        if (!merge.loadoutDetails.empty()) {
            loadoutDetailText = " [equipped: ";
            for (std::size_t i = 0; i < merge.loadoutDetails.size() && i < 8; ++i) {
                if (i) loadoutDetailText += "; ";
                loadoutDetailText += merge.loadoutDetails[i];
            }
            if (merge.loadoutDetails.size() > 8)
                loadoutDetailText += "; +" + std::to_string(merge.loadoutDetails.size() - 8) + " more";
            loadoutDetailText += "]";
        }
        if (!merge.restored.empty()) {
            out.document = std::move(merge.document);
            std::string msg = prefix + ": brought back " + what + " from before the bypassed load" + loadoutDetailText;
            if (!unplacedBackup.empty())
                msg += "; kept " + std::to_string(merge.unplacedLoadout.size()) +
                       " unplaced equipped item(s) for Recovery Vault/splicing at " + unplacedBackup;
            if (log) log(msg);
        } else if (!unplacedBackup.empty()) {
            if (log) log(prefix + ": kept " + std::to_string(merge.unplacedLoadout.size()) +
                         " unplaced equipped item(s) for Recovery Vault/splicing at " + unplacedBackup + loadoutDetailText);
        } else {
            if (log) log(prefix + ": nothing was missing from this save");
        }
        if (backupOk) out.bypassGuidToClear = std::string(character);
    } catch (const std::exception& e) {
        out = {};
        if (log) log(prefix + " skipped; the save is written as the game made it: " + e.what());
    }
    return out;
}

std::string SaveUnplacedLoadoutBackup(const std::string& sections, std::string_view character,
                                      const std::vector<UnplacedLoadoutItem>& items,
                                      std::string_view beforeDocument) {
    Require(ValidCharacter(character), "unplaced loadout backup requires a valid character GUID");
    if (items.empty()) return {};
    std::lock_guard lock(gate);
    const auto path = UnplacedPath(sections, character);
    std::filesystem::create_directories(path.parent_path());

    Json document = Json::object();
    document["format"] = 1;
    document["character"] = Fold(character);
    document["note"] = "Equipped items removed during safe load / Save Bypass that did not fit in Inventory or PersonalInventory. Splice each Record into a free slot when room is available.";
    document["items"] = Json::array();

    std::set<std::string> seenGuids, seenRecords;
    const auto appendUnique = [&](const std::string& slot, const Json& record) {
        if (!record.is_object()) return;
        const auto* guid = Child(record, "GUID");
        if (guid && guid->is_string() && !guid->get<std::string>().empty()) {
            if (!seenGuids.insert(guid->get<std::string>()).second) return;
        } else {
            if (!seenRecords.insert(record.dump()).second) return;
        }
        Json entry = Json::object();
        entry["OriginalLoadoutSlot"] = slot;
        entry["Record"] = record;
        document["items"].push_back(std::move(entry));
    };

    // Preserve any earlier unplaced items for this character so repeated retries never lose older backups.
    if (std::ifstream existingIn(path, std::ios::binary); existingIn) {
        std::ostringstream text;
        text << existingIn.rdbuf();
        const auto existing = Json::parse(text.str(), nullptr, false);
        if (const auto* existingItems = Child(existing, "items"); existingItems && existingItems->is_array()) {
            for (const auto& entry : *existingItems) {
                const auto* slot = Child(entry, "OriginalLoadoutSlot");
                const auto* record = Child(entry, "Record");
                if (record && record->is_object())
                    appendUnique(slot && slot->is_string() ? slot->get<std::string>() : std::string{}, *record);
            }
        }
    }
    for (const auto& item : items) {
        const auto parsed = Json::parse(item.record, nullptr, false);
        Require(!parsed.is_discarded() && parsed.is_object(), "unplaced loadout record is not valid JSON");
        appendUnique(item.slot, parsed);
    }

    WriteAtomic(path, document.dump(2), "unplaced loadout backup could not be written");
    if (!beforeDocument.empty() && beforeDocument.size() <= maxDocument) {
        const auto splicePath = SpliceSavePath(sections, character);
        std::error_code error;
        if (!std::filesystem::exists(splicePath, error))
            WriteAtomic(splicePath, beforeDocument, "pre-bypass splice backup could not be written");
    }
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}
}
