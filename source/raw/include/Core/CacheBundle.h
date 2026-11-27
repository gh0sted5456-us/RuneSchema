#pragma once
#include "Core/ContentSource.h"
#include "Core/SourceBanner.h"
#include "Core/ItemName.h"
#include "Core/ItemCategory.h"
#include <nlohmann/json.hpp>
#include <map>
#include <set>
#include <cmath>
#include <vector>
#include <string>
#include <string_view>
#include <stdexcept>
namespace PS::CacheBundle {
using Json=nlohmann::json;
inline constexpr size_t MaxRecords=65536,MaxMetadata=64*1024*1024;
// Exact length of value.dump(), counted without building the text. Stops counting once it passes limit and then
// returns limit+1. Invalid UTF-8 throws as dump() would, so a size check here rejects exactly what dump() rejected.
inline size_t SerializedSize(const Json& value,size_t limit){
    size_t size=0;bool over=false;
    const auto add=[&](size_t n){size+=n;if(size>limit)over=true;};
    const auto text=[&](const std::string& s){
        size_t n=2;for(size_t i=0;i<s.size();){
            const auto c=static_cast<unsigned char>(s[i]);
            if(c<0x80){n+=(c=='"'||c=='\\'||c=='\b'||c=='\f'||c=='\n'||c=='\r'||c=='\t')?2:c<0x20?6:1;++i;continue;}
            const size_t length=c>=0xF5?0:c>=0xF0?4:c>=0xE0?3:c>=0xC2?2:0;
            if(!length||i+length>s.size())throw std::runtime_error("[RS-CACHE-002] Invalid UTF-8 in cached text.");
            const auto b1=static_cast<unsigned char>(s[i+1]);
            if((b1&0xC0)!=0x80||(c==0xE0&&b1<0xA0)||(c==0xED&&b1>0x9F)||(c==0xF0&&b1<0x90)||(c==0xF4&&b1>0x8F))throw std::runtime_error("[RS-CACHE-002] Invalid UTF-8 in cached text.");
            for(size_t k=2;k<length;++k)if((static_cast<unsigned char>(s[i+k])&0xC0)!=0x80)throw std::runtime_error("[RS-CACHE-002] Invalid UTF-8 in cached text.");
            n+=length;i+=length;
        }add(n);
    };
    const auto digits=[](uint64_t v){size_t n=1;while(v>=10){v/=10;++n;}return n;};
    const auto walk=[&](auto&& self,const Json& node)->void{
        if(over)return;
        switch(node.type()){
        case Json::value_t::null:add(4);return;
        case Json::value_t::boolean:add(node.get<bool>()?4:5);return;
        case Json::value_t::number_unsigned:add(digits(node.get<uint64_t>()));return;
        case Json::value_t::number_integer:{const auto v=node.get<int64_t>();add(v<0?1+digits(uint64_t(0)-uint64_t(v)):digits(uint64_t(v)));return;}
        case Json::value_t::string:text(node.get_ref<const std::string&>());return;
        case Json::value_t::array:{add(node.empty()?2:1+node.size());for(const auto& item:node){self(self,item);if(over)return;}return;}
        case Json::value_t::object:{add(node.empty()?2:1+node.size());for(const auto& [key,item]:node.items()){text(key);add(1);self(self,item);if(over)return;}return;}
        default:add(node.dump().size());return; // floats and binary: exact by their own text
        }
    };
    walk(walk,value);return over?limit+1:size;
}
// A content fingerprint over the parsed document, for change detection without serializing it.
inline uint64_t ContentHash(const Json& value,uint64_t seed=1469598103934665603ull){
    const auto mix=[&](std::string_view bytes){for(unsigned char c:bytes){seed^=c;seed*=1099511628211ull;}};
    const auto walk=[&](auto&& self,const Json& node)->void{
        const char tag=static_cast<char>(node.type());mix(std::string_view(&tag,1));
        switch(node.type()){
        case Json::value_t::string:{const auto& s=node.get_ref<const std::string&>();const auto n=std::to_string(s.size());mix(n);mix(":");mix(s);return;}
        case Json::value_t::array:{mix(std::to_string(node.size()));for(const auto& item:node)self(self,item);mix("]");return;}
        case Json::value_t::object:{mix(std::to_string(node.size()));for(const auto& [key,item]:node.items()){mix(std::to_string(key.size()));mix(":");mix(key);self(self,item);}mix("}");return;}
        case Json::value_t::null:return;
        default:mix(node.dump());return;
        }
    };
    walk(walk,value);return seed;
}
inline bool Kind(std::string_view kind){return kind=="items"||kind=="journal"||kind=="art"||kind=="portraits"||kind=="resources";}
inline bool Asset(const std::string& path){const auto lower=HelpyCacheSources::Lower(path);return !ContentSource::Root(path).empty()&&path.size()<=2048&&path.find('.')!=path.npos&&!HelpyCacheSources::AssetKey(path).empty()&&!lower.starts_with("/engine/transient/")&&!lower.starts_with("/temp/");}
inline bool Text(const Json& value,size_t limit){if(!value.is_string())return false;const auto& text=value.get_ref<const std::string&>();return text.size()<=limit&&text.find('\0')==text.npos;}
struct Record {std::string Kind,Owner,Source,Path,PersistenceID;Json Data;};
inline Record Parse(const Json& value){
    if(!value.is_object())throw std::runtime_error("[RS-CACHE-002] Invalid bundle record.");
    Record row;row.Kind=value.at("Kind").get<std::string>();row.Owner=value.at("Owner").get<std::string>();row.Path=value.at("Path").get<std::string>();
    row.Source=HelpyCacheSources::Source(row.Path);row.PersistenceID=value.value("PersistenceID",std::string{});
    if(!Kind(row.Kind)||!ContentSource::Valid(row.Owner)||!Asset(row.Path)||!Text(Json(row.PersistenceID),256)||value.value("Source",row.Source)!=row.Source)
        throw std::runtime_error("[RS-CACHE-002] Invalid category, owner, asset path or persistence ID.");
    const auto& data=value.at("Data");if(!data.is_object()||!data.contains("Name")||!Text(data.at("Name"),4096)||[&]{const size_t limit=row.Kind=="art"&&data.contains("SourceBannerPixels")?524288:row.Kind=="journal"?262144:32768;return SerializedSize(data,limit)>limit;}())
        throw std::runtime_error("[RS-CACHE-002] Invalid cached presentation data.");
    row.Data={{"Path",row.Path},{"Name",data.at("Name")},{"PersistenceID",row.PersistenceID},{"PersistenceIDKnown",!row.PersistenceID.empty()},{"ObservedCurrent",false},{"BundleReference",true}};
    for(const char* field:{"Icon","Description","DisplayName","Class","Type","Category","Section","InternalName","Tags"}){
        if(!data.contains(field))continue;
        if(!Text(data[field],std::string_view(field)=="Description"?65536:std::string_view(field)=="DisplayName"?4096:2048))throw std::runtime_error("[RS-CACHE-002] Invalid presentation text.");
        if(std::string_view(field)=="Icon"&&!data[field].get_ref<const std::string&>().empty()&&!Asset(data[field].get<std::string>()))throw std::runtime_error("[RS-CACHE-002] Invalid artwork path.");
        row.Data[field]=data[field];
    }
    for(const char* field:{"PowerLevel","MaxStackSize","StackSize"})if(data.contains(field)){
        if(!data[field].is_number())throw std::runtime_error("[RS-CACHE-002] Invalid presentation number.");
        const auto number=data[field].get<double>();if(!std::isfinite(number)||number<0||number>1e9)throw std::runtime_error("[RS-CACHE-002] Invalid presentation number.");row.Data[field]=data[field];
    }
    if(data.contains("Pages")){
        if(row.Kind!="journal"||!data["Pages"].is_array()||data["Pages"].size()>128)throw std::runtime_error("[RS-CACHE-002] Invalid journal pages.");
        for(const auto& page:data["Pages"])if(!Text(page,65536))throw std::runtime_error("[RS-CACHE-002] Invalid journal page.");
        row.Data["Pages"]=data["Pages"];
    }
    if(data.contains("SourceBannerPixels")){
        if(row.Kind!="art"||row.PersistenceID!="")throw std::runtime_error("[RS-CACHE-002] Source banners must be inert art records.");
        (void)SourceBanner::Decode(data["SourceBannerPixels"]);row.Data["SourceBannerPixels"]=data["SourceBannerPixels"];
    }
    // Never deserialize runtime handles, read/unlock flags, grant/equip commands,
    // arbitrary definitions or claimed live availability from a shared bundle.
    row.Data["CacheOwner"]=row.Owner;
    row.Data["SourceKind"]=row.Owner=="core"?"vanilla":row.Owner.starts_with("plugins/")?"expansion":"modded";
    row.Data["SourceName"]=row.Owner=="core"?"Dragonwilds":row.Owner.substr(row.Owner.find('/')+1);
    row.Data["SourceEvidence"]="Bundle presentation reference; runtime ownership is checked separately";
    if(row.Kind=="journal")row.Data["Native"]=true;
    ItemName::Repair(row.Data);if(row.Kind=="items")ItemCategory::Repair(row.Data);
    return row;
}
inline Json Document(const Record& row){return {{"Kind",row.Kind},{"Owner",row.Owner},{"Source",row.Source},{"Path",row.Path},{"PersistenceID",row.PersistenceID},{"Data",row.Data}};}
inline std::vector<Record> Records(const Json& records){
    if(!records.is_array()||records.size()>MaxRecords||SerializedSize(records,MaxMetadata)>MaxMetadata)throw std::runtime_error("[RS-CACHE-002] Bundle metadata exceeds its bound.");
    std::vector<Record> result;std::set<std::string> unique;
    for(const auto& value:records){auto row=Parse(value);if(!unique.insert(row.Owner+"|"+row.Kind+"|"+row.Path).second)throw std::runtime_error("[RS-CACHE-002] Duplicate bundle identity.");result.push_back(std::move(row));}return result;
}
inline bool Owned(const Record& row,const HelpyCacheSources::Plan& plan,const std::set<std::string>& nativePlugins){
    if(plan.ContainerAssets){const auto found=plan.ContainerAssets->find(HelpyCacheSources::AssetKey(row.Path));
        if(found!=plan.ContainerAssets->end())return found->second.size()==1&&found->second.contains(row.Owner);}
    const auto root=HelpyCacheSources::Lower(ContentSource::Root(row.Path));
    if(row.Owner=="core")return (root=="/game"||root=="/engine")&&row.Source.find('/')==row.Source.npos;
    if(row.Owner.starts_with("plugins/"))return nativePlugins.contains(row.Source)&&row.Owner=="plugins/"+row.Source;
    const auto owner=row.Owner.substr(5);
    // A declared dependency on /Game or an official plugin is not item ownership.
    if(root=="/game"||root=="/engine"||nativePlugins.contains(row.Source)){
        // An authored patch of a vanilla asset is not proof that the mod created
        // it. Without a dedicated mod namespace, keep the native owner.
        return false;
    }
    const auto declared=plan.DeclaredOwners.find(row.Source);
    // Shared mount points (e.g. Dye + trims) route to the named active owner.
    // This permits reference storage, not an original-provider badge.
    return declared!=plan.DeclaredOwners.end()&&declared->second.contains(owner);
}
inline bool OriginalOwnerProven(const Record& row,const HelpyCacheSources::Plan& plan,const std::set<std::string>& nativePlugins){
    if(plan.ContainerAssets){const auto found=plan.ContainerAssets->find(HelpyCacheSources::AssetKey(row.Path));
        if(found!=plan.ContainerAssets->end())return found->second.size()==1&&found->second.contains(row.Owner);}
    if(!Owned(row,plan,nativePlugins))return false;if(!row.Owner.starts_with("mods/"))return true;
    const auto owner=row.Owner.substr(5),key=HelpyCacheSources::AssetKey(row.Path);
    bool exact=false;
    for(const auto& evidence:{plan.AssetOwners,plan.AuthoredAssets})if(evidence){const auto found=evidence->find(key);if(found!=evidence->end()){
        exact=true;if(found->second.size()!=1||!found->second.contains(owner))return false;
    }}
    if(exact)return true;
    const auto found=plan.DeclaredOwners.find(row.Source);return found!=plan.DeclaredOwners.end()&&found->second.size()==1;
}
inline std::string Route(const Record& row){return row.Owner+"|"+row.Kind+"|"+row.Source;}
inline std::string Owner(const Json& row){
    const auto kind=row.value("SourceKind",std::string{}),name=row.value("SourceName",std::string{});
    if(kind=="vanilla")return "core";
    if(kind=="expansion"){const auto group=HelpyCacheSources::Source(row.value("Path",std::string{}));return group.empty()?std::string{}:"plugins/"+group;}
    if(kind=="modded")return ContentSource::Mod(name);
    return {};
}
inline Json FromRow(const std::string& kind,const Json& data){
    const auto owner=Owner(data);if(owner.empty())return nullptr;
    try{
        auto presentation=data;
        // Native catalogues use -1 for an unknown/not-applicable power level.
        // Omit that optional reading, never the item's stable path and ID.
        if(presentation.contains("PowerLevel")&&presentation["PowerLevel"].is_number()&&presentation["PowerLevel"].get<double>()==-1)
            presentation.erase("PowerLevel");
        return Document(Parse({{"Kind",kind},{"Owner",owner},{"Path",data.at("Path")},{"PersistenceID",data.value("PersistenceID",std::string{})},{"Data",presentation}}));
    }catch(...){return nullptr;}
}
}

