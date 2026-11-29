#include "Generator/LazyCatalog.h"
#include "Core/CatalogWindowProgress.h"
#include "Core/HelpyBrowsePolicy.h"
#include <cassert>
#include <thread>
#include <set>
int main(){
    using namespace PS::LazyCatalog;
    const auto resetFixture=[] {for(auto& state:Windows){const auto cancel=state.CancelGeneration;state=State{};state.CancelGeneration=cancel;}};
    PS::SpawnToolRequests::Generation=10;
    {const auto uiThread=std::this_thread::get_id();std::atomic<bool> offThread=false,release=false;
        ConfigureRemote([](json){return true;},[&](int,uint64_t){offThread=std::this_thread::get_id()!=uiThread;const auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(500);while(!release&&std::chrono::steady_clock::now()<until)std::this_thread::sleep_for(std::chrono::milliseconds(1));});
        auto& state=For(0);state.Started=true;state.RuntimeGeneration=10;state.Query="cached";state.Rows=json::array({{{"Path","/Game/Cached.Cached"},{"Name","Cached"}}});SaveCache(0);
        assert(Search(0,"cached")&&state.CacheHit&&state.Rows.size()==1);release=true;ClearRemote();assert(offThread);For(0)=State{};
    }
    unsigned submissions=0;
    ConfigureRemote([&](json){++submissions;return true;},[](int,uint64_t){});
    FirstOpenPendingGeneration=10;For(0)=State{};
    std::thread producer([]{for(unsigned i=0;i<20000;++i)BackendSignal(10);});
    // Producer does not read or mutate any UI-owned JSON or state.
    producer.join();assert(submissions==0);assert(!For(0).Pending);
    auto& stoneState=For(0);
    ApplyWindow({{"Category",0},{"CancelGeneration",stoneState.CancelGeneration},{"Rows",json::array({
        {{"Path","/Game/ITEM_Stone.ITEM_Stone"},{"Name","Stone"},{"Category","Building"},{"Tags","Item.BuildingResource"}}})},{"HasMore",false}},1);
    assert(stoneState.Rows.size()==1&&stoneState.Rows[0]["Category"]=="Resources");
    For(0)=State{};
    {auto& state=For(0);state.Started=true;state.RuntimeGeneration=10;
        state.Rows=json::array({{{"Path","/Game/Weapons/Rifle.Rifle"},{"Name","Rifle"},{"Icon","keep-icon"},{"SourceKind","vanilla"}},{{"Path","/Game/Weapons/Rifle.Rifle"},{"Name","Rifle"},{"SourceKind","modded"}}});
        ApplyWindow({{"Category",0},{"CancelGeneration",state.CancelGeneration},{"Rows",json::array({
            {{"Path","/game/weapons/rifle.rifle"},{"Name","Rifle"},{"SourceKind","modded"},{"SourceName","Flintlocks"}},
            {{"Path","/Game/Other/Rifle.Rifle"},{"Name","Rifle"},{"PersistenceID","different-item"}}})},{"HasMore",false}},2);
        assert(state.Rows.size()==2&&state.Rows[0]["SourceName"]=="Flintlocks"&&state.Rows[0]["Icon"]=="keep-icon");
        assert(state.Rows[1]["PersistenceID"]=="different-item");
        assert(state.Cache.begin()->second.Rows.size()==2);
    }For(0)=State{};
    PumpBackendSignal();assert(submissions==1);assert(For(0).Pending);
    BackendSignal(10);PumpBackendSignal();assert(submissions==1);
    ResetForGeneration(11);assert(For(0).RuntimeGeneration==11 && For(0).Rows.empty());
    PS::SpawnToolRequests::Generation=11;For(0)=State{};submissions=0;
    assert(Request(0,"Search","test",true,20));
    const auto respond=[&](int start,int count,bool reset,bool more){
        auto& state=For(0);json rows=json::array();for(int i=start;i<start+count;++i)rows.push_back({{"Path","/Game/Item"+std::to_string(i)}});
        ApplyWindow({{"Category",0},{"Mode","Search"},{"CancelGeneration",state.CancelGeneration},{"RuntimeGeneration",11},
            {"RequestId",state.ActiveRequestId},{"Reset",reset},{"Rows",rows},{"HasMore",more}},submissions);
    };
    respond(0,20,true,true);assert(!For(0).Pending&&submissions==1);
    FillTo(0,60);assert(For(0).Pending&&For(0).FillTarget==60&&submissions==2);
    respond(20,20,false,true);assert(For(0).Pending&&For(0).FillTarget==60&&submissions==3);
    respond(40,20,false,true);assert(!For(0).Pending&&For(0).Rows.size()==60&&submissions==3);
    FillTo(0,60);assert(submissions==3); // No moving target or background full-catalog drain.
    FillTo(0,80);assert(submissions==4);
    respond(0,0,false,true);respond(0,0,false,true);respond(0,0,false,true);
    assert(!For(0).Pending&&!For(0).LastError.empty()&&For(0).StalledWindows==3);
    const auto stopped=submissions;FillTo(0,80);assert(submissions==stopped);
    // A sparse native object roster can produce many empty slices before an
    // ItemData object. Advancing cursors are progress, not a stalled query.
    assert(Retry(0));
    for(int i=1;i<=12;++i){
        auto& state=For(0);
        ApplyWindow({{"Category",0},{"Mode","Random"},{"RequestId",state.ActiveRequestId},{"CancelGeneration",state.CancelGeneration},
            {"RuntimeGeneration",11},{"Reset",i==1},{"Rows",json::array()},{"NextCursor","R:123:"+std::to_string(i*2048)},{"HasMore",true}},submissions);
        assert(state.Pending&&state.LastError.empty()&&state.StalledWindows==0);
    }
    respond(0,28,false,false);assert(For(0).Rows.size()==28&&!For(0).Pending);
    {
        assert(Retry(0));const auto local=For(0).ActiveRequestId;
        LocalWaiting=[local](uint64_t id){return id==local;};
        CheckTimeouts(For(0).RequestedAt+std::chrono::seconds(16));
        assert(For(0).Pending&&For(0).ActiveRequestId==local&&For(0).LastError.empty());
        LocalWaiting={};respond(0,28,true,false);
    }
    assert(Retry(0));const auto oldCancel=For(0).CancelGeneration;
    CheckTimeouts(For(0).RequestedAt+std::chrono::seconds(16));
    assert(!For(0).Pending&&!For(0).LastError.empty()&&For(0).CancelGeneration>oldCancel);
    // A late response after timeout must not erase a newer request's data.
    assert(Retry(0));
    const auto lastGoodBeforeLate=For(0).Rows;
    ApplyWindow({{"Category",0},{"CancelGeneration",oldCancel},{"Rows",json::array({{{"Path","stale"}}})}},100);
    assert(For(0).Pending&&For(0).Rows==lastGoodBeforeLate);
    For(1)=State{};json fallback={{"Definitions",json::array({{{"Key","native"}}})}};Overlay(fallback,1);assert(fallback["Definitions"].size()==1);
    For(0)=State{};For(0).Started=true;For(0).Pending=true;
    json live={{"Items",json::array({{{"Path","/Game/Real.Item"},{"Icon","/Game/Icons/Real.Real"}}})}};
    Overlay(live,0);assert(live["Items"].size()==1&&live["Items"][0]["Icon"]=="/Game/Icons/Real.Real");
    InvalidateSources(true);Overlay(live,0);assert(live["Items"].size()==1);assert(Search(0,"removed item"));
    InvalidateSources(false);assert(Search(0,"fresh"));const auto cancelled=For(0).CancelGeneration;assert(Search(0,"new"));
    ApplyWindow({{"Category",0},{"CancelGeneration",cancelled},{"Rows",json::array({{{"Path","stale-source"}}})}},101);assert(For(0).Rows.empty());
    // Source inspection may complete after the UI's first browse. Its cancel
    // fence must survive FirstOpen and world-generation resets on either lane.
    std::atomic<uint64_t> fence=0;unsigned accepted=0;
    ConfigureRemote([&](json request){const auto cancel=request.at("CancelGeneration").get<uint64_t>();if(cancel<fence)return false;++accepted;return true;},
        [&](int category,uint64_t cancel){if(category==0)fence=std::max(fence.load(),cancel);});
    InvalidateSources(false);DrainCancellations();assert(fence>1);accepted=0;
    PS::SpawnToolRequests::Generation=12;FirstOpen(12);
    assert(accepted==1&&For(0).Pending&&For(0).CancelGeneration>=fence);
    ResetForGeneration(13);PS::SpawnToolRequests::Generation=13;FirstOpen(13);
    assert(accepted==2&&For(0).CancelGeneration>=fence);
    // A native clone/hover icon confirmation updates all cached searches and
    // survives stale in-flight basic rows without creating new catalogue items.
    For(0)=State{};auto& cloneWindow=For(0);cloneWindow.CancelGeneration=fence;cloneWindow.RuntimeGeneration=13;cloneWindow.Started=true;
    const json stale={{"Path","/Game/RuneSchema/MyClones/Helm.Helm"},{"Icon","/Game/UI/Source.Source"}};
    cloneWindow.Rows=json::array({stale});cloneWindow.Cache["11:helm"]={cloneWindow.Rows,"",false,13};
    RecordNativeIcon(stale.at("Path"),"/Mod/UI/Clone.Clone");assert(cloneWindow.Rows[0]["Icon"]=="/Mod/UI/Clone.Clone");
    assert(cloneWindow.Cache.at("11:helm").Rows[0]["Icon"]=="/Mod/UI/Clone.Clone");
    assert(Request(0,"Search","helm",true,1));
    ApplyWindow({{"Category",0},{"CancelGeneration",cloneWindow.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",cloneWindow.ActiveRequestId},
        {"Reset",true},{"Rows",json::array({stale})},{"HasMore",false}},102);
    assert(cloneWindow.Rows.size()==1&&cloneWindow.Rows[0]["Icon"]=="/Mod/UI/Clone.Clone");
    RecordNativeIcon(stale.at("Path"),"");assert(cloneWindow.Rows[0]["Icon"]=="");
    InvalidateSources(false);assert(NativeIcons.empty());
    InvalidateSources(false);resetFixture();auto& cached=For(0);cached.Started=true;cached.RuntimeGeneration=13;cached.HasMore=false;cached.Coverage="cached";
    for(int i=0;i<MaxCachedQueries;++i){cached.Query="query"+std::to_string(i);cached.Rows=json::array({{{"Path","/Game/I"+std::to_string(i)}}});SaveCache(0);}
    assert(RestoreCache(0,"query0",13));cached.Query="new";cached.Rows=json::array({{{"Path","/Game/New"}}});SaveCache(0);
    // Collapsed dye/trim variants (the default) are part of the item browse key.
    assert(cached.Cache.size()==MaxCachedQueries&&cached.Cache.contains("11v:query0")&&!cached.Cache.contains("11v:query1"));
    PS::HelpyRuntimePreferences::CollapseVariants=false;assert(!RestoreCache(0,"query0",13));
    PS::HelpyRuntimePreferences::CollapseVariants=true;
    assert(RestoreCache(0,"query0",13)&&cached.Coverage=="cached");
    const auto cachedSubmissions=accepted;assert(Search(0,"query0")&&accepted==cachedSubmissions&&!cached.Pending);
    cached.Query="empty";cached.Rows=json::array();cached.HasMore=false;SaveCache(0);
    assert(RestoreCache(0,"empty",13)&&cached.Rows.empty()&&!cached.HasMore);
    assert(!RestoreCache(0,"query0",14));
    cached.Query.clear();cached.Rows=json::array({{{"Path","/FutureExpansion/Items/X.X"},{"SourceKind","unknown"}}});cached.HasMore=false;SaveCache(0);
    const auto metadataRequests=accepted;const auto metadataRevision=For(0).RowsRevision;RefreshSourceMetadata({},{"futureexpansion"});
    assert(For(0).RowsRevision!=metadataRevision);
    assert(accepted==metadataRequests&&cached.Rows[0]["SourceKind"]=="expansion"&&cached.Cache.at("11v:@alphabetical").Rows[0]["SourceKind"]=="expansion");
    InvalidateSources(true);assert(RestoreCache(0,"query0",13)&&cached.CheckingChanges);
    assert(Search(0,"query0")&&cached.Pending&&cached.Rows.size()==1); // Stale search remains visible while refreshing.
    InvalidateSources(false);resetFixture();assert(Request(0,"Alphabetical","",true,28));
    auto& waiting=For(0);const auto beforeWait=accepted;
    ApplyWindow({{"Category",0},{"CancelGeneration",waiting.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",waiting.ActiveRequestId},
        {"Rows",json::array()},{"NextCursor","W:1"},{"HasMore",true},{"AlphabeticalReady",false}},103);
    assert(waiting.PreparingAlphabetical&&!waiting.Pending&&accepted==beforeWait);
    assert(!RequestMore(0)); // Do not hammer the host while its file worker verifies mounts.
    waiting.ResumeAt={};assert(RequestMore(0)&&accepted==beforeWait+1);
    for(unsigned i=0;i<5;++i){auto& pending=For(0);ApplyWindow({{"Category",0},{"CancelGeneration",pending.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",pending.ActiveRequestId},
        {"Rows",json::array()},{"NextCursor",pending.NextCursor},{"HasMore",true},{"AlphabeticalReady",false},{"PopulationStage","reading-catalogue"}},104+i);
        assert(pending.LastError.empty()&&pending.StalledWindows==0&&pending.PopulationStage=="reading-catalogue");pending.ResumeAt={};assert(RequestMore(0));}
    // Same-query reload keeps usable rows through empty cache-wait slices,
    // then replaces (not appends to) them when fresh rows arrive.
    InvalidateSources(false);resetFixture();auto& stable=For(0);stable.RuntimeGeneration=13;stable.Started=true;stable.Query="keep";
    stable.Rows=json::array({{{"Path","/Game/Old"}}});stable.HasMore=false;
    assert(Retry(0)&&stable.Refreshing&&stable.Rows.size()==1);
    ApplyWindow({{"Category",0},{"CancelGeneration",stable.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",stable.ActiveRequestId},
        {"Reset",true},{"Rows",json::array()},{"NextCursor","W:cache"},{"HasMore",true},{"PopulationStage","reading-catalogue"}},120);
    assert(stable.Refreshing&&stable.Rows[0]["Path"]=="/Game/Old");stable.ResumeAt={};assert(FillTo(0,1));
    ApplyWindow({{"Category",0},{"CancelGeneration",stable.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",stable.ActiveRequestId},
        {"Rows",json::array({{{"Path","/Game/New"}}})},{"HasMore",false}},121);
    assert(!stable.Refreshing&&stable.Rows.size()==1&&stable.Rows[0]["Path"]=="/Game/New");
    assert(Search(0,"different")&&!stable.Refreshing&&stable.Rows.empty()); // No stale rows across queries.
    InvalidateSources(false);resetFixture();auto& paged=For(0);paged.RuntimeGeneration=13;paged.Started=true;paged.Query="red dye";paged.HasMore=false;paged.FillTarget=120;
    for(int i=0;i<120;++i)paged.Rows.push_back({{"Path","/Mod/Old"+std::to_string(i)}});
    assert(Retry(0)&&paged.Refreshing&&paged.FillTarget>=120&&paged.RefreshRequired==120);
    for(int start=0;start<120;start+=24){
        json replacement=json::array();for(int i=start;i<start+24;++i)replacement.push_back({{"Path","/Mod/New"+std::to_string(i)}});
        ApplyWindow({{"Category",0},{"CancelGeneration",paged.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",paged.ActiveRequestId},
            {"Reset",start==0},{"Rows",replacement},{"NextCursor","P:refresh:"+std::to_string(start+24)},{"HasMore",true},{"AlphabeticalReady",true}},200+start);
        assert(paged.Rows.size()==120); // A page-three view never collapses to page one.
        if(start<96)assert(paged.Refreshing&&paged.Rows[80]["Path"]=="/Mod/Old80");
    }
    assert(!paged.Refreshing&&paged.RefreshRows.empty()&&paged.Rows[80]["Path"]=="/Mod/New80");
    assert(Retry(0));
    ApplyWindow({{"Category",0},{"CancelGeneration",paged.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",paged.ActiveRequestId},
        {"Reset",true},{"Rows",json::array({{{"Path","/Mod/OnlyRemaining"}}})},{"HasMore",false},{"AlphabeticalReady",true}},340);
    assert(!paged.Refreshing&&paged.Rows.size()==1&&paged.Rows[0]["Path"]=="/Mod/OnlyRemaining"); // Real deletions still apply.
    assert(Search(0,"another query")&&paged.RefreshRows.empty()&&paged.Rows.empty());
    // Exercise the real native wrapper's progress forwarding: asynchronous
    // cache waits legitimately retain the same cursor for multiple replies.
    assert(Search(0,"Health"));
    for(int i=0;i<8;++i){auto& search=For(0);
        json response={{"Category",0},{"CancelGeneration",search.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",search.ActiveRequestId},
            {"Rows",json::array()},{"NextCursor",""},{"HasMore",true},{"AlphabeticalReady",false}};
        PS::CatalogWindowProgress::Forward(response,{{"PopulationStage","filtering-cache"},{"PopulationDone",4096},{"PopulationTotal",38984},{"CacheHit",true},{"CheckingChanges",true}});
        ApplyWindow(response,130+i);
        assert(search.LastError.empty()&&search.StalledWindows==0&&!search.Pending&&search.PreparingAlphabetical);
        assert(search.PopulationStage=="filtering-cache"&&search.PopulationDone==4096&&search.PopulationTotal==38984&&search.CacheHit&&search.CheckingChanges);
        search.ResumeAt={};assert(RequestMore(0));
    }
    auto& health=For(0);
    ApplyWindow({{"Category",0},{"CancelGeneration",health.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",health.ActiveRequestId},
        {"Rows",json::array({{{"Path","/Game/TinctureHealth"},{"Name","Health Tincture"}}})},{"HasMore",false},{"AlphabeticalReady",true},{"PopulationStage","cached-items"}},140);
    assert(health.Rows.size()==1&&!health.Pending&&!health.PreparingAlphabetical&&health.LastError.empty());
    const auto beforeCachedHealth=accepted;assert(Search(0,"Health")&&accepted==beforeCachedHealth&&!health.Pending);
    assert(Search(0,"uncached"));const auto cancelId=health.CancelGeneration,requestId=health.ActiveRequestId;
    CancelLoading(0);assert(health.Stopped&&!health.Pending&&!health.PreparingAlphabetical&&health.LastError.empty());
    assert(!RequestMore(0));
    ApplyWindow({{"Category",0},{"CancelGeneration",cancelId},{"RuntimeGeneration",13},{"RequestId",requestId},
        {"Rows",json::array({{{"Path","/Game/Late"}}})},{"HasMore",false}},141);
    assert(health.Rows.empty()&&health.Stopped&&health.LastError.empty());
    assert(Search(0,"preview")&&!health.Stopped);
    ApplyWindow({{"Category",0},{"CancelGeneration",health.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",health.ActiveRequestId},
        {"Rows",json::array({{{"Path","/Mod/Cached"},{"Name","Cached"},{"SourceName","cached-mod"}}})},{"HasMore",false},{"AlphabeticalReady",true},{"CachePreview",true}},142);
    assert(health.CachePreview&&health.Rows.size()==1);
    assert(Search(0,"preview")&&health.CachePreview&&health.Rows[0]["SourceName"]=="cached-mod");
    InvalidateSources(false);
    assert(health.CachePreview&&health.Refreshing&&health.Pending&&health.Query=="preview"&&health.Rows.size()==1);
    assert(Retry(0)&&health.Refreshing&&health.Rows.size()==1);
    ApplyWindow({{"Category",0},{"CancelGeneration",health.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",health.ActiveRequestId},
        {"Reset",true},{"Rows",json::array()},{"HasMore",true},{"AlphabeticalReady",false},{"PopulationStage","discovering-items"}},143);
    assert(health.Rows.size()==1&&health.Rows[0]["SourceName"]=="cached-mod"&&health.Refreshing);
    const auto oldSourceFence=health.CancelGeneration,oldSourceRequest=health.ActiveRequestId;
    health.CachePreview=false;InvalidateSources(true); // Updater removes/replaces a file, not the mounted object.
    assert(health.Rows.size()==1&&health.Query=="preview"&&health.Pending&&health.Refreshing);
    json visible;Overlay(visible,0);assert(visible["Items"]==health.Rows);
    ApplyWindow({{"Category",0},{"CancelGeneration",oldSourceFence},{"RuntimeGeneration",13},{"RequestId",oldSourceRequest},
        {"Rows",json::array()},{"HasMore",false}},144);assert(health.Rows.size()==1&&health.Pending);
    ApplyWindow({{"Category",0},{"CancelGeneration",health.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",health.ActiveRequestId},
        {"Reset",true},{"Rows",json::array({{{"Path","/Mod/Updated"}}})},{"HasMore",false},{"AlphabeticalReady",true}},145);
    assert(health.Rows.size()==1&&health.Rows[0]["Path"]=="/Mod/Updated"&&!health.Refreshing);
    assert(Search(0,"new source search")); // No permanent source-removal latch.
    ConfigureRemote([](json){return true;},[](int,uint64_t){});
    auto& actors=For(1);actors=State{};actors.RuntimeGeneration=13;
    assert(Search(1,"old actors"));
    ApplyWindow({{"Category",1},{"CancelGeneration",actors.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",actors.ActiveRequestId},
        {"Rows",json::array({{{"Key","A"},{"Type","NPC"}}})},{"HasMore",false}},500);
    json actorSnapshot;Overlay(actorSnapshot,1);const auto oldRowsRevision=actorSnapshot.at("_CatalogRowsRevision");
    assert(Search(1,"empty actors"));Overlay(actorSnapshot,1);
    assert(actorSnapshot.at("Definitions").empty()&&actorSnapshot.at("_CatalogRowsRevision")!=oldRowsRevision);
    const auto emptyRowsRevision=actorSnapshot.at("_CatalogRowsRevision");
    ApplyWindow({{"Category",1},{"CancelGeneration",actors.CancelGeneration},{"RuntimeGeneration",13},{"RequestId",actors.ActiveRequestId},
        {"Rows",json::array({{{"Key","B"},{"Type","NPC"}}})},{"HasMore",false}},500);
    Overlay(actorSnapshot,1);assert(actorSnapshot.at("_CatalogRowsRevision")!=emptyRowsRevision);
    assert(Search(1,"old actors"));Overlay(actorSnapshot,1);
    assert(actorSnapshot.at("Definitions")[0]["Key"]=="A"&&actorSnapshot.at("_CatalogRowsRevision")!=oldRowsRevision);
    // A preference change cannot restore query pages from the previous policy.
    resetFixture();PS::HelpyRuntimePreferences::CacheFirst=false;PS::HelpyRuntimePreferences::PassiveRefresh=false;
    json captured;ConfigureRemote([&](json request){captured=std::move(request);return true;},[](int,uint64_t){});
    assert(Request(0,"Alphabetical","policy",true,28));
    const auto policy=PS::HelpyBrowsePolicy::Read(captured.at("BrowsePolicy"));assert(!policy.CacheFirst&&!policy.PassiveRefresh);
    For(0).Pending=false;For(0).Rows=json::array({{{"Path","/Game/PolicyItem.PolicyItem"}}});SaveCache(0);
    assert(RestoreCache(0,"policy",13));PS::HelpyRuntimePreferences::CacheFirst=true;assert(!RestoreCache(0,"policy",13));
    assert(!policy.UseBundle(true,false)&&policy.UseBundle(false,false)&&policy.UseBundle(true,true));
    assert(PS::HelpyBrowsePolicy::Read(json::object()).UseBundle(true,false));
    for(const auto invalid:{json{{"loadOrder","unknown"}},json{{"loadOrder",3}}}){
        bool refused=false;try{(void)PS::HelpyBrowsePolicy::Read(invalid);}catch(const std::exception& e){refused=std::string(e.what()).find("RS-CACHE-013")!=std::string::npos;}assert(refused);
    }
    for(const auto invalid:{json{{"passiveRefresh","yes"}},json::array()}){
        bool refused=false;try{(void)PS::HelpyBrowsePolicy::Read(invalid);}catch(const std::exception& e){refused=std::string(e.what()).find("RS-CFG-001")!=std::string::npos;}assert(refused);
    }
    PS::HelpyRuntimePreferences::CacheFirst=true;PS::HelpyRuntimePreferences::PassiveRefresh=true;
    {   // Slot and gear pickers see every known item, not the browse preview an Item Bay search leaves.
        resetFixture();auto& state=For(0);state.Started=true;state.HasMore=false;state.RuntimeGeneration=10;
        for(int i=0;i<100;++i)state.Rows.push_back({{"Path","/Game/Item"+std::to_string(i)},{"Name","Item "+std::to_string(i)}});
        state.Query="";SaveCache(0);state.BrowsePreview=json::array();
        for(size_t i=0;i<size_t(InitialRows);++i)state.BrowsePreview.push_back(state.Rows[i]);
        state.Query="sword";state.Rows=json::array({{{"Path","/Game/Sword"},{"Name","Sword"}}});
        std::set<std::string> known;ForEachKnownItem(10,[&](const json& rows){for(const auto& row:rows)known.insert(row.at("Path").get<std::string>());});
        assert(BrowseRows().size()==size_t(InitialRows));assert(known.size()==101&&known.contains("/Game/Sword")&&known.contains("/Game/Item99"));
        size_t other=0;ForEachKnownItem(11,[&](const json& rows){other+=rows.size();});assert(other==0);
        resetFixture();
    }
    {   // Pages that only append keep an append chain, so copies of earlier revisions stay valid prefixes.
        resetFixture();auto& state=For(0);state.Started=true;state.RuntimeGeneration=10;state.Query="ore";
        const auto page=[&](std::initializer_list<const char*> paths,bool reset=false){json rows=json::array();for(const auto* path:paths)rows.push_back({{"Path",path},{"Name",path}});
            ApplyWindow({{"Category",0},{"CancelGeneration",state.CancelGeneration},{"RuntimeGeneration",10},{"Reset",reset},{"HasMore",true},{"NextCursor","next"},{"Rows",rows}},1);};
        page({"/Game/A","/Game/B"},true);const auto first=state.RowsRevision;const auto firstCount=state.Rows.size();
        assert(!AppendedSince(state,first-1,0)); // a reset is never an append
        page({"/Game/C"});const auto second=state.RowsRevision;assert(AppendedSince(state,first,firstCount)&&AppendedSince(state,second,3));
        page({"/Game/D","/Game/E"});assert(AppendedSince(state,first,firstCount)&&AppendedSince(state,second,3)&&state.Rows.size()==5);
        assert(!AppendedSince(state,first,6)&&!AppendedSince(state,0,0));
        // The cached copy of this query grows by appending, and still equals the rows.
        const auto cached=std::find_if(state.Cache.begin(),state.Cache.end(),[](const auto& entry){return entry.first.ends_with(":ore");});
        assert(cached!=state.Cache.end()&&cached->second.Rows==state.Rows&&cached->second.RowsRevision==state.RowsRevision);
        // Merging a duplicate path changes an existing row: the chain breaks.
        page({"/Game/B"});assert(!AppendedSince(state,first,firstCount)&&!AppendedSince(state,state.RowsRevision-1,5));
        page({"/Game/F"});const auto merged=state.RowsRevision;assert(!AppendedSince(state,first,firstCount));
        page({"/Game/G"});assert(AppendedSince(state,merged,6)&&cached->second.Rows==state.Rows);
        // Any other row change (here a native icon update) breaks it too.
        RecordNativeIcon("/Game/A","/Game/Icons/A.A");assert(!AppendedSince(state,merged,6));
        page({"/Game/H"});assert(cached->second.Rows==state.Rows&&state.Rows[0].at("Icon")=="/Game/Icons/A.A");
        NativeIcons.clear();resetFixture();
    }
    ClearRemote();
}
