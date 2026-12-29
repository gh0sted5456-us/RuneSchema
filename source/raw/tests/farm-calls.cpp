#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Runtime/BuildingPolicy/FarmCalls.h"
#include <cassert>
#include <functional>
#include <string>
#include <vector>
using namespace PS::Buildings::FarmCalls;
template<class F>std::string Reason(F work){try{work();}catch(const std::runtime_error& reason){return reason.what();}return {};}

constexpr Layout At{8,12,13,11,15,16,32,50,384,294,293};
constexpr uintptr_t Name=0x9000,Helper=0x7000;
Step Push(){Step s;s.stack=8;return s;}
Step Frame(unsigned bytes){Step s;s.stack=bytes;return s;}
Step Store(int offset,unsigned size,Place base=Place::Other){Step s;s.store={base,offset,size};return s;}
Step Load(int offset,unsigned size){Step s;s.load={Place::Other,offset,size};return s;}
Step Narrow(unsigned r8,unsigned r9){Step s;s.narrow8=r8;s.narrow9=r9;return s;}
Step Text(uintptr_t text){Step s;s.text=text;return s;}
Step Call(uintptr_t target){Step s;s.call=target;return s;}
Step Instigator(int offset){Step s;s.toRcx=true;s.load={Place::Stack,offset,8};return s;}
std::vector<Step> Lay(std::vector<Step> steps){uintptr_t at=0x1000;for(auto& s:steps){s.address=at;s.length=4;at+=4;}return steps;}
// Invented steps with the same facts the checks look for. They are not the game's code.
std::vector<Step> Till(){auto save=Store(56,8,Place::Stack);save.fromR9=true;return {Push(),Frame(96),save,Narrow(1,0),Load(294,1),Store(16,1),Store(13,1),Store(12,1),Store(8,2),Text(Name),Call(0x6000),Instigator(56),Call(Helper)};}
std::vector<Step> Plant(){return {Push(),Push(),Frame(64),Narrow(2,1),Load(384,8),Load(392,4),Store(12,2),Store(8,2),Store(32,4),Store(50,1),Text(Name),Call(0x6000),Instigator(0x78),Call(Helper)};}
std::vector<Step> Compost(){return {Push(),Frame(64),Narrow(0,1),Narrow(1,0),Load(293,1),Store(11,1),Store(15,1),Text(Name),Call(0x6000),Instigator(0x70),Call(Helper)};}

int main(){
 const auto check=[](Kind kind,std::vector<Step> steps){return Verify(kind,Lay(std::move(steps)),Name,At);};
 const std::function<std::vector<Step>()> shapes[]={Till,Plant,Compost};
 const Kind kinds[]={Kind::Till,Kind::Plant,Kind::Compost};
 for(int i=0;i<3;++i)assert(check(kinds[i],shapes[i]())==Helper);
 // A function never passes as another one.
 for(int i=0;i<3;++i)for(int j=0;j<3;++j)if(i!=j)assert(!Reason([&]{check(kinds[i],shapes[j]());}).empty());
 // Every step matters.
 for(int i=0;i<3;++i){const auto whole=shapes[i]();for(size_t gone=0;gone<whole.size();++gone){
  if(i==0&&gone<2)continue; // Till keeps its instigator in a register, so its frame size is free.
  auto steps=whole;steps.erase(steps.begin()+gone);assert(!Reason([&]{check(kinds[i],steps);}).empty());
 }}
 auto extra=Plant();extra.push_back(Text(Name));extra.insert(extra.begin()+10,Text(Name));
 assert(Reason([&]{check(Kind::Plant,extra);})=="TryPlantSeed_Server has more than one match");
 auto moved=Compost();moved[9]=Instigator(0x68);
 assert(Reason([&]{check(Kind::Compost,moved);})=="TryFertilizePlot_Server uses its instigator differently");
 auto wide=Plant();wide[3]=Narrow(1,1);
 assert(Reason([&]{check(Kind::Plant,wide);})=="TryPlantSeed_Server takes other arguments");

 // Null is only passed on when the helper tests it before any use.
 Step test;test.nullCheckRcx=true;Step use;use.load={Place::Rcx,8,4};
 assert(SkipsNull({Load(0,8),test,use})&&!SkipsNull({use,test})&&!SkipsNull({Call(1),test})&&!SkipsNull({Load(0,8)}));

 // Anchors: one whole text and one instruction loading it.
 const auto image=[](const std::string& texts,std::vector<uint32_t> targets){
  static std::vector<std::vector<unsigned char>> keep;Image result;
  keep.emplace_back(texts.begin(),texts.end());result.constants.push_back({0x2000,keep.back()});
  std::vector<unsigned char> code(8,0x90);for(auto target:targets){const auto offset=int32_t(target-(0x1000+uint32_t(code.size())+7));code.insert(code.end(),{0x48,0x8d,0x15});for(int i=0;i<4;++i)code.push_back(static_cast<unsigned char>(uint32_t(offset)>>(8*i)));code.push_back(0x90);}
  keep.push_back(std::move(code));result.code.push_back({0x1000,keep.back()});return result;
 };
 const std::string zero(1,'\0');std::string texts=zero;uint32_t where[3];
 for(int i=0;i<3;++i){where[i]=0x2000+uint32_t(texts.size());texts+=std::string(Names[i])+zero;}
 auto anchors=FindAnchors(image(texts,{where[0],where[1],where[2]}));
 for(int i=0;i<3;++i)assert(Use(kinds[i],anchors[i])==0x1008u+uint32_t(i)*8);
 anchors=FindAnchors(image(texts,{where[0],where[0],where[2]}));
 assert(Reason([&]{Use(Kind::Till,anchors[0]);})=="TryTillPlot_Server has more than one match");
 assert(Reason([&]{Use(Kind::Plant,anchors[1]);})=="TryPlantSeed_Server has no code");
 assert(Use(Kind::Compost,anchors[2])==0x1018);
 anchors=FindAnchors(image(texts+std::string(Names[1])+zero,{where[0],where[1],where[2]}));
 assert(Reason([&]{Use(Kind::Plant,anchors[1]);})=="TryPlantSeed_Server has more than one match"&&Use(Kind::Till,anchors[0])==0x1008);
 // A longer name around the text is another text.
 anchors=FindAnchors(image(zero+"x"+std::string(Names[0])+zero+std::string(Names[1])+"2"+zero,{0x2002}));
 assert(Reason([&]{Use(Kind::Till,anchors[0]);})=="TryTillPlot_Server was not found"&&!anchors[1].texts);
}
