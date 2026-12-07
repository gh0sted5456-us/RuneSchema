// Loadout retry: unequipping inventory-referenced loadout slots, moving worn gear to storage, and 2-stage refusal tracking.
#include "LoadoutRetry.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace saves::native;
using Json = nlohmann::ordered_json;
#define CHECK(expression) do { if (!(expression)) throw std::runtime_error("Check failed: " #expression); } while (false)

int main(int argc, char** argv) try {
    CHECK(argc >= 2);
    const auto root = std::filesystem::u8path(argv[1]);
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto sections = (root / "J4SSaves.sqlite3").u8string();
    const std::string db(sections.begin(), sections.end());

    const std::string document = R"({"SaveCount":5,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},
        "GameProgress":{"Inventory":{"106":{"GUID":"r","ItemData":"rifle"},"185":{"GUID":"b","ItemData":"bb","Count":9},"MaxSlotIndex":185},
        "PersonalInventory":{"MaxSlotIndex":0},
        "Loadout":{"0":{"GUID":"h","ItemData":"helm","Durability":5},"7":{"PlayerInventoryItemIndex":106},
                   "8":{"PlayerInventoryItemIndex":106},"9":{"PlayerInventoryItemIndex":185},"MaxSlotIndex":11}}})";
    auto pass = UnequipInventoryLoadout(document);
    CHECK(pass.slots.size() == 3 && pass.slots[0] == "7" && pass.slots[2] == "9");
    CHECK(pass.itemDetails.size() == 3 && pass.itemDetails[0].find("MagicAmmo1 (#7)") != std::string::npos && pass.itemDetails[0].find("rifle") != std::string::npos);
    CHECK(pass.document.find("PlayerInventoryItemIndex") == std::string::npos);
    CHECK(pass.document.find("\"helm\"") != std::string::npos);          // worn item kept in Stage 1
    CHECK(pass.document.find("\"rifle\"") != std::string::npos);         // inventory untouched
    CHECK(pass.document.find("\"MaxSlotIndex\":11") != std::string::npos);
    CHECK(UnequipInventoryLoadout(pass.document).slots.empty());         // nothing left for Stage 1
    CHECK(UnequipInventoryLoadout("{\"GameProgress\":{}}").slots.empty());
    CHECK(UnequipInventoryLoadout("not json \"Loadout\"").slots.empty());

    // Stage 2: moves worn Loadout pieces into Inventory first, then PersonalInventory, and returns overflow for backup.
    auto stage2 = UnequipAllLoadout(document);
    CHECK(stage2.movedToInventory == 1 && stage2.movedToPersonal == 0 && stage2.unplaced.empty());
    CHECK(!stage2.itemDetails.empty() && stage2.itemDetails[0].find("Head (#0)") != std::string::npos && stage2.itemDetails[0].find("helm") != std::string::npos);
    // Stage 2 also clears malformed loadout entries that could otherwise keep refusing the load.
    {
        const std::string malformed = R"({"SaveCount":5,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},
            "GameProgress":{"Inventory":{"MaxSlotIndex":0},"PersonalInventory":{"MaxSlotIndex":0},
            "Loadout":{"0":{"NotItemData":123},"MaxSlotIndex":11}}})";
        auto malformedPass = UnequipAllLoadout(malformed);
        CHECK(malformedPass.malformedCleared == 1 && malformedPass.slots.size() == 1 && malformedPass.slots[0] == "0");
        const auto parsedMalformed = Json::parse(malformedPass.document);
        CHECK(!parsedMalformed["GameProgress"]["Loadout"].contains("0"));
    }
    {
        const auto parsed = Json::parse(stage2.document);
        CHECK(!parsed["GameProgress"]["Loadout"].contains("0"));
        CHECK(!parsed["GameProgress"]["Loadout"].contains("7"));
        CHECK(parsed["GameProgress"]["Inventory"]["0"]["GUID"] == "h");
        CHECK(parsed["GameProgress"]["Loadout"]["MaxSlotIndex"] == 11);
    }

    // Full Inventory -> PersonalInventory fallback -> unplaced overflow for manual-splice backup.
    const std::string tight = R"({"SaveCount":5,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},
        "GameProgress":{"Inventory":{"0":{"GUID":"i0","ItemData":"a"},"MaxSlotIndex":0},
        "PersonalInventory":{"MaxSlotIndex":0},
        "Loadout":{"0":{"GUID":"h","ItemData":"helm"},"1":{"GUID":"c","ItemData":"cape"},"MaxSlotIndex":11}}})";
    auto tightPass = UnequipAllLoadout(tight);
    CHECK(tightPass.movedToInventory == 0 && tightPass.movedToPersonal == 1 && tightPass.unplaced.size() == 1);
    CHECK(tightPass.unplaced[0].slot == "1");
    {
        const auto parsed = Json::parse(tightPass.document);
        CHECK(parsed["GameProgress"]["PersonalInventory"]["0"]["GUID"] == "h");
        CHECK(!parsed["GameProgress"]["Loadout"].contains("0") && !parsed["GameProgress"]["Loadout"].contains("1"));
    }

    // 2-stage refusal escalation: None -> References -> AllLoadout -> RetryFailed.
    const std::string guid = "B3ED6B3E4ED2CFE4F3807A8CF1630849";
    CHECK(NoteRefused(db) == Refusal::None);                             // nothing supplied yet
    NoteSupplied(guid, RetryStage::None);
    CHECK(NoteRefused(db) == Refusal::Recorded);
    CHECK(std::filesystem::exists(root / "refused-loads.txt"));
    CHECK(TakeRefusedStage(db, "OTHERCHARACTER") == RetryStage::None);
    CHECK(TakeRefusedStage(db, "b3ed6b3e4ed2cfe4f3807a8cf1630849") == RetryStage::References); // case-insensitive, once
    CHECK(!TakeRefused(db, guid));
    CHECK(!std::filesystem::exists(root / "refused-loads.txt"));
    NoteSupplied(guid, RetryStage::References);                          // Stage 1 retry was also refused
    CHECK(NoteRefused(db) == Refusal::Recorded);
    CHECK(TakeRefusedStage(db, guid) == RetryStage::AllLoadout);         // escalates to Stage 2
    NoteSupplied(guid, RetryStage::AllLoadout);                          // Stage 2 retry was also refused
    CHECK(NoteRefused(db) == Refusal::RetryFailed);
    CHECK(!TakeRefused(db, guid));                                       // no endless retries
    NoteSupplied(guid, RetryStage::None);                                // character list reloads it
    CHECK(NoteRefused(db) == Refusal::RetryFailed);                      // still capped for this session
    CHECK(!TakeRefused(db, guid));
    NoteSupplied("bad id!", false);
    CHECK(NoteRefused(db) == Refusal::None);

    std::cout << "Loadout retry checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
