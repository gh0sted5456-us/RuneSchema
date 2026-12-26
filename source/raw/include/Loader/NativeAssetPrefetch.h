#pragma once
#include "Core/AssetPreloadPlan.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/World.hpp"
#include "SDK/WeakObjectHandle.h"
#include "Utility/Logging.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace DragonWilds {
// Optional overlap of cooked-package I/O. All Unreal calls stay on the calling
// game thread; loading/registration below still verifies every required object.
class ScopedAsyncPrefetcher {
public:
    struct LatentArgs {
        std::int32_t Linkage = -1;
        std::int32_t Uuid = 0;
        RC::Unreal::FName ExecutionFunction{};
        RC::Unreal::UObject* CallbackTarget = nullptr;
    };

    ScopedAsyncPrefetcher() {
        using namespace RC;
        using namespace RC::Unreal;
        struct CachedContract {
            bool Checked = false;
            bool Valid = false;
            UFunction* Function = nullptr;
            UObject* Library = nullptr;
            FObjectPropertyBase* ContextField = nullptr;
            FSoftObjectProperty* AssetField = nullptr;
            FStructProperty* LatentField = nullptr;
            int32_t ParamsSize = 0;
        };
        static CachedContract s_contract;
        if (!s_contract.Checked) {
            s_contract.Checked = true;
            auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, TEXT("/Script/Engine.KismetSystemLibrary:LoadAsset"), false);
            auto* lib = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, TEXT("/Script/Engine.Default__KismetSystemLibrary"), false);
            auto* contextField = fn ? CastField<FObjectPropertyBase>(fn->FindProperty(FName(TEXT("WorldContextObject"), FNAME_Find))) : nullptr;
            auto* assetField = fn ? CastField<FSoftObjectProperty>(fn->FindProperty(FName(TEXT("Asset"), FNAME_Find))) : nullptr;
            auto* latentField = fn ? CastField<FStructProperty>(fn->FindProperty(FName(TEXT("LatentInfo"), FNAME_Find))) : nullptr;
            auto* delegateField = fn ? CastField<FDelegateProperty>(fn->FindProperty(FName(TEXT("OnLoaded"), FNAME_Find))) : nullptr;
            if (!fn || !lib || !contextField || !assetField || !latentField || !delegateField
                || fn->GetReturnProperty() || !fn->HasAnyFunctionFlags(FUNC_Static)
                || fn->GetParmsSize()>256 || !latentField->GetStruct().Get()
                || latentField->GetStruct()->GetPathName() != TEXT("/Script/Engine.LatentActionInfo"))
                return;
            std::size_t count = 0;
            for (auto* field : TFieldRange<FProperty>(fn, EFieldIterationFlags::Default)) {
                if (field->HasAnyPropertyFlags(CPF_Parm)) {
                    ++count;
                    if (field->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm | CPF_ReferenceParm) || field->GetArrayDim() != 1
                        || field->GetOffset_Internal() < 0 || field->GetElementSize() <= 0
                        || field->GetOffset_Internal() + field->GetElementSize() > fn->GetParmsSize())
                        return;
                }
            }
            if (count!=4) return;
            auto* latentType = latentField->GetStruct().Get();
            auto* linkage = CastField<FIntProperty>(PropertyHelper::GetPropertyByName(latentType, TEXT("Linkage")));
            auto* uuid = CastField<FIntProperty>(PropertyHelper::GetPropertyByName(latentType, TEXT("UUID")));
            auto* execution = CastField<FNameProperty>(PropertyHelper::GetPropertyByName(latentType, TEXT("ExecutionFunction")));
            auto* callback = CastField<FObjectProperty>(PropertyHelper::GetPropertyByName(latentType, TEXT("CallbackTarget")));
            if (!linkage || !uuid || !execution || !callback || latentField->GetElementSize() != sizeof(LatentArgs)
                || contextField->GetElementSize() != sizeof(UObject*)
                || assetField->GetSize() != sizeof(UECustom::TSoftObjectPtr<UObject>)
                || linkage->GetOffset_Internal() != offsetof(LatentArgs, Linkage) || linkage->GetElementSize() != 4
                || uuid->GetOffset_Internal() != offsetof(LatentArgs, Uuid) || uuid->GetElementSize() != 4
                || execution->GetOffset_Internal() != offsetof(LatentArgs, ExecutionFunction) || execution->GetElementSize() != sizeof(FName)
                || callback->GetOffset_Internal() != offsetof(LatentArgs,CallbackTarget) || callback->GetElementSize() != sizeof(UObject*))
                return;
            s_contract.Function = fn;
            s_contract.Library = lib;
            s_contract.ContextField = contextField;
            s_contract.AssetField = assetField;
            s_contract.LatentField = latentField;
            s_contract.ParamsSize = fn->GetParmsSize();
            s_contract.Valid = true;
        }
        if (!s_contract.Valid) return;
        m_function = s_contract.Function;
        m_library = s_contract.Library;
        m_contextField = s_contract.ContextField;
        m_assetField = s_contract.AssetField;
        m_latentField = s_contract.LatentField;
        m_paramsSize = s_contract.ParamsSize;

        static PS::WeakObjectHandle s_cachedContext;
        if (auto* cached = s_cachedContext.Get();
            cached && !cached->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization))
            && cached->GetWorld()) {
            m_context = cached;
        }
        if (!m_context) {
            if (auto* instanceType = ActorHelper::ResolveClass(TEXT("/Script/Engine.GameInstance"))) {
                TArray<UObject*> instances;
                UECustom::UObjectGlobals::GetObjectsOfClass(instanceType, instances, true);
                for (auto* instance : instances) {
                    if (instance && !instance->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization))
                        && instance->GetWorld()) {
                        m_context = instance;
                        break;
                    }
                }
            }
        }
        if (!m_context) {
            if (auto* worldType = UWorld::StaticClass()) {
                TArray<UObject*> worlds;
                UECustom::UObjectGlobals::GetObjectsOfClass(worldType, worlds, true);
                for (auto* world : worlds) {
                    if (world && !world->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization))
                        && world->GetWorld()) {
                        m_context = world;
                        break;
                    }
                }
            }
        }
        if (!m_context) return;
        s_cachedContext.Assign(m_context);
        m_ready = true;
    }

    bool Ready() const noexcept { return m_ready; }
    std::size_t Queued() const noexcept { return m_queued; }

    bool Queue(const RC::StringType& path) {
        using namespace RC::Unreal;
        if (!m_ready || path.empty()) return false;
        if (UECustom::UObjectGlobals::StaticFindObject(nullptr, nullptr, path.c_str(), false)) return false;
        static std::int32_t nextUuid = 0x52530000;
        if (nextUuid == 0x7ffffffe) return false;
        alignas(16) uint8 params[256]{};
        std::memset(params, 0, static_cast<size_t>(m_paramsSize));
        m_assetField->InitializeValue_InContainer(params);
        try {
            std::memcpy(m_contextField->ContainerPtrToValuePtr<void>(params), &m_context, sizeof(m_context));
            UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(path)};
            m_assetField->CopyCompleteValue(m_assetField->ContainerPtrToValuePtr<void>(params), &soft);
            const LatentArgs latent{-1, ++nextUuid, FName{}, m_context};
            std::memcpy(m_latentField->ContainerPtrToValuePtr<void>(params), &latent, sizeof(latent));
            m_library->ProcessEvent(m_function, params);
            m_assetField->DestroyValue_InContainer(params);
            ++m_queued;
            return true;
        } catch (...) {
            m_assetField->DestroyValue_InContainer(params);
            m_ready = false;
            return false;
        }
    }

private:
    RC::Unreal::UFunction* m_function = nullptr;
    RC::Unreal::UObject* m_library = nullptr;
    RC::Unreal::FObjectPropertyBase* m_contextField = nullptr;
    RC::Unreal::FSoftObjectProperty* m_assetField = nullptr;
    RC::Unreal::FStructProperty* m_latentField = nullptr;
    RC::Unreal::FDelegateProperty* m_delegateField = nullptr;
    RC::Unreal::UObject* m_context = nullptr;
    int32_t m_paramsSize = 0;
    std::size_t m_queued = 0;
    bool m_ready = false;
};

inline std::size_t PrefetchCookedAssets(const PS::AssetPreload::Plan<RC::StringType>& plan,bool quiet=false) {
    using namespace RC;using namespace RC::Unreal;
    if(plan.Paths().empty())return 0;
    ScopedAsyncPrefetcher prefetcher;
    if(!prefetcher.Ready())return 0;
    // Bound outstanding latent handles during startup. This is an overlap hint,
    // not a replacement for the required loader or a reason to skip any asset.
    constexpr std::size_t MaxQueuedAssets=512;
    std::size_t queued=0;
    for(const auto& path:plan.Paths()){
        if(queued==MaxQueuedAssets)break;
        if(prefetcher.Queue(path))++queued;
        if(!prefetcher.Ready())break;
    }
    if(queued&&!quiet)PS::Log<LogLevel::Normal>(STR("[PERF][ASSETS] Queued {} cooked assets for native async prefetch; consumers still validate required assets before use.\n"),queued);
    return queued;
}
}
