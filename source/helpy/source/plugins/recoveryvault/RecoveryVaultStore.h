#pragma once
// Shared SQLite + sidecar store reader/retirer for RuneSchema.RecoveryVault.
// Reads RSSaves' J4SSaves.sqlite3 (rssaves.kept-items, j4ssaves.kept-skills, rssaves.kept-progress),
// Save Bypass unplaced-loadout-<guid>.json files, and worlds/kept-buildings/*.json.
// Retires claimed items atomically with optimistic revision checking matching source/rssaves/src/Store.cpp.

#include <winsqlite/winsqlite3.h>
#include <nlohmann/json.hpp>
#include "RSSavesWorldStore.h"
#include <algorithm>
#include <cctype>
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
inline void ScrubNativeCharacterRecord(sqlite3* rawDb, const std::string& guid,
    const std::map<std::string, std::set<std::string>>& removedProgress,
    const std::set<std::string>& removedSkills) {
    if (!rawDb || (removedProgress.empty() && removedSkills.empty())) return;
    sqlite3_stmt* tblRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_characters'", -1, &tblRaw, nullptr) != SQLITE_OK || !tblRaw)
        return;
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> tblStmt(tblRaw, sqlite3_finalize);
    if (sqlite3_step(tblRaw) != SQLITE_ROW || sqlite3_column_int(tblRaw, 0) == 0) return;
    tblStmt.reset();

    sqlite3_stmt* readRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb, "SELECT payload FROM native_characters WHERE character=?1", -1, &readRaw, nullptr) != SQLITE_OK || !readRaw)
        return;
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> readStmt(readRaw, sqlite3_finalize);
    sqlite3_bind_text(readRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
    if (sqlite3_step(readRaw) != SQLITE_ROW) return;
    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(readRaw, 0));
    const int pLen = sqlite3_column_bytes(readRaw, 0);
    if (!pPtr || pLen <= 0) return;

    auto doc = nlohmann::ordered_json::parse(pPtr, pPtr + pLen, nullptr, false);
    readStmt.reset();
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()) return;

    bool changed = false;
    auto& gp = doc["GameProgress"];
    auto scrubStringArray = [&](nlohmann::ordered_json& parent, const char* key, const std::set<std::string>& ids) {
        if (!parent.is_object() || !parent.contains(key) || !parent[key].is_array() || ids.empty()) return;
        nlohmann::ordered_json filtered = nlohmann::ordered_json::array();
        for (const auto& el : parent[key]) {
            const std::string val = el.is_string() ? el.get<std::string>() : el.dump();
            if (ids.contains(val)) { changed = true; continue; }
            filtered.push_back(el);
        }
        if (filtered.size() != parent[key].size()) parent[key] = std::move(filtered);
    };

    for (const auto& [sec, ids] : removedProgress) {
        if (ids.empty()) continue;
        if (gp.contains("Progress") && gp["Progress"].is_object()) {
            scrubStringArray(gp["Progress"], sec.c_str(), ids);
            // Also clear SelectedSpells object/array references if SpellsUnlocked or SelectedSpells was deleted
            if ((sec == "SpellsUnlocked" || sec == "SelectedSpells") && gp["Progress"].contains("SelectedSpells")) {
                auto& sel = gp["Progress"]["SelectedSpells"];
                if (sel.is_array()) {
                    nlohmann::ordered_json filtered = nlohmann::ordered_json::array();
                    for (const auto& el : sel) {
                        std::string sid = el.is_string() ? el.get<std::string>() : std::string{};
                        if (el.is_object()) {
                            for (const char* k : {"SpellData", "SpellID", "PersistenceID"}) {
                                if (el.contains(k) && el[k].is_string()) { sid = el[k].get<std::string>(); break; }
                            }
                        }
                        if (!sid.empty() && ids.contains(sid)) { changed = true; continue; }
                        if (ids.contains(el.dump())) { changed = true; continue; }
                        filtered.push_back(el);
                    }
                    if (filtered.size() != sel.size()) sel = std::move(filtered);
                } else if (sel.is_object()) {
                    std::vector<std::string> dropKeys;
                    for (const auto& [k, v] : sel.items()) {
                        if (v.is_string() && ids.contains(v.get<std::string>())) dropKeys.push_back(k);
                    }
                    for (const auto& k : dropKeys) { sel.erase(k); changed = true; }
                }
            }
        }
        if ((sec == "Journals" || sec == "UnlockedEntries") && gp.contains("Journal") && gp["Journal"].is_object()) {
            scrubStringArray(gp["Journal"], "UnlockedEntries", ids);
        }
        if ((sec == "MountsUnlockedList" || sec == "MountEquipped")
            && gp.contains("Character") && gp["Character"].is_object()
            && gp["Character"].contains("Mount") && gp["Character"]["Mount"].is_object()) {
            auto& mount = gp["Character"]["Mount"];
            if (sec == "MountsUnlockedList") scrubStringArray(mount, "MountsUnlockedList", ids);
            if (sec == "MountEquipped" && mount.contains("MountEquipped") && mount["MountEquipped"].is_string()
                && ids.contains(mount["MountEquipped"].get<std::string>())) {
                mount.erase("MountEquipped");
                changed = true;
            }
        }
    }

    if (!removedSkills.empty()) {
        for (const char* skillContainer : {"Skills", "SkillProgress", "CharacterSkills"}) {
            if (!gp.contains(skillContainer)) continue;
            auto& sc = gp[skillContainer];
            if (sc.is_object()) {
                for (const auto& sid : removedSkills) {
                    if (sc.contains(sid)) { sc.erase(sid); changed = true; }
                }
            } else if (sc.is_array()) {
                nlohmann::ordered_json filtered = nlohmann::ordered_json::array();
                for (const auto& el : sc) {
                    std::string sid;
                    if (el.is_string()) sid = el.get<std::string>();
                    else if (el.is_object()) {
                        for (const char* k : {"SkillData", "SkillID", "Skill", "PersistenceID"}) {
                            if (el.contains(k) && el[k].is_string()) { sid = el[k].get<std::string>(); break; }
                        }
                    }
                    if (!sid.empty() && removedSkills.contains(sid)) { changed = true; continue; }
                    filtered.push_back(el);
                }
                if (filtered.size() != sc.size()) sc = std::move(filtered);
            }
        }
    }

    if (!changed) return;
    const std::string updated = doc.dump();
    sqlite3_stmt* updRaw = nullptr;
    if (sqlite3_prepare_v2(rawDb,
        "UPDATE native_characters SET payload=?2, revision=revision+1 WHERE character=?1", -1, &updRaw, nullptr) != SQLITE_OK || !updRaw)
        return;
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> updStmt(updRaw, sqlite3_finalize);
    sqlite3_bind_text(updRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
    sqlite3_bind_blob(updRaw, 2, updated.data(), static_cast<int>(updated.size()), SQLITE_STATIC);
    sqlite3_step(updRaw);
}

inline void UpdateOrDeleteSection(const fs::path& j4sRoot, const std::string& rawGuid, std::string_view owner,
    const std::function<bool(Json& doc, bool& isEmpty)>& mutator,
    const std::function<void(sqlite3* rawDb, const std::string& guid)>& postCommitHook = {}) {
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) throw std::runtime_error("Invalid character GUID");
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
        sqlite3_stmt* readRaw = nullptr;
        if (sqlite3_prepare_v2(rawDb, "SELECT revision, payload FROM sections WHERE character=?1 AND owner=?2", -1, &readRaw, nullptr) != SQLITE_OK)
            throw std::runtime_error("SQLite prepare failed");
        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> readStmt(readRaw, sqlite3_finalize);
        sqlite3_bind_text(readRaw, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
        sqlite3_bind_text(readRaw, 2, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC);
        if (sqlite3_step(readRaw) == SQLITE_ROW) {
            const auto curRev = sqlite3_column_int64(readRaw, 0);
            const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(readRaw, 1));
            const int pLen = sqlite3_column_bytes(readRaw, 1);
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
                        sqlite3_step(tombRaw);
                    }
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
        if (postCommitHook) postCommitHook(rawDb, guid);
        if (sqlite3_exec(rawDb, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("RSSaves commit failed");
        committed = true;
    } catch (...) {
        rollback();
        throw;
    }
}
} // namespace Detail

// Permanently delete a single kept-progress entry (entryKey = exact string or entry.dump()),
// an entire section (entryKey empty), or all kept progress for the character (sectionKey empty).
// Also scrubs the deleted IDs from RSSaves's native_characters copy so ProgressRetention never re-injects them.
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
    return removed;
}

// Permanently delete a single kept skill (or all kept skills when skillId is empty).
// Also scrubs the deleted skill IDs from RSSaves's native_characters copy so they never come back.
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
    return removed;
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

} // namespace PS::RecoveryVault
