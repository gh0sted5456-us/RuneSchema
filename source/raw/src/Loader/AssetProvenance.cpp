#include "Loader/AssetProvenance.h"
#include "Core/HelpyCacheSources.h"
#include "Unreal/UObject.hpp"
#include "SDK/WeakObjectHandle.h"
#include "Unreal/UObjectArray.hpp"
#include "Utility/Logging.h"
#include "Helpers/String.hpp"
#include <mutex>
#include <unordered_map>
#include <algorithm>
#include <atomic>

namespace PS::AssetProvenance {
namespace {
struct Entry {
    RC::Unreal::UObject* token{}; // comparison only; validate the shared weak identity before use
    PS::WeakObjectHandle handle;
    std::string source,creator,lastSource,lastMod;
    bool registered{};
    int errors{};
    std::string path,internalName,persistenceId;
};
std::mutex mutex;
std::unordered_map<RC::Unreal::UObject*,Entry> entries;
bool warned{};
bool dirty=true;
std::atomic<bool> hasEntries{false};
std::atomic<uint64_t> revision=1;
nlohmann::json Describe(const Entry& entry) {
    return {{"Kind","RuneSchemaAssetClone"},{"Confirmed",true},{"SourceAsset",entry.source},
        {"CreatingMod",entry.creator},{"LastCloneDefinitionSource",entry.lastSource},
        {"LastCloneDefinitionMod",entry.lastMod},{"Registered",entry.registered},
        {"LastCloneDefinitionErrors",entry.errors},{"AssetPath",entry.path},
        {"InternalName",entry.internalName},{"PersistenceID",entry.persistenceId},
        {"IdentitySource","Clone definition; inspect current item values for later changes"},
        {"Scope","Creation observed this session; not a complete patch history or pak ownership record"}};
}
bool Matches(const Entry& entry,RC::Unreal::UObject* object) {
    if(!object || entry.token!=object || entry.handle.Get()!=object)return false;
    auto* slot=RC::Unreal::FUObjectArray::IndexToObject(entry.handle.ObjectIndex);
    return slot && slot->IsValid(false);
}
}
void Record(RC::Unreal::UObject* object,const std::string& source,const std::string& mod,
    bool createdNow,bool registered,int errors,const nlohmann::json& definition) {
    if(!object)return;
    std::lock_guard lock(mutex);
    auto found=entries.find(object);
    if(found!=entries.end() && !Matches(found->second,object)){entries.erase(found);found=entries.end();}
    if(found==entries.end()) {
        if(!createdNow)return; // A later definition cannot establish the original clone source.
        if(entries.size()>=4096 || source.size()>1024 || mod.size()>256) {
            if(!warned){Log<RC::LogLevel::Warning>(TEXT("Clone provenance limit reached; untracked origins remain unknown.\n"));warned=true;}
            return;
        }
        const auto index=object->GetInternalIndex();
        auto* slot=index>=0?RC::Unreal::FUObjectArray::IndexToObject(index):nullptr;
        if(!slot || slot->GetUObject()!=object || !slot->IsValid(false))return;
        Entry created{};created.token=object;created.handle.Assign(object);
        if(created.handle.Get()!=object)return;
        created.source=source;created.creator=mod;
        created.path=RC::to_string(object->GetPathName());
        found=entries.emplace(object,std::move(created)).first;
    }
    auto& entry=found->second;
    entry.lastSource=source.substr(0,1024);entry.lastMod=mod.substr(0,256);
    entry.registered=registered;entry.errors=errors;
    if(registered&&!errors){HelpyCacheSources::Declare(entry.creator,entry.path);HelpyCacheSources::Registered(entry.path);}
    for(const auto* key:{"InternalName","PersistenceID"})if(definition.contains(key) && definition[key].is_string()) {
        const auto text=definition[key].get<std::string>().substr(0,1024);
        if(std::string_view(key)=="InternalName")entry.internalName=text;else entry.persistenceId=text;
    }
    dirty=true;
    hasEntries.store(!entries.empty(),std::memory_order_release);
    ++revision;
}
nlohmann::json Lookup(RC::Unreal::UObject* object) {
    std::lock_guard lock(mutex);
    auto found=entries.find(object);
    if(found==entries.end())return nullptr;
    const auto& entry=found->second;
    if(!Matches(entry,object)){entries.erase(found);++revision;return nullptr;}
    return Describe(entry);
}
std::vector<std::string> LivePaths() {
    std::lock_guard lock(mutex);std::vector<std::string> paths;
    for(auto entry=entries.begin();entry!=entries.end();) {
        if(!Matches(entry->second,entry->first)){entry=entries.erase(entry);++revision;continue;}
        paths.push_back(entry->second.path);++entry;
    }
    std::sort(paths.begin(),paths.end());paths.erase(std::unique(paths.begin(),paths.end()),paths.end());
    return paths;
}
void Flush() {
    std::lock_guard lock(mutex);
    dirty=false;
}
uint64_t Revision() noexcept{return revision.load();}
void Clear() {std::lock_guard lock(mutex);entries.clear();hasEntries.store(false,std::memory_order_release);warned=false;++revision;}
bool HasFailedCloneRegistration(RC::Unreal::UObject* object) noexcept {
    if(!object||!hasEntries.load(std::memory_order_acquire))return false;
    try{
        std::lock_guard lock(mutex);
        auto found=entries.find(object);
        if(found==entries.end())return false;
        const auto& entry=found->second;
        if(!Matches(entry,object)){entries.erase(found);hasEntries.store(!entries.empty(),std::memory_order_release);++revision;return false;}
        return !entry.registered||entry.errors!=0;
    }catch(...){return false;}
}
}
