#include "Core/PlayerStateRetry.h"
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/DeferredHookCleanup.h"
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
// FunctionCall::~FunctionCall touches Unreal FProperty/UFunction reflection to destroy
// struct arguments. Allocate retry state on the heap so CRT atexit during DLL_PROCESS_DETACH
// (after UE4SS/Unreal teardown) never dereferences freed UFunction/FProperty pointers.
struct RetryState {
    PreparedRetry prepared;
    PreparedRetry armed;
};
RetryState& State() {
    static auto* instance = new RetryState();
    return *instance;
}
PS::ProcessEventDispatch::Route route;
UFunction* nativeFunction = nullptr;
int32_t nativePreHookId = 0;
UFunction* nativeLoadPlayerStateFn = nullptr;
int32_t nativeLoadPlayerStatePreHookId = 0;
Hook::GlobalCallbackId tick = Hook::ERROR_ID;
std::atomic<bool> pending{false}, unrealReady{false}, nativeAttempted{false};

// Deep-copies this load's save slot into a LoadPlayerState call on the same subsystem.
// Supports both OnPersistentStoreLoadPlayerResult (CharacterSaveSlot) and direct
// LoadPlayerState (InCharacterSaveSlot) so Steam and Game Pass both arm reliably.
void Prepare(UObject* subsystem, UFunction* function, void* parameters) {
    if (!subsystem || !function || !parameters) return;
    const auto path = function->GetPathName();
    const wchar_t* paramName = nullptr;
    if (path == LoadResult) paramName = STR("CharacterSaveSlot");
    else if (path == LoadPlayerState) paramName = STR("InCharacterSaveSlot");
    else return;
    auto* slot = CastField<FStructProperty>(function->FindProperty(FName(paramName, FNAME_Find)));
    if (!slot || !slot->HasAnyPropertyFlags(CPF_Parm) || slot->GetOffset_Internal() < 0
        || slot->GetOffset_Internal() + slot->GetSize() > function->GetParmsSize()) return;
    auto call = std::make_unique<DragonWilds::ActorHelper::FunctionCall>(subsystem, StringType(LoadPlayerState));
    call->StructArg(STR("InCharacterSaveSlot"), slot, slot->ContainerPtrToValuePtr<void>(parameters));
    std::scoped_lock lock{gate};
    State().prepared.Subsystem = PS::WeakObject(subsystem);
    State().prepared.Call = std::move(call);
}

// On WinGDK / native C++ invocations, OnPersistentStoreLoadPlayerResult and LoadPlayerState can
// bypass ProcessEvent. Hook both native UFunction thunks directly so Prepare() runs reliably.
void EnsureNativeHook() {
    if (!nativePreHookId) {
        if (auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, LoadResult)) {
            const auto id = PS::RegisterNativePreHook(function,
                [function](UnrealScriptFunctionCallableContext& context, void*) {
                    try { Prepare(context.Context, function, context.TheStack.Locals()); }
                    catch (...) { std::scoped_lock lock{gate}; State().prepared = {}; }
                });
            if (id) {
                nativeFunction = function;
                nativePreHookId = id;
            }
        }
    }
    if (!nativeLoadPlayerStatePreHookId) {
        if (auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, LoadPlayerState)) {
            const auto id = PS::RegisterNativePreHook(function,
                [function](UnrealScriptFunctionCallableContext& context, void*) {
                    try { Prepare(context.Context, function, context.TheStack.Locals()); }
                    catch (...) { std::scoped_lock lock{gate}; State().prepared = {}; }
                });
            if (id) {
                nativeLoadPlayerStateFn = function;
                nativeLoadPlayerStatePreHookId = id;
            }
        }
    }
}
}

// Character entry recovery starts during early startup, before Unreal is initialized; installing the
// ProcessEvent route or engine tick callback then corrupts the heap. Defer them to OnUnrealInit().
void Start() {
    if (!unrealReady.load(std::memory_order_acquire)) { pending.store(true, std::memory_order_release); return; }
    EnsureNativeHook();
    if (route) return;
    route = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre, {STR("OnPersistentStoreLoadPlayerResult"), STR("LoadPlayerState")}, "PlayerStateRetry",
        [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void* parameters) {
            if ((!nativePreHookId || !nativeLoadPlayerStatePreHookId) && !nativeAttempted.exchange(true, std::memory_order_acq_rel))
                EnsureNativeHook();
            try { Prepare(source, function, parameters); } catch (...) { std::scoped_lock lock{gate}; State().prepared = {}; }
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
    if (nativeLoadPlayerStateFn && nativeLoadPlayerStatePreHookId) {
        nativeLoadPlayerStateFn->UnregisterHook(nativeLoadPlayerStatePreHookId);
        nativeLoadPlayerStateFn = nullptr;
        nativeLoadPlayerStatePreHookId = 0;
    }
    PS::ProcessEventDispatch::Remove(route);
    Hook::GlobalCallbackId activeTick = Hook::ERROR_ID;
    {
        std::scoped_lock lock{gate};
        activeTick = std::exchange(tick, Hook::ERROR_ID);
        State().prepared = {};
        State().armed = {};
    }
    if (activeTick != Hook::ERROR_ID) Hook::UnregisterCallback(activeTick);
}

bool Arm() noexcept {
    try {
        std::scoped_lock lock{gate};
        if (!State().prepared.Call || !State().prepared.Subsystem.Get()) return false;
        State().armed = std::move(State().prepared);
        State().prepared = {};
        if (tick == Hook::ERROR_ID) {
            Hook::FCallbackOptions options{};
            options.OwnerModName = STR("RuneSchema");
            options.HookName = STR("PlayerStateRetry");
            tick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
                PS::DeferredHookCleanup::Scope cleanupScope;
                PreparedRetry pendingCall;
                Hook::GlobalCallbackId retired = Hook::ERROR_ID;
                {
                    std::scoped_lock lock{gate};
                    if (tick == Hook::ERROR_ID) return;
                    retired = std::exchange(tick, Hook::ERROR_ID);
                    if (State().armed.Call) {
                        pendingCall = std::move(State().armed);
                        State().armed = {};
                    }
                }
                PS::DeferredHookCleanup::Retire(retired);
                if (!pendingCall.Call) return;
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
                State().armed = {};
                return false;
            }
        }
        return true;
    } catch (...) { return false; }
}
}
