// Save Bypass restore: unaffected progress from before a bypassed load returns in the next save.
#include "BypassRestore.h"
#include "ProgressRetention.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

using namespace saves::native;
using Json = nlohmann::ordered_json;
#define CHECK(expression) do { if (!(expression)) throw std::runtime_error("Check failed: " #expression); } while (false)

static bool Has(const Json& list, const Json& value) {
    for (const auto& element : list) if (element == value) return true;
    return false;
}

int main(int argc, char** argv) try {
    CHECK(argc >= 2);
    const auto root = std::filesystem::u8path(argv[1]);
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto path = (root / "J4SSaves.sqlite3").u8string();
    const std::string db(path.begin(), path.end());

    // Before the refused load: full progress, rifle equipped, items past the default bag size.
    const std::string before = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":536,
      "GameProgress":{"Version":86,"Character":{"Playtime_wall":100.5,"Mount":{"MountsUnlockedList":["Mount_Terrorbird","Mount_Dragon"],"MountEquipped":"Mount_Dragon"}},
        "Inventory":{"5":{"GUID":"keep","ItemData":"a"},"96":{"GUID":"kit","ItemData":"k","Count":44},
                     "106":{"GUID":"rifle","ItemData":"r","AddedToInventoryTimestamp":6.3931602373069005e+17},"MaxSlotIndex":188},
        "PersonalInventory":{"MaxSlotIndex":0},
        "Loadout":{"0":{"GUID":"helm","ItemData":"h"},"7":{"PlayerInventoryItemIndex":106},"MaxSlotIndex":11},
        "Progress":{"RecipesUnlocked":["r1","r2","r3"],"ItemsPickedUp":["i1","i2"],"KilledOnceAIs":["boss"]},
        "Spellcasting":{"SelectedSpells":["sp_fire","sp_ice",""]},
        "QuestProgress":{"Quests":[{"QuestId":"main","QuestState":2,"QuestInts":[],"QuestBools":[{"QuestVariableName":"HasBed","QuestVariableValue":true}]},
                                   {"QuestId":"side","QuestState":0,"QuestInts":[],"QuestBools":[]}],
                         "QuestLocations":[{"QuestLocationId":"loc","QuestLocationsState":true}]},
        "RevealedFog":{"RevealedRegionsBitmap":135},
        "Skills":{"Skills":[{"Id":"att","Xp":500}]},
        "Journal":{"UnlockedEntries":["j1","j2"],"UnreadEntries":["j2"],"RuneSchemaOwnership":["{\"Entries\":[1,2,3]}"]},
        "MapCustomization":{"Pins":[{"Id":"p"}]}}})";
    // The save after the bypass: defaults past the failing section, plus what happened this session.
    const std::string after = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":542,
      "GameProgress":{"Version":86,"Character":{"Playtime_wall":160.0,"Mount":{"MountsUnlockedList":["Mount_Terrorbird"],"MountEquipped":"Mount_Terrorbird"}},
        "Inventory":{"5":{"GUID":"keep","ItemData":"a"},"20":{"GUID":"new","ItemData":"n"},"MaxSlotIndex":95},
        "PersonalInventory":{"MaxSlotIndex":0},
        "Loadout":{"0":{"GUID":"armour","ItemData":"x"},"MaxSlotIndex":11},
        "Progress":{"RecipesUnlocked":["r1","r9"],"ItemsPickedUp":[],"KilledOnceAIs":[]},
        "Spellcasting":{"SelectedSpells":["","sp_wind",""]},
        "QuestProgress":{"Quests":[{"QuestId":"main","QuestState":0,"QuestInts":[],"QuestBools":[]},
                                   {"QuestId":"side","QuestState":1,"QuestInts":[],"QuestBools":[]}],"QuestLocations":[]},
        "RevealedFog":{"RevealedRegionsBitmap":129},
        "Skills":{"Skills":[{"Id":"att","Xp":520}]},
        "Journal":{"UnlockedEntries":["j1","j9"],"UnreadEntries":["j1","j9"],"RuneSchemaOwnership":["{}"]},
        "MapCustomization":{"Pins":[]}}})";

    const auto merge = RestoreAfterBypass(after, before);
    CHECK(!merge.restored.empty());
    const auto out = Json::parse(merge.document);
    const auto& g = out["GameProgress"];
    // Inventory: lost items return at their old slots; worn helm from before moves into free slot 0; nothing duplicated; session item kept.
    CHECK(g["Inventory"].contains("0") && g["Inventory"]["0"]["GUID"] == "helm" && g["Inventory"]["0"]["ItemData"] == "h");
    CHECK(g["Inventory"].contains("96") && g["Inventory"]["96"]["GUID"] == "kit");
    CHECK(g["Inventory"].contains("106") && g["Inventory"]["106"]["GUID"] == "rifle");
    CHECK(g["Inventory"]["20"]["GUID"] == "new");
    CHECK(g["Inventory"].size() == 6 && g["Inventory"]["MaxSlotIndex"] == 106);
    CHECK(g["Inventory"].items().begin().key() == "0");
    CHECK(merge.unplacedLoadout.empty());
    CHECK(merge.loadoutDetails.size() == 1 && merge.loadoutDetails[0].find("Head (#0)") != std::string::npos && merge.loadoutDetails[0].find("Inventory") != std::string::npos);
    // Loadout is the affected data: it stays as saved (the old rifle slot is not re-equipped, and helm moved to Inventory instead of Loadout).
    CHECK(!g["Loadout"].contains("7") && g["Loadout"]["0"]["GUID"] == "armour");
    // Character and scalars stay as saved.
    CHECK(g["Character"]["Playtime_wall"] == 160.0 && out["SaveCount"] == 542);
    // Unions.
    CHECK(Has(g["Progress"]["RecipesUnlocked"], "r2") && Has(g["Progress"]["RecipesUnlocked"], "r9"));
    CHECK(g["Progress"]["RecipesUnlocked"].size() == 4);
    CHECK(Has(g["Progress"]["KilledOnceAIs"], "boss")
        && Has(g["Progress"]["ItemsPickedUp"], "i1") && Has(g["Progress"]["ItemsPickedUp"], "i2")
        && Has(g["Progress"]["ItemsPickedUp"], "k") && Has(g["Progress"]["ItemsPickedUp"], "h")
        && g["Progress"]["ItemsPickedUp"].size() == 8);
    CHECK(Has(g["Journal"]["UnlockedEntries"], "j2") && Has(g["Journal"]["UnlockedEntries"], "j9"));
    CHECK(!Has(g["Journal"]["UnreadEntries"], "j1"));   // read before the bypass stays read
    CHECK(Has(g["Journal"]["UnreadEntries"], "j2") && Has(g["Journal"]["UnreadEntries"], "j9"));
    CHECK(g["Journal"]["RuneSchemaOwnership"][0] == "{\"Entries\":[1,2,3]}");
    CHECK(g["MapCustomization"]["Pins"].size() == 1);
    // Quests: the further-along entry wins either way.
    CHECK(g["QuestProgress"]["Quests"][0]["QuestState"] == 2);
    CHECK(g["QuestProgress"]["Quests"][1]["QuestState"] == 1);
    CHECK(g["QuestProgress"]["QuestLocations"].size() == 1);
    CHECK(g["RevealedFog"]["RevealedRegionsBitmap"] == 135);
    CHECK(g["Skills"]["Skills"][0]["Xp"] == 520);
    // Spellcasting wheel: empty slot 0 restores sp_fire; occupied slot 1 keeps sp_wind.
    CHECK(g["Spellcasting"]["SelectedSpells"][0] == "sp_fire" && g["Spellcasting"]["SelectedSpells"][1] == "sp_wind");
    // Mounts: unlocked dragon returns and default Terrorbird restores to equipped Dragon.
    CHECK(Has(g["Character"]["Mount"]["MountsUnlockedList"], "Mount_Dragon"));
    CHECK(g["Character"]["Mount"]["MountEquipped"] == "Mount_Dragon");
    // Idempotent: a second pass finds nothing missing (including the moved helm).
    CHECK(RestoreAfterBypass(merge.document, before).restored.empty());
    // Another character's record never applies.
    CHECK(RestoreAfterBypass(after, R"({"meta_data":{"char_guid":"0000"},"GameProgress":{}})").restored.empty());
    CHECK(RestoreAfterBypass("not json", before).restored.empty());

    // When Loadout slots are empty after a bypassed load, valid worn armor is restored directly
    // back into its original Loadout slot (so armor is never needlessly stripped); occupied Loadout
    // slots spill to Inventory -> PersonalInventory -> manual-splice backup.
    const std::string fullBefore = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":10,
      "GameProgress":{"Inventory":{"0":{"GUID":"i0","ItemData":"a"},"1":{"GUID":"i1","ItemData":"b"},"MaxSlotIndex":1},
        "PersonalInventory":{"0":{"GUID":"p0","ItemData":"c"},"MaxSlotIndex":1},
        "Loadout":{"0":{"GUID":"helm","ItemData":"h"},"1":{"GUID":"body","ItemData":"bd"},"MaxSlotIndex":11}}})";
    const std::string fullAfterEmpty = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":11,
      "GameProgress":{"Inventory":{"0":{"GUID":"i0","ItemData":"a"},"1":{"GUID":"i1","ItemData":"b"},"MaxSlotIndex":1},
        "PersonalInventory":{"0":{"GUID":"p0","ItemData":"c"},"MaxSlotIndex":1},
        "Loadout":{"MaxSlotIndex":11}}})";
    const auto keepArmorMerge = RestoreAfterBypass(fullAfterEmpty, fullBefore);
    const auto keepArmorOut = Json::parse(keepArmorMerge.document);
    CHECK(keepArmorOut["GameProgress"]["Loadout"]["0"]["GUID"] == "helm");
    CHECK(keepArmorOut["GameProgress"]["Loadout"]["1"]["GUID"] == "body");
    CHECK(keepArmorMerge.unplacedLoadout.empty());

    // When both Loadout slots are already occupied by other items, worn pieces spill to PersonalInventory then backup.
    const std::string fullAfter = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":11,
      "GameProgress":{"Inventory":{"0":{"GUID":"i0","ItemData":"a"},"1":{"GUID":"i1","ItemData":"b"},"MaxSlotIndex":1},
        "PersonalInventory":{"0":{"GUID":"p0","ItemData":"c"},"MaxSlotIndex":1},
        "Loadout":{"0":{"GUID":"other0","ItemData":"o0"},"1":{"GUID":"other1","ItemData":"o1"},"MaxSlotIndex":11}}})";
    const auto fullMerge = RestoreAfterBypass(fullAfter, fullBefore);
    const auto fullOut = Json::parse(fullMerge.document);
    // Slot 0 (helm) fits into PersonalInventory slot 1; slot 1 (body) overflows to manual-splice backup.
    CHECK(fullOut["GameProgress"]["PersonalInventory"]["1"]["GUID"] == "helm");
    CHECK(fullMerge.unplacedLoadout.size() == 1 && fullMerge.unplacedLoadout[0].slot == "1");
    const auto backupPath = SaveUnplacedLoadoutBackup(db, "B3ED6B3E4ED2CFE4F3807A8CF1630849", fullMerge.unplacedLoadout, fullBefore);
    CHECK(!backupPath.empty() && std::filesystem::exists(std::filesystem::u8path(backupPath)));
    CHECK(std::filesystem::exists(root / "bypassed-b3ed6b3e4ed2cfe4f3807a8cf1630849.splice-backup.json"));
    // Saving a second unplaced item merges into the existing backup without losing the first.
    const std::vector<UnplacedLoadoutItem> extra = {{"2", R"({"GUID":"ring","ItemData":"rg"})"}, fullMerge.unplacedLoadout[0]};
    SaveUnplacedLoadoutBackup(db, "B3ED6B3E4ED2CFE4F3807A8CF1630849", extra, fullBefore);
    {
        std::ifstream in(std::filesystem::u8path(backupPath));
        const auto saved = Json::parse(in);
        CHECK(saved["items"].size() == 2);
        CHECK(saved["items"][0]["Record"]["GUID"] == "body");
        CHECK(saved["items"][1]["Record"]["GUID"] == "ring");
    }

    // Record lifecycle.
    const std::string guid = "B3ED6B3E4ED2CFE4F3807A8CF1630849";
    CHECK(NoteBypassed(db).empty());                      // nothing supplied yet
    NoteSuppliedDocument(guid, before);
    CHECK(NoteBypassed(db) == "b3ed6b3e4ed2cfe4f3807a8cf1630849");
    NoteSuppliedDocument(guid, after);                    // a later bypass keeps the oldest copy
    NoteBypassed(db);
    const auto pending = PendingBypass(db, "b3ed6b3e4ed2cfe4f3807a8cf1630849");
    CHECK(pending && *pending == before);
    ClearBypass(db, guid);
    CHECK(!PendingBypass(db, guid));
    CHECK(!PendingBypass(db, "../escape"));

    // Monotonic progress retention & unlock annotation on normal saves (ProgressRetention.h).
    {
        const std::string prevSave = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":20,
          "GameProgress":{
            "Inventory":{"0":{"GUID":"g1","ItemData":"mod_axe"},"MaxSlotIndex":10},
            "Loadout":{"0":{"GUID":"g2","ItemData":"mod_helm"},"MaxSlotIndex":11},
            "Progress":{
              "BuildingsUnlocked":["bld_vanilla","bld_mod_wall","bld_uninstalled"],
              "BuildingPiecesNew":[],
              "BuildingsFavourited":["bld_mod_wall"],
              "RecipesUnlocked":["rec_1","rec_mod"],
              "ItemsPickedUp":["i1"],
              "SpellsUnlocked":["sp_1"],
              "PrayersUnlocked":["pr_1","pr_uninstalled"],
              "KilledOnceAIs":["boss_dragon"]
            },
            "Journal":{"UnlockedEntries":["j1","j2"],"UnreadEntries":[]},
            "RevealedFog":{"RevealedRegionsBitmap":15},
            "RevealedLandmarks":["lm1"],
            "MapCustomization":{"Pins":[{"Id":"home"}]},
            "Character":{"Mount":{"MountsUnlockedList":["mount_bird","mount_dragon"]}},
            "Prayer":{"SelectedPrayers":["pr_1","pr_unfavorited"]}
          }})";
        // Outgoing vanilla save drops building unlocks, favourites, fog bit, mount, and does not annotate held items.
        const std::string outgoingSave = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":21,
          "GameProgress":{
            "Inventory":{"0":{"GUID":"g1","ItemData":"mod_axe"},"MaxSlotIndex":10},
            "Loadout":{"0":{"GUID":"g2","ItemData":"mod_helm"},"MaxSlotIndex":11},
            "Progress":{
              "BuildingsUnlocked":["bld_vanilla"],
              "BuildingPiecesNew":["bld_mod_wall"],
              "BuildingsFavourited":[],
              "RecipesUnlocked":["rec_1"],
              "ItemsPickedUp":[],
              "SpellsUnlocked":[],
              "PrayersUnlocked":[],
              "KilledOnceAIs":[]
            },
            "Journal":{"UnlockedEntries":["j1"],"UnreadEntries":["j2"]},
            "RevealedFog":{"RevealedRegionsBitmap":1},
            "RevealedLandmarks":[],
            "MapCustomization":{"Pins":[]},
            "Character":{"Mount":{"MountsUnlockedList":["mount_bird"]}},
            "Prayer":{"SelectedPrayers":["pr_1"]}
          }})";
        // bld_uninstalled and pr_uninstalled are currently held in rssaves.kept-progress for a removed mod and must not be re-injected.
        const std::string keptProgress = R"({"BuildingsUnlocked":["bld_uninstalled"],"PrayersUnlocked":["pr_uninstalled"]})";
        const auto retained = RetainProgressOnSave(outgoingSave, prevSave, keptProgress);
        CHECK(!retained.document.empty() && !retained.retained.empty());
        const auto doc = Json::parse(retained.document);
        const auto& gp = doc["GameProgress"];
        CHECK(Has(gp["Progress"]["BuildingsUnlocked"], "bld_mod_wall"));
        CHECK(!Has(gp["Progress"]["BuildingsUnlocked"], "bld_uninstalled"));
        CHECK(!Has(gp["Progress"]["BuildingPiecesNew"], "bld_mod_wall")); // already acknowledged in prevSave
        CHECK(Has(gp["Progress"]["BuildingsFavourited"], "bld_mod_wall"));
        CHECK(Has(gp["Progress"]["RecipesUnlocked"], "rec_mod"));
        CHECK(Has(gp["Progress"]["ItemsPickedUp"], "mod_axe") && Has(gp["Progress"]["ItemsPickedUp"], "mod_helm") && Has(gp["Progress"]["ItemsPickedUp"], "i1"));
        CHECK(Has(gp["Progress"]["SpellsUnlocked"], "sp_1"));
        CHECK(Has(gp["Progress"]["PrayersUnlocked"], "pr_1") && !Has(gp["Progress"]["PrayersUnlocked"], "pr_uninstalled"));
        CHECK(!Has(gp["Prayer"]["SelectedPrayers"], "pr_unfavorited")); // the player removed this favorite
        CHECK(Has(gp["Progress"]["KilledOnceAIs"], "boss_dragon"));
        CHECK(Has(gp["Journal"]["UnlockedEntries"], "j2") && !Has(gp["Journal"]["UnreadEntries"], "j2"));
        CHECK(gp["RevealedFog"]["RevealedRegionsBitmap"] == 15);
        CHECK(Has(gp["RevealedLandmarks"], "lm1"));
        CHECK(gp["MapCustomization"]["Pins"].size() == 1);
        CHECK(Has(gp["Character"]["Mount"]["MountsUnlockedList"], "mount_dragon"));
        // Idempotent on second pass.
        CHECK(RetainProgressOnSave(retained.document, prevSave, keptProgress).document.empty());

        // Version-agnostic future fields: future save version (87) with unknown Progress unlock arrays
        // and unknown GameProgress sections are automatically retained if dropped on save.
        const std::string prevV87 = R"({"Version":87,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":30,
          "GameProgress":{"Progress":{"TitlesUnlocked":["title_founder"],"FutureNew":["ignore_me"]},
            "FutureGuildSystem":{"Rank":4,"UnlockedPerks":["p1"]}}})";
        const std::string outV87 = R"({"Version":87,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":31,
          "GameProgress":{"Progress":{"TitlesUnlocked":[],"FutureNew":[]}}})";
        const auto retainedV87 = RetainProgressOnSave(outV87, prevV87);
        CHECK(!retainedV87.document.empty());
        const auto docV87 = Json::parse(retainedV87.document);
        CHECK(Has(docV87["GameProgress"]["Progress"]["TitlesUnlocked"], "title_founder"));
        CHECK(docV87["GameProgress"]["Progress"]["FutureNew"].empty()); // transient *New list not re-added
        CHECK(docV87["GameProgress"]["FutureGuildSystem"]["Rank"] == 4);
    }

    // Saving successive XYZ waypoints must not concatenate them into an invalid vector.
    for (const auto& current : {Json::array({4,5,6}),Json::array({0,0,0})}) {
        Json old={{"meta_data",{{"char_guid","same"}}},{"GameProgress",{{"MapCustomization",{{"WaypointLocation",{1,2,3}},{"Pins",Json::array({{{"Id","old"}}})}}}}}};
        Json now=old;now["GameProgress"]["MapCustomization"]["WaypointLocation"]=current;
        now["GameProgress"]["MapCustomization"]["Pins"]=Json::array();
        for(int save=0;save<6;++save){
            const auto result=RetainProgressOnSave(now.dump(),old.dump());
            if(!result.document.empty())now=Json::parse(result.document);
            CHECK(now["GameProgress"]["MapCustomization"]["WaypointLocation"]==current);
            CHECK(now["GameProgress"]["MapCustomization"]["Pins"].size()==1);
            old=now;
        }
        old["GameProgress"]["MapCustomization"]["WaypointLocation"]=Json::array({1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18});
        const auto result=RetainProgressOnSave(now.dump(),old.dump());
        CHECK(result.document.empty());
    }
    {
        Json previous={{"meta_data",{{"char_guid","same"}}},{"GameProgress",{{"MapCustomization",{{"WaypointLocation",{0,0,0}}}}}}};
        for(int move=1;move<=6;++move){
            Json outgoing=previous;const auto expected=Json::array({move*100,move*-25,move+7});
            outgoing["GameProgress"]["MapCustomization"]["WaypointLocation"]=expected;
            const auto saved=RetainProgressOnSave(outgoing.dump(),previous.dump());
            previous=saved.document.empty()?outgoing:Json::parse(saved.document);
            CHECK(previous["GameProgress"]["MapCustomization"]["WaypointLocation"]==expected);
        }
    }
    for(const auto& invalid : {Json(nullptr),Json("1,2,3"),Json::object(),Json::array({1,2}),Json::array({1,2,3,4,5,6}),Json::array({1,true,3}),Json::array({1,"2",3}),Json::array({1.0,2.0,std::numeric_limits<double>::infinity()})}){
        CHECK(!PS::MapSaveData::ValidWaypoint(invalid));
        Json good={{"WaypointLocation",{0,0,0}},{"Pins",Json::array({{{"Id","keep"}}})}};
        const Json original=good;Json bad={{"WaypointLocation",invalid}};
        CHECK(PS::MapSaveData::MergeWaypoint(good,bad)==0&&good==original);
        CHECK(PS::MapSaveData::MergeWaypoint(bad,good)==1&&bad["WaypointLocation"]==good["WaypointLocation"]);
        Json missing=Json::object();CHECK(PS::MapSaveData::MergeWaypoint(missing,Json{{"WaypointLocation",invalid}})==0&&missing.empty());
    }
    {
        Json old={{"meta_data",{{"char_guid","same"}}},{"GameProgress",{{"MapCustomization",{{"WaypointLocation",{1,2,3,4,5,6}},{"Pins",Json::array({{{"Id","keep"}}})}}}}}};
        Json now={{"meta_data",{{"char_guid","same"}}},{"GameProgress",Json::object()}};
        const auto saved=RetainProgressOnSave(now.dump(),old.dump());CHECK(!saved.document.empty());
        const auto map=Json::parse(saved.document)["GameProgress"]["MapCustomization"];
        CHECK(!map.contains("WaypointLocation")&&map["Pins"].size()==1);
        const auto missingMap=Json::parse(RestoreAfterBypass(now.dump(),old.dump()).document)["GameProgress"]["MapCustomization"];
        CHECK(!missingMap.contains("WaypointLocation")&&missingMap["Pins"].size()==1);
        now["GameProgress"]["MapCustomization"]={{"WaypointLocation",{0,0,0}},{"Pins",Json::array()}};
        const auto bypass=RestoreAfterBypass(now.dump(),old.dump());
        const auto restored=Json::parse(bypass.document)["GameProgress"]["MapCustomization"];
        CHECK(restored["WaypointLocation"]==Json::array({0,0,0})&&restored["Pins"].size()==1);
        old["GameProgress"]["MapCustomization"]["WaypointLocation"]=Json::array({9,8,7});
        now["GameProgress"]["MapCustomization"]["WaypointLocation"]=Json::array({1,2,3,4,5,6});
        const auto repaired=RetainProgressOnSave(now.dump(),old.dump());
        CHECK(Json::parse(repaired.document)["GameProgress"]["MapCustomization"]["WaypointLocation"]==Json::array({9,8,7}));
        old["meta_data"]["char_guid"]="other";
        CHECK(RetainProgressOnSave(now.dump(),old.dump()).document.empty());
    }
    std::cout << "Bypass restore checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
