#pragma once
#include "Core/HelpyRestrictions.h"
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <windows.h>

namespace PS::HonestPlay {
// Resolve only the sibling mod already loaded by UE4SS. main.dll alone is ambiguous.
// Hold a loader reference across each call so a mod reload cannot stale a function pointer.
inline std::mutex PathMutex;
inline std::filesystem::path ProviderPath;
inline void Configure(const std::filesystem::path& root) {
    std::lock_guard lock(PathMutex);
    ProviderPath=std::filesystem::absolute(root).parent_path()/L"SettingsMenu"/L"dlls"/L"main.dll";
}
class Provider {
    HMODULE module{};
public:
    Provider(){
        std::filesystem::path path;
        {std::lock_guard lock(PathMutex);path=ProviderPath;}
        if(!path.empty())GetModuleHandleExW(0,path.c_str(),&module);
    }
    Provider(const Provider&)=delete;
    Provider& operator=(const Provider&)=delete;
    ~Provider(){if(module)FreeLibrary(module);}
    template<class Fn> Fn Find(const char* name) const {
        return module ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(module,name))) : nullptr;
    }
};
inline std::uint32_t LocalMask() noexcept {
    try {
        const Provider provider;
        if(auto read=provider.Find<std::uint32_t(__cdecl*)()>("SettingsMenu_HelpyRestrictionsV1"))
            return read()&All;
        return 0;
    }catch(...){return All;}
}
// A missing remote identity must never become the host's empty-name admin bypass.
inline void Require(std::uint32_t needed,const std::string* remote=nullptr) {
    if(!needed)return;
    const Provider provider;
    auto can=provider.Find<int(__cdecl*)(const char*,const char*)>("SettingsMenu_HelpyCanUseV1");
    if(!can)return; // absent or legacy Settings Menu
    if(remote&&(remote->empty()||remote->size()>=128||remote->find('\0')!=std::string::npos))
        throw std::runtime_error("Settings Menu could not verify the requesting player.");
    for(const auto& rule:Rules)
        if((needed&rule.Bit)&&can(rule.Key,remote?remote->c_str():"")!=1)
            throw std::runtime_error(rule.Denial);
}
}
