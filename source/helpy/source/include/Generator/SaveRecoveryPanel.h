#pragma once
#include "Generator/HelpyTextInput.h"
#include "SaveWorldBackups.h"
#include "RSSavesWorldStore.h"
#include "RSSavesWorldSettings.h"
#include "Core/ProcessExitFuture.h"
#include "Core/HelpyEnvironment.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Generator/HelpyMenu.h"
#include "Core/HelpyGameProcess.h"
#include "Runtime/PluginRuntimeServices.h"
#include <shellapi.h>
#include <set>

namespace PS::SaveRecoveryPanel {
using HelpyGameProcess::GameStopped;
namespace fs=std::filesystem;using Json=nlohmann::json;
struct Row {SaveBackups::Entry Backup;bool World=false;std::string Slot;fs::path Target;std::string RequestState;bool ModeLoaded=false;std::uint32_t SurvivalDifficulty=0,HardcoreState=0;};
struct Data {std::vector<Row> Rows;std::vector<RSSavesWorldStore::WorldSummary> PortableWorlds;std::map<std::string,fs::path> SteamWorldFiles;bool Stopped=false,Automatic=false,WorldRecovery=false;std::string Runtime,Status;};
inline Data Current;inline ProcessExitFuture<Data> Work;inline bool Initialized=false,Confirm=false;
inline int Section=0; // 0=Portable Worlds, 1=Character Snapshots, 2=World Snapshots, 3=Backup Settings
inline std::chrono::steady_clock::time_point NextStopCheck{};
inline std::string Platform,Selected,SelectedPortable,Status;inline char Query[257]{},PortableQuery[257]{},PortableTargetSlot[181]{};inline int NarrowSection=0,PortableBackupIndex=0,PortableDetailTab=0;
inline std::string WorldEditSlot,WorldEditError;inline fs::path WorldEditPath;inline RSSavesWorldSettings::WorldConfig WorldEditDraft{};inline char WorldNameDraft[129]{},WorldSettingsFilter[129]{};inline bool WorldEditDirty=false,WorldEditAutoCustom=true;
#if defined(HELPY_PREVIEW)
inline fs::path PreviewRoot;
#endif
inline fs::path Root(){
#if defined(HELPY_PREVIEW)
    if(!PreviewRoot.empty())return PreviewRoot;
#endif
    return RuneSchemaData::Directory();
}
inline std::string DefaultPlatform(){using K=HelpyEnvironment::Kind;switch(HelpyEnvironment::Current){case K::Steam:return "steam";case K::Epic:return "epic";case K::GamePass:return "gamepass";case K::Dedicated:return "server";default:return {};}}
inline fs::path WorldRoot(const std::string& runtime){
    if(runtime!="server")return RuneSchemaData::GameSavedDirectory()/"SaveGames";
    const auto binaries=HostServices::ModDirectory().parent_path().parent_path().parent_path();
    auto name=binaries.filename().wstring();for(auto& c:name)c=towlower(c);
    if(name!=L"win64"||binaries.parent_path().filename()!=L"Binaries")throw std::runtime_error("Open the dedicated server's own Helpy to recover its worlds");
    return binaries.parent_path().parent_path()/"Saved/SaveGames";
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
    try{const auto worldsRoot=RSSavesWorldStore::DefaultRoot();if(!worldsRoot.empty())data.PortableWorlds=RSSavesWorldStore::ListWorlds(worldsRoot);}catch(...){}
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
                        RSSavesWorldStore::InspectSpudStats(entry.path(),*it);
                    }
                }else{
                    RSSavesWorldStore::WorldSummary local;
                    local.Slot=slot;
                    local.MirrorFile=entry.path();
                    std::error_code szEc;
                    local.Bytes=entry.file_size(szEc);
                    local.LastReason="Local Steam save";
                    RSSavesWorldStore::InspectSpudStats(entry.path(),local);
                    if(local.StatsLoaded)data.PortableWorlds.push_back(std::move(local));
                }
            }
        }
    }catch(...){}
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
    data.Status="Found "+std::to_string(data.Rows.size())+" save snapshots and "+std::to_string(data.PortableWorlds.size())+" world(s).";return data;
}
inline bool Busy(){return Work.valid();}
template<class F> inline void Start(F action){if(Busy())return;Work=std::async(std::launch::async,std::move(action));}
inline void Refresh(){if(Platform.empty())return;const auto root=Root();const auto runtime=Platform;Initialized=true;Confirm=false;Status="Reading backup metadata...";Start([root,runtime]{return Scan(root,runtime);});}
inline void Poll(){if(!Work.valid()||Work.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;try{Current=Work.get();Status=Current.Status;WorldEditSlot.clear();}catch(const std::exception& error){Status=error.what();}}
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
inline void LoadWorldEditDraft(const RSSavesWorldStore::WorldSummary& w){
    WorldEditSlot=w.Slot;
    WorldEditPath=ActiveWorldSavPath(w);
    WorldEditDirty=false;
    WorldEditError.clear();
    WorldEditDraft={};
    try{
        WorldEditDraft=RSSavesWorldSettings::ReadWorldSettings(WorldEditPath);
    }catch(const std::exception& err){
        WorldEditError=err.what();
    }
    if(WorldEditDraft.WorldName.empty())WorldEditDraft.WorldName=w.WorldName.empty()?w.Slot:w.WorldName;
    std::snprintf(WorldNameDraft,sizeof(WorldNameDraft),"%s",WorldEditDraft.WorldName.c_str());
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
        if(HelpyImGuiTheme::SoftButton("Reload world configuration"))LoadWorldEditDraft(w);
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
        ImGui::TextDisabled("World Mode");
        struct ModeOpt{const char* Label;int IconIdx;std::uint32_t Diff;std::uint32_t Hardcore;};
        static constexpr std::array<ModeOpt,5> modeOpts{{
            {"Standard",0,0,1},
            {"Hard",0,1,1},
            {"Creative",1,2,1},
            {"Custom",2,3,1},
            {"Hardcore",3,0,2},
        }};
        for(std::size_t i=0;i<modeOpts.size();++i){
            const auto& opt=modeOpts[i];
            const bool active=(opt.Hardcore>=2)
                ?(WorldEditDraft.HardcoreState>=2)
                :(WorldEditDraft.HardcoreState<2&&WorldEditDraft.SurvivalDifficulty==opt.Diff);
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
            const float padL=theme.X(22.f);
            const ImVec2 btnPos=ImGui::GetCursorScreenPos();
            const std::string btnText=std::string("     ")+opt.Label;
            if(HelpyImGuiTheme::SoftButton(btnText.c_str())){
                if(opt.Hardcore>=2){
                    WorldEditDraft.HardcoreState=2;
                }else{
                    WorldEditDraft.HardcoreState=1;
                    WorldEditDraft.SurvivalDifficulty=opt.Diff;
                }
                WorldEditDirty=true;
            }
            const float btnH=ImGui::GetItemRectSize().y;
            const float ic=theme.Y(15.f);
            DrawWorldModeIcon(ImGui::GetWindowDrawList(),opt.IconIdx,{btnPos.x+theme.X(7.f),btnPos.y+(btnH-ic)*.5f},ic,theme);
            (void)padL;
            ImGui::PopID();
            if(active){
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(2);
            }
        }
        if(WorldEditDraft.HardcoreState==3||WorldEditDraft.HardcoreState==4){
            ImGui::TextDisabled("Current Hardcore status: %s",FormatDifficulty(WorldEditDraft.SurvivalDifficulty,WorldEditDraft.HardcoreState));
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Restore Active Hardcore")){
                WorldEditDraft.HardcoreState=2;
                WorldEditDirty=true;
            }
        }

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
                const std::string hay=std::string(def.Name)+" "+def.Tag+" "+def.Category;
                if(!filterLower.empty()&&LiveLog::Lower(hay).find(filterLower)==std::string::npos)continue;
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
                const std::string hay=std::string(def.Name)+" "+def.Tag+" "+def.Category;
                if(!filterLower.empty()&&LiveLog::Lower(hay).find(filterLower)==std::string::npos)continue;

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
            for(const auto& w:Current.PortableWorlds){
                const std::string display=w.WorldName.empty()?w.Slot:w.WorldName;
                const char* modeText=w.StatsLoaded?FormatDifficulty(w.SurvivalDifficulty,w.HardcoreState):"Standard";
                const int modeIdx=w.StatsLoaded?WorldModeIndex(w.SurvivalDifficulty,w.HardcoreState):0;
                const std::string hay=display+" "+w.Slot+" "+modeText+" "+w.OwnerName+" "+w.LastSavedBy+" "+w.MapName+" "+w.WorldGuid;
                if(*PortableQuery&&LiveLog::Lower(hay).find(LiveLog::Lower(PortableQuery))==std::string::npos)continue;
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
                        ImGui::Spacing();
                        if(HelpyImGuiTheme::SoftButton("Edit World Settings"))PortableDetailTab=1;
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Transfer / Backups"))PortableDetailTab=2;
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
                                const auto saveGames=WorldRoot("steam");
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
                        ImGui::TextDisabled("Tip: To move a Steam world to Game Pass, pick or create a matching slot in Game Pass, queue it above, load that world once, and save.");
                    }PS::HelpyImGuiTheme::EndPanel();
                }
            }else ImGui::TextWrapped("Select a world on the left to inspect its building count, explored progress, edit world settings, or transfer between Steam and Game Pass.");
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(table)ImGui::EndTable();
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
            for(const auto& row:Current.Rows){
                if(worldsOnly!=row.World)continue;
                const auto haystack=row.Backup.Name+" "+row.Backup.Guid+" "+row.Slot;
                if(*Query&&LiveLog::Lower(haystack).find(LiveLog::Lower(Query))==std::string::npos)continue;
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
                if(HelpyImGuiTheme::BeginCenteredModal("Confirm save recovery",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
                    ImGui::TextWrapped("Restore %s from %s? The current save is backed up before any replacement. Reacquire required mods yourself.",row->Backup.Name.c_str(),row->Backup.CreatedUtc.empty()?"this older snapshot":row->Backup.CreatedUtc.c_str());
                    ImGui::Checkbox("I have reviewed the selected save and required mods",&Confirm);ImGui::BeginDisabled(!Confirm||Busy());
                    if(ImGui::Button("Restore")){Restore(*row);ImGui::CloseCurrentPopup();}ImGui::EndDisabled();ImGui::SameLine();if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
                }
            }else ImGui::TextWrapped("Select a snapshot on the left to review its save identity, backup reason, and active mod record.");
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(table)ImGui::EndTable();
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
    ImGui::TextWrapped("RSSaves stores portable character mirrors, world mirrors (up to 5 rolling backups), kept removed items/skills/unlocks/buildings, and your PC-wide Vault under %%LOCALAPPDATA%%\\RSDragonwilds\\RuneSchema\\RSSaves.");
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
    const std::array<const char*,4> labels{portableLabel.c_str(),charLabel.c_str(),worldLabel.c_str(),"Backup Settings"};

    auto renderActive=[&]{
        switch(Section){
        case 0:RenderPortableWorldsPane();break;
        case 1:RenderSnapshotsPane(false);break;
        case 2:RenderSnapshotsPane(true);break;
        case 3:RenderBackupSettingsPane();break;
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
        static constexpr std::array titles{"Portable Worlds (RSSaves)","Character Snapshots","World Snapshots","Backup Settings"};
        ImGui::SeparatorText(titles[static_cast<std::size_t>(std::clamp(Section,0,3))]);
        renderActive();
    }
    PS::HelpyImGuiTheme::EndPanel();
    ImGui::PopID();
    ImGui::PopStyleColor();
}
}
