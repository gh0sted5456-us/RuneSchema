#pragma once
#include "Reflection.h"
#include "Core/WorldPolicyActivity.h"
#include "Core/AIPassivityPolicy.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace PS::Buildings {
struct Provider { WeakObject owner;WorldPolicyActivity activity; };
inline std::vector<Provider> providers;

inline void Check(UFunction* fn,const wchar_t* name,const wchar_t* type,int size){
 auto* p=Field(fn,name);
 if(!p->HasAnyPropertyFlags(CPF_Parm)||p->GetClass().GetName()!=type||p->GetSize()!=size)
  throw std::runtime_error("Building policy parameter contract differs: "+RC::to_string(name));
}
inline void CheckParameters(UFunction* fn,int expected,bool allowNamedOutput=false){
 int count=0;for(auto* p:TFieldRange<FProperty>(fn,EFieldIterationFlags::Default))if(p->HasAnyPropertyFlags(CPF_Parm)){
  ++count;if(p->GetOffset_Internal()<0||p->GetSize()<=0||p->GetOffset_Internal()+p->GetSize()>fn->GetParmsSize())throw std::runtime_error("Policy parameter exceeds its native frame");
 }
 auto* result=Field(fn,L"ReturnValue");
 if(count!=expected||(!result->HasAnyPropertyFlags(CPF_ReturnParm)&&
    !(allowNamedOutput&&result->HasAnyPropertyFlags(CPF_OutParm))))throw std::runtime_error("Policy callback parameter contract differs");
}
inline void CheckPosition(UFunction* fn){
 Check(fn,L"Position",L"StructProperty",sizeof(Vec3));
 auto* p=CastField<FStructProperty>(Field(fn,L"Position"));
 if(!p||p->GetStruct()->GetPathName()!=L"/Script/CoreUObject.Vector")throw std::runtime_error("Building policy position type differs");
}
// Optional and advisory. Bad signatures cannot invalidate a v1 provider.
inline WorldPolicyActivity SampleActivity(UObject* owner)noexcept{
 constexpr auto query=L"RuneSchemaWorldPolicyEnabled";
 try{
  auto* fn=owner->GetFunctionByNameInChain(query);if(!fn)return {};
  // Cooked Blueprint graphs may expose a named output rather than a native return.
  CheckParameters(fn,2,true);
  Check(fn,L"Policy",L"NameProperty",sizeof(FName));Check(fn,L"ReturnValue",L"BoolProperty",1);
  auto* key=Field(fn,L"Policy");auto* result=Field(fn,L"ReturnValue");
  if(key->HasAnyPropertyFlags(CPF_OutParm|CPF_ReturnParm|CPF_ReferenceParm)
     ||key->GetArrayDim()!=1||result->GetArrayDim()!=1
     ||(result->GetOffset_Internal()>=key->GetOffset_Internal()&&
        result->GetOffset_Internal()<key->GetOffset_Internal()+key->GetSize()))return {};
  return WorldPolicyActivity::Sample([&](const wchar_t* name){
   if(!owner->GetFunctionByNameInChain(name))return true;
   Call call(owner,query);
   if(call.fn!=fn)throw std::runtime_error("World policy query changed during refresh");
   const FName policy(name,FNAME_Add);call.Copy(L"Policy",&policy);call.Invoke();return call.Bool();
  });
 }catch(...){return {};}
}
inline bool Register(UObject* object){
 if(!Live(object)||!object->GetWorld())return false;
 for(auto& entry:providers)if(entry.owner.Get()==object)return false;
 auto* version=object->GetFunctionByNameInChain(L"RuneSchemaBuildingPolicyVersion");
 if(!version)return false;
 Check(version,L"ReturnValue",L"IntProperty",4);
 Call call(object,L"RuneSchemaBuildingPolicyVersion");call.Invoke();
 if(*static_cast<int*>(call.Data(L"ReturnValue"))!=1)throw std::runtime_error("Unsupported building policy version");
 for(auto name:{L"RuneSchemaForceBuildingSupport",L"RuneSchemaBlocksBuildingDamage",L"RuneSchemaBlocksBuildingPlacement",L"RuneSchemaBuildingOverlayEnabled",L"RuneSchemaPlayerPhasing",L"RuneSchemaFreeBuildingMaterials",L"RuneSchemaFreeCraftingMaterials"}){
  auto* fn=object->GetFunctionByNameInChain(name);if(!fn)continue;
  CheckPosition(fn);Check(fn,L"ReturnValue",L"BoolProperty",1);
 }
 if(auto* fn=object->GetFunctionByNameInChain(L"RuneSchemaBlocksBuildingDestruction")){
  CheckPosition(fn);Check(fn,L"Reason",L"IntProperty",4);Check(fn,L"ReturnValue",L"BoolProperty",1);
 }
 if(auto* fn=object->GetFunctionByNameInChain(L"RuneSchemaValidateBuildingPlacement")){
  CheckPosition(fn);Check(fn,L"State",L"IntProperty",4);Check(fn,L"ReturnValue",L"IntProperty",4);
 }
 if(auto* fn=object->GetFunctionByNameInChain(L"RuneSchemaRefreshBuildingPolicy"))
  if(fn->GetParmsSize()!=0)throw std::runtime_error("Building policy refresh must have no parameters");
 if(auto* fn=object->GetFunctionByNameInChain(L"RuneSchemaBuildingOverlayMaterial")){
  auto* p=CastField<FObjectPropertyBase>(Field(fn,L"ReturnValue"));
  if(!p||p->GetSize()!=8)throw std::runtime_error("Building overlay material return differs");
 }
 for(auto* name:{L"RuneSchemaFarmProtection",L"RuneSchemaFarmHarvestMultiplier",L"RuneSchemaResourceRespawnMultiplier",L"RuneSchemaResourceYieldMultiplier",L"RuneSchemaPlayerCarryWeight",L"RuneSchemaPlayerVitality",L"RuneSchemaEnemySpawnMultiplier"})if(auto* fn=object->GetFunctionByNameInChain(name)){
  CheckPosition(fn);Check(fn,L"ReturnValue",L"DoubleProperty",8);
 }
 if(auto* fn=object->GetFunctionByNameInChain(L"RuneSchemaAIPassivity")){
  CheckPosition(fn);Check(fn,L"ReturnValue",L"IntProperty",4);
  int count=0;for(auto* p:TFieldRange<FProperty>(fn,EFieldIterationFlags::Default))if(p->HasAnyPropertyFlags(CPF_Parm))++count;
  if(count!=2||!Field(fn,L"ReturnValue")->HasAnyPropertyFlags(CPF_ReturnParm))throw std::runtime_error("AI passivity requires Position and one int32 return value");
 }
 auto* aiCount=object->GetFunctionByNameInChain(L"RuneSchemaAIEffectCount");
 auto* aiData=object->GetFunctionByNameInChain(L"RuneSchemaAIEffectData");
 auto* aiInstigator=object->GetFunctionByNameInChain(L"RuneSchemaAIEffectInstigator");
 auto* aiSource=object->GetFunctionByNameInChain(L"RuneSchemaAIEffectSource");
 if(aiCount||aiData||aiInstigator||aiSource){
  if(!aiCount||!aiData||!aiInstigator||!aiSource)throw std::runtime_error("AI effect providers require Count, Data, Instigator and Source callbacks");
  Check(aiCount,L"ReturnValue",L"IntProperty",4);CheckParameters(aiCount,1);
  for(auto* fn:{aiData,aiInstigator,aiSource}){CheckPosition(fn);Check(fn,L"Index",L"IntProperty",4);CheckParameters(fn,3);}
  auto* result=CastField<FClassProperty>(Field(aiData,L"ReturnValue"));if(!result||result->GetSize()!=sizeof(UObject*))throw std::runtime_error("AI effect class return differs");
  for(auto* fn:{aiInstigator,aiSource})Check(fn,L"ReturnValue",L"ObjectProperty",sizeof(UObject*));
 }
 auto* count=object->GetFunctionByNameInChain(L"RuneSchemaPlayerEffectCount");
 auto* data=object->GetFunctionByNameInChain(L"RuneSchemaPlayerEffectData");
 if(bool(count)!=bool(data))throw std::runtime_error("World player effect callbacks must provide both count and data");
 if(count){
  Check(count,L"ReturnValue",L"IntProperty",4);CheckPosition(data);Check(data,L"Index",L"IntProperty",4);
  auto* result=CastField<FClassProperty>(Field(data,L"ReturnValue"));
  if(!result||result->GetSize()!=sizeof(UObject*))throw std::runtime_error("World policy effect class return differs");
 }
 Provider value;value.owner=object;value.activity=SampleActivity(object);providers.push_back(std::move(value));return true;
}
inline std::vector<UObject*> Providers(UWorld* world,const wchar_t* policy=nullptr){
 std::vector<UObject*> result;
 for(auto it=providers.begin();it!=providers.end();){
  auto* owner=it->owner.Get();
  if(!Live(owner)){it=providers.erase(it);continue;}
  if(owner->GetWorld()==world&&(!policy||it->activity.Allows(policy)))result.push_back(owner);++it;
 }
 return result;
}
inline bool HasWorldPolicy(UWorld* world,const wchar_t* name){
 for(auto& provider:providers)if(provider.activity.Allows(name))
  if(auto* owner=provider.owner.Get();Live(owner)&&owner->GetWorld()==world&&owner->GetFunctionByNameInChain(name))return true;
 return false;
}
inline void RefreshActivity(UWorld* world){
 // Never hold a vector iterator across Blueprint dispatch. Native callbacks
 // only read the completed snapshot, including during a reentrant query.
 for(auto* owner:Providers(world)){
  if(!Live(owner))continue;
  auto next=SampleActivity(owner);
  for(auto& p:providers)if(p.owner.Get()==owner){p.activity=next;break;}
 }
}
inline void RefreshPolicies(UWorld* world){
 for(auto* owner:Providers(world))if(owner->GetFunctionByNameInChain(L"RuneSchemaRefreshBuildingPolicy")){Call call(owner,L"RuneSchemaRefreshBuildingPolicy");call.Invoke();}
}
inline bool ProviderBool(UObject* owner,const wchar_t* name,Vec3 position){
 if(!std::isfinite(position.x)||!std::isfinite(position.y)||!std::isfinite(position.z))throw std::runtime_error("Building policy position is not finite");
 if(!owner->GetFunctionByNameInChain(name))return false;
 Call call(owner,name);call.Copy(L"Position",&position);call.Invoke();return call.Bool();
}
inline bool PolicyBool(UWorld* world,const wchar_t* name,Vec3 position,bool refresh=true){
 if(refresh)RefreshPolicies(world);
 for(auto* owner:Providers(world,name))if(ProviderBool(owner,name,position))return true;
 return false;
}
inline bool BlocksDestruction(UWorld* world,Vec3 position,unsigned char reason){
 RefreshPolicies(world);
 for(auto* owner:Providers(world,L"RuneSchemaBlocksBuildingDestruction"))if(owner->GetFunctionByNameInChain(L"RuneSchemaBlocksBuildingDestruction")){
  Call call(owner,L"RuneSchemaBlocksBuildingDestruction");call.Copy(L"Position",&position);int value=reason;call.Copy(L"Reason",&value);call.Invoke();if(call.Bool())return true;
 }
 return false;
}
inline unsigned char ValidatePlacement(UWorld* world,Vec3 position,unsigned char state){
 RefreshPolicies(world);
 if(PolicyBool(world,L"RuneSchemaBlocksBuildingPlacement",position,false))return 9;
 int result=state;
 for(auto* owner:Providers(world,L"RuneSchemaValidateBuildingPlacement"))if(owner->GetFunctionByNameInChain(L"RuneSchemaValidateBuildingPlacement")){
  Call call(owner,L"RuneSchemaValidateBuildingPlacement");call.Copy(L"Position",&position);call.Copy(L"State",&result);call.Invoke();int next=*static_cast<int*>(call.Data(L"ReturnValue"));
  if(next<0||next>13)throw std::runtime_error("Building policy placement state out of range");result=next;
 }
 return static_cast<unsigned char>(result);
}
}
