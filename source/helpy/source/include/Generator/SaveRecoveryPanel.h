#pragma once
#include "Generator/HelpyTextInput.h"
#include "SaveWorldBackups.h"
#include "RSSavesWorldStore.h"
#include "RSSavesWorldSettings.h"
#include "GamePassXavCodec.h"
#include "SaveCleanupAttribution.h"
#include "RestoreAttempts.h"
#include "Core/ProcessExitFuture.h"
#include "Core/HelpyEnvironment.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Generator/HelpyMenu.h"
#include "Generator/ToolRequest.h"
#include "Core/HelpyGameProcess.h"
#include "Runtime/PluginRuntimeServices.h"
#include "../../plugins/recoveryvault/RecoveryVaultStore.h"
#include <shellapi.h>
#include <set>

namespace PS::SaveRecoveryPanel {
using HelpyGameProcess::GameStopped;
namespace fs=std::filesystem;using Json=nlohmann::json;
struct Row {SaveBackups::Entry Backup;bool World=false;std::string Slot;fs::path Target;std::string RequestState;bool ModeLoaded=false;std::uint32_t SurvivalDifficulty=0,HardcoreState=0;};
struct KeptBuildingGroup {std::string Mod,Name,PersistenceId;std::size_t Count=0;};
struct Data {std::vector<Row> Rows;std::vector<RSSavesWorldStore::WorldSummary> PortableWorlds;std::map<std::string,fs::path> SteamWorldFiles,ActiveWorldFiles;std::map<std::string,RSSavesWorldSettings::WorldConfig> WorldConfigs;std::map<std::string,std::vector<KeptBuildingGroup>> KeptWorldGroups;std::vector<SaveCleanupAttribution::CleanupReceiptEvent> CleanupHistory;bool Stopped=false,Automatic=false,WorldRecovery=false,CleanupOnly=false;std::string Runtime,Status;};
inline std::set<std::string> CleanupSelection;
inline std::string CleanupEventKey;
inline RestoreAttempts::Counts CleanupAttempts;
inline Data Current;inline ProcessExitFuture<Data> Work;inline bool Initialized=false,Confirm=false;
inline int Section=0; // 0=Portable Worlds, 1=Character Snapshots, 2=World Snapshots, 3=Cleanup Log, 4=Backup Settings
inline std::chrono::steady_clock::time_point NextStopCheck{};
inline std::string Platform,Selected,SelectedPortable,Status,CleanupConfirmKey;inline std::function<void()> OnCleanupPurged;inline char Query[257]{},PortableQuery[257]{},PortableTargetSlot[181]{},CleanupQuery[257]{};inline int NarrowSection=0,PortableBackupIndex=0,PortableDetailTab=0,SelectedCleanupIdx=0;
inline std::string WorldEditSlot,WorldEditError;inline fs::path WorldEditPath;inline RSSavesWorldSettings::WorldConfig WorldEditDraft{};inline char WorldNameDraft[129]{},WorldSettingsFilter[129]{};inline bool WorldEditDirty=false,WorldEditAutoCustom=true;
inline bool CopyWorldModalOpen=false,DeleteWorldModalOpen=false,CopyWriteToSteam=true,CopyQueueGamePass=false;
inline int CopyWorldTypeChoice=0; // 0=Keep current, 1=Standard, 2=Hard, 3=Creative, 4=Custom, 5=Hardcore
inline std::string CopySourceSlot,PendingSelectPortable;
inline char CopyWorldName[129]{},CopyWorldSlot[181]{};
#if defined(HELPY_PREVIEW)
inline fs::path PreviewRoot;
#endif
inline fs::path Root(){
#if defined(HELPY_PREVIEW)
    if(!PreviewRoot.empty())return PreviewRoot;
#endif
    return RuneSchemaData::Directory();
}
inline std::string DefaultPlatform(){if(!ServerPaths::Runtime().empty())return "server";using K=HelpyEnvironment::Kind;switch(HelpyEnvironment::Current){case K::Steam:return "steam";case K::Epic:return "epic";case K::GamePass:return "gamepass";case K::Dedicated:return "server";default:return {};}}
inline fs::path WorldRoot(const std::string& runtime){
    if(runtime=="server"){
        if(ServerPaths::Runtime().empty())throw std::runtime_error("Open the dedicated server's own Helpy to recover its worlds");
        return RuneSchemaData::GameSavedDirectory()/"SaveGames";
    }
    if(!ServerPaths::Runtime().empty())throw std::runtime_error("Client save folders are unavailable in a dedicated-server profile");
    return RuneSchemaData::GameSavedDirectory()/"SaveGames";
}
inline std::string State(const fs::path& directory,const std::string& guid,const std::string& hash){
    const auto pending=SaveBackups::Pending(directory,guid);CacheBundleIO::Safe(pending);
    if(fs::exists(pending))return "Queued for next entry";
    if(fs::exists(fs::path(pending.wstring()+L".processing")))return "Needs review; not retried";
    const auto receipt=fs::path(pending.wstring()+L".processing.loaded");
    if(fs::exists(receipt))try{const auto saved=Json::parse(CacheBundleIO::Read(receipt,4096));if(saved.value("SHA256",std::string{})==hash)return "This snapshot was loaded at an entry; native saving remains game-owned";}catch(...){}
    return {};
}
inline Data Scan(const fs::path& root,const std::string& runtime){
    Data data;data.Runtime=runtime;data.Stopped=HelpyGameProcess::GameStopped();const auto characters=SaveBackups::Directory(root,runtime),worlds=WorldBackups::Directory(root,runtime);
    data.Automatic=SaveBackups::Automatic(characters);
    data.WorldRecovery=WorldBackups::Enabled(worlds);
    std::map<std::string,fs::path> targets;std::set<std::string> duplicates;
    if(runtime=="steam"||runtime=="epic"){
        const auto saves=RuneSchemaData::GameSavedDirectory()/"SaveCharacters";CacheBundleIO::Safe(saves);size_t files=0,bytes=0;
        if(fs::is_directory(saves))for(const auto& file:fs::directory_iterator(saves)){if(++files>256)throw std::runtime_error("Character directory exceeds the recovery scan limit");if(file.path().extension()!=L".json"||!file.is_regular_file())continue;
            const auto size=file.file_size();if(size>SaveBackups::MaximumBytes||bytes+size>64*1024*1024)continue;bytes+=size;
            try{const auto guid=SaveBackups::Identity(SaveBackups::Decode(CacheBundleIO::Read(file.path(),SaveBackups::MaximumBytes)));if(guid.empty())continue;if(!targets.emplace(guid,file.path()).second)duplicates.insert(guid);}catch(...){}
        }
    }
    for(auto backup:SaveBackups::List(characters)){Row row;row.Backup=std::move(backup);if(targets.contains(row.Backup.Guid)&&!duplicates.contains(row.Backup.Guid))row.Target=targets.at(row.Backup.Guid);row.RequestState=State(characters,row.Backup.Guid,row.Backup.Hash);data.Rows.push_back(std::move(row));}
    if(data.WorldRecovery)for(auto backup:WorldBackups::List(worlds)){Row row;row.World=true;row.Slot=backup.Slot;row.Backup=static_cast<SaveBackups::Entry&>(backup);
        if(runtime!="gamepass")try{const auto target=WorldRoot(runtime)/(fs::u8path(row.Slot).wstring()+L".sav");CacheBundleIO::Safe(target);if(fs::is_regular_file(target))row.Target=target;}catch(...){}
        row.RequestState=State(worlds,row.Backup.Guid,row.Backup.Hash);data.Rows.push_back(std::move(row));
    }
    std::stable_sort(data.Rows.begin(),data.Rows.end(),[](const auto& a,const auto& b){return a.Backup.CreatedUtc>b.Backup.CreatedUtc;});
    try{
        const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
        if(!worldsRoot.empty()){
            // Auto-mirror any unmirrored or newer Game Pass .xav world containers from SystemAppData\wgs (read-only).
            try{
                if(runtime!="server")for(const auto& c:GamePassXavCodec::ListWgsContainers()){
                    if(!c.IsWorldXav||!RSSavesWorldStore::ValidSlot(c.DecodedSlot))continue;
                    std::error_code ec1,ec2;
                    const fs::path mirrorSav=worldsRoot/(RSSavesWorldStore::Utf8ToWide(c.DecodedSlot)+L".sav");
                    if(fs::is_regular_file(mirrorSav,ec1)&&!ec1){
                        const auto mt=fs::last_write_time(mirrorSav,ec1);
                        const auto wt=fs::last_write_time(c.BlobPath,ec2);
                        if(!ec1&&!ec2&&mt>=wt)continue;
                    }
                    const auto rawBlob=GamePassXavCodec::ReadWgsBlobShared(c.BlobPath);
                    const std::string spud=(rawBlob.size()>=8&&std::memcmp(rawBlob.data(),"SAVE",4)==0)
                        ?rawBlob:GamePassXavCodec::DecompressXavToSpud(rawBlob);
                    (void)RSSavesWorldStore::MirrorWorld(worldsRoot,c.DecodedSlot,spud,"Game Pass WGS");
                }
            }catch(...){}
            data.PortableWorlds=RSSavesWorldStore::ListWorlds(worldsRoot);
        }
    }catch(...){}
    // Also discover local Steam/Epic SaveGames/*.sav worlds so players can inspect mode badges & edit world settings even before mirroring.
    try{
        const auto saveGames=RuneSchemaData::GameSavedDirectory()/"SaveGames";
        CacheBundleIO::Safe(saveGames);
        if(fs::is_directory(saveGames)){
            size_t count=0;
            for(const auto& entry:fs::directory_iterator(saveGames)){
                if(++count>256)break;
                if(!entry.is_regular_file()||entry.path().extension()!=L".sav")continue;
                const auto slot=RSSavesWorldStore::WideToUtf8(entry.path().stem().wstring());
                if(!RSSavesWorldStore::ValidSlot(slot)||slot.starts_with("JBBM_"))continue;
                data.SteamWorldFiles[slot]=entry.path();
                auto it=std::find_if(data.PortableWorlds.begin(),data.PortableWorlds.end(),[&](const auto& w){return w.Slot==slot;});
                if(it!=data.PortableWorlds.end()){
                    std::error_code ec1,ec2;
                    const bool steamNewer=!fs::is_regular_file(it->MirrorFile,ec1)
                        ||(fs::last_write_time(entry.path(),ec1)>fs::last_write_time(it->MirrorFile,ec2)&&!ec1&&!ec2);
                    if(!it->StatsLoaded||steamNewer){
                        const auto bytes=RSSavesWorldStore::ReadBinary(entry.path());
                        RSSavesWorldStore::InspectSpudStatsFromBytes(bytes,*it);
                        try{data.WorldConfigs[slot]=RSSavesWorldSettings::ReadWorldSettingsFromBytes(bytes);}catch(...){}
                    }
                }else{
                    RSSavesWorldStore::WorldSummary local;
                    local.Slot=slot;
                    local.MirrorFile=entry.path();
                    std::error_code szEc;
                    local.Bytes=entry.file_size(szEc);
                    local.LastReason="Local Steam save";
                    const auto bytes=RSSavesWorldStore::ReadBinary(entry.path());
                    RSSavesWorldStore::InspectSpudStatsFromBytes(bytes,local);
                    try{data.WorldConfigs[slot]=RSSavesWorldSettings::ReadWorldSettingsFromBytes(bytes);}catch(...){}
                    if(local.StatsLoaded)data.PortableWorlds.push_back(std::move(local));
                }
            }
        }
    }catch(...){}
    for(const auto& pw:data.PortableWorlds){
        fs::path active=pw.MirrorFile;
        const auto sit=data.SteamWorldFiles.find(pw.Slot);
        if(sit!=data.SteamWorldFiles.end()){
            std::error_code ec1,ec2;
            if(fs::is_regular_file(sit->second,ec1)&&(runtime!="gamepass"||pw.MirrorFile==sit->second||!fs::is_regular_file(pw.MirrorFile,ec2)))
                active=sit->second;
        }
        data.ActiveWorldFiles[pw.Slot]=active;
        if(!data.WorldConfigs.contains(pw.Slot)){
            try{data.WorldConfigs[pw.Slot]=RSSavesWorldSettings::ReadWorldSettings(active);}catch(...){}
        }
    }
    for(auto& row:data.Rows){
        if(!row.World)continue;
        for(const auto& pw:data.PortableWorlds){
            if(pw.StatsLoaded&&(pw.Slot==row.Slot||(!pw.WorldGuid.empty()&&pw.WorldGuid==row.Backup.Guid))){
                row.ModeLoaded=true;row.SurvivalDifficulty=pw.SurvivalDifficulty;row.HardcoreState=pw.HardcoreState;break;
            }
        }
        if(!row.ModeLoaded&&!row.Target.empty()){
            RSSavesWorldStore::WorldSummary tmp;
            RSSavesWorldStore::InspectSpudStats(row.Target,tmp);
            if(tmp.StatsLoaded){row.ModeLoaded=true;row.SurvivalDifficulty=tmp.SurvivalDifficulty;row.HardcoreState=tmp.HardcoreState;}
        }
    }
    try{
        const auto modsDir=HostServices::ModDirectory()/"mods";
        if(fs::is_directory(modsDir))SaveCleanupAttribution::ScanModsDirectory(modsDir);
    }catch(...){}
    const auto attrCatalog=SaveCleanupAttribution::LoadCatalog();
    data.CleanupHistory=SaveCleanupAttribution::LoadCleanupHistory();
    try{
        const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
        if(!worldsRoot.empty()){
            for(const auto& pw:data.PortableWorlds){
                if(!pw.KeptBuildings)continue;
                const auto keptPieces=RSSavesWorldStore::ReadKeptBuildings(worldsRoot,pw.Slot);
                std::map<std::string,std::size_t> countsByPid;
                std::vector<std::string> order;
                for(const auto& p:keptPieces){if(countsByPid[p.PersistenceId]++==0)order.push_back(p.PersistenceId);}
                auto& groups=data.KeptWorldGroups[pw.Slot];
                for(const auto& pid:order){
                    const auto resolved=SaveCleanupAttribution::ResolveId(pid,attrCatalog);
                    groups.push_back({resolved.Resolved?resolved.Mod:std::string(SaveCleanupAttribution::UnknownModLabel),resolved.Name,pid,countsByPid[pid]});
                }
            }
        }
    }catch(...){}
    data.Status="Found "+std::to_string(data.Rows.size())+" save snapshots and "+std::to_string(data.PortableWorlds.size())+" world(s).";return data;
}
inline bool Busy(){return Work.valid();}
template<class F> inline void Start(F action){if(Busy())return;Work=std::async(std::launch::async,std::move(action));}
inline void Refresh(){if(Platform.empty())return;const auto root=Root();const auto runtime=Platform;Initialized=true;Confirm=false;Status="Reading backup metadata...";Start([root,runtime]{return Scan(root,runtime);});}
inline void Poll(){
    if(!Work.valid()||Work.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
    try{
        auto result=Work.get();
        CleanupConfirmKey.clear();CleanupEventKey.clear();
        if(result.CleanupOnly){
            Current.CleanupHistory=std::move(result.CleanupHistory);
            if(SelectedCleanupIdx>=static_cast<int>(Current.CleanupHistory.size()))SelectedCleanupIdx=0;
            Status=std::move(result.Status);
            try{if(OnCleanupPurged)OnCleanupPurged();}
            catch(...){Status+=" Refresh the vault to see the changes.";}
            return;
        }
        Current=std::move(result);Status=Current.Status;WorldEditSlot.clear();
        if(!PendingSelectPortable.empty()){
            for(const auto& w:Current.PortableWorlds)if(w.Slot==PendingSelectPortable){SelectedPortable=PendingSelectPortable;break;}
            PendingSelectPortable.clear();
        }
    }catch(const std::exception& error){Status=error.what();PendingSelectPortable.clear();}
    catch(...){Status="Save operation failed. Refresh and retry.";PendingSelectPortable.clear();}
}
inline std::string Key(const Row& row){return std::string(row.World?"world/":"character/")+row.Backup.Guid+"/"+row.Backup.Hash;}
inline const Row* Chosen(){for(const auto& row:Current.Rows)if(Key(row)==Selected)return &row;return nullptr;}
inline std::string Reasons(const SaveBackups::Entry& entry){std::string text;if(entry.Reasons.is_array())for(const auto& value:entry.Reasons)if(value.is_string()){if(!text.empty())text+=", ";text+=value.get<std::string>();}return text.empty()?"Legacy backup; reason not recorded":text;}
inline void Information(const Row& row){
    const auto& b=row.Backup;HelpyImGuiTheme::DetailsTextUnformatted(b.Name.c_str());
    HelpyImGuiTheme::DetailsText("%s · %s",row.World?"World":"Character",Current.Runtime.c_str());
    HelpyImGuiTheme::DetailsText("Snapshot: %s",b.CreatedUtc.empty()?"Unknown (older backup)":b.CreatedUtc.c_str());
    HelpyImGuiTheme::DetailsText("Last played: %s",b.LastPlayedUtc.empty()?"Unknown (not recorded)":b.LastPlayedUtc.c_str());
    HelpyImGuiTheme::DetailsText("Reason: %s",Reasons(b).c_str());
    HelpyImGuiTheme::DetailsText("%s: %s",row.World?"World slot":"Character GUID",row.World?row.Slot.c_str():b.Guid.c_str());
    if(!row.RequestState.empty())HelpyImGuiTheme::DetailsText("%s",row.RequestState.c_str());
    ImGui::Separator();HelpyImGuiTheme::DetailsTextUnformatted("Mods active when this snapshot was recorded");
    if(!b.Mods.is_array())HelpyImGuiTheme::DetailsTextDisabled("No reliable mod record is available for this snapshot.");
    else if(b.Mods.empty())HelpyImGuiTheme::DetailsTextDisabled("No RuneSchema mods were recorded.");
    else for(const auto& mod:b.Mods)if(mod.is_object()){
        const auto field=[&](const char* key,const std::string& fallback){const auto it=mod.find(key);return it!=mod.end()&&it->is_string()?it->get<std::string>().substr(0,1024):fallback;};
        const auto name=field("Name",field("Id","Unknown mod")),version=field("Version",{});
        HelpyImGuiTheme::DetailsText("%s%s%s",name.c_str(),version.empty()?"":" · ",version.c_str());
    }
    HelpyImGuiTheme::DetailsTextDisabled("Mod files are not backed up. Reacquire and enable the required mods before loading the restored save.");
}
inline void Restore(const Row& row){const auto root=Root();const auto runtime=Platform;Start([root,runtime,row]{
    if(row.World){const auto directory=WorldBackups::Directory(root,runtime);WorldBackups::Entry entry;static_cast<SaveBackups::Entry&>(entry)=row.Backup;entry.Slot=row.Slot;
        if(runtime=="gamepass")WorldBackups::QueueRestore(directory,entry,GameStopped);
        else{if(row.Target.empty())throw std::runtime_error("The matching current world file was not found; no target is guessed");const auto current=CacheBundleIO::Read(row.Target,WorldBackups::MaximumWorldBytes);WorldBackups::RestoreFile(directory,entry,WorldRoot(runtime),CacheBundleIO::Hash(current),GameStopped);}
    }else{
        const auto directory=SaveBackups::Directory(root,runtime);
        if(runtime=="server")throw std::runtime_error("Restore a player's character from that player's own Helpy installation");
        if(runtime=="gamepass")SaveBackups::QueueRestore(directory,row.Backup,GameStopped);
        else{if(row.Target.empty())throw std::runtime_error("A unique matching native character was not found; no target is guessed");const auto current=CacheBundleIO::Read(row.Target,SaveBackups::MaximumBytes);SaveBackups::RestoreFile(directory,row.Backup,row.Target.parent_path(),row.Target,CacheBundleIO::Hash(current),GameStopped);}
    }
    auto result=Scan(root,runtime);result.Status=runtime=="gamepass"?"Restore queued for this exact character/world's next native entry. The previous payload will be backed up first.":"Save restored and verified. The previous file was backed up before replacement.";return result;
});}
inline const RSSavesWorldStore::WorldSummary* ChosenPortable(){
    for(const auto& w:Current.PortableWorlds)if(w.Slot==SelectedPortable)return &w;
    return nullptr;
}
inline std::string FormatMapName(const std::string& mapName){
    if(mapName.empty())return "Unknown map";
    if(mapName=="L_World")return "Ashenfall (L_World)";
    return mapName;
}
inline std::array<ImTextureRef,4> ModeIcons{}; // 0=Standard, 1=Creative, 2=Custom, 3=Hardcore
// Matches Dragonwilds' official USMAP enums:
// EWorldHardcoreState: 0=UNINITIALISED, 1=Inactive, 2=Active, 3=Failed, 4=Succeeded
// ESurvivalDifficulty: 0=Normal (Standard), 1=Hard, 2=Creative, 3=Custom
inline int WorldModeIndex(std::uint32_t diff,std::uint32_t hardcore){
    if(hardcore>=2)return 3; // Hardcore
    if(diff==2)return 1;     // Creative
    if(diff==3)return 2;     // Custom
    return 0;                // Standard (Normal / Hard)
}
inline const char* FormatDifficulty(std::uint32_t diff,std::uint32_t hardcore){
    if(hardcore==2)return "Hardcore";
    if(hardcore==3)return "Hardcore (Failed)";
    if(hardcore==4)return "Hardcore (Succeeded)";
    if(hardcore>4)return "Hardcore";
    switch(diff){
    case 0:return "Standard";
    case 1:return "Standard (Hard)";
    case 2:return "Creative";
    case 3:return "Custom";
    default:return "Custom";
    }
}
inline ImVec4 WorldModeColor(int modeIndex,const HelpyImGuiTheme::Theme& theme){
    switch(modeIndex){
    case 1:return theme.info;    // Creative
    case 2:return theme.warning; // Custom
    case 3:return theme.error;   // Hardcore
    default:return theme.accent; // Standard
    }
}
inline void DrawWorldModeIcon(ImDrawList* draw,int modeIndex,ImVec2 pos,float size,const HelpyImGuiTheme::Theme& theme){
    const int idx=std::clamp(modeIndex,0,3);
    const auto tint=ImGui::GetColorU32(WorldModeColor(idx,theme));
    const ImVec2 end{pos.x+size,pos.y+size};
    if(ModeIcons[static_cast<std::size_t>(idx)].GetTexID()){
        draw->AddImage(ModeIcons[static_cast<std::size_t>(idx)],pos,end,{0,0},{1,1},tint);
    }else{
        const ImVec2 c{pos.x+size*.5f,pos.y+size*.5f};
        draw->AddCircle(c,size*.42f,tint,0,1.5f);
    }
}
inline fs::path ActiveWorldSavPath(const RSSavesWorldStore::WorldSummary& w){
    if(const auto it=Current.ActiveWorldFiles.find(w.Slot);it!=Current.ActiveWorldFiles.end()&&!it->second.empty())
        return it->second;
    const auto it=Current.SteamWorldFiles.find(w.Slot);
    if(it!=Current.SteamWorldFiles.end()){
        std::error_code ec;
        if(fs::is_regular_file(it->second,ec)){
            if(Platform!="gamepass"||w.MirrorFile==it->second)return it->second;
            std::error_code ec2;
            if(!fs::is_regular_file(w.MirrorFile,ec2))return it->second;
        }
    }
    return w.MirrorFile;
}
inline void LoadWorldEditDraft(const RSSavesWorldStore::WorldSummary& w,bool forceReloadDisk=false){
    WorldEditSlot=w.Slot;
    WorldEditPath=ActiveWorldSavPath(w);
    WorldEditDirty=false;
    WorldEditError.clear();
    WorldEditDraft={};
    const auto cached=Current.WorldConfigs.find(w.Slot);
    if(!forceReloadDisk&&cached!=Current.WorldConfigs.end()&&cached->second.Loaded){
        WorldEditDraft=cached->second;
    }else{
        try{
            WorldEditDraft=RSSavesWorldSettings::ReadWorldSettings(WorldEditPath);
            Current.WorldConfigs[w.Slot]=WorldEditDraft;
        }catch(const std::exception& err){
            WorldEditError=err.what();
        }
    }
    if(WorldEditDraft.WorldName.empty())WorldEditDraft.WorldName=w.WorldName.empty()?w.Slot:w.WorldName;
    std::snprintf(WorldNameDraft,sizeof(WorldNameDraft),"%s",WorldEditDraft.WorldName.c_str());
}
inline bool WorldSlotExists(const std::string& slot){
    if(Current.SteamWorldFiles.contains(slot))return true;
    for(const auto& w:Current.PortableWorlds)if(w.Slot==slot)return true;
    return false;
}
inline void OpenCopyWorldModal(const RSSavesWorldStore::WorldSummary& w){
    const std::string display=w.WorldName.empty()?w.Slot:w.WorldName;
    CopySourceSlot=w.Slot;
    std::string suggestedName=display+" Copy";
    if(suggestedName.size()>124)suggestedName=suggestedName.substr(0,124);
    std::string baseSlot=RSSavesWorldStore::SanitizeSlot(w.Slot+"_Copy");
    std::string candidate=baseSlot;
    for(int n=2;n<=99&&WorldSlotExists(candidate);++n){
        candidate=RSSavesWorldStore::SanitizeSlot(baseSlot+std::to_string(n));
    }
    std::snprintf(CopyWorldName,sizeof(CopyWorldName),"%s",suggestedName.c_str());
    std::snprintf(CopyWorldSlot,sizeof(CopyWorldSlot),"%s",candidate.c_str());
    CopyWorldTypeChoice=0;
    CopyWriteToSteam=(Platform!="gamepass");
    CopyQueueGamePass=(Platform=="gamepass");
    CopyWorldModalOpen=true;
}
inline void RenderWorldModeSelector(RSSavesWorldSettings::WorldConfig& draft,bool& dirty,const char* idPrefix){
    const auto& theme=HelpyImGuiTheme::Current;
    struct ModeOpt{const char* Label;int IconIdx;std::uint32_t Diff;std::uint32_t Hardcore;};
    static constexpr std::array<ModeOpt,5> modeOpts{{
        {"Standard",0,0,1},
        {"Hard",0,1,1},
        {"Creative",1,2,1},
        {"Custom",2,3,1},
        {"Hardcore",3,0,2},
    }};
    ImGui::PushID(idPrefix);
    for(std::size_t i=0;i<modeOpts.size();++i){
        const auto& opt=modeOpts[i];
        const bool active=(opt.Hardcore>=2)
            ?(draft.HardcoreState>=2)
            :(draft.HardcoreState<2&&draft.SurvivalDifficulty==opt.Diff);
        if(i>0){
            const float nextW=ImGui::CalcTextSize(opt.Label).x+theme.X(38.f);
            if(ImGui::GetContentRegionAvail().x>=nextW)ImGui::SameLine();
        }
        const auto col=WorldModeColor(opt.IconIdx,theme);
        if(active){
            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(col.x,col.y,col.z,0.28f));
            ImGui::PushStyleColor(ImGuiCol_Border,col);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,1.5f);
        }
        ImGui::PushID(static_cast<int>(i));
        const ImVec2 btnPos=ImGui::GetCursorScreenPos();
        const std::string btnText=std::string("     ")+opt.Label;
        if(HelpyImGuiTheme::SoftButton(btnText.c_str())){
            if(opt.Hardcore>=2){
                draft.HardcoreState=2;
            }else{
                draft.HardcoreState=1;
                draft.SurvivalDifficulty=opt.Diff;
            }
            dirty=true;
        }
        const float btnH=ImGui::GetItemRectSize().y;
        const float ic=theme.Y(15.f);
        DrawWorldModeIcon(ImGui::GetWindowDrawList(),opt.IconIdx,{btnPos.x+theme.X(7.f),btnPos.y+(btnH-ic)*.5f},ic,theme);
        ImGui::PopID();
        if(active){
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(2);
        }
    }
    if(draft.HardcoreState==3||draft.HardcoreState==4){
        ImGui::TextDisabled("Current Hardcore status: %s",FormatDifficulty(draft.SurvivalDifficulty,draft.HardcoreState));
        ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton("Restore Active Hardcore")){
            draft.HardcoreState=2;
            dirty=true;
        }
    }
    ImGui::PopID();
}
inline void RenderWorldSettingsEditor(const RSSavesWorldStore::WorldSummary& w){
    const auto& theme=HelpyImGuiTheme::Current;
    if(WorldEditSlot!=w.Slot)LoadWorldEditDraft(w);

    const bool hasSteam=Current.SteamWorldFiles.contains(w.Slot);
    const bool editingSteam=hasSteam&&WorldEditPath==Current.SteamWorldFiles.at(w.Slot);
    ImGui::TextDisabled("Target file: %s%s",
        editingSteam?("Steam SaveGames/"+w.Slot+".sav").c_str():("RSSaves mirror ("+w.Slot+".sav)").c_str(),
        editingSteam?" (also updates RSSaves mirror & rolling backup)":" (rolling backup created before write)");
    if(!WorldEditError.empty()){
        ImGui::PushStyleColor(ImGuiCol_Text,theme.error);
        ImGui::TextWrapped("Could not read world configuration: %s",WorldEditError.c_str());
        ImGui::PopStyleColor();
        if(HelpyImGuiTheme::SoftButton("Reload world configuration"))LoadWorldEditDraft(w,true);
        return;
    }
    if(!Current.Stopped){
        ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
        ImGui::TextWrapped("Dragonwilds is running. Close the game before saving world settings.");
        ImGui::PopStyleColor();
    }

    const float footerH=ImGui::GetFrameHeightWithSpacing()*1.35f+ImGui::GetStyle().ItemSpacing.y*2.f;
    if(HelpyImGuiTheme::BeginPanel("##world-settings-scroll",{0,std::max(1.f,ImGui::GetContentRegionAvail().y-footerH)},false,0,true)){
        ImGui::TextDisabled("World Name");
        ImGui::SetNextItemWidth(-1);
        if(HelpyTextInput::InputText("##world-edit-name",WorldNameDraft,sizeof(WorldNameDraft))){
            WorldEditDraft.WorldName=WorldNameDraft;
            WorldEditDirty=true;
        }

        ImGui::Spacing();
        ImGui::TextDisabled("World Type / Mode");
        RenderWorldModeSelector(WorldEditDraft,WorldEditDirty,"settings-mode");

        ImGui::Spacing();
        if(HelpyImGuiTheme::Toggle("Friendly Fire (PvP)",&WorldEditDraft.FriendlyFire)){
            if(WorldEditDraft.CustomSettings.contains("Difficulty.Environment.FriendlyFire"))
                WorldEditDraft.CustomSettings["Difficulty.Environment.FriendlyFire"]=WorldEditDraft.FriendlyFire?1.f:0.f;
            WorldEditDirty=true;
        }
        HelpyImGuiTheme::Toggle("Auto-switch to Custom mode when editing rules",&WorldEditAutoCustom);

        const size_t overrideCount=WorldEditDraft.CustomSettings.size();
        ImGui::TextDisabled("World rules: %zu custom override(s)%s",
            overrideCount,
            (overrideCount>0&&WorldEditDraft.SurvivalDifficulty!=3&&WorldEditDraft.HardcoreState<2)
                ?" (switch mode to Custom for Dragonwilds to apply overrides)":"");
        if(overrideCount>0){
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Reset all overrides")){
                WorldEditDraft.CustomSettings.clear();
                WorldEditDirty=true;
            }
        }

        ImGui::SetNextItemWidth(-1);
        HelpyTextInput::InputTextWithHint("##world-settings-filter","Filter 66 world rules (health, xp, building, boss, thirst, raids...)...",WorldSettingsFilter,sizeof(WorldSettingsFilter));

        const std::string filterLower=LiveLog::Lower(WorldSettingsFilter);
        static constexpr std::array<const char*,6> categories{"Environment","Player","Survival Core","Building & Crafting","AI & Global","AI Factions"};
        for(std::size_t ci=0;ci<categories.size();++ci){
            const char* cat=categories[ci];
            size_t matchCount=0,catOverrides=0;
            for(const auto& def:RSSavesWorldSettings::OfficialSettings){
                if(std::strcmp(def.Category,cat)!=0)continue;
                if(std::strcmp(def.Tag,"Difficulty.Environment.FriendlyFire")==0)continue;
                if(!filterLower.empty()){
                    const std::string hay=std::string(def.Name)+" "+def.Tag+" "+def.Category;
                    if(LiveLog::Lower(hay).find(filterLower)==std::string::npos)continue;
                }
                ++matchCount;
                if(WorldEditDraft.CustomSettings.contains(def.Tag))++catOverrides;
            }
            if(matchCount==0)continue;

            char hdr[128]{};
            if(catOverrides>0)std::snprintf(hdr,sizeof(hdr),"%s (%zu customized)###wcat_%zu",cat,catOverrides,ci);
            else std::snprintf(hdr,sizeof(hdr),"%s###wcat_%zu",cat,ci);
            const ImGuiTreeNodeFlags flags=(!filterLower.empty()||ci<4||catOverrides>0)?ImGuiTreeNodeFlags_DefaultOpen:0;
            if(!ImGui::CollapsingHeader(hdr,flags))continue;

            for(const auto& def:RSSavesWorldSettings::OfficialSettings){
                if(std::strcmp(def.Category,cat)!=0)continue;
                if(std::strcmp(def.Tag,"Difficulty.Environment.FriendlyFire")==0)continue;
                if(!filterLower.empty()){
                    const std::string hay=std::string(def.Name)+" "+def.Tag+" "+def.Category;
                    if(LiveLog::Lower(hay).find(filterLower)==std::string::npos)continue;
                }

                const float presetVal=RSSavesWorldSettings::PresetDefaultFor(def,WorldEditDraft.SurvivalDifficulty);
                const auto it=WorldEditDraft.CustomSettings.find(def.Tag);
                const bool isCustom=(it!=WorldEditDraft.CustomSettings.end());
                float val=isCustom?it->second:presetVal;

                ImGui::PushID(def.Tag);
                auto markEdited=[&](float nextVal){
                    WorldEditDraft.CustomSettings[def.Tag]=nextVal;
                    if(WorldEditAutoCustom&&WorldEditDraft.HardcoreState<2&&WorldEditDraft.SurvivalDifficulty!=3)
                        WorldEditDraft.SurvivalDifficulty=3;
                    WorldEditDirty=true;
                };

                if(def.IsBool){
                    bool bVal=(val>=0.5f);
                    if(isCustom)ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                    const bool changed=HelpyImGuiTheme::Toggle(def.Name,&bVal);
                    if(isCustom)ImGui::PopStyleColor();
                    if(changed)markEdited(bVal?1.f:0.f);
                    if(isCustom){
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Reset")){
                            WorldEditDraft.CustomSettings.erase(def.Tag);
                            WorldEditDirty=true;
                        }
                    }
                }else{
                    if(isCustom)ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                    ImGui::TextUnformatted(def.Name);
                    if(isCustom)ImGui::PopStyleColor();
                    if(isCustom){
                        ImGui::SameLine();
                        ImGui::TextDisabled("(default %.2f%s)",presetVal,def.Postfix);
                    }
                    const float resetW=isCustom?theme.X(68.f):0.f;
                    ImGui::SetNextItemWidth(std::max(theme.X(120.f),ImGui::GetContentRegionAvail().x-resetW));
                    const bool isIntScale=(def.MaxValue>=10.f);
                    char fmt[16]{};
                    if(isIntScale)std::snprintf(fmt,sizeof(fmt),"%%.0f%s",def.Postfix);
                    else std::snprintf(fmt,sizeof(fmt),"%%.2f%s",def.Postfix);
                    if(ImGui::SliderFloat("##slider",&val,def.MinValue,def.MaxValue,fmt)){
                        val=isIntScale?std::round(val):(std::round(val*20.f)/20.f);
                        markEdited(std::clamp(val,def.MinValue,def.MaxValue));
                    }
                    if(isCustom){
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Reset")){
                            WorldEditDraft.CustomSettings.erase(def.Tag);
                            WorldEditDirty=true;
                        }
                    }
                }
                ImGui::PopID();
            }
        }
    }PS::HelpyImGuiTheme::EndPanel();

    ImGui::Separator();
    const bool saveDisabled=!Current.Stopped||Busy()||!WorldEditDirty||WorldEditDraft.WorldName.empty();
    ImGui::BeginDisabled(saveDisabled);
    if(HelpyImGuiTheme::SoftButton("Save World Settings")){
        const auto root=Root();const auto runtime=Platform;const std::string slot=w.Slot;
        const fs::path target=WorldEditPath;const auto draft=WorldEditDraft;
        Start([root,runtime,slot,target,draft]{
            const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
            RSSavesWorldSettings::SaveWorldSettingsToFile(worldsRoot,slot,target,draft,GameStopped,true);
            auto result=Scan(root,runtime);
            result.Status="Saved world settings for '"+draft.WorldName+"' (rolling backup created).";
            return result;
        });
    }
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Save & Queue for Game Pass")){
        const auto root=Root();const auto runtime=Platform;const std::string slot=w.Slot;
        const fs::path target=WorldEditPath;const auto draft=WorldEditDraft;
        Start([root,runtime,slot,target,draft]{
            const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
            RSSavesWorldSettings::SaveWorldSettingsToFile(worldsRoot,slot,target,draft,GameStopped,true);
            RSSavesWorldStore::QueueWorldImport(worldsRoot,slot,RSSavesWorldStore::MirrorPath(worldsRoot,slot),GameStopped);
            auto result=Scan(root,runtime);
            result.Status="Saved world settings and queued Game Pass import for '"+draft.WorldName+"'.";
            return result;
        });
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!WorldEditDirty||Busy());
    if(HelpyImGuiTheme::SoftButton("Discard"))LoadWorldEditDraft(w);
    ImGui::EndDisabled();
}
inline void RenderPortableWorldsPane(){
    const auto& theme=HelpyImGuiTheme::Current;
    ImGui::BeginDisabled(Busy());
    if(HelpyImGuiTheme::SoftButton("Refresh"))Refresh();
    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Open worlds folder")){
        try{
            const auto dir=RSSavesWorldStore::DefaultRoot();
            if(!dir.empty()){fs::create_directories(dir);ShellExecuteW(nullptr,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL);}
        }catch(...){}
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("Inspect worlds (Steam SaveGames & RSSaves mirrors), view Standard/Creative/Custom/Hardcore badges, edit world settings, or transfer saves.");
    ImGui::SetNextItemWidth(-1);
    HelpyTextInput::InputTextWithHint("##portable-search","Search world name, mode (Standard/Creative/Custom/Hardcore), owner, map or GUID...",PortableQuery,sizeof(PortableQuery));
    if(!Status.empty())ImGui::TextDisabled("%s%s",Busy()?"Working · ":"",Status.c_str());

    const bool wide=ImGui::GetContentRegionAvail().x>=theme.X(620);
    if(!wide){constexpr std::array tabs{"Worlds","Details"};HelpyMenu::Tabs("portable-layout",tabs,NarrowSection);}
    const bool table=wide&&ImGui::BeginTable("##portable-world-panes",2,ImGuiTableFlags_Resizable|ImGuiTableFlags_SizingStretchProp);
    if(table){ImGui::TableSetupColumn("Worlds",ImGuiTableColumnFlags_WidthStretch,.40f);ImGui::TableSetupColumn("World Overview & Configuration",ImGuiTableColumnFlags_WidthStretch,.60f);ImGui::TableNextColumn();}

    if(wide||NarrowSection==0){
        if(HelpyImGuiTheme::BeginPanel("##portable-world-list",{0,0},true,0,true)){
            size_t shown=0;
            const std::string pQueryLower=*PortableQuery?LiveLog::Lower(PortableQuery):std::string{};
            for(const auto& w:Current.PortableWorlds){
                const std::string display=w.WorldName.empty()?w.Slot:w.WorldName;
                const char* modeText=w.StatsLoaded?FormatDifficulty(w.SurvivalDifficulty,w.HardcoreState):"Standard";
                const int modeIdx=w.StatsLoaded?WorldModeIndex(w.SurvivalDifficulty,w.HardcoreState):0;
                if(!pQueryLower.empty()){
                    const std::string hay=display+" "+w.Slot+" "+modeText+" "+w.OwnerName+" "+w.LastSavedBy+" "+w.MapName+" "+w.WorldGuid;
                    if(LiveLog::Lower(hay).find(pQueryLower)==std::string::npos)continue;
                }
                ++shown;
                const double mb=static_cast<double>(w.Bytes)/(1024.0*1024.0);
                char line2[256]{};
                if(w.StatsLoaded){
                    std::snprintf(line2,sizeof(line2),"%zu building(s) · %zu region(s) · %zu/5 backups%s",
                        w.BuildingCount,w.ExploredRegions,w.Backups.size(),
                        w.KeptBuildings?(" · "+std::to_string(w.KeptBuildings)+" kept").c_str():"");
                }else{
                    std::snprintf(line2,sizeof(line2),"%.2f MB · %zu/5 backups · %zu kept",mb,w.Backups.size(),w.KeptBuildings);
                }
                const bool hasSteam=Current.SteamWorldFiles.contains(w.Slot);
                const std::string line3=(w.OwnerName.empty()?"":(w.OwnerName+" · "))
                    +(w.LastSaveTimestamp.empty()?(w.LastUpdatedUtc.empty()?(hasSteam?"Steam":"Mirrored"):w.LastUpdatedUtc):w.LastSaveTimestamp.substr(0,19))
                    +(w.ImportQueued?" · [Import queued]":"");
                const float rowH=ImGui::GetTextLineHeightWithSpacing()*3.5f;
                ImGui::PushID(w.Slot.c_str());
                const ImVec2 rowPos=ImGui::GetCursorScreenPos();
                const float rowW=std::max(1.f,ImGui::GetContentRegionAvail().x);
                const bool selected=SelectedPortable==w.Slot;
                if(ImGui::Selectable("##world-row",selected,0,{rowW,rowH})){
                    SelectedPortable=w.Slot;
                    PortableBackupIndex=0;
                    std::snprintf(PortableTargetSlot,sizeof(PortableTargetSlot),"%s",w.Slot.c_str());
                    LoadWorldEditDraft(w);
                    if(!wide)NarrowSection=1;
                }
                auto* draw=ImGui::GetWindowDrawList();
                const float iconSide=theme.Y(26.f);
                const float padX=theme.X(8.f),padY=theme.Y(6.f);
                DrawWorldModeIcon(draw,modeIdx,{rowPos.x+padX,rowPos.y+(rowH-iconSide)*.5f},iconSide,theme);
                const float textX=rowPos.x+padX+iconSide+theme.X(10.f);
                const float lineH=ImGui::GetTextLineHeightWithSpacing();
                const std::string titleStr=display+(display!=w.Slot?(" ("+w.Slot+")"):"");
                const auto modeCol=WorldModeColor(modeIdx,theme);
                const std::string badge=std::string("[")+modeText+"]";
                const float badgeW=ImGui::CalcTextSize(badge.c_str()).x;
                const float badgeX=std::max(textX+theme.X(40.f),rowPos.x+rowW-badgeW-padX);
                const ImVec4 titleClip{textX,rowPos.y,badgeX-theme.X(6.f),rowPos.y+rowH};
                draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{textX,rowPos.y+padY},ImGui::GetColorU32(theme.text),titleStr.c_str(),nullptr,0.f,&titleClip);
                draw->AddText({badgeX,rowPos.y+padY},ImGui::GetColorU32(modeCol),badge.c_str());
                const ImVec4 subClip{textX,rowPos.y,rowPos.x+rowW-padX,rowPos.y+rowH};
                draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{textX,rowPos.y+padY+lineH},ImGui::GetColorU32(theme.textDisabled),line2,nullptr,0.f,&subClip);
                draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{textX,rowPos.y+padY+lineH*2.f},ImGui::GetColorU32(theme.textDisabled),line3.c_str(),nullptr,0.f,&subClip);
                ImGui::PopID();
            }
            if(Current.PortableWorlds.empty())
                ImGui::TextWrapped("No worlds found yet. Load or save any world on Steam or Game Pass to populate Steam SaveGames or RSSaves\\worlds.");
            else if(shown==0)
                ImGui::TextDisabled("No worlds match your search.");
        }PS::HelpyImGuiTheme::EndPanel();
    }

    if(table)ImGui::TableNextColumn();
    if(wide||NarrowSection==1){
        if(HelpyImGuiTheme::BeginPanel("##portable-world-details",{0,0},true,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse,true)){
            if(const auto* w=ChosenPortable()){
                const std::string display=w->WorldName.empty()?w->Slot:w->WorldName;
                const double mb=static_cast<double>(w->Bytes)/(1024.0*1024.0);
                const int modeIdx=w->StatsLoaded?WorldModeIndex(w->SurvivalDifficulty,w->HardcoreState):0;
                const char* modeText=w->StatsLoaded?FormatDifficulty(w->SurvivalDifficulty,w->HardcoreState):"Standard";
                const auto modeCol=WorldModeColor(modeIdx,theme);
                const float hdrIcon=theme.Y(28.f);
                const ImVec2 hdrPos=ImGui::GetCursorScreenPos();
                DrawWorldModeIcon(ImGui::GetWindowDrawList(),modeIdx,hdrPos,hdrIcon,theme);
                ImGui::Dummy({hdrIcon,hdrIcon});
                ImGui::SameLine(0,theme.X(8.f));
                ImGui::BeginGroup();
                ImGui::TextUnformatted(display.c_str());
                ImGui::PushStyleColor(ImGuiCol_Text,modeCol);
                ImGui::Text("%s World",modeText);
                ImGui::PopStyleColor();
                ImGui::EndGroup();
                ImGui::TextDisabled("Slot: %s  ·  Map: %s%s",
                    w->Slot.c_str(),FormatMapName(w->MapName).c_str(),
                    w->SaveRevision?("  ·  Save #"+std::to_string(w->SaveRevision)).c_str():"");
                if(w->ImportQueued){
                    ImGui::PushStyleColor(ImGuiCol_Text,theme.accentHover);
                    ImGui::TextUnformatted("One-shot import queued for next native load.");
                    ImGui::PopStyleColor();
                }

                constexpr std::array detailTabs{"Overview","World Settings","Transfer & Backups"};
                HelpyMenu::Tabs("portable-detail-tabs",detailTabs,PortableDetailTab);

                if(PortableDetailTab==0){
                    if(WorldEditSlot!=w->Slot)LoadWorldEditDraft(*w);
                    if(HelpyImGuiTheme::BeginPanel("##world-overview-body",{0,0},false,0,true)){
                        if(!w->OwnerName.empty()||!w->LastSavedBy.empty())
                            ImGui::TextDisabled("Owner: %s%s",w->OwnerName.empty()?"Unknown":w->OwnerName.c_str(),
                                (!w->LastSavedBy.empty()&&w->LastSavedBy!=w->OwnerName)?("  ·  Last saved by: "+w->LastSavedBy).c_str():"");
                        if(!w->WorldGuid.empty())ImGui::TextDisabled("World GUID: %s",w->WorldGuid.c_str());
                        ImGui::SeparatorText("Buildings & World Progress");
                        if(ImGui::BeginTable("##world-stats",2,ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_RowBg|ImGuiTableFlags_SizingStretchProp)){
                            auto statRow=[](const char* label,const std::string& val){
                                ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::TextDisabled("%s",label);
                                ImGui::TableNextColumn();ImGui::TextUnformatted(val.c_str());
                            };
                            if(w->StatsLoaded){
                                ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::TextDisabled("World mode");
                                ImGui::TableNextColumn();
                                const float sm=theme.Y(16.f);
                                const ImVec2 sp=ImGui::GetCursorScreenPos();
                                DrawWorldModeIcon(ImGui::GetWindowDrawList(),modeIdx,{sp.x,sp.y+theme.Y(1.f)},sm,theme);
                                ImGui::Dummy({sm,sm});ImGui::SameLine(0,theme.X(6.f));
                                ImGui::PushStyleColor(ImGuiCol_Text,modeCol);
                                ImGui::TextUnformatted(modeText);
                                ImGui::PopStyleColor();
                                statRow("Buildings placed",std::to_string(w->BuildingCount)+" piece(s)"+(w->UniqueBuildingTypes?(" across "+std::to_string(w->UniqueBuildingTypes)+" unique type(s)"):""));
                                statRow("Explored regions",std::to_string(w->ExploredRegions)+" saved map region(s)");
                                statRow("World entities",std::to_string(w->SavedObjects)+" persisted object record(s)");
                            }
                            statRow("Kept removed buildings",std::to_string(w->KeptBuildings)+(w->KeptBuildings?" (auto-restores when building mod returns)":""));
                            statRow("Rolling backups",std::to_string(w->Backups.size())+" / 5 (SHA-256 deduplicated)");
                            char szBuf[64]{};std::snprintf(szBuf,sizeof(szBuf),"%.2f MB",mb);
                            statRow("Save size",szBuf);
                            const std::string updated=!w->LastSaveTimestamp.empty()?w->LastSaveTimestamp:(w->LastUpdatedUtc.empty()?"Unknown":w->LastUpdatedUtc);
                            statRow("Last saved",updated+(w->LastReason.empty()?"":(" ("+w->LastReason+")")));
                            ImGui::EndTable();
                        }
                        if(const auto kit=Current.KeptWorldGroups.find(w->Slot);kit!=Current.KeptWorldGroups.end()&&!kit->second.empty()){
                            ImGui::Spacing();
                            ImGui::SeparatorText("Removed Buildings Kept by Mod");
                            ImGui::TextDisabled("These placed building pieces were safely held aside while their mod was missing and restore automatically when re-enabled:");
                            if(ImGui::BeginTable("##world-kept-by-mod",3,ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_RowBg|ImGuiTableFlags_SizingStretchProp)){
                                ImGui::TableSetupColumn("Owning Mod",ImGuiTableColumnFlags_WidthStretch,.32f);
                                ImGui::TableSetupColumn("Building Piece / Persistence ID",ImGuiTableColumnFlags_WidthStretch,.52f);
                                ImGui::TableSetupColumn("Pieces",ImGuiTableColumnFlags_WidthStretch,.16f);
                                ImGui::TableHeadersRow();
                                for(const auto& g:kit->second){
                                    ImGui::TableNextRow();
                                    ImGui::TableNextColumn();
                                    ImGui::PushStyleColor(ImGuiCol_Text,g.Mod==SaveCleanupAttribution::UnknownModLabel?theme.textDisabled:theme.warning);
                                    ImGui::TextUnformatted(g.Mod.c_str());
                                    ImGui::PopStyleColor();
                                    ImGui::TableNextColumn();
                                    if(!g.Name.empty())ImGui::Text("%s  [%s]",g.Name.c_str(),g.PersistenceId.c_str());
                                    else ImGui::TextUnformatted(g.PersistenceId.c_str());
                                    ImGui::TableNextColumn();
                                    ImGui::Text("x%zu",g.Count);
                                }
                                ImGui::EndTable();
                            }
                        }

                        ImGui::Spacing();
                        ImGui::SeparatorText("Change World Type");
                        if(WorldEditError.empty()){
                            RenderWorldModeSelector(WorldEditDraft,WorldEditDirty,"overview-mode");
                            const bool modeChanged=(WorldEditDraft.SurvivalDifficulty!=w->SurvivalDifficulty)||(WorldEditDraft.HardcoreState!=w->HardcoreState);
                            if(!Current.Stopped){
                                ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                                ImGui::TextWrapped("Close Dragonwilds before applying a world type change or copying into SaveGames.");
                                ImGui::PopStyleColor();
                            }
                            const bool applyDisabled=!Current.Stopped||Busy()||(!modeChanged&&!WorldEditDirty);
                            ImGui::BeginDisabled(applyDisabled);
                            if(HelpyImGuiTheme::SoftButton("Apply World Type")){
                                const auto root=Root();const auto runtime=Platform;const std::string slot=w->Slot;
                                const fs::path target=WorldEditPath;const auto draft=WorldEditDraft;
                                const std::string newTypeLabel=FormatDifficulty(draft.SurvivalDifficulty,draft.HardcoreState);
                                Start([root,runtime,slot,target,draft,newTypeLabel]{
                                    const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
                                    RSSavesWorldSettings::SaveWorldSettingsToFile(worldsRoot,slot,target,draft,GameStopped,true);
                                    auto result=Scan(root,runtime);
                                    result.Status="Changed world '"+draft.WorldName+"' type to "+newTypeLabel+" (rolling backup created).";
                                    return result;
                                });
                            }
                            ImGui::SameLine();
                            if(HelpyImGuiTheme::SoftButton("Apply & Queue for Game Pass")){
                                const auto root=Root();const auto runtime=Platform;const std::string slot=w->Slot;
                                const fs::path target=WorldEditPath;const auto draft=WorldEditDraft;
                                const std::string newTypeLabel=FormatDifficulty(draft.SurvivalDifficulty,draft.HardcoreState);
                                Start([root,runtime,slot,target,draft,newTypeLabel]{
                                    const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
                                    RSSavesWorldSettings::SaveWorldSettingsToFile(worldsRoot,slot,target,draft,GameStopped,true);
                                    RSSavesWorldStore::QueueWorldImport(worldsRoot,slot,RSSavesWorldStore::MirrorPath(worldsRoot,slot),GameStopped);
                                    auto result=Scan(root,runtime);
                                    result.Status="Changed '"+draft.WorldName+"' to "+newTypeLabel+" and queued Game Pass import.";
                                    return result;
                                });
                            }
                            ImGui::EndDisabled();
                            if(modeChanged){
                                ImGui::SameLine();
                                if(HelpyImGuiTheme::SoftButton("Reset##ov-reset-type"))LoadWorldEditDraft(*w);
                            }
                        }else{
                            ImGui::TextDisabled("World configuration could not be loaded: %s",WorldEditError.c_str());
                        }

                        ImGui::Spacing();
                        ImGui::Separator();
                        ImGui::BeginDisabled(Busy());
                        if(HelpyImGuiTheme::SoftButton("Copy World..."))OpenCopyWorldModal(*w);
                        ImGui::EndDisabled();
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Edit World Settings"))PortableDetailTab=1;
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Transfer / Backups"))PortableDetailTab=2;
                        ImGui::SameLine();
                        ImGui::BeginDisabled(Busy());
                        ImGui::PushStyleColor(ImGuiCol_Text,theme.error);
                        if(HelpyImGuiTheme::SoftButton("Delete World...##portable-del-btn")){
                            DeleteWorldModalOpen=true;
                        }
                        ImGui::PopStyleColor();
                        ImGui::EndDisabled();
                    }PS::HelpyImGuiTheme::EndPanel();
                }else if(PortableDetailTab==1){
                    RenderWorldSettingsEditor(*w);
                }else{
                    if(HelpyImGuiTheme::BeginPanel("##world-transfer-body",{0,0},false,0,true)){
                        ImGui::SeparatorText("Restore / Cross-Storefront Transfer");
                        if(PortableBackupIndex<0||PortableBackupIndex>static_cast<int>(w->Backups.size()))PortableBackupIndex=0;
                        const std::string sourceLabel=PortableBackupIndex==0
                            ?"Latest save ("+w->Slot+".sav)"
                            :w->Backups[static_cast<std::size_t>(PortableBackupIndex-1)].Filename;
                        ImGui::TextDisabled("Source snapshot");
                        ImGui::SetNextItemWidth(-1);
                        if(ImGui::BeginCombo("##portable-source",sourceLabel.c_str())){
                            if(ImGui::Selectable(("Latest save ("+w->Slot+".sav)").c_str(),PortableBackupIndex==0))PortableBackupIndex=0;
                            for(std::size_t i=0;i<w->Backups.size();++i){
                                if(ImGui::Selectable(w->Backups[i].Filename.c_str(),PortableBackupIndex==static_cast<int>(i+1)))
                                    PortableBackupIndex=static_cast<int>(i+1);
                            }
                            ImGui::EndCombo();
                        }
                        const fs::path chosenFile=PortableBackupIndex==0
                            ?ActiveWorldSavPath(*w):w->Backups[static_cast<std::size_t>(PortableBackupIndex-1)].Path;
                        ImGui::TextDisabled("Target world slot name");
                        ImGui::SetNextItemWidth(-1);
                        HelpyTextInput::InputTextWithHint("##portable-target-slot","Target world slot name...",PortableTargetSlot,sizeof(PortableTargetSlot));
                        if(!Current.Stopped){
                            ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                            ImGui::TextWrapped("Dragonwilds is running. Close the game to import or restore a world.");
                            ImGui::PopStyleColor();
                        }
                        const bool actionsDisabled=!Current.Stopped||Busy()||!RSSavesWorldStore::ValidSlot(PortableTargetSlot);
                        ImGui::BeginDisabled(actionsDisabled);
                        if(HelpyImGuiTheme::SoftButton("Import / Restore into Steam")){
                            const auto root=Root();const auto runtime=Platform;const std::string targetSlot(PortableTargetSlot);
                            Start([root,runtime,chosenFile,targetSlot]{
                                const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
                                const auto saveGames=WorldRoot(DefaultPlatform()=="server"?"server":"steam");
                                RSSavesWorldStore::ImportWorldToLocalSaveGames(worldsRoot,chosenFile,saveGames,targetSlot,GameStopped);
                                auto result=Scan(root,runtime);
                                result.Status="Imported '"+targetSlot+".sav' into Steam SaveGames (previous copy backed up).";
                                return result;
                            });
                        }
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Queue import for Game Pass")){
                            const auto root=Root();const auto runtime=Platform;const std::string targetSlot(PortableTargetSlot);
                            Start([root,runtime,chosenFile,targetSlot]{
                                const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
                                RSSavesWorldStore::QueueWorldImport(worldsRoot,targetSlot,chosenFile,GameStopped);
                                auto result=Scan(root,runtime);
                                result.Status="Queued one-shot world import for '"+targetSlot+"'. Load that world in Game Pass to apply it once.";
                                return result;
                            });
                        }
                        ImGui::EndDisabled();
                        if(w->ImportQueued){
                            ImGui::BeginDisabled(Busy());
                            if(HelpyImGuiTheme::SoftButton("Cancel queued import")){
                                const auto root=Root();const auto runtime=Platform;const std::string slot=w->Slot;
                                Start([root,runtime,slot]{
                                    RSSavesWorldStore::CancelWorldImport(RSSavesWorldStore::DefaultRoot(),slot);
                                    auto result=Scan(root,runtime);
                                    result.Status="Cancelled queued import for '"+slot+"'.";
                                    return result;
                                });
                            }
                            ImGui::EndDisabled();
                        }
                        ImGui::Spacing();
                        ImGui::BeginDisabled(Busy());
                        if(HelpyImGuiTheme::SoftButton("Copy World to New Slot..."))OpenCopyWorldModal(*w);
                        ImGui::EndDisabled();
                        ImGui::Spacing();
                        ImGui::TextDisabled("Tip: To move a Steam world to Game Pass, pick or create a matching slot in Game Pass, queue it above, load that world once, and save.");
                    }PS::HelpyImGuiTheme::EndPanel();
                }
            }else ImGui::TextWrapped("Select a world on the left to inspect its building count, explored progress, change world type, copy worlds, edit world settings, or transfer between Steam and Game Pass.");
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(table)ImGui::EndTable();

    // Copy World modal (generates a fresh World GUID + optional world type conversion)
    if(CopyWorldModalOpen){
        CopyWorldModalOpen=false;
        ImGui::OpenPopup("Copy World##portable-copy-world");
    }
    if(HelpyImGuiTheme::BeginCenteredModal("Copy World##portable-copy-world",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        const RSSavesWorldStore::WorldSummary* srcWorld=nullptr;
        for(const auto& item:Current.PortableWorlds)if(item.Slot==CopySourceSlot){srcWorld=&item;break;}
        if(!srcWorld){
            ImGui::TextWrapped("Selected source world is no longer available.");
            if(HelpyImGuiTheme::SoftButton("Close"))ImGui::CloseCurrentPopup();
        }else{
            const std::string srcDisplay=srcWorld->WorldName.empty()?srcWorld->Slot:srcWorld->WorldName;
            const char* srcModeText=srcWorld->StatsLoaded?FormatDifficulty(srcWorld->SurvivalDifficulty,srcWorld->HardcoreState):"Standard";
            ImGui::Text("Source world: %s  [%s]",srcDisplay.c_str(),srcModeText);
            ImGui::TextDisabled("Generates a brand-new World GUID so Dragonwilds treats the copy as an independent world.");
            ImGui::Spacing();

            ImGui::TextDisabled("New World Name (shown in-game)");
            ImGui::SetNextItemWidth(theme.X(340.f));
            HelpyTextInput::InputTextWithHint("##copy-world-name","World display name...",CopyWorldName,sizeof(CopyWorldName));

            ImGui::TextDisabled("New Save Slot Name (.sav filename)");
            ImGui::SetNextItemWidth(theme.X(340.f));
            HelpyTextInput::InputTextWithHint("##copy-world-slot","Unique slot name...",CopyWorldSlot,sizeof(CopyWorldSlot));

            ImGui::TextDisabled("World Type for Copy");
            const std::string keepLbl=std::string("Keep current (")+srcModeText+")";
            const std::array<const char*,6> typeLabels{keepLbl.c_str(),"Standard","Hard","Creative","Custom","Hardcore"};
            CopyWorldTypeChoice=std::clamp(CopyWorldTypeChoice,0,5);
            ImGui::SetNextItemWidth(theme.X(340.f));
            if(ImGui::BeginCombo("##copy-world-type",typeLabels[static_cast<std::size_t>(CopyWorldTypeChoice)])){
                for(int i=0;i<6;++i){
                    if(ImGui::Selectable(typeLabels[static_cast<std::size_t>(i)],CopyWorldTypeChoice==i))CopyWorldTypeChoice=i;
                }
                ImGui::EndCombo();
            }

            ImGui::Spacing();
            HelpyImGuiTheme::Toggle(DefaultPlatform()=="server"?"Create in this server profile SaveGames (+ RSSaves mirror)":"Create in Steam / Epic SaveGames (+ RSSaves mirror)",&CopyWriteToSteam);
            if(DefaultPlatform()!="server")HelpyImGuiTheme::Toggle("Also queue import for Game Pass",&CopyQueueGamePass);
            else CopyQueueGamePass=false;

            const std::string newName(CopyWorldName);
            const std::string newSlot(CopyWorldSlot);
            const bool validSlot=RSSavesWorldStore::ValidSlot(newSlot);
            const bool slotTaken=validSlot&&WorldSlotExists(newSlot);
            const bool needsStopped=CopyWriteToSteam||CopyQueueGamePass;
            if(newName.empty()){
                ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                ImGui::TextUnformatted("Enter a name for the copied world.");
                ImGui::PopStyleColor();
            }else if(!validSlot){
                ImGui::PushStyleColor(ImGuiCol_Text,theme.error);
                ImGui::TextUnformatted("Invalid slot name (avoid \\ / : * ? \" < > | or trailing dots/spaces).");
                ImGui::PopStyleColor();
            }else if(slotTaken){
                ImGui::PushStyleColor(ImGuiCol_Text,theme.error);
                ImGui::Text("Slot '%s' already exists. Pick a unique slot name.",newSlot.c_str());
                ImGui::PopStyleColor();
            }else if(needsStopped&&!Current.Stopped){
                ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                ImGui::TextWrapped("Close Dragonwilds before copying into SaveGames or queueing for Game Pass (or uncheck both to copy into RSSaves mirror only).");
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();
            const bool canCopy=!Busy()&&!newName.empty()&&validSlot&&!slotTaken&&(!needsStopped||Current.Stopped);
            ImGui::BeginDisabled(!canCopy);
            if(HelpyImGuiTheme::SoftButton("Create World Copy")){
                const auto root=Root();const auto runtime=Platform;
                const fs::path srcFile=ActiveWorldSavPath(*srcWorld);
                const bool toSteam=CopyWriteToSteam,toGp=CopyQueueGamePass;
                const bool overrideType=(CopyWorldTypeChoice>0);
                std::uint32_t newDiff=0,newHc=1;
                switch(CopyWorldTypeChoice){
                case 1:newDiff=0;newHc=1;break;
                case 2:newDiff=1;newHc=1;break;
                case 3:newDiff=2;newHc=1;break;
                case 4:newDiff=3;newHc=1;break;
                case 5:newDiff=0;newHc=2;break;
                default:break;
                }
                PendingSelectPortable=newSlot;
                Start([root,runtime,srcFile,newName,newSlot,toSteam,toGp,overrideType,newDiff,newHc]{
                    const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
                    const auto localSaveGames=toSteam?WorldRoot(DefaultPlatform()=="server"?"server":"steam"):fs::path{};
                    const auto copied=RSSavesWorldSettings::CopyWorldToSlot(
                        worldsRoot,localSaveGames,srcFile,newName,newSlot,
                        GameStopped,toSteam,toGp,overrideType,newDiff,newHc);
                    auto result=Scan(root,runtime);
                    result.Status="Copied world to '"+copied.NewWorldName+"' (slot "+copied.NewSlot+", fresh World GUID)"
                        +(copied.QueuedGamePass?" and queued Game Pass import.":".");
                    return result;
                });
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    static bool delWorldSteam=true,delWorldGamePass=true,delWorldMirror=true,delWorldConfirm=false;
    if(DeleteWorldModalOpen){
        DeleteWorldModalOpen=false;
        ImGui::OpenPopup("Delete World?##portable-delete-world");
    }
    if(HelpyImGuiTheme::BeginCenteredModal("Delete World?##portable-delete-world",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        if(ImGui::IsWindowAppearing()){delWorldSteam=Current.Stopped;delWorldGamePass=Current.Stopped;delWorldMirror=true;delWorldConfirm=false;}
        const RSSavesWorldStore::WorldSummary* selected=nullptr;
        for(const auto& item:Current.PortableWorlds)if(item.Slot==SelectedPortable){selected=&item;break;}
        if(selected){
            const auto steamIt=Current.SteamWorldFiles.find(selected->Slot);
            const bool hasSteam=steamIt!=Current.SteamWorldFiles.end()&&fs::is_regular_file(steamIt->second);
            const bool hasGamePass=DefaultPlatform()!="server"&&GamePassXavCodec::HasWgsWorldContainer(selected->Slot);
            const bool hasMirror=!selected->MirrorFile.empty()&&fs::is_regular_file(selected->MirrorFile);
            const std::string title=selected->WorldName.empty()?selected->Slot:selected->WorldName;
            ImGui::TextWrapped("Delete world '%s' (slot: %s)?",title.c_str(),selected->Slot.c_str());
            ImGui::Spacing();
            if(hasSteam){
                ImGui::BeginDisabled(!Current.Stopped);
                ImGui::Checkbox("Delete local Steam/Epic save (.sav)",&delWorldSteam);
                ImGui::EndDisabled();
                if(!Current.Stopped)ImGui::TextColored(theme.warning,"Close Dragonwilds to delete the active Steam/Epic .sav file.");
            }else{delWorldSteam=false;}
            if(hasGamePass){
                ImGui::BeginDisabled(!Current.Stopped);
                ImGui::Checkbox("Delete local Game Pass WGS container (updates containers.index)",&delWorldGamePass);
                ImGui::EndDisabled();
                if(!Current.Stopped)ImGui::TextColored(theme.warning,"Close Dragonwilds to delete the Game Pass WGS container.");
                else ImGui::TextDisabled("Safety backup saved in RSSaves/vault-backups/deleted-wgs/. Xbox Cloud Sync may re-download unless also deleted in-game.");
            }else{delWorldGamePass=false;}
            if(hasMirror){
                ImGui::Checkbox("Delete RSSaves mirror, rolling backups & metadata",&delWorldMirror);
            }else{delWorldMirror=false;}
            ImGui::Spacing();
            ImGui::Checkbox("I understand this permanently deletes the selected files",&delWorldConfirm);
            const bool canDelete=delWorldConfirm&&!Busy()&&((hasSteam&&delWorldSteam&&Current.Stopped)||(hasGamePass&&delWorldGamePass&&Current.Stopped)||(hasMirror&&delWorldMirror));
            ImGui::BeginDisabled(!canDelete);
            ImGui::PushStyleColor(ImGuiCol_Button,theme.error);
            ImGui::PushStyleColor(ImGuiCol_Text,theme.onAccent);
            if(HelpyImGuiTheme::SoftButton("Delete permanently##portable-del-confirm")){
                const auto root=Root();const auto runtime=Platform;
                const auto slot=selected->Slot;
                const auto steamPath=hasSteam?steamIt->second:fs::path{};
                const bool rmSteam=hasSteam&&delWorldSteam;
                const bool rmGamePass=hasGamePass&&delWorldGamePass;
                const bool rmMirror=hasMirror&&delWorldMirror;
                SelectedPortable.clear();
                Start([root,runtime,slot,steamPath,rmSteam,rmGamePass,rmMirror]{
                    const auto worldsRoot=RSSavesWorldStore::DefaultRoot();
                    std::size_t removed=RSSavesWorldStore::DeleteWorld(worldsRoot,slot,steamPath,rmSteam,rmMirror,GameStopped);
                    if(rmGamePass&&GameStopped()){
                        removed+=GamePassXavCodec::DeleteWgsContainerByBlobOrSlot({},slot,true);
                    }
                    auto result=Scan(root,runtime);
                    result.Status="Deleted world '"+slot+"' ("+std::to_string(removed)+" item(s) removed).";
                    return result;
                });
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor(2);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Cancel##portable-del-cancel"))ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
inline void RenderSnapshotsPane(bool worldsOnly){
    const auto& theme=HelpyImGuiTheme::Current;
    ImGui::BeginDisabled(Busy());
    ImGui::SetNextItemWidth(std::min(theme.X(170),ImGui::GetContentRegionAvail().x));
    if(ImGui::BeginCombo("##recovery-runtime",Platform.empty()?"Choose runtime":Platform.c_str())){
        for(const auto* runtime:{"steam","gamepass","epic","server"})
            if(ImGui::Selectable(runtime,Platform==runtime)){Platform=runtime;Selected.clear();Refresh();}
        ImGui::EndCombo();
    }
    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Refresh"))Refresh();
    ImGui::EndDisabled();
    if(worldsOnly&&!Current.WorldRecovery){
        ImGui::TextWrapped("Experimental world entry snapshots are off. Enable World recovery in Settings > Helpy > Saves, or use Portable Worlds for automatic RSSaves mirrors.");
    }
    ImGui::SetNextItemWidth(-1);
    HelpyTextInput::InputTextWithHint("##recovery-search",worldsOnly?"Search world snapshot or GUID...":"Search character snapshot or GUID...",Query,sizeof(Query));
    if(!Status.empty())ImGui::TextDisabled("%s%s",Busy()?"Working · ":"",Status.c_str());

    const bool wide=ImGui::GetContentRegionAvail().x>=theme.X(620);
    if(!wide){constexpr std::array tabs{"Backups","Details"};HelpyMenu::Tabs("recovery-layout",tabs,NarrowSection);}
    const bool table=wide&&ImGui::BeginTable("##recovery-panes",2,ImGuiTableFlags_Resizable|ImGuiTableFlags_SizingStretchProp);
    if(table){ImGui::TableSetupColumn("Snapshots",ImGuiTableColumnFlags_WidthStretch,.46f);ImGui::TableSetupColumn("Snapshot Details",ImGuiTableColumnFlags_WidthStretch,.54f);ImGui::TableNextColumn();}
    if(wide||NarrowSection==0){
        if(HelpyImGuiTheme::BeginPanel("##recovery-list",{0,0},true,0,true)){
            size_t shown=0;
            const std::string snapQueryLower=*Query?LiveLog::Lower(Query):std::string{};
            for(const auto& row:Current.Rows){
                if(worldsOnly!=row.World)continue;
                if(!snapQueryLower.empty()){
                    const auto haystack=row.Backup.Name+" "+row.Backup.Guid+" "+row.Slot;
                    if(LiveLog::Lower(haystack).find(snapQueryLower)==std::string::npos)continue;
                }
                ++shown;
                const auto key=Key(row);
                ImGui::PushID(key.c_str());
                if(row.World&&row.ModeLoaded){
                    const int modeIdx=WorldModeIndex(row.SurvivalDifficulty,row.HardcoreState);
                    const char* modeText=FormatDifficulty(row.SurvivalDifficulty,row.HardcoreState);
                    const float rowH=ImGui::GetTextLineHeightWithSpacing()*3.f;
                    const ImVec2 rowPos=ImGui::GetCursorScreenPos();
                    const float rowW=std::max(1.f,ImGui::GetContentRegionAvail().x);
                    if(ImGui::Selectable("##world-snap-row",Selected==key,0,{rowW,rowH})){Selected=key;Confirm=false;if(!wide)NarrowSection=1;}
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::RecoveryRows[key]=HelpyPreviewHooks::LastRect();
#endif
                    auto* draw=ImGui::GetWindowDrawList();
                    const float iconSide=theme.Y(22.f),padX=theme.X(6.f),padY=theme.Y(5.f);
                    DrawWorldModeIcon(draw,modeIdx,{rowPos.x+padX,rowPos.y+(rowH-iconSide)*.5f},iconSide,theme);
                    const float textX=rowPos.x+padX+iconSide+theme.X(8.f);
                    const std::string badge=std::string("[")+modeText+"]";
                    const float badgeW=ImGui::CalcTextSize(badge.c_str()).x;
                    const float badgeX=std::max(textX+theme.X(40.f),rowPos.x+rowW-badgeW-padX);
                    const ImVec4 clip1{textX,rowPos.y,badgeX-theme.X(6.f),rowPos.y+rowH};
                    draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{textX,rowPos.y+padY},ImGui::GetColorU32(theme.text),row.Backup.Name.c_str(),nullptr,0.f,&clip1);
                    draw->AddText({badgeX,rowPos.y+padY},ImGui::GetColorU32(WorldModeColor(modeIdx,theme)),badge.c_str());
                    const std::string sub=(row.Backup.CreatedUtc.empty()?"Older backup":row.Backup.CreatedUtc)+" · "+Reasons(row.Backup);
                    const ImVec4 clip2{textX,rowPos.y,rowPos.x+rowW-padX,rowPos.y+rowH};
                    draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{textX,rowPos.y+padY+ImGui::GetTextLineHeightWithSpacing()},ImGui::GetColorU32(theme.textDisabled),sub.c_str(),nullptr,0.f,&clip2);
                }else{
                    const auto label=row.Backup.Name+"\n"+(row.Backup.CreatedUtc.empty()?"Older backup":row.Backup.CreatedUtc)+" · "+Reasons(row.Backup);
                    if(ImGui::Selectable(label.c_str(),Selected==key,0,{0,ImGui::GetTextLineHeightWithSpacing()*3})){Selected=key;Confirm=false;if(!wide)NarrowSection=1;}
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::RecoveryRows[key]=HelpyPreviewHooks::LastRect();
#endif
                }
                if(ImGui::IsItemHovered()){HelpyImGuiTheme::BeginDetailsTooltip(440);Information(row);HelpyImGuiTheme::EndDetailsTooltip();}
                ImGui::PopID();
            }
            if(shown==0)ImGui::TextWrapped(worldsOnly
                ?"No world snapshots found for this runtime. Check Portable Worlds for automatic RSSaves mirrors."
                :"No character snapshots found for this runtime. New backups appear here after cleanup or entry with automatic snapshots enabled.");
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(table)ImGui::TableNextColumn();
    if(wide||NarrowSection==1){
        if(HelpyImGuiTheme::BeginPanel("##recovery-details",{0,0},true,0,true)){
            if(const auto* row=Chosen();row&&row->World==worldsOnly){
                const bool review=row->RequestState.starts_with("Queued")||row->RequestState.starts_with("Needs review");
                const float footer=(review?2.f:1.f)*ImGui::GetFrameHeightWithSpacing()+ImGui::GetStyle().ItemSpacing.y;
                if(HelpyImGuiTheme::BeginPanel("##snapshot-information",{0,std::max(1.f,ImGui::GetContentRegionAvail().y-footer)},false)){
                    Information(*row);ImGui::Separator();
                    ImGui::TextWrapped("Close Dragonwilds before restoring. Existing saves are preserved first. Normal cleanup still applies when missing mods are not reinstalled.");
                    if(!Current.Stopped){
                        ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);
                        ImGui::TextWrapped("Dragonwilds is running. Close it before restoring.");
                        ImGui::PopStyleColor();
                    }
                }PS::HelpyImGuiTheme::EndPanel();
                if(review){
                    ImGui::BeginDisabled(!Current.Stopped||Busy());
                    if(HelpyImGuiTheme::SoftButton("Cancel restore request")){
                        const auto root=Root();const auto runtime=Platform;const auto guid=row->Backup.Guid;const bool world=row->World;
                        Start([root,runtime,guid,world]{SaveBackups::CancelRequest(world?WorldBackups::Directory(root,runtime):SaveBackups::Directory(root,runtime),guid,GameStopped);auto result=Scan(root,runtime);result.Status="Restore request cancelled; backups and game saves were retained.";return result;});
                    }ImGui::EndDisabled();
                }
                const bool unavailable=!Current.Stopped||Busy()||(!row->World&&Platform=="server")||(Platform!="gamepass"&&row->Target.empty());
                ImGui::BeginDisabled(unavailable);
                if(HelpyImGuiTheme::SoftButton(Platform=="gamepass"?"Queue restore for next entry":"Restore save")){Confirm=false;ImGui::OpenPopup("Confirm save recovery");}
#if defined(HELPY_PREVIEW)
                HelpyPreviewHooks::RecoveryRestore=HelpyPreviewHooks::LastRect();
#endif
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(Busy()||review);
                ImGui::PushStyleColor(ImGuiCol_Text,theme.error);
                if(HelpyImGuiTheme::SoftButton("Delete snapshot...##snap-del-btn")){ImGui::OpenPopup("Confirm delete snapshot");}
                ImGui::PopStyleColor();
                ImGui::EndDisabled();
                if(HelpyImGuiTheme::BeginCenteredModal("Confirm save recovery",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
                    ImGui::TextWrapped("Restore %s from %s? The current save is backed up before any replacement. Reacquire required mods yourself.",row->Backup.Name.c_str(),row->Backup.CreatedUtc.empty()?"this older snapshot":row->Backup.CreatedUtc.c_str());
                    ImGui::Checkbox("I have reviewed the selected save and required mods",&Confirm);ImGui::BeginDisabled(!Confirm||Busy());
                    if(ImGui::Button("Restore")){Restore(*row);ImGui::CloseCurrentPopup();}ImGui::EndDisabled();ImGui::SameLine();if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
                }
                static bool delSnapConfirm=false;
                if(HelpyImGuiTheme::BeginCenteredModal("Confirm delete snapshot",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
                    if(ImGui::IsWindowAppearing())delSnapConfirm=false;
                    ImGui::TextWrapped("Permanently delete snapshot '%s' (%s)?",row->Backup.Name.c_str(),row->Backup.CreatedUtc.empty()?"unknown date":row->Backup.CreatedUtc.c_str());
                    ImGui::TextDisabled("This removes the .bak snapshot and its metadata from Helpy's backup store.");
                    ImGui::Checkbox("I understand this cannot be undone##del-snap-chk",&delSnapConfirm);
                    ImGui::BeginDisabled(!delSnapConfirm||Busy());
                    ImGui::PushStyleColor(ImGuiCol_Button,theme.error);
                    ImGui::PushStyleColor(ImGuiCol_Text,theme.onAccent);
                    if(HelpyImGuiTheme::SoftButton("Delete snapshot##del-snap-ok")){
                        const auto root=Root();const auto runtime=Platform;
                        const auto guid=row->Backup.Guid;const auto hash=row->Backup.Hash;const bool world=row->World;
                        Selected.clear();
                        Start([root,runtime,guid,hash,world]{
                            std::error_code ec;
                            if(world){
                                const auto dir=WorldBackups::Directory(root,runtime);
                                const auto f=WorldBackups::File(dir,guid,hash);
                                fs::remove(f,ec);
                                fs::remove(SaveBackups::Metadata(f),ec);
                            }else{
                                const auto dir=SaveBackups::Directory(root,runtime);
                                const auto f=SaveBackups::File(dir,guid,hash);
                                fs::remove(f,ec);
                                fs::remove(SaveBackups::Metadata(f),ec);
                            }
                            auto result=Scan(root,runtime);
                            result.Status="Snapshot deleted.";
                            return result;
                        });
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::PopStyleColor(2);
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if(HelpyImGuiTheme::SoftButton("Cancel##del-snap-cancel"))ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
            }else ImGui::TextWrapped("Select a snapshot on the left to review its save identity, backup reason, and active mod record.");
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(table)ImGui::EndTable();
}
inline void StartCleanup(std::string target,std::set<std::string> ids,RecoveryVault::KeptEdits edits={}){
    if(Busy())return;
    CleanupConfirmKey.clear();
    try{
        const auto root=RSSavesVaultSettings::RSSavesRoot();
        const auto history=SaveCleanupAttribution::DefaultHistoryPath(false);
        if(!edits.Items.empty()&&SpawnToolRequests::IsAvailable()){
            uint64_t revision=0;Json catalog;
            if(SpawnToolRequests::ReadQuickIfChanged(revision,0,catalog)&&catalog.contains("Items")&&catalog["Items"].is_array()){
                for(const auto& row:catalog["Items"]){
                    if(!row.is_object()||!row.value("Loaded",false)||!row.contains("MaxStackSize")||!row["MaxStackSize"].is_number_integer())continue;
                    const auto id=row.value("PersistenceID",std::string{});
                    if(!edits.Items.contains(id))continue;
                    if(!edits.StackLimits.emplace(id,row["MaxStackSize"].get<int>()).second)edits.StackLimits[id]=0;
                }
            }
        }
        Status=ids.empty()?"Updating kept records...":"Purging "+std::to_string(ids.size())+" ID(s)...";
        Start([root,history,target=std::move(target),ids=std::move(ids),edits=std::move(edits)]{
            Data result;
            result.CleanupOnly=true;
            if(ids.empty()){
                const auto changed=RecoveryVault::EditKeptValues(root,target,edits);
                result.Status="Updated "+std::to_string(changed)+" kept record(s). The log shows original values.";
            }else try{
                const auto outcome=RecoveryVault::PurgeOrphanedRecords(root,target,ids);
                result.Status=outcome.Summary;
                if(!SaveCleanupAttribution::RemoveCharacterHistoryItems(target,ids,history))
                    result.Status+="Could not update the Cleanup Log. Refresh and retry.";
            }catch(const std::exception& error){
                result.Status=std::string("Purge incomplete. The log was kept for retry. ")+error.what();
            }
            result.CleanupHistory=SaveCleanupAttribution::LoadCleanupHistory(history);
            return result;
        });
    }catch(const std::exception& error){Status=error.what();}
}
inline void RenderCleanupLogPane(){
    const auto& theme=HelpyImGuiTheme::Current;
    ImGui::BeginDisabled(Busy());
    if(HelpyImGuiTheme::SoftButton("Refresh"))Refresh();
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Open cleanup folder")){
        try{
            const auto dir=SaveCleanupAttribution::DefaultCleanupDir(true);
            if(!dir.empty())ShellExecuteW(nullptr,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        }catch(...){}
    }
    ImGui::EndDisabled();
    if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    ImGui::SetNextItemWidth(-1);
    HelpyTextInput::InputTextWithHint("##cleanup-log-search","Filter by mod name, item/building name, Persistence ID, character, or world...",CleanupQuery,sizeof(CleanupQuery));

    const std::string qLow=*CleanupQuery?LiveLog::Lower(CleanupQuery):std::string{};
    std::vector<std::size_t> filtered;
    filtered.reserve(Current.CleanupHistory.size());
    for(std::size_t i=0;i<Current.CleanupHistory.size();++i){
        const auto& ev=Current.CleanupHistory[i];
        if(!qLow.empty()){
            std::string hay=ev.Scope+" "+ev.TargetName+" "+ev.TargetId+" "+ev.Runtime+" "+ev.TimestampUtc;
            for(const auto& [m,_]:ev.ModCounts){hay.push_back(' ');hay+=m;}
            for(const auto& it:ev.Items){hay.push_back(' ');hay+=it.Kind+" "+it.Name+" "+it.Id+" "+it.Mod;}
            if(LiveLog::Lower(hay).find(qLow)==std::string::npos)continue;
        }
        filtered.push_back(i);
    }
    if(!filtered.empty()){
        if(std::find(filtered.begin(),filtered.end(),static_cast<std::size_t>(SelectedCleanupIdx))==filtered.end())
            SelectedCleanupIdx=static_cast<int>(filtered.front());
    }

    const bool wide=ImGui::GetContentRegionAvail().x>=theme.X(620);
    if(!wide){constexpr std::array tabs{"Cleanup Events","Affected Items & Mods"};HelpyMenu::Tabs("cleanup-log-layout",tabs,NarrowSection);}
    const bool table=wide&&ImGui::BeginTable("##cleanup-log-panes",2,ImGuiTableFlags_Resizable|ImGuiTableFlags_SizingStretchProp);
    if(table){ImGui::TableSetupColumn("Cleanup Events",ImGuiTableColumnFlags_WidthStretch,.38f);ImGui::TableSetupColumn("Affected Items & Mod Attribution",ImGuiTableColumnFlags_WidthStretch,.62f);ImGui::TableNextColumn();}

    if(wide||NarrowSection==0){
        if(HelpyImGuiTheme::BeginPanel("##cleanup-events-list",{0,0},true,0,true)){
            for(const std::size_t idx:filtered){
                const auto& ev=Current.CleanupHistory[idx];
                ImGui::PushID(static_cast<int>(idx));
                std::string modsLine;
                for(const auto& [m,c]:ev.ModCounts){
                    if(!modsLine.empty())modsLine+=" · ";
                    modsLine+=m+" ("+std::to_string(c)+")";
                }
                const std::string line1="["+ev.Scope+"] "+ev.TargetName+"  ("+std::to_string(ev.TotalRemoved)+" affected)";
                const std::string line2=modsLine.empty()?"No attributed mod":modsLine;
                const std::string line3=(ev.TimestampUtc.empty()?"Recent":ev.TimestampUtc)+(ev.Runtime.empty()?"":(" · "+ev.Runtime))+(ev.KeptByRSSaves?" · Kept by RSSaves":"");
                const std::string label=line1+"\n"+line2+"\n"+line3;
                if(ImGui::Selectable(label.c_str(),SelectedCleanupIdx==static_cast<int>(idx),0,{0,ImGui::GetTextLineHeightWithSpacing()*3.2f})){
                    SelectedCleanupIdx=static_cast<int>(idx);
                    if(!wide)NarrowSection=1;
                }
                ImGui::PopID();
            }
            if(Current.CleanupHistory.empty()){
                ImGui::TextWrapped("No Save or World Cleanup removals have occurred yet. When an uninstalled or disabled mod leaves behind items, skills, recipes, quests, or world buildings, the exact affected records and their owning mod will appear here.");
            }else if(filtered.empty()){
                ImGui::TextDisabled("No cleanup events match '%s'.",CleanupQuery);
            }
        }PS::HelpyImGuiTheme::EndPanel();
    }

    if(table)ImGui::TableNextColumn();
    if(wide||NarrowSection==1){
        if(HelpyImGuiTheme::BeginPanel("##cleanup-event-details",{0,0},true,0,true)){
            if(!filtered.empty()&&SelectedCleanupIdx>=0&&static_cast<std::size_t>(SelectedCleanupIdx)<Current.CleanupHistory.size()){
                const auto& ev=Current.CleanupHistory[static_cast<std::size_t>(SelectedCleanupIdx)];
                const auto eventKey=std::to_string(SelectedCleanupIdx)+":"+ev.TargetId+":"+ev.TimestampUtc;
                const bool isCharScope=ev.Scope=="Character";
                if(eventKey!=CleanupEventKey){
                    CleanupEventKey=eventKey;CleanupSelection.clear();CleanupConfirmKey.clear();
                    CleanupAttempts=isCharScope?RestoreAttempts::Read(RestoreAttempts::Path(RSSavesVaultSettings::RSSavesRoot(),ev.TargetId)):RestoreAttempts::Counts{};
                }
                bool deleteLog=false,confirmPurge=false,openEditor=false;
                const auto nextButton=[&](const char* label){
                    if(ImGui::GetContentRegionAvail().x>ImGui::CalcTextSize(label).x+ImGui::GetStyle().FramePadding.x*2+ImGui::GetStyle().ItemSpacing.x
                        +ImGui::GetItemRectMax().x-ImGui::GetCursorScreenPos().x)ImGui::SameLine();
                };
                ImGui::Text("%s Cleanup · %s",ev.Scope.c_str(),ev.TargetName.c_str());
                ImGui::TextDisabled("Time: %s%s%s",
                    ev.TimestampUtc.empty()?"Unknown":ev.TimestampUtc.c_str(),
                    ev.Runtime.empty()?"":("  ·  Runtime: "+ev.Runtime).c_str(),
                    ev.BackupRef.empty()?"":("  ·  Backup: "+ev.BackupRef).c_str());
                if(ev.KeptByRSSaves)
                    ImGui::TextColored(theme.accentHover,"Protected by RSSaves");
                else ImGui::TextWrapped("Snapshot backup only. Use a character or world snapshot to recover these records.");
                if(HelpyImGuiTheme::SoftButton("Copy report")){
                    std::string report=ev.Scope+" Cleanup — "+ev.TargetName+" ("+ev.TimestampUtc+")\n";
                    report+="Total affected: "+std::to_string(ev.TotalRemoved)+(ev.KeptByRSSaves?" (Kept safely by RSSaves)\n":"\n");
                    report+="Mods involved:\n";
                    for(const auto& [m,c]:ev.ModCounts)report+="  - "+m+": "+std::to_string(c)+" record(s)\n";
                    report+="Affected items / records:\n";
                    for(const auto& it:ev.Items){
                        report+="  - ["+it.Mod+"] "+it.Kind+": "+(it.Name.empty()?it.Id:(it.Name+" ("+it.Id+")"));
                        if(it.Count>1)report+=" x"+std::to_string(it.Count);
                        if(it.Xp>=0)report+=" ("+std::to_string(it.Xp)+" XP)";
                        if(!it.Slot.empty()){
                            const auto slotLabel=SaveCleanupAttribution::FormatSlotLabel(it.Kind,it.Slot);
                            report+=" ["+slotLabel+"]";
                        }
                        report+="\n";
                    }
                    ImGui::SetClipboardText(report.c_str());
                    Status="Copied cleanup diagnostic report to clipboard.";
                }
                ImGui::BeginDisabled(Busy());
                const std::size_t evIndex=static_cast<std::size_t>(SelectedCleanupIdx);
                if(isCharScope&&!ev.Items.empty()){
                    nextButton("Purge All From Save");
                    if(ImGui::Button("Purge All From Save")){
                        CleanupSelection.clear();
                        for(const auto& it:ev.Items)if(!it.Id.empty())CleanupSelection.insert(it.Id);
                        confirmPurge=!CleanupSelection.empty();
                    }
                }
                nextButton("Confirm Delete Log?");
                {
                    const std::string delEvKey="del-ev:"+std::to_string(evIndex)+":"+ev.TimestampUtc;
                    const bool armed=(CleanupConfirmKey==delEvKey);
                    ImGui::PushStyleColor(ImGuiCol_Button,armed?ImVec4(0.68f,0.18f,0.18f,1.0f):theme.button);
                    if(ImGui::Button(armed?"Confirm Delete Log?":"Delete Log Entry")){
                        if(armed){
                            CleanupConfirmKey.clear();
                            deleteLog=true;
                        }else CleanupConfirmKey=delEvKey;
                    }
                    ImGui::PopStyleColor();
                    if(ImGui::IsItemHovered())
                        HelpyImGuiTheme::Tooltip("Remove this entry from the Cleanup Log history only (does not modify saves).");
                }
                ImGui::EndDisabled();
                if(!ev.ModCounts.empty()&&ImGui::CollapsingHeader("Mods responsible")&&ImGui::BeginTable("##cleanup-mods-summary",3,ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_RowBg|ImGuiTableFlags_SizingStretchProp)){
                    const bool vaultHold=RSSavesVaultSettings::HoldItemsInVault();
                    ImGui::TableSetupColumn("Mod",ImGuiTableColumnFlags_WidthStretch,.45f);
                    ImGui::TableSetupColumn("Affected Records",ImGuiTableColumnFlags_WidthStretch,.22f);
                    ImGui::TableSetupColumn("Recovery Action",ImGuiTableColumnFlags_WidthStretch,.33f);
                    ImGui::TableHeadersRow();
                    for(const auto& [modName,cnt]:ev.ModCounts){
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        const bool unknown=(modName==SaveCleanupAttribution::UnknownModLabel);
                        ImGui::PushStyleColor(ImGuiCol_Text,unknown?theme.textDisabled:theme.warning);
                        ImGui::TextUnformatted(modName.c_str());
                        ImGui::PopStyleColor();
                        ImGui::TableNextColumn();
                        ImGui::Text("%zu",cnt);
                        ImGui::TableNextColumn();
                        if(unknown)
                            ImGui::TextDisabled("%s",ev.KeptByRSSaves?"Check deleted pak/JSON mods (kept by RSSaves)":"Check deleted pak/JSON mods (snapshot backup only)");
                        else if(!ev.KeptByRSSaves)
                            ImGui::TextDisabled("Re-enable '%s' & restore snapshot (RSSaves inactive)",modName.c_str());
                        else if(vaultHold)
                            ImGui::TextDisabled("Re-enable '%s' & claim in Recovery Vault",modName.c_str());
                        else
                            ImGui::TextDisabled("Re-enable '%s' to restore automatically",modName.c_str());
                    }
                    ImGui::EndTable();
                }

                ImGui::SeparatorText("Records at cleanup");
                ImGui::BeginDisabled(Busy());
                const auto edit=[&](int mode){
                    const auto path=RestoreAttempts::Path(RSSavesVaultSettings::RSSavesRoot(),ev.TargetId);
                    auto updated=RestoreAttempts::Read(path);
                    std::set<std::string> keys;
                    for(const auto& item:ev.Items)if(CleanupSelection.contains(item.Id)){
                        auto key=RestoreAttempts::Key(item.Kind,item.Id);
                        if(!key.empty())keys.insert(key);
                    }
                    if(keys.empty()){Status="No supported restore settings in this selection.";return;}
                    for(const auto& key:keys){
                        if(mode==RestoreAttempts::Hold)updated[key]=mode;
                        else updated.erase(key);
                    }
                    if(!RestoreAttempts::Write(path,updated)){Status="Could not save restore settings.";return;}
                    CleanupAttempts=std::move(updated);
                    Status="Updated "+std::to_string(keys.size())+" restore setting(s).";
                };
                RecoveryVault::KeptEdits values;
                for(const auto& row:ev.Items)if(CleanupSelection.contains(row.Id)){
                    if(row.Kind=="Inventory"||row.Kind=="PersonalInventory"||row.Kind=="Loadout")values.Items.insert(row.Id);
                    if(row.Kind=="Skill")values.Skills.insert(row.Id);
                }
                const auto actions=[&]{
                    if(ev.KeptByRSSaves){
                        if(ImGui::MenuItem("Edit quantities and XP...",nullptr,false,!values.Items.empty()||!values.Skills.empty()))openEditor=true;
#if defined(HELPY_PREVIEW)
                        HelpyPreviewHooks::Navigation["CleanupEdit"]=HelpyPreviewHooks::LastRect();
#endif
                        if(ImGui::MenuItem("Restore automatically when available"))edit(0);
                        if(ImGui::MenuItem("Hold in RSSaves"))edit(RestoreAttempts::Hold);
                        ImGui::Separator();
                    }
                    if(ImGui::MenuItem("Delete selected from save..."))confirmPurge=true;
                };
                if(isCharScope){
                    if(ImGui::SmallButton("Select all"))for(const auto& it:ev.Items)if(!it.Id.empty())CleanupSelection.insert(it.Id);
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::Navigation["CleanupSelect"]=HelpyPreviewHooks::LastRect();
#endif
                    ImGui::SameLine();
                    if(ImGui::SmallButton("Clear"))CleanupSelection.clear();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(CleanupSelection.empty());
                    if(ImGui::SmallButton(("Actions ("+std::to_string(CleanupSelection.size())+")###cleanup-actions").c_str()))ImGui::OpenPopup("selection-actions");
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::Navigation["CleanupActions"]=HelpyPreviewHooks::LastRect();
#endif
                    if(ImGui::BeginPopup("selection-actions")){actions();ImGui::EndPopup();}
                    ImGui::EndDisabled();
                    ImGui::TextDisabled("Right-click for actions. 2/2 waits for registration.");
                }
                std::string pendingDeleteId,pendingDeleteKind;
                const bool compact=ImGui::GetContentRegionAvail().x<theme.X(520);
                if(ImGui::BeginTable("##cleanup-items-detail",compact?2:4,ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_RowBg|ImGuiTableFlags_Resizable)){
                    ImGui::TableSetupColumn("Record",ImGuiTableColumnFlags_WidthStretch,2.f);
                    if(!compact){
                        ImGui::TableSetupColumn("Mod",ImGuiTableColumnFlags_WidthStretch,1.2f);
                        ImGui::TableSetupColumn("Qty / XP",ImGuiTableColumnFlags_WidthFixed,theme.X(76));
                    }
                    ImGui::TableSetupColumn(isCharScope?"Restore":"Log",ImGuiTableColumnFlags_WidthFixed,theme.X(84));
                    ImGui::TableHeadersRow();
                    for(std::size_t rowIdx=0;rowIdx<ev.Items.size();++rowIdx){
                        const auto& it=ev.Items[rowIdx];
                        ImGui::PushID(static_cast<int>(rowIdx));
                        ImGui::TableNextRow();ImGui::TableNextColumn();
                        const auto name=it.Name.empty()?it.Id:it.Name;
                        const bool selected=CleanupSelection.contains(it.Id);
                        if(isCharScope&&!it.Id.empty()){
                            if(ImGui::Selectable(((selected?"[x] ":"[ ] ")+name+"###record").c_str(),selected,ImGuiSelectableFlags_SpanAllColumns)){
                                if(selected)CleanupSelection.erase(it.Id);else CleanupSelection.insert(it.Id);
                            }
                            if(!Busy()&&ImGui::BeginPopupContextItem("record-actions")){
                                if(!selected)CleanupSelection={it.Id};
                                ImGui::TextDisabled("%zu ID(s) selected",CleanupSelection.size());
                                if(ImGui::MenuItem("Copy persistence ID"))ImGui::SetClipboardText(it.Id.c_str());
                                actions();ImGui::EndPopup();
                            }
                        }else ImGui::TextUnformatted(name.c_str());
                        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s\n%s\n%s",name.c_str(),it.Mod.c_str(),it.Id.c_str());
                        const auto slot=it.Slot.empty()?std::string{}:SaveCleanupAttribution::FormatSlotLabel(it.Kind,it.Slot);
                        ImGui::TextDisabled("%s %s",it.Kind.c_str(),slot.c_str());
                        if(!compact){ImGui::TableNextColumn();ImGui::TextUnformatted(it.Mod.c_str());ImGui::TableNextColumn();}
                        if(it.Xp>=0)ImGui::Text("%lld XP",static_cast<long long>(it.Xp));
                        else ImGui::Text("x%lld",static_cast<long long>(it.Count));
                        ImGui::TableNextColumn();
                        if(isCharScope){
                            const auto key=RestoreAttempts::Key(it.Kind,it.Id);
                            const auto state=CleanupAttempts.find(key);
                            if(!ev.KeptByRSSaves||key.empty())ImGui::TextDisabled("—");
                            else if(state==CleanupAttempts.end())ImGui::TextUnformatted("Auto");
                            else if(state->second==RestoreAttempts::Hold)ImGui::TextUnformatted("Held");
                            else ImGui::Text("%d/2",state->second);
                        }else{
                            const auto rowKey="del-item:"+std::to_string(rowIdx);
                            const bool armed=CleanupConfirmKey==rowKey;
                            if(ImGui::SmallButton(armed?"Confirm?":"Remove")){
                                if(armed){pendingDeleteId=it.Id;pendingDeleteKind=it.Kind;}
                                else CleanupConfirmKey=rowKey;
                            }
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                static int quantity=0;
                static std::int64_t xp=-1;
                static bool changeCount=false,changeXp=false;
                if(openEditor){
                    changeCount=!values.Items.empty();changeXp=!values.Skills.empty();
                    quantity=0;xp=-1;
                    ImGui::OpenPopup("Edit kept values");
                }
                if(HelpyImGuiTheme::BeginCenteredModal("Edit kept values",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
                    ImGui::PushTextWrapPos(theme.X(370));
                    ImGui::Text("RSSaves only · %s",ev.TargetName.c_str());
                    ImGui::Text("%zu item IDs, %zu skills",values.Items.size(),values.Skills.size());
                    ImGui::Text("Sets the same value on every matching kept stack or skill. The original cleanup log stays unchanged.");
                    if(!values.Items.empty()){
                        ImGui::Checkbox("Set quantity per stack",&changeCount);
                        ImGui::BeginDisabled(!changeCount);
                        ImGui::SetNextItemWidth(theme.X(200));ImGui::InputInt("Quantity",&quantity,0,0);
                        ImGui::Text("1–10,000. Without a live stack limit you can only reduce quantities.");
                        ImGui::EndDisabled();
                    }
                    if(!values.Skills.empty()){
                        ImGui::Checkbox("Set XP per skill",&changeXp);
                        ImGui::BeginDisabled(!changeXp);
                        ImGui::SetNextItemWidth(theme.X(200));ImGui::InputScalar("Skill XP",ImGuiDataType_S64,&xp);
                        ImGui::Text("Existing higher XP in a character save still takes precedence.");
                        ImGui::EndDisabled();
                    }
                    ImGui::PopTextWrapPos();
                    if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::Navigation["CleanupCancel"]=HelpyPreviewHooks::LastRect();
#endif
                    ImGui::SameLine();
                    ImGui::BeginDisabled((!changeCount&&!changeXp)||(changeCount&&(quantity<1||quantity>10000))||(changeXp&&xp<0));
                    if(ImGui::Button("Apply edits")){
                        if(!changeCount)values.Items.clear();
                        if(!changeXp)values.Skills.clear();
                        values.Quantity=quantity;values.Xp=xp;
                        StartCleanup(ev.TargetId,{},std::move(values));ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
                if(confirmPurge)ImGui::OpenPopup("Delete records from save?");
                if(HelpyImGuiTheme::BeginCenteredModal("Delete records from save?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
                    ImGui::PushTextWrapPos(theme.X(340));
                    ImGui::Text("Delete %zu ID(s) for %s from RSSaves and matching Steam/Epic or Game Pass saves? This affects all copies of these IDs for this character.",CleanupSelection.size(),ev.TargetName.c_str());
                    ImGui::TextDisabled("Character %s",ev.TargetId.c_str());
                    ImGui::PopTextWrapPos();
                    if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();
                    ImGui::SameLine();
                    if(ImGui::Button("Confirm deletion")){StartCleanup(ev.TargetId,CleanupSelection);ImGui::CloseCurrentPopup();}
                    ImGui::EndPopup();
                }
                ImGui::EndDisabled();
                if(deleteLog||!pendingDeleteId.empty()){
                    const bool ok=deleteLog?SaveCleanupAttribution::RemoveCleanupHistoryEvent(evIndex)
                        :SaveCleanupAttribution::RemoveCleanupHistoryItem(evIndex,pendingDeleteId,pendingDeleteKind);
                    Status=ok?"Updated Cleanup Log only.":"Could not update the Cleanup Log.";
                    CleanupEventKey.clear();
                    Current.CleanupHistory=SaveCleanupAttribution::LoadCleanupHistory();
                    if(SelectedCleanupIdx>=static_cast<int>(Current.CleanupHistory.size()))SelectedCleanupIdx=0;
                }
            }else{
                ImGui::TextWrapped("Select a cleanup event on the left to inspect every affected item, skill, recipe, quest, or world building and the mod that owned it.");
            }
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(table)ImGui::EndTable();
}
inline void RenderCleanupLogStandalone(){
    if(!Initialized){Initialized=true;Platform=DefaultPlatform();Refresh();}
    Poll();
    RenderCleanupLogPane();
}
inline void RenderBackupSettingsPane(){
    const auto& theme=HelpyImGuiTheme::Current;
    if(!HelpyMenu::BeginBody("Save recovery settings body",0)){HelpyMenu::EndBody();return;}
    ImGui::BeginDisabled(Busy());
    ImGui::TextUnformatted("Active runtime");
    ImGui::SetNextItemWidth(std::min(theme.X(220),ImGui::GetContentRegionAvail().x));
    if(ImGui::BeginCombo("##recovery-settings-runtime",Platform.empty()?"Choose runtime":Platform.c_str())){
        for(const auto* runtime:{"steam","gamepass","epic","server"})
            if(ImGui::Selectable(runtime,Platform==runtime)){Platform=runtime;Selected.clear();Refresh();}
        ImGui::EndCombo();
    }
    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Refresh all"))Refresh();
    ImGui::Spacing();
    bool automatic=Current.Automatic;
    if(HelpyImGuiTheme::Toggle(Current.WorldRecovery?"Automatic snapshots at character/world entry":"Automatic snapshots at character entry",&automatic)&&!Platform.empty()){
        const auto root=Root();const auto runtime=Platform;
        Start([root,runtime,automatic]{SaveBackups::SetAutomatic(SaveBackups::Directory(root,runtime),automatic);return Scan(root,runtime);});
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Before-cleanup backups always stay enabled. Entry snapshots are optional; no recurring save polling or mod-file copies are used.");
    ImGui::SeparatorText("RSSaves Storage");
    if(!ServerPaths::Runtime().empty())ImGui::TextWrapped("This server profile keeps RSSaves mirrors, backups and its Vault under RuneSchema/server/RSSaves. Native worlds use the profile Saved directory.");
    else ImGui::TextWrapped("RSSaves stores portable character mirrors, world mirrors (up to 5 rolling backups), kept removed items/skills/unlocks/buildings, and your PC-wide Vault under %%LOCALAPPDATA%%\\RSDragonwilds\\RuneSchema\\RSSaves.");
    if(HelpyImGuiTheme::SoftButton("Open RSSaves folder")){
        try{const auto dir=PS::RSSavesRoot::Root(true);if(!dir.empty()){fs::create_directories(dir);ShellExecuteW(nullptr,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL);}}catch(...){}
    }
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Open Portable Worlds folder")){
        try{const auto dir=RSSavesWorldStore::DefaultRoot();if(!dir.empty()){fs::create_directories(dir);ShellExecuteW(nullptr,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL);}}catch(...){}
    }
    HelpyMenu::EndBody();
}
inline void Render(bool embedded=false){
    Poll();
    if(Platform.empty())Platform=DefaultPlatform();
    if(!Initialized&&!Platform.empty())Refresh();
    const auto now=std::chrono::steady_clock::now();
    if(now>=NextStopCheck){NextStopCheck=now+std::chrono::seconds(2);Current.Stopped=HelpyGameProcess::GameStoppedCached(PluginRuntimeServices::GameProcessId.load());}
    const auto& theme=HelpyImGuiTheme::Current;

    size_t charCount=0,worldSnapCount=0;
    for(const auto& r:Current.Rows){if(r.World)++worldSnapCount;else ++charCount;}
    const std::string portableLabel="Portable Worlds ("+std::to_string(Current.PortableWorlds.size())+")###Portable Worlds";
    const std::string charLabel="Character Saves ("+std::to_string(charCount)+")###Character Saves";
    const std::string worldLabel="World Saves ("+std::to_string(worldSnapCount)+")###World Saves";
    const std::string cleanupLabel="Cleanup Log ("+std::to_string(Current.CleanupHistory.size())+")###Cleanup Log";
    const std::array<const char*,5> labels{portableLabel.c_str(),charLabel.c_str(),worldLabel.c_str(),cleanupLabel.c_str(),"Backup Settings"};

    auto renderActive=[&]{
        switch(Section){
        case 0:RenderPortableWorldsPane();break;
        case 1:RenderSnapshotsPane(false);break;
        case 2:RenderSnapshotsPane(true);break;
        case 3:RenderCleanupLogPane();break;
        case 4:RenderBackupSettingsPane();break;
        }
    };
    if(embedded){
        HelpyMenu::Tabs("save-recovery-tabs",labels,Section);
        ImGui::PushID(Section);
        if(HelpyImGuiTheme::BeginPanel("##save-recovery-embedded",{0,0},false,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse,true)){
            renderActive();
        }
        PS::HelpyImGuiTheme::EndPanel();
        ImGui::PopID();
        return;
    }

    HelpyMenu::Categories("save-recovery-categories",labels,Section);
    auto surface=theme.panel;surface.w=std::max(.94f,surface.w);
    ImGui::PushStyleColor(ImGuiCol_ChildBg,surface);
    ImGui::PushID(Section);
    if(HelpyImGuiTheme::BeginPanel("##save-recovery-details",{0,0},true,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse,true)){
        static constexpr std::array titles{"Portable Worlds (RSSaves)","Character Snapshots","World Snapshots","Save & World Cleanup Log","Backup Settings"};
        ImGui::SeparatorText(titles[static_cast<std::size_t>(std::clamp(Section,0,4))]);
        renderActive();
    }
    PS::HelpyImGuiTheme::EndPanel();
    ImGui::PopID();
    ImGui::PopStyleColor();
}
}
