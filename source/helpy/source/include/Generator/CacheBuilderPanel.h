#pragma once
#include "Generator/HelpyTextInput.h"
#include "Generator/HelpyMenu.h"
#include "Runtime/HelpyModCacheBuilder.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Core/HelpyEnvironment.h"
#include "Core/HelpyPreviewHooks.h"
#include <commdlg.h>
#include <shlobj.h>
#include <array>
#include <map>

namespace PS::CacheBuilderPanel {
using Json=nlohmann::json;namespace fs=std::filesystem;
inline bool Requested=false,SelectedTab=false,CreationVisible=false,SelectInstalled=false;
inline std::string Owner,Notice;
inline fs::path Root,Folder;
inline std::vector<fs::path> Inputs;
inline int Platform=0;
inline std::map<std::string,std::array<char,2049>> Fields;
inline constexpr std::array Keys{"ModID","Name","Author","Version","Nickname","Build","Website","NexusModID","NexusFileID","Description","Banner"};
// ID.txt fields: the first four are shown; the rest sit under "More details".
inline constexpr size_t RequiredKeys=4;
inline bool MoreDetails=false;
inline const char* FieldLabel(std::string_view key){
    return key=="ModID"?"Mod ID":key=="NexusModID"?"Nexus mod ID":key=="NexusFileID"?"Nexus file ID":key=="Nickname"?"Short name":key.data();
}
inline void FieldRows(size_t first,size_t last){
    const auto& t=HelpyImGuiTheme::Current;
    if(!ImGui::BeginTable("##id-fields",2,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_NoSavedSettings))return;
    ImGui::TableSetupColumn("label",ImGuiTableColumnFlags_WidthFixed,t.X(108));ImGui::TableSetupColumn("value",ImGuiTableColumnFlags_WidthStretch);
    for(size_t i=first;i<last;++i){const auto* key=Keys[i];ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextUnformatted(FieldLabel(key));ImGui::PopStyleColor();
        ImGui::TableNextColumn();ImGui::SetNextItemWidth(-1);ImGui::PushID(key);HelpyTextInput::InputText("##field",Fields[key].data(),Fields[key].size());ImGui::PopID();}
    ImGui::EndTable();
}
#if defined(HELPY_PREVIEW)
inline int PreviewTab=-1;
#endif
inline void FocusInstalled(const Json& snapshot,const Json& row){Root=fs::u8path(snapshot.value("Root",std::string{}));Folder=fs::u8path(row.value("Folder",std::string{}));Owner=row.value("Name",std::string{});SelectedTab=false;SelectInstalled=true;Requested=true;Notice.clear();}
inline void AddInput(const fs::path& path){
    if(Inputs.size()>=64){Notice="Choose at most 64 inputs.";return;}
    std::error_code error;if(!fs::exists(path,error)){Notice="That source is unavailable.";return;}
    if(std::find(Inputs.begin(),Inputs.end(),path)==Inputs.end())Inputs.push_back(path);
    if(!Fields["ModID"][0]){auto name=(fs::is_directory(path,error)?path.filename():path.stem()).string();for(auto& c:name)if(!std::isalnum(static_cast<unsigned char>(c))&&c!='_'&&c!='-'&&c!=' ')c='_';std::snprintf(Fields["ModID"].data(),129,"%s",name.c_str());}
}
inline bool DropTarget(){return CreationVisible;}
inline void ChooseFiles(){
    wchar_t buffer[32768]{};OPENFILENAMEW picker{sizeof(picker)};picker.hwndOwner=GetActiveWindow();picker.lpstrFile=buffer;picker.nMaxFile=32768;
    picker.lpstrFilter=L"Mod sources (*.zip;*.7z;*.pak;*.utoc;*.ucas;*.png)\0*.zip;*.7z;*.pak;*.utoc;*.ucas;*.png\0\0";
    picker.Flags=OFN_EXPLORER|OFN_ALLOWMULTISELECT|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST;
    if(GetOpenFileNameW(&picker)){const fs::path first(buffer);const auto* next=buffer+wcslen(buffer)+1;if(!*next)AddInput(first);else while(*next){AddInput(first/next);next+=wcslen(next)+1;}}
}
inline void ChooseFolder(){BROWSEINFOW picker{};picker.hwndOwner=GetActiveWindow();picker.lpszTitle=L"Choose a RuneSchema loader folder or UE4SS mod folder";picker.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;
    if(auto* item=SHBrowseForFolderW(&picker)){wchar_t path[32768]{};if(SHGetPathFromIDListW(item,path))AddInput(path);CoTaskMemFree(item);}}
inline void Dependencies(){
    if(ImGui::CollapsingHeader("Dependencies")){
        auto& setting=HelpyImGuiTheme::Current.autoInstallAuthoringDotNet;
        if(HelpyImGuiTheme::Toggle("Set up authoring .NET automatically when missing",&setting))HelpyImGuiTheme::SaveCurrent();
        ImGui::TextWrapped("Uses an existing .NET 10 SDK first. Otherwise, the builder downloads Microsoft's SDK, verifies its SHA-512 checksum, and installs a private copy under RuneSchema/core/tools in AppData. No system PATH changes. First use also restores the locked archive/asset-reader dependencies.");
        ImGui::TextWrapped("Installed-mod PAK indexing runs in a separate, lower-priority reader, with the game open or closed. Inputs stay read-only; existing cache remains available until publication. Creation and packaging still require an inactive installation. No code from your input mod is run by this tool.");
    }
}
inline void Render(const Json& snapshot,const Json& rows){
    const auto& t=HelpyImGuiTheme::Current;CreationVisible=false;
    if(HelpyModCacheBuilder::CurrentBatch().Active&&!HelpyModCacheBuilder::Current().Owner.empty()){Owner=HelpyModCacheBuilder::Current().Owner;Folder=HelpyModCacheBuilder::Current().Cache.parent_path();}
    ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextWrapped("Build an installed mod's cache, or package archives and loose folders into a ready-to-install RuneSchema ZIP.");ImGui::PopStyleColor();
    int wanted=SelectInstalled?0:-1;
#if defined(HELPY_PREVIEW)
    if(PreviewTab>=0)wanted=PreviewTab;
#endif
    int tab=wanted>=0?wanted:SelectedTab?1:0;constexpr std::array labels{"Installed","Creation"};
    HelpyMenu::Tabs("cache-builder",labels,tab);SelectedTab=tab==1;SelectInstalled=false;
    ImGui::PushID(tab);
    const auto available=ImGui::GetContentRegionAvail();const bool stacked=available.x<t.X(640);
    const float left=std::max(1.f,stacked?available.x:(available.x-ImGui::GetStyle().ItemSpacing.x)*.52f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::GetStyleColorVec4(ImGuiCol_ChildBg));
    if(HelpyImGuiTheme::BeginPanel("##cache-builder-input",{left,stacked?std::max(t.Y(140),available.y*.55f):0},true,0,true)){
        ImGui::BeginDisabled(HelpyModCacheBuilder::Current().Running||HelpyModCacheBuilder::CurrentBatch().Active);
        if(!SelectedTab){
            if(HelpyImGuiTheme::BeginCard("##installed-card","Installed mod","Reads the mod's cooked files, reuses unchanged entries and publishes its cache. The previous cache stays if anything fails.")){
                ImGui::SetNextItemWidth(-1);
                if(ImGui::BeginCombo("##cache-installed-mod",Owner.empty()?"Choose installed mod":Owner.c_str())){
                    if(rows.is_array())for(const auto& row:rows)if(row.value("Present",false)&&ImGui::Selectable(row.value("Name",std::string{}).c_str(),Owner==row.value("Name",std::string{})))FocusInstalled(snapshot,row);
                    ImGui::EndCombo();
                }
                if(!Folder.empty()){ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextWrapped("%s",Folder.string().c_str());ImGui::PopStyleColor();}
                ImGui::BeginDisabled(Folder.empty());
                if(HelpyImGuiTheme::SoftButton("Start cache build",{-1,0}))HelpyModCacheBuilder::StartInstalled(Root,Folder,Owner,t.autoInstallAuthoringDotNet);
                ImGui::EndDisabled();
            }HelpyImGuiTheme::EndCard();
        }else{
            CreationVisible=true;
            if(HelpyImGuiTheme::BeginCard("##sources-card","Sources","Drop a .zip or .7z, a RuneSchema or UE4SS mod folder, or loose PAK files here.")){
                if(HelpyImGuiTheme::SoftButton("Add files..."))ChooseFiles();ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Add folder..."))ChooseFolder();
                if(!Inputs.empty()){ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Clear"))Inputs.clear();}
                for(size_t i=0;i<Inputs.size();++i){ImGui::PushID(static_cast<int>(i));if(ImGui::SmallButton("x")){Inputs.erase(Inputs.begin()+i);ImGui::PopID();break;}
                    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Remove");ImGui::SameLine();ImGui::TextWrapped("%s",Inputs[i].filename().string().c_str());
                    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("%s",Inputs[i].string().c_str());ImGui::PopID();}
            }HelpyImGuiTheme::EndCard();
            if(HelpyImGuiTheme::BeginCard("##id-card","ID.txt","Mod ID and Author are required.")){
                FieldRows(0,RequiredKeys);
                HelpyImGuiTheme::Toggle("More details",&MoreDetails);
                if(MoreDetails)FieldRows(RequiredKeys,Keys.size());
            }HelpyImGuiTheme::EndCard();
            if(HelpyImGuiTheme::BeginCard("##package-card","Package","A ready-to-install ZIP goes to Downloads. Your original files are left untouched.")){
                ImGui::SetNextItemWidth(-1);ImGui::Combo("##package-platform",&Platform,"Steam / Epic / Server (Win64)\0Game Pass (WinGDK)\0");
                if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("The ZIP holds Binaries/ and Content/ roots, ID.txt, the rebuilt cache and Content/Paks/~mods/runeschema.txt. Native UE4SS DLL mods keep their ue4ss/Mods path and produce a warning.");
                ImGui::BeginDisabled(Inputs.empty()||!Fields["ModID"][0]||!Fields["Author"][0]);
                if(HelpyImGuiTheme::SoftButton("Create package",{-1,0})){
                    Json metadata=Json::object();for(const auto* key:Keys)metadata[key]=Fields[key].data();
                    HelpyModCacheBuilder::StartCreation(Inputs,metadata,Platform?"WinGDK":"Win64",t.autoInstallAuthoringDotNet);
                }ImGui::EndDisabled();
            }HelpyImGuiTheme::EndCard();
        }
        ImGui::EndDisabled();Dependencies();if(!Notice.empty())ImGui::TextWrapped("%s",Notice.c_str());
    }PS::HelpyImGuiTheme::EndPanel();if(!stacked)ImGui::SameLine();
    if(HelpyImGuiTheme::BeginPanel("##cache-builder-progress",{0,stacked?std::max(t.Y(140),ImGui::GetContentRegionAvail().y):0},true,0,true)){
        const auto& job=HelpyModCacheBuilder::Current();
        ImGui::PushStyleColor(ImGuiCol_Text,t.accentHover);ImGui::TextUnformatted("Progress");ImGui::PopStyleColor();
        const auto& batch=HelpyModCacheBuilder::CurrentBatch();
        if(batch.Total)ImGui::TextWrapped("Enabled mods: %u total · %u completed · %u failed · %u skipped",batch.Total,batch.Completed,batch.Failed,batch.Skipped);
        if(!job.Owner.empty())ImGui::TextWrapped("%s",job.Owner.c_str());
        // Idle: one quiet line instead of an empty 0% bar.
        const bool working=job.Running||batch.Active||job.Percent>0;
        if(working){ImGui::TextWrapped("%s",job.Stage.c_str());ImGui::ProgressBar(job.Percent/100.f,{-1,0});}
        else{ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextWrapped("%s",SelectedTab?"Add sources, fill in ID.txt, then create the package.":"Choose an installed mod, then start the build.");ImGui::PopStyleColor();}
        if((job.Running||batch.Active)&&!job.Repair){
            const bool paused=batch.Paused||job.State=="Paused"||job.State=="Pausing";
            if(HelpyImGuiTheme::SoftButton(paused?"Resume":"Pause"))HelpyModCacheBuilder::Control(paused?"run":"pause");ImGui::SameLine();
            ImGui::BeginDisabled(job.State=="Stopping");if(HelpyImGuiTheme::SoftButton("Stop"))HelpyModCacheBuilder::Control("stop");ImGui::EndDisabled();
            ImGui::SameLine();ImGui::TextDisabled("(?)");if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Pause and Stop wait for safe checkpoints. An SDK restore/build or a single asset decode can finish its current step first. Final publication completes as one operation.");
        }
        if(!job.Output.empty()){ImGui::TextUnformatted("Output");ImGui::TextWrapped("%s",job.Output.string().c_str());if(HelpyImGuiTheme::SoftButton("Open output folder"))ShellExecuteW(nullptr,L"open",job.Output.parent_path().c_str(),nullptr,nullptr,SW_SHOWNORMAL);}
        if(!job.Job.empty()&&HelpyImGuiTheme::SoftButton("Open job logs"))ShellExecuteW(nullptr,L"open",job.Job.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        if(!job.Job.empty()&&HelpyImGuiTheme::SoftButton("Open previous caches")){const auto backups=job.Job.parent_path()/"backups";if(std::filesystem::is_directory(backups))ShellExecuteW(nullptr,L"open",backups.c_str(),nullptr,nullptr,SW_SHOWNORMAL);else Notice="No previous cache backups have been saved yet.";}
        for(const auto& warning:job.Warnings){ImGui::PushStyleColor(ImGuiCol_Text,t.warning);ImGui::TextWrapped("%s",warning.c_str());ImGui::PopStyleColor();}
        if(batch.Total&&ImGui::CollapsingHeader("Batch results"))for(const auto& result:batch.Results)ImGui::TextWrapped("%s",result.c_str());
    }
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MenuTabs["cache-builder-progress"]=HelpyPreviewHooks::WindowRect();
#endif
    PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::CacheBuilderCreation=SelectedTab;
#endif
    ImGui::PopID();
}
}
