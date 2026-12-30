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

constexpr Layout At{8,12,13,11,15,16,32,50,384,294,293,49,120,152,168,544};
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

// Harvest and cure keep the instigator in registers and stack places, so these steps name registers.
constexpr unsigned char Rbx=4,Rsi=7;
constexpr uintptr_t Seeds=0x8000;
Step Copy(unsigned char to,unsigned char from){Step s;s.to=to;s.from=from;return s;}
Step Link(long long frame){Step s;s.to=Rbp;s.framed=true;s.frame=frame;return s;}
Step Save(unsigned char from,unsigned char base,int offset){Step s;s.from=from;s.store={base==Rsp?Place::Stack:Place::Other,offset,8,base};return s;}
Step Take(unsigned char to,unsigned char base,int offset,unsigned size=8){Step s;s.to=to;s.load={base==Rsp?Place::Stack:Place::Other,offset,size,base};return s;}
Step Test(unsigned char reg){Step s;s.tested=reg;return s;}
Step Skip(uintptr_t to){Step s;s.jump=to;return s;}
Step Leave(uintptr_t to=0){Step s;s.jump=to;s.leaves=true;return s;}
Step Multiplier(){Step s;s.fromXmm2=true;return s;}
Step Flag(){Step s;s.fromR8b=true;s.store={Place::Stack,0x18,1,Rsp};return s;}
constexpr uintptr_t Line(int step){return 0x1000+uintptr_t(step)*4;}
std::vector<Step> Harvest(){return {
 Push(),Link(-0x100),Frame(0x180),Copy(Rbx,R9),Multiplier(),Save(Rbx,Rbp,-0x50),Take(Rsi,Rbp,0x138),Load(12,1),Load(13,1),Load(152,4),Load(168,8),Take(0,Rbp,0x140,1), // 0 to 11
 Take(Rcx,Rbp,-0x50),Call(Seeds),Text(Name),Call(0x6000),Take(Rsi,Rbp,-0x50),Copy(Rcx,Rsi),Call(Helper), // 12 to 18
 Load(544,1),Store(12,1),Store(13,1),Store(8,2),Store(11,1),Store(15,1),Store(32,4),Store(49,1),           // 19 to 26
 Take(0,Rbp,0x130,1),Skip(Line(31)),Take(Rbx,Rsi,0x15e8),Call(0x6100),Copy(Rdx,Rsi),Call(0x6200),Leave()};} // 27 to 33
std::vector<Step> Cure(){return {
 Save(R9,Rsp,0x20),Flag(),Push(),Copy(Rbp,Rsp),Frame(0x70),Copy(Rsi,R9),Load(12,1),                       // 0 to 6
 Take(0,Rbp,0x20,1),Skip(Line(14)),Take(Rcx,Rsi,8),Copy(Rcx,Rsi),Call(0x6100),Take(Rsi,Rbp,0x28),Call(0x6200), // 7 to 13
 Load(13,1),Text(Name),Call(0x6000),Copy(Rcx,Rsi),Call(Helper),Load(128,4),Store(12,1),Leave()};}            // 14 to 21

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


 // Harvest and cure.
 const auto guarded=[](Kind kind,std::vector<Step> steps){for(auto& s:steps)if(s.to==Rbp&&s.from==Rsp)s.framed=true;return VerifyGuarded(kind,Lay(std::move(steps)),Name,At);};
 {const auto found=guarded(Kind::Harvest,Harvest());assert(found.xp==Helper&&found.seeds==Seeds);}
 {const auto found=guarded(Kind::Cure,Cure());assert(found.xp==Helper&&!found.seeds);}
 assert(!Reason([&]{guarded(Kind::Cure,Harvest());}).empty()&&!Reason([&]{guarded(Kind::Harvest,Cure());}).empty());
 for(auto kind:{Kind::Harvest,Kind::Cure}){
  const auto whole=kind==Kind::Harvest?Harvest():Cure();
  // A step that does nothing in place of a needed one turns the call off.
  for(int gone:kind==Kind::Harvest?std::vector<int>{1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28}:std::vector<int>{1,3,5,6,7,8,14,15,16,17,18,19,20}){
   auto steps=whole;steps[gone]=Step{};assert(!Reason([&]{guarded(kind,steps);}).empty());
  }
 }
 const auto changed=[&](Kind kind,int line,Step step){auto steps=kind==Kind::Harvest?Harvest():Cure();steps[line]=step;return Reason([&]{guarded(kind,steps);});};
 assert(changed(Kind::Harvest,33,Take(0,Rbp,0x148))=="TryHarvest_Server takes other arguments");        // An eighth argument.
 assert(changed(Kind::Harvest,33,Take(0,Rdx,8)).empty());                                              // A call has overwritten rdx by then.
 assert(changed(Kind::Harvest,33,Take(0,Rbx,8))=="TryHarvest_Server uses its instigator differently"); // Rbx still holds it when the guarded part is skipped.
 assert(changed(Kind::Harvest,33,Take(0,Rsi,8))=="TryHarvest_Server uses its instigator differently"); // Read outside the guarded part.
 assert(changed(Kind::Harvest,26,Text(Name))=="TryHarvest_Server has more than one match");
 assert(changed(Kind::Cure,14,Call(0x6300))=="TryHealDisease_Server writes other plot fields");
 {auto steps=Cure();steps.insert(steps.begin()+15,Call(0x6300));assert(Reason([&]{guarded(Kind::Cure,steps);})=="TryHealDisease_Server uses its instigator differently");} // Work before the healing.
 assert(changed(Kind::Cure,8,Skip(Line(2)))=="TryHealDisease_Server uses its instigator differently");

 // A helper accepts null when it, or the function it passes the pointer to, tests it first.
 const auto accepts=[](std::map<uintptr_t,std::vector<Step>> program){for(auto& [at,steps]:program){auto here=at;for(auto& s:steps){s.address=here;here+=4;}}return AcceptsNull([&](uintptr_t at){return program.at(at);},0x1000);};
 assert(accepts({{0x1000,{Copy(Rbx,Rcx),Test(Rbx),Take(Rsi,Rbx,8)}}}));
 assert(!accepts({{0x1000,{Copy(Rbx,Rcx),Take(Rsi,Rbx,8),Test(Rbx)}}}));
 assert(accepts({{0x1000,{Copy(Rbx,Rcx),Call(0x2000),Copy(Rcx,Rbx),Leave(0x3000)}},{0x2000,{Test(Rcx)}},{0x3000,{Test(Rcx)}}}));
 assert(!accepts({{0x1000,{Copy(Rbx,Rcx),Call(0x2000),Copy(Rcx,Rbx),Leave(0x3000)}},{0x2000,{Test(Rcx)}},{0x3000,{Take(Rsi,Rcx,8)}}}));
 assert(!accepts({{0x1000,{Call(1)}}})); // Handed to an unknown function.
 // The pointer is still followed after an early return that a jump went around.
 assert(!accepts({{0x1000,{Copy(Rbx,Rcx),Skip(0x1010),Copy(Rbx,Rsi),Leave(),Take(Rsi,Rbx,8)}}}));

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
 const std::string zero(1,'\0');std::string texts=zero;uint32_t where[Names.size()];
 for(size_t i=0;i<Names.size();++i){where[i]=0x2000+uint32_t(texts.size());texts+=std::string(Names[i])+zero;}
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
