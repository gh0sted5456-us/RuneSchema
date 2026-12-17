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
    Check(point && v.Mask({1100000,-1800000},0)==point,"polygon interior and edge");
    Check(!v.Mask({1190000,-1710000},0),"outside polygon");
    Check(!v.Mask({1050000,-1800000},11000),"wrong height");
    Check(!v.Mask({NAN,-1800000},0),"invalid position");
    const auto empty=v;
    v.Visit({1050000,-1800000},-12000);
    v.Visit({1190000,-1710000},0);
    Check(!v.Occupied,"visitors outside playable volume");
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
    Check(!v.Eligible(0,true,false,false,false),"unregistered point");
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
