// Save Bypass restore: unaffected progress from before a bypassed load returns in the next save.
#include "BypassRestore.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <iostream>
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
      "GameProgress":{"Version":86,"Character":{"Playtime_wall":100.5},
        "Inventory":{"5":{"GUID":"keep","ItemData":"a"},"96":{"GUID":"kit","ItemData":"k","Count":44},
                     "106":{"GUID":"rifle","ItemData":"r","AddedToInventoryTimestamp":6.3931602373069005e+17},"MaxSlotIndex":188},
        "PersonalInventory":{"MaxSlotIndex":0},
        "Loadout":{"0":{"GUID":"helm","ItemData":"h"},"7":{"PlayerInventoryItemIndex":106},"MaxSlotIndex":11},
        "Progress":{"RecipesUnlocked":["r1","r2","r3"],"ItemsPickedUp":["i1","i2"],"KilledOnceAIs":["boss"]},
        "QuestProgress":{"Quests":[{"QuestId":"main","QuestState":2,"QuestInts":[],"QuestBools":[{"QuestVariableName":"HasBed","QuestVariableValue":true}]},
                                   {"QuestId":"side","QuestState":0,"QuestInts":[],"QuestBools":[]}],
                         "QuestLocations":[{"QuestLocationId":"loc","QuestLocationsState":true}]},
        "RevealedFog":{"RevealedRegionsBitmap":135},
        "Skills":{"Skills":[{"Id":"att","Xp":500}]},
        "Journal":{"UnlockedEntries":["j1","j2"],"UnreadEntries":["j2"],"RuneSchemaOwnership":["{\"Entries\":[1,2,3]}"]},
        "MapCustomization":{"Pins":[{"Id":"p"}]}}})";
    // The save after the bypass: defaults past the failing section, plus what happened this session.
    const std::string after = R"({"Version":86,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},"SaveCount":542,
      "GameProgress":{"Version":86,"Character":{"Playtime_wall":160.0},
        "Inventory":{"5":{"GUID":"keep","ItemData":"a"},"20":{"GUID":"new","ItemData":"n"},"MaxSlotIndex":95},
        "PersonalInventory":{"MaxSlotIndex":0},
        "Loadout":{"0":{"GUID":"armour","ItemData":"x"},"MaxSlotIndex":11},
        "Progress":{"RecipesUnlocked":["r1","r9"],"ItemsPickedUp":[],"KilledOnceAIs":[]},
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
    // Inventory: lost items return at their old slots; nothing duplicated; session item kept.
    CHECK(g["Inventory"].contains("96") && g["Inventory"]["96"]["GUID"] == "kit");
    CHECK(g["Inventory"].contains("106") && g["Inventory"]["106"]["GUID"] == "rifle");
    CHECK(g["Inventory"]["20"]["GUID"] == "new");
    CHECK(g["Inventory"].size() == 5 && g["Inventory"]["MaxSlotIndex"] == 106);
    CHECK(g["Inventory"].items().begin().key() == "5");
    // Loadout is the affected data: it stays as saved (the old rifle slot is not re-equipped).
    CHECK(!g["Loadout"].contains("7") && g["Loadout"]["0"]["GUID"] == "armour");
    // Character and scalars stay as saved.
    CHECK(g["Character"]["Playtime_wall"] == 160.0 && out["SaveCount"] == 542);
    // Unions.
    CHECK(Has(g["Progress"]["RecipesUnlocked"], "r2") && Has(g["Progress"]["RecipesUnlocked"], "r9"));
    CHECK(g["Progress"]["RecipesUnlocked"].size() == 4);
    CHECK(Has(g["Progress"]["KilledOnceAIs"], "boss") && g["Progress"]["ItemsPickedUp"].size() == 2);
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
    // Idempotent: a second pass finds nothing missing.
    CHECK(RestoreAfterBypass(merge.document, before).restored.empty());
    // Another character's record never applies.
    CHECK(RestoreAfterBypass(after, R"({"meta_data":{"char_guid":"0000"},"GameProgress":{}})").restored.empty());
    CHECK(RestoreAfterBypass("not json", before).restored.empty());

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

    std::cout << "Bypass restore checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
