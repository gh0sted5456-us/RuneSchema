// Section delete, tombstone and listing behaviour. Platform-neutral: needs only SQLite.
#include "Store.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

using saves::Status;

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::string Hex(std::string_view bytes) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : bytes) { out += digits[c >> 4]; out += digits[c & 15]; }
    return out;
}
std::string Envelope(std::string_view owner, int schema, std::int64_t revision, std::string_view payload) {
    return R"({"format":1,"mods":{},"sections":{")" + std::string(owner) + "\":[" + std::to_string(schema) + ',' +
           std::to_string(revision) + ",\"" + Hex(payload) + "\"]}}";
}
}

int main(int argc, char** argv) try {
    Require(argc == 2, "expected a private test directory");
    const auto folder = std::filesystem::path(argv[1]) / "delete";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const auto path = (folder / "shared.sqlite3").string();
    constexpr auto character = "decaf000000100020003000000000004";
    constexpr auto body = "jonesing4space.jbm";
    constexpr auto dye = "jonesing4space.dye";
    std::int64_t revision = 0;
    std::vector<saves::Listing> rows;

    Require(saves::Delete(path.c_str(), character, body, 0) == Status::Missing, "delete before any file");
    Require(saves::List(path.c_str(), character, rows) == Status::Ok && rows.empty(), "list before any file");
    Require(saves::Write(path.c_str(), character, body, 0, 1, "a", revision) == Status::Ok && revision == 1, "create");
    Require(saves::Write(path.c_str(), character, body, 1, 1, "b", revision) == Status::Ok && revision == 2, "update");
    Require(saves::Write(path.c_str(), character, dye, 0, 3, "dye!", revision) == Status::Ok, "second owner");
    Require(saves::List(path.c_str(), character, rows) == Status::Ok && rows.size() == 2 &&
            rows[0].owner == dye && rows[0].size == 4 && rows[0].schema == 3 &&
            rows[1].owner == body && rows[1].revision == 2, "list is ordered with sizes");
    Require(saves::Delete(path.c_str(), character, body, 1) == Status::Conflict, "stale delete refused");
    Require(saves::Delete(path.c_str(), character, "Bad Owner", 0) == Status::Invalid, "owner validated");
    Require(saves::Delete(path.c_str(), character, body, 2) == Status::Ok, "delete");
    saves::Section section;
    Require(saves::Read(path.c_str(), character, body, section) == Status::Missing, "deleted section is gone");

    // An embedded copy at or below the tombstone is not imported and is removed on save.
    std::string envelope = Envelope(body, 1, 2, "b");
    Require(saves::SyncSections(path.c_str(), character, envelope, saves::SectionSync::Load) == Status::Ok, "load sync");
    Require(saves::Read(path.c_str(), character, body, section) == Status::Missing, "tombstone blocks re-import");
    envelope = Envelope(body, 1, 2, "b");
    Require(saves::SyncSections(path.c_str(), character, envelope, saves::SectionSync::Embed) == Status::Ok, "embed sync");
    Require(envelope.find(body) == envelope.npos, "embed drops the buried section");
    Require(envelope.find(dye) != envelope.npos, "embed keeps live sections");

    // A newer embedded copy outranks the tombstone.
    envelope = Envelope(body, 1, 5, "new");
    Require(saves::SyncSections(path.c_str(), character, envelope, saves::SectionSync::Load) == Status::Ok &&
            saves::Read(path.c_str(), character, body, section) == Status::Ok && section.revision == 5 &&
            section.payload == "new", "newer copy is imported");

    // Deleting an embedded-only copy buries its revision; recreating continues past it.
    Require(saves::Delete(path.c_str(), character, body, 7) == Status::Ok, "delete newer embedded copy");
    envelope = Envelope(body, 1, 7, "embedded");
    Require(saves::SyncSections(path.c_str(), character, envelope, saves::SectionSync::Load) == Status::Ok &&
            saves::Read(path.c_str(), character, body, section) == Status::Missing, "embedded copy stays buried");
    Require(saves::Write(path.c_str(), character, body, 0, 1, "again", revision) == Status::Ok && revision == 8,
            "recreate continues after the tombstone");
    envelope = Envelope(body, 1, 7, "embedded");
    Require(saves::SyncSections(path.c_str(), character, envelope, saves::SectionSync::Embed) == Status::Ok &&
            envelope.find(Hex("again")) != envelope.npos, "recreated copy is embedded");
    std::cout << "StoreDeleteTest passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
