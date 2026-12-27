#include "SkillRetention.h"
#include "NativeSaveJson.h"
#include "Store.h"
#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace saves::native {
namespace {
constexpr auto skillsPath = "$.GameProgress.Skills.Skills";
using Db = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
using Stmt = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Db Memory() {
    sqlite3* raw = nullptr;
    const auto opened = sqlite3_open(":memory:", &raw);
    Db db(raw, sqlite3_close);
    Require(opened == SQLITE_OK, "skill validation unavailable");
    return db;
}
Stmt Prepare(sqlite3* db, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    Require(sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) == SQLITE_OK, "skill validation unavailable");
    return Stmt(raw, sqlite3_finalize);
}
void Bind(sqlite3_stmt* s, int index, std::string_view text) {
    Require(sqlite3_bind_text(s, index, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT) == SQLITE_OK,
            "skill validation unavailable");
}
std::string Column(sqlite3_stmt* s, int column) {
    const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(s, column));
    return data ? std::string(data, sqlite3_column_bytes(s, column)) : std::string{};
}
std::string Scalar(sqlite3* db, const char* sql, std::string_view a, std::string_view b = {}, bool second = false) {
    auto s = Prepare(db, sql);
    Bind(s.get(), 1, a);
    if (second) Bind(s.get(), 2, b);
    Require(sqlite3_step(s.get()) == SQLITE_ROW, "skill JSON could not be composed");
    return Column(s.get(), 0);
}

struct Row {
    std::string raw;               // The entry's JSON text.
    std::optional<std::string> id; // Present when Id is text.
    std::optional<std::int64_t> xp;
};
// Entries of GameProgress.Skills.Skills, or nullopt when the document has no such array.
std::optional<std::vector<Row>> Rows(sqlite3* db, std::string_view document) {
    auto s = Prepare(db, R"SQL(
        SELECT CASE WHEN json_type(?1, ?2) = 'array' THEN 1 ELSE 0 END)SQL");
    Bind(s.get(), 1, document);
    Bind(s.get(), 2, skillsPath);
    if (sqlite3_step(s.get()) != SQLITE_ROW || sqlite3_column_int(s.get(), 0) != 1) return std::nullopt;
    auto each = Prepare(db, R"SQL(
        SELECT CASE WHEN type IN ('object','array') THEN value WHEN type IN ('true','false','null') THEN type
                    ELSE json_quote(value) END,
               CASE WHEN type = 'object' AND json_type(value, '$.Id') = 'text' THEN json_extract(value, '$.Id') END,
               CASE WHEN type = 'object' AND json_type(value, '$.Xp') IN ('integer','real') THEN CAST(json_extract(value, '$.Xp') AS INTEGER) END,
               type
        FROM json_each(?1, ?2) ORDER BY key)SQL");
    Bind(each.get(), 1, document);
    Bind(each.get(), 2, skillsPath);
    std::vector<Row> rows;
    int rc;
    while ((rc = sqlite3_step(each.get())) == SQLITE_ROW) {
        Row row;
        row.raw = Column(each.get(), 0);
        if (sqlite3_column_type(each.get(), 1) != SQLITE_NULL) row.id = Column(each.get(), 1);
        if (sqlite3_column_type(each.get(), 2) != SQLITE_NULL) row.xp = sqlite3_column_int64(each.get(), 2);
        rows.push_back(std::move(row));
    }
    Require(rc == SQLITE_DONE, "skill entries unreadable");
    return rows;
}

std::map<std::string, std::int64_t> ParseKept(sqlite3* db, std::string_view payload) {
    std::map<std::string, std::int64_t> kept;
    if (payload.empty()) return kept;
    auto s = Prepare(db, R"SQL(
        SELECT key, value FROM json_each(?1, '$.skills')
        WHERE json_valid(?1) AND json_extract(?1, '$.format') = 1 AND type = 'integer' AND value >= 0)SQL");
    Bind(s.get(), 1, payload);
    while (sqlite3_step(s.get()) == SQLITE_ROW) kept[Column(s.get(), 0)] = sqlite3_column_int64(s.get(), 1);
    return kept;
}
std::string ComposeKept(sqlite3* db, const std::map<std::string, std::int64_t>& kept) {
    std::string skills = "{";
    for (const auto& [id, xp] : kept) {
        if (skills.size() > 1) skills += ',';
        skills += Scalar(db, "SELECT json_quote(?1)", id) + ':' + std::to_string(xp);
    }
    return R"({"format":1,"skills":)" + skills + "}}";
}
void Raise(std::map<std::string, std::int64_t>& kept, const std::string& id, std::int64_t xp, bool& changed) {
    auto [it, inserted] = kept.try_emplace(id, xp);
    if (inserted) changed = true;
    else if (xp > it->second) { it->second = xp; changed = true; }
}
}

SkillPass RetainSkills(const char* sections, std::string_view document, std::string_view previous,
                       const std::unordered_set<std::string>& registered, bool restoreKept) {
    SkillPass pass{std::string(document)};
    if (!sections || registered.empty() || document.empty()) return pass;
    std::optional<Document> character;
    try { character = Inspect(document); } catch (const std::runtime_error&) { return pass; }
    if (character->rosterOnly) return pass;
    auto db = Memory();
    auto rows = Rows(db.get(), document);
    if (!rows) return pass;

    Section stored;
    const auto status = Read(sections, character->guid, keptSkillsOwner, stored);
    const bool storeReadable = status == Status::Ok || status == Status::Missing;
    auto kept = status == Status::Ok ? ParseKept(db.get(), stored.payload) : std::map<std::string, std::int64_t>{};
    bool keptChanged = false;

    // 1. Unregistered entries leave the load; their XP stays with J4SSaves.
    std::vector<Row> remaining;
    bool arrayChanged = false;
    std::set<std::string> present;
    for (auto& row : *rows) {
        if (row.id && !registered.contains(*row.id)) {
            const auto xp = std::max<std::int64_t>(row.xp.value_or(0), 0);
            Raise(kept, *row.id, xp, keptChanged);
            pass.kept.push_back({*row.id, xp});
            arrayChanged = true;
            continue;
        }
        if (row.id) present.insert(*row.id);
        remaining.push_back(std::move(row));
    }
    // 2. Another mod may already have removed them from this load; J4SSaves' earlier copy still has them.
    if (!previous.empty()) {
        try {
            if (Inspect(previous).guid == character->guid) {
                if (auto earlier = Rows(db.get(), previous)) {
                    for (const auto& row : *earlier) {
                        if (!row.id || registered.contains(*row.id) || present.contains(*row.id)) continue;
                        const bool alreadyKept = std::any_of(pass.kept.begin(), pass.kept.end(),
                            [&](const SkillEntry& e) { return e.id == *row.id; });
                        const auto xp = std::max<std::int64_t>(row.xp.value_or(0), 0);
                        const auto before = kept.find(*row.id);
                        const bool raised = before == kept.end() || xp > before->second;
                        Raise(kept, *row.id, xp, keptChanged);
                        if (!alreadyKept && raised) pass.kept.push_back({*row.id, xp});
                    }
                }
            }
        } catch (const std::runtime_error&) {}
    }
    // 3. Kept skills are only re-injected when restoreKept is explicitly requested (manual restore).
    if (restoreKept) for (auto it = kept.begin(); it != kept.end();) {
        const auto& [id, xp] = *it;
        if (!registered.contains(id)) { ++it; continue; }
        auto row = std::find_if(remaining.begin(), remaining.end(),
                                [&](const Row& r) { return r.id && *r.id == id; });
        if (row == remaining.end()) {
            remaining.push_back({Scalar(db.get(), "SELECT json_object('Id', ?1, 'Xp', CAST(?2 AS INTEGER))",
                                        id, std::to_string(xp), true), id, xp});
            pass.restored.push_back({id, xp});
            arrayChanged = true;
            ++it;
        } else if (!row->xp || *row->xp < xp) {
            row->raw = Scalar(db.get(), "SELECT json_set(?1, '$.Xp', CAST(?2 AS INTEGER))", row->raw,
                              std::to_string(xp), true);
            row->xp = xp;
            pass.restored.push_back({id, xp});
            arrayChanged = true;
            ++it;
        } else {
            // The save already holds at least the kept XP (a save happened after the restore).
            pass.retired.push_back({id, xp});
            keptChanged = true;
            it = kept.erase(it);
        }
    }

    if (keptChanged && storeReadable) {
        const auto payload = ComposeKept(db.get(), kept);
        Status written;
        std::int64_t revision = 0;
        if (kept.empty())
            written = status == Status::Ok ? Delete(sections, character->guid, keptSkillsOwner, stored.revision)
                                           : Status::Ok;
        else
            written = Write(sections, character->guid, keptSkillsOwner, status == Status::Ok ? stored.revision : 0,
                            1, payload, revision);
        if (written != Status::Ok)
            pass.problem = std::string("kept skill XP could not be stored (") + Name(written) + "); record: " + payload;
    } else if (keptChanged) {
        pass.problem = std::string("kept skill store unavailable (") + Name(status) + "); record: " +
                       ComposeKept(db.get(), kept);
    }
    if (!arrayChanged) return pass;

    std::string array = "[";
    for (const auto& row : remaining) {
        if (array.size() > 1) array += ',';
        array += row.raw;
    }
    array += ']';
    auto composed = Scalar(db.get(), "SELECT json_set(?1, '$.GameProgress.Skills.Skills', json(?2))",
                           document, array, true);
    Require(!composed.empty() && composed.size() <= maxDocument, "skill-adjusted character document is invalid");
    const auto checked = Inspect(composed);
    Require(checked.guid == character->guid && checked.generation == character->generation &&
            checked.section == character->section, "skill-adjusted character document did not validate");
    pass.document = std::move(composed);
    pass.changed = true;
    return pass;
}
}

namespace saves::native {
std::string KeepSkills(const char* sections, std::string_view character, const std::vector<SkillEntry>& entries) {
    if (!sections || character.empty() || entries.empty()) return {};
    auto db = Memory();
    Section stored;
    const auto status = Read(sections, character, keptSkillsOwner, stored);
    if (status != Status::Ok && status != Status::Missing)
        return std::string("kept skill store unavailable (") + Name(status) + ")";
    auto kept = status == Status::Ok ? ParseKept(db.get(), stored.payload) : std::map<std::string, std::int64_t>{};
    bool changed = false;
    for (const auto& entry : entries)
        if (!entry.id.empty()) Raise(kept, entry.id, std::max<std::int64_t>(entry.xp, 0), changed);
    if (!changed) return {};
    const auto payload = ComposeKept(db.get(), kept);
    std::int64_t revision = 0;
    const auto written = Write(sections, character, keptSkillsOwner, status == Status::Ok ? stored.revision : 0, 1,
                               payload, revision);
    return written == Status::Ok ? std::string{}
                                 : std::string("kept skill XP could not be stored (") + Name(written) + "); record: " + payload;
}
}
