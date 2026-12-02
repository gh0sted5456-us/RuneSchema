#pragma once
#include "Core/MapProjection.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Map additions a mod registers: an area (a world-space rectangle with an
// optional PNG drawn over it) and markers. The core keeps the registry and
// publishes it with the map snapshot; Helpy draws the areas as atlas tabs,
// widens its overview to include them, and accepts travel targets inside them.
namespace PS::MapAreas {
using Json=nlohmann::json;
using MapProjection::Point;

inline constexpr size_t MaxAreas=64,MaxMarkers=4096,MaxMarkersPerOwner=1024;
inline constexpr double MaxCoordinate=10000000,MinSize=1000,MaxSize=2000000;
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

inline bool ObjectPath(std::string_view path){
    if(path.empty()||path.size()>512||path.front()!='/'||path.find("..")!=path.npos)return false;
    return std::none_of(path.begin(),path.end(),[](unsigned char c){return c<=32||c==127||c=='\\';});
}
inline bool TagName(std::string_view value){
    return !value.empty()&&value.size()<=128&&value.front()!='.'&&value.back()!='.'&&value.find("..")==value.npos&&
        std::all_of(value.begin(),value.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-'||c=='.';});
}

struct RegionBridgeConfig {
    bool HasOverrides=false;
    bool NavMeshEnabled=true;
    std::string NavMeshBoundsMode="playerFollowing";
    double NavMeshGenRadiusCm=9500.0;
    double NavMeshRemRadiusCm=12500.0;
    double NavMeshHysteresisM=45.0;
    bool WeatherEnabled=true;
    std::string WeatherProfile;
    std::string WeatherFallbackTag;
    bool UtilityMagicEnabled=true;
    bool GroundSafetyEnabled=true;
    double GroundSafetyTraceUpCm=500.0;
    double GroundSafetyTraceDownCm=1500.0;
    bool EventOverlapEnabled=true;
    bool AllowBuilding=true;
};

struct MainlandAtlas {
    std::string Texture;
    Point Min,Max;
};

struct MainlandAttachment {
    std::string Level;
    std::array<double,3> Origin{};
    std::optional<MainlandAtlas> Atlas;
};

inline bool OwnedMainlandPackage(std::string_view path,const std::string& owner) {
    const auto root="/Game/Mods/"+owner+"/";
    return path.starts_with(root) && path.size()>root.size() && !path.ends_with('/') &&
        path.find("//")==path.npos && std::all_of(path.begin(),path.end(),[](char c){
            return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='/';
        });
}

inline bool SameWorld(std::string_view registered,std::string_view current);

struct Area {
    std::string Owner,Id,Title,Image,World{DefaultWorld};
    Point Min,Max;
    double MinZ=-90000,MaxZ=90000;
    bool Overview=true;
    // Optional region metadata authored by /regions or runtime registrations.
    std::string Group,RegionTag,WeatherTag,WeatherType,Description,MapTexture,TeleportTargetName,QuestRegion,JournalMapRegion;
    std::optional<int32_t> JournalRegionId;
    std::optional<uint8_t> RegionId;
    int32_t PowerLevel=1;
    bool SpawnNativeRegion=true;
    bool ShowBanner=true;
    bool BannerOnEveryEntry=false;
    double BannerCooldownSeconds=0.0;
    bool EnableFarSystems=true;
    RegionBridgeConfig RegionBridge;
    std::vector<Point> Polygon;
    std::optional<std::array<double,3>> LandingLocation;
    std::optional<MainlandAttachment> Mainland;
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
    if (const auto at=body.find("$MainlandAttachment"); at!=body.end()) {
        if (!at->is_object() || !at->contains("Level") || !at->contains("Origin") || at->size()!=(at->contains("Atlas")?3:2))
            throw std::runtime_error("$MainlandAttachment requires Level and Origin and accepts one optional Atlas");
        if (!SameWorld(DefaultWorld,area.World))
            throw std::runtime_error("Mainland attachments must target the Ashenfall world");
        auto level=Text(*at,"Level",256);
        if (!OwnedMainlandPackage(level,owner))
            throw std::runtime_error("Mainland Level must be a cooked map package inside the region owner's /Game/Mods folder");
        const auto& origin=at->at("Origin");
        if (!origin.is_array() || origin.size()!=3) throw std::runtime_error("Mainland Origin must be [X, Y, Z]");
        area.Mainland=MainlandAttachment{std::move(level),{Number(origin[0],"Origin"),Number(origin[1],"Origin"),Number(origin[2],"Origin")},{}};
        if (const auto atlas=at->find("Atlas"); atlas!=at->end()) {
            if (!atlas->is_object() || atlas->size()!=3) throw std::runtime_error("Mainland Atlas requires Texture, Min and Max");
            auto texture=Text(*atlas,"Texture",256);
            const auto dot=texture.find('.'), slash=texture.rfind('/');
            if (dot==texture.npos || slash==texture.npos || slash>=dot ||
                !OwnedMainlandPackage(std::string_view(texture).substr(0,dot),owner) ||
                texture.substr(dot+1)!=texture.substr(slash+1,dot-slash-1))
                throw std::runtime_error("Mainland atlas Texture must be a cooked object inside the region owner's /Game/Mods folder");
            const auto min=Pair(*atlas,"Min"),max=Pair(*atlas,"Max");
            if (max.X-min.X<MinSize || max.Y-min.Y<MinSize || max.X-min.X>MaxSize || max.Y-min.Y>MaxSize)
                throw std::runtime_error("Mainland atlas bounds must span 1000 to 2,000,000 cm on each axis");
            area.Mainland->Atlas=MainlandAtlas{std::move(texture),min,max};
        }
    }
    const auto a=Pair(body,"Min"),b=Pair(body,"Max");
    area.Min={std::min(a.X,b.X),std::min(a.Y,b.Y)};area.Max={std::max(a.X,b.X),std::max(a.Y,b.Y)};
    const double width=area.Max.X-area.Min.X,height=area.Max.Y-area.Min.Y;
    if(width<MinSize||height<MinSize)throw std::runtime_error("Map area is smaller than 1000 x 1000 world units");
    if(width>MaxSize||height>MaxSize)throw std::runtime_error("Map area is larger than 2,000,000 world units across");
    if(body.contains("MinZ"))area.MinZ=Number(body["MinZ"],"MinZ");
    if(body.contains("MaxZ"))area.MaxZ=Number(body["MaxZ"],"MaxZ");
    if(!(area.MinZ<area.MaxZ))throw std::runtime_error("Map area MinZ must be below MaxZ");
    if(body.contains("Overview")){if(!body["Overview"].is_boolean())throw std::runtime_error("Overview must be true or false");area.Overview=body["Overview"].get<bool>();}
    area.Group=Text(body,"Group",64);
    area.RegionTag=Text(body,"RegionTag",128);
    if(!area.RegionTag.empty()&&!TagName(area.RegionTag))throw std::runtime_error("RegionTag must be a GameplayTag path such as Location.Region.MyRegion");
    area.WeatherTag=Text(body,"WeatherTag",128);
    if(!area.WeatherTag.empty()&&!TagName(area.WeatherTag))throw std::runtime_error("WeatherTag must be a GameplayTag path such as Location.Region.Brynmoor.Swamp");
    area.WeatherType=Text(body,"WeatherType",64);
    if(!area.WeatherType.empty()&&!Id(area.WeatherType))throw std::runtime_error("WeatherType must be a valid EWeatherType name such as Rain_Heavy");
    area.Description=Text(body,"Description",512);
    area.MapTexture=Text(body,"MapTexture",512);
    if(!area.MapTexture.empty()&&!ObjectPath(area.MapTexture))throw std::runtime_error("MapTexture must be a cooked object path such as /MyMod/UI/T_MyMap.T_MyMap");
    area.TeleportTargetName=Text(body,"TeleportTargetName",128);
    area.QuestRegion=Text(body,"QuestRegion",64);
    if(!area.QuestRegion.empty()&&!Id(area.QuestRegion))throw std::runtime_error("QuestRegion must be a valid EQuestRegion name");
    area.JournalMapRegion=Text(body,"JournalMapRegion",512);
    if(!area.JournalMapRegion.empty()&&!ObjectPath(area.JournalMapRegion))throw std::runtime_error("JournalMapRegion must be a cooked object path such as /MyMod/Map/DA_MyRegion.DA_MyRegion");
    if(body.contains("JournalRegionId")&&!body["JournalRegionId"].is_null()){
        if(!body["JournalRegionId"].is_number_integer())throw std::runtime_error("JournalRegionId must be an integer");
        const auto raw=body["JournalRegionId"].get<int64_t>();
        if(raw<0||raw>std::numeric_limits<int32_t>::max())throw std::runtime_error("JournalRegionId must be a non-negative 32-bit integer");
        area.JournalRegionId=static_cast<int32_t>(raw);
    }
    if(body.contains("RegionId")&&!body["RegionId"].is_null()){
        if(!body["RegionId"].is_number_integer())throw std::runtime_error("RegionId must be an integer 0..255");
        const auto raw=body["RegionId"].get<int64_t>();
        if(raw<0||raw>255)throw std::runtime_error("RegionId must be between 0 and 255");
        area.RegionId=static_cast<uint8_t>(raw);
    }
    if(body.contains("PowerLevel")&&!body["PowerLevel"].is_null()){
        if(!body["PowerLevel"].is_number_integer())throw std::runtime_error("PowerLevel must be an integer");
        const auto raw=body["PowerLevel"].get<int64_t>();
        if(raw<0||raw>999)throw std::runtime_error("PowerLevel must be between 0 and 999");
        area.PowerLevel=static_cast<int32_t>(raw);
    }
    if(body.contains("SpawnNativeRegion")&&!body["SpawnNativeRegion"].is_null()){
        if(!body["SpawnNativeRegion"].is_boolean())throw std::runtime_error("SpawnNativeRegion must be true or false");
        area.SpawnNativeRegion=body["SpawnNativeRegion"].get<bool>();
    }
    if(body.contains("ShowBanner")&&!body["ShowBanner"].is_null()){
        if(!body["ShowBanner"].is_boolean())throw std::runtime_error("ShowBanner must be true or false");
        area.ShowBanner=body["ShowBanner"].get<bool>();
    }
    if(body.contains("BannerOnEveryEntry")&&!body["BannerOnEveryEntry"].is_null()){
        if(!body["BannerOnEveryEntry"].is_boolean())throw std::runtime_error("BannerOnEveryEntry must be true or false");
        area.BannerOnEveryEntry=body["BannerOnEveryEntry"].get<bool>();
    }
    if(body.contains("BannerCooldownSeconds")&&!body["BannerCooldownSeconds"].is_null()){
        if(!body["BannerCooldownSeconds"].is_number())throw std::runtime_error("BannerCooldownSeconds must be a number");
        const auto cooldown=body["BannerCooldownSeconds"].get<double>();
        if(!std::isfinite(cooldown)||cooldown<0.0||cooldown>86400.0)throw std::runtime_error("BannerCooldownSeconds must be between 0 and 86400");
        area.BannerCooldownSeconds=cooldown;
    }
    if(body.contains("EnableFarSystems")&&!body["EnableFarSystems"].is_null()){
        if(!body["EnableFarSystems"].is_boolean())throw std::runtime_error("EnableFarSystems must be true or false");
        area.EnableFarSystems=body["EnableFarSystems"].get<bool>();
    }
    if(body.contains("RegionBridge")&&!body["RegionBridge"].is_null()){
        const auto& rb=body["RegionBridge"];
        if(!rb.is_object())throw std::runtime_error("RegionBridge must be an object");
        auto& cfg=area.RegionBridge;
        cfg.HasOverrides=true;
        const auto requireBool=[](const Json& obj,const char* key,bool& dst){
            if(!obj.contains(key)||obj[key].is_null())return;
            if(!obj[key].is_boolean())throw std::runtime_error(std::string("RegionBridge.")+key+" must be true or false");
            dst=obj[key].get<bool>();
        };
        const auto requireRange=[](const Json& obj,const char* key,double lo,double hi,double& dst){
            if(!obj.contains(key)||obj[key].is_null())return;
            if(!obj[key].is_number())throw std::runtime_error(std::string("RegionBridge.")+key+" must be a number");
            const double v=obj[key].get<double>();
            if(!std::isfinite(v)||v<lo||v>hi)throw std::runtime_error(std::string("RegionBridge.")+key+" is out of range");
            dst=v;
        };
        for(const auto& [k,_]:rb.items()){
            if(k.starts_with('$'))continue;
            if(k!="NavMesh"&&k!="Weather"&&k!="UtilityMagic"&&k!="GroundSafety"&&k!="EventOverlap"&&k!="AllowBuilding")
                throw std::runtime_error("RegionBridge has unknown field '"+k+"'");
        }
        if(rb.contains("NavMesh")&&!rb["NavMesh"].is_null()){
            const auto& nm=rb["NavMesh"];
            if(!nm.is_object())throw std::runtime_error("RegionBridge.NavMesh must be an object");
            for(const auto& [k,_]:nm.items()){
                if(k.starts_with('$'))continue;
                if(k!="Enabled"&&k!="BoundsMode"&&k!="GenRadiusCm"&&k!="RemRadiusCm"&&k!="HysteresisM")
                    throw std::runtime_error("RegionBridge.NavMesh has unknown field '"+k+"'");
            }
            requireBool(nm,"Enabled",cfg.NavMeshEnabled);
            if(nm.contains("BoundsMode")&&!nm["BoundsMode"].is_null()){
                if(!nm["BoundsMode"].is_string())throw std::runtime_error("RegionBridge.NavMesh.BoundsMode must be text");
                const auto mode=nm["BoundsMode"].get<std::string>();
                if(mode!="playerFollowing"&&mode!="regionBounds")
                    throw std::runtime_error("RegionBridge.NavMesh.BoundsMode must be playerFollowing or regionBounds");
                cfg.NavMeshBoundsMode=mode;
            }
            requireRange(nm,"GenRadiusCm",1000.0,100000.0,cfg.NavMeshGenRadiusCm);
            requireRange(nm,"RemRadiusCm",1000.0,150000.0,cfg.NavMeshRemRadiusCm);
            if(cfg.NavMeshRemRadiusCm<cfg.NavMeshGenRadiusCm)cfg.NavMeshRemRadiusCm=cfg.NavMeshGenRadiusCm;
            requireRange(nm,"HysteresisM",5.0,500.0,cfg.NavMeshHysteresisM);
        }
        if(rb.contains("Weather")&&!rb["Weather"].is_null()){
            const auto& w=rb["Weather"];
            if(!w.is_object())throw std::runtime_error("RegionBridge.Weather must be an object");
            for(const auto& [k,_]:w.items()){
                if(k.starts_with('$'))continue;
                if(k!="Enabled"&&k!="Profile"&&k!="FallbackWeatherTag")
                    throw std::runtime_error("RegionBridge.Weather has unknown field '"+k+"'");
            }
            requireBool(w,"Enabled",cfg.WeatherEnabled);
            if(w.contains("Profile")&&!w["Profile"].is_null()){
                if(!w["Profile"].is_string())throw std::runtime_error("RegionBridge.Weather.Profile must be text");
                const auto prof=w["Profile"].get<std::string>();
                if(prof!="dynamic"&&prof!="clear"&&prof!="overcast"&&prof!="rain"&&prof!="storm"&&prof!="snow")
                    throw std::runtime_error("RegionBridge.Weather.Profile must be dynamic, clear, overcast, rain, storm, or snow");
                cfg.WeatherProfile=prof;
            }
            cfg.WeatherFallbackTag=Text(w,"FallbackWeatherTag",128);
            if(!cfg.WeatherFallbackTag.empty()&&!TagName(cfg.WeatherFallbackTag))
                throw std::runtime_error("RegionBridge.Weather.FallbackWeatherTag must be a GameplayTag path");
        }
        if(rb.contains("UtilityMagic")&&!rb["UtilityMagic"].is_null()){
            const auto& um=rb["UtilityMagic"];
            if(!um.is_object())throw std::runtime_error("RegionBridge.UtilityMagic must be an object");
            for(const auto& [k,_]:um.items()){
                if(!k.starts_with('$')&&k!="Enabled")throw std::runtime_error("RegionBridge.UtilityMagic has unknown field '"+k+"'");
            }
            requireBool(um,"Enabled",cfg.UtilityMagicEnabled);
        }
        if(rb.contains("GroundSafety")&&!rb["GroundSafety"].is_null()){
            const auto& gs=rb["GroundSafety"];
            if(!gs.is_object())throw std::runtime_error("RegionBridge.GroundSafety must be an object");
            for(const auto& [k,_]:gs.items()){
                if(!k.starts_with('$')&&k!="Enabled"&&k!="TraceUpCm"&&k!="TraceDownCm")
                    throw std::runtime_error("RegionBridge.GroundSafety has unknown field '"+k+"'");
            }
            requireBool(gs,"Enabled",cfg.GroundSafetyEnabled);
            requireRange(gs,"TraceUpCm",50.0,50000.0,cfg.GroundSafetyTraceUpCm);
            requireRange(gs,"TraceDownCm",100.0,100000.0,cfg.GroundSafetyTraceDownCm);
        }
        if(rb.contains("EventOverlap")&&!rb["EventOverlap"].is_null()){
            const auto& eo=rb["EventOverlap"];
            if(!eo.is_object())throw std::runtime_error("RegionBridge.EventOverlap must be an object");
            for(const auto& [k,_]:eo.items()){
                if(!k.starts_with('$')&&k!="Enabled")throw std::runtime_error("RegionBridge.EventOverlap has unknown field '"+k+"'");
            }
            requireBool(eo,"Enabled",cfg.EventOverlapEnabled);
        }
        requireBool(rb,"AllowBuilding",cfg.AllowBuilding);
    }
    if(body.contains("Polygon")&&!body["Polygon"].is_null()){
        const auto& poly=body["Polygon"];
        if(!poly.is_array()||poly.size()<3||poly.size()>256)throw std::runtime_error("Polygon must be an array of 3..256 [X, Y] points");
        area.Polygon.reserve(poly.size());
        for(const auto& pt:poly){
            if(!pt.is_array()||(pt.size()!=2&&pt.size()!=3))throw std::runtime_error("Polygon points must be [X, Y] or [X, Y, Z]");
            area.Polygon.push_back({Number(pt[0],"Polygon"),Number(pt[1],"Polygon")});
        }
    }
    if(body.contains("LandingLocation")&&!body["LandingLocation"].is_null()){
        const auto& landing=body["LandingLocation"];
        if(!landing.is_array()||landing.size()!=3)throw std::runtime_error("LandingLocation must be [X, Y, Z]");
        const double x=Number(landing[0],"LandingLocation"),y=Number(landing[1],"LandingLocation"),z=Number(landing[2],"LandingLocation");
        if(!area.Contains({x,y}))throw std::runtime_error("LandingLocation [X, Y] must lie inside the region Min/Max bounds");
        if(z<area.MinZ||z>area.MaxZ)throw std::runtime_error("LandingLocation Z must lie between MinZ and MaxZ");
        area.LandingLocation=std::array<double,3>{x,y,z};
    }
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
    Json out={{"Owner",area.Owner},{"Id",area.Id},{"Title",area.Title},{"Image",area.Image},{"World",area.World},
        {"Min",{area.Min.X,area.Min.Y}},{"Max",{area.Max.X,area.Max.Y}},{"MinZ",area.MinZ},{"MaxZ",area.MaxZ},{"Overview",area.Overview}};
    if(!area.Group.empty())out["Group"]=area.Group;
    if(!area.RegionTag.empty())out["RegionTag"]=area.RegionTag;
    if(!area.WeatherTag.empty())out["WeatherTag"]=area.WeatherTag;
    if(!area.WeatherType.empty())out["WeatherType"]=area.WeatherType;
    if(!area.Description.empty())out["Description"]=area.Description;
    if(!area.MapTexture.empty())out["MapTexture"]=area.MapTexture;
    if(area.Mainland){
        auto& config=out["$MainlandAttachment"];
        config={{"Level",area.Mainland->Level},{"Origin",area.Mainland->Origin}};
        if(const auto& atlas=area.Mainland->Atlas)
            config["Atlas"]={{"Texture",atlas->Texture},{"Min",{atlas->Min.X,atlas->Min.Y}},{"Max",{atlas->Max.X,atlas->Max.Y}}};
    }
    if(!area.TeleportTargetName.empty())out["TeleportTargetName"]=area.TeleportTargetName;
    if(!area.QuestRegion.empty())out["QuestRegion"]=area.QuestRegion;
    if(!area.JournalMapRegion.empty())out["JournalMapRegion"]=area.JournalMapRegion;
    if(area.JournalRegionId)out["JournalRegionId"]=*area.JournalRegionId;
    if(area.RegionId)out["RegionId"]=*area.RegionId;
    if(area.PowerLevel!=1)out["PowerLevel"]=area.PowerLevel;
    if(!area.SpawnNativeRegion)out["SpawnNativeRegion"]=false;
    if(!area.ShowBanner)out["ShowBanner"]=false;
    if(area.BannerOnEveryEntry)out["BannerOnEveryEntry"]=true;
    if(area.BannerCooldownSeconds>0.0)out["BannerCooldownSeconds"]=area.BannerCooldownSeconds;
    if(!area.EnableFarSystems)out["EnableFarSystems"]=false;
    if(area.RegionBridge.HasOverrides){
        const auto& c=area.RegionBridge;
        Json weather={{"Enabled",c.WeatherEnabled}};
        if(!c.WeatherProfile.empty())weather["Profile"]=c.WeatherProfile;
        if(!c.WeatherFallbackTag.empty())weather["FallbackWeatherTag"]=c.WeatherFallbackTag;
        out["RegionBridge"]={
            {"NavMesh",{{"Enabled",c.NavMeshEnabled},{"BoundsMode",c.NavMeshBoundsMode},{"GenRadiusCm",c.NavMeshGenRadiusCm},{"RemRadiusCm",c.NavMeshRemRadiusCm},{"HysteresisM",c.NavMeshHysteresisM}}},
            {"Weather",std::move(weather)},
            {"UtilityMagic",{{"Enabled",c.UtilityMagicEnabled}}},
            {"GroundSafety",{{"Enabled",c.GroundSafetyEnabled},{"TraceUpCm",c.GroundSafetyTraceUpCm},{"TraceDownCm",c.GroundSafetyTraceDownCm}}},
            {"EventOverlap",{{"Enabled",c.EventOverlapEnabled}}},
            {"AllowBuilding",c.AllowBuilding}
        };
    }
    if(!area.Polygon.empty()){
        Json poly=Json::array();
        for(const auto& pt:area.Polygon)poly.push_back(Json::array({pt.X,pt.Y}));
        out["Polygon"]=std::move(poly);
    }
    if(area.LandingLocation)out["LandingLocation"]=Json::array({(*area.LandingLocation)[0],(*area.LandingLocation)[1],(*area.LandingLocation)[2]});
    return out;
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
