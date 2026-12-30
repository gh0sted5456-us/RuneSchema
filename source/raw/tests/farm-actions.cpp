#include "Runtime/BuildingPolicy/FarmActions.h"
#include <cassert>
#include <string>
using namespace PS::Buildings;
using namespace PS::Buildings::FarmActions;
template<class F>std::string Reason(F work){try{work();}catch(const Refused& reason){return reason.what();}return {};}
int main(){
 const auto read=Parse("Read 4968");assert(read.op==Op::Read&&read.plot==4968&&!read.water);
 const auto rain=Parse("Water 1099511627775");assert(rain.op==Op::Water&&rain.plot==1099511627775ull&&!rain.water);
 assert(Parse("Water 4968 1").water==1);
 const auto till=Parse("Till 4968");assert(till.op==Op::Till&&till.plot==4968&&!till.water&&!till.plant&&!till.compost);
 const auto seed=Parse("Plant 4968 300");assert(seed.op==Op::Plant&&seed.plant==300);
 const auto feed=Parse("Compost 4968");assert(feed.op==Op::Compost&&!feed.compost);assert(Parse("Compost 4968 2").compost==2);
 for(auto* text:{"Till 4968 5","Plant 4968","Plant 4968 2 1","Compost 4968 1 50","Harvest 4968 1","Cure 4968 true","Heal 4968","Harvest"})assert(Reason([&]{Parse(text);})=="unknown farm request");
 const auto pick=Parse("Harvest 4968");assert(pick.op==Op::Harvest&&pick.plot==4968);
 const auto cure=Parse("Cure 4968");assert(cure.op==Op::Cure&&cure.plot==4968);
 for(auto* text:{"Plant 1 65536","Plant 1 -1","Plant 1 a"})assert(Reason([&]{Parse(text);})=="that plant does not exist");
 for(auto* text:{"Compost 1 256","Compost 1 x"})assert(Reason([&]{Parse(text);})=="that compost level does not exist");
 for(auto* text:{"","Read","water 4968","Read 4968 1","Water 4968 1 1","Water  4968"," Read 4968"})assert(!Reason([&]{Parse(text);}).empty());
 for(auto* text:{"Read 0","Read -1","Read 4968x","Read 1.5","Read 0x10","Read 18446744073709551616","Water "})assert(Reason([&]{Parse(text);})=="the plot id must be a whole number above 0");
 for(auto* text:{"Water 1 256","Water 1 -1","Water 1 a","Water 1 "})assert(Reason([&]{Parse(text);})=="that water type does not exist");

 constexpr WaterRules rules{2,50,3};constexpr unsigned char clean=1;
 // Dry tilled soil, a growing plant and a diseased plant take water; the default is the game's rain water.
 for(const int number:{0,1,4}){const auto stage=static_cast<unsigned char>(number);
  assert(ChooseWater({stage,0,0},rules,{})==2);
  assert(ChooseWater({stage,0,0},rules,clean)==1);
  assert(ChooseWater({stage,1,49},rules,{})==2); // A half-watered plot is filled up.
  assert(Reason([&]{ChooseWater({stage,1,50},rules,clean);})=="this plot is already watered");
  assert(Reason([&]{ChooseWater({stage,2,255},rules,{});})=="this plot is already watered");
 }
 assert(ChooseWater({0,0,50},rules,{})==2); // Progress without a water type is not water.
 assert(Reason([&]{ChooseWater({2,0,0},rules,{});})=="this plot cannot be watered now: Harvestable");
 assert(Reason([&]{ChooseWater({3,0,0},rules,{});})=="this plot cannot be watered now: Weeds");
 assert(Reason([&]{ChooseWater({5,0,0},rules,{});})=="this plot cannot be watered now: Dead");
 assert(Reason([&]{ChooseWater({6,0,0},rules,{});})=="this plot cannot be watered now: Unknown");
 for(int wanted:{0,3,255})assert(Reason([&]{ChooseWater({1,0,0},rules,static_cast<unsigned char>(wanted));})=="that water type does not exist");

 // Till: weeds and dead plants only, and exactly the charges still missing.
 for(const int number:{3,5}){const auto stage=static_cast<unsigned char>(number);assert(ChooseTill(stage,0,5)==5&&ChooseTill(stage,3,5)==2&&ChooseTill(stage,254,255)==1);}
 assert(Reason([&]{ChooseTill(0,0,5);})=="this plot is already tilled");
 assert(Reason([&]{ChooseTill(1,0,5);})=="this plot cannot be tilled now: Planted");
 assert(Reason([&]{ChooseTill(2,0,5);})=="this plot cannot be tilled now: Harvestable");
 assert(Reason([&]{ChooseTill(4,0,5);})=="this plot cannot be tilled now: Diseased");
 for(const int needed:{0,5}){bool fault=false;try{ChooseTill(3,5,static_cast<unsigned char>(needed));}catch(const Refused&){assert(false);}catch(const std::runtime_error&){fault=true;}assert(fault);}
 CheckPlant(0);
 for(const int stage:{1,2,3,4,5})assert(Reason([&]{CheckPlant(static_cast<unsigned char>(stage));}).starts_with("this plot cannot be planted now: "));
 // Harvest takes ripe plots only, cure takes sick ones only.
 CheckHarvest(2);CheckCure(4);
 for(const int stage:{0,1,3,4,5})assert(Reason([&]{CheckHarvest(static_cast<unsigned char>(stage));}).starts_with("this plot cannot be harvested now: "));
 for(const int stage:{0,1,2,3,5})assert(Reason([&]{CheckCure(static_cast<unsigned char>(stage));}).starts_with("this plot is not diseased: "));
 constexpr CompostRules soil{50,4};
 for(const int number:{0,1,4}){const auto stage=static_cast<unsigned char>(number);
  const auto plain=ChooseCompost({stage,0,0},soil,{});assert(plain.level==1&&plain.charges==50);
  const auto rest=ChooseCompost({stage,2,20},soil,clean+1);assert(rest.level==2&&rest.charges==30);
  assert(Reason([&]{ChooseCompost({stage,1,50},soil,{});})=="this plot is already composted");
  assert(Reason([&]{ChooseCompost({stage,1,10},soil,clean+1);})=="another compost level was already started on this plot");
 }
 for(const int stage:{2,3,5})assert(Reason([&]{ChooseCompost({static_cast<unsigned char>(stage),0,0},soil,{});}).starts_with("this plot cannot be composted now: "));
 for(int wanted:{0,4,255})assert(Reason([&]{ChooseCompost({1,0,0},soil,static_cast<unsigned char>(wanted));})=="that compost level does not exist");

 AdapterState state;unsigned calls=0,reports=0;
 const auto report=[&](const char* message){assert(std::string(message)=="layout differs");++reports;};
 assert(Answer(state,[&]{++calls;return std::string();},report)=="ok");
 assert(Answer(state,[&]{++calls;return std::string("Stage=Idle");},report)=="ok Stage=Idle");
 // A refusal is an answer, not a fault: the next call still works.
 assert(Answer(state,[&]()->std::string{++calls;throw Refused("there is no plot with this id");},report)=="no there is no plot with this id");
 assert(!state.Unavailable&&reports==0&&calls==3);
 // A mismatch turns the call off with one report and never tries again.
 for(int i=0;i<100;++i)assert(Answer(state,[&]()->std::string{++calls;throw std::runtime_error("layout differs");},report)=="no this farm call is unavailable in this game version");
 assert(state.Unavailable&&reports==1&&calls==4);
}
