#include "Core/WorldEffectRules.h"
#include "Core/WorldPolicyActivity.h"
#include <set>
#include <iostream>
namespace W=PS::WorldEffectRules;
void Need(bool value){if(!value)throw std::runtime_error("world effect check failed");}
template<class F>void Reject(F run){try{run();}catch(const std::runtime_error&){return;}throw std::runtime_error("invalid effect accepted");}
static void ActivityChecks(){
    using namespace PS::Buildings;
    using Key=std::wstring_view;
    constexpr Key damage=L"RuneSchemaBlocksBuildingDamage",respawn=L"RuneSchemaResourceRespawnMultiplier";
    WorldPolicyActivity legacy;
    std::set<Key> seen;
    auto onlyDamage=WorldPolicyActivity::Sample([&](Key key){
        seen.insert(key);return key==damage;
    });
    Need(seen.size()==WorldPolicyActivity::keys.size()&&seen.size()==19);
    auto onlyResources=WorldPolicyActivity::Sample([&](Key key){return key==respawn;});
    auto off=WorldPolicyActivity::Sample([](Key){return false;});
    for(auto key:seen){
        Need(legacy.Allows(key)&&!off.Allows(key));
        Need(onlyDamage.Allows(key)==(key==damage));
        Need(onlyResources.Allows(key)==(key==respawn));
    }
    Need(off.Allows(L"RuneSchemaFutureV1Policy"));
    auto failed=WorldPolicyActivity::Sample([&](Key key){
        if(key==respawn)throw std::runtime_error("provider changed");return false;
    });
    for(auto key:seen)Need(failed.Allows(key));

    // Model two providers in one world. Disabled masks must not suppress a
    // different provider or trigger any per-piece capability queries.
    int samples=0,scans=0,restores=0,firstCalls=0,secondCalls=0;
    bool ownsFlags=false;
    auto update=[&](bool enabled,WorldPolicyActivity second){
        auto first=WorldPolicyActivity::Sample([&](Key key){++samples;return key==damage&&enabled;});
        const bool active=first.Allows(damage)||second.Allows(damage);
        if(!NeedsPolicyUpdate(active,ownsFlags))return;
        ++scans;
        for(int i=0;i<10000;++i){
            if(first.Allows(damage))++firstCalls;
            if(second.Allows(damage))++secondCalls;
        }
        if(ownsFlags&&!active)++restores;
        ownsFlags=active;
    };
    update(false,off);Need(!scans);
    update(true,onlyResources);Need(scans==1&&firstCalls==10000&&secondCalls==0);
    update(false,legacy);Need(scans==2&&secondCalls==10000&&!restores);
    update(false,off);Need(scans==3&&restores==1&&!ownsFlags);
    for(int i=0;i<20;++i)update(false,off);
    Need(scans==3&&restores==1&&samples==24*int(seen.size()));
    update(true,off);Need(scans==4&&firstCalls==20000&&ownsFlags);
}
int main(){
    ActivityChecks();
    Need(W::Scalar(1,4)==4&&W::Scalar(4,4)==4&&W::Scalar(4,2)==4);
    Need(W::Quantity(3,4)==12&&W::Quantity(3,1)==3&&W::Quantity(3,0)==0);
    Need(W::Quantity(1,1.5)==2&&W::Quantity(std::numeric_limits<int>::max(),1)==std::numeric_limits<int>::max());
    Reject([]{W::Scalar(1,-1);});Reject([]{W::Scalar(1,100001);});
    Reject([]{W::Scalar(1,std::numeric_limits<double>::quiet_NaN());});
    Reject([]{W::Quantity(std::numeric_limits<int>::max(),4);});
    Reject([]{W::Quantity(1,std::numeric_limits<double>::infinity());});
    std::cout<<"world-effect-rules: PASS\n";
}
