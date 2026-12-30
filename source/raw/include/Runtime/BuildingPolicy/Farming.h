#pragma once
#include "WorldEffects.h"
#include "BindingTargets.h"
#include "FarmActions.h"
#include "FarmCalls.h"
#include "SDK/Helper/ActorHelper.h"
#include <polyhook2/Detour/x64Detour.hpp>
#include <Zydis/Zydis.h>
#include <Windows.h>
#include <functional>

namespace PS::Buildings {
class Farming {
 using UpdatePlot=void(*)(UObject*,uint64_t,void*,UObject*,const int64_t*);
 using WaterBroadcast=void(*)(uint32_t,const void*,UObject*);
 using WaterLocal=void(*)(UObject*,uint64_t,bool);
 // The last argument is the player who earns the XP. Null is a path the game checks itself: no XP, nothing else changes.
 using TillPlot=void(*)(UObject*,uint64_t,unsigned char,UObject*);
 using PlantSeed=void(*)(UObject*,uint64_t,uint16_t,bool,UObject*);
 using FertilizePlot=void(*)(UObject*,uint64_t,unsigned char,unsigned char,UObject*);
 // Yield multiplier, instigator, is manual, tool in hand, one stack.
 using HarvestPlot=void(*)(UObject*,uint64_t,float,UObject*,bool,UObject*,bool);
 // The flag takes a cure potion from the instigator's bag. Without it nobody pays and no instigator is needed.
 using HealDisease=void(*)(UObject*,uint64_t,bool,UObject*);
 static inline std::unique_ptr<PLH::x64Detour> updateHook;
 static inline uint64_t updateOriginal=0;
 static inline uintptr_t updateTarget=0;
 static inline WaterBroadcast broadcast=nullptr;
 static inline WaterLocal localWater=nullptr;
 static inline ptrdiff_t mapOffset=0;
 struct NativeCalls {bool searched=false;FarmCalls::Image image;std::array<FarmCalls::Anchor,FarmCalls::Names.size()> anchors{};uintptr_t targets[FarmCalls::Names.size()]{};};
 static inline NativeCalls native;
 static inline std::function<void(const std::string&)> report;
 struct Clone {WeakObject source;UObject* plant=nullptr;std::vector<UObject*> stages;};
 static inline std::unordered_map<UObject*,Clone> clones;
 static inline std::unordered_map<UWorld*,double> quantization;
 static bool Code(const void* pointer,std::size_t size=16){MEMORY_BASIC_INFORMATION page{};return VirtualQuery(pointer,&page,sizeof(page))&&page.State==MEM_COMMIT&&!(page.Protect&(PAGE_GUARD|PAGE_NOACCESS))&&(page.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))&&reinterpret_cast<uintptr_t>(pointer)>=reinterpret_cast<uintptr_t>(page.BaseAddress)&&size<=page.RegionSize-(reinterpret_cast<uintptr_t>(pointer)-reinterpret_cast<uintptr_t>(page.BaseAddress));}
 template<class F>static void Instructions(uintptr_t start,unsigned size,F visit){
  if(!Code(reinterpret_cast<void*>(start),std::size_t(size)+15))throw std::runtime_error("Farming native entry is not executable");
  for(unsigned at=0;at<size;){ZydisDisassembledInstruction ins;if(!ZYAN_SUCCESS(ZydisDisassembleIntel(ZYDIS_MACHINE_MODE_LONG_64,start+at,reinterpret_cast<void*>(start+at),16,&ins)))throw std::runtime_error("Farming native path cannot be decoded");visit(ins,start+at);at+=ins.info.length;}
 }
 static std::vector<uintptr_t> Calls(uintptr_t start,unsigned size){
  std::vector<uintptr_t> result;Instructions(start,size,[&](auto& ins,auto address){if(ins.info.mnemonic==ZYDIS_MNEMONIC_CALL&&ins.operands[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE){ZyanU64 target;ZydisCalcAbsoluteAddress(&ins.info,&ins.operands[0],address,&target);if(std::find(result.begin(),result.end(),target)==result.end())result.push_back(target);}});return result;
 }
 static UScriptStruct* State(){static auto* type=Find<UScriptStruct>(L"/Script/Dominion.FarmPlotState");return type;}
 static std::pair<UStruct*,void*> Part(void* state,const wchar_t* name){auto* property=CastField<FStructProperty>(Field(State(),name));if(!property)throw std::runtime_error("Farm state part differs");return {property->GetStruct(),property->ContainerPtrToValuePtr<void>(state)};}
 static unsigned char& Byte(UStruct* type,void* owner,const wchar_t* name){auto* p=Field(type,name);if(p->GetSize()!=1)throw std::runtime_error("Farm byte field differs");return *p->ContainerPtrToValuePtr<unsigned char>(owner);}
 static UObject* CloneData(UObject* source){
  static unsigned sequence=0;
  auto* created=DragonWilds::ActorHelper::ConstructTransientObject(source->GetClassPrivate(),L"RuneSchemaHealthyPlant_"+std::to_wstring(++sequence));
  created->SetFlags(RF_Transient);created->SetRootSet();
  for(auto* p:TFieldRange<FProperty>(source->GetClassPrivate(),EFieldIterationFlags::Default))p->CopyCompleteValue_InContainer(created,source);
  for(auto* name:{L"DiseaseChance",L"DiseaseChanceNotPreferred"}){
   auto* p=CastField<FFloatProperty>(Field(created->GetClassPrivate(),name));if(!p)throw std::runtime_error("Farm disease chance field differs");*p->ContainerPtrToValuePtr<float>(created)=0;
  }
  return created;
 }
 static UObject* Healthy(UObject* source){
  auto found=clones.find(source);if(found!=clones.end()&&found->second.source.Get()==source)return found->second.plant;
  Clone clone;clone.source=source;clone.plant=CloneData(source);
  auto* property=CastField<FArrayProperty>(Field(source->GetClassPrivate(),L"Stages"));
  auto* inner=property?CastField<FObjectProperty>(property->GetInner()):nullptr;
  if(!inner||inner->GetSize()!=sizeof(UObject*))throw std::runtime_error("Farm plant stages contract differs");
  auto* array=property->ContainerPtrToValuePtr<FScriptArray>(clone.plant);
  if(array->Num()<0||array->Num()>256)throw std::runtime_error("Farm stage count differs");
  for(int i=0;i<array->Num();++i){auto* slot=static_cast<unsigned char*>(array->GetData())+i*sizeof(UObject*);auto* original=inner->GetObjectPropertyValue(slot);if(!original)continue;auto* stage=CloneData(original);clone.stages.push_back(stage);WriteObject(inner,slot,stage);}
  auto* result=clone.plant;clones[source]=std::move(clone);return result;
 }
 static std::optional<Vec3> Position(UObject* subsystem,uint64_t id,void* state){
  auto [type,server]=Part(state,L"ServerState");auto* p=Field(type,L"QuantizedWorldPosition");
  if(p->GetSize()!=12)throw std::runtime_error("Quantized farm position contract differs");
  auto* ints=p->ContainerPtrToValuePtr<int>(server);Vec3 packed{double(ints[0]),double(ints[1]),double(ints[2])};
  Call slot(subsystem,L"BP_GetFarmSlotActor");slot.Copy(L"PlotID",&id);slot.Invoke();
  if(auto* component=slot.Result();Live(component)){
   Call location(component,L"K2_GetComponentLocation");location.Invoke();if(location.Prop(L"ReturnValue")->GetSize()!=sizeof(Vec3))throw std::runtime_error("Farm slot position contract differs");
   auto actual=*static_cast<Vec3*>(location.Data(L"ReturnValue"));
   if(!quantization.contains(subsystem->GetWorld())&&(std::abs(packed.x)+std::abs(packed.y)+std::abs(packed.z)>100)){
    std::vector<double> matches;
    for(double scale:{1.,10.,100.,1000.})if(std::abs(actual.x-packed.x*scale)<=scale+1&&std::abs(actual.y-packed.y*scale)<=scale+1&&std::abs(actual.z-packed.z*scale)<=scale+1)matches.push_back(scale);
    if(matches.size()==1){quantization[subsystem->GetWorld()]=matches.front();if(report)report("FARM_POSITION_CALIBRATED unit_cm="+std::to_string(matches.front()));}
   }
   return actual;
  }
  auto scale=quantization.find(subsystem->GetWorld());if(scale==quantization.end())return {};
  return Vec3{packed.x*scale->second,packed.y*scale->second,packed.z*scale->second};
 }
 static FScriptArray* Waters(UObject* subsystem){
  auto* property=CastField<FArrayProperty>(Field(subsystem->GetClassPrivate(),L"CachedWaterData"));
  auto* inner=property?CastField<FObjectProperty>(property->GetInner()):nullptr;
  if(!inner||inner->GetSize()!=sizeof(UObject*))throw std::runtime_error("Farm water list contract differs");
  return property->ContainerPtrToValuePtr<FScriptArray>(subsystem);
 }
 static FarmActions::WaterRules WaterRules(UObject* subsystem){
  auto* settings=Find<UClass>(L"/Script/Dominion.FarmingSettings")->GetClassDefaultObject().Get();
  auto* array=Waters(subsystem);
  auto index=Byte(settings->GetClassPrivate(),settings,L"RainWaterIndex");
  auto progress=Byte(settings->GetClassPrivate(),settings,L"WaterNeededForWatering");
  if(index==0||index>=array->Num()||!progress)throw std::runtime_error("Full watering settings differ");
  return {index,progress,array->Num()};
 }
 static void Wet(UObject* subsystem,uint64_t id,void* state,bool notify){const auto rules=WaterRules(subsystem);SetWater(subsystem,id,state,rules.rain,rules.needed,notify);}
 // The message holds the id's top byte, the water type and the water progress. It cannot carry a stage, plant or compost: the game's own functions send those.
 static void SetWater(UObject* subsystem,uint64_t id,void* state,unsigned char index,unsigned char progress,bool notify){
  auto [type,visible]=Part(state,L"VisibleState");
  auto& currentIndex=Byte(type,visible,L"WateredIndex");auto& currentProgress=Byte(type,visible,L"WateringProgress");
  bool changed=currentIndex!=index||currentProgress!=progress;currentIndex=index;currentProgress=progress;
  if(changed&&notify){unsigned char message[]={static_cast<unsigned char>(id>>32),index,progress};broadcast(static_cast<uint32_t>(id),message,subsystem);localWater(subsystem,id,false);}
 }
 static void Filter(UObject* subsystem,uint64_t id,void* state,UObject* plant,const int64_t* time){
  if(!HasWorldPolicy(subsystem->GetWorld(),L"RuneSchemaFarmProtection")){reinterpret_cast<UpdatePlot>(updateOriginal)(subsystem,id,state,plant,time);return;}
  UObject* healthy=plant;bool protectedPlot=false;
  try{
   Call server(Find<UObject>(L"/Script/Engine.Default__KismetSystemLibrary"),L"IsServer");server.Object(L"WorldContextObject",subsystem);server.Invoke();
   if(!server.Bool()){reinterpret_cast<UpdatePlot>(updateOriginal)(subsystem,id,state,plant,time);return;}
   if(auto position=Position(subsystem,id,state);position&&WorldScalar(subsystem->GetWorld(),L"RuneSchemaFarmProtection",*position)>0){
   protectedPlot=true;if(Live(plant))healthy=Healthy(plant);Wet(subsystem,id,state,true);
   auto [visibleType,visible]=Part(state,L"VisibleState");auto& stage=Byte(visibleType,visible,L"PlotStage");
   if(stage==4){stage=1;auto [serverType,server]=Part(state,L"ServerState");Boolean(serverType,server,L"bWasDiseasedThisStage",false);}
  }}catch(const std::exception& error){if(report)report(std::string("FARM_POLICY_FAILED ")+error.what());}
  reinterpret_cast<UpdatePlot>(updateOriginal)(subsystem,id,state,healthy,time);
  if(protectedPlot)try{Wet(subsystem,id,state,true);}catch(const std::exception& error){if(report)report(std::string("FARM_WATER_FAILED ")+error.what());}
 }
 // Reads the reflected layout only.
 static void Layout(){
  if(mapOffset)return;
  auto* type=Find<UClass>(L"/Script/Dominion.FarmingSubsystem");
  if(type->GetPropertiesSize()!=208||State()->GetPropertiesSize()!=48)throw std::runtime_error("Farming native ABI is unsupported");
  auto layout=FScriptMap::GetScriptLayout(8,8,State()->GetPropertiesSize(),8);
  if(layout.ValueOffset!=8||sizeof(FScriptMap)!=80)throw std::runtime_error("Farm state map ABI differs");
  const ptrdiff_t offset=Field(type,L"CachedCompostData")->GetOffset_Internal()-ptrdiff_t(sizeof(FScriptMap));
  if(offset!=64)throw std::runtime_error("Farm state map offset is unsupported");
  mapOffset=offset;
 }
 // Finds the native plot update and its water notifications without changing them. Must run before the update is hooked.
 static void Locate(){
  if(updateTarget)return;
  auto* object=Find<UClass>(L"/Script/Dominion.FarmingSubsystem")->GetClassDefaultObject().Get();if(!object)throw std::runtime_error("Farming defaults are absent");
  uintptr_t update=0;
  auto tick=reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(reinterpret_cast<char*>(object)+0x30))[0]);
  auto* serverProperty=CastField<FStructProperty>(Field(State(),L"ServerState"));if(!serverProperty)throw std::runtime_error("Farm state part differs");
  auto* serverType=serverProperty->GetStruct().Get();
  auto growth=CastField<FBoolProperty>(Field(serverType,L"bApplyGrowthLock"));if(!growth)throw std::runtime_error("Farm growth lock field differs");
  int lock=CastField<FStructProperty>(Field(State(),L"ServerState"))->GetOffset_Internal()+growth->GetOffset_Internal();
  for(auto target:Calls(tick,1024)){
   bool matches=false;
   Instructions(target,48,[&](auto& ins,auto){if(ins.info.mnemonic==ZYDIS_MNEMONIC_CMP&&ins.operands[0].type==ZYDIS_OPERAND_TYPE_MEMORY&&ins.operands[0].mem.base==ZYDIS_REGISTER_R8&&ins.operands[0].mem.disp.value==lock&&ins.operands[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&ins.operands[1].imm.value.u==0)matches=true;});
   if(matches){if(update&&update!=target)throw std::runtime_error("Native plot update is ambiguous");update=target;}
  }
  if(!update)throw std::runtime_error("Native plot update path is unsupported");
  // The native watering notification is the only update helper with this exact message layout.
  auto* bytes=reinterpret_cast<unsigned char*>(update);
  if(!Code(bytes,1024))throw std::runtime_error("Native water notification range is not executable");
  const auto waterOffset=WaterMessageCall({bytes,1024});
  if(!waterOffset)throw std::runtime_error("Native water notification layout is unsupported");
  const auto waterCall=update+waterOffset;
  const uintptr_t message=waterCall+5+*reinterpret_cast<int*>(waterCall+1);
  uintptr_t local=0;
  Instructions(waterCall+5,24,[&](auto& ins,auto address){if(ins.info.mnemonic==ZYDIS_MNEMONIC_CALL&&ins.operands[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE){ZyanU64 target;ZydisCalcAbsoluteAddress(&ins.info,&ins.operands[0],address,&target);if(local&&local!=target)throw std::runtime_error("Native water visual callback is ambiguous");local=target;}});
  if(!local)throw std::runtime_error("Native water visual callback is absent");
  if(!Code(reinterpret_cast<void*>(message))||!Code(reinterpret_cast<void*>(local)))throw std::runtime_error("Native farm notification target is not executable");
  broadcast=reinterpret_cast<WaterBroadcast>(message);localWater=reinterpret_cast<WaterLocal>(local);updateTarget=update;
 }
 struct Plot {UObject* subsystem=nullptr;void* state=nullptr;};
 // The live plot with this id in a world this process hosts.
 static Plot FindPlot(uint64_t id){
  std::vector<UObject*> list;UObjectGlobals::FindAllOf(L"FarmingSubsystem",list);
  bool host=false;Plot found;
  for(auto* subsystem:list)if(Live(subsystem)&&subsystem->GetWorld()){
   Call server(Find<UObject>(L"/Script/Engine.Default__KismetSystemLibrary"),L"IsServer");server.Object(L"WorldContextObject",subsystem);server.Invoke();
   if(!server.Bool())continue;
   host=true;Layout();
   auto* map=reinterpret_cast<FScriptMap*>(reinterpret_cast<char*>(subsystem)+mapOffset);
   auto layout=FScriptMap::GetScriptLayout(8,8,State()->GetPropertiesSize(),8);
   if(map->GetMaxIndex()<0||map->GetMaxIndex()>1000000)throw std::runtime_error("Farm plot map count differs");
   for(int i=0;i<map->GetMaxIndex();++i)if(map->IsValidIndex(i)){
    auto* pair=static_cast<unsigned char*>(map->GetData(i,layout));if(*reinterpret_cast<uint64_t*>(pair)!=id)continue;
    if(found.state)throw FarmActions::Refused("more than one loaded world has this plot");
    found={subsystem,pair+layout.ValueOffset};break;
   }
  }
  if(!host)throw FarmActions::Refused("only the host can use farm plots, and only in a loaded world");
  if(!found.state)throw FarmActions::Refused("there is no plot with this id");
  return found;
 }
 static FarmActions::WaterState WaterNow(void* state){
  auto [type,visible]=Part(state,L"VisibleState");
  return {Byte(type,visible,L"PlotStage"),Byte(type,visible,L"WateredIndex"),Byte(type,visible,L"WateringProgress")};
 }
 static std::string Read(uint64_t id){
  auto* state=FindPlot(id).state;auto [visibleType,visible]=Part(state,L"VisibleState");auto [serverType,server]=Part(state,L"ServerState");
  std::string text=std::string("Stage=")+FarmActions::StageName(Byte(visibleType,visible,L"PlotStage"));
  using Name=std::pair<const char*,const wchar_t*>;
  for(auto [key,name]:{Name{"Growth",L"GrowthStage"},Name{"Water",L"WateredIndex"},Name{"WaterProgress",L"WateringProgress"},Name{"Compost",L"CompostLevel"},Name{"CompostProgress",L"FertilizingProgress"},Name{"TillingProgress",L"TillingProgress"}})
   text+=std::string(";")+key+"="+std::to_string(Byte(visibleType,visible,name));
  for(auto [key,name]:{Name{"DiseasedThisStage",L"bWasDiseasedThisStage"},Name{"HarvestedBefore",L"bWasHarvestedAtLeastOnce"},Name{"PreferredTier",L"bIsPreferredPlotTier"},Name{"GrowthLock",L"bApplyGrowthLock"}})
   text+=std::string(";")+key+"="+(Boolean(serverType,server,name)?"true":"false");
  auto* plant=Field(visibleType,L"PlantDataNetID");auto* next=Field(serverType,L"NextUpdateTime");auto* yield=CastField<FFloatProperty>(Field(serverType,L"AccumulatedYieldMultiplier"));
  if(next->GetSize()!=8||!yield)throw std::runtime_error("Farm plot fields differ");
  if(plant->GetSize()==2)text+=";PlantNetId="+std::to_string(*plant->ContainerPtrToValuePtr<uint16_t>(visible));
  text+=";NextUpdateTicks="+std::to_string(*next->ContainerPtrToValuePtr<int64_t>(server));
  return text+";YieldMultiplier="+std::to_string(*yield->ContainerPtrToValuePtr<float>(server));
 }
 // Fills the plot the way rain and farm protection do: both water bytes, then the game's own notifications.
 static void Water(uint64_t id,std::optional<unsigned char> wanted){
  const auto plot=FindPlot(id);Locate();
  const auto rules=WaterRules(plot.subsystem);const auto index=FarmActions::ChooseWater(WaterNow(plot.state),rules,wanted);
  if(!Live(static_cast<UObject**>(Waters(plot.subsystem)->GetData())[index]))throw FarmActions::Refused("that water type is not loaded");
  SetWater(plot.subsystem,id,plot.state,index,rules.needed,true);
  const auto after=WaterNow(FindPlot(id).state);
  if(after.index!=index||after.progress!=rules.needed)throw std::runtime_error("The game did not keep the water");
 }
 static int Offset(UStruct* type,const wchar_t* name,int size){auto* p=Field(type,name);if(p->GetSize()!=size)throw std::runtime_error("Farm field size differs: "+RC::to_string(name));return p->GetOffset_Internal();}
 static UObject* Settings(){auto* settings=Find<UClass>(L"/Script/Dominion.FarmingSettings")->GetClassDefaultObject().Get();if(!settings)throw std::runtime_error("Farming settings are absent");return settings;}
 // Where the game's functions must touch a plot, taken from reflection. Plot bytes count from the map pair, which starts with the id.
 static FarmCalls::Layout CallLayout(){
  FarmCalls::Layout at;const auto part=[](const wchar_t* name){auto* p=CastField<FStructProperty>(Field(State(),name));if(!p)throw std::runtime_error("Farm state part differs");return std::pair<UStruct*,int>{p->GetStruct(),8+p->GetOffset_Internal()};};
  const auto [visible,first]=part(L"VisibleState");const auto [server,second]=part(L"ServerState");
  at.plant=first+Offset(visible,L"PlantDataNetID",2);at.stage=first+Offset(visible,L"PlotStage",1);at.growth=first+Offset(visible,L"GrowthStage",1);
  at.compost=first+Offset(visible,L"CompostLevel",1);at.composting=first+Offset(visible,L"FertilizingProgress",1);at.tilling=first+Offset(visible,L"TillingProgress",1);
  at.yield=second+Offset(server,L"AccumulatedYieldMultiplier",4);at.preferred=second+Offset(server,L"bIsPreferredPlotTier",1);
  UStruct* settings=Settings()->GetClassPrivate();
  at.digs=Offset(settings,L"DiggingChargesNeededForTilling",1);at.composts=Offset(settings,L"CompostNeededForFertilizing",1);
  at.plants=Offset(Find<UClass>(L"/Script/Dominion.FarmPlantDataSubsystem"),L"NetIdToData",16);
  return at;
 }
 // The same plus what only harvest and cure touch, so a change there leaves the other calls on.
 static FarmCalls::Layout CropLayout(){
  auto at=CallLayout();auto* part=CastField<FStructProperty>(Field(State(),L"ServerState"));
  at.harvested=8+part->GetOffset_Internal()+Offset(part->GetStruct(),L"bWasHarvestedAtLeastOnce",1);
  auto* plant=Find<UClass>(L"/Script/Dominion.FarmPlantDataAsset");
  at.stages=Offset(plant,L"Stages",16);at.yields=Offset(plant,L"BaseYield",4);at.crop=Offset(plant,L"HarvestableItem",8);at.bush=Offset(plant,L"bIsBerryBush",1);
  return at;
 }
 static FarmCalls::Step Decode(uintptr_t address){
  using FarmCalls::Place;
  ZydisDisassembledInstruction ins;if(!ZYAN_SUCCESS(ZydisDisassembleIntel(ZYDIS_MACHINE_MODE_LONG_64,address,reinterpret_cast<void*>(address),16,&ins)))throw std::runtime_error("Farming native path cannot be decoded");
  FarmCalls::Step step;step.length=ins.info.length;step.address=address;
  const auto count=ins.info.operand_count_visible;const auto op=ins.info.mnemonic;const auto& to=ins.operands[0];const auto& from=ins.operands[1];
  const auto reg=[](const ZydisDecodedOperand& o){return o.type==ZYDIS_OPERAND_TYPE_REGISTER?ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64,o.reg.value):ZYDIS_REGISTER_NONE;};
  if(op==ZYDIS_MNEMONIC_CALL&&to.type==ZYDIS_OPERAND_TYPE_IMMEDIATE){ZyanU64 target=0;ZydisCalcAbsoluteAddress(&ins.info,&to,address,&target);step.call=target;}
  else if(op==ZYDIS_MNEMONIC_CALL)step.call=1;
  if(op==ZYDIS_MNEMONIC_PUSH)step.stack=8;
  if(op==ZYDIS_MNEMONIC_SUB&&reg(to)==ZYDIS_REGISTER_RSP&&from.type==ZYDIS_OPERAND_TYPE_IMMEDIATE)step.stack=static_cast<unsigned>(from.imm.value.u);
  if(op==ZYDIS_MNEMONIC_LEA&&from.mem.base==ZYDIS_REGISTER_RIP){ZyanU64 target=0;ZydisCalcAbsoluteAddress(&ins.info,&from,address,&target);step.text=target;}
  if(op==ZYDIS_MNEMONIC_MOVZX&&reg(from)==ZYDIS_REGISTER_R8)step.narrow8=from.size/8;
  if(op==ZYDIS_MNEMONIC_MOVZX&&reg(from)==ZYDIS_REGISTER_R9)step.narrow9=from.size/8;
  if(op==ZYDIS_MNEMONIC_TEST&&reg(to)==ZYDIS_REGISTER_RCX&&reg(from)==ZYDIS_REGISTER_RCX&&to.size==64)step.nullCheckRcx=true;
  step.fromR9=op==ZYDIS_MNEMONIC_MOV&&reg(from)==ZYDIS_REGISTER_R9;
  const auto number=[](ZydisRegister r)->unsigned char{r=ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64,r);return r>=ZYDIS_REGISTER_RAX&&r<=ZYDIS_REGISTER_R15?static_cast<unsigned char>(r-ZYDIS_REGISTER_RAX+1):0;};
  if(op==ZYDIS_MNEMONIC_MOV&&from.type==ZYDIS_OPERAND_TYPE_REGISTER&&from.size==64)step.from=number(from.reg.value);
  if(op==ZYDIS_MNEMONIC_TEST&&to.type==ZYDIS_OPERAND_TYPE_REGISTER&&to.size==64&&reg(to)==reg(from))step.tested=number(to.reg.value);
  if(to.type==ZYDIS_OPERAND_TYPE_REGISTER&&(to.actions&ZYDIS_OPERAND_ACTION_MASK_WRITE))step.to=number(to.reg.value);
  if(step.to==FarmCalls::Rbp&&(step.from==FarmCalls::Rsp||(op==ZYDIS_MNEMONIC_LEA&&from.mem.base==ZYDIS_REGISTER_RSP))){step.framed=true;step.frame=step.from?0:from.mem.disp.value;}
  step.fromR8b=op==ZYDIS_MNEMONIC_MOV&&from.type==ZYDIS_OPERAND_TYPE_REGISTER&&from.reg.value==ZYDIS_REGISTER_R8B;
  step.fromXmm2=(op==ZYDIS_MNEMONIC_MOVAPS||op==ZYDIS_MNEMONIC_MOVUPS||op==ZYDIS_MNEMONIC_MOVSS)&&from.type==ZYDIS_OPERAND_TYPE_REGISTER&&from.reg.value==ZYDIS_REGISTER_XMM2;
  const bool branch=ins.info.meta.category==ZYDIS_CATEGORY_COND_BR||op==ZYDIS_MNEMONIC_JMP;
  if(branch&&to.type==ZYDIS_OPERAND_TYPE_IMMEDIATE){ZyanU64 target=0;ZydisCalcAbsoluteAddress(&ins.info,&to,address,&target);step.jump=target;}
  step.leaves=op==ZYDIS_MNEMONIC_JMP||op==ZYDIS_MNEMONIC_RET||op==ZYDIS_MNEMONIC_INT3;
  for(unsigned i=0;i<count;++i){
   const auto& operand=ins.operands[i];
   if(reg(operand)==ZYDIS_REGISTER_RCX&&(operand.actions&ZYDIS_OPERAND_ACTION_MASK_WRITE))step.toRcx=true;
   if(operand.type!=ZYDIS_OPERAND_TYPE_MEMORY||op==ZYDIS_MNEMONIC_LEA)continue;
   const auto base=operand.mem.base;
   const FarmCalls::Memory memory{base==ZYDIS_REGISTER_RSP?Place::Stack:base==ZYDIS_REGISTER_RCX?Place::Rcx:Place::Other,operand.mem.disp.value,static_cast<unsigned>(operand.size/8),number(base)};
   if(operand.actions&ZYDIS_OPERAND_ACTION_MASK_WRITE)step.store=memory;
   if(operand.actions&ZYDIS_OPERAND_ACTION_MASK_READ)step.load=memory;
  }
  return step;
 }
 static std::vector<FarmCalls::Step> Decode(uintptr_t begin,uintptr_t end){
  if(!Code(reinterpret_cast<void*>(begin),end-begin+15))throw std::runtime_error("Farming native entry is not executable");
  std::vector<FarmCalls::Step> steps;for(auto at=begin;at<end;at+=steps.back().length)steps.push_back(Decode(at));return steps;
 }
 // One search serves all these calls. A problem with one function turns off only that call.
 static uintptr_t Native(FarmCalls::Kind kind){
  auto& target=native.targets[size_t(kind)];if(target)return target;
  if(!native.searched){native.image=FarmCalls::Read(GetModuleHandleW(nullptr));native.anchors=FarmCalls::FindAnchors(native.image);native.searched=true;}
  const auto& anchor=native.anchors[size_t(kind)];
  const auto body=FarmCalls::FunctionAt(kind,native.image,FarmCalls::Use(kind,anchor));
  const auto steps=Decode(body.begin,body.end);const auto name=reinterpret_cast<uintptr_t>(native.image.base)+anchor.text;
  uintptr_t helper=0;
  if(kind==FarmCalls::Kind::Harvest||kind==FarmCalls::Kind::Cure){
   const auto helpers=FarmCalls::VerifyGuarded(kind,steps,name,CropLayout());helper=helpers.xp;
   // Harvest also asks a helper about bonus seeds, once per crop, and gives it the instigator.
   const auto read=[&](uintptr_t function){const auto whole=FarmCalls::FunctionAt(kind,native.image,static_cast<uint32_t>(function-reinterpret_cast<uintptr_t>(native.image.base)));return Decode(whole.begin,whole.end);};
   if(helpers.seeds&&!FarmCalls::AcceptsNull(read,helpers.seeds))FarmCalls::Differs(kind,"needs an instigator");
  }else helper=FarmCalls::Verify(kind,steps,name,CallLayout());
  if(!FarmCalls::SkipsNull(Decode(helper,helper+64)))FarmCalls::Differs(kind,"needs an instigator");
  return target=body.begin;
 }
 struct Visible {unsigned char stage,growth,compost,composting,tilling;uint16_t plant;};
 static Visible Now(void* state){
  auto [type,visible]=Part(state,L"VisibleState");auto* plant=Field(type,L"PlantDataNetID");if(plant->GetSize()!=2)throw std::runtime_error("Farm plant number differs");
  return {Byte(type,visible,L"PlotStage"),Byte(type,visible,L"GrowthStage"),Byte(type,visible,L"CompostLevel"),Byte(type,visible,L"FertilizingProgress"),Byte(type,visible,L"TillingProgress"),*plant->ContainerPtrToValuePtr<uint16_t>(visible)};
 }
 static UObject* Slot(UObject* subsystem,uint64_t id){
  Call slot(subsystem,L"BP_GetFarmSlotActor");slot.Copy(L"PlotID",&id);slot.Invoke();auto* component=slot.Result();
  if(!Live(component))throw FarmActions::Refused("this plot is not loaded near a player");
  return component;
 }
 static FScriptArray* Objects(UObject* owner,const wchar_t* name){
  auto* property=CastField<FArrayProperty>(Field(owner->GetClassPrivate(),name));auto* inner=property?CastField<FObjectProperty>(property->GetInner()):nullptr;
  if(!inner||inner->GetSize()!=sizeof(UObject*))throw std::runtime_error("Farm object list differs: "+RC::to_string(name));
  auto* array=property->ContainerPtrToValuePtr<FScriptArray>(owner);if(array->Num()<0||array->Num()>65536)throw std::runtime_error("Farm object list differs: "+RC::to_string(name));
  return array;
 }
 static UObject* Entry(FScriptArray* list,int index){return index>=0&&index<list->Num()?static_cast<UObject**>(list->GetData())[index]:nullptr;}
 // One finished dig: a dead plant goes at once, weeds lose one growth step and drop their item.
 static void Till(uint64_t id){
  const auto plot=FindPlot(id);const auto before=Now(plot.state);auto* settings=Settings();
  const auto charges=FarmActions::ChooseTill(before.stage,before.tilling,Byte(settings->GetClassPrivate(),settings,L"DiggingChargesNeededForTilling"));
  // For weeds the game uses the slot's plant mesh and the weeds data without checking them.
  auto* slot=Slot(plot.subsystem,id);
  if(!Live(Object(slot,L"PlantMeshComponent"))||!Live(Object(plot.subsystem,L"WeedsPlantData")))throw FarmActions::Refused("this plot is not fully loaded");
  reinterpret_cast<TillPlot>(Native(FarmCalls::Kind::Till))(plot.subsystem,id,charges,nullptr);
  const auto after=Now(FindPlot(id).state);
  if(after.stage!=0&&!(after.stage==before.stage&&after.growth<before.growth))throw std::runtime_error("The game did not till the plot");
 }
 static FScriptArray* Plants(){
  std::vector<UObject*> found,lists;UObjectGlobals::FindAllOf(L"FarmPlantDataSubsystem",found);for(auto* list:found)if(Live(list))lists.push_back(list);
  if(lists.size()!=1)throw FarmActions::Refused("the plant list is not loaded");
  return Objects(lists.front(),L"NetIdToData");
 }
 static void Plant(uint64_t id,uint16_t number){
  const auto plot=FindPlot(id);FarmActions::CheckPlant(Now(plot.state).stage);
  // The game writes the plot before it checks the number, so a bad number must never reach it.
  auto* plant=Entry(Plants(),number);
  if(number==0xffff||!Live(plant)||plant==Object(plot.subsystem,L"WeedsPlantData")||!plant->GetClassPrivate()->IsChildOf(Find<UClass>(L"/Script/Dominion.FarmPlantDataAsset"))||!Live(Entry(Objects(plant,L"Stages"),0)))throw FarmActions::Refused("that plant does not exist");
  // The seed bag passes this answer too: does the plot's tier stand in the plant's PlantableIn list?
  auto* slot=Slot(plot.subsystem,id);
  Call suits(Find<UObject>(L"/Script/GameplayTags.Default__BlueprintGameplayTagLibrary"),L"HasTag");
  suits.Copy(L"TagContainer",Value(plant->GetClassPrivate(),plant,L"PlantableIn"));suits.Copy(L"Tag",Value(slot->GetClassPrivate(),slot,L"PlotTier"));suits.Invoke();
  reinterpret_cast<PlantSeed>(Native(FarmCalls::Kind::Plant))(plot.subsystem,id,number,suits.Bool(),nullptr);
  const auto after=Now(FindPlot(id).state);if(after.stage!=1||after.plant!=number)throw std::runtime_error("The game did not keep the plant");
 }
 static void Compost(uint64_t id,std::optional<unsigned char> wanted){
  const auto plot=FindPlot(id);const auto before=Now(plot.state);auto* settings=Settings();auto* levels=Objects(plot.subsystem,L"CachedCompostData");
  const auto needed=Byte(settings->GetClassPrivate(),settings,L"CompostNeededForFertilizing");
  const auto work=FarmActions::ChooseCompost({before.stage,before.compost,before.composting},{needed,levels->Num()},wanted);
  if(!Live(Entry(levels,work.level)))throw FarmActions::Refused("that compost level is not loaded");
  reinterpret_cast<FertilizePlot>(Native(FarmCalls::Kind::Compost))(plot.subsystem,id,work.level,work.charges,nullptr);
  const auto after=Now(FindPlot(id).state);if(after.compost!=work.level||after.composting!=needed)throw std::runtime_error("The game did not keep the compost");
 }
 // The plant data of a growing plot. The game's harvest and cure use it without checking it.
 static UObject* Growing(const Visible& plot){
  auto* plant=Entry(Plants(),plot.plant);
  if(plot.plant==0xffff||!Live(plant)||!plant->GetClassPrivate()->IsChildOf(Find<UClass>(L"/Script/Dominion.FarmPlantDataAsset"))||!Live(Entry(Objects(plant,L"Stages"),plot.growth)))throw FarmActions::Refused("the plant on this plot is not loaded");
  return plant;
 }
 // The crop and any seeds drop on the plot, as after a harvest by spell: not by hand, no tool, one stack.
 static void Harvest(uint64_t id){
  const auto plot=FindPlot(id);const auto before=Now(plot.state);FarmActions::CheckHarvest(before.stage);
  auto* plant=Growing(before);
  // A bush goes back one growth step, which must exist.
  if(Boolean(plant->GetClassPrivate(),plant,L"bIsBerryBush")&&!before.growth)throw FarmActions::Refused("the plant on this plot is not loaded");
  auto* slot=Slot(plot.subsystem,id);auto* levels=Objects(plot.subsystem,L"CachedCompostData");
  if(!Live(Object(slot,L"PlantMeshComponent"))||!Live(Object(plant,L"HarvestableItem"))||!Live(Entry(levels,0))||!Live(Entry(levels,before.compost)))throw FarmActions::Refused("this plot is not fully loaded");
  reinterpret_cast<HarvestPlot>(Native(FarmCalls::Kind::Harvest))(plot.subsystem,id,1.f,nullptr,false,nullptr,true);
  const auto after=Now(FindPlot(id).state);if(after.stage!=0&&after.stage!=1)throw std::runtime_error("The game did not harvest the plot");
 }
 static void Cure(uint64_t id){
  const auto plot=FindPlot(id);const auto before=Now(plot.state);FarmActions::CheckCure(before.stage);Growing(before);
  reinterpret_cast<HealDisease>(Native(FarmCalls::Kind::Cure))(plot.subsystem,id,false,nullptr);
  const auto after=Now(FindPlot(id).state);if(after.stage!=1&&after.stage!=2)throw std::runtime_error("The game did not cure the plot");
 }
public:
 static bool Installed(){return updateHook!=nullptr;}
 // One request from Lua. Game thread only. Never installs a hook.
 static std::string Act(const FarmActions::Request& request){
  switch(request.op){
  case FarmActions::Op::Read:return Read(request.plot);
  case FarmActions::Op::Water:Water(request.plot,request.water);break;
  case FarmActions::Op::Till:Till(request.plot);break;
  case FarmActions::Op::Plant:if(!request.plant)throw FarmActions::Refused("that plant does not exist");Plant(request.plot,*request.plant);break;
  case FarmActions::Op::Compost:Compost(request.plot,request.compost);break;
  case FarmActions::Op::Harvest:Harvest(request.plot);break;
  case FarmActions::Op::Cure:Cure(request.plot);break;
  }
  return {};
 }
 static void Install(std::function<void(const std::string&)> logger){
  if(updateHook)return;report=std::move(logger);
  Layout();Locate();
  updateHook=std::make_unique<PLH::x64Detour>(updateTarget,reinterpret_cast<uint64_t>(&Filter),&updateOriginal);
  if(!updateHook->hook()){updateHook.reset();throw std::runtime_error("Native farm callback could not bind");}
  if(report)report("FARM_CALLBACKS_BOUND version=1");
 }
 static void Update(UObject* subsystem){
  if(!updateHook||!Live(subsystem))return;
  auto* map=reinterpret_cast<FScriptMap*>(reinterpret_cast<char*>(subsystem)+mapOffset);
  auto layout=FScriptMap::GetScriptLayout(8,8,State()->GetPropertiesSize(),8);
  if(map->GetMaxIndex()<0||map->GetMaxIndex()>1000000)throw std::runtime_error("Farm plot map count differs");
  for(int i=0;i<map->GetMaxIndex();++i)if(map->IsValidIndex(i)){
   auto* pair=static_cast<unsigned char*>(map->GetData(i,layout));auto id=*reinterpret_cast<uint64_t*>(pair);auto* state=pair+layout.ValueOffset;
   if(auto position=Position(subsystem,id,state);position&&WorldScalar(subsystem->GetWorld(),L"RuneSchemaFarmProtection",*position)>0)Wet(subsystem,id,state,true);
  }
 }
 static double Harvest(UObject* object,UFunction* fn,void* frame){
  auto* plot=Field(fn,L"PlotID");if(plot->GetSize()!=8)throw std::runtime_error("Farm harvest plot ID differs");auto id=*plot->ContainerPtrToValuePtr<uint64_t>(frame);
  std::vector<UObject*> list;UObjectGlobals::FindAllOf(L"FarmingSubsystem",list);
  for(auto* subsystem:list)if(Live(subsystem)&&subsystem->GetWorld()==object->GetWorld()){
   Call slot(subsystem,L"BP_GetFarmSlotActor");slot.Copy(L"PlotID",&id);slot.Invoke();if(auto* component=slot.Result();Live(component)){
    Call location(component,L"K2_GetComponentLocation");location.Invoke();if(location.Prop(L"ReturnValue")->GetSize()!=sizeof(Vec3))throw std::runtime_error("Farm harvest position differs");
    return WorldScalar(object->GetWorld(),L"RuneSchemaFarmHarvestMultiplier",*static_cast<Vec3*>(location.Data(L"ReturnValue")),1);
   }
  }return 1;
 }
 static void Stop(){if(updateHook)updateHook->unHook();updateHook.reset();for(auto& [_,clone]:clones){for(auto* stage:clone.stages)stage->ClearRootSet();if(clone.plant)clone.plant->ClearRootSet();}clones.clear();quantization.clear();broadcast=nullptr;localWater=nullptr;updateTarget=0;}
};
}
