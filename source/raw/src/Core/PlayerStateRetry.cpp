#include "Core/PlayerStateRetry.h"
#include "Runtime/ProcessEventDispatch.h"
#include "SDK/Helper/ActorHelper.h"
#include "Utility/Logging.h"
#include "Unreal/Hooks.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UFunction.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FStructProperty.hpp"
#include <memory>
#include <mutex>
#include <atomic>

using namespace RC;
using namespace RC::Unreal;

namespace PS::PlayerStateRetry {
namespace {
constexpr auto LoadResult = STR("/Script/Dominion.PersistenceSubsystem:OnPersistentStoreLoadPlayerResult");
constexpr auto LoadPlayerState = STR("/Script/Dominion.PersistenceSubsystem:LoadPlayerState");
std::mutex gate;
std::unique_ptr<DragonWilds::ActorHelper::FunctionCall> prepared, armed;
PS::ProcessEventDispatch::Route route;
Hook::GlobalCallbackId tick = Hook::ERROR_ID;
std::atomic<bool> pending{false}, unrealReady{false};

// Deep-copies this result's save slot into a LoadPlayerState call on the same subsystem.
void Prepare(UObject* subsystem, UFunction* function, void* parameters) {
    if (!subsystem || !function || !parameters || function->GetPathName() != LoadResult) return;
    auto* slot = CastField<FStructProperty>(function->FindProperty(FName(STR("CharacterSaveSlot"), FNAME_Find)));
    if (!slot || !slot->HasAnyPropertyFlags(CPF_Parm) || slot->GetOffset_Internal() < 0
        || slot->GetOffset_Internal() + slot->GetSize() > function->GetParmsSize()) return;
    auto call = std::make_unique<DragonWilds::ActorHelper::FunctionCall>(subsystem, StringType(LoadPlayerState));
    call->StructArg(STR("InCharacterSaveSlot"), slot, slot->ContainerPtrToValuePtr<void>(parameters));
    std::scoped_lock lock{gate};
    prepared = std::move(call);
}
}

// Character entry recovery starts during early startup, before Unreal is initialized; installing the
// ProcessEvent route or engine tick callback then corrupts the heap. Defer them to OnUnrealInit().
void Start() {
    if (!unrealReady.load(std::memory_order_acquire)) { pending.store(true, std::memory_order_release); return; }
    if (route) return;
    route = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre, {STR("OnPersistentStoreLoadPlayerResult")}, "PlayerStateRetry",
        [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void* parameters) {
            try { Prepare(source, function, parameters); } catch (...) { std::scoped_lock lock{gate}; prepared.reset(); }
        });
    Hook::FCallbackOptions options{};
    options.OwnerModName = STR("RuneSchema");
    options.HookName = STR("PlayerStateRetry");
    tick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
        std::unique_ptr<DragonWilds::ActorHelper::FunctionCall> call;
        {
            std::scoped_lock lock{gate};
            if (!armed) return;
            call = std::move(armed);
        }
        try {
            call->Invoke();
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SAVE-ENTRY][PLAYER-STATE][RETRY] Loading the character again with its weapons, ammo and quick slots unequipped.\n"));
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][RETRY] The automatic retry could not start ({}). Load the character again to retry it unequipped.\n"), PS::ToWideSafe(error.what()));
        }
    }, options);
}

void OnUnrealInit() {
    unrealReady.store(true, std::memory_order_release);
    if (pending.exchange(false, std::memory_order_acq_rel)) Start();
}

void Stop() {
    pending.store(false, std::memory_order_release);
    PS::ProcessEventDispatch::Remove(route);
    if (tick != Hook::ERROR_ID) { Hook::UnregisterCallback(tick); tick = Hook::ERROR_ID; }
    std::scoped_lock lock{gate};
    prepared.reset();
    armed.reset();
}

bool Arm() noexcept {
    try {
        std::scoped_lock lock{gate};
        if (!prepared || tick == Hook::ERROR_ID) return false;
        armed = std::move(prepared);
        return true;
    } catch (...) { return false; }
}
}
