// Loadout retry: unequipping inventory-referenced loadout slots and the refused-load record.
#include "LoadoutRetry.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace saves::native;
#define CHECK(expression) do { if (!(expression)) throw std::runtime_error("Check failed: " #expression); } while (false)

int main(int argc, char** argv) try {
    CHECK(argc >= 2);
    const auto root = std::filesystem::u8path(argv[1]);
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto sections = (root / "J4SSaves.sqlite3").u8string();
    const std::string db(sections.begin(), sections.end());

    const std::string document = R"({"SaveCount":5,"meta_data":{"char_guid":"B3ED6B3E4ED2CFE4F3807A8CF1630849"},
        "GameProgress":{"Inventory":{"106":{"GUID":"r","ItemData":"rifle"},"185":{"GUID":"b","ItemData":"bb","Count":9}},
        "Loadout":{"0":{"GUID":"h","ItemData":"helm","Durability":5},"7":{"PlayerInventoryItemIndex":106},
                   "8":{"PlayerInventoryItemIndex":106},"9":{"PlayerInventoryItemIndex":185},"MaxSlotIndex":11}}})";
    auto pass = UnequipInventoryLoadout(document);
    CHECK(pass.slots.size() == 3 && pass.slots[0] == "7" && pass.slots[2] == "9");
    CHECK(pass.document.find("PlayerInventoryItemIndex") == std::string::npos);
    CHECK(pass.document.find("\"helm\"") != std::string::npos);          // worn item kept
    CHECK(pass.document.find("\"rifle\"") != std::string::npos);         // inventory untouched
    CHECK(pass.document.find("\"MaxSlotIndex\":11") != std::string::npos);
    CHECK(UnequipInventoryLoadout(pass.document).slots.empty());         // nothing left to unequip
    CHECK(UnequipInventoryLoadout("{\"GameProgress\":{}}").slots.empty());
    CHECK(UnequipInventoryLoadout("not json \"Loadout\"").slots.empty());

    const std::string guid = "B3ED6B3E4ED2CFE4F3807A8CF1630849";
    CHECK(NoteRefused(db) == Refusal::None);                             // nothing supplied yet
    NoteSupplied(guid, false);
    CHECK(NoteRefused(db) == Refusal::Recorded);
    CHECK(std::filesystem::exists(root / "refused-loads.txt"));
    CHECK(!TakeRefused(db, "OTHERCHARACTER"));
    CHECK(TakeRefused(db, "b3ed6b3e4ed2cfe4f3807a8cf1630849"));          // case-insensitive, once
    CHECK(!TakeRefused(db, guid));
    CHECK(!std::filesystem::exists(root / "refused-loads.txt"));
    NoteSupplied(guid, true);                                            // the unequipped retry
    CHECK(NoteRefused(db) == Refusal::RetryFailed);
    CHECK(!TakeRefused(db, guid));                                       // no endless retries
    NoteSupplied(guid, false);                                           // the character list reloads it
    CHECK(NoteRefused(db) == Refusal::RetryFailed);                      // still one retry per session
    CHECK(!TakeRefused(db, guid));
    NoteSupplied("bad id!", false);
    CHECK(NoteRefused(db) == Refusal::None);

    std::cout << "Loadout retry checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
