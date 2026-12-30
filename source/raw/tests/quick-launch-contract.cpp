#include "Core/EntryGround.h"
#include "Core/GroundReset.h"
#include "Core/LocalWorldReadiness.h"
#include <limits>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "Core/QuickLaunchStartup.h"
static void Need(bool value,const char* message){if(!value){std::fprintf(stderr, "%s\n", message);std::exit(1);}}
static void CheckGroundReset() {
    using namespace PS::GroundReset;
    Key z;
    Need(!z.Press(true,true) && !z.Press(true,false) && z.Press(true,true) &&
         !z.Press(true,true),"only a fresh Z press in the pause menu");
    Need(!z.Press(true,false) && !z.Press(false,true) && !z.Press(true,true) &&
         !z.Press(true,false) && z.Press(true,true),"focus or modifier change cannot trigger a held key");
    for (double depth : {0.5, 10., 24.759, 52.761, 64.}) {
        Sample s{1076700.,-1815100.,-202.,-202.+depth,1.,false};
        auto rise=Rise(s,s,s,true,true);
        Need(rise && std::abs(*rise-depth-3.)<0.0001,"manual correction clears the measured floor by 3 cm");
        Need(!Rise(s,s,s,false,true) && !Rise(s,s,s,true,false),"require existing overlap on the same floor");
        auto bad=s; bad.normalZ=0.3;
        Need(!Rise(s,bad,s,true,true),"wall is not a floor");
        bad=s; bad.penetrating=true;
        Need(!Rise(s,s,bad,true,true),"raised query still obstructed");
        bad=s; bad.x+=1.;
        Need(!Rise(bad,s,s,true,true),"reject a moved pawn");
    }
    for (double depth : {-20.,0.,64.1,500.,std::numeric_limits<double>::quiet_NaN()}) {
        Sample s{0.,0.,0.,depth,1.,false};
        Need(!Rise(s,s,s,true,true),"never lower, move a clear player or escape through a ceiling");
    }
    const Sample s{1.,2.,0.,30.,1.,false};
    auto full=s,centre=s; full.floor+=2.; centre.floor-=1.;
    Need(!Rise(s,full,centre,true,true),"all probes must agree with each other");
    Need(Rise(s,full,s,true,true)==35.,"leave clearance over highest contact");
    // Walkable 30-degree slope (normalZ = 0.866, radius = 36 cm): full capsule sits ~5.57 cm above centre.
    {
        const double nZ=0.8660254, r=36.0;
        const double slope=PS::EntryGround::SlopeRise(r,nZ);
        Need(slope>5.5 && slope<5.65,"exact slope capsule rise on 30-degree hill");
        Sample centreSlope{100.,200.,0.,30.,nZ,false};
        Sample wideSlope=centreSlope; wideSlope.floor+=slope;
        auto slopeRise=Rise(centreSlope,wideSlope,centreSlope,true,true,r);
        Need(slopeRise && std::abs(*slopeRise-(30.+slope+3.))<0.01,"manual reset supports walkable slopes");
        auto entryLift=EntryRise(wideSlope,centreSlope,true,r);
        Need(entryLift && std::abs(*entryLift-(30.+slope+3.))<0.01,"custom entry seating clears uphill capsule edge");
        Sample deepCentre{100.,200.,0.,150.,nZ,false};
        Sample deepWide=deepCentre; deepWide.floor+=slope;
        auto deepLift=EntryRise(deepWide,deepCentre,true,r);
        Need(deepLift && std::abs(*deepLift-(150.+slope+3.))<0.01,"custom entry seating handles deep embeds up to 180 cm");
        Sample tooDeep{100.,200.,0.,181.,1.,false};
        Need(!EntryRise(tooDeep,tooDeep,true,r),"reject embeds above full-height cap");
        Sample cliff=centreSlope; cliff.floor+=slope+3.;
        Need(!EntryRise(cliff,centreSlope,true,r),"reject discontinuous cliff/step beyond slope tolerance");
        Need(!EntryRise(wideSlope,centreSlope,false,r),"never seat when capsule is not overlapping");
    }
}
static void CheckLocalLanding() {
    using namespace PS::EntryGround;
    using PS::Network::Role;
    const Readiness walk{true,false,false,false,false,true};
    for (auto role : {Role::Standalone,Role::ListenServer,Role::Client,Role::DedicatedServer,Role::Unknown}) {
        const bool local = role==Role::Standalone || role==Role::ListenServer || role==Role::Client;
        for (unsigned mask=0;mask<8;++mask)
            Need(LocalLanding::Allows(role,mask&1,mask&2,mask&4,walk)==(local && mask==7),
                 "only locally controlled gameplay with completed streaming and idle save");
        for (auto blocked : {Readiness{true,true,false,false,false}, Readiness{false,false,false,false,false},
                Readiness{true,false,true,false,false}, Readiness{true,false,false,true,false},
                Readiness{true,false,false,false,true}, Readiness{true,false,false,false,false,false}})
            Need(!LocalLanding::Allows(role,true,true,true,blocked),"no existing readiness, UI or travel override");
    }
    const Sample floor{15512,185093,-3145,-3147,1,false};
    LocalLanding proof;
    proof.Begin(1000,7,floor);
    Need(!proof.Confirm(2000,7,walk,floor,true) && !proof.Confirm(2001,7,walk,floor,true) &&
          proof.Confirm(3000,7,walk,floor,true) && !proof.Confirm(3001,7,walk,floor,true),
         "a steady local landing gets only one handoff");
    for (int caseId=0;caseId<10;++caseId) {
        proof.Begin(1000,7,floor);
        Need(!proof.Confirm(2000,7,walk,floor,true),"single sample cannot complete");
        auto f=floor; auto s=walk;
        if (caseId==0) f.x+=9000;
        if (caseId==1) f.y+=9;
        if (caseId==2) f.floor-=5;
        if (caseId==3) f.penetrating=true;
        if (caseId==4) f.normalZ=0.3;
        if (caseId==5) s.gameplay=false;
        if (caseId==6) f.feet+=5;
        Need(!proof.Confirm(caseId==7?4000:3000,caseId==8?8:7,s,f,caseId!=9) && !proof.active &&
              !proof.Confirm(3100,7,walk,floor,true), "discard stale, unsupported or interrupted evidence");
    }
    proof.Begin(1000,7,{});
    Need(!proof.active,"unknown support is never evidence");
    auto distant=floor; distant.floor=distant.feet-10.1;
    proof.Begin(1000,7,distant);
    Need(!proof.active,"no distant landing");
}

static void CheckWorldReadiness() {
    using namespace PS::EntryGround;
    const Readiness walking{true,false,false,false,false};
    const Readiness loaded{true,true,false,false,false};
    BorderTrace trace;
    Need(trace.Record(1000,Block::Travel),"first guard rejection recorded");
    for(unsigned t=2000;t<=30000;t+=1000)
        Need(!trace.Record(t,Block::Travel),"no repeating transition log");
    Need(trace.Record(31000,Block::Partition) && trace.since==1000,"measure the delay before partition recovery");
    for(unsigned t=32000;t<45000;t+=1000)
        trace.Record(t,t%2000==0?Block::Input:Block::Travel);
    Need(trace.count==5 && !trace.Record(45000,Block::None) && trace.Record(46000,Block::Player) &&
         trace.since==46000,"limit noisy transitions and reset between freezes");
    // HF6 Game Pass: walking returned at +5.375s but menus were unavailable
    // until native travel. A verified release can request one early input refresh.
    WorldReadiness landing;
    landing.AfterLanding(10000);
    Need(landing.Observe(10500,walking)==FollowUp::RefreshAfterLanding && landing.pending &&
         landing.attempts==0,"verified landing may refresh without claiming world completion");
    landing.AfterLanding(10600);
    Need(landing.Observe(11000,walking)==FollowUp::None && landing.Observe(12000,walking)==FollowUp::Stream &&
         landing.Observe(18000,walking)==FollowUp::Stream && landing.Observe(25235,walking)==FollowUp::Exhausted,
         "repeated releases cannot repeat the early refresh or reset streaming");
    Need(landing.Observe(90297,loaded)==FollowUp::RefreshInput && !landing.pending,
         "late native readiness still refreshes after travel");
    landing.AfterLanding(91000);
    Need(landing.Observe(91500,loaded)==FollowUp::RefreshInput &&
         landing.Observe(92000,loaded)==FollowUp::None,"fast readiness wins over the early refresh");
    landing.AfterLanding(93000);
    for (auto blocked : {Readiness{true,false,true,false,false}, Readiness{true,false,false,true,false},
                         Readiness{true,false,false,false,true}, Readiness{true,false,false,false,false,false},
                         Readiness{false,false,false,false,false}})
        Need(landing.Observe(93500,blocked)==FollowUp::None,"blocked input or movement must remain untouched");
    Need(landing.Observe(96000,walking)==FollowUp::Stream,"deferred handoff expires across a long pause");
    WorldReadiness request;
    Need(!request.RequestRegionCheck(10,loaded) && !request.pending, "healthy regions stay idle");
    for (auto blocked : {Readiness{true,false,true,true,false}, Readiness{false,false,false,false,false},
                         Readiness{true,false,false,false,true},Readiness{true,false,false,false,false,false}})
        Need(!request.RequestRegionCheck(10,blocked) && !request.pending, "region notification cannot bypass gameplay guards");
    Need(request.RequestRegionCheck(20,walking) && !request.RequestRegionCheck(21,walking) &&
         request.Observe(100,walking)==FollowUp::Stream, "coalesce overlapping entry and level requests");
    for (unsigned t=101;t<6100;++t)
        Need(!request.RequestRegionCheck(t,walking) && request.Observe(t,walking)==FollowUp::None,
             "notification flood cannot accelerate retries");
    Need(request.Observe(6100,walking)==FollowUp::Stream &&
         request.Observe(15020,walking)==FollowUp::Exhausted && !request.RequestRegionCheck(16000,walking),
         "old budget survives region events");
    Need(request.Observe(17000,loaded)==FollowUp::RefreshInput &&
         request.RequestRegionCheck(18000,walking),"next visit gets a new budget");
    WorldReadiness watch;
    for (unsigned t=0; t<10000; ++t)
        Need(watch.Observe(t,loaded)==FollowUp::None && !watch.pending, "no extra work for a healthy player");
    watch.Begin(10000);
    Need(watch.Observe(11000,loaded)==FollowUp::RefreshInput && watch.Observe(12000,loaded)==FollowUp::None,
         "immediate native readiness refreshes input once without streaming");
    // Temple Wood: HF4 released walking on stable terrain but world remained false for 158 seconds.
    // Repeated recovery notifications must not allocate new budgets.
    unsigned streams=0, stops=0;
    for (unsigned t=0; t<=158000; t+=100) {
        if (t%3000==0) watch.Begin(t);
        const auto action=watch.Observe(t,walking);
        if (action==FollowUp::Stream) {
            Need(t==2000 || t==8000,"unexpected streaming request time");
            ++streams;
        } else if (action==FollowUp::Exhausted) {
            Need(t==15000,"retry budget expires after 15 seconds");
            ++stops;
        } else Need(action==FollowUp::None,"false flag cannot refresh input");
    }
    Need(streams==2 && stops==1 && watch.attempts==2,"long stalls are bounded and quiet");
    Need(watch.Observe(159000,loaded)==FollowUp::RefreshInput && !watch.pending &&
         watch.Observe(160000,loaded)==FollowUp::None,"late completion is handled exactly once");
    Need(watch.Observe(165000,walking)==FollowUp::None && watch.Observe(167000,walking)==FollowUp::Stream,
         "a new region crossing gets its own budget after native completion");
    for(auto inactive : {Readiness{true,false,true,true,false},Readiness{true,false,false,true,false},
                         Readiness{false,false,false,false,false},Readiness{true,true,false,false,true},
                         Readiness{true,true,false,false,false,false},Readiness{true,false,false,false,false,false}}) {
        Need(watch.Observe(173000,inactive)==FollowUp::None && watch.attempts==1,
             "no action while frozen, unavailable or outside gameplay");
    }
    Need(watch.Observe(174000,walking)==FollowUp::Stream && watch.Observe(175000,loaded)==FollowUp::RefreshInput,
         "retries resume only during gameplay");
    watch.Begin(180000);
    Need(watch.Observe(191000,walking)==FollowUp::Stream && watch.Observe(191001,walking)==FollowUp::None &&
         watch.Observe(195000,walking)==FollowUp::Exhausted,"a hitch cannot create a burst");
    watch={};
    Need(watch.Observe(210000,loaded)==FollowUp::None,"no pending input refresh survives ownership change");
}
static void CheckEntryGround() {
    using namespace PS::EntryGround;
    constexpr Sample mainland{50600, 189023, -3581, -3583, 1.0, false};
    Gate gate;
    // Possession followed by stalled game ticks. Nothing is ready while WP owns the freeze.
    Need(!gate.Observe(7056, {}) && !gate.Observe(7220, {}) &&
         !gate.Observe(9577, mainland) && !gate.Observe(9777, mainland) &&
         gate.Observe(9977, mainland), "wait for three supported observations after native readiness");
    Need(!gate.Observe(17000, mainland) && !gate.Observe(17001, mainland) &&
         !gate.Observe(17200, mainland), "a long stall or adjacent frames cannot count as stability");
    Need(!gate.Observe(17400, {}) && !gate.Observe(17600, mainland) &&
         !gate.Observe(17800, mainland), "missing collision resets a partial streak");
    auto changed = mainland;
    changed.x += 100;
    Need(!gate.Observe(18000, changed), "a teleport must discard the previous floor");
    changed.floor -= 12;
    Need(!gate.Observe(18200, changed) && !gate.Observe(18400, changed) &&
         gate.Observe(18600, changed), "a replaced floor needs new observations");
    changed.feet -= 10;
    Need(!gate.Observe(18800, changed), "a descending pawn cannot carry over grounded samples");
    for (auto bad : {Sample{0,0,0,-3999,1,false}, Sample{0,0,0,-41,1,false},
                     Sample{0,0,0,10,1,false}, Sample{0,0,0,0,0.4,false},
                     Sample{0,0,0,0,1,true}, Sample{0,0,0,0,-1,false},
                     Sample{0,0,0,std::numeric_limits<double>::quiet_NaN(),1,false}}) {
        Need(!bad.Supported() && !gate.Observe(19000, bad), "invalid floor must leave native state intact");
    }
    const Readiness stuck{true,false,true,true,true};
    const Readiness normal{true,true,false,false,false};
    // Captured Temple Wood entry: gameplay input present, loaded flag false,
    // actor ready, partition freeze and MOVE_None. No 15-second delay.
    const Readiness border{true,false,true,true,false};
    Need(border.PartitionWait() && border.CanProbe(0), "check partition support on the first eligible tick");
    for(const auto state : {stuck,normal,Readiness{false,false,true,true,false},
                             Readiness{true,false,false,true,false},Readiness{true,false,true,false,false},
                             Readiness{true,true,true,true,false}}) {
        Need(!state.PartitionWait() && !state.CanProbe(400), "only the observed terrain wait skips stall grace");
    }
    RecoveryGate crossing;
    Need(crossing.Observe(0,0,border,mainland,false)==Path::Wait &&
         crossing.Observe(200,200,border,mainland,true)==Path::Wait &&
         crossing.Observe(201,201,border,mainland,true)==Path::Wait &&
         crossing.Observe(400,400,border,mainland,true)==Path::Wait &&
         crossing.Observe(600,600,border,mainland,true)==Path::Stalled,
         "release after three spaced observations with a stable floor and active cells");
    for(int loss=0;loss<4;++loss) {
        RecoveryGate interrupted;
        auto moved=mainland; moved.x+=100;
        Need(interrupted.Observe(0,0,border,mainland,true)==Path::Wait &&
             interrupted.Observe(200,200,border,mainland,true)==Path::Wait, "initial confirmation");
        Need(interrupted.Observe(400,400,loss==2?stuck:border,
             loss==0?std::nullopt:std::optional{loss==3?moved:mainland},loss!=1)==Path::Wait,
             "missing contact, missing streaming, missing input or changed location interrupts confirmation");
        const auto t=600u;
        Need(interrupted.Observe(t,t,border,mainland,true)==Path::Wait &&
             interrupted.Observe(t+200,t+200,border,mainland,true)==Path::Wait &&
             interrupted.Observe(t+400,t+400,border,mainland,true)==Path::Stalled,
             "each crossing must earn fresh confirmation");
    }
    RecoveryGate paused;
    Need(paused.Observe(0,0,border,mainland,true)==Path::Wait &&
         paused.Observe(200,200,border,mainland,true)==Path::Wait &&
         paused.Observe(1800,1800,border,mainland,true)==Path::Wait, "a hitch never earns ground stability");
    Need(crossing.Observe(800,TimeoutMs,border,mainland,true)==Path::Wait,"expiry never forces a release");
    RecoveryGate recovery;
    for (const auto t : {0u, 7056u, 7220u, 14400u, 14600u, 14800u})
        Need(recovery.Observe(t,t,stuck,mainland,true) == Path::Wait, "a stall cannot skip the grace period");
    for (unsigned t=15000; t<17000; t+=200)
        Need(recovery.Observe(t,t,stuck,mainland,true)==Path::Wait,"premature partition recovery");
    Need(recovery.Observe(17000,17000,stuck,mainland,true)==Path::Stalled,
         "a stuck world flag, black screen and freeze must be recoverable on independently activated terrain");
    for (const auto interrupted : {false,true}) {
        RecoveryGate interruptedGate;
        for (unsigned t=15000;t<=19000;t+=200) {
            const bool gap=t==17000;
            const auto decision=interruptedGate.Observe(t,t,stuck,gap&&interrupted?std::nullopt:std::optional{mainland},!gap||interrupted);
            Need(decision==Path::Wait,"loss of either the floor or streaming must restart confirmation");
        }
        Need(interruptedGate.Observe(19200,19200,stuck,mainland,true)==Path::Stalled,"support re-established");
    }
    RecoveryGate remote;
    for (unsigned t=15000;t<=18000;t+=200) {
        Need(remote.Observe(t,t,{false,false,true,true,false},mainland,true)==Path::Wait,
             "no native readiness cannot be overridden by a client request");
    }
    Need(remote.Observe(18200,18200,stuck,mainland,true)==Path::Wait &&
         remote.Observe(19000,19000,stuck,mainland,true)==Path::Wait &&
         remote.Observe(21500,21500,stuck,mainland,true)==Path::Wait,
         "a server hitch is not sustained confirmation");
    Need(remote.Observe(21700,21700,normal,mainland,false)==Path::Wait &&
         remote.Observe(21900,21900,normal,mainland,false)==Path::Wait &&
         remote.Observe(22100,22100,normal,mainland,false)==Path::Normal,
         "normal readiness must use fresh evidence without a streaming probe");
    Need(remote.Observe(22300,TimeoutMs,normal,mainland,true)==Path::Wait,"timeout never releases movement");
    for (const auto state : {Readiness{true,true,false,false,true}, Readiness{true,true,true,false,false},
                             Readiness{false,true,false,true,false}, Readiness{true,false,false,true,false}}) {
        RecoveryGate delayed;
        for (unsigned t=15000;t<=17000;t+=200)
            Need(delayed.Observe(t,t,state,mainland,true)==(t==17000?Path::Stalled:Path::Wait),
                 "missing input, walking freezes or a stale readiness bit need a guarded recovery path");
    }
    Gate authority;
    Need(!authority.Observe(19000, mainland) && !authority.Observe(19200, mainland) &&
         authority.Observe(19400, mainland), "authority checks require their own full streak");
}
static void CheckSavedFloor() {
    using namespace PS::EntryGround;
    // Recorded Game Pass visibility heights. Successful raised contacts are simulated.
    for (double rise : {24.75921703412496,52.76093613255034,0.5,18.999,19.,19.01,64.0}) {
        Sample line{1024,2048,0,rise,.99,false}, body=line, core=line;
        body.floor+=rise==64 ? -.1 : .1;
        Need(LocalSupport::Lift(line)==rise+6,"lift must preserve 6 cm clearance");
        LocalSupport support;
        auto check=[&](int t,bool same=true){
            if (!same) support={};
            return support.ReadyEmbedded(t,body,core);
        };
        Need(!check(0) && !check(100) && !check(200) && check(400),"three distinct observations");
        Need(!check(600,false) && !check(800),"a new component must earn its own samples");
        body.penetrating=true;
        Need(!check(1000),"overlapping full capsule");
        body.penetrating=false;
        Need(!check(1200) && !check(1400) && check(1600),"fresh streak after overlap");
        core.floor-=3;
        Need(!check(1800),"disagreeing centre sweep");
        core=line;
        Need(!check(2000) && !check(2200) && check(2400),"fresh streak after disagreement");
        core.x+=.1;
        Need(!check(2600),"different pawn position");
        core=line;
        core.normalZ=.69;
        Need(!check(2800),"steep centre contact");
        core=line;
        Need(!check(3000) && !check(3200) && !check(4600) && !check(4800) && check(5000),
             "a loading hitch must interrupt the streak");
        Need(!support.ReadyEmbedded(5200,{},core) && !support.ReadyEmbedded(5400,body,{}),
             "both raised contacts are required");
        line.penetrating=true;
        Need(!LocalSupport::Lift(line),"overlapping visibility trace");
        line.penetrating=false;
        line.normalZ=.5;
        Need(!LocalSupport::Lift(line),"steep visibility trace");
    }
    for (double z : {-200.,-50.,0.,64.01,200.,std::numeric_limits<double>::quiet_NaN()})
        Need(!LocalSupport::Lift(Sample{0,0,0,z,1,false}),"manual lift requires a positive depth within its limit");
    Need(!LocalSupport::Lift({}),"missing visibility trace");
    Sample base{0,0,100,60,1,false}, trace=base;
    Need(!LocalSupport::Distant(base),"nearby platform threshold");
    base.floor=58;
    Need(LocalSupport::Distant(base) && LocalSupport::AgreeBelow(base,trace),"2 cm distant agreement");
    trace.floor=61;
    Need(!LocalSupport::AgreeBelow(base,trace),"conflicting distant landings");
    trace=base;
    trace.feet+=1;
    Need(!LocalSupport::AgreeBelow(base,trace),"pawn moved between distant queries");
    // Slope-aware and deep embedded custom-region support (flat and 30-degree hill, up to 180 cm).
    {
        const double nZ=0.8660254, r=36.0;
        const double slope=SlopeRise(r,nZ);
        for (double depth : {7.05, 24.76, 52.76, 120.0, 180.0}) {
            Sample core{500.,-900.,0.,depth,nZ,false};
            Sample wide=core; wide.floor+=slope;
            LocalSupport emb;
            Need(!emb.ReadyEmbedded(0,wide,core,r) && !emb.ReadyEmbedded(200,wide,core,r) &&
                 emb.ReadyEmbedded(400,wide,core,r),"embedded floor confirms after three spaced samples on slope");
            auto steep=wide; steep.normalZ=0.69;
            Need(!emb.ReadyEmbedded(600,steep,core,r),"reject non-walkable wall");
            auto pen=wide; pen.penetrating=true;
            Need(!emb.ReadyEmbedded(800,pen,core,r),"reject penetrating raised sweep");
        }
        Sample above{0,0,100,100,1.,false};
        LocalSupport flat;
        Need(!flat.ReadyEmbedded(0,above,above,r),"zero-rise floor is not embedded");
    }
}
int main(int argc,char** argv){
    CheckSavedFloor();
    CheckEntryGround();
    CheckGroundReset();
    CheckLocalLanding();
    CheckWorldReadiness();
    PS::QuickLaunchStartup::Gate gate;gate.Arm(5000);
    Need(gate.Due(5000,true,false,false)&&!gate.Due(5001,true,false,false)&&gate.Due(5500,true,false,false),"frontend readiness probes must be bounded to 500 ms");
    Need(!gate.Due(6000,true,true,false)&&!gate.Due(6000,true,false,true)&&!gate.Due(6000,false,false,false),"requested/finished/disabled launches cannot replay");
    Need(!gate.Expired(184999)&&gate.Expired(185000)&&!gate.Due(185000,true,false,false),"frontend timeout starts when armed and leaves slow startups time to reach the menu");
    PS::QuickLaunchStartup::Gate late;late.Arm(0);Need(late.Due(6000,true,false,false)&&!late.Due(6500,true,false,false)&&late.Due(8000,true,false,false),"slow frontends must back off instead of repeatedly scanning native slots");
    Need(argc==2,"source/raw root required");const std::filesystem::path root=argv[1];
    const auto read=[](const std::filesystem::path& path){std::ifstream stream(path,std::ios::binary);Need(bool(stream),"contract source unavailable");return std::string(std::istreambuf_iterator<char>(stream),{});};
    const auto reset=read(root/"src/Runtime/GroundReset.inl");
    const auto server=read(root/"src/Loader/SpawnTools.inl");
    for(const char* check:{"WBP_PauseMenuScreen_C","bIsActive","Widget:IsVisible","key.Press(eligible,Down('Z'))",
            "Actor:HasAuthority","IsMounted","IsTeleporting","FatalDamagePending","UsableSurface",
            "original!=surface","CapsuleBlocked","target(before.X(),before.Y(),before.Z()+rise)",
            "after.Z()-target.Z()","DeferredHookCleanup::Retire","Request(screen)",
            "SeatCustomEntryPawn","EntryRise(","[CUSTOM-ENTRY][SEATED]"})
        Need(reset.contains(check),"pause and custom-entry seating must retain ownership, collision and readback checks");
    Need(reset.contains(R"key(transport("ResetGround",R"({"Action":"ResetGround"}))key") &&
         server.contains("request.size()!=2") && server.contains("GroundReset::ResetOwnedPawn(controller,player)") &&
         server.find("lastUnlock[peerKey]=now")<server.find("GroundReset::ResetOwnedPawn"),
         "remote reset takes no position or target and shares movement request throttling");
    auto control=read(root/"include/Runtime/PlayerControlRecovery.h");
    std::erase(control,'\r'); // Match the same source contract in LF and CRLF checkouts.
    for(const char* unsafe:{"Client_NotifyTeleportWithDelayComplete","Client_OnEveryCellsLoadedForTheFirstTime",
            "WriteBool(pawn","K2_SetActorLocation","ReleaseFreezeLocks","pushUnique("})
        Need(control.find(unsafe)==control.npos,"no synthetic completion, repositioning or sweeping locker guesses");
    const auto contains=[&](const char* name){return control.find(name)!=control.npos;};
    Need(contains("bWorldLoadedAroundCharacter") && contains("IsPlayerReady(controller)") &&
         contains("if (travel.Result<bool>()) {") && contains("TraceBorder(pawn,traceNow,Block::Travel,input,*player);\n            return {};") && contains("FatalDamagePending(pawn)") && contains("SweepPlayerFloor") &&
         contains("WorldPartitionStreamingSourceComponent:IsStreamingCompleted") &&
         contains("owner.Result<UObject*>() != pawn") && contains("WorldPartitionAwareComponent"),
         "verify native readiness, teleport exclusion, player collision and specific lock owner");
    Need(contains("PollRecovery(gate, cells") && contains("PollRecovery(ground, cells") &&
         contains("!authority.Result<bool>() || ObservePlayer") && contains("ArmSettleCheck(ctrl, pwn, true)") &&
         contains("path != Path::Stalled || !RepairPartitionFreeze") && contains("!stalled || !RepairPartitionFreeze"),
         "local recovery, watchdog and authority must validate sustained stability before a targeted release");
    Need(contains("RC::Unreal::IsInGameThreadRaw()") && !contains("IsInGameThread()"),
         "possession callbacks before engine tick must never ask for an uninitialized thread id");
    Need(contains("!state->CanProbe(elapsed)") && contains("g_nextSampleMs = g_armedAtMs;") &&
         contains("observed.PartitionWait() || g_watchdogOnly") &&
         contains("!partitionOnly && (stuckMove || stuckLook)") && contains("!partitionOnly && stuckViewTarget") &&
         contains("if (partitionOnly && (hasIntroWidget") && contains("[GROUND-RESULT]") &&
         contains("IsGameplayInputMode") && contains("modeLower.find(\"mounted\")") &&
         contains("HealOrphanedCellPendingSpawns"),
         "fast recovery uses current floor evidence, supports mounted gameplay modes, heals orphaned pending spawns and does not reset unrelated input or camera ownership");
    const auto follow=control.find("inline void FollowWorldReadiness(");
    const auto guard=control.find("inline void EnsureMidSessionFreezeGuard(");
    const auto handling=control.find("if (state) FollowWorldReadiness(ctrl, pwn, world, *state, now);");
    Need(follow<guard && guard<handling && handling<control.find("if (!state || (!state->movementNone",guard),
         "reuse the watchdog observation before its healthy movement exit");
    const auto readyStart=control.rfind("namespace LocalReady {",follow);
    Need(readyStart<follow,"local ready guard unavailable");
    const auto repair=control.substr(readyStart,follow-readyStart);
    Need(repair.contains("WorldPartitionSubsystem:IsAllStreamingCompleted") &&
         repair.contains("HasAnyPropertyFlags(CPF_Net)") && repair.contains("IsRestoringState") &&
         repair.contains("bIsTearingDown") && repair.contains("Network::Detect(ctrl)") &&
         repair.contains("LocalLanding::Allows") && repair.contains("CustomEntry::Covers") &&
         repair.contains("SetPropertyValueInContainer(pawn,true)") &&
         !control.contains("bIsWorldLoadedAroundFirstPlayer") &&
         !repair.contains("RegisterEngineTick") && !repair.contains("GetObjectsOfClass") &&
         control.contains("released && cells.attempted && cells.Activated(world,pwn)") &&
         control.contains("LocalReady::CheckRetry(ctrl,pwn,world,state,now)") &&
         control.contains("LocalReady::Arm(request,pawn,world,now,serial)"),
         "only verified local mainland landings may set the nonreplicated pawn bit");
    const auto callback=control.find("inline void OnRegionReadiness(");
    Need(follow<callback && callback<guard, "cooked handoff present");
    const auto bridge=control.substr(callback,guard-callback);
    Need(bridge.contains("IsOverlappingActor") && bridge.contains("IsDedicatedServer") &&
         bridge.contains("GetOuterPrivate") && bridge.contains("LocalLevels") &&
         bridge.contains("g_readinessWorld.Get()") && bridge.contains("g_tick!=Hook::ERROR_ID") &&
         bridge.contains("RequestRegionCheck") && bridge.contains("ObservePlayer(ctrl,pawn,world,true)") &&
         !bridge.contains("SetPropertyValue") && !bridge.contains("ProbeGround") && !bridge.contains("GetObjectsOfClass") &&
         !bridge.contains("LocalReady::Apply") && !bridge.contains("RegisterEngineTick") &&
         repair.contains("Visible(world,local)") && repair.contains("ProbeIslandFloor(pawn,world)"),
         "only scoped requests from cooked actors, verify streamed terrain before commit");
    const auto retry=control.substr(follow,callback-follow);
    Need(contains("g_worldReadiness.AfterLanding(now)") && retry.contains("[LANDING-INPUT]") &&
         retry.find("IsMoveInputIgnored")<retry.find("RefreshInputMode") &&
         retry.find("IsLookInputIgnored")<retry.find("RefreshInputMode") &&
         retry.find("HoldingArrival(pawn)")<retry.find("RefreshInputMode"),
         "landing refresh must respect existing input and arrival guards");
    Need(retry.contains("Storefront::IsDedicatedServer()") && retry.contains("g_readinessWorld.Get() != world") &&
         retry.contains("request.Activated(world,pawn,3.f)") && retry.contains("RefreshInputMode") &&
         !retry.contains("RegisterEngineTick") && !retry.contains("ObservePlayer(") &&
         !retry.contains("ProbeGround") && !retry.contains("GetObjectsOfClass") &&
         !retry.contains("Teleport") && !retry.contains("WriteBool") && !retry.contains("ResetIgnore"),
         "no extra polling, scans, direct flag writes or movement overrides in the streaming scheduler");
    Need(contains("ProbeIslandFloor(actor,level,&surface)") && contains("GetCollisionResponseToChannel") &&
         contains("terrain.Ready(now,line)") && contains("elapsed >= EntryGround::TimeoutMs"),
         "a missed capsule can fall back to blocking cooked terrain without an endless hold");
    Need(control.find("if (stuckInput || stuckIntroMode || hasIntroWidget)")<control.find("SetInputMode_GameOnly") &&
         control.find("DismissStuckLoadingOverlays(world, &cleared)")<control.find("RefreshInputMode"),
         "ordinary movement recovery leaves gameplay input alone and restores controller focus after overlays");
    Need(contains("RegisterEngineTickPreCallback") && contains("CustomEntry::Covers") &&
         contains("WatchArrival(ctrl, pawn)") && contains("if (HoldingArrival(pawn))") &&
         contains("if (mode < 0 || mode > 3 || FatalDamagePending(actor))"),
         "custom entries must cover the first falling frame before normal recovery");
    Need(contains("LocalReady::Visible(level,LocalReady::LocalLevels(actor,path),surface)") &&
         contains("owner==level") && contains("if (required.empty()) return matched;") &&
         contains("floorComponent.Get() != surface") && contains("raised.Ready(now,line,retry,radius)") &&
         contains("StreamedFloor(now,level,actor,path,surface,line,retry,capsuleRadius)") &&
         contains("StableSurface(now,level,actor,path,loaded,retry,fullHit,capsuleRadius)") &&
         contains("if (!Usable(fullHit)) return reset") &&
         contains("if (!UsableSurface(fullHit,level)) return reset") &&
         contains("ProbeWalkingFloor(actor,move,loc,*lift,&walked)") &&
         contains("if (walked!=fullHit || contactComponent.Get()!=fullHit) return reset") &&
         contains("if (!CustomEntry::PlatformPair(*full,*floor)) return reset") &&
         contains("platform.Observe(now,floor,0,0,CustomEntry::RetryLift-1.0)") &&
         contains("buildingGrace.Observe(now,loaded)") && contains("buildingGrace.Allows(now,buildingDelayMs,ready,") &&
         contains("actor->IsA(building)") && contains("playerControl.buildingPieceGraceSeconds") &&
         contains("LocalReady::Visible(level,LocalReady::LocalLevels(actor,path))"),
         "raised recovery requires the same blocking component and visible local RegionBridge level");
    const auto report=control.substr(control.find("void ReportRelease()"),control.find("EntryGround::Gate platform")-control.find("void ReportRelease()"));
    Need(contains("Network::HasLocalPresentation(net.Mode)") &&
         contains("deepSupport.ReadyEmbedded(now,wide,core,capsuleRadius,LocalSupport::EntryLimit)") &&
         contains("PS::GroundReset::SeatCustomEntryPawn(ctrl,actor,*wide,*core,wideHit,capsuleRadius)") &&
         contains("coreHit==wideHit") && reset.contains("original!=support") &&
         reset.contains("before.Z()-half!=full.feet") &&
         contains("LocalVisible(now,level,actor,wideHit)") &&
         contains("swept && traced && sweepHit==surface") && contains("!embedded && (loaded"),
         "embedded custom-region recovery must verify solid slope-aware ground, level visibility and authoritative seating");
    Need(control.find("if (!entry.Release()) return false;") < control.find("entry.readbackAt=now+500") &&
         contains("if (!entry.checkRelease) return true;") && contains("if (now<entry.readbackAt) return false;") &&
         report.contains("ReadMovementMode(move)") && report.contains("ProbeGroundBelowPawn") &&
         !report.contains("SetMovementMode") && !report.contains("FreezeCharacter") && !report.contains("Acquire("),
         "the delayed sample must only observe native movement after release");
    const std::string sweepCall="ProbeGroundBelowPawn(actor,level,0.0,CustomEntry::RetryLift";
    const auto center=control.find(sweepCall);
    const auto full=control.find(sweepCall,center+1);
    Need(center<full && full!=control.npos && control.find(sweepCall,full+1)==control.npos &&
         contains("CustomEntry::RetryLift,&centreHit,true)") &&
         contains("CustomEntry::RetryLift,&fullHit)") &&
         contains("coverage.Contains(MapRegistry::Revision.load()"),
         "one centre and one shared full sweep per sample, with registry invalidation");
    const auto watchdog=control.find("g_freezeGuardTick = Hook::RegisterEngineTickPostCallback",guard);
    Need(watchdog!=control.npos && control.find("g_lastFreezeCheckMs.load(",watchdog) <
         control.find("std::lock_guard lk(g_mutex)",watchdog),"idle frames skip the watchdog mutex");
    Need(contains("locker = WeakObject(token)") && contains("entry.Release()") &&
         contains("if (acquired || now - armed >= 60000) return false;") && contains("support.Ready(now,sample)") &&
         contains("LocalReady::LoadedFloor(level,required,surface)") &&
         contains("if (g_arrivals.empty())") && !contains("SetFallDamageImmune"),
         "entry hold uses a scoped native locker, supports loaded custom floors and leaves travel and fall damage alone");
    {
        const auto pending = control.find("bool Pending(uint64_t now)");
        const auto tpCheck = control.find("if (travel.Result<bool>())", pending);
        const auto outside = control.find("if (!inside)", pending);
        Need(pending != control.npos && tpCheck != control.npos && outside != control.npos &&
             tpCheck < outside && control.find("teleportSeenAt", tpCheck) < outside &&
             control.find("IsCharacterFrozen", outside) != control.npos,
             "mid-travel arrival monitoring must check IsTeleporting before !inside and preserve post-teleport search window");
    }
    const auto region=read(root/"plugins/RegionBridgeRuntime.cpp");
    const auto early=region.find("MountPakLevels(world,nearby,true)");
    Need(early!=region.npos && region.find("CustomEntry::Covers")<early &&
         early<region.find("if (loading)",early) && region.find("MountPakLevels(world, immediate)",early)!=region.npos &&
         region.find("!m_mountedRequests.insert(lowerPkg).second")!=region.npos,
         "the saved level should stream at elevated priority before local readiness without duplicate mounts");
    const auto ui=read(root/"../helpy/source/include/Generator/RuneSchemaSettingsPanel.h");
    Need(ui.find("ImGui::RadioButton(\"Normal\"")!=ui.npos&&ui.find("ImGui::RadioButton(\"Quick Launch\"")!=ui.npos,"launch selector must offer Normal and Quick Launch as exclusive circular controls");
    Need(ui.find("ImGui::TreeNode(\"Advanced\")")<ui.find("HelpyImGuiTheme::Toggle(\"Vanilla Load\""),"Vanilla Load belongs under Advanced");
    Need(ui.find("QuickToggle(\"Save Bypass\",\"/persistence/allowCorruptCharacterEntry\",true)")!=ui.npos,"Save Bypass remains an independent confirmed toggle");
    const auto quick=read(root/"src/Runtime/QuickLoad.cpp");
    const auto save=quick.substr(quick.find("Json Save(const Json& request)"));
    const auto configuration=read(root/"include/Core/QuickLaunchConfiguration.h");
    Need(save.find("QuickLaunchConfiguration::Save")!=save.npos&&configuration.find("allowCorruptCharacterEntry")==configuration.npos&&configuration.find("/persistence/")==configuration.npos&&quick.find("allowCorruptCharacterEntry")==quick.npos,"Quick Launch must never change or require Save Bypass");
    const auto editor=read(root/"include/Core/RuneSchemaSettingsEditor.h");
    Need(configuration.find("ExpectedContents")!=configuration.npos&&editor.find("ConfigFiles::Backup")<editor.find("ConfigFiles::Write"),"launch save requires stale-write protection and an original backup");
    Need(quick.find("NativePersistenceRecovery::EnsureSessionPolicy(controller)")<quick.find("Character(controller,selected.CharacterName,true)"),"session soft loading must cover native character selection");
    Need(quick.find("tolerantRequested")==quick.npos&&quick.find("NativePersistenceRecovery::ReleaseSessionPolicy")!=quick.npos,"Quick Launch finish or cancellation must not restore session strictness");
    Need(quick.find("void SuppressLoadingScreen(void*,const void*){}")!=quick.npos&&quick.find("Fade(controller,1.f)")!=quick.npos&&quick.find("Fade(controller,0.f)")!=quick.npos,"native loading-screen skip and both fade directions must remain");
    Need(quick.find("if(!config.Enabled){SetStatus(")<quick.find("NativeExecutableDiscovery::Resolve")&&quick.find("if(!Storefront::AllowsEmbeddedAobSignatures())")<quick.find("NativeExecutableDiscovery::Resolve"),"manual modes and unknown executable builds must not install Quick Launch signature hooks");
    Need(quick.find("120000")!=quick.npos&&quick.find("if(shift&&loadingHook&&!finished)")!=quick.npos,"a bounded timeout and Shift fallback must restore normal loading");
    Need(quick.find("const bool start=frontend.Due")!=quick.npos&&quick.find("if(start)Load(object)")!=quick.npos,"an already-ready menu must still start without a map callback");
    Need(quick.find("ShiftInGame()")!=quick.npos&&quick.find("GetAsyncKeyState(VK_SHIFT)&0x8001")==quick.npos,"unrelated background Shift presses cannot cancel an armed startup");
    const auto registrar=read(root/"src/Misc/DragonWildsDataRegistrar.cpp");
    const auto body=registrar.substr(registrar.find("void DragonWildsDataRegistrar::ScrubCharacterJsonBeforeLoad("));
    Need(body.find("m_pruner.PruneBeforeCharacterLoad")!=body.npos&&body.find("allowCorruptCharacterEntry")==body.npos&&body.find("TolerantLoadingRequested")==body.npos,"general cleanup and native strictness must not be gated by Save Bypass");
    const auto recovery=read(root/"src/Runtime/NativePersistenceRecovery.cpp");
    Need(recovery.find("NativePersistencePolicy::SessionRequested(Storefront::IsDedicatedServer(),")<recovery.find("NativePersistencePolicy::Hold")&&recovery.find("GetSettings().persistence.allowCorruptCharacterEntry,launch.mode")!=recovery.npos,"dedicated servers use only Save Bypass; clients use their loading mode");
    Need(ui.find("if(!quick.value(\"DedicatedServer\",false)){")<ui.find("ImGui::BeginCombo(\"Launch mode\""),"headless servers must not show client launch choices");
    Need(quick.find("EnsureSessionPolicy(world)")!=quick.npos&&body.find("EnsureSessionPolicy(context)")<body.find("m_pruner.PruneBeforeCharacterLoad"),"session policy must cover menu/world changes and uncertified save loads");
    Need(body.find("if(GetCurrentThreadId()==m_registrationThread)PS::NativePersistenceRecovery::EnsureSessionPolicy(context)")!=body.npos&&recovery.find("sessionThread!=GetCurrentThreadId()")!=recovery.npos,"native console mutation and restoration must remain on the owning game thread");
}
