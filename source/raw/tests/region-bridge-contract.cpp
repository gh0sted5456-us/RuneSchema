#include "../plugins/RegionStreamPolicy.h"
#include "Core/FogPolygonTriangulator.h"
#include "Core/MapProjection.h"
#include "Core/MapCanvas.h"
#include "MapAreas.h"
#include <nlohmann/json.hpp>

#include <cassert>
#include <algorithm>
#include <cmath>
#include <limits>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string ReadAllText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    assert(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

double TriangleAreaAbs(const RuneSchema::RegionBridge::FogMath::Triangle2D& t) {
    return 0.5 * std::abs(RuneSchema::RegionBridge::FogMath::Cross2D(t[0], t[1], t[2]));
}

} // namespace

int main(int argc, char** argv) {
    assert(argc >= 5);
    const std::filesystem::path runtimeCppPath = argv[1];
    const std::filesystem::path runtimeHeaderPath = argv[2];
    const std::filesystem::path receiptPath = argv[3];
    const std::filesystem::path pakDirPath = argv[4];

    const std::string runtimeSrc = ReadAllText(runtimeCppPath);
    const std::string runtimeHdr = ReadAllText(runtimeHeaderPath);

    // 1. Zero-EngineTick & zero-BeginPlay/EndPlay contract: lean cooked-pak region mount glue.
    assert(runtimeSrc.find("RegisterEngineTickPostCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterEngineTickPreCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterBeginPlayPostCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterEndPlayPreCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterProcessEventPreCallback") == std::string::npos);
    assert(runtimeSrc.find("TickGroundSafety") == std::string::npos);
    assert(runtimeSrc.find("TickMainlandCellEdits") == std::string::npos);
    assert(runtimeSrc.find("BP_RegionBridgeCoordinator") != std::string::npos);
    assert(runtimeSrc.find("RS_BindLevelStreaming") != std::string::npos);
    assert(runtimeHdr.find("m_inInternalDispatch") != std::string::npos);
    assert(runtimeHdr.find("m_syncTimerArmed") != std::string::npos);
    assert(runtimeSrc.find("if (m_inInternalDispatch || m_spawningInternalActor || m_inCoordinatorCallback) return;") != std::string::npos);

    // 2. Cooked-pak mount & native registration invariants:
    //    - Mounts cooked .umaps at normal background priority (0), never preempting vanilla World Partition
    //    - Adopts cooked AMapRegion actors and registers with WorldMapSubsystem
    //    - Enrolls weather + utility magic tags and ensures spatial CellBuildingManager(s) for mounted far regions
    assert(runtimeSrc.find("MountPakLevels") != std::string::npos);
    assert(runtimeSrc.contains("Discovery::Plan(occupied,declared,streamed)") &&
           runtimeSrc.contains("plan.at(item.key)") && runtimeSrc.contains("plan.at(area.Key())"));
    assert(runtimeSrc.contains("m_streamHandles[lowerPkg] = MakeWeak(handleObj)") &&
           runtimeSrc.contains("GetObjectProp(level,TEXT(\"OwningWorld\"))==world") &&
           runtimeSrc.contains("ResolveWeak(previous->second.Actor)==obj"));
    assert(runtimeSrc.contains("!idProp || idProp->GetArrayDim()!=1") &&
           runtimeSrc.contains("!GetMapRegionsSetProperty(subsystem)") &&
           !runtimeSrc.contains("RevealedMapRegionsBitmap"));
    const auto callback=runtimeSrc.find("if (fnName == levelLoadedName || fnName == levelShownName)");
    assert(callback!=runtimeSrc.npos && runtimeSrc.substr(callback,550).contains("RequestResync()"));
    assert(runtimeSrc.contains("/Game/Gameplay/Map/BP_MapRegion.BP_MapRegion_C") &&
           runtimeSrc.contains("spawnClass != mapRegionClass ? 100000.0"));
    assert(runtimeSrc.find("EnrollWeatherTags") != std::string::npos);
    assert(runtimeSrc.find("EnrollUtilityMagicTags") != std::string::npos);
    assert(runtimeSrc.find("EnsureFarBuildingCells") != std::string::npos);
    assert(runtimeSrc.find("SetBoolProp(cell, TEXT(\"bIsGlobal\"), true)") == std::string::npos);
    assert(runtimeSrc.find("SetBoolProp(cell, TEXT(\"bIsGlobal\"), false)") != std::string::npos);
    assert(runtimeSrc.find("SyncMapLayers") != std::string::npos);
    assert(runtimeSrc.find("Canvas_Backgrounds")!=std::string::npos);
    // Steam and Game Pass pass bIsCircular through AddMapIcon to InternalTickIcon.
    assert(runtimeSrc.contains("FindProp(widget->GetClassPrivate(),TEXT(\"bIsCircular\"))"));
    assert(runtimeSrc.contains("project.Coordinates(point,circular)"));
    assert(runtimeSrc.contains("shape->SetPropertyValueInContainer(m_buf.data(),circular)"));
    assert(runtimeSrc.contains("toUV(origin)") && runtimeSrc.contains("toUV(FVector(layer.Min.X") &&
           runtimeSrc.contains("toUV(FVector(layer.Max.X"));
    assert(runtimeSrc.find("SpawnActorSafe(m_host, world, mapBgClass")==std::string::npos);
    {
        using namespace RuneSchema::RegionBridge::MapCanvas;
        View world{{1000,2000},{.5,.5},{.625,.5},{.5,.75}};
        auto rect=world.Project({744,1872},{1256,2128});
        assert(rect && rect->Min.X==.25 && rect->Max.Y==.75 && rect->Degrees==0);
        View radar{{1000,2000},{.5,.5},{.5,.75},{.25,.5}};
        auto rotated=radar.Project({1000,2000},{1256,2128});
        assert(rotated && rotated->Min.X==.125 && rotated->Max.Y==.875 && rotated->Degrees==90);
        assert(!radar.Project({50000,0},{51000,1000}));
        assert(world.Project({1500,2000},{2500,3000}));
        assert(!View{}.Project({0,0},{1,1}));
        assert(rect==world.Project({744,1872},{1256,2128}));
    }
    {
        using namespace RuneSchema::RegionBridge::MapCanvas;
        // Both storefronts' WBP_DominionMinimap limits and the Glade layer in cm.
        const PanBounds mainland{{-12000,-118500},{408000,301400}};
        const PanBounds glade{{837000,-2178812.5},{1323000,-1665512.5}};
        const auto drag=[](PanBounds bounds, Point target, double width,double height){
            Point center{std::clamp(target.X,bounds.Min.X,bounds.Max.X),
                         std::clamp(target.Y,bounds.Min.Y,bounds.Max.Y)};
            return View{center,{.5,.5},{.5+View::Step/width,.5},{.5,.5+View::Step/height}};
        };
        auto bounds=mainland;
        bounds.Include({{1000,1000},{5000,5000}});
        bounds.Include({{10,20},{-1,3}});
        bounds.Include({{0,0},{std::numeric_limits<double>::infinity(),1}});
        assert(bounds==mainland);
        bounds.Include(glade);
        assert(bounds.Min.X==mainland.Min.X && bounds.Max.Y==mainland.Max.Y);
        assert(bounds.Min.Y==glade.Min.Y && bounds.Max.X==glade.Max.X);
        // Absolute pin and art corners must share the same translation and
        // scale, including non-square viewports and off-screen corners.
        const Point gate{1076200,-1815100};
        // Approximate frame-to-frame motion in a 553 px preview of the
        // Sunspire recording. The crater travelled 196 px and the pin 97.
        for(const double aspect:{1.,4./3.,16./9.,2.02,21./9.}){
            const auto position=[&](double x,bool circular){
                const double width=circular ? 400000./aspect : 400000.;
                const double dx=View::Step/width,dy=View::Step*aspect/400000.;
                const View camera{{x,gate.Y},{.5,.5},{.5+dx,.5},{.5,.5+dy}};
                const auto tile=camera.Project(glade.Min,glade.Max);
                assert(tile);
                return std::lerp(tile->Min.X,tile->Max.X,(gate.X-glade.Min.X)/(glade.Max.X-glade.Min.X));
            };
            const double delta=400000.*97./553.;
            const double full=553.*(position(gate.X,false)-position(gate.X+delta,false));
            const double round=553.*(position(gate.X,true)-position(gate.X+delta,true));
            assert(std::abs(full-97.)<1e-7 && std::abs(round-97.*aspect)<1e-7);
            if(aspect==2.02)assert(std::abs(round-196.)<0.1);
        }
        for(const double zoom:{3.,7.5,20.}){
            for(const Point center:{Point{1080000,-1800000},Point{1075000,-1814000}}){
                const auto project=[&](Point p)->Point{
                    return {.5+(p.X-center.X)*zoom/480000,.5+(p.Y-center.Y)*zoom/270000};
                };
                const auto tile=NativeRectangle(glade.Min,glade.Max,center,project(center),
                                                project(glade.Min),project(glade.Max));
                assert(tile);
                const double u=(gate.X-glade.Min.X)/(glade.Max.X-glade.Min.X);
                const double v=(gate.Y-glade.Min.Y)/(glade.Max.Y-glade.Min.Y);
                assert(std::abs(std::lerp(tile->Min.X,tile->Max.X,u)-project(gate).X)<1e-10);
                assert(std::abs(std::lerp(tile->Min.Y,tile->Max.Y,v)-project(gate).Y)<1e-10);
                assert(!NativeRectangle(glade.Min,glade.Max,center,project(center),{0,0},{1,1}));
            }
        }
        for(const Point size : {Point{1280,720},Point{1892,1065},Point{3440,1440}}){
            const auto pan=[&](PanBounds b,Point p){return drag(b,p,size.X*100,size.Y*100);};
            Point start{1080000,-1800000};
            assert(!pan(mainland,start).Project(glade.Min,glade.Max));
            auto before=pan(bounds,start).Project(glade.Min,glade.Max);
            auto after=pan(bounds,{start.X+100,start.Y-100}).Project(glade.Min,glade.Max);
            assert(before && after && after->Min.X<before->Min.X && after->Min.Y>before->Min.Y);
            assert(pan(bounds,glade.Min).Project(glade.Min,glade.Max));
            assert(pan(bounds,glade.Max).Project(glade.Min,glade.Max));
            assert(!pan(bounds,{100000,200000}).Project(glade.Min,glade.Max));
        }
        bounds.Include({{-200000,350000},{-100000,500000}});
        assert(bounds.Min.X==-200000 && bounds.Max.Y==500000 && bounds.Min.Y==glade.Min.Y);
        auto current=bounds;
        current.Restore(mainland,bounds);
        assert(current==mainland);
        current=bounds;
        current.Max.X=1500000;
        current.Restore(mainland,bounds);
        assert(current.Max.X==1500000 && current.Min.Y==mainland.Min.Y && current.Max.Y==mainland.Max.Y);
    }
    assert(runtimeSrc.find("SetPriority\")).Int32(TEXT(\"NewPriority\"), 0)") != std::string::npos);

    // Distant terrain remains discoverable before mounting. A destination source
    // or approach overrides deferral regardless of the mainland pawn's position.
    {
        using namespace RuneSchema::RegionBridge::Streaming;
        auto island=PS::MapAreas::ParseArea({
            {"Id","Island"}, {"Level","/Game/Mods/TestRegion/L_Island"},
            {"Origin",{1080000,-1800000,0}},
            {"Min",{999000,-1858000}}, {"Max",{1161000,-1772450}}
        },"TestRegion");
        const auto w=DistantWindow(island);
        assert(w && WaitForVisit(*w,true,false,16087,185300));
        assert(!WaitForVisit(*w,true,false,1076700,-1815100)); // saved island
        assert(!WaitForVisit(*w,true,false,969000,-1815100)); // 300 m apron
        assert(WaitForVisit(*w,true,false,968999,-1815100));
        assert(!WaitForVisit(*w,true,true,16087,185300)); // anchor or overlap
        assert(!WaitForVisit(*w,false,false,16087,185300)); // server
        assert(!WaitForVisit(*w,true,false,NAN,0));
        assert(w->Near(1076200,-1815100) && !w->Near(16087,185300));
        {
            // Saved position and both travel anchors are outside the declaring island.
            using namespace PS::CustomEntry;
            auto root=island;
            root.Group="Archipelago";
            root.Mainland->Layer=PS::MapAreas::MapLayer{
                "/Game/Mods/TestRegion/T_Islands.T_Islands",{837000,-2178812.5},{1323000,-1665512.5},1};
            auto north=root;
            north.Id="North";
            north.Mainland.reset();
            north.Min={929780,-2175480}; north.Max={1229345,-2033540};
            north.MinZ=-11500; north.MaxZ=46500;
            north.Polygon={{930000,-2175000},{1229000,-2175000},{1054000,-2034000}};
            auto middle=north;
            middle.Id="Middle";
            middle.Min={1111822,-2052946}; middle.Max={1200415,-1913443};
            middle.Polygon.clear();
            std::vector<PS::MapAreas::Area> rows{north,root,middle};
            {
                auto terrain=root;
                terrain.LandingLocation={{1080000,-1800000,100}};
                auto satellite=north;
                satellite.LandingLocation={{1054112,-2105494,0}};
                auto other=terrain;
                other.Owner="AnotherMod";
                other.Mainland->Level="/Game/Mods/AnotherMod/Island.Island";
                other.Mainland->Levels.push_back({"/Game/Mods/AnotherMod/Extra"});
                auto marker=satellite;
                marker.Owner="Unrelated";
                auto remote=terrain;
                remote.World="/Game/Maps/Remote";
                auto maps=std::vector{terrain,other,satellite,marker,remote,middle};
                auto plan=PlanLandings(maps,terrain.World);
                assert(plan.error.empty() && plan.sites.size()==3);
                assert(plan.sites.front().key==other.Key() && plan.sites.front().packages.size()==2);
                assert(plan.sites[1].packages==plan.sites[2].packages);
                std::reverse(maps.begin(),maps.end());
                assert(PlanLandings(maps,terrain.World).sites==plan.sites);
                auto overlap=terrain;
                overlap.Id="Overlap";
                maps.push_back(overlap);
                assert(!PlanLandings(maps,terrain.World).error.empty());
                maps.pop_back();
                maps.push_back(satellite);
                assert(!PlanLandings(maps,terrain.World).error.empty());
                maps.pop_back();
                maps.push_back(marker);
                maps.back().Mainland=terrain.Mainland;
                assert(!PlanLandings(maps,terrain.World).error.empty());
                for (size_t n:{9,12,13,65,256}) {
                    maps={terrain};
                    for (size_t i=1;i<n;++i) {
                        satellite.Id="East"+std::to_string(i);
                        maps.push_back(satellite);
                    }
                    auto expanded=PlanLandings(maps,terrain.World);
                    assert(expanded.error.empty() && expanded.sites.size()==n);
                }
            }
            const auto group=DistantWindow(root,rows);
            assert(group && !w->Near(1054112,-2105494) && !w->Near(1156503,-1984733));
            assert(!WaitForVisit(*group,true,false,1054112,-2105494));
            assert(group->Near(1156503,-1984733) && group->Near(1166388,-1971325));
            assert(WaitForVisit(*group,true,false,16087,185300));
            assert(!WaitForVisit(*group,false,false,16087,185300));
            // Joining on the mainland, then instant authority travel without a
            // client anchor or overlap. The shared terrain must already be queued.
            for (const bool solo : {false,true}) {
                const bool queuedOnJoin=!WaitForVisit(*group,solo,false,17504,183386);
                assert(queuedOnJoin==!solo);
                assert(!WaitForVisit(*group,solo,true,17504,183386));
            }
            const auto saved=[&](){return Covers(root,root.World,{1054112,-2105494},26484,rows);};
            assert(saved() && !Covers(root,root.World,{1054112,-2105494},26484));
            assert(!Covers(root,root.World,{930000,-2034000},26484,rows)); // water inside bounding box
            assert(!Covers(root,root.World,{1054112,-2105494},50000,rows));
            assert(!Covers(root,"/Game/Other",{1054112,-2105494},26484,rows));
            for(int i=0;i<6;++i){
                auto& member=rows.front();
                if(i==0)member.Owner="Other";
                if(i==1)member.World="/Game/Other";
                if(i==2)member.Group.clear();
                if(i==3)member.Mainland=root.Mainland;
                if(i==4)member.Layer=root.Mainland->Layer;
                if(i==5)member.Min.X=800000;
                assert(!saved());
                member=north;
            }
            rows.push_back(root);
            rows.back().Id="Ambiguous";
            assert(!saved());
            rows.pop_back();
            std::reverse(rows.begin(),rows.end());
            assert(saved() && DistantWindow(root,rows)==group);
        }
        auto mixed=island;
        mixed.Mainland->Levels.push_back({});
        mixed.Mainland->Levels.back().Level="/Game/Mods/TestRegion/L_Mainland";
        assert(!DistantWindow(mixed));
        auto east=island;
        east.Min={390000,150000};
        east.Max={430000,200000};
        east.Mainland->Origin={410000,180000,0};
        assert(!DistantWindow(east)); // overlaps the stock atlas
        island.Mainland.reset();
        assert(!DistantWindow(island));
        Retry retry;
        assert(retry.Next(true)==0);
        assert(retry.Next(false)==1 && retry.Next(true)==0);
        assert(retry.Next(false)==1 && retry.Next(false)==2 && retry.Next(false)==4);
        assert(retry.Next(false)==0 && retry.Next(false)==0);
        assert(retry.Next(true)==0 && retry.failures==0);
        // Timer-pool prewarm headroom policy (guards SPUD PostLoadStreamLevel TFunction UAF)
        assert(TimerPoolHeadroom >= 1024);
        assert(TimerPoolPrewarmDelaySeconds > 0.0f && TimerPoolPrewarmDelaySeconds <= 0.01f);
        assert(TimerPoolObjectCount(0, 4) == 0 && TimerPoolObjectCount(2048, 0) == 0);
        assert(TimerPoolObjectCount(1, 4) == 1 && TimerPoolObjectCount(4, 4) == 1);
        assert(TimerPoolObjectCount(5, 4) == 2 && TimerPoolObjectCount(2048, 4) == 512);
        assert(TimerPoolObjectCount(2048, 3) == 683);
    }
    assert(runtimeSrc.contains("PrewarmTimerPoolHeadroom(world)") &&
           runtimeSrc.contains("K2_ClearAndInvalidateTimerHandle") &&
           runtimeSrc.contains("m_timerPoolPrewarmedForWorld"));
    assert(!runtimeSrc.contains("m_syncRetryRemaining"));
    assert(runtimeSrc.contains("solo=standalone.RetBool();") &&
           runtimeSrc.contains("WaitForVisit(*window,solo,requested,"));
    assert(runtimeSrc.contains("sameMountWorld=ResolveWeak(m_mountedWorld)==world") &&
           runtimeSrc.contains("!sameMountWorld ||"));
    assert(runtimeSrc.contains("LevelStreaming:IsLevelVisible") &&
           runtimeSrc.contains("m_reportedVisible.clear()"));
    assert(runtimeSrc.contains("m_oneShotResyncPending.exchange(false"));
    assert(runtimeSrc.contains("RS_OnRegionEntered") && runtimeSrc.contains("WorldPartitionStreamingSourceComponent:EnableStreamingSource"));
    assert(runtimeSrc.contains("TryUsePortal") && runtimeSrc.contains("OnInteractTeleportationObject") &&
           runtimeSrc.contains("HandleLodestoneIconClicked") && runtimeSrc.contains("PrioritizePendingStreams(world)"));
    assert(runtimeSrc.contains("MountPakLevels(world, prioritized, true)") &&
           runtimeSrc.contains("settledForBackgroundWarmup"));
    assert(runtimeSrc.contains("ReceiveActorBeginOverlap") && runtimeSrc.contains("InWorld(ResolveWeak(source.anchor),world)"));
    const auto early=runtimeSrc.find("if (earlyTarget(area,candidates)");
    const auto mounting=runtimeSrc.find("MountPakLevels(world,nearby,true)",early);
    assert(early!=runtimeSrc.npos && mounting!=runtimeSrc.npos && runtimeSrc.find("if (loading)",mounting)!=runtimeSrc.npos);
    assert(runtimeSrc.contains("CollectLivePlayerPositions") && runtimeSrc.contains("m_entryProbeRevision == revision"));
    assert(runtimeSrc.contains("ResolveNativeRegionTag") && runtimeSrc.contains("ScoreWeatherEntryForType") &&
           runtimeSrc.contains("DynamicWeatherProfile") && runtimeSrc.contains("StaticRegionalWeather"));
    const auto exact = runtimeSrc.find("if (exactStatic && effectiveTag.starts_with");
    assert(exact != runtimeSrc.npos && exact < runtimeSrc.find("borrow that matching weather entry"));
    for (std::string kind:{"stat","dyn"}) {
        auto verify=runtimeSrc.find("GameplayTagContainerHasTag("+kind+", tagsProp, reg.RegionTag)");
        auto append=runtimeSrc.find("appendWeatherObject("+kind+");");
        auto detach=runtimeSrc.find("detachTagFromOthers(reg.RegionTag, "+kind+");");
        assert(verify<append && append<detach && detach!=runtimeSrc.npos);
    }
    assert(runtimeSrc.contains("StageAdmission(world,areas,complete && parsedAll)"));
    assert(!runtimeSrc.contains("DefaultRegisteredRegionTag") && !runtimeSrc.contains("Location.Region.Brynmoor.Swamp"));
    assert(!runtimeSrc.contains("p == \"snow\""));
    {
        const auto scoreFn = runtimeSrc.find("int64_t ScoreWeatherEntryForType(");
        const auto scoreEnd = runtimeSrc.find("UObject* FindMatchingWeatherEntry(", scoreFn);
        assert(scoreFn != runtimeSrc.npos && scoreEnd != runtimeSrc.npos);
        const auto scoreBody = runtimeSrc.substr(scoreFn, scoreEnd - scoreFn);
        const auto dynBranch = scoreBody.find("TEXT(\"WeatherProfile\")");
        const auto staticType = scoreBody.find("TEXT(\"WeatherType\")");
        assert(dynBranch != scoreBody.npos && staticType != scoreBody.npos && dynBranch < staticType);
        assert(scoreBody.substr(dynBranch, staticType - dynBranch).contains("return 0;"));
    }
    assert(runtimeSrc.contains("ClearWatches();") && runtimeSrc.contains("WatchApproach(world,key"));
    assert(runtimeSrc.contains("SyncMapLayers(world, areas)") && runtimeSrc.contains("MountPakLevels(world, immediate)"));

    // 3. NativePak + top-level Level/Origin shorthand contract in MapAreas.h
    {
        const nlohmann::json nativePakDoc = {
            {"Id", "ScorchedIsle"},
            {"Title", "Scorched Isle"},
            {"NativePak", true},
            {"Level", "/Game/Mods/MyRegionMod/L_ScorchedIsle"},
            {"Origin", {250000.0, -150000.0, 0.0}},
            {"Min", {200000.0, -200000.0}},
            {"Max", {300000.0, -100000.0}},
            {"RegionTag", "Location.Region.ScorchedIsle"}
        };
        const auto area = PS::MapAreas::ParseArea(nativePakDoc, "MyRegionMod");
        assert(area.NativePak);
        assert(!RuneSchema::RegionBridge::Streaming::DistantWindow(area));
        assert(!area.SpawnNativeRegion);
        assert(area.Mainland.has_value());
        assert(area.Mainland->Level == "/Game/Mods/MyRegionMod/L_ScorchedIsle");
        assert(area.Mainland->Origin[0] == 250000.0 && area.Mainland->Origin[1] == -150000.0);
        assert(area.RegionBridge.WeatherEnabled);
        assert(area.RegionBridge.UtilityMagicEnabled);
        assert(!area.RegionBridge.NavMeshEnabled);
        assert(!area.RegionBridge.GroundSafetyEnabled);
        const auto rt = PS::MapAreas::ToJson(area);
        assert(rt.value("NativePak", false) == true);
        assert(rt.value("SpawnNativeRegion", true) == false);
    }

    // 4. Cooked pak & CONTENT-RECEIPT.json verification
    const auto receipt = nlohmann::json::parse(ReadAllText(receiptPath));
    assert(receipt.at("Plugin").get<std::string>() == "RuneSchema.RegionBridge");
    const auto pkgs = receipt.at("Packages").get<std::vector<std::string>>();
    bool hasVol = false, hasCoord = false;
    for (const auto& pkg : pkgs) {
        if (pkg == "/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume") hasVol = true;
        if (pkg == "/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator") hasCoord = true;
    }
    assert(hasVol && hasCoord);
    const auto signals = receipt.at("Callbacks").get<std::vector<std::string>>();
    assert(std::find(signals.begin(),signals.end(),"RS_RequestLocalReadiness")!=signals.end());
    const auto cooked = ReadAllText(pakDirPath / "RuneSchemaRegionBridge_P.ucas");
    assert(cooked.find("RS_RequestLocalReadiness") != std::string::npos);
    assert(cooked.find("K2_SetTimer") != std::string::npos);

    for (const auto& container : receipt.at("Containers")) {
        const auto file = pakDirPath / container.at("Name").get<std::string>();
        assert(std::filesystem::exists(file));
        assert(std::filesystem::file_size(file) == container.at("Bytes").get<std::uintmax_t>());
    }

    // 5. FogMath triangulation & UV alignment verification (convex + concave L-shape + collinear/duplicate cleanup)
    using namespace RuneSchema::RegionBridge::FogMath;

    // Convex rectangle [100..500] x [200..400] -> area = 400 * 200 = 80,000
    const std::vector<Point2D> rect = {
        {100.0, 200.0}, {300.0, 200.0}, {500.0, 200.0}, // collinear midpoint
        {500.0, 400.0}, {100.0, 400.0}, {100.0, 200.0}  // duplicate closing vertex
    };
    const auto rectTris = TriangulatePolygon2D(rect);
    assert(rectTris.size() == 2);
    double rectArea = 0.0;
    for (const auto& t : rectTris) rectArea += TriangleAreaAbs(t);
    assert(std::abs(rectArea - 80000.0) < 1e-3);

    // Concave L-shape (clockwise winding):
    // (0,0) -> (0,100) -> (100,100) -> (100,60) -> (40,60) -> (40,0)
    // Area = 40*100 + 60*40 = 4000 + 2400 = 6400
    const std::vector<Point2D> concaveL = {
        {0.0, 0.0}, {0.0, 100.0}, {100.0, 100.0},
        {100.0, 60.0}, {40.0, 60.0}, {40.0, 0.0}
    };
    const auto lTris = TriangulatePolygon2D(concaveL);
    assert(lTris.size() == 4);
    double lArea = 0.0;
    for (const auto& t : lTris) {
        lArea += TriangleAreaAbs(t);
        // Centroid of every ear must NOT lie in the cutout notch (x > 45 && y < 55)
        const double cx = (t[0].first + t[1].first + t[2].first) / 3.0;
        const double cy = (t[0].second + t[1].second + t[2].second) / 3.0;
        assert(!(cx > 45.0 && cy < 55.0));
    }
    assert(std::abs(lArea - 6400.0) < 1e-3);

    // WorldToBoundsUV must match PS::MapProjection::Projection::ToUV for standard Ashenfall axes Right=(1,0), Up=(0,-1)
    const PS::MapProjection::Projection proj{
        {198000.0, 91450.0}, {1.0, 0.0}, {0.0, -1.0}, 210000.0, 210000.0, -90000.0, 90000.0
    };
    assert(proj.Valid());
    const auto pUv = proj.ToUV({18672.0, 224160.0});
    const auto fUv = WorldToBoundsUV(18672.0, 224160.0, -12000.0, -118550.0, 408000.0, 301450.0);
    assert(std::abs(pUv.X - fUv.first) < 1e-9);
    assert(std::abs(pUv.Y - fUv.second) < 1e-9);

    return 0;
}
