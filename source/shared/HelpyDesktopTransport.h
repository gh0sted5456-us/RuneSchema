#include "HelpySettingsFile.h"
#include "RuntimePaths.h"
#pragma once
#include "RuneSchemaUserSecurity.h"
#include <windows.h>
#include <sddl.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace PS::HelpyDesktop {
using Json=nlohmann::json;
inline constexpr uint32_t Version=1,MaxBody=16*1024*1024,MaxFrame=40*1024*1024;
inline std::wstring Identity(const std::filesystem::path& root){
    auto value=std::filesystem::weakly_canonical(root).wstring();
    std::transform(value.begin(),value.end(),value.begin(),::towlower);return value;
}
inline std::wstring PipeName(const std::filesystem::path& root){
    uint64_t hash=14695981039346656037ull;for(const auto c:Identity(root)){hash^=c;hash*=1099511628211ull;}
    return L"\\\\.\\pipe\\RuneSchema.Helpy."+std::to_wstring(hash);
}
inline std::wstring WakeFor(const std::wstring& pipe){return L"Local\\"+pipe.substr(pipe.find_last_of(L'\\')+1)+L".updates";}
inline std::wstring WakeName(const std::filesystem::path& root){return WakeFor(PipeName(root));}
// Optional local automation channel (e.g. an operator's own MCP tools). Off unless the player
// creates settings/automation.json with {"enabled":true}. Same user, this PC only, one client;
// it carries the same runeschema.tools calls as Helpy's desktop bridge.
inline std::wstring AutomationPipeName(DWORD pid){return L"\\\\.\\pipe\\RuneSchema.Automation."+std::to_wstring(pid);}
inline bool AutomationEnabled(const std::filesystem::path& root){
    try{const auto file=root/"settings/automation.json";if(!std::filesystem::is_regular_file(file))return false;
        std::ifstream input(file);const auto value=Json::parse(input,nullptr,true,true);return value.is_object()&&value.value("enabled",false);
    }catch(...){return false;}
}
inline bool Enabled(const std::filesystem::path& root){
    try{const auto file=HelpySettingsFile::Location(RuntimePaths::Helpy(root));
        if(!std::filesystem::exists(file))return true;
        if(!std::filesystem::is_regular_file(file))return false;
        std::ifstream input(file);
        const auto value=Json::parse(input,nullptr,true,true);return value.value("enabled",true);
    }catch(...){return false;}
}
inline Json Parse(const std::string& text){
    size_t events=0;return Json::parse(text,[&](int depth,Json::parse_event_t,const Json&){if(depth>64||++events>1024*1024)throw std::runtime_error("Desktop message structure limit");return true;});
}
// A game hitch (loading, saving, a long frame) must not read as a disconnect: that drops queued replies
// and leaves Helpy requests waiting for their 15-second timeout.
inline constexpr DWORD PipeWaitMs=5000;
// A whole request and reply, however many chunks it takes. World loads (SPUD restore + World Partition)
// can stall the game thread for 15-20s; honoring the full deadline while monitoring the game process handle
// avoids false "Game disconnected" flaps during loading screens while still detecting crashes immediately.
inline constexpr DWORD ExchangeDeadlineMs=25000;
// How long Server::Stop waits for its pipe thread before leaving it behind (game shutdown must not hang on Helpy).
inline constexpr DWORD StopWaitMs=2000;
inline constexpr size_t MaxQueuedEvents=1024;
// deadline: GetTickCount64() value after which an overlapped transfer gives up (0 = only PipeWaitMs).
// peerProcess: optional SYNCHRONIZE handle to the peer process; if it exits, the wait aborts immediately.
inline bool Transfer(HANDLE pipe,void* bytes,uint32_t count,bool write,bool overlapped,ULONGLONG deadline=0,HANDLE peerProcess=nullptr){
    auto* cursor=static_cast<char*>(bytes);
    while(count){DWORD done=0;OVERLAPPED operation{};operation.hEvent=overlapped?CreateEventW(nullptr,TRUE,FALSE,nullptr):nullptr;
        if(overlapped&&!operation.hEvent)return false;
        bool ok=(write?WriteFile(pipe,cursor,count,&done,overlapped?&operation:nullptr):ReadFile(pipe,cursor,count,&done,overlapped?&operation:nullptr))!=FALSE;
        if(!ok&&overlapped&&GetLastError()==ERROR_IO_PENDING){
            DWORD wait=PipeWaitMs;
            if(deadline){const auto now=GetTickCount64();wait=now>=deadline?0:static_cast<DWORD>(std::min<ULONGLONG>(deadline-now,0x7fffffffULL));}
            // The buffer belongs to the pending operation until it completes or is cancelled, so the wait after
            // CancelIoEx must finish; cancellation of pipe IO completes promptly.
            DWORD waitResult=WAIT_TIMEOUT;
            if(peerProcess){
                const HANDLE handles[]{operation.hEvent,peerProcess};
                waitResult=WaitForMultipleObjects(2,handles,FALSE,wait);
            }else{
                waitResult=WaitForSingleObject(operation.hEvent,wait);
            }
            if(waitResult!=WAIT_OBJECT_0){CancelIoEx(pipe,&operation);WaitForSingleObject(operation.hEvent,INFINITE);}
            ok=GetOverlappedResult(pipe,&operation,&done,FALSE)!=FALSE;
        }
        if(operation.hEvent)CloseHandle(operation.hEvent);
        if(!ok||!done)return false;cursor+=done;count-=done;
    }return true;
}
inline bool Send(HANDLE pipe,const Json& value,bool overlapped=false,ULONGLONG deadline=0,HANDLE peerProcess=nullptr){
    auto text=value.dump();if(text.empty()||text.size()>MaxFrame)return false;uint32_t size=static_cast<uint32_t>(text.size());
    return Transfer(pipe,&size,sizeof(size),true,overlapped,deadline,peerProcess)&&Transfer(pipe,text.data(),size,true,overlapped,deadline,peerProcess);
}
inline bool Receive(HANDLE pipe,Json& value,bool overlapped=false,ULONGLONG deadline=0,HANDLE peerProcess=nullptr){
    uint32_t size=0;if(!Transfer(pipe,&size,sizeof(size),false,overlapped,deadline,peerProcess)||!size||size>MaxFrame)return false;
    std::string text(size,'\0');if(!Transfer(pipe,text.data(),size,false,overlapped,deadline,peerProcess))return false;
    try{value=Parse(text);return value.is_object();}catch(...){return false;}
}
inline bool SameUserPipeSecurity(PSECURITY_DESCRIPTOR& descriptor){return UserSecurity::SameUserPipeSecurity(descriptor);}

class Server {
    // Everything the pipe thread touches. The thread holds its own reference, so Stop can leave a thread that is
    // stuck inside a request handler (not in pipe IO, which CancelSynchronousIo interrupts) without that thread
    // later touching a destroyed Server. The handles close when the last reference goes.
    struct Shared {
        HANDLE Pipe=INVALID_HANDLE_VALUE,Updates=nullptr;std::atomic<bool> Stopping=false;
        std::mutex Mutex;bool Connected=false,Overflow=false;size_t Bytes=0;std::deque<std::string> Events;
        std::atomic<ULONGLONG> LastRequestMs=0;
        ~Shared(){if(Pipe!=INVALID_HANDLE_VALUE)CloseHandle(Pipe);if(Updates)CloseHandle(Updates);}
    };
public:
    using Handler=std::function<Json(const Json&)>;
    ~Server(){Stop();}
    bool Start(const std::filesystem::path& root,Handler handler,std::function<void()> disconnected){
        return StartNamed(PipeName(root),std::move(handler),std::move(disconnected));
    }
    bool StartNamed(const std::wstring& name,Handler handler,std::function<void()> disconnected){
        if(Thread.joinable())return false;PSECURITY_DESCRIPTOR descriptor{};if(!SameUserPipeSecurity(descriptor))return false;
        SECURITY_ATTRIBUTES attributes{sizeof(attributes),descriptor,FALSE};
        auto state=std::make_shared<Shared>();
        state->Pipe=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,65536,65536,0,&attributes);
        state->Updates=CreateEventW(&attributes,TRUE,FALSE,WakeFor(name).c_str());LocalFree(descriptor);
        if(state->Pipe==INVALID_HANDLE_VALUE)return false;
        State=state;
        Thread=std::thread([state,handler=std::move(handler),disconnected=std::move(disconnected)]{
            auto& self=*state;
            while(!self.Stopping){
                if(!ConnectNamedPipe(self.Pipe,nullptr)&&GetLastError()!=ERROR_PIPE_CONNECTED){if(self.Stopping)break;DisconnectNamedPipe(self.Pipe);continue;}
                {std::lock_guard lock(self.Mutex);self.Connected=true;self.Events.clear();self.Bytes=0;self.Overflow=false;if(self.Updates)ResetEvent(self.Updates);}
                while(!self.Stopping){
                    Json request;if(!Receive(self.Pipe,request))break;self.LastRequestMs=GetTickCount64();Json reply;
                    try{reply=handler(request);}catch(...){reply={{"Code",6}};}
                    if(self.Stopping)break;
                    reply["Version"]=Version;reply["Pid"]=GetCurrentProcessId();
                    {std::lock_guard lock(self.Mutex);reply["Reset"]=self.Overflow;self.Overflow=false;reply["Events"]=Json::array();
                        size_t delivered=0;while(!self.Events.empty()&&reply["Events"].size()<16&&(!delivered||delivered+self.Events.front().size()<=1024*1024)){const auto bytes=self.Events.front().size();try{reply["Events"].push_back(Parse(self.Events.front()));}catch(...){reply["Reset"]=true;}self.Bytes-=bytes;delivered+=bytes;self.Events.pop_front();}if(self.Updates){if(self.Events.empty())ResetEvent(self.Updates);else SetEvent(self.Updates);}}
                    if(!Send(self.Pipe,reply))break;
                }
                {std::lock_guard lock(self.Mutex);self.Connected=false;self.Events.clear();self.Bytes=0;if(self.Updates)ResetEvent(self.Updates);}
                if(disconnected)disconnected();DisconnectNamedPipe(self.Pipe);
            }
        });return true;
    }
    // Like Push, but reports whether Helpy.exe is attached and the event was queued.
    bool TryPush(const std::string& event){
        const auto state=State;if(!state)return false;auto& self=*state;
        std::lock_guard lock(self.Mutex);if(!self.Connected||event.size()>MaxBody)return false;
        if(self.Bytes+event.size()>MaxBody||self.Events.size()>=MaxQueuedEvents){self.Events.clear();self.Bytes=0;self.Overflow=true;}
        self.Events.push_back(event);self.Bytes+=event.size();if(self.Updates)SetEvent(self.Updates);return true;
    }
    void Push(const std::string& event){(void)TryPush(event);}
    // Milliseconds since Helpy.exe last sent a request (0 while none has arrived on this server).
    ULONGLONG IdleMs()const{const auto state=State;if(!state)return 0;const auto last=state->LastRequestMs.load();return last?GetTickCount64()-last:0;}
    // Returns false when the pipe thread had to be left behind because a request handler did not return in time.
    bool Stop(){
        const auto state=State;if(!state)return true;
        state->Stopping=true;if(state->Updates)SetEvent(state->Updates);
        bool stopped=true;
        if(Thread.joinable()){
            const auto native=Thread.native_handle();const auto deadline=GetTickCount64()+StopWaitMs;
            // CancelSynchronousIo interrupts ConnectNamedPipe/ReadFile/WriteFile; a handler busy elsewhere cannot be.
            do{CancelSynchronousIo(native);}while(WaitForSingleObject(native,50)==WAIT_TIMEOUT&&GetTickCount64()<deadline);
            if(WaitForSingleObject(native,0)==WAIT_OBJECT_0)Thread.join();else{Thread.detach();stopped=false;}
        }
        State.reset();return stopped;
    }
private:
    std::shared_ptr<Shared> State;std::thread Thread;
};
class Client {
public:
    ~Client(){Disconnect();}
    bool Connect(const std::filesystem::path& root,bool verifyImage=true){
        std::lock_guard lock(Mutex);if(Pipe!=INVALID_HANDLE_VALUE)return true;
        const auto pipe=CreateFileW(PipeName(root).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if(pipe==INVALID_HANDLE_VALUE)return false;ULONG pid=0;bool valid=GetNamedPipeServerProcessId(pipe,&pid)!=FALSE;
        HANDLE process=nullptr;
        if(valid&&verifyImage){process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);wchar_t image[32768]{};DWORD length=32768;
            try{valid=process&&QueryFullProcessImageNameW(process,0,image,&length)&&Identity(std::filesystem::path(image).parent_path())==Identity(root.parent_path().parent_path().parent_path());}catch(...){valid=false;}
        }else if(valid){
            process=OpenProcess(SYNCHRONIZE,FALSE,pid);
        }
        if(!valid){if(process)CloseHandle(process);CloseHandle(pipe);return false;}
        Pipe=pipe;ServerProcess=process;Pid=pid;Updates=OpenEventW(SYNCHRONIZE,FALSE,WakeName(root).c_str());LastExchangeMs=GetTickCount64();return true;
    }
    bool Exchange(const Json& request,Json& reply){
        std::lock_guard lock(Mutex);if(Pipe==INVALID_HANDLE_VALUE)return false;
        const auto deadline=GetTickCount64()+DeadlineMs.load();
        if(Send(Pipe,request,true,deadline,ServerProcess)&&Receive(Pipe,reply,true,deadline,ServerProcess)&&reply.value("Pid",uint32_t{})==Pid.load()){LastExchangeMs=GetTickCount64();return true;}
        CloseHandle(Pipe);Pipe=INVALID_HANDLE_VALUE;if(Updates){CloseHandle(Updates);Updates=nullptr;}if(ServerProcess){CloseHandle(ServerProcess);ServerProcess=nullptr;}Pid=0;return false;
    }
    void Disconnect(){std::lock_guard lock(Mutex);if(Pipe!=INVALID_HANDLE_VALUE)CloseHandle(Pipe);Pipe=INVALID_HANDLE_VALUE;if(Updates){CloseHandle(Updates);Updates=nullptr;}if(ServerProcess){CloseHandle(ServerProcess);ServerProcess=nullptr;}Pid=0;}
    bool Notifications(){std::lock_guard lock(Mutex);return Updates!=nullptr;}
    bool WaitForUpdates(DWORD timeout,HANDLE stopped=nullptr){
        HANDLE update=nullptr;{std::lock_guard lock(Mutex);if(Updates)DuplicateHandle(GetCurrentProcess(),Updates,GetCurrentProcess(),&update,SYNCHRONIZE,FALSE,0);}
        if(!update){if(stopped)WaitForSingleObject(stopped,timeout);else Sleep(timeout);return false;}
        const HANDLE handles[]{update,stopped};const auto result=WaitForMultipleObjects(stopped?2:1,handles,FALSE,timeout);CloseHandle(update);return result==WAIT_OBJECT_0;
    }
    std::atomic<uint32_t> Pid=0;std::atomic<ULONGLONG> LastExchangeMs=0;
    // Whole-exchange limit; a failed or timed-out exchange closes the connection and the next poll reconnects.
    std::atomic<DWORD> DeadlineMs=ExchangeDeadlineMs;
private:
    HANDLE Pipe=INVALID_HANDLE_VALUE,Updates=nullptr,ServerProcess=nullptr;std::mutex Mutex;
};
}
