#pragma once
#include "MapAreas.h"
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>

// Core-side registry of mod map additions. Mods call it through the plugin core
// actions (MapAreaRegister, MapMarkerRegister, ...) or the per-mod Lua functions.
// Registrations live for the game session; a mod re-registers when it starts.
namespace PS::MapRegistry {
using Json=nlohmann::json;
inline std::mutex Lock;
inline std::map<std::string,MapAreas::Area> Areas;
inline std::map<std::string,MapAreas::Marker> Markers;
inline std::atomic<uint64_t> Revision{1};

inline Json RegisterArea(const Json& body,const std::string& owner){
    auto area=MapAreas::ParseArea(body,owner);
    std::lock_guard lock(Lock);
    const auto key=area.Key();const bool replaced=Areas.contains(key);
    if(!replaced&&Areas.size()>=MapAreas::MaxAreas)throw std::runtime_error("The map already has 64 registered areas");
    Areas[key]=std::move(area);++Revision;
    return {{"Accepted",true},{"Replaced",replaced},{"Revision",Revision.load()}};
}
inline Json RegisterMarkers(const Json& body,const std::string& owner){
    std::vector<MapAreas::Marker> parsed;
    if(body.is_array()){if(body.size()>MapAreas::MaxMarkersPerOwner)throw std::runtime_error("A mod can register at most 1024 map markers");for(const auto& row:body)parsed.push_back(MapAreas::ParseMarker(row,owner));}
    else parsed.push_back(MapAreas::ParseMarker(body,owner));
    std::lock_guard lock(Lock);
    size_t owned=0,added=0;for(const auto& [key,marker]:Markers)if(marker.Owner==owner)++owned;
    for(const auto& marker:parsed)if(!Markers.contains(marker.Key()))++added;
    if(owned+added>MapAreas::MaxMarkersPerOwner)throw std::runtime_error("A mod can register at most 1024 map markers");
    if(Markers.size()+added>MapAreas::MaxMarkers)throw std::runtime_error("The map already has 4096 registered markers");
    for(auto& marker:parsed){const auto key=marker.Key();Markers[key]=std::move(marker);}
    ++Revision;return {{"Accepted",true},{"Markers",parsed.size()},{"Revision",Revision.load()}};
}
inline Json Remove(bool area,const std::string& owner,const std::string& id){
    std::lock_guard lock(Lock);
    const auto erased=area?Areas.erase(owner+"/"+id):Markers.erase(owner+"/"+id);
    if(erased)++Revision;return {{"Accepted",true},{"Removed",erased>0}};
}
inline Json Clear(const std::string& owner){
    std::lock_guard lock(Lock);size_t removed=0;
    for(auto it=Areas.begin();it!=Areas.end();)if(it->second.Owner==owner){it=Areas.erase(it);++removed;}else ++it;
    for(auto it=Markers.begin();it!=Markers.end();)if(it->second.Owner==owner){it=Markers.erase(it);++removed;}else ++it;
    if(removed)++Revision;return {{"Accepted",true},{"Removed",removed}};
}
inline Json Snapshot(){
    std::lock_guard lock(Lock);
    Json areas=Json::array(),markers=Json::array();
    for(const auto& [key,area]:Areas)areas.push_back(MapAreas::ToJson(area));
    for(const auto& [key,marker]:Markers)markers.push_back(MapAreas::ToJson(marker));
    return {{"Revision",Revision.load()},{"Areas",std::move(areas)},{"Markers",std::move(markers)}};
}
// The registered area containing this point in the given world, if any.
inline std::optional<MapAreas::Area> AreaAt(std::string_view world,MapProjection::Point point){
    std::lock_guard lock(Lock);
    for(const auto& [key,area]:Areas)if(MapAreas::SameWorld(area.World,world)&&area.Contains(point))return area;
    return std::nullopt;
}

// One entry point for plugins (CoreTools) and Lua: {Op, Owner, Body}.
inline Json Exchange(const Json& request){
    try{
        const auto op=request.value("Op",std::string{});
        if(op=="Read")return Snapshot();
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
