#include "Runtime/BuildingPolicy/AdapterState.h"
#include "Runtime/BuildingPolicy/PlacementTrace.h"
#include <cassert>
#include <stdexcept>
#include <string>

int main(){
    using namespace PS::Buildings::PlacementTrace;
    static_assert(Reason(0)==L"Valid"&&Reason(1)==L"Overlapping"&&Reason(2)==L"Floating");
    static_assert(Reason(7)==L"WrongPhysicalSurface"&&Reason(9)==L"InsideProtectedArea");
    static_assert(Reason(12)==L"InsideBlockedRegion"&&Reason(13)==L"None");
    static_assert(Reason(14)==L"Unknown"&&Reason(255)==L"Unknown");
    Budget checks,successes;
    for(unsigned i=0;i<12;++i)assert(checks.Take(i));
    assert(!checks.Take(9999)&&successes.Take(9999)&&checks.Take(10000));
    assert(checks.Take(10)); // Timer reset.

    PS::Buildings::AdapterState support,farm,otherWorld;
    unsigned supportCalls=0,farmCalls=0,reports=0,effects=0,otherCalls=0;
    const auto report=[&](const char* message){assert(std::string(message)=="unsupported native contract");++reports;};
    for(unsigned tick=0;tick<10000;++tick){
        support.Update([&]{++supportCalls;throw std::runtime_error("unsupported native contract");},report);
        farm.Update([&]{++farmCalls;throw std::runtime_error("unsupported native contract");},report);
        ++effects;
        otherWorld.Update([&]{++otherCalls;},report);
    }
    assert(support.Unavailable&&farm.Unavailable&&!otherWorld.Unavailable);
    assert(supportCalls==1&&farmCalls==1&&reports==2&&effects==10000&&otherCalls==10000);
    support={};support.Update([&]{++supportCalls;},report);
    assert(supportCalls==2&&!support.Unavailable&&reports==2);
    PS::Buildings::AdapterState freshWorld;
    freshWorld.Update([&]{++farmCalls;},report);
    assert(farmCalls==2&&!freshWorld.Unavailable);
    PS::Buildings::AdapterState pending;bool ready=false;unsigned bindings=0;
    const auto bind=[&]{if(!ready)return;++bindings;};
    pending.Update(bind,report);assert(!pending.Unavailable&&bindings==0);
    ready=true;pending.Update(bind,report);assert(!pending.Unavailable&&bindings==1);
}
