#pragma once
#include "Runtime/MappingBackbone.h"
#include "Runtime/ExecutableVersion.h"
#include "Runtime/HostServices.h"
#include "Core/ConfigFiles.h"
#include "Core/UsmapIndex.h"
#include "Core/MappingRetention.h"
#include "Core/RuntimeModPath.h"
#include "Core/MappingCompatibility.h"
#include "Utility/Logging.h"
#include "Utility/Config.h"
#include "Unreal/Hooks.hpp"
#include "Runtime/DeferredHookCleanup.h"
#include "LuaMadeSimple/LuaMadeSimple.hpp"
#include <windows.h>
#include <atomic>
#include <map>
#include <cmath>
namespace PS::AutoMapping {
namespace fs=std::filesystem;using Json=nlohmann::json;
inline fs::path Root,Host,Request;inline std::string Build,Nonce;inline std::atomic_bool Pending{false};inline double Elapsed=0;inline ULONGLONG Started=0;
struct CacheLease {HANDLE Handle=INVALID_HANDLE_VALUE;~CacheLease(){if(Handle!=INVALID_HANDLE_VALUE)CloseHandle(Handle);}};
inline CacheLease Lease;
inline std::atomic_bool RequestHandedOff{false};
inline std::map<fs::path,std::pair<uintmax_t,fs::file_time_type>> Before;
inline std::string Key(std::string_view text){uint64_t hash=14695981039346656037ull;for(unsigned char c:text){hash^=c;hash*=1099511628211ull;}std::ostringstream out;out<<std::hex<<std::setfill('0')<<std::setw(16)<<hash;return out.str();}
inline bool Hex(const std::string& value){return value.size()==16&&value.find_first_not_of("0123456789abcdef")==value.npos;}
inline void Safe(const fs::path& path){for(auto current=fs::absolute(path);!current.empty();){
    const auto attr=GetFileAttributesW(current.c_str());if(attr!=INVALID_FILE_ATTRIBUTES&&(attr&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Automatic mapping refuses redirected paths");
    auto parent=current.parent_path();if(parent==current)break;current=parent;
}}
inline MappingBackbone::Mapping Validate(const fs::path& file){
    Safe(file);const auto bytes=fs::file_size(file);Usmap::ValidateFileSize(bytes);
    const auto stamp=fs::last_write_time(file);const auto fingerprint=MappingBackbone::Fingerprint(file);
    for(const char* type:{"/Script/Dominion.ItemData","/Script/Dominion.RecipeData","/Script/Dominion.JournalComponent"}){
        const auto result=Usmap::Index::Shared().Handle(file,fingerprint,Root/"index",{{"Action","DescribeType"},{"Type",type}});
        if(!result.value("Found",false))throw std::runtime_error("Generated mapping is missing required native types");
    }
    if(fs::last_write_time(file)!=stamp||fs::file_size(file)!=bytes)throw std::runtime_error("Mapping changed during validation");
    return {file,bytes,fingerprint,true};
}
inline void Prune(const Json& receipt)noexcept{try{
    const auto validate=[](const fs::path& file,const std::string& fingerprint){if(Validate(file).Fingerprint!=fingerprint)throw std::runtime_error("Current generated mapping did not validate; old files retained");};
    const auto safe=[](const fs::path& file){Safe(file);};const auto active=MappingRetention::File(Root,receipt);
    const auto removed=MappingRetention::Cleanup(Root,receipt,active,validate,safe);
    if(removed)ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [MAPPINGS][CLEANUP] Removed {} retired generated mapping/cache file(s); custom files retained.\n"),removed);
}catch(const std::exception& error){Log<RC::LogLevel::Warning>(STR("[MAPPINGS][CLEANUP] New mapping is retained; old-file cleanup deferred: {}\n"),ToWideSafe(error.what()));}}
inline void FinishRequest()noexcept{try{
    if(Request.empty())return;
    for(const auto& path:{Request,fs::path(Request.wstring()+L".result")}){Safe(path);fs::remove(path);}
}catch(...){/* Stale handoff files are bounded by the next validated cache cleanup. */}}
inline void Prepare()noexcept{try{
    if(Lease.Handle!=INVALID_HANDLE_VALUE)return;
    wchar_t executable[32768]{};const auto length=GetModuleFileNameW(nullptr,executable,_countof(executable));if(!length||length>=_countof(executable))return;
    const fs::path binary(executable);
    // Resolve the managed package alias once; redirects inside the cache remain forbidden.
    Host=RuntimeModPath::Resolve(HostServices::WorkingDirectory());
    const auto mod=RuntimeModPath::Resolve(HostServices::ModDirectory());
    if(mod.parent_path().parent_path()!=Host)throw std::runtime_error("Automatic mapping runtime directory identity differs");
    Root=HostServices::MappingCacheDirectory();Safe(Root);Safe(Host);fs::create_directories(Root);
    const auto lock=Root/"cache.lock";Safe(lock);
    Lease.Handle=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(Lease.Handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Platform mapping cache is busy or inaccessible; no cache files changed");
    Build=Key(MappingCompatibility::Identity(binary,Host,Host/"Mods/RuneSchema",ExecutableVersion::Current()));
    const auto receipt=Root/"current.json";
    if(fs::is_regular_file(receipt))try{Safe(receipt);const auto saved=Json::parse(ConfigFiles::Read(receipt,8192));const auto fingerprint=saved.value("Fingerprint",std::string{});
        if(saved.value("Version",0)==1&&saved.value("Build",std::string{})==Build&&Hex(fingerprint)){
            auto mapping=Validate(Root/Build/(fingerprint+".usmap"));if(mapping.Fingerprint!=fingerprint)throw std::runtime_error("Cached generated mapping fingerprint changed");
            MappingBackbone::Activate(std::move(mapping));Prune(saved);
            ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [MAPPINGS][READY] Reusing the validated platform runtime mapping.\n"));return;
        }
    }catch(const std::exception&){/* Never activate an invalid or mismatched cache; capture a replacement. */}
    if(!PSConfig::Get()->GetSettings().autoUpdateMappings||GetEnvironmentVariableW(L"RUNESCHEMA_DISABLE_AUTO_MAPPING",nullptr,0)){
        ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [MAPPINGS][UNAVAILABLE] No matching cached mapping; automatic capture is disabled. Live reflection remains active.\n"));return;
    }
    fs::create_directories(Root/"requests");Nonce=Key(Build+"|"+std::to_string(GetCurrentProcessId())+"|"+std::to_string(GetTickCount64()));Request=Root/"requests"/(Nonce+".request");Safe(Request);
    for(const auto& entry:fs::directory_iterator(Host))if(entry.is_regular_file()&&entry.path().extension()==L".usmap"){
        Safe(entry.path());Before[entry.path()]={entry.file_size(),entry.last_write_time()};
    }
    ConfigFiles::Write(Request,Nonce+"\n");
    Pending=true;Started=GetTickCount64();
    ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [MAPPINGS][CAPTURE] No matching cached mapping yet; native UE4SS capture queued. Once capture completes, the next launch will reuse it. Live reflection and native safety checks remain active.\n"));
}catch(const std::exception& error){Pending=false;FinishRequest();Log<RC::LogLevel::Warning>(STR("[MAPPINGS][DEFERRED] {}. Existing cache files retained; live reflection remains active.\n"),ToWideSafe(error.what()));}}
inline void InstallLua(const RC::LuaMadeSimple::Lua& lua) {
    if (!Pending) return;
    lua.register_function("RuneSchemaTakeMappingRequest", [](const RC::LuaMadeSimple::Lua& state) -> int {
        if (!Pending || RequestHandedOff.exchange(true)) return 0;
        const auto utf8 = Request.u8string();
        state.set_string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
        state.set_string(Nonce);
        return 2;
    });
}
inline RC::Unreal::Hook::GlobalCallbackId TickId=RC::Unreal::Hook::ERROR_ID;
inline void Stop()noexcept{if(TickId!=RC::Unreal::Hook::ERROR_ID){RC::Unreal::Hook::UnregisterCallback(TickId);TickId=RC::Unreal::Hook::ERROR_ID;}}
inline void Start(){if(!Pending||TickId!=RC::Unreal::Hook::ERROR_ID)return;
    RC::Unreal::Hook::FCallbackOptions options{};options.OwnerModName=STR("RuneSchema");options.HookName=STR("RuneSchemaAutoMapping");
    TickId=RC::Unreal::Hook::RegisterEngineTickPostCallback([](auto&,RC::Unreal::UEngine*,float delta,bool){
        PS::DeferredHookCleanup::Scope cleanupScope;
        if(TickId==RC::Unreal::Hook::ERROR_ID)return;
        if(!Pending){PS::DeferredHookCleanup::Retire(std::exchange(TickId,RC::Unreal::Hook::ERROR_ID));return;}Elapsed=double(GetTickCount64()-Started)/1000.0;
        static double next=0;if(Elapsed<next)return;next=Elapsed+1;
        try{
            const fs::path resultFile=Request.wstring()+L".result";Safe(resultFile);
            if(!fs::is_regular_file(resultFile)){if(Elapsed>180)throw std::runtime_error("Native Lua mapping dump did not complete within three minutes");return;}
            const auto result=ConfigFiles::Read(resultFile,1024);if(result!=Nonce+"\nok\n")throw std::runtime_error("Native DumpUSMAP capability unavailable or dump failed");
            fs::path source;size_t changed=0;
            for(const auto& entry:fs::directory_iterator(Host))if(entry.is_regular_file()&&entry.path().extension()==L".usmap"){
                Safe(entry.path());const auto old=Before.find(entry.path());
                if(old==Before.end()||old->second!=std::pair{entry.file_size(),entry.last_write_time()}){source=entry.path();++changed;}
            }
            if(changed!=1)throw std::runtime_error("Native mapping output is missing or ambiguous");
            const auto mapping=Validate(source);const auto folder=Root/Build;Safe(folder);fs::create_directories(folder);
            const auto destination=folder/(mapping.Fingerprint+".usmap");Safe(destination);
            bool destinationValid=false;if(fs::is_regular_file(destination))try{destinationValid=Validate(destination).Fingerprint==mapping.Fingerprint;}catch(const std::exception&){}
            if(!destinationValid){const auto temporary=folder/(Nonce+".tmp");Safe(temporary);fs::copy_file(source,temporary);
                const auto copied=Validate(temporary);if(copied.Fingerprint!=mapping.Fingerprint)throw std::runtime_error("Generated mapping copy differs");
                if(destination.parent_path().lexically_normal()!=(Root/Build).lexically_normal()||destination.extension()!=L".usmap")throw std::runtime_error("Generated mapping replacement escaped its owned cache");
                if(!MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Generated mapping could not be published");
            }
            auto published=Validate(destination);if(published.Fingerprint!=mapping.Fingerprint)throw std::runtime_error("Published mapping differs");
            const auto receipt=Root/"current.json";Safe(receipt);if(fs::exists(receipt))ConfigFiles::Backup(receipt);
            Json nextReceipt={{"Version",1},{"Build",Build},{"Fingerprint",published.Fingerprint},{"Coverage","Native and currently loaded Blueprint reflection; not an unloaded-asset sweep"}};
            ConfigFiles::Write(receipt,nextReceipt.dump(2));
            MappingBackbone::Activate(std::move(published));Pending=false;FinishRequest();Prune(nextReceipt);
            ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [MAPPINGS][UPDATED] Mapping validated and cached in this runtime; available now and reusable on the next launch. Native hook guards retained.\n"));
        }catch(const std::exception& error){Pending=false;FinishRequest();Log<RC::LogLevel::Warning>(STR("[MAPPINGS][DEFERRED] {}. Existing cache files retained; live reflection remains active.\n"),ToWideSafe(error.what()));}
        if(!Pending){PS::DeferredHookCleanup::Retire(std::exchange(TickId,RC::Unreal::Hook::ERROR_ID));}
    },options);
}
}
