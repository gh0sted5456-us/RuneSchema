#pragma once
#include "Core/ProcessExitFuture.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Core/HelpyIconPack.h"
#include "Core/HelpyCacheOwnership.h"
#include "Core/HelpyModIconPacks.h"
#include "Core/HelpyTaskbar.h"
#include "Generator/HelpyWindowChrome.h"
#include "Generator/HelpyBackgrounds.h"
#include "Generator/SourceBanners.h"
#include "Generator/HelpyLoadingIndicator.h"
#include "Generator/ItemIconCache.h"
#include "Generator/LazyCatalog.h"
#include "Runtime/HostServices.h"
#include "Runtime/HelpyDownloads.h"
#include "Core/HelpyEnvironment.h"
#include "Core/IconCacheBuild.h"
#include "Core/HelpyPreviewHooks.h"
#include <commdlg.h>
#include <shellapi.h>
#pragma comment(lib,"comdlg32.lib")

namespace PS::HelpyIconPacks {
inline PS::ProcessExitFuture<HelpyIconPack::Result> Worker;
inline HelpyIconPack::Progress Progress;
inline std::string Status;
inline bool Importing=false;
inline bool ServerDisplayOnly=true;
inline bool Open=false,Detached=false,Advanced=false;
inline HelpyWindowChrome::State Chrome;
inline std::filesystem::path ActiveFile,LastFile;
inline bool LastOperationOK=false;
inline bool Packaged=false;
inline bool CompletionNotify=false;
inline uint64_t ReferencesRevision=0;
inline std::string PackagedKey;
inline std::chrono::steady_clock::time_point NextPackaged{};
inline std::function<bool(const nlohmann::json&,nlohmann::json&)> RemoteBuild;
inline nlohmann::json BuildState=nlohmann::json::object();
inline std::string SelectedSource;
inline std::filesystem::path PendingBuildExport;
inline std::filesystem::path PendingDownload;
inline std::string PendingBuildSource;
inline std::chrono::steady_clock::time_point NextBuildRead{};
inline bool BuildWasVisible=false;
inline bool Building(){return BuildState.value("Active",false);}
inline bool Busy(){return Worker.valid();}
inline bool RefreshNative(const std::string& item,const std::string& source){
    if(!RemoteBuild||Busy()||Building())return false;
    nlohmann::json reply;
    if(!RemoteBuild({{"Action","IconCacheRefreshStart"},{"Item",item},{"Source",source}},reply)||!reply.value("Accepted",false)){
        Status="Live icon refresh could not start.";CompletionNotify=true;return false;
    }
    BuildState={{"Active",true},{"Stage","Queued"},{"Refresh",true}};NextBuildRead={};
    Status=item.empty()?"Refreshing this mod's icons from the game.":"Refreshing the selected item's icon from the game.";
    CompletionNotify=true;return true;
}
inline PS::ProcessExitFuture<std::pair<nlohmann::json,nlohmann::json>> BuildPollWorker;
inline void PollBuild(){
    if(BuildPollWorker.valid()&&BuildPollWorker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{
            auto [reply,manifest]=BuildPollWorker.get();
            if(reply.is_object()){
                const bool active=Building()||!PendingBuildExport.empty();
                if(active&&BuildState.value("Refresh",false)&&!reply.value("Active",false)){
                    const auto stage=reply.value("Stage",std::string{});
                    if(manifest.is_object()&&manifest.value("Sequence",uint64_t{})==reply.value("Sequence",uint64_t{})){
                        if(manifest.contains("RefreshedIcons")&&manifest["RefreshedIcons"].is_array()&&!manifest["RefreshedIcons"].empty())
                            ItemIconCache::InvalidateIcons(manifest["RefreshedIcons"].get<std::vector<std::string>>());
                        if(manifest.contains("ItemIcons"))LazyCatalog::RecordNativeIcons(manifest["ItemIcons"]);
                    }
                    if(stage=="Complete")Status="Live icon refresh finished.";
                    else if(stage=="Completed with failures")Status="Live icon refresh finished with failures. See Icon Cache for details.";
                    else Status=reply.value("Error",std::string("Live icon refresh stopped."));
                    CompletionNotify=true;
                }
                BuildState=std::move(reply);
            }
        }catch(...){}
    }
    const bool visible=Open&&!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::IconCache);
    const bool opened=visible&&!BuildWasVisible;BuildWasVisible=visible;
    const bool active=Building()||!PendingBuildExport.empty();
    if(!RemoteBuild||BuildPollWorker.valid()||(!visible&&!active))return;
    const auto now=std::chrono::steady_clock::now();if(!opened&&now<NextBuildRead)return;
    NextBuildRead=now+std::chrono::milliseconds(active?500:4000);
    const auto remote=RemoteBuild;const bool wantRefreshManifest=active&&BuildState.value("Refresh",false);
    BuildPollWorker=std::async(std::launch::async,[remote,wantRefreshManifest]() -> std::pair<nlohmann::json,nlohmann::json> {
        nlohmann::json reply,manifest;
        if(!remote({{"Action","IconCacheBuildRead"}},reply)||!reply.is_object())return {};
        if(wantRefreshManifest&&!reply.value("Active",false)){
            remote({{"Action","IconCacheBuildRead"},{"IncludeManifest",true}},manifest);
        }
        return {std::move(reply),std::move(manifest)};
    });
}
inline bool Start(const std::filesystem::path& file,bool importing,const nlohmann::json& coverage=nlohmann::json::object(),bool nativeArtworkFallback=false){
    if(Busy()||Building()||SourceBanners::Busy()){Status="Wait for the active cache/artwork operation to finish.";return false;}
    try{
        const auto extension=HelpyCacheSources::Lower(file.extension().string());
        if(extension!=".rsmk-icons"&&extension!=".rsmk-cache")throw std::runtime_error("[RS-CACHE-002] Choose a .rsmk-cache bundle or legacy .rsmk-icons pack.");
        const auto limit=HelpyRuntimePreferences::IconCacheLimitMB.load();if(limit<=0)throw std::runtime_error("Enable Keep icons between launches before using shared packs.");
        const auto snapshot=HelpySourceCache::Current;const auto root=HostServices::ModDirectory(),cache=HelpySourceCache::Directory(false);
        Progress.Cancel=false;Progress.Begin(HelpyIconPack::Phase::Discover);Importing=importing;Packaged=false;CompletionNotify=false;ActiveFile=file;LastOperationOK=false;
        const auto source=SelectedSource;
        const auto policy=HelpyIconPack::ImportPolicy::Presentation;
        const auto journal=HostServices::CacheDirectory()/"journal";
        Worker=std::async(std::launch::async,[file,root,cache,snapshot,limit,importing,source,policy,coverage,journal]{
            const auto& verified=snapshot;
            return importing?HelpyIconPack::Import(file,root,cache,verified,uint64_t(limit)*1024*1024,Progress,policy,source):HelpyIconPack::Export(file,root,cache,verified,Progress,source,coverage,CacheBundleStore::Collect(cache,root,journal,verified,true),true);
        });Status=importing?"Processing cache and assigning item/artwork relationships...":"Exporting the current cache snapshot...";return true;
    }catch(const std::exception& error){Status=error.what();return false;}
}
inline void Poll(){PollBuild();
    if(PendingDownload.empty())PendingDownload=HelpyDownloads::TakeBaseCache();
    if(!PendingDownload.empty()&&!Busy()&&!Building()&&!SourceBanners::Busy()&&HelpyRuntimePreferences::IconCacheLimitMB.load()>0){
        {const auto savedSource=SelectedSource;SelectedSource.clear();const bool started=Start(PendingDownload,true,nlohmann::json::object(),true);SelectedSource=savedSource;if(started)PendingDownload.clear();}
    }
    if(!PendingBuildExport.empty()&&!Building()){
        const auto file=PendingBuildExport;
        const auto stage=BuildState.value("Stage",std::string{});
        if(stage=="Complete"||stage=="Completed with failures"){
            nlohmann::json coverage;
            if(RemoteBuild&&RemoteBuild({{"Action","IconCacheBuildRead"},{"IncludeManifest",true}},coverage)
                &&coverage.value("Sequence",uint64_t{})==BuildState.value("Sequence",uint64_t{})){
                const auto selected=SelectedSource;SelectedSource=PendingBuildSource;const bool started=Start(file,false,coverage);SelectedSource=selected;if(started){PendingBuildExport.clear();PendingBuildSource.clear();}
            }else{PendingBuildExport.clear();Status="Build coverage could not be retrieved. Retry Export; cached icons are retained.";}
        }
        else {PendingBuildExport.clear();Status="Build/export stopped; completed thumbnails remain cached. No incomplete export was started.";}
    }
    if(!Worker.valid()||Worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    try{const auto result=Worker.get();Status=result.Message;CompletionNotify=!Packaged||HelpyModIconPacks::NotifyAutomatic(result);if(!Packaged){LastFile=ActiveFile;LastOperationOK=true;}if(Importing&&result.Imported){ItemIconCache::InvalidateIcons(result.ChangedIcons);if(ItemIconCache::RemoteResetAccounting)ItemIconCache::RemoteResetAccounting();}
        if(Importing&&(result.RecordsImported||result.MapImported||result.MetadataImported)){if(RemoteBuild){nlohmann::json ignored;RemoteBuild({{"Action","CacheBundleImported"}},ignored);}++ReferencesRevision;}
        if(Importing&&!Packaged){if(result.Imported||result.Unchanged||result.RecordsImported||result.MapImported)HelpyDownloads::ReleaseImportedPack(ActiveFile);HelpyDownloads::CacheApplied(Status);}}
    catch(const HelpyCacheOwnership::Unavailable& error){
        Status=error.what();CompletionNotify=!Packaged;
        if(Packaged){PackagedKey.clear();NextPackaged=std::chrono::steady_clock::now()+std::chrono::seconds(2);}
    }
    catch(const std::exception& error){Status=error.what();CompletionNotify=true;} // Last-good images and records remain usable on failed validation.
}
inline void PollPackaged(){
    if(Busy()||Building()||!PendingBuildExport.empty()||std::chrono::steady_clock::now()<NextPackaged)return;
    const auto limit=HelpyRuntimePreferences::IconCacheLimitMB.load();if(limit<=0)return;
    const auto snapshot=HelpySourceCache::Current;
    const auto packagedSig=snapshot.Key+"|"+std::to_string(HelpySourceCache::Revision);
    if(!PackagedKey.empty()&&PackagedKey==packagedSig)return;
    PackagedKey=packagedSig;
    NextPackaged=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    const auto root=HostServices::ModDirectory(),cache=HelpySourceCache::Directory(false),shared=RuneSchemaData::Directory()/"core"/"cache";
    Progress.Cancel=false;Progress.Begin(HelpyIconPack::Phase::Discover);Importing=true;Packaged=true;CompletionNotify=false;
    const auto ownership=RemoteBuild;
    Worker=std::async(std::launch::async,[root,cache,shared,snapshot,limit,ownership]{
        return HelpyModIconPacks::ImportAll(root,cache,snapshot,uint64_t(limit)*1024*1024,Progress,shared,true);
    });
}
inline void Shutdown() noexcept {PendingBuildExport.clear();Progress.Cancel=true;if(RemoteBuild)try{nlohmann::json ignored;RemoteBuild({{"Action","IconCacheBuildCancel"}},ignored);}catch(...){}if(BuildPollWorker.valid())try{(void)BuildPollWorker.get();}catch(...){}if(Worker.valid())try{(void)Worker.get();}catch(...){};}
inline void Choose(bool importing,bool buildFirst=false){
    wchar_t file[32768]{};if(!importing){const auto name=SelectedSource.empty()?std::wstring(L"Helpy content cache.rsmk-cache"):std::filesystem::path(SelectedSource.substr(SelectedSource.find_last_of('/')+1)+".rsmk-cache").wstring();wcscpy_s(file,name.c_str());}
    OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=GetActiveWindow();dialog.lpstrFile=file;dialog.nMaxFile=32768;
    dialog.lpstrFilter=importing?L"Helpy cache or legacy icons\0*.rsmk-cache;*.rsmk-icons\0\0":L"Helpy cache bundle (*.rsmk-cache)\0*.rsmk-cache\0\0";dialog.lpstrDefExt=L"rsmk-cache";
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(importing?OFN_FILEMUSTEXIST:OFN_OVERWRITEPROMPT);
    if(importing?GetOpenFileNameW(&dialog):GetSaveFileNameW(&dialog)){
        if(buildFirst){
            if(Busy()||Building()||!RemoteBuild){Status="Wait for the active cache operation to finish.";return;}
            nlohmann::json reply;
            if(RemoteBuild({{"Action","IconCacheBuildStart"},{"Source",SelectedSource}},reply)&&reply.value("Accepted",false)){
                PendingBuildExport=file;PendingBuildSource=SelectedSource;BuildState={{"Active",true},{"Stage","Queued"}};NextBuildRead={};
                ActiveFile=file;LastOperationOK=false;Status="Building missing icons, then exporting. Any incomplete coverage will be reported as warnings.";
            }else Status="Registered icon capture could not start. No export was written.";
        }else Start(file,importing);
    }
}
inline void ChooseTaglines(bool importing){
    if(Busy()||Building()||SourceBanners::Busy()){Status="Wait for the current cache operation.";return;}
    wchar_t file[32768]=L"taglines.json";OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=GetActiveWindow();dialog.lpstrFile=file;dialog.nMaxFile=32768;dialog.lpstrFilter=L"Helpy taglines (*.json)\0*.json\0\0";dialog.lpstrDefExt=L"json";dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(importing?OFN_FILEMUSTEXIST:OFN_OVERWRITEPROMPT);
    if(!(importing?GetOpenFileNameW(&dialog):GetSaveFileNameW(&dialog)))return;
    const auto cache=HelpySourceCache::Directory(false),root=HostServices::ModDirectory(),journal=HostServices::CacheDirectory()/"journal";const auto snapshot=HelpySourceCache::Current;const std::filesystem::path path=file;
    Importing=importing;Packaged=false;ActiveFile=path;LastOperationOK=false;CompletionNotify=false;Progress.Cancel=false;Progress.Begin(HelpyIconPack::Phase::Discover);
    Worker=std::async(std::launch::async,[path,cache,root,journal,snapshot,importing]{HelpyIconPack::Result result;
        if(importing){ItemGroupings::Import(cache,ItemGroupings::Read(path));result.MetadataImported=true;result.Message="Grouping rules imported. They apply only to matching cached items from enabled sources.";}
        else {auto rows=CacheBundleStore::Collect(cache,root,journal,snapshot,true);for(const auto& row:HelpyPresentationCache::Records(cache,CacheBundleStore::Locale()))rows.push_back(row);const auto plan=ItemGroupings::Generate(rows,ItemGroupings::Load(cache,root));const auto text=ItemGroupings::Document(plan).dump(2);if(text.size()>64*1024*1024)throw std::runtime_error("Taglines exceed cache metadata bounds.");CacheBundleIO::Publish(path,text);result.Message="Exported "+std::to_string(plan.size())+" category / family rules. No mods or gameplay data included.";}
        Progress.Stage=HelpyIconPack::Phase::Complete;return result;
    });Status=importing?"Importing grouping rules...":"Exporting combined grouping rules...";
}
// Live progress and the last result, shown at the top of the window while anything runs.
inline void RenderActivity(){
    if(HelpyDownloads::Busy()){const auto total=HelpyDownloads::BytesTotal(),done=HelpyDownloads::BytesCompleted();ImGui::ProgressBar(total?std::min(1.0f,float(done)/float(total)):-float(ImGui::GetTime()),{-1,0},"Downloading cache / assets");}
    if(!Busy()&&!HelpyDownloads::Current().Status.empty())ImGui::TextWrapped("%s",HelpyDownloads::Current().Status.c_str());
    if(Building()){
        const auto stage=BuildState.value("Stage",std::string("Queued"));const bool verifying=stage=="Verifying complete cache";const bool capture=verifying||stage=="Caching registered icons"||stage=="Checking cached icons";
        const auto done=BuildState.value(verifying?"VerifyDone":capture?"Done":"ScanDone",size_t{}),total=BuildState.value(capture?"Total":"ScanTotal",size_t{});
        const bool measurable=capture||stage=="Discovering registered icons";
        const float fraction=total&&measurable?std::min(1.0f,float(done)/float(total)):-static_cast<float>(ImGui::GetTime());ImGui::ProgressBar(fraction,{-1,0},stage.c_str());
        HelpyLoadingIndicator::HoverDetails(stage,"Source: "+SelectedSource+"\nCompleted: "+std::to_string(done)+" / "+std::to_string(total)+"\n"+BuildState.value("Error",std::string{})+"\nMatching local icons are retained; missing/changed icons are requested from the runtime.");
        if(stage=="Discovering item icons")ImGui::Text("%zu items inspected",BuildState.value("ItemRows",size_t{}));
        else if(total)ImGui::Text("%zu / %zu %s",done,total,capture?"icons":"records");
        if(stage=="More cache space needed"){
            const auto required=BuildState.value("RequiredMB",size_t{});const auto recommended=std::clamp(int(required+std::max(size_t(16),required/10)),1,16384);
            ImGui::TextWrapped("This selection needs at least %zu MB. Increase the limit to keep the full batch instead of evicting its first icons.",required);
            if(ImGui::Button(("Use "+std::to_string(recommended)+" MB and continue").c_str())){
                HelpyRuntimePreferences::IconCacheLimitMB=recommended;HelpyImGuiTheme::SaveCurrent();
            }
        }
        if(Advanced)ImGui::Text("Cached %zu · captured %zu · failed %zu",BuildState.value("CacheHits",size_t{}),BuildState.value("Captured",size_t{}),BuildState.value("Failed",size_t{}));
        if(const auto failed=BuildState.value("DiscoveryFailed",size_t{}))ImGui::Text("%zu item/building icon owners could not be inspected",failed);
        if(ImGui::SmallButton("Cancel cache build")){PendingBuildExport.clear();nlohmann::json ignored;RemoteBuild({{"Action","IconCacheBuildCancel"}},ignored);}
    }else if(BuildState.contains("Total"))ImGui::TextWrapped("%s: %zu / %zu verified icons; %zu capture failures",BuildState.value("Stage",std::string{}).c_str(),BuildState.value("Verified",size_t{}),BuildState.value("Total",size_t{}),BuildState.value("Failed",size_t{}));
    if(!Building()&&BuildState.value("DiscoveryFailed",size_t{}))ImGui::Text("Icon-owner discovery failures: %zu",BuildState.value("DiscoveryFailed",size_t{}));
    if(!BuildState.value("Error",std::string{}).empty())ImGui::TextWrapped("Warning: %s",BuildState["Error"].get_ref<const std::string&>().c_str());
    if(Busy()){
        const auto phase=Progress.Stage.load();const auto total=Progress.Total.load(),done=Progress.Done.load();const auto bytes=Progress.BytesDone.load(),byteTotal=Progress.BytesTotal.load();
        const char* label=phase==HelpyIconPack::Phase::Discover?"Finding cached icons":phase==HelpyIconPack::Phase::Verify?"Checking content sources":phase==HelpyIconPack::Phase::Validate?"Validating icons":phase==HelpyIconPack::Phase::Write?"Assigning relationships and saving cache":phase==HelpyIconPack::Phase::Commit?"Saving file":"Complete";
        const bool measurable=phase!=HelpyIconPack::Phase::Commit&&(byteTotal||total);
        const float fraction=measurable?std::min(1.0f,byteTotal?float(bytes)/float(byteTotal):float(done)/float(total)):-static_cast<float>(ImGui::GetTime());
        ImGui::ProgressBar(fraction,{-1,0},Progress.Cancel?"Cancelling safely...":label);
        HelpyLoadingIndicator::HoverDetails(label,"Source: "+SelectedSource+"\nCompleted: "+std::to_string(done)+" / "+std::to_string(total)+"\nBytes: "+std::to_string(bytes)+" / "+std::to_string(byteTotal)+"\n"+Status);
        if(total)ImGui::Text("%zu / %zu %s",std::min(done,total),total,phase==HelpyIconPack::Phase::Verify?"source files":"icons");else ImGui::Text("%zu files inspected",done);
        if(Advanced&&byteTotal)ImGui::Text("%.1f / %.1f MB",double(bytes)/(1024*1024),double(byteTotal)/(1024*1024));
        ImGui::BeginDisabled(Progress.Cancel.load());if(ImGui::SmallButton("Cancel icon operation"))Progress.Cancel=true;ImGui::EndDisabled();
    }
}
inline void Render(bool catalogueBusy=false){
    PollBuild();HelpyCacheSources::Plan plan;plan.Registered.clear();plan.Owners=HelpySourceCache::Current.Owners;
    for(const auto& [source,key]:HelpySourceCache::Current.SourceKeys)plan.Registered.insert(source);
    auto choices=ContentSource::Choices(plan);if(BuildState.contains("Sources")&&BuildState["Sources"].is_array())for(const auto& value:BuildState["Sources"])if(value.is_string()&&ContentSource::Valid(value.get<std::string>()))choices.insert(value.get<std::string>());
    ImGui::BeginDisabled(Busy()||Building());
    ImGui::TextDisabled("Source");ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("##Cache source",SelectedSource.empty()?"All sources":SelectedSource.c_str())){
        if(ImGui::Selectable("All sources",SelectedSource.empty()))SelectedSource.clear();for(const auto& source:choices)if(ImGui::Selectable(source.c_str(),SelectedSource==source))SelectedSource=source;ImGui::EndCombo();}
    ImGui::EndDisabled();
    RenderActivity();
    if(!HelpySourceCache::Ready())ImGui::TextDisabled("Cached content is available while the game checks mounted sources.");
    // Three glass cards that sit side by side when there is room and stack in a narrow window.
    if(HelpyImGuiTheme::BeginCardRow("##cache-cards",230.f,3)){
        HelpyImGuiTheme::NextCard();
        if(HelpyImGuiTheme::BeginCard("##cache-get","Get a cache","Download the base-game cache or import a cache file. Cached items appear right away.")){
        ImGui::BeginDisabled(Busy()||Building()||HelpyDownloads::Busy()||HelpyRuntimePreferences::IconCacheLimitMB.load()<=0);
        if(ImGui::Button("Download base-game cache"))HelpyDownloads::StartBaseCache(HelpySourceCache::Current.SourceKeys,HelpySourceCache::Current.NativePlugins,HelpyEnvironment::Label(),HelpyEnvironment::GameVersion);
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))PS::HelpyImGuiTheme::Tooltip("Downloads items and artwork into this platform's AppData cache. Cached content appears immediately; the game checks current availability separately and updates it passively.");
        ImGui::BeginDisabled(Busy()||Building());
        if(ImGui::Button("Import cache..."))Choose(true);
    #if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::CacheImport=HelpyPreviewHooks::LastRect();
    #endif
        ImGui::EndDisabled();
        }HelpyImGuiTheme::EndCard();
        HelpyImGuiTheme::NextCard();
        if(HelpyImGuiTheme::BeginCard("##cache-fill","Fill the gaps","Optional. Asks the running game for missing items and pictures.")){
        ImGui::BeginDisabled(Busy()||Building()||catalogueBusy||!RemoteBuild||!BuildState.value("Available",false)||!HelpySourceCache::Ready()||HelpyEnvironment::Server());
        if(ImGui::Button("Build / update")){
            nlohmann::json result;if(RemoteBuild({{"Action","IconCacheBuildStart"},{"Source",SelectedSource}},result)&&result.value("Accepted",false)){BuildState={{"Active",true},{"Stage","Queued"}};NextBuildRead={};}
            else Status="Cache builder is unavailable or already running.";
        }
    #if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::CacheBuild=HelpyPreviewHooks::LastRect();
    #endif
        ImGui::EndDisabled();
        }HelpyImGuiTheme::EndCard();
        HelpyImGuiTheme::NextCard();
        if(HelpyImGuiTheme::BeginCard("##cache-save","Save or share","Export the cache you have, or share the selected mod's cache with your other installs.")){
        ImGui::BeginDisabled(Busy()||Building()||SourceBanners::Busy());
        if(ImGui::Button("Export current cache..."))Choose(false);
    #if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::CacheExport=HelpyPreviewHooks::LastRect();
    #endif
        ImGui::EndDisabled();
        ImGui::BeginDisabled(Busy()||Building()||SourceBanners::Busy()||!SelectedSource.starts_with("mods/"));
        if(ImGui::Button("Share selected mod cache in core")){
            try{Start(HelpyModIconPacks::SharedFile(RuneSchemaData::Directory()/"core"/"cache",SelectedSource),false);}
            catch(const std::exception& error){Status=error.what();}
        }
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))PS::HelpyImGuiTheme::Tooltip("Saves this mod's current bundle under core/cache/mods. Other runtimes import it at their next source scan only when live ownership and content hashes match. Sharing does not load mods or grant permissions.");
        }HelpyImGuiTheme::EndCard();
        HelpyImGuiTheme::EndCardRow();
    }
    if(ImGui::TextLink("Open Helpy cache folder")){
        const auto folder=HostServices::CacheDirectory();std::error_code error;std::filesystem::create_directories(folder,error);
        if(!error)ShellExecuteW(nullptr,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    }
    if(ImGui::IsItemHovered())PS::HelpyImGuiTheme::Tooltip("%s",HostServices::CacheDirectory().string().c_str());
    ImGui::SameLine();ImGui::TextDisabled("·");ImGui::SameLine();
    ImGui::TextDisabled("Update-aware cache");
    if(ImGui::IsItemHovered())PS::HelpyImGuiTheme::Tooltip("Mod versions loaded from ID.txt queue one background source verification when changed. Existing cached content stays available. Version labels are hints; content fingerprints still determine whether data needs updating. No extra file polling is added.");
    HelpyImGuiTheme::Toggle("Advanced",&Advanced);
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::CacheAdvanced=HelpyPreviewHooks::LastRect();
#endif
    if(Advanced&&ImGui::CollapsingHeader("PAK / container discovery")){
        ImGui::TextWrapped("Directory indexes associate packages with their supplying containers. Indexed does not certify a successful mount or live item availability.");
        if(HelpyImGuiTheme::BeginPanel("##pak-discovery",ImVec2(0,180),ImGuiChildFlags_Borders)){
            for(const auto& [file,entry]:HelpySourceCache::Current.Containers.items()){
                const auto owner=entry.value("Owner",std::string{});
                if(!SelectedSource.empty()&&SelectedSource!=owner)continue;
                ImGui::TextWrapped("%s · %s · %zu packages",owner.c_str(),entry.value("Status",std::string{}).c_str(),entry.value("Packages",size_t{}));
                ImGui::TextWrapped("%s",file.c_str());
                const auto reason=entry.value("Reason",std::string{});if(!reason.empty())ImGui::TextWrapped("%s",reason.c_str());
                ImGui::Separator();
            }
        }PS::HelpyImGuiTheme::EndPanel();
    }
    if(Advanced){
    SourceBanners::ExportArt(SelectedSource,Busy()||Building());
    ImGui::TextWrapped("Writable cache: %s",HostServices::CacheDirectory().string().c_str());
    ImGui::TextWrapped("Mod authors can ship cache/*.rsmk-cache (or legacy *.rsmk-icons) inside their RuneSchema mod. Typed references are restricted to that active owner; supplied bundles are never edited.");
    ImGui::BeginDisabled(Busy()||Building()||catalogueBusy);
    if(HelpyEnvironment::Server()){
        HelpyImGuiTheme::Toggle("Use client packs as display-only thumbnails",&ServerDisplayOnly);
        ImGui::TextWrapped("Matches exact icon paths in active server sources, even when the server cook omits textures. These pictures may differ from the server version; they are not item definitions and are excluded from verified cache exports.");
    }
    if(ImGui::Button("Build / update, then export..."))Choose(false,true);ImGui::EndDisabled();
    ImGui::TextWrapped("Packs contain preview pixels, exact asset paths, source mappings and coverage. Imports merge matching sources automatically; missing mods are not registered. No world login is needed for menu capture.");
    if(BuildState.contains("Issues")&&ImGui::TreeNode("Build warnings")){
        for(const auto& issue:BuildState["Issues"])ImGui::TextWrapped("%s: %s",issue.value("Path",std::string{}).c_str(),issue.value("Reason",std::string{}).c_str());
        ImGui::TextDisabled("Full diagnostic report: cache/icon-build-report.json");ImGui::TreePop();
    }
    }
    if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    if(!ActiveFile.empty())ImGui::TextWrapped("%s: %s",LastOperationOK?"File":"Destination",ActiveFile.string().c_str());
    if(LastOperationOK&&!LastFile.empty()&&ImGui::TextLink("Show file in Explorer")){
        const auto arguments=L"/select,\""+LastFile.wstring()+L"\"";ShellExecuteW(nullptr,L"open",L"explorer.exe",arguments.c_str(),nullptr,SW_SHOWNORMAL);
    }
}
inline void RenderWindowContents(bool catalogueBusy=false){
    ImGui::TextUnformatted("Content cache");ImGui::SameLine();
    if(!HelpyImGuiTheme::NativePresentation&&ImGui::SmallButton(Detached?"Dock back":"Detach window"))Detached=!Detached;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::CacheDetach=HelpyPreviewHooks::LastRect();
#endif
    ImGui::Separator();HelpyImGuiTheme::BeginPanel("##cache-body",{0,0});
    Render(catalogueBusy);PS::HelpyImGuiTheme::EndPanel();
}
inline void RenderDockedWindow(bool catalogueBusy=false){
    if(!Open||Detached||HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::IconCache))return;
    const auto& theme=HelpyImGuiTheme::Current;
    HelpyImGuiTheme::Scope skin(theme);
    ImGui::PushStyleColor(ImGuiCol_TitleBg,theme.navigation);ImGui::PushStyleColor(ImGuiCol_TitleBgActive,theme.navigationActive);
    ImGui::SetNextWindowSize({std::min(theme.X(610),ImGui::GetIO().DisplaySize.x-theme.X(32)),std::min(theme.Y(480),ImGui::GetIO().DisplaySize.y-theme.Y(32))},ImGuiCond_Appearing);
    HelpyWindowChrome::Prepare(Chrome);
    if(ImGui::Begin("Content cache##rsmk-cache",&Open,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse)){HelpyBackgrounds::DrawWindow();HelpyWindowChrome::Render(Chrome,HelpyTaskbar::Window::IconCache);RenderWindowContents(catalogueBusy);}ImGui::End();ImGui::PopStyleColor(2);
}
}
