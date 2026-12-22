#include "../plugins/DedicatedAdmission.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <limits>
#include <iostream>
using namespace std::chrono_literals;
using Gate=RuneSchema::RegionBridge::AdmissionGate;
using A=Gate::Action;
int main(){
 constexpr size_t count=12;
 auto makeSites=[](size_t n){
     std::vector<Gate::Site> out;
     for(size_t i=0;i<n;++i)
         out.push_back({"Mod/Land"+std::to_string(i),{double(i),0.,0.},{i%2?"a":"b"}});
     return out;
 };
 Gate g;
 auto t=Gate::Clock::time_point{};
 assert(g.Step(t,true,{})==A::Idle);
 assert(Gate::ValidToken(L"1234567890abcdef1234567890abcdef"));
 assert(!Gate::ValidToken(L"1234567890abcdef1234567890abcdeg"));
 assert(!Gate::ValidToken(L""));
 // Includes previous and new pack sizes, many mods and the registry limit.
 for (size_t n:{1,9,12,13,65,256}) {
     Gate trial;
     trial.SetSites(makeSites(n));
     trial.Begin(t);
     for (size_t i=0;i<2*n;++i)
         assert(trial.Step(t+(i/n)*1s,true,{})==(i+1==2*n ? A::Release : A::Wait));
     assert(trial.Progress()==std::to_string(n)+"/"+std::to_string(n)+" passed");
 }
 g.Begin(t);
 assert(g.Step(t,true,{})==A::Wait && !g.cursor && !g.Passed());
 g.SetSites(makeSites(count));
 for(size_t i=0;i<count;++i)assert(g.Step(t+i*75ms,true,{})==A::Wait);
 assert(g.Passed()==count && !g.cursor);
 assert(g.Step(t+1s,false,"hidden")==A::Wait && !g.cursor && !g.Passed());
 for(size_t i=0;i<count-1;++i)assert(g.Step(t+2s,true,{})==A::Wait);
 g.Invalidate();
 assert(!g.cursor && !g.Passed() && g.sites.empty());
 g.SetSites(makeSites(count));
 for(size_t i=0;i<2*count;++i)assert(g.Step(t+3s,true,{})==A::Wait);
 for(size_t i=0;i<count;++i)assert(g.Step(t+3749ms,true,{})==A::Wait);
 for(size_t i=0;i<count;++i)assert(g.Step(t+3750ms,true,{})==(i+1==count?A::Release:A::Wait));
 assert(g.Step(t+5s,true,{})==A::Idle);
 g.Begin(t);
 g.Invalidate();
 assert(g.Step(t+150s,false,"hidden")==A::Expired);
 assert(g.Step(t+151s,true,{})==A::Idle);
 // Starve each site in turn. The other sites must keep passing, even if
 // the very first landing fails each time. Recheck them on recovery.
 for(size_t bad=0;bad<count;++bad){
     Gate trial;
     trial.Begin(t);
     trial.SetSites(makeSites(count));
     const std::string name=trial.sites[bad].key;
     for(size_t i=0;i<5*count;++i) {
         assert(trial.cursor==i%count);
         const bool fail=i>=count && trial.cursor==bad;
         assert(trial.Step(t+i*100ms,true,fail ? name : "")==A::Wait);
         if(i+1==3*count) {
             assert(trial.Passed()==count-1 && trial.Progress().find(name)!=std::string::npos);
             for(size_t j=0;j<count;++j) assert(trial.landings[j].confirmed==(j!=bad));
         }
     }
     for(size_t i=5*count;i<7*count;++i)
         assert(trial.Step(t+i*100ms,true,{})==(i+1==7*count?A::Release:A::Wait));
     assert(trial.Progress()=="12/12 passed");
 }
 // Losing one package resets only the landings that depend on it.
 g.SetSites(makeSites(count));
 g.Begin(t);
 for(size_t i=0;i<count;++i)assert(g.Step(t,true,{})==A::Wait);
 g.StreamLost("a");
 assert(g.Passed()==count/2);
 for(size_t i=0;i<count;++i)assert(g.Step(t+1s,true,{})==A::Wait);
 g.SetSites(makeSites(count));
 assert(g.Passed()==count);
 auto changed=makeSites(count);
 changed.back().packages.push_back("another");
 g.SetSites(changed);
 assert(!g.Passed() && !g.cursor);
 g.SetSites(makeSites(count));
 // A spot becoming unsafe on the last sample blocks release. Alternating
 // failures must never be combined into a misleading all-clear.
 g.Begin(t);
 g.SetSites(makeSites(count));
 for(size_t i=0;i<900;++i) {
     const size_t bad=(i/count)%2 ? count-1 : 0;
     assert(g.Step(t+i*100ms,true,i>=count && i%count==bad?"ground":"")==A::Wait);
 }
 assert(g.Step(t+150s,true,{})==A::Expired);
 assert(!Gate::Near({0,0,0},{0,0,66}));
 assert(!Gate::Near({0,0,0},{80,50,0}));
 assert(!Gate::Near({0,0,0},{0,0,std::numeric_limits<double>::quiet_NaN()}));
 assert(Gate::Near({0,0,0},{0,0,65}));
#ifdef _WIN32
 g.eventName=L"Local\\RuneSchema.Isles.Test."+std::to_wstring(GetCurrentProcessId());
 assert(!g.Signal());
 const auto signal=CreateEventW(nullptr,TRUE,FALSE,g.eventName.c_str());
 assert(signal && GetLastError()!=ERROR_ALREADY_EXISTS);
 assert(WaitForSingleObject(signal,0)==WAIT_TIMEOUT);
 assert(g.Signal());
 assert(WaitForSingleObject(signal,0)==WAIT_OBJECT_0);
 assert(!g.Signal()); // reject already signalled handles
 CloseHandle(signal);
 assert(!g.Signal());
#endif
 std::cout<<"Admission timer and projection checks passed\n";
}
