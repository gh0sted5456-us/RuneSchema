#include "Runtime/HelpyPluginHost.h"
#include "Runtime/PluginActivation.h"
#include "Runtime/PluginEvents.h"
#include "Core/HelpyPluginNotices.h"
#include "Core/HelpyVulkanSetup.h"
#include "RuntimePaths.h"
#include "HelpyDesktopTransport.h"
#include "Core/HelpyGameLifetime.h"
#include "Core/HelpyFramePacing.h"
#include "Runtime/HelpySettings.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include "Runtime/HelpyOfflineRuntime.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Core/DiagnosticLogPaths.h"
#include "Runtime/HelpyPaths.h"
#include "HelpyDesktopLaunch.h"
#include "HelpyDesktopShortcut.h"
#include "Core/HelpyTrayIcon.h"
#include "Core/HelpyStallWatch.h"
#include <shellapi.h>
#include <algorithm>
#include <map>
#include <set>
#include <cstring>
#include <cstdio>

namespace {
using PS::HelpyDesktop::Json;
struct Service{RuneSchemaServiceFn Callback{};void* Context{};std::string Owner;};
std::mutex ServicesMutex,RpcMutex;std::map<std::string,Service,std::less<>> Services;
std::map<std::string,std::set<std::string>,std::less<>> Capabilities;
PS::HelpyPluginHost FrontendPlugins;
PS::HelpyDesktop::Client Bridge;std::atomic<bool> Visible=true,CaptureInput=false;
uint32_t ConnectedPid=0;
Json OfflineEnvironment;
std::filesystem::path AssignedRoot,AssignedCache;
std::filesystem::path LogFile;std::mutex LogMutex;
void RS_PLUGIN_CALL Log(uint32_t level,const char* plugin,const char* message) noexcept {
    if(!message)return;
    try{
        std::string line(message,strnlen_s(message,16384));
        std::replace_if(line.begin(),line.end(),[](char c){return c=='\r'||c=='\n';},' ');
        const std::string source(plugin?plugin:"",strnlen_s(plugin,128));
        const auto label=PS::PluginCatalog::Token(source)?"[Helpy] [plugin="+source+"] ":"[Helpy] ";
        OutputDebugStringA(("[Helpy.exe] "+label+line+"\n").c_str());
        std::lock_guard lock(LogMutex);if(LogFile.empty())return;std::filesystem::create_directories(LogFile.parent_path());std::error_code error;
        if(std::filesystem::file_size(LogFile,error)>2*1024*1024&&!error){auto previous=LogFile;previous+=L".previous";std::filesystem::remove(previous,error);error.clear();std::filesystem::rename(LogFile,previous,error);}
        SYSTEMTIME time{};GetSystemTime(&time);char stamp[40]{};std::snprintf(stamp,sizeof(stamp),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
        std::ofstream output(LogFile,std::ios::app);output<<'['<<stamp<<"] ["<<(level==RS_LOG_ERROR?"error":level==RS_LOG_WARNING?"warning":"info")<<"] "<<label<<line<<'\n';
    }catch(...){}
}
void Notify(const char* service,const Json& value){
    Service target;{std::lock_guard lock(ServicesMutex);const auto found=Services.find(service);if(found==Services.end())return;target=found->second;}
    const auto text=value.dump();uint32_t ignored=0;target.Callback(target.Context,text.c_str(),nullptr,0,&ignored);
}
void Connection(uint32_t pid){if(pid==ConnectedPid)return;ConnectedPid=pid;Notify("helpy.desktop.connection",{{"Pid",pid}});Log(RS_LOG_INFO,"RuneSchema.Helpy",pid?("Attached to game PID "+std::to_string(pid)).c_str():"Game disconnected; cached browsing remains available.");}
std::atomic<HANDLE> ActivateEvent{nullptr};
// Open requests (plugin routes, second launches) stay queued until Helpy's window exists: plugins load and run
// OnUiInit before it is created. The route waits in HelpyPluginNavigation; this flag waits for the window.
std::atomic<bool> OpenQueued=false;
void QueueOpen(){OpenQueued=true;if(const auto activate=ActivateEvent.load())SetEvent(activate);}
HWND HelpyWindow(){
    HWND found{};EnumWindows([](HWND window,LPARAM out){DWORD pid=0;GetWindowThreadProcessId(window,&pid);wchar_t name[128]{};GetClassNameW(window,name,128);
        if(pid==GetCurrentProcessId()&&std::wstring_view(name)==L"RuneSchema.Helpy.Window"){*reinterpret_cast<HWND*>(out)=window;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&found));
    return found;
}
// Opens the same way as the tray's Open: in the game's HUD when attached, otherwise Helpy's window.
void DeliverQueuedOpen(){
    if(!OpenQueued.load())return;
    if(const auto window=HelpyWindow();window&&PostMessageW(window,WM_COMMAND,PS::HelpyTrayIcon::Open,0))OpenQueued=false;
}
// Owned plugin events go only to the owner's "<Id>.events" service; Open selects only its own route.
void DeliverPluginEvent(const Json& event){
    if(!PS::PluginEvents::Deliverable(event))return;
    const auto owner=event["Owner"].get<std::string>();
    if(event.contains("Open")&&PS::HelpyPluginNavigation::RequestOpen(owner,event["Open"].get<std::string>())==RS_PLUGIN_OK)QueueOpen();
    Service target;{std::lock_guard lock(ServicesMutex);const auto found=Services.find(PS::PluginEvents::EventsService(owner));if(found==Services.end()||found->second.Owner!=owner)return;target=found->second;}
    auto forward=event;forward.erase("Kind");const auto text=forward.dump();uint32_t ignored=0;
    try{target.Callback(target.Context,text.c_str(),nullptr,0,&ignored);}catch(...){}
}
// A reset may have dropped queued events: tell each owner to resynchronize by Revision.
void PluginEventsLost(){
    std::vector<std::pair<std::string,Service>> targets;
    {std::lock_guard lock(ServicesMutex);for(const auto& [name,service]:Services)if(name==PS::PluginEvents::EventsService(service.Owner))targets.emplace_back(service.Owner,service);}
    for(const auto& [owner,service]:targets){const auto text=Json{{"Event","EventsLost"},{"Owner",owner},{"Payload",Json::object()}}.dump();uint32_t ignored=0;try{service.Callback(service.Context,text.c_str(),nullptr,0,&ignored);}catch(...){}}
}
void Deliver(const Json& reply){
    Connection(Bridge.Pid.load());if(reply.value("Reset",false)){Connection(0);Connection(Bridge.Pid.load());PluginEventsLost();}
    if(reply.contains("Events")&&reply["Events"].is_array())for(const auto& event:reply["Events"]){
        if(event.is_object()&&event.value("Kind",std::string{})==PS::PluginEvents::Kind)DeliverPluginEvent(event);
        else Notify("helpy.tools.push",event);
    }
}
int32_t RS_PLUGIN_CALL Capability(const char* plugin,const char* name){
    if(!plugin||!name||!PS::PluginCatalog::Token(name)||(std::string_view(plugin)!="RuneSchema.Helpy"&&!FrontendPlugins.CanRegister(plugin)))return RS_PLUGIN_INVALID_ARGUMENT;
    std::lock_guard lock(ServicesMutex);
    Capabilities[name].insert(plugin);
    return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL Register(const char* plugin,const char* name,RuneSchemaServiceFn callback,void* context){
    if(!plugin||(std::string_view(plugin)!="RuneSchema.Helpy"&&!FrontendPlugins.CanRegister(plugin))||!name||!PS::PluginCatalog::Token(name)||!callback)return RS_PLUGIN_INVALID_ARGUMENT;
    if(std::string_view(name)=="helpy.host"||std::string_view(name)=="runeschema.tools"||std::string_view(name)==PS::HelpyPluginNotices::Service||std::string_view(name)==PS::HelpyPluginNavigation::OpenService)return RS_PLUGIN_DUPLICATE;
    if(!PS::PluginEvents::ServiceNameAllowed(plugin,name))return RS_PLUGIN_INVALID_ARGUMENT;
    std::lock_guard lock(ServicesMutex);return Services.emplace(name,Service{callback,context,plugin}).second?RS_PLUGIN_OK:RS_PLUGIN_DUPLICATE;
}
int32_t Reply(const Json& value,char* response,uint32_t capacity,uint32_t* size){
    const auto text=value.dump();if(text.size()+1>RUNESCHEMA_PLUGIN_MAX_MESSAGE)return RS_PLUGIN_FAILED;
    *size=static_cast<uint32_t>(text.size()+1);if(!response||capacity<*size)return RS_PLUGIN_BUFFER_TOO_SMALL;
    std::memcpy(response,text.c_str(),*size);return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL Call(const char* caller,const char* service,const char* input,char* response,uint32_t capacity,uint32_t* size){
    if(!caller||(std::string_view(caller)!="RuneSchema.Helpy"&&!FrontendPlugins.Authorized(caller))||!service||!input||!size||capacity>RUNESCHEMA_PLUGIN_MAX_MESSAGE||(!response&&capacity))return RS_PLUGIN_INVALID_ARGUMENT;
    try{
        if(strnlen_s(input,RUNESCHEMA_PLUGIN_MAX_MESSAGE+1)>RUNESCHEMA_PLUGIN_MAX_MESSAGE)return RS_PLUGIN_INVALID_ARGUMENT;
        if(std::string_view(service)=="helpy.host"){
            Json identity={{"Process","Helpy"},{"ApiVersion",1}};
            if(std::string_view(caller)=="RuneSchema.ModMenu2"&&Json::parse(input).value("ModMenuRuntime",false))
                identity["RuntimeRoot"]=PS::RuntimeModPath::Text(AssignedRoot);
            return Reply(identity,response,capacity,size);
        }
        // helpy.notify: a frontend plugin's own notice. Nothing is queued unless the reply fits.
        if(std::string_view(service)==PS::HelpyPluginNotices::Service){
            if(std::string_view(caller)=="RuneSchema.Helpy")return RS_PLUGIN_INVALID_ARGUMENT;
            static const std::string queued=R"({"Queued":true})";
            *size=static_cast<uint32_t>(queued.size()+1);if(!response||capacity<*size)return RS_PLUGIN_BUFFER_TOO_SMALL;
            try{if(!PS::HelpyPluginNotices::Pending().Accept(caller,input,GetTickCount64())){*size=0;return RS_PLUGIN_FAILED;}}
            catch(...){*size=0;return RS_PLUGIN_INVALID_ARGUMENT;}
            std::memcpy(response,queued.c_str(),*size);return RS_PLUGIN_OK;
        }
        // helpy.open: a frontend plugin asks Helpy to show one of its own workspace routes, so its app opens
        // inside Helpy (and its in-game overlay) instead of as a separate desktop window. Opening authorizes nothing.
        if(std::string_view(service)==PS::HelpyPluginNavigation::OpenService){
            if(std::string_view(caller)=="RuneSchema.Helpy")return RS_PLUGIN_INVALID_ARGUMENT;
            const auto request=Json::parse(input);
            if(!request.is_object()||!request.contains("Route")||!request["Route"].is_string())return RS_PLUGIN_INVALID_ARGUMENT;
            const auto opened=PS::HelpyPluginNavigation::RequestOpen(caller,request["Route"].get<std::string>());
            if(opened!=RS_PLUGIN_OK)return opened;
            QueueOpen();
            return Reply({{"Opened",true}},response,capacity,size);
        }
        if(std::string_view(service)!="runeschema.tools"){
            const std::string_view callerView(caller),serviceView(service);
            Service local;bool here=false;{std::lock_guard lock(ServicesMutex);const auto found=Services.find(serviceView);if(found!=Services.end()){local=found->second;here=true;}}
            if(here){
                // Internal Helpy desktop/push channels and other plugins' *.events channels are not public RPCs.
                const bool internalChannel=serviceView.starts_with("helpy.desktop.")||serviceView=="helpy.tools.push";
                const bool foreignEvents=serviceView.ends_with(".events")&&local.Owner!=callerView;
                if(callerView!="RuneSchema.Helpy"&&(internalChannel||foreignEvents)){*size=0;return RS_PLUGIN_NOT_FOUND;}
                return local.Callback(local.Context,input,response,capacity,size);
            }
            // A frontend plugin may reach only services its own in-game half registered.
            // Offline there is no game half, so nothing is queued or replayed later.
            if(std::string_view(caller)=="RuneSchema.Helpy"||!Bridge.Pid.load()){*size=0;return RS_PLUGIN_NOT_FOUND;}
            std::lock_guard lock(RpcMutex);Json result;
            if(!Bridge.Exchange({{"Version",1},{"Op","Service"},{"Caller",caller},{"Service",service},{"Input",std::string(input)},{"Capacity",capacity}},result)){Connection(0);*size=0;return RS_PLUGIN_NOT_FOUND;}
            *size=result.value("Size",uint32_t{});const auto code=result.value("Code",int32_t(RS_PLUGIN_FAILED));
            if(code!=RS_PLUGIN_OK)return code;
            const auto output=result.value("Output",std::string{});
            if(output.size()+1>RUNESCHEMA_PLUGIN_MAX_MESSAGE)return RS_PLUGIN_FAILED;
            *size=static_cast<uint32_t>(output.size()+1);if(!response||capacity<*size)return RS_PLUGIN_BUFFER_TOO_SMALL;
            std::memcpy(response,output.c_str(),*size);return RS_PLUGIN_OK;
        }
        const auto request=PS::HelpyDesktop::Parse(input);const auto action=request.value("Action",std::string{});
        if(action=="HelpyVisibility"){Visible=request.at("Visible").get<bool>();CaptureInput=request.value("CaptureInput",false);}
        std::lock_guard lock(RpcMutex);Json result;
        const bool attempted=Bridge.Pid.load()!=0;
        const bool online=attempted&&Bridge.Exchange({{"Version",1},{"Op","Call"},{"Request",request},{"Capacity",capacity}},result);
        if(online)Deliver(result);else Connection(0);
        if(action=="Environment"){
            auto environment=online&&result.contains("Body")?result["Body"]:OfflineEnvironment;
            environment["ExternalDesktop"]=true;environment["GameProcessId"]=Bridge.Pid.load();environment["DesktopStartHidden"]=OfflineEnvironment.value("DesktopStartHidden",false);return Reply(environment,response,capacity,size);
        }
        if(!online){
            if(action=="IconCacheSources")return Reply(PS::HelpyOfflineRuntime::Sources(AssignedRoot,AssignedCache/"item-icons/sources.json"),response,capacity,size);
            if(action=="SettingsRead"||action=="SettingsSave"||action=="ModsRead"||action=="ModsSave"||action=="ModsImport"){
                // A submitted live mutation with an unknown outcome is never retried offline.
                if(!attempted){
                    if((action=="SettingsSave"||action=="ModsSave"||action=="ModsImport")&&capacity<RUNESCHEMA_PLUGIN_MAX_MESSAGE){*size=RUNESCHEMA_PLUGIN_MAX_MESSAGE;return RS_PLUGIN_BUFFER_TOO_SMALL;}
                    return Reply(PS::HelpyOfflineRuntime::Call(AssignedRoot,request),response,capacity,size);
                }
            }
            *size=0;return RS_PLUGIN_NOT_FOUND;
        }
        *size=result.value("Size",uint32_t{});const auto code=result.value("Code",int32_t(RS_PLUGIN_FAILED));
        if(code==RS_PLUGIN_OK&&result.contains("Body"))return Reply(result["Body"],response,capacity,size);
        return code;
    }catch(...){*size=0;return RS_PLUGIN_FAILED;}
}
int32_t RS_PLUGIN_CALL RegisterNavTab(const char* owner,const RuneSchemaNavTabV1* tab) {
    if(!FrontendPlugins.CanRegister(owner))return RS_PLUGIN_INVALID_ARGUMENT;
    return PS::HelpyPluginNavigation::Register(owner,tab,FrontendPlugins.RegisteringRoot(owner));
}
RuneSchemaHostApi MakeHost() {
    RuneSchemaHostApi host{sizeof(RuneSchemaHostApi),RUNESCHEMA_PLUGIN_API_VERSION,Log,Capability,Register,Call};
    host.RegisterNavTab=RegisterNavTab;return host;
}
RuneSchemaHostApi Host=MakeHost();
Json DesktopStatus(){
    Service target;{std::lock_guard lock(ServicesMutex);const auto found=Services.find("helpy.desktop.status");if(found==Services.end())return {{"Ready",false}};target=found->second;}
    char output[256]{};uint32_t size=0;if(target.Callback(target.Context,"{}",output,sizeof(output),&size)!=RS_PLUGIN_OK)return {{"Ready",false}};return Json::parse(output);
}
bool Ready(){return DesktopStatus().value("Ready",false);}
// Helpy's main window, looked up again only when the cached handle is gone.
HWND WatchedWindow(){static HWND window{};if(!window||!IsWindow(window))window=HelpyWindow();return window;}
bool WindowHung(){const auto window=WatchedWindow();return window&&IsHungAppWindow(window);}
// The clean way out of a frozen Helpy. Normal shutdown, static destructors and DLL detach can all wait on locks
// held by the stuck window thread, so none of them run. The tray icon is removed so no dead icon is left behind,
// and ending the process closes the game pipe: the game releases Helpy's overlay and input capture on disconnect.
[[noreturn]] void LeaveStalled(const std::string& reason){
    // The log file lock could be the thing that is stuck: give the line a second, then leave regardless.
    const auto logged=std::make_shared<std::atomic<bool>>(false);
    std::thread([reason,logged]{Log(RS_LOG_WARNING,"RuneSchema.Helpy",("[RS-UI-004] "+reason+" Helpy is exiting so it can be opened again; the game keeps running.").c_str());*logged=true;}).detach();
    for(int i=0;i<20&&!logged->load();++i)Sleep(50);
    if(const auto window=WatchedWindow()){NOTIFYICONDATAW icon{};icon.cbSize=sizeof(icon);icon.hWnd=window;icon.uID=1;Shell_NotifyIconW(NIM_DELETE,&icon);}
    TerminateProcess(GetCurrentProcess(),3);
    ExitProcess(3);
}

}
#if !defined(HELPY_DESKTOP_HOST_TEST)
extern "C" int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(const RuneSchemaHostApi*,void**) noexcept;
extern "C" int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUnrealInit(void*) noexcept;
extern "C" void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void*) noexcept;
extern "C" const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() noexcept;
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    HANDLE singleton{},activate{};void* instance{};RuneSchemaPluginShutdownFn shutdown{};std::jthread worker;bool smoke=false;
    try{
        wchar_t file[32768]{};if(!GetModuleFileNameW(nullptr,file,32768))throw std::runtime_error("Cannot locate Helpy.exe");
        const auto executable=std::filesystem::path(file);auto root=PS::RuntimePaths::ModFromBinary(executable);
        std::filesystem::path serverSaved;std::string platform;bool startHidden=false,explicitRoot=false;uint32_t gamePid=0;int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
        if(!argv)throw std::runtime_error("Cannot read desktop arguments");
        for(int i=1;i<argc;++i){const std::wstring_view option=argv[i];
            if(option==L"--runtime-root"&&i+1<argc){root=argv[++i];explicitRoot=true;}
            else if(option==L"--platform"&&i+1<argc){platform=std::filesystem::path(argv[++i]).string();}
            else if(option==L"--server-saved-directory"&&i+1<argc){serverSaved=argv[++i];}
            else if(option==L"--smoke-test")smoke=true;
            else if(option==L"--start-hidden")startHidden=true;
            else if(option==L"--game-pid"&&i+1<argc){
                const std::wstring pid=argv[++i];
                if(pid.empty()||pid.find_first_not_of(L"0123456789")!=pid.npos||(gamePid=std::stoul(pid))==0)throw std::runtime_error("Invalid game process ID");
            }else if(option==L"--game-started")continue; // Older game bridges supply the PID through the connection.
            else{LocalFree(argv);throw std::runtime_error("Use --runtime-root <RuneSchema folder> and --platform steam|gamepass|epic|server");}
        }LocalFree(argv);
        const auto binding=executable.parent_path()/"runtime.json";
        if(!explicitRoot&&std::filesystem::is_regular_file(binding)){const auto value=Json::parse(PS::ConfigFiles::Read(binding));root=std::filesystem::u8path(value.at("Root").get<std::string>());if(platform.empty())platform=value.at("Platform").get<std::string>();}
        root=std::filesystem::weakly_canonical(root);
        AssignedRoot=root;
        const auto plugin=PS::RuntimePaths::HelpyBinary(root,"Helpy.dll");
        if(!std::filesystem::is_regular_file(plugin)||!std::filesystem::is_regular_file(root/"dlls/main.dll"))throw std::runtime_error("Assign Helpy to a complete RuneSchema installation using --runtime-root");
        if(platform.empty()){
            if(root.wstring().find(L"WinGDK")!=std::wstring::npos)platform="gamepass";
            else if(std::filesystem::exists(root.parent_path().parent_path().parent_path()/"RSDragonwildsServer-Win64-Shipping.exe"))platform="server";
            else if(PS::HelpyDesktop::Identity(root).find(L"epic")!=std::wstring::npos)platform="epic";else platform="steam";
        }
        if(platform!="steam"&&platform!="gamepass"&&platform!="epic"&&platform!="server")throw std::runtime_error("Unknown assigned runtime");
        if(!serverSaved.empty()){
            if(platform!="server")throw std::runtime_error("Server Saved override requires the server lane");
            const auto selected=PS::ServerPaths::ResolveSaved(root,serverSaved);
            if(!SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_SAVED_DIR",selected.c_str()))throw std::runtime_error("Cannot bind server Saved directory");
        }
        PS::ServerPaths::BindHelpy(root,platform=="server");
        const auto settings=PS::RuneSchemaSettingsEditor::Read(root/"settings");
        PS::DiagnosticLogPaths::UseUE4SS=settings.value("Ok",false)&&settings.at("Document").value("logsInUE4SS",false);
        AssignedCache=PS::RuneSchemaData::PlatformDirectory(platform.c_str())/"cache";
        LogFile=(PS::DiagnosticLogPaths::UseUE4SS?PS::DiagnosticLogPaths::UE4SS(root):PS::RuneSchemaData::PlatformDirectory(platform.c_str())/"diagnostics")/"Helpy-Desktop.log";
        const auto installed=PS::HelpyDesktopLaunch::Application(root);
        if(!std::filesystem::equivalent(executable,installed)){
            PS::HelpyDesktopLaunch::Start(root,platform,startHidden,gamePid);return 0;
        }
        if(PS::HelpyDesktopLaunch::InGameContext())
            Log(RS_LOG_WARNING,"RuneSchema.Helpy","[RS-UI-002] Helpy started inside a game session context (alternate desktop shell active); continuing automatically.");
        try{const auto directory=PS::RuneSchemaData::Directory()/"core/HELPY/vulkan";
            if(std::filesystem::is_regular_file(directory/"targets.json"))PS::HelpyVulkanSetup::Refresh(directory,PS::HelpyVulkanSetup::GameExecutable(root),PS::RuntimePaths::Plugin(root,"RuneSchema.HUD")/"dll/RuneSchema.HUD.dll",PS::RuntimePaths::HelpyBinary(root,"RuneSchema.Helpy.Vulkan.dll"));
        }catch(const std::exception& error){Log(RS_LOG_WARNING,"RuneSchema.Helpy",(std::string("[RS-OVL-002] Vulkan startup path refresh failed: ")+error.what()).c_str());}
        const auto local=PS::HelpyDesktopLaunch::InstanceName(root);
        activate=CreateEventW(nullptr,FALSE,FALSE,(local+L".activate").c_str());if(!activate)throw std::runtime_error("Cannot create desktop activation event");
        ActivateEvent.store(activate);
        singleton=CreateMutexW(nullptr,FALSE,local.c_str());
        if(!singleton)throw std::runtime_error("Cannot reserve this runtime's Helpy window");
        if(GetLastError()==ERROR_ALREADY_EXISTS){if(!startHidden)SetEvent(activate);ActivateEvent.store(nullptr);CloseHandle(activate);CloseHandle(singleton);return 0;}
        if(!smoke)try{PS::HelpyDesktopShortcut::Ensure(installed,platform,PS::RuneSchemaData::PlatformDirectory(platform));}catch(const std::exception& error){Log(RS_LOG_WARNING,"RuneSchema.Helpy",error.what());}
        OfflineEnvironment={{"Storefront",platform=="gamepass"?"Game Pass/WinGDK":"Steam/Epic"},{"Platform",platform=="epic"?"Epic Games":"Steam"},{"DedicatedServer",platform=="server"},{"NativeIconCaptureAvailable",false},{"UpdateChecksAvailable",true},{"DesktopStartHidden",startHidden}};
        PS::HelpyGameLifetime game;game.Observe(gamePid);
        Bridge.Connect(root);game.Observe(Bridge.Pid.load());
        PS::HelpyPaths::Configure(PS::RuntimePaths::Helpy(root));PS::HelpyPaths::CacheLicenses();
        OfflineEnvironment["RuneSchemaVersion"]=RuneSchemaPlugin_Query()->Version;
        shutdown=RuneSchemaPlugin_Shutdown;
        if(RuneSchemaPlugin_Initialize(&Host,&instance)!=RS_PLUGIN_OK)throw std::runtime_error("Helpy application initialization failed");
        {PS::PluginActivation::StartupLease lease(root);for(const auto& note:lease.Notes())Log(RS_LOG_WARNING,"RuneSchema.Helpy",("[PLUGIN-ACTIVATION] "+note).c_str());
        FrontendPlugins.Load(root,&Host,[](const std::string& id){PS::HelpyPluginNotices::Pending().Forget(id);std::lock_guard lock(ServicesMutex);std::erase_if(Services,[&](const auto& item){return item.second.Owner==id;});for(auto it=Capabilities.begin();it!=Capabilities.end();){it->second.erase(id);it=it->second.empty()?Capabilities.erase(it):std::next(it);}});}
        const auto unreal=RuneSchemaPlugin_OnUnrealInit;
        if(unreal(instance)!=RS_PLUGIN_OK||!Ready())throw std::runtime_error("Helpy desktop window could not start; check its plugin settings");
        worker=std::jthread([root](std::stop_token stop){
            PS::HelpyPushPacing pushPacing;bool reportedOutage=false;const auto stopped=CreateEventW(nullptr,TRUE,FALSE,nullptr);
            {std::stop_callback cancel(stop,[stopped]{if(stopped)SetEvent(stopped);});bool update=true;
            while(!stop.stop_requested()){
                try{
                    const bool attached=Bridge.Pid.load()!=0,notifications=attached&&Bridge.Notifications();
                    const auto heartbeat=notifications?(Visible.load()?10000ull:30000ull):(Visible.load()?2000ull:5000ull);
                    const auto now=GetTickCount64(),last=Bridge.LastExchangeMs.load();
                    if(!attached||update||!notifications||now-last>=heartbeat){
                        std::lock_guard lock(RpcMutex);
                        if(!Bridge.Pid.load()&&Bridge.Connect(root)){
                            Connection(Bridge.Pid.load());Json ignored;if(Bridge.Exchange({{"Op","Call"},{"Request",{{"Action","HelpyVisibility"},{"Visible",Visible.load()},{"CaptureInput",CaptureInput.load()}}},{"Capacity",4096}},ignored))Deliver(ignored);
                        }
                        Json reply;if(Bridge.Pid.load()&&Bridge.Exchange({{"Op","Poll"}},reply)){Deliver(reply);pushPacing.Polled(GetTickCount64());reportedOutage=false;}else Connection(0);
                    }
                }catch(const std::exception& error){
                    std::lock_guard lock(RpcMutex);Bridge.Disconnect();Connection(0);
                    if(!std::exchange(reportedOutage,true))
                        Log(RS_LOG_WARNING,"RuneSchema.Helpy",("[RS-UI-002] "+std::string(error.what())).c_str());
                }
                if(stop.stop_requested())break;
                const bool attached=Bridge.Pid.load()!=0,notifications=attached&&Bridge.Notifications();
                const auto interval=!attached?2000u:notifications?(Visible.load()?10000u:30000u):(Visible.load()?200u:2000u);
                update=Bridge.WaitForUpdates(stopped?interval:std::min(interval,100u),stopped);
                if(update)if(const auto delay=pushPacing.Delay(GetTickCount64());delay){if(stopped){if(WaitForSingleObject(stopped,delay)==WAIT_OBJECT_0)break;}else Sleep(delay);}
            }}if(stopped)CloseHandle(stopped);

        });
        const bool headless=DesktopStatus().value("Headless",false);
        const auto requestQuit=[](){EnumWindows([](HWND window,LPARAM){DWORD pid=0;const auto thread=GetWindowThreadProcessId(window,&pid);wchar_t name[128]{};GetClassNameW(window,name,128);if(pid==GetCurrentProcessId()&&std::wstring_view(name)==L"RuneSchema.Helpy.Window")PostThreadMessageW(thread,WM_QUIT,0,0);return TRUE;},0);};
        if(smoke){Sleep(1500);std::ofstream(root/"desktop-smoke.json")<<Json{{"Ready",Ready()},{"Headless",headless},{"TrayReady",DesktopStatus().value("TrayReady",false)},{"WindowVisible",DesktopStatus().value("WindowVisible",false)},{"DesktopPid",GetCurrentProcessId()},{"GamePid",Bridge.Pid.load()},{"RuntimeRoot",root.string()},{"StartHidden",startHidden}}.dump(2);requestQuit();}
        // This thread never waits on Helpy's window thread, so it can still close Helpy when that thread is stuck.
        PS::HelpyStallWatch stall;
        while(Ready()){
            game.Observe(Bridge.Pid.load());
            if(game.Exited()&&PS::HelpySettings::ExitWhenGameCloses()){
                Log(RS_LOG_INFO,"RuneSchema.Helpy","Attached game process ended; exiting Helpy by preference.");
                if(headless)break;
                requestQuit();
            }
            const HANDLE wake[]{activate,game.WaitHandle()};
            const DWORD woke=WaitForMultipleObjects(wake[1]?2:1,wake,FALSE,250);
            if(headless){if(smoke)break;continue;}
            const bool hung=!smoke&&WindowHung();
            if(woke==WAIT_OBJECT_0&&PS::HelpyStallWatch::ExitOnReopen(hung))LeaveStalled("Helpy was opened again while its window was not responding.");
            if(woke==WAIT_OBJECT_0)OpenQueued=true;
            if(stall.Update(hung,GetTickCount64())==PS::HelpyStallWatch::Verdict::Exit)
                LeaveStalled("Helpy's window stopped responding for "+std::to_string(PS::HelpyStallWatch::StallMs/1000)+" seconds.");
            // A request made before the window existed (or while it was being created) is retried every pass.
            DeliverQueuedOpen();
        }
        // Closing waits for the bridge poll, plugins and the window's own cleanup; any of them can be the stuck part.
        std::atomic<bool> closed=false;
        std::thread([&closed]{
            const auto deadline=GetTickCount64()+PS::HelpyStallWatch::ShutdownMs;
            while(!closed.load()&&GetTickCount64()<deadline)Sleep(100);
            if(!closed.load())LeaveStalled("Helpy did not finish closing within "+std::to_string(PS::HelpyStallWatch::ShutdownMs/1000)+" seconds.");
        }).detach();
        worker.request_stop();worker.join();shutdown(instance);instance=nullptr;FrontendPlugins.Shutdown();Bridge.Disconnect();closed=true;ActivateEvent.store(nullptr);CloseHandle(activate);CloseHandle(singleton);return 0;
    }catch(const std::exception& error){
        worker.request_stop();if(worker.joinable())worker.join();
        if(instance&&shutdown)shutdown(instance);FrontendPlugins.Shutdown();Bridge.Disconnect();if(activate){ActivateEvent.store(nullptr);CloseHandle(activate);};if(singleton)CloseHandle(singleton);
        Log(RS_LOG_ERROR,"RuneSchema.Helpy",("[RS-UI-002] "+std::string(error.what())).c_str());
        USEROBJECTFLAGS flags{};DWORD bytes=0;
        const bool visibleStation=GetUserObjectInformationW(GetProcessWindowStation(),UOI_FLAGS,&flags,sizeof(flags),&bytes)&&(flags.dwFlags&WSF_VISIBLE);
        if(!smoke&&visibleStation)MessageBoxA(nullptr,error.what(),"Helpy desktop",MB_OK|MB_ICONERROR);return 1;
    }
}

#endif
