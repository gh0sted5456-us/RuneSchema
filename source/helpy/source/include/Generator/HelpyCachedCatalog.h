#pragma once
#include "Runtime/PluginRuntimeServices.h"
#include "Generator/LazyCatalog.h"
#include "Generator/HelpyRuntimePreferences.h"
#include "Core/ItemVariants.h"
#include "Core/CacheBundleItems.h"
#include "Runtime/HostServices.h"
#include "Core/BoundedLru.h"
#include <optional>
#include <deque>
#include <unordered_map>
#include <unordered_set>

// UI requests wait only for this file worker. The native catalogue refreshes
// independently and cannot hold up cached presentation or page navigation.
namespace PS::HelpyCachedCatalog {
inline CacheBundleItems::Store Files;
inline std::optional<nlohmann::json> Pending;
inline std::deque<uint64_t> PassiveRequests;
inline std::chrono::steady_clock::time_point NextPassive{};
struct LiveCheck {nlohmann::json Request;std::string Key,Cursor="F:0";uint64_t Id=0;unsigned Slices=0,Found=0;bool Waiting=false,Interactive=false,Fast=false;std::chrono::steady_clock::time_point Next{},Deadline{},ReplyDeadline{};};
inline std::optional<LiveCheck> Check;
inline BoundedLru<std::string,std::chrono::steady_clock::time_point> Checked{64};
inline BoundedLru<std::string,std::string> Resume{64};
inline std::string CheckStatus;
inline bool Connected(){return LazyCatalog::RemoteSubmit&&(!PluginRuntimeServices::ExternalDesktop||PluginRuntimeServices::GameProcessId.load());}
inline std::string WarmKey,PresentedCacheKey,PreparedCacheKey,LastPrunedKey;inline bool Warming=false;
inline uint64_t LastPrunedInvalidation=0;
inline PS::ProcessExitFuture<size_t> PruneWorker;
inline std::string PruneStatus;
inline bool PruneWasManual=false;
inline std::chrono::steady_clock::time_point NextWarm{};
inline bool PruneBusy(){return PruneWorker.valid();}
inline void InvalidateAll(){
    Files.Invalidate();LazyCatalog::For(0).Cache.clear();
    WarmKey.clear();PresentedCacheKey.clear();PreparedCacheKey.clear();
    LastPrunedKey.clear();LastPrunedInvalidation=0;Warming=true;NextWarm={};
    Check.reset();Checked.Clear();Resume.Clear();CheckStatus.clear();
    if(LazyCatalog::For(0).Started&&!LazyCatalog::For(0).Pending)LazyCatalog::Retry(0);
}
inline void TrimMemory(bool hidden)noexcept{
    Files.Trim();
    if(hidden){
        Pending.reset();
        std::deque<uint64_t>().swap(PassiveRequests);
        WarmKey.clear();PresentedCacheKey.clear();PreparedCacheKey.clear();
        Warming=false;NextWarm={};
        Check.reset();Checked.Clear();Resume.Clear();CheckStatus.clear();
    }else{
        PreparedCacheKey.clear();
        Warming=false;
    }
}
inline void MaybePruneStale(const HelpySourceCache::Snapshot& snapshot,bool force=false){
    if(PruneWorker.valid()){
        if(PruneWorker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            size_t removed=0;try{removed=PruneWorker.get();}catch(...){}
            const bool manual=PruneWasManual;PruneWasManual=false;
            if(removed>0){
                PruneStatus="Purged "+std::to_string(removed)+" stale cache item(s) / orphaned file(s).";
                Files.Invalidate();LazyCatalog::For(0).Cache.clear();Warming=true;NextWarm={};
                if(LazyCatalog::For(0).Started&&!LazyCatalog::For(0).Pending)LazyCatalog::Retry(0);
            }else if(manual){
                PruneStatus="Cache is already clean — no stale items or orphaned files found.";
            }
        }
        return;
    }
    if(!force&&!HelpyRuntimePreferences::AutoPurgeStaleCache.load())return;
    const bool snapshotReady=snapshot.Authoritative&&snapshot.Complete&&!snapshot.Provisional&&!snapshot.PresentationOnly&&!snapshot.SourceKeys.empty();
    if(!force&&!snapshotReady)return;
    const auto inv=HelpySourceCache::CatalogInvalidationRevision;
    if(!force&&LastPrunedKey==snapshot.Key&&LastPrunedInvalidation==inv)return;
    if(snapshotReady){LastPrunedKey=snapshot.Key;LastPrunedInvalidation=inv;}
    PruneWasManual=force;
    if(force)PruneStatus="Scanning for stale cache items and orphaned files...";
    const auto cache=HelpySourceCache::Directory(false),root=HostServices::ModDirectory();
    PruneWorker=std::async(std::launch::async,[cache,root,snapshot,snapshotReady,force]() -> size_t {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        size_t total=0;
        if(snapshotReady){
            try{total+=CacheBundleStore::PruneStale(cache,root,snapshot);}catch(...){}
            try{
                if(snapshot.ContainerAssets&&!snapshot.ContainerAssets->empty()&&snapshot.Containers.is_object()){
                    std::set<std::string> indexedMods;
                    for(const auto& [file,entry]:snapshot.Containers.items()){
                        if(!entry.is_object()||entry.value("Status",std::string{})!="Indexed"||entry.value("Packages",uint64_t{})==0)continue;
                        const auto owner=entry.value("Owner",std::string{});
                        if(owner.starts_with("mods/"))indexedMods.insert(owner);
                    }
                    if(!indexedMods.empty()){
                        total+=HelpyPresentationCache::PruneStaleModItems(cache,indexedMods,[&](const std::string& path){
                            const auto key=HelpyCacheSources::AssetKey(path);
                            if(key.empty())return true;
                            if(snapshot.ContainerAssets->contains(key))return true;
                            if(snapshot.AuthoredAssets&&snapshot.AuthoredAssets->contains(key))return true;
                            if(snapshot.AssetOwners&&snapshot.AssetOwners->contains(key))return true;
                            return false;
                        });
                    }
                }
            }catch(...){}
        }
        if(force){try{total+=HelpyPresentationCache::PruneUnreferenced(cache);}catch(...){}}
        return total;
    });
}
inline void PruneStaleNow(){MaybePruneStale(HelpySourceCache::Current,true);}
inline void PersistNativeRowsAsync(std::vector<nlohmann::json> nativeRows){
    if(nativeRows.empty())return;
    const auto dir=HelpySourceCache::Directory(false);
    if(dir.empty())return;
    const auto locale=CacheBundleStore::Locale();
    std::thread([dir,locale,rows=std::move(nativeRows)]()mutable{
        (void)HelpyPresentationCache::UpsertNativeRecords(dir,locale,rows);
    }).detach();
}
inline void WarmStartup(uint64_t cacheRevision=0){
    if(!LazyCatalog::OnLiveNativeItems)LazyCatalog::OnLiveNativeItems=PersistNativeRowsAsync;
    HelpySourceCache::PollSaved();const auto& snapshot=HelpySourceCache::Current;
    MaybePruneStale(snapshot);
    const auto dir=HelpySourceCache::Directory(false);
    std::error_code ec;
    const bool hasPresentationIndex=!dir.empty()&&std::filesystem::exists(HelpyPresentationCache::Directory(dir)/"index.json",ec);
    if((snapshot.Key.empty()&&!hasPresentationIndex)||Pending)return;
    const auto key=snapshot.Key+"|"+snapshot.CatalogKey+"|"+std::to_string(HelpySourceCache::Revision)+"|"+std::to_string(cacheRevision);
    if(WarmKey!=key){WarmKey=key;Warming=true;Files.Invalidate();LazyCatalog::For(0).Cache.clear();}
    const auto now=std::chrono::steady_clock::now();
    if(!Warming&&(!PreparedCacheKey.empty()||now<NextWarm))return;
    const auto page=Files.Lookup(HelpySourceCache::Directory(false),HostServices::ModDirectory(),snapshot,CacheBundleStore::Locale(),{}, {},1,true);
    const auto prepared=Files.ContentKey();if(!prepared.empty()&&prepared!=PreparedCacheKey){PreparedCacheKey=prepared;LazyCatalog::For(0).Cache.clear();}
    if(page||!Files.Awaiting()){Warming=false;NextWarm=now+std::chrono::seconds(prepared.empty()?5:30);}
}
inline bool RefreshAvailable(){return (HelpyRuntimePreferences::CacheFirst.load()||!Connected())&&LazyCatalog::For(0).Started&&!LazyCatalog::For(0).Pending&&!Files.ContentKey().empty()&&Files.ContentKey()!=PresentedCacheKey;}
inline bool RefreshCached(){return RefreshAvailable()&&LazyCatalog::Retry(0);}
inline void StopCheck(const std::string& message){
    auto& state=LazyCatalog::For(0);CheckStatus=message;
    if(Check&&Check->Request.value("ClientGeneration",uint64_t{})==state.RuntimeGeneration&&Check->Request.value("CancelGeneration",uint64_t{})==state.CancelGeneration){
        state.CheckingChanges=false;if(Check->Interactive){state.Pending=false;state.ActiveRequestId=0;state.PopulationStage="items-ready";}
    }
    LazyCatalog::SaveCache(0);Check.reset();
}
inline bool SearchCanStop(){
    const auto& state=LazyCatalog::For(0);
    return Check.has_value()||(!state.Stopped&&(state.Pending||(!state.Query.empty()&&state.HasMore
        &&state.LastError.empty()&&(state.PreparingAlphabetical||state.Refreshing||static_cast<int>(state.Rows.size())<state.FillTarget))));
}
inline void StopSearch(){
    Check.reset();Pending.reset();
    LazyCatalog::CancelLoading(0);
    CheckStatus="Search stopped. Results found so far are still available.";
}
inline void ResetChecks(){Check.reset();Checked.Clear();Resume.Clear();CheckStatus.clear();}
inline bool QueueCheck(nlohmann::json request,bool force=false){
    const auto query=request.value("Query",std::string{});if(query.empty()||!Connected())return false;
    const ItemCatalogFilter::Query filter(query);if(!force&&!filter.HasText()&&filter.Family.empty())return false;
    const auto now=std::chrono::steady_clock::now();
    const auto key=nlohmann::json::array({HelpySourceCache::Current.CatalogKey,HelpySourceCache::Current.Versions,HelpySourceCache::Current.Authoritative,HelpySourceCache::Current.Provisional,request.value("ClientGeneration",uint64_t{}),PluginRuntimeServices::GameProcessId.load(),query}).dump();
    if(!force)if(const auto* previous=Checked.Find(key);previous&&now-*previous<std::chrono::seconds(60))return false;
    Checked.Put(key,now);Check=LiveCheck{std::move(request),key};Check->Deadline=now+std::chrono::seconds(10);
    if(const auto* cursor=Resume.Find(key);cursor&&cursor->starts_with("F:"))Check->Cursor=*cursor;
    LazyCatalog::For(0).CheckingChanges=true;CheckStatus="Checking mounted items in bounded slices; cached results remain available.";return true;
}
inline bool RefreshSource(const std::string& provider){
    if(!provider.starts_with("mods/"))return false;
    const auto& state=LazyCatalog::For(0);
    return QueueCheck({{"Operation","CatalogWindow"},{"Category",0},{"Mode","Search"},{"Query",ItemSource::Query(ItemSource::Kind::Modded,"All","",provider)},{"ClientGeneration",state.RuntimeGeneration},{"CancelGeneration",state.CancelGeneration}},true);
}
inline bool RefreshSearch(const std::string& query){
    if(!Connected()||query.empty())return false;
    const ItemCatalogFilter::Query filter(query);if(!filter.HasText()&&filter.Family.empty())return false;
    auto& state=LazyCatalog::For(0);
    if(state.Query!=query)LazyCatalog::Search(0,query);
    ++state.CancelGeneration;LazyCatalog::QueueCancel(0,state.CancelGeneration);Pending.reset();
    if(!QueueCheck({{"Query",query},{"ClientGeneration",state.RuntimeGeneration},{"CancelGeneration",state.CancelGeneration}},true)){state.Pending=false;state.ActiveRequestId=0;state.CheckingChanges=false;return false;}
    Check->Interactive=true;Check->Deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);state.Stopped=false;state.StartupBrowse=false;state.Started=true;state.Pending=true;state.ActiveRequestId=0;state.RequestedAt=std::chrono::steady_clock::now();
    state.Refreshing=false;state.RefreshRows=nlohmann::json::array();state.RefreshRequired=0;state.PreparingAlphabetical=false;state.LastError.clear();
    state.PopulationStage="searching-live-items";state.PopulationDone=state.PopulationTotal=0;
    if(state.Rows.empty())state.HasMore=false;
    return true;
}
inline bool ReceiveCheck(const nlohmann::json& window){
    if(!Check||!Check->Id||window.value("RequestId",uint64_t{})!=Check->Id)return false;
    auto& job=*Check;job.Waiting=false;
    // An interactive check has a player waiting on it: continue after about two frames. Each slice stays bounded
    // by the game thread's own 1.8 ms / 4,096-candidate budget. Background checks keep the gentler 200 ms pace.
    job.Next=std::chrono::steady_clock::now()+std::chrono::milliseconds((job.Interactive||job.Fast)?33:200);
    auto& state=LazyCatalog::For(0);bool changed=false;
    if(job.Request.value("ClientGeneration",uint64_t{})!=state.RuntimeGeneration||job.Request.value("CancelGeneration",uint64_t{})!=state.CancelGeneration){StopCheck("Live session or search changed; existing cache retained.");return true;}
    if(job.Interactive)state.PopulationDone=window.value("PopulationDone",state.PopulationDone);
    if(window.value("RuntimeGeneration",uint64_t{})==state.RuntimeGeneration&&window.contains("Rows")&&window["Rows"].is_array()){
        const ItemCatalogFilter::Query match(state.Query);
        // Fold each visible path once per slice. A linear search that refolded every visible path per incoming
        // row cost about 48 ms per 64-row slice at 4,000 visible rows on the UI thread. Order and dedup are unchanged.
        const bool mergeVisible=job.Interactive||state.Query==job.Request.value("Query",std::string{});
        std::unordered_map<std::string,size_t> visible;
        if(mergeVisible){visible.reserve(state.Rows.size()+window["Rows"].size());for(size_t i=0;i<state.Rows.size();++i)visible.emplace(HelpyCacheSources::Lower(state.Rows[i].value("Path",std::string{})),i);}
        // A folded search keeps one card per base item: a live variant of a group already shown is not added again.
        const bool collapse=HelpyRuntimePreferences::CollapseVariants.load();std::unordered_set<std::string> groups;if(mergeVisible&&collapse)for(const auto& row:state.Rows)groups.insert(ItemVariants::Key(row));
        std::vector<nlohmann::json> nativeDiscovered;
        for(const auto& row:window["Rows"]){if(!row.is_object())continue;++job.Found;
            const auto srcKind=row.value("SourceKind",std::string{});
            const auto rowPath=row.value("Path",std::string{});
            if((srcKind=="vanilla"||srcKind=="plugin"||(srcKind.empty()&&rowPath.starts_with("/Game/")&&!rowPath.starts_with("/Game/Mods/")))&&!rowPath.empty()){
                nativeDiscovered.push_back(row);
            }
            if(!match(row))continue;const auto path=rowPath;if(path.empty())continue;
            if(!mergeVisible)continue;
            const auto key=HelpyCacheSources::Lower(path);
            const auto found=visible.find(key);
            if(found==visible.end()){if(collapse&&!groups.insert(ItemVariants::Key(row)).second)continue;
                if(state.Rows.size()<4096){visible.emplace(key,state.Rows.size());state.Rows.push_back(row);changed=true;}}
            else if(row.value("Loaded",true)){auto& current=state.Rows[found->second];auto merged=ItemName::Merge(current,row);if(merged!=current){current=std::move(merged);changed=true;}}
        }
        if(!nativeDiscovered.empty())PersistNativeRowsAsync(std::move(nativeDiscovered));
    }
    if(changed){state.RowsRevision=++LazyCatalog::RowsClock;LazyCatalog::SaveCache(0);}
    if(!window.value("Error",std::string{}).empty()){StopCheck("Live check unavailable; existing cached results retained.");return true;}
    job.Cursor=window.value("NextCursor",std::string{});
    if(!window.value("HasMore",false)||!job.Cursor.starts_with("F:")){Resume.Put(job.Key,{});StopCheck("Mounted item check complete; new discoveries queued for cache.");}
    return true;
}
inline void PumpCheck(){
    if(!Check)return;const auto now=std::chrono::steady_clock::now();auto& job=*Check;
    if(job.Request.value("ClientGeneration",uint64_t{})!=LazyCatalog::For(0).RuntimeGeneration||job.Request.value("CancelGeneration",uint64_t{})!=LazyCatalog::For(0).CancelGeneration){StopCheck("Live session or search changed; existing cache retained.");return;}
    if(now>=job.Deadline||job.Slices>=((job.Interactive||job.Fast)?256u:32u)){Resume.Put(job.Key,job.Cursor);StopCheck("Bounded check finished; discoveries retained. Refresh again to continue.");return;}
    if(job.Waiting){if(now>=job.ReplyDeadline)StopCheck("Live check timed out; cached results remain available.");return;}
    if(now<job.Next)return;
    auto request=job.Request;job.Id=++LazyCatalog::NextRequestId;request["Operation"]="CatalogWindow";request["Category"]=0;request["RequestId"]=job.Id;request["Cursor"]=job.Cursor;request["Mode"]="Alphabetical";request["Limit"]=64;request["Priority"]=job.Interactive?1:2;request["FieldSet"]="BasicRow";request["Reset"]=false;
    PassiveRequests.push_back(job.Id);while(PassiveRequests.size()>64)PassiveRequests.pop_front();job.Waiting=true;job.ReplyDeadline=now+std::chrono::seconds(3);++job.Slices;
    if(!LazyCatalog::RemoteSubmit||!LazyCatalog::RemoteSubmit(std::move(request)))StopCheck("Live check is not ready; existing cached results retained.");
}
inline bool Submit(const nlohmann::json& request){
    const bool offline=PluginRuntimeServices::ExternalDesktop&&!PluginRuntimeServices::GameProcessId.load();
    const auto cursor=request.value("Cursor",std::string{});
    if(cursor.starts_with("S:")||cursor.starts_with("F:")||request.value("Category",-1)!=0||request.value("Mode",std::string{})=="Random"||(!offline&&!HelpyRuntimePreferences::CacheFirst.load()))return false;
    Pending=request;return true;
}
inline void Pump(){
    using namespace LazyCatalog;
    MaybePruneStale(HelpySourceCache::Current);
    auto& state=For(0);
    if(Pending){
        const auto request=*Pending;
        if(!state.Pending||state.ActiveRequestId!=request.value("RequestId",uint64_t{})){Pending.reset();return;}
        auto page=Files.Lookup(HelpySourceCache::Directory(false),HostServices::ModDirectory(),HelpySourceCache::Current,CacheBundleStore::Locale(),request.value("Query",std::string{}),request.value("Cursor",std::string{}),request.value("Limit",size_t(28)),false,HelpyRuntimePreferences::CollapseVariants.load());
        // Exhausting a saved catalogue with no matches is a live-search miss,
        // including when filtering required several local continuation pages.
        if(page&&page->at("Rows").empty()&&!page->value("HasMore",true)&&!request.value("Query",std::string{}).empty()
            &&((state.Refreshing?state.RefreshRows:state.Rows).empty()||(!state.Refreshing&&state.Provisional)))page.reset();
        if(!page&&!Files.Awaiting()&&PluginRuntimeServices::ExternalDesktop&&!PluginRuntimeServices::GameProcessId.load())
            page=nlohmann::json{{"Rows",nlohmann::json::array()},{"HasMore",false},{"AlphabeticalReady",true},{"CacheHit",true},{"CachePreview",true},{"Coverage","Offline cache only. Connect the assigned game to discover uncached items; existing cached references remain browsable."}};
        if(page){
            const bool provisional=Connected()&&(HelpySourceCache::Current.Provisional||!HelpySourceCache::Ready());
            Pending.reset();(*page)["Category"]=0;(*page)["Mode"]=request.at("Mode");(*page)["RequestId"]=request.at("RequestId");(*page)["CancelGeneration"]=request.at("CancelGeneration");(*page)["RuntimeGeneration"]=request.at("ClientGeneration");
            (*page)["Reset"]=request.value("Reset",false)||page->value("Reset",false);(*page)["CachePreview"]=provisional;(*page)["PopulationStage"]=provisional?"cached-items-verifying":"cached-items";(*page)["CheckingChanges"]=provisional;
            ApplyWindow(*page,state.AppliedRevision+1);
            PresentedCacheKey=Files.ContentKey();
            const auto q=request.value("Query",std::string{});
            if(Connected()&&!q.empty()&&request.value("Reset",false)&&(!Check||Check->Request.value("Query",std::string{})!=q)){
                if(QueueCheck({{"Query",q},{"ClientGeneration",state.RuntimeGeneration},{"CancelGeneration",state.CancelGeneration}})){
                    Check->Fast=true;Check->Deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
                }
            }
        }else if(!Files.Awaiting()){
            Pending.reset();state.RequestedAt=std::chrono::steady_clock::now();auto native=request;
            if(!request.value("Query",std::string{}).empty()){native["Mode"]="Alphabetical";native["Cursor"]="F:0";}
            bool accepted=false;if(RemoteSubmit)accepted=RemoteSubmit(native);else{native["Action"]="CatalogWindow";accepted=SpawnToolRequests::TrySubmit(std::move(native));}
            if(!accepted){state.Pending=false;state.ActiveRequestId=0;state.LastError="No cached items are available yet. Download a cache or retry when the game is ready.";}
        }
    }
    PumpCheck();
    const auto now=std::chrono::steady_clock::now();
    if(NextPassive==std::chrono::steady_clock::time_point{})NextPassive=now+std::chrono::seconds(60);
    if(now<NextPassive||!state.Started||state.Pending||state.Stopped||!RemoteSubmit||!HelpyRuntimePreferences::PassiveRefresh.load()||!HelpySourceCache::Ready()||(PluginRuntimeServices::ExternalDesktop&&!PluginRuntimeServices::GameProcessId.load()))return;
    NextPassive=now+std::chrono::seconds(60);
    if(Check)return;
    if(!state.Query.empty()&&QueueCheck({{"Query",state.Query},{"ClientGeneration",state.RuntimeGeneration},{"CancelGeneration",state.CancelGeneration}}))return;
    const auto id=++NextRequestId;PassiveRequests.push_back(id);if(PassiveRequests.size()>32)PassiveRequests.pop_front();
    const nlohmann::json request={{"Operation","CatalogWindow"},{"_Source","HelpyStandalone"},{"RequestId",id},{"Category",0},{"Mode","Alphabetical"},{"Query",""},{"Limit",1},{"Reset",true},{"FieldSet","BasicRow"},{"Priority",3},{"ClientGeneration",state.RuntimeGeneration},{"CancelGeneration",state.CancelGeneration},{"BrowsePolicy",{{"loadOrder","cacheFirst"},{"passiveRefresh",true}}}};
    RemoteSubmit(request);
}
inline void Configure(){
    LazyCatalog::LocalSubmit=Submit;LazyCatalog::LocalPoll=Pump;
    LazyCatalog::LocalWaiting=[](uint64_t id){return Pending&&Pending->value("RequestId",uint64_t{})==id;};
    LazyCatalog::IgnoreResponse=[](const auto& result){if(ReceiveCheck(result))return true;const auto id=result.value("RequestId",uint64_t{});return std::find(PassiveRequests.begin(),PassiveRequests.end(),id)!=PassiveRequests.end();};
    LazyCatalog::LocalShutdown=[]{Pending.reset();Files.Shutdown();if(PruneWorker.valid())try{(void)PruneWorker.get();}catch(...){}WarmKey.clear();PresentedCacheKey.clear();PreparedCacheKey.clear();LastPrunedKey.clear();LastPrunedInvalidation=0;NextWarm={};Warming=false;PassiveRequests.clear();NextPassive={};ResetChecks();};
}
}
