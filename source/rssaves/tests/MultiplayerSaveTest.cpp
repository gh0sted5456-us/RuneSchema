#include "GamePassCarry.h"
#include "NativeCommit.h"
#include "NativeLoad.h"
#include "NativeSaveJson.h"
#include "ProgressRetention.h"
#include <filesystem>
#include <iostream>

using namespace saves::native;
using J = nlohmann::ordered_json;

namespace {
constexpr auto guid = "22222222222222222222222222222222";
constexpr auto world = "11111111111111111111111111111111";
constexpr auto path = "/Game/Maps/World/L_World.Controller";
constexpr auto now = 1797927655;
template<class F> void Reject(F operation) {
    try { operation(); } catch (const std::exception&) { return; }
    throw std::runtime_error("stale or unverified save accepted");
}
J Fixture() {
    auto base = J::parse(R"({"Version":93,"SaveCount":55,"meta_data":{"char_name":"Test","char_type":0,"char_secure":false,"bound_world_guid":"none"},
        "GameProgress":{"Character":{"Health":{"Value":42}},"PersonalInventory":{},"Inventory":{"0":{"Count":7}},
        "Loadout":{},"Skills":{"Skills":[{"Id":"A","Xp":123}]},"Journal":{"UnlockedEntries":["old"]},
        "Progress":{"RecipesUnlocked":["old"],"BuildingsUnlocked":["base"]}},
        "J4SSaves":{"format":1,"mods":{"example":{"key":4}}}})");
    base["meta_data"]["char_guid"]=guid;
    base["meta_data"]["worlds_playtime"][world]=now-400;
    return base;
}
}
int main(int argc, char** argv) try {
    Require(argc==2,"expected fixture folder");
    const auto root = std::filesystem::path(argv[1]);
    std::filesystem::create_directories(root);
    const auto file=(root/"remote.sqlite3").string();
    std::filesystem::remove(file);
    const auto db=file.c_str();
    const auto base=Fixture();
    RememberGamePassSection(db,base.dump());
    const auto mods=(root/"sections.sqlite3").string();
    std::filesystem::remove(mods);
    auto live=base;
    live.erase("J4SSaves");
    live["GameProgress"]["Inventory"]["0"]["Count"]=2;
    live["GameProgress"]["Skills"]["Skills"][0]["Xp"]=145;
    live["GameProgress"]["Progress"]["RecipesUnlocked"]={"new"};
    live["GameProgress"]["Progress"]["BuildingsUnlocked"]=J::array();
    live["GameProgress"]["Journal"]["UnlockedEntries"]=J::array();
    auto check=[&](int count) {
        saves::Section stored;
        Require(saves::ReadNative(db,guid,stored)==saves::Status::Ok &&
                Inspect(stored.payload).generation==count,"unconfirmed save changed active copy");
    };
    int prior=55;
    for (int count : {34,35,36,36}) {
        live["SaveCount"]=count;
        live["GameProgress"]["Character"]["Health"]["Value"]=count+prior;
        const auto raw=live.dump();
        const auto merged=ApplyProgressRetentionForSave(file,mods,guid,raw,{},"test");
        const auto stage=StageGamePassSection(db,merged.empty()?raw:merged,mods.c_str());
        check(prior);
        Require(stage.previous==prior && stage.generation==count,"counter fabricated");
        Reject([&]{ stage.Confirm(db,raw+" "); });
        check(prior);
        const auto saved=J::parse(*stage.bytes);
        Require(saved["SaveCount"]==count && saved["J4SSaves"]==base["J4SSaves"] &&
                saved["GameProgress"]["Inventory"]["0"]["Count"]==2 &&
                saved["GameProgress"]["Skills"]["Skills"][0]["Xp"]==145 &&
                saved["GameProgress"]["Progress"]["RecipesUnlocked"].size()==2 &&
                saved["GameProgress"]["Progress"]["BuildingsUnlocked"]==J::array({"base"}) &&
                saved["GameProgress"]["Journal"]["UnlockedEntries"].size()==1,
                "inventory, unlocks or mod sections lost");
        stage.Confirm(db,*stage.bytes);
        check(count);
        Reject([&]{stage.Confirm(db,*stage.bytes);});
        const auto reload=LoadPrimary(db,mods.c_str(),*stage.bytes,true);
        Require(!reload.recovered && reload.document==*stage.bytes, "journal reverted native save");
        prior=count;
    }
    sqlite3* conn=nullptr;
    Require(sqlite3_open_v2(db,&conn,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,"fixture unavailable");
    sqlite3_stmt* stmt=nullptr;
    Require(sqlite3_prepare_v2(conn,"SELECT payload FROM native_recovery ORDER BY revision LIMIT 1",-1,&stmt,nullptr)==SQLITE_OK &&
            sqlite3_step(stmt)==SQLITE_ROW,"missing recovery");
    const std::string recovery(static_cast<const char*>(sqlite3_column_blob(stmt,0)),sqlite3_column_bytes(stmt,0));
    sqlite3_finalize(stmt);
    sqlite3_close(conn);
    Require(recovery==base.dump(),"previous character not recoverable");
    auto bad=live;
    bad["meta_data"]["char_guid"]=world;
    Reject([&]{StageNative(Inspect(live.dump()),1,55,bad.dump());});
    bad=live; bad.erase("GameProgress");
    Reject([&]{StageGamePassSection(db,bad.dump());});
    for(int runtime : {1,2}) {
        Require(saves::RecordEmbedded(mods.c_str(),guid,runtime,55,{})==saves::Status::Ok,"fixture receipt");
        Require(saves::RecordEmbedded(mods.c_str(),guid,runtime,34,{})==saves::Status::Conflict,"unverified receipt accepted");
        Require(saves::RecordEmbedded(mods.c_str(),guid,runtime,34,{},true)==saves::Status::Ok,"verified receipt refused");
        int64_t revision=0,generation=0;
        saves::ReadEmbedded(mods.c_str(),guid,runtime,"demo.receipt",revision,generation);
        Require(generation==34,"receipt does not follow actual native counter");
    }
    std::cout<<"Native saves 55 -> 34 -> 35 -> 36, repeated counters, recovery and receipt tests passed.\\n";
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\\n';return 1; }
