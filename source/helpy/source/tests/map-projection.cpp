#include "Core/MapProjection.h"
#include "Core/MapAtlas.h"
#include "CookedWorldConfig.h"
#include "Core/MapSpawnRequest.h"
#include "Core/BuildingMenu.h"
#include "Core/MapParty.h"
#include <cassert>

static void CheckAtlas() {
    using namespace PS::MapAtlas;
    const auto mainland = Mainland.Project(-90000, 90000);
    assert(MatchesMainland(mainland));
    auto rotated = mainland;
    rotated.Right = {0, 1};
    rotated.Up = {1, 0};
    assert(rotated.Valid() && !MatchesMainland(rotated));
    const auto overview = Frame(OverviewTab).Project(-90000, 90000);
    assert(MatchesMainland(overview));
    assert(!overview.Contains(ScornedPortal));
    const auto scorned = Scorned.Project(-90000, 90000);
    const auto closeEnough = [](Point a, Point b) { return std::abs(a.X-b.X) < .00001 && std::abs(a.Y-b.Y) < .00001; };
    assert(closeEnough(mainland.ToUV(MainlandPortal), {0.25631999855476, 0.42419898608810}));
    assert(closeEnough(scorned.ToUV(ScornedPortal), {0.7620233596, 0.8557505899}));
    for (const auto& [projection, world] : std::array{
            std::pair{mainland, MainlandPortal}, std::pair{scorned, ScornedPortal},
            std::pair{overview, MainlandPortal}}) {
        const auto uv = projection.ToUV(world);
        assert(closeEnough(projection.ToWorld(uv), world));
        PS::MapProjection::Viewport view{1040, 420, projection.HalfWidth/projection.HalfHeight};
        view.Zoom = view.FitZoom();
        view.Clamp();
        const auto pixel = view.ToPixel(uv);
        assert(closeEnough(projection.ToWorld(view.ToUV(pixel)), world));
        view.ZoomAt(2, pixel);
        view.Pan({-23, 18});
        assert(closeEnough(projection.ToWorld(view.ToUV(view.ToPixel(uv))), world));
    }
    assert(RegionAt(ScornedPortal) == ScornedTab);
    assert(RegionNameAt(ScornedPortal) == "Rasthin's Rest");
    assert(RegionNameAt({-797000, 688000}) == "Scorned Wilderness");
    assert(RegionNameAt({-848000, 610000}).empty());
    assert(RegionAt({-797000, 688000}) == ScornedTab);
    assert(RegionAt({-848000, 610000}) == OverviewTab); // Art padding is outside the native polygons.
    assert(CoordinateTab({-848000, 610000}) == ScornedTab);
    assert(ContainsSurface({-848000, 610000}));
    const auto edge=Point{-848000,610000};
    assert(closeEnough(edge,scorned.ToWorld(scorned.ToUV(edge))));
    assert(RegionAt(MainlandPortal) >= FirstRegionTab);
    assert(ScornedDisplayOnly({-1500,-21950}));
    assert(!ScornedDisplayOnly(MainlandPortal));
    assert(!ScornedDisplayOnly(ScornedPortal));
    for (size_t tab = 0; tab < TabCount; ++tab) {
        const auto frame = Frame(tab);
        const auto projection = frame.Project(-90000, 90000);
        assert(projection.Valid());
        const auto w = frame.Max.X - frame.Min.X, h = frame.Max.Y - frame.Min.Y;
        if (tab >= FirstRegionTab) {
            for (const auto point : SurfaceAreas[tab - FirstRegionTab].Shape) {
                assert(frame.Contains(point));
                assert(closeEnough(projection.ToUV(point), {(point.X-frame.Min.X)/w, (point.Y-frame.Min.Y)/h}));
            }
        }
        for (const auto size : std::array{Point{1040, 420}, Point{360, 540}}) {
            PS::MapProjection::Viewport fit{size.X, size.Y, w/h};
            fit.Zoom = fit.FitZoom();
            fit.Clamp();
            assert(!fit.WorldAt(projection, {-1, size.Y/2}));
            assert(!fit.WorldAt(projection, {size.X+1, size.Y/2}));
            if (std::abs(size.X/size.Y-w/h)>.01) assert(!fit.WorldAt(projection, {0,0}));
            const Point world{frame.Min.X+.56*w, frame.Min.Y+.43*h}, uv{.56,.43};
            const auto before = fit.WorldAt(projection, fit.ToPixel(uv));
            assert(before && closeEnough(*before, world));
            fit.ZoomAt(fit.FitZoom()*2, fit.ToPixel(uv));
            fit.Pan({13,-18});
            const auto after = fit.WorldAt(projection, fit.ToPixel(uv));
            assert(after && closeEnough(*after, world));
        }
    }
    PS::MapProjection::Viewport view{1000, 500, overview.HalfWidth/overview.HalfHeight};
    view.Zoom = view.FitZoom();
    view.Clamp();
    RasterClip clip;
    assert(ClipRaster(overview, view, Mainland, clip));
    assert(closeEnough(clip.RasterMin, {0, 0}) && closeEnough(clip.RasterMax, {1, 1}));
    assert(closeEnough(clip.ScreenMin, view.ToPixel(overview.ToUV(Mainland.Min))));
    assert(closeEnough(clip.ScreenMax, view.ToPixel(overview.ToUV(Mainland.Max))));
    assert(!ClipRaster(overview, view, Scorned, clip));
    assert(ClipRaster(scorned, view, Scorned, clip));
    assert(clip.ScreenMin.X >= -.00001 && clip.ScreenMin.Y >= -.00001);
    assert(clip.ScreenMax.X <= view.Width + .00001 && clip.ScreenMax.Y <= view.Height + .00001);

    TabState tabs;
    tabs.Following = true;
    assert(tabs.Requested == OverviewTab);
    tabs.Requested=ScornedTab;tabs.Show(ScornedTab);
    assert(tabs.Following && tabs.Active == ScornedTab);
    tabs.Show(OverviewTab);
    assert(!tabs.Following && tabs.Active == OverviewTab && tabs.Requested == OverviewTab);
}


static void CheckLiveRegions() {
    using namespace PS::MapAtlas;
    using Json = nlohmann::json;
    TabState tabs;
    const auto region = [](const char* key, const char* name, double x) {
        return Json{{"Path",key},{"Name",name},{"Polygon",{{x,100.0},{x+200.0,100.0},{x+200.0,300.0},{x,300.0}}}};
    };
    Registered = {PS::MapAreas::ParseArea(Json{{"Id","gate"},{"Title","Gate realm"},
        {"Min",{1000,1000}},{"Max",{2000,2000}}},"AstralGate")};
    tabs.Active = tabs.Requested = FirstModTab;
    auto live = Json::array({region("/Game/World/B", "New game region", 500000.0),
                            region("/Game/World/A", "Renamed game region", 100.0)});
    assert(SyncLiveRegions(live,tabs));
    assert(SurfaceAreas.size()==2 && FirstModTab==4);
    assert(IsModTab(tabs.Active) && ModArea(tabs.Active).Owner=="AstralGate");
    assert(Title(FirstRegionTab)=="Renamed game region");
    assert(RegionNameAt({500100,200})=="New game region");
    assert(!Frame(OverviewTab).Contains({500100,200}));
    assert(Frame(FirstRegionTab+1).Contains({500100,200}));
    tabs.Active=tabs.Requested=FirstRegionTab+1;
    live.push_back(region("/Game/World/0","Another new region",700000));
    assert(SyncLiveRegions(live,tabs));
    assert(Title(tabs.Active)=="New game region");
    assert(!SyncLiveRegions(live,tabs));
    const auto keptTab=tabs.Active;
    tabs.Following=true;tabs.Active=tabs.Requested=OverviewTab;
    assert(tabs.Requested==OverviewTab);
    tabs.Following=false;tabs.Active=tabs.Requested=keptTab;
    assert(!SyncLiveRegions(Json::array(),tabs));
    assert(Title(tabs.Active)=="New game region");
    auto partial=Json::array({live.back()});
    assert(!SyncLiveRegions(partial,tabs));
    assert(Title(tabs.Active)=="New game region"&&!Frame(OverviewTab).Contains({500100,200}));
    auto reordered=live;std::reverse(reordered.begin(),reordered.end());
    assert(!SyncLiveRegions(reordered,tabs));

    auto bad=live;bad[0]["Polygon"][0][0]="bad";bad[1]["Path"]=42;bad[2]["Polygon"]=Json::array();
    assert(!SyncLiveRegions(bad,tabs) && Title(tabs.Active)=="New game region");
    bad=Json::array({region("duplicate","One",100),region("duplicate","Two",300)});
    assert(SyncLiveRegions(bad,tabs,true) && SurfaceAreas.size()==1);
    assert(SyncLiveRegions(Json::array(),tabs,true));
    assert(LiveAreas.empty() && SurfaceAreas.size()==SurveyedSurfaceAreas.size());
    Registered.clear();
}

static void CheckCookedIslands() {
    using namespace PS::MapAtlas;
    using Json=nlohmann::json;
    const std::string texture="/Game/Mods/Isles/RuneSchema/Cook/T_RegionMap.T_RegionMap";
    const Json parent={{"Group","Chain"},{"Title","Western isle"},
        {"Min",{600000,400000}},{"Max",{650000,450000}},
        {"$MainlandAttachment",{{"Level","/Game/Mods/Isles/World/L_Isles"},
            {"Origin",{700000,450000,0}},
            {"Layer",{{"Texture",texture},{"Min",{600000,400000}},{"Max",{800000,500000}},{"Order",1}}}}}};
    const Json member={{"Group","Chain"},{"Title","Eastern isle"},
        {"Min",{750000,450000}},{"Max",{800000,500000}},
        {"LandingLocation",{775000,475000,200}}};
    const auto data=PS::CookedWorldConfig::ParseRows({
        {"Region_East","RuneSchema.Config.Region.East",member.dump()},
        {"Region_West","RuneSchema.Config.Region.West",parent.dump()}},"Isles");
    assert(data.Warnings.empty() && data.RegionCount==2);
    const auto doc=PS::RegionDefinitions::ParseDocument(data.RegionsDocument,"Isles");
    const auto layers=PS::MapAreas::CollectMapLayers(doc.Areas,PS::MapAreas::DefaultWorld);
    assert(layers.size()==1 && layers[0].Layer.Texture==texture);
    Registered.clear();
    for (const auto& area:doc.Areas)
        Registered.push_back(PS::MapAreas::AreaFrom(PS::MapAreas::ToJson(area)));
    const auto tab=ModTabAt({775000,475000});
    assert(IsModTab(tab) && ModArea(tab).Id=="East" && ModArea(tab).LandingLocation);
    const auto art=ArtworkFor(ModArea(tab));
    assert(art.Id=="West" && art.Image.empty() && art.ActiveLayer() && art.ActiveLayer()->Texture==texture);
    const auto uv=ImageBounds(art).Project(-1000,1000).ToUV({775000,475000});
    assert(uv.X==.875 && uv.Y==.75);
    assert(RequestedLayer(tab)==art.Key() && ModArea(tab).Id=="East");
    assert(RequestedLayer(OverviewTab).empty());
    const auto whole=Frame(OverviewTab);
    assert(whole.Contains(Mainland.Min) && whole.Contains({800000,500000}));
    assert(RegionAt({775000,475000})==tab && !ContainsSurface({560000,400000}));
    auto other=Registered.front();
    other.World="/Game/OtherMaps/L_Pocket";
    other.Min={2200000,2200000};other.Max={2300000,2300000};
    other.Polygon.clear();Registered.push_back(other);
    assert(!Frame(OverviewTab).Contains(other.Max) && RegionAt(other.Max)==OverviewTab);
    Registered.pop_back();
    const Json live={{"MapLayers",Json::array({nullptr,{{"Texture",texture},{"File",nullptr}},
        {{"Texture",texture+"Old"},{"File","old.rsicon"}},{{"Texture",texture},{"File","actual.rsicon"}}})}};
    assert(LayerFile(art,live)=="actual.rsicon");
    assert(LayerFile(art,Json::object()).empty());
    assert(PS::CookedMapImage::Filename(texture)!=PS::CookedMapImage::Filename(texture+"Old"));
    assert(PS::CookedMapImage::WorkingSet>=2ull*(16ull+2048ull*2048ull*4ull));
    Registered.clear();
}

static void CheckSharedArtwork() {
    using namespace PS::MapAtlas;
    PS::MapAreas::Area root,member;
    root.Owner=member.Owner="Isles"; root.Group=member.Group="Chain";
    root.Id="Overview";root.Min={-5000,-5000};root.Max={-1000,-1000};
    root.Image="Isles/map/chain.png";
    root.Layer=PS::MapAreas::MapLayer{"texture",{-10000,-10000},{10000,10000},1};
    member.Id="East";member.Title="Eastern Isle";
    member.Min={1000,2000};member.Max={5000,6000};
    member.Polygon={{1000,2000},{5000,2000},{5000,6000}};
    member.LandingLocation=std::array<double,3>{4000,3000,-10};
    Registered={root,member};
    const auto tab=FirstModTab+1;
    const auto& art=ArtworkFor(ModArea(tab));
    assert(art.Key()==root.Key() && art.Image==root.Image);
    {
        const auto world=Frame(OverviewTab).Project(-90000,90000);
        PS::MapProjection::Viewport fit{960,400,world.HalfWidth/world.HalfHeight};
        fit.FreePan=true;fit.Zoom=fit.FitZoom();fit.Clamp();
        fit.Pan({25,-12});assert(fit.Center.X<.5 && fit.Center.Y>.5);
        const auto expected=Mainland.Project(-100,100).Center;
        const auto pixel=fit.ToPixel(world.ToUV(expected));
        fit.ZoomAt(fit.Zoom*1.5,pixel);
        const auto result=fit.WorldAt(world,pixel);
        assert(result && std::abs(result->X-expected.X)<1e-6 && std::abs(result->Y-expected.Y)<1e-6);
    }
    assert(ModTabAt({4000,3000})==tab && ModTabAt({1200,5000})==OverviewTab);
    assert(ModTabAt({4000,3000},tab,"/Game/Other")==OverviewTab);
    assert(RegisteredMirror({member.Title,member.Polygon,0}));
    assert(!RegisteredMirror({"Official",member.Polygon,0}));
    assert(!RegisteredMirror({member.Title,ScornedHub,0}));
    auto p=Frame(tab).Project(-100,100);
    assert(p.HalfWidth==2000 && p.HalfHeight==2000);
    PS::MapProjection::Viewport view{720,720,1};
    RasterClip clip;
    assert(ClipRaster(p,view,ImageBounds(art),clip));
    assert(std::abs(clip.RasterMin.X-.55)<1e-9 && std::abs(clip.RasterMax.Y-.8)<1e-9);
    const Point target{4000,3000};
    view.ZoomAt(3,view.ToPixel(p.ToUV(target)));view.Pan({18,25});
    const auto clicked=view.WorldAt(p,view.ToPixel(p.ToUV(target)));
    assert(clicked);
    const auto req=PS::MapSpawnRequest::Target(p,*clicked,"MapTeleport","player",5);
    assert(std::abs(req["TargetLocation"]["X"].get<double>()-4000)<1e-6 &&
           std::abs(req["TargetLocation"]["Y"].get<double>()-3000)<1e-6);
    std::reverse(Registered.begin(),Registered.end());
    assert(RestoreModTab(tab,member.Key())==FirstModTab);
    assert(RestoreModTab(tab,"Gone/Removed")==OverviewTab);
    Registered.push_back(root);
    Registered.back().Id="Second";
    assert(ArtworkFor(Registered.front()).Id==member.Id); // ambiguous
    Registered.back().World="/Game/Other";
    assert(ArtworkFor(Registered.front()).Id==root.Id);
    Registered[1].Owner="Other";
    assert(ArtworkFor(Registered.front()).Id==member.Id);
    Registered[1]=root;Registered[1].Group="Other group";
    assert(ArtworkFor(Registered.front()).Id==member.Id);
    Registered[1]=root;Registered[1].Layer->Max.X=4000;
    assert(ArtworkFor(Registered.front()).Id==member.Id);
    Registered[1]=root;
    std::vector<Point> sampled;
    auto& polygon=Registered.front().Polygon;
    polygon.clear();
    for(int i=0;i<201;++i){
        polygon.push_back({1000.0+i*10,i==1?5999.0:2500.0+(i%7)*10});
        if(i%3==0)sampled.push_back(polygon.back());
    }
    assert(RegisteredMirror({member.Title,sampled,0}));
    sampled[5].Y+=100;
    assert(!RegisteredMirror({member.Title,sampled,0}));
    Registered[0].Image="Isles/map/east.png";
    assert(ArtworkFor(Registered.front()).Id==member.Id);
    Registered.clear();
}

int main(){
    CheckCookedIslands();
    CheckSharedArtwork();
    CheckLiveRegions();
    CheckAtlas();
    using Json=nlohmann::json;
    Json party={{"World","/World"},{"CanBuildAndTeleport",true},{"PartyTravelVersion",2},{"Players",Json::array({
        {{"Path","host"},{"Name","Same name"},{"Guid","host-guid"},{"IsLocal",true}},
        {{"Path","guest"},{"Name","Same name"},{"Guid","guest-guid"},{"IsLocal",false}}})}};
    const auto to=PS::MapParty::Travel(party,"guest",false,42,123);
    assert(to["Action"]=="MapTeleport"&&to["Player"]=="host"&&to["TargetPlayer"]=="guest"&&to["Generation"]==42&&!to.contains("TargetLocation"));
    const auto recall=PS::MapParty::Travel(party,"guest",true,42,124);
    assert(recall["Player"]=="guest"&&recall["TargetPlayer"]=="host"&&recall["PlayerGuid"]=="guest-guid"&&recall["TargetPlayerGuid"]=="host-guid");
    party["Players"].push_back({{"Path","other"},{"Name","Other guest"},{"Guid","other-guid"}});
    const auto between=PS::MapParty::Between(party,"guest","other",42,125);
    assert(between["Player"]=="guest"&&between["TargetPlayer"]=="other");party["Players"].erase(party["Players"].end()-1);
    const auto denied=[&](const Json& snapshot,const char* path){bool blocked=false;try{PS::MapParty::Travel(snapshot,path,false,42,125);}catch(...){blocked=true;}assert(blocked);};
    denied(party,"host");denied(party,"disconnected");
    auto invalid=party;invalid["CanBuildAndTeleport"]=false;denied(invalid,"guest");
    invalid=party;invalid.erase("PartyTravelVersion");denied(invalid,"guest");
    invalid=party;invalid["Players"][0]["IsLocal"]=false;denied(invalid,"guest");
    invalid=party;invalid["Players"][1]["IsLocal"]=true;denied(invalid,"guest");
    invalid=party;invalid["Players"][1]["Guid"]="";denied(invalid,"guest");
    invalid=party;invalid["Players"].push_back(invalid["Players"][1]);denied(invalid,"guest");
    invalid=party;invalid["World"]="";denied(invalid,"guest");
    const nlohmann::json chest={{"Name","Iron Chest"},{"CategoryId",2},{"Category","Furniture"},{"Group","Storage"},{"Path","/Game/IronChest.IronChest"}};
    assert(PS::BuildingMenu::Matches(chest,"iron")&&PS::BuildingMenu::Matches(chest,"STORAGE",2)&&!PS::BuildingMenu::Matches(chest,"iron",1)&&!PS::BuildingMenu::Matches(chest,"roof"));
    assert(PS::BuildingMenu::BlockedReason(true,true,true,true,true,false,false).empty());
    assert(PS::BuildingMenu::BlockedReason(true,false,true,true,true,false,false).find("Nothing has been placed")!=std::string::npos);
    assert(!PS::BuildingMenu::BlockedReason(false,true,true,true,true,false,false).empty());
    assert(!PS::BuildingMenu::BlockedReason(true,true,true,true,true,true,false).empty());
    using namespace PS::MapProjection;
    Projection p{{198000,91450},{0,1},{1,0},210000,210000,-90000,90000};assert(p.Valid());
    const auto toPoint=PS::MapParty::ToPoint(party,"guest",p,p.Center,42,126);
    assert(toPoint["PartyPoint"]==true&&toPoint["Player"]=="guest"&&toPoint["TargetLocation"]["X"]==198000&&!toPoint.contains("TargetPlayer"));
    bool badDestination=false;try{PS::MapParty::ToPoint(party,"guest",p,{1e9,0},42,127);}catch(...){badDestination=true;}assert(badDestination);
    for(Point uv:std::array{Point{0,0},Point{1,0},Point{0,1},Point{1,1},Point{0.5,0.5},Point{0.29,0.72}}){const auto world=p.ToWorld(uv),back=p.ToUV(world);assert(std::abs(back.X-uv.X)<1e-9&&std::abs(back.Y-uv.Y)<1e-9&&p.Contains(world));}
    assert(!p.Contains({1e9,0}));assert(Projection::From(p.ToJson()).Valid());assert(!Projection::From({{"Center",nullptr}}).Valid());
    auto definition=nlohmann::json{{"Key","tree"},{"Class","/Game/Trees/Oak.Oak_C"},{"Type","Resource"}};
    const auto request=PS::MapSpawnRequest::Build(p,p.Center,definition,"player",true,1,500,123);
    assert(request["Permanent"]==true&&request["Resource"]==true&&request["TargetLocation"]["X"]==198000&&request["TargetLocation"]["Y"]==91450&&request["PlacementRadius"]==0);
    bool rejected=false;try{PS::MapSpawnRequest::Build(p,{1e9,0},definition,"player",false,1,0,124);}catch(...){rejected=true;}assert(rejected);
    const auto temporary=PS::MapSpawnRequest::Build(p,p.Center,definition,"player",false,4,250,124);assert(temporary["Permanent"]==false&&temporary["Resource"]==true&&temporary["Count"]==4&&temporary["PlacementRadius"]==250);
    // The World tab never summons NPCs or AI.
    definition["Type"]="AI";rejected=false;try{PS::MapSpawnRequest::Build(p,p.Center,definition,"player",false,1,0,124);}catch(...){rejected=true;}assert(rejected);
    const auto building=PS::MapSpawnRequest::Building(p,p.Center,{{"Path","/Game/Building/TeleportStone.TeleportStone"}},"named-player",true,90,125);
    assert(building["Action"]=="SpawnBuilding"&&building["Player"]=="named-player"&&building["Permanent"]==true&&building["Count"]==1&&building["Yaw"]==90);
    auto prefab=nlohmann::json{{"schema","rsdwtools.buildings.v1"},{"pieces",nlohmann::json::array({{{"piece_id",1},{"piece_data_name","/Game/Buildings/Wall.Wall"},{"x",10},{"y",20},{"z",30}}})}};
    const auto import=PS::MapSpawnRequest::Prefab(p,p.Center,prefab,"named-player",90,42,128);
    assert(import["Action"]=="ImportBuildings"&&import["Document"]==prefab&&import["Generation"]==42&&import["Yaw"]==90&&import["_RequestId"]==128);
    for(const auto bad:nlohmann::json::array({nullptr,nlohmann::json::object(),{{"schema","other"},{"pieces",prefab["pieces"]}},{{"schema","rsdwtools.buildings.v1"},{"pieces",nlohmann::json::array()}}})){
        rejected=false;try{PS::MapSpawnRequest::Prefab(p,p.Center,bad,"named-player",0,42,129);}catch(...){rejected=true;}assert(rejected);
    }
    rejected=false;try{PS::MapSpawnRequest::Prefab(p,{1e9,0},prefab,"named-player",0,42,129);}catch(...){rejected=true;}assert(rejected);
    const auto teleport=PS::MapSpawnRequest::Target(p,p.ToWorld({.25,.75}),"MapTeleport","named-player",126);assert(teleport["Action"]=="MapTeleport"&&teleport["Player"]=="named-player");
    rejected=false;try{PS::MapSpawnRequest::Target(p,p.Center,"MapTeleport","",127);}catch(...){rejected=true;}assert(rejected);
    for(const auto dimensions:std::array{Point{1600,600},Point{760,900},Point{3440,900},Point{800,800}}){
        Viewport view{dimensions.X,dimensions.Y,1,1,{0.5,0.5}};view.Clamp();
        for(const auto uv:std::array{Point{0.5,0.5},Point{0.45,0.52},Point{0.55,0.48}}){const auto pixel=view.ToPixel(uv),back=view.ToUV(pixel);
            assert(std::abs(back.X-uv.X)<1e-9&&std::abs(back.Y-uv.Y)<1e-9);}
        for(const auto zoom:std::array{view.FitZoom(),1.0,3.0})for(const auto delta:std::array{Point{12,0},Point{-12,0},Point{0,12},Point{0,-12},Point{12,-12}}){
            auto controller=view;controller.Zoom=zoom;controller.ControllerPan=true;controller.Clamp();const auto before=controller.Center;controller.Pan(delta);const auto after=controller.Center;
            assert(delta.X==0?after.X==before.X:(after.X-before.X)*delta.X<0);
            assert(delta.Y==0?after.Y==before.Y:(after.Y-before.Y)*delta.Y<0);
            controller.Clamp();assert(controller.Center.X==after.X&&controller.Center.Y==after.Y);
            controller.Pan({1e9,-1e9});assert(controller.Center.X==0&&controller.Center.Y==1);
        }
        const auto span=view.Span();assert(std::abs(dimensions.X/span.X-dimensions.Y/span.Y)<1e-6); // No texture stretching.
        const Point mouse{dimensions.X*.55,dimensions.Y*.45};const auto anchor=view.ToUV(mouse);
        view.ZoomAt(8,mouse);const auto anchored=view.ToUV(mouse);
        assert(std::abs(anchor.X-anchored.X)<1e-9&&std::abs(anchor.Y-anchored.Y)<1e-9);
        view.ZoomAt(1000,mouse);assert(view.Zoom==32);view.Pan({1e9,-1e9});
        assert(Viewport::InMap(view.ToUV({0,0}))&&Viewport::InMap(view.ToUV(dimensions)));
        view.Zoom=view.FitZoom();view.Clamp();const auto corner=view.ToPixel({0,0}),opposite=view.ToPixel({1,1});
        assert(corner.X>=-1e-6&&corner.Y>=-1e-6&&opposite.X<=dimensions.X+1e-6&&opposite.Y<=dimensions.Y+1e-6);
    }
}
