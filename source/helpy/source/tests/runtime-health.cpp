#include "Core/WindowsResourceSample.h"
#include "Core/DiagnosticToastFeed.h"
#include <cassert>
#include <iostream>
#include <thread>

using namespace PS;using namespace RuntimeHealth;
static bool Has(const std::vector<Event>& events,Diagnostics::Id id){return std::any_of(events.begin(),events.end(),[&](const auto& event){return event.Code==id;});}
int main(int argc,char** argv){
    if(argc==2&&std::string_view(argv[1])=="--gpu"){
        WindowsResourceSample::Sampler sampler;(void)sampler.Read(0,true);std::this_thread::sleep_for(std::chrono::seconds(1));const auto sample=sampler.Read(0,true);
        std::cout<<"CPU="<<sample.Helpy.Cpu.value_or(-1)<<" RAM_MiB="<<sample.Helpy.WorkingSet.value_or(0)/1048576<<" HelpyGPU="<<sample.Helpy.Gpu.value_or(-1)<<" SystemGPU="<<sample.Gpu.value_or(-1)<<" Status="<<sample.GpuStatus<<'\n';return 0;
    }
    {PlayTime timer;unsigned notices=0;std::optional<unsigned> reminder;
        for(unsigned second=0;second<=14400;second+=5)if(auto hour=timer.Tick(42,true,true,second)){++notices;reminder=hour;assert((notices==1&&second==10800&&*hour==3)||(notices==2&&second==14400&&*hour==4));}
        assert(notices==2&&reminder==4&&timer.Seconds()==14400);
        const auto before=timer.Seconds();timer.Tick(42,false,true,14405);timer.Tick(42,false,true,18005);timer.Tick(42,true,true,18010);assert(timer.Seconds()==before);
        timer.Tick(42,true,true,20000);assert(timer.Seconds()==before); // Suspension is not gameplay.
        timer.Tick(7,true,true,20005);assert(timer.Seconds()==0);
        timer.Tick(0,false,true,20010);assert(timer.Seconds()==0);
        PlayTime disabled;for(unsigned second=0;second<=10800;second+=5)assert(!disabled.Tick(42,true,false,second));assert(!disabled.Tick(42,true,true,10805));
        assert(Reminder(3)=="You have been playing for three hours, consider taking a 10 minute break.");
        DiagnosticToastFeed::Feed feed;feed.Accept(LiveLog::Parse("[RuneSchema] [info] [RS-PLAY-001] "+Reminder(3)),{});assert(feed.Visible().size()==1&&feed.Visible()[0].Severity==LiveLog::Level::Info);
    }
    constexpr uint64_t limit=1'500'000'000ULL;
    const auto sampleAt=[](double at,uint64_t helpy,uint64_t game){
        Sample sample;sample.At=at;sample.Memory=sample.Cpu=sample.Gpu=100;
        sample.Helpy.Pid=1;sample.Game.Pid=2;
        for(auto* process:{&sample.Helpy,&sample.Game}){
            process->Created=7;process->Cpu=process->Gpu=100;process->WorkingSet=20'000'000'000ULL;
        }
        sample.Helpy.PrivateBytes=helpy;sample.Game.PrivateBytes=game;
        return sample;
    };
    Settings off;
    assert(!off.Resources);
    Resources quiet;
    for(int t=0;t<=240;t+=5)assert(quiet.Review(sampleAt(t,t*limit,t*limit),off).empty());
    Settings early;early.Resources=true;early.StartupAlerts=true;
    constexpr auto growth=Diagnostics::Id::ProcessMemoryGrowth;
    assert(Diagnostics::Get(growth).Severity=="warning");
    {Resources policy;
        // High flat readings, combined growth and exactly 1.5 GB per process stay quiet.
        for(int t=0;t<=60;t+=5){
            const auto delta=t==60?limit:0;
            assert(policy.Review(sampleAt(t,10*limit+delta,12*limit+delta),early).empty());
        }
        const auto first=policy.Review(sampleAt(65,11*limit+1,13*limit),early);
        assert(first.size()==1&&Has(first,growth)&&first[0].Message.starts_with("Helpy"));
        const auto second=policy.Review(sampleAt(70,12*limit,13*limit+1),early);
        assert(second.size()==1&&Has(second,growth)&&second[0].Message.starts_with("Dragonwilds"));
        for(int t=75;t<665;t+=5)assert(policy.Review(sampleAt(t,t*limit,t*limit),early).empty());
        const auto again=policy.Review(sampleAt(665,665*limit,665*limit),early);
        assert(again.size()==1&&again[0].Message.starts_with("Helpy"));
    }
    {Resources policy;DiagnosticToastFeed::Feed feed;
        for(auto code:{"RS-PERF-001","RS-PERF-002","RS-PERF-003","RS-PERF-004"})
            feed.Accept(LiveLog::Parse(std::string("[RuneSchema] [warning] [")+code+"] old entry"),{});
        feed.Accept(LiveLog::Parse("[RuneSchema] [info] [RS-PERF-005] old growth"),{});
        assert(feed.Visible().empty());
        for(int t=0;t<60;t+=5)assert(policy.Review(sampleAt(t,1,1),early).empty());
        const auto both=policy.Review(sampleAt(60,limit+2,limit+2),early);
        assert(both.size()==2);
        for(const auto& event:both)feed.Accept(LiveLog::Parse("[RuneSchema] [warning] [RS-PERF-005] "+event.Message),{});
        assert(feed.Visible().size()==2&&feed.Visible()[0].Severity==LiveLog::Level::Warning);
    }
    {Resources policy;
        // Sample jitter must not inflate a minute with extra seconds of growth.
        for(int t=0;t<=55;t+=5)assert(policy.Review(sampleAt(t,t*25'000'000ULL,0),early).empty());
        assert(policy.Review(sampleAt(61,61*25'000'000ULL,0),early).empty());
        assert(Has(policy.Review(sampleAt(66,66*25'000'000ULL+1,0),early),growth));
    }
    {Resources policy;Settings defaults;defaults.Resources=true;
        for(int t=0;t<180;t+=5)assert(policy.Review(sampleAt(t,t<115?1:2*limit,1),defaults).empty());
        assert(Has(policy.Review(sampleAt(180,4*limit,1),defaults),growth));
        assert(policy.Review(sampleAt(205,1,3*limit),defaults).empty());
        for(int t=210;t<265;t+=5)assert(policy.Review(sampleAt(t,1,3*limit),defaults).empty());
        assert(Has(policy.Review(sampleAt(265,1,5*limit),defaults),growth));
    }
    for(int reset=0;reset<5;++reset){
        Resources policy;Settings settings=early;
        for(int t=0;t<60;t+=5)assert(policy.Review(sampleAt(t,1,1),settings).empty());
        auto sample=sampleAt(60,2*limit,2*limit);
        if(reset==0)sample.Game.Created++;
        if(reset==1)sample.Game.Pid++;
        if(reset==2)sample.Game.PrivateBytes.reset();
        if(reset==3)settings.Resources=false;
        if(reset==4)sample.At=10;
        const auto events=policy.Review(sample,settings);
        if(reset<3)assert(events.size()==1&&events[0].Message.starts_with("Helpy"));
        else assert(events.empty());
        assert(policy.Review(sampleAt(65,1,3*limit),early).empty());
    }
    {LuaActivity lua;lua.Add("External",false,"External label");lua.Add("Companion",true);Settings settings;settings.LuaMessages=10;lua.Review(0,settings);
        for(unsigned i=0;i<12;++i)assert(!lua.Observe("[Lua] [External label] sample",1));lua.Slow(4);
        auto events=lua.Review(5,settings);assert(Has(events,Diagnostics::Id::LuaLogActivity)&&Has(events,Diagnostics::Id::LuaActivityOverlap));assert(lua.Status("External")=="High log activity observed");
        for(unsigned i=0;i<12;++i)lua.Observe("[Lua] [External] sample",6);assert(lua.Review(10,settings).empty());
        assert(!lua.Observe("[Lua] [Companion] Lua error: prior startup",11,false));assert(lua.Status("Companion")=="Error reported in log");
        const auto failure=lua.Observe("[RuneSchema][UE4SS][LUA-FAILED] 'Companion': failure",12);assert(failure&&failure->Code==Diagnostics::Id::LuaCompanionError);
        assert(!lua.Observe("[Lua] [Unknown] Lua error",13));assert(!lua.Observe(std::string(16385,'x'),14));
        LuaActivity ambiguous;ambiguous.Add("First",false,"Shared label");ambiguous.Add("Second",false,"Shared label");assert(!ambiguous.Observe("[Shared label] Lua error",0));assert(ambiguous.Status("First")=="Not observed");
        settings.UE4SS=false;assert(lua.Review(20,settings).empty());
    }
    assert(!WindowsResourceSample::Cpu(20,10,1,8));assert(!WindowsResourceSample::Cpu(0,10,0,8));assert(std::abs(*WindowsResourceSample::Cpu(0,40000000,1,8)-50)<.00001);
    assert(WindowsResourceSample::GpuPid(L"pid_42_luid_0x00000000_0x01_eng_0_engtype_3D")==42);assert(WindowsResourceSample::GpuPid(L"pid_420_luid_0")==420);
    assert(!WindowsResourceSample::GpuPid(L"pid_4294967296_luid_0")&&!WindowsResourceSample::GpuPid(L"pid__luid_0")&&!WindowsResourceSample::GpuPid(L"other"));
    DWORD before=0,after=0;assert(GetProcessHandleCount(GetCurrentProcess(),&before));
    for(unsigned i=0;i<20;++i){WindowsResourceSample::Sampler sampler;const auto sample=sampler.Read(0,false);assert(sample.Helpy.Pid==GetCurrentProcessId()&&sample.Helpy.WorkingSet&&sample.Helpy.PrivateBytes&&!sample.Helpy.Cpu&&!sample.Helpy.Gpu);}
    assert(GetProcessHandleCount(GetCurrentProcess(),&after)&&after<=before+2);
}
