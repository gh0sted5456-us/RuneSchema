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
 Gate g;
 auto t=Gate::Clock::time_point{};
 assert(g.Step(t,true,{})==A::Idle);
 assert(Gate::ValidToken(L"1234567890abcdef1234567890abcdef"));
 assert(!Gate::ValidToken(L"1234567890abcdef1234567890abcdeg"));
 assert(!Gate::ValidToken(L""));
 assert(Gate::Owner("OuterIsles") && Gate::Owner("outerisles") && !Gate::Owner("OuterIslesNorth"));
 assert(!Gate::Owner("Other"));
 g.Begin(t);
 g.sites.resize(8);
 assert(g.Step(t,true,{})==A::Wait && !g.cursor && !g.Passed());
 g.sites.resize(9);
 for(int i=0;i<9;++i)assert(g.Step(t+i*100ms,true,{})==A::Wait);
 assert(g.Passed()==9 && !g.cursor);
 assert(g.Step(t+1s,false,"hidden")==A::Wait && !g.cursor && !g.Passed());
 for(int i=0;i<8;++i)assert(g.Step(t+2s,true,{})==A::Wait);
 g.Invalidate();
 assert(!g.cursor && !g.Passed() && g.sites.empty());
 g.sites.resize(9);
 for(int i=0;i<18;++i)assert(g.Step(t+3s,true,{})==A::Wait);
 for(int i=0;i<9;++i)assert(g.Step(t+3749ms,true,{})==A::Wait);
 for(int i=0;i<9;++i)assert(g.Step(t+3750ms,true,{})==(i==8?A::Release:A::Wait));
 assert(g.Step(t+5s,true,{})==A::Idle);
 g.Begin(t);
 g.Invalidate();
 assert(g.Step(t+150s,false,"hidden")==A::Expired);
 assert(g.Step(t+151s,true,{})==A::Idle);
 // Starve each site in turn. The other eight must keep passing, even if
 // the very first landing fails each time. Recheck them on recovery.
 for(size_t bad=0;bad<Gate::count;++bad){
     Gate trial;
     trial.Begin(t);
     trial.sites.resize(Gate::count);
     const std::string name=Gate::expected[bad];
     for(int i=0;i<45;++i) {
         assert(trial.cursor==i%9);
         const bool fail=i>=9 && trial.cursor==bad;
         assert(trial.Step(t+i*100ms,true,fail ? name : "")==A::Wait);
         if(i==26) {
             assert(trial.Passed()==8 && trial.Progress().find(name)!=std::string::npos);
             for(size_t j=0;j<9;++j) assert(trial.landings[j].confirmed==(j!=bad));
         }
     }
     for(int i=45;i<63;++i)
         assert(trial.Step(t+i*100ms,true,{})==(i==62?A::Release:A::Wait));
     assert(trial.Progress()=="9/9 passed");
 }
 // A spot becoming unsafe on the last sample blocks release. Alternating
 // failures must never be combined into a misleading all-clear.
 g.Begin(t);
 g.sites.resize(9);
 for(int i=0;i<900;++i) {
     const int bad=(i/9)%2 ? 8 : 0;
     assert(g.Step(t+i*100ms,true,i>=9 && i%9==bad?"ground":"")==A::Wait);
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
