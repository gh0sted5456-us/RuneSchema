#include "Store.h"
#include "NativeSaveJson.h"
#include <unordered_map>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>

namespace saves {
namespace {
constexpr int applicationId = 0x4a345353;
using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

struct SqlError { int code; };
void Check(int code, int expected = SQLITE_OK) {
    if (code != expected) throw SqlError{code};
}
Status ErrorStatus(int code) {
    return code == SQLITE_BUSY || code == SQLITE_LOCKED ? Status::Busy : Status::StorageError;
}

std::optional<std::string> CharacterKey(std::string_view guid) {
    if (guid.size() != 32 && guid.size() != 36) return {};
    std::string key;
    for (size_t i = 0; i < guid.size(); ++i) {
        const char c = guid[i];
        if (guid.size() == 36 && (i == 8 || i == 13 || i == 18 || i == 23)) {
            if (c != '-') return {};
        } else if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) {
            key += c;
        } else if (c >= 'A' && c <= 'F') {
            key += static_cast<char>(c + ('a' - 'A'));
        } else {
            return {};
        }
    }
    if (key == "00000000000000000000000000000000") return {};
    return key;
}

bool ValidOwner(std::string_view owner) {
    if (owner.size() > 96 || owner.find('.') == owner.npos) return false;
    bool start = true;
    for (char c : owner) {
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (alnum || (!start && (c == '_' || c == '-'))) start = false;
        else if (c == '.' && !start) start = true;
        else return false;
    }
    return !start;
}

Database Open(const char* path, bool create) {
    sqlite3* raw = nullptr;
    const int flags = SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0);
    const int rc = sqlite3_open_v2(path, &raw, flags, nullptr);
    Database database(raw, sqlite3_close);
    Check(rc);
    Check(sqlite3_busy_timeout(raw, 75));
    return database;
}

void Execute(sqlite3* database, const char* sql) {
    Check(sqlite3_exec(database, sql, nullptr, nullptr, nullptr));
}

Statement Prepare(sqlite3* database, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    const int rc = sqlite3_prepare_v2(database, sql, -1, &raw, nullptr);
    Statement statement(raw, sqlite3_finalize);
    Check(rc);
    return statement;
}

int Scalar(sqlite3* database, const char* sql) {
    auto statement = Prepare(database, sql);
    Check(sqlite3_step(statement.get()), SQLITE_ROW);
    return sqlite3_column_int(statement.get(), 0);
}

void BindKey(sqlite3_stmt* statement, const std::string& character, std::string_view owner) {
    Check(sqlite3_bind_text(statement, 1, character.data(), static_cast<int>(character.size()), SQLITE_STATIC));
    Check(sqlite3_bind_text(statement, 2, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC));
}

bool CheckFormat(sqlite3* database, bool create) {
    const auto id = Scalar(database, "PRAGMA application_id");
    const auto version = Scalar(database, "PRAGMA user_version");
    if (id == applicationId) return version == 1;
    if (!create || id != 0 || version != 0 || Scalar(database, "SELECT count(*) FROM sqlite_master") != 0) {
        return false;
    }
    Execute(database, "CREATE TABLE sections("
                      "character TEXT NOT NULL, owner TEXT NOT NULL,"
                      "schema INTEGER NOT NULL CHECK(schema BETWEEN 1 AND 2147483647),"
                      "revision INTEGER NOT NULL CHECK(revision > 0),"
                      "payload BLOB NOT NULL CHECK(length(payload) BETWEEN 1 AND 131072),"
                      "PRIMARY KEY(character, owner)) WITHOUT ROWID;"
                      "PRAGMA application_id = 1244943187; PRAGMA user_version = 1;");
    return true;
}

// Deleted sections leave a tombstone at their last revision. Older databases gain the
// table on their first delete; readers without it treat every section as live.
bool HasTombstones(sqlite3* database) {
    return Scalar(database, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='deleted_sections'") != 0;
}

void EnsureTombstones(sqlite3* database) {
    Execute(database, "CREATE TABLE IF NOT EXISTS deleted_sections("
                      "character TEXT NOT NULL, owner TEXT NOT NULL,"
                      "revision INTEGER NOT NULL CHECK(revision > 0),"
                      "PRIMARY KEY(character, owner)) WITHOUT ROWID");
}

std::int64_t TombstoneRevision(sqlite3* database, const std::string& character, std::string_view owner) {
    if (!HasTombstones(database)) return 0;
    auto statement = Prepare(database, "SELECT revision FROM deleted_sections WHERE character=?1 AND owner=?2");
    BindKey(statement.get(), character, owner);
    const int step = sqlite3_step(statement.get());
    if (step == SQLITE_DONE) return 0;
    Check(step, SQLITE_ROW);
    return sqlite3_column_int64(statement.get(), 0);
}
}

const char* Name(Status status) {
    switch (status) {
    case Status::Ok: return "ok";
    case Status::Missing: return "missing";
    case Status::Conflict: return "conflict";
    case Status::Invalid: return "invalid";
    case Status::Busy: return "busy";
    case Status::Incompatible: return "incompatible";
    case Status::StorageError: return "storage_error";
    case Status::Unavailable: return "unavailable";
    }
    return "storage_error";
}

namespace {
Status ReadEntry(const char* path, std::string_view character, std::string_view owner, bool native, Section& result) {
    result = {};
    const auto key = CharacterKey(character);
    if (!key || (!native && !ValidOwner(owner))) return Status::Invalid;
    try {
        // Use one snapshot for the format check and section read.
        if (!std::filesystem::exists(std::filesystem::u8path(path))) return Status::Missing;
        auto database = Open(path, false);
        Execute(database.get(), "BEGIN");
        if (!CheckFormat(database.get(), false)) return Status::Incompatible;
        if (native && Scalar(database.get(),
            "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_characters'") == 0) {
            return Status::Missing;
        }
        auto statement = Prepare(database.get(), native ?
            "SELECT revision, schema, payload FROM native_characters WHERE character=?1" :
            "SELECT revision, schema, payload FROM sections WHERE character=?1 AND owner=?2");
        if (native) Check(sqlite3_bind_text(statement.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        else BindKey(statement.get(), *key, owner);
        const int step = sqlite3_step(statement.get());
        if (step == SQLITE_DONE) return Status::Missing;
        Check(step, SQLITE_ROW);
        const auto revision = sqlite3_column_int64(statement.get(), 0);
        const auto schema = sqlite3_column_int64(statement.get(), 1);
        const int size = sqlite3_column_bytes(statement.get(), 2);
        const auto* data = static_cast<const char*>(sqlite3_column_blob(statement.get(), 2));
        if (revision <= 0 || schema <= 0 || schema > std::numeric_limits<int>::max() ||
            !data || size <= 0 || (!native && size > maxPayload) || sqlite3_column_type(statement.get(), 2) != SQLITE_BLOB) {
            return Status::StorageError;
        }
        result = {revision, static_cast<int>(schema), std::string(data, size)};
        return Status::Ok;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    } catch (const std::filesystem::filesystem_error&) {
        return Status::StorageError;
    }
}

Status WriteEntry(const char* path, std::string_view character, std::string_view owner, bool native,
                  std::int64_t expected, int schema, std::string_view payload, std::int64_t& revision,
                  bool preservePrevious = false) {
    revision = 0;
    const auto key = CharacterKey(character);
    const auto maxSize = native ? std::numeric_limits<int>::max() : maxPayload;
    if (!key || (!native && !ValidOwner(owner)) || schema <= 0 || expected < 0 ||
        expected == std::numeric_limits<std::int64_t>::max() ||
        payload.empty() || payload.size() > static_cast<size_t>(maxSize)) return Status::Invalid;
    try {
        auto database = Open(path, expected == 0);
        Execute(database.get(), "PRAGMA synchronous=FULL; BEGIN IMMEDIATE");
        if (!CheckFormat(database.get(), expected == 0)) return Status::Incompatible;
        if (native) {
            // Existing databases gain this table on their first native commit.
            Execute(database.get(), "CREATE TABLE IF NOT EXISTS native_characters("
                "character TEXT NOT NULL PRIMARY KEY,"
                "schema INTEGER NOT NULL CHECK(schema BETWEEN 1 AND 2147483647),"
                "revision INTEGER NOT NULL CHECK(revision > 0),"
                "payload BLOB NOT NULL CHECK(length(payload) > 0)) WITHOUT ROWID");
        }
        if (native && expected && preservePrevious) {
            // SaveCount can restart on a dedicated world. Retain the displaced
            // character in the same transaction as the confirmed replacement.
            Execute(database.get(), "CREATE TABLE IF NOT EXISTS native_recovery("
                "character TEXT NOT NULL, revision INTEGER NOT NULL, schema INTEGER NOT NULL,"
                "payload BLOB NOT NULL, PRIMARY KEY(character,revision)) WITHOUT ROWID");
            auto save = Prepare(database.get(), "INSERT INTO native_recovery(character,revision,schema,payload) "
                "SELECT character,revision,schema,payload FROM native_characters WHERE character=?1 AND revision=?2");
            Check(sqlite3_bind_text(save.get(),1,key->c_str(),-1,SQLITE_STATIC));
            Check(sqlite3_bind_int64(save.get(),2,expected));
            Check(sqlite3_step(save.get()),SQLITE_DONE);
            if (sqlite3_changes(database.get()) != 1) return Status::Conflict;
            auto trim = Prepare(database.get(), "DELETE FROM native_recovery WHERE character=?1 AND revision NOT IN "
                "(SELECT revision FROM native_recovery WHERE character=?1 ORDER BY revision DESC LIMIT 4)");
            Check(sqlite3_bind_text(trim.get(),1,key->c_str(),-1,SQLITE_STATIC));
            Check(sqlite3_step(trim.get()),SQLITE_DONE);
        }
        const char* insert = native ?
            "INSERT OR IGNORE INTO native_characters(character,schema,revision,payload) VALUES(?1,?3,1,?4)" :
            "INSERT OR IGNORE INTO sections(character,owner,schema,revision,payload) VALUES(?1,?2,?3,?5,?4)";
        const char* update = native ?
            "UPDATE native_characters SET schema=?3,payload=?4,revision=revision+1 "
            "WHERE character=?1 AND revision=?5 AND schema<=?3" :
            "UPDATE sections SET schema=?3,payload=?4,revision=revision+1 "
            "WHERE character=?1 AND owner=?2 AND revision=?5 AND schema<=?3";
        // A section recreated after a delete continues past its tombstone, so its new copy
        // outranks the copies the tombstone suppresses.
        const auto buried = !native && expected == 0 ? TombstoneRevision(database.get(), *key, owner) : 0;
        if (buried == std::numeric_limits<std::int64_t>::max()) return Status::StorageError;
        auto statement = Prepare(database.get(), expected == 0 ? insert : update);
        if (native) Check(sqlite3_bind_text(statement.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        else BindKey(statement.get(), *key, owner);
        Check(sqlite3_bind_int(statement.get(), 3, schema));
        Check(sqlite3_bind_blob(statement.get(), 4, payload.data(), static_cast<int>(payload.size()), SQLITE_STATIC));
        if (expected != 0) Check(sqlite3_bind_int64(statement.get(), 5, expected));
        else if (!native) Check(sqlite3_bind_int64(statement.get(), 5, buried + 1));
        Check(sqlite3_step(statement.get()), SQLITE_DONE);
        if (sqlite3_changes(database.get()) != 1) return Status::Conflict;
        if (buried != 0) {
            auto clear = Prepare(database.get(), "DELETE FROM deleted_sections WHERE character=?1 AND owner=?2");
            BindKey(clear.get(), *key, owner);
            Check(sqlite3_step(clear.get()), SQLITE_DONE);
        }
        Execute(database.get(), "COMMIT");
        revision = expected != 0 ? expected + 1 : buried + 1;
        return Status::Ok;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    }
}
}

namespace {
std::string_view Text(sqlite3_stmt* statement, int column) {
    auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement, column));
    return text ? std::string_view(text, sqlite3_column_bytes(statement, column)) : std::string_view{};
}

std::string DecodeHex(std::string_view hex) {
    if (hex.empty() || hex.size() % 2 || hex.size() > maxPayload * 2) return {};
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string data(hex.size() / 2, '\0');
    for (size_t i = 0; i < data.size(); ++i) {
        const int high = digit(hex[i * 2]), low = digit(hex[i * 2 + 1]);
        if (high < 0 || low < 0) return {};
        data[i] = static_cast<char>(high * 16 + low);
    }
    return data;
}
}

Status SyncSections(const char* path, std::string_view character, std::string& envelope, SectionSync mode) {
    const auto key = CharacterKey(character);
    if (!key || envelope.size() > native::maxDocument) return Status::Invalid;
    const std::string_view base = envelope.empty() ? R"({"format":1,"mods":{}})" : std::string_view(envelope);
    try {
        const bool hasIncoming = base.find("\"sections\"") != base.npos || base.find("\\u") != base.npos;
        const bool exists = std::filesystem::exists(std::filesystem::u8path(path));
        if (!hasIncoming && (mode != SectionSync::Embed || !exists)) return Status::Ok;

        // Avoid taking a write lock or forcing a synchronous=FULL disk fsync when no
        // incoming sections need to be written to the database (the common auto-save case).
        const bool mayWrite = hasIncoming || !exists;
        auto database = Open(path, !exists);
        if (mayWrite) Execute(database.get(), "PRAGMA synchronous=FULL; BEGIN IMMEDIATE");
        else Execute(database.get(), "BEGIN");
        if (!CheckFormat(database.get(), !exists)) return Status::Incompatible;
        auto shape = Prepare(database.get(),
            "SELECT json_type(?1,'$.sections'),"
            " (SELECT count(*) FROM json_each(?1) WHERE key='sections'),"
            " EXISTS(SELECT 1 FROM json_each(?1,'$.sections') GROUP BY key HAVING count(*)>1)");
        Check(sqlite3_bind_text(shape.get(), 1, base.data(), static_cast<int>(base.size()), SQLITE_STATIC));
        Check(sqlite3_step(shape.get()), SQLITE_ROW);
        if (sqlite3_column_int(shape.get(), 1) > 1 || sqlite3_column_int(shape.get(), 2) ||
            (sqlite3_column_type(shape.get(), 0) != SQLITE_NULL && Text(shape.get(), 0) != "object"))
            return Status::Incompatible;

        // Unrecognized entries reserve their key. Keep those records intact on save.
        std::unordered_map<std::string, Section> embedded;
        // Embedded copies at or below a tombstone were deleted; they are dropped on save.
        std::vector<std::string> buried;
        if (hasIncoming) {
            auto incoming = Prepare(database.get(),
                "SELECT key,type,CASE WHEN type='array' THEN json_array_length(value) END,"
                " CASE WHEN type='array' AND json_type(value,'$[0]')='integer' THEN json_extract(value,'$[0]') END,"
                " CASE WHEN type='array' AND json_type(value,'$[1]')='integer' THEN json_extract(value,'$[1]') END,"
                " CASE WHEN type='array' AND json_type(value,'$[2]')='text' THEN json_extract(value,'$[2]') END"
                " FROM json_each(?1,'$.sections')");
            Check(sqlite3_bind_text(incoming.get(), 1, base.data(), static_cast<int>(base.size()), SQLITE_STATIC));
            auto import = Prepare(database.get(),
                "INSERT INTO sections(character,owner,schema,revision,payload) VALUES(?1,?2,?3,?4,?5)"
                " ON CONFLICT(character,owner) DO UPDATE SET schema=excluded.schema,"
                " revision=excluded.revision,payload=excluded.payload"
                " WHERE excluded.revision>sections.revision AND excluded.schema>=sections.schema");
            for (int step; (step = sqlite3_step(incoming.get())) != SQLITE_DONE;) {
                Check(step, SQLITE_ROW);
                const auto owner = Text(incoming.get(), 0);
                if (!ValidOwner(owner)) continue;
                auto& record = embedded[std::string(owner)];
                if (Text(incoming.get(), 1) != "array" || sqlite3_column_int(incoming.get(), 2) != 3 ||
                    sqlite3_column_type(incoming.get(), 3) != SQLITE_INTEGER ||
                    sqlite3_column_type(incoming.get(), 4) != SQLITE_INTEGER ||
                    sqlite3_column_type(incoming.get(), 5) != SQLITE_TEXT) continue;
                const auto schema = sqlite3_column_int64(incoming.get(), 3);
                const auto revision = sqlite3_column_int64(incoming.get(), 4);
                auto payload = DecodeHex(Text(incoming.get(), 5));
                if (schema <= 0 || schema > std::numeric_limits<int>::max() || revision <= 0 || payload.empty()) continue;
                record = {revision, static_cast<int>(schema), std::move(payload)};
                if (const auto tombstone = TombstoneRevision(database.get(), *key, owner); tombstone >= revision) {
                    buried.emplace_back(owner);
                    continue;
                }
                BindKey(import.get(), *key, owner);
                Check(sqlite3_bind_int(import.get(), 3, record.schema));
                Check(sqlite3_bind_int64(import.get(), 4, record.revision));
                Check(sqlite3_bind_blob(import.get(), 5, record.payload.data(),
                                        static_cast<int>(record.payload.size()), SQLITE_STATIC));
                Check(sqlite3_step(import.get()), SQLITE_DONE);
                Check(sqlite3_reset(import.get()));
                Check(sqlite3_clear_bindings(import.get()));
            }
        }
        std::string result;
        if (mode != SectionSync::Load) {
            auto local = Prepare(database.get(),
                "SELECT owner,schema,revision,hex(payload) FROM sections WHERE character=?1 ORDER BY owner");
            Check(sqlite3_bind_text(local.get(), 1, key->c_str(), -1, SQLITE_STATIC));
            std::string patch = R"({"sections":{)";
            const auto header = patch.size();
            for (int step; (step = sqlite3_step(local.get())) != SQLITE_DONE;) {
                Check(step, SQLITE_ROW);
                const auto owner = Text(local.get(), 0);
                if (!ValidOwner(owner)) return Status::StorageError;
                const auto schema = sqlite3_column_int(local.get(), 1);
                const auto revision = sqlite3_column_int64(local.get(), 2);
                const auto hex = Text(local.get(), 3);
                const auto found = embedded.find(std::string(owner));
                if (mode == SectionSync::Companion) {
                    if (found == embedded.end()) continue;
                    const auto& prior = found->second;
                    if (prior.schema == 0 || schema < prior.schema || revision < prior.revision ||
                        (revision == prior.revision && (schema != prior.schema || DecodeHex(hex) != prior.payload))) continue;
                } else if (found != embedded.end() && (found->second.schema == 0 ||
                           found->second.revision >= revision || found->second.schema > schema)) continue;
                if (patch.size() != header) patch += ',';
                patch += '"';
                patch += owner;
                if (mode == SectionSync::Companion) {
                    patch += "\":null";
                } else {
                    patch += "\":[" + std::to_string(schema) + ',' + std::to_string(revision) + ",\"";
                    patch += hex;
                    patch += "\"]";
                }
                if (patch.size() > native::maxDocument) return Status::Invalid;
            }
            for (const auto& owner : buried) {
                if (patch.size() != header) patch += ',';
                patch += '"' + owner + "\":null";
            }
            if (patch.size() != header) {
                patch += "}}";
                auto merge = Prepare(database.get(), "SELECT json_patch(?1,?2)");
                Check(sqlite3_bind_text(merge.get(), 1, base.data(), static_cast<int>(base.size()), SQLITE_STATIC));
                Check(sqlite3_bind_text(merge.get(), 2, patch.data(), static_cast<int>(patch.size()), SQLITE_STATIC));
                Check(sqlite3_step(merge.get()), SQLITE_ROW);
                result = Text(merge.get(), 0);
                if (result.empty() || result.size() > native::maxDocument) return Status::Invalid;
            }
        }
        Check(sqlite3_reset(shape.get()));
        if (mayWrite) Execute(database.get(), "COMMIT");
        if (!result.empty()) envelope = std::move(result);
        return Status::Ok;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    } catch (const std::filesystem::filesystem_error&) {
        return Status::StorageError;
    }
}

Status Read(const char* path, std::string_view character, std::string_view owner, Section& result) {
    return ReadEntry(path, character, owner, false, result);
}

Status Write(const char* path, std::string_view character, std::string_view owner,
             std::int64_t expected, int schema, std::string_view payload, std::int64_t& revision) {
    return WriteEntry(path, character, owner, false, expected, schema, payload, revision);
}

Status Delete(const char* path, std::string_view character, std::string_view owner, std::int64_t expected) {
    const auto key = CharacterKey(character);
    if (!key || !ValidOwner(owner) || expected < 0) return Status::Invalid;
    try {
        if (!std::filesystem::exists(std::filesystem::u8path(path))) return Status::Missing;
        auto database = Open(path, false);
        Execute(database.get(), "PRAGMA synchronous=FULL; BEGIN IMMEDIATE");
        if (!CheckFormat(database.get(), false)) return Status::Incompatible;
        std::int64_t current = 0;
        {
            auto read = Prepare(database.get(), "SELECT revision FROM sections WHERE character=?1 AND owner=?2");
            BindKey(read.get(), *key, owner);
            const int step = sqlite3_step(read.get());
            if (step == SQLITE_ROW) current = sqlite3_column_int64(read.get(), 0);
            else Check(step, SQLITE_DONE);
        }
        // expected names the newest copy the caller is removing, which may be an embedded
        // copy the database never imported. A newer stored copy means the caller is stale.
        if (current == 0 && expected == 0) return Status::Missing;
        if (expected != 0 && current > expected) return Status::Conflict;
        const auto revision = (std::max)({current, expected, TombstoneRevision(database.get(), *key, owner)});
        EnsureTombstones(database.get());
        auto remove = Prepare(database.get(), "DELETE FROM sections WHERE character=?1 AND owner=?2");
        BindKey(remove.get(), *key, owner);
        Check(sqlite3_step(remove.get()), SQLITE_DONE);
        auto bury = Prepare(database.get(),
            "INSERT INTO deleted_sections(character,owner,revision) VALUES(?1,?2,?3)"
            " ON CONFLICT(character,owner) DO UPDATE SET revision=max(revision,excluded.revision)");
        BindKey(bury.get(), *key, owner);
        Check(sqlite3_bind_int64(bury.get(), 3, revision));
        Check(sqlite3_step(bury.get()), SQLITE_DONE);
        Execute(database.get(), "COMMIT");
        return Status::Ok;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    } catch (const std::filesystem::filesystem_error&) {
        return Status::StorageError;
    }
}

Status List(const char* path, std::string_view character, std::vector<Listing>& result) {
    result.clear();
    const auto key = CharacterKey(character);
    if (!key) return Status::Invalid;
    try {
        if (!std::filesystem::exists(std::filesystem::u8path(path))) return Status::Ok;
        auto database = Open(path, false);
        Execute(database.get(), "BEGIN");
        if (!CheckFormat(database.get(), false)) return Status::Incompatible;
        auto statement = Prepare(database.get(),
            "SELECT owner, revision, schema, length(payload) FROM sections WHERE character=?1 ORDER BY owner LIMIT 4097");
        Check(sqlite3_bind_text(statement.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        for (int step; (step = sqlite3_step(statement.get())) != SQLITE_DONE;) {
            Check(step, SQLITE_ROW);
            if (result.size() == 4096) return Status::StorageError;
            const auto owner = Text(statement.get(), 0);
            const auto size = sqlite3_column_int64(statement.get(), 3);
            if (!ValidOwner(owner) || size <= 0 || size > maxPayload) return Status::StorageError;
            result.push_back({std::string(owner), sqlite3_column_int64(statement.get(), 1),
                              sqlite3_column_int(statement.get(), 2), static_cast<std::uint32_t>(size)});
        }
        return Status::Ok;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    } catch (const std::filesystem::filesystem_error&) {
        return Status::StorageError;
    }
}

namespace {
bool HasReceipts(sqlite3* database) {
    return Scalar(database, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='embedded_saves'") != 0;
}
bool ValidRuntime(int runtime) { return runtime == 1 || runtime == 2; }
}

Status RecordEmbedded(const char* path, std::string_view character, int runtime,
                      std::int64_t generation, std::string_view envelope, bool verifiedNative) {
    const auto key = CharacterKey(character);
    if (!key || !ValidRuntime(runtime) || generation < 0 || envelope.size() > native::maxDocument) return Status::Invalid;
    const std::string_view base = envelope.empty() ? R"({"format":1,"mods":{}})" : envelope;
    try {
        auto database = Open(path, true);
        Execute(database.get(), "PRAGMA synchronous=FULL; BEGIN IMMEDIATE");
        if (!CheckFormat(database.get(), true)) return Status::Incompatible;
        // Existing databases gain these tables on their first receipt; older readers ignore them.
        Execute(database.get(), "CREATE TABLE IF NOT EXISTS embedded_saves("
            "character TEXT NOT NULL, runtime INTEGER NOT NULL CHECK(runtime IN (1,2)),"
            "generation INTEGER NOT NULL CHECK(generation >= 0),"
            "PRIMARY KEY(character, runtime)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS embedded_sections("
            "character TEXT NOT NULL, runtime INTEGER NOT NULL, owner TEXT NOT NULL,"
            "schema INTEGER NOT NULL CHECK(schema BETWEEN 1 AND 2147483647),"
            "revision INTEGER NOT NULL CHECK(revision > 0),"
            "PRIMARY KEY(character, runtime, owner)) WITHOUT ROWID");
        {
            auto prior = Prepare(database.get(), "SELECT generation FROM embedded_saves WHERE character=?1 AND runtime=?2");
            Check(sqlite3_bind_text(prior.get(), 1, key->c_str(), -1, SQLITE_STATIC));
            Check(sqlite3_bind_int(prior.get(), 2, runtime));
            const int step = sqlite3_step(prior.get());
            if (!verifiedNative && step == SQLITE_ROW && sqlite3_column_int64(prior.get(), 0) >= generation) return Status::Conflict;
            if (step != SQLITE_ROW) Check(step, SQLITE_DONE);
        }
        auto shape = Prepare(database.get(),
            "SELECT json_valid(?1), CASE WHEN json_valid(?1) THEN json_type(?1,'$.sections') END,"
            " CASE WHEN json_valid(?1) THEN EXISTS(SELECT 1 FROM json_each(?1,'$.sections') GROUP BY key HAVING count(*)>1) END");
        Check(sqlite3_bind_text(shape.get(), 1, base.data(), static_cast<int>(base.size()), SQLITE_STATIC));
        Check(sqlite3_step(shape.get()), SQLITE_ROW);
        if (!sqlite3_column_int(shape.get(), 0) || sqlite3_column_int(shape.get(), 2) ||
            (sqlite3_column_type(shape.get(), 1) != SQLITE_NULL && Text(shape.get(), 1) != "object"))
            return Status::Invalid; // Nothing was changed: the transaction rolls back when the database closes.
        auto clear = Prepare(database.get(), "DELETE FROM embedded_sections WHERE character=?1 AND runtime=?2");
        Check(sqlite3_bind_text(clear.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        Check(sqlite3_bind_int(clear.get(), 2, runtime));
        Check(sqlite3_step(clear.get()), SQLITE_DONE);
        // Only well-formed [schema, revision, "HEX"] entries count as embedded. Null or reserved
        // entries are not data this save carries.
        auto entries = Prepare(database.get(),
            "SELECT key, json_extract(value,'$[0]'), json_extract(value,'$[1]'), json_extract(value,'$[2]')"
            " FROM json_each(?1,'$.sections')"
            " WHERE type='array' AND json_array_length(value)=3 AND json_type(value,'$[0]')='integer'"
            " AND json_type(value,'$[1]')='integer' AND json_type(value,'$[2]')='text'");
        Check(sqlite3_bind_text(entries.get(), 1, base.data(), static_cast<int>(base.size()), SQLITE_STATIC));
        auto insert = Prepare(database.get(),
            "INSERT INTO embedded_sections(character,runtime,owner,schema,revision) VALUES(?1,?2,?3,?4,?5)");
        for (int step; (step = sqlite3_step(entries.get())) != SQLITE_DONE;) {
            Check(step, SQLITE_ROW);
            const auto owner = Text(entries.get(), 0);
            const auto schema = sqlite3_column_int64(entries.get(), 1);
            const auto revision = sqlite3_column_int64(entries.get(), 2);
            if (!ValidOwner(owner) || schema <= 0 || schema > std::numeric_limits<int>::max() || revision <= 0 ||
                DecodeHex(Text(entries.get(), 3)).empty()) continue;
            Check(sqlite3_bind_text(insert.get(), 1, key->c_str(), -1, SQLITE_STATIC));
            Check(sqlite3_bind_int(insert.get(), 2, runtime));
            Check(sqlite3_bind_text(insert.get(), 3, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC));
            Check(sqlite3_bind_int(insert.get(), 4, static_cast<int>(schema)));
            Check(sqlite3_bind_int64(insert.get(), 5, revision));
            Check(sqlite3_step(insert.get()), SQLITE_DONE);
            Check(sqlite3_reset(insert.get()));
            Check(sqlite3_clear_bindings(insert.get()));
        }
        auto upsert = Prepare(database.get(),
            "INSERT INTO embedded_saves(character,runtime,generation) VALUES(?1,?2,?3)"
            " ON CONFLICT(character,runtime) DO UPDATE SET generation=excluded.generation");
        Check(sqlite3_bind_text(upsert.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        Check(sqlite3_bind_int(upsert.get(), 2, runtime));
        Check(sqlite3_bind_int64(upsert.get(), 3, generation));
        Check(sqlite3_step(upsert.get()), SQLITE_DONE);
        Execute(database.get(), "COMMIT");
        return Status::Ok;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    } catch (const std::filesystem::filesystem_error&) {
        return Status::StorageError;
    }
}

Status ReadEmbedded(const char* path, std::string_view character, int runtime, std::string_view owner,
                    std::int64_t& revision, std::int64_t& generation) {
    revision = 0;
    generation = 0;
    const auto key = CharacterKey(character);
    if (!key || !ValidRuntime(runtime) || !ValidOwner(owner)) return Status::Invalid;
    try {
        if (!std::filesystem::exists(std::filesystem::u8path(path))) return Status::Missing;
        auto database = Open(path, false);
        Execute(database.get(), "BEGIN");
        if (!CheckFormat(database.get(), false)) return Status::Incompatible;
        if (!HasReceipts(database.get())) return Status::Missing;
        auto save = Prepare(database.get(), "SELECT generation FROM embedded_saves WHERE character=?1 AND runtime=?2");
        Check(sqlite3_bind_text(save.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        Check(sqlite3_bind_int(save.get(), 2, runtime));
        int step = sqlite3_step(save.get());
        if (step == SQLITE_DONE) return Status::Missing;
        Check(step, SQLITE_ROW);
        const auto saved = sqlite3_column_int64(save.get(), 0);
        auto section = Prepare(database.get(),
            "SELECT revision FROM embedded_sections WHERE character=?1 AND runtime=?2 AND owner=?3");
        Check(sqlite3_bind_text(section.get(), 1, key->c_str(), -1, SQLITE_STATIC));
        Check(sqlite3_bind_int(section.get(), 2, runtime));
        Check(sqlite3_bind_text(section.get(), 3, owner.data(), static_cast<int>(owner.size()), SQLITE_STATIC));
        step = sqlite3_step(section.get());
        generation = saved;
        if (step == SQLITE_DONE) return Status::Missing;
        Check(step, SQLITE_ROW);
        revision = sqlite3_column_int64(section.get(), 0);
        return revision > 0 ? Status::Ok : Status::StorageError;
    } catch (const SqlError& error) {
        return ErrorStatus(error.code);
    } catch (const std::filesystem::filesystem_error&) {
        return Status::StorageError;
    }
}

Status ReadNative(const char* path, std::string_view character, Section& result) {
    return ReadEntry(path, character, {}, true, result);
}

Status WriteNative(const char* path, std::string_view character, std::int64_t expected,
                   int schema, std::string_view document, std::int64_t& revision, bool preservePrevious) {
    return WriteEntry(path, character, {}, true, expected, schema, document, revision, preservePrevious);
}
}
