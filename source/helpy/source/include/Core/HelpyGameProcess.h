#pragma once
#include "Core/ProcessExitFuture.h"
#include <Windows.h>
#include <TlHelp32.h>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <cstdint>
#include <future>
#include <stdexcept>
#include <string>

namespace PS::HelpyGameProcess {
inline bool GameStopped(){
    const auto handle=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot verify whether Dragonwilds is closed");
    struct Close{HANDLE Value;~Close(){CloseHandle(Value);}}close{handle};PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(!Process32FirstW(handle,&entry))throw std::runtime_error("Cannot inspect active game processes");
    do{std::wstring name(entry.szExeFile);for(auto& c:name)c=towlower(c);if(name.starts_with(L"rsdragonwilds"))return false;}while(Process32NextW(handle,&entry));
    if(GetLastError()!=ERROR_NO_MORE_FILES)throw std::runtime_error("Game process inspection did not complete");return true;
}

// Non-blocking UI-safe variant: O(1) when connected to a live game PID, otherwise polls
// CreateToolhelp32Snapshot asynchronously off the UI thread at most every 3 seconds.
inline bool GameStoppedCached(uint32_t connectedGamePid=0) noexcept {
    static std::atomic<bool> cached{true};
    static std::chrono::steady_clock::time_point nextCheck{};
    static PS::ProcessExitFuture<bool> worker;
    if(connectedGamePid!=0){
        cached.store(false,std::memory_order_relaxed);
        return false;
    }
    if(worker.valid()&&worker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{cached.store(worker.get(),std::memory_order_relaxed);}catch(...){}
    }
    const auto now=std::chrono::steady_clock::now();
    if(!worker.valid()&&now>=nextCheck){
        nextCheck=now+std::chrono::seconds(3);
        worker=std::async(std::launch::async,[]() -> bool {
            try{return GameStopped();}catch(...){return cached.load(std::memory_order_relaxed);}
        });
    }
    return cached.load(std::memory_order_relaxed);
}
}
