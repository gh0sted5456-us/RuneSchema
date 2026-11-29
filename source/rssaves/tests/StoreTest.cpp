#include "Store.h"
#include <winsqlite/winsqlite3.h>
#include <barrier>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <windows.h>

using saves::Read;
using saves::Write;
using saves::Status;
using saves::Section;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main(int argc, char** argv) try {
    Require(argc == 2 || argc == 4, "expected private test directory and optional native fixture");
    const auto folder = std::filesystem::path(argv[1]) / std::to_string(GetCurrentProcessId());
    Require(std::filesystem::create_directories(folder), "fresh isolated directory required");
    const auto path = (folder / "shared.sqlite3").string();
    constexpr auto character = "DECAF000-0001-0002-0003-000000000004";
    constexpr auto alternate = "decaf000000100020003000000000004";
    constexpr auto another = "decaf000000100020003000000000005";
    constexpr auto body = "jonesing4space.jbm";
    constexpr auto dye = "jonesing4space.dye";
    std::int64_t revision = 0;
    Section data;
    Require(Read(path.c_str(), character, body, data) == Status::Missing &&
            !std::filesystem::exists(path), "read before first save must leave no file");
    Require(Write(path.c_str(), character, body, 0, 1, R"({"morph":0.375})", revision) == Status::Ok &&
            revision == 1, "body create");
    const std::string dyeBytes("dye\0a", 5);
    Require(Write(path.c_str(), alternate, dye, 0, 8, dyeBytes, revision) == Status::Ok &&
            revision == 1, "dye create in same character and file");
    Require(Write(path.c_str(), character, body, 1, 2, R"({"morph":0.5})", revision) == Status::Ok &&
            revision == 2, "body-only update while Dye absent");
    Require(Read(path.c_str(), character, dye, data) == Status::Ok && data.schema == 8 &&
            data.revision == 1 && data.payload == dyeBytes, "reinstalled Dye retains exact bytes");
    Require(Write(path.c_str(), character, dye, 1, 8, "dye update", revision) == Status::Ok,
            "Dye-only update while body mod absent");
    Require(Read(path.c_str(), alternate, body, data) == Status::Ok && data.schema == 2 &&
            data.revision == 2 && data.payload == R"({"morph":0.5})", "body restore independent of Dye");
    Require(Read(path.c_str(), another, body, data) == Status::Missing, "character isolation");
    Require(Write(path.c_str(), character, body, 1, 2, "stale", revision) == Status::Conflict &&
            revision == 0, "stale revision refused");
    Require(Write(path.c_str(), character, body, 2, 1, "downgrade", revision) == Status::Conflict,
            "schema downgrade refused");
    Require(Write(path.c_str(), character, body, 0, 2, "duplicate", revision) == Status::Conflict,
            "existing section cannot be recreated");
    Require(Write(path.c_str(), "../slot", body, 0, 1, "bad", revision) == Status::Invalid &&
            Read(path.c_str(), character, "bad..owner", data) == Status::Invalid,
            "malformed identities refused");
    Require(Write(path.c_str(), character, body, 2, 2, std::string(saves::maxPayload + 1, 'x'), revision)
                == Status::Invalid, "payload size cap enforced");

    std::barrier begin(3);
    Status first = Status::Unavailable;
    Status second = Status::Unavailable;
    auto commit = [&](const char* owner, Status& status) {
        begin.arrive_and_wait();
        std::int64_t written = 0;
        status = Write(path.c_str(), character, owner, 2, 8, owner, written);
    };
    std::thread a(commit, body, std::ref(first));
    std::thread b(commit, dye, std::ref(second));
    begin.arrive_and_wait();
    a.join();
    b.join();
    Require(first == Status::Ok && second == Status::Ok, "parallel independent writes");
    Require(Read(path.c_str(), character, body, data) == Status::Ok && data.payload == body &&
            Read(path.c_str(), character, dye, data) == Status::Ok && data.payload == dye,
            "both concurrent writes persisted");

    sqlite3* blocker = nullptr;
    Require(sqlite3_open(path.c_str(), &blocker) == SQLITE_OK &&
            sqlite3_exec(blocker, "BEGIN IMMEDIATE; UPDATE sections SET payload=x'74656d70'", nullptr, nullptr, nullptr) == SQLITE_OK,
            "test transaction acquired");
    Require(Write(path.c_str(), character, body, 3, 8, "blocked", revision) == Status::Busy,
            "busy writer fails without queued commit");
    Require(sqlite3_close(blocker) == SQLITE_OK, "uncommitted changes rolled back");
    Require(Read(path.c_str(), character, body, data) == Status::Ok && data.payload == body,
            "rollback preserves prior data");

    constexpr auto futureOwner = "thirdparty.quest-journal";
    constexpr int futureSchema = 20270117;
    const std::string opaquePayload("quest\0draft\xFF", 12);
    Require(Write(path.c_str(), character, futureOwner, 0, futureSchema, opaquePayload, revision)
                == Status::Ok && revision == 1, "an unregistered mod can create a new schema");
    Require(Write(path.c_str(), character, body, 3, 8, "body follow-up", revision) == Status::Ok &&
            Write(path.c_str(), character, dye, 3, 8, "dye follow-up", revision) == Status::Ok,
            "existing consumers can commit with an unrelated schema present");
    Require(Read(path.c_str(), character, futureOwner, data) == Status::Ok && data.schema == futureSchema &&
            data.revision == 1 && data.payload == opaquePayload, "unknown schema and payload remain intact");

    Require(saves::ReadNative(path.c_str(), character, data) == Status::Missing,
            "old shared database opens before a native document is stored");
    const std::string nativeDocument = R"({"Version":86,"UnknownGameField":{"nested":[null,12,"future"]},"Data":")"
        + std::string(saves::maxPayload + 1, 'a') + "\"}";
    Require(saves::WriteNative(path.c_str(), character, 0, 86, nativeDocument, revision) == Status::Ok &&
            revision == 1, "complete native document can exceed the mod section cap");
    Require(saves::ReadNative(path.c_str(), alternate, data) == Status::Ok &&
            data.schema == 86 && data.revision == 1 && data.payload == nativeDocument,
            "complete document retains every byte, including unknown fields");
    Require(saves::ReadNative(path.c_str(), another, data) == Status::Missing,
            "native documents are character isolated");
    Require(saves::WriteNative(path.c_str(), character, 0, 86, "duplicate", revision) == Status::Conflict &&
            saves::WriteNative(path.c_str(), character, 1, 85, "older", revision) == Status::Conflict,
            "stale and older native writes cannot replace a document");
    Require(saves::WriteNative(path.c_str(), character, 1, 86, nativeDocument, revision) == Status::Ok &&
            revision == 2, "native resave advances the revision");
    Require(Read(path.c_str(), character, futureOwner, data) == Status::Ok && data.payload == opaquePayload,
            "native writes preserve independent mod sections");
    Require(saves::ReadNative(path.c_str(), character, data) == Status::Ok &&
            data.revision == 2 && data.payload == nativeDocument, "complete native document readback");

    Require(Write(path.c_str(), character, futureOwner, 1, futureSchema, "mod follow-up", revision) == Status::Ok,
            "mod can commit after native write");
    Require(saves::ReadNative(path.c_str(), character, data) == Status::Ok && data.payload == nativeDocument,
            "mod write cannot affect the complete native document");

    if (argc == 4) {
        const auto fixtureDatabase = (folder / "native-fixture.sqlite3").string();
        std::ifstream input(argv[3], std::ios::binary);
        Require(input.good(), "native fixture can be read");
        const std::string complete(std::istreambuf_iterator<char>(input), {});
        Require(saves::WriteNative(fixtureDatabase.c_str(), argv[2], 0, 86, complete, revision) == Status::Ok &&
                revision == 1, "unaltered native fixture stored");
        Require(saves::ReadNative(fixtureDatabase.c_str(), argv[2], data) == Status::Ok &&
                data.revision == 1 && data.payload == complete, "unaltered native fixture bytes preserved");
        std::cout << "PASS byte-for-byte storage of unaltered native fixture\n";
    }

    Require(sqlite3_open(path.c_str(), &blocker) == SQLITE_OK &&
            sqlite3_exec(blocker, "PRAGMA user_version=99", nullptr, nullptr, nullptr) == SQLITE_OK &&
            sqlite3_close(blocker) == SQLITE_OK, "test future format");
    Require(Read(path.c_str(), character, dye, data) == Status::Incompatible &&
            Write(path.c_str(), character, dye, 0, 8, "bad", revision) == Status::Incompatible,
            "future format rejected");

    Require(saves::ReadNative(path.c_str(), character, data) == Status::Incompatible &&
            saves::WriteNative(path.c_str(), character, 2, 86, nativeDocument, revision) == Status::Incompatible,
            "future database format rejected by native path");

    const auto corrupt = (folder / "corrupt.sqlite3").string();
    std::ofstream(corrupt, std::ios::binary) << "preserve damaged save";
    Require(Write(corrupt.c_str(), character, body, 0, 1, "bad", revision) == Status::StorageError,
            "corrupt file rejected");
    std::ifstream bytes(corrupt, std::ios::binary);
    Require(std::string(std::istreambuf_iterator<char>(bytes), {}) == "preserve damaged save",
            "corrupt bytes retained");
    std::cout << "PASS shared storage, absent mods, bytes, character isolation, revisions, concurrency and recovery guards\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
