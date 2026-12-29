// Tests RuneSchema.RecoveryVault.dll lifecycle + RecoveryVaultStore SQLite & sidecar retirement + HoldItemsInVault settings.
#include "RecoveryVaultStore.h"
#include "SaveCleanupAttribution.h"
#include "RecoveryVaultFile.h"
#include "RSSavesVaultSettings.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include <Windows.h>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using namespace PS::RecoveryVault;
using Json = nlohmann::json;

namespace {
int checks = 0;
void Need(bool ok, const char* msg) {
    ++checks;
    if (!ok) throw std::runtime_error(msg);
}

std::string registeredCap;
std::string registeredRoute;
std::string registeredTitle;
std::string registeredIconImage;
uint32_t registeredIconFlags = 0;

void RS_PLUGIN_CALL FakeLog(uint32_t, const char*, const char*) {}
int32_t RS_PLUGIN_CALL FakeRegisterCap(const char*, const char* cap) {
    registeredCap = cap ? cap : "";
    return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL FakeRegisterService(const char*, const char*, RuneSchemaServiceFn, void*) {
    return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL FakeCallService(const char*, const char* service, const char*,
    char* out, uint32_t cap, uint32_t* size) {
    if (!size) return RS_PLUGIN_INVALID_ARGUMENT;
    if (std::string_view(service) == "helpy.host") {
        const std::string reply = R"({"Process":"Helpy","ApiVersion":1})";
        *size = static_cast<uint32_t>(reply.size() + 1);
        if (!out || cap < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
        std::memcpy(out, reply.c_str(), *size);
        return RS_PLUGIN_OK;
    }
    return RS_PLUGIN_NOT_FOUND;
}
int32_t RS_PLUGIN_CALL FakeRegisterNavTab(const char*, const RuneSchemaNavTabV1* tab) {
    if (!tab || !tab->Route || !tab->Title || !tab->Draw) return RS_PLUGIN_INVALID_ARGUMENT;
    registeredRoute = tab->Route;
    registeredTitle = tab->Title;
    registeredIconImage = tab->IconImage ? tab->IconImage : "";
    registeredIconFlags = tab->IconFlags;
    return RS_PLUGIN_OK;
}

void SeedDatabase(const fs::path& dbPath, const std::string& guid) {
    fs::create_directories(dbPath.parent_path());
    const auto utf8 = PS::RSSavesWorldStore::WideToUtf8(dbPath.wstring());
    sqlite3* db = nullptr;
    Need(sqlite3_open_v2(utf8.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK, "sqlite open failed");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> guard(db, sqlite3_close);
    Need(sqlite3_exec(db,
        "CREATE TABLE sections("
        "character TEXT NOT NULL, owner TEXT NOT NULL,"
        "schema INTEGER NOT NULL, revision INTEGER NOT NULL, payload BLOB NOT NULL,"
        "PRIMARY KEY(character, owner)) WITHOUT ROWID;"
        "PRAGMA application_id = 1244943187; PRAGMA user_version = 1;",
        nullptr, nullptr, nullptr) == SQLITE_OK, "schema create failed");

    auto insertRow = [&](const char* owner, int rev, const std::string& payload) {
        sqlite3_stmt* s = nullptr;
        Need(sqlite3_prepare_v2(db, "INSERT INTO sections(character, owner, schema, revision, payload) VALUES(?1, ?2, 1, ?3, ?4)", -1, &s, nullptr) == SQLITE_OK, "insert prepare");
        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> sg(s, sqlite3_finalize);
        sqlite3_bind_text(s, 1, guid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(s, 2, owner, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(s, 3, rev);
        sqlite3_bind_blob(s, 4, payload.data(), static_cast<int>(payload.size()), SQLITE_TRANSIENT);
        Need(sqlite3_step(s) == SQLITE_DONE, "insert step");
    };

    const std::string itemsPayload = Json{
        {"format", 1},
        {"items", Json::array({
            {{"Section", "Inventory"}, {"Slot", "3"}, {"Record", {{"ItemData", "Mod_DragonSword"}, {"GUID", "item-guid-1"}, {"Count", 1}, {"Durability", 0.85}}}},
            {{"Section", "Inventory"}, {"Slot", "4"}, {"Record", {{"ItemData", "Mod_RuneBar"}, {"GUID", "item-guid-2"}, {"Count", 25}}}}
        })}
    }.dump();
    insertRow("rssaves.kept-items", 3, itemsPayload);
    insertRow("j4ssaves.kept-skills", 1, Json{{"format", 1}, {"skills", {{"Mod_Smithing", 7500}}}}.dump());
    insertRow("rssaves.kept-progress", 2, Json{{"format", 1}, {"progress", {{"RecipesUnlocked", {"Mod_Rec1"}}, {"BuildingsUnlocked", {"Mod_Bldg1"}}}}}.dump());
}
} // namespace

int main(int argc, char** argv) {
    try {
        Need(argc >= 2, "Expected path to RuneSchema.RecoveryVault.dll");

        // Isolate LOCALAPPDATA and Vault Sync store inside tempRoot before loading RuneSchema.RecoveryVault.dll
        const fs::path tempRoot = fs::temp_directory_path() / L"rs-recoveryvault-test";
        std::error_code ec;
        fs::remove_all(tempRoot, ec);
        const fs::path isolatedLocalApp = tempRoot / L"localappdata";
        fs::create_directories(isolatedLocalApp);
        fs::create_directories(tempRoot / L"RuneSchema" / L"RSSaves");
        SetEnvironmentVariableW(L"LOCALAPPDATA", isolatedLocalApp.c_str());
        SetEnvironmentVariableW(L"RUNESCHEMA_SAVE_SYNC_ROOT", tempRoot.c_str());
        _wputenv_s(L"LOCALAPPDATA", isolatedLocalApp.c_str());
        _wputenv_s(L"RUNESCHEMA_SAVE_SYNC_ROOT", tempRoot.c_str());

        // 1. Test DLL query/initialize/register-nav-tab/shutdown lifecycle
        HMODULE mod = LoadLibraryA(argv[1]);
        Need(mod != nullptr, "Could not load RuneSchema.RecoveryVault.dll");
        const auto query = reinterpret_cast<RuneSchemaPluginQueryFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RuneSchemaPlugin_Query")));
        const auto init = reinterpret_cast<RuneSchemaPluginInitializeFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RuneSchemaPlugin_Initialize")));
        const auto shutdown = reinterpret_cast<RuneSchemaPluginShutdownFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RuneSchemaPlugin_Shutdown")));
        Need(query && init && shutdown, "Missing required plugin exports");
        const auto* desc = query();
        Need(desc && std::string(desc->Id) == "RuneSchema.RecoveryVault", "Descriptor Id mismatch");

        RuneSchemaHostApi host{};
        host.StructSize = sizeof(RuneSchemaHostApi);
        host.ApiVersion = RUNESCHEMA_PLUGIN_API_VERSION;
        host.Log = FakeLog;
        host.RegisterCapability = FakeRegisterCap;
        host.RegisterService = FakeRegisterService;
        host.CallService = FakeCallService;
        host.RegisterNavTab = FakeRegisterNavTab;

        void* instance = nullptr;
        Need(init(&host, &instance) == RS_PLUGIN_OK && instance != nullptr, "Plugin Initialize failed");
        Need(registeredCap == "helpy.nav-tab", "Capability not registered");
        Need(registeredRoute == "RuneSchema.RecoveryVault.vault" && registeredTitle == "Vault", "Nav tab mismatch");
        Need(registeredIconImage == "vault.png" && registeredIconFlags == RS_NAV_ICON_FULL_COLOR, "Full-color Vault icon mismatch");
        shutdown(instance);
        FreeLibrary(mod);

        // 2. Test VaultStore scanning, unplaced loadout, kept world buildings, retirement & revision safety
        const std::string guid = "0123456789abcdef0123456789abcdef";
        // Exercise Purge All against isolated Steam, queued Game Pass and RSSaves copies.
        {
            namespace History = PS::SaveCleanupAttribution;
            const auto root = tempRoot / "batch" / "RuneSchema" / "RSSaves";
            const auto steam = tempRoot / "batch" / "Saved" / "SaveCharacters" / "test.json";
            const auto queue = PS::RSSavesVaultSettings::GamePassQueuePath(guid, root);
            const auto database = root / "RSSaves.sqlite3";
            fs::create_directories(root);
            SeedDatabase(database, guid);
            std::set<std::string> ids{"Mod_Smithing","Mod_DragonSword","Mod_Rec1"};
            Json picked = Json::array({"keep"});
            for (int i=0; i<130; ++i) {
                auto id = "missing" + std::to_string(i);
                picked.push_back(id);
                ids.insert(id);
            }
            Json character = {{"Version",1},{"meta_data",{{"char_guid",guid}}},
                {"GameProgress",{{"Progress",{{"ItemsPickedUp",picked}}}}}};
            const auto original = character.dump();
            PS::RSSavesWorldStore::WriteAtomicVerified(steam, original);
            PS::RSSavesWorldStore::WriteAtomicVerified(queue, original);
            const auto history = root / "history.json";
            History::CleanupReceiptEvent receipt;
            receipt.Scope="Character";receipt.TargetId=guid;receipt.TotalRemoved=2;
            receipt.Items={{"Item","Mod_DragonSword"},{"Item","keep"}};
            auto other=receipt;other.TargetId="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
            auto world=receipt;world.Scope="World";
            Need(History::SaveCleanupHistory({receipt,other,world},history),"Seed history");
            sqlite3* locked=nullptr;
            Need(sqlite3_open(PS::RSSavesWorldStore::WideToUtf8(database.wstring()).c_str(),&locked)==SQLITE_OK,"Open lock");
            Need(sqlite3_exec(locked,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)==SQLITE_OK,"Lock DB");
            bool failed=false;
            try { PurgeOrphanedRecords(root,guid,ids); } catch (const std::exception&) { failed=true; }
            sqlite3_close(locked);
            Need(failed && !fs::exists(root/"vault-backups") && History::LoadCleanupHistory(history)[0].Items.size()==2,"Busy purge must allow retry");
            KeptEdits batch;
            batch.Items={"Mod_RuneBar"};batch.Skills={"Mod_Smithing","MissingSkill"};
            batch.Quantity=9;batch.Xp=5000;
            failed=false;
            try { EditKeptValues(root,guid,batch); } catch(const std::exception&){failed=true;}
            Need(failed && ScanVault(root).Characters.at(0).Items.at(1).Count==25,"Missing skill must roll back stack change");
            batch.Skills.erase("MissingSkill");
            batch.Quantity=26;failed=false;
            try { EditKeptValues(root,guid,batch); } catch(const std::exception&){failed=true;}
            Need(failed,"Unknown stack limit cannot allow an increase");
            batch.Quantity=9;
            Need(EditKeptValues(root,guid,batch)==2,"Mixed quantity and XP edit");
            const auto changed=ScanVault(root).Characters.at(0);
            Need(changed.Skills.at(0).second==5000 && changed.Items.at(1).Count==9 && changed.Items.at(0).Count==1,"Edit scope");
            Need(EditKeptValues(root,guid,batch)==0,"Identical edit is a no-op");
            const auto result=PurgeOrphanedRecords(root,guid,ids);
            Need(result.KeptDbRemoved==3 && result.SteamFilesUpdated==1 && result.GamePassQueued==1,"Batch counts");
            for(const auto& file:{steam,queue}){
                const auto doc=Json::parse(PS::RSSavesWorldStore::ReadBinary(file,1024*1024));
                Need(doc.at("GameProgress").at("Progress").at("ItemsPickedUp")==Json::array({"keep"}),"Keep unrelated progress");
                Need(doc.at("meta_data").at("char_guid")==guid && doc.value("__rs_full_character_replace",false)==(file==queue),"Save scope");
            }
            Need(History::RemoveCharacterHistoryItems(guid,ids,history),"Update character log");
            const auto rows=History::LoadCleanupHistory(history);
            Need(rows.size()==3 && rows[0].Items.size()==1 && rows[0].Items[0].Id=="keep" && rows[1].Items.size()==2 && rows[2].Items.size()==2,"Limit log edits to selected character");
            const auto again=PurgeOrphanedRecords(root,guid,ids);
            Need(!again.KeptDbRemoved && !again.SteamFilesUpdated && !again.GamePassQueued,"Repeat purge must be a no-op");
            int copies=0,editBackups=0;
            for(const auto& f:fs::directory_iterator(root/"vault-backups")){
                if(f.path().filename().string().starts_with("kept-edit-")){
                    const auto saved=Json::parse(PS::RSSavesWorldStore::ReadBinary(f.path(),1024*1024));
                    Need(saved.at("character")==guid && saved.at("items").at("items").at(1).at("Record").at("Count")==25
                         && saved.at("skills").at("skills").at("Mod_Smithing")==7500,"Pre-edit values");
                    ++editBackups;
                    continue;
                }
                Need(PS::RSSavesWorldStore::ReadBinary(f.path(),1024*1024)==original,"Original backup");
                ++copies;
            }
            Need(copies==2 && editBackups==1,"Exactly one backup per changed save or edit");
        }
        SeedDatabase(tempRoot / L"J4SSaves.sqlite3", guid);

        // Add Save Bypass rescued unplaced-loadout file
        PS::RSSavesWorldStore::WriteAtomicVerified(
            tempRoot / L"unplaced-loadout-0123456789abcdef0123456789abcdef.json",
            Json::array({{{"Slot", "0"}, {"Record", {{"ItemData", "Mod_DragonHelm"}, {"GUID", "helm-guid-9"}, {"Count", 1}}}}}).dump(2));

        // Add kept world building sidecar
        PS::RSSavesWorldStore::KeepBuildings(tempRoot / L"worlds", "HomeRealm", {{77, "Mod_Forge", {1, 2, 3, 4}}});

        auto snap = ScanVault(tempRoot);
        Need(snap.Characters.size() == 1 && snap.Characters[0].Guid == guid, "Vault scan did not find character");
        Need(snap.Characters[0].Items.size() == 3, "Expected 2 kept items + 1 rescued loadout item");
        Need(snap.Characters[0].Skills.size() == 1 && snap.Characters[0].Skills[0].second == 7500, "Kept skills mismatch");
        Need(snap.Characters[0].ProgressTotal() == 2, "Kept progress total mismatch");
        Need(snap.WorldBuildings.size() == 1 && snap.WorldBuildings[0].Slot == "HomeRealm" && snap.WorldBuildings[0].PieceCount == 1,
            "Kept world buildings mismatch");

        // Wrong revision must reject retirement
        bool conflictCaught = false;
        try {
            RetireVaultItems(tempRoot, guid, 999, {{ItemSource::KeptItems, 0, "item-guid-1", "Mod_DragonSword"}});
        } catch (...) {
            conflictCaught = true;
        }
        Need(conflictCaught, "Stale revision did not trigger conflict");

        // Retire first kept item + rescued helm
        RetireVaultItems(tempRoot, guid, 3, {
            {ItemSource::KeptItems, 0, "item-guid-1", "Mod_DragonSword"},
            {ItemSource::UnplacedLoadout, 0, "helm-guid-9", "Mod_DragonHelm"}
        });
        snap = ScanVault(tempRoot);
        Need(snap.Characters[0].Items.size() == 1 && snap.Characters[0].Items[0].ItemData == "Mod_RuneBar"
            && snap.Characters[0].Items[0].Count == 25 && snap.Characters[0].ItemsRevision == 4,
            "Partial retirement mismatch");

        // Retire last kept item -> section deleted and tombstone recorded
        RetireVaultItems(tempRoot, guid, 4, {{ItemSource::KeptItems, 0, "item-guid-2", "Mod_RuneBar"}});
        snap = ScanVault(tempRoot);
        Need(snap.Characters[0].Items.empty(), "Final item did not retire cleanly");

        // 2b. Test permanent deletion of kept-progress entries, kept skills, and kept world buildings
        Need(DeleteKeptProgressEntry(tempRoot, guid, "RecipesUnlocked", "Mod_Rec1") == 1, "Single kept-progress delete failed");
        snap = ScanVault(tempRoot);
        Need(snap.Characters[0].ProgressTotal() == 1 && !snap.Characters[0].Progress.contains("RecipesUnlocked"),
            "Partial kept-progress delete mismatch");
        Need(DeleteKeptProgressEntry(tempRoot, guid, "BuildingsUnlocked") == 1, "Section kept-progress delete failed");
        Need(DeleteKeptSkill(tempRoot, guid, "Mod_Smithing") == 1, "Kept skill delete failed");
        Need(!DeleteKeptWorldBuildings(tempRoot, "MissingWorld"), "Missing world unexpectedly deleted kept buildings");
        Need(DeleteKeptWorldBuildings(tempRoot, "HomeRealm"), "Kept world buildings delete failed");
        snap = ScanVault(tempRoot);
        Need(snap.Characters.empty() && snap.WorldBuildings.empty(), "Final kept-records deletion did not clear snapshot");

        // 3. Test HoldItemsInVault settings toggle (manual-only default is true)
        Need(PS::RSSavesVaultSettings::HoldItemsInVault(tempRoot), "Default HoldItemsInVault must be true (manual-only)");
        PS::RSSavesVaultSettings::SetHoldItemsInVault(false, tempRoot);
        Need(!PS::RSSavesVaultSettings::HoldItemsInVault(tempRoot), "HoldItemsInVault did not persist false");
        PS::RSSavesVaultSettings::SetHoldItemsInVault(true, tempRoot);
        Need(PS::RSSavesVaultSettings::HoldItemsInVault(tempRoot), "HoldItemsInVault did not persist true");

        // 4. Test PC-wide RecoveryVaultFile: Save A -> Vault (provenance preserved) -> Save B (backup + GUID safety)
        namespace RVF = PS::RecoveryVaultFile;
        const fs::path saveDir = tempRoot / L"saves";
        fs::create_directories(saveDir);
        const fs::path charAPath = saveDir / L"Thorin.json";
        const fs::path charBPath = saveDir / L"Freya.json";
        const Json charADoc = {
            {"meta_data", {{"char_guid", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}, {"char_name", "Thorin"}}},
            {"GameProgress", {
                {"Inventory", {{"0", {{"ItemData", "Mod_GreatAxe"}, {"GUID", "SHAREDGUID1111111111111111111111"}, {"Count", 1}, {"Durability", 0.75}}}, {"MaxSlotIndex", 15}}},
                {"PersonalInventory", {{"MaxSlotIndex", 15}}},
                {"Loadout", {{"0", {{"PlayerInventoryItemIndex", 0}}}, {"MaxSlotIndex", 7}}}
            }}
        };
        const Json charBDoc = {
            {"meta_data", {{"char_guid", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}, {"char_name", "Freya"}}},
            {"GameProgress", {
                {"Inventory", {{"0", {{"ItemData", "Vanilla_Torch"}, {"GUID", "SHAREDGUID1111111111111111111111"}, {"Count", 1}}}, {"MaxSlotIndex", 15}}},
                {"PersonalInventory", {{"MaxSlotIndex", 15}}},
                {"Loadout", {{"MaxSlotIndex", 7}}}
            }}
        };
        PS::RSSavesWorldStore::WriteAtomicVerified(charAPath, charADoc.dump(2));
        PS::RSSavesWorldStore::WriteAtomicVerified(charBPath, charBDoc.dump(2));

        RVF::SaveSource srcA{RVF::SaveSourceKind::SteamEpicFile, "save:Thorin", "[Save] Thorin", "Thorin", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", charAPath, true, false, "Save"};
        RVF::SaveSource srcB{RVF::SaveSourceKind::SteamEpicFile, "save:Freya", "[Save] Freya", "Freya", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", charBPath, true, false, "Save"};

        auto itemsA = RVF::ReadCharacterSaveItems(charAPath);
        Need(itemsA.size() == 1 && itemsA[0].ItemData == "Mod_GreatAxe", "ReadCharacterSaveItems for Thorin failed");

        // Deposit from Thorin -> PC-wide Vault (must refuse while game running!)
        bool runningBlocked = false;
        try { (void)RVF::ExecuteOfflineTransfer(tempRoot, srcA, itemsA, {}, [] { return false; }); }
        catch (...) { runningBlocked = true; }
        Need(runningBlocked, "Offline transfer allowed while game running");

        const auto depRes = RVF::ExecuteOfflineTransfer(tempRoot, srcA, itemsA, {}, [] { return true; });
        Need(depRes.Deposited == 1 && depRes.Withdrawn == 0, "Deposit from Thorin failed");
        Need(RVF::ReadCharacterSaveItems(charAPath).empty(), "Deposited item was not removed from Thorin");
        // Verify Loadout pointer to removed Inventory slot 0 was also cleaned!
        const auto afterA = Json::parse(PS::RSSavesWorldStore::ReadBinary(charAPath));
        Need(!afterA["GameProgress"]["Loadout"].contains("0"), "Stale Loadout reference was not cleaned on deposit");

        // Verify provenance in shared recovery-vault.json
        auto unified = RVF::LoadUnifiedVault(tempRoot);
        Need(unified.Items.size() == 1
            && unified.Items[0].OriginCharacterName == "Thorin"
            && unified.Items[0].OriginCharacterGuid == "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
            && unified.Items[0].ItemData == "Mod_GreatAxe",
            "Vault provenance metadata mismatch");

        // Withdraw from Vault -> Freya (who already has an item with SHAREDGUID111111... -> must mint fresh GUID!)
        const auto witRes = RVF::ExecuteOfflineTransfer(tempRoot, srcB, {}, unified.Items, [] { return true; });
        Need(witRes.Deposited == 0 && witRes.Withdrawn == 1, "Withdraw to Freya failed");
        Need(RVF::LoadUnifiedVault(tempRoot).Items.empty(), "Withdrawn item was not removed from Vault");
        const auto itemsB = RVF::ReadCharacterSaveItems(charBPath);
        Need(itemsB.size() == 2 && itemsB[1].ItemData == "Mod_GreatAxe"
            && itemsB[1].ItemGuid != "SHAREDGUID1111111111111111111111",
            "Freya did not receive GreatAxe with a unique non-colliding GUID");

        // 5. Test Xbox / Game Pass saved character (WinGdkNative.sqlite3 -> queued one-shot apply preserving live generation)
        const std::string xboxGuid = "cccccccccccccccccccccccccccccccc";
        const fs::path gpDb = tempRoot / L"WinGdkNative.sqlite3";
        {
            const auto utf8 = PS::RSSavesWorldStore::WideToUtf8(gpDb.wstring());
            sqlite3* db = nullptr;
            Need(sqlite3_open_v2(utf8.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK, "gp db open");
            std::unique_ptr<sqlite3, decltype(&sqlite3_close)> guard(db, sqlite3_close);
            Need(sqlite3_exec(db,
                "CREATE TABLE native_characters(character TEXT PRIMARY KEY, schema INTEGER NOT NULL, revision INTEGER NOT NULL, payload BLOB NOT NULL) WITHOUT ROWID;"
                "PRAGMA application_id = 1244943187; PRAGMA user_version = 1;", nullptr, nullptr, nullptr) == SQLITE_OK, "gp schema");
            const std::string xboxDoc = Json{
                {"meta_data", {{"char_guid", xboxGuid}, {"char_name", "XboxHero"}, {"save_generation", 10}}},
                {"GameProgress", {
                    {"Inventory", {{"0", {{"ItemData", "Xbox_Shield"}, {"GUID", "XBOXGUID000000000000000000000001"}, {"Count", 1}}}, {"MaxSlotIndex", 15}}},
                    {"PersonalInventory", {{"MaxSlotIndex", 15}}},
                    {"Loadout", {{"MaxSlotIndex", 7}}}
                }}
            }.dump();
            sqlite3_stmt* s = nullptr;
            Need(sqlite3_prepare_v2(db, "INSERT INTO native_characters(character, schema, revision, payload) VALUES(?1, 1, 1, ?2)", -1, &s, nullptr) == SQLITE_OK, "gp insert prep");
            std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> sg(s, sqlite3_finalize);
            sqlite3_bind_text(s, 1, xboxGuid.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_blob(s, 2, xboxDoc.data(), static_cast<int>(xboxDoc.size()), SQLITE_TRANSIENT);
            Need(sqlite3_step(s) == SQLITE_DONE, "gp insert step");
        }

        const auto discovered = RVF::DiscoverSaveSources(tempRoot);
        const auto gpIt = std::find_if(discovered.begin(), discovered.end(),
            [&](const RVF::SaveSource& s) { return s.Kind == RVF::SaveSourceKind::GamePassJournal && s.CharacterGuid == xboxGuid; });
        Need(gpIt != discovered.end() && gpIt->CharacterName == "XboxHero" && gpIt->Writable, "Xbox character not discovered from WinGdkNative.sqlite3");

        // Deposit Xbox_Shield -> Vault, and withdraw Steam's GreatAxe (put into Vault first) -> XboxHero!
        RVF::VaultEntry steamGift;
        steamGift.ItemData = "Steam_RunePlate";
        steamGift.DisplayName = "Rune Platebody";
        steamGift.Count = 1;
        steamGift.OriginCharacterName = "Thorin";
        steamGift.OriginCharacterGuid = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        const auto depositedGift = RVF::DepositToSharedVault(tempRoot, steamGift);

        const auto xboxItems = RVF::ReadCharacterSaveItems(tempRoot, *gpIt);
        Need(xboxItems.size() == 1 && xboxItems[0].ItemData == "Xbox_Shield", "ReadCharacterSaveItems for XboxHero failed");

        const auto gpTransfer = RVF::ExecuteOfflineTransfer(tempRoot, *gpIt, xboxItems, {depositedGift}, [] { return true; });
        Need(gpTransfer.Deposited == 1 && gpTransfer.Withdrawn == 1 && gpTransfer.QueuedForGamePass, "Xbox queued transfer failed");
        Need(PS::RSSavesVaultSettings::HasQueuedGamePassTransfers(tempRoot), "Queued Xbox transfer not detected");

        // Apply queued transfer on next Game Pass load against a NEWER live Xbox payload (generation 14 + J4SSaves section)
        const std::string newerLiveXbox = Json{
            {"meta_data", {{"char_guid", xboxGuid}, {"char_name", "XboxHero"}, {"save_generation", 14}}},
            {"J4SSaves", {{"format", 1}, {"mods", {{"example", 1}}}}},
            {"GameProgress", {
                {"Inventory", {{"0", {{"ItemData", "Xbox_Shield"}, {"GUID", "XBOXGUID000000000000000000000001"}, {"Count", 1}}}, {"MaxSlotIndex", 15}}},
                {"PersonalInventory", {{"MaxSlotIndex", 15}}},
                {"Loadout", {{"MaxSlotIndex", 7}}},
                {"Skills", {{"Skills", Json::array({{{"Id", "Mining"}, {"Xp", 9999}}})}}}
            }}
        }.dump();

        std::string appliedXboxJson;
        const bool appliedOnce = PS::RSSavesVaultSettings::ApplyQueuedGamePassCharacter(tempRoot, xboxGuid, newerLiveXbox,
            [&](const std::string& merged) { appliedXboxJson = merged; });
        Need(appliedOnce && !appliedXboxJson.empty(), "ApplyQueuedGamePassCharacter did not apply");
        const auto appliedDoc = Json::parse(appliedXboxJson);
        Need(appliedDoc["meta_data"]["save_generation"] == 14, "Live Xbox save_generation was overwritten");
        Need(appliedDoc.contains("J4SSaves"), "Live J4SSaves envelope was lost");
        Need(appliedDoc["GameProgress"]["Skills"]["Skills"][0]["Xp"] == 9999, "Live Skills were overwritten");
        Need(appliedDoc["GameProgress"]["Inventory"]["0"]["ItemData"] == "Steam_RunePlate", "Transferred Steam item did not land in Xbox inventory");
        // Strict one-shot: second load must NOT replay
        const bool appliedTwice = PS::RSSavesVaultSettings::ApplyQueuedGamePassCharacter(tempRoot, xboxGuid, appliedXboxJson,
            [](const std::string&) { throw std::runtime_error("should not replay"); });
        Need(!appliedTwice, "Queued Xbox vault transfer replayed twice");

        // 6. Test 60-slot paginated boxes, v1->v2 migration, slot move/swap, Helpy batch delivery, and Recovery->Vault move
        const fs::path boxRoot = tempRoot / L"box-test";
        fs::create_directories(boxRoot);
        // Write a legacy v1 recovery-vault.json without box/slot fields
        PS::RSSavesWorldStore::WriteAtomicVerified(RVF::VaultFilePath(boxRoot), Json{
            {"format", 1},
            {"items", Json::array({
                {{"vaultId", "v1-a"}, {"itemData", "Legacy_Sword"}, {"count", 1}, {"originCharacterName", "OldHero"}},
                {{"vaultId", "v1-b"}, {"itemData", "Legacy_Shield"}, {"count", 1}, {"originCharacterName", "OldHero"}}
            })}
        }.dump(2));
        auto migrated = RVF::ReadSharedVault(boxRoot);
        Need(migrated.BoxCount == 1 && migrated.Items.size() == 2
            && migrated.Items[0].Box == 0 && migrated.Items[0].Slot == 0
            && migrated.Items[1].Box == 0 && migrated.Items[1].Slot == 1,
            "v1->v2 migration did not assign Box 0 slots 0 & 1");

        // Create Box 2 (+ New 60-Slot Box)
        const int box2 = RVF::AddVaultBox(boxRoot);
        Need(box2 == 1 && RVF::ReadSharedVault(boxRoot).BoxCount == 2, "AddVaultBox did not add Box 2");

        // Move v1-a into Box 2 slot 5, then swap with v1-b
        Need(RVF::MoveVaultItemSlot(boxRoot, "v1-a", 1, 5), "MoveVaultItemSlot to empty slot failed");
        Need(RVF::MoveVaultItemSlot(boxRoot, "v1-b", 1, 5), "MoveVaultItemSlot swap failed");
        migrated = RVF::ReadSharedVault(boxRoot);
        auto findById = [&](const std::string& id) -> const RVF::VaultEntry& {
            for (const auto& e : migrated.Items) if (e.VaultId == id) return e;
            throw std::runtime_error("missing entry " + id);
        };
        Need(findById("v1-b").Box == 1 && findById("v1-b").Slot == 5
            && findById("v1-a").Box == 0 && findById("v1-a").Slot == 1,
            "Slot swap did not exchange box/slot positions");

        // Batch deposit 120 items via Helpy Delivery -> fills Box 1 & Box 2 and auto-creates Box 3 (60 slots each)!
        std::vector<RVF::VaultEntry> helpyBatch;
        for (int i = 0; i < 120; ++i) {
            RVF::VaultEntry e;
            e.ItemData = "Helpy_Item_" + std::to_string(i);
            e.DisplayName = "Helpy Item " + std::to_string(i);
            e.AssetPath = "/Game/Items/DA_" + std::to_string(i) + ".DA_" + std::to_string(i);
            e.Count = 5;
            e.OriginCharacterName = "Helpy Delivery";
            e.OriginSection = "Helpy Cart";
            helpyBatch.push_back(std::move(e));
        }
        const auto batchRes = RVF::DepositBatchToVault(boxRoot, std::move(helpyBatch), 0, true);
        Need(batchRes.Deposited == 120 && batchRes.CreatedNewBox && batchRes.LastBox == 2,
            "Helpy batch deposit did not overflow into auto-created Box 3");
        migrated = RVF::ReadSharedVault(boxRoot);
        Need(migrated.BoxCount == 3 && migrated.Items.size() == 122, "Box count / item count mismatch after 122 items");

        // Move a recovered RSSaves item from Recovery tab -> Vault Box 3
        SeedDatabase(boxRoot / L"RSSaves.sqlite3", guid);
        auto unifiedBox = RVF::LoadUnifiedVault(boxRoot);
        Need(unifiedBox.RecoveryItems.size() == 2 && unifiedBox.Shared.Items.size() == 122,
            "UnifiedVault did not separate Shared vs RecoveryItems");
        const auto movedRec = RVF::MoveRecoveryToVaultBox(boxRoot, unifiedBox.RecoveryItems[0], 2, -1);
        Need(movedRec.Box == 2 && movedRec.Slot >= 0 && movedRec.ItemData == "Mod_DragonSword",
            "MoveRecoveryToVaultBox did not place item into Box 3");
        unifiedBox = RVF::LoadUnifiedVault(boxRoot);
        Need(unifiedBox.RecoveryItems.size() == 1 && unifiedBox.Shared.Items.size() == 123,
            "MoveRecoveryToVaultBox did not retire item from Recovery and persist in Vault");

        // 7. Test Vault Ledger (PersistenceID catalog + description + category + gameTags + retained icon + custom tags + rename box) + Delete
        RVF::CatalogRecord catRec;
        catRec.PersistenceId = "Mod_DragonHelm";
        catRec.Name = "Dragonplate Full Helm";
        catRec.Description = "Forged from dragon scales; resists fire and heavy blows.";
        catRec.ModName = "DragonArmory";
        catRec.AssetPath = "/DragonArmory/Items/DA_DragonHelm.DA_DragonHelm";
        catRec.IconPath = "/DragonArmory/Icons/T_DragonHelm.T_DragonHelm";
        catRec.Category = "Armor";
        catRec.GameTags = "Item.Equipment.Armour.Head";
        // Retain a synthetic 4x4 RGBA icon directly into vault-icons/
        std::vector<unsigned char> testIconPixels(4 * 4 * 4, 200);
        catRec.LedgerIconFile = RVF::RetainVaultIcon(boxRoot, catRec.IconPath, 4, 4, testIconPixels);
        Need(RVF::IsValidVaultIconFilename(catRec.LedgerIconFile), "RetainVaultIcon did not return a valid filename");
        Need(!RVF::ResolveVaultIconPath(boxRoot, catRec.IconPath, catRec.LedgerIconFile).empty(),
            "ResolveVaultIconPath did not locate retained icon");
        Need(RVF::MergePersistenceCatalog(boxRoot, {catRec}) == 1, "MergePersistenceCatalog did not record new PID");
        Need(RVF::MergePersistenceCatalog(boxRoot, {catRec}) == 0, "MergePersistenceCatalog was not idempotent");
        const auto loadedCat = RVF::LoadPersistenceCatalog(boxRoot);
        Need(loadedCat.contains("Mod_DragonHelm")
            && loadedCat.at("Mod_DragonHelm").Name == "Dragonplate Full Helm"
            && loadedCat.at("Mod_DragonHelm").Description == catRec.Description
            && loadedCat.at("Mod_DragonHelm").Category == "Armor"
            && loadedCat.at("Mod_DragonHelm").GameTags == "Item.Equipment.Armour.Head"
            && loadedCat.at("Mod_DragonHelm").LedgerIconFile == catRec.LedgerIconFile
            && loadedCat.at("Mod_DragonHelm").ModName == "DragonArmory",
            "LoadPersistenceCatalog did not preserve full Vault ledger fields");

        // Test Vault ledger backfill + custom tags + box rename
        RVF::VaultEntry bareEntry;
        bareEntry.ItemData = "Mod_DragonHelm";
        bareEntry.DisplayName = "Mod_DragonHelm";
        bareEntry.OriginCharacterName = "OfflineHero";
        const auto depositedBare = RVF::DepositToSharedVault(boxRoot, bareEntry, 0, -1, true);
        Need(RVF::EnrichVaultLedgerFromCatalog(boxRoot, loadedCat) >= 1,
            "EnrichVaultLedgerFromCatalog did not backfill bare vaulted entry");
        Need(RVF::AddVaultItemTag(boxRoot, depositedBare.VaultId, " #Boss Loot "), "AddVaultItemTag failed");
        Need(RVF::AddVaultItemTag(boxRoot, depositedBare.VaultId, "boss loot"), "Duplicate AddVaultItemTag failed");
        Need(RVF::AddVaultItemTag(boxRoot, depositedBare.VaultId, "FireResist"), "Second AddVaultItemTag failed");
        Need(RVF::RenameVaultBox(boxRoot, 0, "Boss Gear"), "RenameVaultBox failed");
        auto taggedVault = RVF::ReadSharedVault(boxRoot);
        Need(taggedVault.BoxNames[0] == "Boss Gear", "Box rename did not persist");
        const RVF::VaultEntry* enrichedItem = nullptr;
        for (const auto& e : taggedVault.Items) if (e.VaultId == depositedBare.VaultId) { enrichedItem = &e; break; }
        Need(enrichedItem != nullptr
            && enrichedItem->DisplayName == "Dragonplate Full Helm"
            && enrichedItem->Description == catRec.Description
            && enrichedItem->Category == "Armor"
            && enrichedItem->GameTags == "Item.Equipment.Armour.Head"
            && enrichedItem->LedgerIconFile == catRec.LedgerIconFile
            && enrichedItem->CustomTags.size() == 2
            && enrichedItem->CustomTags[0] == "Boss Loot"
            && enrichedItem->CustomTags[1] == "FireResist",
            "Enriched Vault ledger fields or deduplicated custom tags did not persist");
        Need(RVF::RemoveVaultItemTag(boxRoot, depositedBare.VaultId, "boss loot"), "RemoveVaultItemTag (case-insensitive) failed");
        taggedVault = RVF::ReadSharedVault(boxRoot);
        enrichedItem = nullptr;
        for (const auto& e : taggedVault.Items) if (e.VaultId == depositedBare.VaultId) { enrichedItem = &e; break; }
        Need(enrichedItem && enrichedItem->CustomTags.size() == 1 && enrichedItem->CustomTags[0] == "FireResist",
            "RemoveVaultItemTag did not remove target tag cleanly");
        // Permanently delete the remaining Recovery item
        RVF::RetireUnifiedEntries(boxRoot, {unifiedBox.RecoveryItems[0]});
        Need(RVF::LoadUnifiedVault(boxRoot).RecoveryItems.empty(), "Permanent Delete did not remove Recovery item");

        // 7b. Save-file inventory import, multi-select batch MoveVaultItemsToBox, and offline save Trash
        {
            const fs::path importRoot = tempRoot / L"import-and-trash";
            fs::create_directories(importRoot);
            const std::string saveJson = R"({
                "meta_data": { "char_name": "VaultImporter", "char_guid": "AABBCCDDEEFF00112233445566778899" },
                "GameProgress": {
                    "Inventory": {
                        "MaxSlotIndex": 31,
                        "0": { "ItemData": "PID_SWORD_1", "GUID": "11111111111111111111111111111111", "Count": 1 },
                        "1": { "ItemData": "PID_ORE_2", "GUID": "22222222222222222222222222222222", "Count": 25 }
                    },
                    "PersonalInventory": {
                        "MaxSlotIndex": 15,
                        "0": { "ItemData": "PID_RUNE_3", "GUID": "33333333333333333333333333333333", "Count": 50 }
                    },
                    "Loadout": {
                        "0": { "PlayerInventoryItemIndex": 0 }
                    }
                }
            })";
            const fs::path charDir = PS::RSSavesRoot::LocalSaveCharactersDir(importRoot);
            fs::create_directories(charDir);
            const fs::path saveFile = charDir / L"VaultImporter.json";
            PS::RSSavesWorldStore::WriteAtomicVerified(saveFile, saveJson);

            const auto impRes = RVF::ImportSaveFileToVault(importRoot, saveFile, 0);
            Need(impRes.Imported == 3 && impRes.CharacterName == "VaultImporter", "ImportSaveFileToVault did not import all 3 items");
            // Source save file must remain untouched on non-destructive import
            Need(RVF::ReadCharacterSaveItems(saveFile).size() == 3, "ImportSaveFileToVault mutated source save file");

            auto afterImp = RVF::ReadSharedVault(importRoot);
            Need(afterImp.Items.size() == 3, "SharedVault should hold 3 imported items");
            std::vector<std::string> batchIds{afterImp.Items[0].VaultId, afterImp.Items[1].VaultId};
            // Batch move into Box 2 (auto-creating boxes up to Box 2!)
            const auto movedCnt = RVF::MoveVaultItemsToBox(importRoot, batchIds, 2, true);
            Need(movedCnt == 2, "MoveVaultItemsToBox did not move 2 selected items");
            afterImp = RVF::ReadSharedVault(importRoot);
            Need(afterImp.BoxCount >= 3, "MoveVaultItemsToBox did not auto-create target box");
            int inBox2 = 0;
            for (const auto& e : afterImp.Items) if (e.Box == 2) ++inBox2;
            Need(inBox2 == 2, "Moved items did not land in Box 2");

            // Test offline Trash removal on writable save (removes Inventory slot 0 AND cleans stale Loadout ref!)
            const auto sources = RVF::DiscoverSaveSources(importRoot);
            Need(!sources.empty(), "DiscoverSaveSources did not find VaultImporter.json");
            const auto rowsBefore = RVF::ReadCharacterSaveItems(importRoot, sources.front());
            std::vector<RVF::SaveItemRow> trashRows;
            for (const auto& r : rowsBefore) if (r.Section == "Inventory" && r.Slot == "0") trashRows.push_back(r);
            Need(trashRows.size() == 1, "Could not locate Inventory:0 to trash");
            const auto trRes = RVF::ExecuteOfflineTransfer(importRoot, sources.front(), {}, {}, [] { return true; }, 0, {}, trashRows);
            Need(trRes.Trashed == 1 && trRes.Deposited == 0, "ExecuteOfflineTransfer did not report 1 trashed item");
            Need(RVF::ReadCharacterSaveItems(saveFile).size() == 2, "Trashed item remained in character save");
            const auto updatedSave = nlohmann::json::parse(PS::RSSavesWorldStore::ReadBinary(saveFile));
            Need(!updatedSave["GameProgress"]["Loadout"].contains("0"), "Stale Loadout reference was not cleaned on Trash");
        }

        // 8. Test RSSavesRoot::EnsureLayout migration (J4SSaves -> RSDragonwilds\RuneSchema\RSSaves + NTFS junction)
        const fs::path fakeLocalApp = tempRoot / L"fake-localappdata";
        const fs::path fakeLegacy = fakeLocalApp / L"J4SSaves";
        fs::create_directories(fakeLegacy / L"saves");
        PS::RSSavesWorldStore::WriteAtomicVerified(fakeLegacy / L"J4SSaves.sqlite3", "legacy-db-marker");
        PS::RSSavesWorldStore::WriteAtomicVerified(fakeLegacy / L"saves" / L"hero.json", "{\"ok\":true}");
        const fs::path migratedRoot = PS::RSSavesRoot::EnsureLayout(fakeLocalApp);
        Need(migratedRoot == fakeLocalApp / L"RSDragonwilds" / L"RuneSchema" / L"RSSaves",
            "RSSavesRoot::EnsureLayout returned unexpected canonical path");
        Need(fs::is_regular_file(migratedRoot / L"RSSaves.sqlite3"),
            "Legacy J4SSaves.sqlite3 was not migrated to RSSaves.sqlite3");
        Need(fs::is_regular_file(migratedRoot / L"saves" / L"hero.json"),
            "Legacy saves/hero.json was not migrated into RSSaves");
        Need(PS::RSSavesRoot::IsReparsePoint(fakeLegacy),
            "Legacy J4SSaves was not converted into an NTFS junction");
        // Reading through the legacy junction must transparently see the migrated canonical file!
        Need(PS::RSSavesWorldStore::ReadBinary(fakeLegacy / L"saves" / L"hero.json") == "{\"ok\":true}",
            "Legacy J4SSaves junction did not redirect to RSSaves");
        // Second call must be idempotent
        Need(PS::RSSavesRoot::EnsureLayout(fakeLocalApp) == migratedRoot,
            "RSSavesRoot::EnsureLayout was not idempotent");
        // Clean up junction before remove_all
        RemoveDirectoryW(fakeLegacy.c_str());

        // 9. Test deep Save Cleanup scrubbing (Skills.Skills, positional Spellcasting.SelectedSpells, Prayer,
        //    QuestProgress, Inventory+Loadout unlink, embedded J4SSaves kept-items hex, and kept-progress Id/QuestId).
        {
            const auto deepRoot = tempRoot / L"deep-scrub" / L"RuneSchema" / L"RSSaves";
            const auto deepSteam = tempRoot / L"deep-scrub" / L"Saved" / L"SaveCharacters" / L"DeepHero.json";
            const auto deepDb = deepRoot / L"RSSaves.sqlite3";
            const std::string deepGuid = "fedcba9876543210fedcba9876543210";
            fs::create_directories(deepRoot);
            SeedDatabase(deepDb, deepGuid);

            // Extend rssaves.kept-progress with SelectedSpells (object w/ "Id") and Quests (object w/ "QuestId")
            {
                const auto utf8 = PS::RSSavesWorldStore::WideToUtf8(deepDb.wstring());
                sqlite3* db = nullptr;
                Need(sqlite3_open_v2(utf8.c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK, "deep db open");
                std::unique_ptr<sqlite3, decltype(&sqlite3_close)> guard(db, sqlite3_close);
                const std::string progPayload = Json{
                    {"format", 1},
                    {"progress", {
                        {"SelectedSpells", Json::array({{{"Slot", 1}, {"Id", "Mod_Spell_X"}}, {{"Slot", 2}, {"Id", "Keep_Spell"}}})},
                        {"Quests", Json::array({{{"QuestId", "Mod_Quest_X"}, {"QuestState", 1}}})}
                    }}
                }.dump();
                sqlite3_stmt* s = nullptr;
                Need(sqlite3_prepare_v2(db, "UPDATE sections SET payload=?1 WHERE character=?2 AND owner='rssaves.kept-progress'", -1, &s, nullptr) == SQLITE_OK, "deep update prep");
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> sg(s, sqlite3_finalize);
                sqlite3_bind_blob(s, 1, progPayload.data(), static_cast<int>(progPayload.size()), SQLITE_TRANSIENT);
                sqlite3_bind_text(s, 2, deepGuid.c_str(), -1, SQLITE_TRANSIENT);
                Need(sqlite3_step(s) == SQLITE_DONE, "deep update step");
            }

            // Encode an embedded rssaves.kept-items section containing Mod_DragonSword + Keep_Sword
            auto toHex = [](std::string_view bytes) {
                static constexpr char kHex[] = "0123456789ABCDEF";
                std::string out;
                out.reserve(bytes.size() * 2);
                for (unsigned char b : bytes) {
                    out.push_back(kHex[(b >> 4) & 0xF]);
                    out.push_back(kHex[b & 0xF]);
                }
                return out;
            };
            const std::string embeddedKeptItems = Json{
                {"format", 1},
                {"items", Json::array({
                    {{"Section", "Inventory"}, {"Slot", "0"}, {"Record", {{"ItemData", "Mod_DragonSword"}, {"Count", 1}}}},
                    {{"Section", "Inventory"}, {"Slot", "1"}, {"Record", {{"ItemData", "Keep_Sword"}, {"Count", 1}}}}
                })}
            }.dump();

            const Json deepChar = {
                {"Version", 1},
                {"meta_data", {{"char_guid", deepGuid}, {"char_name", "DeepHero"}}},
                {"J4SSaves", {{"format", 1}, {"sections", {{"rssaves.kept-items", Json::array({1, 2, toHex(embeddedKeptItems)})}}}}},
                {"GameProgress", {
                    {"Skills", {{"Skills", Json::array({
                        {{"Id", "Mod_Smithing"}, {"Xp", 7500}},
                        {{"Id", "Vanilla_Mining"}, {"Xp", 500}}
                    })}}},
                    {"Spellcasting", {{"SelectedSpells", Json::array({"Vanilla_Spell0", "Mod_Spell_X", "Vanilla_Spell2"})}}},
                    {"Prayer", {
                        {"EquippedPrayer", "Mod_Prayer_X"},
                        {"ActivePrayer", "Mod_Prayer_X"},
                        {"ActivePrayerRemainingTime", 45},
                        {"SelectedPrayers", Json::array({"Vanilla_Prayer", "Mod_Prayer_X"})},
                        {"AlignedGod", "Mod_God_X"}
                    }},
                    {"QuestProgress", {
                        {"Quests", Json::array({{{"QuestId", "Mod_Quest_X"}}, {{"QuestId", "Vanilla_Quest"}}})},
                        {"QuestLocations", Json::array({{{"QuestLocationId", "Mod_Loc_X"}}})},
                        {"QuestTracked", "Mod_Quest_X"}
                    }},
                    {"Inventory", {
                        {"MaxSlotIndex", 15},
                        {"0", {{"ItemData", "Mod_DragonSword"}, {"GUID", "sw1"}, {"Count", 1}}},
                        {"1", {{"ItemData", "Keep_Sword"}, {"GUID", "sw2"}, {"Count", 1}}}
                    }},
                    {"Loadout", {
                        {"MaxSlotIndex", 7},
                        {"0", {{"PlayerInventoryItemIndex", 0}}},
                        {"1", {{"PlayerInventoryItemIndex", 1}}}
                    }}
                }}
            };
            PS::RSSavesWorldStore::WriteAtomicVerified(deepSteam, deepChar.dump(1, '\t'));

            const std::set<std::string> purgeIds{"Mod_Smithing", "Mod_DragonSword", "Mod_Spell_X", "Mod_Prayer_X", "Mod_God_X", "Mod_Quest_X", "Mod_Loc_X"};
            const auto res = PurgeOrphanedRecords(deepRoot, deepGuid, purgeIds);
            Need(res.KeptDbRemoved == 4 && res.SteamFilesUpdated == 1, "Deep purge counts mismatch");

            const auto scrubbed = Json::parse(PS::RSSavesWorldStore::ReadBinary(deepSteam, 1024 * 1024));
            const auto& gp = scrubbed.at("GameProgress");
            Need(gp.at("Skills").at("Skills").size() == 1 && gp.at("Skills").at("Skills")[0].at("Id") == "Vanilla_Mining",
                "GameProgress.Skills.Skills did not scrub Mod_Smithing cleanly");
            Need(gp.at("Spellcasting").at("SelectedSpells") == Json::array({"Vanilla_Spell0", "", "Vanilla_Spell2"}),
                "GameProgress.Spellcasting.SelectedSpells must blank slot 1 without shifting slot 2");
            Need(gp.at("Prayer").at("EquippedPrayer") == ""
                && gp.at("Prayer").at("ActivePrayer") == ""
                && gp.at("Prayer").at("ActivePrayerRemainingTime") == 0
                && gp.at("Prayer").at("SelectedPrayers") == Json::array({"Vanilla_Prayer"})
                && gp.at("Prayer").at("AlignedGod") == "",
                "GameProgress.Prayer was not scrubbed cleanly");
            Need(gp.at("QuestProgress").at("Quests").size() == 1
                && gp.at("QuestProgress").at("Quests")[0].at("QuestId") == "Vanilla_Quest"
                && gp.at("QuestProgress").at("QuestLocations").empty()
                && gp.at("QuestProgress").at("QuestTracked") == "",
                "GameProgress.QuestProgress was not scrubbed cleanly");
            Need(!gp.at("Inventory").contains("0") && gp.at("Inventory").contains("1"),
                "GameProgress.Inventory did not scrub Mod_DragonSword");
            Need(!gp.at("Loadout").contains("0") && gp.at("Loadout").contains("1"),
                "Stale Loadout reference to purged Inventory slot 0 was not unlinked");
            // Verify embedded J4SSaves rssaves.kept-items hex section bumped revision and dropped Mod_DragonSword while keeping Keep_Sword
            const auto& embTuple = scrubbed.at("J4SSaves").at("sections").at("rssaves.kept-items");
            Need(embTuple[1] == 3, "Embedded rssaves.kept-items revision was not bumped");
            const std::string embHex = embTuple[2].get<std::string>();
            std::string embDecoded;
            for (std::size_t i = 0; i + 1 < embHex.size(); i += 2) {
                embDecoded.push_back(static_cast<char>(std::stoi(embHex.substr(i, 2), nullptr, 16)));
            }
            const auto embJson = Json::parse(embDecoded);
            Need(embJson.at("items").size() == 1 && embJson.at("items")[0].at("Record").at("ItemData") == "Keep_Sword",
                "Embedded J4SSaves rssaves.kept-items did not scrub Mod_DragonSword");
        }

        fs::remove_all(tempRoot, ec);
        std::cout << checks << " Vault plugin & store checks passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
