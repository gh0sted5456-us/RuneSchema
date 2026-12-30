#pragma once
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Finds the game's own till, plant, compost, harvest and cure functions. Reads the loaded program only; calls and changes nothing.
// Each function holds its own name as text once, and one instruction loads that text. Its arguments, the plot
// bytes it writes and its XP helper must then match too, or that call stays off.
namespace PS::Buildings::FarmCalls {
enum class Kind {Till,Plant,Compost,Harvest,Cure};
inline constexpr std::array<std::string_view,5> Names{"UFarmingSubsystem::TryTillPlot_Server","UFarmingSubsystem::TryPlantSeed_Server","UFarmingSubsystem::TryFertilizePlot_Server","UFarmingSubsystem::TryHarvest_Server","UFarmingSubsystem::TryHealDisease_Server"};
[[noreturn]] inline void Differs(Kind kind,const char* what){throw std::runtime_error(std::string(Names[size_t(kind)].substr(19))+" "+what);}

struct Section {uint32_t rva;std::span<const unsigned char> bytes;};
struct Image {const unsigned char* base=nullptr;uint32_t size=0;std::vector<Section> code,constants;};
inline Image Read(const void* module){
 Image image;image.base=static_cast<const unsigned char*>(module);
 const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
 if(!module||dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>4096)throw std::runtime_error("Farm program header differs");
 const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.base+dos->e_lfanew);
 if(nt->Signature!=IMAGE_NT_SIGNATURE||nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt->OptionalHeader.SizeOfImage>512u<<20||nt->FileHeader.NumberOfSections>96)throw std::runtime_error("Farm program header differs");
 image.size=nt->OptionalHeader.SizeOfImage;
 const auto* section=IMAGE_FIRST_SECTION(nt);
 for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i,++section){
  const auto flags=section->Characteristics;const auto size=section->Misc.VirtualSize;
  const bool executable=flags&IMAGE_SCN_MEM_EXECUTE;
  if((flags&IMAGE_SCN_MEM_WRITE)||!(flags&IMAGE_SCN_MEM_READ)||(executable&&!(flags&IMAGE_SCN_CNT_CODE))||section->VirtualAddress>=image.size||size>image.size-section->VirtualAddress)continue;
  const auto* start=image.base+section->VirtualAddress;
  // A section that is not fully readable is left out, so its anchor is simply not found.
  bool readable=true;
  for(auto* at=start;at<start+size;){MEMORY_BASIC_INFORMATION page{};if(!VirtualQuery(at,&page,sizeof(page))||page.State!=MEM_COMMIT||(page.Protect&(PAGE_NOACCESS|PAGE_GUARD))){readable=false;break;}at=static_cast<const unsigned char*>(page.BaseAddress)+page.RegionSize;}
  if(readable)(executable?image.code:image.constants).push_back({section->VirtualAddress,{start,size}});
 }
 return image;
}

struct Anchor {unsigned texts=0,uses=0;uint32_t text=0,use=0;};
// Counts whole-text matches, then the instructions that load them (lea register,[rip+text]). One pass for all of them.
inline std::array<Anchor,Names.size()> FindAnchors(const Image& image){
 std::array<Anchor,Names.size()> anchors{};
 for(const auto& part:image.constants)for(size_t n=0;n<Names.size();++n){
  const auto name=Names[n];const std::string_view text(reinterpret_cast<const char*>(part.bytes.data()),part.bytes.size());
  for(auto at=text.find(name);at!=text.npos;at=text.find(name,at+1))
   if((!at||!text[at-1])&&at+name.size()<text.size()&&!text[at+name.size()]){++anchors[n].texts;anchors[n].text=part.rva+uint32_t(at);}
 }
 for(const auto& part:image.code)for(size_t at=0;at+7<=part.bytes.size();++at){
  const auto* code=part.bytes.data()+at;
  if(code[1]!=0x8d||(code[0]&0xfb)!=0x48||(code[2]&0xc7)!=5)continue;
  int32_t offset;std::memcpy(&offset,code+3,4);
  const auto use=part.rva+uint32_t(at),target=use+7+uint32_t(offset);
  for(auto& anchor:anchors)if(anchor.texts==1&&anchor.text==target){++anchor.uses;anchor.use=use;}
 }
 return anchors;
}
inline uint32_t Use(Kind kind,const Anchor& anchor){
 if(!anchor.texts)Differs(kind,"was not found");
 if(anchor.texts!=1||anchor.uses>1)Differs(kind,"has more than one match");
 if(!anchor.uses)Differs(kind,"has no code");
 return anchor.use;
}

struct Body {uintptr_t begin=0,end=0;};
// The whole function around an address, from the program's unwind table.
inline Body FunctionAt(Kind kind,const Image& image,uint32_t rva){
 const auto base=reinterpret_cast<uintptr_t>(image.base);
 const auto root=[&](uint32_t at,uint32_t* end)->uint32_t{
  DWORD64 owner=0;const auto* found=RtlLookupFunctionEntry(base+at,&owner,nullptr);
  if(!found||owner!=base)return 0;
  RUNTIME_FUNCTION part=*found;if(end)*end=part.EndAddress;
  for(unsigned depth=0;depth<16;++depth){
   if(part.UnwindData>=image.size-4)return 0;
   const auto* info=image.base+part.UnwindData;
   if(!((info[0]>>3)&UNW_FLAG_CHAININFO))return part.BeginAddress;
   const auto next=(4+size_t(info[2])*2+3)&~size_t(3);
   if(part.UnwindData+next+sizeof(part)>image.size)return 0;
   std::memcpy(&part,info+next,sizeof(part));
  }
  return 0;
 };
 const auto begin=root(rva,nullptr);if(!begin)Differs(kind,"has no function bounds");
 uint32_t end=begin;
 for(unsigned part=0;part<32;++part){uint32_t next=0;if(root(end,&next)!=begin||next<=end)break;end=next;}
 if(end<=rva||end-begin>4096)Differs(kind,"has unexpected function bounds");
 return {base+begin,base+end};
}

// What one instruction does, as far as the checks below need it.
enum class Place {None,Stack,Rcx,Other};
// Registers are numbered from rax = 1 to r15 = 16; 0 is none.
enum : unsigned char {Rax=1,Rcx=2,Rdx=3,Rsp=5,Rbp=6,R8=9,R9=10,R10=11,R11=12};
struct Memory {Place base=Place::None;long long offset=0;unsigned size=0;unsigned char reg=0;};
struct Step {
 unsigned length=0;
 uintptr_t address=0,text=0,call=0;   // text: address loaded by lea [rip+x]. call: direct target.
 unsigned stack=0;                    // Bytes a push or "sub rsp" takes.
 unsigned narrow8=0,narrow9=0;        // Size in bytes of an r8 or r9 argument widened into a register.
 Memory load,store;                   // Load includes compares with memory.
 bool toRcx=false,fromR9=false,nullCheckRcx=false;
 // The rest serves the harvest and cure checks only.
 unsigned char to=0,from=0,tested=0;  // Register written, register copied whole, register tested for null.
 bool framed=false;long long frame=0; // Sets rbp to rsp plus this.
 uintptr_t jump=0;                    // Direct jump target.
 bool leaves=false;                   // The next instruction is not reached from here.
 bool fromR8b=false,fromXmm2=false;
};
struct Layout {int plant=0,stage=0,growth=0,compost=0,composting=0,tilling=0,yield=0,preferred=0,plants=0,digs=0,composts=0,harvested=0,stages=0,yields=0,crop=0,bush=0;};

// The checks for one function. Returns the XP helper, which the caller must check with SkipsNull.
inline uintptr_t Verify(Kind kind,const std::vector<Step>& steps,uintptr_t name,const Layout& at){
 const auto stores=[&](int offset,unsigned size){return std::any_of(steps.begin(),steps.end(),[&](const Step& s){return s.store.base==Place::Other&&s.store.size==size&&s.store.offset==offset;});};
 const auto loads=[&](int offset,unsigned size){return std::any_of(steps.begin(),steps.end(),[&](const Step& s){return s.load.base==Place::Other&&s.load.size==size&&s.load.offset==offset;});};
 unsigned narrow8=0,narrow9=0;long long frame=0,saved=-1;
 for(const auto& s:steps){
  if(s.address-steps.front().address>=64)break;
  if(s.narrow8&&!narrow8)narrow8=s.narrow8;if(s.narrow9&&!narrow9)narrow9=s.narrow9;
  frame+=s.stack;if(s.fromR9&&s.store.base==Place::Stack&&s.store.size==8)saved=s.store.offset;
 }
 bool arguments=false,plot=false;long long instigator=-1;
 switch(kind){
 case Kind::Till: // plot, charges, instigator in r9
  arguments=narrow8==1&&!narrow9&&saved>=0;instigator=saved;
  plot=stores(at.tilling,1)&&stores(at.stage,1)&&stores(at.growth,1)&&stores(at.plant,2)&&loads(at.digs,1);break;
 case Kind::Plant: // plot, plant number, preferred tier, instigator on the stack
  arguments=narrow8==2&&narrow9==1;instigator=frame+0x28;
  plot=at.growth==at.stage+1&&stores(at.stage,2)&&stores(at.plant,2)&&stores(at.yield,4)&&stores(at.preferred,1)&&loads(at.plants,8)&&loads(at.plants+8,4);break;
 case Kind::Compost: // plot, compost level, charges, instigator on the stack
  arguments=narrow8==1&&narrow9==1;instigator=frame+0x28;
  plot=stores(at.compost,1)&&stores(at.composting,1)&&loads(at.composts,1);break;
 default:break; // Harvest and Cure have their own checks below.
 }
 if(!arguments)Differs(kind,"takes other arguments");
 if(!plot)Differs(kind,"writes other plot fields");
 // After loading its name the function builds a text, then passes the instigator to the XP helper.
 bool named=false,passes=false;unsigned calls=0;
 for(const auto& s:steps){
  if(s.text==name){if(named)Differs(kind,"has more than one match");named=true;continue;}
  if(!named)continue;
  if(s.toRcx)passes=s.load.base==Place::Stack&&s.load.size==8&&s.load.offset==instigator;
  if(s.call&&++calls==2){if(!passes)break;return s.call;}
 }
 Differs(kind,"uses its instigator differently");
}
// True when a function tests its first argument for null before it uses it.
inline bool SkipsNull(const std::vector<Step>& steps){
 for(const auto& s:steps){
  if(s.nullCheckRcx)return true;
  if(s.call||s.toRcx||s.load.base==Place::Rcx||s.store.base==Place::Rcx)return false;
 }
 return false;
}

// Follows one pointer through a function: which registers and stack places may hold it, or with "every" set, hold it on
// every way there. Forward jumps carry it along.
// Stack places count from rsp at the function's entry, so the fifth argument is at 0x28.
struct Holders {uint32_t registers=0;std::set<long long> places;bool Has(unsigned char reg)const{return reg&&registers>>reg&1;}};
class Trail {
 std::map<uintptr_t,Holders> arrivals;long long depth=0,frame=0;bool framed=false,every,reached=true;
 void Join(Holders& into,const Holders& other)const{
  if(!every){into.registers|=other.registers;into.places.insert(other.places.begin(),other.places.end());return;}
  into.registers&=other.registers;std::erase_if(into.places,[&](long long place){return !other.places.contains(place);});
 }
public:
 Holders now;
 explicit Trail(unsigned char start,bool every=false):every(every){now.registers=1u<<start;}
 std::optional<long long> Place(const Memory& memory)const{
  if(memory.reg==Rsp)return memory.offset-depth;
  if(framed&&memory.reg==Rbp)return memory.offset+frame;
  return {};
 }
 // Call before looking at a step.
 void Arrive(const Step& step){
  const auto found=arrivals.find(step.address);if(found==arrivals.end())return;
  if(reached)Join(now,found->second);else now=found->second;
  reached=true;
 }
 // Call after looking at it.
 void Pass(const Step& step){
  if(step.jump>step.address)if(const auto [there,added]=arrivals.emplace(step.jump,now);!added)Join(there->second,now);
  if(step.leaves){now={};reached=false;return;}
  if(step.call)now.registers&=~(1u<<Rax|1u<<Rcx|1u<<Rdx|1u<<R8|1u<<R9|1u<<R10|1u<<R11);
  if(const auto place=Place(step.store)){if(step.store.size==8&&now.Has(step.from))now.places.insert(*place);else now.places.erase(*place);}
  if(step.to){
   const auto place=Place(step.load);
   const bool holds=now.Has(step.from)||(place&&step.load.size==8&&now.places.contains(*place));
   now.registers=holds?now.registers|1u<<step.to:now.registers&~(1u<<step.to);
  }
  depth+=step.stack;
  if(step.framed){framed=true;frame=step.frame-depth;}
 }
 bool Uses(const Step& step)const{return now.Has(step.load.reg)||now.Has(step.store.reg);}
};
// True when a function, and every function it hands its first argument to, tests that argument for null before using it.
// Read returns the steps of the function at an address.
template<class Read>bool AcceptsNull(Read&& read,uintptr_t function,unsigned depth=0){
 if(function<2||depth>3)return false;
 Trail trail(Rcx);
 for(const Step& step:read(function)){
  trail.Arrive(step);
  if(trail.now.Has(step.tested))return true;
  if(trail.Uses(step))return false;
  const auto next=step.call?step.call:step.leaves?step.jump:0;
  if(next&&trail.now.Has(Rcx)&&!AcceptsNull(read,next,depth+1))return false;
  trail.Pass(step);
 }
 return true;
}
struct Helpers {uintptr_t xp=0,seeds=0;};
// The checks for harvest and cure. Both have one byte argument that guards the code which needs a real instigator:
// "is manual" for harvest and "use a potion" for cure. The calls pass false, so outside that code the instigator may
// only go to the two helpers returned here, which the caller must check for null.
inline Helpers VerifyGuarded(Kind kind,const std::vector<Step>& steps,uintptr_t name,const Layout& at){
 const bool harvest=kind==Kind::Harvest;
 const auto plot=[](const Memory& memory,int offset,unsigned size){return memory.base==Place::Other&&memory.reg!=Rbp&&memory.offset==offset&&memory.size==size;};
 const auto stores=[&](int offset,unsigned size){return std::any_of(steps.begin(),steps.end(),[&](const Step& s){return plot(s.store,offset,size);});};
 const auto loads=[&](int offset,unsigned size){return std::any_of(steps.begin(),steps.end(),[&](const Step& s){return plot(s.load,offset,size);});};
 const long long guard=harvest?0x28:0x18;
 std::map<long long,unsigned> arguments;std::vector<uintptr_t> handed;
 bool multiplier=false,potion=false,called=false,named=false;uintptr_t from=0,to=0,xp=0,use=0,lastCall=0;unsigned after=0;const Step* before=nullptr;
 Trail trail(R9),sure(R9,true); // What may hold the instigator must not be used; what is passed for XP must be it.
 for(const auto& s:steps){
  trail.Arrive(s);sure.Arrive(s);
  if(!called){multiplier|=s.fromXmm2;potion|=s.fromR8b&&s.store.size==1&&trail.Place(s.store)==0x18;}
  if(const auto place=trail.Place(s.load);place&&(*place>=0x28||*place==guard)){
   if(const auto [known,added]=arguments.emplace(*place,s.load.size);!added&&known->second!=s.load.size)Differs(kind,"takes other arguments");
  }
  // The jump right after the guard's test skips the guarded code.
  if(before&&trail.Place(before->load)==guard){
   if(from||!s.jump||s.leaves||s.jump<=s.address)Differs(kind,"uses its instigator differently");
   from=s.address;to=s.jump;
  }
  const bool guarded=from&&s.address>from&&s.address<to;
  if(!guarded&&trail.Uses(s))Differs(kind,"uses its instigator differently");
  if(s.text==name){if(named)Differs(kind,"has more than one match");named=true;use=s.address;}
  else if(s.call){
   const bool passes=trail.now.Has(Rcx);
   if(named&&++after==2){if(!sure.now.Has(Rcx))Differs(kind,"uses its instigator differently");xp=s.call;}
   else if(passes&&!guarded){if(named)Differs(kind,"uses its instigator differently");handed.push_back(s.call);}
   if(!named)lastCall=s.address;
   called=true;
  }
  trail.Pass(s);sure.Pass(s);before=&s;
 }
 const std::map<long long,unsigned> expected=harvest?std::map<long long,unsigned>{{0x28,1},{0x30,8},{0x38,1}}:std::map<long long,unsigned>{{0x18,1}};
 if((harvest?!multiplier:!potion)||arguments!=expected)Differs(kind,"takes other arguments");
 const bool same=loads(at.stage,1)&&stores(at.stage,1)&&loads(at.growth,1)&&(harvest?
  stores(at.plant,2)&&stores(at.growth,1)&&stores(at.compost,1)&&stores(at.composting,1)&&stores(at.yield,4)&&stores(at.harvested,1)&&loads(at.yields,4)&&loads(at.crop,8)&&loads(at.bush,1):
  loads(at.stages+8,4));
 if(!same)Differs(kind,"writes other plot fields");
 // Without a potion the cure must go straight to the healing: no call may come between the skip and the name.
 if(!from||!xp||handed.size()!=(harvest?1u:0u)||(!harvest&&(use<to||lastCall>to)))Differs(kind,"uses its instigator differently");
 return {xp,harvest?handed.front():0};
}
}
