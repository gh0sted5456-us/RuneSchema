#include "Core/PlayerStateRetry.h"
#include "Runtime/ProcessEventDispatch.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/WeakObjectHandle.h"
#include "Utility/Logging.h"
#include "Utility/NativeFunctionHook.h"
#include "Unreal/Hooks.hpp"
#include "Unreal/UFunction.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FStructProperty.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

using namespace RC;
using namespace RC::Unreal;

namespace PS::PlayerStateRetry {
namespace {
constexpr auto LoadResult = STR("/Script/Dominion.PersistenceSubsystem:OnPersistentStoreLoadPlayerResult");
constexpr auto LoadPlayerState = STR("/Script/Dominion.PersistenceSubsystem:LoadPlayerState");
std::mutex gate;
struct PreparedRetry {
    PS::WeakObjectHandle Subsystem;
    std::unique_ptr<DragonWilds::ActorHelper::FunctionCall> Call;
};
PreparedRetry prepared, armed;
PS::ProcessEventDispatch::Route route;
UFunction* nativeFunction = nullptr;
int32_t nativePreHookId = 0;
Hook::GlobalCallbackId tick = Hook::ERROR_ID;
std::atomic<bool> pending{false}, unrealReady{false}, nativeAttempted{false};

// Deep-copies this result's save slot into a LoadPlayerState call on the same subsystem.
void Prepare(UObject* subsystem, UFunction* function, void* parameters) {
    if (!subsystem || !function || !parameters || function->GetPathName() != LoadResult) return;
    auto* slot = CastField<FStructProperty>(function->FindProperty(FName(STR("CharacterSaveSlot"), FNAME_Find)));
    if (!slot || !slot->HasAnyPropertyFlags(CPF_Parm) || slot->GetOffset_Internal() < 0
        || slot->GetOffset_Internal() + slot->GetSize() > function->GetParmsSize()) return;
    auto call = std::make_unique<DragonWilds::ActorHelper::FunctionCall>(subsystem, StringType(LoadPlayerState));
    call->StructArg(STR("InCharacterSaveSlot"), slot, slot->ContainerPtrToValuePtr<void>(parameters));
    std::scoped_lock lock{gate};
    prepared.Subsystem = PS::WeakObject(subsystem);
    prepared.Call = std::move(call);
}

// On WinGDK / native C++ invocations, OnPersistentStoreLoadPlayerResult can bypass ProcessEvent.
// Hook the native UFunction thunk directly so Prepare() runs reliably on every storefront.
void EnsureNativeHook() {
    if (nativePreHookId) return;
    auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, LoadResult);
    if (!function) return;
    const auto id = PS::RegisterNativePreHook(function,
        [function](UnrealScriptFunctionCallableContext& context, void*) {
            try { Prepare(context.Context, function, context.TheStack.Locals()); }
            catch (...) { std::scoped_lock lock{gate}; prepared = {}; }
        });
    if (id) {
        nativeFunction = function;
        nativePreHookId = id;
    }
}
}

// Character entry recovery starts during early startup, before Unreal is initialized; installing the
// ProcessEvent route or engine tick callback then corrupts the heap. Defer them to OnUnrealInit().
void Start() {
    if (!unrealReady.load(std::memory_order_acquire)) { pending.store(true, std::memory_order_release); return; }
    EnsureNativeHook();
    if (route) return;
    route = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre, {STR("OnPersistentStoreLoadPlayerResult")}, "PlayerStateRetry",
        [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void* parameters) {
            if (!nativePreHookId && !nativeAttempted.exchange(true, std::memory_order_acq_rel))
                EnsureNativeHook();
            try { Prepare(source, function, parameters); } catch (...) { std::scoped_lock lock{gate}; prepared = {}; }
        });
}

void OnUnrealInit() {
    unrealReady.store(true, std::memory_order_release);
    if (pending.exchange(false, std::memory_order_acq_rel)) Start();
}

void Stop() {
    pending.store(false, std::memory_order_release);
    nativeAttempted.store(false, std::memory_order_release);
    if (nativeFunction && nativePreHookId) {
        nativeFunction->UnregisterHook(nativePreHookId);
        nativeFunction = nullptr;
        nativePreHookId = 0;
    }
    PS::ProcessEventDispatch::Remove(route);
    Hook::GlobalCallbackId activeTick = Hook::ERROR_ID;
    {
        std::scoped_lock lock{gate};
        activeTick = std::exchange(tick, Hook::ERROR_ID);
        prepared = {};
        armed = {};
    }
    if (activeTick != Hook::ERROR_ID) Hook::UnregisterCallback(activeTick);
}

bool Arm() noexcept {
    try {
        std::scoped_lock lock{gate};
        if (!prepared.Call || !prepared.Subsystem.Get()) return false;
        armed = std::move(prepared);
        prepared = {};
        if (tick == Hook::ERROR_ID) {
            Hook::FCallbackOptions options{};
            options.bOnce = true;
            options.OwnerModName = STR("RuneSchema");
            options.HookName = STR("PlayerStateRetry");
            tick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>& iteration, UEngine*, float, bool) {
                iteration.RemoveSelf();
                PreparedRetry pendingCall;
                {
                    std::scoped_lock lock{gate};
                    tick = Hook::ERROR_ID;
                    if (!armed.Call) return;
                    pendingCall = std::move(armed);
                    armed = {};
                }
                if (!pendingCall.Subsystem.Get()) {
                    PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][PLAYER-STATE][RETRY] Skipped automatic retry because PersistenceSubsystem was unloaded before the next tick.\n"));
                    return;
                }
                try {
                    pendingCall.Call->Invoke();
                    PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][PLAYER-STATE][RETRY] Automatic retry invoked PersistenceSubsystem::LoadPlayerState with loadout unequipped.\n"));
                } catch (const std::exception& error) {
                    PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][RETRY] The automatic retry could not start ({}). Load the character again to retry it unequipped.\n"), PS::ToWideSafe(error.what()));
                }
            }, options);
            if (tick == Hook::ERROR_ID) {
                armed = {};
                return false;
            }
        }
        return true;
    } catch (...) { return false; }
}
}
