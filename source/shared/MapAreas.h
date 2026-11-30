#pragma once
#include "Core/MapProjection.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

// Map additions a mod registers: an area (a world-space rectangle with an
// optional PNG drawn over it) and markers. The core keeps the registry and
// publishes it with the map snapshot; Helpy draws the areas as atlas tabs,
// widens its overview to include them, and accepts travel targets inside them.
namespace PS::MapAreas {
using Json=nlohmann::json;
using MapProjection::Point;

inline constexpr size_t MaxAreas=64,MaxMarkers=4096,MaxMarkersPerOwner=1024;
inline constexpr double MaxCoordinate=5000000,MinSize=1000,MaxSize=2000000;
inline constexpr std::string_view DefaultWorld="/Game/Maps/World/L_World.L_World";

inline bool Id(std::string_view value){
    return !value.empty()&&value.size()<=64&&std::all_of(value.begin(),value.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-'||c=='.';});
}
// Mod and plugin names: letters, digits, space, underscore, hyphen and dot.
inline bool Owner(std::string_view value){
    return !value.empty()&&value.size()<=128&&value.front()!=' '&&value.back()!=' '&&value.back()!='.'&&value.find("..")==value.npos&&
        std::all_of(value.begin(),value.end(),[](unsigned char c){return std::isalnum(c)||c==' '||c=='_'||c=='-'||c=='.';});
}
inline std::string Text(const Json& body,const char* key,size_t limit,const std::string& fallback={}){
    const auto it=body.find(key);if(it==body.end()||it->is_null())return fallback;
    if(!it->is_string())throw std::runtime_error(std::string(key)+" must be text");
    auto value=it->get<std::string>();
    if(value.size()>limit)throw std::runtime_error(std::string(key)+" is longer than "+std::to_string(limit)+" characters");
    if(std::any_of(value.begin(),value.end(),[](unsigned char c){return c<32||c==127;}))throw std::runtime_error(std::string(key)+" contains control characters");
    return value;
}
inline double Number(const Json& value,const char* what){
    if(!value.is_number())throw std::runtime_error(std::string(what)+" must be a number");
    const auto number=value.get<double>();
    if(!std::isfinite(number)||std::abs(number)>MaxCoordinate)throw std::runtime_error(std::string(what)+" is outside the supported world range");
    return number;
}
inline Point Pair(const Json& body,const char* key){
    const auto it=body.find(key);
    if(it==body.end()||!it->is_array()||it->size()!=2)throw std::runtime_error(std::string(key)+" must be [X, Y]");
    return {Number((*it)[0],key),Number((*it)[1],key)};
}
// A PNG path relative to the UE4SS Mods folder, for example
// "MyIslands/map/island.png" or "RuneSchema/mods/MyIslands/map/island.png".
inline bool ImagePath(std::string_view path){
    if(path.empty()||path.size()>260||path.front()=='/'||path.front()=='\\'||path.find(':')!=path.npos)return false;
    size_t start=0;
    while(start<=path.size()){
        const auto end=path.find_first_of("/\\",start);const auto part=path.substr(start,end==path.npos?path.npos:end-start);
        if(part.empty()||part=="."||part==".."||part.back()==' '||part.back()=='.')return false;
        if(end==path.npos)break;start=end+1;
    }
    if(path.size()<5)return false;
    std::string extension(path.substr(path.size()-4));
    std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return extension==".png";
}

struct Area {
    std::string Owner,Id,Title,Image,World{DefaultWorld};
    Point Min,Max;
    double MinZ=-90000,MaxZ=90000;
    bool Overview=true;
    bool Contains(Point p)const{return p.X>=Min.X&&p.X<=Max.X&&p.Y>=Min.Y&&p.Y<=Max.Y;}
    MapProjection::Projection Project()const{
        return {{(Min.X+Max.X)/2,(Min.Y+Max.Y)/2},{1,0},{0,-1},(Max.X-Min.X)/2,(Max.Y-Min.Y)/2,MinZ,MaxZ};
    }
    std::string Key()const{return Owner+"/"+Id;}
};

struct Marker {
    std::string Owner,Id,Label,Kind,World{DefaultWorld};
    Point At;
    double Z=std::numeric_limits<double>::quiet_NaN();
    std::string Key()const{return Owner+"/"+Id;}
};

inline std::string WorldOf(const Json& body){
    auto world=Text(body,"World",256,std::string(DefaultWorld));
    if(world.empty()||world.front()!='/')throw std::runtime_error("World must be an object path such as "+std::string(DefaultWorld));
    return world;
}

inline Area ParseArea(const Json& body,const std::string& owner){
    if(!body.is_object())throw std::runtime_error("A map area must be an object");
    if(!Owner(owner))throw std::runtime_error("Map area owner '"+owner+"' is not a valid mod name");
    Area area;area.Owner=owner;
    area.Id=Text(body,"Id",64);if(!Id(area.Id))throw std::runtime_error("Map area Id must be 1-64 letters, digits, '_', '-' or '.'");
    area.Title=Text(body,"Title",64,area.Id);if(area.Title.empty())area.Title=area.Id;
    area.Image=Text(body,"Image",260);
    if(!area.Image.empty()&&!ImagePath(area.Image))throw std::runtime_error("Map area Image must be a .png path inside the Mods folder, such as MyMod/map/area.png");
    area.World=WorldOf(body);
    const auto a=Pair(body,"Min"),b=Pair(body,"Max");
    area.Min={std::min(a.X,b.X),std::min(a.Y,b.Y)};area.Max={std::max(a.X,b.X),std::max(a.Y,b.Y)};
    const double width=area.Max.X-area.Min.X,height=area.Max.Y-area.Min.Y;
    if(width<MinSize||height<MinSize)throw std::runtime_error("Map area is smaller than 1000 x 1000 world units");
    if(width>MaxSize||height>MaxSize)throw std::runtime_error("Map area is larger than 2,000,000 world units across");
    if(body.contains("MinZ"))area.MinZ=Number(body["MinZ"],"MinZ");
    if(body.contains("MaxZ"))area.MaxZ=Number(body["MaxZ"],"MaxZ");
    if(!(area.MinZ<area.MaxZ))throw std::runtime_error("Map area MinZ must be below MaxZ");
    if(body.contains("Overview")){if(!body["Overview"].is_boolean())throw std::runtime_error("Overview must be true or false");area.Overview=body["Overview"].get<bool>();}
    return area;
}

inline Marker ParseMarker(const Json& body,const std::string& owner){
    if(!body.is_object())throw std::runtime_error("A map marker must be an object");
    if(!Owner(owner))throw std::runtime_error("Map marker owner '"+owner+"' is not a valid mod name");
    Marker marker;marker.Owner=owner;
    marker.Id=Text(body,"Id",64);if(!Id(marker.Id))throw std::runtime_error("Map marker Id must be 1-64 letters, digits, '_', '-' or '.'");
    marker.Label=Text(body,"Label",96,marker.Id);if(marker.Label.empty())marker.Label=marker.Id;
    marker.Kind=Text(body,"Kind",32);
    marker.World=WorldOf(body);
    const auto location=body.find("Location");
    if(location==body.end()||!location->is_array()||(location->size()!=2&&location->size()!=3))throw std::runtime_error("Map marker Location must be [X, Y] or [X, Y, Z]");
    marker.At={Number((*location)[0],"Location"),Number((*location)[1],"Location")};
    if(location->size()==3)marker.Z=Number((*location)[2],"Location");
    return marker;
}

inline Json ToJson(const Area& area){
    return {{"Owner",area.Owner},{"Id",area.Id},{"Title",area.Title},{"Image",area.Image},{"World",area.World},
        {"Min",{area.Min.X,area.Min.Y}},{"Max",{area.Max.X,area.Max.Y}},{"MinZ",area.MinZ},{"MaxZ",area.MaxZ},{"Overview",area.Overview}};
}
inline Json ToJson(const Marker& marker){
    Json location={marker.At.X,marker.At.Y};if(std::isfinite(marker.Z))location.push_back(marker.Z);
    return {{"Owner",marker.Owner},{"Id",marker.Id},{"Label",marker.Label},{"Kind",marker.Kind},{"World",marker.World},{"Location",location}};
}
// Rows published by the core carry their Owner; reading one back revalidates it.
inline Area AreaFrom(const Json& row){return ParseArea(row,row.is_object()?row.value("Owner",std::string{}):std::string{});}
inline Marker MarkerFrom(const Json& row){return ParseMarker(row,row.is_object()?row.value("Owner",std::string{}):std::string{});}
inline bool SameWorld(std::string_view registered,std::string_view current){
    // Snapshots name the world as "/Game/Maps/World/L_World" or "...L_World.L_World".
    const auto trim=[](std::string_view v){const auto dot=v.rfind('.');const auto slash=v.rfind('/');return dot!=v.npos&&(slash==v.npos||dot>slash)?v.substr(0,dot):v;};
    return current.empty()||trim(registered)==trim(current);
}
}
