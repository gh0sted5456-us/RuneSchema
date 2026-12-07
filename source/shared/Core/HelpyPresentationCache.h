#pragma once
#include "Core/CacheBundle.h"
#include "Core/CacheBundleIO.h"
#include <algorithm>
#include <set>
#include <map>
#include <mutex>
#include <chrono>
#include <functional>
// File workers only. Cached paths/IDs are presentation, never a live registry.
namespace PS::HelpyPresentationCache {
using Json=nlohmann::json;namespace fs=std::filesystem;
inline constexpr size_t MaxSources=512,MaxImages=32768;
inline fs::path Directory(const fs::path& icons){return icons.parent_path()/"content-library";}
inline std::mutex Mutex;
inline std::atomic<uint64_t> Epoch{0};
inline bool Native(const std::string& owner){return owner=="core"||owner.starts_with("plugins/");}
inline Json Index(const fs::path& folder){
    const auto file=folder/"index.json";if(!fs::exists(file))return {{"Version",1},{"Sources",Json::object()}};
    auto value=Json::parse(CacheBundleIO::Read(file,1024*1024),[](int depth,Json::parse_event_t,Json&){if(depth>16)throw std::runtime_error("[RS-CACHE-002] Cache library nesting exceeds its limit.");return true;});
    if(value.value("Version",0)!=1||!value.at("Sources").is_object()||value["Sources"].size()>MaxSources)throw std::runtime_error("[RS-CACHE-002] Invalid presentation cache index.");
    for(const auto& [id,entry]:value["Sources"].items())if(!CacheBundleIO::Digest(id)||!ContentSource::Valid(entry.at("Owner").get<std::string>())||!CacheBundleIO::Digest(entry.at("Fingerprint").get<std::string>())||!CacheBundleIO::Digest(entry.at("SHA256").get<std::string>())||!CacheBundle::Text(entry.at("Locale"),64)||!entry.at("Revision").is_number_unsigned())throw std::runtime_error("[RS-CACHE-002] Invalid cache source entry.");return value;
}
inline Json ParseVerifiedDocument(const fs::path& folder,const Json& entry){
    const auto digest=entry.at("SHA256").get<std::string>();if(!CacheBundleIO::Digest(digest))throw std::runtime_error("[RS-CACHE-002] Invalid cache data digest.");
    const auto text=CacheBundleIO::Read(folder/(digest+".json"),CacheBundle::MaxMetadata);
    if(CacheBundleIO::Hash(text)!=digest)throw std::runtime_error("[RS-CACHE-004] Cached references failed integrity verification.");
    auto result=Json::parse(text,[](int depth,Json::parse_event_t,Json&){if(depth>20)throw std::runtime_error("[RS-CACHE-002] Cache references are too deeply nested.");return true;});
    if(!result.at("Icons").is_object()||result["Icons"].size()>MaxImages)throw std::runtime_error("[RS-CACHE-002] Invalid artwork relationships.");
    for(const auto& [icon,pixel]:result["Icons"].items())if(!CacheBundle::Asset(icon)||!CacheBundleIO::Digest(pixel.at("SHA256").get<std::string>())||!pixel.at("Bytes").is_number_unsigned()||pixel.value("Bytes",uint64_t{})<20||pixel.value("Bytes",uint64_t{})>16+256*256*4)
        throw std::runtime_error("[RS-CACHE-002] Invalid cached artwork relationship.");return result;
}
inline Json Data(const fs::path& folder,const Json& entry){
    auto result=ParseVerifiedDocument(folder,entry);
    (void)CacheBundle::Records(result.at("Records"));
    return result;
}
inline std::vector<CacheBundle::Record> ParsedDataRecords(const fs::path& folder,const Json& entry){
    auto result=ParseVerifiedDocument(folder,entry);
    return CacheBundle::Records(result.at("Records"));
}
struct Group {std::string Owner,Fingerprint,Locale,InstalledOwner;uint64_t PublishedVersion=0;Json Records=Json::array(),Icons=Json::object();};
struct Result {size_t Records=0,Images=0,Unchanged=0,SkippedIcons=0;std::set<std::string> ChangedIcons;};
using Check=std::function<void()>;
using Pixels=std::function<std::vector<char>(const std::string&)>;
inline Result Commit(const fs::path& icons,const std::vector<Group>& groups,uint64_t budget,const Pixels& pixels,const Check& check={}){
    std::lock_guard guard(Mutex);const auto folder=Directory(icons);CacheBundleIO::Safe(folder);fs::create_directories(folder);
    const auto lockFile=CacheBundleIO::NativePath(folder/"write.lock");CacheBundleIO::Safe(lockFile);
    struct Lock{HANDLE Handle;~Lock(){if(Handle!=INVALID_HANDLE_VALUE)CloseHandle(Handle);}}lock{CreateFileW(lockFile.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(lock.Handle==INVALID_HANDLE_VALUE)throw std::runtime_error("[RS-CACHE-009] Another cache import is in progress; retry shortly.");
    auto before=Index(folder),index=before;
    std::map<std::string,Json> documents;Result result;std::set<std::string> previousData,previousPixels,committed;
    for(const auto& [id,entry]:before["Sources"].items())try{auto data=Data(folder,entry);previousData.insert(entry.at("SHA256"));for(const auto& [path,pixel]:data["Icons"].items())previousPixels.insert(pixel.at("SHA256"));documents[id]=std::move(data);}catch(...){}
    for(const auto& group:groups){
        if(check)check();if(!ContentSource::Valid(group.Owner)||!CacheBundleIO::Digest(group.Fingerprint)||group.Locale.empty()||group.Locale.size()>64)throw std::runtime_error("[RS-CACHE-002] Invalid cache source identity.");
        const auto logical=(Native(group.Owner)?std::string("native"):group.Owner)+"|"+group.Locale;
        auto id=CacheBundleIO::Hash(logical);
        // A repackaged mod folder can retain its exact content identity.
        if(!index["Sources"].contains(id))for(const auto& [known,entry]:index["Sources"].items())if(entry.value("Locale",std::string{})==group.Locale&&Native(entry.value("Owner",std::string{}))==Native(group.Owner)){
            const auto aliases=entry.value("Aliases",Json::array());
            if(entry.value("Fingerprint",std::string{})==group.Fingerprint||std::find(aliases.begin(),aliases.end(),group.Owner)!=aliases.end()){id=known;break;}
        }
        const auto old=index["Sources"].value(id,Json::object());const bool known=!old.empty();
        if(known&&group.PublishedVersion&&old.value("PublishedVersion",uint64_t{})>group.PublishedVersion)continue;
        const bool same=known&&old.value("Fingerprint",std::string{})==group.Fingerprint;
        if(known&&!same&&group.PublishedVersion<=old.value("PublishedVersion",uint64_t{})&&old.contains("History")&&std::find(old["History"].begin(),old["History"].end(),group.Fingerprint)!=old["History"].end())continue;
        {
            const bool merge=same&&documents.contains(id)&&(!group.PublishedVersion||group.PublishedVersion==old.value("PublishedVersion",uint64_t{}));
            auto data=merge?documents.at(id):Json{{"Records",Json::array()},{"Icons",Json::object()}};
            if(!merge&&documents.contains(id))for(const auto& [icon,pixel]:documents.at(id)["Icons"].items())result.ChangedIcons.insert(icon);
            auto owner=known?old.value("Owner",group.Owner):group.Owner;std::map<std::string,Json> records;
            for(const auto& row:data["Records"])records[row.at("Kind").get<std::string>()+"|"+row.at("Path").get<std::string>()]=row;
            for(const auto& value:group.Records){auto row=CacheBundle::Parse(value);if(!Native(owner)&&row.Owner!=owner){row.Owner=owner;row=CacheBundle::Parse(CacheBundle::Document(row));}
                const auto key=row.Kind+"|"+row.Path;if(records.contains(key))row.Data=ItemName::Merge(records.at(key).at("Data"),row.Data);const auto doc=CacheBundle::Document(row);if(!records.contains(key)||records.at(key)!=doc)++result.Records;records[key]=doc;}
            data["Records"]=Json::array();for(const auto& [key,row]:records)data["Records"].push_back(row);(void)CacheBundle::Records(data["Records"]);
            for(const auto& [icon,pixel]:group.Icons.items()){if(!CacheBundle::Asset(icon)||!CacheBundleIO::Digest(pixel.at("SHA256").get<std::string>()))throw std::runtime_error("[RS-CACHE-002] Invalid picture identity.");
                if(!data["Icons"].contains(icon)||data["Icons"][icon]!=pixel)result.ChangedIcons.insert(icon);data["Icons"][icon]=pixel;}
            const auto text=data.dump(),digest=CacheBundleIO::Hash(text);if(text.size()>CacheBundle::MaxMetadata)throw std::runtime_error("[RS-CACHE-005] Cache source exceeds its metadata limit.");
            auto history=old.value("History",Json::array());if(known&&!same){history.push_back(old.at("Fingerprint"));while(history.size()>16)history.erase(history.begin());}
            auto aliases=old.value("Aliases",Json::array());if(std::find(aliases.begin(),aliases.end(),group.Owner)==aliases.end())aliases.push_back(group.Owner);if(!group.InstalledOwner.empty()){if(!ContentSource::Valid(group.InstalledOwner)||!group.InstalledOwner.starts_with("mods/"))throw std::runtime_error("[RS-CACHE-002] Invalid installed cache owner.");if(std::find(aliases.begin(),aliases.end(),group.InstalledOwner)==aliases.end())aliases.push_back(group.InstalledOwner);}if(aliases.size()>32)throw std::runtime_error("[RS-CACHE-005] Too many cache source aliases.");
            const bool changed=!known||old.value("SHA256",std::string{})!=digest||!same;
            const auto updatedAt=static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
            index["Sources"][id]={{"Owner",owner},{"Aliases",aliases},{"Locale",group.Locale},{"Fingerprint",group.Fingerprint},{"Revision",old.value("Revision",uint64_t{})+(changed?1:0)},
                {"PublishedVersion",std::max(group.PublishedVersion,old.value("PublishedVersion",uint64_t{}))},{"UpdatedAt",changed?updatedAt:old.value("UpdatedAt",uint64_t{})},{"SHA256",digest},{"History",history}};documents[id]=std::move(data);committed.insert(id);
            if(changed&&!result.Records)result.Records=1;
        }
    }
    if(index["Sources"].size()>MaxSources)throw std::runtime_error("[RS-CACHE-005] Too many cached sources.");
    uint64_t total=0;size_t count=0,metadata=0;std::map<std::string,uint64_t> activePixels;std::set<std::string> activeData;
    const auto measure=[&]{
        total=0;count=0;metadata=0;activePixels.clear();activeData.clear();
        for(const auto& [id,entry]:index["Sources"].items()){
            if(!documents.contains(id))continue;const auto& data=documents.at(id);count+=data["Records"].size();metadata+=data.dump().size();activeData.insert(entry.at("SHA256"));
            for(const auto& [icon,pixel]:data["Icons"].items())activePixels[pixel.at("SHA256").get<std::string>()]=pixel.at("Bytes").get<uint64_t>();
        }
        for(const auto& [digest,bytes]:activePixels)total+=bytes;
    };
    measure();
    // Pictures are optional, item records are not: over the picture budget, this commit keeps every record and
    // the pictures already cached, and leaves out only the new pictures. Search and names keep working.
    if(total>budget){
        for(const auto& id:committed){
            auto& icons=documents.at(id)["Icons"];
            for(auto it=icons.begin();it!=icons.end();){
                if(previousPixels.contains(it->at("SHA256").get<std::string>())){++it;continue;}
                result.ChangedIcons.erase(it.key());++result.SkippedIcons;it=icons.erase(it);
            }
            const auto text=documents.at(id).dump();index["Sources"][id]["SHA256"]=CacheBundleIO::Hash(text);
        }
        measure();
    }
    if(activePixels.size()>MaxImages||count>CacheBundle::MaxRecords||metadata>CacheBundle::MaxMetadata)throw std::runtime_error("[RS-CACHE-005] Presentation cache exceeds its record or metadata limit.");
    for(const auto& group:groups)for(const auto& [icon,pixel]:group.Icons.items()){
        if(check)check();const auto digest=pixel.at("SHA256").get<std::string>();if(!activePixels.contains(digest))continue;
        const auto file=folder/"pixels"/(digest+".rsicon");bool valid=false;try{const auto data=CacheBundleIO::Read(file,16+256*256*4);valid=data.size()==pixel.at("Bytes").get<uint64_t>()&&CacheBundleIO::Hash(data)==digest;}catch(...){}
        if(valid){++result.Unchanged;continue;}const auto data=pixels(icon);
        if(data.size()!=pixel.at("Bytes").get<uint64_t>()||CacheBundleIO::Hash(std::string_view(data.data(),data.size()))!=digest)throw std::runtime_error("[RS-CACHE-004] Picture changed during cache publication.");
        CacheBundleIO::Publish(file,std::string_view(data.data(),data.size()));++result.Images;
    }
    for(const auto& [id,entry]:index["Sources"].items())if(documents.contains(id)){
        const auto digest=entry.at("SHA256").get<std::string>(),text=documents.at(id).dump();const auto file=folder/(digest+".json");bool valid=false;
        try{valid=CacheBundleIO::Hash(CacheBundleIO::Read(file,CacheBundle::MaxMetadata))==digest;}catch(...){}
        if(!valid)CacheBundleIO::Publish(file,text);
    }
    if(check)check();if(index!=before){CacheBundleIO::Publish(folder/"index.json",index.dump());++Epoch;}
    // Retire only files referenced by the old committed index, never loose files.
    for(const auto& digest:previousData)if(!activeData.contains(digest)){std::error_code error;fs::remove(folder/(digest+".json"),error);}
    for(const auto& digest:previousPixels)if(!activePixels.contains(digest)){std::error_code error;fs::remove(folder/"pixels"/(digest+".rsicon"),error);}
    return result;
}
namespace Detail {
inline int OwnerTier(const std::string& owner) noexcept {
    if (owner.starts_with("mods/")) return 2;
    if (owner.starts_with("plugins/")) return 1;
    return 0; // "core" / vanilla
}
inline std::tuple<int,uint64_t,uint64_t,uint64_t> SourcePriority(const Json& entry) noexcept {
    return {
        OwnerTier(entry.value("Owner",std::string{})),
        entry.value("PublishedVersion",uint64_t{}),
        entry.value("Revision",uint64_t{}),
        entry.value("UpdatedAt",uint64_t{})
    };
}
}
inline size_t UpsertNativeRecords(const fs::path& icons,const std::string& locale,const std::vector<Json>& itemRows){
    if(icons.empty()||locale.empty()||itemRows.empty())return 0;
    std::lock_guard guard(Mutex);
    try{
        const auto folder=Directory(icons);CacheBundleIO::Safe(folder);fs::create_directories(folder);
        const auto lockFile=CacheBundleIO::NativePath(folder/"write.lock");CacheBundleIO::Safe(lockFile);
        struct Lock{HANDLE Handle;~Lock(){if(Handle!=INVALID_HANDLE_VALUE)CloseHandle(Handle);}}lock{CreateFileW(lockFile.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
        if(lock.Handle==INVALID_HANDLE_VALUE)return 0;
        auto before=Index(folder),index=before;
        const auto logical=std::string("native|")+locale;
        const auto id=CacheBundleIO::Hash(logical);
        const auto old=index["Sources"].value(id,Json::object());
        Json data={{"Records",Json::array()},{"Icons",Json::object()}};
        if(!old.empty())try{data=Data(folder,old);}catch(...){}
        std::map<std::string,Json> records;
        for(const auto& row:data["Records"])records[row.at("Kind").get<std::string>()+"|"+row.at("Path").get<std::string>()]=row;
        size_t addedOrUpdated=0;
        for(const auto& raw:itemRows){
            if(!raw.is_object())continue;
            const auto path=raw.value("Path",std::string{});
            if(!CacheBundle::Asset(path))continue;
            const auto srcKind=raw.value("SourceKind",std::string{});
            if(srcKind=="modded")continue;
            const bool isGamePath=path.starts_with("/Game/")&&!path.starts_with("/Game/Mods/");
            if(srcKind!="vanilla"&&srcKind!="plugin"&&!isGamePath)continue;
            std::string owner="core";
            if(srcKind=="plugin"){
                const auto srcName=raw.value("SourceName",std::string{});
                if(!srcName.empty()&&ContentSource::Valid("plugins/"+srcName))owner="plugins/"+srcName;
            }
            CacheBundle::Record rec;
            rec.Kind="items";rec.Owner=owner;rec.Source="game";rec.Path=path;
            rec.PersistenceID=raw.value("PersistenceID",std::string{});
            rec.Data=raw;
            const auto key=rec.Kind+"|"+rec.Path;
            if(records.contains(key))rec.Data=ItemName::Merge(records.at(key).at("Data"),rec.Data);
            const auto doc=CacheBundle::Document(rec);
            if(!records.contains(key)||records.at(key)!=doc){records[key]=doc;++addedOrUpdated;}
        }
        if(addedOrUpdated==0)return 0;
        data["Records"]=Json::array();
        for(const auto& [k,row]:records)data["Records"].push_back(row);
        const auto text=data.dump();
        if(text.size()>CacheBundle::MaxMetadata)return 0;
        const auto digest=CacheBundleIO::Hash(text);
        const auto file=folder/(digest+".json");
        CacheBundleIO::Publish(file,text);
        const auto updatedAt=static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        const auto fp=old.value("Fingerprint",std::string{}).empty()?CacheBundleIO::Hash("native-live|"+locale):old.at("Fingerprint").get<std::string>();
        auto aliases=old.value("Aliases",Json::array());
        if(std::find(aliases.begin(),aliases.end(),"core")==aliases.end())aliases.push_back("core");
        index["Sources"][id]={{"Owner",old.value("Owner",std::string("core"))},{"Aliases",aliases},{"Locale",locale},{"Fingerprint",fp},
            {"Revision",old.value("Revision",uint64_t{})+1},{"PublishedVersion",old.value("PublishedVersion",uint64_t{})},
            {"UpdatedAt",updatedAt},{"SHA256",digest},{"History",old.value("History",Json::array())}};
        CacheBundleIO::Publish(folder/"index.json",index.dump());
        ++Epoch;
        if(!old.empty()){
            const auto oldDigest=old.value("SHA256",std::string{});
            if(!oldDigest.empty()&&oldDigest!=digest){std::error_code ec;fs::remove(folder/(oldDigest+".json"),ec);}
        }
        return addedOrUpdated;
    }catch(...){return 0;}
}
inline std::vector<CacheBundle::Record> ParsedRecords(const fs::path& icons,const std::string& locale,const std::string& kind={}){
    const auto folder=Directory(icons);std::vector<CacheBundle::Record> result;const auto index=Index(folder);std::set<std::string> seen;std::vector<Json> entries;
    for(const auto& [id,entry]:index["Sources"].items())entries.push_back(entry);
    const auto rank=[&](const Json& entry){const auto language=entry.value("Locale",std::string{});return language==locale?0:language=="en-US"?1:2;};
    // Higher-tier / newer sources (mods > plugins > core, newer version/revision) win first-wins deduplication.
    std::stable_sort(entries.begin(),entries.end(),[&](const auto& a,const auto& b){
        const int ra=rank(a),rb=rank(b);
        if(ra!=rb)return ra<rb;
        return Detail::SourcePriority(a)>Detail::SourcePriority(b);
    });
    for(const auto& entry:entries)try{
        auto rows=ParsedDataRecords(folder,entry);
        const auto& entryLocale=entry.at("Locale");const auto aliases=entry.value("Aliases",Json::array());
        const auto revision=entry.value("Revision",uint64_t{});const auto fingerprint=entry.value("Fingerprint",std::string{});
        for(auto& row:rows){
            if(!kind.empty()&&kind!=row.Kind)continue;
            if(!seen.insert(row.Kind+"|"+row.Path).second)continue;
            row.Data["CacheSourceVerified"]=false;row.Data["ObservedCurrent"]=false;row.Data["CacheLocale"]=entryLocale;
            row.Data["CacheOwners"]=aliases;row.Data["CacheRevision"]=revision;row.Data["CacheFingerprint"]=fingerprint;
            result.push_back(std::move(row));
            if(result.size()>=CacheBundle::MaxRecords)return result;
        }
    }catch(...){}
    return result;
}
inline Json Records(const fs::path& icons,const std::string& locale,const std::string& kind={}){
    Json result=Json::array();
    for(const auto& row:ParsedRecords(icons,locale,kind))result.push_back(CacheBundle::Document(row));
    return result;
}
namespace Detail {
struct IconFolderCache {
    std::chrono::steady_clock::time_point Next{};
    uint64_t Epoch=~uint64_t{};
    fs::file_time_type Stamp{};
    bool HasIndex=false;
    std::unordered_map<std::string,fs::path> Files;
};
inline std::mutex& IconCacheMutex(){static std::mutex m;return m;}
inline std::map<fs::path,IconFolderCache>& IconCaches(){static std::map<fs::path,IconFolderCache> c;return c;}
}
inline void TrimIconFileCache()noexcept{
    std::lock_guard lock(Detail::IconCacheMutex());
    std::map<fs::path,Detail::IconFolderCache>().swap(Detail::IconCaches());
}
inline fs::path IconFile(const fs::path& icons,const std::string& icon){
    // Called by the existing thumbnail file worker, never by the UI renderer.
    std::lock_guard lock(Detail::IconCacheMutex());
    const auto folder=Directory(icons).lexically_normal();
    auto& cache=Detail::IconCaches()[folder];
    const auto now=std::chrono::steady_clock::now();
    const auto curEpoch=Epoch.load();
    if(cache.Epoch!=curEpoch||now>=cache.Next){
        std::error_code error;const auto modified=fs::last_write_time(folder/"index.json",error);
        const bool hasIndex=!error;
        cache.Next=now+std::chrono::seconds(2);
        if(cache.Epoch==curEpoch&&hasIndex==cache.HasIndex&&(!hasIndex||modified==cache.Stamp)){
            const auto found=cache.Files.find(icon);return found==cache.Files.end()?fs::path{}:found->second;
        }
        cache.Epoch=curEpoch;cache.HasIndex=hasIndex;cache.Stamp=modified;cache.Files.clear();
        if(hasIndex)try{
            const auto index=Index(folder);
            std::vector<Json> ordered;
            for(const auto& [id,entry]:index["Sources"].items())ordered.push_back(entry);
            // Lowest priority first (core < plugins < mods, oldest < newest) so modded / latest icons always overwrite vanilla.
            std::stable_sort(ordered.begin(),ordered.end(),[](const Json& a,const Json& b){
                return Detail::SourcePriority(a)<Detail::SourcePriority(b);
            });
            for(const auto& entry:ordered)try{
                const auto data=ParseVerifiedDocument(folder,entry);
                for(const auto& [path,pixel]:data.at("Icons").items())
                    cache.Files[path]=folder/"pixels"/(pixel.at("SHA256").get<std::string>()+".rsicon");
            }catch(...){}
        }catch(...){}
    }
    const auto found=cache.Files.find(icon);return found==cache.Files.end()?fs::path{}:found->second;
}
inline bool Clean(const fs::path& icons){
    std::lock_guard guard(Mutex);const auto folder=Directory(icons);
    std::error_code error;if(!fs::exists(folder,error))return !error;
    CacheBundleIO::Safe(folder);
    const auto lockFile=CacheBundleIO::NativePath(folder/"write.lock");CacheBundleIO::Safe(lockFile);
    struct Lock{HANDLE Handle;~Lock(){if(Handle!=INVALID_HANDLE_VALUE)CloseHandle(Handle);}}lock{CreateFileW(lockFile.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(lock.Handle==INVALID_HANDLE_VALUE)return false;
    bool ok=true;
    for(const auto& entry:fs::directory_iterator(folder,error)){
        if(entry.path().filename()==L"write.lock")continue;
        std::error_code removeError;fs::remove_all(entry.path(),removeError);
        if(removeError)ok=false;
    }
    ++Epoch;
    return ok&&!error;
}
inline size_t PruneUnreferenced(const fs::path& icons){
    std::lock_guard guard(Mutex);const auto folder=Directory(icons);
    std::error_code error;if(!fs::exists(folder,error))return 0;
    CacheBundleIO::Safe(folder);
    const auto lockFile=CacheBundleIO::NativePath(folder/"write.lock");CacheBundleIO::Safe(lockFile);
    struct Lock{HANDLE Handle;~Lock(){if(Handle!=INVALID_HANDLE_VALUE)CloseHandle(Handle);}}lock{CreateFileW(lockFile.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(lock.Handle==INVALID_HANDLE_VALUE)return 0;
    std::set<std::string> activeData,activePixels;
    try{
        const auto index=Index(folder);
        for(const auto& [id,entry]:index["Sources"].items())try{
            const auto digest=entry.at("SHA256").get<std::string>();activeData.insert(digest);
            const auto data=ParseVerifiedDocument(folder,entry);
            for(const auto& [path,pixel]:data.at("Icons").items())activePixels.insert(pixel.at("SHA256").get<std::string>());
        }catch(...){}
    }catch(...){return 0;}
    size_t removed=0;
    for(const auto& entry:fs::directory_iterator(folder,error)){
        if(!entry.is_regular_file())continue;
        const auto name=entry.path().filename().string();
        if(name=="index.json"||name=="write.lock")continue;
        if(entry.path().extension()==L".json"&&!activeData.contains(entry.path().stem().string())){
            std::error_code rm;if(fs::remove(entry.path(),rm)&&!rm)++removed;
        }
    }
    const auto pixelsDir=folder/"pixels";
    if(fs::is_directory(pixelsDir,error)){
        for(const auto& entry:fs::directory_iterator(pixelsDir,error)){
            if(!entry.is_regular_file())continue;
            if(entry.path().extension()==L".rsicon"&&!activePixels.contains(entry.path().stem().string())){
                std::error_code rm;if(fs::remove(entry.path(),rm)&&!rm)++removed;
            }
        }
    }
    if(removed)++Epoch;
    return removed;
}
// Removes cached item records from PAK-backed mods when the live container index shows those assets were deleted or renamed in a mod update.
inline size_t PruneStaleModItems(const fs::path& icons,const std::set<std::string>& indexedModOwners,
    const std::function<bool(const std::string&)>& assetStillExists){
    if(indexedModOwners.empty()||!assetStillExists)return 0;
    std::lock_guard guard(Mutex);const auto folder=Directory(icons);
    std::error_code error;if(!fs::exists(folder/"index.json",error))return 0;
    CacheBundleIO::Safe(folder);
    const auto lockFile=CacheBundleIO::NativePath(folder/"write.lock");CacheBundleIO::Safe(lockFile);
    struct Lock{HANDLE Handle;~Lock(){if(Handle!=INVALID_HANDLE_VALUE)CloseHandle(Handle);}}lock{CreateFileW(lockFile.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(lock.Handle==INVALID_HANDLE_VALUE)return 0;
    size_t removedRecords=0;
    try{
        auto before=Index(folder),index=before;
        std::set<std::string> previousData,activeData;
        for(auto& [id,entry]:index["Sources"].items()){
            const auto oldDigest=entry.at("SHA256").get<std::string>();
            previousData.insert(oldDigest);
            bool matchesIndexedMod=indexedModOwners.contains(entry.value("Owner",std::string{}));
            if(!matchesIndexedMod&&entry.contains("Aliases")&&entry["Aliases"].is_array()){
                for(const auto& a:entry["Aliases"])if(a.is_string()&&indexedModOwners.contains(a.get<std::string>())){matchesIndexedMod=true;break;}
            }
            if(!matchesIndexedMod){activeData.insert(oldDigest);continue;}
            try{
                auto data=ParseVerifiedDocument(folder,entry);
                auto& records=data.at("Records");
                if(!records.is_array()){activeData.insert(oldDigest);continue;}
                Json kept=Json::array();
                size_t prunedHere=0;
                for(const auto& row:records){
                    if(row.is_object()&&row.value("Kind",std::string{})=="items"){
                        const auto path=row.value("Path",std::string{});
                        if(!path.empty()&&!assetStillExists(path)){++prunedHere;continue;}
                    }
                    kept.push_back(row);
                }
                if(!prunedHere){activeData.insert(oldDigest);continue;}
                data["Records"]=std::move(kept);
                const auto text=data.dump(),newDigest=CacheBundleIO::Hash(text);
                if(text.size()<=CacheBundle::MaxMetadata){
                    CacheBundleIO::Publish(folder/(newDigest+".json"),text);
                    entry["SHA256"]=newDigest;
                    entry["Revision"]=entry.value("Revision",uint64_t{})+1;
                    activeData.insert(newDigest);
                    removedRecords+=prunedHere;
                }else{
                    activeData.insert(oldDigest);
                }
            }catch(...){activeData.insert(oldDigest);}
        }
        if(removedRecords>0&&index!=before){
            CacheBundleIO::Publish(folder/"index.json",index.dump());
            ++Epoch;
            for(const auto& digest:previousData)if(!activeData.contains(digest)){std::error_code rm;fs::remove(folder/(digest+".json"),rm);}
        }
    }catch(...){}
    return removedRecords;
}
}
