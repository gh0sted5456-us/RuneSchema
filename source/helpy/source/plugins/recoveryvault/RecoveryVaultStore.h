#pragma once
// Shared SQLite + sidecar store reader/retirer for RuneSchema.RecoveryVault.
// Reads RSSaves' J4SSaves.sqlite3 (rssaves.kept-items, j4ssaves.kept-skills, rssaves.kept-progress),
// Save Bypass unplaced-loadout-<guid>.json files, and worlds/kept-buildings/*.json.
// Retires claimed items atomically with optimistic revision checking matching source/rssaves/src/Store.cpp.

#include <winsqlite/winsqlite3.h>
#include <nlohmann/json.hpp>
#include "RSSavesWorldStore.h"
#include "CrossPlatformSaveConverter.h"
#include "Runtime/WorldBuildingSavePreflight.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace PS::RecoveryVault {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr int ApplicationId = 0x4a345353;
inline constexpr std::string_view KeptItemsOwner = "rssaves.kept-items";
inline constexpr std::string_view KeptSkillsOwner = "j4ssaves.kept-skills";
inline constexpr std::string_view KeptProgressOwner = "rssaves.kept-progress";

enum class ItemSource { KeptItems, UnplacedLoadout };

struct VaultItem {
    ItemSource Source = ItemSource::KeptItems;
    std::size_t Index = 0; // Index inside the source array at scan time
    std::string Section;   // Inventory / PersonalInventory / Loadout
    std::string Slot;
    std::string ItemData;  // PersistenceID
    std::string Guid;      // Optional item instance GUID
    int Count = 1;
    double Durability = 1.0;
    Json RawEntry;         // Exact entry from kept-items or unplaced-loadout
};

struct VaultItemKey {
    ItemSource Source = ItemSource::KeptItems;
    std::size_t Index = 0;
    std::string Guid;
    std::string ItemData;
};

struct CharacterVault {
    std::string Guid;        // 32-char lowercase hex
    std::string DisplayName; // Resolved from local saves/portable mirror if available
    std::int64_t ItemsRevision = 0;
    std::vector<VaultItem> Items;
    std::vector<std::pair<std::string, std::int64_t>> Skills;
    Json Progress = Json::object();
    std::size_t ProgressTotal() const {
        std::size_t total = 0;
        if (Progress.is_object())
            for (const auto& [k, v] : Progress.items())
                if (v.is_array()) total += v.size();
        return total;
    }
};

struct WorldKeptSummary {
    std::string Slot;
    std::size_t PieceCount = 0;
};

struct VaultSnapshot {
    std::vector<CharacterVault> Characters;
    std::vector<WorldKeptSummary> WorldBuildings;
    std::string Error;
};

inline std::string NormalizeGuid(std::string_view raw) {
    std::string out;
    out.reserve(32);
    for (unsigned char c : raw) {
        if (c == '-') continue;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) out.push_back(static_cast<char>(c));
        else if (c >= 'A' && c <= 'F') out.push_back(static_cast<char>(c + ('a' - 'A')));
        else return {};
    }
    return out.size() == 32 ? out : std::string{};
}

inline int ExtractCount(const Json& record) {
    if (!record.is_object()) return 1;
    for (const auto* key : {"Count", "StackSize", "Quantity", "Amount"}) {
        if (record.contains(key) && record[key].is_number()) {
            const int v = static_cast<int>(record[key].get<double>());
            if (v >= 1 && v <= 10000) return v;
        }
    }
    return 1;
}

inline double ExtractDurability(const Json& record) {
    if (!record.is_object()) return 1.0;
    for (const auto* key : {"DurabilityPercentage", "Durability"}) {
        if (record.contains(key) && record[key].is_number()) {
            const double v = record[key].get<double>();
            if (v >= 0.0 && v <= 1.0) return v;
            if (v > 1.0 && v <= 100.0) return v / 100.0;
        }
    }
    return 1.0;
}

inline std::map<std::string, std::string> DiscoverCharacterNames(const fs::path& j4sRoot) {
    std::map<std::string, std::string> names;
    auto inspectDir = [&](const fs::path& dir) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return;
        std::size_t scanned = 0;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (++scanned > 128) break;
            if (!entry.is_regular_file() || entry.path().extension() != L".json") continue;
            if (entry.file_size(ec) > 8 * 1024 * 1024) continue;
            try {
                std::ifstream in(entry.path(), std::ios::binary);
                if (!in) continue;
                const auto doc = Json::parse(in, nullptr, false);
                if (!doc.is_object() || !doc.contains("meta_data") || !doc["meta_data"].is_object()) continue;
                const auto& meta = doc["meta_data"];
                const auto guid = NormalizeGuid(meta.value("char_guid", std::string{}));
                if (guid.empty()) continue;
                std::string charName;
                if (meta.contains("char_name") && meta["char_name"].is_string())
                    charName = meta["char_name"].get<std::string>();
                if (charName.empty())
                    charName = RSSavesWorldStore::WideToUtf8(entry.path().stem().wstring());
                if (!charName.empty()) names.try_emplace(guid, std::move(charName));
            } catch (...) {}
        }
    };
    inspectDir(PS::RSSavesRoot::LocalSaveCharactersDir(j4sRoot));
    inspectDir(j4sRoot / L"saves");
    inspectDir(j4sRoot / L"portable");
    // Also discover character names from WinGdkNative.sqlite3 (Game Pass native journal)
    const auto gpDbPath = j4sRoot / L"WinGdkNative.sqlite3";
    std::error_code ec;
    if (fs::is_regular_file(gpDbPath, ec)) {
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(gpDbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK && rawDb) {
            std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
            sqlite3_busy_timeout(rawDb, 150);
            sqlite3_stmt* rawStmt = nullptr;
            if (sqlite3_prepare_v2(rawDb, "SELECT character, payload FROM native_characters", -1, &rawStmt, nullptr) == SQLITE_OK && rawStmt) {
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(rawStmt, sqlite3_finalize);
                while (sqlite3_step(rawStmt) == SQLITE_ROW) {
                    const auto* cPtr = reinterpret_cast<const char*>(sqlite3_column_text(rawStmt, 0));
                    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(rawStmt, 1));
                    const int pLen = sqlite3_column_bytes(rawStmt, 1);
                    if (!cPtr || !pPtr || pLen <= 0) continue;
                    const auto guid = NormalizeGuid(cPtr);
                    if (guid.empty() || names.contains(guid)) continue;
                    const auto doc = Json::parse(pPtr, pPtr + pLen, nullptr, false);
                    if (doc.is_object() && doc.contains("meta_data") && doc["meta_data"].is_object()) {
                        const auto& meta = doc["meta_data"];
                        std::string charName;
                        if (meta.contains("char_name") && meta["char_name"].is_string())
                            charName = meta["char_name"].get<std::string>();
                        if (!charName.empty()) names.try_emplace(guid, std::move(charName));
                    }
                }
            }
        } else if (rawDb) {
            sqlite3_close(rawDb);
        }
    }
    return names;
}

inline VaultSnapshot ScanVault(const fs::path& j4sRoot) {
    VaultSnapshot snap;
    if (j4sRoot.empty()) return snap;
    std::map<std::string, CharacterVault> byGuid;
    auto getOrMake = [&](const std::string& guid) -> CharacterVault& {
        auto& cv = byGuid[guid];
        if (cv.Guid.empty()) cv.Guid = guid;
        return cv;
    };

    // 1. Read kept sections from RSSaves.sqlite3 (auto-migrates or falls back to J4SSaves.sqlite3)
    const auto dbPath = PS::RSSavesRoot::DatabaseFile(j4sRoot);
    std::error_code ec;
    if (fs::is_regular_file(dbPath, ec)) {
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(dbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK && rawDb) {
            std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
            sqlite3_busy_timeout(rawDb, 200);
            sqlite3_stmt* rawStmt = nullptr;
            const char* sql =
                "SELECT character, owner, revision, payload FROM sections "
                "WHERE owner IN ('rssaves.kept-items', 'j4ssaves.kept-skills', 'rssaves.kept-progress') "
                "ORDER BY character, owner";
            if (sqlite3_prepare_v2(rawDb, sql, -1, &rawStmt, nullptr) == SQLITE_OK && rawStmt) {
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(rawStmt, sqlite3_finalize);
                while (sqlite3_step(rawStmt) == SQLITE_ROW) {
                    const auto* cPtr = reinterpret_cast<const char*>(sqlite3_column_text(rawStmt, 0));
                    const auto* oPtr = reinterpret_cast<const char*>(sqlite3_column_text(rawStmt, 1));
                    const auto revision = sqlite3_column_int64(rawStmt, 2);
                    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(rawStmt, 3));
                    const int pLen = sqlite3_column_bytes(rawStmt, 3);
                    if (!cPtr || !oPtr || !pPtr || pLen <= 0) continue;
                    const auto guid = NormalizeGuid(cPtr);
                    if (guid.empty()) continue;
                    const std::string_view owner(oPtr);
                    const auto doc = Json::parse(pPtr, pPtr + pLen, nullptr, false);
                    if (!doc.is_object() || doc.value("format", 0) != 1) continue;
                    auto& cv = getOrMake(guid);
                    if (owner == KeptItemsOwner && doc.contains("items") && doc["items"].is_array()) {
                        cv.ItemsRevision = revision;
                        std::size_t idx = 0;
                        for (const auto& entry : doc["items"]) {
                            if (entry.is_object() && entry.contains("Record") && entry["Record"].is_object()) {
                                const auto& rec = entry["Record"];
                                VaultItem item;
                                item.Source = ItemSource::KeptItems;
                                item.Index = idx;
                                item.Section = entry.value("Section", std::string("Inventory"));
                                item.Slot = entry.value("Slot", std::string{});
                                item.ItemData = rec.value("ItemData", std::string{});
                                item.Guid = rec.contains("GUID") && rec["GUID"].is_string() ? rec["GUID"].get<std::string>() : std::string{};
                                item.Count = ExtractCount(rec);
                                item.Durability = ExtractDurability(rec);
                                item.RawEntry = entry;
                                if (!item.ItemData.empty()) cv.Items.push_back(std::move(item));
                            }
                            ++idx;
                        }
                    } else if (owner == KeptSkillsOwner && doc.contains("skills") && doc["skills"].is_object()) {
                        for (const auto& [skillId, xp] : doc["skills"].items()) {
                            if (xp.is_number())
                                cv.Skills.emplace_back(skillId, static_cast<std::int64_t>(xp.get<double>()));
                        }
                    } else if (owner == KeptProgressOwner && doc.contains("progress") && doc["progress"].is_object()) {
                        cv.Progress = doc["progress"];
                    }
                }
            }
        } else if (rawDb) {
            sqlite3_close(rawDb);
        }
    }

    // 2. Read Save Bypass rescued worn equipment files: unplaced-loadout-<guid>.json
    if (fs::is_directory(j4sRoot, ec)) {
        for (const auto& entry : fs::directory_iterator(j4sRoot, ec)) {
            if (!entry.is_regular_file()) continue;
            const auto fname = RSSavesWorldStore::WideToUtf8(entry.path().filename().wstring());
            if (!fname.starts_with("unplaced-loadout-") || !fname.ends_with(".json")) continue;
            const auto guid = NormalizeGuid(fname.substr(17, fname.size() - 17 - 5));
            if (guid.empty()) continue;
            try {
                std::ifstream in(entry.path(), std::ios::binary);
                if (!in) continue;
                const auto doc = Json::parse(in, nullptr, false);
                const Json* list = nullptr;
                if (doc.is_array()) list = &doc;
                else if (doc.is_object() && doc.contains("items") && doc["items"].is_array()) list = &doc["items"];
                else if (doc.is_object() && doc.contains("Items") && doc["Items"].is_array()) list = &doc["Items"];
                if (!list || list->empty()) continue;
                auto& cv = getOrMake(guid);
                std::size_t idx = 0;
                for (const auto& row : *list) {
                    Json rec;
                    std::string slot;
                    if (row.is_object() && row.contains("Record") && row["Record"].is_object()) {
                        rec = row["Record"];
                        slot = row.value("OriginalLoadoutSlot", row.value("Slot", std::string{}));
                    } else if (row.is_object() && row.contains("record") && row["record"].is_string()) {
                        rec = Json::parse(row["record"].get<std::string>(), nullptr, false);
                        slot = row.value("originalLoadoutSlot", row.value("slot", std::string{}));
                    } else if (row.is_object() && row.contains("ItemData")) {
                        rec = row;
                    }
                    if (rec.is_object() && rec.contains("ItemData") && rec["ItemData"].is_string()) {
                        VaultItem item;
                        item.Source = ItemSource::UnplacedLoadout;
                        item.Index = idx;
                        item.Section = "Loadout (Rescued)";
                        item.Slot = slot;
                        item.ItemData = rec["ItemData"].get<std::string>();
                        item.Guid = rec.contains("GUID") && rec["GUID"].is_string() ? rec["GUID"].get<std::string>() : std::string{};
                        item.Count = ExtractCount(rec);
                        item.Durability = ExtractDurability(rec);
                        item.RawEntry = row;
                        if (!item.ItemData.empty()) cv.Items.push_back(std::move(item));
                    }
                    ++idx;
                }
            } catch (...) {}
        }
    }

    if (!byGuid.empty()) {
        const auto names = DiscoverCharacterNames(j4sRoot);
        for (auto& [g, cv] : byGuid) {
            const auto it = names.find(g);
            cv.DisplayName = it != names.end() ? it->second : g.substr(0, 8) + "...";
            snap.Characters.push_back(std::move(cv));
        }
    }
    std::sort(snap.Characters.begin(), snap.Characters.end(), [](const CharacterVault& a, const CharacterVault& b) {
        if (a.Items.size() != b.Items.size()) return a.Items.size() > b.Items.size();
        return a.DisplayName < b.DisplayName;
    });

    // 3. Scan kept world buildings under <j4sRoot>/worlds/kept-buildings/ (count array size without Base64-decoding blobs)
    const auto kbDir = j4sRoot / L"worlds" / L"kept-buildings";
    if (fs::is_directory(kbDir, ec)) {
        for (const auto& entry : fs::directory_iterator(kbDir, ec)) {
            if (!entry.is_regular_file() || entry.path().extension() != L".json") continue;
            const auto slot = RSSavesWorldStore::WideToUtf8(entry.path().stem().wstring());
            if (!RSSavesWorldStore::ValidSlot(slot)) continue;
            try {
                const auto doc = Json::parse(RSSavesWorldStore::ReadBinary(entry.path(), 32 * 1024 * 1024), nullptr, false);
                if (doc.is_object() && doc.value("format", 0) == 1 && doc.contains("pieces") && doc["pieces"].is_array() && !doc["pieces"].empty()) {
                    snap.WorldBuildings.push_back({slot, doc["pieces"].size()});
                }
            } catch (...) {}
        }
        std::sort(snap.WorldBuildings.begin(), snap.WorldBuildings.end(),
            [](const WorldKeptSummary& a, const WorldKeptSummary& b) { return a.Slot < b.Slot; });
    }

    return snap;
}

inline void RetireVaultItems(const fs::path& j4sRoot, const std::string& rawGuid,
    std::int64_t expectedItemsRevision, const std::vector<VaultItemKey>& keys) {
    if (keys.empty()) return;
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) throw std::runtime_error("Invalid character GUID");

    std::set<std::size_t> keptIndexes, unplacedIndexes;
    std::set<std::string> keptGuids, unplacedGuids;
    for (const auto& k : keys) {
        if (k.Source == ItemSource::KeptItems) {
            keptIndexes.insert(k.Index);
            if (!k.Guid.empty()) keptGuids.insert(k.Guid);
        } else {
            unplacedIndexes.insert(k.Index);
            if (!k.Guid.empty()) unplacedGuids.insert(k.Guid);
        }
    }

    // 1. Update rssaves.kept-items in RSSaves.sqlite3 with optimistic revision lock
    if (!keptIndexes.empty()) {
        const auto dbPath = PS::RSSavesRoot::DatabaseFile(j4sRoot);
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(dbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK || !rawDb) {
            if (rawDb) sqlite3_close(rawDb);
            throw std::runtime_error("Could not open RSSaves.sqlite3 for vault retirement");
        }
        std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
        sqlite3_busy_timeout(rawDb, 250);
        if (sqlite3_exec(rawDb, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("RSSaves store is busy; retry in a moment");
        bool committed = false;
        auto rollback = [&] { if (!committed) sqlite3_exec(rawDb, "ROLLBACK", nullptr, nullptr, nullptr); };

        try {
            sqlite3_stmt* readRaw = nullptr;
            if (sqlite3_prepare_v2(rawDb, "SELECT revision, payload FROM sections WHERE character=?1 AND owner=?2", -1, &readRaw, nullptr) != SQLITE_OK)
                throw std::runtime_error("SQLite prepare failed");
            std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> readStmt(readRaw, sqlite3_finalize);
            sqlite3_bind_text(readRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
            sqlite3_bind_text(readRaw, 2, KeptItemsOwner.data(), static_cast<int>(KeptItemsOwner.size()), SQLITE_STATIC);
            const int step = sqlite3_step(readRaw);
            if (step == SQLITE_ROW) {
                const auto curRev = sqlite3_column_int64(readRaw, 0);
                if (expectedItemsRevision > 0 && curRev != expectedItemsRevision)
                    throw std::runtime_error("Vault changed while claiming; click Refresh Vault");
                const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(readRaw, 1));
                const int pLen = sqlite3_column_bytes(readRaw, 1);
                auto doc = Json::parse(pPtr, pPtr + pLen, nullptr, false);
                if (!doc.is_object() || !doc.contains("items") || !doc["items"].is_array())
                    throw std::runtime_error("Vault items record is unreadable");
                Json remaining = Json::array();
                std::size_t idx = 0;
                for (const auto& entry : doc["items"]) {
                    std::string itemGuid;
                    if (entry.is_object() && entry.contains("Record") && entry["Record"].is_object()
                        && entry["Record"].contains("GUID") && entry["Record"]["GUID"].is_string())
                        itemGuid = entry["Record"]["GUID"].get<std::string>();
                    const bool matched = keptIndexes.contains(idx) || (!itemGuid.empty() && keptGuids.contains(itemGuid));
                    if (!matched) remaining.push_back(entry);
                    ++idx;
                }
                readStmt.reset();
                if (remaining.empty()) {
                    sqlite3_exec(rawDb,
                        "CREATE TABLE IF NOT EXISTS deleted_sections("
                        "character TEXT NOT NULL, owner TEXT NOT NULL,"
                        "revision INTEGER NOT NULL CHECK(revision > 0),"
                        "PRIMARY KEY(character, owner)) WITHOUT ROWID", nullptr, nullptr, nullptr);
                    sqlite3_stmt* delRaw = nullptr;
                    if (sqlite3_prepare_v2(rawDb, "DELETE FROM sections WHERE character=?1 AND owner=?2", -1, &delRaw, nullptr) != SQLITE_OK)
                        throw std::runtime_error("Vault delete failed");
                    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> delStmt(delRaw, sqlite3_finalize);
                    sqlite3_bind_text(delRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                    sqlite3_bind_text(delRaw, 2, KeptItemsOwner.data(), static_cast<int>(KeptItemsOwner.size()), SQLITE_STATIC);
                    if (sqlite3_step(delRaw) != SQLITE_DONE) throw std::runtime_error("Vault delete step failed");

                    sqlite3_stmt* tombRaw = nullptr;
                    if (sqlite3_prepare_v2(rawDb,
                        "INSERT INTO deleted_sections(character, owner, revision) VALUES(?1, ?2, ?3) "
                        "ON CONFLICT(character, owner) DO UPDATE SET revision = excluded.revision", -1, &tombRaw, nullptr) == SQLITE_OK) {
                        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> tombStmt(tombRaw, sqlite3_finalize);
                        sqlite3_bind_text(tombRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                        sqlite3_bind_text(tombRaw, 2, KeptItemsOwner.data(), static_cast<int>(KeptItemsOwner.size()), SQLITE_STATIC);
                        sqlite3_bind_int64(tombRaw, 3, curRev);
                        sqlite3_step(tombRaw);
                    }
                } else {
                    const std::string payload = Json{{"format", 1}, {"items", std::move(remaining)}}.dump();
                    sqlite3_stmt* updRaw = nullptr;
                    if (sqlite3_prepare_v2(rawDb,
                        "UPDATE sections SET revision=?3, payload=?4 WHERE character=?1 AND owner=?2", -1, &updRaw, nullptr) != SQLITE_OK)
                        throw std::runtime_error("Vault update prepare failed");
                    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> updStmt(updRaw, sqlite3_finalize);
                    sqlite3_bind_text(updRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                    sqlite3_bind_text(updRaw, 2, KeptItemsOwner.data(), static_cast<int>(KeptItemsOwner.size()), SQLITE_STATIC);
                    sqlite3_bind_int64(updRaw, 3, curRev + 1);
                    sqlite3_bind_blob(updRaw, 4, payload.data(), static_cast<int>(payload.size()), SQLITE_STATIC);
                    if (sqlite3_step(updRaw) != SQLITE_DONE) throw std::runtime_error("Vault update step failed");
                }
            }
            if (sqlite3_exec(rawDb, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK)
                throw std::runtime_error("Vault commit failed");
            committed = true;
        } catch (...) {
            rollback();
            throw;
        }
    }

    // 2. Update unplaced-loadout-<guid>.json if any rescued loadout items were claimed
    if (!unplacedIndexes.empty()) {
        const auto file = j4sRoot / RSSavesWorldStore::Utf8ToWide("unplaced-loadout-" + guid + ".json");
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) {
            std::ifstream in(file, std::ios::binary);
            auto doc = Json::parse(in, nullptr, false);
            in.close();
            Json* list = nullptr;
            if (doc.is_array()) list = &doc;
            else if (doc.is_object() && doc.contains("items") && doc["items"].is_array()) list = &doc["items"];
            else if (doc.is_object() && doc.contains("Items") && doc["Items"].is_array()) list = &doc["Items"];
            if (list) {
                Json remaining = Json::array();
                std::size_t idx = 0;
                for (const auto& row : *list) {
                    std::string itemGuid;
                    if (row.is_object() && row.contains("Record") && row["Record"].is_object()
                        && row["Record"].contains("GUID") && row["Record"]["GUID"].is_string())
                        itemGuid = row["Record"]["GUID"].get<std::string>();
                    else if (row.is_object() && row.contains("record") && row["record"].is_string()) {
                        const auto parsed = Json::parse(row["record"].get<std::string>(), nullptr, false);
                        if (parsed.is_object() && parsed.contains("GUID") && parsed["GUID"].is_string())
                            itemGuid = parsed["GUID"].get<std::string>();
                    }
                    const bool matched = unplacedIndexes.contains(idx) || (!itemGuid.empty() && unplacedGuids.contains(itemGuid));
                    if (!matched) remaining.push_back(row);
                    ++idx;
                }
                if (remaining.empty()) {
                    fs::remove(file, ec);
                } else {
                    *list = std::move(remaining);
                    RSSavesWorldStore::WriteAtomicVerified(file, doc.dump(2));
                }
            }
        }
    }
}

namespace Detail {
inline bool ScrubCharacterDocument(nlohmann::ordered_json& targetDoc,
    const std::map<std::string, std::set<std::string>>& progMap,
    const std::set<std::string>& skillSet,
    const std::set<std::string>& anyIds = {}) {
    if (!targetDoc.is_object() || !targetDoc.contains("GameProgress") || !targetDoc["GameProgress"].is_object()) return false;
    bool mod = false;
    auto& gp = targetDoc["GameProgress"];
    auto scrubArray = [&](nlohmann::ordered_json& arr, const std::set<std::string>& ids) {
        if (!arr.is_array() || ids.empty()) return;
        nlohmann::ordered_json filtered = nlohmann::ordered_json::array();
        for (const auto& el : arr) {
            const std::string val = el.is_string() ? el.get<std::string>() : el.dump();
            bool match = ids.contains(val);
            if (!match && el.is_object()) {
                for (const char* k : {"Id", "QuestId", "QuestLocationId", "SpellData", "SpellID", "PersistenceID", "QuestData", "JournalData", "ItemData", "SkillData", "SkillID", "Skill", "RecipeData", "MountData"}) {
                    if (el.contains(k) && el[k].is_string() && ids.contains(el[k].get<std::string>())) {
                        match = true;
                        break;
                    }
                }
                if (!match && el.contains("Record") && el["Record"].is_object()) {
                    const auto& rec = el["Record"];
                    for (const char* k : {"ItemData", "PersistenceID", "Id"}) {
                        if (rec.contains(k) && rec[k].is_string() && ids.contains(rec[k].get<std::string>())) {
                            match = true;
                            break;
                        }
                    }
                }
            }
            if (match) { mod = true; continue; }
            filtered.push_back(el);
        }
        if (filtered.size() != arr.size()) arr = std::move(filtered);
    };
    auto scrubObjValues = [&](nlohmann::ordered_json& obj, const std::set<std::string>& ids, std::set<std::string>* droppedKeysOut = nullptr) {
        if (!obj.is_object() || ids.empty()) return;
        std::vector<std::string> dropKeys;
        for (const auto& [k, v] : obj.items()) {
            if (k == "MaxSlotIndex") continue;
            if (ids.contains(k)) { dropKeys.push_back(k); continue; }
            if (v.is_string() && ids.contains(v.get<std::string>())) { dropKeys.push_back(k); continue; }
            if (v.is_object()) {
                for (const char* fk : {"ItemData", "SpellData", "SpellID", "PersistenceID", "SkillData", "SkillID", "Id"}) {
                    if (v.contains(fk) && v[fk].is_string() && ids.contains(v[fk].get<std::string>())) {
                        dropKeys.push_back(k);
                        break;
                    }
                }
            }
        }
        for (const auto& k : dropKeys) {
            obj.erase(k);
            if (droppedKeysOut) droppedKeysOut->insert(k);
            mod = true;
        }
    };
    auto scrubPositionalSpells = [&](nlohmann::ordered_json& slots, const std::set<std::string>& ids) {
        if (!slots.is_array() || ids.empty()) return;
        for (auto& slot : slots) {
            if (slot.is_string() && !slot.get_ref<const std::string&>().empty() && ids.contains(slot.get<std::string>())) {
                slot = "";
                mod = true;
            }
        }
    };
    auto scrubSkillContainers = [&](const std::set<std::string>& ids) {
        if (ids.empty()) return;
        for (const char* skillContainer : {"Skills", "SkillProgress", "CharacterSkills"}) {
            if (!gp.contains(skillContainer)) continue;
            auto& sc = gp[skillContainer];
            if (sc.is_object()) {
                if (sc.contains("Skills") && sc["Skills"].is_array()) scrubArray(sc["Skills"], ids);
                scrubObjValues(sc, ids);
            } else if (sc.is_array()) {
                scrubArray(sc, ids);
            }
        }
    };
    auto scrubPrayerAndQuests = [&](const std::set<std::string>& ids) {
        if (ids.empty()) return;
        if (gp.contains("Prayer") && gp["Prayer"].is_object()) {
            auto& prayer = gp["Prayer"];
            if (prayer.contains("EquippedPrayer") && prayer["EquippedPrayer"].is_string()
                && ids.contains(prayer["EquippedPrayer"].get<std::string>())) {
                prayer["EquippedPrayer"] = "";
                mod = true;
            }
            if (prayer.contains("ActivePrayer") && prayer["ActivePrayer"].is_string()
                && ids.contains(prayer["ActivePrayer"].get<std::string>())) {
                prayer["ActivePrayer"] = "";
                if (prayer.contains("ActivePrayerRemainingTime")) prayer["ActivePrayerRemainingTime"] = 0;
                mod = true;
            }
            if (prayer.contains("SelectedPrayers") && prayer["SelectedPrayers"].is_array()) {
                scrubArray(prayer["SelectedPrayers"], ids);
            }
            if (prayer.contains("AlignedGod") && prayer["AlignedGod"].is_string()
                && ids.contains(prayer["AlignedGod"].get<std::string>())) {
                prayer["AlignedGod"] = "";
                mod = true;
            }
        }
        if (gp.contains("QuestProgress") && gp["QuestProgress"].is_object()) {
            auto& qp = gp["QuestProgress"];
            if (qp.contains("Quests") && qp["Quests"].is_array()) scrubArray(qp["Quests"], ids);
            if (qp.contains("QuestLocations") && qp["QuestLocations"].is_array()) scrubArray(qp["QuestLocations"], ids);
            if (qp.contains("QuestTracked") && qp["QuestTracked"].is_string()
                && ids.contains(qp["QuestTracked"].get<std::string>())) {
                qp["QuestTracked"] = "";
                mod = true;
            }
        }
    };

    for (const auto& [sec, ids] : progMap) {
        if (ids.empty()) continue;
        if (gp.contains("Progress") && gp["Progress"].is_object()) {
            if (gp["Progress"].contains(sec)) {
                if (gp["Progress"][sec].is_array()) scrubArray(gp["Progress"][sec], ids);
                else if (gp["Progress"][sec].is_object()) scrubObjValues(gp["Progress"][sec], ids);
            }
            if ((sec == "SpellsUnlocked" || sec == "SelectedSpells") && gp["Progress"].contains("SelectedSpells")) {
                auto& sel = gp["Progress"]["SelectedSpells"];
                if (sel.is_array()) scrubPositionalSpells(sel, ids);
                else if (sel.is_object()) scrubObjValues(sel, ids);
            }
        }
        if ((sec == "SpellsUnlocked" || sec == "SelectedSpells")
            && gp.contains("Spellcasting") && gp["Spellcasting"].is_object()
            && gp["Spellcasting"].contains("SelectedSpells")) {
            scrubPositionalSpells(gp["Spellcasting"]["SelectedSpells"], ids);
        }
        if ((sec == "Journals" || sec == "JournalUnlocked" || sec == "UnlockedEntries")
            && gp.contains("Journal") && gp["Journal"].is_object()
            && gp["Journal"].contains("UnlockedEntries")) {
            scrubArray(gp["Journal"]["UnlockedEntries"], ids);
        }
        if ((sec == "Journals" || sec == "JournalUnread" || sec == "UnreadEntries")
            && gp.contains("Journal") && gp["Journal"].is_object()
            && gp["Journal"].contains("UnreadEntries")) {
            scrubArray(gp["Journal"]["UnreadEntries"], ids);
        }
        if (sec == "SelectedPrayers" || sec == "EquippedPrayer" || sec == "ActivePrayer" || sec == "AlignedGod"
            || sec == "PrayersUnlocked" || sec == "Quests" || sec == "QuestLocations" || sec == "QuestTracked") {
            scrubPrayerAndQuests(ids);
        }
        if ((sec == "MountsUnlockedList" || sec == "MountEquipped")
            && gp.contains("Character") && gp["Character"].is_object()
            && gp["Character"].contains("Mount") && gp["Character"]["Mount"].is_object()) {
            auto& mount = gp["Character"]["Mount"];
            if (sec == "MountsUnlockedList" && mount.contains("MountsUnlockedList")) scrubArray(mount["MountsUnlockedList"], ids);
            if (sec == "MountEquipped" && mount.contains("MountEquipped") && mount["MountEquipped"].is_string()
                && ids.contains(mount["MountEquipped"].get<std::string>())) {
                mount.erase("MountEquipped");
                mod = true;
            }
        }
    }

    if (!skillSet.empty()) {
        scrubSkillContainers(skillSet);
    }

    if (!anyIds.empty()) {
        if (gp.contains("Progress") && gp["Progress"].is_object()) {
            for (auto& [k, v] : gp["Progress"].items()) {
                if (v.is_array()) scrubArray(v, anyIds);
                else if (v.is_object()) scrubObjValues(v, anyIds);
            }
        }
        if (gp.contains("Spellcasting") && gp["Spellcasting"].is_object()
            && gp["Spellcasting"].contains("SelectedSpells")) {
            scrubPositionalSpells(gp["Spellcasting"]["SelectedSpells"], anyIds);
        }
        if (gp.contains("Journal") && gp["Journal"].is_object()) {
            if (gp["Journal"].contains("UnlockedEntries")) scrubArray(gp["Journal"]["UnlockedEntries"], anyIds);
            if (gp["Journal"].contains("UnreadEntries")) scrubArray(gp["Journal"]["UnreadEntries"], anyIds);
        }
        scrubPrayerAndQuests(anyIds);
        if (gp.contains("Character") && gp["Character"].is_object()
            && gp["Character"].contains("Mount") && gp["Character"]["Mount"].is_object()) {
            auto& mount = gp["Character"]["Mount"];
            if (mount.contains("MountsUnlockedList")) scrubArray(mount["MountsUnlockedList"], anyIds);
            if (mount.contains("MountEquipped") && mount["MountEquipped"].is_string()
                && anyIds.contains(mount["MountEquipped"].get<std::string>())) {
                mount.erase("MountEquipped");
                mod = true;
            }
        }
        scrubSkillContainers(anyIds);
        std::set<std::string> droppedInventorySlots;
        if (gp.contains("Inventory") && gp["Inventory"].is_object()) {
            scrubObjValues(gp["Inventory"], anyIds, &droppedInventorySlots);
        }
        if (gp.contains("PersonalInventory") && gp["PersonalInventory"].is_object()) {
            scrubObjValues(gp["PersonalInventory"], anyIds);
        }
        if (gp.contains("Loadout") && gp["Loadout"].is_object()) {
            scrubObjValues(gp["Loadout"], anyIds);
            if (!droppedInventorySlots.empty()) {
                std::vector<std::string> staleLoadout;
                for (const auto& [lk, lv] : gp["Loadout"].items()) {
                    if (lk == "MaxSlotIndex" || !lv.is_object()) continue;
                    if (!lv.contains("ItemData") && lv.contains("PlayerInventoryItemIndex") && lv["PlayerInventoryItemIndex"].is_number_integer()) {
                        const auto idxStr = std::to_string(lv["PlayerInventoryItemIndex"].get<std::int64_t>());
                        if (droppedInventorySlots.contains(idxStr)) staleLoadout.push_back(lk);
                    }
                }
                for (const auto& lk : staleLoadout) {
                    gp["Loadout"].erase(lk);
                    mod = true;
                }
            }
        }
    }

    // Also scrub embedded hex-encoded RSSaves/J4SSaves sections (rssaves.kept-progress, j4ssaves.kept-skills, rssaves.kept-items)
    // stored directly inside the character JSON so RSSaves never resurrects deleted IDs on next load.
    auto decodeHex = [](std::string_view hex) -> std::string {
        if (hex.size() % 2 != 0) return {};
        std::string out;
        out.reserve(hex.size() / 2);
        auto nib = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
            return -1;
        };
        for (std::size_t i = 0; i < hex.size(); i += 2) {
            const int hi = nib(hex[i]), lo = nib(hex[i + 1]);
            if (hi < 0 || lo < 0) return {};
            out.push_back(static_cast<char>((hi << 4) | lo));
        }
        return out;
    };
    auto encodeHex = [](std::string_view bytes) -> std::string {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(bytes.size() * 2);
        for (unsigned char b : bytes) {
            out.push_back(kHex[(b >> 4) & 0xF]);
            out.push_back(kHex[b & 0xF]);
        }
        return out;
    };
    std::set<std::string> allRemovedIds = anyIds;
    for (const auto& [_, ids] : progMap) allRemovedIds.insert(ids.begin(), ids.end());
    allRemovedIds.insert(skillSet.begin(), skillSet.end());
    if (!allRemovedIds.empty()) {
        for (auto& [topKey, topVal] : targetDoc.items()) {
            if (!topVal.is_object() || !topVal.contains("sections") || !topVal["sections"].is_object()) continue;
            auto& sections = topVal["sections"];
            std::vector<std::string> dropOwners;
            for (const char* ownerKey : {"rssaves.kept-progress", "j4ssaves.kept-skills", "rssaves.kept-items"}) {
                if (!sections.contains(ownerKey) || !sections[ownerKey].is_array() || sections[ownerKey].size() != 3) continue;
                auto& tuple = sections[ownerKey];
                if (!tuple[2].is_string()) continue;
                const std::string decoded = decodeHex(tuple[2].get<std::string>());
                if (decoded.empty()) continue;
                auto inner = nlohmann::ordered_json::parse(decoded, nullptr, false);
                if (!inner.is_object()) continue;
                bool innerChanged = false;
                bool innerEmpty = false;
                if (std::string_view(ownerKey) == "rssaves.kept-progress" && inner.contains("progress") && inner["progress"].is_object()) {
                    auto& prog = inner["progress"];
                    std::vector<std::string> emptySecs;
                    for (auto& [sk, sv] : prog.items()) {
                        if (!sv.is_array()) continue;
                        const std::size_t before = sv.size();
                        scrubArray(sv, allRemovedIds);
                        if (sv.size() != before) innerChanged = true;
                        if (sv.empty()) emptySecs.push_back(sk);
                    }
                    for (const auto& sk : emptySecs) prog.erase(sk);
                    innerEmpty = prog.empty();
                } else if (std::string_view(ownerKey) == "j4ssaves.kept-skills" && inner.contains("skills") && inner["skills"].is_object()) {
                    auto& skills = inner["skills"];
                    const std::size_t before = skills.size();
                    scrubObjValues(skills, allRemovedIds);
                    if (skills.size() != before) innerChanged = true;
                    innerEmpty = skills.empty();
                } else if (std::string_view(ownerKey) == "rssaves.kept-items" && inner.contains("items") && inner["items"].is_array()) {
                    auto& items = inner["items"];
                    const std::size_t before = items.size();
                    scrubArray(items, allRemovedIds);
                    if (items.size() != before) innerChanged = true;
                    innerEmpty = items.empty();
                }
                if (innerChanged) {
                    mod = true;
                    if (innerEmpty) {
                        dropOwners.emplace_back(ownerKey);
                    } else {
                        if (tuple[1].is_number_integer()) tuple[1] = tuple[1].get<std::int64_t>() + 1;
                        tuple[2] = encodeHex(inner.dump());
                    }
                }
            }
            for (const auto& dk : dropOwners) sections.erase(dk);
        }
    }
    return mod;
}

inline void ScrubNativeCharacterRecord(sqlite3* rawDb, const std::string& guid,
    const std::map<std::string, std::set<std::string>>& removedProgress,
    const std::set<std::string>& removedSkills,
    const std::set<std::string>& removedAnyIds = {}) {
    if (!rawDb || (removedProgress.empty() && removedSkills.empty() && removedAnyIds.empty())) return;
    sqlite3_stmt* tblRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_characters'", -1, &tblRaw, nullptr) != SQLITE_OK || !tblRaw)
        throw std::runtime_error("Cannot prepare native character query");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> tblStmt(tblRaw, sqlite3_finalize);
    if (sqlite3_step(tblRaw) != SQLITE_ROW) throw std::runtime_error("Cannot inspect native character data");
    if (sqlite3_column_int(tblRaw, 0) == 0) return;
    tblStmt.reset();

    sqlite3_stmt* readRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb, "SELECT payload FROM native_characters WHERE character=?1", -1, &readRaw, nullptr) != SQLITE_OK || !readRaw)
        throw std::runtime_error("Cannot prepare native character query");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> readStmt(readRaw, sqlite3_finalize);
    sqlite3_bind_text(readRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
    const int step = sqlite3_step(readRaw);
    if (step == SQLITE_DONE) return;
    if (step != SQLITE_ROW) throw std::runtime_error("Cannot read native character");
    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(readRaw, 0));
    const int pLen = sqlite3_column_bytes(readRaw, 0);
    if (!pPtr || pLen <= 0) throw std::runtime_error("Empty native character");

    auto doc = nlohmann::ordered_json::parse(pPtr, pPtr + pLen, nullptr, false);
    readStmt.reset();
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object())
        throw std::runtime_error("Unreadable native character");
    if (!ScrubCharacterDocument(doc, removedProgress, removedSkills, removedAnyIds)) return;
    const std::string updated = doc.dump();
    sqlite3_stmt* updRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb,
        "UPDATE native_characters SET payload=?2, revision=revision+1 WHERE character=?1", -1, &updRaw, nullptr) != SQLITE_OK || !updRaw)
        throw std::runtime_error("Cannot prepare native character query");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> updStmt(updRaw, sqlite3_finalize);
    sqlite3_bind_text(updRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
    sqlite3_bind_blob(updRaw, 2, updated.data(), static_cast<int>(updated.size()), SQLITE_STATIC);
    if (sqlite3_step(updRaw) != SQLITE_DONE) throw std::runtime_error("Cannot update native character");
}

inline void MutateSection(sqlite3* rawDb, const std::string& guid, std::string_view owner,
    const std::function<bool(Json&,bool&)>& mutator) {
    sqlite3_stmt* readRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb, "SELECT revision, payload FROM sections WHERE character=?1 AND owner=?2", -1, &readRaw, nullptr) != SQLITE_OK)
        throw std::runtime_error("SQLite prepare failed");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> readStmt(readRaw, sqlite3_finalize);
    sqlite3_bind_text(readRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
    sqlite3_bind_text(readRaw, 2, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC);
    const int step = sqlite3_step(readRaw);
    if (step != SQLITE_ROW && step != SQLITE_DONE) throw std::runtime_error("RSSaves read failed");
    if (step == SQLITE_ROW) {
        const auto curRev = sqlite3_column_int64(readRaw, 0);
        const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(readRaw, 1));
        const int pLen = sqlite3_column_bytes(readRaw, 1);
        if (!pPtr || pLen <= 0) throw std::runtime_error("RSSaves record is empty");
        auto doc = Json::parse(pPtr, pPtr + pLen, nullptr, false);
        if (!doc.is_object()) throw std::runtime_error("RSSaves record is unreadable");
        bool isEmpty = false;
        const bool changed = mutator(doc, isEmpty);
        readStmt.reset();
        if (changed) {
            if (isEmpty) {
                sqlite3_exec(rawDb,
                    "CREATE TABLE IF NOT EXISTS deleted_sections("
                    "character TEXT NOT NULL, owner TEXT NOT NULL,"
                    "revision INTEGER NOT NULL CHECK(revision > 0),"
                    "PRIMARY KEY(character, owner)) WITHOUT ROWID", nullptr, nullptr, nullptr);
                sqlite3_stmt* delRaw = nullptr;
                if (sqlite3_prepare_v2(rawDb, "DELETE FROM sections WHERE character=?1 AND owner=?2", -1, &delRaw, nullptr) != SQLITE_OK)
                    throw std::runtime_error("RSSaves delete failed");
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> delStmt(delRaw, sqlite3_finalize);
                sqlite3_bind_text(delRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                sqlite3_bind_text(delRaw, 2, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC);
                if (sqlite3_step(delRaw) != SQLITE_DONE) throw std::runtime_error("RSSaves delete step failed");

                sqlite3_stmt* tombRaw = nullptr;
                if (sqlite3_prepare_v2(rawDb,
                    "INSERT INTO deleted_sections(character, owner, revision) VALUES(?1, ?2, ?3) "
                    "ON CONFLICT(character, owner) DO UPDATE SET revision = excluded.revision", -1, &tombRaw, nullptr) == SQLITE_OK) {
                    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> tombStmt(tombRaw, sqlite3_finalize);
                    sqlite3_bind_text(tombRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                    sqlite3_bind_text(tombRaw, 2, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC);
                    sqlite3_bind_int64(tombRaw, 3, curRev);
                    if (sqlite3_step(tombRaw) != SQLITE_DONE) throw std::runtime_error("RSSaves deletion marker failed");
                } else throw std::runtime_error("RSSaves deletion marker unavailable");
            } else {
                const std::string payload = doc.dump();
                sqlite3_stmt* updRaw = nullptr;
                if (sqlite3_prepare_v2(rawDb,
                    "UPDATE sections SET revision=?3, payload=?4 WHERE character=?1 AND owner=?2", -1, &updRaw, nullptr) != SQLITE_OK)
                    throw std::runtime_error("RSSaves update prepare failed");
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> updStmt(updRaw, sqlite3_finalize);
                sqlite3_bind_text(updRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                sqlite3_bind_text(updRaw, 2, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC);
                sqlite3_bind_int64(updRaw, 3, curRev + 1);
                sqlite3_bind_blob(updRaw, 4, payload.data(), static_cast<int>(payload.size()), SQLITE_STATIC);
                if (sqlite3_step(updRaw) != SQLITE_DONE) throw std::runtime_error("RSSaves update step failed");
            }
        }
    }
}

template<class Action>
inline void WithSections(const fs::path& j4sRoot, const std::string& rawGuid, Action action) {
    const auto guid = NormalizeGuid(rawGuid);
    if (j4sRoot.empty() || guid.empty()) throw std::runtime_error("Invalid RSSaves character or folder");
    const auto dbPath = PS::RSSavesRoot::DatabaseFile(j4sRoot);
    const auto utf8Path = RSSavesWorldStore::WideToUtf8(dbPath.wstring());
    sqlite3* rawDb = nullptr;
    if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK || !rawDb) {
        if (rawDb) sqlite3_close(rawDb);
        throw std::runtime_error("Could not open RSSaves.sqlite3");
    }
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
    sqlite3_busy_timeout(rawDb, 250);
    if (sqlite3_exec(rawDb, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error("RSSaves store is busy; retry in a moment");
    bool committed = false;
    auto rollback = [&] { if (!committed) sqlite3_exec(rawDb, "ROLLBACK", nullptr, nullptr, nullptr); };
    try {
        action(rawDb,guid);
        if (sqlite3_exec(rawDb, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("RSSaves commit failed");
        committed = true;
    } catch (...) {
        rollback();
        throw;
    }
}
inline void UpdateOrDeleteSection(const fs::path& j4sRoot, const std::string& rawGuid, std::string_view owner,
    const std::function<bool(Json& doc, bool& isEmpty)>& mutator,
    const std::function<void(sqlite3* rawDb, const std::string& guid)>& postCommitHook = {}) {
    WithSections(j4sRoot,rawGuid,[&](sqlite3* db,const std::string& guid) {
        MutateSection(db,guid,owner,mutator);
        if (postCommitHook) postCommitHook(db,guid);
    });
}
inline void ScrubNativeDatabases(const fs::path& j4sRoot, const std::string& rawGuid,
    const std::map<std::string, std::set<std::string>>& removedProgress,
    const std::set<std::string>& removedSkills,
    const std::set<std::string>& removedAnyIds = {}) {
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) return;
    if (removedProgress.empty() && removedSkills.empty() && removedAnyIds.empty()) return;
    std::vector<fs::path> dbPaths;
    const auto mainDb = PS::RSSavesRoot::DatabaseFile(j4sRoot);
    if (!mainDb.empty()) dbPaths.push_back(mainDb);
    const auto winGdkDb = j4sRoot / L"WinGdkNative.sqlite3";
    if (fs::exists(winGdkDb)) dbPaths.push_back(winGdkDb);
    for (const auto& dbPath : dbPaths) {
        if (!fs::exists(dbPath)) continue;
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(dbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK || !rawDb) {
            if (rawDb) sqlite3_close(rawDb);
            throw std::runtime_error("Cannot open native character database");
        }
        std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
        sqlite3_busy_timeout(rawDb, 250);
        if (sqlite3_exec(rawDb, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("Native character database busy. Retry shortly.");
        try {
            ScrubNativeCharacterRecord(rawDb, guid, removedProgress, removedSkills, removedAnyIds);
            if (sqlite3_exec(rawDb, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK)
                throw std::runtime_error("Native character update failed");
        } catch (...) {
            sqlite3_exec(rawDb, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }
}
} // namespace Detail

struct DiskScrubOutcome {
    std::size_t KeptDbRemoved = 0;
    std::size_t SteamFilesUpdated = 0;
    std::size_t GamePassQueued = 0;
    std::string Summary;
};

// Scrubs deleted progress/skill/item IDs from on-disk Steam/Epic character .json files (atomic write + backup)
// and queues a full-character replace for Game Pass WGS characters so pruned IDs never reappear on restart.
inline DiskScrubOutcome ScrubCharacterSaveOnDisk(const fs::path& j4sRoot, const std::string& rawGuid,
    const std::map<std::string, std::set<std::string>>& removedProgress,
    const std::set<std::string>& removedSkills,
    const std::set<std::string>& removedAnyIds = {}) {
    DiskScrubOutcome out;
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) return out;
    if (removedProgress.empty() && removedSkills.empty() && removedAnyIds.empty()) return out;

    // Always scrub native_characters in BOTH RSSaves.sqlite3 and WinGdkNative.sqlite3 (Game Pass authoritative DB).
    Detail::ScrubNativeDatabases(j4sRoot, guid, removedProgress, removedSkills, removedAnyIds);

    const auto chars = PS::CrossPlatformSaveConverter::DiscoverCharacters(j4sRoot);
    for (const auto& entry : chars) {
        if (NormalizeGuid(entry.CharacterGuid) != guid) continue;
        {
            const bool isGp = (entry.SourcePlatform == PS::CrossPlatformSaveConverter::Platform::GamePass);
            const std::string raw = isGp
                ? (entry.QueuedPending
                    ? PS::RSSavesWorldStore::ReadBinary(entry.SourceFile, 16 * 1024 * 1024)
                    : PS::GamePassXavCodec::ReadWgsBlobShared(entry.SourceFile, 16 * 1024 * 1024))
                : PS::RSSavesWorldStore::ReadBinary(entry.SourceFile, 16 * 1024 * 1024);
            auto doc = nlohmann::ordered_json::parse(raw.begin(), raw.end(), nullptr, false);
            if (!doc.contains("meta_data") || NormalizeGuid(doc["meta_data"].value("char_guid", std::string{})) != guid
                || !doc.contains("GameProgress") || !doc["GameProgress"].is_object())
                throw std::runtime_error("Character changed during cleanup. Refresh and retry.");
            if (!Detail::ScrubCharacterDocument(doc, removedProgress, removedSkills, removedAnyIds)) continue;

            const auto qPath = PS::RSSavesVaultSettings::GamePassQueuePath(guid, j4sRoot);
            if (isGp && (qPath.empty() || (entry.SourceFile != qPath && fs::exists(qPath))))
                throw std::runtime_error("Game Pass queue changed. Refresh and retry.");
            // The timestamp has one-second precision. Never overwrite an earlier pre-purge copy.
            const auto prefix = "cleanup-scrub-" + guid + (isGp ? "-gp-" : "-steam-");
            PS::CrossPlatformSaveConverter::detail::BackupJson(j4sRoot, prefix + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()), raw);
            if (isGp) {
                doc["__rs_full_character_replace"] = true;
                PS::RSSavesWorldStore::WriteAtomicVerified(qPath, doc.dump());
                ++out.GamePassQueued;
            } else {
                PS::RSSavesWorldStore::WriteAtomicVerified(entry.SourceFile, doc.dump(1, '\t'));
                ++out.SteamFilesUpdated;
            }
        }
    }

    if (out.SteamFilesUpdated > 0 && out.GamePassQueued > 0) {
        out.Summary = "Updated " + std::to_string(out.SteamFilesUpdated) + " Steam/Epic save(s) and queued "
            + std::to_string(out.GamePassQueued) + " Game Pass save(s) for next load.";
    } else if (out.SteamFilesUpdated > 0) {
        out.Summary = "Updated " + std::to_string(out.SteamFilesUpdated) + " Steam/Epic character save file(s) on disk.";
    } else if (out.GamePassQueued > 0) {
        out.Summary = "Queued " + std::to_string(out.GamePassQueued) + " Game Pass character save(s) to apply cleanly on next load.";
    }
    return out;
}

// Permanently delete a single kept-progress entry (entryKey = exact string or entry.dump()),
// an entire section (entryKey empty), or all kept progress for the character (sectionKey empty).
// Also scrubs the deleted IDs from RSSaves's native_characters copy AND on-disk Steam/Epic / Game Pass saves.
inline std::size_t DeleteKeptProgressEntry(const fs::path& j4sRoot, const std::string& rawGuid,
    const std::string& sectionKey, const std::string& entryKey = {}) {
    std::size_t removed = 0;
    std::map<std::string, std::set<std::string>> removedBySection;
    Detail::UpdateOrDeleteSection(j4sRoot, rawGuid, KeptProgressOwner, [&](Json& doc, bool& isEmpty) -> bool {
        if (!doc.contains("progress") || !doc["progress"].is_object()) { isEmpty = true; return true; }
        auto& prog = doc["progress"];
        auto recordRemoved = [&](const std::string& sec, const Json& el) {
            const std::string raw = el.is_string() ? el.get<std::string>() : el.dump();
            if (!raw.empty()) removedBySection[sec].insert(raw);
            if (el.is_object()) {
                for (const char* k : {"SpellData", "SpellID", "PersistenceID", "QuestData", "JournalData", "ItemData"}) {
                    if (el.contains(k) && el[k].is_string() && !el[k].get<std::string>().empty()) {
                        removedBySection[sec].insert(el[k].get<std::string>());
                        break;
                    }
                }
            }
        };
        if (sectionKey.empty()) {
            for (const auto& [k, v] : prog.items()) {
                if (v.is_array()) {
                    for (const auto& el : v) recordRemoved(k, el);
                    removed += v.size();
                }
            }
            prog.clear();
            isEmpty = true;
            return true;
        }
        auto it = prog.find(sectionKey);
        if (it == prog.end() || !it->is_array()) return false;
        if (entryKey.empty()) {
            for (const auto& el : *it) recordRemoved(sectionKey, el);
            removed = it->size();
            prog.erase(it);
        } else {
            Json remaining = Json::array();
            for (const auto& el : *it) {
                const std::string key = el.is_string() ? el.get<std::string>() : el.dump();
                if (key == entryKey) { recordRemoved(sectionKey, el); ++removed; continue; }
                remaining.push_back(el);
            }
            if (remaining.empty()) prog.erase(it);
            else *it = std::move(remaining);
        }
        if (removed == 0) return false;
        isEmpty = true;
        for (const auto& [k, v] : prog.items()) {
            if (v.is_array() && !v.empty()) { isEmpty = false; break; }
        }
        return true;
    }, [&](sqlite3* rawDb, const std::string& guid) {
        if (!removedBySection.empty()) Detail::ScrubNativeCharacterRecord(rawDb, guid, removedBySection, {});
    });
    if (!removedBySection.empty()) ScrubCharacterSaveOnDisk(j4sRoot, rawGuid, removedBySection, {});
    return removed;
}

// Permanently delete a single kept skill (or all kept skills when skillId is empty).
// Also scrubs the deleted skill IDs from RSSaves's native_characters copy AND on-disk Steam/Epic / Game Pass saves.
inline std::size_t DeleteKeptSkill(const fs::path& j4sRoot, const std::string& rawGuid, const std::string& skillId = {}) {
    std::size_t removed = 0;
    std::set<std::string> removedSkills;
    Detail::UpdateOrDeleteSection(j4sRoot, rawGuid, KeptSkillsOwner, [&](Json& doc, bool& isEmpty) -> bool {
        if (!doc.contains("skills") || !doc["skills"].is_object()) { isEmpty = true; return true; }
        auto& skills = doc["skills"];
        if (skillId.empty()) {
            for (const auto& [k, v] : skills.items()) removedSkills.insert(k);
            removed = skills.size();
            skills.clear();
            isEmpty = true;
            return removed > 0;
        }
        auto it = skills.find(skillId);
        if (it == skills.end()) return false;
        removedSkills.insert(skillId);
        skills.erase(it);
        removed = 1;
        isEmpty = skills.empty();
        return true;
    }, [&](sqlite3* rawDb, const std::string& guid) {
        if (!removedSkills.empty()) Detail::ScrubNativeCharacterRecord(rawDb, guid, {}, removedSkills);
    });
    if (!removedSkills.empty()) ScrubCharacterSaveOnDisk(j4sRoot, rawGuid, {}, removedSkills);
    return removed;
}

struct KeptEdits {
    std::set<std::string> Items, Skills;
    std::map<std::string,int> StackLimits;
    int Quantity = 0;
    std::int64_t Xp = -1;
};

// The log is historical. Only change records still held by RSSaves, in a single transaction.
inline std::size_t EditKeptValues(const fs::path& root, const std::string& character, const KeptEdits& edit) {
    if (edit.Items.contains("") || edit.Skills.contains("") || (edit.Items.empty() && edit.Skills.empty())
        || (!edit.Items.empty() && (edit.Quantity < 1 || edit.Quantity > 10000))
        || (!edit.Skills.empty() && edit.Xp < 0))
        throw std::runtime_error("Check the selected quantity and skill XP.");
    std::size_t changed = 0;
    Detail::WithSections(root,character,[&](sqlite3* db,const std::string& guid) {
        Json backup = {{"character",guid}};
        auto items = edit.Items, skills = edit.Skills;
        if (!items.empty()) Detail::MutateSection(db,guid,KeptItemsOwner,[&](Json& doc,bool&) {
            backup["items"] = doc;
            for (auto& row : doc.at("items").get_ref<Json::array_t&>()) {
                if (!row.contains("Record")) continue;
                auto& record = row.at("Record");
                const auto id = record.value("ItemData",std::string{});
                if (!edit.Items.contains(id)) continue;
                items.erase(id);
                if (!record.contains("Count") || !record["Count"].is_number_integer()
                    || record["Count"] < 1 || record["Count"] > 10000)
                    throw std::runtime_error("The selection includes a non-stackable item.");
                auto& count = record["Count"];
                const auto limit = edit.StackLimits.find(id);
                if (edit.Quantity > count.get<int>() && (limit == edit.StackLimits.end()
                    || limit->second > 10000 || edit.Quantity > limit->second))
                    throw std::runtime_error("Increasing a stack requires a verified live stack limit.");
                if (count != edit.Quantity) { count = edit.Quantity; ++changed; }
            }
            return changed != 0;
        });
        if (!skills.empty()) Detail::MutateSection(db,guid,KeptSkillsOwner,[&](Json& doc,bool&) {
            backup["skills"] = doc;
            const auto before = changed;
            for (auto& [id,xp] : doc.at("skills").get_ref<Json::object_t&>()) {
                if (!skills.erase(id)) continue;
                if (!xp.is_number_integer()) throw std::runtime_error("Unreadable retained skill XP.");
                if (xp != edit.Xp) { xp = edit.Xp; ++changed; }
            }
            return changed != before;
        });
        if (!items.empty() || !skills.empty())
            throw std::runtime_error("Some selected records are no longer held. No edits applied.");
        if (changed) PS::CrossPlatformSaveConverter::detail::BackupJson(root,
            "kept-edit-"+guid+"-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()),backup.dump());
    });
    return changed;
}

// Apply one confirmed selection per character. Never rescan every save for each ID.
inline DiskScrubOutcome PurgeOrphanedRecords(const fs::path& root, const std::string& rawGuid,
    const std::set<std::string>& ids) {
    const auto guid = NormalizeGuid(rawGuid);
    if (root.empty() || guid.empty() || ids.empty() || ids.contains(""))
        throw std::runtime_error("Invalid cleanup target or selection");

    std::size_t removed = 0;
    if (fs::exists(PS::RSSavesRoot::DatabaseFile(root))) {
        Detail::WithSections(root,guid,[&](sqlite3* db,const std::string& key) {
            Detail::MutateSection(db, key, KeptProgressOwner, [&](Json& doc, bool& empty) {
                if (!doc.contains("progress") || !doc["progress"].is_object()) return false;
                auto& progress = doc["progress"].get_ref<Json::object_t&>();
                const auto before = removed;
                for (auto& [_, values] : progress) {
                    if (!values.is_array()) continue;
                    removed += std::erase_if(values.get_ref<Json::array_t&>(), [&](const Json& el) {
                        if (el.is_string()) return ids.contains(el.get_ref<const std::string&>());
                        if (ids.contains(el.dump())) return true;
                        for (const char* fieldKey : {"Id", "QuestId", "QuestLocationId", "SpellData", "SpellID", "PersistenceID", "QuestData", "JournalData", "ItemData"})
                            if (el.contains(fieldKey) && el[fieldKey].is_string() && ids.contains(el[fieldKey].get_ref<const std::string&>())) return true;
                        return false;
                    });
                }
                if (before == removed) return false;
                std::erase_if(progress, [](const auto& pair) { return pair.second.is_array() && pair.second.empty(); });
                empty = progress.empty();
                return true;
            });
            Detail::MutateSection(db, key, KeptSkillsOwner, [&](Json& doc, bool& empty) {
                if (!doc.contains("skills") || !doc["skills"].is_object()) return false;
                auto& skills = doc["skills"].get_ref<Json::object_t&>();
                const auto count = std::erase_if(skills, [&](const auto& pair) { return ids.contains(pair.first); });
                removed += count;
                empty = skills.empty();
                return count != 0;
            });
            Detail::MutateSection(db, key, KeptItemsOwner, [&](Json& doc, bool& empty) {
                if (!doc.contains("items") || !doc["items"].is_array()) return false;
                auto& items = doc["items"].get_ref<Json::array_t&>();
                const auto count = std::erase_if(items, [&](const Json& el) {
                    const auto& record = (el.is_object() && el.contains("Record") && el["Record"].is_object()) ? el["Record"] : el;
                    return record.is_object() && record.contains("ItemData") && record["ItemData"].is_string()
                        && ids.contains(record["ItemData"].get_ref<const std::string&>());
                });
                removed += count;
                empty = items.empty();
                return count != 0;
            });
        });
    }
    auto out = ScrubCharacterSaveOnDisk(root, guid, {}, {}, ids);
    out.KeptDbRemoved = removed;
    out.Summary = "Processed " + std::to_string(ids.size()) + " ID(s), removed "
        + std::to_string(removed) + " kept record(s). " + out.Summary;
    return out;
}

// Permanently delete kept world buildings for a world slot (backing up first).
inline bool DeleteKeptWorldBuildings(const fs::path& j4sRoot, const std::string& slot) {
    if (!RSSavesWorldStore::ValidSlot(slot)) return false;
    const auto file = j4sRoot / L"worlds" / L"kept-buildings" / RSSavesWorldStore::Utf8ToWide(slot + ".json");
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return false;
    const auto backupDir = j4sRoot / L"vault-backups" / L"deleted-kept-buildings";
    fs::create_directories(backupDir, ec);
    fs::copy_file(file, backupDir / file.filename(), fs::copy_options::overwrite_existing, ec);
    return fs::remove(file, ec);
}

struct ManualRestoreOutcome {
    std::size_t RestoredCount = 0;
    std::size_t SteamFilesUpdated = 0;
    std::size_t GamePassQueued = 0;
    std::string Summary;
};

namespace Detail {
inline bool ApplySkillRestoreToDoc(nlohmann::ordered_json& doc, const std::vector<std::pair<std::string, std::int64_t>>& skills) {
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object() || skills.empty()) return false;
    auto& game = doc["GameProgress"];
    if (!game.contains("Skills") || !game["Skills"].is_object()) game["Skills"] = nlohmann::ordered_json::object();
    if (!game["Skills"].contains("Skills") || !game["Skills"]["Skills"].is_array()) game["Skills"]["Skills"] = nlohmann::ordered_json::array();
    auto& list = game["Skills"]["Skills"];
    bool changed = false;
    for (const auto& [skillId, xp] : skills) {
        if (skillId.empty()) continue;
        bool found = false;
        for (auto& row : list) {
            if (!row.is_object() || row.value("Id", std::string{}) != skillId) continue;
            found = true;
            const std::int64_t curXp = row.contains("Xp") && row["Xp"].is_number()
                ? static_cast<std::int64_t>(row["Xp"].get<double>()) : 0;
            if (curXp < xp) { row["Xp"] = xp; changed = true; }
            break;
        }
        if (!found) {
            list.push_back(nlohmann::ordered_json{{"Id", skillId}, {"Xp", xp}});
            changed = true;
        }
    }
    return changed;
}

inline bool ApplyProgressRestoreToDoc(nlohmann::ordered_json& doc, const std::string& sectionKey, const Json& entries) {
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object() || !entries.is_array() || entries.empty()) return false;
    auto& game = doc["GameProgress"];
    bool changed = false;
    auto appendUniqueStrings = [&](nlohmann::ordered_json& parent, const char* targetKey) {
        if (!parent.contains(targetKey) || !parent[targetKey].is_array()) parent[targetKey] = nlohmann::ordered_json::array();
        auto& arr = parent[targetKey];
        std::set<std::string> present;
        for (const auto& v : arr) if (v.is_string()) present.insert(v.get<std::string>());
        for (const auto& v : entries) {
            if (!v.is_string()) continue;
            const auto id = v.get<std::string>();
            if (!id.empty() && present.insert(id).second) { arr.push_back(id); changed = true; }
        }
    };
    if (sectionKey == "RecipesUnlocked" || sectionKey == "RecipesNew" || sectionKey == "BuildingsUnlocked"
        || sectionKey == "BuildingPiecesNew" || sectionKey == "BuildingsFavourited" || sectionKey == "ItemsPickedUp"
        || sectionKey == "MilestoneMaterialsPickedUp" || sectionKey == "SpellsUnlocked" || sectionKey == "SpellsNew"
        || sectionKey == "PrayersUnlocked") {
        if (!game.contains("Progress") || !game["Progress"].is_object()) game["Progress"] = nlohmann::ordered_json::object();
        appendUniqueStrings(game["Progress"], sectionKey.c_str());
    } else if (sectionKey == "JournalUnlocked" || sectionKey == "JournalUnread") {
        if (!game.contains("Journal") || !game["Journal"].is_object()) game["Journal"] = nlohmann::ordered_json::object();
        appendUniqueStrings(game["Journal"], sectionKey == "JournalUnlocked" ? "UnlockedEntries" : "UnreadEntries");
    } else if (sectionKey == "SelectedPrayers") {
        if (!game.contains("Prayer") || !game["Prayer"].is_object()) game["Prayer"] = nlohmann::ordered_json::object();
        appendUniqueStrings(game["Prayer"], "SelectedPrayers");
    } else if (sectionKey == "EquippedPrayer" || sectionKey == "AlignedGod") {
        if (!game.contains("Prayer") || !game["Prayer"].is_object()) game["Prayer"] = nlohmann::ordered_json::object();
        const auto cur = game["Prayer"].value(sectionKey, std::string{});
        for (const auto& v : entries) {
            if (v.is_string() && !v.get<std::string>().empty() && cur.empty()) {
                game["Prayer"][sectionKey] = v.get<std::string>();
                changed = true;
                break;
            }
        }
    } else if (sectionKey == "MountsUnlockedList") {
        if (!game.contains("Character") || !game["Character"].is_object()) game["Character"] = nlohmann::ordered_json::object();
        if (!game["Character"].contains("Mount") || !game["Character"]["Mount"].is_object()) game["Character"]["Mount"] = nlohmann::ordered_json::object();
        appendUniqueStrings(game["Character"]["Mount"], "MountsUnlockedList");
    } else if (sectionKey == "MountEquipped") {
        if (!game.contains("Character") || !game["Character"].is_object()) game["Character"] = nlohmann::ordered_json::object();
        if (!game["Character"].contains("Mount") || !game["Character"]["Mount"].is_object()) game["Character"]["Mount"] = nlohmann::ordered_json::object();
        const auto cur = game["Character"]["Mount"].value("MountEquipped", std::string{});
        for (const auto& v : entries) {
            if (v.is_string() && !v.get<std::string>().empty() && v.get<std::string>() != "None"
                && (cur.empty() || cur == "None" || cur == "MountDataAsset:DA_Mount_Terrorbird_00_00")) {
                game["Character"]["Mount"]["MountEquipped"] = v.get<std::string>();
                changed = true;
                break;
            }
        }
    } else if (sectionKey == "SelectedSpells") {
        if (game.contains("Spellcasting") && game["Spellcasting"].is_object()
            && game["Spellcasting"].contains("SelectedSpells") && game["Spellcasting"]["SelectedSpells"].is_array()) {
            auto& slots = game["Spellcasting"]["SelectedSpells"];
            std::set<std::string> bound;
            for (const auto& s : slots) if (s.is_string() && !s.get<std::string>().empty()) bound.insert(s.get<std::string>());
            for (const auto& entry : entries) {
                if (!entry.is_object() || !entry.contains("Slot") || !entry["Slot"].is_number_integer()
                    || !entry.contains("Id") || !entry["Id"].is_string()) continue;
                const int idx = entry["Slot"].get<int>();
                const auto id = entry["Id"].get<std::string>();
                if (idx >= 0 && static_cast<std::size_t>(idx) < slots.size() && !id.empty() && !bound.contains(id)
                    && slots[static_cast<std::size_t>(idx)].is_string() && slots[static_cast<std::size_t>(idx)].get<std::string>().empty()) {
                    slots[static_cast<std::size_t>(idx)] = id;
                    bound.insert(id);
                    changed = true;
                }
            }
        }
    } else if (sectionKey == "Quests") {
        if (!game.contains("QuestProgress") || !game["QuestProgress"].is_object()) game["QuestProgress"] = nlohmann::ordered_json::object();
        if (!game["QuestProgress"].contains("Quests") || !game["QuestProgress"]["Quests"].is_array()) game["QuestProgress"]["Quests"] = nlohmann::ordered_json::array();
        auto& target = game["QuestProgress"]["Quests"];
        std::set<std::string> present;
        for (const auto& r : target) if (r.is_object() && r.contains("QuestId") && r["QuestId"].is_string()) present.insert(r["QuestId"].get<std::string>());
        for (const auto& row : entries) {
            if (!row.is_object() || !row.contains("QuestId") || !row["QuestId"].is_string()) continue;
            const auto id = row["QuestId"].get<std::string>();
            if (!id.empty() && present.insert(id).second) {
                const auto dumped = row.dump();
                auto parsed = nlohmann::ordered_json::parse(dumped.begin(), dumped.end(), nullptr, false);
                if (!parsed.is_discarded()) { target.push_back(std::move(parsed)); changed = true; }
            }
        }
    } else if (sectionKey == "QuestLocations") {
        if (!game.contains("QuestProgress") || !game["QuestProgress"].is_object()) game["QuestProgress"] = nlohmann::ordered_json::object();
        if (!game["QuestProgress"].contains("QuestLocations") || !game["QuestProgress"]["QuestLocations"].is_array()) game["QuestProgress"]["QuestLocations"] = nlohmann::ordered_json::array();
        auto& target = game["QuestProgress"]["QuestLocations"];
        std::set<std::string> present;
        for (const auto& r : target) if (r.is_object() && r.contains("QuestLocationId") && r["QuestLocationId"].is_string()) present.insert(r["QuestLocationId"].get<std::string>());
        for (const auto& row : entries) {
            if (!row.is_object() || !row.contains("QuestLocationId") || !row["QuestLocationId"].is_string()) continue;
            const auto id = row["QuestLocationId"].get<std::string>();
            if (!id.empty() && present.insert(id).second) {
                const auto dumped = row.dump();
                auto parsed = nlohmann::ordered_json::parse(dumped.begin(), dumped.end(), nullptr, false);
                if (!parsed.is_discarded()) { target.push_back(std::move(parsed)); changed = true; }
            }
        }
    } else if (sectionKey == "QuestTracked") {
        if (!game.contains("QuestProgress") || !game["QuestProgress"].is_object()) game["QuestProgress"] = nlohmann::ordered_json::object();
        const auto cur = game["QuestProgress"].value("QuestTracked", std::string{});
        for (const auto& v : entries) {
            if (v.is_string() && !v.get<std::string>().empty() && cur.empty()) {
                game["QuestProgress"]["QuestTracked"] = v.get<std::string>();
                changed = true;
                break;
            }
        }
    }
    return changed;
}

template<class MutateDoc>
inline void ApplyCharacterSaveMutation(const fs::path& j4sRoot, const std::string& guid,
    const std::string& backupTag, MutateDoc&& mutateDoc, ManualRestoreOutcome& out) {
    // Update native_characters in RSSaves.sqlite3 / WinGdkNative.sqlite3 when present.
    std::vector<fs::path> dbs = { PS::RSSavesRoot::DatabaseFile(j4sRoot), j4sRoot / L"WinGdkNative.sqlite3" };
    for (const auto& dbPath : dbs) {
        std::error_code ec;
        if (!fs::is_regular_file(dbPath, ec)) continue;
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(dbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK || !rawDb) {
            if (rawDb) sqlite3_close(rawDb);
            continue;
        }
        std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
        sqlite3_busy_timeout(rawDb, 250);
        if (sqlite3_exec(rawDb, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) != SQLITE_OK) continue;
        try {
            sqlite3_stmt* sel = nullptr;
            if (sqlite3_prepare_v2(rawDb, "SELECT revision, payload FROM native_characters WHERE character = ?1", -1, &sel, nullptr) == SQLITE_OK && sel) {
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> selStmt(sel, sqlite3_finalize);
                sqlite3_bind_text(sel, 1, guid.c_str(), -1, SQLITE_TRANSIENT);
                if (sqlite3_step(sel) == SQLITE_ROW) {
                    const auto rev = sqlite3_column_int64(sel, 0);
                    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(sel, 1));
                    const int pLen = sqlite3_column_bytes(sel, 1);
                    if (pPtr && pLen > 0) {
                        auto doc = nlohmann::ordered_json::parse(pPtr, pPtr + pLen, nullptr, false);
                        if (!doc.is_discarded() && mutateDoc(doc)) {
                            const auto dumped = doc.dump();
                            sqlite3_stmt* upd = nullptr;
                            if (sqlite3_prepare_v2(rawDb, "UPDATE native_characters SET payload = ?1, revision = ?2 WHERE character = ?3 AND revision = ?4", -1, &upd, nullptr) == SQLITE_OK && upd) {
                                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> updStmt(upd, sqlite3_finalize);
                                sqlite3_bind_blob(upd, 1, dumped.data(), static_cast<int>(dumped.size()), SQLITE_TRANSIENT);
                                sqlite3_bind_int64(upd, 2, rev + 1);
                                sqlite3_bind_text(upd, 3, guid.c_str(), -1, SQLITE_TRANSIENT);
                                sqlite3_bind_int64(upd, 4, rev);
                                sqlite3_step(upd);
                            }
                        }
                    }
                }
            }
            sqlite3_exec(rawDb, "COMMIT", nullptr, nullptr, nullptr);
        } catch (...) {
            sqlite3_exec(rawDb, "ROLLBACK", nullptr, nullptr, nullptr);
        }
    }

    const auto chars = PS::CrossPlatformSaveConverter::DiscoverCharacters(j4sRoot);
    for (const auto& entry : chars) {
        if (NormalizeGuid(entry.CharacterGuid) != guid) continue;
        const bool isGp = (entry.SourcePlatform == PS::CrossPlatformSaveConverter::Platform::GamePass);
        const std::string raw = isGp
            ? (entry.QueuedPending
                ? PS::RSSavesWorldStore::ReadBinary(entry.SourceFile, 16 * 1024 * 1024)
                : PS::GamePassXavCodec::ReadWgsBlobShared(entry.SourceFile, 16 * 1024 * 1024))
            : PS::RSSavesWorldStore::ReadBinary(entry.SourceFile, 16 * 1024 * 1024);
        auto doc = nlohmann::ordered_json::parse(raw.begin(), raw.end(), nullptr, false);
        if (doc.is_discarded() || !doc.contains("meta_data")
            || NormalizeGuid(doc["meta_data"].value("char_guid", std::string{})) != guid
            || !doc.contains("GameProgress") || !doc["GameProgress"].is_object())
            continue;
        if (!mutateDoc(doc)) continue;
        const auto qPath = PS::RSSavesVaultSettings::GamePassQueuePath(guid, j4sRoot);
        if (isGp && (qPath.empty() || (entry.SourceFile != qPath && fs::exists(qPath))))
            throw std::runtime_error("Game Pass queue already has a pending transfer. Launch and load first, or refresh.");
        const auto prefix = backupTag + "-" + guid + (isGp ? "-gp-" : "-steam-");
        PS::CrossPlatformSaveConverter::detail::BackupJson(j4sRoot,
            prefix + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()), raw);
        if (isGp) {
            doc["__rs_full_character_replace"] = true;
            PS::RSSavesWorldStore::WriteAtomicVerified(qPath, doc.dump());
            ++out.GamePassQueued;
        } else {
            PS::RSSavesWorldStore::WriteAtomicVerified(entry.SourceFile, doc.dump(1, '\t'));
            ++out.SteamFilesUpdated;
        }
    }
}
} // namespace Detail

// Manually restores one kept skill (or all kept skills when skillId is empty) back into the
// character's save and retires it from j4ssaves.kept-skills.
inline ManualRestoreOutcome RestoreKeptSkillToSave(const fs::path& j4sRoot, const std::string& rawGuid,
    const std::string& skillId = {}) {
    ManualRestoreOutcome out;
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) throw std::runtime_error("Invalid character GUID");

    std::vector<std::pair<std::string, std::int64_t>> selected;
    const auto snap = ScanVault(j4sRoot);
    for (const auto& c : snap.Characters) {
        if (c.Guid != guid) continue;
        for (const auto& [id, xp] : c.Skills) {
            if (skillId.empty() || id == skillId) selected.emplace_back(id, xp);
        }
    }
    if (selected.empty()) return out;

    Detail::ApplyCharacterSaveMutation(j4sRoot, guid, "manual-skill-restore",
        [&](nlohmann::ordered_json& doc) { return Detail::ApplySkillRestoreToDoc(doc, selected); }, out);

    // Retire restored skills from j4ssaves.kept-skills without scrubbing them from the save we just wrote.
    Detail::UpdateOrDeleteSection(j4sRoot, rawGuid, KeptSkillsOwner, [&](Json& doc, bool& isEmpty) -> bool {
        if (!doc.contains("skills") || !doc["skills"].is_object()) { isEmpty = true; return true; }
        auto& skills = doc["skills"];
        std::size_t retired = 0;
        for (const auto& [id, _] : selected) retired += skills.erase(id);
        isEmpty = skills.empty();
        return retired > 0;
    });

    out.RestoredCount = selected.size();
    out.Summary = "Manually restored " + std::to_string(out.RestoredCount) + " skill(s)";
    if (out.SteamFilesUpdated > 0) out.Summary += " to Steam/Epic save";
    if (out.GamePassQueued > 0) out.Summary += (out.SteamFilesUpdated > 0 ? " & queued for Game Pass" : " (queued for Game Pass next load)");
    out.Summary += ".";
    return out;
}

// Manually restores kept progress (one entry, one section, or all sections) back into the
// character's save and retires those entries from rssaves.kept-progress.
inline ManualRestoreOutcome RestoreKeptProgressToSave(const fs::path& j4sRoot, const std::string& rawGuid,
    const std::string& sectionKey = {}, const std::string& entryKey = {}) {
    ManualRestoreOutcome out;
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) throw std::runtime_error("Invalid character GUID");

    std::map<std::string, Json> selected;
    std::size_t totalCount = 0;
    const auto snap = ScanVault(j4sRoot);
    for (const auto& c : snap.Characters) {
        if (c.Guid != guid || !c.Progress.is_object()) continue;
        for (const auto& [sec, arr] : c.Progress.items()) {
            if (!arr.is_array() || (!sectionKey.empty() && sec != sectionKey)) continue;
            Json picked = Json::array();
            for (const auto& el : arr) {
                const std::string key = el.is_string() ? el.get<std::string>() : el.dump();
                if (entryKey.empty() || key == entryKey) picked.push_back(el);
            }
            if (!picked.empty()) {
                totalCount += picked.size();
                selected[sec] = std::move(picked);
            }
        }
    }
    if (selected.empty()) return out;

    Detail::ApplyCharacterSaveMutation(j4sRoot, guid, "manual-progress-restore",
        [&](nlohmann::ordered_json& doc) {
            bool any = false;
            for (const auto& [sec, entries] : selected)
                if (Detail::ApplyProgressRestoreToDoc(doc, sec, entries)) any = true;
            return any;
        }, out);

    // Retire restored entries from rssaves.kept-progress without scrubbing the save.
    Detail::UpdateOrDeleteSection(j4sRoot, rawGuid, KeptProgressOwner, [&](Json& doc, bool& isEmpty) -> bool {
        if (!doc.contains("progress") || !doc["progress"].is_object()) { isEmpty = true; return true; }
        auto& prog = doc["progress"];
        std::size_t retired = 0;
        for (const auto& [sec, picked] : selected) {
            auto it = prog.find(sec);
            if (it == prog.end() || !it->is_array()) continue;
            std::set<std::string> removeKeys;
            for (const auto& el : picked) removeKeys.insert(el.is_string() ? el.get<std::string>() : el.dump());
            Json remaining = Json::array();
            for (const auto& el : *it) {
                const std::string key = el.is_string() ? el.get<std::string>() : el.dump();
                if (removeKeys.contains(key)) { ++retired; continue; }
                remaining.push_back(el);
            }
            if (remaining.empty()) prog.erase(it);
            else *it = std::move(remaining);
        }
        isEmpty = true;
        for (const auto& [k, v] : prog.items()) {
            if (v.is_array() && !v.empty()) { isEmpty = false; break; }
        }
        return retired > 0;
    });

    out.RestoredCount = totalCount;
    out.Summary = "Manually restored " + std::to_string(out.RestoredCount) + " unlock(s)";
    if (out.SteamFilesUpdated > 0) out.Summary += " to Steam/Epic save";
    if (out.GamePassQueued > 0) out.Summary += (out.SteamFilesUpdated > 0 ? " & queued for Game Pass" : " (queued for Game Pass next load)");
    out.Summary += ".";
    return out;
}

// Manually restores archived kept world buildings back into a world save (.sav or queued Game Pass import)
// with a pre-restore backup and retires restored pieces from worlds/kept-buildings/<slot>.json.
inline ManualRestoreOutcome RestoreKeptWorldBuildingsToSave(const fs::path& j4sRoot, const std::string& slot) {
    ManualRestoreOutcome out;
    if (!RSSavesWorldStore::ValidSlot(slot)) throw std::runtime_error("Invalid world slot name");
    const auto worldsRoot = j4sRoot / L"worlds";
    const auto keptStored = RSSavesWorldStore::ReadKeptBuildings(worldsRoot, slot);
    if (keptStored.empty()) return out;

    std::vector<PS::WorldBuildingSavePreflight::KeptPiece> keptPieces;
    keptPieces.reserve(keptStored.size());
    std::unordered_set<std::string> allowAll;
    for (const auto& p : keptStored) {
        keptPieces.push_back({p.Id, p.PersistenceId, p.RawBytes});
        allowAll.insert(p.PersistenceId);
    }

    const auto localSaveChars = PS::RSSavesRoot::LocalSaveCharactersDir(j4sRoot);
    const auto localSaveGames = localSaveChars.empty() ? fs::path{} : (localSaveChars.parent_path() / L"SaveGames");
    const auto localSav = localSaveGames.empty() ? fs::path{} : (localSaveGames / RSSavesWorldStore::Utf8ToWide(slot + ".sav"));
    const auto mirrorSav = worldsRoot / L"latest" / RSSavesWorldStore::Utf8ToWide(slot + ".sav");
    std::error_code ec;
    const bool hasLocalSav = !localSav.empty() && fs::is_regular_file(localSav, ec);
    const bool hasMirrorSav = fs::is_regular_file(mirrorSav, ec);
    if (!hasLocalSav && !hasMirrorSav)
        throw std::runtime_error("World save '" + slot + ".sav' was not found locally or in RSSaves world mirror.");

    const fs::path sourceSav = hasLocalSav ? localSav : mirrorSav;
    const std::string rawStr = RSSavesWorldStore::ReadBinary(sourceSav, RSSavesWorldStore::MaximumWorldBytes);
    const std::vector<std::uint8_t> origBytes(rawStr.begin(), rawStr.end());
    const auto restored = PS::WorldBuildingSavePreflight::RestorePieces(origBytes, keptPieces, allowAll);
    if (restored.restoredIds.empty()) {
        if (restored.remaining.size() != keptPieces.size()) {
            std::vector<RSSavesWorldStore::KeptBuilding> rem;
            for (const auto& r : restored.remaining) rem.push_back({r.id, r.persistenceId, r.rawBytes});
            RSSavesWorldStore::WriteKeptBuildings(worldsRoot, slot, rem);
        }
        out.Summary = "All kept building pieces for '" + slot + "' were already present in the world save.";
        return out;
    }

    (void)RSSavesWorldStore::MirrorWorld(worldsRoot, slot, rawStr, "Before manual building restore");
    const std::string restoredStr(restored.bytes.begin(), restored.bytes.end());
    if (hasLocalSav) {
        RSSavesWorldStore::WriteAtomicVerified(localSav, restoredStr);
        ++out.SteamFilesUpdated;
    } else {
        const auto importPath = RSSavesWorldStore::ImportPath(worldsRoot, slot);
        RSSavesWorldStore::WriteAtomicVerified(importPath, restoredStr);
        ++out.GamePassQueued;
    }

    std::vector<RSSavesWorldStore::KeptBuilding> rem;
    rem.reserve(restored.remaining.size());
    for (const auto& r : restored.remaining) rem.push_back({r.id, r.persistenceId, r.rawBytes});
    RSSavesWorldStore::WriteKeptBuildings(worldsRoot, slot, rem);

    out.RestoredCount = restored.restoredIds.size();
    out.Summary = "Manually restored " + std::to_string(out.RestoredCount) + " building piece(s) to world '" + slot + "'";
    if (out.SteamFilesUpdated > 0) out.Summary += " on disk";
    else if (out.GamePassQueued > 0) out.Summary += " (queued for Game Pass next load)";
    out.Summary += ".";
    return out;
}

} // namespace PS::RecoveryVault
