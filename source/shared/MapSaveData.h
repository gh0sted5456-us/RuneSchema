#pragma once
#include <cmath>
#include <cstddef>

namespace PS::MapSaveData {
template<class Json> bool ValidWaypoint(const Json& value){
    if(!value.is_array()||value.size()!=3)return false;
    for(const auto& coordinate:value)if(!coordinate.is_number()||!std::isfinite(coordinate.template get<double>()))return false;
    return true;
}
// A waypoint is mutable XYZ state. Only a complete validated older vector may fill a missing/broken one.
template<class Json> std::size_t MergeWaypoint(Json& current,const Json& before){
    if(!current.is_object()||!before.is_object())return 0;
    const auto old=before.find("WaypointLocation");
    const auto now=current.find("WaypointLocation");
    if(old==before.end()||!ValidWaypoint(*old)||(now!=current.end()&&ValidWaypoint(*now)))return 0;
    current["WaypointLocation"]=*old;return 1;
}
}
