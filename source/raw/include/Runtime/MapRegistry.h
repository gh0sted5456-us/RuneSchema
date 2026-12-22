#pragma once
#include "MapAreas.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Core-side registry of mod map additions and /regions definitions.
// Mods populate it declaratively via mods/<Mod>/regions/*.json(c), or at runtime
// through plugin core actions (MapRegistry) and per-mod RuneSchemaMap Lua helpers.
namespace PS::MapRegistry {
using Json=nlohmann::json;
inline std::mutex Lock;
inline std::map<std::string,MapAreas::Area> Areas;
inline std::map<std::string,MapAreas::Marker> Markers;
inline std::atomic<uint64_t> Revision{1};
inline std::mutex ListenerLock;
inline std::function<void()> ChangeListener;

inline void SetChangeListener(std::function<void()> listener){
    std::lock_guard lock(ListenerLock);
    ChangeListener=std::move(listener);
}
inline void NotifyChanged() noexcept{
    std::function<void()> cb;
    {
        std::lock_guard lock(ListenerLock);
        cb=ChangeListener;
    }
    if(cb){
        try{cb();}catch(...){}
    }
}

namespace Detail {
inline std::string Lower(std::string_view value){
    std::string out(value);
    std::transform(out.begin(),out.end(),out.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return out;
}
}

inline Json RegisterParsedArea(MapAreas::Area area){
    bool replaced=false;
    uint64_t rev=0;
    {
        std::lock_guard lock(Lock);
        const auto key=area.Key();replaced=Areas.contains(key);
        if(!replaced&&Areas.size()>=MapAreas::MaxAreas)throw std::runtime_error("The map already has "+std::to_string(MapAreas::MaxAreas)+" registered areas");
        Areas[key]=std::move(area);rev=++Revision;
    }
    NotifyChanged();
    return {{"Accepted",true},{"Replaced",replaced},{"Revision",rev}};
}
inline Json RegisterParsedMarkers(std::vector<MapAreas::Marker> parsed,const std::string& owner){
    const size_t count=parsed.size();
    uint64_t rev=0;
    {
        std::lock_guard lock(Lock);
        size_t owned=0,added=0;for(const auto& [key,marker]:Markers)if(marker.Owner==owner)++owned;
        for(const auto& marker:parsed)if(!Markers.contains(marker.Key()))++added;
        if(owned+added>MapAreas::MaxMarkersPerOwner)throw std::runtime_error("A mod can register at most 1024 map markers");
        if(Markers.size()+added>MapAreas::MaxMarkers)throw std::runtime_error("The map already has 4096 registered markers");
        for(auto& marker:parsed){const auto key=marker.Key();Markers[key]=std::move(marker);}
        rev=++Revision;
    }
    NotifyChanged();
    return {{"Accepted",true},{"Markers",count},{"Revision",rev}};
}
inline Json RegisterArea(const Json& body,const std::string& owner){
    return RegisterParsedArea(MapAreas::ParseArea(body,owner));
}
inline Json RegisterMarkers(const Json& body,const std::string& owner){
    std::vector<MapAreas::Marker> parsed;
    if(body.is_array()){if(body.size()>MapAreas::MaxMarkersPerOwner)throw std::runtime_error("A mod can register at most 1024 map markers");for(const auto& row:body)parsed.push_back(MapAreas::ParseMarker(row,owner));}
    else parsed.push_back(MapAreas::ParseMarker(body,owner));
    return RegisterParsedMarkers(std::move(parsed),owner);
}
inline Json Remove(bool area,const std::string& owner,const std::string& id){
    size_t erased=0;
    {
        std::lock_guard lock(Lock);
        erased=area?Areas.erase(owner+"/"+id):Markers.erase(owner+"/"+id);
        if(erased)++Revision;
    }
    if(erased)NotifyChanged();
    return {{"Accepted",true},{"Removed",erased>0}};
}
inline size_t RemoveBatch(const std::string& owner,const std::vector<std::string>& areaIds,const std::vector<std::string>& markerIds){
    size_t removed=0;
    {
        std::lock_guard lock(Lock);
        for(const auto& id:areaIds)removed+=Areas.erase(owner+"/"+id);
        for(const auto& id:markerIds)removed+=Markers.erase(owner+"/"+id);
        if(removed)++Revision;
    }
    if(removed)NotifyChanged();
    return removed;
}
inline Json Clear(const std::string& owner){
    size_t removed=0;
    {
        std::lock_guard lock(Lock);
        for(auto it=Areas.begin();it!=Areas.end();)if(it->second.Owner==owner){it=Areas.erase(it);++removed;}else ++it;
        for(auto it=Markers.begin();it!=Markers.end();)if(it->second.Owner==owner){it=Markers.erase(it);++removed;}else ++it;
        if(removed)++Revision;
    }
    if(removed)NotifyChanged();
    return {{"Accepted",true},{"Removed",removed}};
}
inline Json Snapshot(){
    std::lock_guard lock(Lock);
    Json areas=Json::array(),markers=Json::array();
    for(const auto& [key,area]:Areas)areas.push_back(MapAreas::ToJson(area));
    for(const auto& [key,marker]:Markers)markers.push_back(MapAreas::ToJson(marker));
    return {{"Revision",Revision.load()},{"Areas",std::move(areas)},{"Markers",std::move(markers)}};
}
inline std::vector<MapAreas::Area> SnapshotAreas(){
    std::lock_guard lock(Lock);
    std::vector<MapAreas::Area> out;
    out.reserve(Areas.size());
    for(const auto& [key,area]:Areas)out.push_back(area);
    return out;
}
// The registered area containing this point in the given world, if any.
inline std::optional<MapAreas::Area> AreaAt(std::string_view world,MapProjection::Point point){
    std::lock_guard lock(Lock);
    for(const auto& [key,area]:Areas)if(MapAreas::SameWorld(area.World,world)&&area.Contains(point))return area;
    return std::nullopt;
}
// Look up a registered region by "Owner/Id", RegionTag, bare Id, or Title (case-insensitive).
// Sets ambiguity error and returns nullopt if multiple regions match a bare Id/Title/Tag.
inline std::optional<MapAreas::Area> ResolveRegion(std::string_view query,std::string_view world={},std::string* error=nullptr){
    if(error)error->clear();
    if(query.empty())return std::nullopt;
    std::lock_guard lock(Lock);
    // 1. Exact Owner/Id key.
    if(auto it=Areas.find(std::string(query));it!=Areas.end()&&MapAreas::SameWorld(it->second.World,world))return it->second;
    const auto needle=Detail::Lower(query);
    auto matchUnique=[&](auto predicate,const char* label)->std::optional<MapAreas::Area>{
        const MapAreas::Area* hit=nullptr;
        std::string firstKey,secondKey;
        for(const auto& [key,area]:Areas){
            if(!MapAreas::SameWorld(area.World,world)||!predicate(area))continue;
            if(!hit){hit=&area;firstKey=key;}
            else{secondKey=key;break;}
        }
        if(!secondKey.empty()){
            if(error)*error="Region "+std::string(label)+" '"+std::string(query)+"' is ambiguous; specify '"+firstKey+"' or '"+secondKey+"'";
            return std::nullopt;
        }
        if(hit)return *hit;
        return std::nullopt;
    };
    if(auto byTag=matchUnique([&](const MapAreas::Area& a){return !a.RegionTag.empty()&&Detail::Lower(a.RegionTag)==needle;},"tag");byTag||(error&&!error->empty()))return byTag;
    if(auto byId=matchUnique([&](const MapAreas::Area& a){return Detail::Lower(a.Id)==needle;},"ID");byId||(error&&!error->empty()))return byId;
    if(auto byTitle=matchUnique([&](const MapAreas::Area& a){return Detail::Lower(a.Title)==needle;},"title");byTitle||(error&&!error->empty()))return byTitle;
    return std::nullopt;
}
inline std::optional<MapAreas::Area> FindRegion(std::string_view query,std::string_view world={}){
    return ResolveRegion(query,world,nullptr);
}

// One entry point for plugins (CoreTools) and Lua: {Op, Owner, Body}.
inline Json Exchange(const Json& request){
    try{
        const auto op=request.value("Op",std::string{});
        if(op=="Read")return Snapshot();
        if(op=="FindRegion"){
            const auto body=request.contains("Body")?request.at("Body"):Json::object();
            std::string query,world;
            if(body.is_string())query=body.get<std::string>();
            else if(body.is_object()){
                if(body.contains("Query")&&body["Query"].is_string())query=body["Query"].get<std::string>();
                else if(body.contains("Region")&&body["Region"].is_string())query=body["Region"].get<std::string>();
                else if(body.contains("Id")&&body["Id"].is_string())query=body["Id"].get<std::string>();
                if(body.contains("World")&&body["World"].is_string())world=body["World"].get<std::string>();
            }
            if(query.empty())throw std::runtime_error("FindRegion requires a region ID, Owner/Id, tag, or title");
            std::string error;
            const auto found=ResolveRegion(query,world,&error);
            if(!error.empty())throw std::runtime_error(error);
            if(!found)return {{"Accepted",true},{"Found",false}};
            return {{"Accepted",true},{"Found",true},{"Area",MapAreas::ToJson(*found)}};
        }
        if(op=="RegionAt"){
            const auto body=request.contains("Body")?request.at("Body"):Json::object();
            if(!body.is_object())throw std::runtime_error("RegionAt expects {Location:[X,Y], World?} or {X,Y,World?}");
            MapProjection::Point point{};
            if(body.contains("Location")&&body["Location"].is_array()&&body["Location"].size()>=2){
                point={MapAreas::Number(body["Location"][0],"Location"),MapAreas::Number(body["Location"][1],"Location")};
            }else if(body.contains("X")&&body.contains("Y")){
                point={MapAreas::Number(body["X"],"X"),MapAreas::Number(body["Y"],"Y")};
            }else throw std::runtime_error("RegionAt requires Location [X, Y] or numeric X and Y");
            const auto world=body.contains("World")&&body["World"].is_string()?body["World"].get<std::string>():std::string{};
            const auto found=AreaAt(world,point);
            if(!found)return {{"Accepted",true},{"Found",false}};
            return {{"Accepted",true},{"Found",true},{"Area",MapAreas::ToJson(*found)}};
        }
        const auto owner=request.value("Owner",std::string{});
        if(!MapAreas::Owner(owner))throw std::runtime_error("Owner must be the registering mod's name");
        const auto body=request.contains("Body")?request.at("Body"):Json::object();
        if(op=="RegisterArea")return RegisterArea(body,owner);
        if(op=="RegisterMarker"||op=="RegisterMarkers")return RegisterMarkers(body,owner);
        if(op=="RemoveArea"||op=="RemoveMarker"){
            const auto id=body.is_string()?body.get<std::string>():body.value("Id",std::string{});
            if(!MapAreas::Id(id))throw std::runtime_error("Remove needs the Id that was registered");
            return Remove(op=="RemoveArea",owner,id);
        }
        if(op=="Clear")return Clear(owner);
        throw std::runtime_error("Unknown map registry operation '"+op+"'");
    }catch(const std::exception& error){return {{"Accepted",false},{"Error",error.what()}};}
}
}
