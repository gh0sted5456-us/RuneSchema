#pragma once
// Preserves character unlock/seen annotations across save snapshots, kept-record restores,
// Vault item claims, and Save Bypass merges so players are not spammed with duplicate
// "New Item / Recipe / Building / Spell / Journal / Region Unlocked" popups on restore.
#include <nlohmann/json.hpp>
#include "MapSaveData.h"
#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace PS::SaveUnlockAnnotations {
using Json = nlohmann::json;

inline void AppendUniqueStrings(Json& targetArray, const std::vector<std::string>& values) {
    if (!targetArray.is_array() || values.empty()) return;
    std::set<std::string> present;
    for (const auto& el : targetArray) {
        if (el.is_string()) present.insert(el.get<std::string>());
    }
    for (const auto& v : values) {
        if (!v.empty() && present.insert(v).second) {
            targetArray.push_back(v);
        }
    }
}

inline std::vector<std::string> CollectHeldItemIds(const Json& characterDoc) {
    std::vector<std::string> out;
    if (!characterDoc.is_object() || !characterDoc.contains("GameProgress")
        || !characterDoc["GameProgress"].is_object()) {
        return out;
    }
    const auto& game = characterDoc["GameProgress"];
    std::set<std::string> seen;
    for (const char* sec : {"Inventory", "PersonalInventory", "Loadout"}) {
        if (!game.contains(sec) || !game[sec].is_object()) continue;
        for (const auto& [slot, rec] : game[sec].items()) {
            if (slot == "MaxSlotIndex" || !rec.is_object()) continue;
            if (rec.size() == 1 && rec.contains("PlayerInventoryItemIndex")) continue;
            const auto it = rec.find("ItemData");
            if (it != rec.end() && it->is_string()) {
                const auto id = it->get<std::string>();
                if (!id.empty() && seen.insert(id).second) out.push_back(id);
            }
        }
    }
    return out;
}

// Ensures every item currently present in Inventory, PersonalInventory, or Loadout
// is recorded in GameProgress.Progress.ItemsPickedUp when a Progress object is present,
// preventing Dragonwilds from treating restored/claimed items as first-time pickups.
inline std::size_t EnsureInventoryItemsAnnotated(Json& characterDoc, bool createProgressIfMissing = false) {
    const auto held = CollectHeldItemIds(characterDoc);
    if (held.empty()) return 0;
    auto& game = characterDoc["GameProgress"];
    if (!game.contains("Progress")) {
        if (!createProgressIfMissing) return 0;
        game["Progress"] = Json::object();
    }
    if (!game["Progress"].is_object()) return 0;
    auto& progress = game["Progress"];
    if (!progress.contains("ItemsPickedUp") || !progress["ItemsPickedUp"].is_array()) {
        progress["ItemsPickedUp"] = Json::array();
    }
    const std::size_t before = progress["ItemsPickedUp"].size();
    AppendUniqueStrings(progress["ItemsPickedUp"], held);
    return progress["ItemsPickedUp"].size() - before;
}

inline std::vector<std::string> ReadStringArray(const Json& obj, const char* key) {
    std::vector<std::string> out;
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_array()) return out;
    std::set<std::string> seen;
    for (const auto& v : obj[key]) {
        if (v.is_string()) {
            const auto s = v.get<std::string>();
            if (!s.empty() && seen.insert(s).second) out.push_back(s);
        }
    }
    return out;
}

inline Json ExtractUnlockSnapshot(const Json& characterDoc, const std::set<std::string>& discoveredRegions = {}) {
    Json snap = Json::object();
    if (!characterDoc.is_object() || !characterDoc.contains("GameProgress")
        || !characterDoc["GameProgress"].is_object()) {
        return snap;
    }
    const auto& game = characterDoc["GameProgress"];
    std::vector<std::string> pickedUp = CollectHeldItemIds(characterDoc);
    if (game.contains("Progress") && game["Progress"].is_object()) {
        const auto& prog = game["Progress"];
        std::set<std::string> seenPicked(pickedUp.begin(), pickedUp.end());
        for (const auto& id : ReadStringArray(prog, "ItemsPickedUp")) {
            if (seenPicked.insert(id).second) pickedUp.push_back(id);
        }
        for (const char* k : {"MilestoneMaterialsPickedUp", "RecipesUnlocked", "RecipesNew",
                              "BuildingsUnlocked", "BuildingPiecesNew", "BuildingsFavourited",
                              "SpellsUnlocked", "SpellsNew", "KilledOnceAIs"}) {
            auto vals = ReadStringArray(prog, k);
            if (!vals.empty()) snap[k] = std::move(vals);
        }
    }
    if (!pickedUp.empty()) snap["ItemsPickedUp"] = std::move(pickedUp);

    if (game.contains("Journal") && game["Journal"].is_object()) {
        const auto& journal = game["Journal"];
        if (auto unlocked = ReadStringArray(journal, "UnlockedEntries"); !unlocked.empty())
            snap["JournalUnlocked"] = std::move(unlocked);
        if (auto unread = ReadStringArray(journal, "UnreadEntries"); !unread.empty())
            snap["JournalUnread"] = std::move(unread);
    }
    if (game.contains("RevealedFog") && game["RevealedFog"].is_object()) {
        const auto& fog = game["RevealedFog"];
        if (fog.contains("RevealedRegionsBitmap") && fog["RevealedRegionsBitmap"].is_number_integer()) {
            snap["RevealedRegionsBitmap"] = fog["RevealedRegionsBitmap"].get<std::int64_t>();
        }
    }
    if (game.contains("RevealedLandmarks") && (game["RevealedLandmarks"].is_array() || game["RevealedLandmarks"].is_object())
        && !game["RevealedLandmarks"].empty()) {
        snap["RevealedLandmarks"] = game["RevealedLandmarks"];
    }
    if (game.contains("MapCustomization") && (game["MapCustomization"].is_array() || game["MapCustomization"].is_object())
        && !game["MapCustomization"].empty()) {
        snap["MapCustomization"] = game["MapCustomization"];
        auto& map=snap["MapCustomization"];
        if(map.is_object()&&map.contains("WaypointLocation")&&!MapSaveData::ValidWaypoint(map["WaypointLocation"]))map.erase("WaypointLocation");
    }
    if (game.contains("Character") && game["Character"].is_object()
        && game["Character"].contains("Mount") && game["Character"]["Mount"].is_object()) {
        if (auto mounts = ReadStringArray(game["Character"]["Mount"], "MountsUnlockedList"); !mounts.empty())
            snap["MountsUnlockedList"] = std::move(mounts);
    }
    if (!discoveredRegions.empty()) {
        Json regs = Json::array();
        for (const auto& r : discoveredRegions) {
            if (!r.empty()) regs.push_back(r);
        }
        if (!regs.empty()) snap["DiscoveredRegions"] = std::move(regs);
    }
    return snap;
}

inline void StripAlreadyAckedFromNewList(Json& parentObj, const char* unlockedKey, const char* newKey,
                                         const std::set<std::string>& allowedUnread) {
    if (!parentObj.is_object() || !parentObj.contains(newKey) || !parentObj[newKey].is_array()) return;
    std::set<std::string> unlocked;
    if (parentObj.contains(unlockedKey) && parentObj[unlockedKey].is_array()) {
        for (const auto& el : parentObj[unlockedKey]) {
            if (el.is_string()) unlocked.insert(el.get<std::string>());
        }
    }
    if (unlocked.empty()) return;
    Json filtered = Json::array();
    for (const auto& el : parentObj[newKey]) {
        if (!el.is_string()) {
            filtered.push_back(el);
            continue;
        }
        const auto id = el.get<std::string>();
        if (!unlocked.contains(id) || allowedUnread.contains(id)) {
            filtered.push_back(el);
        }
    }
    parentObj[newKey] = std::move(filtered);
}

// Applies saved unlock annotations onto a restored/merged character document and suppresses
// duplicate "NEW!" / unlock notifications for entries the player had already unlocked & dismissed.
inline bool ApplyRestoredUnlockAnnotations(Json& characterDoc, const Json& snapshot,
                                           bool suppressAckedNewNotifications = true) {
    if (!characterDoc.is_object() || !characterDoc.contains("GameProgress")
        || !characterDoc["GameProgress"].is_object()) {
        return false;
    }
    const Json before = characterDoc;
    auto& game = characterDoc["GameProgress"];

    const bool hasProgressSnap = snapshot.is_object() && (
        snapshot.contains("ItemsPickedUp") || snapshot.contains("MilestoneMaterialsPickedUp")
        || snapshot.contains("RecipesUnlocked") || snapshot.contains("BuildingsUnlocked")
        || snapshot.contains("BuildingsFavourited") || snapshot.contains("SpellsUnlocked")
        || snapshot.contains("KilledOnceAIs"));

    if (hasProgressSnap || (game.contains("Progress") && game["Progress"].is_object())) {
        if (!game.contains("Progress") || !game["Progress"].is_object()) {
            game["Progress"] = Json::object();
        }
        auto& prog = game["Progress"];
        for (const char* key : {"ItemsPickedUp", "MilestoneMaterialsPickedUp", "RecipesUnlocked",
                                "BuildingsUnlocked", "BuildingsFavourited", "SpellsUnlocked",
                                "KilledOnceAIs"}) {
            const auto vals = ReadStringArray(snapshot, key);
            if (vals.empty()) continue;
            if (!prog.contains(key) || !prog[key].is_array()) prog[key] = Json::array();
            AppendUniqueStrings(prog[key], vals);
        }
        EnsureInventoryItemsAnnotated(characterDoc, false);

        if (suppressAckedNewNotifications && snapshot.is_object()) {
            const auto recNew = ReadStringArray(snapshot, "RecipesNew");
            const auto bldNew = ReadStringArray(snapshot, "BuildingPiecesNew");
            const auto splNew = ReadStringArray(snapshot, "SpellsNew");
            StripAlreadyAckedFromNewList(prog, "RecipesUnlocked", "RecipesNew",
                std::set<std::string>(recNew.begin(), recNew.end()));
            StripAlreadyAckedFromNewList(prog, "BuildingsUnlocked", "BuildingPiecesNew",
                std::set<std::string>(bldNew.begin(), bldNew.end()));
            StripAlreadyAckedFromNewList(prog, "SpellsUnlocked", "SpellsNew",
                std::set<std::string>(splNew.begin(), splNew.end()));
        }
    }

    if (snapshot.is_object() && snapshot.contains("JournalUnlocked")) {
        const auto jUnlocked = ReadStringArray(snapshot, "JournalUnlocked");
        if (!jUnlocked.empty()) {
            if (!game.contains("Journal") || !game["Journal"].is_object()) game["Journal"] = Json::object();
            auto& journal = game["Journal"];
            if (!journal.contains("UnlockedEntries") || !journal["UnlockedEntries"].is_array())
                journal["UnlockedEntries"] = Json::array();
            AppendUniqueStrings(journal["UnlockedEntries"], jUnlocked);
            if (suppressAckedNewNotifications) {
                const auto jUnread = ReadStringArray(snapshot, "JournalUnread");
                StripAlreadyAckedFromNewList(journal, "UnlockedEntries", "UnreadEntries",
                    std::set<std::string>(jUnread.begin(), jUnread.end()));
            }
        }
    }

    if (snapshot.is_object() && snapshot.contains("RevealedRegionsBitmap")
        && snapshot["RevealedRegionsBitmap"].is_number_integer()) {
        const auto snapBits = snapshot["RevealedRegionsBitmap"].get<std::int64_t>();
        if (snapBits != 0) {
            if (!game.contains("RevealedFog") || !game["RevealedFog"].is_object())
                game["RevealedFog"] = Json::object();
            auto& fog = game["RevealedFog"];
            const std::int64_t curBits = (fog.contains("RevealedRegionsBitmap") && fog["RevealedRegionsBitmap"].is_number_integer())
                ? fog["RevealedRegionsBitmap"].get<std::int64_t>() : 0;
            fog["RevealedRegionsBitmap"] = (curBits | snapBits);
        }
    }

    if (snapshot.is_object() && snapshot.contains("RevealedLandmarks")) {
        const auto& snapLandmarks = snapshot["RevealedLandmarks"];
        if (snapLandmarks.is_array()) {
            if (!game.contains("RevealedLandmarks") || !game["RevealedLandmarks"].is_array())
                game["RevealedLandmarks"] = Json::array();
            std::set<std::string> seen;
            for (const auto& el : game["RevealedLandmarks"]) seen.insert(el.dump());
            for (const auto& el : snapLandmarks) {
                if (seen.insert(el.dump()).second) game["RevealedLandmarks"].push_back(el);
            }
        } else if (snapLandmarks.is_object()) {
            if (!game.contains("RevealedLandmarks") || !game["RevealedLandmarks"].is_object())
                game["RevealedLandmarks"] = Json::object();
            for (const auto& [k, v] : snapLandmarks.items()) {
                if (!game["RevealedLandmarks"].contains(k)) game["RevealedLandmarks"][k] = v;
            }
        }
    }

    if (snapshot.is_object() && snapshot.contains("MapCustomization")) {
        const auto& snapMap = snapshot["MapCustomization"];
        if (snapMap.is_array()) {
            if (!game.contains("MapCustomization") || !game["MapCustomization"].is_array())
                game["MapCustomization"] = Json::array();
            std::set<std::string> seen;
            for (const auto& el : game["MapCustomization"]) seen.insert(el.dump());
            for (const auto& el : snapMap) {
                if (seen.insert(el.dump()).second) game["MapCustomization"].push_back(el);
            }
        } else if (snapMap.is_object()) {
            if (!game.contains("MapCustomization") || !game["MapCustomization"].is_object())
                game["MapCustomization"] = Json::object();
            MapSaveData::MergeWaypoint(game["MapCustomization"],snapMap);
            for (const auto& [k, v] : snapMap.items()) {
                if (k!="WaypointLocation"&&!game["MapCustomization"].contains(k)) game["MapCustomization"][k] = v;
            }
        }
    }

    if (snapshot.is_object() && snapshot.contains("MountsUnlockedList")) {
        const auto snapMounts = ReadStringArray(snapshot, "MountsUnlockedList");
        if (!snapMounts.empty() && game.contains("Character") && game["Character"].is_object()) {
            auto& ch = game["Character"];
            if (!ch.contains("Mount") || !ch["Mount"].is_object()) ch["Mount"] = Json::object();
            if (!ch["Mount"].contains("MountsUnlockedList") || !ch["Mount"]["MountsUnlockedList"].is_array())
                ch["Mount"]["MountsUnlockedList"] = Json::array();
            AppendUniqueStrings(ch["Mount"]["MountsUnlockedList"], snapMounts);
        }
    }

    return characterDoc != before;
}

} // namespace PS::SaveUnlockAnnotations
