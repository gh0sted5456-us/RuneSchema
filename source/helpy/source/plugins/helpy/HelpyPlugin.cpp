#include <windows.h>
#include <shellapi.h>
#include <cstring>
#include <memory>
#include <new>
#include <map>
#include <mutex>
#include <deque>
#include <condition_variable>
#include <functional>
#include <future>
#include <thread>
#include <type_traits>
#include <vector>
#include "Runtime/RuneSchemaPluginApi.h"
#include "Core/ProcessExitFuture.h"
#include "Runtime/PluginRuntimeServices.h"
#include "Generator/HelpyStandaloneWindow.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/ItemIconCache.h"
#include "Generator/HelpyIconPacks.h"
#include "Generator/HelpyIconTrace.h"
#include "Generator/LazyCatalog.h"
#include "Generator/AuthoringClient.h"
#include "Generator/ToolRequest.h"
#include "Core/HelpyRestrictions.h"
#include "Runtime/HelpySettings.h"
#include "Generator/RuneSchemaSettingsPanel.h"
#include "Runtime/HelpyPaths.h"
#include "Core/HelpyEnvironment.h"
#include "Core/HelpyBranding.h"
#include "Core/HelpyInventoryService.h"
#include "Core/RuneSchemaProfile.h"
#include "Core/HelpySourceCache.h"
#include "Runtime/HelpyUpdates.h"
#include "Runtime/HelpyDownloads.h"
#include "Runtime/HelpyMapCache.h"

namespace {
HMODULE Module{};
constexpr RuneSchemaPluginDescriptor Descriptor{sizeof(RuneSchemaPluginDescriptor),RUNESCHEMA_PLUGIN_API_VERSION,
    "RuneSchema.Helpy","RSMK (RuneSchema Modding Kit)",PS::HelpyBranding::Version};
using SharedSnapshot=std::shared_ptr<const nlohmann::json>;
using CatalogPieces=std::map<std::string,SharedSnapshot,std::less<>>;
CatalogPieces ShareCatalog(const SharedSnapshot& snapshot){
    CatalogPieces fields;
    for(auto it=snapshot->begin();it!=snapshot->end();++it)if(it.key()!="Players")
        fields.emplace(it.key(),SharedSnapshot(snapshot,&it.value()));
    return fields;
}
// One persistent thread runs icon and catalog submits in posting order, so a
// busy icon grid no longer starts a thread per core call. Started on first
// use; Stop() discards queued work and joins after the current call.
class SubmitWorker {
    std::mutex m_mutex;std::condition_variable m_wake;std::deque<std::function<void()>> m_tasks;bool m_stop=false;std::thread m_thread;
    void Run(){
        for(;;){
            std::function<void()> task;
            {std::unique_lock lock(m_mutex);m_wake.wait(lock,[this]{return m_stop||!m_tasks.empty();});if(m_stop)return;
                task=std::move(m_tasks.front());m_tasks.pop_front();}
            task();
        }
    }
public:
    SubmitWorker()=default;SubmitWorker(const SubmitWorker&)=delete;SubmitWorker& operator=(const SubmitWorker&)=delete;
    // After Stop() the returned future is ready with a broken promise.
    template<class F> std::future<std::invoke_result_t<F&>> Post(F task){
        using Result=std::invoke_result_t<F&>;
        auto packaged=std::make_shared<std::packaged_task<Result()>>(std::move(task));auto future=packaged->get_future();
        {std::lock_guard lock(m_mutex);if(m_stop)return future;
            if(!m_thread.joinable())m_thread=std::thread([this]{Run();});
            m_tasks.emplace_back([packaged]{(*packaged)();});}
        m_wake.notify_one();return future;
    }
    void Stop(){
        std::deque<std::function<void()>> dropped;
        {std::lock_guard lock(m_mutex);m_stop=true;dropped.swap(m_tasks);}
        m_wake.notify_all();dropped.clear();
        // Windows has already stopped worker threads during process exit.
        if(m_thread.joinable()){if(PS::ProcessExitInProgress.load())m_thread.detach();else m_thread.join();}
    }
    ~SubmitWorker(){Stop();}
};
struct State {const RuneSchemaHostApi* Host{};std::unique_ptr<PS::HelpyStandaloneWindow> Window;
    struct CatalogReply {nlohmann::json Request;bool Accepted=false;uint64_t Connection=0,Generation=0;};
    PS::ProcessExitFuture<CatalogReply> CatalogSubmit;std::deque<nlohmann::json> CatalogQueue;
    struct IconRequest {std::string Icon;uint64_t Connection,Generation;unsigned Retries=0;};
    // Retry: refused because the game mailbox was full. Failed: rejected outright.
    // Legacy: the core predates batched IconSubmit; everything is resent singly.
    struct IconReply {std::vector<IconRequest> Retry,Failed;bool Legacy=false;};
    PS::ProcessExitFuture<IconReply> IconSubmit;std::deque<IconRequest> IconQueue;
    bool IconBatches=true;std::chrono::steady_clock::time_point NextIconSubmit{};
    // Only the pending host read owns this buffer, across successive workers.
    std::vector<char> HostReadBuffer;
    PS::ProcessExitFuture<nlohmann::json> HostRead;bool ReadingMetadata=false;uint64_t ReadingRevision=0,ReadingConnection=0;
    PS::ProcessExitFuture<nlohmann::json> SourceRead;
    std::atomic<uint64_t> ConnectionEpoch=0;
    std::atomic<bool> PushActive=false;
    std::atomic<bool> RelayOnly=false;
    std::atomic<bool> ToolsAvailable=false,ToolsWaiting=false;std::atomic<uint64_t> ToolsGeneration=1;
    std::mutex ToolsMutex;uint64_t ToolsRevision=0; SharedSnapshot ToolsResult;CatalogPieces ToolsCatalog;nlohmann::json Players=nlohmann::json::array();std::deque<nlohmann::json> IconResults;
    std::map<uint64_t,nlohmann::json> Completed;std::map<uint64_t,std::string> IconDictionary;std::deque<nlohmann::json> QueryResults;uint64_t HostRevision=0;std::chrono::steady_clock::time_point NextHostRead{};
    nlohmann::json MapGroundReply=nlohmann::json::object();std::chrono::steady_clock::time_point NextMetadataRead{};
    bool LoggedQuery=false,LoggedRows=false,LoggedIcon=false;std::atomic<bool> InventoryReady=false,HeadlessServer=false;
    // Last members: destroyed (joined) first, while everything their tasks touch is alive.
    // Icons and catalog queries use separate workers so a slow icon call never
    // delays a search, and a slow search never delays icons.
    SubmitWorker Submits,CatalogSubmits;};
bool CallCore(State* state,const nlohmann::json& request,nlohmann::json& response,
              std::vector<char>* readBuffer=nullptr) {
    try {
    if(!state||!state->Host)return false;
    const auto input=request.dump();
    const auto action=request.value("Action",std::string{});
    const bool hudExtension=action=="HudExtensions";
    const bool hudRead=hudExtension&&request.at("Payload").value("Action",std::string{})=="List";
    const bool readOnly=action=="GameplayEvents"||action=="Read"||action=="AuthoringSnapshot"||action=="SettingsRead"||action=="QuickLoadRead"||action=="AdditionalLoggingRead"||action=="ModsRead"||action=="IconCacheOwnership"||action=="IconCacheBuildRead"||action=="IconCacheSources"||action=="CrashDumpRead"||action=="HelpyModMenuRead"||hudRead;
    uint32_t size=0;
    thread_local std::vector<char> threadOutput;
    auto& output=readBuffer?*readBuffer:threadOutput;
    const bool maximum=action=="Completed"||action=="SettingsSave"||action=="ModsSave"||action=="ModsImport"||action=="QuickLoadSave"||action=="AdditionalLoggingSave"||action=="CrashDumpSave";
    uint32_t capacity=(action=="HelpyNativeOverlay"||hudExtension)?8192:maximum?RUNESCHEMA_PLUGIN_MAX_MESSAGE:4096;
    if(readOnly)capacity=static_cast<uint32_t>(std::clamp<size_t>(output.size(),8192,65536));
    if(output.size()<capacity)output.resize(capacity);
    auto shrinkOutput=[&]()noexcept{
        if(output.capacity()>65536){
            std::vector<char> compact(8192);
            output.swap(compact);
        }
    };
    auto code=state->Host->CallService(Descriptor.Id,"runeschema.tools",input.c_str(),output.data(),capacity,&size);
    if(readOnly&&code==RS_PLUGIN_BUFFER_TOO_SMALL&&size>capacity&&size<=RUNESCHEMA_PLUGIN_MAX_MESSAGE){capacity=size;if(output.size()<capacity)output.resize(capacity);code=state->Host->CallService(Descriptor.Id,"runeschema.tools",input.c_str(),output.data(),capacity,&size);}
    if(code!=RS_PLUGIN_OK||!size||size>capacity){shrinkOutput();return false;}
    if(output[size-1]=='\0')--size;
    response=nlohmann::json::parse(output.data(),output.data()+size);
    shrinkOutput();
    return true;
    }catch(...){return false;}
}
int32_t RS_PLUGIN_CALL About(void*,const char*,char* response,uint32_t capacity,uint32_t* size) {
    if(!size)return RS_PLUGIN_INVALID_ARGUMENT;
    try{
        static const auto value=nlohmann::json{{"plugin",Descriptor.Id},{"version",Descriptor.Version},{"ui","standalone-exe"},{"umg",false}}.dump();
        *size=static_cast<uint32_t>(value.size()+1);
        if(!response||capacity<*size)return RS_PLUGIN_BUFFER_TOO_SMALL;std::memcpy(response,value.c_str(),*size);return RS_PLUGIN_OK;
    }catch(...){return RS_PLUGIN_FAILED;}
}
int32_t RS_PLUGIN_CALL DesktopStatus(void* context,const char*,char* response,uint32_t capacity,uint32_t* size){
    auto* state=static_cast<State*>(context);if(!state||!size)return RS_PLUGIN_INVALID_ARGUMENT;
    const bool headless=state->HeadlessServer.load(std::memory_order_acquire);
    const bool ready=headless||(state->Window&&state->Window->Ready());
    const auto value=nlohmann::json{{"Ready",ready},{"Headless",headless},{"TrayReady",state->Window&&state->Window->TrayReady()},{"WindowVisible",state->Window&&state->Window->WindowVisible()}}.dump();*size=static_cast<uint32_t>(value.size()+1);
    if(!response||capacity<*size)return RS_PLUGIN_BUFFER_TOO_SMALL;std::memcpy(response,value.c_str(),*size);return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL InventoryService(void* context,const char* requestJson,char* response,uint32_t capacity,uint32_t* size){
    auto* state=static_cast<State*>(context);if(!state||!requestJson||!size)return RS_PLUGIN_INVALID_ARGUMENT;
    try{
        const auto request=nlohmann::json::parse(requestJson);const auto action=request.value("Action",std::string{});
        // Mutations return bounded acknowledgements, not the complete storage document.
        if(PS::HelpyInventoryService::Mutating(action)&&(!response||capacity<PS::HelpyInventoryService::MutationReplyBytes)){*size=PS::HelpyInventoryService::MutationReplyBytes;return RS_PLUGIN_BUFFER_TOO_SMALL;}
        nlohmann::json value;
        if(action!="Capabilities"&&!state->InventoryReady.load())value={{"Error","Helpy inventory service is not initialized"}};
        else try{value=PS::HelpyInventoryService::Run(PS::HostServices::StateDirectory(),request);}
        catch(const std::exception& error){value={{"Error",error.what()}};}
        const auto text=value.dump();if(text.size()+1>RUNESCHEMA_PLUGIN_MAX_MESSAGE)return RS_PLUGIN_FAILED;
        *size=static_cast<uint32_t>(text.size()+1);if(!response||capacity<*size)return RS_PLUGIN_BUFFER_TOO_SMALL;
        std::memcpy(response,text.c_str(),*size);return RS_PLUGIN_OK;
    }catch(...){return RS_PLUGIN_FAILED;}
}
std::pair<uint64_t,nlohmann::json> BuildReceipt(const nlohmann::json& result) {
    // Progress retains the mutation slot; only final acknowledgements complete it.
    if(result.value("_InProgress",false))return {};
    const auto id=result.value("_RequestId",uint64_t{});if(!id)return {};
    nlohmann::json receipt={{"Status",result.value("Status",std::string("Completed."))}};
    for(const auto* key:{"InventorySnapshot","EquipmentAction","InventoryAction","StorageResult","JournalCatalog","GrantResults","SpawnResult","SpawnDefinition","CloneResult","CloneSource","CloneAppearance","ItemDetails","MapSnapshot","MapBuildings","MapPoint","RecipeExportResult","RecipeWorkspaceCatalog","RecipeWorkspaceSource","ItemOverrideExportResult","KitMetadata","NativeContracts","ServerControl","SkillEdit","DestroyResult","VaultTakeResult"})
        if(result.contains(key))receipt[key]=result[key];
    return {id,std::move(receipt)};
}
void StoreReceipt(State* state,std::pair<uint64_t,nlohmann::json> receipt){
    if(!receipt.first)return;
    state->Completed[receipt.first]=std::move(receipt.second);while(state->Completed.size()>16)state->Completed.erase(state->Completed.begin());
}
// Called under ToolsMutex for both push and read recovery. No world-scoped
// roster, role, receipt or icon reply may leak into the next session.
void ResetToolsSession(State* state){
    state->ToolsResult.reset();state->ToolsCatalog.clear();state->Players=nlohmann::json::array();
    state->MapGroundReply=nlohmann::json::object();state->IconResults.clear();state->IconDictionary.clear();state->Completed.clear();state->QueryResults.clear();
    state->HostRevision=0;state->LoggedQuery=false;state->LoggedRows=false;state->LoggedIcon=false;
}
int32_t RS_PLUGIN_CALL DesktopConnection(void* context,const char* input,char*,uint32_t,uint32_t* size){
    auto* state=static_cast<State*>(context);if(!state||!input||!size)return RS_PLUGIN_INVALID_ARGUMENT;
    try{const auto value=nlohmann::json::parse(input);const auto pid=value.at("Pid").get<uint32_t>();
        PS::PluginRuntimeServices::GameProcessId=pid;
        ++PS::PluginRuntimeServices::ConnectionEpoch;
        {std::lock_guard lock(state->ToolsMutex);++state->ConnectionEpoch;PS::HonestPlay::DisplayMask=0;state->PushActive=false;ResetToolsSession(state);state->ToolsAvailable=false;state->ToolsWaiting=false;state->ToolsGeneration=1;++state->ToolsRevision;}
        PS::PluginRuntimeServices::ConnectionChanged=true;PS::LazyCatalog::BackendSignal(1);*size=0;return RS_PLUGIN_OK;
    }catch(...){return RS_PLUGIN_INVALID_ARGUMENT;}
}
int32_t RS_PLUGIN_CALL ToolsPush(void* context,const char* requestJson,char*,uint32_t,uint32_t* size) {
    auto* state=static_cast<State*>(context);if(!state||!requestJson||!size)return RS_PLUGIN_INVALID_ARGUMENT;
    if(state->RelayOnly.load()){*size=0;return RS_PLUGIN_OK;}
    try {
        const auto message=nlohmann::json::parse(requestJson);const auto kind=message.value("Kind",std::string{});std::string diagnostic;
        auto payload=message.value("Payload",nlohmann::json::object());const auto generation=message.value("Generation",uint64_t{1});
        SharedSnapshot incoming;CatalogPieces fields;std::pair<uint64_t,nlohmann::json> receipt;
        auto players=nlohmann::json();
        if(kind=="bootstrap")incoming=std::make_shared<const nlohmann::json>(payload.value("Result",nlohmann::json::object()));
        else if(kind=="catalog"||kind=="result"||kind=="clear"){
            if((kind=="catalog"||kind=="result")&&payload.contains("Players")&&payload["Players"].is_array())players=payload["Players"];
            if(kind=="result")receipt=BuildReceipt(payload);
            incoming=std::make_shared<const nlohmann::json>(std::move(payload));
            if(kind=="catalog")fields=ShareCatalog(incoming);
        }
        {
            std::lock_guard lock(state->ToolsMutex);
            if(generation<state->ToolsGeneration.load()){*size=0;return RS_PLUGIN_OK;}
            if(generation!=state->ToolsGeneration.load())ResetToolsSession(state);
            if(message.contains("HelpyRestrictions"))
                PS::HonestPlay::DisplayMask=message.at("HelpyRestrictions").get<uint32_t>()&PS::HonestPlay::All;
            if(kind=="restrictions"){++state->ToolsRevision;*size=0;return RS_PLUGIN_OK;}
            state->PushActive=true;
            state->ToolsAvailable=message.value("Available",false);state->ToolsWaiting=message.value("Waiting",false);
            state->ToolsGeneration=generation;if(kind!="icon")++state->ToolsRevision;
            if(kind=="bootstrap")state->ToolsResult.swap(incoming);
            else if(kind=="mapground")state->MapGroundReply=std::move(payload);
            else if(kind=="catalog") {
                if(players.is_array())state->Players.swap(players);
                for(auto& [key,value]:fields)state->ToolsCatalog[key].swap(value);
            }
            else if(kind=="query") {
                if(payload.contains("CatalogWindow")&&payload["CatalogWindow"].is_object()) {
                    auto& window=payload["CatalogWindow"];
                    if(window.contains("Dictionary")&&window["Dictionary"].is_object()) {
                        if(state->IconDictionary.size()>8192)state->IconDictionary.clear();
                        const auto& dict=window["Dictionary"];if(dict.contains("Icons")&&dict["Icons"].is_array())for(const auto& entry:dict["Icons"])
                            if(entry.is_object()&&entry.contains("Id")&&entry["Id"].is_number_unsigned()&&entry.contains("Value")&&entry["Value"].is_string())state->IconDictionary[entry["Id"].get<uint64_t>()]=entry["Value"].get<std::string>();
                    }
                    if(window.contains("Rows")&&window["Rows"].is_array())for(auto& row:window["Rows"])if(row.is_object()) {
                        for(const auto* key:{"Path","Name","Icon","Class","Type","Category","InternalName","PersistenceID","Tags"})if(row.contains(key)&&!row[key].is_string())row.erase(key);
                        if(!row.contains("Icon")&&row.contains("IconId")&&row["IconId"].is_number_unsigned()) {
                            const auto found=state->IconDictionary.find(row["IconId"].get<uint64_t>());if(found!=state->IconDictionary.end())row["Icon"]=found->second;
                        }
                        if(PS::HelpyIconTrace::Enabled()){
                            const auto correlation=row.value("Path",row.value("Name",std::string("<row>")));
                            PS::HelpyIconTrace::Event("plugin-row",correlation,
                                "name='"+row.value("Name",std::string{})+"' icon='"+row.value("Icon",std::string("<none>"))+
                                "' iconId="+(row.contains("IconId")?row["IconId"].dump():"0"));
                        }
                    }
                    window.erase("Dictionary");
                    const auto rows=window.contains("Rows")&&window["Rows"].is_array()?window["Rows"].size():0;
                    if(!state->LoggedQuery||(rows&&!state->LoggedRows)){
                        diagnostic="RSMK "+std::string(PS::HelpyBranding::Version)+" catalog received: category="+std::to_string(window.value("Category",-1))+" rows="+std::to_string(rows)+" more="+(window.value("HasMore",false)?"yes":"no");
                        state->LoggedQuery=true;if(rows)state->LoggedRows=true;
                    }
                }
                state->QueryResults.push_back(std::move(payload));while(state->QueryResults.size()>32)state->QueryResults.pop_front();
            }
            else if(kind=="icon"){
                if(!state->LoggedIcon){diagnostic="RSMK "+std::string(PS::HelpyBranding::Version)+" native icon reply received.";state->LoggedIcon=true;}
                state->IconResults.push_back(std::move(payload));while(state->IconResults.size()>128)state->IconResults.pop_front();}
            else if(kind=="result"){
                if(players.is_array())state->Players.swap(players);
                if(incoming->contains("PlayersDelta")&&incoming->at("PlayersDelta").is_object()) {
                    const auto& delta=incoming->at("PlayersDelta");if(delta.value("Reset",false))state->Players=nlohmann::json::array();
                    if(delta.contains("Removed")&&delta["Removed"].is_array())for(const auto& path:delta["Removed"])if(path.is_string())
                        for(auto it=state->Players.begin();it!=state->Players.end();)it=it->value("Path",std::string{})==path.get<std::string>()?state->Players.erase(it):++it;
                    const auto upsert=[&](const nlohmann::json& row){if(!row.is_object())return;const auto path=row.value("Path",std::string{});if(path.empty())return;for(auto& existing:state->Players)if(existing.value("Path",std::string{})==path){existing=row;return;}state->Players.push_back(row);};
                    if(delta.contains("Added")&&delta["Added"].is_array())for(const auto& row:delta["Added"])upsert(row);
                    if(delta.contains("Updated")&&delta["Updated"].is_array())for(const auto& row:delta["Updated"])upsert(row);
                }
                state->ToolsResult.swap(incoming);StoreReceipt(state,std::move(receipt));
            }
            else if(kind=="profile")PS::PluginRuntimeServices::ProfileChanged=true;
            else if(kind=="clear"){ResetToolsSession(state);state->ToolsResult.swap(incoming);}
        }
        if(!diagnostic.empty()&&state->Host&&state->Host->Log)state->Host->Log(RS_LOG_INFO,Descriptor.Id,diagnostic.c_str());
        PS::LazyCatalog::BackendSignal(generation);*size=0;return RS_PLUGIN_OK;
    }catch(...){return RS_PLUGIN_FAILED;}
}
// Icons per IconSubmit call, mailbox-full retries before an icon reports an
// error to ItemIconCache (which then applies its own retry policy), and the
// pause after a full mailbox so a busy game thread is not polled every frame.
constexpr std::size_t IconBatchSize=8;constexpr unsigned IconMailboxRetries=240;
constexpr auto IconMailboxBackoff=std::chrono::milliseconds(50);
// Worker thread. Batch form: {Icons:[{Icon},...]} -> {Results:[{Accepted,Retry},...]} in order.
State::IconReply SubmitIcons(State* state,std::vector<State::IconRequest> batch,bool batched){
    State::IconReply out;
    if(batch.empty()||batch.front().Connection!=state->ConnectionEpoch.load()||batch.front().Generation!=state->ToolsGeneration.load())return out;
    nlohmann::json reply;
    if(!batched){
        for(auto& item:batch)if(!(CallCore(state,{{"Action","IconSubmit"},{"Icon",item.Icon}},reply)&&reply.value("Accepted",false)))out.Failed.push_back(std::move(item));
        return out;
    }
    auto icons=nlohmann::json::array();for(const auto& item:batch)icons.push_back({{"Icon",item.Icon}});
    if(!CallCore(state,{{"Action","IconSubmit"},{"Icons",std::move(icons)}},reply)){out.Failed=std::move(batch);return out;}
    const auto results=reply.find("Results");
    if(results==reply.end()||!results->is_array()){out.Legacy=true;out.Retry=std::move(batch);return out;}
    for(std::size_t i=0;i<batch.size();++i){
        const auto* row=i<results->size()&&(*results)[i].is_object()?&(*results)[i]:nullptr;
        if(row&&row->value("Accepted",false))continue;
        if(!row||row->value("Retry",false))out.Retry.push_back(std::move(batch[i]));else out.Failed.push_back(std::move(batch[i]));
    }
    return out;
}
void PumpIcons(State* state){
    const auto connection=state->ConnectionEpoch.load(),generation=state->ToolsGeneration.load();
    const auto now=std::chrono::steady_clock::now();
    if(state->IconSubmit.valid()){
        if(state->IconSubmit.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        State::IconReply reply;try{reply=state->IconSubmit.get();}catch(...){}
        if(reply.Legacy)state->IconBatches=false;
        // Partially accepted batches: refused icons go back to the front in order.
        for(auto it=reply.Retry.rbegin();it!=reply.Retry.rend();++it){
            if(!reply.Legacy&&++it->Retries>IconMailboxRetries){reply.Failed.push_back(std::move(*it));continue;}
            state->IconQueue.push_front(std::move(*it));
        }
        if(!reply.Retry.empty()&&!reply.Legacy)state->NextIconSubmit=now+IconMailboxBackoff;
        if(!reply.Failed.empty()){std::lock_guard lock(state->ToolsMutex);
            for(auto& item:reply.Failed)if(item.Connection==connection&&item.Generation==generation)
                state->IconResults.push_back({{"Icon",std::move(item.Icon)},{"Status","Error"},{"Retryable",true},{"Error","Native icon request was not accepted."}});}
    }
    std::erase_if(state->IconQueue,[&](const auto& item){return item.Connection!=connection||item.Generation!=generation;});
    if(state->IconQueue.empty()||now<state->NextIconSubmit)return;
    const bool batched=state->IconBatches;
    std::vector<State::IconRequest> batch;const auto count=batched?std::min(IconBatchSize,state->IconQueue.size()):std::size_t{1};
    for(std::size_t i=0;i<count;++i){batch.push_back(std::move(state->IconQueue.front()));state->IconQueue.pop_front();}
    state->IconSubmit=state->Submits.Post([state,batch=std::move(batch),batched]()mutable{return SubmitIcons(state,std::move(batch),batched);});
}
bool ItemInspection(const nlohmann::json& request){return request.value("Action",std::string{})=="InspectClone"&&request.value("InspectDetails",false)&&request.value("_Source",std::string{})=="HelpyHover";}
void PumpCatalog(State* state){
    PumpIcons(state);
    if(state->CatalogSubmit.valid()){
        if(state->CatalogSubmit.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        State::CatalogReply result;try{result=state->CatalogSubmit.get();}catch(...){return;} // Worker stopped.
        if(result.Connection!=state->ConnectionEpoch.load()||result.Generation!=state->ToolsGeneration.load())result.Accepted=true;
        if(!result.Accepted&&ItemInspection(result.Request)){
            auto receipt=BuildReceipt({{"_RequestId",result.Request.at("_RequestId")},{"Status","Native details are unavailable; retry when the runtime is ready."}});
            std::lock_guard lock(state->ToolsMutex);StoreReceipt(state,std::move(receipt));state->ToolsWaiting=false;
        }else if(!result.Accepted){auto& request=result.Request;request["RuntimeGeneration"]=request.value("ClientGeneration",uint64_t{});
            request["Reset"]=false;request["HasMore"]=false;request["Error"]="The runtime did not accept this request. Retry when the world is ready.";
            PS::LazyCatalog::ApplyWindow(request,0);}
    }
    {
        std::deque<nlohmann::json> queries;uint64_t rev=0;
        {std::lock_guard lock(state->ToolsMutex);if(!state->QueryResults.empty()){queries.swap(state->QueryResults);rev=state->ToolsRevision;}}
        if(!queries.empty())PS::LazyCatalog::Apply(nlohmann::json{{"_QueryResults",nlohmann::json(std::move(queries))}},rev);
    }
    while(!state->CatalogQueue.empty()){
        auto request=std::move(state->CatalogQueue.front());state->CatalogQueue.pop_front();
        const bool inspect=ItemInspection(request);const int category=request.value("Category",-1);
        if(!inspect&&(category<0||category>2))continue;
        if(request.value("_Connection",uint64_t{})!=state->ConnectionEpoch.load()||request.value("_Generation",uint64_t{})!=state->ToolsGeneration.load()
            ||(!inspect&&(request.value("ClientGeneration",uint64_t{})!=state->ToolsGeneration.load()||request.value("CancelGeneration",uint64_t{})!=PS::LazyCatalog::For(category).CancelGeneration))){
            if(!inspect){auto& cat=PS::LazyCatalog::For(category);if(cat.Pending&&cat.ActiveRequestId==request.value("RequestId",uint64_t{})){cat.Pending=false;cat.ActiveRequestId=0;}}
            continue;
        }
        request.erase("_Connection");request.erase("_Generation");
        const auto connection=state->ConnectionEpoch.load(),generation=state->ToolsGeneration.load();
        state->CatalogSubmit=state->CatalogSubmits.Post([state,request=std::move(request),connection,generation,inspect]()mutable{
            nlohmann::json reply;const bool accepted=connection!=state->ConnectionEpoch.load()||generation!=state->ToolsGeneration.load()||
                (CallCore(state,{{"Action",inspect?"Submit":"QuerySubmit"},{"Request",request}},reply)&&reply.value("Accepted",false));
            return State::CatalogReply{std::move(request),accepted,connection,generation};
        });return;
    }
}
bool QueueCatalog(State* state,nlohmann::json request){
    PumpCatalog(state);
    request["_Connection"]=state->ConnectionEpoch.load();request["_Generation"]=state->ToolsGeneration.load();
    std::erase_if(state->CatalogQueue,[&](const auto& queued){return queued.value("Category",-1)==request.value("Category",-1)
        &&(queued.value("_Connection",uint64_t{})!=request.value("_Connection",uint64_t{})||queued.value("ClientGeneration",uint64_t{})!=request.value("ClientGeneration",uint64_t{})||queued.value("CancelGeneration",uint64_t{})<request.value("CancelGeneration",uint64_t{}));});
    if(state->CatalogQueue.size()>=8)return false;
    const auto priority=request.value("Priority",2);const auto at=std::find_if(state->CatalogQueue.begin(),state->CatalogQueue.end(),[&](const auto& queued){return queued.value("Priority",2)>priority;});
    state->CatalogQueue.insert(at,std::move(request));PumpCatalog(state);return true;
}
void SyncHost(State* state,bool force=false,bool metadata=false) {
    nlohmann::json reply;
    if(state->HostRead.valid()){
        if(!force&&state->HostRead.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        reply=state->HostRead.get();metadata=state->ReadingMetadata;
        std::lock_guard lock(state->ToolsMutex);
        if(state->ReadingConnection!=state->ConnectionEpoch.load()||state->ReadingRevision!=state->ToolsRevision)return;
    }else{
        const auto now=std::chrono::steady_clock::now();auto& next=metadata?state->NextMetadataRead:state->NextHostRead;if(!force&&now<next)return;
        const bool pushHealthy=state->PushActive.load(std::memory_order_relaxed)&&PS::PluginRuntimeServices::GameProcessId.load(std::memory_order_relaxed)!=0;
        next=now+std::chrono::seconds(pushHealthy?(metadata?30:15):(metadata?5:2));
        uint64_t revision;{std::lock_guard lock(state->ToolsMutex);revision=metadata?0:state->HostRevision;state->ReadingRevision=state->ToolsRevision;state->ReadingConnection=state->ConnectionEpoch.load();}
        const auto read=[state,revision,metadata]{
            nlohmann::json value;
            CallCore(state,{{"Action","Read"},{"Revision",revision},{"Category",metadata?-2:-1}},value,&state->HostReadBuffer);
            return value;
        };
        if(!force){state->ReadingMetadata=metadata;state->HostRead=std::async(std::launch::async,read);return;}
        reply=read();
    }
    if(!reply.is_object())return;
    SharedSnapshot incoming;CatalogPieces fields;std::pair<uint64_t,nlohmann::json> receipt;
    auto players=nlohmann::json();
    if(reply.contains("Snapshot")&&reply["Snapshot"].is_object()){
        auto& snapshot=reply["Snapshot"];
        if(!metadata){
            receipt=BuildReceipt(snapshot);
            if(snapshot.contains("Players")&&snapshot["Players"].is_array())players=snapshot["Players"];
        }
        incoming=std::make_shared<const nlohmann::json>(std::move(snapshot));
        fields=ShareCatalog(incoming);
    }
    std::lock_guard lock(state->ToolsMutex);
    const auto generation=reply.value("Generation",state->ToolsGeneration.load());
    if(generation<state->ToolsGeneration.load())return;
    if(state->ReadingConnection==state->ConnectionEpoch.load()&&state->ReadingRevision==state->ToolsRevision&&reply.contains("HelpyRestrictions"))
        PS::HonestPlay::DisplayMask=reply.at("HelpyRestrictions").get<uint32_t>()&PS::HonestPlay::All;
    if(metadata){
        const bool newWorld=generation!=state->ToolsGeneration.load();if(newWorld)ResetToolsSession(state);
        bool changed=newWorld||state->ToolsAvailable.load()!=reply.value("Available",false)||state->ToolsWaiting.load()!=reply.value("Waiting",false);
        state->ToolsGeneration=generation;state->ToolsAvailable=reply.value("Available",false);state->ToolsWaiting=reply.value("Waiting",false);
        for(const auto* key:{"ServerMods","RemoteAccess"})if(const auto it=fields.find(key);it!=fields.end()){
            auto& current=state->ToolsCatalog[key];
            if(!current||*current!=*it->second){current.swap(it->second);changed=true;}
        }
        if(changed)++state->ToolsRevision;return;
    }
    // An unchanged read is a heartbeat, not new catalogue data. Avoid a
    // pointless rebuild/sort of every visible row every two seconds.
    if(generation==state->ToolsGeneration.load()&&reply.value("Revision",state->HostRevision)==state->HostRevision
        &&reply.value("Available",false)==state->ToolsAvailable.load()&&reply.value("Waiting",false)==state->ToolsWaiting.load()
        &&!reply.contains("Snapshot"))return;
    if(generation!=state->ToolsGeneration.load()) {
        ResetToolsSession(state);
    }
    state->ToolsGeneration=generation;state->ToolsAvailable=reply.value("Available",false);state->ToolsWaiting=reply.value("Waiting",false);
    state->HostRevision=reply.value("Revision",state->HostRevision);
    if(incoming){
        StoreReceipt(state,std::move(receipt));
        if(players.is_array())state->Players.swap(players);
        state->ToolsResult.swap(incoming);
        for(auto& [key,value]:fields)state->ToolsCatalog[key].swap(value);
    }
    ++state->ToolsRevision;PS::LazyCatalog::BackendSignal(generation);
}
void ConfigureTransport(State* state) {
        PS::RuneSchemaSettingsPanel::Remote=[state](const nlohmann::json& request,nlohmann::json& result){return CallCore(state,request,result);};
        PS::HelpyIconPacks::RemoteBuild=[state](const nlohmann::json& request,nlohmann::json& result){return CallCore(state,request,result);};
        PS::HelpySourceCache::RemoteStamp.clear();
        PS::HelpySourceCache::RemoteSnapshot=[state](nlohmann::json& result){
            if(state->SourceRead.valid()){
                if(state->SourceRead.wait_for(std::chrono::seconds(0))!=std::future_status::ready){
                    PS::HelpySourceCache::Next=std::chrono::steady_clock::now()+std::chrono::milliseconds(100);
                    return false;
                }
                try{result=state->SourceRead.get();}catch(...){return false;}
                return result.is_object()&&!result.empty();
            }
            const auto known=PS::HelpySourceCache::RemoteStamp;
            try{
                state->SourceRead=std::async(std::launch::async,[state,known]{
                    nlohmann::json reply;
                    if(!CallCore(state,{{"Action","IconCacheSources"},{"Known",known}},reply))return nlohmann::json{};
                    return reply;
                });
                PS::HelpySourceCache::Next=std::chrono::steady_clock::now()+std::chrono::milliseconds(100);
            }catch(...){}
            return false;
        };
        PS::ItemIconCache::RemoteResetAccounting=[state]{nlohmann::json ignored;CallCore(state,{{"Action","IconCacheResetAccounting"}},ignored);};
        PS::AuthoringClient::Remote=[state](const nlohmann::json& request,nlohmann::json& reply){return CallCore(state,request,reply);};
        PS::SpawnToolRequests::RemoteMapGroundSubmit=[state](nlohmann::json request){nlohmann::json result;return CallCore(state,{{"Action","MapGroundSubmit"},{"Request",std::move(request)}},result)&&result.value("Accepted",false);};
        PS::SpawnToolRequests::RemoteSearch=[state](std::string query){nlohmann::json ignored;CallCore(state,{{"Action","Search"},{"Query",std::move(query)}},ignored);};
        PS::SpawnToolRequests::RemoteSubmit=[state](nlohmann::json request){
            if(ItemInspection(request)){const bool accepted=QueueCatalog(state,std::move(request));if(accepted)state->ToolsWaiting=true;return accepted;}
            nlohmann::json result;const bool accepted=CallCore(state,{{"Action","Submit"},{"Request",std::move(request)}},result)&&result.value("Accepted",false);
            if(accepted)state->ToolsWaiting=true;return accepted;
        };
        PS::SpawnToolRequests::RemoteCompleted=[state](uint64_t id,nlohmann::json& receipt){std::lock_guard lock(state->ToolsMutex);const auto found=state->Completed.find(id);if(found==state->Completed.end())return false;receipt=std::move(found->second);state->Completed.erase(found);return true;};
        PS::SpawnToolRequests::RemoteReadQuick=[state](uint64_t& revision,int category,nlohmann::json& snapshot){
            if(category!=-2) PumpCatalog(state);
            SyncHost(state,false,category==-2);
            SharedSnapshot result;CatalogPieces catalog;
            nlohmann::json players,mapGround;uint64_t current;
            {
                std::lock_guard lock(state->ToolsMutex);if(revision==state->ToolsRevision)return false;
                catalog=state->ToolsCatalog;current=state->ToolsRevision;
                if(category!=-2){
                    result=state->ToolsResult;players=state->Players;mapGround=state->MapGroundReply;
                }
            }
            const auto copy=[&](const char* key){if(const auto it=catalog.find(key);it!=catalog.end())snapshot[key]=*it->second;};
            snapshot=result?*result:nlohmann::json::object();
            if(category==-2){copy("ServerMods");copy("RemoteAccess");revision=current;return true;}
            snapshot["_Category"]=category;
            if(!mapGround.empty())snapshot["MapGround"]=std::move(mapGround);
            snapshot["Players"]=std::move(players);copy("PlayerRoles");copy("ServerMods");copy("RemoteAccess");
            if(category==0){copy("Items");copy("CookedVisuals");copy("CatalogIssues");}
            else if(category==1||category==2){if(const auto it=catalog.find("Definitions");it!=catalog.end()&&it->second->is_array()){
                snapshot["Definitions"]=nlohmann::json::array();for(const auto& row:*it->second){const auto type=row.value("Type",std::string{});if((category==1&&(type=="AI"||type=="NPC"))||(category==2&&type=="Resource"))snapshot["Definitions"].push_back(row);}}}
            for(const auto* key:{"CatalogReady","_CatalogIndexing","CatalogStatus","RegistryRecords","UnresolvedAssets","MetadataUnavailable","UnclassifiedRecords","CatalogAI","CatalogResources","CatalogCoverage","IndexStage","IndexDone","IndexTotal","IndexHasTotal","IndexFinished","IndexDetail"})copy(key);
            revision=current;return true;
        };
        PS::SpawnToolRequests::RemoteCancel=[state]{nlohmann::json ignored;CallCore(state,{{"Action","Cancel"}},ignored);};
        PS::SpawnToolRequests::RemoteAvailable=[state]{return state->ToolsAvailable.load();};
        PS::SpawnToolRequests::RemoteWaiting=[state]{return state->ToolsWaiting.load();};
        PS::SpawnToolRequests::RemoteGeneration=[state]{return state->ToolsGeneration.load();};
        PS::LazyCatalog::ConfigureRemote(
            [state](nlohmann::json request){return QueueCatalog(state,std::move(request));},
            [state](int category,uint64_t cancelGeneration){nlohmann::json ignored;CallCore(state,{{"Action","QueryCancel"},{"Category",category},{"CancelGeneration",cancelGeneration}},ignored);});
        PS::ItemIconCache::ConfigureRemote(
            [state](const std::string& icon){PumpIcons(state);if(state->IconQueue.size()>=64)return false;state->IconQueue.push_back({icon,state->ConnectionEpoch.load(),state->ToolsGeneration.load()});PumpIcons(state);return true;},
            [state](nlohmann::json& icon){PumpIcons(state);std::lock_guard lock(state->ToolsMutex);if(state->IconResults.empty())return false;icon=std::move(state->IconResults.front());state->IconResults.pop_front();return true;});
        SyncHost(state,true);
}


}

extern "C" __declspec(dllexport) const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() noexcept {return &Descriptor;}
extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(const RuneSchemaHostApi* host,void** instance) noexcept {
    if(!host||!instance||host->StructSize<sizeof(RuneSchemaHostApi)||host->ApiVersion!=RUNESCHEMA_PLUGIN_API_VERSION||
        !host->Log||!host->RegisterCapability||!host->RegisterService||!host->CallService)return RS_PLUGIN_INCOMPATIBLE_API;
    *instance=nullptr;
    auto* state=new(std::nothrow) State{host};if(!state)return RS_PLUGIN_FAILED;
    state->ToolsRevision=1;
    PS::PluginRuntimeServices::Set(host);
    constexpr const char* capabilities[]{"helpy.navigation","helpy.item-lab","helpy.recipe-studio","helpy.map","authoring.live-preview","authoring.export"};
    for(const auto* capability:capabilities)if(host->RegisterCapability(Descriptor.Id,capability)!=RS_PLUGIN_OK){delete state;return RS_PLUGIN_DUPLICATE;}
    if(host->RegisterService(Descriptor.Id,"helpy.about",About,state)!=RS_PLUGIN_OK){delete state;return RS_PLUGIN_DUPLICATE;}
    if(host->RegisterService(Descriptor.Id,"helpy.tools.push",ToolsPush,state)!=RS_PLUGIN_OK){delete state;return RS_PLUGIN_DUPLICATE;}
    if(host->RegisterService(Descriptor.Id,"helpy.inventory",InventoryService,state)!=RS_PLUGIN_OK){delete state;return RS_PLUGIN_DUPLICATE;}
    if(host->RegisterService(Descriptor.Id,"helpy.desktop.status",DesktopStatus,state)!=RS_PLUGIN_OK){delete state;return RS_PLUGIN_DUPLICATE;}
    if(host->RegisterService(Descriptor.Id,"helpy.desktop.connection",DesktopConnection,state)!=RS_PLUGIN_OK){delete state;return RS_PLUGIN_DUPLICATE;}
    const auto initialized="RSMK "+std::string(PS::HelpyBranding::Version)+" native GUI plugin initialized";
    host->Log(RS_LOG_INFO,Descriptor.Id,initialized.c_str());*instance=state;return RS_PLUGIN_OK;
}
extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUiInit(void*) noexcept {return RS_PLUGIN_OK;}
extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUnrealInit(void* instance) noexcept {
    auto* state=static_cast<State*>(instance);if(!state)return RS_PLUGIN_INVALID_ARGUMENT;
    try {
        Module=GetModuleHandleW(nullptr);
        PS::HelpySettings::Configure(PS::HelpyPaths::PluginRoot());
        PS::HelpySettings::EnsureLoaded();
        nlohmann::json environment;
        if(CallCore(state,{{"Action","Environment"}},environment))PS::HelpyEnvironment::Configure(environment);
        PS::PluginRuntimeServices::ExternalDesktop=true;
        PS::PluginRuntimeServices::StartHidden=environment.value("DesktopStartHidden",false);
        PS::PluginRuntimeServices::GameProcessId=environment.value("GameProcessId",uint32_t{});
        if(!PS::RuneSchemaProfile::Initialized)PS::RuneSchemaProfile::Load(PS::HostServices::StateDirectory());
        if(!PS::HelpyPersonalization::Initialized)PS::HelpyPersonalization::Load(PS::RuneSchemaProfile::Ready?PS::RuneSchemaProfile::Data("labels.json"):PS::HostServices::StateDirectory()/"personalization.json");
        state->InventoryReady=true;
        state->Host->Log(RS_LOG_INFO,Descriptor.Id,"using RuneSchema host reflection services");
        ConfigureTransport(state);
        PS::RuneSchemaSettingsPanel::Load();
        if(PS::HelpyEnvironment::Server()){
            USEROBJECTFLAGS flags{};DWORD bytes=0;
            if(!GetUserObjectInformationW(GetProcessWindowStation(),UOI_FLAGS,&flags,sizeof(flags),&bytes)||!(flags.dwFlags&WSF_VISIBLE)){
                state->HeadlessServer.store(true,std::memory_order_release);
                state->Host->Log(RS_LOG_INFO,Descriptor.Id,"server has no interactive desktop; RSMK window skipped, headless backend and plugins continue");return RS_PLUGIN_OK;
            }
        }
        state->Window=std::make_unique<PS::HelpyStandaloneWindow>(Module);
        if(!state->Window->Start())state->Host->Log(RS_LOG_WARNING,Descriptor.Id,("standalone UI unavailable: "+state->Window->Error()).c_str());
        else state->Host->Log(RS_LOG_INFO,Descriptor.Id,("standalone Helpy ready: "+PS::HelpySettings::HotkeyHint()).c_str());
        state->Host->Log(RS_LOG_INFO,Descriptor.Id,("shortcut active: "+PS::HelpySettings::HotkeyHint()+" (close to return to game); theme reload is in Quick settings").c_str());return RS_PLUGIN_OK;
    } catch(const std::exception& error) {state->Host->Log(RS_LOG_ERROR,Descriptor.Id,error.what());return RS_PLUGIN_FAILED;}
      catch(...) {state->Host->Log(RS_LOG_ERROR,Descriptor.Id,"unknown Unreal initialization failure");return RS_PLUGIN_FAILED;}
}
extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void* instance) noexcept {
    auto* state=static_cast<State*>(instance);if(!state)return;
    state->InventoryReady=false;
    PS::RuneSchemaProfile::Shutdown();
    if(state->Window)state->Window->Shutdown();
    state->CatalogQueue.clear();state->IconQueue.clear();
    // Joins after the in-flight core call (detaches during process exit); queued submits are dropped.
    state->Submits.Stop();state->CatalogSubmits.Stop();
    if(!PS::ProcessExitInProgress.load()){if(state->HostRead.valid())state->HostRead.wait();if(state->SourceRead.valid())state->SourceRead.wait();}
    PS::HelpyUpdates::Shutdown();
    PS::HelpyDownloads::Shutdown();
    PS::HelpyMapCache::Shutdown();
    PS::RuneSchemaSettingsPanel::Remote={};
    PS::AuthoringClient::Clear();
    PS::HelpySourceCache::Shutdown();
    PS::HelpySourceCache::RemoteSnapshot={};PS::HelpySourceCache::RemoteStamp.clear();PS::ItemIconCache::RemoteResetAccounting={};
    PS::HelpyIconPacks::RemoteBuild={};PS::HelpyIconPacks::BuildState=nlohmann::json::object();
    PS::ItemIconCache::ClearRemote();PS::LazyCatalog::ClearRemote();PS::SpawnToolRequests::ClearRemote();
    delete state;
    PS::PluginRuntimeServices::Reset();
}
