#include "GamePassCarry.h"
#include "NativeSaveJson.h"
#include "SaveRuntime.h"
#include "Store.h"
#include <cstdio>
#include <filesystem>

using namespace saves::native;

namespace {
constexpr auto guid = "0123456789abcdef0123456789abcdef";
const std::string section = R"({"format":1,"mods":{"fixture":{"schema":3,"payload":[1,2,3]}}})";

std::string Save(int generation, std::string_view modSection = {}, std::string_view character = guid) {
    auto bytes = std::string(R"({"Version":86,"GameProgress":{"Inventory":{}},"meta_data":{"char_guid":")") +
        std::string(character) + "\"},\"SaveCount\":" + std::to_string(generation);
    if (!modSection.empty()) {
        bytes += ",\"J4SSaves\":";
        bytes += modSection;
    }
    return bytes + "}\n";
}

// Simulate the Xbox success callback for tests of completed saves.
std::string CarryGamePassSection(const char* db, std::string_view bytes, const char* mods=nullptr, bool companion=false) {
    const auto pending = StageGamePassSection(db, bytes, mods, companion);
    pending.Confirm(db, *pending.bytes);
    return *pending.bytes == bytes ? std::string{} : *pending.bytes;
}

template<typename Operation>
void Reject(Operation run) {
    try { run(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("expected an incompatible save to be rejected");
}
}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected test directory");
        const auto root = std::filesystem::path(argv[1]);
        std::filesystem::create_directories(root);
        const auto database = (root / "test.sqlite3").string();
        std::filesystem::remove(database);
        using j4s::DetectSaveRuntime;
        using j4s::SaveRuntime;
        Require(DetectSaveRuntime(L"RSDragonwilds-Win64-Shipping.exe") == SaveRuntime::Steam, "Steam lane");
        Require(DetectSaveRuntime(L"rsdragonwilds-wingdk-shipping.EXE") == SaveRuntime::GamePass, "Game Pass lane");
        Require(DetectSaveRuntime(L"RSDragonwildsServer-Win64-Shipping.exe") == SaveRuntime::Other, "unsupported lane");

        RememberGamePassSection(database.c_str(), Save(12, section));
        RememberGamePassSection(database.c_str(), Save(14));
        for (const auto generation : {15, 16, 17}) {
            const auto native = Save(generation);
            const auto merged = CarryGamePassSection(database.c_str(), native);
            Require(merged == Save(generation, section), "mod section or native bytes differ");
            Require(CarryGamePassSection(database.c_str(), merged).empty(), "already tagged save was rebuilt");
            saves::Section journal;
            Require(saves::ReadNative(database.c_str(), guid, journal) == saves::Status::Ok &&
                    journal.payload == merged, "section unavailable from a new database connection");
        }

        const auto different = R"({"format":1,"mods":{"other":{"schema":4}}})";
        RememberGamePassSection(database.c_str(), Save(13, different));
        const auto lower = StageGamePassSection(database.c_str(), Save(16));
        Require(*lower.bytes == Save(16,section), "staging changed native counter or lost the mod envelope");
        Reject([&] { RememberGamePassSection(database.c_str(), Save(17, different)); });
        Reject([&] { CarryGamePassSection(database.c_str(), Save(18, different)); });
        Require(CarryGamePassSection(database.c_str(), Save(18)) == Save(18, section), "conflict lost saved mod data");
        RememberGamePassSection(database.c_str(), Save(19, different));
        Require(CarryGamePassSection(database.c_str(), Save(20)) == Save(20, different), "new native load was ignored");
        const auto noApi = (root / "vanilla-no-api.sqlite3").string();
        const auto vanillaJournal = (root / "vanilla-native.sqlite3").string();
        std::filesystem::remove(noApi);
        std::filesystem::remove(vanillaJournal);
        const auto vanilla = Save(1);
        auto envelope = std::string(R"({"format":1,"mods":{}})");
        Require(saves::SyncSections(noApi.c_str(), guid, envelope, saves::SectionSync::Embed) == saves::Status::Ok &&
                WithModSection(vanilla, Inspect(vanilla), envelope) == Save(1, envelope),
                "empty mod store prevented vanilla Steam adoption");
        Require(CarryGamePassSection(vanillaJournal.c_str(), vanilla, noApi.c_str()) == Save(1, envelope),
                "empty mod store prevented vanilla Game Pass adoption");

        const auto author = (root / "api.sqlite3").string();
        const auto fresh = (root / "fresh.sqlite3").string();
        const auto transport = (root / "xbox-api.sqlite3").string();
        const auto copied = (root / "xbox-reload.sqlite3").string();
        for (const auto& file : {author, fresh, transport, copied}) std::filesystem::remove(file);
        constexpr auto owner = "demo.colors";
        constexpr auto independent = "demo.morph";
        const std::string binary("A\0\xff", 3);
        int64_t revision = 0;
        Require(saves::Write(author.c_str(), guid, owner, 0, 2, binary, revision) == saves::Status::Ok &&
                revision == 1, "API write failed");
        const auto initial = Save(30, section);
        RememberGamePassSection(transport.c_str(), initial, author.c_str());
        auto xbox = CarryGamePassSection(transport.c_str(), Save(31), author.c_str());
        Require(Inspect(xbox).section.find(R"("demo.colors":[2,1,"4100FF"])") != std::string::npos &&
                Inspect(xbox).section.find(R"("fixture":{"schema":3,"payload":[1,2,3]})") != std::string::npos,
                "Xbox lost API bytes or legacy mod section");
        RememberGamePassSection(copied.c_str(), xbox, fresh.c_str());
        saves::Section readback;
        Require(saves::Read(fresh.c_str(), guid, owner, readback) == saves::Status::Ok &&
                readback.schema == 2 && readback.revision == 1 && readback.payload == binary,
                "fresh API read did not hydrate from Xbox save");
        Require(saves::Write(fresh.c_str(), guid, independent, 0, 1, "new owner", revision) == saves::Status::Ok,
                "second owner failed");
        Require(saves::Write(fresh.c_str(), guid, owner, 1, 2, "edited", revision) == saves::Status::Ok &&
                revision == 2, "imported revision did not support a normal API edit");
        auto steam = Inspect(xbox).section;
        Require(saves::SyncSections(fresh.c_str(), guid, steam, saves::SectionSync::Embed) == saves::Status::Ok &&
                steam.find(R"("demo.colors":[2,2,"656469746564"])") != std::string::npos &&
                steam.find(R"("demo.morph":[1,1,"6E6577206F776E6572"])") != std::string::npos,
                "Steam section merge lost an API revision");
        const auto tagged = Save(32, Inspect(xbox).section);
        const auto replaced = WithModSection(tagged, Inspect(tagged), steam);
        Require(replaced == Save(32, steam), "replacing the tagged section changed native bytes");

        const auto newerXbox = CarryGamePassSection(copied.c_str(), Save(32), fresh.c_str());
        Require(newerXbox == Save(32, steam), "second Xbox write differed from the Steam merge");
        RememberGamePassSection(copied.c_str(), tagged, fresh.c_str());
        Require(saves::ReadNative(copied.c_str(), guid, readback) == saves::Status::Ok &&
                readback.payload == newerXbox, "Xbox reread replaced a newer API revision at the same generation");
        Require(CarryGamePassSection(copied.c_str(), tagged, fresh.c_str()) == newerXbox,
                "already tagged Xbox save lost newer API revisions");

        auto competing = std::string(R"({"format":1,"mods":{},"sections":{"demo.colors":[2,2,"434F4E464C494354"],"future.owner":{"future":true}}})");
        Require(saves::SyncSections(fresh.c_str(), guid, competing, saves::SectionSync::Embed) == saves::Status::Ok &&
                competing.find("434F4E464C494354") != std::string::npos &&
                competing.find(R"("future.owner":{"future":true})") != std::string::npos &&
                competing.find("demo.morph") != std::string::npos, "conflict or future owner blocked another mod");
        Require(saves::Read(fresh.c_str(), guid, owner, readback) == saves::Status::Ok &&
                readback.payload == "edited", "equal revision overwrote local data");
        auto malformed = std::string(R"({"format":1,"mods":{},"sections":{"demo.invalid":[true,3,"41"]}})");
        Require(saves::SyncSections(fresh.c_str(), guid, malformed, saves::SectionSync::Load) == saves::Status::Ok &&
                saves::Read(fresh.c_str(), guid, "demo.invalid", readback) == saves::Status::Missing,
                "invalid section was hydrated");

        constexpr auto otherGuid = "fedcba9876543210fedcba9876543210";
        constexpr auto twoSlots = "same.mod";
        const auto sharedApi = (root / "two-slot-api.sqlite3").string();
        const auto sharedJournal = (root / "two-slot-journal.sqlite3").string();
        const auto restartedApi = (root / "two-slot-restart-api.sqlite3").string();
        const auto restartedJournal = (root / "two-slot-restart-journal.sqlite3").string();
        for (const auto& file : {sharedApi, sharedJournal, restartedApi, restartedJournal}) std::filesystem::remove(file);
        Require(saves::Write(sharedApi.c_str(), guid, twoSlots, 0, 1, "A", revision) == saves::Status::Ok &&
                saves::Write(sharedApi.c_str(), otherGuid, twoSlots, 0, 1, "B", revision) == saves::Status::Ok,
                "could not seed separate slot data");
        const auto savedA = CarryGamePassSection(sharedJournal.c_str(), Save(1), sharedApi.c_str());
        const auto savedB = CarryGamePassSection(sharedJournal.c_str(), Save(1, {}, otherGuid), sharedApi.c_str());
        Require(Inspect(savedA).guid == guid && Inspect(savedB).guid == otherGuid,
                "two-slot saves changed native identity");
        RememberGamePassSection(restartedJournal.c_str(), savedB, restartedApi.c_str());
        RememberGamePassSection(restartedJournal.c_str(), savedA, restartedApi.c_str());
        Require(saves::Read(restartedApi.c_str(), guid, twoSlots, readback) == saves::Status::Ok &&
                readback.payload == "A", "first slot reloaded the wrong mod data");
        Require(saves::Read(restartedApi.c_str(), otherGuid, twoSlots, readback) == saves::Status::Ok &&
                readback.payload == "B", "second slot reloaded the wrong mod data");
        const auto followA = CarryGamePassSection(restartedJournal.c_str(), Save(2), restartedApi.c_str());
        const auto followB = CarryGamePassSection(restartedJournal.c_str(), Save(2, {}, otherGuid), restartedApi.c_str());
        Require(Inspect(followA).section == Inspect(savedA).section &&
                Inspect(followB).section == Inspect(savedB).section, "slot switch mixed the saved sections");

        const auto companion = (root / "companion-api.sqlite3").string();
        const auto companionJournal = (root / "companion-journal.sqlite3").string();
        std::filesystem::remove(companion);
        std::filesystem::remove(companionJournal);
        Require(saves::Write(companion.c_str(), guid, "test.conflict", 0, 1, "local", revision) == saves::Status::Ok &&
                saves::Write(companion.c_str(), guid, "test.local", 0, 1, "local-only", revision) == saves::Status::Ok,
                "could not seed the companion");
        const auto embedded = R"({"format":1,"mods":{"legacy":{"value":3}},"sections":{"test.colors":[1,3,"626C7565"],"test.conflict":[1,1,"78626F78"],"future.owner":{"v":2}}})";
        const auto originalSlot = Save(40, embedded);
        RememberGamePassSection(companionJournal.c_str(), originalSlot, companion.c_str());
        const auto companionSlot = CarryGamePassSection(companionJournal.c_str(), Save(41), companion.c_str(), true);
        const auto companionEnvelope = Inspect(companionSlot).section;
        Require(companionSlot == Save(41, companionEnvelope) &&
                companionEnvelope.find("test.colors") == std::string::npos &&
                companionEnvelope.find("test.local") == std::string::npos &&
                companionEnvelope.find(R"("test.conflict":[1,1,"78626F78"])") != std::string::npos &&
                companionEnvelope.find(R"("future.owner":{"v":2})") != std::string::npos &&
                companionEnvelope.find(R"("legacy":{"value":3})") != std::string::npos,
                "companion changed native data, retained a migrated section, or discarded a conflict");
        Require(saves::Read(companion.c_str(), guid, "test.colors", readback) == saves::Status::Ok &&
                readback.revision == 3 && readback.payload == "blue", "detached section was not persisted");
        const auto reembedded = CarryGamePassSection(companionJournal.c_str(), Save(42), companion.c_str());
        Require(Inspect(reembedded).section.find(R"("test.colors":[1,3,"626C7565"])") != std::string::npos &&
                Inspect(reembedded).section.find("test.local") != std::string::npos,
                "disabling companion mode failed to re-embed local data");
        std::string uncommitted = embedded;
        const auto unavailable = (root / "missing-directory" / "companion.sqlite3").string();
        Require(saves::SyncSections(unavailable.c_str(), guid, uncommitted, saves::SectionSync::Companion) !=
                    saves::Status::Ok && uncommitted == embedded, "storage failure changed the embedded data");

        std::puts("Verified auto-detected lanes, journal recovery, repeated saves, slot isolation and conflict handling.");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
