#include "Store.h"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

// Native save receipts (Store.h RecordEmbedded/ReadEmbedded): only an acknowledged save records,
// per character and runtime; stale generations are refused; store commits never count.
using saves::Status;

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
constexpr int steam = 1, gamePass = 2;
constexpr auto character = "DECAF000-0001-0002-0003-000000000004";
constexpr auto sameCharacter = "decaf000000100020003000000000004";
constexpr auto other = "decaf000000100020003000000000005";
constexpr auto exchange = "jonesing4space.grandexchange";
constexpr auto dye = "jonesing4space.dye";
constexpr auto jbm = "jonesing4space.jbm";

struct Receipt {
    Status status;
    std::int64_t revision, generation;
};
Receipt Read(const std::string& path, const char* who, int runtime, const char* owner) {
    Receipt r{};
    r.status = saves::ReadEmbedded(path.c_str(), who, runtime, owner, r.revision, r.generation);
    return r;
}
}

int main(int argc, char** argv) try {
    Require(argc == 2, "expected a private test directory");
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto folder = std::filesystem::path(argv[1]) / ("embedded-" + std::to_string(stamp));
    Require(std::filesystem::create_directories(folder), "fresh isolated directory required");
    const auto path = (folder / "J4SSaves.sqlite3").string();

    // No database: nothing confirmed, and reading creates nothing.
    auto r = Read(path, character, steam, exchange);
    Require(r.status == Status::Missing && r.revision == 0 && r.generation == 0 && !std::filesystem::exists(path),
            "no receipt before any database");

    // A store commit is not a save receipt.
    std::int64_t revision = 0;
    Require(saves::Write(path.c_str(), character, exchange, 0, 4, "vault-a", revision) == Status::Ok && revision == 1,
            "store commit");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Missing && r.generation == 0, "a store commit alone never confirms an embedded save");

    // An acknowledged save records exactly the well-formed entries it embedded.
    const std::string save5 = R"({"format":1,"mods":{},"sections":{)"
        R"("jonesing4space.grandexchange":[4,1,"7661756C742D61"],)"
        R"("jonesing4space.dye":null,)"
        R"("jonesing4space.jbm":[1,"2","00"],)"
        R"("Bad Owner":[1,1,"00"],)"
        R"("jonesing4space.empty":[1,1,""]}})";
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 5, save5) == Status::Ok, "record generation 5");
    r = Read(path, sameCharacter, steam, exchange);
    Require(r.status == Status::Ok && r.revision == 1 && r.generation == 5, "embedded revision and its save generation");
    r = Read(path, character, steam, dye);
    Require(r.status == Status::Missing && r.revision == 0 && r.generation == 5, "a null entry is not embedded");
    r = Read(path, character, steam, jbm);
    Require(r.status == Status::Missing && r.generation == 5, "a malformed entry is not embedded");
    r = Read(path, character, steam, "jonesing4space.empty");
    Require(r.status == Status::Missing, "an entry with no payload is not embedded");

    // Runtime and character isolation.
    r = Read(path, character, gamePass, exchange);
    Require(r.status == Status::Missing && r.generation == 0, "a Steam save never confirms Game Pass");
    r = Read(path, other, steam, exchange);
    Require(r.status == Status::Missing && r.generation == 0, "another character's save never counts");

    // Stale or repeated generations change nothing.
    const std::string staleSave = R"({"format":1,"mods":{},"sections":{"jonesing4space.grandexchange":[4,9,"00"]}})";
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 5, staleSave) == Status::Conflict, "same generation refused");
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 4, staleSave) == Status::Conflict, "older generation refused");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Ok && r.revision == 1 && r.generation == 5, "a stale save left the receipt unchanged");

    // A newer write is not confirmed until a later acknowledged save embeds it.
    Require(saves::Write(path.c_str(), character, exchange, 1, 4, "vault-b", revision) == Status::Ok && revision == 2,
            "second store commit");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Ok && r.revision == 1, "revision 2 is not yet on disk");

    // The latest acknowledged save is the truth: a save without the section (companion mode) means
    // the section is no longer in the native save.
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 6, R"({"format":1,"mods":{}})") == Status::Ok,
            "record generation 6 without sections");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Missing && r.revision == 0 && r.generation == 6, "latest save no longer embeds the section");
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 7,
        R"({"format":1,"mods":{},"sections":{"jonesing4space.grandexchange":[4,2,"7661756C742D62"]}})") == Status::Ok,
        "record generation 7");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Ok && r.revision == 2 && r.generation == 7, "revision 2 confirmed by generation 7");

    // Game Pass receipts are separate and start from their own generation.
    Require(saves::RecordEmbedded(path.c_str(), character, gamePass, 2,
        R"({"format":1,"mods":{},"sections":{"jonesing4space.grandexchange":[4,1,"00"]}})") == Status::Ok,
        "record Game Pass generation 2");
    r = Read(path, character, gamePass, exchange);
    Require(r.status == Status::Ok && r.revision == 1 && r.generation == 2, "Game Pass receipt");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Ok && r.revision == 2 && r.generation == 7, "Steam receipt unaffected by Game Pass");

    // Invalid requests and envelopes.
    std::int64_t a = 0, b = 0;
    Require(saves::ReadEmbedded(path.c_str(), character, 0, exchange, a, b) == Status::Invalid &&
            saves::ReadEmbedded(path.c_str(), character, 3, exchange, a, b) == Status::Invalid, "runtime must be 1 or 2");
    Require(saves::ReadEmbedded(path.c_str(), "not-a-guid", steam, exchange, a, b) == Status::Invalid, "GUID validated");
    Require(saves::ReadEmbedded(path.c_str(), character, steam, "NoDot", a, b) == Status::Invalid, "owner validated");
    Require(saves::RecordEmbedded(path.c_str(), character, steam, -1, "{}") == Status::Invalid, "negative generation");
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 8, R"({"sections":[]})") == Status::Invalid,
            "sections must be an object");
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 8,
        R"({"sections":{"jonesing4space.dye":[1,1,"00"],"jonesing4space.dye":[1,2,"00"]}})") == Status::Invalid,
        "duplicate section keys refused");
    Require(saves::RecordEmbedded(path.c_str(), character, steam, 8, "not json") == Status::Invalid, "envelope must be JSON");
    r = Read(path, character, steam, exchange);
    Require(r.status == Status::Ok && r.revision == 2 && r.generation == 7, "refused envelopes changed nothing");

    // Existing APIs are untouched by the receipt tables.
    saves::Section section;
    std::vector<saves::Listing> rows;
    Require(saves::Read(path.c_str(), character, exchange, section) == Status::Ok && section.payload == "vault-b" &&
            section.revision == 2, "section read unchanged");
    Require(saves::List(path.c_str(), character, rows) == Status::Ok && rows.size() == 1 && rows[0].revision == 2,
            "listing unchanged");

    // A database without receipt tables (created by older builds) reads as Missing.
    const auto older = (folder / "older.sqlite3").string();
    Require(saves::Write(older.c_str(), character, exchange, 0, 4, "x", revision) == Status::Ok, "older database");
    r = Read(older, character, steam, exchange);
    Require(r.status == Status::Missing && r.generation == 0, "no receipt tables means no receipt");

    std::cout << "PASS native save receipts: acknowledged-only, per character and runtime, stale refused\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
