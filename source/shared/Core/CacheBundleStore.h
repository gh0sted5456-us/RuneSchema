#pragma once
#include "Core/CacheBundle.h"
#include "Core/CacheBundleIO.h"
#include "Core/HelpyPresentationCache.h"
#include "Core/HelpySourceCache.h"
#include <mutex>
// File-worker only. An index is committed LAST; interrupted imports leave the
// previous index intact. Records are references, never a live asset registry.
namespace PS::CacheBundleStore {
using Json=nlohmann::json;namespace fs=std::filesystem;
inline std::mutex CommitMutex;
inline std::string Locale(){wchar_t name[LOCALE_NAME_MAX_LENGTH]{};if(!GetUserDefaultLocaleName(name,LOCALE_NAME_MAX_LENGTH))return "und";std::string result;for(const auto c:std::wstring(name)){if(c>127)return "und";result+=static_cast<char>(c);}return result;}
inline fs::path Directory(const fs::path& cache,const fs::path& root){return cache.parent_path()/"content-bundles"/HelpySourceCache::Hex(HelpySourceCache::Hash(root.generic_string()));}
inline Json Parse(std::string_view text){return Json::parse(text,[](int depth,Json::parse_event_t,Json&){if(depth>20)throw std::runtime_error("[RS-CACHE-002] Bundle nesting exceeds its limit.");return true;});}
inline Json Index(const fs::path& folder){
    const auto file=folder/"index.json";if(!fs::exists(file))return {{"Version",1},{"Routes",Json::object()}};
    auto doc=Parse(CacheBundleIO::Read(file,1024*1024));
    if(doc.value("Version",0)!=1||!doc.contains("Routes")||!doc["Routes"].is_object()||doc["Routes"].size()>2048)throw std::runtime_error("[RS-CACHE-002] Invalid bundle index.");
    return doc;
}
inline HelpyCacheSources::Plan Plan(const HelpySourceCache::Snapshot& snapshot){
    HelpyCacheSources::Plan plan;plan.Authoritative=snapshot.Authoritative;plan.Owners=snapshot.Owners;plan.DeclaredOwners=snapshot.DeclaredOwners;plan.AuthoredAssets=snapshot.AuthoredAssets;plan.AssetOwners=snapshot.AssetOwners;
    plan.ContainerAssets=snapshot.ContainerAssets;plan.ContainerFiles=snapshot.ContainerFiles;
    for(const auto& [source,key]:snapshot.SourceKeys)plan.Registered.insert(source);return plan;
}
// Plan copies every owner table. Loops build it once and pass it to the three-argument form.
inline bool ActiveOwner(const CacheBundle::Record& row,const HelpySourceCache::Snapshot& snapshot,const HelpyCacheSources::Plan& plan){return snapshot.SourceKeys.contains(row.Source)&&CacheBundle::Owned(row,plan,snapshot.NativePlugins);}
inline bool ActiveOwner(const CacheBundle::Record& row,const HelpySourceCache::Snapshot& snapshot){return ActiveOwner(row,snapshot,Plan(snapshot));}
// Cached presentation never proves that a mod is enabled in this runtime.
inline bool ModAssetRemovedFromIndexedContainers(const CacheBundle::Record& row,const HelpySourceCache::Snapshot& snapshot){
    if(!snapshot.Authoritative||snapshot.Provisional||snapshot.PresentationOnly||row.Kind!="items"
        ||!snapshot.ContainerAssets||snapshot.ContainerAssets->empty()||!snapshot.Containers.is_object()||snapshot.Containers.empty())
        return false;
    const auto key=HelpyCacheSources::AssetKey(row.Path);
    if(key.empty())return false;
    if(snapshot.ContainerAssets->contains(key))return false;
    if(snapshot.AuthoredAssets&&snapshot.AuthoredAssets->contains(key))return false;
    if(snapshot.AssetOwners&&snapshot.AssetOwners->contains(key))return false;
    std::set<std::string> owners;
    if(row.Owner.starts_with("mods/"))owners.insert(row.Owner);
    if(const auto found=row.Data.find("CacheOwners");found!=row.Data.end()&&found->is_array()){
        for(const auto& o:*found)if(o.is_string()&&o.get_ref<const std::string&>().starts_with("mods/"))owners.insert(o.get<std::string>());
    }
    if(owners.empty())return false;
    for(const auto& [file,entry]:snapshot.Containers.items()){
        if(!entry.is_object()||entry.value("Status",std::string{})!="Indexed"||entry.value("Packages",uint64_t{})==0)continue;
        if(owners.contains(entry.value("Owner",std::string{})))return true;
    }
    return false;
}
inline bool Browsable(const CacheBundle::Record& row,const HelpySourceCache::Snapshot& snapshot){
    if(row.Owner=="core")return true;
    if(row.Owner.starts_with("plugins/"))return !snapshot.Authoritative||snapshot.NativePlugins.contains(row.Source);
    if((!snapshot.PresentationOnly&&(!snapshot.Authoritative||snapshot.Provisional))||!snapshot.SourceKeys.contains(row.Source))return false;
    const auto checkOwner=[&](const std::string& token){
        if(!token.starts_with("mods/")||!ContentSource::Valid(token))return false;
        const auto mod=token.substr(5);
        for(const auto* owners:{&snapshot.Owners,&snapshot.DeclaredOwners}){
            const auto group=owners->find(row.Source);if(group!=owners->end()&&group->second.contains(mod))return true;
        }
        return false;
    };
    bool matched=checkOwner(row.Owner);
    if(!matched)if(const auto found=row.Data.find("CacheOwners");found!=row.Data.end()&&found->is_array()){
        for(const auto& owner:*found)if(owner.is_string()&&checkOwner(owner.get_ref<const std::string&>()))matched=true;
    }
    if(!matched)return false;
    if(ModAssetRemovedFromIndexedContainers(row,snapshot))return false;
    return true;
}
inline bool Browsable(const Json& value,const HelpySourceCache::Snapshot& snapshot){
    return Browsable(CacheBundle::Parse(value),snapshot);
}
inline Json Read(const fs::path& cache,const fs::path& root,const HelpySourceCache::Snapshot& snapshot,const std::string& locale,const std::string& kind={},bool stale=true){
    auto result=Json::array();std::map<std::string,size_t> seen;size_t bytes=0;const auto plan=Plan(snapshot);
    if(stale)try{for(auto& row:HelpyPresentationCache::ParsedRecords(cache,locale,kind)){if(!Browsable(row,snapshot))continue;seen.emplace(row.Kind+"|"+row.Path,result.size());result.push_back(CacheBundle::Document(row));}}catch(...){}
    const auto learned=Directory(cache,cache.parent_path());
    for(const auto& folder:std::set<fs::path>{Directory(cache,root),learned}){
    const auto index=Index(folder);
    for(const auto& [route,entry]:index["Routes"].items()){
        if(!entry.is_object()||entry.value("Locale",std::string{})!=locale||(!kind.empty()&&entry.value("Kind",std::string{})!=kind))continue;
        const auto digest=entry.value("SHA256",std::string{}),source=entry.value("Source",std::string{});
        const auto key=snapshot.SourceKeys.find(source);if(key==snapshot.SourceKeys.end()||!CacheBundleIO::Digest(digest))continue;
        const bool current=!snapshot.Provisional&&entry.value("SourceKey",std::string{})==key->second;if(!current&&!stale)continue;
        try{
            const auto text=CacheBundleIO::Read(folder/(digest+".json"),CacheBundle::MaxMetadata);
            bytes+=text.size();if(bytes>CacheBundle::MaxMetadata)throw std::runtime_error("[RS-CACHE-005] Active bundle references exceed the metadata limit.");
            if(CacheBundleIO::Hash(text)!=digest)continue;
            const auto entryKind=entry.value("Kind",std::string{}),entryOwner=entry.value("Owner",std::string{});
            for(auto& row:CacheBundle::Records(Parse(text))){
                if(row.Kind!=entryKind||row.Source!=source||row.Owner!=entryOwner||!ActiveOwner(row,snapshot,plan)||(!kind.empty()&&row.Kind!=kind))continue;
                const auto identity=row.Kind+"|"+row.Path;const auto [found,inserted]=seen.emplace(identity,result.size());
                if(!inserted){
                    auto& cached=result.at(found->second).at("Data");
                    if(row.Kind=="items"&&current&&folder==learned){
                        auto& reference=result.at(found->second);
                        if(reference.value("Owner",std::string{})==row.Owner){
                            if(row.PersistenceID.empty()&&!reference.value("PersistenceID",std::string{}).empty()){
                                row.Data.erase("PersistenceID");row.Data.erase("PersistenceIDKnown");
                            }else reference["PersistenceID"]=row.PersistenceID;
                            cached=ItemName::Merge(cached,row.Data);
                            cached["CacheSourceVerified"]=true;cached["CheckingChanges"]=true;cached["LiveLearned"]=true;
                        }
                    }else if(row.Kind=="items"&&cached.value("LiveLearned",false)&&result.at(found->second).value("Owner",std::string{})==row.Owner){
                        auto& reference=result.at(found->second);
                        if(reference.value("PersistenceID",std::string{}).empty()&&!row.PersistenceID.empty()){
                            reference["PersistenceID"]=row.PersistenceID;
                            cached["PersistenceID"]=row.PersistenceID;cached["PersistenceIDKnown"]=true;
                        }
                        cached=ItemName::Merge(row.Data,cached);
                    }else if(row.Kind=="items"){
                        const auto incomingIcon=row.Data.value("Icon",std::string{});
                        if(!incomingIcon.empty()&&(row.Owner.starts_with("mods/")||cached.value("Icon",std::string{}).empty())){
                            cached["Icon"]=incomingIcon;
                        }
                        if(ItemName::Resolved(row.Data)&&!ItemName::Resolved(cached)){
                            const auto merged=ItemName::Merge(cached,row.Data);
                            for(const auto* field:{"Name","DisplayName"})if(merged.contains(field))cached[field]=merged.at(field);
                        }
                    }
                    continue;
                }
                row.Data["CacheSourceVerified"]=current;row.Data["CheckingChanges"]=true;
                if(row.Kind=="items"&&current&&folder==learned)row.Data["LiveLearned"]=true;
                const bool proven=CacheBundle::OriginalOwnerProven(row,plan,snapshot.NativePlugins);
                if(proven&&snapshot.ContainerAssets&&snapshot.ContainerAssets->contains(HelpyCacheSources::AssetKey(row.Path))){
                    const auto fields=ItemSource::Fields(ItemSource::Describe(row.Path,plan,snapshot.NativePlugins));
                    for(const auto& [field,value]:fields.items())row.Data[field]=value;
                }else if(!proven){
                    row.Data["CachedSourceName"]=row.Data["SourceName"];row.Data["SourceKind"]="unknown";row.Data["SourceName"]="";
                    row.Data["SourceEvidence"]="Shared namespace reference; original provider awaits native exact-path attribution";
                }
                result.push_back(CacheBundle::Document(row));if(result.size()>CacheBundle::MaxRecords)throw std::runtime_error("[RS-CACHE-005] Too many active references.");
            }
        }catch(const fs::filesystem_error&){continue;}
    }}return result;
}
inline size_t Commit(const fs::path& cache,const fs::path& root,const HelpySourceCache::Snapshot& snapshot,const std::string& locale,const std::vector<CacheBundle::Record>& records,const std::function<void()>& check={}){
    std::lock_guard lock(CommitMutex);const auto folder=Directory(cache,root);auto index=Index(folder);const auto plan=Plan(snapshot);
    std::set<std::string> previousDigests;
    for(const auto& [route,entry]:index["Routes"].items())if(entry.is_object()){const auto d=entry.value("SHA256",std::string{});if(CacheBundleIO::Digest(d))previousDigests.insert(d);}
    std::map<std::string,std::vector<CacheBundle::Record>> routes;
    for(const auto& row:records){if(!ActiveOwner(row,snapshot,plan))throw std::runtime_error("[RS-CACHE-008] Record owner is not active or cannot be proven.");routes[CacheBundle::Route(row)].push_back(row);}
    if(routes.size()+index["Routes"].size()>2048)throw std::runtime_error("[RS-CACHE-005] Too many bundle routes.");
    size_t changed=0;bool publishIndex=false;
    for(const auto& [route,rows]:routes){
        if(check)check();const auto identity=route+"|"+locale;auto merged=std::map<std::string,Json>{};
        // Partial bundles merge; they cannot erase other cached records.
        const auto previous=index["Routes"].find(identity);bool current=false;const size_t before=changed;
        if(previous!=index["Routes"].end()&&previous->value("SourceKey",std::string{})==snapshot.SourceKeys.at(rows.front().Source)){
            const auto digest=previous->value("SHA256",std::string{});
            if(CacheBundleIO::Digest(digest))try{const auto old=CacheBundleIO::Read(folder/(digest+".json"),CacheBundle::MaxMetadata);if(CacheBundleIO::Hash(old)==digest){for(const auto& row:CacheBundle::Records(Parse(old)))merged[row.Path]=CacheBundle::Document(row);current=true;}}catch(...){}
        }
        for(const auto& row:rows){
            auto doc=CacheBundle::Document(row);
            if(const auto previous=merged.find(row.Path);previous!=merged.end()){
                auto& data=doc.at("Data");
                if(row.PersistenceID.empty()&&!previous->second.value("PersistenceID",std::string{}).empty()){
                    doc["PersistenceID"]=previous->second.at("PersistenceID");
                    data.erase("PersistenceID");data.erase("PersistenceIDKnown");
                }
                data=ItemName::Merge(previous->second.at("Data"),data);
                if(previous->second!=doc)++changed;
            }else ++changed;
            merged[row.Path]=std::move(doc);
        }
        // Re-observing saved rows changes nothing: keep the verified document and index entry as they are.
        if(current&&changed==before)continue;
        auto data=Json::array();for(const auto& [path,row]:merged)data.push_back(row);(void)CacheBundle::Records(data);
        const auto text=data.dump(),digest=CacheBundleIO::Hash(text);
        if(!fs::exists(folder/(digest+".json")))CacheBundleIO::Publish(folder/(digest+".json"),text);
        const auto& first=rows.front();publishIndex=true;index["Routes"][identity]={{"Owner",first.Owner},{"Kind",first.Kind},{"Source",first.Source},{"SourceKey",snapshot.SourceKeys.at(first.Source)},{"Locale",locale},{"SHA256",digest},{"Count",data.size()},{"Bytes",text.size()}};
    }
    size_t totalBytes=0,totalRecords=0;for(const auto& [route,entry]:index["Routes"].items()){totalBytes+=entry.value("Bytes",CacheBundle::MaxMetadata);totalRecords+=entry.value("Count",CacheBundle::MaxRecords);}
    if(totalBytes>CacheBundle::MaxMetadata||totalRecords>CacheBundle::MaxRecords)throw std::runtime_error("[RS-CACHE-005] Committed metadata exceeds the 64 MiB / 65536-record limit; previous index retained.");
    if(check)check();
    if(publishIndex){
        const auto text=index.dump();
        if(text.size()>1024*1024)throw std::runtime_error("[RS-CACHE-005] Bundle index exceeds its limit.");
        CacheBundleIO::Publish(folder/"index.json",text);
        std::set<std::string> activeDigests;
        for(const auto& [route,entry]:index["Routes"].items())if(entry.is_object()){const auto d=entry.value("SHA256",std::string{});if(CacheBundleIO::Digest(d))activeDigests.insert(d);}
        for(const auto& oldDigest:previousDigests)if(!activeDigests.contains(oldDigest)){std::error_code ec;fs::remove(folder/(oldDigest+".json"),ec);}
    }
    return changed;
}
// Removes stale learned/cached bundle routes whose source changed or disappeared and deletes unreferenced payload files.
inline size_t PruneStale(const fs::path& cache,const fs::path& root,const HelpySourceCache::Snapshot& snapshot){
    if(!snapshot.Authoritative||!snapshot.Complete||snapshot.Provisional||snapshot.PresentationOnly||snapshot.SourceKeys.empty())return 0;
    std::lock_guard lock(CommitMutex);
    size_t removed=0;
    const auto learned=Directory(cache,cache.parent_path());
    for(const auto& folder:std::set<fs::path>{Directory(cache,root),learned}){
        std::error_code ec;
        if(!fs::is_directory(folder,ec))continue;
        try{
            auto index=Index(folder);
            bool indexChanged=false;
            std::set<std::string> activeDigests;
            auto& routes=index["Routes"];
            for(auto it=routes.begin();it!=routes.end();){
                const auto& entry=*it;
                bool keep=entry.is_object();
                if(keep){
                    const auto source=entry.value("Source",std::string{});
                    const auto digest=entry.value("SHA256",std::string{});
                    const auto keyIt=snapshot.SourceKeys.find(source);
                    if(keyIt==snapshot.SourceKeys.end()||!CacheBundleIO::Digest(digest)||entry.value("SourceKey",std::string{})!=keyIt->second){
                        keep=false;
                    }
                    if(keep){
                        const auto owner=entry.value("Owner",std::string{});
                        if(owner.starts_with("mods/")){
                            const auto mod=owner.substr(5);
                            bool ownerActive=false;
                            for(const auto* table:{&snapshot.Owners,&snapshot.DeclaredOwners}){
                                const auto grp=table->find(source);
                                if(grp!=table->end()&&grp->second.contains(mod)){ownerActive=true;break;}
                            }
                            if(!ownerActive)keep=false;
                        }
                    }
                }
                if(!keep){it=routes.erase(it);indexChanged=true;++removed;}
                else{activeDigests.insert(entry.value("SHA256",std::string{}));++it;}
            }
            if(indexChanged){
                const auto text=index.dump();
                if(text.size()<=1024*1024)CacheBundleIO::Publish(folder/"index.json",text);
            }
            for(const auto& file:fs::directory_iterator(folder,ec)){
                if(!file.is_regular_file()||file.path().extension()!=L".json")continue;
                const auto name=file.path().filename().string();
                if(name=="index.json")continue;
                const auto stem=file.path().stem().string();
                if(CacheBundleIO::Digest(stem)&&!activeDigests.contains(stem)){
                    std::error_code rm;if(fs::remove(file.path(),rm)&&!rm)++removed;
                }
            }
        }catch(...){}
    }
    return removed;
}
inline Json Collect(const fs::path& cache,const fs::path& root,const fs::path& journal,const HelpySourceCache::Snapshot& snapshot,bool savedPresentation=false){
    std::map<std::string,Json> unique;const auto plan=Plan(snapshot);
    const auto add=[&](const std::string& kind,const Json& rows){if(!rows.is_array()||rows.size()>CacheBundle::MaxRecords)return;for(const auto& data:rows){
        const auto row=CacheBundle::FromRow(kind,data);if(row.is_null())continue;const auto parsed=CacheBundle::Parse(row);if(savedPresentation||ActiveOwner(parsed,snapshot,plan))unique[kind+"|"+parsed.Path]=row;
    }};
    try{for(const auto& row:Read(cache,root,snapshot,Locale(),{},false))unique[row.at("Kind").get<std::string>()+"|"+row.at("Path").get<std::string>()]=row;}catch(...){}
    const auto manifest=cache.parent_path()/"item-catalogues"/"native-items.json";
    try{const auto doc=Parse(CacheBundleIO::Read(manifest,64*1024*1024));const auto scope=Parse(doc.value("Scope",std::string("{}")));
        if(doc.value("Version",0)==1&&scope.is_array()&&scope.size()==4&&scope[0]=="item-browse-v2"&&(savedPresentation||scope[1]==snapshot.CatalogKey)&&scope[3]==Locale())add("items",doc.at("Rows"));}catch(...){}
    // Native journal entries are keyed by catalogue content, not icon settings.
    try{const auto doc=Parse(CacheBundleIO::Read(journal/"catalog.json",16*1024*1024));if(doc.value("Version",0)==1&&(savedPresentation||doc.value("SourceKey",std::string{})==snapshot.CatalogKey))add("journal",doc.at("Entries"));}catch(...){}
    auto result=Json::array();for(const auto& [key,row]:unique)result.push_back(row);(void)CacheBundle::Records(result);return result;
}
}

