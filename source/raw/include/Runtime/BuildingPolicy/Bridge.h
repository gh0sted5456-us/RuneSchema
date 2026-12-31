#pragma once
#include "Destruction.h"
#include "Placement.h"
#include "Support.h"
#include "Damage.h"
#include "Overlay.h"
#include "WorldEffects.h"
#include "Farming.h"
#include "ResourceYield.h"
#include "EnemySpawns.h"
#include "AIPassivity.h"
#include "PlayerPhasing.h"
#include "AdapterState.h"
#include "CraftingCosts.h"
#include "MaterialMenus.h"
#include "ProviderArrivals.h"
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/DeferredHookCleanup.h"
#include "Utility/Logging.h"
#include <Unreal/Hooks.hpp>
#include <Unreal/AActor.hpp>
#include <Unreal/World.hpp>
#include <Unreal/UObjectArray.hpp>
#include <unordered_set>

namespace PS::Buildings {
class Bridge {
 struct WorldState { WeakObject manager;std::unique_ptr<PieceEffects> damage;std::unique_ptr<WorldEffects> effects;AdapterState support,farming; };
 struct OverlayState { WeakObject provider;BuildingGlow overlay; };
 std::unordered_map<UWorld*,WorldState> worlds;
 std::unordered_map<UObject*,OverlayState> overlays;
 Hook::GlobalCallbackId begin=Hook::ERROR_ID,tick=Hook::ERROR_ID,created=Hook::ERROR_ID;
 struct Arrival {UObject* object;int32 index;bool operator==(const Arrival&)const=default;};
 ProviderArrivals<Arrival> arrivals;
 // Set by the first engine tick, which Start always asks for; until then providers only queue.
 std::atomic<DWORD> gameThread{0};
 FName providerVersionName{NAME_None};
 struct ProviderClassCacheEntry {FName name;bool isProvider=false;};
 std::mutex providerClassGate;
 std::unordered_map<UClass*,ProviderClassCacheEntry> providerClassCache;
 bool IsBlueprintProviderClass(UClass* cls){
  if(!cls||cls->HasAnyClassFlags(CLASS_Native))return false;
  const FName className=cls->GetFName();
  {
   std::lock_guard lock(providerClassGate);
   if(const auto it=providerClassCache.find(cls);it!=providerClassCache.end()&&it->second.name==className)return it->second.isProvider;
  }
  const bool found=cls->GetFunctionByNameInChain(providerVersionName)!=nullptr;
  std::lock_guard lock(providerClassGate);
  if(providerClassCache.size()>=2048)providerClassCache.clear();
  providerClassCache[cls]={className,found};
  return found;
 }
 bool OnGameThread()const{return GetCurrentThreadId()==gameThread.load(std::memory_order_acquire);}
 ProcessEventDispatch::Route event,afterEvent;
 struct HarvestFrame {UObject* owner;UFunction* function;void* frame;float original;};
 std::vector<HarvestFrame> harvestFrames;
 EnemySpawns enemies;
 AIPassivity aiPassivity;
 MaterialCosts materials;
 CraftingCosts crafting;
 MaterialMenus menus;
 std::unordered_map<UWorld*,std::unique_ptr<PlayerPhasing>> phasing;
 std::unordered_set<std::string> reported;
 bool bound=false,placementBound=false;
 float elapsed=0;
 bool discovered=false;
 float farmElapsed=0;
 void RestoreDamage(WorldState& state,UWorld* world)noexcept{
  try{
   if(state.damage&&state.damage->Pending())
    if(auto* manager=state.manager.Get();Live(manager)&&manager->GetWorld()==world)state.damage->Update(manager,world,false);
  }catch(...){}
 }
 void Note(const std::string& message){
  if(message.find("FAILED")!=std::string::npos){
   if(reported.size()>=128||!reported.insert(message).second)return;
   PS::Log<LogLevel::Warning>(STR("[RS-WLD-001] [BUILDING-POLICY] {}\n"),PS::ToWideSafe(message));return;
  }
  PS::Log<LogLevel::Normal>(STR("[BUILDING-POLICY] {}\n"),PS::ToWideSafe(message));
 }
 void Bind(){
  if(bound)return;
  auto logger=[this](const std::string& message){Note(message);};
  SupportTick::SetLogger(logger);
  try{if(!placementBound){Placement::Install(logger);placementBound=true;}DestructionGuard::Install(logger);}catch(...){DestructionGuard::Clear();throw;}
  bound=true;
  try{materials.InstallNative(logger);}catch(const std::exception& error){Note(std::string("BUILDING_MENU_BIND_FAILED ")+error.what());}
  try{crafting.InstallNative();}catch(const std::exception& error){Note(std::string("CRAFTING_MENU_BIND_FAILED ")+error.what());}
  Note("NATIVE_CALLBACKS_BOUND version=1");
 }
 void Add(UObject* owner){
  if(!owner||!IsBlueprintProviderClass(owner->GetClassPrivate()))return;
  if(!Register(owner))return;
  try{Bind();}catch(...){providers.pop_back();throw;}
  try{
   Call server(Find<UObject>(L"/Script/Engine.Default__KismetSystemLibrary"),L"IsServer");server.Object(L"WorldContextObject",owner);server.Invoke();
   if(server.Bool()){
    if(owner->GetFunctionByNameInChain(L"RuneSchemaFarmProtection"))worlds[owner->GetWorld()].farming.Update(
     [this]{Farming::Install([this](const std::string& message){Note(message);});},
     [this](const char* error){Note(std::string("FARM_BIND_FAILED ")+error+"; optional farm protection is unavailable in this world. Native farming and other policies continue.");});
    if(owner->GetFunctionByNameInChain(L"RuneSchemaResourceYieldMultiplier"))try{ResourceYield::Install([this](const std::string& message){Note(message);});}catch(const std::exception& e){Note(std::string("RESOURCE_BIND_FAILED ")+e.what());}
   }
  }catch(const std::exception& e){Note(std::string("WORLD_AUTHORITY_FAILED ")+e.what());}
  EnsureTick();Note("BLUEPRINT_PROVIDER "+RC::to_string(owner->GetPathName()));
 }
 // BeginPlay cannot be the only notice: on game 1.1 with UE4SS 4.0.0 the hook fired for no actor in
 // our tests, and ReceiveBeginPlay does not arrive for an actor without that graph.
 // Runs for every constructed object on any thread; fast-skips native classes and caches per-Blueprint class.
 void Created(UObject* object){
  if(object&&!object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject))){
   if(auto* cls=object->GetClassPrivate();cls&&!cls->HasAnyClassFlags(CLASS_Native)&&object->IsA<AActor>()&&IsBlueprintProviderClass(cls))Expect(object);
  }
  // A provider loaded off the game thread wakes the update from the next game-thread construction.
  if(arrivals.Pending()&&OnGameThread())EnsureTick();
 }
 void Expect(UObject* object){if(!arrivals.Push({object,object->GetInternalIndex()})&&OnGameThread())Note("REGISTER_FAILED too many building policy providers are waiting");}
 // AActor::ProcessEvent silently skips calls until the world is initialized, which reads as version 0.
 static bool Answers(UObject* owner){
  if(Field(owner->GetFunctionByNameInChain(L"RuneSchemaBuildingPolicyVersion"),L"ReturnValue")->GetSize()!=4)return true;
  Call call(owner,L"RuneSchemaBuildingPolicyVersion");call.Invoke();return *static_cast<int*>(call.Data(L"ReturnValue"))!=0;
 }
 bool Settle(const Arrival& arrival,unsigned& tries)noexcept{
  try{
   auto* item=FUObjectArray::IndexToObject(arrival.index);auto* owner=arrival.object;
   if(!item||item->GetUObject()!=owner||!Live(owner))return true;
   if(owner->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedInitialization|RF_NeedLoad|RF_NeedPostLoad))||!owner->GetWorld())return false;
   if(!owner->GetFunctionByNameInChain(L"RuneSchemaBuildingPolicyVersion"))return true;
   Call destroyed(owner,L"IsActorBeingDestroyed");destroyed.Invoke();if(destroyed.Bool())return true;
   if(!Answers(owner)&&++tries<600)return false; // About a minute, then Register reports it.
   Add(owner);
  }catch(const std::exception& e){Note(std::string("REGISTER_FAILED ")+e.what());}
  return true;
 }
public:
 void EnsureTick(){if(tick!=Hook::ERROR_ID||begin==Hook::ERROR_ID)return;Hook::FCallbackOptions options{};options.OwnerModName=STR("RuneSchema");options.HookName=STR("BuildingPolicyBridge");tick=Hook::RegisterEngineTickPostCallback([this](Hook::TCallbackIterationData<void>& callback,UEngine*,float delta,bool){RunTick(callback,delta);},options);}
 ~Bridge(){Stop();}
 void Start(){
  if(begin!=Hook::ERROR_ID)return;
  crafting.ObserveMenu=[this](UObject* controller,UObject* recipe,bool allowed){menus.Crafting(controller,recipe,allowed);EnsureTick();};
  materials.ObserveMenu=[this](UObject* controller,UObject* slot,bool allowed){menus.Building(controller,slot,allowed);EnsureTick();};
  try{Placement::Install([this](const std::string& message){Note(message);});placementBound=true;}catch(const std::exception& e){Note(std::string("REGISTER_FAILED ")+e.what());}
  Hook::FCallbackOptions options{};options.OwnerModName=STR("RuneSchema");options.HookName=STR("BuildingPolicyBridge");
  enemies.SetLogger([this](const std::string& message){Note(message);});
  aiPassivity.SetLogger([this](const std::string& message){Note(message);});
  begin=Hook::RegisterBeginPlayPostCallback([this](Hook::TCallbackIterationData<void>&,AActor* owner){try{Add(owner);enemies.Begin(owner);aiPassivity.Begin(owner);if(!enemies.Empty()||aiPassivity.NeedsTick())EnsureTick();}catch(const std::exception& e){Note(std::string("REGISTER_FAILED ")+e.what());}},options);
  providerVersionName=FName(L"RuneSchemaBuildingPolicyVersion",FNAME_Add);
  Hook::FCallbackOptions observe{};observe.bReadonly=true;observe.OwnerModName=STR("RuneSchema");observe.HookName=STR("BuildingPolicyBridgeCreated");
  created=Hook::RegisterStaticConstructObjectPostCallback([this](Hook::TCallbackIterationData<UObject*>& callback,const FStaticConstructObjectParameters&){try{Created(callback.GetCurrentResolvedReturnValue());}catch(const std::exception& e){if(OnGameThread())Note(std::string("REGISTER_FAILED ")+e.what());}},observe);
  event=ProcessEventDispatch::Add(ProcessEventDispatch::Phase::Pre,{
   L"CraftRecipe",L"Server_CraftRecipe",L"CanCraftRecipe",L"GetMaxAmountCraftableOfRecipe",L"HasRequiredConsumedItemsForRecipe",
   L"CanBeDestroyedByPlayer",L"TrySpawnPieceAtLocation",L"OnPieceHovered",L"OnPieceSelected",
   L"ReceiveBeginPlay",L"Server_TryHarvestPlot",L"Server_SpawnBuilding"
  },"BuildingPolicyBridgePre",[this](Hook::TCallbackIterationData<void>& callback,UObject* object,UFunction* fn,void* params){
   if(!object||!fn)return;
   static const FName beginName(L"ReceiveBeginPlay",FNAME_Add),harvestName(L"Server_TryHarvestPlot",FNAME_Add),spawnName(L"Server_SpawnBuilding",FNAME_Add);
   const auto name=fn->GetFName();
   if(CraftingCosts::Matches(name))try{crafting.Before(object,fn,params);}catch(const std::exception& e){Note(std::string("CRAFTING_MATERIAL_FAILED ")+e.what());}
   static const FName destroyName(L"CanBeDestroyedByPlayer",FNAME_Add),tryName(L"TrySpawnPieceAtLocation",FNAME_Add),hoverName(L"OnPieceHovered",FNAME_Add),selectedName(L"OnPieceSelected",FNAME_Add);
   if(name==tryName||name==hoverName||name==selectedName)try{materials.Before(object,fn,params);}catch(const std::exception& e){Note(std::string("BUILDING_MATERIAL_FAILED ")+e.what());}
   if(name==destroyName){
    try{
     auto* input=CastField<FObjectPropertyBase>(Field(fn,L"DestroyingPlayerController"));if(!params||!input)return;
     auto result=OwnDismantlePermission(object,input->GetObjectPropertyValue(input->ContainerPtrToValuePtr<void>(params)));
     if(result){auto* output=Field(fn,L"ReturnValue");if(output->GetSize()!=1)throw std::runtime_error("Building dismantle result contract differs");*output->ContainerPtrToValuePtr<unsigned char>(params)=*result?0:2;callback.PreventOriginalFunctionCall();}
    }catch(const std::exception& e){Note(std::string("DISMANTLE_PERMISSION_FAILED ")+e.what());}return;
   }

   if(name==beginName){
    try{Add(object);}catch(const std::exception& e){Note(std::string("REGISTER_FAILED ")+e.what());}return;
   }
   if(name==harvestName&&fn->GetPathName()==L"/Script/Dominion.FarmCommandComponent:Server_TryHarvestPlot"){
    try{
     if(!Live(object)||!HasWorldPolicy(object->GetWorld(),L"RuneSchemaFarmHarvestMultiplier"))return;
     Call owner(object,L"GetOwner");owner.Invoke();if(!Live(owner.Result()))return;
     Call authority(owner.Result(),L"HasAuthority");authority.Invoke();if(!authority.Bool())return;
     RefreshPolicies(object->GetWorld());double multiplier=Farming::Harvest(object,fn,params);
     auto* property=CastField<FFloatProperty>(Field(fn,L"YieldMultiplier"));if(!property)throw std::runtime_error("Farm harvest multiplier contract differs");
     auto* value=property->ContainerPtrToValuePtr<float>(params);if(!std::isfinite(*value)||*value<0)return;
     double scaled=*value*multiplier;if(scaled>std::numeric_limits<float>::max())throw std::runtime_error("Farm harvest multiplier overflow");
     if(multiplier!=1){harvestFrames.push_back({object,fn,params,*value});*value=static_cast<float>(scaled);}
    }catch(const std::exception& e){Note(std::string("FARM_HARVEST_FAILED ")+e.what());}return;
   }
   if(name!=spawnName)return;
   try{if(Placement::BlockPlacement(object,fn,params))callback.PreventOriginalFunctionCall();}catch(const std::exception& e){Note(std::string("PLACEMENT_REQUEST_FAILED ")+e.what());}
  });
  afterEvent=ProcessEventDispatch::Add(ProcessEventDispatch::Phase::Post,{
   L"CraftRecipe",L"Server_CraftRecipe",L"CanCraftRecipe",L"GetMaxAmountCraftableOfRecipe",L"HasRequiredConsumedItemsForRecipe",
   L"TrySpawnPieceAtLocation",L"OnPieceHovered",L"OnPieceSelected",
   L"ReceiveBeginPlay",L"Server_TryHarvestPlot",L"Server_SpawnBuilding",
   L"IsAiPassive",L"OnGameplayEffectAdded",L"OnGameplayEffectRemoved"
  },"BuildingPolicyBridgePost",[this](Hook::TCallbackIterationData<void>&,UObject* owner,UFunction* function,void* frame){
   if(!function)return;
   static const FName beginName(L"ReceiveBeginPlay",FNAME_Add),spawnName(L"Server_SpawnBuilding",FNAME_Add),tryName(L"TrySpawnPieceAtLocation",FNAME_Add),hoverName(L"OnPieceHovered",FNAME_Add),selectedName(L"OnPieceSelected",FNAME_Add);
   const auto name=function->GetFName();
   static const FName passiveName(L"IsAiPassive",FNAME_Add);
   static const FName effectAdded(L"OnGameplayEffectAdded",FNAME_Add),effectRemoved(L"OnGameplayEffectRemoved",FNAME_Add);
   if(name==effectAdded||name==effectRemoved)try{aiPassivity.EffectEvent(owner,function,frame);if(aiPassivity.NeedsTick())EnsureTick();}catch(const std::exception& e){Note(std::string("AI_EFFECT_EVENT_FAILED ")+e.what());}
   if(name==passiveName)try{aiPassivity.After(owner,function,frame);}catch(const std::exception& e){Note(std::string("AI_PASSIVITY_GETTER_FAILED ")+e.what());}
   if(CraftingCosts::Matches(name))crafting.After(owner,function,frame);
   if(name==tryName||name==hoverName||name==selectedName)materials.After(owner,function,frame);
   if(name==beginName)try{enemies.Begin(owner);aiPassivity.Begin(owner);if(!enemies.Empty()||aiPassivity.NeedsTick())EnsureTick();}catch(const std::exception& e){Note(std::string("ENEMY_SPAWN_POLICY_FAILED ")+e.what());}
   if(harvestFrames.empty())return;
   for(size_t i=harvestFrames.size();i;--i){auto saved=harvestFrames[i-1];if(saved.owner==owner&&saved.function==function&&saved.frame==frame){*Field(function,L"YieldMultiplier")->ContainerPtrToValuePtr<float>(frame)=saved.original;harvestFrames.erase(harvestFrames.begin()+i-1);break;}}
  });
  EnsureTick();
 }
 void RunTick(Hook::TCallbackIterationData<void>&,float delta){
   PS::DeferredHookCleanup::Scope cleanupScope;
   if(tick==Hook::ERROR_ID)return;
   crafting.OnTick();aiPassivity.CaptureGameThread();gameThread.store(GetCurrentThreadId(),std::memory_order_release);
   menus.Frame();
   for(auto& [_,state]:phasing)try{state->Input();}catch(const std::exception& e){Note(std::string("PLAYER_PHASE_INPUT_FAILED ")+e.what());}
   elapsed+=delta;if(elapsed<.1f)return;float step=elapsed;elapsed=0;
   try{
    farmElapsed+=step;
    if(!discovered){
     discovered=true;std::vector<UObject*> actors;UObjectGlobals::FindAllOf(L"Actor",actors);
     for(auto* actor:actors)if(Live(actor)&&actor->GetFunctionByNameInChain(L"RuneSchemaBuildingPolicyVersion"))Expect(actor);
    }
    arrivals.Drain([this](const Arrival& arrival,unsigned& tries){return Settle(arrival,tries);});
    std::unordered_set<UWorld*> activeWorlds;
    std::unordered_set<UWorld*> authorityWorlds;
    for(auto& p:providers)if(auto* owner=p.owner.Get();Live(owner)&&owner->GetWorld())activeWorlds.insert(owner->GetWorld());
    for(auto* world:activeWorlds){RefreshPolicies(world);RefreshActivity(world);}
    menus.Update([this](const std::string& message){Note(message);});
    for(auto it=phasing.begin();it!=phasing.end();){
     if(!activeWorlds.contains(it->first)||!HasWorldPolicy(it->first,L"RuneSchemaPlayerPhasing")){
      it->second->Clear();it=phasing.erase(it);
     }else ++it;
    }
    for(auto* world:activeWorlds)try{
     if(HasWorldPolicy(world,L"RuneSchemaPlayerPhasing")){
      auto& state=phasing[world];if(!state)state=std::make_unique<PlayerPhasing>();state->Update(world,step);
     }
    }catch(const std::exception& e){Note(std::string("PLAYER_PHASE_UPDATE_FAILED ")+e.what());}
    for(auto it=worlds.begin();it!=worlds.end();)if(!activeWorlds.contains(it->first)){
     RestoreDamage(it->second,it->first);it=worlds.erase(it);
    }else ++it;
    std::unordered_set<UObject*> visible;
    for(auto* world:activeWorlds)for(auto* owner:Providers(world,L"RuneSchemaBuildingOverlayEnabled"))
     if(owner->GetFunctionByNameInChain(L"RuneSchemaBuildingOverlayMaterial")&&owner->GetFunctionByNameInChain(L"RuneSchemaBuildingOverlayEnabled"))visible.insert(owner);
    for(auto it=overlays.begin();it!=overlays.end();)if(!visible.contains(it->first)||it->second.provider.Get()!=it->first){
     it->second.overlay.Clear();it=overlays.erase(it);
    }else ++it;
    for(auto* world:activeWorlds){
     auto& state=worlds[world];
     Call server(Find<UObject>(L"/Script/Engine.Default__KismetSystemLibrary"),L"IsServer");server.Object(L"WorldContextObject",world);server.Invoke();
     if(server.Bool()){
      authorityWorlds.insert(world);
      try{if(!state.effects)state.effects=std::make_unique<WorldEffects>();state.effects->Update(world,step);}catch(const std::exception& e){Note(std::string("PLAYER_EFFECTS_UPDATE_FAILED ")+e.what());}
     }
     const bool damage=HasWorldPolicy(world,L"RuneSchemaBlocksBuildingDamage");
     const bool support=HasWorldPolicy(world,L"RuneSchemaForceBuildingSupport");
     if(!support&&!NeedsPolicyUpdate(damage,state.damage&&state.damage->Pending()))continue;
     auto* manager=state.manager.Get();
     if(!Live(manager)||manager->GetWorld()!=world){
      std::vector<UObject*> list;UObjectGlobals::FindAllOf(L"GlobalBuildingManager",list);
      manager=nullptr;for(auto* candidate:list)if(Live(candidate)&&candidate->GetWorld()==world){manager=candidate;break;}
     }
     if(!manager)continue;
     if(state.manager.Get()!=manager){state.manager=manager;state.damage.reset();state.support={};}
     Call authority(manager,L"HasAuthority");authority.Invoke();
     if(authority.Bool()){
      authorityWorlds.insert(world);
      try{
       if(damage&&!state.damage)state.damage=std::make_unique<PieceEffects>();
       if(state.damage)state.damage->Update(manager,world,damage);
      }catch(const std::exception& e){Note(std::string("BUILDING_DAMAGE_UPDATE_FAILED ")+e.what());}
      if(support)state.support.Update([&]{SupportTick::Update(manager);},[this](const char* error){Note(std::string("SUPPORT_UPDATE_FAILED ")+error+"; optional support override is unavailable for this manager. Native stability and other policies continue.");});
     }
    }
    for(auto* owner:visible)if(Live(owner)){
     auto& state=overlays[owner];if(state.provider.Get()!=owner){state.overlay.Clear();state.provider=owner;}state.overlay.Update(owner,step);
    }
    if(farmElapsed>=1.f){
     farmElapsed=0;
     std::unordered_set<UWorld*> farms;
     if(Farming::Installed())for(auto* world:authorityWorlds)if(HasWorldPolicy(world,L"RuneSchemaFarmProtection"))farms.insert(world);
     if(!farms.empty()){
      std::vector<UObject*> list;UObjectGlobals::FindAllOf(L"FarmingSubsystem",list);
      for(auto* subsystem:list)if(Live(subsystem)&&farms.contains(subsystem->GetWorld()))Farming::Update(subsystem);
     }
    }
    enemies.Update();
    try{aiPassivity.Update(authorityWorlds,step);}catch(const std::exception& e){Note(std::string("AI_PASSIVITY_UPDATE_FAILED ")+e.what());}if(discovered&&!arrivals.Pending()&&activeWorlds.empty()&&overlays.empty()&&phasing.empty()&&menus.Empty()&&enemies.Empty()&&!aiPassivity.NeedsTick()&&(!Farming::Installed()||authorityWorlds.empty())){PS::DeferredHookCleanup::Retire(std::exchange(tick,Hook::ERROR_ID));}
   }catch(const std::exception& e){Note(std::string("TICK_FAILED ")+e.what());}
 }
 void Stop()noexcept{
  for(auto id:{begin,created,tick})if(id!=Hook::ERROR_ID)Hook::UnregisterCallback(id);begin=created=tick=Hook::ERROR_ID;
  ProcessEventDispatch::Remove(event);ProcessEventDispatch::Remove(afterEvent);
  for(auto& [world,state]:worlds){RestoreDamage(state,world);try{if(state.effects)state.effects->Stop();}catch(...){}}
  aiPassivity.Stop();
  try{enemies.Stop();ResourceYield::Stop();Farming::Stop();DestructionGuard::Clear();Placement::Clear();SupportTick::Clear();for(auto& [_,state]:overlays)state.overlay.Clear();}catch(...){}
   menus.Clear();crafting.Clear();materials.Clear();phasing.clear();providers.clear();overlays.clear();worlds.clear();harvestFrames.clear();arrivals.Clear();{std::lock_guard lock(providerClassGate);providerClassCache.clear();}bound=placementBound=discovered=false;elapsed=farmElapsed=0;
 }
};
}
