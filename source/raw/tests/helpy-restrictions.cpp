#include "Generator/ToolRequest.h"
#include "Runtime/HelpyRestrictions.h"
#include <iostream>
using namespace PS::HonestPlay;
static void Check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
static bool Allowed(uint32_t bits,const std::string* player=nullptr){
    try{Require(bits,player);return true;}catch(const std::runtime_error&){return false;}
}
int main(int argc,char** argv){
    Check(argc==2,"missing provider path");
    const auto path=std::filesystem::absolute(argv[1]);
    const auto root=path.parent_path().parent_path().parent_path()/"RuneSchema";
    Configure(root);
    Check(!LocalMask()&&Allowed(All),"no provider must preserve existing access");
    auto dll=LoadLibraryW(path.c_str());
    Check(dll!=nullptr,"fixture load failed");
    const auto set=reinterpret_cast<void(*)(uint32_t)>(GetProcAddress(dll,"SetTestMask"));
    Check(set!=nullptr,"no fixture control");
    const std::string guest="Guest",admin="Allowed",missing="",longName(128,'A'),invalid("A\0B",3);
    for(uint32_t mask=0;mask<=All;++mask){
        set(mask);
        DisplayMask=LocalMask();
        Check(DisplayMask==mask,"display mask lost bits");
        for(auto& rule:Rules){
            Check(Allowed(rule.Bit)==!(rule.Bit&mask),"wrong per-action policy");
            Check(!!Blocked(rule.Bit)==!!(rule.Bit&mask),"incorrect desktop state");
            Check(!Allowed(rule.Bit,&guest)&&Allowed(rule.Bit,&admin),"remote versus local decision");
        }
        Check(Allowed(Required("GiveItems",true))==!(mask&(Vault|Delivery)),"withdrawals require both");
        Check(Allowed(Required("GiveItems"))==!(mask&Delivery),"ordinary cart checks only delivery");
    }
    Check(Required("MapTeleport")==Teleport&&Required("VaultTakeItem")==Vault&&
          Required("GiveItem")==Delivery&&Required("CreateClone",false,false)==0&&
          Required("Spawn")==Cheats&&Required("SetSkillLevel")==Cheats,"routing mismatch");
    for(auto action:{"MapSnapshot","MapProbe","InspectPlayerInventory","Players","UnlockMovement","ResetGround","HelpyRemoteAccess"})
        Check(!Required(action),"read or safety action incorrectly denied");
    set(0);
    Check(!Allowed(Delivery,&missing)&&!Allowed(Delivery,&longName)&&!Allowed(Delivery,&invalid),
          "invalid remote must not get local admin rights");
    using Box=PS::SpawnToolRequests;
    Box::Available=true;
    auto submit=[](){return Box::TrySubmit({{"Action","GiveItems"},{"_Source","Allowed"}},[]{Require(Delivery);});};
    Check(submit()&&!Box::Take(),"cannot discard queued policy");
    Check(!Box::TrySubmit({{"Action","MapSnapshot"}}),"guard cannot be replaced");
    set(Delivery);DisplayMask=0;
    std::function<void()> guard;
    Check(Box::Take(&guard).has_value()&&guard,"queued guard lost");
    bool denied=false;
    try{guard();}catch(const std::runtime_error&){denied=true;}
    Check(denied,"relock before execution must supersede the displayed mask");
    Box::Clear();Check(submit(),"second submit");Box::Clear();
    Check(Box::TrySubmit({{"Action","MapSnapshot"}})&&Box::Take(&guard)&&!guard,"stale guard across world switch");
    FreeLibrary(dll);
    Check(!LocalMask()&&Allowed(All),"module not released or pointer cached after unload");
    std::cout<<"All 64 masks, queue, identity and reload checks passed\n";
}
