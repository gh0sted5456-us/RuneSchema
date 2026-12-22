#include "Core/CustomZoneEntry.h"
#include "Loader/RegionSpawns.h"
#include "Loader/AISpawnClass.h"
#include "RegionDefinitions.h"
#include "Core/GroundingRetry.h"
#include "Runtime/NetworkRole.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

using DragonWilds::RegionSpawns::Visits;
using namespace PS::Network;
using nlohmann::json;
static void Check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

static void ClassReferences() {
    using DragonWilds::Spawns::AssignAIClass;
    const std::string path="/Game/Gameplay/AI/Deer/BP_AI_Deer_Character.BP_AI_Deer_Character_C";
    const json initial={{"PowerLevel",1},{"Variants",json::array({{{"AIClass","variant"}}})}};
    for(bool legacy:{false,true}){
        auto current=initial;
        AssignAIClass(current,path,true,legacy);
        Check(current.at("AIClassPtr")==path&&!current.contains("AIClass"),"prefer the reflected soft reference");
        current.erase("AIClassPtr");
        Check(current==initial,"variants or unrelated properties changed");
    }
    auto old=initial;
    AssignAIClass(old,path,false,true);
    Check(old.at("AIClass")==path&&!old.contains("AIClassPtr"),"legacy point class");
    auto unsupported=initial;
    bool rejected=false;
    try{AssignAIClass(unsupported,path,false,false);}catch(const std::runtime_error&){rejected=true;}
    Check(rejected&&unsupported==initial,"unsupported point must fail without partial property writes");
}

static void Replay(const char* region, const char* spawns) {
    std::ifstream definitions(region);
    const auto doc=PS::RegionDefinitions::ParseDocument(
        json::parse(definitions,nullptr,true,true),"AstralWorldWitheringGladeIsland");
    Visits v;
    for (const auto& area:doc.Areas) v.Add(area,PS::MapAreas::DefaultWorld);
    const auto landing=doc.Areas.at(0).LandingLocation.value();
    Check(PS::CustomEntry::Covers(doc.Areas.at(0),PS::MapAreas::DefaultWorld,
        {landing[0],landing[1]},landing[2]),"saved landing must match the streamed island");
    std::cout<<"Streamed terrain matched the registered island landing\n";
    if (!spawns) return;
    std::ifstream entries(spawns);
    const auto points=json::parse(entries,nullptr,true,true);
    for(const auto& point:points){
        if(point.at("Type")!="AISpawnPoint")continue;
        json props=json::object();
        DragonWilds::Spawns::AssignAIClass(props,point.at("AIClass").get<std::string>(),true,false);
        Check(props.at("AIClassPtr")==point.at("AIClass")&&!props.contains("AIClass"),"authored creature changed");
    }
    auto count=[&](bool placed) {
        size_t eligible=0;
        for (const auto& point:points) {
            if (point.at("Type")!="AISpawnPoint") continue;
            const auto& loc=point.at("Location");
            auto mask=v.Mask({loc.at(0).get<double>(),loc.at(1).get<double>()},
                             point.at("GroundReferenceZ").get<double>());
            if (v.Eligible(mask,true,false,placed,false)) ++eligible;
        }
        return eligible;
    };
    Check(count(false)==0,"empty island");
    v.Visit({landing[0],landing[1]},landing[2]);
    Check(!points.empty() && count(false)==points.size(),"some island encounters never activated");
    Check(count(true)==0,"duplicate encounter on return");
    std::cout<<"Visit replay passed for "<<points.size()<<" authored points\n";
}

int main(int argc,char** argv) {
    ClassReferences();
    const auto world=PS::MapAreas::DefaultWorld;
    PS::MapAreas::Area island;
    island.Min={1000000,-1900000}; island.Max={1200000,-1700000};
    island.MinZ=-10000; island.MaxZ=9000;
    island.Polygon={{1000000,-1900000},{1200000,-1900000},{1000000,-1700000}};
    using PS::CustomEntry::Covers;
    {
        using PS::Grounding::CellCatchupDue;
        double delay=0;
        Check(!CellCatchupDue(delay,NAN) && !CellCatchupDue(delay,0),"ignore invalid frame times");
        int idle=0;
        for(int i=0;i<1280;++i)idle+=CellCatchupDue(delay,1.0/128);
        Check(idle==20,"idle fallback scans twice per second at 128 FPS");
        delay=0;
        Check(CellCatchupDue(delay,0.001),"incomplete scan resumes next frame");
        delay=2;
        for(int i=0;i<255;++i)Check(!CellCatchupDue(delay,1.0/128),"completed pass cooldown");
        Check(CellCatchupDue(delay,1.0/128),"completed pass retries after two seconds");
    }
    {
        PS::CustomEntry::Coverage coverage;
        int calls=0;
        auto query=[&](int rev, double x,double y,double z){
            return coverage.Contains(rev,x,y,z,[&]{++calls;return x==1096294 && rev==1;});
        };
        for(int frame=0;frame<1200;++frame)
            Check(!query(1,0,0,0),"mainland stays outside");
        Check(calls==1,"ten seconds at 120 FPS should scan one stationary position once");
        Check(query(1,1096294,-1967536,-6174) && calls==2,"first Wispfen placement frame");
        for(int sample=0;sample<80;++sample)
            Check(query(1,1096294,-1967536,-6174),"stable location during entry");
        Check(calls==2,"do not re-scan stationary hold");
        Check(query(1,1096294,-1967536,-6175) && calls==3,"height change");
        Check(query(1,1096294,-1967535,-6175) && calls==4,"north/south change");
        Check(!query(2,1096294,-1967535,-6175) && calls==5,"registry changed while stationary");
        Check(!query(2,1096293,-1967535,-6175) && calls==6,"east/west change");
    }
    {
        using namespace PS::CustomEntry;
        // Laptop Sunspire XY. Distances here are synthetic native floor results.
        const auto probe=[](double distance,bool blocking=true,bool walkable=true,bool overlap=false){
            return WalkingFloor(926681,-1920539,-2471,distance,0.92,blocking,walkable,overlap);
        };
        Check(!probe(10,false) && !probe(10,true,false) && !probe(10,true,true,true),"reject unsafe walking floors");
        Check(!probe(-1) && !probe(NAN) && !probe(51),"reject bad distances and a distant floor");
        Check(probe(0) && probe(0)->floor==-2461 && probe(12)->floor==-2473,"correct raised probe origin");
        Support fallback;
        Check(!fallback.Ready(1000,probe(12)) && !fallback.Ready(1200,probe(12)) &&
              !fallback.Ready(1400,{}) && !fallback.Ready(1600,probe(12)) &&
              !fallback.Ready(1800,probe(12)) && fallback.Ready(2000,probe(12)),
              "a missed native floor resets the confirmation window");
    }
    Check(!Covers(island,world,{1076700,-1815100},-4235),"ordinary area does not need a streamed floor");
    island.Mainland.emplace();
    Check(!Covers(island,world,{1076700,-1815100},-4235),"no terrain in an empty attachment");
    island.Mainland->Level="/Game/Mods/Test/L_Island";
    Check(Covers(island,world,{1076700,-1815100},-4235),"saved inside a single custom level");
    Check(!Covers(island,world,{1199000,-1700100},-4235),"polygon excludes ocean in bounds");
    Check(!Covers(island,world,{1076700,-1815100},-11000),"player under the zone");
    Check(!Covers(island,"/Game/Other",{1076700,-1815100},-4235),"other world");
    Check(!Covers(island,world,{50600,189023},-3581),"mainland unaffected");
    island.Mainland->Level.clear();
    island.Mainland->Levels.emplace_back().Level="/Game/Mods/Test/L_Island";
    Check(Covers(island,world,{1076700,-1815100},-4235),"attachment level list");
    // Replay the Game Pass capsule and line measurements from Withering Glade.
    for (double rise : {0.0,0.5,1.0,2.0,3.0,4.0,5.0,6.0,7.0,7.052637617677647,7.042052457019963,8.0,9.0,10.0,10.01}) {
        PS::CustomEntry::Support replay;
        PS::EntryGround::Sample hit{1073786,-1816678,-4235,-4235+rise,0.9996889158951037,false};
        Check(hit.Supported()==(rise<=4.0),"mainland keeps the original clearance");
        Check(!replay.Ready(1000,hit) && !replay.Ready(1200,hit),"rise still requires three independent observations");
        Check(replay.Ready(1400,hit)==(rise<=10.0),"custom terrain accepts through ten centimetres inclusive");
        hit.penetrating=true;
        Check(!replay.Ready(1600,hit) && !replay.Ready(1800,hit) && !replay.Ready(2000,hit),"actual penetration remains invalid");
    }
    {
        using namespace PS::CustomEntry;
        using PS::EntryGround::Sample;
        // Glade and Sunspire. An overlap at +10 cm is insufficient on its own.
        for (const auto [terrainRise,capsuleRise] : {std::pair{10.08917580315142,10.15503524199653},
                                                    std::pair{14.62,15.48}}) {
            const Sample line{1085729,-1819389,119,119+terrainRise,0.998,false};
            Sample retry{line.x,line.y,line.feet,line.feet+capsuleRise,0.998,false};
            StreamedSupport gate;
            Check(!gate.Ready(0,line,{}) && !gate.Ready(200,line,retry) &&
                  !gate.Ready(400,line,retry) && gate.Ready(600,line,retry),"raised floor replay");
            retry.penetrating=true;
            Check(!gate.Ready(800,line,retry),"overlap on retry is unsafe");
            retry.penetrating=false;
            Check(!gate.Ready(1000,line,retry) && !gate.Ready(1200,line,retry) &&
                  !gate.Ready(1400,{},retry) && !gate.Ready(1600,line,retry),"lost line resets confirmation");
            retry.floor=line.floor+3.0;
            Check(!gate.Ready(1800,line,retry) && !gate.Ready(2000,line,retry),"mismatched floors");
            retry=line; retry.normalZ=0.45;
            Check(!RaisedContact(retry),"wall rejected");
            retry=line; retry.floor=retry.feet+19.01;
            Check(!RaisedContact(retry),"less than one centimetre clearance");
            retry.floor=retry.feet+9.99;
            Check(!RaisedContact(retry),"outside raised probe window");
            retry.floor=retry.feet+19;
            Check(RaisedContact(retry),"one centimetre clearance");
            retry.floor=retry.feet+10;
            Check(RaisedContact(retry),"ten centimetres clearance");
        }
    }
    {
        using namespace PS::CustomEntry;
        // Game Pass Sunspire XY and measured overlap. Raised contacts are synthetic.
        PS::EntryGround::Sample contact{1054164,-2105417,26696,26696+11.965596851485316,0.999992368,false};
        Check(StableMotion(0,0,0) && StableMotion(1,0,-0.1),"stationary or settling surfaces");
        Check(!StableMotion(30,0,0) && !StableMotion(0,-30,0) && !StableMotion(0,0,14) &&
              !StableMotion(NAN,0,0),"sliding, falling and invalid surfaces");
        BuildingGrace grace;
        int lookups=0;
        auto building=[&]{++lookups;return true;};
        Check(!grace.Allows(50000,0,true,building),"never infer readiness from time");
        grace.Observe(6000,true);
        grace.Observe(8300,true);
        Check(!grace.Allows(8499,2500,true,building) && !grace.Allows(8500,2500,false,building) &&
              lookups==0,"no owner checks until stable and due");
        Check(!grace.Allows(8500,2500,true,[]{return false;}),"unrelated surface still needs terrain");
        Check(grace.Allows(8500,2500,true,building) && lookups==1,"building ready before late scenery");
        grace.Observe(8600,false);
        Check(!grace.Allows(12000,2500,true,building),"readiness lost");
        grace.Observe(12100,true);
        Check(!grace.Allows(14100,3000,true,building) && grace.Allows(14100,2000,true,building),"scalable grace");
        Check(!grace.Allows(14100,0,false,building),"zero does not allow unsupported floor");
        SurfaceSupport platform;
        auto sample=[&](int ms,bool loaded=true,bool stationary=true,bool same=true,bool retained=true) {
            return platform.Ready(ms,loaded,stationary,same,retained,contact,contact);
        };
        Check(!sample(0,true,true,true,false) && !sample(200) && sample(400),"stable untyped surface");
        Check(!sample(600,false) && !sample(800) && !sample(1000),"unloaded world");
        Check(!sample(1200,true,false) && !sample(1400) && !sample(1600),"surface started moving");
        Check(!sample(1800,true,true,false) && !sample(2000) && !sample(2200),"different components");
        Check(!sample(2400,true,true,true,false) && !sample(2600) && sample(2800),"component switch");
        contact.penetrating=true;
        Check(!sample(3000) && !sample(3200) && !sample(3400),"raised overlap");
        contact.penetrating=false;
        contact.normalZ=0.3;
        Check(!sample(3600) && !sample(3800) && !sample(4000),"wall");
        contact.normalZ=1;
        auto mismatch=contact; mismatch.floor+=4;
        Check(!platform.Ready(4200,true,true,true,true,mismatch,contact) &&
              !platform.Ready(4400,true,true,true,true,{},contact),"missing or mismatched centre");
    }
    {
        using namespace PS::CustomEntry;
        // Game Pass 18:57 UTC. The overlap is observed, the two clean hits
        // model a platform with no visibility hit and a seam at its centre.
        PS::EntryGround::Sample body{1066713,-1972222,-5340,-5340+10.998826189269494,1,true};
        Check(!PlatformLift(body),"never trust the overlapping sample itself");
        body.penetrating=false;
        for(double rise:{9.99,10.0,10.998826189269494,15.0,19.0}) {
            body.floor=body.feet+rise;
            const auto lift=PlatformLift(body);
            Check(lift && *lift<=RetryLift,"bounded independent movement query");
            const auto walking=WalkingFloor(body.x,body.y,body.feet,*lift-rise,1,true,true,false,*lift);
            Check(walking && PlatformPair(body,*walking),"platform corroborated by character movement");
            PS::EntryGround::Gate samples{};
            Check(!samples.Observe(100,walking,0,0,RetryLift-1) &&
                  !samples.Observe(300,walking,0,0,RetryLift-1) &&
                  samples.Observe(500,walking,0,0,RetryLift-1),"three fresh observations");
            auto other=*walking;other.floor-=3;
            Check(!PlatformPair(body,other),"different floors");
            other=*walking;other.x+=1;
            Check(!PlatformPair(body,other),"different pawn positions");
            other=*walking;other.penetrating=true;
            Check(!PlatformPair(body,other),"reject initial overlap on walking query");
            Check(!WalkingFloor(body.x,body.y,body.feet,*lift-rise,1,true,false,false,*lift),"unwalkable platform");
        }
        body.floor=body.feet+19.01;
        Check(!PlatformLift(body),"respect one centimetre minimum");
        body.floor=body.feet-2000;
        Check(!PlatformLift(body),"no platform rescue from distant floor");
    }
    PS::CustomEntry::Support hold;
    PS::EntryGround::Sample floor{1076700,-1815100,-4235,-4238,1,false};
    auto deep=floor; deep.floor -= 2000;
    Check(!hold.Ready(0,{})&&!hold.Ready(200,deep)&&!hold.Ready(46000,{}),"expiry must never count as ground evidence");
    Check(!hold.Ready(46200,floor)&&!hold.Ready(46400,floor),"first two samples");
    Check(!hold.Ready(46600,{})&&!hold.Ready(46800,floor),"missing collision resets stability");
    auto wall=floor;wall.normalZ=.5;
    auto embedded=floor;embedded.penetrating=true;
    Check(!hold.Ready(47000,wall)&&!hold.Ready(47200,embedded),"slope and penetration rejected");
    auto above=floor;above.feet+=80;
    Check(!above.Supported(),"normal recovery retains its tighter threshold");
    Check(!hold.Ready(47400,above)&&!hold.Ready(47600,above)&&!hold.Ready(49800,above),"hitch resets evidence");
    Check(!hold.Ready(50000,above)&&hold.Ready(50200,above),"only three stable close samples release");
    // A failed capsule query must neither erase independent line evidence
    // nor count towards the three samples from the same source.
    PS::CustomEntry::Support capsule, terrain;
    auto landing=floor; landing.feet+=155;
    Check(!capsule.Ready(1000,landing) && !terrain.Ready(1000,{}),"independent initial evidence");
    Check(!capsule.Ready(1200,{}) && !terrain.Ready(1200,landing),"line first sample");
    Check(!capsule.Ready(1400,{}) && !terrain.Ready(1400,landing),"line second sample");
    Check(!capsule.Ready(1600,{}) && terrain.Ready(1600,landing),"line alone supports island landing");
    landing.feet+=50;
    Check(!terrain.Ready(1800,landing),"a drop beyond two metres cannot release movement early");
    island.Mainland.reset();
    Visits v;
    v.Add(island,"/Game/Other"); v.Add(island,"");
    Check(v.Zones.empty(),"wrong or unavailable world");
    v.Add(island,"/Game/Maps/World/L_World");
    const auto point=v.Mask({1050000,-1800000},std::nullopt);
    Check(point.any() && v.Mask({1100000,-1800000},0)==point,"polygon interior and edge");
    Check(v.Mask({1190000,-1710000},0).none(),"outside polygon");
    Check(v.Mask({1050000,-1800000},11000).none(),"wrong height");
    Check(v.Mask({NAN,-1800000},0).none(),"invalid position");
    Visits many;
    for (size_t i=0;i<PS::MapAreas::MaxAreas;++i) {
        auto a=island;
        a.Polygon.clear();
        a.Min={double(i)*2000,0}; a.Max={a.Min.X+1000,1000};
        many.Add(a,world);
    }
    for (size_t i:{0,63,64,128,255}) {
        auto m=many.Mask({double(i)*2000+500,500},0);
        Check(m.count()==1 && m.test(i),"unique spawn mask beyond 64 areas");
    }
    many.Visit({128500,500},0);
    Check(many.Occupied.count()==1 && many.Occupied.test(64),"visiting area 65 must not activate area 1");
    const auto empty=v;
    v.Visit({1050000,-1800000},-12000);
    v.Visit({1190000,-1710000},0);
    Check(v.Occupied.none(),"visitors outside playable volume");
    auto other=island;
    other.Min={0,0};other.Max={500,500};other.Polygon.clear();
    v.Add(other,world);v.Visit({100,100},0);
    Check(!v.Eligible(point,true,false,false,false),"separate regions");
    v.Visit({1070000,-1815000},-4200);
    for (auto role:{Role::ListenServer,Role::DedicatedServer,Role::Standalone})
        Check(v.Eligible(point,OwnsGameplay(role),false,false,false),"missing authority activation");
    for (auto role:{Role::Client,Role::Unknown})
        Check(!v.Eligible(point,OwnsGameplay(role),false,false,false),"client authoring");
    Check(!v.Eligible(point,true,true,false,false),"cell-owned");
    Check(!v.Eligible(point,true,false,false,true),"failed placement");
    Check(!v.Eligible({},true,false,false,false),"unregistered point");
    PS::Grounding::Retry ground;
    ground.Missed();
    Check(!ground.PlacementReady(),"missing collision bypassed");
    auto next=empty;
    Check(!next.Eligible(point,true,false,false,false),"stale visit after departure");
    next.Visit({1070000,-1815000},0); next.Visit({1060000,-1820000},0);
    ground.Advance(1);ground.Advance(1);
    Check(ground.PlacementReady() && next.Eligible(point,true,false,false,false),"revisit and retry");
    Check(!next.Eligible(point,true,false,true,false),"duplicate after second visitor");
    if (argc==2 || argc==3) Replay(argv[1],argc==3 ? argv[2] : nullptr);
}
