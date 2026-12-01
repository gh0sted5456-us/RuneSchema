#pragma once
#include "Loader/DragonWildsNpcLoader.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB3C.h"
#include "Utility/NativeFunctionHook.h"
namespace DragonWilds {
class DragonWildsEventLoader final:public DragonWildsModLoaderBase {
    DragonWildsNpcLoader* npcs;
    RC::Unreal::Hook::GlobalCallbackId observer=RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::UFunction* deathFunction=nullptr;
    RC::Unreal::UFunction* despawnFunction=nullptr;
    RC::Unreal::CallbackId deathHook=0,despawnHook=0;
    void RemoveHooks() {
        if(deathFunction && deathHook)deathFunction->UnregisterHook(deathHook);
        if(despawnFunction && despawnHook)despawnFunction->UnregisterHook(despawnHook);
        deathHook=despawnHook=0;
        if(observer!=RC::Unreal::Hook::ERROR_ID)RC::Unreal::Hook::UnregisterCallback(observer);
        observer=RC::Unreal::Hook::ERROR_ID;
    }
    static RC::Unreal::UFunction* NativeSignal(const TCHAR* path) {
        using namespace RC::Unreal;
        auto* fn=UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr,nullptr,path,false);
        // Observer only: no parameter bytes are read or written. New native
        // payload fields do not change the meaning of this death/despawn signal.
        ReflectedContract::Frame(fn);
        if(!(fn->GetFunctionFlags() & FUNC_Native))throw std::runtime_error("Event native signal layout unavailable");
        return fn;
    }
public:
    explicit DragonWildsEventLoader(DragonWildsNpcLoader* service):DragonWildsModLoaderBase("events"),npcs(service){SetDisplayName(TEXT("Events Loader"));}
    ~DragonWildsEventLoader()override {RemoveHooks();}
protected:
    bool CanInitialize(const EEngineLifecyclePhase& phase)override{return phase==EEngineLifecyclePhase::PostEngineInit;}
    bool OnInitialize()override {
        if(!npcs || !npcs->HasInitialized())return false;
        RC::Unreal::Hook::FCallbackOptions options{};options.OwnerModName=TEXT("RuneSchema");options.HookName=TEXT("EventDespawnGuard");
        observer=RC::Unreal::Hook::RegisterProcessEventPreCallback([this](auto&,auto* source,auto* function,void*) {
            if(!function)return;
            static const RC::Unreal::FName despawn(TEXT("Despawn"),RC::Unreal::FNAME_Add),destroy(TEXT("K2_DestroyActor"),RC::Unreal::FNAME_Add);
            const auto name=function->GetFName();if(name!=despawn&&name!=destroy)return;
            try{npcs->ObserveEventDespawn(source,function);}catch(...){}
        },options);
        try {
            if(observer==RC::Unreal::Hook::ERROR_ID)throw std::runtime_error("Event despawn observer registration failed");
            deathFunction=NativeSignal(TEXT("/Script/Dominion.DeathComponent:OnHandleDeath"));
            despawnFunction=NativeSignal(TEXT("/Script/Dominion.AiDeathComponent:Despawn"));
            deathHook=PS::RegisterNativePostHook(deathFunction,[this](RC::Unreal::UnrealScriptFunctionCallableContext& context,void*) {
                try{npcs->ObserveEventDeath(context.Context,deathFunction);}catch(...){}
            });
            despawnHook=PS::RegisterNativePreHook(despawnFunction,[this](RC::Unreal::UnrealScriptFunctionCallableContext& context,void*) {
                try{npcs->ObserveEventDespawn(context.Context,despawnFunction);}catch(...){}
            });
            if(!deathHook || !despawnHook)throw std::runtime_error("Event native hook registration failed");
            return true;
        }catch(const std::exception& error){
            RemoveHooks();
            PS::StructuredDiagnosticB3C::Report("RS-CORE-038","Error","Blocked","LoaderCore",
                "Native event hooks unavailable",error.what(),{}, {},"EventHooks","Validation");
            PS::Log<RC::LogLevel::Error>(TEXT("Events disabled: {}.\n"),PS::ToWideSafe(error.what()));
            return false;
        }
    }
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase==EEngineLifecyclePhase::PostEngineInit; }
    void OnLoad(const std::filesystem::path& path,const RC::StringType& mod,const EEngineLifecyclePhase& phase)override {
        if(phase==EEngineLifecyclePhase::PostEngineInit)PS::JsonHelpers::ParseJsonFilesInPath(path,[&](const nlohmann::json& data){npcs->LoadEvents(data,mod);});
    }
    void OnAutoReload(const RC::StringType& mod,const std::filesystem::path&)override {
        PS::StructuredDiagnosticB3C::Report("RS-CORE-039","Warning","Deferred","LoaderCore",
            "Event reload requires restart","Event changes are not applied through live reload.",RC::to_string(mod),{},"EventReload","Reload");
        PS::Log<RC::LogLevel::Warning>(TEXT("Event changes in {} require a restart.\n"),mod);
    }
};
}
