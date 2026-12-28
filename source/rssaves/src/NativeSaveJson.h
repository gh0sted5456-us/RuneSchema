#pragma once
#include <winsqlite/winsqlite3.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace saves::native {
inline constexpr size_t maxDocument = 16 * 1024 * 1024;
inline constexpr int minNativeVersion = 1;

inline void Require(bool ok, const char* problem) {
    if (!ok) throw std::runtime_error(problem);
}

inline std::string Identity(std::string value) {
    std::erase(value, '-');
    Require(value.size() == 32 && value.find_first_not_of("0123456789abcdefABCDEF") == value.npos &&
            value.find_first_not_of('0') != value.npos, "invalid character GUID");
    for (auto& c : value) if (c >= 'A' && c <= 'F') c += 'a' - 'A';
    return value;
}

struct Document {
    std::string guid;
    int64_t generation;
    std::string section;
    std::string opaqueSection;
    bool rosterOnly;
    int version = 0;
};

inline Document Inspect(std::string_view bytes, bool allowNewCharacter = false) {
    // Reuse a per-thread :memory: SQLite connection and pre-prepared statement so repeated
    // save inspections do not pay sqlite3_open + SQL compilation overhead on every auto-save.
    struct InspectorCache {
        sqlite3* db = nullptr;
        sqlite3_stmt* stmt = nullptr;
        InspectorCache() {
            constexpr auto query = R"SQL(
                SELECT json_extract(?1, '$.meta_data.char_guid'), json_extract(?1, '$.SaveCount'),
                       json_extract(?1, '$.J4SSaves'),
                       json_remove(json_extract(?1, '$.J4SSaves'), '$.sections'),
                       json_type(?1, '$.GameProgress') IS NULL,
                       json_extract(?1, '$.Version')
                WHERE json_type(?1) = 'object'
                  AND (json_type(?1, '$.GameProgress') = 'object' OR
                       (?3 AND json_type(?1, '$.GameProgress') IS NULL
                        AND json_type(?1, '$.IsNewCharacter') = 'true'
                        AND json_type(?1, '$.Customization') = 'object'
                        AND json_type(?1, '$.J4SSaves') IS NULL))
                  AND json_type(?1, '$.meta_data') = 'object' AND json_type(?1, '$.meta_data.char_guid') = 'text'
                  AND json_type(?1, '$.SaveCount') = 'integer' AND json_extract(?1, '$.SaveCount') >= 0
                  AND json_type(?1, '$.Version') = 'integer' AND json_extract(?1, '$.Version') >= ?2
                  AND (json_type(?1, '$.J4SSaves') IS NULL OR
                       (json_type(?1, '$.J4SSaves') = 'object' AND json_type(?1, '$.J4SSaves.format') = 'integer'
                        AND json_extract(?1, '$.J4SSaves.format') = 1 AND json_type(?1, '$.J4SSaves.mods') = 'object'))
                  AND NOT EXISTS (SELECT 1 FROM json_each(?1) GROUP BY key HAVING count(*) > 1)
                  AND NOT EXISTS (SELECT 1 FROM json_each(?1, '$.meta_data') GROUP BY key HAVING count(*) > 1)
                  AND NOT EXISTS (SELECT 1 FROM json_each(?1, '$.J4SSaves') GROUP BY key HAVING count(*) > 1)
                  AND NOT EXISTS (SELECT 1 FROM json_each(?1, '$.J4SSaves.mods') GROUP BY key HAVING count(*) > 1)
            )SQL";
            if (sqlite3_open(":memory:", &db) != SQLITE_OK) {
                if (db) { sqlite3_close(db); db = nullptr; }
                return;
            }
            if (sqlite3_prepare_v2(db, query, -1, &stmt, nullptr) != SQLITE_OK) {
                if (stmt) { sqlite3_finalize(stmt); stmt = nullptr; }
                sqlite3_close(db);
                db = nullptr;
            }
        }
        ~InspectorCache() {
            if (stmt) sqlite3_finalize(stmt);
            if (db) sqlite3_close(db);
        }
    };
    thread_local InspectorCache cache;
    Require(cache.db != nullptr && cache.stmt != nullptr, "JSON validation unavailable");
    struct ResetGuard {
        sqlite3_stmt* stmt;
        ~ResetGuard() {
            sqlite3_reset(stmt);
            sqlite3_clear_bindings(stmt);
        }
    } guard{cache.stmt};
    Require(sqlite3_bind_text(cache.stmt, 1, bytes.data(), static_cast<int>(bytes.size()), SQLITE_STATIC) == SQLITE_OK &&
            sqlite3_bind_int(cache.stmt, 2, minNativeVersion) == SQLITE_OK &&
            sqlite3_bind_int(cache.stmt, 3, allowNewCharacter) == SQLITE_OK && sqlite3_step(cache.stmt) == SQLITE_ROW,
            "unexpected native character document");
    auto value = [&](int column) {
        auto* data = reinterpret_cast<const char*>(sqlite3_column_text(cache.stmt, column));
        return data ? std::string(data, sqlite3_column_bytes(cache.stmt, column)) : std::string{};
    };
    return {Identity(value(0)), sqlite3_column_int64(cache.stmt, 1), value(2), value(3),
            sqlite3_column_int(cache.stmt, 4) != 0, sqlite3_column_int(cache.stmt, 5)};
}

inline std::string WithModSection(std::string_view bytes, const Document& current, std::string_view section) {
    if (current.section == section) return std::string(bytes);
    std::string result(bytes);
    if (current.section.empty()) {
        const auto end = bytes.find_last_not_of(" \t\r\n");
        Require(end != bytes.npos && bytes[end] == '}', "incomplete native character save");
        result.insert(end, ",\"J4SSaves\":" + std::string(section));
    } else {
        auto stringEnd = [bytes](size_t start) {
            for (size_t i = start + 1; i < bytes.size(); ++i) {
                if (bytes[i] == '\\') ++i;
                else if (bytes[i] == '"') return i;
            }
            throw std::runtime_error("incomplete native JSON string");
        };
        size_t depth = 0, value = bytes.npos, end = bytes.npos;
        for (size_t i = 0; i < bytes.size(); ++i) {
            if (bytes[i] == '"') {
                const auto closing = stringEnd(i);
                if (value == bytes.npos && depth == 1 && bytes.substr(i, closing - i + 1) == "\"J4SSaves\"") {
                    const auto colon = bytes.find_first_not_of(" \t\r\n", closing + 1);
                    if (colon != bytes.npos && bytes[colon] == ':') {
                        value = bytes.find_first_not_of(" \t\r\n", colon + 1);
                        Require(value != bytes.npos && bytes[value] == '{', "invalid RSSaves section value");
                    }
                }
                i = closing;
            } else if (bytes[i] == '{' || bytes[i] == '[') {
                ++depth;
            } else if (bytes[i] == '}' || bytes[i] == ']') {
                if (--depth == 1 && value != bytes.npos) {
                    end = i + 1;
                    break;
                }
            }
        }
        Require(value != bytes.npos && end != bytes.npos && end > value, "cannot find the embedded RSSaves section");
        result.replace(value, end - value, section);
    }
    Require(result.size() <= maxDocument, "expanded character save exceeds the native limit");
    const auto checked = Inspect(result);
    Require(checked.guid == current.guid && checked.generation == current.generation &&
            checked.section == section, "expanded character save did not validate");
    return result;
}

}
