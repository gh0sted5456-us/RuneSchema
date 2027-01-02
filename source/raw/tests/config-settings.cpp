#include "Utility/ConfigStore.h"
#include "Core/ConfigFiles.h"
#include "Core/GarbageCollectionTuning.h"
#include "Generator/HelpyGrantBatch.h"
#include <cassert>
#include <chrono>
#include <iostream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif
namespace fs = std::filesystem;
#undef assert
#define assert(expression) do { if(!(expression)) throw std::runtime_error("Assertion failed: " #expression); } while(false)
template<class F> void Rejects(F operation) {
    bool rejected = false;
    try { operation(); } catch (const std::exception&) { rejected = true; }
    assert(rejected);
}
int RunConfigSettings() {
    using namespace PS;
    const auto root = fs::current_path() / ("config-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    const auto file = root / "config.json";
    ConfigFiles::Write(file,"1234");
    assert(ConfigFiles::Read(file,4)=="1234");
    assert(ConfigFiles::Read(file,8)=="1234");
    Rejects([&]{ConfigFiles::Read(file,3);});
    Rejects([&]{ConfigFiles::Read(root/"missing",4);});
    ConfigFiles::Write(file,"");
    assert(ConfigFiles::Read(file,0).empty());
    Rejects([&]{ConfigFiles::Read(file,8*1024*1024+1);});
    auto settings = DecodeSettings(R"({"advancedLogging":true,"colorCodeLoaderAnnotations":false})");
    assert(settings.advancedLogging && settings.loaders.buildings);
    assert(!settings.colorCodeLoaderAnnotations);
    assert(!DecodeSettings("{}").advancedLogging);
    assert(DecodeSettings("{}").autoUpdateMappings);
    const auto defaults=DecodeSettings("{}").helpyAuthority;
    assert(defaults.maximumItemCount==0&&!defaults.allowPinAccess&&!defaults.allowClientItemGrants&&!defaults.allowClientTeleport);
    Rejects([&]{DecodeSettings(R"({"helpyAuthority":{"maximumItemCount":-1}})");});
    Rejects([&]{DecodeSettings(R"({"helpyAuthority":{"allowPinAccess":true,"accessPin":"123"}})");});
    const auto pinPolicy=DecodeSettings(R"({"helpyAuthority":{"allowPinAccess":true,"accessPin":"world-2398482","allowClientTeleport":true}})");
    assert(DecodeSettings(EncodeSettings(pinPolicy)).helpyAuthority.accessPin=="world-2398482");
    const auto persisted=DecodeSettings(R"({"helpyAuthority":{"allowPinAccess":true,"accessPin":"world-2398482","allowClientItemGrants":true,"allowClientTeleport":true,"maximumItemCount":250,"permittedPlayerGuids":["0123456789abcdef0123456789abcdef"]}})");
    ConfigFiles::Write(root/"server-settings.ini",EncodeIniDocument(SettingsDocument(persisted)));
    const auto restarted=DecodeSettings(DecodeIniDocument(ConfigFiles::Read(root/"server-settings.ini")).dump()).helpyAuthority;
    assert(restarted.allowPinAccess&&restarted.accessPin=="world-2398482"&&restarted.allowClientItemGrants&&restarted.allowClientTeleport
        &&restarted.maximumItemCount==250&&restarted.permittedPlayerGuids==persisted.helpyAuthority.permittedPlayerGuids);
    auto accessSettings=DecodeSettings("{}");auto& authorization=accessSettings.helpyAuthority;
    assert(!authorization.autoAuthorizeConnectingPlayers&&authorization.authorizedPlayers.empty());
    authorization.autoAuthorizeConnectingPlayers=true;
    HelpyAuthorizedPlayer identity{"01234567-89ab-cdef-0123-456789abcdef","Character","Account","Game Pass",41};
    assert(HelpyPlayerAuthorization::Remember(authorization.authorizedPlayers,identity));
    assert(!HelpyPlayerAuthorization::Remember(authorization.authorizedPlayers,identity));
    assert(!HelpyPlayerAuthorization::Contains(authorization.authorizedPlayers,std::string(32,'b')));
    auto reconnected=identity;reconnected.playerId=87;reconnected.accountName="Renamed account";
    assert(HelpyPlayerAuthorization::Remember(authorization.authorizedPlayers,reconnected)&&authorization.authorizedPlayers.size()==1);
    ConfigFiles::Write(root/"authorized-server.ini",EncodeIniDocument(SettingsDocument(accessSettings)));
    const auto accessRestart=DecodeSettings(DecodeIniDocument(ConfigFiles::Read(root/"authorized-server.ini")).dump()).helpyAuthority;
    assert(accessRestart.autoAuthorizeConnectingPlayers&&HelpyPlayerAuthorization::Contains(accessRestart.authorizedPlayers,identity.characterGuid));
    assert(accessRestart.authorizedPlayers[0].accountName=="Renamed account"&&accessRestart.authorizedPlayers[0].platform=="Game Pass"&&accessRestart.authorizedPlayers[0].playerId==87);
    assert(!HelpyPlayerAuthorization::Contains(accessRestart.authorizedPlayers,"Renamed account"));
    assert(!HelpyPlayerAuthorization::Contains(accessRestart.authorizedPlayers,"87"));
    Rejects([&]{DecodeSettings(R"({"helpyAuthority":{"authorizedPlayers":[{"characterGuid":"bad","accountName":"Account"}]}})");});
    const auto liveFile=root/"server-settings.ini";
    const auto live=SettingsStore::ReadHelpyAuthority(liveFile);
    const std::vector<HelpyGrants::Grant> batch{{"/Game/ItemA",300},{"/Game/ItemB",100}};
    assert(live.maximumItemCount==250);
    Rejects([&]{HelpyGrants::ValidateGrants(batch,live.maximumItemCount);});
    auto disk=SettingsDocument(persisted);
    disk["helpyAuthority"]["maximumItemCount"]=0;
    disk["advancedLogging"]=true;
    ConfigFiles::Write(liveFile,EncodeIniDocument(disk));
    const auto unlimited=SettingsStore::ReadHelpyAuthority(liveFile);
    assert(unlimited.maximumItemCount==0&&unlimited.allowClientItemGrants);
    HelpyGrants::ValidateGrants(batch,unlimited.maximumItemCount);
    const auto saved=SettingsStore::SaveHelpyPlayerAccess(liveFile,live,authorization);
    assert(saved.maximumItemCount==0&&saved.autoAuthorizeConnectingPlayers&&saved.authorizedPlayers.size()==1);
    assert(SettingsStore::Parse(liveFile,true).Settings.advancedLogging);
    Rejects([&]{SettingsStore::SaveHelpyPlayerAccess(liveFile,live,authorization);});
    ConfigFiles::Write(liveFile,"invalid settings");
    Rejects([&]{SettingsStore::ReadHelpyAuthority(liveFile);});
    disk["helpyAuthority"]["maximumItemCount"]=350;
    ConfigFiles::Write(liveFile,EncodeIniDocument(disk));
    const auto repaired=SettingsStore::ReadHelpyAuthority(liveFile);
    assert(repaired.maximumItemCount==350);
    Rejects([&]{HelpyGrants::ValidateGrants(batch,repaired.maximumItemCount);});
    auto invalid=identity;invalid.accountName="bad\nname";
    Rejects([&]{HelpyPlayerAuthorization::Remember(authorization.authorizedPlayers,invalid);});
    assert(DecodeSettings("{}").helpyAuthority.linkSettingsMenuPin);
    const auto toggles=DecodeSettings(DecodeIniDocument("[RuneSchema]\nadvancedLogging = 1\n[helpyAuthority]\nlinkSettingsMenuPin = 0\n").dump());
    assert(toggles.advancedLogging&&!toggles.helpyAuthority.linkSettingsMenuPin);
    Rejects([&]{DecodeSettings(DecodeIniDocument("[RuneSchema]\nadvancedLogging = 2\n").dump());});
    Rejects([&]{DecodeSettings(R"({"advancedLogging":1})");});
    assert(DecodeSettings("{}").helpyHotkey=="F2");
    assert(DecodeSettings(R"({"helpyHotkey":"f5"})").helpyHotkey=="F5");
    assert(DecodeSettings(R"({"helpyHotkey":"X"})").helpyHotkey=="X");
    assert(DecodeSettings(R"({"helpyHotkey":"ctrl+shift+f2"})").helpyHotkey=="Ctrl+Shift+F2");
    assert(DecodeSettings(R"({"helpyHotkey":"Alt+F4"})").helpyHotkey=="F2");
    assert(DecodeSettings(R"({"helpyHotkey":"not-a-key"})").helpyHotkey=="F2");
    auto shortcutSettings=DecodeSettings(R"({"helpyHotkey":"PageUp"})");
    assert(DecodeSettings(EncodeSettings(shortcutSettings)).helpyHotkey=="PageUp");
    Rejects([&]{DecodeSettings(R"({"helpyHotkey":99})");});
    auto mappingSettings=DecodeSettings(R"({"autoUpdateMappings":false})");
    assert(!mappingSettings.autoUpdateMappings);
    assert(!DecodeSettings(EncodeSettings(mappingSettings)).autoUpdateMappings);
    Rejects([&]{DecodeSettings(R"({"autoUpdateMappings":"yes"})");});
    assert(!DecodeSettings("{}").bpModLoader.patchScript);
    assert(!DecodeSettings("{}").bpModLoader.luaActorLoader);
    assert(DecodeSettings(R"({"bpModLoader":{"patchScript":true}})").bpModLoader.patchScript);
    assert(DecodeSettings(R"({"bpModLoader":{"luaActorLoader":true}})").bpModLoader.luaActorLoader);
    assert(!DecodeSettings("{}").persistence.characterCustomization);
    assert(!DecodeSettings("{}").persistence.allowCorruptCharacterEntry);
    assert(PSConfigSettings{}.quickLaunch.mode=="lessRestrictive"&&PSConfigSettings{}.quickLaunch.softLoading);
    assert(DecodeSettings("{}").quickLaunch.mode=="lessRestrictive"&&DecodeSettings("{}").quickLaunch.softLoading&&!DecodeSettings("{}").quickLaunch.enabled);
    const auto vanilla=DecodeSettings(R"({"quickLaunch":{"mode":"vanilla"}})");
    assert(vanilla.quickLaunch.mode=="vanilla"&&!vanilla.quickLaunch.softLoading&&!vanilla.persistence.allowCorruptCharacterEntry);
    assert(DecodeSettings("{}").persistence.quests);
    assert(!DecodeSettings("{}").defaultRecovery.enabled);
    assert(!DecodeSettings("{}").defaultRecovery.useExternalDefault);
    assert(DecodeSettings("{}").defaultRecovery.appearance);
    assert(!DecodeSettings("{}").defaultRecovery.quests);
    assert(!DecodeSettings("{}").defaultRecovery.items);
    assert(!DecodeSettings("{}").defaultRecovery.progress);
    auto recoverySettings=DecodeSettings(R"({"defaultRecovery":{"enabled":true,"useExternalDefault":true,"appearance":false,"quests":true,"items":true,"progress":true}})");
    assert(recoverySettings.defaultRecovery.enabled
        && recoverySettings.defaultRecovery.useExternalDefault
        && !recoverySettings.defaultRecovery.appearance
        && recoverySettings.defaultRecovery.quests
        && recoverySettings.defaultRecovery.items
        && recoverySettings.defaultRecovery.progress);
    auto persistenceSettings=DecodeSettings(R"({"persistence":{"characterCustomization":true,"allowCorruptCharacterEntry":true,"journal":true,"recipes":true,"quests":false}})");
    assert(persistenceSettings.persistence.characterCustomization
        && persistenceSettings.persistence.allowCorruptCharacterEntry
        && !persistenceSettings.persistence.quests);
    const auto encodedPersistence=EncodeSettings(persistenceSettings);
    const auto persistenceStart=encodedPersistence.find("\"persistence\"");
    const auto persistenceEnd=encodedPersistence.find('}',persistenceStart);
    assert(persistenceStart!=std::string::npos && persistenceEnd!=std::string::npos);
    const auto persistenceBlock=encodedPersistence.substr(persistenceStart,persistenceEnd-persistenceStart);
    assert(persistenceBlock.find("\"journal\"")==std::string::npos);
    assert(persistenceBlock.find("\"recipes\"")==std::string::npos);
    assert(persistenceBlock.find("\"allowCorruptCharacterEntry\"")!=std::string::npos);
    Rejects([&]{DecodeSettings(R"({"persistence":{"characterCustomization":"yes"}})");});
    assert(DecodeSettings("{}").authoringTools);
    assert(DecodeSettings("{}").loaders.dialogue);
    assert(DecodeSettings("{}").loaders.quests);
    assert(DecodeSettings("{}").loaders.events);
    assert(DecodeSettings("{}").loaders.lore);
    assert(!DecodeSettings(R"({"loaders":{"lore":false}})").loaders.lore);
    assert(!DecodeSettings(R"({"loaders":{"events":false}})").loaders.events);
    assert(!DecodeSettings(R"({"loaders":{"quests":false}})").loaders.quests);
    assert(!DecodeSettings(R"({"loaders":{"dialogue":false}})").loaders.dialogue);
    assert(!DecodeSettings("{}").npcDiagnostics.statusExport);
    assert(!DecodeSettings("{}").npcDiagnostics.interactionTraceExport);
    assert(!DecodeSettings("{}").diagnosticJobs.enabled);
    assert(!DecodeSettings("{}").diagnostics.persistenceLedger);
    assert(!DecodeSettings(R"({"advancedLogging":true})").diagnostics.performance);
    assert(DecodeSettings("{}").network.dedicatedNetSpeed==1000000);
    assert(DecodeSettings("{}").network.clientNetSpeed==1000000);
    assert(DecodeSettings("{}").garbageCollection.enabled);
    {
        const auto gcOff = DecodeSettings(DecodeIniDocument("[garbageCollection]\nenabled = false\n").dump());
        assert(!gcOff.garbageCollection.enabled);
        assert(!DecodeSettings(DecodeIniDocument(EncodeIniDocument(SettingsDocument(gcOff))).dump()).garbageCollection.enabled);
    }
    {
        using namespace PS::GarbageCollectionTuning;
        // 1. Fresh/unrelated Engine.ini gets the 4 universally safe GC flags and NEVER sets purge timer.
        const auto appended = MergeEngineIni("[Core.Log]\r\nLogStreaming=Warning\r\n");
        assert(appended.Changed && appended.AddedCount == 4);
        assert(appended.Contents.find("[/Script/Engine.GarbageCollectionSettings]\r\n") != std::string::npos);
        assert(appended.Contents.find("gc.AllowParallelGC=1\r\n") != std::string::npos);
        assert(appended.Contents.find("gc.CreateGCClusters=1\r\n") != std::string::npos);
        assert(appended.Contents.find("gc.ActorClusteringEnabled=1\r\n") != std::string::npos);
        assert(appended.Contents.find("gc.IncrementalBeginDestroyEnabled=1\r\n") != std::string::npos);
        assert(appended.Contents.find("TimeBetweenPurgingPendingKillObjects") == std::string::npos);
        // 2. Idempotent on second pass.
        assert(!MergeEngineIni(appended.Contents).Changed);
        // 3. Respects existing user values (including =0 overrides and custom purge interval) and inserts only missing keys.
        const std::string custom =
            "[Core.Log]\nLogStreaming=Warning\n\n"
            "[/Script/Engine.GarbageCollectionSettings]\n"
            "gc.TimeBetweenPurgingPendingKillObjects=300\n"
            "gc.ActorClusteringEnabled=0\n"
            ";gc.AllowParallelGC=0\n"
            "\n[/Script/Engine.Player]\nConfiguredInternetSpeed=1048576\n";
        const auto partial = MergeEngineIni(custom);
        assert(partial.Changed && partial.AddedCount == 3);
        assert(partial.Contents.find("gc.TimeBetweenPurgingPendingKillObjects=300\n") != std::string::npos);
        assert(partial.Contents.find("gc.ActorClusteringEnabled=0\n") != std::string::npos);
        assert(partial.Contents.find("gc.ActorClusteringEnabled=1") == std::string::npos);
        assert(partial.Contents.find("gc.AllowParallelGC=1\n") != std::string::npos);
        assert(partial.Contents.find("gc.CreateGCClusters=1\n") != std::string::npos);
        assert(partial.Contents.find("gc.IncrementalBeginDestroyEnabled=1\n") != std::string::npos);
        assert(partial.Contents.find("[/Script/Engine.Player]\nConfiguredInternetSpeed=1048576\n") != std::string::npos);
        assert(!MergeEngineIni(partial.Contents).Changed);
        // 4. Platform path resolution (Steam/Epic, Game Pass, Dedicated Server default & override, Unknown).
        const fs::path localApp(L"C:\\Users\\Test\\AppData\\Local");
        const auto steamDet = Storefront::DetectFrom(L"D:\\Steam\\steamapps\\common\\RSDragonwilds\\RSDragonwilds\\Binaries\\Win64\\RSDragonwilds-Win64-Shipping.exe", false);
        assert(ResolveEngineIniPath(steamDet, localApp) == localApp / L"RSDragonwilds" / L"Saved" / L"Config" / L"Windows" / L"Engine.ini");
        const auto gpDet = Storefront::DetectFrom(L"D:\\XboxGames\\RSDragonwilds\\Content\\RSDragonwilds\\Binaries\\WinGDK\\RSDragonwilds-WinGDK-Shipping.exe", true);
        assert(ResolveEngineIniPath(gpDet, localApp) == localApp / L"RSDragonwilds" / L"Saved" / L"Config" / L"WinGDK" / L"Engine.ini");
        const auto srvDet = Storefront::DetectFrom(L"Z:\\Server\\RSDragonwilds\\Binaries\\Win64\\RSDragonwildsServer-Win64-Shipping.exe", false);
        assert(ResolveEngineIniPath(srvDet, localApp) == fs::path(L"Z:\\Server\\RSDragonwilds\\Saved\\Config\\WindowsServer\\Engine.ini"));
        assert(ResolveEngineIniPath(srvDet, localApp, "CustomSaved") == fs::path(L"Z:\\Server\\RSDragonwilds\\CustomSaved\\Config\\WindowsServer\\Engine.ini"));
        assert(ResolveEngineIniPath(Storefront::Detection{}, localApp).empty());
        // 5. EnsureApplied skips missing directories, writes atomically when present, and is no-op on repeat.
        const auto missingRes = EnsureApplied(root / "no-such-dir" / "Engine.ini");
        assert(missingRes.Outcome == ApplyResult::Status::Skipped);
        const auto cfgDir = root / "gc-config";
        assert(fs::create_directory(cfgDir));
        const auto iniFile = cfgDir / "Engine.ini";
        ConfigFiles::Write(iniFile, "[Core.Log]\r\nLogStreaming=Warning\r\n");
        const auto firstApply = EnsureApplied(iniFile);
        assert(firstApply.Outcome == ApplyResult::Status::Updated && firstApply.AddedCount == 4);
        const auto secondApply = EnsureApplied(iniFile);
        assert(secondApply.Outcome == ApplyResult::Status::AlreadyConfigured);
        fs::remove(iniFile);
        fs::remove(cfgDir);
    }
    assert(DecodeSettings(R"({"network":{"dedicatedNetSpeed":0}})").network.clientNetSpeed==1000000);
    for(int rate:{0,300000,1000000}){
        const auto cfg=DecodeSettings(DecodeIniDocument("[network]\nclientNetSpeed = "+std::to_string(rate)+"\n").dump());
        assert(cfg.network.clientNetSpeed==rate && cfg.network.dedicatedNetSpeed==1000000);
        assert(DecodeSettings(DecodeIniDocument(EncodeIniDocument(SettingsDocument(cfg))).dump()).network.clientNetSpeed==rate);
    }
    for(int rate:{0,275000,1000000}){
        const auto cfg=DecodeSettings(DecodeIniDocument("[network]\ndedicatedNetSpeed = "+std::to_string(rate)+"\n").dump());
        assert(cfg.network.dedicatedNetSpeed==rate);
        assert(DecodeSettings(DecodeIniDocument(EncodeIniDocument(SettingsDocument(cfg))).dump()).network.dedicatedNetSpeed==rate);
    }
    assert(DecodeSettings("{}").playerControl.buildingPieceGraceSeconds==2.5);
    for(const auto delay:{0.,2.,2.5,3.,10.}){
        PSConfigSettings cfg{};
        cfg.diagnostics.performance=true;
        cfg.playerControl.buildingPieceGraceSeconds=delay;
        const auto back=DecodeSettings(DecodeIniDocument(EncodeIniDocument(SettingsDocument(cfg))).dump());
        assert(back.playerControl.buildingPieceGraceSeconds==delay && back.diagnostics.performance && !back.advancedLogging);
    }
    Rejects([]{DecodeSettings(R"({"playerControl":{"buildingPieceGraceSeconds":-1}})");});
    Rejects([]{DecodeSettings(R"({"playerControl":{"buildingPieceGraceSeconds":11}})");});
    assert(DecodeSettings("{}").diagnostics.largeRecipeWorkloadWarning);
    assert(DecodeSettings("{}").diagnostics.largeRecipeWarningThreshold == 50000);
    assert(!DecodeSettings(R"({"diagnostics":{"largeRecipeWorkloadWarning":false}})").diagnostics.largeRecipeWorkloadWarning);
    assert(DecodeSettings(R"({"diagnostics":{"largeRecipeWarningThreshold":75000}})").diagnostics.largeRecipeWarningThreshold == 75000);
    auto jobSettings=DecodeSettings(R"({"advancedRuntime":true,"diagnosticJobs":{"enabled":true}})");
    assert(jobSettings.advancedRuntime && jobSettings.diagnosticJobs.enabled);
    jobSettings.diagnostics.persistenceLedger=true;
    assert(DecodeSettings(EncodeSettings(jobSettings)).diagnosticJobs.enabled);
    assert(DecodeSettings(EncodeSettings(jobSettings)).diagnostics.persistenceLedger);
    jobSettings.diagnostics.largeRecipeWorkloadWarning=false;
    jobSettings.diagnostics.largeRecipeWarningThreshold=75000;
    assert(!DecodeSettings(EncodeSettings(jobSettings)).diagnostics.largeRecipeWorkloadWarning);
    assert(DecodeSettings(EncodeSettings(jobSettings)).diagnostics.largeRecipeWarningThreshold == 75000);
    assert(!DecodeSettings(R"({"advancedLogging":true})").npcDiagnostics.statusExport);
    auto diagnosticSettings=DecodeSettings(R"({"npcDiagnostics":{"statusExport":true,"interactionTraceExport":false}})");
    assert(diagnosticSettings.npcDiagnostics.statusExport && !diagnosticSettings.npcDiagnostics.interactionTraceExport);
    diagnosticSettings.npcDiagnostics.interactionTraceExport=true;
    assert(DecodeSettings(EncodeSettings(diagnosticSettings)).npcDiagnostics.interactionTraceExport);
    Rejects([&]{DecodeSettings(R"({"npcDiagnostics":{"statusExport":"yes"}})");});
    assert(DecodeSettings("{}").colorCodeLoaderAnnotations);
    assert(!DecodeSettings("{}").combatFallback.enabled);
    assert(DecodeSettings("{}").combatFallback.additionalWeapons);
    assert(DecodeSettings("{}").combatFallback.manifestMelee);
    assert(DecodeSettings("{}").combatFallback.rangedEquipment);
    assert(!DecodeSettings("{}").combatFallback.initialWorldMutation);
    auto combatSettings=DecodeSettings(R"({"combatFallback":{"additionalWeapons":false,"rangedEquipment":false,"initialWorldMutation":false}})");
    assert(!combatSettings.combatFallback.additionalWeapons);
    assert(combatSettings.combatFallback.manifestMelee);
    assert(!combatSettings.combatFallback.rangedEquipment);
    assert(!combatSettings.combatFallback.initialWorldMutation);
    assert(!DecodeSettings(EncodeSettings(combatSettings)).combatFallback.initialWorldMutation);
    assert(DecodeSettings(R"({"loaders":{"retired_feature":true,"assets":false}})").loaders.assets == false);
    ConfigFiles::Write(file, EncodeSettings(settings));
    assert(DecodeSettings(ConfigFiles::Read(file)).advancedLogging);
    settings.advancedLogging = false;
    settings.colorCodeLoaderAnnotations = true;
    ConfigFiles::Write(file, EncodeSettings(settings));
    assert(!DecodeSettings(ConfigFiles::Read(file)).advancedLogging);
    const std::string broken = "{\"advancedLogging\":true,\"loaders\":{\"assets\":false},\"plugins\": [";
    ConfigFiles::Write(file, broken);
    PSConfigSettings unchanged{};
    Rejects([&] { unchanged = DecodeSettings(ConfigFiles::Read(file)); });
    assert(!unchanged.advancedLogging && unchanged.loaders.assets);
    const auto backup = ConfigFiles::Backup(file);
    const auto secondBackup = ConfigFiles::Backup(file);
    assert(backup != secondBackup && ConfigFiles::Read(backup) == broken);
    ConfigFiles::Write(file, EncodeSettings(unchanged));
    assert(ConfigFiles::Read(backup) == broken);
    assert(DecodeSettings(ConfigFiles::Read(file)).loaders.assets);
    Rejects([&] { DecodeSettings(R"({"advancedLogging":"yes"})"); });
    Rejects([&] { DecodeSettings(""); });
    const auto blocked = root / "directory.json";
    fs::create_directory(blocked);
    Rejects([&] { ConfigFiles::Write(blocked, "{}"); });
    Rejects([&] { ConfigFiles::Backup(blocked); });
    assert(fs::is_directory(blocked));
#ifdef _WIN32
    // A non-sharing handle forces backup and replacement failures, independent of ACLs.
    const auto original = ConfigFiles::Read(file);
    HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(locked != INVALID_HANDLE_VALUE);
    Rejects([&] { ConfigFiles::Backup(file); });
    Rejects([&] { ConfigFiles::Write(file, "replacement"); });
    CloseHandle(locked);
    assert(ConfigFiles::Read(file) == original);
#endif
    for (const auto& entry : fs::directory_iterator(root)) {
        assert(entry.path().filename().string().find(".write-") == std::string::npos);
        fs::remove(entry.path());
    }
    fs::remove(root);
    std::cout << "Configuration round-trip, defaults, malformed input, backups, failed writes and staging cleanup passed.\n";
    return 0;
}
int main() {
    try{return RunConfigSettings();}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
