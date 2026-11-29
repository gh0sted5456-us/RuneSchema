#include "NativeLoad.h"
#include "NativeSaveJson.h"
#include "Store.h"
#include <optional>
#include <mutex>
#include <unordered_map>

namespace saves::native {
namespace {
std::mutex loadedMutex;
std::unordered_map<std::string,std::int64_t> loaded;
struct IdentityRecord { std::string guid; int64_t generation; };
IdentityRecord ReadIdentity(std::string_view bytes) {
    sqlite3* raw = nullptr;
    const auto opened=sqlite3_open(":memory:", &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    Require(opened == SQLITE_OK, "native identity validation unavailable");
    sqlite3_stmt* stmt = nullptr;
    constexpr auto sql = R"SQL(
        SELECT json_extract(?1, '$.meta_data.char_guid'), json_extract(?1, '$.SaveCount')
        WHERE json_type(?1) = 'object'
          AND json_type(?1, '$.meta_data') = 'object'
          AND json_type(?1, '$.meta_data.char_guid') = 'text'
          AND json_type(?1, '$.SaveCount') = 'integer' AND json_extract(?1, '$.SaveCount') >= 0
          AND json_type(?1, '$.Version') = 'integer' AND json_extract(?1, '$.Version') = ?2
          AND NOT EXISTS (SELECT 1 FROM json_each(?1) GROUP BY key HAVING count(*) > 1)
          AND NOT EXISTS (SELECT 1 FROM json_each(?1, '$.meta_data') GROUP BY key HAVING count(*) > 1)
    )SQL";
    Require(sqlite3_prepare_v2(db.get(), sql, -1, &stmt, nullptr) == SQLITE_OK,
            "native identity validation unavailable");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> query(stmt, sqlite3_finalize);
    Require(sqlite3_bind_text(stmt, 1, bytes.data(), static_cast<int>(bytes.size()), SQLITE_STATIC) == SQLITE_OK &&
            sqlite3_bind_int(stmt, 2, nativeVersion) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW,
            "native load has no verified character identity and generation");
    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    return {Identity(std::string(text, sqlite3_column_bytes(stmt, 0))), sqlite3_column_int64(stmt, 1)};
}

bool SameNativeFields(std::string_view a, std::string_view b) {
    sqlite3* raw = nullptr;
    const auto opened=sqlite3_open(":memory:", &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    Require(opened == SQLITE_OK, "native comparison unavailable");
    sqlite3_stmt* stmt = nullptr;
    Require(sqlite3_prepare_v2(db.get(),
        "SELECT json_remove(?1,'$.J4SSaves') = json_remove(?2,'$.J4SSaves')", -1, &stmt, nullptr) == SQLITE_OK,
        "native comparison unavailable");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> query(stmt, sqlite3_finalize);
    Require(sqlite3_bind_text(stmt, 1, a.data(), static_cast<int>(a.size()), SQLITE_STATIC) == SQLITE_OK &&
            sqlite3_bind_text(stmt, 2, b.data(), static_cast<int>(b.size()), SQLITE_STATIC) == SQLITE_OK &&
            sqlite3_step(stmt) == SQLITE_ROW, "native comparison unavailable");
    return sqlite3_column_int(stmt, 0) != 0;
}
}

NativeLoad LoadPrimary(const char* journal, const char* sections, std::string_view bytes,
                       bool providerSucceeded, bool companion, std::string_view onlyCharacter) {
    Require(journal && sections && !bytes.empty() && bytes.size() <= maxDocument &&
            bytes.find('\0') == bytes.npos, "invalid native load document");
    const auto identity = ReadIdentity(bytes);
    if (!onlyCharacter.empty() && identity.guid != Identity(std::string(onlyCharacter))) return {std::string(bytes)};
    std::optional<Document> incoming;
    try { incoming = Inspect(bytes, true); } catch (const std::runtime_error&) {}
    if (providerSucceeded && incoming && incoming->rosterOnly) return {std::string(bytes)};

    Section retained;
    const auto status = ReadNative(journal, identity.guid, retained);
    Require(status == Status::Ok || status == Status::Missing, "native primary store unavailable");
    std::optional<Document> previous;
    if (status == Status::Ok) {
        Require(retained.schema == nativeVersion && retained.payload.size() <= maxDocument,
                "native primary schema differs");
        previous = Inspect(retained.payload);
        Require(previous->guid == identity.guid, "native primary GUID differs");
    }

    const bool failed = !providerSucceeded || !incoming;
    if (failed)
        Require(previous && previous->generation >= identity.generation,
                "no complete native primary copy can recover this load without rolling back newer progress");
    const bool primary = failed || (previous && previous->generation > identity.generation);
    if (!primary && previous && previous->generation == identity.generation)
        Require(SameNativeFields(bytes, retained.payload), "same-generation native character conflict; originals retained");
    auto selected = primary ? retained.payload : std::string(bytes);
    auto current = primary ? *previous : *incoming;
    auto envelope = current.section;
    if (envelope.empty() && previous) envelope = previous->section;
    if (envelope.empty()) envelope = R"({"format":1,"mods":{}})";
    Require(SyncSections(sections, identity.guid, envelope, SectionSync::Load) == Status::Ok,
            "cannot load primary mod sections");
    Require(SyncSections(sections, identity.guid, envelope, companion ? SectionSync::Companion : SectionSync::Embed)
                == Status::Ok, "cannot compose primary mod sections");
    auto complete = WithModSection(selected, current, envelope);
    Require(Inspect(complete).guid == identity.guid, "native primary load changed the character GUID");
    if (retained.payload != complete) {
        int64_t revision = 0;
        Require(WriteNative(journal, identity.guid, retained.revision, nativeVersion, complete, revision) == Status::Ok,
                "cannot retain complete native primary load");
    }
    return {complete, complete != bytes || !providerSucceeded, primary, identity.guid, current.generation};
}
void RememberPrimaryLoad(std::string_view character,std::int64_t generation) {
    Require(generation>=0,"invalid loaded primary generation");
    const auto key=Identity(std::string(character));
    std::lock_guard lock(loadedMutex);loaded[key]=generation;
}
std::optional<std::int64_t> PrimaryLoadGeneration(std::string_view character) {
    const auto key=Identity(std::string(character));
    std::lock_guard lock(loadedMutex);
    const auto found=loaded.find(key);
    return found==loaded.end()?std::optional<std::int64_t>{}:found->second;
}
void ClearPrimaryLoads() {std::lock_guard lock(loadedMutex);loaded.clear();}
}
