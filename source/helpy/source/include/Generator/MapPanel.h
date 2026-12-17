#pragma once
#include "Generator/HelpyTextInput.h"
#include "Core/ProcessExitFuture.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/HelpyControllerInput.h"
#include "Core/MapProjection.h"
#include "Core/MapAtlas.h"
#include "Core/ModMapCacheStore.h"
#include "Core/ShareableCoordinates.h"
#include "Loader/ModOrderState.h"
#include "RegionDefinitions.h"
#include "Core/MapSpawnRequest.h"
#include "Core/MapParty.h"
#include "Core/PartyStatWire.h"
#include "Core/MapTeleportRisk.h"
#include "Core/MapOceanMask.h"
#include "Core/SpawnCatalogSearch.h"
#include "Core/BuildingMenu.h"
#include "Runtime/HelpyMapCache.h"
#include "Core/MapPresentationCache.h"
#include "Generator/HelpyRuntimePreferences.h"
#include <future>
#include "Generator/HelpyLoadingIndicator.h"
#include "Generator/SpawnToolsPanel.h"
#include "Generator/PartyMemberView.h"
#include "Generator/PlayerInventoryPanel.h"
#include "Generator/MapLayerIcons.h"
#include "Generator/HelpyWindowChrome.h"
#include "Generator/HelpyBackgrounds.h"
#include "Runtime/HostServices.h"
#include <map>
#include <fstream>
#include <chrono>
namespace PS::MapPanel {
using Json=nlohmann::json;
using Clock=std::chrono::steady_clock;
struct State {
    Json Snapshot=Json::object(),Definition=Json::object(),Building=Json::object(),Ground=Json::object(),Buildings=Json::array();
    MapProjection::Projection NativeProjection,Projection;
    MapAtlas::TabState AtlasTabs;
    bool AtlasVisible=false,ShowTransportOutlines=true,FocusPlayer=false;
    MapProjection::Viewport View;
    MapProjection::Point Center{0.5,0.5},Point{},ProbePoint{};
    float Zoom=1,Radius=300,Yaw=0;int Kind=2,Count=1,Operation=0,SpawnType=0;
    bool Permanent=false,Popup=false,ShowPlayers=true,HasPoint=false,Dragged=false,ProbeWanted=false,BuildingsWanted=false,BuildingsMore=false;
    bool NearMarker=false,TravelAction=false,CancelSent=false,ScornedEntrance=false;
    std::optional<double> ModLandingZ;
    bool BuildingBrowserOpen=false,BuildingAction=false,BuildingPick=false;
    Json Prefab=Json::object();std::string PrefabName;
    int BuildingCategory=-1;
    Json BuildingCategories=Json::array(),PlacementResult=Json::object();
    bool FitRequested=false,HoverActive=false,GroundReadSelected=false;
    Json HoverGround=Json::object();MapProjection::Point GroundReadPoint{},HoverPoint{};
    uint64_t GroundReadPending=0;Clock::time_point HoverStableAt{},NextGroundRead{},GroundReadAt{},HoverFreshUntil{};
    struct RiskSample {MapProjection::Point Point;std::string Player,Guid;Json Observation;};
    std::vector<RiskSample> RiskSamples;
    MapOceanMask::Mask Ocean;
    Json ResourceDetails=Json::object();bool ResourceDetailsWanted=false;
    bool LiveSearch=false;std::string TypedSearch;
    bool ShowLodestones=true,ShowPlaced=true,ShowResources=false,ShowAI=false,ShowChests=false;
    size_t BuildingsOffset=0,BuildingsNext=0,BuildingsSentOffset=0;
    std::string BuildingsSentQuery,SelectionName;
    Clock::time_point SearchDue{},BuildingSearchDue{};bool SearchWanted=false;
    char BuildingSearch[257]{};
    char Search[257]{};std::string Error,Status,ImageFile;
    char MarkerSearch[129]{};
    const MapFilters::Dataset* FilteredData=nullptr;uint64_t FilterRevision=0;
    std::string FilteredQuery;std::vector<size_t> FilteredMarkers;
    bool NativeFiltersRestored=false;
    ImVec2 MapPopupAnchor{},PartyContextAnchor{};
    std::string PartySelection,PartyTarget;bool PartyRecall=false,ShowParty=true,PartyDetached=false;
    HelpyWindowChrome::State PartyChrome;
    std::string PartyMoving,PartyDestination,PartyMovingGuid,PartyDestinationGuid,PartyPicking;
    MapProjection::Point PartyMapPoint{};bool PartyToMap=false,PartyConfirmWanted=false;
    bool DirectCoordsWanted=false,DirectCoordsUseZ=false;
    double DirectCoordsX=0,DirectCoordsY=0,DirectCoordsZ=0;
    char DirectCoordsText[192]{};
    std::string DirectCoordsError,DirectCoordsNotice,DirectCoordsPartyMember;
    uint64_t Generation=0,Pending=0,SpawnPending=0,ProbePending=0,BuildingsPending=0,Sequence=0x7300000000000000ull;
    Clock::time_point Next{},Requested{},ActionRequested{},ProbeRequested{},BuildingsRequested{};
    ImTextureData* Texture=nullptr;std::vector<ImTextureData*> Retired;
};
inline State Data;
// Map additions registered by mods arrive in the snapshot as "Registered", and
// declarative regions/*.json(c) definitions + WorldBuilder *.map_meta.json / map/*.png
// overlays are watched live on disk so newly added, enabled, disabled, or re-exported
// mod overlays update Helpy's map automatically without restarting.
inline uint64_t RegisteredRevision=0;
inline bool RegisteredFromLive=false;
inline uint64_t SyncedDiskRevision=0;
inline std::string RegisteredWorld;
inline std::vector<MapAreas::Marker> RegisteredMarkers;
inline bool DiskRegionsLoaded=false;
inline uint64_t DiskOverlayFingerprint=0;
inline uint64_t DiskOverlayRevision=0;
inline Clock::time_point NextDiskOverlayScan{};
inline std::vector<MapAreas::Area> DiskAreas;
inline std::vector<MapAreas::Marker> DiskMarkers;

inline std::filesystem::path ResolveAreaImagePath(std::string_view relImage,std::string_view owner={},std::string_view id={}){
    namespace fs=std::filesystem;
    std::error_code ec;
    if(ModMapCacheStore::IsVirtualImagePath(relImage)){
        return ModMapCacheStore::ResolveVirtualImage(HostServices::CacheDirectory(),relImage);
    }
    if(!relImage.empty()&&MapAreas::ImagePath(relImage)){
        const fs::path rel(std::u8string_view(reinterpret_cast<const char8_t*>(relImage.data()),relImage.size()));
        const auto ue4ssMods=HostServices::ModDirectory().parent_path();
        if(const auto primary=ue4ssMods/rel;fs::is_regular_file(primary,ec)&&!ec)return primary;
        ec.clear();
        const auto rsMods=HostServices::ModDirectory()/"mods";
        if(const auto secondary=rsMods/rel;fs::is_regular_file(secondary,ec)&&!ec)return secondary;
        ec.clear();
    }
    if(!owner.empty()&&!id.empty()){
        const auto cached=ModMapCacheStore::ImagesDir(HostServices::CacheDirectory())/ModMapCacheStore::CachedPngFilename(owner,id);
        if(fs::is_regular_file(cached,ec)&&!ec)return cached;
    }
    if(relImage.empty()||!MapAreas::ImagePath(relImage))return {};
    const fs::path rel(std::u8string_view(reinterpret_cast<const char8_t*>(relImage.data()),relImage.size()));
    return HostServices::ModDirectory().parent_path()/rel;
}

inline std::string LowerAsciiMap(std::string_view sv){
    std::string out(sv);
    std::transform(out.begin(),out.end(),out.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return out;
}

inline bool IsStockUe4ssFolder(std::string_view folderName){
    const auto low=LowerAsciiMap(folderName);
    return low=="runeschema"||low=="shared"||low=="bpmodloadermod"||low=="cheatmanagerenablermod"
        ||low=="consolecommandsmod"||low=="consoleenablermod"||low=="keybinds"||low=="linetracemod"
        ||low=="splitscreenmod"||low=="actordumpermod"||low=="uhtheadergenerator"||low=="jsbluaprofilermod";
}

inline std::string SanitizeOverlayId(std::string_view raw){
    std::string id;
    id.reserve(std::min<size_t>(raw.size(),64));
    for(unsigned char c:raw){
        if(std::isalnum(c)||c=='_'||c=='-'||c=='.')id.push_back(static_cast<char>(c));
        else if(c==' ')id.push_back('_');
        if(id.size()>=64)break;
    }
    return id.empty()?std::string("Overlay"):id;
}

inline std::string HumanizeOverlayTitle(std::string_view raw){
    std::string out;
    out.reserve(std::min<size_t>(raw.size(),64));
    bool prevSpace=true;
    for(size_t i=0;i<raw.size()&&out.size()<64;++i){
        const unsigned char c=static_cast<unsigned char>(raw[i]);
        if(c=='_'||c=='-'||c=='.'){
            if(!prevSpace){out.push_back(' ');prevSpace=true;}
            continue;
        }
        if(i>0&&std::isupper(c)&&!prevSpace&&std::islower(static_cast<unsigned char>(raw[i-1])))
            out.push_back(' ');
        out.push_back(static_cast<char>(prevSpace?std::toupper(c):c));
        prevSpace=(c==' ');
    }
    while(!out.empty()&&out.back()==' ')out.pop_back();
    return out.empty()?std::string("Mod Map"):out;
}

inline uint64_t ComputeDiskOverlayFingerprint(){
    uint64_t hash=14695981039346656037ull;
#if !defined(HELPY_PREVIEW)
    namespace fs=std::filesystem;
    const auto mix=[&](uint64_t v){hash^=v;hash*=1099511628211ull;};
    const auto mixStr=[&](std::string_view s){for(unsigned char c:s){hash^=c;hash*=1099511628211ull;}mix(0xffu);};
    const auto mixFile=[&](const fs::path& p){
        std::error_code ec;
        const auto st=fs::status(p,ec);
        if(ec||!fs::is_regular_file(st)){mix(0ull);return;}
        const auto sz=fs::file_size(p,ec);
        const auto wt=fs::last_write_time(p,ec).time_since_epoch().count();
        mix(ec?0ull:static_cast<uint64_t>(sz));
        mix(ec?0ull:static_cast<uint64_t>(wt));
    };
    const auto rsRoot=HostServices::ModDirectory();
    const auto rsMods=rsRoot/"mods";
    const auto ueMods=rsRoot.parent_path();
    mixFile(rsMods/"runeschema.txt");
    mixFile(ueMods/"mods.txt");
    const auto scanRoot=[&](const fs::path& base,bool topLevelUe){
        std::error_code ec;
        if(!fs::is_directory(base,ec)||ec)return;
        std::vector<fs::path> dirs;
        for(const auto& e:fs::directory_iterator(base,ec)){
            if(ec)break;
            if(!e.is_directory(ec)||e.is_symlink(ec))continue;
            const auto name=e.path().filename().string();
            if(name.empty()||name.front()=='.')continue;
            if(topLevelUe&&IsStockUe4ssFolder(name))continue;
            dirs.push_back(e.path());
        }
        std::sort(dirs.begin(),dirs.end());
        for(const auto& modDir:dirs){
            mixStr(modDir.filename().string());
            mixFile(modDir/"enabled.txt");
            mixFile(modDir/"mod.json");
            for(const char* sub:{"regions","map","maps"}){
                const auto subDir=modDir/sub;
                std::error_code subEc;
                if(!fs::is_directory(subDir,subEc)||subEc)continue;
                std::vector<fs::path> files;
                for(const auto& f:fs::recursive_directory_iterator(subDir,subEc)){
                    if(subEc)break;
                    if(!f.is_regular_file(subEc))continue;
                    const auto ext=LowerAsciiMap(f.path().extension().string());
                    if(ext==".json"||ext==".jsonc"||ext==".png")files.push_back(f.path());
                }
                std::sort(files.begin(),files.end());
                for(const auto& fp:files){
                    mixStr(fp.lexically_relative(modDir).generic_string());
                    mixFile(fp);
                }
            }
        }
    };
    scanRoot(rsMods,false);
    scanRoot(ueMods,true);
    hash^=ModMapCacheStore::ComputeCacheFingerprint(HostServices::CacheDirectory());
    hash*=1099511628211ull;
#endif
    return hash;
}

inline void ReloadDiskRegions(){
    DiskAreas.clear();DiskMarkers.clear();DiskRegionsLoaded=true;
#if !defined(HELPY_PREVIEW)
    namespace fs=std::filesystem;
    std::error_code ec;
    const auto rsRoot=HostServices::ModDirectory();
    const auto rsMods=rsRoot/"mods";
    const auto ueMods=rsRoot.parent_path();

    const auto isIgnoredFile=[](const std::string& lower){
        return lower.find(".example.")!=std::string::npos||lower.find(".template.")!=std::string::npos
            ||lower.find(".disabled.")!=std::string::npos||lower.ends_with(".disabled");
    };

    // Read disabled RuneSchema mod names from runeschema.txt
    std::set<std::string> disabledRsMods;
    try{
        const auto orderPath=rsMods/"runeschema.txt";
        if(fs::is_regular_file(orderPath,ec)&&!ec){
            std::ifstream in(orderPath,std::ios::binary);
            std::string content((std::istreambuf_iterator<char>(in)),{});
            for(const auto& entry:DragonWilds::ModOrderState::Parse(content)){
                if(!entry.Enabled)disabledRsMods.insert(LowerAsciiMap(entry.Name));
            }
        }
    }catch(...){}

    // Read UE4SS mods.txt configured states (used when a top-level mod lacks enabled.txt)
    std::map<std::string,bool> ueModsTxtState;
    try{
        const auto modsTxtPath=ueMods/"mods.txt";
        if(fs::is_regular_file(modsTxtPath,ec)&&!ec){
            std::ifstream in(modsTxtPath);
            std::string line;
            while(std::getline(in,line)){
                const auto first=line.find_first_not_of(" \t\r\n");
                if(first==std::string::npos||line[first]==';'||line[first]=='#')continue;
                const auto colon=line.find(':',first);
                if(colon==std::string::npos)continue;
                auto name=line.substr(first,colon-first);
                while(!name.empty()&&(name.back()==' '||name.back()=='\t'))name.pop_back();
                auto val=line.substr(colon+1);
                const auto vf=val.find_first_not_of(" \t\r\n");
                if(vf==std::string::npos||name.empty())continue;
                ueModsTxtState[LowerAsciiMap(name)]=(val[vf]!='0');
            }
        }
    }catch(...){}

    const auto isTopLevelUeModEnabled=[&](const fs::path& modDir)->bool{
        std::error_code subEc;
        const auto low=LowerAsciiMap(modDir.filename().string());
        if(low.ends_with(".disabled"))return false;
        const auto enabledTxt=modDir/"enabled.txt";
        if(fs::is_regular_file(enabledTxt,subEc)&&!subEc){
            std::ifstream in(enabledTxt);
            std::string txt;std::getline(in,txt);
            const auto first=txt.find_first_not_of(" \t\r\n");
            return first==std::string::npos||txt[first]!='0';
        }
        if(const auto it=ueModsTxtState.find(low);it!=ueModsTxtState.end())return it->second;
        return true;
    };

    struct ModCandidate{fs::path Dir;std::string Owner;std::string RelPrefix;};
    std::vector<ModCandidate> candidates;
    std::set<std::string> seenOwners;
    std::set<std::string> installedOwners;
    std::set<std::string> extraDisabledOwners;
    bool scannedAnyModRoot=false;

    if(fs::is_directory(rsMods,ec)&&!ec){
        scannedAnyModRoot=true;
        std::vector<fs::path> dirs;
        for(const auto& entry:fs::directory_iterator(rsMods,ec)){
            if(ec)break;
            if(entry.is_directory(ec)&&!entry.is_symlink(ec))dirs.push_back(entry.path());
        }
        std::sort(dirs.begin(),dirs.end());
        for(const auto& d:dirs){
            const auto owner=d.filename().string();
            const auto low=LowerAsciiMap(owner);
            if(owner.empty()||owner.front()=='.')continue;
            if(low.ends_with(".disabled")){extraDisabledOwners.insert(low.substr(0,low.size()-9));continue;}
            installedOwners.insert(low);
            if(disabledRsMods.contains(low))continue;
            if(!MapAreas::Owner(owner))continue;
            seenOwners.insert(low);
            candidates.push_back({d,owner,"RuneSchema/mods/"+owner});
        }
    }
    ec.clear();
    if(fs::is_directory(ueMods,ec)&&!ec){
        scannedAnyModRoot=true;
        std::vector<fs::path> dirs;
        for(const auto& entry:fs::directory_iterator(ueMods,ec)){
            if(ec)break;
            if(entry.is_directory(ec)&&!entry.is_symlink(ec))dirs.push_back(entry.path());
        }
        std::sort(dirs.begin(),dirs.end());
        for(const auto& d:dirs){
            const auto owner=d.filename().string();
            const auto low=LowerAsciiMap(owner);
            if(owner.empty()||owner.front()=='.'||IsStockUe4ssFolder(owner)||seenOwners.contains(low))continue;
            if(low.ends_with(".disabled")){extraDisabledOwners.insert(low.substr(0,low.size()-9));continue;}
            installedOwners.insert(low);
            if(!isTopLevelUeModEnabled(d)){extraDisabledOwners.insert(low);continue;}
            if(!MapAreas::Owner(owner))continue;
            seenOwners.insert(low);
            candidates.push_back({d,owner,owner});
        }
    }

    for(const auto& cand:candidates){
        std::vector<MapAreas::Area> modAreas;
        std::vector<MapAreas::Marker> modMarkers;

        // 1. Parse declarative regions/*.json(c)
        const auto regionsDir=cand.Dir/"regions";
        if(fs::is_directory(regionsDir,ec)&&!ec){
            std::vector<fs::path> files;
            for(const auto& file:fs::recursive_directory_iterator(regionsDir,ec)){
                if(ec)break;
                if(!file.is_regular_file(ec))continue;
                const auto ext=LowerAsciiMap(file.path().extension().string());
                if(ext!=".json"&&ext!=".jsonc")continue;
                if(isIgnoredFile(LowerAsciiMap(file.path().filename().string())))continue;
                files.push_back(file.path());
            }
            std::sort(files.begin(),files.end());
            for(const auto& file:files){
                try{
                    std::ifstream input(file,std::ios::binary);
                    if(!input)continue;
                    const auto doc=Json::parse(input,nullptr,true,true);
                    auto parsed=RegionDefinitions::ParseDocument(doc,cand.Owner);
                    for(auto& area:parsed.Areas)modAreas.push_back(std::move(area));
                    for(auto& marker:parsed.Markers)modMarkers.push_back(std::move(marker));
                }catch(const std::exception&){}
            }
        }
        ec.clear();

        // 2. Discover WorldBuilder *.map_meta.json sidecars and loose map/*.png tiles
        std::vector<fs::path> metaFiles;
        std::vector<fs::path> pngFiles;
        for(const char* sub:{"map","maps"}){
            const auto subDir=cand.Dir/sub;
            if(!fs::is_directory(subDir,ec)||ec){ec.clear();continue;}
            for(const auto& f:fs::recursive_directory_iterator(subDir,ec)){
                if(ec)break;
                if(!f.is_regular_file(ec))continue;
                const auto fnameLow=LowerAsciiMap(f.path().filename().string());
                if(isIgnoredFile(fnameLow))continue;
                if(fnameLow.ends_with(".map_meta.json"))metaFiles.push_back(f.path());
                else if(fnameLow.ends_with(".png"))pngFiles.push_back(f.path());
            }
            ec.clear();
        }
        std::sort(metaFiles.begin(),metaFiles.end());
        std::sort(pngFiles.begin(),pngFiles.end());

        for(const auto& metaPath:metaFiles){
            try{
                std::ifstream input(metaPath,std::ios::binary);
                if(!input)continue;
                const auto meta=Json::parse(input,nullptr,false,true);
                if(meta.is_discarded()||!meta.is_object())continue;
                if(!meta.contains("Min")||!meta["Min"].is_array()||meta["Min"].size()<2
                    ||!meta.contains("Max")||!meta["Max"].is_array()||meta["Max"].size()<2)continue;
                if(!meta["Min"][0].is_number()||!meta["Min"][1].is_number()
                    ||!meta["Max"][0].is_number()||!meta["Max"][1].is_number())continue;
                const double x0=meta["Min"][0].get<double>(),y0=meta["Min"][1].get<double>();
                const double x1=meta["Max"][0].get<double>(),y1=meta["Max"][1].get<double>();
                const MapAreas::Point minPt{std::min(x0,x1),std::min(y0,y1)};
                const MapAreas::Point maxPt{std::max(x0,x1),std::max(y0,y1)};
                if(!std::isfinite(minPt.X)||!std::isfinite(minPt.Y)||!std::isfinite(maxPt.X)||!std::isfinite(maxPt.Y))continue;
                if(maxPt.X-minPt.X<MapAreas::MinSize||maxPt.Y-minPt.Y<MapAreas::MinSize
                    ||maxPt.X-minPt.X>MapAreas::MaxSize||maxPt.Y-minPt.Y>MapAreas::MaxSize)continue;

                std::string fname=metaPath.filename().string();
                const std::string stem=fname.size()>14?fname.substr(0,fname.size()-14):metaPath.stem().string();
                fs::path imgFile;
                if(meta.contains("Image")&&meta["Image"].is_string()){
                    const fs::path candidateImg=metaPath.parent_path()/fs::path(meta["Image"].get<std::string>()).filename();
                    if(fs::is_regular_file(candidateImg,ec)&&!ec)imgFile=candidateImg;
                }
                if(imgFile.empty()){
                    const fs::path defaultImg=metaPath.parent_path()/(stem+".png");
                    if(fs::is_regular_file(defaultImg,ec)&&!ec)imgFile=defaultImg;
                }
                if(imgFile.empty()&&pngFiles.size()==1)imgFile=pngFiles.front();
                if(imgFile.empty())continue;

                const std::string relFromMod=imgFile.lexically_relative(cand.Dir).generic_string();
                const std::string relImage=cand.RelPrefix+"/"+relFromMod;
                if(!MapAreas::ImagePath(relImage))continue;

                std::string metaWorld(MapAreas::DefaultWorld);
                if(meta.contains("World")&&meta["World"].is_string()&&MapAreas::ObjectPath(meta["World"].get<std::string>()))
                    metaWorld=meta["World"].get<std::string>();

                int32_t metaOrder=0;
                if(meta.contains("Layer")&&meta["Layer"].is_object()&&meta["Layer"].contains("Order")&&meta["Layer"]["Order"].is_number_integer())
                    metaOrder=std::clamp(meta["Layer"]["Order"].get<int32_t>(),-1000,1000);

                // Match against an authored region in the same mod if one exists
                const auto stemId=SanitizeOverlayId(stem);
                MapAreas::Area* matched=nullptr;
                for(auto& area:modAreas){
                    if(!MapAreas::SameWorld(area.World,metaWorld))continue;
                    if(LowerAsciiMap(area.Id)==LowerAsciiMap(stemId)||LowerAsciiMap(area.Id)==LowerAsciiMap(stem)){
                        matched=&area;break;
                    }
                }
                if(!matched&&modAreas.size()==1&&MapAreas::SameWorld(modAreas[0].World,metaWorld))
                    matched=&modAreas[0];

                if(matched){
                    if(matched->Image.empty())matched->Image=relImage;
                    if(!matched->ActiveLayer())matched->Layer=MapAreas::MapLayer{"",minPt,maxPt,metaOrder};
                }else{
                    MapAreas::Area synth;
                    synth.Owner=cand.Owner;
                    synth.Id=stemId;
                    synth.Title=HumanizeOverlayTitle(stem);
                    synth.Image=relImage;
                    synth.World=metaWorld;
                    synth.Min=minPt;
                    synth.Max=maxPt;
                    if(meta.contains("MinZ")&&meta["MinZ"].is_number()&&meta.contains("MaxZ")&&meta["MaxZ"].is_number()){
                        const double z0=meta["MinZ"].get<double>(),z1=meta["MaxZ"].get<double>();
                        if(std::isfinite(z0)&&std::isfinite(z1)&&z0<z1){synth.MinZ=z0;synth.MaxZ=z1;}
                    }
                    synth.Layer=MapAreas::MapLayer{"",minPt,maxPt,metaOrder};
                    if(meta.contains("OriginWorld")&&meta["OriginWorld"].is_array()&&meta["OriginWorld"].size()==3
                        &&meta["OriginWorld"][0].is_number()&&meta["OriginWorld"][1].is_number()&&meta["OriginWorld"][2].is_number()){
                        const double ox=meta["OriginWorld"][0].get<double>(),oy=meta["OriginWorld"][1].get<double>(),oz=meta["OriginWorld"][2].get<double>();
                        if(synth.Contains({ox,oy}))synth.LandingLocation=std::array<double,3>{ox,oy,oz};
                    }
                    modAreas.push_back(std::move(synth));
                }

                // Import optional Landmarks from .map_meta.json when not already declared
                if(meta.contains("Landmarks")&&meta["Landmarks"].is_array()){
                    size_t lmIdx=0;
                    for(const auto& lm:meta["Landmarks"]){
                        if(!lm.is_object()||!lm.contains("World")||!lm["World"].is_array()||lm["World"].size()<2)continue;
                        if(!lm["World"][0].is_number()||!lm["World"][1].is_number())continue;
                        MapAreas::Marker m;
                        m.Owner=cand.Owner;
                        m.Label=lm.value("Name",std::string{});
                        m.Id=SanitizeOverlayId(m.Label.empty()?("Landmark_"+std::to_string(++lmIdx)):m.Label);
                        m.Kind=lm.value("Kind",std::string{});
                        m.World=metaWorld;
                        m.At={lm["World"][0].get<double>(),lm["World"][1].get<double>()};
                        if(lm["World"].size()>=3&&lm["World"][2].is_number())m.Z=lm["World"][2].get<double>();
                        const bool dup=std::any_of(modMarkers.begin(),modMarkers.end(),[&](const auto& ex){return LowerAsciiMap(ex.Id)==LowerAsciiMap(m.Id);});
                        if(!dup)modMarkers.push_back(std::move(m));
                    }
                }
            }catch(...){}
        }

        // 3. Auto-bind conventional map/<Id>.png or sole map/*.png when an authored region omitted "Image"
        for(auto& area:modAreas){
            if(!area.Image.empty()||pngFiles.empty())continue;
            fs::path matchedPng;
            for(const auto& png:pngFiles){
                if(LowerAsciiMap(png.stem().string())==LowerAsciiMap(area.Id)){matchedPng=png;break;}
            }
            if(matchedPng.empty()&&modAreas.size()==1&&pngFiles.size()==1)matchedPng=pngFiles.front();
            if(!matchedPng.empty()){
                const std::string relImage=cand.RelPrefix+"/"+matchedPng.lexically_relative(cand.Dir).generic_string();
                if(MapAreas::ImagePath(relImage))area.Image=relImage;
            }
        }

        // 4. Mirror discovered mod map PNGs & portable <Mod>/cache/mod-maps into Helpy's persistent Mod Map Cache
        const auto cacheDir=HostServices::CacheDirectory();
        ModMapCacheStore::ImportFromModFolderCache(cand.Dir,cacheDir);
        for(auto& area:modAreas){
            if(!area.Image.empty()&&!ModMapCacheStore::IsVirtualImagePath(area.Image)){
                const auto diskImg=ResolveAreaImagePath(area.Image,area.Owner,area.Id);
                if(!diskImg.empty())ModMapCacheStore::CopyImageIntoCacheIfNeeded(cacheDir,area.Owner,area.Id,diskImg);
            }else if(area.Image.empty()&&ModMapCacheStore::HasCachedImage(cacheDir,area.Owner,area.Id)){
                area.Image=ModMapCacheStore::VirtualImagePath(area.Owner,area.Id);
            }
        }

        for(auto& area:modAreas)if(DiskAreas.size()<MapAreas::MaxAreas)DiskAreas.push_back(std::move(area));
        for(auto& marker:modMarkers)if(DiskMarkers.size()<MapAreas::MaxMarkers)DiskMarkers.push_back(std::move(marker));
    }

    // 5. Prune uninstalled mods, persist on-disk mod maps, & merge retained Mod Map Cache entries for enabled mods only
    {
        const auto cacheDir=HostServices::CacheDirectory();
        if(scannedAnyModRoot){
            ModMapCacheStore::PruneUninstalledMods(cacheDir,installedOwners);
        }
        if(!DiskAreas.empty()||!DiskMarkers.empty()){
            ModMapCacheStore::Upsert(cacheDir,DiskAreas,DiskMarkers);
        }
        std::set<std::string> disabledOwners=disabledRsMods;
        for(const auto& [k,en]:ueModsTxtState)if(!en)disabledOwners.insert(k);
        for(const auto& k:extraDisabledOwners)disabledOwners.insert(k);
        const auto retained=ModMapCacheStore::LoadRetained(cacheDir,disabledOwners);

        for(const auto& ra:retained.Areas){
            if(scannedAnyModRoot&&!seenOwners.contains(LowerAsciiMap(ra.Owner)))continue;
            auto existing=std::find_if(DiskAreas.begin(),DiskAreas.end(),[&](const MapAreas::Area& ex){
                return LowerAsciiMap(ex.Key())==LowerAsciiMap(ra.Key());
            });
            if(existing!=DiskAreas.end()){
                if(existing->Image.empty()&&!ra.Image.empty())existing->Image=ra.Image;
                if(!existing->ActiveLayer()&&ra.ActiveLayer())existing->Layer=*ra.ActiveLayer();
            }else if(DiskAreas.size()<MapAreas::MaxAreas){
                DiskAreas.push_back(ra);
            }
        }
        for(const auto& rm:retained.Markers){
            if(scannedAnyModRoot&&!seenOwners.contains(LowerAsciiMap(rm.Owner)))continue;
            const bool dup=std::any_of(DiskMarkers.begin(),DiskMarkers.end(),[&](const MapAreas::Marker& ex){
                return LowerAsciiMap(ex.Key())==LowerAsciiMap(rm.Key());
            });
            if(!dup&&DiskMarkers.size()<MapAreas::MaxMarkers)DiskMarkers.push_back(rm);
        }
    }
#endif
}

inline void PollDiskOverlayChanges(bool force=false){
    const auto now=Clock::now();
    if(!force&&DiskRegionsLoaded&&now<NextDiskOverlayScan)return;
    NextDiskOverlayScan=now+std::chrono::milliseconds(1250);
    const uint64_t fp=ComputeDiskOverlayFingerprint();
    if(force||!DiskRegionsLoaded||fp!=DiskOverlayFingerprint){
        DiskOverlayFingerprint=fp;
        ReloadDiskRegions();
        ++DiskOverlayRevision;
    }
}

inline void SyncRegistered(bool forceDiskReload=false){
    PollDiskOverlayChanges(forceDiskReload);
    const auto world=ItemPresentation::Text(Data.Snapshot,"World");
    const auto registered=Data.Snapshot.find("Registered");
    const uint64_t liveRevision=registered!=Data.Snapshot.end()&&registered->is_object()?registered->value("Revision",uint64_t{}):0;
    const uint64_t effectiveRevision=liveRevision?liveRevision:(DiskAreas.empty()&&DiskMarkers.empty()?0ull:1ull);
    if(!forceDiskReload&&RegisteredFromLive==(liveRevision!=0)&&effectiveRevision==RegisteredRevision&&DiskOverlayRevision==SyncedDiskRevision&&world==RegisteredWorld)return;
    const bool hadAreas=!MapAtlas::Registered.empty();
    const bool liveRevisionChanged=liveRevision!=0&&(!RegisteredFromLive||liveRevision!=RegisteredRevision);
    RegisteredFromLive=liveRevision!=0;
    auto& tabs=Data.AtlasTabs;
    const auto oldKey=[](size_t tab){return MapAtlas::IsModTab(tab)?MapAtlas::ModArea(tab).Key():std::string{};};
    const auto activeKey=oldKey(tabs.Active), requestedKey=oldKey(tabs.Requested);
    RegisteredRevision=effectiveRevision;SyncedDiskRevision=DiskOverlayRevision;RegisteredWorld=world;
    MapAtlas::Registered.clear();RegisteredMarkers.clear();
#if !defined(HELPY_PREVIEW)
    const auto cacheDir=HostServices::CacheDirectory();
#else
    const std::filesystem::path cacheDir;
#endif
    if(liveRevision){
        std::vector<MapAreas::Area> allLiveAreas;
        std::vector<MapAreas::Marker> allLiveMarkers;
        std::set<std::string> liveKeys;
        for(const auto& row:registered->value("Areas",Json::array()))try{
            auto area=MapAreas::AreaFrom(row);
            // Enrich live regions (e.g. from cooked DT_*_RuneSchemaConfig) with disk/cached Image & calibrated .map_meta.json bounds
            const MapAreas::Area* diskMatch=nullptr;
            size_t sameOwnerCount=0;
            const MapAreas::Area* soleOwnerMatch=nullptr;
            for(const auto& da:DiskAreas){
                if(LowerAsciiMap(da.Owner)!=LowerAsciiMap(area.Owner)||!MapAreas::SameWorld(da.World,area.World))continue;
                ++sameOwnerCount;soleOwnerMatch=&da;
                if(LowerAsciiMap(da.Id)==LowerAsciiMap(area.Id)){diskMatch=&da;break;}
            }
            if(!diskMatch&&sameOwnerCount==1)diskMatch=soleOwnerMatch;
            if(diskMatch){
                if(area.Image.empty()&&!diskMatch->Image.empty())area.Image=diskMatch->Image;
                if(!area.ActiveLayer()&&diskMatch->ActiveLayer())area.Layer=*diskMatch->ActiveLayer();
            }
            if(area.Image.empty()&&!cacheDir.empty()&&ModMapCacheStore::HasCachedImage(cacheDir,area.Owner,area.Id)){
                area.Image=ModMapCacheStore::VirtualImagePath(area.Owner,area.Id);
            }
            allLiveAreas.push_back(area);
            // Keep both active-world areas AND custom-realm tabs retained in Helpy's Atlas during gameplay
            if(MapAtlas::Registered.size()<MapAreas::MaxAreas&&(MapAreas::SameWorld(area.World,world)||!MapAreas::SameWorld(area.World,MapAreas::DefaultWorld))){
                liveKeys.insert(LowerAsciiMap(area.Key()));
                MapAtlas::Registered.push_back(std::move(area));
            }
        }catch(const std::exception&){}
        std::set<std::string> liveMarkerKeys;
        for(const auto& row:registered->value("Markers",Json::array()))try{
            auto marker=MapAreas::MarkerFrom(row);
            allLiveMarkers.push_back(marker);
            if(RegisteredMarkers.size()<MapAreas::MaxMarkers&&(MapAreas::SameWorld(marker.World,world)||!MapAreas::SameWorld(marker.World,MapAreas::DefaultWorld))){
                liveMarkerKeys.insert(LowerAsciiMap(marker.Owner+"/"+marker.Id));
                RegisteredMarkers.push_back(std::move(marker));
            }
        }catch(const std::exception&){}
#if !defined(HELPY_PREVIEW)
        if(liveRevisionChanged){
            ModMapCacheStore::ReconcileLive(cacheDir,allLiveAreas,allLiveMarkers);
        }
#endif
    }else{
        for(const auto& area:DiskAreas)
            if((MapAreas::SameWorld(area.World,world)||!MapAreas::SameWorld(area.World,MapAreas::DefaultWorld))&&MapAtlas::Registered.size()<MapAreas::MaxAreas)MapAtlas::Registered.push_back(area);
        for(const auto& marker:DiskMarkers)
            if((MapAreas::SameWorld(marker.World,world)||!MapAreas::SameWorld(marker.World,MapAreas::DefaultWorld))&&RegisteredMarkers.size()<MapAreas::MaxMarkers)RegisteredMarkers.push_back(marker);
    }
    // Only re-fit when registered areas change the overview, not on every world name change.
    if(hadAreas||!MapAtlas::Registered.empty())Data.FitRequested=true;
    tabs.Active=MapAtlas::RestoreModTab(tabs.Active,activeKey);
    tabs.Requested=MapAtlas::RestoreModTab(tabs.Requested,requestedKey);
}
// Area images are PNGs inside the Mods folder or Mod Map Cache, decoded off the UI thread and hot-reloaded when modified on disk.
struct AreaImageState{
    ID3D11ShaderResourceView* Texture=nullptr;
    PS::ProcessExitFuture<HelpyBackgrounds::Pixels> Work;
    bool Started=false;
    std::string Error;
    int64_t WriteTime=0;
    uintmax_t FileSize=0;
    Clock::time_point NextCheck{};
};
inline std::map<std::string,AreaImageState> AreaImages;
inline ImTextureRef AreaImage(const MapAreas::Area& area){
    if(!HelpyBackgrounds::Decode||!HelpyBackgrounds::Upload)return {};
    std::string imageKey=area.Image;
#if !defined(HELPY_PREVIEW)
    if(imageKey.empty()&&ModMapCacheStore::HasCachedImage(HostServices::CacheDirectory(),area.Owner,area.Id)){
        imageKey=ModMapCacheStore::VirtualImagePath(area.Owner,area.Id);
    }
#endif
    if(imageKey.empty())return {};
    auto& state=AreaImages[imageKey];
    const auto now=Clock::now();
    if(!state.Work.valid()&&now>=state.NextCheck){
        state.NextCheck=now+std::chrono::milliseconds(1500);
        std::error_code ec;
        const auto file=ResolveAreaImagePath(imageKey,area.Owner,area.Id);
        const bool exists=!file.empty()&&std::filesystem::is_regular_file(file,ec)&&!ec;
        const int64_t wt=exists?static_cast<int64_t>(std::filesystem::last_write_time(file,ec).time_since_epoch().count()):0;
        const uintmax_t sz=exists&&!ec?std::filesystem::file_size(file,ec):0;
        if(state.Texture&&exists&&!ec&&(wt!=state.WriteTime||sz!=state.FileSize)){
            state.Texture->Release();state.Texture=nullptr;
            state.Started=false;state.Error.clear();
        }else if(!state.Error.empty()&&exists&&!ec&&(wt!=state.WriteTime||sz!=state.FileSize)){
            state.Started=false;state.Error.clear();
        }
    }
    if(state.Texture)return ImTextureRef(state.Texture);
    if(!state.Error.empty())return {};
    if(!state.Started){
        state.Started=true;
        try{
            std::error_code ec;
            const auto file=ResolveAreaImagePath(imageKey,area.Owner,area.Id);
            if(!file.empty()&&std::filesystem::is_regular_file(file,ec)&&!ec){
                state.WriteTime=static_cast<int64_t>(std::filesystem::last_write_time(file,ec).time_since_epoch().count());
                state.FileSize=ec?0:std::filesystem::file_size(file,ec);
            }
            state.Work=std::async(std::launch::async,[file,decode=HelpyBackgrounds::Decode]{
                try{return decode(file);}catch(const std::exception& error){return HelpyBackgrounds::Pixels{0,0,{},error.what()};}
            });
        }catch(const std::exception& error){state.Error=error.what();}
        return {};
    }
    if(!state.Work.valid()||state.Work.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return {};
    auto pixels=state.Work.get();
    if(!pixels.Error.empty()||pixels.Data.empty()){state.Error=pixels.Error.empty()?"The area image could not be read.":pixels.Error;return {};}
    state.Texture=HelpyBackgrounds::Upload(pixels);if(!state.Texture)state.Error="The area image could not be uploaded.";
    return state.Texture?ImTextureRef(state.Texture):ImTextureRef{};
}
inline HelpyBackgrounds::Pixels DecodeRsi3Pixels(const std::filesystem::path& file){
    std::ifstream input(file,std::ios::binary|std::ios::ate);
    if(!input)return {0,0,{},"Cooked map layer image is not accessible."};
    const auto bytes=input.tellg();
    if(bytes<16||bytes>16+2048*2048*4)return {0,0,{},"Cooked map layer image exceeds its bounds."};
    input.seekg(0);
    char magic[4]{};uint32_t w=0,h=0,sz=0;
    input.read(magic,4);input.read(reinterpret_cast<char*>(&w),4);input.read(reinterpret_cast<char*>(&h),4);input.read(reinterpret_cast<char*>(&sz),4);
    if(!input||std::string(magic,4)!="RSI3"||w<1||h<1||w>2048||h>2048||sz!=w*h*4||bytes!=static_cast<std::streamoff>(16+sz))
        return {0,0,{},"Cooked map layer image has an invalid format."};
    std::vector<unsigned char> rgba(sz);
    input.read(reinterpret_cast<char*>(rgba.data()),sz);
    if(!input)return {0,0,{},"Cooked map layer image is incomplete."};
    return {w,h,std::move(rgba),{}};
}
inline ImTextureRef LiveLayerImage(const std::string& file){
    if(file.empty()||!HelpyBackgrounds::Upload)return {};
    const std::string key="rsi3:"+file;
    auto& state=AreaImages[key];
    if(state.Texture)return ImTextureRef(state.Texture);
    if(!state.Error.empty())return {};
    if(!state.Started){
        state.Started=true;
        const std::filesystem::path path(file);
        state.Work=std::async(std::launch::async,[path]{
            try{return DecodeRsi3Pixels(path);}
            catch(const std::exception& error){return HelpyBackgrounds::Pixels{0,0,{},error.what()};}
        });
        return {};
    }
    if(!state.Work.valid()||state.Work.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return {};
    auto pixels=state.Work.get();
    if(!pixels.Error.empty()||pixels.Data.empty()){state.Error=pixels.Error.empty()?"Could not read cooked map layer.":pixels.Error;return {};}
    state.Texture=HelpyBackgrounds::Upload(pixels);
    if(!state.Texture)state.Error="Could not upload cooked map layer.";
    return state.Texture?ImTextureRef(state.Texture):ImTextureRef{};
}
inline std::string CookedLayerFile(const MapAreas::Area& area){
    const auto* layer=area.ActiveLayer();
    const auto rows=Data.Snapshot.find("MapLayers");
    if(!layer||rows==Data.Snapshot.end()||!rows->is_array())return {};
    for(const auto& row:*rows)if(ItemPresentation::Text(row,"Texture")==layer->Texture)
        return ItemPresentation::Text(row,"File");
    return {};
}
inline void ReleaseAreaImages(bool keepOverviewLayers=false){
    std::set<std::string> keep;
    if(keepOverviewLayers){
        for(const auto& area:MapAtlas::Registered){
            if(const auto file=CookedLayerFile(area);!file.empty())keep.insert("rsi3:"+file);
            if(!area.Image.empty())keep.insert(area.Image);
#if !defined(HELPY_PREVIEW)
            else if(ModMapCacheStore::HasCachedImage(HostServices::CacheDirectory(),area.Owner,area.Id))
                keep.insert(ModMapCacheStore::VirtualImagePath(area.Owner,area.Id));
#endif
        }
    }
    for(auto it=AreaImages.begin();it!=AreaImages.end();){
        if(keep.contains(it->first)){++it;continue;}
        if(it->second.Work.valid()){
            if(it->second.Work.wait_for(std::chrono::seconds(0))!=std::future_status::ready){++it;continue;}
            try{(void)it->second.Work.get();}catch(...){}
        }
        if(it->second.Texture)it->second.Texture->Release();
        it=AreaImages.erase(it);
    }
}
inline const MapAreas::Area* RegisteredAreaAt(MapProjection::Point point){
    const auto tab=MapAtlas::ModTabAt(point,Data.AtlasTabs.Active,RegisteredWorld);
    return MapAtlas::IsModTab(tab)?&MapAtlas::ModArea(tab):nullptr;
}
inline std::function<ImTextureRef()> LoadScornedArtwork;

inline void ImportPrefab(){
    wchar_t file[32768]{};OPENFILENAMEW dialog{sizeof(dialog)};dialog.hwndOwner=GetActiveWindow();dialog.lpstrFile=file;dialog.nMaxFile=32768;dialog.lpstrFilter=L"RSDW Builder export (*.json)\0*.json\0\0";dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST;
    if(!GetOpenFileNameW(&dialog))return;
    try{const std::filesystem::path path(file);if(std::filesystem::file_size(path)>1024*1024)throw std::runtime_error("Prefab export exceeds 1 MiB");
        std::ifstream input(path,std::ios::binary);if(!input)throw std::runtime_error("Cannot read prefab export");auto document=Json::parse(input);
        MapSpawnRequest::Prefab(Data.Projection,Data.Point,document,"validation",Data.Yaw,Data.Generation,0);
        Data.Prefab=std::move(document);Data.PrefabName=path.filename().string();Data.Building=Json::object();Data.Error.clear();
    }catch(const std::exception& error){Data.Error=error.what();}
}
inline bool RiskOverlayActive(){return Data.Operation==2||!Data.PartyPicking.empty()||Data.PartyConfirmWanted;}
inline std::pair<std::string,std::string> RiskIdentity(){
    const auto path=!Data.PartyPicking.empty()?Data.PartyPicking:Data.PartyConfirmWanted?Data.PartyMoving:Data.Operation==2?SpawnToolsPanel::SelectedPlayer:std::string{};
    if(const auto* row=MapParty::Find(Data.Snapshot,path))return {path,ItemPresentation::Text(*row,"Guid")};return {path,{}};
}
inline std::vector<std::string> WikiNames(){std::vector<std::string> out;const auto& data=HelpyMapCache::Current().Data;if(data)for(const auto& category:data->Categories)out.push_back(category.Name);return out;}
inline void SaveNativeFilters(){auto& filters=HelpyMapCache::Current().Filters;filters.Players=Data.ShowPlayers;filters.Lodestones=Data.ShowLodestones;filters.Placements=Data.ShowPlaced;filters.Resources=Data.ShowResources;filters.AI=Data.ShowAI;filters.Chests=Data.ShowChests;HelpyMapCache::SaveFilters();Data.Next={};}
inline void Filters(){
    auto& cache=HelpyMapCache::Current();const auto& theme=HelpyImGuiTheme::Current;
    if(HelpyImGuiTheme::SoftButton("Filters..."))ImGui::OpenPopup("Map filters");
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapFiltersButton=HelpyPreviewHooks::LastRect();
#endif
    ImGui::SetNextWindowSizeConstraints({theme.X(300),0},{std::max(theme.X(300),ImGui::GetIO().DisplaySize.x-theme.X(32)),ImGui::GetIO().DisplaySize.y-theme.Y(24)});
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(),ImGuiCond_Always,{.5f,.5f});
    if(!ImGui::BeginPopup("Map filters"))return;
    HelpyImGuiTheme::BeginPanel("##filter-body",{theme.X(330),std::max(theme.Y(120),ImGui::GetIO().DisplaySize.y-theme.Y(160))},false);
    bool changed=false;
    ImGui::SeparatorText("Cached map layers");
    changed|=HelpyImGuiTheme::Toggle("Show cached locations",&cache.Filters.ShowCached);
    if(cache.Data){
        if(ImGui::SmallButton("Show all")){cache.Filters.ShowCached=true;cache.Filters.Hidden.clear();changed=true;}ImGui::SameLine();
        if(ImGui::SmallButton("Hide all")){for(const auto& category:cache.Data->Categories)cache.Filters.Hidden.insert(category.Key);changed=true;}
        HelpyImGuiTheme::BeginPanel("##map-filter-list",{theme.X(320),std::min(theme.Y(190),ImGui::GetIO().DisplaySize.y*.22f)},true);
        size_t at=0;while(at<cache.Data->Categories.size()){
            const auto& first=cache.Data->Categories[at];size_t end=at;while(end<cache.Data->Categories.size()&&cache.Data->Categories[end].Group==first.Group)++end;
            bool all=true;size_t total=0;for(size_t i=at;i<end;++i){all=all&&!cache.Filters.Hidden.contains(cache.Data->Categories[i].Key);total+=cache.Data->Categories[i].Count;}
            ImGui::PushID(first.Group.c_str());
            if(ImGui::Checkbox("##all",&all)){for(size_t i=at;i<end;++i){const auto& key=cache.Data->Categories[i].Key;if(all)cache.Filters.Hidden.erase(key);else cache.Filters.Hidden.insert(key);}changed=true;}
            ImGui::SameLine();
            MapLayerIcons::Inline(first.Group);
#if defined(HELPY_PREVIEW)
            if(HelpyPreviewHooks::MapForceGroupsOpen)ImGui::SetNextItemOpen(true,ImGuiCond_Always);
#endif
            const bool expanded=ImGui::TreeNode("##group","%s (%zu)",first.GroupLabel.c_str(),total);
            if(expanded){for(size_t i=at;i<end;++i){const auto& category=cache.Data->Categories[i];if(!MapFilters::Matches(MapFilters::Fold(category.Name+" "+category.GroupLabel),Data.MarkerSearch))continue;
                bool show=!cache.Filters.Hidden.contains(category.Key);const auto label=category.Name+" ("+std::to_string(category.Count)+")";
                ImGui::PushID(category.Key.c_str());if(ImGui::Checkbox("##visible",&show)){if(show)cache.Filters.Hidden.erase(category.Key);else cache.Filters.Hidden.insert(category.Key);changed=true;}
#if defined(HELPY_PREVIEW)
                HelpyPreviewHooks::MapCategoryControls[category.Key]=HelpyPreviewHooks::LastRect();
#endif
                ImGui::SameLine();const auto side=theme.Y(20);const auto at=ImGui::GetCursorScreenPos();MapLayerIcons::Resource(HelpyGlyphs::Resource(category.Group,MapFilters::Fold(category.Name)),category.Name,{at.x+side*.5f,at.y+side*.5f},side);ImGui::Dummy({side,side});ImGui::SameLine();ImGui::TextUnformatted(label.c_str());ImGui::PopID();
            }ImGui::TreePop();}ImGui::PopID();at=end;
        }PS::HelpyImGuiTheme::EndPanel();
        changed|=HelpyImGuiTheme::Toggle("Update after confirmed game patches",&cache.Filters.UpdateAfterGamePatch);
        if(ImGui::TreeNode("Cache details")){
            ImGui::TextWrapped("Reference data: %s. Cached for %s. No timed online polling.",cache.Data->Built.c_str(),cache.CachedBuild.empty()?"unconfirmed build":cache.CachedBuild.c_str());
            ImGui::TextWrapped("%s",MapFilters::Credit);ImGui::TextLinkOpenURL("Data source",MapFilters::SourceUrl);ImGui::SameLine();ImGui::TextLinkOpenURL("Licence",MapFilters::LicenseUrl);
            ImGui::TextWrapped("Reference locations, not live resource availability.");ImGui::TreePop();
        }
    }else ImGui::TextWrapped("Use Download Initial Assets on the splash or in Settings > Updates & runtime > Initial assets.");
    ImGui::BeginDisabled(HelpyWikiIcons::Busy()||!cache.Data);if(HelpyImGuiTheme::SoftButton("Download wiki pictures & journals"))HelpyWikiIcons::Start(WikiNames(),cache.CachedBuild);ImGui::EndDisabled();
    if(!HelpyWikiIcons::Status().empty())ImGui::TextWrapped("%s",HelpyWikiIcons::Status().c_str());
    ImGui::SeparatorText("Loaded game areas");
    bool nativeChanged=HelpyImGuiTheme::Toggle("Players",&Data.ShowPlayers);ImGui::SameLine();nativeChanged|=HelpyImGuiTheme::Toggle("Lodestones",&Data.ShowLodestones);
    nativeChanged|=HelpyImGuiTheme::Toggle("RuneSchema placements",&Data.ShowPlaced);
    nativeChanged|=HelpyImGuiTheme::Toggle("Placed chests / storage (loaded)",&Data.ShowChests);
    nativeChanged|=HelpyImGuiTheme::Toggle("Loaded resources",&Data.ShowResources);ImGui::SameLine();nativeChanged|=HelpyImGuiTheme::Toggle("AI spawn points",&Data.ShowAI);
    changed|=HelpyImGuiTheme::Toggle("Observe nodes near party members",&cache.Filters.ObserveNearbyResources);
    float resourceRadius=static_cast<float>(cache.Filters.ResourceRadiusMetres);ImGui::SetNextItemWidth(theme.X(260));
    if(ImGui::SliderFloat("Observation radius",&resourceRadius,25,2000,"%.0f m",ImGuiSliderFlags_Logarithmic)){cache.Filters.ResourceRadiusMetres=resourceRadius;changed=true;Data.Next={};}
    ImGui::TextWrapped("Loaded resources only, near any connected member. Native availability is measured; a countdown is shown only with a verified deadline. Beds, players or buildings may delay respawn.");
    if(nativeChanged)SaveNativeFilters();
    ImGui::TextWrapped("Loaded areas vs. cached world references. Search applies to both.");
    if(changed)HelpyMapCache::SaveFilters();
    PS::HelpyImGuiTheme::EndPanel();
    if(HelpyImGuiTheme::SoftButton("Done"))ImGui::CloseCurrentPopup();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapFiltersClose=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndPopup();
}
inline void ReadGround(MapProjection::Point point,bool selected){
    const auto now=Clock::now();if(now<Data.NextGroundRead||SpawnToolRequests::IsWaiting()||!SpawnToolRequests::IsAvailable())return;
    const auto id=++Data.Sequence;Data.NextGroundRead=now+std::chrono::milliseconds(150);
    const auto [player,guid]=RiskIdentity();
    if(SpawnToolRequests::SubmitMapGround({{"RequestId",id},{"Generation",Data.Generation},{"RiskPlayer",player},{"RiskGuid",guid},{"TargetLocation",{{"X",point.X},{"Y",point.Y}}}})){
        Data.GroundReadPending=id;Data.GroundReadPoint=point;Data.GroundReadSelected=selected;Data.GroundReadAt=now;
    }
}
inline void Reap(){if(Data.Texture&&Data.Texture->Status==ImTextureStatus_OK&&Data.Texture->Pixels!=nullptr)Data.Texture->DestroyPixels();for(auto it=Data.Retired.begin();it!=Data.Retired.end();){auto* texture=*it;if(!texture){it=Data.Retired.erase(it);continue;}if(texture->Status==ImTextureStatus_WantDestroy&&texture->BackendUserData==nullptr)texture->SetStatus(ImTextureStatus_Destroyed);if(texture->Status!=ImTextureStatus_Destroyed){++it;continue;}ImGui::UnregisterUserTexture(texture);IM_DELETE(texture);it=Data.Retired.erase(it);}}
inline PS::ProcessExitFuture<void> MapCacheWriter;
// Release after the renderer, while its ImGui context still owns the records.
inline void Shutdown(){
    if(MapCacheWriter.valid())try{MapCacheWriter.get();}catch(...){}
    if(Data.Texture)Data.Retired.push_back(Data.Texture);
    for(auto* texture:Data.Retired){ImGui::UnregisterUserTexture(texture);IM_DELETE(texture);}
    Data={};
}
inline void TrimMemory(bool keepMinimapLayers)noexcept{
    if(MapCacheWriter.valid())return;
    ReleaseAreaImages(keepMinimapLayers);
    if(Data.Texture){
        Data.Texture->SetStatus(ImTextureStatus_WantDestroy);
        Data.Retired.push_back(Data.Texture);
        Data.Texture=nullptr;
    }
    Data.ImageFile.clear();
    Data.Ocean={};
    Data.Buildings=Json::array();
    Data.BuildingCategories=Json::array();
    std::vector<size_t>().swap(Data.FilteredMarkers);
    Data.FilteredData=nullptr;
    Data.FilterRevision=0;
    std::vector<State::RiskSample>().swap(Data.RiskSamples);
    if(!keepMinimapLayers){
        Data.Snapshot=Json::object();
        Data.NativeProjection=Data.Projection={};
        Data.Next={};
    }
    Reap();
}
inline void LoadImage(const Json& image,bool remember=true){
    const auto file=ItemPresentation::Text(image,"File");if(file.empty()||file==Data.ImageFile||ItemPresentation::Text(image,"Status")!="Ready")return;
    std::ifstream input(std::filesystem::path(file),std::ios::binary|std::ios::ate);if(!input)throw std::runtime_error("Native map image is not accessible");
    const auto bytes=input.tellg();if(bytes<16||bytes>16+2048*2048*4)throw std::runtime_error("Native map image exceeds its bounds");
    input.seekg(0);char magic[4]{};uint32_t width=0,height=0,size=0;input.read(magic,4);input.read(reinterpret_cast<char*>(&width),4);input.read(reinterpret_cast<char*>(&height),4);input.read(reinterpret_cast<char*>(&size),4);
    if(!input||std::string(magic,4)!="RSI3"||width<1||height<1||width>2048||height>2048||size!=width*height*4||bytes!=static_cast<std::streamoff>(16+size))throw std::runtime_error("Native map image has an invalid format");
    std::vector<unsigned char> pixels(size);input.read(reinterpret_cast<char*>(pixels.data()),size);if(!input)throw std::runtime_error("Native map image is incomplete");
    Data.Ocean=MapOceanMask::Mask::Build(pixels,int(width),int(height));
    auto* texture=IM_NEW(ImTextureData)();texture->Create(ImTextureFormat_RGBA32,width,height);std::memcpy(texture->GetPixels(),pixels.data(),size);texture->UseColors=true;texture->RefCount=1;texture->SetStatus(ImTextureStatus_WantCreate);ImGui::RegisterUserTexture(texture);
    if(Data.Texture){Data.Texture->SetStatus(ImTextureStatus_WantDestroy);Data.Retired.push_back(Data.Texture);}Data.Texture=texture;Data.ImageFile=file;
#if !defined(HELPY_PREVIEW)
    if(remember&&width>=64&&height>=64&&ItemPresentation::Text(Data.Snapshot,"World").starts_with("/Game/")
        &&Data.NativeProjection.Valid()&&!MapCacheWriter.valid()&&HelpyRuntimePreferences::IconCacheLimitMB.load()>0){
        const auto cache=HostServices::CacheDirectory()/"item-icons";const auto projection=Data.NativeProjection.ToJson();
        MapCacheWriter=std::async(std::launch::async,[cache,projection,file]{MapPresentationCache::Capture(cache,projection,std::filesystem::path(file));});
    }
#else
    (void)remember;
#endif
}
// A refresh may arrive while assets are streaming. Keep the last presentation
// together, but never retain permissions, players or actionable markers on failure.
inline void MapRefreshFailed(std::string message){
    for(const auto key:{"Players","Markers","MarkersScanning","CanBuildAndTeleport","RemoteSelfTeleport","ScornedTravel","PartyTravelVersion"})
        Data.Snapshot.erase(key);
    Data.Error=std::move(message);
}
inline void ApplyMapSnapshot(Json next){
    const auto world=ItemPresentation::Text(next,"World");
    const auto prior=ItemPresentation::Text(Data.Snapshot,"World");
    if(!world.empty()&&!MapAreas::SameWorld(world,prior.empty()?MapAreas::DefaultWorld:prior)){
        Data.Snapshot=Json{{"World",world}};
        Data.NativeProjection=Data.Projection={};
        Data.HasPoint=Data.ProbeWanted=false;
        Data.Ground=Json::object();
        Data.FitRequested=true;
        MapAtlas::SyncLiveRegions(Json::array(),Data.AtlasTabs,true);
    }
    const auto error=ItemPresentation::Text(next,"Error");
    if(!error.empty())return MapRefreshFailed(error);
    const auto alignment=MapProjection::Projection::From(next.value("Projection",Json::object()));
    if(!alignment.Valid())return MapRefreshFailed("The game did not provide valid map alignment");
    const auto image=next.find("Image");
    if(image==next.end()||ItemPresentation::Text(*image,"Status")!="Ready"||ItemPresentation::Text(*image,"File").empty()){
        // Pending pixels need not suspend live player/marker updates on the same map.
        if(!Data.Texture||!Data.NativeProjection.Valid()||Data.NativeProjection.ToJson()!=alignment.ToJson()||!Data.Snapshot.contains("Image"))
            return MapRefreshFailed("Waiting for the game to finish loading map artwork.");
        next["Image"]=Data.Snapshot.at("Image");
    }
    for(const auto key:{"MarkersScanning","ScornedTravel","CachedMapReference","CanBuildAndTeleport","NativeFloorActive","RemoteSelfTeleport"})
        if(next.contains(key)&&!next[key].is_boolean())next.erase(key);
    if(next.contains("PartyTravelVersion")&&!next["PartyTravelVersion"].is_number_integer())next.erase("PartyTravelVersion");
    if(auto reg=next.find("Registered");reg!=next.end()&&(!reg->is_object()||!reg->contains("Revision")||!(*reg)["Revision"].is_number_integer()))
        next.erase(reg);
    for(const auto key:{"Markers","Players","MapLayers"}){
        auto rows=next.find(key);
        if(rows==next.end())continue;
        if(!rows->is_array()){next.erase(rows);continue;}
        auto& list=rows->get_ref<Json::array_t&>();
        std::erase_if(list,[key](const Json& row){
            if(!row.is_object())return true;
            for(const auto field:{"Managed","IsLocal","NativeFloorActive"})
                if(row.contains(field)&&!row[field].is_boolean())return true;
            for(const auto field:{"Priority","ZOrder"})
                if(row.contains(field)&&!row[field].is_number_integer())return true;
            if(std::string_view(key)!="Markers")return false;
            const auto loc=row.find("Location");
            return loc==row.end()||!loc->is_array()||loc->size()<2||!(*loc)[0].is_number()||!(*loc)[1].is_number();
        });
    }
    // LoadImage captures the world and projection for the background cache writer.
    // Move the prior values back if the new file cannot be read.
    Data.Snapshot.swap(next);
    const auto oldAlignment=Data.NativeProjection;
    Data.NativeProjection=alignment;
    try{LoadImage(Data.Snapshot.at("Image"));Data.Error.clear();}
    catch(const std::exception& failure){
        Data.Snapshot.swap(next);
        Data.NativeProjection=oldAlignment;
        MapRefreshFailed(failure.what());
    }
}
inline void Poll(){
    if(MapCacheWriter.valid()&&MapCacheWriter.wait_for(std::chrono::seconds(0))==std::future_status::ready)try{MapCacheWriter.get();}catch(const std::exception& error){Data.Error=error.what();}
    Reap();if(Data.Texture&&Data.Texture->Status==ImTextureStatus_OK&&Data.Texture->Pixels)Data.Texture->DestroyPixels();
    const auto generation=SpawnToolRequests::CurrentGeneration();const auto now=Clock::now();
    if(generation!=Data.Generation){MapAtlas::SyncLiveRegions(Json::array(),Data.AtlasTabs,true);}
    if(generation!=Data.Generation){Data.RiskSamples.clear();Data.GroundReadPending=0;Data.HoverActive=false;Data.HoverGround=Json::object();Data.NextGroundRead={};Data.View={};Data.FitRequested=false;Data.BuildingAction=Data.BuildingBrowserOpen=false;Data.PlacementResult=Json::object();Data.BuildingCategories=Json::array();Data.BuildingCategory=-1;}
    if(generation!=Data.Generation){Data.PartyMoving.clear();Data.PartyDestination.clear();Data.PartyPicking.clear();Data.PartyConfirmWanted=false;Data.PartySelection.clear();Data.PartyTarget.clear();Data.DirectCoordsPartyMember.clear();Data.Generation=generation;Data.Pending=Data.SpawnPending=Data.ProbePending=Data.BuildingsPending=0;Data.Snapshot=Json::object();Data.NativeProjection=Data.Projection={};Data.Definition=Data.Building=Data.Ground=Json::object();Data.Buildings=Json::array();Data.ProbeWanted=Data.BuildingsWanted=Data.HasPoint=false;Data.Next={};Data.Popup=false;Data.Error.clear();Data.Status.clear();Data.Center={0.5,0.5};Data.Zoom=1;Data.TravelAction=Data.CancelSent=false;}
    if (MapAtlas::SyncLiveRegions(MapAreas::SameWorld(ItemPresentation::Text(Data.Snapshot,"World"), MapAreas::DefaultWorld)
            ? Data.Snapshot.value("LiveRegions",Json::array()) : Json::array(), Data.AtlasTabs) && Data.AtlasTabs.Active!=MapAtlas::OverviewTab) Data.FitRequested=true;
    static uint64_t mapRevision=UINT64_MAX;static Json cachedMap=Json::object();
    if(mapRevision!=MapPresentationCache::Revision.load()){
        mapRevision=MapPresentationCache::Revision.load();
        try{
            cachedMap=MapPresentationCache::Reference(HostServices::CacheDirectory()/"item-icons");
            if(!cachedMap.empty()&&cachedMap.value("Bytes",uint64_t{0})<16ull+64ull*64ull*4ull)cachedMap=Json::object();
        }catch(const std::exception& error){cachedMap=Json::object();Data.Error=error.what();}
    }
    const auto useCachedMap=[&]{
        const auto world=ItemPresentation::Text(Data.Snapshot,"World");
        if(!cachedMap.empty()&&(!Data.NativeProjection.Valid()||!Data.Texture)&&
           (world.empty()||MapAreas::SameWorld(world,MapAreas::DefaultWorld))){
        LoadImage(cachedMap["Image"],false);
        Data.NativeProjection=MapProjection::Projection::From(cachedMap["Projection"]);Data.Snapshot["Projection"]=cachedMap["Projection"];Data.Snapshot["Image"]=cachedMap["Image"];Data.Snapshot["CachedMapReference"]=true;
    }};
    static Clock::time_point cacheRetry{};
    if(now>=cacheRetry)try{useCachedMap();}
    catch(const std::exception& error){Data.Error=error.what();cacheRetry=now+std::chrono::seconds(2);}
    Json receipt;
    const auto& live=SpawnToolsPanel::UiSnapshot;
    if(Data.Snapshot.contains("Players")&&live.contains("Players"))PartyStatWire::Merge(Data.Snapshot["Players"],live["Players"],PartyMemberView::Now());
    if(Data.GroundReadPending&&live.contains("MapGround")&&live["MapGround"].is_object()){
        const auto& ground=live["MapGround"];
        if(ground.value("Generation",uint64_t{})==Data.Generation&&ground.value("RequestId",uint64_t{})==Data.GroundReadPending){
            if(ground.contains("LandingRisk")){Data.RiskSamples.push_back({Data.GroundReadPoint,ground.value("RiskPlayer",std::string{}),ground.value("RiskGuid",std::string{}),ground});if(Data.RiskSamples.size()>64)Data.RiskSamples.erase(Data.RiskSamples.begin());}
            if(Data.GroundReadSelected&&Data.Point.X==Data.GroundReadPoint.X&&Data.Point.Y==Data.GroundReadPoint.Y)Data.Ground=ground;
            else if(!Data.GroundReadSelected&&Data.HoverActive&&Data.HoverPoint.X==Data.GroundReadPoint.X&&Data.HoverPoint.Y==Data.GroundReadPoint.Y){Data.HoverGround=ground;Data.HoverFreshUntil=now+std::chrono::seconds(2);}
            Data.GroundReadPending=0;
        }
    }
    if(Data.GroundReadPending&&now-Data.GroundReadAt>std::chrono::seconds(4)){Data.GroundReadPending=0;Data.NextGroundRead=now+std::chrono::seconds(1);}
    if(Data.SpawnPending&&live.value("_RequestId",uint64_t{})==Data.SpawnPending&&live.contains("MapPoint"))Data.Ground=live["MapPoint"];
    if(Data.SpawnPending&&SpawnToolRequests::TakeCompleted(Data.SpawnPending,receipt)){Data.SpawnPending=0;Data.TravelAction=false;Data.Status=ItemPresentation::Text(receipt,"Status");if(receipt.contains("MapPoint"))Data.Ground=receipt["MapPoint"];if(Data.BuildingAction)Data.PlacementResult=receipt.value("SpawnResult",Json{{"Active",false},{"Error",Data.Status}});Data.Next={};}
    if(Data.ProbePending&&SpawnToolRequests::TakeCompleted(Data.ProbePending,receipt)){Data.ProbePending=0;if(Data.Point.X==Data.ProbePoint.X&&Data.Point.Y==Data.ProbePoint.Y)Data.Ground=receipt.value("MapPoint",Json{{"GroundAvailable",false},{"Error",ItemPresentation::Text(receipt,"Status")}});}
    if(Data.BuildingsPending&&SpawnToolRequests::TakeCompleted(Data.BuildingsPending,receipt)){
        Data.BuildingsPending=0;
        if(receipt.contains("MapBuildings")&&receipt["MapBuildings"].is_object()){
            const auto& page=receipt["MapBuildings"];if(!Data.BuildingsSentOffset)Data.Buildings=Json::array();
            if(page.contains("Rows")&&page["Rows"].is_array())for(const auto& row:page["Rows"])if(row.is_object()&&Data.Buildings.size()<4096)Data.Buildings.push_back(row);
            Data.BuildingsNext=page.value("NextOffset",size_t{});Data.BuildingsMore=page.value("HasMore",false);
            if(page.contains("Categories")&&page["Categories"].is_array())Data.BuildingCategories=page["Categories"];
            if(Data.BuildingsMore&&Data.BuildingBrowserOpen){Data.BuildingsOffset=Data.BuildingsNext;Data.BuildingsWanted=true;}
        }else Data.Error=ItemPresentation::Text(receipt,"Status");
    }
    if(Data.Pending&&SpawnToolRequests::TakeCompleted(Data.Pending,receipt)){
        Data.Pending=0;
        if(receipt.contains("MapSnapshot")&&receipt["MapSnapshot"].is_object()){
            ApplyMapSnapshot(std::move(receipt["MapSnapshot"]));
        }else MapRefreshFailed("Map data is unavailable. Install the matching RuneSchema Map bridge and load a world.");
    }
    if(Data.Pending&&now-Data.Requested>std::chrono::seconds(15)){Data.Pending=0;MapRefreshFailed("Map refresh timed out. Retrying automatically.");}
    if(Data.ProbePending&&now-Data.ProbeRequested>std::chrono::seconds(15)){Data.ProbePending=0;Data.Error="Coordinate lookup timed out. Select the point again.";}
    if(Data.BuildingsPending&&now-Data.BuildingsRequested>std::chrono::seconds(15)){Data.BuildingsPending=0;Data.Error="Building menu lookup timed out. Search again to retry.";}
    if(Data.SpawnPending&&now-Data.ActionRequested>std::chrono::seconds(100)){Data.SpawnPending=0;Data.Status="The action has not confirmed completion. Check the game before retrying.";if(Data.BuildingAction)Data.PlacementResult={{"Active",false},{"Error",Data.Status}};}
    if(!SpawnToolRequests::IsAvailable()||SpawnToolRequests::IsWaiting()||Data.Pending||Data.SpawnPending||Data.ProbePending||Data.BuildingsPending)return;
    if(Data.Operation!=2&&Data.ProbeWanted){const auto id=++Data.Sequence;if(SpawnToolRequests::TrySubmit({{"Action","MapProbe"},{"NearMarker",Data.NearMarker},{"_Source","HelpyMap"},{"_RequestId",id},{"TargetLocation",{{"X",Data.Point.X},{"Y",Data.Point.Y}}}})){Data.ProbePoint=Data.Point;Data.ProbePending=id;Data.ProbeRequested=now;Data.ProbeWanted=false;}return;}
    if(Data.Operation==1&&Data.BuildingsWanted&&now>=Data.BuildingSearchDue){const auto id=++Data.Sequence;if(SpawnToolRequests::TrySubmit({{"Action","MapBuildings"},{"_Source","HelpyMap"},{"_RequestId",id},{"Query",""},{"Offset",Data.BuildingsOffset}})){Data.BuildingsPending=id;Data.BuildingsSentQuery="";Data.BuildingsSentOffset=Data.BuildingsOffset;Data.BuildingsRequested=now;Data.BuildingsWanted=false;}return;}
    if(!Data.Popup&&now>=Data.Next){
        const auto id=++Data.Sequence;Data.Next=now+std::chrono::milliseconds(1500);
        const auto& options=HelpyMapCache::Current().Filters;
        Json request={{"Action","MapSnapshot"},{"Lodestones",Data.ShowLodestones},{"Placements",Data.ShowPlaced},{"Resources",Data.ShowResources},{"AI",Data.ShowAI},{"Chests",Data.ShowChests},{"ObserveNearbyResources",options.ObserveNearbyResources},{"ResourceRadiusMetres",options.ResourceRadiusMetres},{"_Source","HelpyMap"},{"_RequestId",id}};
        if(SpawnToolRequests::TrySubmit(std::move(request))){Data.Pending=id;Data.Requested=now;}
    }
}
inline void BuildingBrowser(){
    const auto& t=HelpyImGuiTheme::Current;const auto screen=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(t.X(960),screen.x-t.X(32)),std::min(t.Y(650),screen.y-t.Y(32))),ImGuiCond_Appearing);
    bool open=true;
    if(!HelpyImGuiTheme::BeginCenteredModal("Building menu",&open,ImGuiWindowFlags_NoSavedSettings)){Data.BuildingBrowserOpen=false;return;}
    Data.BuildingBrowserOpen=true;
    ImGui::TextDisabled("Game building menu");
    ImGui::SetNextItemWidth(-1);HelpyTextInput::InputTextWithHint("##building-menu-search","Search pieces, categories or groups...",Data.BuildingSearch,sizeof(Data.BuildingSearch));
    if(Data.BuildingsPending||Data.BuildingsWanted)ImGui::TextDisabled("Loading menu... %zu pieces received",Data.Buildings.size());
    else ImGui::TextDisabled("%zu pieces",Data.Buildings.size());
    const float body=std::max(t.Y(80),ImGui::GetContentRegionAvail().y-ImGui::GetFrameHeightWithSpacing()*2-t.Y(12));
    if(HelpyImGuiTheme::BeginPanel("##building-categories",ImVec2(t.X(150),body),true)){
        if(ImGui::Selectable("All categories",Data.BuildingCategory<0))Data.BuildingCategory=-1;
        for(const auto& category:Data.BuildingCategories){
            const auto id=category.value("Id",-1);const auto name=ItemPresentation::Text(category,"Name"),icon=ItemPresentation::Text(category,"Icon");ImGui::PushID(id);
            const auto a=ImGui::GetCursorScreenPos();const float iconSize=t.Y(18),labelWidth=std::max(1.0f,ImGui::GetContentRegionAvail().x-t.X(28));
            const float height=std::max(t.Y(28),ImGui::CalcTextSize(name.c_str(),nullptr,false,labelWidth).y+t.Y(6));
            if(ImGui::Selectable("##category",Data.BuildingCategory==id,ImGuiSelectableFlags_None,ImVec2(0,height)))Data.BuildingCategory=id;
            if(!icon.empty())ItemIconCache::Draw(icon,ImVec2(a.x,a.y+(height-iconSize)*.5f),ImVec2(a.x+iconSize,a.y+(height+iconSize)*.5f),true);
            ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(a.x+t.X(25),a.y+t.Y(3)),ImGui::GetColorU32(t.text),name.c_str(),nullptr,labelWidth);
            ImGui::PopID();
        }
    }PS::HelpyImGuiTheme::EndPanel();ImGui::SameLine();
    if(HelpyImGuiTheme::BeginPanel("##building-grid",ImVec2(0,body),true)){
        const float width=ImGui::GetContentRegionAvail().x;const int columns=std::max(1,static_cast<int>((width+t.X(8))/(t.X(132)+t.X(8))));
        const float cardWidth=std::max(1.0f,(width-t.X(8)*(columns-1))/columns);size_t shown=0;
        for(const auto& row:Data.Buildings){if(!BuildingMenu::Matches(row,Data.BuildingSearch,Data.BuildingCategory))continue;
            if(shown%columns)ImGui::SameLine(0,t.X(8));
            const auto path=ItemPresentation::Text(row,"Path"),name=ItemPresentation::Text(row,"Name");ImGui::PushID(path.c_str());
            const auto start=ImGui::GetCursorScreenPos();const bool selected=path==ItemPresentation::Text(Data.Building,"Path");
            ImGui::PushStyleColor(ImGuiCol_Header,selected?t.selection:t.panelAlt);
            if(ImGui::Selectable("##piece",selected,ImGuiSelectableFlags_None,ImVec2(cardWidth,t.Y(116)))){Data.Building=row;Data.Prefab=Json::object();Data.PrefabName.clear();}
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::BuildingCards[path]=HelpyPreviewHooks::LastRect();
#endif
            const bool hovered=ImGui::IsItemHovered();ImGui::PopStyleColor();
            const float icon=std::min(t.Y(56),cardWidth-t.X(16));const ImVec2 a(start.x+(cardWidth-icon)*.5f,start.y+t.Y(7)),b(a.x+icon,a.y+icon);
            if(!ItemIconCache::Draw(ItemPresentation::Text(row,"Icon"),a,b,true))HelpyImGuiTheme::DrawIcon(HelpyImGuiTheme::Icon::Building,ImVec2((a.x+b.x)*.5f,(a.y+b.y)*.5f),icon*.6f,t.textDisabled);
            ImGui::GetWindowDrawList()->AddRect(start,ImVec2(start.x+cardWidth,start.y+t.Y(116)),ImGui::GetColorU32(selected?t.accent:t.border),t.X(5));
            ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(start.x+t.X(7),start.y+t.Y(70)),ImGui::GetColorU32(t.text),name.c_str(),nullptr,cardWidth-t.X(14));
            if(hovered)PS::HelpyImGuiTheme::Tooltip("%s\n%s / %s",name.c_str(),ItemPresentation::Text(row,"Category").c_str(),ItemPresentation::Text(row,"Group").c_str());
            ImGui::PopID();++shown;
        }
        if(!shown)ImGui::TextWrapped("%s",Data.BuildingsPending||Data.BuildingsWanted?"Looking through the game's menu...":"No pieces match this search/category.");
    }PS::HelpyImGuiTheme::EndPanel();
    ImGui::TextWrapped("Selected: %s",Data.Building.empty()?"None":ItemPresentation::Text(Data.Building,"Name").c_str());
    ImGui::BeginDisabled(Data.Building.empty());if(HelpyImGuiTheme::SoftButton("Use selected piece")){Data.BuildingBrowserOpen=false;ImGui::CloseCurrentPopup();}
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::BuildingUse=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndDisabled();ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Close menu")){Data.BuildingBrowserOpen=false;ImGui::CloseCurrentPopup();}
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::BuildingClose=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndPopup();
}
inline void OpenScornedEntrance(){
    Data.Point=MapAtlas::ScornedPortal;
    Data.SelectionName="Rasthin's Rest entrance";
    Data.HasPoint=true;Data.ScornedEntrance=true;Data.ModLandingZ.reset();Data.Operation=2;
    Data.NearMarker=false;Data.ProbeWanted=false;Data.GroundReadPending=0;Data.Ground=Json::object();
    ImGui::OpenPopup("##map-place");
}
inline void OpenModRegionLanding(const MapAreas::Area& area){
    if(area.LandingLocation){
        Data.Point={(*area.LandingLocation)[0],(*area.LandingLocation)[1]};
        Data.ModLandingZ=(*area.LandingLocation)[2];
    }else{
        Data.Point={(area.Min.X+area.Max.X)*.5,(area.Min.Y+area.Max.Y)*.5};
        Data.ModLandingZ.reset();
    }
    Data.SelectionName=area.Title+" landing";
    Data.HasPoint=true;Data.ScornedEntrance=false;Data.Operation=2;
    Data.NearMarker=false;Data.ProbeWanted=false;Data.GroundReadPending=0;Data.Ground=Json::object();
    ImGui::OpenPopup("##map-place");
}
inline std::optional<std::array<double,3>> PlayerWorldCoords(const Json* player){
    if(!player||!player->is_object())return {};
    const auto it=player->find("Location");
    if(it==player->end()||!it->is_array()||it->size()!=3||!(*it)[0].is_number()||!(*it)[1].is_number()||!(*it)[2].is_number())return {};
    const double x=(*it)[0].get<double>(),y=(*it)[1].get<double>(),z=(*it)[2].get<double>();
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))return {};
    return std::array<double,3>{x,y,z};
}
inline void SyncDirectCoordsText(){
    const auto formatted=ShareableCoordinates::Format(Data.DirectCoordsX,Data.DirectCoordsY,
        Data.DirectCoordsUseZ?std::optional<double>{Data.DirectCoordsZ}:std::nullopt);
    std::snprintf(Data.DirectCoordsText,sizeof(Data.DirectCoordsText),"%s",formatted.c_str());
    Data.DirectCoordsError.clear();
}
inline bool ApplyDirectCoordsText(std::string_view raw,bool rewriteNormalized=false){
    ShareableCoordinates::Parsed parsed;
    std::string err;
    if(!ShareableCoordinates::Parse(raw,parsed,&err)){
        Data.DirectCoordsError=err;
        return false;
    }
    Data.DirectCoordsX=parsed.X;
    Data.DirectCoordsY=parsed.Y;
    Data.DirectCoordsUseZ=parsed.Z.has_value();
    if(parsed.Z.has_value())Data.DirectCoordsZ=*parsed.Z;
    Data.DirectCoordsError.clear();
    if(rewriteNormalized)SyncDirectCoordsText();
    return true;
}
inline void OpenDirectCoordinates(std::optional<MapProjection::Point> presetPoint={},std::optional<double> presetZ={},std::string partyMember={}){
    Data.DirectCoordsPartyMember=std::move(partyMember);
    Data.DirectCoordsNotice.clear();
    if(presetPoint.has_value()){
        Data.DirectCoordsX=presetPoint->X;
        Data.DirectCoordsY=presetPoint->Y;
        Data.DirectCoordsUseZ=presetZ.has_value();
        if(presetZ.has_value())Data.DirectCoordsZ=*presetZ;
        SyncDirectCoordsText();
    }else if(Data.DirectCoordsText[0]=='\0'){
        const auto* preferred=!SpawnToolsPanel::SelectedPlayer.empty()?MapParty::Find(Data.Snapshot,SpawnToolsPanel::SelectedPlayer):nullptr;
        if(!preferred)preferred=MapParty::Local(Data.Snapshot);
        if(const auto live=PlayerWorldCoords(preferred)){
            Data.DirectCoordsX=(*live)[0];
            Data.DirectCoordsY=(*live)[1];
            Data.DirectCoordsZ=(*live)[2];
            Data.DirectCoordsUseZ=true;
        }else if(Data.HasPoint){
            Data.DirectCoordsX=Data.Point.X;
            Data.DirectCoordsY=Data.Point.Y;
            const bool gReady=Data.Ground.value("GroundAvailable",false)&&Data.Ground.contains("Location")&&Data.Ground["Location"].is_array()&&Data.Ground["Location"].size()==3&&Data.Ground["Location"][2].is_number();
            Data.DirectCoordsUseZ=gReady;
            if(gReady)Data.DirectCoordsZ=Data.Ground["Location"][2].get<double>();
        }
        SyncDirectCoordsText();
    }
    Data.DirectCoordsWanted=true;
}
inline bool CanShowPointOnMap(MapProjection::Point pt){
    if(Data.AtlasVisible&&(MapAtlas::ContainsSurface(pt)||MapAtlas::Scorned.Contains(pt)||RegisteredAreaAt(pt)!=nullptr))return true;
    return Data.Projection.Valid()&&Data.Projection.Contains(pt);
}
inline void ShowPointOnMap(MapProjection::Point pt,const std::string& label="Direct coordinates"){
    if(Data.AtlasVisible){
        Data.AtlasTabs.Pause();
        if(MapAtlas::Scorned.Contains(pt)){
            Data.AtlasTabs.Requested=MapAtlas::ScornedTab;
        }else if(const auto* modArea=RegisteredAreaAt(pt);modArea&&!Data.NativeProjection.Contains(pt)){
            for(size_t i=0;i<MapAtlas::Registered.size();++i){
                if(&MapAtlas::Registered[i]==modArea){Data.AtlasTabs.Requested=MapAtlas::FirstModTab+i;break;}
            }
        }else if(MapAtlas::ContainsSurface(pt)){
            Data.AtlasTabs.Requested=MapAtlas::CoordinateTab(pt);
        }
        Data.AtlasTabs.Show(Data.AtlasTabs.Requested);
        const double projMinZ=MapAtlas::IsModTab(Data.AtlasTabs.Active)?MapAtlas::ModArea(Data.AtlasTabs.Active).MinZ:(Data.NativeProjection.Valid()?Data.NativeProjection.MinZ:-90000.0);
        const double projMaxZ=MapAtlas::IsModTab(Data.AtlasTabs.Active)?MapAtlas::ModArea(Data.AtlasTabs.Active).MaxZ:(Data.NativeProjection.Valid()?Data.NativeProjection.MaxZ:90000.0);
        Data.Projection=MapAtlas::Frame(Data.AtlasTabs.Active).Project(projMinZ,projMaxZ);
    }
    if(Data.Projection.Valid()&&Data.Projection.Contains(pt)){
        Data.Center=Data.Projection.ToUV(pt);
        Data.Zoom=std::max(Data.Zoom,static_cast<float>(Data.View.FitZoom()*2.0));
    }
    Data.Point=pt;
    Data.HasPoint=true;
    Data.NearMarker=false;
    Data.SelectionName=label;
    Data.Ground=Json::object();
}
inline void DirectCoordinatesModal(){
    const auto& t=HelpyImGuiTheme::Current;
    if(Data.DirectCoordsWanted){
        Data.DirectCoordsWanted=false;
        ImGui::OpenPopup("Teleport to coordinates##helpy-direct-coords");
    }
    const auto work=ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(t.X(460),work.x-t.X(24)),0},ImGuiCond_Appearing);
    bool open=true;
    if(!HelpyImGuiTheme::BeginCenteredModal("Teleport to coordinates##helpy-direct-coords",&open,ImGuiWindowFlags_AlwaysAutoResize))return;

    ImGui::TextWrapped("Share, paste, or type exact world coordinates (X, Y, and optional Z). Works anywhere in the loaded world, including modded islands and custom regions.");
    ImGui::Spacing();

    ImGui::TextDisabled("Shareable coordinates");
    const float btnPasteW=ImGui::CalcTextSize("Paste").x+ImGui::GetStyle().FramePadding.x*2.f;
    const float btnCopyW=ImGui::CalcTextSize("Copy").x+ImGui::GetStyle().FramePadding.x*2.f;
    const float spacing=ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(std::max(t.X(140),ImGui::GetContentRegionAvail().x-btnPasteW-btnCopyW-spacing*2.f));
    if(HelpyTextInput::InputTextWithHint("##direct-coords-str","X=12450 Y=-38120 Z=4210  or  12450, -38120",Data.DirectCoordsText,sizeof(Data.DirectCoordsText))){
        Data.DirectCoordsNotice.clear();
        (void)ApplyDirectCoordsText(Data.DirectCoordsText,false);
    }
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Paste##direct-coords-paste")){
        if(const char* clip=ImGui::GetClipboardText();clip&&*clip){
            std::snprintf(Data.DirectCoordsText,sizeof(Data.DirectCoordsText),"%s",clip);
            if(ApplyDirectCoordsText(clip,true))Data.DirectCoordsNotice="Parsed coordinates from clipboard.";
        }
    }
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Copy##direct-coords-copy")){
        const auto share=ShareableCoordinates::Format(Data.DirectCoordsX,Data.DirectCoordsY,
            Data.DirectCoordsUseZ?std::optional<double>{Data.DirectCoordsZ}:std::nullopt);
        ImGui::SetClipboardText(share.c_str());
        std::snprintf(Data.DirectCoordsText,sizeof(Data.DirectCoordsText),"%s",share.c_str());
        Data.DirectCoordsNotice="Copied '"+share+"' to clipboard.";
    }

    // Quick-fill helpers
    const auto* localRow=MapParty::Local(Data.Snapshot);
    const auto* selectedRow=!SpawnToolsPanel::SelectedPlayer.empty()?MapParty::Find(Data.Snapshot,SpawnToolsPanel::SelectedPlayer):nullptr;
    const auto myCoords=PlayerWorldCoords(selectedRow?selectedRow:localRow);
    ImGui::BeginDisabled(!myCoords.has_value());
    if(ImGui::SmallButton("Use player position")){
        Data.DirectCoordsX=(*myCoords)[0];
        Data.DirectCoordsY=(*myCoords)[1];
        Data.DirectCoordsZ=(*myCoords)[2];
        Data.DirectCoordsUseZ=true;
        SyncDirectCoordsText();
        Data.DirectCoordsNotice="Filled from active player position.";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!myCoords.has_value());
    if(ImGui::SmallButton("Copy my coords")){
        const auto share=ShareableCoordinates::Format((*myCoords)[0],(*myCoords)[1],(*myCoords)[2]);
        ImGui::SetClipboardText(share.c_str());
        Data.DirectCoordsNotice="Copied your current position ("+share+").";
    }
    ImGui::EndDisabled();
    if(Data.HasPoint){
        ImGui::SameLine();
        if(ImGui::SmallButton("Use map pin")){
            Data.DirectCoordsX=Data.Point.X;
            Data.DirectCoordsY=Data.Point.Y;
            const bool gReady=Data.Ground.value("GroundAvailable",false)&&Data.Ground.contains("Location")&&Data.Ground["Location"].is_array()&&Data.Ground["Location"].size()==3&&Data.Ground["Location"][2].is_number();
            Data.DirectCoordsUseZ=gReady;
            if(gReady)Data.DirectCoordsZ=Data.Ground["Location"][2].get<double>();
            SyncDirectCoordsText();
            Data.DirectCoordsNotice="Filled from selected map point.";
        }
    }

    ImGui::Spacing();
    const float halfW=std::max(t.X(90),(ImGui::GetContentRegionAvail().x-spacing)*.5f);
    ImGui::BeginGroup();
    ImGui::TextDisabled("World X (cm)");
    ImGui::SetNextItemWidth(halfW);
    if(ImGui::InputDouble("##direct-x",&Data.DirectCoordsX,100.0,1000.0,"%.0f")){Data.DirectCoordsNotice.clear();SyncDirectCoordsText();}
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::TextDisabled("World Y (cm)");
    ImGui::SetNextItemWidth(halfW);
    if(ImGui::InputDouble("##direct-y",&Data.DirectCoordsY,100.0,1000.0,"%.0f")){Data.DirectCoordsNotice.clear();SyncDirectCoordsText();}
    ImGui::EndGroup();

    if(HelpyImGuiTheme::Toggle("Include Z height hint (sky islands / multi-floor areas)",&Data.DirectCoordsUseZ)){
        Data.DirectCoordsNotice.clear();
        SyncDirectCoordsText();
    }
    if(Data.DirectCoordsUseZ){
        ImGui::SetNextItemWidth(-1);
        if(ImGui::InputDouble("##direct-z",&Data.DirectCoordsZ,50.0,500.0,"%.0f cm")){Data.DirectCoordsNotice.clear();SyncDirectCoordsText();}
    }

    std::string boundsErr;
    const std::optional<double> optZ=Data.DirectCoordsUseZ?std::optional<double>{Data.DirectCoordsZ}:std::nullopt;
    const bool coordsValid=Data.DirectCoordsError.empty()&&ShareableCoordinates::Validate(Data.DirectCoordsX,Data.DirectCoordsY,optZ,&boundsErr);
    if(!Data.DirectCoordsError.empty()){
        ImGui::PushStyleColor(ImGuiCol_Text,t.error);
        ImGui::TextWrapped("%s",Data.DirectCoordsError.c_str());
        ImGui::PopStyleColor();
    }else if(!boundsErr.empty()){
        ImGui::PushStyleColor(ImGuiCol_Text,t.error);
        ImGui::TextWrapped("%s",boundsErr.c_str());
        ImGui::PopStyleColor();
    }else if(!Data.DirectCoordsNotice.empty()){
        ImGui::PushStyleColor(ImGuiCol_Text,t.accentHover);
        ImGui::TextWrapped("%s",Data.DirectCoordsNotice.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    std::string targetPlayerPath=SpawnToolsPanel::SelectedPlayer;
    bool usingPartyRoute=false;
    if(!Data.DirectCoordsPartyMember.empty()){
        const auto* member=MapParty::Find(Data.Snapshot,Data.DirectCoordsPartyMember);
        const std::string memberName=member?RuneSchemaProfile::Name(*member):"Disconnected player";
        ImGui::Text("Party member: %s",memberName.c_str());
        ImGui::SameLine();
        if(ImGui::SmallButton("Switch player"))Data.DirectCoordsPartyMember.clear();
        targetPlayerPath=Data.DirectCoordsPartyMember;
        usingPartyRoute=true;
    }else{
        ImGui::TextDisabled("Player to teleport");
        SpawnToolsPanel::RenderCartRecipient(SpawnToolsPanel::UiSnapshot);
        targetPlayerPath=SpawnToolsPanel::SelectedPlayer;
        if(localRow&&!targetPlayerPath.empty()&&targetPlayerPath!=ItemPresentation::Text(*localRow,"Path")&&Data.Snapshot.value("PartyTravelVersion",0)>=2){
            usingPartyRoute=true;
        }
    }

    const bool canHostTeleport=Data.Snapshot.value("CanBuildAndTeleport",false);
    const bool canSelfTeleport=Data.Snapshot.value("RemoteSelfTeleport",false)&&!usingPartyRoute;
    const bool partyOk=!usingPartyRoute||(canHostTeleport&&Data.Snapshot.value("PartyTravelVersion",0)>=2);
    const bool authority=(canHostTeleport||canSelfTeleport)&&partyOk;
    if(!authority){
        ImGui::TextWrapped("Direct coordinate travel requires host/server teleport permission (or self-teleport enabled for your own character).");
    }
    ImGui::TextDisabled("Streams the destination first, checks walkable ground and capsule clearance, then travels via native loading screen.");

    const MapProjection::Point destPt{Data.DirectCoordsX,Data.DirectCoordsY};
    const bool canLocate=coordsValid&&CanShowPointOnMap(destPt);
    const bool canTeleport=coordsValid&&authority&&!targetPlayerPath.empty()&&SpawnToolRequests::IsAvailable()&&!SpawnToolRequests::IsWaiting()&&!Data.SpawnPending;

    ImGui::BeginDisabled(!canTeleport);
    if(HelpyImGuiTheme::SoftButton("Teleport to coordinates",ImVec2(-1,0))){
        try{
            const auto id=++Data.Sequence;
            Json request=usingPartyRoute
                ? MapParty::ToDirectCoordinates(Data.Snapshot,targetPlayerPath,destPt,optZ,Data.Generation,id)
                : MapSpawnRequest::DirectTeleport(destPt,optZ,targetPlayerPath,id);
            if(SpawnToolRequests::TrySubmit(std::move(request))){
                Data.SpawnPending=id;
                Data.ActionRequested=Clock::now();
                Data.TravelAction=true;
                Data.BuildingAction=false;
                Data.CancelSent=false;
                Data.ProbeWanted=false;
                if(CanShowPointOnMap(destPt))ShowPointOnMap(destPt,"Direct coordinates");
                Data.Status="Preparing destination ("+ShareableCoordinates::Format(destPt.X,destPt.Y,optZ)+"). You stay in place until a safe landing is verified.";
                ImGui::CloseCurrentPopup();
            }else{
                Data.DirectCoordsError="The runtime is busy. Try again in a moment.";
            }
        }catch(const std::exception& error){
            Data.DirectCoordsError=error.what();
        }
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!canLocate);
    if(HelpyImGuiTheme::SoftButton("Show on map")){
        ShowPointOnMap(destPt,"Direct coordinates");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Close"))ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
inline void PlacePopup(){
    const auto& theme=HelpyImGuiTheme::Current;
    if(!ImGui::IsPopupOpen("##map-place")){Data.Popup=false;Data.ScornedEntrance=false;Data.ModLandingZ.reset();return;}
    const auto* viewport=ImGui::GetMainViewport();const auto display=viewport->WorkSize;
    const ImVec2 size{std::min(theme.X(400),display.x-theme.X(24)),std::min(theme.Y(Data.Operation==2?400:650),display.y-theme.Y(24))};
    // Fill-width children cannot be measured by an auto-fit parent. Pin both
    // axes for the lifetime of this popup instead of shrinking one frame at a time.
    ImGui::SetNextWindowSize(size,ImGuiCond_Always);
    ImGui::SetNextWindowPos(viewport->GetWorkCenter(),ImGuiCond_Always,{.5f,.5f});
    if(!ImGui::BeginPopup("##map-place")){Data.Popup=false;return;}Data.Popup=true;const auto& t=HelpyImGuiTheme::Current;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapPopupWindow={ImGui::GetWindowPos().x,ImGui::GetWindowPos().y,ImGui::GetWindowPos().x+size.x,ImGui::GetWindowPos().y+size.y};
#endif
    ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextAlign,{.5f,.5f});
    HelpyImGuiTheme::BeginPanel("##map-options-body",{0,std::max(t.Y(60),ImGui::GetContentRegionAvail().y-t.Y(Data.Operation==2?80:110))},false);
#if defined(HELPY_PREVIEW)
    {const auto a=ImGui::GetCursorScreenPos();HelpyPreviewHooks::MapOptionsBody={a.x,a.y,a.x+ImGui::GetContentRegionAvail().x,a.y};}
#endif
    HelpyImGuiTheme::DetailsTextUnformatted(Data.SelectionName.empty()?"Selected map point":Data.SelectionName.c_str());
    HelpyImGuiTheme::DetailsText("X %.0f   Y %.0f",Data.Point.X,Data.Point.Y);
    const bool groundReady=Data.Ground.value("GroundAvailable",false)&&Data.Ground.contains("Location")&&Data.Ground["Location"].is_array()&&Data.Ground["Location"].size()==3;
    if(groundReady)HelpyImGuiTheme::DetailsText("Z %.0f (ground)",Data.Ground["Location"][2].get<double>());
    else if(Data.Operation!=2)HelpyImGuiTheme::DetailsText("%s",Data.ProbePending||Data.ProbeWanted?"Reading ground height...":ItemPresentation::Text(Data.Ground,"Error").c_str());
    {
        const float copyW=ImGui::CalcTextSize("Copy coordinates").x+ImGui::GetStyle().FramePadding.x*2;
        const float typeW=ImGui::CalcTextSize("Type / share...").x+ImGui::GetStyle().FramePadding.x*2;
        HelpyImGuiTheme::CenterRow(copyW+typeW+ImGui::GetStyle().ItemSpacing.x);
        if(ImGui::SmallButton("Copy coordinates")){
            const std::optional<double> zVal=groundReady?std::optional<double>{Data.Ground["Location"][2].get<double>()}:Data.ModLandingZ;
            const auto text=ShareableCoordinates::Format(Data.Point.X,Data.Point.Y,zVal);
            ImGui::SetClipboardText(text.c_str());
        }
        ImGui::SameLine();
        if(ImGui::SmallButton("Type / share...")){
            const std::optional<double> zVal=groundReady?std::optional<double>{Data.Ground["Location"][2].get<double>()}:Data.ModLandingZ;
            OpenDirectCoordinates(Data.Point,zVal);
            ImGui::CloseCurrentPopup();
            Data.Popup=false;
        }
    }
    ImGui::Separator();
    const auto radioWidth=[&](const char* text){return ImGui::CalcTextSize(text).x+ImGui::GetFrameHeight()+ImGui::GetStyle().ItemInnerSpacing.x;};
    if(!Data.ScornedEntrance){
        HelpyImGuiTheme::CenterRow(radioWidth("Spawn")+radioWidth("Build")+radioWidth("Teleport")+ImGui::GetStyle().ItemSpacing.x*2);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapOperationRow={ImGui::GetCursorScreenPos().x,0,0,0};
#endif
        if(ImGui::RadioButton("Spawn",Data.Operation==0)){Data.Operation=0;if(!groundReady)Data.ProbeWanted=true;}ImGui::SameLine();
        if(ImGui::RadioButton("Build",Data.Operation==1)){Data.Operation=1;Data.Permanent=true;if(!groundReady)Data.ProbeWanted=true;if(Data.Buildings.empty()){Data.BuildingsOffset=0;Data.BuildingsWanted=true;}}ImGui::SameLine();
        if(ImGui::RadioButton("Teleport",Data.Operation==2)){Data.Operation=2;Data.ProbeWanted=false;}
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapOperationRow.z=ImGui::GetItemRectMax().x;
#endif
    }
    if(Data.Operation==2&&!Data.ScornedEntrance){
        if(Data.Ground.empty()&&!Data.GroundReadPending)ReadGround(Data.Point,true);
        if(!groundReady)ImGui::TextDisabled("%s",Data.GroundReadPending?"Reading native ground Z (optional)...":"Ground Z unavailable here; travel prepares the destination separately.");
    }
    if(Data.Operation==0){
    // The World tab places resources only; NPC and AI summoning is not offered here.
    const char* types[]{"Resources", "Ore / mineral nodes", "Trees / wood"};
    Data.Kind=2;Data.SpawnType=std::clamp(Data.SpawnType,0,2);
    ImGui::SetNextItemWidth(-1);if(ImGui::Combo("##spawn-type",&Data.SpawnType,types,3)){
        Data.Definition=Json::object();Data.SearchWanted=true;Data.SearchDue={};
    }
    SpawnToolsPanel::RefreshSnapshot(Data.Kind);auto& window=LazyCatalog::For(Data.Kind);
    if(!window.Started&&!window.Pending){Data.SearchWanted=true;Data.SearchDue={};}
    ImGui::SetNextItemWidth(-1);const bool enter=HelpyTextInput::InputTextWithHint("##map-spawn-search","Iron ore node... (Enter to search)",Data.Search,sizeof(Data.Search),ImGuiInputTextFlags_EnterReturnsTrue);
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)&&!ImGui::IsItemActive())PS::HelpyImGuiTheme::Tooltip(SpawnCatalogSearch::SyntaxHelp);
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapSearchField=HelpyPreviewHooks::LastRect();
#endif
    if(Data.TypedSearch!=Data.Search){Data.TypedSearch=Data.Search;Data.Definition=Json::object();Data.SearchWanted=Data.LiveSearch;Data.SearchDue=Clock::now()+std::chrono::milliseconds(400);}
    HelpyImGuiTheme::CenterRow(ImGui::CalcTextSize("Search").x+ImGui::GetStyle().FramePadding.x*2+radioWidth("Search as I type")+ImGui::GetStyle().ItemSpacing.x);
    const bool search=ImGui::Button("Search");ImGui::SameLine();HelpyImGuiTheme::Toggle("Search as I type",&Data.LiveSearch);
    if(enter||search){Data.SearchWanted=true;Data.SearchDue={};}
    // The type words narrow the whole search, so an OR inside it is grouped first.
    const std::string suffix=Data.SpawnType==1?" ore node":Data.SpawnType==2?" tree":"";
    const auto query=suffix.empty()||!*Data.Search?std::string(Data.Search)+suffix:"("+std::string(Data.Search)+")"+suffix;
    if(Data.SearchWanted&&Clock::now()>=Data.SearchDue){LazyCatalog::Search(Data.Kind,query);Data.SearchWanted=false;}
    HelpyImGuiTheme::BeginPanel("##spawn-results",ImVec2(0,t.Y(130)),true);
    size_t matches=0;
    const SpawnCatalogSearch::Query match(query);
    if(!Data.SearchWanted&&window.Query==query)for(const auto& row:window.Rows){
        const auto type=ItemPresentation::Text(row,"Type");if(type!="Resource"||!match(row))continue;
        ++matches;const auto key=ItemPresentation::Text(row,"Key");ImGui::PushID(key.c_str());
        if(ImGui::Selectable(ItemPresentation::Text(row,"Name").c_str(),ItemPresentation::Text(Data.Definition,"Key")==key))Data.Definition=row;ImGui::PopID();
    }
    if(!Data.SearchWanted&&window.Query==query&&window.HasMore&&!window.Pending&&window.LastError.empty()&&matches<24)LazyCatalog::FillTo(Data.Kind,static_cast<int>(window.Rows.size())+24);
    if(!matches)ImGui::TextWrapped("%s",window.Pending||Data.SearchWanted?"Searching native actors...":"No matching actors in this slice. Try fewer words, or OR between names.");
    if(window.HasMore&&!window.Pending&&!Data.SearchWanted&&ImGui::SmallButton("Load more results"))LazyCatalog::More(Data.Kind);
    PS::HelpyImGuiTheme::EndPanel();
    if(!Data.Definition.empty())ImGui::TextWrapped("Selected: %s",ItemPresentation::Text(Data.Definition,"Name").c_str());
    if(!window.LastError.empty())ImGui::TextWrapped("%s",window.LastError.c_str());
    }else if(Data.Operation==1){
        if(HelpyImGuiTheme::SoftButton("Browse building menu",ImVec2(-1,0))){Data.BuildingBrowserOpen=true;if(Data.Buildings.empty()||Data.BuildingsMore){Data.BuildingsOffset=Data.Buildings.empty()?0:Data.BuildingsNext;Data.BuildingsWanted=true;}ImGui::OpenPopup("Building menu");}
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::BuildingBrowse=HelpyPreviewHooks::LastRect();
#endif
        BuildingBrowser();
        if(HelpyImGuiTheme::SoftButton("Import prefab...",ImVec2(-1,0)))ImportPrefab();
        ImGui::TextWrapped("Selected: %s",!Data.Prefab.empty()?Data.PrefabName.c_str():Data.Building.empty()?"Choose a building piece":ItemPresentation::Text(Data.Building,"Name").c_str());
        if(!Data.Prefab.empty()){ImGui::Text("%zu pieces · centered here",Data.Prefab["pieces"].size());if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("The layout's bounds center goes at the selected ground point. Relative height, scale and rotation are preserved. Ghosted pieces are excluded.");ImGui::TextDisabled("Buildings only; stored items aren't copied.");}
        if(Data.BuildingsPending||Data.BuildingsWanted)ImGui::TextDisabled("Reading the game's building menu...");
        HelpyImGuiTheme::DetailsTextUnformatted("Rotation");ImGui::SetNextItemWidth(-1);ImGui::SliderFloat("##map-rotation",&Data.Yaw,0,360,"%.0f degrees");
        if(Data.Prefab.empty())HelpyImGuiTheme::DetailsTextDisabled("Native building checks apply.");
    }
    if(Data.Operation!=2){
    ImGui::Separator();if(Data.Operation==1){Data.Permanent=true;}
    else{HelpyImGuiTheme::CenterRow(radioWidth("Temporary")+radioWidth("Permanent")+ImGui::GetStyle().ItemSpacing.x);if(ImGui::RadioButton("Temporary",!Data.Permanent))Data.Permanent=false;ImGui::SameLine();if(ImGui::RadioButton("Permanent",Data.Permanent))Data.Permanent=true;}
    HelpyImGuiTheme::DetailsTextDisabled("%s",Data.Permanent?"Saved as RuneSchema placements.":"Temporary placement for this session.");
    }
    if(Data.Operation==0){
    HelpyImGuiTheme::DetailsTextUnformatted("Count");ImGui::SetNextItemWidth(-1);ImGui::InputInt("##map-count",&Data.Count);Data.Count=std::clamp(Data.Count,1,20);
    if(Data.Count>1){HelpyImGuiTheme::DetailsTextUnformatted("Spread (cm)");ImGui::SetNextItemWidth(-1);ImGui::InputFloat("##map-spread",&Data.Radius);Data.Radius=std::clamp(Data.Radius,0.0f,10000.0f);}
    }
    HelpyImGuiTheme::DetailsTextUnformatted(Data.Operation==2?"Player to teleport":"Player context");SpawnToolsPanel::RenderCartRecipient(SpawnToolsPanel::UiSnapshot);
    if(Data.ScornedEntrance)HelpyImGuiTheme::DetailsTextUnformatted("Travel to the Dragon Gate arrival point. The host verifies ground and clearance before departure.");
    else if(Data.Operation==2)HelpyImGuiTheme::DetailsText("%s",Data.NearMarker?"Loads this destination, checks ground beside the stone (within 2 metres), then uses native travel.":"Loads the destination before departure, verifies a safe landing, then uses the game's native travel and loading screen. Unsafe or unavailable ground cancels departure.");
    PS::HelpyImGuiTheme::EndPanel();
    const bool choice=Data.Operation==2||(Data.Operation==1?(!Data.Building.empty()||!Data.Prefab.empty()):!Data.Definition.empty());
    const bool authority=Data.Operation==0||Data.Snapshot.value("CanBuildAndTeleport",false)
        ||(Data.Operation==2&&Data.Snapshot.value("RemoteSelfTeleport",false));
    if(!authority)ImGui::TextWrapped("Use the host's RSMK for building placement and player teleportation.");
    const bool destinationReady=Data.Operation==2||groundReady;
    const bool entranceReady=!Data.ScornedEntrance||Data.Snapshot.value("ScornedTravel",false);
    const bool previewReady=Data.Operation==2||(!Data.ProbePending&&!Data.ProbeWanted&&!Data.BuildingsPending);
    const bool ready=authority&&destinationReady&&entranceReady&&Data.Projection.Valid()&&choice&&!SpawnToolsPanel::SelectedPlayer.empty()&&!SpawnToolRequests::IsWaiting()&&!Data.SpawnPending&&previewReady;
    if(Data.Operation==1&&!ready){const auto reason=BuildingMenu::BlockedReason(authority,groundReady,Data.Projection.Valid(),choice,!SpawnToolsPanel::SelectedPlayer.empty(),SpawnToolRequests::IsWaiting(),!previewReady||Data.SpawnPending);ImGui::PushStyleColor(ImGuiCol_Text,t.warning);ImGui::TextWrapped("%s",reason.c_str());ImGui::PopStyleColor();}
    if(Data.Operation==1&&!groundReady&&!Data.ProbePending&&!Data.ProbeWanted&&HelpyImGuiTheme::SoftButton("Retry ground")){Data.Ground=Json::object();Data.ProbeWanted=true;}
    if(SpawnToolRequests::IsWaiting())ImGui::TextDisabled("Finishing the current runtime request...");
    ImGui::BeginDisabled(!ready);
    const char* action=Data.Operation==2?"Teleport player here":Data.Operation==1?(!Data.Prefab.empty()?"Place & save prefab":Data.Permanent?"Place & save building":"Place building here"):(Data.Permanent?"Spawn & save placement":"Spawn here");
    if(HelpyImGuiTheme::SoftButton(action,ImVec2(-1,0))){try{
        const auto id=++Data.Sequence;auto request=Data.Operation==2?MapSpawnRequest::Target(Data.Projection,Data.Point,"MapTeleport",SpawnToolsPanel::SelectedPlayer,id):Data.Operation==1?(!Data.Prefab.empty()?MapSpawnRequest::Prefab(Data.Projection,Data.Point,Data.Prefab,SpawnToolsPanel::SelectedPlayer,Data.Yaw,Data.Generation,id):MapSpawnRequest::Building(Data.Projection,Data.Point,Data.Building,SpawnToolsPanel::SelectedPlayer,Data.Permanent,Data.Yaw,id)):MapSpawnRequest::Build(Data.Projection,Data.Point,Data.Definition,SpawnToolsPanel::SelectedPlayer,Data.Permanent,Data.Count,Data.Radius,id);
        request["NearMarker"]=Data.Operation==2&&Data.NearMarker;
        if(Data.ScornedEntrance)request["ScornedEntrance"]=true;
        // Z is a measured hint for destination streaming. Runtime collision
        // is always re-traced before placement/departure; never trust stale UI Z.
        if(groundReady)request["TargetLocation"]["Z"]=Data.Ground["Location"][2];
        else if(Data.Operation==2&&Data.ModLandingZ.has_value())request["TargetLocation"]["Z"]=*Data.ModLandingZ;
        if(SpawnToolRequests::TrySubmit(std::move(request))){Data.SpawnPending=id;Data.ActionRequested=Clock::now();Data.TravelAction=Data.Operation==2;Data.BuildingAction=Data.Operation==1;Data.PlacementResult=Json::object();Data.CancelSent=false;Data.ProbeWanted=false;Data.Status=Data.TravelAction?"Preparing destination. You stay in place until a safe landing is verified.":"Applying action at the selected map position...";ImGui::CloseCurrentPopup();Data.Popup=false;}else Data.Error="The runtime is busy. Try again.";
    }catch(const std::exception& error){Data.Error=error.what();}}
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapSpawn=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndDisabled();ImGui::PopStyleVar();ImGui::EndPopup();
}
inline std::optional<MapProjection::Point> SurfacePosition(const Json& player){
    const auto location=player.find("Location");
    if(location==player.end()||!location->is_array()||location->size()!=3||
       !(*location)[0].is_number()||!(*location)[1].is_number()||!(*location)[2].is_number())return {};
    const double x=(*location)[0].get<double>(),y=(*location)[1].get<double>(),z=(*location)[2].get<double>();
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||player.value("NativeFloorActive",false))return {};
    if(const auto* area=RegisteredAreaAt({x,y});area&&!Data.NativeProjection.Contains({x,y}))return z>=area->MinZ&&z<=area->MaxZ?std::optional<MapProjection::Point>(MapProjection::Point{x,y}):std::nullopt;
    if(!MapAtlas::Scorned.Contains({x,y})&&(z<Data.NativeProjection.MinZ||z>Data.NativeProjection.MaxZ))return {};
    return MapProjection::Point{x,y};
}

inline std::string_view PartyRegion(const Json& row){
    const auto point=Data.AtlasVisible?SurfacePosition(row):std::nullopt;
    if(!point)return {};
    const auto region=MapAtlas::RegionNameAt(*point);
    return region.empty()&&MapAtlas::Scorned.Contains(*point)?MapAtlas::Title(MapAtlas::ScornedTab):region;
}

inline void SelectPartyMember(const Json& player){
    Data.PartySelection=ItemPresentation::Text(player,"Path");
    const auto at=player.find("Location");if(at==player.end()||!at->is_array()||at->size()!=3||!(*at)[0].is_number()||!(*at)[1].is_number())return;
    const MapProjection::Point point{(*at)[0].get<double>(),(*at)[1].get<double>()};
    if(Data.AtlasVisible&&!SurfacePosition(player))return;
    if(Data.AtlasVisible)Data.AtlasTabs.Pause();
    if(Data.Projection.Contains(point))Data.Center=Data.Projection.ToUV(point);
    else if(Data.AtlasVisible&&MapAtlas::ContainsSurface(point))
        Data.AtlasTabs.Requested=MapAtlas::CoordinateTab(point);
    else return;
    Data.Point=point;Data.HasPoint=true;Data.SelectionName=RuneSchemaProfile::Name(player);Data.NearMarker=false;
}
inline void PlanPartyTravel(const std::string& moving,const std::string& destination,bool map=false,bool picking=false){
    Data.PartyMoving=moving;Data.PartyDestination=destination;Data.PartyToMap=map;Data.PartyMapPoint=Data.Point;
    const auto* from=MapParty::Find(Data.Snapshot,moving);const auto* to=MapParty::Find(Data.Snapshot,destination);
    Data.PartyMovingGuid=from?ItemPresentation::Text(*from,"Guid"):"";Data.PartyDestinationGuid=to?ItemPresentation::Text(*to,"Guid"):"";
    Data.PartyPicking=picking?moving:"";Data.PartyConfirmWanted=!picking;
}
inline Json PartyRequest(){
    const auto* from=MapParty::Find(Data.Snapshot,Data.PartyMoving);const auto* to=MapParty::Find(Data.Snapshot,Data.PartyDestination);
    if(!from||ItemPresentation::Text(*from,"Guid")!=Data.PartyMovingGuid||(!Data.PartyToMap&&(!to||ItemPresentation::Text(*to,"Guid")!=Data.PartyDestinationGuid)))throw std::runtime_error("The selected party character changed; choose the member again.");
    return Data.PartyToMap?MapParty::ToPoint(Data.Snapshot,Data.PartyMoving,Data.Projection,Data.PartyMapPoint,Data.Generation,Data.Sequence+1):MapParty::Between(Data.Snapshot,Data.PartyMoving,Data.PartyDestination,Data.Generation,Data.Sequence+1);
}
inline void Party(ImVec2 mapMin,ImVec2 mapMax,bool detached=false,ImVec2 dockSize={}){
    const auto& t=HelpyImGuiTheme::Current;
    if(!Data.ShowParty||HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Party)||Data.PartyDetached!=detached)return;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::PartyGear.clear();HelpyPreviewHooks::PartyDurabilityMeters=0;HelpyPreviewHooks::PartyDurabilityDetails=false;
    HelpyPreviewHooks::PartyPower.clear();HelpyPreviewHooks::PartyPortraits.clear();HelpyPreviewHooks::PartyMeters.clear();
#endif
    bool expanded=false;
    if(detached){
        ImGui::SetNextWindowPos(mapMin);ImGui::SetNextWindowSize({mapMax.x-mapMin.x,mapMax.y-mapMin.y});
        ImGui::PushStyleColor(ImGuiCol_WindowBg,ImVec4(.025f,.028f,.025f,1));
        expanded=ImGui::Begin("Party##helpy-map-party",&Data.ShowParty,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
        ImGui::PopStyleColor();
    }else{
        // A bounded in-flow section, never an overlay or auto-sized window.
        if(dockSize.y<=0)dockSize.y=std::clamp(ImGui::GetContentRegionAvail().y,t.Y(100),t.Y(240));
        ImGui::PushStyleColor(ImGuiCol_ChildBg,ImVec4(.025f,.028f,.025f,1));
        expanded=HelpyImGuiTheme::BeginPanel("Party##helpy-map-party",dockSize,ImGuiChildFlags_Borders|ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleColor();
    }
    const auto position=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
    if(expanded){
        ImGui::TextUnformatted("Party");ImGui::SameLine();
        if(!HelpyImGuiTheme::NativePresentation&&HelpyImGuiTheme::SoftButton(detached?"Dock with map":"Detach Party"))Data.PartyDetached=!detached;
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::PartyDetach=HelpyPreviewHooks::LastRect();
#endif
        HelpyMenu::NextControl("Advanced");PartyMemberView::Advanced();ImGui::Separator();
        if(!PlayerInventoryPanel::RepairStatus.empty())ImGui::TextWrapped("%s",PlayerInventoryPanel::RepairStatus.c_str());
    }
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapPartyWindow={ImGui::GetWindowPos().x,ImGui::GetWindowPos().y,ImGui::GetWindowPos().x+size.x,ImGui::GetWindowPos().y+size.y};
#endif
    const auto rows=Data.Snapshot.find("Players");
    const bool haveRows=rows!=Data.Snapshot.end()&&rows->is_array()&&!rows->empty();
    if(expanded&&!haveRows)ImGui::TextDisabled("No connected players in the current map snapshot.");
    if(expanded&&haveRows){
    ImGui::PushStyleColor(ImGuiCol_ChildBg,ImVec4(0,0,0,0));
    HelpyImGuiTheme::BeginPanel("##map-party",{0,0},false);
    ImGui::PopStyleColor();
    const bool placards=PlayerPortraitPicker::Choices.CompactParty;const float cardWidth=placards?std::min(t.X(310),ImGui::GetContentRegionAvail().x):ImGui::GetContentRegionAvail().x;
    const auto cardColumns=std::max(1,int((ImGui::GetContentRegionAvail().x+ImGui::GetStyle().ItemSpacing.x)/(cardWidth+ImGui::GetStyle().ItemSpacing.x)));size_t cardIndex=0;
    for(const auto& row:*rows){if(!row.is_object())continue;const auto path=ItemPresentation::Text(row,"Path");if(path.empty())continue;
        if(placards&&cardIndex++%cardColumns)ImGui::SameLine();
        ImGui::PushID(path.c_str());const auto name=RuneSchemaProfile::Name(row)+(row.value("IsLocal",false)?" (you)":"");
        ImGui::PushStyleColor(ImGuiCol_Border,PartyMemberView::Border(row));
        ImGui::PushStyleColor(ImGuiCol_ChildBg,ImVec4(t.panelAlt.x,t.panelAlt.y,t.panelAlt.z,.96f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{t.X(6),t.Y(6)});
        auto region=PartyRegion(row);
        if(Data.AtlasVisible&&region.empty())region="Region unavailable";
        const float cardHeight=PartyMemberView::CardHeight(row,cardWidth-t.X(12),region);
#if defined(HELPY_PREVIEW)
        if(!region.empty())HelpyPreviewHooks::AtlasPartyRegions[path]=region;
#endif
        const bool card=HelpyImGuiTheme::BeginPanel("##party-member-card",{cardWidth,cardHeight},ImGuiChildFlags_Borders|ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();ImGui::PopStyleColor(2);
        if(card){
        {const auto a=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();SourceBanners::DrawCard(PlayerPortraitPicker::Choices.GetBackground(ItemPresentation::Text(row,"Guid")),a,{a.x+size.x,a.y+size.y});}
        PartyMemberView::RestoreGear=PlayerInventoryPanel::RestoreGear;PartyMemberView::ChangeGear=PlayerInventoryPanel::ChangeGear;
        if(PartyMemberView::Row(row,Data.PartySelection==path,false,true,region))SelectPartyMember(row);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapPartyRows[path]=HelpyPreviewHooks::LastRect();
#endif
        if(!PartyMemberView::GearContext&&ImGui::IsItemHovered()&&ImGui::IsMouseReleased(ImGuiMouseButton_Right)){Data.PartyContextAnchor=ImGui::GetMousePos();ImGui::OpenPopup("##party-options");}
        if(ImGui::IsPopupOpen("##party-options")){
            const auto area=ImGui::GetMainViewport()->WorkSize,origin=ImGui::GetMainViewport()->WorkPos;const float width=std::min(t.X(320),area.x-t.X(24));
            ImGui::SetNextWindowPos({std::clamp(Data.PartyContextAnchor.x,origin.x+t.X(8),std::max(origin.x+t.X(8),origin.x+area.x-width-t.X(8))),std::clamp(Data.PartyContextAnchor.y,origin.y+t.Y(8),std::max(origin.y+t.Y(8),origin.y+area.y-t.Y(220)))},ImGuiCond_Appearing);
            ImGui::SetNextWindowSize({width,0},ImGuiCond_Always);
            ImGui::SetNextWindowSizeConstraints({width,0},{width,std::max(1.0f,area.y-t.Y(24))});
        }
        if(ImGui::BeginPopup("##party-options")){
#if defined(HELPY_PREVIEW)
            const auto a=ImGui::GetWindowPos(),b=ImGui::GetWindowSize();HelpyPreviewHooks::MapPartyContext={a.x,a.y,a.x+b.x,a.y+b.y};
#endif
            ImGui::TextUnformatted(name.c_str());
            if(!region.empty())ImGui::TextDisabled("%.*s",int(region.size()),region.data());
            ImGui::Separator();
            if(ImGui::MenuItem("View profile..."))PartyMemberView::ViewProfile(row);
            if(ImGui::MenuItem("Change portrait...",nullptr,false,!PlayerPortraits::Identity(ItemPresentation::Text(row,"Guid")).empty()))PlayerPortraitPicker::Request(row);
            PartyMemberView::BackgroundMenu(row);
            if(ImGui::MenuItem("View inventory...",nullptr,false,!ItemPresentation::Text(row,"Guid").empty()))PlayerInventoryPanel::Request(row);
            if(ImGui::MenuItem("Locate on map"))SelectPartyMember(row);
            const auto rowCoords=PlayerWorldCoords(&row);
            if(ImGui::MenuItem("Copy coordinates",nullptr,false,rowCoords.has_value())){
                const auto share=ShareableCoordinates::Format((*rowCoords)[0],(*rowCoords)[1],(*rowCoords)[2]);
                ImGui::SetClipboardText(share.c_str());
                Data.Status="Copied "+RuneSchemaProfile::Name(row)+"'s coordinates ("+share+").";
            }
            std::string blocked;try{MapParty::Travel(Data.Snapshot,path,false,Data.Generation,1);}catch(const std::exception& error){blocked=error.what();}
            const bool runtimeReady=Data.Snapshot.value("CanBuildAndTeleport",false)&&Data.Snapshot.value("PartyTravelVersion",0)>=2&&!Data.SpawnPending&&!SpawnToolRequests::IsWaiting()&&SpawnToolRequests::IsAvailable();
            const bool ready=blocked.empty()&&runtimeReady;const auto* local=MapParty::Local(Data.Snapshot);
            if(ImGui::MenuItem("Teleport to",nullptr,false,ready)){Data.PartyTarget=path;Data.PartyRecall=false;PlanPartyTravel(ItemPresentation::Text(*local,"Path"),path);}
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::MapPartyTeleport=HelpyPreviewHooks::LastRect();
#endif
            if(ImGui::MenuItem("Recall to me",nullptr,false,ready)){Data.PartyTarget=path;Data.PartyRecall=true;PlanPartyTravel(path,ItemPresentation::Text(*local,"Path"));}
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::MapPartyRecall=HelpyPreviewHooks::LastRect();
#endif
            if(ImGui::BeginMenu("Teleport member to...",runtimeReady)){
                for(const auto& destination:*rows){const auto target=ItemPresentation::Text(destination,"Path");if(target.empty()||target==path)continue;ImGui::PushID(target.c_str());
                    const auto label=RuneSchemaProfile::Name(destination)+(destination.value("IsLocal",false)?" (me)":"");
                    if(ImGui::MenuItem(label.c_str()))PlanPartyTravel(path,target);ImGui::PopID();
                }
                ImGui::Separator();if(ImGui::MenuItem("Selected map point",nullptr,false,Data.HasPoint&&Data.NativeProjection.Contains(Data.Point)&&Data.Projection.Contains(Data.Point)))PlanPartyTravel(path,"",true);
                if(ImGui::MenuItem("Choose point on map..."))PlanPartyTravel(path,"",true,true);
                if(ImGui::MenuItem("Direct coordinates..."))OpenDirectCoordinates({},{},path);
                ImGui::EndMenu();
            }
            if(!runtimeReady)ImGui::TextWrapped("Requires the current host/server party runtime and an idle action queue.");
            ImGui::EndPopup();
        }
        if(!PlayerPortraitPicker::Choices.CompactParty&&PlayerPortraitPicker::Choices.Skills&&PartyMemberView::SkillsFresh(row,PartyMemberView::Now()))PartyMemberView::Skills(row,PartyMemberView::Now());
        }PS::HelpyImGuiTheme::EndPanel();
        ImGui::PopID();
    }PS::HelpyImGuiTheme::EndPanel();}
    if(Data.PartyConfirmWanted){Data.PartyConfirmWanted=false;ImGui::OpenPopup("Confirm party travel");}
    if(ImGui::IsPopupOpen("Confirm party travel")){
        ImGui::SetNextWindowSize({std::min(t.X(420),ImGui::GetIO().DisplaySize.x-t.X(32)),0},ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Appearing,{.5f,.5f});
    }
    if(HelpyImGuiTheme::BeginCenteredModal("Confirm party travel",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        const auto* moving=MapParty::Find(Data.Snapshot,Data.PartyMoving);const auto* target=MapParty::Find(Data.Snapshot,Data.PartyDestination);
        const auto name=moving?RuneSchemaProfile::Name(*moving):std::string("Disconnected player");
        if(Data.PartyToMap)ImGui::TextWrapped("Teleport %s to map point X %.0f, Y %.0f?",name.c_str(),Data.PartyMapPoint.X,Data.PartyMapPoint.Y);
        else ImGui::TextWrapped("Teleport %s to %s?",name.c_str(),target?ItemPresentation::Text(*target,"Name").c_str():"Disconnected player");
        ImGui::TextWrapped("The host checks current identities and a safe landing before departure.");
        std::string blocked;Json request;try{request=PartyRequest();}catch(const std::exception& error){blocked=error.what();}
        if(!blocked.empty())ImGui::TextWrapped("%s",blocked.c_str());
        ImGui::BeginDisabled(!blocked.empty()||Data.SpawnPending||SpawnToolRequests::IsWaiting()||!SpawnToolRequests::IsAvailable());
        if(HelpyImGuiTheme::SoftButton("Confirm")){
            if(SpawnToolRequests::TrySubmit(std::move(request))){Data.SpawnPending=++Data.Sequence;Data.ActionRequested=Clock::now();Data.TravelAction=true;Data.BuildingAction=false;Data.CancelSent=false;Data.ProbeWanted=false;Data.Status="Preparing safe party travel...";ImGui::CloseCurrentPopup();}
            else Data.Error="Runtime busy; no party travel submitted.";
        }
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapPartyConfirm=HelpyPreviewHooks::LastRect();
#endif
        ImGui::EndDisabled();ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapPartyCancel=HelpyPreviewHooks::LastRect();
#endif
        ImGui::EndPopup();
    }
    if(detached)ImGui::End();else PS::HelpyImGuiTheme::EndPanel();
}
inline std::string WikiUrl(const std::string& name){
    constexpr char hex[]="0123456789ABCDEF";std::string url="https://dragonwilds.runescape.wiki/?search=";
    for(unsigned char c:name){if(std::isalnum(c)||c=='-'||c=='_')url+=c;else{url+='%';url+=hex[c>>4];url+=hex[c&15];}}return url;
}
inline void ResourceDetails(){
    const auto& t=HelpyImGuiTheme::Current;if(Data.ResourceDetailsWanted){ImGui::OpenPopup("Map resource details");Data.ResourceDetailsWanted=false;}
    const auto area=ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(t.X(510),area.x-t.X(24)),std::min(t.Y(390),area.y-t.Y(24))},ImGuiCond_Appearing);
    bool open=true;if(!HelpyImGuiTheme::BeginCenteredModal("Map resource details",&open,ImGuiWindowFlags_NoSavedSettings))return;
    auto& item=Data.ResourceDetails;const auto name=ItemPresentation::Text(item,"Name");HelpyImGuiTheme::DetailsTextUnformatted(name.c_str());
    HelpyImGuiTheme::DetailsTextDisabled("X %.0f   Y %.0f",item.value("X",0.0),item.value("Y",0.0));ImGui::Separator();
    if(ImGui::BeginTabBar("##resource-details-tabs",ImGuiTabBarFlags_Reorderable)){
        if(ImGui::BeginTabItem("Live availability")){
            // Refresh the selected native node by exact path only. A wiki point
            // is not silently matched to the nearest node or claimed available.
            const auto path=item.value("Path",std::string{});const Json* observation=nullptr;
            if(!path.empty()&&Data.Snapshot.contains("Markers"))for(const auto& marker:Data.Snapshot["Markers"])if(ItemPresentation::Text(marker,"Path")==path&&marker.contains("ResourceObservation")){observation=&marker["ResourceObservation"];break;}
            const auto now=PartyMemberView::Now();const auto at=observation?observation->value("ObservedUnixMs",int64_t{}):0;
            if(observation&&at>0&&now>=at&&now-at<=10000){
                const auto state=ItemPresentation::Text(*observation,"State");ImGui::Text("State: %s",state.empty()?"Unknown":state.c_str());
                if(observation->contains("Quantity"))ImGui::Text("Available: %d / %d",observation->value("Quantity",0),observation->value("Maximum",0));
                ImGui::TextWrapped("%s",ItemPresentation::Text(*observation,"TimerReason").c_str());ImGui::TextDisabled("Observed %.1f seconds ago",double(now-at)/1000);
            }else ImGui::TextWrapped("Availability unknown. This is a cached reference or the native node has no fresh observation. Enable loaded resources and nearby-node observation to read visible nodes; a reference marker is not proof that a resource remains available.");
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Wiki reference")){
            const auto wiki=item.value("WikiName",name);const auto a=ImGui::GetCursorScreenPos();if(HelpyWikiIcons::Draw(wiki,a,{a.x+t.X(64),a.y+t.Y(64)}))ImGui::Dummy({t.X(64),t.Y(64)});
            const auto journal=HelpyWikiIcons::Journal(wiki);const auto note=item.value("Note",std::string{});
            ImGui::TextWrapped("%s",!journal.empty()?journal.c_str():!note.empty()?note.c_str():"No offline journal/reference entry is cached yet. Download wiki pictures & journals in Map filters.");
            auto url=HelpyWikiIcons::Page(wiki);if(url.empty())url=WikiUrl(wiki);ImGui::TextLinkOpenURL("Open source on the Dragonwilds Wiki",url.c_str());
            ImGui::TextWrapped("Artwork / journal media: copyright Jagex Ltd, via the Dragonwilds Wiki. Wiki text: CC BY-NC-SA 3.0; not RuneSchema MIT.");
            ImGui::TextWrapped("%s",MapFilters::Credit);ImGui::TextLinkOpenURL("Map data source",MapFilters::SourceUrl);
            ImGui::TextWrapped("Wiki references are informational, not live node or respawn state.");ImGui::EndTabItem();
        }ImGui::EndTabBar();
    }
    ImGui::EndPopup();
}
inline std::optional<MapProjection::Point> AtlasPlayer(){
    const auto players=Data.Snapshot.find("Players");
    if(players==Data.Snapshot.end()||!players->is_array())return {};
    for(const auto& player:*players){
        if(!player.is_object()||!player.value("IsLocal",false))continue;
        if(const auto point=SurfacePosition(player))return point;
    }
    return {};
}

inline bool FocusCanvas=false;
inline void ApplyAtlasView(){
    SyncRegistered();
    MapAtlas::SyncMainland(Data.NativeProjection);
    const auto world=ItemPresentation::Text(Data.Snapshot,"World");
    const bool surface=world.empty()||world=="/Game/Maps/World/L_World"||world.starts_with("/Game/Maps/World/L_World.");
    const bool atlas=surface&&(MapAtlas::MatchesMainland(Data.NativeProjection)||!MapAtlas::Registered.empty())&&
        !Data.Snapshot.value("NativeFloorActive",false);
    const auto previousTab=Data.AtlasTabs.Active;
    if(atlas){
        auto& tabs=Data.AtlasTabs;
        const auto local=AtlasPlayer();
        const auto choose=[&](size_t tab){tabs.Pause();tabs.Requested=tab;};
        const float width=ImGui::GetContentRegionAvail().x;
        float used=0;
        ImGui::PushID("map-pages");
        if(HelpyMenu::Tab("World map",tabs.Requested==MapAtlas::OverviewTab,used,width,&FocusCanvas))choose(MapAtlas::OverviewTab);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasOverview=HelpyPreviewHooks::LastRect();
#endif
        ImGui::PopID();
        const float areaWidth=std::min(HelpyImGuiTheme::Current.X(250),width);
        if(used+areaWidth+ImGui::GetStyle().ItemSpacing.x<=width)ImGui::SameLine();
        ImGui::SetNextItemWidth(areaWidth);
        const bool zonesOpen=ImGui::BeginCombo("##map-area",tabs.Requested==MapAtlas::OverviewTab?"Choose a zone":MapAtlas::Title(tabs.Requested).data());
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasZones=HelpyPreviewHooks::LastRect();
        HelpyPreviewHooks::AtlasZoneChoices.clear();
#endif
        if(zonesOpen){
            const auto option=[&](size_t tab){
                ImGui::PushID(static_cast<int>(tab));
                if(ImGui::Selectable(MapAtlas::Title(tab).data(),tabs.Requested==tab))choose(tab);
#if defined(HELPY_PREVIEW)
                HelpyPreviewHooks::AtlasZoneChoices[std::string(MapAtlas::Title(tab))]=HelpyPreviewHooks::LastRect();
#endif
                ImGui::PopID();
            };
            option(MapAtlas::OverviewTab);
            ImGui::SeparatorText("External zones");
            option(MapAtlas::ScornedTab);
            for(size_t group=0;group<MapAtlas::Groups.size();++group){
                if(std::none_of(MapAtlas::SurfaceAreas.begin(),MapAtlas::SurfaceAreas.end(),[&](const auto& area){return area.Group==group;}))continue;
                ImGui::SeparatorText(MapAtlas::Groups[group]);
                for(size_t i=MapAtlas::FirstRegionTab;i<MapAtlas::TabCount;++i)
                    if(const auto& row=MapAtlas::SurfaceAreas[i-MapAtlas::FirstRegionTab];
                       row.Group==group&&(MapAtlas::LiveAreas.empty()||!MapAtlas::RegisteredMirror(row)))option(i);
            }
            if(!MapAtlas::Registered.empty()){
                std::vector<std::string> modGroups;
                for(const auto& area:MapAtlas::Registered){
                    const std::string groupName=area.Group.empty()?"Modded maps":area.Group;
                    if(std::find(modGroups.begin(),modGroups.end(),groupName)==modGroups.end())modGroups.push_back(groupName);
                }
                for(const auto& groupName:modGroups){
                    ImGui::SeparatorText(groupName.c_str());
                    for(size_t i=0;i<MapAtlas::Registered.size();++i){
                        const auto& area=MapAtlas::Registered[i];
                        if((area.Group.empty()?"Modded maps":area.Group)==groupName)option(MapAtlas::FirstModTab+i);
                    }
                }
            }
            ImGui::EndCombo();
        }
        tabs.Show(tabs.Requested);
        if(HelpyImGuiTheme::Toggle("Follow player",&tabs.Following)&&!tabs.Following)tabs.Pause();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasFollow=HelpyPreviewHooks::LastRect();
#endif
        if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Pan within the selected map. Choose external zones from the dropdown.");
        if(tabs.Following&&!local){ImGui::SameLine();ImGui::TextDisabled("Waiting for local surface position");}
        const double projMinZ=MapAtlas::IsModTab(tabs.Active)?MapAtlas::ModArea(tabs.Active).MinZ:(Data.NativeProjection.Valid()?Data.NativeProjection.MinZ:-90000.0);
        const double projMaxZ=MapAtlas::IsModTab(tabs.Active)?MapAtlas::ModArea(tabs.Active).MaxZ:(Data.NativeProjection.Valid()?Data.NativeProjection.MaxZ:90000.0);
        Data.Projection=MapAtlas::Frame(tabs.Active).Project(projMinZ,projMaxZ);
    }else Data.Projection=Data.NativeProjection;
    if(atlas!=Data.AtlasVisible||previousTab!=Data.AtlasTabs.Active){
        Data.FitRequested=true;Data.Center={.5,.5};
        Data.HoverActive=false;Data.HoverGround=Json::object();
        if(!Data.GroundReadSelected)Data.GroundReadPending=0;
        if(Data.HasPoint&&!Data.Projection.Contains(Data.Point)){
            Data.HasPoint=false;Data.ProbeWanted=false;Data.Ground=Json::object();
        }
    }
    Data.AtlasVisible=atlas;
}

inline ImVec2 MapScreen(ImVec2 origin,MapProjection::Point point){
    const auto pixel=Data.View.ToPixel(Data.Projection.ToUV(point));
    return {origin.x+static_cast<float>(pixel.X),origin.y+static_cast<float>(pixel.Y)};
}

inline void FillRegionPolygon(ImDrawList* draw,const std::vector<ImVec2>& pts,ImU32 color){
    const size_t n=pts.size();
    if(n<3)return;
    double signedArea=0;
    for(size_t i=0;i<n;++i){
        const auto& a=pts[i];const auto& b=pts[(i+1)%n];
        signedArea+=static_cast<double>(a.x)*b.y-static_cast<double>(b.x)*a.y;
    }
    if(std::abs(signedArea)<1e-3)return;
    const bool ccw=signedArea>0;
    std::vector<size_t> idx(n);
    for(size_t i=0;i<n;++i)idx[i]=ccw?i:(n-1-i);
    const auto cross=[](ImVec2 o,ImVec2 a,ImVec2 b){return (a.x-o.x)*(b.y-o.y)-(a.y-o.y)*(b.x-o.x);};
    const auto inTri=[&](ImVec2 p,ImVec2 a,ImVec2 b,ImVec2 c){
        return cross(a,b,p)>=0&&cross(b,c,p)>=0&&cross(c,a,p)>=0;
    };
    size_t guard=n*3;
    while(idx.size()>3&&guard-->0){
        bool clipped=false;
        for(size_t i=0;i<idx.size();++i){
            const ImVec2 a=pts[idx[(i+idx.size()-1)%idx.size()]];
            const ImVec2 b=pts[idx[i]];
            const ImVec2 c=pts[idx[(i+1)%idx.size()]];
            if(cross(a,b,c)<=1e-4f)continue;
            bool anyInside=false;
            for(size_t j=0;j<idx.size();++j){
                if(j==i||j==(i+idx.size()-1)%idx.size()||j==(i+1)%idx.size())continue;
                if(inTri(pts[idx[j]],a,b,c)){anyInside=true;break;}
            }
            if(anyInside)continue;
            draw->AddTriangleFilled(a,b,c,color);
            idx.erase(idx.begin()+static_cast<std::ptrdiff_t>(i));
            clipped=true;
            break;
        }
        if(!clipped)break;
    }
    if(idx.size()==3)draw->AddTriangleFilled(pts[idx[0]],pts[idx[1]],pts[idx[2]],color);
}

inline void DrawAtlas(ImDrawList* draw,ImVec2 origin,bool mainlandReady,ImTextureRef scornedArt,std::optional<MapProjection::Point> hoveredWorld={}){
    const auto screen=[&](MapProjection::Point p){return MapScreen(origin,p);};
    const auto& t=HelpyImGuiTheme::Current;
    const auto tile=[&](ImTextureRef image,MapAtlas::Bounds bounds,ImU32 tint){
        MapAtlas::RasterClip clip;
        if(!MapAtlas::ClipRaster(Data.Projection,Data.View,bounds,clip))return false;
        draw->AddImage(image,{origin.x+float(clip.ScreenMin.X),origin.y+float(clip.ScreenMin.Y)},
            {origin.x+float(clip.ScreenMax.X),origin.y+float(clip.ScreenMax.Y)},
            {float(clip.RasterMin.X),float(clip.RasterMin.Y)},{float(clip.RasterMax.X),float(clip.RasterMax.Y)},tint);
        return true;
    };
    const auto active=Data.AtlasTabs.Active;
    const bool onCustomWorldModTab=MapAtlas::IsModTab(active)&&!MapAreas::SameWorld(MapAtlas::ModArea(active).World,MapAreas::DefaultWorld);
    if(mainlandReady&&!onCustomWorldModTab)tile(Data.Texture->GetTexRef(),MapAtlas::Mainland,IM_COL32_WHITE);
    // Draw live cooked MapLayer artwork reported by the game (native or modded MapBackground actors) at their live world bounds.
    struct LiveLayerDraw{std::string File;MapAtlas::Bounds Bounds;int32_t ZOrder=0;int32_t Priority=0;MapProjection::Projection Projection;};
    std::vector<LiveLayerDraw> liveLayers;
    std::set<std::string> drawnLayers;
    if(!onCustomWorldModTab&&Data.Snapshot.contains("MapLayers")&&Data.Snapshot["MapLayers"].is_array()){
        for(const auto& row:Data.Snapshot["MapLayers"]){
            if(!row.is_object())continue;
            const auto file=ItemPresentation::Text(row,"File");
            const auto mn=row.find("Min"),mx=row.find("Max");
            if(file.empty()||mn==row.end()||mx==row.end()||!mn->is_array()||!mx->is_array()||mn->size()<2||mx->size()<2)continue;
            if(!(*mn)[0].is_number()||!(*mn)[1].is_number()||!(*mx)[0].is_number()||!(*mx)[1].is_number())continue;
            liveLayers.push_back({file,{{(*mn)[0].get<double>(),(*mn)[1].get<double>()},{(*mx)[0].get<double>(),(*mx)[1].get<double>()}},row.value("ZOrder",0),row.value("Priority",0),MapProjection::Projection::From(row.value("Projection",Json::object()))});
        }
        std::stable_sort(liveLayers.begin(),liveLayers.end(),[](const LiveLayerDraw& a,const LiveLayerDraw& b){
            if(a.ZOrder!=b.ZOrder)return a.ZOrder<b.ZOrder;
            return a.Priority<b.Priority;
        });
        for(const auto& layer:liveLayers){
            if(const auto img=LiveLayerImage(layer.File);img.GetTexID()) {
                drawnLayers.insert(layer.File);
                if(layer.Projection.Valid())draw->AddImageQuad(img,screen(layer.Projection.ToWorld({0,0})),
                    screen(layer.Projection.ToWorld({1,0})),screen(layer.Projection.ToWorld({1,1})),
                    screen(layer.Projection.ToWorld({0,1})),{0,0},{1,0},{1,1},{0,1});
                else tile(img,layer.Bounds,IM_COL32_WHITE);
            }
        }
    }
    const auto hasOverlappingLiveLayer=[&](const MapAtlas::Bounds& b){
        for(const auto& l:liveLayers){
            if(drawnLayers.contains(l.File)&&l.Bounds.Max.X>b.Min.X&&l.Bounds.Min.X<b.Max.X&&l.Bounds.Max.Y>b.Min.Y&&l.Bounds.Min.Y<b.Max.Y)return true;
        }
        return false;
    };
    std::vector<size_t> drawOrder;
    drawOrder.reserve(MapAtlas::Registered.size());
    for(size_t i=0;i<MapAtlas::Registered.size();++i){
        const auto& area=MapAtlas::Registered[i];
        if(active==MapAtlas::FirstModTab+i||(active==MapAtlas::OverviewTab&&area.Overview&&MapAreas::SameWorld(area.World,MapAreas::DefaultWorld)))
            drawOrder.push_back(i);
    }
    std::sort(drawOrder.begin(),drawOrder.end(),[](size_t lhs,size_t rhs){
        const auto& a=MapAtlas::Registered[lhs];
        const auto& b=MapAtlas::Registered[rhs];
        const int32_t oa=a.ActiveLayer()?a.ActiveLayer()->Order:0;
        const int32_t ob=b.ActiveLayer()?b.ActiveLayer()->Order:0;
        if(oa!=ob)return oa<ob;
        return a.Key()<b.Key();
    });
    const auto drawHighlight=[&](std::span<const MapProjection::Point> shape,const char* label,ImU32 fillCol,ImU32 strokeCol,float thickness,bool showBadge){
        if(shape.size()<3)return;
        std::vector<ImVec2> pts;
        pts.reserve(shape.size());
        float cx=0,cy=0;
        for(const auto& p:shape){const auto s=screen(p);pts.push_back(s);cx+=s.x;cy+=s.y;}
        FillRegionPolygon(draw,pts,fillCol);
        for(const auto& s:pts)draw->PathLineTo(s);
        draw->PathStroke(strokeCol,ImDrawFlags_Closed,thickness);
        if(showBadge&&label&&*label){
            cx/=static_cast<float>(pts.size());cy/=static_cast<float>(pts.size());
            const auto sz=ImGui::CalcTextSize(label);
            const ImVec2 pos{cx-sz.x*0.5f,cy-sz.y*0.5f};
            draw->AddRectFilled({pos.x-t.X(6),pos.y-t.Y(3)},{pos.x+sz.x+t.X(6),pos.y+sz.y+t.Y(3)},IM_COL32(14,12,10,224),t.X(4));
            draw->AddRect({pos.x-t.X(6),pos.y-t.Y(3)},{pos.x+sz.x+t.X(6),pos.y+sz.y+t.Y(3)},strokeCol,t.X(4),0,t.X(1.0f));
            draw->AddText(pos,IM_COL32(252,244,226,255),label);
        }
    };
    const size_t hoveredTab=(hoveredWorld&&active==MapAtlas::OverviewTab&&!MapAtlas::ScornedDisplayOnly(*hoveredWorld))
        ? MapAtlas::RegionAt(*hoveredWorld) : MapAtlas::OverviewTab;
    for(const size_t i:drawOrder){
        const auto& area=MapAtlas::Registered[i];
        const auto& art=MapAtlas::IsModTab(active)?MapAtlas::ArtworkFor(area):area;
        const auto file=CookedLayerFile(art);
        const bool cookedReady=!file.empty()&&drawnLayers.contains(file);
        const auto image=cookedReady?ImTextureRef{}:AreaImage(art);
        const bool drewImage=image.GetTexID()&&tile(image,MapAtlas::ImageBounds(art),IM_COL32_WHITE);
        const bool coveredByLive=cookedReady||hasOverlappingLiveLayer(MapAtlas::ImageBounds(area));
        if(!drewImage&&!coveredByLive){
            const auto a=screen({area.Min.X,area.Max.Y}),b=screen({area.Max.X,area.Min.Y});
            draw->AddRectFilled({std::min(a.x,b.x),std::min(a.y,b.y)},{std::max(a.x,b.x),std::max(a.y,b.y)},IM_COL32(40,52,66,120));
            draw->AddRect({std::min(a.x,b.x),std::min(a.y,b.y)},{std::max(a.x,b.x),std::max(a.y,b.y)},IM_COL32(150,190,224,200),0,0,t.X(1.2f));
            draw->AddText({std::min(a.x,b.x)+t.X(6),std::min(a.y,b.y)+t.Y(4)},IM_COL32(220,232,244,255),area.Title.c_str());
        }
        const bool isHighlighted=(hoveredTab==MapAtlas::FirstModTab+i)||(active==MapAtlas::FirstModTab+i);
        if(area.Polygon.size()>=3){
            if(isHighlighted){
                drawHighlight(area.Polygon,area.Title.c_str(),IM_COL32(120,192,242,48),IM_COL32(156,216,255,240),t.X(2.2f),hoveredTab==MapAtlas::FirstModTab+i);
            }else if(Data.ShowTransportOutlines){
                for(const auto& pt:area.Polygon)draw->PathLineTo(screen(pt));
                draw->PathStroke(IM_COL32(150,200,236,210),ImDrawFlags_Closed,t.X(1.4f));
            }
        }else if(isHighlighted){
            const std::array<MapProjection::Point,4> box{{{area.Min.X,area.Min.Y},{area.Max.X,area.Min.Y},{area.Max.X,area.Max.Y},{area.Min.X,area.Max.Y}}};
            drawHighlight(box,area.Title.c_str(),IM_COL32(120,192,242,42),IM_COL32(156,216,255,235),t.X(2.0f),hoveredTab==MapAtlas::FirstModTab+i);
        }
    }
    const bool scorned=active==MapAtlas::ScornedTab;
    if(scorned&&scornedArt.GetTexID()&&tile(scornedArt,MapAtlas::Scorned,IM_COL32_WHITE)){
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasArtwork=true;
#endif
    }
    // Always draw region highlight on hover/active even if static transport outlines are toggled off.
    if(active==MapAtlas::OverviewTab&&hoveredTab>=MapAtlas::FirstRegionTab&&hoveredTab<MapAtlas::TabCount){
        const auto& reg=MapAtlas::SurfaceAreas[hoveredTab-MapAtlas::FirstRegionTab];
        drawHighlight(reg.Shape,reg.Name.data(),IM_COL32(236,204,128,44),IM_COL32(246,216,144,235),t.X(2.2f),true);
    }else if(!MapAtlas::IsModTab(active)&&active>=MapAtlas::FirstRegionTab&&static_cast<std::size_t>(active-MapAtlas::FirstRegionTab)<MapAtlas::SurfaceAreas.size()){
        const auto& reg=MapAtlas::SurfaceAreas[static_cast<std::size_t>(active-MapAtlas::FirstRegionTab)];
        drawHighlight(reg.Shape,reg.Name.data(),IM_COL32(236,204,128,28),IM_COL32(246,216,144,225),t.X(2.0f),false);
    }
    // Live surface polygons already drive SurfaceAreas; do not draw a second outline over them.
    if(MapAtlas::LiveAreas.empty()&&!onCustomWorldModTab&&!scorned&&Data.Snapshot.contains("LiveRegions")&&Data.Snapshot["LiveRegions"].is_array()){
        for(const auto& row:Data.Snapshot["LiveRegions"]){
            if(!row.is_object()||!row.contains("Polygon")||!row["Polygon"].is_array()||row["Polygon"].size()<3)continue;
            const auto name=ItemPresentation::Text(row,"Name");
            const auto lowName=LowerAsciiMap(name);
            bool alreadyKnown=false;
            for(const auto& sa:MapAtlas::SurfaceAreas)if(LowerAsciiMap(sa.Name)==lowName){alreadyKnown=true;break;}
            if(!alreadyKnown)for(const auto& ra:MapAtlas::Registered)if(LowerAsciiMap(ra.Title)==lowName){alreadyKnown=true;break;}
            if(alreadyKnown)continue;
            std::vector<MapProjection::Point> poly;
            poly.reserve(row["Polygon"].size());
            for(const auto& pt:row["Polygon"]){
                if(pt.is_array()&&pt.size()>=2&&pt[0].is_number()&&pt[1].is_number())
                    poly.push_back({pt[0].get<double>(),pt[1].get<double>()});
            }
            if(poly.size()<3)continue;
            const bool isHovered=hoveredWorld&&MapAtlas::Contains(poly,*hoveredWorld);
            if(isHovered){
                drawHighlight(poly,name.c_str(),IM_COL32(138,214,176,48),IM_COL32(160,236,196,240),t.X(2.2f),true);
            }else if(Data.ShowTransportOutlines){
                for(const auto& pt:poly)draw->PathLineTo(screen(pt));
                draw->PathStroke(IM_COL32(150,214,182,190),ImDrawFlags_Closed,t.X(1.3f));
            }
        }
    }
    if(!Data.ShowTransportOutlines)return;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AtlasOutlinesDrawn=true;
#endif

    const auto outline=[&](std::span<const MapProjection::Point> shape,const auto& toScreen){
        for(const auto point:shape)draw->PathLineTo(toScreen(point));
        draw->PathStroke(IM_COL32(224,196,127,180),ImDrawFlags_Closed,t.X(1.2f));
    };
    if(active==MapAtlas::OverviewTab){
        for(const auto& area:MapAtlas::SurfaceAreas)outline(area.Shape,screen);
        if(!Data.NativeProjection.Valid())return;
        const auto insetScreen=[&](MapProjection::Point uv){return screen(Data.NativeProjection.ToWorld(uv));};
        outline(MapAtlas::ScornedDisplayRaid,insetScreen);
        outline(MapAtlas::ScornedDisplayHub,insetScreen);
    }else if(scorned){
        outline(MapAtlas::ScornedRaid,screen);
        outline(MapAtlas::ScornedHub,screen);
        draw->AddText(screen({-797000,688000}),IM_COL32(255,220,164,255),"Raid area");
    }else if(!MapAtlas::IsModTab(active)&&active>=MapAtlas::FirstRegionTab&&static_cast<std::size_t>(active-MapAtlas::FirstRegionTab)<MapAtlas::SurfaceAreas.size()){
        outline(MapAtlas::SurfaceAreas[static_cast<std::size_t>(active-MapAtlas::FirstRegionTab)].Shape,screen);
    }
}

inline void DrawAtlasLandmarks(ImDrawList* draw,ImVec2 origin){
    const auto& t=HelpyImGuiTheme::Current;
    const bool modTab=MapAtlas::IsModTab(Data.AtlasTabs.Active);
    const std::string_view activeTabWorld=modTab?std::string_view(MapAtlas::ModArea(Data.AtlasTabs.Active).World):std::string_view(MapAreas::DefaultWorld);
    for(const auto& marker:RegisteredMarkers){
        if(!MapAreas::SameWorld(marker.World,activeTabWorld)||!Data.Projection.Contains(marker.At))continue;
        const auto point=MapScreen(origin,marker.At);const float r=t.X(4.5f);
        draw->AddCircleFilled(point,r+2,IM_COL32(15,13,10,255));
        draw->AddCircleFilled(point,r,IM_COL32(150,200,236,255));
        if(modTab&&!marker.Label.empty()){
            const ImVec2 at{point.x+t.X(8),point.y-t.Y(16)};
            const auto size=ImGui::CalcTextSize(marker.Label.c_str());
            draw->AddRectFilled({at.x-3,at.y-1},{at.x+size.x+3,at.y+size.y+1},IM_COL32(15,13,10,222),3);
            draw->AddText(at,ImGui::GetColorU32(t.text),marker.Label.c_str());
        }
        if(ImGui::IsMouseHoveringRect({point.x-r-2,point.y-r-2},{point.x+r+2,point.y+r+2}))
            HelpyImGuiTheme::Tooltip("%s",(marker.Label+(marker.Kind.empty()?std::string{}:" ("+marker.Kind+")")+"\nAdded by "+marker.Owner).c_str());
    }
    for(const auto& [xy,label]:std::array{
        std::pair{MapAtlas::MainlandPortal,"Mainland portal"},
        std::pair{MapAtlas::ScornedPortal,"Rasthin's Rest portal"}}){
        if(!Data.Projection.Contains(xy))continue;
        const auto point=MapScreen(origin,xy);
        const float r=t.X(5);
        const auto gold=ImGui::GetColorU32(t.accentHover);
        draw->AddCircleFilled(point,r+2,IM_COL32(15,13,10,255));
        draw->AddQuadFilled({point.x,point.y-r},{point.x+r,point.y},{point.x,point.y+r},{point.x-r,point.y},gold);
        const ImVec2 at{point.x+t.X(9),point.y-t.Y(18)};
        const auto size=ImGui::CalcTextSize(label);
        draw->AddRectFilled({at.x-3,at.y-1},{at.x+size.x+3,at.y+size.y+1},IM_COL32(15,13,10,222),3);
        draw->AddText(at,ImGui::GetColorU32(t.text),label);
    }
}

inline void Render(){
    if(!Data.NativeFiltersRestored&&HelpyMapCache::Current().Ready){const auto& filters=HelpyMapCache::Current().Filters;Data.ShowPlayers=filters.Players;Data.ShowLodestones=filters.Lodestones;Data.ShowPlaced=filters.Placements;Data.ShowResources=filters.Resources;Data.ShowAI=filters.AI;Data.ShowChests=filters.Chests;Data.NativeFiltersRestored=true;}
    Poll();ApplyAtlasView();
    try{SpawnToolsPanel::RefreshSnapshot(-1);}
    catch(const std::exception& error){Data.Error=error.what();}
    const auto& t=HelpyImGuiTheme::Current;
    const auto inlineIfRoom=[](float needed){const auto right=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x;
        if(right-ImGui::GetItemRectMax().x>needed+ImGui::GetStyle().ItemSpacing.x)ImGui::SameLine();};
    const bool scorned=Data.AtlasVisible&&Data.AtlasTabs.Active==MapAtlas::ScornedTab;
    const auto artwork=scorned&&LoadScornedArtwork?LoadScornedArtwork():ImTextureRef{};
    if(Data.AtlasVisible){
        inlineIfRoom(t.X(180));
        HelpyImGuiTheme::Toggle("Transport outlines",&Data.ShowTransportOutlines);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasTransportOutlines=HelpyPreviewHooks::LastRect();
#endif
        if(ImGui::IsItemHovered()||ImGui::IsItemFocused())
            HelpyImGuiTheme::Tooltip("Show region boundaries and portal landmarks over the game map.");
    }
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AtlasArtwork=false;HelpyPreviewHooks::AtlasOutlinesDrawn=false;
    HelpyPreviewHooks::AtlasLocalPin.reset();
#endif
    if(HelpyImGuiTheme::SoftButton("Fit map")){
        Data.AtlasTabs.Pause();Data.FocusPlayer=false;Data.FitRequested=true;Data.Center={.5,.5};
    }
    if(Data.AtlasVisible){
        const auto player=AtlasPlayer();
        const bool available=player&&MapAtlas::ContainsSurface(*player);
        inlineIfRoom(t.X(85));
        ImGui::BeginDisabled(!available);
        if(HelpyImGuiTheme::SoftButton("Find player")&&available){
            Data.AtlasTabs.Pause();Data.AtlasTabs.Requested=MapAtlas::CoordinateTab(*player);
            Data.FocusPlayer=true;
        }
        ImGui::EndDisabled();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasFindPlayer=HelpyPreviewHooks::LastRect();
#endif
    }
    inlineIfRoom(t.X(68));
    auto& mapCache=HelpyMapCache::Current();
    const auto refreshDetails=std::string("Refresh game region names, boundaries, map layers, loaded markers and player positions.\nNative markers: ")+(Data.Snapshot.value("MarkersScanning",false)?"checking loaded areas":"current snapshot")+"\n"+mapCache.Status+"\nInstalled game: "+HelpyEnvironment::GameVersion+"\nOnline filter data changes only after a confirmed installed game build change. Cached locations remain visible. No world or save edits.";
    if(HelpyLoadingIndicator::RefreshButton("Refresh",Data.Pending||Data.Snapshot.value("MarkersScanning",false)||HelpyMapCache::Busy(),refreshDetails)){SyncRegistered(true);Data.Next={};Data.Error.clear();if(HelpyMapCache::RefreshEligible())HelpyMapCache::Refresh();}
    inlineIfRoom(t.X(160));ImGui::SetNextItemWidth(t.X(120));
    const float fit=static_cast<float>(Data.View.FitZoom());
    float zoom=std::clamp(Data.Zoom/fit,1.f,32.f/fit);
    if(ImGui::SliderFloat("Zoom",&zoom,1.f,32.f/fit,"%.1fx",ImGuiSliderFlags_Logarithmic))Data.Zoom=zoom*fit;
    if(!scorned||Data.BuildingPick){
        inlineIfRoom(t.X(70));if(HelpyImGuiTheme::SoftButton(Data.BuildingPick?"Cancel build":"Build...")){Data.BuildingPick=!Data.BuildingPick;if(Data.BuildingPick){Data.Operation=1;Data.Permanent=true;Data.Status="Click the map to choose a building or prefab position.";}}
    }
    inlineIfRoom(t.X(108));
    if(HelpyImGuiTheme::SoftButton("Coordinates..."))OpenDirectCoordinates();
    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Paste, copy, or type shareable world coordinates (X, Y, optional Z) and teleport directly.");
    if(scorned){
        inlineIfRoom(t.X(165));
        const bool available=Data.Snapshot.value("ScornedTravel",false)&&SpawnToolRequests::IsAvailable()&&!Data.SpawnPending;
        ImGui::BeginDisabled(!available);
        if(HelpyImGuiTheme::SoftButton("Travel to Rasthin's Rest"))OpenScornedEntrance();
        ImGui::EndDisabled();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasScornedTravel=HelpyPreviewHooks::LastRect();
#endif
        if(!available&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            HelpyImGuiTheme::Tooltip("Connect to an Ashenfall host with the Scorned travel update.");
    }else if(Data.AtlasVisible&&MapAtlas::IsModTab(Data.AtlasTabs.Active)){
        const auto& area=MapAtlas::ModArea(Data.AtlasTabs.Active);
        if(area.LandingLocation){
            const std::string btn="Travel to "+area.Title;
            inlineIfRoom(ImGui::CalcTextSize(btn.c_str()).x+t.X(28));
            const bool available=SpawnToolRequests::IsAvailable()&&!Data.SpawnPending;
            ImGui::BeginDisabled(!available);
            if(HelpyImGuiTheme::SoftButton(btn.c_str()))OpenModRegionLanding(area);
            ImGui::EndDisabled();
            if(!available&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                HelpyImGuiTheme::Tooltip("Load a world to travel to this modded region.");
        }
    }
    inlineIfRoom(t.X(60));
    const bool moreOpen=HelpyMenu::BeginMore("map-actions","More",340.f);
#if defined(HELPY_PREVIEW)
    if(!moreOpen)HelpyPreviewHooks::MapMore=HelpyPreviewHooks::LastRect();
#endif
    if(moreOpen){
#if defined(HELPY_PREVIEW)
        const auto pos=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
        HelpyPreviewHooks::MapMorePopup={pos.x,pos.y,pos.x+size.x,pos.y+size.y};
#endif
        HelpyImGuiTheme::Toggle("Party",&Data.ShowParty);
        if(HelpyImGuiTheme::Toggle("Players",&Data.ShowPlayers))SaveNativeFilters();
        if(HelpyImGuiTheme::Toggle("Chests",&Data.ShowChests)){SaveNativeFilters();Data.Next={};}
        ImGui::Separator();
        ImGui::TextWrapped("Click a zone to open it. Drag to pan, scroll to zoom, or right-click for actions.");
        ImGui::EndPopup();
    }
    Filters();ImGui::SameLine();ImGui::SetNextItemWidth(std::min(t.X(300),ImGui::GetContentRegionAvail().x));HelpyTextInput::InputTextWithHint("##map-marker-search","Find iron, oak, chest, lore...",Data.MarkerSearch,sizeof(Data.MarkerSearch));
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapMarkerSearch=HelpyPreviewHooks::LastRect();
#endif
    if(!scorned&&Data.Snapshot.value("MarkersScanning",false))ImGui::TextDisabled("Discovering loaded map markers...");
    if(Data.AtlasVisible&&MapAtlas::IsModTab(Data.AtlasTabs.Active)){
        const auto& area=MapAtlas::ModArea(Data.AtlasTabs.Active);
        std::string meta=area.Group.empty()?("Modded map · "+area.Owner):(area.Group+" · "+area.Owner);
        if(!area.RegionTag.empty())meta+=" · "+area.RegionTag;
        if(area.PowerLevel>0)meta+=" · Power "+std::to_string(area.PowerLevel);
        if(!area.Description.empty())meta+=" — "+area.Description;
        ImGui::TextDisabled("%s",meta.c_str());
    }
    if(Data.HasPoint)ImGui::TextDisabled("Selected: X %.0f   Y %.0f",Data.Point.X,Data.Point.Y);
    else if(Data.AtlasVisible&&Data.AtlasTabs.Active==MapAtlas::OverviewTab)ImGui::TextDisabled("Click a zone to open it. Right-click for actions.");
    else ImGui::TextDisabled("Select a map location or party member.");
    if(!Data.PartyPicking.empty()){ImGui::TextWrapped("Select the member's destination with LMB. Dragging still pans; no teleport occurs before confirmation.");ImGui::SameLine();if(ImGui::SmallButton("Cancel destination"))Data.PartyPicking.clear();}
    if(!Data.Error.empty())ImGui::TextWrapped("%s",Data.Error.c_str());
    if(Data.SpawnPending&&Data.TravelAction){
        const auto& snapshot=SpawnToolsPanel::UiSnapshot;
        const bool ours=snapshot.value("_RequestId",uint64_t{})==Data.SpawnPending;
        const auto progress=ours?snapshot.value("MapTravel",Json::object()):Json::object();
        const auto phase=progress.value("Phase",std::string("Queued"));
        const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-Data.ActionRequested).count();
        const auto label=phase+" · "+std::to_string(seconds)+"s";
        // Indeterminate: native streaming does not expose a truthful percentage.
        ImGui::ProgressBar(-static_cast<float>(ImGui::GetTime()),ImVec2(-1,t.Y(8)),"");
        ImGui::TextUnformatted(label.c_str());
        if(!progress.value("Committed",false)){
            ImGui::SameLine();ImGui::BeginDisabled(Data.CancelSent);
            if(ImGui::SmallButton(Data.CancelSent?"Cancelling...":"Cancel travel")){SpawnToolRequests::Cancel();Data.CancelSent=true;}
            ImGui::EndDisabled();
        }
        if(ours)Data.Status=ItemPresentation::Text(snapshot,"Status");
    }
    if(Data.BuildingAction&&(Data.SpawnPending||!Data.PlacementResult.empty())){
        const bool active=Data.PlacementResult.value("Active",false),saved=Data.PlacementResult.value("Permanent",false)&&Data.PlacementResult.contains("File");
        ImGui::PushStyleColor(ImGuiCol_Text,Data.SpawnPending?t.info:active?t.success:saved?t.warning:t.error);
        ImGui::TextWrapped("%s",Data.SpawnPending?"Placing building... waiting for the runtime result.":active?"Building placement confirmed.":saved?"Placement saved, but not active yet. Do not place a duplicate.":"Building placement failed.");ImGui::PopStyleColor();
        if(Data.PlacementResult.contains("Error"))ImGui::TextWrapped("%s",ItemPresentation::Text(Data.PlacementResult,"Error").c_str());
        if(Data.PlacementResult.contains("Location"))ImGui::TextWrapped("Position: %s",Data.PlacementResult["Location"].dump().c_str());
        if(saved)ImGui::TextWrapped("Saved placement: %s",ItemPresentation::Text(Data.PlacementResult,"File").c_str());
    }
    if(!Data.Status.empty())ImGui::TextWrapped("%s",Data.Status.c_str());
    const auto available=ImGui::GetContentRegionAvail();
    const bool dockParty=Data.ShowParty&&!Data.PartyDetached&&!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Party);
    const auto spacing=ImGui::GetStyle().ItemSpacing;
    const float partyWidth=dockParty&&Data.AtlasVisible&&available.x>=t.X(640)
        ?std::clamp(available.x*.31f,t.X(228),t.X(300)):0;
    const float partyHeight=dockParty&&partyWidth==0
        ?(Data.AtlasVisible?std::clamp(available.y*.24f,t.Y(100),t.Y(180)):std::clamp(available.y*.36f,t.Y(180),t.Y(240)))+spacing.y:0;
    const float width=std::max(t.X(160),available.x-(partyWidth>0?partyWidth+spacing.x:0));
    const float height=std::max(t.Y(160),available.y-t.Y(24)-partyHeight);
    const auto min=ImGui::GetCursorScreenPos();const ImVec2 max(min.x+width,min.y+height);
    Data.View={width,height,Data.Projection.Valid()?Data.Projection.HalfWidth/Data.Projection.HalfHeight:1,Data.Zoom,Data.Center,HelpyControllerInput::Selection.Controller};
    if(Data.FitRequested){Data.View.Zoom=Data.View.FitZoom();Data.FitRequested=false;}
    if(Data.FocusPlayer&&Data.AtlasTabs.Active==Data.AtlasTabs.Requested){
        if(const auto player=AtlasPlayer();player&&Data.Projection.Contains(*player)){
            Data.View.Zoom=std::max(Data.View.Zoom,Data.View.FitZoom()*2);
            Data.View.Center=Data.Projection.ToUV(*player);
        }
        Data.FocusPlayer=false;
    }
    if(Data.AtlasVisible&&Data.AtlasTabs.Following){
        if(const auto player=AtlasPlayer();player&&Data.Projection.Contains(*player))Data.View.Center=Data.Projection.ToUV(*player);
    }
    Data.View.Clamp();
    ImGui::InvisibleButton("##world-map",ImVec2(width,height),ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_EnableNav);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapCanvasID=ImGui::GetItemID();HelpyPreviewHooks::MapCanvasWindow=ImGui::GetCurrentWindow()->ID;
#endif
    HelpyControllerInput::NavigationCanvas=ImGui::GetItemID();
    if(std::exchange(FocusCanvas,false)){
        auto* window=ImGui::GetCurrentWindow();
        ImGui::FocusWindow(window,ImGuiFocusRequestFlags_UnlessBelowModal);
        ImGui::SetFocusID(HelpyControllerInput::NavigationCanvas,window);
        ImGui::SetNavCursorVisible(true);ImGui::ScrollToItem();
    }
    auto& io=ImGui::GetIO();const bool controllerMap=ImGui::IsItemFocused()&&HelpyControllerInput::Selection.Controller&&!HelpyControllerInput::PointerUsing;
    const bool hovered=ImGui::IsItemHovered()||controllerMap;const ImVec2 pointer=controllerMap?ImVec2(min.x+width*.5f,min.y+height*.5f):io.MousePos;
    if(controllerMap){
        const auto motion=HelpyControllerPointer::Motion(HelpyControllerInput::PhysicalPad.sThumbLX,HelpyControllerInput::PhysicalPad.sThumbLY,io.DeltaTime,600);
        if(motion.X!=0||motion.Y!=0)Data.AtlasTabs.Pause();
        Data.View.Pan({-motion.X,-motion.Y});
        if(ImGui::IsKeyPressed(ImGuiKey_GamepadL3,false))Data.View.ZoomAt(Data.View.Zoom*1.25,{width*.5,height*.5});
        if(ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp,false))Data.View.ZoomAt(Data.View.Zoom/1.25,{width*.5,height*.5});
    }
    if(hovered&&ImGui::IsMouseClicked(ImGuiMouseButton_Left))Data.Dragged=false;
    if(hovered&&io.MouseWheel!=0)Data.View.ZoomAt(Data.View.Zoom*std::pow(1.2,io.MouseWheel),{pointer.x-min.x,pointer.y-min.y});
    if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(ImGuiMouseButton_Left)){Data.Dragged=true;Data.AtlasTabs.Pause();Data.View.Pan({io.MouseDelta.x,io.MouseDelta.y});}
    Data.Zoom=static_cast<float>(Data.View.Zoom);Data.Center=Data.View.Center;
    const auto span=Data.View.Span();const ImVec2 uvMin(static_cast<float>(Data.Center.X-span.X/2),static_cast<float>(Data.Center.Y-span.Y/2)),uvMax(static_cast<float>(Data.Center.X+span.X/2),static_cast<float>(Data.Center.Y+span.Y/2));
    auto* draw=ImGui::GetWindowDrawList();draw->AddRectFilled(min,max,ImGui::GetColorU32(t.panelAlt));
    const bool imageReady=Data.NativeProjection.Valid()&&Data.Texture&&Data.Texture->Status==ImTextureStatus_OK&&Data.Projection.Valid();
    draw->PushClipRect(min,max,true);
    const auto drawRaster=[&](ImTextureRef texture,ImU32 tint){
        const MapProjection::Point a{std::max(0.0f,uvMin.x),std::max(0.0f,uvMin.y)},b{std::min(1.0f,uvMax.x),std::min(1.0f,uvMax.y)};
        const auto start=Data.View.ToPixel(a),end=Data.View.ToPixel(b);
        draw->AddImage(texture,{min.x+static_cast<float>(start.X),min.y+static_cast<float>(start.Y)},
            {min.x+static_cast<float>(end.X),min.y+static_cast<float>(end.Y)}, {static_cast<float>(a.X),static_cast<float>(a.Y)},{static_cast<float>(b.X),static_cast<float>(b.Y)},tint);
    };
    const auto hoverWorldForAtlas=hovered?Data.View.WorldAt(Data.Projection,{pointer.x-min.x,pointer.y-min.y}):std::nullopt;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::TerrainCellsDrawn=0;
#endif
    if(Data.AtlasVisible){
        DrawAtlas(draw,min,imageReady,artwork,hoverWorldForAtlas);
        if(!imageReady&&!scorned&&!MapAtlas::IsModTab(Data.AtlasTabs.Active))
            draw->AddText(ImVec2(min.x+t.X(14),min.y+t.Y(14)),ImGui::GetColorU32(t.textDisabled),SpawnToolRequests::IsAvailable()?"Loading the native world map...":"World map not cached yet. Load a world or download initial assets in Settings.");
    }
    else if(imageReady)drawRaster(Data.Texture->GetTexRef(),IM_COL32_WHITE);
    else draw->AddText(ImVec2(min.x+t.X(14),min.y+t.Y(14)),ImGui::GetColorU32(t.textDisabled),SpawnToolRequests::IsAvailable()?"Loading the native world map...":"World map not cached yet. Load a world or download initial assets in Settings.");
    if(RiskOverlayActive()&&Data.Projection.Valid()){
        // Unchecked space is yellow. Colored points represent recent measured
        // footprints, not a fabricated whole-map safety classification.
        draw->AddRectFilled(min,max,IM_COL32(235,185,45,24));const auto [player,guid]=RiskIdentity();const auto now=PartyMemberView::Now();
        if(imageReady&&Data.NativeProjection.Valid())for(const auto& run:Data.Ocean.Runs){
            const auto pixel=[&](MapProjection::Point uv){
                return Data.View.ToPixel(Data.AtlasVisible?Data.Projection.ToUV(Data.NativeProjection.ToWorld(uv)):uv);
            };
            const auto a=pixel({double(run.Left)/MapOceanMask::Mask::Side,double(run.Y)/MapOceanMask::Mask::Side});
            const auto b=pixel({double(run.Right)/MapOceanMask::Mask::Side,double(run.Y+1)/MapOceanMask::Mask::Side});
            const auto frameMin=Data.View.ToPixel({0,0}),frameMax=Data.View.ToPixel({1,1});
            const ImVec2 lo{min.x+float(std::max({0.,a.X,frameMin.X})),min.y+float(std::max({0.,a.Y,frameMin.Y}))};
            const ImVec2 hi{min.x+float(std::min({Data.View.Width,b.X,frameMax.X})),min.y+float(std::min({Data.View.Height,b.Y,frameMax.Y}))};
            if(hi.x>lo.x&&hi.y>lo.y)draw->AddRectFilled(lo,hi,IM_COL32(225,45,40,115));
        }
        for(const auto& sample:Data.RiskSamples){if(sample.Player!=player||sample.Guid!=guid||guid.empty())continue;const auto risk=MapTeleportRisk::Read(sample.Observation,now);if(risk==MapTeleportRisk::Level::Unknown)continue;
            const auto pixel=Data.View.ToPixel(Data.Projection.ToUV(sample.Point));const ImVec2 at{min.x+static_cast<float>(pixel.X),min.y+static_cast<float>(pixel.Y)};
            if(at.x<min.x||at.x>max.x||at.y<min.y||at.y>max.y)continue;const auto uv=Data.NativeProjection.ToUV(sample.Point);
            const bool ocean=Data.NativeProjection.Contains(sample.Point)&&Data.Ocean.Contains(uv.X,uv.Y);
            const auto color=risk==MapTeleportRisk::Level::Lower&&!ocean?IM_COL32(60,210,100,155):IM_COL32(235,65,55,180);
            draw->AddCircleFilled(at,t.X(8),color);draw->AddCircle(at,t.X(9),color,16,t.X(1));
        }
        const ImVec2 label{min.x+t.X(12),min.y+t.Y(10)};
        const char* text="Teleport advice: red ocean or landing issue, yellow unknown, green checked.";
        const float wrap=std::max(1.f,max.x-label.x-t.X(12));
        const auto extent=ImGui::CalcTextSize(text,nullptr,false,wrap);
        draw->AddRectFilled({label.x-t.X(5),label.y-t.Y(4)},{label.x+extent.x+t.X(5),label.y+extent.y+t.Y(4)},IM_COL32(10,10,10,205),t.X(3));
        const ImVec4 clip{min.x,min.y,max.x,max.y};
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),label,ImGui::GetColorU32(t.text),text,nullptr,wrap,&clip);
    }
    if(Data.AtlasVisible&&Data.ShowTransportOutlines)DrawAtlasLandmarks(draw,min);
    const Json* hoveredPlayer=nullptr;float playerDistance=t.X(11)*t.X(11);
    if(Data.ShowPlayers&&Data.Projection.Valid()&&Data.Snapshot.contains("Players")&&Data.Snapshot["Players"].is_array())for(const auto& player:Data.Snapshot["Players"]){
        if(!player.is_object()||!player.contains("Location")||!player["Location"].is_array()||player["Location"].size()!=3)continue;
        const auto& location=player["Location"];if(!location[0].is_number()||!location[1].is_number())continue;
        if(Data.AtlasVisible&&!SurfacePosition(player))continue;
        const MapProjection::Point xy{location[0].get<double>(),location[1].get<double>()};if(!Data.Projection.Contains(xy))continue;const auto uv=Data.Projection.ToUV(xy);
        if(uv.X<uvMin.x||uv.X>uvMax.x||uv.Y<uvMin.y||uv.Y>uvMax.y)continue;
        const auto pixel=Data.View.ToPixel(uv);const ImVec2 point(min.x+static_cast<float>(pixel.X),min.y+static_cast<float>(pixel.Y));
        const auto color=PartyMemberView::NativeColor(player);const auto tint=color?ImGui::GetColorU32(*color):IM_COL32_WHITE;
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapPlayerTints[ItemPresentation::Text(player,"Path")]=tint;
        if(Data.AtlasVisible&&player.value("IsLocal",false))HelpyPreviewHooks::AtlasLocalPin=point;
#endif
        const bool portrait=PlayerPortraitPicker::DrawCached(PlayerPortraitPicker::Icon(player),{point.x-t.X(12),point.y-t.Y(12)},{point.x+t.X(12),point.y+t.Y(12)},tint);
        if(!portrait)draw->AddCircleFilled(point,t.X(6),color?tint:ImGui::GetColorU32(t.accentHover));draw->AddCircle(point,t.X(portrait?13:7),tint);
        const float distance=(pointer.x-point.x)*(pointer.x-point.x)+(pointer.y-point.y)*(pointer.y-point.y);
        if(hovered&&distance<playerDistance){playerDistance=distance;hoveredPlayer=&player;}
    }
    const Json* hoveredMarker=nullptr;float nearest=t.X(11)*t.X(11);
    const auto screen=[&](MapProjection::Point xy){return MapScreen(min,xy);};
    const auto query=MapFilters::Fold(Data.MarkerSearch);
    const MapFilters::Marker* hoveredReference=nullptr;size_t referenceCount=0;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MapReferenceMatches=0;HelpyPreviewHooks::MapReferenceClusters=0;
#endif
    if(mapCache.Data&&mapCache.Filters.ShowCached&&Data.Projection.Valid()){
        if(Data.FilteredData!=mapCache.Data.get()||Data.FilterRevision!=mapCache.Revision||Data.FilteredQuery!=query){
            Data.FilteredData=mapCache.Data.get();Data.FilterRevision=mapCache.Revision;Data.FilteredQuery=query;Data.FilteredMarkers.clear();
            for(size_t i=0;i<mapCache.Data->Markers.size();++i){const auto& marker=mapCache.Data->Markers[i];if(mapCache.Filters.Shows(mapCache.Data->Categories[marker.Category])&&MapFilters::MatchesFolded(marker.Search,query))Data.FilteredMarkers.push_back(i);}
        }
        // Screen-space grouping bounds draw work while retaining every matching
        // location in the filter index. Zooming separates nearby references.
        struct Cluster{size_t Index=0,Count=0;ImVec2 At;bool Mixed=false;};std::map<std::pair<int,int>,Cluster> clusters;
        const float cell=std::max(t.X(18),std::sqrt(width*height/1600.f));
        for(const auto index:Data.FilteredMarkers){const auto& marker=mapCache.Data->Markers[index];if(!Data.Projection.Contains({marker.X,marker.Y}))continue;const auto at=screen({marker.X,marker.Y});if(at.x<min.x||at.x>max.x||at.y<min.y||at.y>max.y)continue;
            auto& group=clusters[{static_cast<int>((at.x-min.x)/cell),static_cast<int>((at.y-min.y)/cell)}];if(!group.Count){group.Index=index;group.At=at;}else if(mapCache.Data->Markers[group.Index].Category!=marker.Category)group.Mixed=true;++group.Count;
        }
        for(const auto& [key,group]:clusters){const auto& marker=mapCache.Data->Markers[group.Index];const auto& category=mapCache.Data->Categories[marker.Category];
            MapLayerIcons::Resource(HelpyGlyphs::Resource(category.Group,MapFilters::Fold(category.Name)),category.Name,group.At,t.X(18),group.Mixed);
            if(group.Count>1){const ImVec2 badge{group.At.x+t.X(6),group.At.y-t.Y(6)};draw->AddCircleFilled(badge,t.X(3),ImGui::GetColorU32(t.accent));}
            const float distance=(pointer.x-group.At.x)*(pointer.x-group.At.x)+(pointer.y-group.At.y)*(pointer.y-group.At.y);
            if(hovered&&distance<nearest){nearest=distance;hoveredReference=&marker;referenceCount=group.Count;}
        }
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapReferenceMatches=Data.FilteredMarkers.size();HelpyPreviewHooks::MapReferenceClusters=clusters.size();
#endif
    }
    if(Data.Projection.Valid()&&Data.Snapshot.contains("Markers"))for(const auto& marker:Data.Snapshot["Markers"]){
        const auto kind=ItemPresentation::Text(marker,"Kind");const bool placed=marker.value("Managed",false);
        if(!(kind=="Chest"?Data.ShowChests:kind=="Lodestone"?Data.ShowLodestones:placed?Data.ShowPlaced:kind=="Resource"?Data.ShowResources:Data.ShowAI))continue;
        if(!MapFilters::MatchesFolded(MapFilters::Fold(ItemPresentation::Text(marker,"Name")+" "+kind),query))continue;
        const auto& loc=marker.at("Location");const MapProjection::Point xy{loc[0].get<double>(),loc[1].get<double>()};if(!Data.Projection.Contains(xy))continue;
        const auto at=screen(xy);if(at.x<min.x||at.x>max.x||at.y<min.y||at.y>max.y)continue;
        const float r=t.X(kind=="Lodestone"?7:4);const auto color=ImGui::GetColorU32(placed?t.accentHover:kind=="Lodestone"?ImVec4(0.55f,0.8f,1,1):kind=="Resource"?ImVec4(0.55f,0.78f,0.57f,1):ImVec4(0.9f,0.5f,0.45f,1));
        draw->AddCircleFilled(at,r+2,IM_COL32(8,8,8,230));
        if(kind=="Lodestone"){draw->AddQuadFilled({at.x,at.y-r},{at.x+r,at.y},{at.x,at.y+r},{at.x-r,at.y},color);draw->AddCircle(at,r+3,color);}
        else if(kind=="AI")draw->AddTriangleFilled({at.x,at.y-r},{at.x+r,at.y+r},{at.x-r,at.y+r},color);
        else if(kind=="Chest")MapLayerIcons::Draw("chests",at,t.Y(20));else if(kind=="Resource")draw->AddCircleFilled(at,r,color);else draw->AddRectFilled({at.x-r,at.y-r},{at.x+r,at.y+r},color);
        const float distance=(pointer.x-at.x)*(pointer.x-at.x)+(pointer.y-at.y)*(pointer.y-at.y);
        if(hovered&&distance<nearest){nearest=distance;hoveredMarker=&marker;hoveredReference=nullptr;}
#if defined(HELPY_PREVIEW)
        if(kind=="Lodestone")HelpyPreviewHooks::MapLodestone={at.x-r,at.y-r,at.x+r,at.y+r};
        if(kind=="Chest")HelpyPreviewHooks::MapChest={at.x-t.X(10),at.y-t.Y(10),at.x+t.X(10),at.y+t.Y(10)};
#endif
    }
    if(Data.HasPoint&&Data.Projection.Contains(Data.Point)){
        const auto at=screen(Data.Point);const float r=t.X(9);const auto gold=ImGui::GetColorU32(t.accentHover);
        draw->AddCircleFilled(at,r+3,IM_COL32(0,0,0,210));draw->AddCircle(at,r,gold,24,2);
        draw->AddLine({at.x-r-5,at.y},{at.x+r+5,at.y},gold,2);draw->AddLine({at.x,at.y-r-5},{at.x,at.y+r+5},gold,2);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::MapSelected={at.x-r,at.y-r,at.x+r,at.y+r};
#endif
    }
    const auto hit=hovered?Data.View.WorldAt(Data.Projection,{pointer.x-min.x,pointer.y-min.y}):std::nullopt;
    const auto released=[&](ImGuiMouseButton button){
        return ImGui::IsMouseReleased(button)&&ImRect(min,max).Contains(io.MouseClickedPos[button]);
    };
    const bool select=(released(ImGuiMouseButton_Left)&&!Data.Dragged)||
        (controllerMap&&ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown,false));
    const bool context=released(ImGuiMouseButton_Right)||
        (controllerMap&&ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft,false));
    const bool displayInset=hit&&Data.AtlasVisible&&imageReady&&MapAtlas::ScornedDisplayOnly(*hit);
    const auto active=Data.AtlasTabs.Active;
    const auto zone=displayInset?MapAtlas::ScornedTab:
        (hit&&Data.AtlasVisible&&imageReady&&active==MapAtlas::OverviewTab?MapAtlas::RegionAt(*hit):MapAtlas::OverviewTab);
    const bool openZone=zone!=MapAtlas::OverviewTab&&!Data.Popup&&!Data.BuildingPick&&Data.PartyPicking.empty();
    const bool scornedPoint=hit&&scorned&&MapAtlas::Scorned.Contains(*hit);
    const bool registeredPoint=hit&&Data.AtlasVisible&&!displayInset&&RegisteredAreaAt(*hit)!=nullptr&&!Data.NativeProjection.Contains(*hit);
    const bool mapped=hit&&!displayInset&&(Data.AtlasVisible
        ? (imageReady&&MapAtlas::Mainland.Contains(*hit))||scornedPoint||registeredPoint
        : imageReady);
    if(openZone&&select&&!context){
        Data.AtlasTabs.Pause();
        Data.AtlasTabs.Requested=zone;
    }else if(context&&displayInset){
        ImGui::OpenPopup("##atlas-travel-actions");
    }else if(context&&scornedPoint&&!Data.NativeProjection.Contains(*hit)){
        Data.Point=*hit;Data.HasPoint=true;Data.NearMarker=false;Data.SelectionName.clear();Data.Ground=Json::object();Data.ProbeWanted=false;
        ImGui::OpenPopup("##atlas-travel-actions");
    }else if(mapped){
        const auto point=*hit;const auto now=Clock::now();
        if(!Data.HoverActive||Data.HoverPoint.X!=point.X||Data.HoverPoint.Y!=point.Y){Data.HoverActive=true;Data.HoverPoint=point;Data.HoverStableAt=now+std::chrono::milliseconds(120);Data.HoverGround=Json::object();if(!Data.GroundReadSelected)Data.GroundReadPending=0;}
        const bool nativeActions=Data.NativeProjection.Contains(point);
        const bool areaActions=nativeActions||registeredPoint;
        if(nativeActions&&!Data.Popup&&!Data.Dragged&&now>=Data.HoverStableAt&&!Data.GroundReadPending&&(Data.HoverGround.empty()||now>=Data.HoverFreshUntil))ReadGround(point,false);
        const auto& ground=Data.HoverGround;
        const bool haveZ=now<Data.HoverFreshUntil&&ground.value("GroundAvailable",false)&&ground.contains("Location")&&ground["Location"].is_array()&&ground["Location"].size()==3&&ground["Location"][2].is_number();
        char label[160];if(haveZ)std::snprintf(label,sizeof(label),"X %.0f   Y %.0f   Z %.0f (ground)",point.X,point.Y,ground["Location"][2].get<double>());
        else std::snprintf(label,sizeof(label),"X %.0f   Y %.0f   Z: %s",point.X,point.Y,
            !nativeActions?(registeredPoint?"registered region":"unavailable in this region"):Data.GroundReadPending?"tracing...":ground.empty()?"pause to trace":"ground unavailable");
        draw->AddRectFilled({min.x+4,max.y-t.Y(32)},{max.x-4,max.y-4},IM_COL32(0,0,0,220));draw->AddText(ImVec2(min.x+t.X(10),max.y-t.Y(24)),ImGui::GetColorU32(t.accentHover),label);
        if(context||select){
            const bool resourceClick=!context&&!Data.BuildingPick&&Data.PartyPicking.empty()&&(!hoveredPlayer||playerDistance>nearest);
            if(resourceClick&&hoveredMarker&&ItemPresentation::Text(*hoveredMarker,"Kind")=="Chest")PlayerInventoryPanel::RequestContainer(*hoveredMarker);
            if(resourceClick&&hoveredReference&&referenceCount==1){const auto& category=mapCache.Data->Categories[hoveredReference->Category];Data.ResourceDetails={{"Name",hoveredReference->Name},{"WikiName",category.Name},{"Note",hoveredReference->Note},{"X",hoveredReference->X},{"Y",hoveredReference->Y}};Data.ResourceDetailsWanted=true;}
            if(resourceClick&&hoveredMarker&&ItemPresentation::Text(*hoveredMarker,"Kind")=="Resource"){Data.ResourceDetails=*hoveredMarker;Data.ResourceDetails["X"]=(*hoveredMarker)["Location"][0];Data.ResourceDetails["Y"]=(*hoveredMarker)["Location"][1];Data.ResourceDetailsWanted=true;}
            Data.Point=point;Data.NearMarker=false;Data.SelectionName.clear();
            if(hoveredReference&&referenceCount==1){Data.Point={hoveredReference->X,hoveredReference->Y};Data.SelectionName=hoveredReference->Name+" (cached reference)";}
            if(hoveredMarker){const auto& loc=hoveredMarker->at("Location");Data.Point={loc[0].get<double>(),loc[1].get<double>()};Data.SelectionName=ItemPresentation::Text(*hoveredMarker,"Name");if(ItemPresentation::Text(*hoveredMarker,"Kind")=="Lodestone"){Data.Operation=2;Data.NearMarker=true;}}
            if(hoveredPlayer&&playerDistance<=nearest){const auto& loc=hoveredPlayer->at("Location");Data.Point={loc[0].get<double>(),loc[1].get<double>()};Data.SelectionName=RuneSchemaProfile::Name(*hoveredPlayer);Data.PartySelection=ItemPresentation::Text(*hoveredPlayer,"Path");Data.NearMarker=false;}
            const bool samePoint=haveZ&&Data.Point.X==Data.HoverPoint.X&&Data.Point.Y==Data.HoverPoint.Y;
            Data.HasPoint=true;Data.Ground=samePoint?Data.HoverGround:Json::object();Data.GroundReadPending=0;Data.GroundReadSelected=true;Data.NextGroundRead={};Data.ProbeWanted=Data.Operation!=2&&context&&!samePoint&&nativeActions;
            if(!areaActions&&(context||Data.BuildingPick||!Data.PartyPicking.empty())){
                Data.Status="Map actions are available within the native mainland map or registered mod regions.";
                Data.ProbeWanted=false;
            }else{
                if(!context&&!Data.PartyPicking.empty()){Data.PartyMapPoint=Data.Point;Data.PartyPicking.clear();Data.PartyConfirmWanted=true;Data.ProbeWanted=false;}
                if(context||Data.BuildingPick){Data.ProbeWanted=Data.Operation!=2&&!samePoint&&nativeActions;Data.MapPopupAnchor=pointer;Data.Popup=true;Data.BuildingPick=false;ImGui::OpenPopup("##map-place");}
            }
        }
    }else{Data.HoverActive=false;Data.HoverGround=Json::object();if(!Data.GroundReadSelected)Data.GroundReadPending=0;}
    if(openZone&&!select&&!context&&!ImGui::IsMouseDown(ImGuiMouseButton_Left)&&!hoveredPlayer&&!hoveredMarker&&!hoveredReference)
        HelpyImGuiTheme::Tooltip((std::string("Open ")+std::string(MapAtlas::Title(zone))).c_str());
    if(hoveredPlayer&&playerDistance<=nearest){
        auto label=RuneSchemaProfile::Name(*hoveredPlayer);
        if(const auto region=PartyRegion(*hoveredPlayer);!region.empty())label+=" · "+std::string(region);
        draw->AddRectFilled({min.x+4,min.y+4},{max.x-4,min.y+t.Y(30)},IM_COL32(0,0,0,225));
        draw->AddText({min.x+t.X(10),min.y+t.Y(8)},ImGui::GetColorU32(t.text),label.c_str());
    }else if(hoveredMarker){const auto label=ItemPresentation::Text(*hoveredMarker,"Name")+(ItemPresentation::Text(*hoveredMarker,"Kind")=="Lodestone"?" · RMB for travel options":"");draw->AddRectFilled({min.x+4,min.y+4},{max.x-4,min.y+t.Y(30)},IM_COL32(0,0,0,225));draw->AddText({min.x+t.X(10),min.y+t.Y(8)},ImGui::GetColorU32(t.text),label.c_str());
        if(hoveredMarker->contains("ResourceObservation")&&!Data.Popup){const auto& node=hoveredMarker->at("ResourceObservation");const auto at=node.contains("ObservedUnixMs")&&node["ObservedUnixMs"].is_number_integer()?node["ObservedUnixMs"].get<int64_t>():int64_t{},now=PartyMemberView::Now();
            const auto& location=hoveredMarker->at("Location");const auto markerAt=screen({location[0].get<double>(),location[1].get<double>()});const float radius=t.X(8);
            HelpyImGuiTheme::BeginDetailsTooltip({markerAt.x-radius,markerAt.y-radius},{markerAt.x+radius,markerAt.y+radius});PS::HelpyImGuiTheme::DetailsTextUnformatted(label.c_str());
            if(at>0&&now>=at&&now-at<=10000){if(node.contains("Quantity")&&node["Quantity"].is_number_integer()&&(!node.contains("Maximum")||node["Maximum"].is_number_integer()))PS::HelpyImGuiTheme::DetailsText("%s: %d / %d",ItemPresentation::Text(node,"State").c_str(),node.value("Quantity",0),node.value("Maximum",0));PS::HelpyImGuiTheme::DetailsText("%s",ItemPresentation::Text(node,"TimerReason").c_str());}
            else PS::HelpyImGuiTheme::DetailsText("Observation expired; waiting for a nearby loaded node check.");HelpyImGuiTheme::EndDetailsTooltip();}
    }
    else if(hoveredReference){const auto& category=mapCache.Data->Categories[hoveredReference->Category];const auto label=hoveredReference->Name+" · "+category.Name+" · cached reference"+(referenceCount>1?" ("+std::to_string(referenceCount)+" nearby; zoom in)":"");draw->AddRectFilled({min.x+4,min.y+4},{max.x-4,min.y+t.Y(30)},IM_COL32(0,0,0,225));draw->AddText({min.x+t.X(10),min.y+t.Y(8)},ImGui::GetColorU32(t.text),label.c_str());}
    if(controllerMap){const auto color=ImGui::GetColorU32(t.accentHover);draw->AddCircle(pointer,t.X(8),color,24,2);
        draw->AddLine({pointer.x-t.X(13),pointer.y},{pointer.x+t.X(13),pointer.y},color,2);draw->AddLine({pointer.x,pointer.y-t.Y(13)},{pointer.x,pointer.y+t.Y(13)},color,2);
        const char* help="Left stick: pan | Left stick click: zoom in | North: zoom out | Confirm: open or select | West: actions";const float wrap=std::max(1.f,width-t.X(16));const auto size=ImGui::CalcTextSize(help,nullptr,false,wrap);const ImVec2 at{min.x+t.X(8),max.y-t.Y(42)-size.y};draw->AddRectFilled({at.x-t.X(3),at.y-t.Y(3)},{std::min(max.x,at.x+size.x+t.X(3)),at.y+size.y+t.Y(3)},IM_COL32(0,0,0,220));draw->AddText(nullptr,0,at,color,help,nullptr,wrap);}
    draw->PopClipRect();draw->AddRect(min,max,ImGui::GetColorU32(controllerMap?t.accentHover:t.border));
    bool travel=false;
    if(ImGui::BeginPopup("##atlas-travel-actions")){
        if(scorned&&Data.HasPoint&&MapAtlas::Scorned.Contains(Data.Point)&&ImGui::MenuItem("Copy coordinates")){
            char coordinates[96];std::snprintf(coordinates,sizeof(coordinates),"X %.0f   Y %.0f",Data.Point.X,Data.Point.Y);
            ImGui::SetClipboardText(coordinates);
        }
        if(!scorned&&ImGui::MenuItem("Open Scorned Wilderness")){
            Data.AtlasTabs.Pause();
            Data.AtlasTabs.Requested=MapAtlas::ScornedTab;
        }
        const bool available=Data.Snapshot.value("ScornedTravel",false)&&SpawnToolRequests::IsAvailable()&&!Data.SpawnPending;
        travel=ImGui::MenuItem("Travel to Rasthin's Rest...",nullptr,false,available);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AtlasContextTravel=HelpyPreviewHooks::LastRect();
#endif
        ImGui::EndPopup();
    }
    if(travel)OpenScornedEntrance();
    PlacePopup();
    DirectCoordinatesModal();
    if(partyWidth>0){ImGui::SameLine();Party(min,max,false,{partyWidth,height});}
    if(artwork.GetTexID())ImGui::TextDisabled("Map artwork © Jagex");
    if(mapCache.Data&&mapCache.Filters.ShowCached){
        if(artwork.GetTexID())inlineIfRoom(ImGui::CalcTextSize("Wiki / Wildsforge map data - CC BY-NC-SA 3.0").x);
        ImGui::TextLinkOpenURL("Wiki / Wildsforge map data - CC BY-NC-SA 3.0",MapFilters::SourceUrl);
    }
    if(partyWidth==0)Party(min,max);
    ResourceDetails();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::Map={min.x,min.y,max.x,max.y};
#endif
}
}
