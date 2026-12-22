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

inline constexpr size_t MaxAreas=256,MaxMarkers=4096,MaxMarkersPerOwner=1024;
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
    std::string WeatherProfileAsset;
    std::string WeatherAlternativeProfileAsset;
    double WeatherAlternativeChance=0.0;
    int32_t WeatherAlternativeMinDay=0;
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

struct MapLayer {
    std::string Texture;
    Point Min,Max;
    int32_t Order=0;
};

struct MainlandLevelEntry {
    std::string Level;
    std::array<double,3> Origin{};
    std::array<double,3> Rotation{};
    std::string Instance;
};

struct MainlandInstancePoint {
    int32_t Index=0;
    std::array<double,3> At{};
};

struct MainlandInstanceEdit {
    std::string Path;
    std::string Type="FoliageInstancedStaticMeshComponent";
    std::string Mesh;
    int32_t Count=0;
    std::vector<MainlandInstancePoint> Points;
};

struct MainlandGroundEdit {
    std::string Path;
    std::string Collision;
    std::string Type="LandscapeHeightfieldCollisionComponent";
    std::array<double,3> At{};
    std::string Tag;
    std::string Mesh;
};

struct MainlandRemovalEdit {
    std::string Path;
    std::string Mesh;
    std::array<double,3> At{};
};

struct MainlandBoundaryOpening {
    std::string ActorMatch;
    Point At{};
    double HalfWidthCm=510.0;
    std::string WaitForLevel;
};

struct RegionPatrol {
    std::string Tag;
    std::string Class;
    std::string Speed="walk";
    std::string Mode="loop";
    double Delay=0.0;
    std::string Respawn="timer";
    double Seconds=30.0;
    double Aggro=1500.0;
    std::vector<double> Waits;
};

struct MainlandAttachment {
    std::string Level;
    std::array<double,3> Origin{};
    std::optional<MainlandAtlas> Atlas;
    std::optional<MapLayer> Layer;
    std::vector<MainlandLevelEntry> Levels;
    std::vector<MainlandInstanceEdit> Instances;
    std::vector<MainlandGroundEdit> Ground;
    std::vector<MainlandRemovalEdit> Removals;
    std::vector<MainlandBoundaryOpening> BoundaryOpenings;
};

inline std::string NormalizeMainlandLevelPackage(std::string level) {
    const auto dot=level.rfind('.'),slash=level.rfind('/');
    if(dot!=std::string::npos && slash!=std::string::npos && slash<dot &&
       level.substr(dot+1)==level.substr(slash+1,dot-slash-1)){
        level.erase(dot);
    }
    return level;
}

inline bool OwnedMainlandPackage(std::string_view path,const std::string& owner) {
    const auto root="/Game/Mods/"+owner+"/";
    return path.starts_with(root) && path.size()>root.size() && !path.ends_with('/') &&
        path.find("//")==path.npos && std::all_of(path.begin(),path.end(),[](char c){
            return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='/';
        });
}

inline bool OwnedCookedObject(std::string_view objectPath,const std::string& owner) {
    const auto dot=objectPath.find('.'),slash=objectPath.rfind('/');
    return dot!=objectPath.npos && slash!=objectPath.npos && slash<dot &&
        OwnedMainlandPackage(objectPath.substr(0,dot),owner) &&
        objectPath.substr(dot+1)==objectPath.substr(slash+1,dot-slash-1);
}

inline MapLayer ParseMapLayer(const Json& layer,const std::string& owner,Point defaultMin,Point defaultMax) {
    if(!layer.is_object())throw std::runtime_error("MapLayer must be an object");
    for(const auto& [k,_]:layer.items()){
        if(k.starts_with('$'))continue;
        if(k!="Texture"&&k!="Min"&&k!="Max"&&k!="Order")
            throw std::runtime_error("MapLayer has unknown field '"+k+"'");
    }
    auto texture=Text(layer,"Texture",256);
    if(!OwnedCookedObject(texture,owner))
        throw std::runtime_error("MapLayer Texture must be a cooked Texture2D object inside the region owner's /Game/Mods folder");
    const bool hasMin=layer.contains("Min")&&!layer["Min"].is_null();
    const bool hasMax=layer.contains("Max")&&!layer["Max"].is_null();
    if(hasMin!=hasMax)
        throw std::runtime_error("MapLayer Min and Max must be provided together or omitted to use the region bounds");
    const Point min=hasMin?Pair(layer,"Min"):defaultMin;
    const Point max=hasMax?Pair(layer,"Max"):defaultMax;
    const double spanX=max.X-min.X,spanY=max.Y-min.Y;
    if(!std::isfinite(spanX)||!std::isfinite(spanY)||spanX<MinSize||spanY<MinSize||spanX>MaxSize||spanY>MaxSize)
        throw std::runtime_error("MapLayer bounds must have finite positive extents spanning 1000 to 2,000,000 cm on each axis");
    int32_t order=0;
    if(layer.contains("Order")&&!layer["Order"].is_null()){
        if(!layer["Order"].is_number_integer())throw std::runtime_error("MapLayer Order must be an integer");
        const auto raw=layer["Order"].get<int64_t>();
        if(raw<-1000||raw>1000)throw std::runtime_error("MapLayer Order must be between -1000 and 1000");
        order=static_cast<int32_t>(raw);
    }
    return MapLayer{std::move(texture),min,max,order};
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
    bool NativePak=false;
    bool SpawnNativeRegion=true;
    bool ShowBanner=true;
    bool BannerOnEveryEntry=false;
    double BannerCooldownSeconds=0.0;
    bool EnableFarSystems=true;
    RegionBridgeConfig RegionBridge;
    std::vector<Point> Polygon;
    std::optional<std::array<double,3>> LandingLocation;
    std::optional<MainlandAttachment> Mainland;
    std::optional<MapLayer> Layer;
    std::vector<RegionPatrol> Patrols;
    const MapLayer* ActiveLayer()const noexcept{
        if(Layer)return &*Layer;
        if(Mainland&&Mainland->Layer)return &*Mainland->Layer;
        return nullptr;
    }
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
    if (const auto at=body.find("$MainlandAttachment"); at!=body.end()) {
        if (!at->is_object())
            throw std::runtime_error("$MainlandAttachment must be an object");
        const bool hasPrimaryLevel=at->contains("Level") && !(*at)["Level"].is_null();
        const bool hasLevels=at->contains("Levels") && (*at)["Levels"].is_array() && !(*at)["Levels"].empty();
        if (!hasPrimaryLevel && !hasLevels)
            throw std::runtime_error("$MainlandAttachment requires Level+Origin or a non-empty Levels array");
        if (hasPrimaryLevel && (!at->contains("Origin") || (*at)["Origin"].is_null()))
            throw std::runtime_error("$MainlandAttachment requires Origin when Level is set");
        for (const auto& [k,_] : at->items()) {
            if (k.starts_with('$')) continue;
            if (k!="Level" && k!="Origin" && k!="Atlas" && k!="Layer" &&
                k!="Levels" && k!="Instances" && k!="Ground" && k!="Removals" && k!="BoundaryOpenings")
                throw std::runtime_error("$MainlandAttachment has unknown field '"+k+"'");
        }
        if (at->contains("Atlas") && at->contains("Layer"))
            throw std::runtime_error("$MainlandAttachment cannot combine full-atlas replacement (Atlas) with a stackable landmass layer (Layer)");
        if (!SameWorld(DefaultWorld,area.World))
            throw std::runtime_error("Mainland attachments must target the Ashenfall world");

        const auto parseVec3=[](const Json& arr,const char* what)->std::array<double,3>{
            if(!arr.is_array()||arr.size()!=3)throw std::runtime_error(std::string(what)+" must be [X, Y, Z]");
            return {Number(arr[0],what),Number(arr[1],what),Number(arr[2],what)};
        };

        MainlandAttachment attachment;
        if (hasPrimaryLevel) {
            auto level=NormalizeMainlandLevelPackage(Text(*at,"Level",256));
            if (!OwnedMainlandPackage(level,owner))
                throw std::runtime_error("Mainland Level must be a cooked map package inside the region owner's /Game/Mods folder");
            attachment.Level=std::move(level);
            attachment.Origin=parseVec3(at->at("Origin"),"Origin");
        }
        if (const auto levelsIt=at->find("Levels"); levelsIt!=at->end() && !levelsIt->is_null()) {
            if (!levelsIt->is_array() || levelsIt->size()>32)
                throw std::runtime_error("Mainland Levels must be an array of at most 32 level entries");
            for (const auto& row : *levelsIt) {
                if (!row.is_object()) throw std::runtime_error("Mainland Levels entries must be objects");
                for (const auto& [k,_] : row.items()) {
                    if (k.starts_with('$')) continue;
                    if (k!="Level" && k!="Origin" && k!="Rotation" && k!="Instance")
                        throw std::runtime_error("Mainland Levels entry has unknown field '"+k+"'");
                }
                MainlandLevelEntry le;
                le.Level=NormalizeMainlandLevelPackage(Text(row,"Level",256));
                if (!OwnedMainlandPackage(le.Level,owner))
                    throw std::runtime_error("Mainland Levels Level must be a cooked map package inside the region owner's /Game/Mods folder");
                if (row.contains("Origin") && !row["Origin"].is_null()) le.Origin=parseVec3(row["Origin"],"Levels.Origin");
                if (row.contains("Rotation") && !row["Rotation"].is_null()) le.Rotation=parseVec3(row["Rotation"],"Levels.Rotation");
                le.Instance=Text(row,"Instance",128);
                attachment.Levels.push_back(std::move(le));
            }
            if (attachment.Level.empty() && !attachment.Levels.empty()) {
                attachment.Level=attachment.Levels.front().Level;
                attachment.Origin=attachment.Levels.front().Origin;
            }
        }
        if (const auto instIt=at->find("Instances"); instIt!=at->end() && !instIt->is_null()) {
            if (!instIt->is_array() || instIt->size()>512)
                throw std::runtime_error("Mainland Instances must be an array of at most 512 entries");
            for (const auto& row : *instIt) {
                if (!row.is_object()) throw std::runtime_error("Mainland Instances entries must be objects");
                MainlandInstanceEdit ie;
                ie.Path=Text(row,"Path",512);
                ie.Type=Text(row,"Type",128,"FoliageInstancedStaticMeshComponent");
                ie.Mesh=Text(row,"Mesh",512);
                if (!ObjectPath(ie.Path) || !ObjectPath(ie.Mesh))
                    throw std::runtime_error("Mainland Instances Path and Mesh must be object paths");
                if (!row.contains("Count") || !row["Count"].is_number_integer())
                    throw std::runtime_error("Mainland Instances Count must be an integer");
                ie.Count=static_cast<int32_t>(std::clamp<int64_t>(row["Count"].get<int64_t>(),0,1000000));
                if (row.contains("Points") && row["Points"].is_array()) {
                    if (row["Points"].size()>4096) throw std::runtime_error("Mainland Instances Points exceeds 4096");
                    for (const auto& pt : row["Points"]) {
                        if (!pt.is_object() || !pt.contains("Index") || !pt["Index"].is_number_integer() || !pt.contains("At"))
                            throw std::runtime_error("Mainland Instances point requires integer Index and At [X, Y, Z]");
                        ie.Points.push_back({static_cast<int32_t>(pt["Index"].get<int64_t>()),parseVec3(pt["At"],"Instances.Points.At")});
                    }
                }
                attachment.Instances.push_back(std::move(ie));
            }
        }
        if (const auto gndIt=at->find("Ground"); gndIt!=at->end() && !gndIt->is_null()) {
            if (!gndIt->is_array() || gndIt->size()>256)
                throw std::runtime_error("Mainland Ground must be an array of at most 256 entries");
            for (const auto& row : *gndIt) {
                if (!row.is_object()) throw std::runtime_error("Mainland Ground entries must be objects");
                MainlandGroundEdit ge;
                ge.Path=Text(row,"Path",512);
                ge.Collision=Text(row,"Collision",512);
                ge.Type=Text(row,"Type",128,"LandscapeHeightfieldCollisionComponent");
                ge.Tag=Text(row,"Tag",128);
                ge.Mesh=Text(row,"Mesh",512);
                if (!ObjectPath(ge.Path) || !ObjectPath(ge.Collision) || !ObjectPath(ge.Mesh) || ge.Tag.empty())
                    throw std::runtime_error("Mainland Ground requires valid Path, Collision, Mesh object paths and Tag");
                ge.At=parseVec3(row.at("At"),"Ground.At");
                attachment.Ground.push_back(std::move(ge));
            }
        }
        if (const auto remIt=at->find("Removals"); remIt!=at->end() && !remIt->is_null()) {
            if (!remIt->is_array() || remIt->size()>1024)
                throw std::runtime_error("Mainland Removals must be an array of at most 1024 entries");
            for (const auto& row : *remIt) {
                if (!row.is_object()) throw std::runtime_error("Mainland Removals entries must be objects");
                MainlandRemovalEdit re;
                re.Path=Text(row,"Path",512);
                re.Mesh=Text(row,"Mesh",512);
                if (!ObjectPath(re.Path) || !ObjectPath(re.Mesh))
                    throw std::runtime_error("Mainland Removals requires valid Path and Mesh object paths");
                re.At=parseVec3(row.at("At"),"Removals.At");
                attachment.Removals.push_back(std::move(re));
            }
        }
        if (const auto bndIt=at->find("BoundaryOpenings"); bndIt!=at->end() && !bndIt->is_null()) {
            if (!bndIt->is_array() || bndIt->size()>64)
                throw std::runtime_error("Mainland BoundaryOpenings must be an array of at most 64 entries");
            for (const auto& row : *bndIt) {
                if (!row.is_object()) throw std::runtime_error("Mainland BoundaryOpenings entries must be objects");
                MainlandBoundaryOpening bo;
                bo.ActorMatch=Text(row,"ActorMatch",256);
                bo.At=Pair(row,"At");
                if (row.contains("HalfWidthCm") && !row["HalfWidthCm"].is_null()) {
                    bo.HalfWidthCm=Number(row["HalfWidthCm"],"BoundaryOpenings.HalfWidthCm");
                    if (bo.HalfWidthCm<50.0 || bo.HalfWidthCm>50000.0)
                        throw std::runtime_error("Mainland BoundaryOpenings HalfWidthCm must be between 50 and 50000");
                }
                bo.WaitForLevel=NormalizeMainlandLevelPackage(Text(row,"WaitForLevel",256));
                attachment.BoundaryOpenings.push_back(std::move(bo));
            }
        }
        if (const auto atlas=at->find("Atlas"); atlas!=at->end() && !atlas->is_null()) {
            if (!atlas->is_object() || atlas->size()!=3) throw std::runtime_error("Mainland Atlas requires Texture, Min and Max");
            auto texture=Text(*atlas,"Texture",256);
            if (!OwnedCookedObject(texture,owner))
                throw std::runtime_error("Mainland atlas Texture must be a cooked object inside the region owner's /Game/Mods folder");
            const auto min=Pair(*atlas,"Min"),max=Pair(*atlas,"Max");
            if (max.X-min.X<MinSize || max.Y-min.Y<MinSize || max.X-min.X>MaxSize || max.Y-min.Y>MaxSize)
                throw std::runtime_error("Mainland atlas bounds must span 1000 to 2,000,000 cm on each axis");
            attachment.Atlas=MainlandAtlas{std::move(texture),min,max};
        }
        if (const auto layer=at->find("Layer"); layer!=at->end() && !layer->is_null()) {
            attachment.Layer=ParseMapLayer(*layer,owner,area.Min,area.Max);
        }
        area.Mainland=std::move(attachment);
    } else if (const auto topLevel=body.find("Level"); topLevel!=body.end() && !topLevel->is_null()) {
        MainlandAttachment attachment;
        const auto pkg=NormalizeMainlandLevelPackage(Text(body,"Level",256));
        if (!OwnedMainlandPackage(pkg,owner))
            throw std::runtime_error("Level must be a cooked package inside /Game/Mods/"+owner+"/");
        std::array<double,3> origin{0.0,0.0,0.0};
        if (const auto ori=body.find("Origin"); ori!=body.end() && !ori->is_null()) {
            if (!ori->is_array() || ori->size()!=3)
                throw std::runtime_error("Origin must be [X, Y, Z]");
            origin={Number((*ori)[0],"Origin"),Number((*ori)[1],"Origin"),Number((*ori)[2],"Origin")};
        }
        std::array<double,3> rot{0.0,0.0,0.0};
        bool hasRot=false;
        if (const auto r=body.find("Rotation"); r!=body.end() && !r->is_null()) {
            if (!r->is_array() || r->size()!=3)
                throw std::runtime_error("Rotation must be [Pitch, Yaw, Roll]");
            rot={Number((*r)[0],"Rotation"),Number((*r)[1],"Rotation"),Number((*r)[2],"Rotation")};
            hasRot=(rot[0]!=0.0||rot[1]!=0.0||rot[2]!=0.0);
        }
        if (hasRot) {
            MainlandLevelEntry entry;
            entry.Level=pkg;
            entry.Origin=origin;
            entry.Rotation=rot;
            attachment.Levels.push_back(std::move(entry));
        } else {
            attachment.Level=pkg;
            attachment.Origin=origin;
        }
        area.Mainland=std::move(attachment);
    }
    if (body.contains("$MainlandAttachment") && body.contains("Level") && !body["Level"].is_null()) {
        throw std::runtime_error("Region '"+area.Id+"' cannot combine top-level Level with $MainlandAttachment");
    }
    if (const auto topLayer=body.find("MapLayer"); topLayer!=body.end() && !topLayer->is_null()) {
        if (area.Mainland && (area.Mainland->Atlas || area.Mainland->Layer))
            throw std::runtime_error("Region '"+area.Id+"' cannot combine top-level MapLayer with $MainlandAttachment Atlas or Layer");
        area.Layer=ParseMapLayer(*topLayer,owner,area.Min,area.Max);
    }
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
    const auto topWeatherProfileAsset=Text(body,"WeatherProfileAsset",512);
    if(!topWeatherProfileAsset.empty()){
        if(!ObjectPath(topWeatherProfileAsset))throw std::runtime_error("WeatherProfileAsset must be a cooked UDynamicWeatherProfile object path");
        area.RegionBridge.HasOverrides=true;
        area.RegionBridge.WeatherProfileAsset=topWeatherProfileAsset;
    }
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
    if(body.contains("NativePak")&&!body["NativePak"].is_null()){
        if(!body["NativePak"].is_boolean())throw std::runtime_error("NativePak must be true or false");
        area.NativePak=body["NativePak"].get<bool>();
        if(area.NativePak){
            // Native cooked paks ship their own AMapRegion / ANavMeshBoundsVolume / CellBuildingManager
            // inside the streamed .umap; skip WorldBuilder runtime emulation by default.
            area.SpawnNativeRegion=false;
            area.RegionBridge.HasOverrides=true;
            area.RegionBridge.NavMeshEnabled=false;
            area.RegionBridge.GroundSafetyEnabled=false;
            area.RegionBridge.EventOverlapEnabled=false;
            area.RegionBridge.AllowBuilding=false;
        }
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
                if(k!="Enabled"&&k!="Profile"&&k!="FallbackWeatherTag"&&
                   k!="ProfileAsset"&&k!="AlternativeProfileAsset"&&
                   k!="AlternativeChance"&&k!="AlternativeMinDay")
                    throw std::runtime_error("RegionBridge.Weather has unknown field '"+k+"'");
            }
            requireBool(w,"Enabled",cfg.WeatherEnabled);
            if(w.contains("Profile")&&!w["Profile"].is_null()){
                if(!w["Profile"].is_string())throw std::runtime_error("RegionBridge.Weather.Profile must be text");
                const auto prof=w["Profile"].get<std::string>();
                if(prof!="dynamic"&&prof!="clear"&&prof!="sunny"&&prof!="overcast"&&prof!="cloudy"&&
                   prof!="rain_light"&&prof!="rain"&&prof!="rain_heavy"&&prof!="rain_storm"&&
                   prof!="storm"&&prof!="lightning"&&prof!="fog"&&prof!="sandstorm")
                    throw std::runtime_error("RegionBridge.Weather.Profile must be a supported weather profile");
                cfg.WeatherProfile=prof;
            }
            cfg.WeatherFallbackTag=Text(w,"FallbackWeatherTag",128);
            if(!cfg.WeatherFallbackTag.empty()&&!TagName(cfg.WeatherFallbackTag))
                throw std::runtime_error("RegionBridge.Weather.FallbackWeatherTag must be a GameplayTag path");
            const auto profileAsset=Text(w,"ProfileAsset",512);
            if(!profileAsset.empty()){
                if(!ObjectPath(profileAsset))throw std::runtime_error("RegionBridge.Weather.ProfileAsset must be a cooked UDynamicWeatherProfile object path");
                cfg.WeatherProfileAsset=profileAsset;
            }
            const auto altAsset=Text(w,"AlternativeProfileAsset",512);
            if(!altAsset.empty()){
                if(!ObjectPath(altAsset))throw std::runtime_error("RegionBridge.Weather.AlternativeProfileAsset must be a cooked UDynamicWeatherProfile object path");
                cfg.WeatherAlternativeProfileAsset=altAsset;
            }
            requireRange(w,"AlternativeChance",0.0,1.0,cfg.WeatherAlternativeChance);
            if(w.contains("AlternativeMinDay")&&!w["AlternativeMinDay"].is_null()){
                if(!w["AlternativeMinDay"].is_number_integer())throw std::runtime_error("RegionBridge.Weather.AlternativeMinDay must be an integer");
                const auto day=w["AlternativeMinDay"].get<int64_t>();
                if(day<0||day>100000)throw std::runtime_error("RegionBridge.Weather.AlternativeMinDay is out of range");
                cfg.WeatherAlternativeMinDay=static_cast<int32_t>(day);
            }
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
    if(body.contains("Patrols")&&!body["Patrols"].is_null()){
        const auto& patrols=body["Patrols"];
        if(!patrols.is_array()||patrols.size()>256)
            throw std::runtime_error("Patrols must be an array of at most 256 entries");
        for(const auto& raw:patrols){
            if(!raw.is_object())throw std::runtime_error("Patrols entries must be objects");
            for(const auto& [k,_]:raw.items()){
                if(k.starts_with('$'))continue;
                if(k!="Tag"&&k!="Class"&&k!="Speed"&&k!="Mode"&&k!="Delay"&&k!="Respawn"&&k!="Seconds"&&k!="Aggro"&&k!="Waits")
                    throw std::runtime_error("Patrols entry has unknown field '"+k+"'");
            }
            RegionPatrol p;
            p.Tag=Text(raw,"Tag",128);
            p.Class=Text(raw,"Class",512);
            if(p.Tag.empty()||!ObjectPath(p.Class))
                throw std::runtime_error("Patrols entry requires Tag and a cooked Class object path");
            p.Speed=Text(raw,"Speed",16,"walk");
            if(p.Speed!="walk"&&p.Speed!="run")throw std::runtime_error("Patrols Speed must be 'walk' or 'run'");
            p.Mode=Text(raw,"Mode",16,"loop");
            if(p.Mode!="loop"&&p.Mode!="pingPong"&&p.Mode!="oneWay")throw std::runtime_error("Patrols Mode must be 'loop', 'pingPong' or 'oneWay'");
            if(raw.contains("Delay")&&!raw["Delay"].is_null()){
                p.Delay=Number(raw["Delay"],"Patrols.Delay");
                if(p.Delay<0.0||p.Delay>86400.0)throw std::runtime_error("Patrols Delay must be between 0 and 86400");
            }
            p.Respawn=Text(raw,"Respawn",16,"timer");
            if(p.Respawn!="timer"&&p.Respawn!="onReentry"&&p.Respawn!="none")throw std::runtime_error("Patrols Respawn must be 'timer', 'onReentry' or 'none'");
            if(raw.contains("Seconds")&&!raw["Seconds"].is_null()){
                p.Seconds=Number(raw["Seconds"],"Patrols.Seconds");
                if(p.Seconds<0.0||p.Seconds>86400.0)throw std::runtime_error("Patrols Seconds must be between 0 and 86400");
            }
            if(raw.contains("Aggro")&&!raw["Aggro"].is_null()){
                p.Aggro=Number(raw["Aggro"],"Patrols.Aggro");
                if(p.Aggro<0.0||p.Aggro>100000.0)throw std::runtime_error("Patrols Aggro must be between 0 and 100000");
            }
            if(raw.contains("Waits")&&!raw["Waits"].is_null()){
                if(!raw["Waits"].is_array()||raw["Waits"].size()>256)
                    throw std::runtime_error("Patrols Waits must be an array of at most 256 wait durations");
                for(const auto& w:raw["Waits"]){
                    const double sec=Number(w,"Patrols.Waits");
                    if(sec<0.0||sec>86400.0)throw std::runtime_error("Patrols Waits entries must be between 0 and 86400");
                    p.Waits.push_back(sec);
                }
            }
            area.Patrols.push_back(std::move(p));
        }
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
    const auto layerToJson=[](const MapLayer& layer){
        Json entry={{"Texture",layer.Texture},{"Min",{layer.Min.X,layer.Min.Y}},{"Max",{layer.Max.X,layer.Max.Y}}};
        if(layer.Order!=0)entry["Order"]=layer.Order;
        return entry;
    };
    if(area.Layer)out["MapLayer"]=layerToJson(*area.Layer);
    if(area.Mainland){
        auto& config=out["$MainlandAttachment"];
        config={{"Level",area.Mainland->Level},{"Origin",area.Mainland->Origin}};
        if(const auto& atlas=area.Mainland->Atlas)
            config["Atlas"]={{"Texture",atlas->Texture},{"Min",{atlas->Min.X,atlas->Min.Y}},{"Max",{atlas->Max.X,atlas->Max.Y}}};
        if(const auto& layer=area.Mainland->Layer)
            config["Layer"]=layerToJson(*layer);
        if(!area.Mainland->Levels.empty()){
            Json arr=Json::array();
            for(const auto& le:area.Mainland->Levels){
                Json item={{"Level",le.Level},{"Origin",le.Origin}};
                if(le.Rotation[0]!=0.0||le.Rotation[1]!=0.0||le.Rotation[2]!=0.0)item["Rotation"]=le.Rotation;
                if(!le.Instance.empty())item["Instance"]=le.Instance;
                arr.push_back(std::move(item));
            }
            config["Levels"]=std::move(arr);
        }
        if(!area.Mainland->Instances.empty()){
            Json arr=Json::array();
            for(const auto& ie:area.Mainland->Instances){
                Json pts=Json::array();
                for(const auto& pt:ie.Points)pts.push_back({{"Index",pt.Index},{"At",pt.At}});
                arr.push_back({{"Path",ie.Path},{"Type",ie.Type},{"Mesh",ie.Mesh},{"Count",ie.Count},{"Points",std::move(pts)}});
            }
            config["Instances"]=std::move(arr);
        }
        if(!area.Mainland->Ground.empty()){
            Json arr=Json::array();
            for(const auto& ge:area.Mainland->Ground)
                arr.push_back({{"Path",ge.Path},{"Collision",ge.Collision},{"Type",ge.Type},{"At",ge.At},{"Tag",ge.Tag},{"Mesh",ge.Mesh}});
            config["Ground"]=std::move(arr);
        }
        if(!area.Mainland->Removals.empty()){
            Json arr=Json::array();
            for(const auto& re:area.Mainland->Removals)
                arr.push_back({{"Path",re.Path},{"Mesh",re.Mesh},{"At",re.At}});
            config["Removals"]=std::move(arr);
        }
        if(!area.Mainland->BoundaryOpenings.empty()){
            Json arr=Json::array();
            for(const auto& bo:area.Mainland->BoundaryOpenings){
                Json item={{"At",{bo.At.X,bo.At.Y}},{"HalfWidthCm",bo.HalfWidthCm}};
                if(!bo.ActorMatch.empty())item["ActorMatch"]=bo.ActorMatch;
                if(!bo.WaitForLevel.empty())item["WaitForLevel"]=bo.WaitForLevel;
                arr.push_back(std::move(item));
            }
            config["BoundaryOpenings"]=std::move(arr);
        }
    }
    if(!area.Patrols.empty()){
        Json arr=Json::array();
        for(const auto& p:area.Patrols){
            arr.push_back({{"Tag",p.Tag},{"Class",p.Class},{"Speed",p.Speed},{"Mode",p.Mode},
                {"Delay",p.Delay},{"Respawn",p.Respawn},{"Seconds",p.Seconds},{"Aggro",p.Aggro},{"Waits",p.Waits}});
        }
        out["Patrols"]=std::move(arr);
    }
    if(!area.TeleportTargetName.empty())out["TeleportTargetName"]=area.TeleportTargetName;
    if(!area.QuestRegion.empty())out["QuestRegion"]=area.QuestRegion;
    if(!area.JournalMapRegion.empty())out["JournalMapRegion"]=area.JournalMapRegion;
    if(area.JournalRegionId)out["JournalRegionId"]=*area.JournalRegionId;
    if(area.RegionId)out["RegionId"]=*area.RegionId;
    if(area.PowerLevel!=1)out["PowerLevel"]=area.PowerLevel;
    if(area.NativePak)out["NativePak"]=true;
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
        if(!c.WeatherProfileAsset.empty())weather["ProfileAsset"]=c.WeatherProfileAsset;
        if(!c.WeatherAlternativeProfileAsset.empty())weather["AlternativeProfileAsset"]=c.WeatherAlternativeProfileAsset;
        if(c.WeatherAlternativeChance>0.0)weather["AlternativeChance"]=c.WeatherAlternativeChance;
        if(c.WeatherAlternativeMinDay>0)weather["AlternativeMinDay"]=c.WeatherAlternativeMinDay;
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

struct ResolvedMapLayer {
    std::string Key;
    std::string Owner;
    std::string World;
    MapLayer Layer;
};

inline bool ValidateLayerTextureDimensions(int32_t width,int32_t height,Point min,Point max,std::string* reasonOut=nullptr){
    if(width<1||height<1||width>8192||height>8192){
        if(reasonOut)*reasonOut="texture dimensions must be between 1 and 8192 pixels";
        return false;
    }
    const double spanX=max.X-min.X,spanY=max.Y-min.Y;
    if(!std::isfinite(spanX)||!std::isfinite(spanY)||spanX<MinSize||spanY<MinSize||spanX>MaxSize||spanY>MaxSize){
        if(reasonOut)*reasonOut="layer world bounds are outside 1000..2,000,000 cm";
        return false;
    }
    const double texAspect=static_cast<double>(width)/static_cast<double>(height);
    const double worldAspect=spanX/spanY;
    const double tolerance=std::max(0.005,1.5/static_cast<double>(std::min(width,height)));
    if(!std::isfinite(texAspect)||!std::isfinite(worldAspect)||std::abs(texAspect/worldAspect-1.0)>tolerance){
        if(reasonOut)*reasonOut="cooked texture pixel aspect ratio disagrees with layer world bounds";
        return false;
    }
    return true;
}

inline std::vector<ResolvedMapLayer> CollectMapLayers(const std::vector<Area>& areas,std::string_view worldPath,std::vector<std::string>* warningsOut=nullptr){
    std::vector<ResolvedMapLayer> out;
    std::vector<std::string> seenLowerKeys;
    const auto toLower=[](std::string s){
        std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        return s;
    };
    for(const auto& area:areas){
        const auto* layer=area.ActiveLayer();
        if(!layer||!SameWorld(area.World,worldPath))continue;
        const auto key=area.Key();
        const auto lowerKey=toLower(key);
        if(std::find(seenLowerKeys.begin(),seenLowerKeys.end(),lowerKey)!=seenLowerKeys.end()){
            if(warningsOut)warningsOut->push_back("Duplicate landmass map layer ID '"+key+"' was skipped");
            continue;
        }
        if(!OwnedCookedObject(layer->Texture,area.Owner)){
            if(warningsOut)warningsOut->push_back("Map layer '"+key+"' texture '"+layer->Texture+"' is not owned by '"+area.Owner+"'");
            continue;
        }
        std::string boundsReason;
        if(!std::isfinite(layer->Min.X)||!std::isfinite(layer->Min.Y)||!std::isfinite(layer->Max.X)||!std::isfinite(layer->Max.Y)||
           layer->Max.X-layer->Min.X<MinSize||layer->Max.Y-layer->Min.Y<MinSize||
           layer->Max.X-layer->Min.X>MaxSize||layer->Max.Y-layer->Min.Y>MaxSize){
            if(warningsOut)warningsOut->push_back("Map layer '"+key+"' has invalid world extents");
            continue;
        }
        seenLowerKeys.push_back(lowerKey);
        out.push_back(ResolvedMapLayer{key,area.Owner,area.World,*layer});
    }
    std::sort(out.begin(),out.end(),[&](const ResolvedMapLayer& a,const ResolvedMapLayer& b){
        if(a.Layer.Order!=b.Layer.Order)return a.Layer.Order<b.Layer.Order;
        return a.Key<b.Key;
    });
    return out;
}
}
