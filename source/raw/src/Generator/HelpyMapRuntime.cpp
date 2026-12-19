#include "Generator/HelpyMapRuntime.h"
#include "Core/MapTerrain.h"
#include "Generator/ToolRequest.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include <chrono>
#include "ScornedTravel.h"
#include "Runtime/HostServices.h"
#include "Core/MapPresentationCache.h"
#include "Generator/HelpyMapTexture.h"
#include "Runtime/PluginHost.h"
#include "Runtime/MapRegistry.h"
#include "Utility/Logging.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "SDK/Helper/PlayerStatus.h"
#include "SDK/Helper/PlayerVitals.h"
#include "SDK/Structs/FSoftObjectPtr.h"
#include <Unreal/Property/FSoftObjectProperty.hpp>
#include <Unreal/Property/FTextProperty.hpp>
#include <set>
#include <Unreal/Property/FArrayProperty.hpp>
#include <Unreal/Property/FStructProperty.hpp>
#include <Unreal/Property/FObjectProperty.hpp>
#include <Unreal/Property/NumericPropertyTypes.hpp>
#include <Unreal/UnrealCoreStructs.hpp>
#include <Unreal/World.hpp>
#include <algorithm>
#include <filesystem>
#include <unordered_map>
namespace PS::HelpyMapRuntime {
namespace {
using namespace RC;using namespace RC::Unreal;namespace AH=DragonWilds::ActorHelper;namespace PH=DragonWilds::PropertyHelper;
constexpr const char* WorldTexture="/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass";
bool InWorld(UObject* object,UWorld* world){for(int i=0;object&&i<32;++i,object=object->GetOuterPrivate())if(object==world)return true;return false;}
template<class T>std::string MenuLabel(void* object,T* type,const std::string& fallback) {
    for(const auto* field:{TEXT("Label"),TEXT("DisplayName"),TEXT("Name"),TEXT("Title"),TEXT("CategoryName")}) {
        auto* property=PH::GetPropertyByName(type,field);
        if(!DragonWilds::ReflectedContract::Text(property))continue;
        const auto text=RC::to_string(PH::GetTextAsString(*property->template ContainerPtrToValuePtr<FText>(object)));
        if(!text.empty())return text;
    }
    return fallback;
}
std::string BuildingIcon(UObject* piece) {
    if(!piece)return {};
    for(const auto* field:{TEXT("DisplayIcon"),TEXT("Icon"),TEXT("InventoryIcon"),TEXT("BuildingIcon"),TEXT("IconTexture")}) {
        auto* property=PH::GetPropertyByName(piece->GetClassPrivate(),field);
        if(!property||property->GetArrayDim()!=1)continue;
        if(auto* soft=CastField<FSoftObjectProperty>(property);soft&&soft->GetElementSize()==sizeof(UECustom::FSoftObjectPtr)) {
            const auto& reference=*soft->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(piece);
            const auto package=reference.ObjectID.GetLongPackageFName().ToString();
            if(!package.empty()&&package!=TEXT("None"))return RC::to_string(package+TEXT(".")+reference.ObjectID.GetAssetFName().ToString());
        }
        if(auto* hard=CastField<FObjectProperty>(property))if(auto* icon=hard->GetObjectPropertyValue(hard->ContainerPtrToValuePtr<void>(piece)))return RC::to_string(icon->GetPathName());
        if(auto* brush=CastField<FStructProperty>(property);brush&&brush->GetStruct()&&brush->GetStruct()->GetName()==TEXT("SlateBrush")) {
            auto* resource=CastField<FObjectProperty>(PH::GetPropertyByName(brush->GetStruct().Get(),TEXT("ResourceObject")));
            if(resource&&DragonWilds::ReflectedContract::Fits(resource,brush->GetElementSize()))
                if(auto* icon=resource->GetObjectPropertyValue(resource->ContainerPtrToValuePtr<void>(brush->ContainerPtrToValuePtr<void>(piece))))return RC::to_string(icon->GetPathName());
        }
    }
    return {};
}
nlohmann::json PlayerLocations(UWorld* world){
    auto rows=nlohmann::json::array();auto* type=AH::ResolveClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));if(!type)return rows;
    TArray<UObject*> players;UECustom::UObjectGlobals::GetObjectsOfClass(type,players,true);
    if(players.Num()<0||players.Num()>256)throw std::runtime_error("Native map player roster exceeds its bound");
    // Replicated pawns also exist on clients, where remote controllers do not.
    for(auto* player:players){
        if(!player||!player->IsA<AActor>()||!InWorld(player,world)||player->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))continue;
        try{
            auto* state=AH::GetObjectRef(player,TEXT("PlayerState"));if(!state)continue;
            AH::FunctionCall getName(state,TEXT("/Script/Engine.PlayerState:GetPlayerName"));getName.Invoke();
            const auto value=getName.Result<FString>();const auto& chars=value.GetCharArray();std::string name="Player";
            if(chars.Num()>1&&chars.Num()<256&&chars.GetData()&&chars.GetData()[chars.Num()-1]==0)name=RC::to_string(RC::StringType(chars.GetData(),chars.Num()-1));
            const auto point=AH::GetActorLocation(static_cast<AActor*>(player));if(!std::isfinite(point.X())||!std::isfinite(point.Y())||!std::isfinite(point.Z()))continue;
            bool isLocal=false;try{AH::FunctionCall local(player,TEXT("/Script/Engine.Pawn:IsLocallyControlled"));local.Invoke();isLocal=local.Result<bool>();}catch(...){}
            const auto stats=isLocal?PS::PlayerVitals::Details(player,false):nlohmann::json{{"Source","Waiting for authenticated server stats"}};
            rows.push_back({{"Path",RC::to_string(player->GetPathName())},{"Name",std::move(name)},
                {"Platform",PS::PlayerStatusRuntime::Platform(state,isLocal)},{"PlatformAccountName",PS::PlayerStatusRuntime::AccountName(state,isLocal)},
                {"PlayerId",PS::PlayerStatusRuntime::PlayerId(state)},{"Guid",PS::PlayerStatusRuntime::CharacterGuid(state)},{"IsLocal",isLocal},{"Health",stats["Health"]},{"Stats",stats},{"Location",{point.X(),point.Y(),point.Z()}}});
            PS::PlayerStatusRuntime::Color(state,rows.back());
        }catch(const std::exception&){} // One despawning pawn must not hide the map.
    }return rows;
}
}
MapProjection::Projection Projection(UWorld* world) {
    if (!world) throw std::runtime_error("Load a world to read the map");
    auto* type=AH::ResolveClass(TEXT("/Script/MinimapPlugin.MapBackground"));
    TArray<UObject*> backgrounds;
    if (type) UECustom::UObjectGlobals::GetObjectsOfClass(type,backgrounds,true);
    if (backgrounds.Num()<0 || backgrounds.Num()>128) throw std::runtime_error("Native map background roster exceeds its bound");
    for (auto* background : backgrounds) {
        if (!background || !InWorld(background,world) || background->HasAnyFlags(
                static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed))) continue;
        auto* list=CastField<FArrayProperty>(PH::GetPropertyByName(background->GetClassPrivate(),TEXT("BackgroundLevels")));
        auto* entry=list?CastField<FStructProperty>(list->GetInner()):nullptr;
        auto* texture=entry&&entry->GetStruct()?CastField<FObjectProperty>(
            PH::GetPropertyByName(entry->GetStruct().Get(),TEXT("BackgroundTexture"))):nullptr;
        auto* rows=texture?list->ContainerPtrToValuePtr<FScriptArray>(background):nullptr;
        if (!rows || rows->Num()<1 || rows->Num()>16 || !rows->GetData()) continue;
        bool mainland=false;
        for (int i=0;i<rows->Num();++i) {
            auto* row=static_cast<uint8*>(rows->GetData())+i*entry->GetElementSize();
            const auto* image=texture->GetObjectPropertyValue(texture->ContainerPtrToValuePtr<void>(row));
            if (image && RC::to_string(image->GetPathName())==WorldTexture) { mainland=true; break; }
        }
        if (!mainland) continue;
        auto* area=AH::GetObjectRef(background,TEXT("AreaBounds"));
        auto* capture=AH::GetObjectRef(background,TEXT("CaptureComponent2D"));
        const auto vector=[](UObject* object,const TCHAR* fn){AH::FunctionCall call(object,fn);call.Invoke();return call.Result<FVector>();};
        const auto c=vector(area,TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
        const auto e=vector(area,TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
        const auto r=vector(capture,TEXT("/Script/Engine.SceneComponent:GetRightVector"));
        const auto u=vector(capture,TEXT("/Script/Engine.SceneComponent:GetUpVector"));
        const auto x=vector(area,TEXT("/Script/Engine.SceneComponent:GetForwardVector"));
        const auto y=vector(area,TEXT("/Script/Engine.SceneComponent:GetRightVector"));
        if (std::abs(r.Z())>.01 || std::abs(u.Z())>.01) throw std::runtime_error("Native map capture is not aligned to the world plane");
        const auto project=[&](const FVector& a){return std::abs(a.X()*x.X()+a.Y()*x.Y())*e.X()+std::abs(a.X()*y.X()+a.Y()*y.Y())*e.Y();};
        const MapProjection::Projection result{{c.X(),c.Y()},{r.X(),r.Y()},{u.X(),u.Y()},project(r),project(u),c.Z()-e.Z(),c.Z()+e.Z()};
        if (result.Valid()) return result;
        throw std::runtime_error("Native map bounds or camera axes are invalid");
    }
    const nlohmann::json request={{"Op","OriginalAtlasProjection"},{"World",RC::to_string(world->GetPathName())}};
    const auto response=PluginHost::Call("RuneSchema.Core","regions.bridge",request.dump());
    const auto original=MapProjection::Projection::From(nlohmann::json::parse(response,nullptr,false));
    if (original.Valid()) return original;
    throw std::runtime_error("The native Ashenfall map is not loaded in this world");
}
nlohmann::json LiveMapLayers(UWorld* world, bool renderImages,const std::string& selected) {
    auto out = nlohmann::json::array();
    if (!world) return out;
    static std::unordered_map<std::string, nlohmann::json> renderedCache;
    static std::unordered_map<std::string,std::chrono::steady_clock::time_point> failed;
    if(renderedCache.size()>256)renderedCache.clear();
    if(failed.size()>256)failed.clear();
    bool pendingImage = !renderImages;
    // Canvas overlays have no AMapBackground actor. Read the same authored
    // bounds independently so Helpy also works with both game views closed.
    const auto imageFor=[&](const std::string& path,bool cooked=false)->std::string{
        auto& rendered=renderedCache[path];
        if(rendered.is_object()&&rendered.value("Status",std::string{})=="Ready"){
            const auto file=rendered.value("File",std::string{});
            std::error_code ec;
            if(!file.empty()&&std::filesystem::is_regular_file(file,ec))return file;
        }
        if(pendingImage)return {};
        const auto now=std::chrono::steady_clock::now();
        const auto previous=failed.find(path);
        if(previous!=failed.end()&&now<previous->second)return {};
        try{
            rendered=HelpyMapTexture::Render(world,path,cooked);
        }catch(const std::exception& error){
            if(previous==failed.end())PS::ConsolidatedLog<RC::LogLevel::Normal>(
                TEXT("[RuneSchema] [HELPY][MAP] Capture deferred for {} ({})\n"),PS::ToWideSafe(path.c_str()),PS::ToWideSafe(error.what()));
            failed[path]=now+std::chrono::seconds(10);
            return {};
        }
        pendingImage=!rendered.is_object()||rendered.value("Status",std::string{})!="Ready";
        if(pendingImage)return {};
        failed.erase(path);
        if(cooked)PS::ConsolidatedLog<RC::LogLevel::Normal>(
            TEXT("[RuneSchema] [HELPY][MAP] Cooked layer ready {} (cache hit {})\n"),PS::ToWideSafe(path.c_str()),rendered.value("CacheHit",false));
        return rendered.value("File",std::string{});
    };
    std::set<std::string> authored;
    const auto worldPath=RC::to_string(world->GetPathName());
    const auto layers=MapAreas::CollectMapLayers(MapRegistry::SnapshotAreas(),worldPath);
    // A selection is only a hint. Never load an object path supplied by the UI.
    for(const auto& item:layers)if(item.Key==selected){
        imageFor(item.Layer.Texture,true);
        break;
    }
    for(const auto& item:layers){
        if(out.size()>=32)break;
        const auto& layer=item.Layer;
        try{
            const auto file=imageFor(layer.Texture,true);
            if(file.empty())continue;
            authored.insert(layer.Texture);
            out.push_back({{"Texture",layer.Texture},{"File",file},
                {"Min",{layer.Min.X,layer.Min.Y}},{"Max",{layer.Max.X,layer.Max.Y}},
                {"ZOrder",1+int(out.size())},{"Priority",0}});
        }catch(const std::exception&){continue;}
    }
    auto* type = AH::ResolveClass(TEXT("/Script/MinimapPlugin.MapBackground"));
    if (!type) return out;
    TArray<UObject*> backgrounds;
    UECustom::UObjectGlobals::GetObjectsOfClass(type, backgrounds, true);
    if (backgrounds.Num() <= 0 || backgrounds.Num() > 128) return out;
    for (auto* background : backgrounds) {
        if (out.size() >= 32) break;
        if (!background || !InWorld(background, world) || background->HasAnyFlags(
                static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) continue;
        try {
            auto* list = CastField<FArrayProperty>(PH::GetPropertyByName(background->GetClassPrivate(), TEXT("BackgroundLevels")));
            auto* entry = list ? CastField<FStructProperty>(list->GetInner()) : nullptr;
            auto* texture = entry && entry->GetStruct()
                ? CastField<FObjectProperty>(PH::GetPropertyByName(entry->GetStruct().Get(), TEXT("BackgroundTexture")))
                : nullptr;
            auto* rows = texture ? list->ContainerPtrToValuePtr<FScriptArray>(background) : nullptr;
            if (!rows || rows->Num() < 1 || rows->Num() > 16 || !rows->GetData()) continue;
            std::string texPath;
            bool isStock = false;
            for (int i = 0; i < rows->Num(); ++i) {
                auto* row = static_cast<uint8*>(rows->GetData()) + i * entry->GetElementSize();
                const auto* image = texture->GetObjectPropertyValue(texture->ContainerPtrToValuePtr<void>(row));
                if (!image) continue;
                const auto path = RC::to_string(image->GetPathName());
                if (path == WorldTexture) { isStock = true; break; }
                if (texPath.empty() && !path.empty()) texPath = path;
            }
            if (isStock || texPath.empty() || authored.contains(texPath)) continue;
            auto* area = AH::GetObjectRef(background, TEXT("AreaBounds"));
            if (!area) continue;
            const auto vector = [](UObject* object, const TCHAR* fn) {
                AH::FunctionCall call(object, fn);
                call.Invoke();
                return call.Result<FVector>();
            };
            const auto c = vector(area, TEXT("/Script/Engine.SceneComponent:K2_GetComponentLocation"));
            const auto e = vector(area, TEXT("/Script/Engine.BoxComponent:GetScaledBoxExtent"));
            const auto x = vector(area, TEXT("/Script/Engine.SceneComponent:GetForwardVector"));
            const auto y = vector(area, TEXT("/Script/Engine.SceneComponent:GetRightVector"));
            const double halfX = std::abs(x.X()) * e.X() + std::abs(y.X()) * e.Y();
            const double halfY = std::abs(x.Y()) * e.X() + std::abs(y.Y()) * e.Y();
            if (!std::isfinite(c.X()) || !std::isfinite(c.Y()) || !std::isfinite(halfX) || !std::isfinite(halfY) || halfX < 100.0 || halfY < 100.0) continue;
            auto* capture = AH::GetObjectRef(background, TEXT("CaptureComponent2D"));
            if (!capture) continue;
            const auto right = vector(capture, TEXT("/Script/Engine.SceneComponent:GetRightVector"));
            const auto up = vector(capture, TEXT("/Script/Engine.SceneComponent:GetUpVector"));
            if (std::abs(right.Z()) > .01 || std::abs(up.Z()) > .01) continue;
            const auto extent = [&](const FVector& axis) {
                return std::abs(axis.X()*x.X()+axis.Y()*x.Y())*e.X()
                    + std::abs(axis.X()*y.X()+axis.Y()*y.Y())*e.Y();
            };
            const MapProjection::Projection projection{{c.X(),c.Y()},{right.X(),right.Y()},
                {up.X(),up.Y()},extent(right),extent(up),c.Z()-e.Z(),c.Z()+e.Z()};
            if (!projection.Valid()) continue;
            int32_t zOrder = 0, priority = 0;
            if (auto* z = CastField<FIntProperty>(PH::GetPropertyByName(background->GetClassPrivate(), TEXT("BackgroundZOrder"))))
                zOrder = z->GetPropertyValue(z->ContainerPtrToValuePtr<void>(background));
            if (auto* p = CastField<FIntProperty>(PH::GetPropertyByName(background->GetClassPrivate(), TEXT("BackgroundPriority"))))
                priority = p->GetPropertyValue(p->ContainerPtrToValuePtr<void>(background));
            const auto file=imageFor(texPath);
            if(file.empty())continue;
            out.push_back({
                {"Texture", texPath},
                {"Projection", projection.ToJson()},
                {"File", file},
                {"Min", {c.X() - halfX, c.Y() - halfY}},
                {"Max", {c.X() + halfX, c.Y() + halfY}},
                {"ZOrder", zOrder},
                {"Priority", priority}
            });
        } catch (...) {}
    }
    return out;
}

nlohmann::json LiveRegions(UWorld* world) {
    auto out = nlohmann::json::array();
    if (!world) return out;
    auto* type = AH::ResolveClass(TEXT("/Script/Dominion.MapRegion"));
    if (!type) return out;
    TArray<UObject*> regions;
    UECustom::UObjectGlobals::GetObjectsOfClass(type, regions, true);
    if (regions.Num() <= 0 || regions.Num() > 1024) return out;
    auto* idProp = CastField<FByteProperty>(PH::GetPropertyByName(type, TEXT("RegionID")));
    auto* powerProp = CastField<FIntProperty>(PH::GetPropertyByName(type, TEXT("PowerLevel")));
    auto* nameProp = CastField<FTextProperty>(PH::GetPropertyByName(type, TEXT("RegionName")));
    for (auto* region : regions) {
        if (out.size() >= 256) break;
        if (!region || !InWorld(region, world) || region->HasAnyFlags(
                static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) continue;
        try {
            auto* spline = AH::GetObjectRef(region, TEXT("BoundarySpline"));
            if (!spline) continue;
            AH::FunctionCall countCall(spline, TEXT("/Script/Engine.SplineComponent:GetNumberOfSplinePoints"));
            countCall.Invoke();
            const int32_t count = countCall.Result<int32_t>();
            if (count < 3 || count > 2048) continue;
            const int32_t step = std::max<int32_t>(1, (count + 95) / 96);
            auto poly = nlohmann::json::array();
            double minX = 1e30, minY = 1e30, maxX = -1e30, maxY = -1e30;
            for (int32_t i = 0; i < count; i += step) {
                AH::FunctionCall ptCall(spline, TEXT("/Script/Engine.SplineComponent:GetLocationAtSplinePoint"));
                ptCall.Arg<int32_t>(TEXT("PointIndex"), i);
                ptCall.Arg<uint8_t>(TEXT("CoordinateSpace"), 1); // ESplineCoordinateSpace::World
                ptCall.Invoke();
                const auto pt = ptCall.Result<FVector>();
                if (!std::isfinite(pt.X()) || !std::isfinite(pt.Y())) continue;
                minX = std::min(minX, pt.X()); minY = std::min(minY, pt.Y());
                maxX = std::max(maxX, pt.X()); maxY = std::max(maxY, pt.Y());
                poly.push_back({pt.X(), pt.Y()});
            }
            if (poly.size() < 3 || maxX <= minX || maxY <= minY) continue;
            std::string name;
            if (nameProp) {
                name = RC::to_string(PH::GetTextAsString(*nameProp->ContainerPtrToValuePtr<FText>(region)));
            }
            if (name.empty()) name = RC::to_string(region->GetName());
            const int regionId = idProp ? static_cast<int>(idProp->GetPropertyValue(idProp->ContainerPtrToValuePtr<void>(region))) : 0;
            const int powerLevel = powerProp ? powerProp->GetPropertyValue(powerProp->ContainerPtrToValuePtr<void>(region)) : 0;
            out.push_back({
                {"Name", std::move(name)},
                {"Path", RC::to_string(region->GetPathName())},
                {"RegionID", regionId},
                {"PowerLevel", powerLevel},
                {"Min", {minX, minY}},
                {"Max", {maxX, maxY}},
                {"Polygon", std::move(poly)}
            });
        } catch (...) {}
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.at("Path").template get<std::string>() < b.at("Path").template get<std::string>();
    });
    return out;
}

namespace {
MapTerrain::Grid TerrainGrid;
UWorld* TerrainWorld=nullptr;uint64_t TerrainGeneration=0,TerrainRevision=0;
std::chrono::steady_clock::time_point TerrainUntil{};
nlohmann::json SurveyTerrain(UWorld* world,const MapProjection::Projection& native,const nlohmann::json& request){
    if(!request.contains("TerrainProjection")){TerrainGrid={};TerrainWorld=nullptr;return nlohmann::json::object();}
    auto view=MapProjection::Projection::From(request["TerrainProjection"]);view.MinZ=native.MinZ;view.MaxZ=native.MaxZ;
    if(!MapTerrain::Valid(view))throw std::runtime_error("Terrain view bounds are invalid");
    const auto generation=SpawnToolRequests::CurrentGeneration(),revision=request.value("TerrainRevision",uint64_t{});
    if(TerrainWorld!=world||TerrainGeneration!=generation||TerrainRevision!=revision||!TerrainGrid.Covers(view)){
        TerrainGrid.Reset(view);TerrainWorld=world;TerrainGeneration=generation;TerrainRevision=revision;
    }
    TerrainUntil=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    return TerrainGrid.ToJson();
}
}
void PumpTerrain(UWorld* world){
    if(world!=TerrainWorld||TerrainGeneration!=SpawnToolRequests::CurrentGeneration()){TerrainGrid={};TerrainWorld=nullptr;return;}
    const auto started=std::chrono::steady_clock::now();if(!world||started>=TerrainUntil)return;
    try{
        for(int i=0;i<4&&std::chrono::steady_clock::now()-started<std::chrono::milliseconds(1);++i){
            if(!TerrainGrid.Sample([&](MapProjection::Point point,double top,double bottom)->std::optional<double>{
                FVector hit{};UObject* component=nullptr;std::string error;
                const bool found=UECustom::UKismetSystemLibrary::LineTraceGround(world,FVector(point.X,point.Y,top),FVector(point.X,point.Y,bottom),{},hit,error,&component,true);
                if(!error.empty())throw std::runtime_error(error);
                if(!found)return {};
                if(!component||component->GetWorld()!=world||!std::isfinite(hit.X())||!std::isfinite(hit.Y())||std::abs(hit.X()-point.X)>1||std::abs(hit.Y()-point.Y)>1)
                    throw std::runtime_error("Terrain hit does not belong to its world column");
                return hit.Z();
            }))break;
        }
    }catch(const std::exception& error){TerrainGrid.Error=std::string(error.what()).substr(0,512);}
}
nlohmann::json Snapshot(UWorld* world,const nlohmann::json& players,const nlohmann::json& request){
    static uint64_t mapRevision=UINT64_MAX;static nlohmann::json cachedMap,readyImage;
    if(mapRevision!=MapPresentationCache::Revision.load()){
        mapRevision=MapPresentationCache::Revision.load();cachedMap=nlohmann::json::object();readyImage=nlohmann::json::object();
        try{
            cachedMap=MapPresentationCache::Reference(HostServices::CacheDirectory()/"item-icons");
            if(!cachedMap.empty()&&cachedMap.value("Bytes",uint64_t{0})<16ull+64ull*64ull*4ull)cachedMap=nlohmann::json::object();
        }catch(...){}
        if(!cachedMap.empty())readyImage=cachedMap["Image"];
    }
    MapProjection::Projection alignment;bool cachedAlignment=false;
    try{alignment=Projection(world);}catch(...){
        if(!world||!RC::to_string(world->GetPathName()).starts_with("/Game/Maps/World/L_World.")||cachedMap.empty())throw;
        alignment=MapProjection::Projection::From(cachedMap["Projection"]);cachedAlignment=true;
    }
    static std::chrono::steady_clock::time_point retryBase{};
    const auto now=std::chrono::steady_clock::now();
    const bool canFallback=!cachedMap.empty()&&world&&MapAreas::SameWorld(RC::to_string(world->GetPathName()),MapAreas::DefaultWorld);
    // A cold or failed refresh of the stock image must not starve a selected
    // cooked survey. Keep its own capture alive between map requests.
    std::error_code ec;
    if(!cachedAlignment&&now>=retryBase&&(!readyImage.is_object()||readyImage.value("CachedReference",false)||
       readyImage.value("Status",std::string{})!="Ready"||!std::filesystem::is_regular_file(readyImage.value("File",std::string{}),ec))){
        try{
            readyImage=HelpyMapTexture::Render(world,WorldTexture);
            retryBase={};
        }catch(const std::exception& error){
            if(retryBase==std::chrono::steady_clock::time_point{})PS::ConsolidatedLog<RC::LogLevel::Normal>(
                TEXT("[RuneSchema] [HELPY][MAP] Mainland capture deferred ({})\n"),PS::ToWideSafe(error.what()));
            retryBase=now+std::chrono::seconds(15);
            readyImage=nlohmann::json::object();
        }
    }
    auto image=readyImage;
    if(canFallback&&image.value("Status",std::string{})!="Ready")image=cachedMap.at("Image");
    const auto selected=request.value("MapLayerKey",std::string{});
    const bool renderLayers=image.value("Status",std::string{})=="Ready"||!selected.empty()||now<retryBase;
    // Host actions address controller identities. Clients still see replicated
    // pawn locations without pretending those pawn paths are authority handles.
    auto locations=players.empty()?PlayerLocations(world):players;
    const auto worldPath=RC::to_string(world->GetPathName());
    return {{"BridgeVersion",1},{"World",worldPath},{"ScornedTravel",worldPath==ScornedTravel::World},{"CachedMapReference",cachedAlignment},{"Projection",alignment.ToJson()},{"Players",std::move(locations)},{"Image",std::move(image)},{"MapLayers",LiveMapLayers(world,renderLayers,selected)},{"LiveRegions",LiveRegions(world)},{"Terrain",SurveyTerrain(world,alignment,request)}};
}
nlohmann::json Buildings(const std::string& query,std::size_t offset){
    if(query.size()>256||offset>4096)throw std::runtime_error("Building search exceeds its bounds");
    auto* catalogue=AH::ResolveObject(TEXT("/Game/Gameplay/BaseBuilding_New/BuildingPieces/DA_BuildPieceCatalogue_Default.DA_BuildPieceCatalogue_Default"));
    if(!catalogue)throw std::runtime_error("The game's building menu is not loaded");
    auto* pagesProperty=CastField<FArrayProperty>(PH::GetPropertyByName(catalogue->GetClassPrivate(),TEXT("Pages")));
    auto* pageProperty=pagesProperty?CastField<FStructProperty>(pagesProperty->GetInner()):nullptr;
    auto* pageType=pageProperty?pageProperty->GetStruct().Get():nullptr;
    auto* groupsProperty=pageType?CastField<FArrayProperty>(PH::GetPropertyByName(pageType,TEXT("Collection"))):nullptr;
    auto* groupProperty=groupsProperty?CastField<FStructProperty>(groupsProperty->GetInner()):nullptr;
    auto* groupType=groupProperty?groupProperty->GetStruct().Get():nullptr;
    auto* piecesProperty=groupType?CastField<FArrayProperty>(PH::GetPropertyByName(groupType,TEXT("Collection"))):nullptr;
    if(!pageType||!groupType||!piecesProperty||!CastField<FSoftObjectProperty>(piecesProperty->GetInner())||piecesProperty->GetInner()->GetElementSize()!=sizeof(UECustom::FSoftObjectPtr))throw std::runtime_error("Native building menu layout changed");
    const auto array=[](FArrayProperty* property,void* object,int limit){auto* value=property->ContainerPtrToValuePtr<FScriptArray>(object);if(!value||value->Num()<0||value->Num()>limit||(value->Num()&&!value->GetData()))throw std::runtime_error("Native building menu array exceeds its bounds");return value;};
    const auto fold=[](std::string text){for(auto& ch:text)ch=static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));return text;};
    const auto filter=fold(query);auto rows=nlohmann::json::array(),categories=nlohmann::json::array();std::set<std::string> seen;size_t matched=0;auto* pages=array(pagesProperty,catalogue,64);
    for(int p=0;p<pages->Num();++p){
        auto* page=static_cast<uint8*>(pages->GetData())+p*pageProperty->GetElementSize();std::string iconPath;
        auto* icon=CastField<FObjectProperty>(PH::GetPropertyByName(pageType,TEXT("Icon")));
        if(icon&&DragonWilds::ReflectedContract::Fits(icon,pageProperty->GetElementSize()))
            if(auto* texture=icon->GetObjectPropertyValue(icon->ContainerPtrToValuePtr<void>(page)))iconPath=RC::to_string(texture->GetPathName());
        categories.push_back({{"Id",p},{"Name",MenuLabel(page,pageType,"Category "+std::to_string(p+1))},{"Icon",iconPath}});
    }
    const auto response=[&](bool more){return nlohmann::json{{"Rows",rows},{"Categories",categories},{"NextOffset",offset+rows.size()},{"HasMore",more}};};
    for(int p=0;p<pages->Num();++p){auto* page=static_cast<uint8*>(pages->GetData())+p*pageProperty->GetElementSize();auto* groups=array(groupsProperty,page,256);
        for(int g=0;g<groups->Num();++g){auto* group=static_cast<uint8*>(groups->GetData())+g*groupProperty->GetElementSize();auto* pieces=array(piecesProperty,group,4096);
            const auto category=categories[p].at("Name").get<std::string>(),groupName=MenuLabel(group,groupType,"Group "+std::to_string(g+1));
            for(int i=0;i<pieces->Num();++i){const auto& soft=*reinterpret_cast<UECustom::FSoftObjectPtr*>(static_cast<uint8*>(pieces->GetData())+i*piecesProperty->GetInner()->GetElementSize());
                const auto path=RC::to_string(soft.ObjectID.GetLongPackageFName().ToString()+TEXT(".")+soft.ObjectID.GetAssetFName().ToString());
                if(path.empty()||path.front()!='/'||!seen.insert(path).second)continue;if(seen.size()>4096)throw std::runtime_error("Building menu exceeds 4096 pieces");
                // Path filtering stays cheap; the UI also filters localized
                // names/categories over the bounded menu pages it has received.
                if(!filter.empty()&&fold(path).find(filter)==std::string::npos)continue;if(matched++<offset)continue;
                if(rows.size()>=32)return response(true);
                auto name=path.substr(path.find_last_of('.')+1);auto* piece=AH::ResolveObject(RC::to_generic_string(path));
                if(piece)name=MenuLabel(piece,piece->GetClassPrivate(),name);
                rows.push_back({{"Path",path},{"Name",name},{"Type","Building"},{"CategoryId",p},{"Category",category},{"GroupId",g},{"Group",groupName},{"Icon",BuildingIcon(piece)}});
            }
        }
    }return response(false);
}
}
