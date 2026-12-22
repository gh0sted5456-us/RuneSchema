#include "NativeLoad.h"
#include "NativeSaveJson.h"
#include "Store.h"
#include <filesystem>
#include <chrono>
#include <iostream>
using namespace saves::native;
namespace {
constexpr auto a = "0123456789abcdef0123456789abcdef";
constexpr auto b = "1123456789abcdef0123456789abcdef";
std::string Save(int n, const char* guid = a, int value = 7) {
    return std::string(R"({"Version":86,"GameProgress":{"Inventory":{"mod.item":2},"Recipes":["mod.recipe"]},"meta_data":{"char_guid":")")
        + guid + R"("},"SaveCount":)" + std::to_string(n) + R"(,"Customization":{"Body":")" + std::to_string(value)
        + R"("},"UnknownFutureField":{"opaque":[null,true,1.25]}})";
}
template<class F> void Reject(F f) { bool caught = false; try { f(); } catch (const std::runtime_error&) { caught = true; }
    Require(caught, "unsafe load was accepted"); }
}
int main(int argc, char** argv) { try {
    Require(argc == 2, "expected disposable directory");
    const auto root = std::filesystem::path(argv[1]) / ("run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    const auto journal = (root/"primary.sqlite3").string();
    const auto mods = (root/"mods.sqlite3").string();
    Require(!std::filesystem::exists(journal) && !std::filesystem::exists(mods), "test needs fresh disposable files");
    auto result = LoadPrimary(journal.c_str(), mods.c_str(), Save(1), true);
    Require(result.replaced && !result.recovered && result.document.find("mod.recipe") != std::string::npos &&
        result.document.find("UnknownFutureField") != std::string::npos, "native fields were not preserved");
    Require(LoadPrimary(journal.c_str(), mods.c_str(), result.document, true).document == result.document,
        "primary load was not idempotent");
    int64_t revision = 0;
    Require(saves::Write(mods.c_str(), a, "test.appearance", 0, 1, "elf", revision) == saves::Status::Ok,
        "section fixture failed");
    result = LoadPrimary(journal.c_str(), mods.c_str(), Save(2), true);
    Require(Inspect(result.document).generation == 2 && result.document.find("656C66") != std::string::npos,
        "native load did not include the mod API section");
    Require(!PrimaryLoadGeneration(a),"a store operation was mistaken for an engine load");
    RememberPrimaryLoad(a,Inspect(result.document).generation);
    Require(PrimaryLoadGeneration(a)==2 && !PrimaryLoadGeneration(b),"effective save generation crossed characters");
    auto old = LoadPrimary(journal.c_str(), mods.c_str(), Save(1), true);
    Require(!old.recovered && Inspect(old.document).generation==1 && old.document.find("656C66")!=old.document.npos,
            "valid native read lost its own counter or mod data");
    result = LoadPrimary(journal.c_str(), mods.c_str(), Save(2), true);
    auto failed = LoadPrimary(journal.c_str(), mods.c_str(), Save(2), false);
    Require(failed.recovered && failed.document == result.document, "verified primary did not replace a failed provider read");
    auto incomplete = Save(2); incomplete.replace(incomplete.find("GameProgress"), 12, "BrokenFields");
    Require(LoadPrimary(journal.c_str(), mods.c_str(), incomplete, false).recovered,
        "verified identity could not recover a rejected native record");
    Reject([&]{LoadPrimary(journal.c_str(), mods.c_str(), Save(3), false);});
    auto sameGenDiverged = LoadPrimary(journal.c_str(), mods.c_str(), Save(2,a,99), true);
    Require(!sameGenDiverged.recovered && sameGenDiverged.document.find("99")!=std::string::npos &&
            sameGenDiverged.document != result.document, "native same-generation edit was reverted");
    Reject([&]{LoadPrimary(journal.c_str(), mods.c_str(), Save(2,b), false);});
    Reject([&]{LoadPrimary(journal.c_str(), mods.c_str(), "broken JSON", false);});
    Reject([&]{LoadPrimary(journal.c_str(), mods.c_str(), "{}", false);});
    auto future = Save(3); future.replace(future.find(":86"),3,":87");
    auto upgraded = LoadPrimary(journal.c_str(), mods.c_str(), future, true);
    Require(Inspect(upgraded.document).version == 87 && upgraded.document.find("UnknownFutureField") != std::string::npos,
        "version-agnostic load did not accept a newer game save version");
    saves::Section upgradedRow;
    Require(saves::ReadNative(journal.c_str(), a, upgradedRow) == saves::Status::Ok && upgradedRow.schema == 87,
        "native primary store did not upgrade schema to the new game version");
    auto invalidVersion = Save(4); invalidVersion.replace(invalidVersion.find(":86"),3,":0");
    Reject([&]{LoadPrimary(journal.c_str(), mods.c_str(), invalidVersion, false);});
    // Restore result.document to generation 3 (v87) for the companion check below.
    result = upgraded;
    auto duplicate = Save(2); duplicate.insert(1,"\"SaveCount\":2,");
    Reject([&]{LoadPrimary(journal.c_str(), mods.c_str(), duplicate, false);});
    auto fresh = Save(0,b); auto where=fresh.find("\"GameProgress\""); auto end=fresh.find(",\"meta_data\"");
    fresh.erase(where,end-where+1); fresh.insert(1,"\"IsNewCharacter\":true,");
    Require(!LoadPrimary(journal.c_str(),mods.c_str(),fresh,true).replaced, "new-character roster state was overwritten");
    Require(!LoadPrimary(journal.c_str(),mods.c_str(),Save(1,b),true,false,a).replaced,
        "private one-character scope adopted another character");
    saves::Section unselected;
    Require(saves::ReadNative(journal.c_str(),b,unselected)==saves::Status::Missing,
        "private scope wrote another character's primary copy");
    auto other = LoadPrimary(journal.c_str(),mods.c_str(),Save(1,b),true);
    Require(Inspect(other.document).guid==b && other.document.find("test.appearance")==std::string::npos,
        "another character inherited mod data");
    auto large=Save(2,b);
    large.insert(large.size()-1,",\"LargeNativeField\":\""+std::string(512*1024,'x')+"\"");
    const auto expanded=LoadPrimary(journal.c_str(),mods.c_str(),large,true);
    Require(expanded.document.find(std::string(512*1024,'x'))!=std::string::npos,
        "complete primary load truncated a large native field");
    auto companion=LoadPrimary(journal.c_str(),mods.c_str(),result.document,true,true);
    Require(companion.document.find("test.appearance")==std::string::npos,
        "companion preference was ignored");
    saves::Section payload;
    Require(saves::Read(mods.c_str(),a,"test.appearance",payload)==saves::Status::Ok && payload.payload=="elf",
        "companion load lost the mod section");
    ClearPrimaryLoads();
    Require(!PrimaryLoadGeneration(a),"native load observations survived shutdown");
    std::cout << "PASS complete native primary loads, failed-provider recovery, GUID/generation isolation, native fields, conflicts and companion data\n";
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }}
