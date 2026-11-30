#include "LoadoutRetry.h"
#include "NativeSaveJson.h"
#include "Store.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>

namespace saves::native {
namespace {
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
std::filesystem::path RefusedFile(const std::string& sections) {
    return std::filesystem::u8path(sections).parent_path() / "refused-loads.txt";
}
std::vector<std::string> ReadRefused(const std::filesystem::path& file) {
    std::vector<std::string> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && out.size() < 256;) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (ValidCharacter(line)) out.push_back(Fold(line));
    }
    return out;
}
void WriteRefused(const std::filesystem::path& file, const std::vector<std::string>& characters) {
    std::error_code error;
    if (characters.empty()) { std::filesystem::remove(file, error); return; }
    const auto temporary = file.string() + ".incoming";
    {
        std::ofstream out(temporary, std::ios::trunc);
        for (const auto& character : characters) out << character << '\n';
        Require(static_cast<bool>(out), "refused-load record could not be written");
    }
    std::filesystem::rename(temporary, file, error);
    Require(!error, "refused-load record could not be replaced");
}
std::mutex gate;
std::string lastSupplied;
bool lastWasRetry = false;
// Characters already supplied unequipped in this process. The character list reloads a character between
// attempts, so "the last document was the retry" alone forgets it; one retry per character per session.
std::set<std::string> retriedThisSession;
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
        SELECT slot.key FROM json_each(?1, ?2) AS slot
        WHERE slot.type = 'object' AND json_type(slot.value, '$.PlayerInventoryItemIndex') = 'integer'
          AND (SELECT count(*) FROM json_each(slot.value) AS field) = 1
        ORDER BY CAST(slot.key AS INTEGER))SQL");
    Bind(each.get(), 1, document);
    Bind(each.get(), 2, loadoutPath);
    while (sqlite3_step(each.get()) == SQLITE_ROW) pass.slots.push_back(Column(each.get(), 0));
    if (pass.slots.empty()) return pass;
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

void NoteSupplied(std::string_view character, bool retried) {
    std::lock_guard lock(gate);
    lastSupplied = ValidCharacter(character) ? Fold(character) : std::string{};
    lastWasRetry = retried && !lastSupplied.empty();
    if (lastWasRetry) retriedThisSession.insert(lastSupplied);
}

Refusal NoteRefused(const std::string& sections) {
    std::lock_guard lock(gate);
    if (lastSupplied.empty()) return Refusal::None;
    if (lastWasRetry || retriedThisSession.count(lastSupplied)) return Refusal::RetryFailed;
    const auto file = RefusedFile(sections);
    auto characters = ReadRefused(file);
    if (std::find(characters.begin(), characters.end(), lastSupplied) == characters.end()) {
        characters.push_back(lastSupplied);
        WriteRefused(file, characters);
    }
    return Refusal::Recorded;
}

bool TakeRefused(const std::string& sections, std::string_view character) {
    if (!ValidCharacter(character)) return false;
    std::lock_guard lock(gate);
    const auto file = RefusedFile(sections);
    auto characters = ReadRefused(file);
    const auto key = Fold(character);
    const auto found = std::find(characters.begin(), characters.end(), key);
    if (found == characters.end()) return false;
    characters.erase(found);
    WriteRefused(file, characters);
    return true;
}
}
