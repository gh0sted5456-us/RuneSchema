#include "LoadoutRetry.h"
#include "NativeSaveJson.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>

namespace saves::native {
namespace {
using Json = nlohmann::ordered_json;
using Db = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
using Stmt = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;
constexpr auto loadoutPath = "$.GameProgress.Loadout";

Db Memory() {
    sqlite3* raw = nullptr;
    const auto opened = sqlite3_open(":memory:", &raw);
    Db db(raw, sqlite3_close);
    Require(opened == SQLITE_OK, "loadout pass unavailable");
    return db;
}
Stmt Prepare(sqlite3* db, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    Require(sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) == SQLITE_OK, "loadout pass unavailable");
    return Stmt(raw, sqlite3_finalize);
}
void Bind(sqlite3_stmt* s, int index, std::string_view text) {
    Require(sqlite3_bind_text(s, index, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT) == SQLITE_OK,
            "loadout pass unavailable");
}
std::string Column(sqlite3_stmt* s, int column) {
    const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(s, column));
    return data ? std::string(data, sqlite3_column_bytes(s, column)) : std::string{};
}
std::string Fold(std::string_view character) {
    std::string out(character);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}
bool ValidCharacter(std::string_view character) {
    return !character.empty() && character.size() <= 64 &&
           std::all_of(character.begin(), character.end(), [](unsigned char c) { return std::isalnum(c) != 0; });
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
void CollectGuids(const Json& container, std::set<std::string>& guids) {
    if (!container.is_object()) return;
    for (const auto& [key, value] : container.items())
        if (const auto* guid = Child(value, "GUID"); guid && guid->is_string()) guids.insert(guid->get<std::string>());
}
std::int64_t MaxSlot(const Json& container) {
    std::int64_t highest = -1;
    if (const auto* max = Child(container, "MaxSlotIndex"); max && max->is_number_integer())
        highest = max->get<std::int64_t>();
    for (const auto& [key, value] : container.items())
        if (key != "MaxSlotIndex") try { highest = std::max<std::int64_t>(highest, std::stoll(key)); } catch (...) {}
    return highest;
}
void OrderSlots(Json& container, std::int64_t highest) {
    Json ordered = Json::object();
    std::vector<std::pair<std::int64_t, std::string>> keys;
    for (const auto& [key, value] : container.items())
        if (key != "MaxSlotIndex") try { keys.emplace_back(std::stoll(key), key); } catch (...) { keys.emplace_back(INT64_MAX, key); }
    std::sort(keys.begin(), keys.end());
    for (const auto& [number, key] : keys) ordered[key] = container[key];
    ordered["MaxSlotIndex"] = highest;
    container = std::move(ordered);
}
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
            OrderSlots(container, MaxSlot(container));
            return true;
        }
    }
    return false;
}
std::filesystem::path RefusedFile(const std::string& sections) {
    return std::filesystem::u8path(sections).parent_path() / "refused-loads.txt";
}
struct RefusedEntry {
    std::string character;
    RetryStage stage = RetryStage::References;
};
std::vector<RefusedEntry> ReadRefused(const std::filesystem::path& file) {
    std::vector<RefusedEntry> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && out.size() < 256;) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        RetryStage stage = RetryStage::References;
        if (const auto colon = line.find(':'); colon != line.npos) {
            const auto suffix = line.substr(colon + 1);
            line.resize(colon);
            if (suffix == "all") stage = RetryStage::AllLoadout;
        }
        if (ValidCharacter(line)) out.push_back({Fold(line), stage});
    }
    return out;
}
void WriteRefused(const std::filesystem::path& file, const std::vector<RefusedEntry>& entries) {
    std::error_code error;
    if (entries.empty()) { std::filesystem::remove(file, error); return; }
    const auto temporary = file.string() + ".incoming";
    {
        std::ofstream out(temporary, std::ios::trunc);
        for (const auto& entry : entries)
            out << entry.character << (entry.stage == RetryStage::AllLoadout ? ":all" : "") << '\n';
        Require(static_cast<bool>(out), "refused-load record could not be written");
    }
    std::filesystem::rename(temporary, file, error);
    if (error) {
        std::filesystem::remove(file, error);
        error.clear();
        std::filesystem::rename(temporary, file, error);
    }
    Require(!error, "refused-load record could not be replaced");
}
std::mutex gate;
std::string lastSupplied;
RetryStage lastStage = RetryStage::None;
// Highest retry stage already supplied per character in this process, so a reload loop can never spin.
std::map<std::string, RetryStage> retriedThisSession;
}

std::string LoadoutSlotLabel(const std::string& key) {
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
std::string InventoryItemDataAt(const Json* inventory, std::int64_t idx) {
    if (!inventory || !inventory->is_object() || idx < 0) return {};
    const auto* rec = Child(*inventory, std::to_string(idx).c_str());
    if (!rec || !rec->is_object()) return {};
    const auto* itemData = Child(*rec, "ItemData");
    return itemData && itemData->is_string() ? itemData->get<std::string>() : std::string{};
}
LoadoutPass UnequipInventoryLoadout(std::string_view document) {
    LoadoutPass pass{std::string(document), {}};
    if (document.find("\"Loadout\"") == document.npos) return pass;
    auto db = Memory();
    auto check = Prepare(db.get(), "SELECT json_valid(?1) AND json_type(?1, ?2) = 'object'");
    Bind(check.get(), 1, document);
    Bind(check.get(), 2, loadoutPath);
    if (sqlite3_step(check.get()) != SQLITE_ROW || sqlite3_column_int(check.get(), 0) != 1) return pass;
    auto each = Prepare(db.get(), R"SQL(
        SELECT slot.key, json_extract(slot.value, '$.PlayerInventoryItemIndex') FROM json_each(?1, ?2) AS slot
        WHERE slot.type = 'object' AND json_type(slot.value, '$.PlayerInventoryItemIndex') = 'integer'
          AND (SELECT count(*) FROM json_each(slot.value) AS field) = 1
        ORDER BY CAST(slot.key AS INTEGER))SQL");
    Bind(each.get(), 1, document);
    Bind(each.get(), 2, loadoutPath);
    std::vector<std::pair<std::string, std::int64_t>> slotRefs;
    while (sqlite3_step(each.get()) == SQLITE_ROW) {
        const auto slotKey = Column(each.get(), 0);
        const auto invIdx = sqlite3_column_int64(each.get(), 1);
        pass.slots.push_back(slotKey);
        slotRefs.emplace_back(slotKey, invIdx);
    }
    if (pass.slots.empty()) return pass;
    const auto parsedForDiag = Json::parse(document.begin(), document.end(), nullptr, false);
    const Json* invForDiag = nullptr;
    if (!parsedForDiag.is_discarded() && parsedForDiag.is_object()) {
        if (const auto* gp = Child(parsedForDiag, "GameProgress"); gp && gp->is_object())
            invForDiag = Child(*gp, "Inventory");
    }
    for (const auto& [slotKey, invIdx] : slotRefs) {
        const auto itemId = InventoryItemDataAt(invForDiag, invIdx);
        pass.itemDetails.push_back(LoadoutSlotLabel(slotKey) + " -> Inventory #" + std::to_string(invIdx) +
                                   (itemId.empty() ? std::string{} : (" (" + itemId + ")")));
    }
    std::string current(document);
    for (const auto& slot : pass.slots) {
        auto remove = Prepare(db.get(), "SELECT json_remove(?1, ?2)");
        Bind(remove.get(), 1, current);
        const auto path = std::string(loadoutPath) + ".\"" + slot + "\"";
        Bind(remove.get(), 2, path);
        Require(sqlite3_step(remove.get()) == SQLITE_ROW, "loadout slot could not be unequipped");
        current = Column(remove.get(), 0);
        Require(!current.empty(), "loadout slot could not be unequipped");
    }
    pass.document = std::move(current);
    return pass;
}

LoadoutPass UnequipAllLoadout(std::string_view document) {
    LoadoutPass pass{std::string(document), {}};
    if (document.find("\"Loadout\"") == document.npos) return pass;
    auto root = Json::parse(document.begin(), document.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) return pass;
    auto* progress = Child(root, "GameProgress");
    if (!progress || !progress->is_object()) return pass;
    auto* loadout = Child(*progress, "Loadout");
    if (!loadout || !loadout->is_object()) return pass;

    auto* inventory = Child(*progress, "Inventory");
    auto* personal = Child(*progress, "PersonalInventory");
    std::set<std::string> present;
    if (inventory) CollectGuids(*inventory, present);
    if (personal) CollectGuids(*personal, present);

    std::vector<std::pair<std::int64_t, std::string>> slots;
    for (const auto& [key, value] : loadout->items()) {
        if (key == "MaxSlotIndex") continue;
        try { slots.emplace_back(std::stoll(key), key); } catch (...) { slots.emplace_back(INT64_MAX, key); }
    }
    std::sort(slots.begin(), slots.end());

    std::vector<std::string> toErase;
    for (const auto& [number, key] : slots) {
        const auto& value = (*loadout)[key];
        if (!value.is_object()) {
            toErase.push_back(key);
            pass.slots.push_back(key);
            ++pass.malformedCleared;
            pass.itemDetails.push_back(LoadoutSlotLabel(key) + " [malformed non-object loadout entry cleared]");
            continue;
        }
        const auto* refIndex = Child(value, "PlayerInventoryItemIndex");
        if (value.size() == 1 && refIndex && refIndex->is_number_integer()) {
            const auto invIdx = refIndex->get<std::int64_t>();
            const auto itemId = InventoryItemDataAt(inventory, invIdx);
            toErase.push_back(key);
            pass.slots.push_back(key);
            pass.itemDetails.push_back(LoadoutSlotLabel(key) + " -> Inventory #" + std::to_string(invIdx) +
                                       (itemId.empty() ? std::string{} : (" (" + itemId + ")")));
            continue;
        }
        const auto* itemData = Child(value, "ItemData");
        if (!itemData || !itemData->is_string() || itemData->get<std::string>().empty()) {
            toErase.push_back(key);
            pass.slots.push_back(key);
            ++pass.malformedCleared;
            pass.itemDetails.push_back(LoadoutSlotLabel(key) + " [malformed loadout entry missing ItemData cleared]");
            continue;
        }
        const std::string itemId = itemData->get<std::string>();
        const auto* guid = Child(value, "GUID");
        const std::string itemGuid = guid && guid->is_string() ? guid->get<std::string>() : std::string{};
        std::string dest = "already in inventory/storage";
        if (itemGuid.empty() || !present.count(itemGuid)) {
            if (inventory && PlaceIntoFreeSlot(*inventory, value)) {
                if (!itemGuid.empty()) present.insert(itemGuid);
                ++pass.movedToInventory;
                dest = "moved to Inventory";
            } else if (personal && PlaceIntoFreeSlot(*personal, value)) {
                if (!itemGuid.empty()) present.insert(itemGuid);
                ++pass.movedToPersonal;
                dest = "moved to Personal Storage";
            } else {
                pass.unplaced.push_back({key, value.dump()});
                dest = "backed up to Recovery Vault / unplaced-loadout";
            }
        }
        pass.itemDetails.push_back(LoadoutSlotLabel(key) + " (" + itemId + ") -> " + dest);
        toErase.push_back(key);
        pass.slots.push_back(key);
    }
    if (toErase.empty()) return pass;
    for (const auto& key : toErase) loadout->erase(key);
    pass.document = root.dump();
    return pass;
}

void NoteSupplied(std::string_view character, RetryStage stage) {
    std::lock_guard lock(gate);
    lastSupplied = ValidCharacter(character) ? Fold(character) : std::string{};
    lastStage = lastSupplied.empty() ? RetryStage::None : stage;
    if (!lastSupplied.empty() && stage != RetryStage::None) {
        auto& highest = retriedThisSession[lastSupplied];
        if (static_cast<int>(stage) > static_cast<int>(highest)) highest = stage;
    }
}

void NoteSupplied(std::string_view character, bool retried) {
    NoteSupplied(character, retried ? RetryStage::AllLoadout : RetryStage::None);
}

Refusal NoteRefused(const std::string& sections) {
    std::lock_guard lock(gate);
    if (lastSupplied.empty()) return Refusal::None;
    const auto prior = retriedThisSession.count(lastSupplied) ? retriedThisSession[lastSupplied] : RetryStage::None;
    const auto effective = static_cast<int>(lastStage) > static_cast<int>(prior) ? lastStage : prior;
    if (effective == RetryStage::AllLoadout) return Refusal::RetryFailed;
    const auto nextStage = effective == RetryStage::None ? RetryStage::References : RetryStage::AllLoadout;
    const auto file = RefusedFile(sections);
    auto entries = ReadRefused(file);
    auto found = std::find_if(entries.begin(), entries.end(), [&](const RefusedEntry& e) { return e.character == lastSupplied; });
    if (found == entries.end()) entries.push_back({lastSupplied, nextStage});
    else found->stage = nextStage;
    WriteRefused(file, entries);
    return Refusal::Recorded;
}

RetryStage TakeRefusedStage(const std::string& sections, std::string_view character) {
    if (!ValidCharacter(character)) return RetryStage::None;
    std::lock_guard lock(gate);
    const auto file = RefusedFile(sections);
    auto entries = ReadRefused(file);
    const auto key = Fold(character);
    const auto found = std::find_if(entries.begin(), entries.end(), [&](const RefusedEntry& e) { return e.character == key; });
    if (found == entries.end()) return RetryStage::None;
    const auto stage = found->stage;
    entries.erase(found);
    WriteRefused(file, entries);
    return stage;
}

bool TakeRefused(const std::string& sections, std::string_view character) {
    return TakeRefusedStage(sections, character) != RetryStage::None;
}
}
