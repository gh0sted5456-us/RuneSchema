#pragma once
#include "Core/GamePassDirectConnect.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/DeferredHookCleanup.h"
#include "Runtime/Storefront.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/WeakObjectHandle.h"
#include <safetyhook.hpp>

namespace PS::GamePassDirectConnect {
using namespace RC;using namespace RC::Unreal;
namespace AH=DragonWilds::ActorHelper;namespace C=DragonWilds::ReflectedContract;
inline SafetyHookMid Gate;
inline ProcessEventDispatch::Route Widgets;
inline Hook::GlobalCallbackId Tick=Hook::ERROR_ID;
inline WeakObjectHandle Pending;
inline WeakObjectHandle CachedScreenType;
inline bool Reported=false;
inline bool Alive(UObject* object){return object&&!object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed));}
inline UObject* Object(UObject* source,const TCHAR* name){
    auto* field=source?CastField<FObjectPropertyBase>(source->GetClassPrivate()->GetPropertyByNameInChain(name)):nullptr;
    if(!field||!C::Fits(field,source->GetClassPrivate()->GetPropertiesSize())||field->GetElementSize()!=sizeof(UObject*))throw std::runtime_error("Direct Connect widget member changed");
    return AH::GetObjectRef(source,name);
}
inline void Restore(UObject* screen){
    if(!Alive(screen)||!IsInGameThreadRaw())return;
    auto* solo=CastField<FBoolProperty>(screen->GetClassPrivate()->GetPropertyByNameInChain(TEXT("bSingleplayerMode")));
    if(!solo||!C::Fits(solo,screen->GetClassPrivate()->GetPropertiesSize()))throw std::runtime_error("Direct Connect menu mode changed");
    if(solo->GetPropertyValueInContainer(screen))return;
    AH::FunctionCall owner(screen,TEXT("/Script/UMG.Widget:GetOwningPlayer"));owner.Invoke();auto* controller=owner.Result<UObject*>();
    if(!Alive(controller))return;
    AH::FunctionCall local(controller,TEXT("/Script/Engine.Controller:IsLocalController"));local.Invoke();if(!local.Result<bool>())return;
    auto* box=Object(screen,TEXT("DirectBox"));auto* panel=Object(screen,TEXT("DirectPanel"));
    auto* panelClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.MainMenuWorldsDirectWidget"),false);
    auto* boxClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/UMG.HorizontalBox"),false);
    if(!Alive(box)||!Alive(panel)||!panelClass||!panel->IsA(panelClass)||!boxClass||!box->IsA(boxClass))throw std::runtime_error("Direct Connect panel contract changed");
    auto* function=box->GetFunctionByNameInChain(TEXT("SetVisibility"));C::Frame(function);
    auto* visibility=function->FindProperty(FName(TEXT("InVisibility"),FNAME_Find));
    if(C::Count(function)!=1||!C::Input(visibility,function)||visibility->GetElementSize()!=1
        ||!function->HasAnyFunctionFlags(FUNC_Native)||function->HasAnyFunctionFlags(FUNC_Net))throw std::runtime_error("Direct Connect visibility function changed");
    AH::FunctionCall show(box,function);
    show.JsonArg(TEXT("InVisibility"),"Visible").Invoke();
    if(!Reported){Reported=true;PS::Log<LogLevel::Normal>(STR("[DIRECT-CONNECT][READY] Game Pass PC native Direct tab restored; native online checks and join flow remain active.\n"));}
}
inline void Shutdown(){
    ProcessEventDispatch::Remove(Widgets);
    if(Tick!=Hook::ERROR_ID)Hook::UnregisterCallback(Tick);
    Tick=Hook::ERROR_ID;Pending.Reset();CachedScreenType.Reset();Gate={};Reported=false;
}
inline void Initialize(){
    // Gate the source lane before resolving signatures or registering either hook.
    if(Gate||!GamePassDirectConnectContract::Enabled(Storefront::Current()==Storefront::Kind::GamePass,Storefront::IsDedicatedServer()))return;
    try{
        auto* body=static_cast<std::uint8_t*>(NativeExecutableDiscovery::Resolve(GamePassDirectConnectContract::Signature));
        constexpr auto extent=GamePassDirectConnectContract::WindowOffset+GamePassDirectConnectContract::Window.size();
        if(!body||!NativeExecutableDiscovery::Readable(body,extent)||!GamePassDirectConnectContract::Verify({body,extent}))throw std::runtime_error("Native Direct-tab restriction is not verified for this build");
        Gate=safetyhook::create_mid(body+GamePassDirectConnectContract::GateOffset,[](SafetyHookContext& context){
            context.rflags=GamePassDirectConnectContract::Flags(context.rflags,static_cast<std::uint8_t>(context.rsi));
        });
        if(!Gate)throw std::runtime_error("Native Direct-tab hook unavailable");
        Widgets=ProcessEventDispatch::Add(ProcessEventDispatch::Phase::Post,{TEXT("Construct"),TEXT("BP_OnActivated")},"GamePassDirectConnect",[](auto&,UObject* source,UFunction*,void*){
            if(!Alive(source))return;
            auto* type=static_cast<UClass*>(CachedScreenType.Get());
            if(!type){
                type=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.MainMenuWorldsScreen"),false);
                if(type)CachedScreenType.Assign(type);
            }
            if(!type||!source->IsA(type))return;
            if(!IsInGameThreadRaw())return;
            Pending.Assign(source);
            if(Tick!=Hook::ERROR_ID)return;
            Hook::FCallbackOptions options{};options.OwnerModName=TEXT("RuneSchema");options.HookName=TEXT("GamePassDirectConnectMenu");
            Tick=Hook::RegisterEngineTickPostCallback([](auto&,auto*,float,bool){
                PS::DeferredHookCleanup::Scope cleanupScope;
                if(Tick==Hook::ERROR_ID)return;
                PS::DeferredHookCleanup::Retire(std::exchange(Tick,Hook::ERROR_ID));
                auto* screen=Pending.Get();Pending.Reset();
                try{Restore(screen);}catch(const std::exception& e){PS::Log<LogLevel::Warning>(STR("[DIRECT-CONNECT][INACTIVE] {}\n"),PS::ToWideSafe(e.what()));}
            },options);
        });
        if(!Widgets)throw std::runtime_error("Native Direct-tab menu observer unavailable");
    }catch(const std::exception& e){Shutdown();PS::Log<LogLevel::Warning>(STR("[DIRECT-CONNECT][INACTIVE] {}. Native menu unchanged.\n"),PS::ToWideSafe(e.what()));}
}
}
