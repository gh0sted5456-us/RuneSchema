#pragma once
// Event-driven player actor control recovery for delayed spawns, entry-video skips, and
// post-possession input/camera lockouts. Runs ZERO idle timers or perpetual ticks: arms a
// bounded two-step settle check (+300ms, +1200ms) only when a local player possesses a pawn
// in a gameplay world, and restores control only when an actual lockout is detected while no
// interactive player UI (inventory, map, build, chat, dialogue, death) is open.
#include "Core/CharacterLoadAudit.h"
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/Storefront.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/WeakObjectHandle.h"
#include "Utility/Logging.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Hooks.hpp"
#include "Unreal/NameTypes.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/World.hpp"
#include "Helpers/String.hpp"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace PS::PlayerControlRecovery {
namespace Detail {
using namespace RC;
using namespace RC::Unreal;
namespace AH = DragonWilds::ActorHelper;

inline std::mutex g_mutex;
inline ProcessEventDispatch::Route g_route;
inline Hook::GlobalCallbackId g_tick = Hook::ERROR_ID;
inline Hook::GlobalCallbackId g_freezeGuardTick = Hook::ERROR_ID;
inline WeakObjectHandle g_pendingController;
inline WeakObjectHandle g_pendingPawn;
inline WeakObjectHandle g_watchedController;
inline WeakObjectHandle g_watchedPawn;
inline uint64_t g_armedAtMs = 0;
inline uint64_t g_lastFreezeCheckMs = 0;
inline uint64_t g_frozenSinceMs = 0;
inline int g_checksDone = 0;

inline bool Usable(UObject* obj) noexcept {
    return obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

inline std::string ToLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

inline UObject* FindObj(const TCHAR* path) noexcept {
    try { return UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, path, false); }
    catch (...) { return nullptr; }
}

inline bool IsGameplayWorld(UWorld* world) noexcept {
    if (!Usable(world)) return false;
    try {
        const auto name = ToLower(RC::to_string(world->GetName()));
        return !name.empty() && name != "entry" && name != "empty" && name != "transition"
            && name.find("frontend") == std::string::npos && name.find("mainmenu") == std::string::npos;
    } catch (...) { return false; }
}

inline bool IsLocalGameplayController(UObject* controller) noexcept {
    if (!Usable(controller)) return false;
    auto* world = controller->GetWorld();
    if (!IsGameplayWorld(world)) return false;
    if (auto* menuClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.DominionPlayerControllerMenu")));
        menuClass && controller->IsA(menuClass)) {
        return false;
    }
    try {
        AH::FunctionCall local(controller, TEXT("/Script/Engine.Controller:IsLocalController"));
        local.Invoke();
        return local.Result<bool>();
    } catch (...) { return false; }
}

inline std::string ReadInputModeTag(UObject* controller) noexcept {
    try {
        if (auto* modeObj = AH::GetObjectRef(controller, TEXT("CurrentInputMode")); Usable(modeObj)) {
            return RC::to_string(modeObj->GetName());
        }
        auto* prop = CastField<FStructProperty>(
            DragonWilds::PropertyHelper::GetPropertyByName(controller->GetClassPrivate(), TEXT("CurrentInputMode")));
        if (!prop || !prop->GetStruct()) return {};
        auto* tagStruct = prop->GetStruct().Get();
        void* container = prop->ContainerPtrToValuePtr<void>(controller);
        if (auto* tagNameProp = CastField<FNameProperty>(tagStruct->GetPropertyByNameInChain(TEXT("TagName")))) {
            const FName fname = tagNameProp->GetPropertyValue(tagNameProp->ContainerPtrToValuePtr<void>(container));
            return RC::to_string(fname.ToString());
        }
    } catch (...) {}
    return {};
}

inline bool IsPlayerReady(UObject* controller) noexcept {
    if (!Usable(controller)) return false;
    try {
        auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
            nullptr, nullptr, TEXT("/Script/Dominion.DominionPlayerController:IsPlayerReady"), false);
        if (!fn) return true; // If contract unavailable, do not block recovery.
        AH::FunctionCall call(controller, fn);
        call.Invoke();
        return call.Result<bool>();
    } catch (...) { return true; }
}

inline bool IsLegitimateUiInputMode(const std::string& modeLower) noexcept {
    if (modeLower.empty() || modeLower == "none") return false;
    if (modeLower.find("gameplay") != std::string::npos) return false;
    if (modeLower.find("narrativeintro") != std::string::npos) return false;
    for (const char* allowed : {
        "inventory", "build", "crafting", "map", "chat", "conversation", "radial",
        "emotes", "splitstack", "death", "resting", "focussed", "fullscreen", "repair",
        "spell", "fishing", "agility"
    }) {
        if (modeLower.find(allowed) != std::string::npos) return true;
    }
    return false;
}

inline bool ReadBool(UObject* obj, const TCHAR* name, bool fallback = false) noexcept {
    if (!Usable(obj)) return fallback;
    try {
        if (auto* prop = CastField<FBoolProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            prop && prop->GetArrayDim() == 1) {
            return prop->GetPropertyValueInContainer(obj);
        }
    } catch (...) {}
    return fallback;
}

inline void WriteBool(UObject* obj, const TCHAR* name, bool value) noexcept {
    if (!Usable(obj)) return;
    try {
        if (auto* prop = CastField<FBoolProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            prop && prop->GetArrayDim() == 1) {
            prop->SetPropertyValueInContainer(obj, value);
        }
    } catch (...) {}
}

inline bool IsMoveOrLookIgnored(UObject* controller, const TCHAR* fnPath) noexcept {
    try {
        AH::FunctionCall call(controller, fnPath);
        call.Invoke();
        return call.Result<bool>();
    } catch (...) { return false; }
}

inline bool HasStalledNarrativeIntroWidget(UWorld* world, std::vector<UObject*>& outWidgets) noexcept {
    try {
        auto* widgetClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.NarrativeIntroWidget")));
        if (!widgetClass) return false;
        TArray<UObject*> objects;
        UECustom::UObjectGlobals::GetObjectsOfClass(widgetClass, objects, true);
        for (auto* w : objects) {
            if (!Usable(w) || w->GetWorld() != world) continue;
            try {
                AH::FunctionCall inViewport(w, TEXT("/Script/UMG.UserWidget:IsInViewport"));
                inViewport.Invoke();
                if (inViewport.Result<bool>()) outWidgets.push_back(w);
            } catch (...) {}
        }
    } catch (...) {}
    return !outWidgets.empty();
}

inline void DismissStuckLoadingOverlays(std::vector<std::string>* clearedOut) noexcept {
    try {
        if (auto* alsLib = FindObj(TEXT("/Script/AsyncLoadingScreen.Default__AsyncLoadingScreenLibrary"))) {
            AH::FunctionCall stopScreen(alsLib, TEXT("/Script/AsyncLoadingScreen.AsyncLoadingScreenLibrary:StopLoadingScreen"));
            stopScreen.Invoke();
            if (clearedOut) clearedOut->push_back("async_loading_screen");
        }
    } catch (...) {}
    try {
        if (auto* fadeClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.FadeSubsystem")))) {
            TArray<UObject*> fadeSubsystems;
            UECustom::UObjectGlobals::GetObjectsOfClass(fadeClass, fadeSubsystems, true);
            bool clearedFadeSub = false;
            for (auto* sub : fadeSubsystems) {
                if (!Usable(sub)) continue;
                bool needsFadeIn = false;
                try {
                    AH::FunctionCall statusCall(sub, TEXT("/Script/Dominion.FadeSubsystem:GetFadeStatus"));
                    statusCall.Invoke();
                    needsFadeIn = (statusCall.Result<uint8>() != 0); // 0 = Clear, 1 = Fading, 2 = Opaque
                } catch (...) {
                    needsFadeIn = true;
                }
                if (!needsFadeIn) continue;
                for (const uint8 src : {uint8{0}, uint8{3}}) { // EnteringLevel=0, Teleport=3
                    try {
                        AH::FunctionCall fadeIn(sub, TEXT("/Script/Dominion.FadeSubsystem:FadeIn"));
                        fadeIn.Arg(TEXT("Duration"), 0.25f).Arg(TEXT("Source"), src).Invoke();
                        clearedFadeSub = true;
                    } catch (...) {}
                }
            }
            if (clearedFadeSub && clearedOut) clearedOut->push_back("fade_subsystem");
        }
    } catch (...) {}
    try {
        if (auto* blockerClass = static_cast<UClass*>(FindObj(TEXT("/Script/Dominion.LoadingBlockerWidget")))) {
            TArray<UObject*> blockers;
            UECustom::UObjectGlobals::GetObjectsOfClass(blockerClass, blockers, true);
            bool removedBlocker = false;
            for (auto* w : blockers) {
                if (!Usable(w)) continue;
                try {
                    AH::FunctionCall inVp(w, TEXT("/Script/UMG.UserWidget:IsInViewport"));
                    inVp.Invoke();
                    if (!inVp.Result<bool>()) continue;
                    AH::FunctionCall rem(w, TEXT("/Script/UMG.Widget:RemoveFromParent"));
                    rem.Invoke();
                    removedBlocker = true;
                } catch (...) {}
            }
            if (removedBlocker && clearedOut) clearedOut->push_back("loading_blocker_widget");
        }
    } catch (...) {}
}

inline bool ProbeGroundBelowPawn(UWorld* world, UObject* pawn, double& outGroundZ, double& outHalfHeight) noexcept {
    outGroundZ = 0.0;
    outHalfHeight = 96.0;
    if (!Usable(world) || !Usable(pawn) || !pawn->IsA<AActor>()) return true; // Do not deadlock if non-actor
    try {
        if (auto* capsule = AH::GetObjectRef(pawn, TEXT("CapsuleComponent")); Usable(capsule)) {
            AH::FunctionCall hh(capsule, TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
            hh.Invoke();
            const float h = hh.Result<float>();
            if (std::isfinite(h) && h >= 10.0f && h <= 500.0f) outHalfHeight = static_cast<double>(h);
        }
    } catch (...) {}
    try {
        auto* actor = static_cast<AActor*>(pawn);
        const auto loc = AH::GetActorLocation(actor);
        if (!std::isfinite(loc.X()) || !std::isfinite(loc.Y()) || !std::isfinite(loc.Z())) return true;
        const FVector start(loc.X(), loc.Y(), loc.Z() + 200.0);
        const FVector end(loc.X(), loc.Y(), loc.Z() - 4000.0);
        FVector hit{};
        std::string err;
        if (UECustom::UKismetSystemLibrary::LineTraceGround(world, start, end, {actor}, hit, err, nullptr, false)
            && std::isfinite(hit.Z())) {
            outGroundZ = hit.Z();
            return true;
        }
        err.clear();
        if (UECustom::UKismetSystemLibrary::LineTraceGround(world, start, end, {actor}, hit, err, nullptr, true)
            && std::isfinite(hit.Z())) {
            outGroundZ = hit.Z();
            return true;
        }
        return false;
    } catch (...) {
        return true; // If trace contract is unavailable, do not block recovery indefinitely.
    }
}

inline void InspectAndRestore(UObject* controller, UObject* pawn, bool allowLateMovementRestore = false, bool* outDeferredForGround = nullptr) noexcept {
    if (!IsLocalGameplayController(controller) || !Usable(pawn)) return;
    auto* world = controller->GetWorld();
    if (!world || pawn->GetWorld() != world) return;
    if (AH::GetObjectRef(controller, TEXT("Pawn")) != pawn) return;

    const auto inputMode = ReadInputModeTag(controller);
    const auto modeLower = ToLower(inputMode);
    if (IsLegitimateUiInputMode(modeLower)) return;

    std::vector<UObject*> introWidgets;
    const bool hasIntroWidget = HasStalledNarrativeIntroWidget(world, introWidgets);
    const bool stuckIntroMode = modeLower.find("narrativeintro") != std::string::npos;
    // While Dominion is still in its initial load/spawn transition (inputMode == "None" or empty,
    // or IsPlayerReady() == false), the engine intentionally holds the pawn in MOVE_None behind
    // the loading screen while World Partition cells stream in. Forcing MOVE_Walking or
    // SetInputMode_GameOnly here drops/wedges the pawn before terrain collision loads.
    const bool inInitialTransition = modeLower.empty() || modeLower == "none";
    if ((inInitialTransition || !IsPlayerReady(controller)) && !hasIntroWidget && !stuckIntroMode) {
        return;
    }
    const bool stuckCinematic = ReadBool(controller, TEXT("bCinematicMode"), false);
    const bool stuckMove = IsMoveOrLookIgnored(controller, TEXT("/Script/Engine.Controller:IsMoveInputIgnored"));
    const bool stuckLook = IsMoveOrLookIgnored(controller, TEXT("/Script/Engine.Controller:IsLookInputIgnored"));

    bool stuckFade = false;
    auto* camera = AH::GetObjectRef(controller, TEXT("PlayerCameraManager"));
    if (Usable(camera) && ReadBool(camera, TEXT("bEnableFading"), false)) {
        try {
            if (auto* fp = CastField<FNumericProperty>(
                    DragonWilds::PropertyHelper::GetPropertyByName(camera->GetClassPrivate(), TEXT("FadeAmount")));
                fp && fp->GetArrayDim() == 1) {
                stuckFade = fp->GetFloatingPointPropertyValue(fp->ContainerPtrToValuePtr<void>(camera)) > 0.05;
            }
        } catch (...) {}
    }

    bool stuckMovementNone = false;
    auto* charMove = AH::GetObjectRef(pawn, TEXT("CharacterMovement"));
    if (Usable(charMove)) {
        try {
            if (auto* mp = DragonWilds::PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("MovementMode"))) {
                std::int64_t modeVal = -1;
                void* ptr = mp->ContainerPtrToValuePtr<void>(charMove);
                if (auto* ep = CastField<FEnumProperty>(mp); ep && ep->GetUnderlyingProperty()) {
                    modeVal = ep->GetUnderlyingProperty()->GetSignedIntPropertyValue(ptr);
                } else if (auto* np = CastField<FNumericProperty>(mp)) {
                    modeVal = np->GetSignedIntPropertyValue(ptr);
                }
                stuckMovementNone = (modeVal == 0); // MOVE_None
            }
        } catch (...) {}
    }

    bool stuckViewTarget = false;
    const bool mountedMode = modeLower.find("mounted") != std::string::npos
        || modeLower.find("pilotable") != std::string::npos
        || modeLower.find("occupant") != std::string::npos;
    if (!mountedMode) {
        try {
            AH::FunctionCall getVt(controller, TEXT("/Script/Engine.Controller:GetViewTarget"));
            getVt.Invoke();
            auto* vt = getVt.Result<UObject*>();
            if (Usable(vt) && vt != pawn && vt != controller) {
                stuckViewTarget = true;
            }
        } catch (...) {}
    }

    bool stuckFrozen = false;
    if (allowLateMovementRestore && Usable(charMove)) {
        try {
            if (auto* isFrozenFn = charMove->GetFunctionByNameInChain(TEXT("IsCharacterFrozen"))) {
                AH::FunctionCall call(charMove, isFrozenFn);
                call.Invoke();
                stuckFrozen = call.Result<bool>();
            }
        } catch (...) {}
    }

    const bool hasExplicitLockout = hasIntroWidget || stuckIntroMode || stuckCinematic || stuckMove || stuckLook || stuckViewTarget;
    const bool inGameplayMode = modeLower.find("gameplay") != std::string::npos;
    const bool actionableMovementNone = stuckMovementNone && (hasExplicitLockout || (allowLateMovementRestore && inGameplayMode));
    const bool actionableFrozen = stuckFrozen && allowLateMovementRestore && inGameplayMode;

    if (!hasExplicitLockout && !stuckFade && !actionableMovementNone && !actionableFrozen) {
        if (allowLateMovementRestore && inGameplayMode) {
            std::vector<std::string> lateCleared;
            DismissStuckLoadingOverlays(&lateCleared);
            const bool clearedRealOverlay = std::any_of(lateCleared.begin(), lateCleared.end(),
                [](const std::string& s) { return s != "async_loading_screen"; });
            if (clearedRealOverlay) {
                std::string summary;
                for (const auto& item : lateCleared) summary += (summary.empty() ? "" : ", ") + item;
                const auto who = PS::CharacterLoadAudit::Current.Character.empty()
                    ? std::string("(local)") : PS::CharacterLoadAudit::Current.Character;
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PLAYER-CONTROL][RESTORED] character='{}' cleared=[{}] (input_mode='{}')\n"),
                    PS::ToWideSafe(who), PS::ToWideSafe(summary), PS::ToWideSafe(inputMode.empty() ? "None" : inputMode));
            }
        }
        return;
    }

    double groundZ = 0.0, capsuleHalfHeight = 96.0;
    bool hasGround = true;
    if (actionableMovementNone || actionableFrozen) {
        hasGround = ProbeGroundBelowPawn(world, pawn, groundZ, capsuleHalfHeight);
        if (!hasGround && outDeferredForGround) {
            *outDeferredForGround = true;
            return;
        }
    }

    std::vector<std::string> cleared;
    if (hasGround && (actionableMovementNone || actionableFrozen) && pawn->IsA<AActor>()) {
        try {
            auto* actor = static_cast<AActor*>(pawn);
            const auto loc = AH::GetActorLocation(actor);
            if (std::isfinite(loc.Z()) && (loc.Z() - capsuleHalfHeight) < (groundZ - 12.0)) {
                AH::FunctionCall move(actor, TEXT("/Script/Engine.Actor:K2_SetActorLocation"));
                move.Arg(TEXT("NewLocation"), FVector(loc.X(), loc.Y(), groundZ + capsuleHalfHeight + 10.0))
                    .Arg(TEXT("bSweep"), false)
                    .Arg(TEXT("bTeleport"), true)
                    .Invoke();
                cleared.push_back("ground_lifted");
            }
        } catch (...) {}
    }
    if (hasIntroWidget) {
        for (auto* w : introWidgets) {
            try {
                if (auto* fn = w->GetFunctionByNameInChain(TEXT("DeactivateWidget"))) {
                    AH::FunctionCall deact(w, fn);
                    deact.Invoke();
                }
            } catch (...) {}
            try {
                AH::FunctionCall rem(w, TEXT("/Script/UMG.Widget:RemoveFromParent"));
                rem.Invoke();
            } catch (...) {}
        }
        cleared.push_back("narrative_intro_widget");
    }
    if (stuckIntroMode) cleared.push_back("narrative_intro_mode");
    if (stuckCinematic) {
        try {
            AH::FunctionCall cin(controller, TEXT("/Script/Engine.PlayerController:SetCinematicMode"));
            cin.Arg(TEXT("bInCinematicMode"), false)
               .Arg(TEXT("bHidePlayer"), false)
               .Arg(TEXT("bAffectsHUD"), false)
               .Arg(TEXT("bAffectsMovement"), true)
               .Arg(TEXT("bAffectsTurning"), true)
               .Invoke();
        } catch (...) {}
        cleared.push_back("cinematic_mode");
    }
    if (stuckMove || stuckLook || stuckIntroMode || stuckCinematic || hasIntroWidget || actionableMovementNone) {
        try {
            AH::FunctionCall resetAll(controller, TEXT("/Script/Engine.Controller:ResetIgnoreInputFlags"));
            resetAll.Invoke();
        } catch (...) {}
        try {
            AH::FunctionCall resetMove(controller, TEXT("/Script/Engine.Controller:ResetIgnoreMoveInput"));
            resetMove.Invoke();
        } catch (...) {}
        try {
            AH::FunctionCall resetLook(controller, TEXT("/Script/Engine.Controller:ResetIgnoreLookInput"));
            resetLook.Invoke();
        } catch (...) {}
        if (stuckMove) cleared.push_back("ignore_move_input");
        if (stuckLook) cleared.push_back("ignore_look_input");
    }
    try {
        if (auto* wbl = FindObj(TEXT("/Script/UMG.Default__WidgetBlueprintLibrary"))) {
            AH::FunctionCall gameOnly(wbl, TEXT("/Script/UMG.WidgetBlueprintLibrary:SetInputMode_GameOnly"));
            gameOnly.Arg(TEXT("PlayerController"), controller).Arg(TEXT("bInFlushInput"), false).Invoke();
            AH::FunctionCall focus(wbl, TEXT("/Script/UMG.WidgetBlueprintLibrary:SetFocusToGameViewport"));
            focus.Invoke();
        }
    } catch (...) {}
    WriteBool(controller, TEXT("bShowMouseCursor"), false);
    try {
        AH::FunctionCall flush(controller, TEXT("/Script/Engine.PlayerController:FlushPressedKeys"));
        flush.Invoke();
    } catch (...) {}
    if (allowLateMovementRestore && inGameplayMode && actionableMovementNone) {
        const bool worldLoaded = ReadBool(pawn, TEXT("bWorldLoadedAroundCharacter"), true);
        if (!worldLoaded) {
            WriteBool(pawn, TEXT("bWorldLoadedAroundCharacter"), true);
            cleared.push_back("world_loaded_flag");
        }
        try {
            if (auto* fn = pawn->GetFunctionByNameInChain(TEXT("Client_OnEveryCellsLoadedForTheFirstTime"))) {
                AH::FunctionCall cellsLoaded(pawn, fn);
                cellsLoaded.Invoke();
                cleared.push_back("cells_loaded_gate");
            }
        } catch (...) {}
        try {
            if (auto* fn = pawn->GetFunctionByNameInChain(TEXT("Client_NotifyTeleportWithDelayComplete"))) {
                AH::FunctionCall tpDone(pawn, fn);
                tpDone.Arg(TEXT("bDisplayLoadingScreen"), false).Invoke();
                cleared.push_back("teleport_complete_gate");
            }
        } catch (...) {}
    }
    try {
        AH::FunctionCall enable(pawn, TEXT("/Script/Engine.Actor:EnableInput"));
        enable.Arg(TEXT("PlayerController"), controller).Invoke();
    } catch (...) {}
    try {
        if (auto* fn = pawn->GetFunctionByNameInChain(TEXT("EnablePlayerInput"))) {
            AH::FunctionCall enableDom(pawn, fn);
            enableDom.Invoke();
            cleared.push_back("dom_player_input");
        }
    } catch (...) {}
    try {
        if (auto* fn = controller->GetFunctionByNameInChain(TEXT("RefreshInputMode"))) {
            AH::FunctionCall refresh(controller, fn);
            refresh.Invoke();
        }
    } catch (...) {}
    try {
        if (auto* fn = controller->GetFunctionByNameInChain(TEXT("UpdateInputMode"))) {
            AH::FunctionCall update(controller, fn);
            update.Invoke();
        }
    } catch (...) {}

    if (actionableMovementNone && Usable(charMove)) {
        try {
            const uint8 walking = 1; // EMovementMode::MOVE_Walking
            const uint8 custom = 0;
            AH::FunctionCall setMode(charMove, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
            setMode.Arg(TEXT("NewMovementMode"), walking).Arg(TEXT("NewCustomMode"), custom).Invoke();
            cleared.push_back("movement_none");
        } catch (...) {}
    }
    if (allowLateMovementRestore && inGameplayMode && Usable(charMove)) {
        try {
            auto* isFrozenFn = charMove->GetFunctionByNameInChain(TEXT("IsCharacterFrozen"));
            auto* unfreezeFn = charMove->GetFunctionByNameInChain(TEXT("UnFreezeCharacter"));
            const auto checkFrozen = [&]() noexcept -> bool {
                if (!isFrozenFn) return false;
                try {
                    AH::FunctionCall call(charMove, isFrozenFn);
                    call.Invoke();
                    return call.Result<bool>();
                } catch (...) { return false; }
            };
            if (isFrozenFn && unfreezeFn && checkFrozen()) {
                std::vector<UObject*> candidates;
                const auto pushUnique = [&](UObject* obj) {
                    if (Usable(obj) && std::find(candidates.begin(), candidates.end(), obj) == candidates.end()) {
                        candidates.push_back(obj);
                    }
                };
                pushUnique(AH::GetObjectRef(pawn, TEXT("WorldPartitionAwareComponent")));
                pushUnique(pawn);
                pushUnique(controller);
                pushUnique(charMove);
                pushUnique(world);
                if (auto* compClass = static_cast<UClass*>(FindObj(TEXT("/Script/Engine.ActorComponent")))) {
                    if (pawn->IsA<AActor>()) {
                        for (auto* c : static_cast<AActor*>(pawn)->GetComponentsByClass(compClass)) pushUnique(c);
                    }
                    if (controller->IsA<AActor>()) {
                        for (auto* c : static_cast<AActor*>(controller)->GetComponentsByClass(compClass)) pushUnique(c);
                    }
                }
                for (const TCHAR* subClassPath : {
                    TEXT("/Script/Dominion.TeleportSubsystem"),
                    TEXT("/Script/Dominion.FadeSubsystem"),
                    TEXT("/Script/Dominion.PersistenceSubsystem")
                }) {
                    if (auto* cls = static_cast<UClass*>(FindObj(subClassPath))) {
                        TArray<UObject*> subs;
                        UECustom::UObjectGlobals::GetObjectsOfClass(cls, subs, true);
                        for (auto* s : subs) pushUnique(s);
                    }
                }
                for (auto* locker : candidates) {
                    try {
                        AH::FunctionCall unfreeze(charMove, unfreezeFn);
                        unfreeze.Arg(TEXT("LockerObject"), locker).Invoke();
                    } catch (...) {}
                    if (!checkFrozen()) {
                        cleared.push_back("freeze_lock:" + RC::to_string(locker->GetClassPrivate()->GetName()));
                        break;
                    }
                }
                if (checkFrozen()) {
                    cleared.push_back("freeze_lock_still_active");
                }
            }
        } catch (...) {}
    }
    if (allowLateMovementRestore && inGameplayMode) {
        DismissStuckLoadingOverlays(&cleared);
    }
    if (stuckFade && Usable(camera)) {
        try {
            AH::FunctionCall fade(camera, TEXT("/Script/Engine.PlayerCameraManager:SetManualCameraFade"));
            fade.Arg(TEXT("InFadeAmount"), 0.0f)
                .JsonArg(TEXT("Color"), {{"R", 0.f}, {"G", 0.f}, {"B", 0.f}, {"A", 1.f}})
                .Arg(TEXT("bInFadeAudio"), false)
                .Invoke();
            cleared.push_back("camera_fade");
        } catch (...) {}
    }
    if (stuckViewTarget) {
        try {
            AH::FunctionCall vt(controller, TEXT("/Script/Engine.PlayerController:SetViewTargetWithBlend"));
            vt.Arg(TEXT("NewViewTarget"), pawn)
              .Arg(TEXT("BlendTime"), 0.0f)
              .Arg(TEXT("BlendFunc"), static_cast<uint8>(0))
              .Arg(TEXT("BlendExp"), 0.0f)
              .Arg(TEXT("bLockOutgoing"), false)
              .Invoke();
            cleared.push_back("view_target");
        } catch (...) {}
    }

    std::string summary;
    for (const auto& item : cleared) summary += (summary.empty() ? "" : ", ") + item;
    const auto who = PS::CharacterLoadAudit::Current.Character.empty()
        ? std::string("(local)") : PS::CharacterLoadAudit::Current.Character;
    PS::ConsolidatedLog<LogLevel::Normal>(
        STR("[RuneSchema] [PLAYER-CONTROL][RESTORED] character='{}' cleared=[{}] (input_mode='{}')\n"),
        PS::ToWideSafe(who), PS::ToWideSafe(summary), PS::ToWideSafe(inputMode.empty() ? "None" : inputMode));
}

inline void EnsureMidSessionFreezeGuard(UObject* controller, UObject* pawn) noexcept {
    if (Storefront::IsDedicatedServer() || !IsLocalGameplayController(controller) || !Usable(pawn)) return;
    std::lock_guard lock(g_mutex);
    g_watchedController = WeakObject(controller);
    g_watchedPawn = WeakObject(pawn);
    g_frozenSinceMs = 0;
    if (g_freezeGuardTick != Hook::ERROR_ID) return;
    Hook::FCallbackOptions options{};
    options.OwnerModName = TEXT("RuneSchema");
    options.HookName = TEXT("PlayerControlFreezeGuard");
    g_freezeGuardTick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>& iteration, UEngine*, float, bool) {
        const uint64_t now = GetTickCount64();
        UObject* ctrl = nullptr;
        UObject* pwn = nullptr;
        {
            std::lock_guard lk(g_mutex);
            if (now - g_lastFreezeCheckMs < 1000) return;
            g_lastFreezeCheckMs = now;
            // Skip while the initial entry settle check is actively managing this pawn.
            if (g_tick != Hook::ERROR_ID) return;
            ctrl = g_watchedController.Get();
            pwn = g_watchedPawn.Get();
            if (!Usable(ctrl) || !Usable(pwn)) {
                g_watchedController = {};
                g_watchedPawn = {};
                g_frozenSinceMs = 0;
                g_freezeGuardTick = Hook::ERROR_ID;
                iteration.RemoveSelf();
                return;
            }
        }
        if (!IsLocalGameplayController(ctrl)) return;
        if (AH::GetObjectRef(ctrl, TEXT("Pawn")) != pwn) return;
        const auto modeLower = ToLower(ReadInputModeTag(ctrl));
        if (modeLower.find("gameplay") == std::string::npos || IsLegitimateUiInputMode(modeLower)) {
            std::lock_guard lk(g_mutex);
            g_frozenSinceMs = 0;
            return;
        }
        auto* charMove = AH::GetObjectRef(pwn, TEXT("CharacterMovement"));
        if (!Usable(charMove)) return;
        bool isFrozen = false;
        try {
            if (auto* isFrozenFn = charMove->GetFunctionByNameInChain(TEXT("IsCharacterFrozen"))) {
                AH::FunctionCall call(charMove, isFrozenFn);
                call.Invoke();
                isFrozen = call.Result<bool>();
            }
        } catch (...) {}
        bool isMoveNone = false;
        if (!isFrozen) {
            try {
                if (auto* mp = DragonWilds::PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("MovementMode"))) {
                    std::int64_t modeVal = -1;
                    void* ptr = mp->ContainerPtrToValuePtr<void>(charMove);
                    if (auto* ep = CastField<FEnumProperty>(mp); ep && ep->GetUnderlyingProperty()) {
                        modeVal = ep->GetUnderlyingProperty()->GetSignedIntPropertyValue(ptr);
                    } else if (auto* np = CastField<FNumericProperty>(mp)) {
                        modeVal = np->GetSignedIntPropertyValue(ptr);
                    }
                    isMoveNone = (modeVal == 0); // MOVE_None
                }
            } catch (...) {}
        }
        if (!isFrozen && !isMoveNone) {
            std::lock_guard lk(g_mutex);
            g_frozenSinceMs = 0;
            return;
        }
        uint64_t frozenDuration = 0;
        {
            std::lock_guard lk(g_mutex);
            if (g_frozenSinceMs == 0) g_frozenSinceMs = now;
            frozenDuration = now - g_frozenSinceMs;
        }
        // Wait 2.5s so normal quick streaming transitions finish naturally, then rescue if ground exists.
        if (frozenDuration < 2500) return;
        bool deferredForGround = false;
        InspectAndRestore(ctrl, pwn, true, &deferredForGround);
        if (!deferredForGround) {
            std::lock_guard lk(g_mutex);
            g_frozenSinceMs = now; // Brief cooldown before checking again if WP tries to re-freeze
        }
    }, options);
}

inline void ArmSettleCheck(UObject* controller, UObject* pawn, bool freezeWatchdogOnly = false) noexcept {
    if (Storefront::IsDedicatedServer() || !IsLocalGameplayController(controller) || !Usable(pawn)) return;
    EnsureMidSessionFreezeGuard(controller, pawn);
    std::lock_guard lock(g_mutex);
    if (freezeWatchdogOnly && g_tick != Hook::ERROR_ID) return; // Do not reset an active world-entry settle check.
    g_pendingController = WeakObject(controller);
    g_pendingPawn = WeakObject(pawn);
    g_armedAtMs = GetTickCount64();
    // Mid-session FreezeCharacter watchdog runs a single bounded check at +3.0s (no idle ticks).
    g_checksDone = freezeWatchdogOnly ? 10 : 0;
    if (g_tick != Hook::ERROR_ID) return;
    Hook::FCallbackOptions options{};
    options.OwnerModName = TEXT("RuneSchema");
    options.HookName = TEXT("PlayerControlSettleCheck");
    g_tick = Hook::RegisterEngineTickPostCallback([](Hook::TCallbackIterationData<void>& iteration, UEngine*, float, bool) {
        UObject* ctrl = nullptr;
        UObject* pwn = nullptr;
        bool due = false;
        bool done = false;
        {
            std::lock_guard lk(g_mutex);
            ctrl = g_pendingController.Get();
            pwn = g_pendingPawn.Get();
            if (!Usable(ctrl) || !Usable(pwn)) {
                g_tick = Hook::ERROR_ID;
                iteration.RemoveSelf();
                return;
            }
            const uint64_t elapsed = GetTickCount64() - g_armedAtMs;
            bool finalTimeout = false;
            if (g_checksDone == 0 && elapsed >= 1500) {
                g_checksDone = 1;
                due = true;
            } else if (g_checksDone == 1 && elapsed >= 6000) {
                g_checksDone = 2;
                due = true;
                done = true;
            } else if (g_checksDone == 10 && elapsed >= 3000) {
                g_checksDone = 2;
                due = true;
                done = true;
            } else if (g_checksDone >= 20) {
                const uint64_t waitIndex = static_cast<uint64_t>(g_checksDone - 20);
                const uint64_t nextAt = 6000 + (waitIndex + 1) * 1000;
                if (elapsed >= 20000) {
                    g_checksDone = 2;
                    due = true;
                    done = true;
                    finalTimeout = true;
                } else if (elapsed >= nextAt) {
                    ++g_checksDone;
                    due = true;
                    done = true;
                }
            }
            if (done) {
                // Keep tick alive only if InspectAndRestore defers for unloaded ground (handled below).
            }
            (void)finalTimeout;
        }
        bool deferredForGround = false;
        if (due) {
            const bool allowDefer = done && (GetTickCount64() - g_armedAtMs) < 20000;
            InspectAndRestore(ctrl, pwn, done, allowDefer ? &deferredForGround : nullptr);
        }
        if (done) {
            std::lock_guard lk(g_mutex);
            if (deferredForGround && g_checksDone < 35) {
                if (g_checksDone < 20) g_checksDone = 20;
            } else {
                g_pendingController = {};
                g_pendingPawn = {};
                g_tick = Hook::ERROR_ID;
                iteration.RemoveSelf();
            }
        }
    }, options);
}
} // namespace Detail

inline void OnPossessionObserved(RC::Unreal::UObject* controller, RC::Unreal::UObject* pawn) noexcept {
    Detail::ArmSettleCheck(controller, pawn);
}

inline void Start() noexcept {
    if (Storefront::IsDedicatedServer()) return;
    if (Detail::g_route) return;
    Detail::g_route = ProcessEventDispatch::Add(
        ProcessEventDispatch::Phase::Post,
        {TEXT("HandlePossessedPawnChanged"), TEXT("ClientRestart"), TEXT("ReceivePossessed"), TEXT("BP_OnPlayerControllerReady"), TEXT("FreezeCharacter")},
        "PlayerControlRecovery",
        [](RC::Unreal::Hook::TCallbackIterationData<void>&, RC::Unreal::UObject* source,
           RC::Unreal::UFunction* fn, void*) {
            if (!Detail::Usable(source) || !fn) return;
            try {
                const bool isFreeze = (fn->GetName() == TEXT("FreezeCharacter"));
                RC::Unreal::UObject* ctrl = nullptr;
                RC::Unreal::UObject* pawn = nullptr;
                auto* pcClass = static_cast<RC::Unreal::UClass*>(Detail::FindObj(TEXT("/Script/Engine.PlayerController")));
                auto* pawnClass = static_cast<RC::Unreal::UClass*>(Detail::FindObj(TEXT("/Script/Dominion.DominionPlayerCharacter")));
                if (pcClass && source->IsA(pcClass)) {
                    ctrl = source;
                    pawn = DragonWilds::ActorHelper::GetObjectRef(ctrl, TEXT("Pawn"));
                } else if (pawnClass && source->IsA(pawnClass)) {
                    pawn = source;
                    ctrl = DragonWilds::ActorHelper::GetObjectRef(pawn, TEXT("Controller"));
                } else if (auto* outer = source->GetOuterPrivate(); Detail::Usable(outer) && pawnClass && outer->IsA(pawnClass)) {
                    pawn = outer;
                    ctrl = DragonWilds::ActorHelper::GetObjectRef(pawn, TEXT("Controller"));
                }
                if (Detail::Usable(ctrl) && Detail::Usable(pawn)) {
                    Detail::ArmSettleCheck(ctrl, pawn, isFreeze);
                }
            } catch (...) {}
        });
}

inline void Shutdown() noexcept {
    ProcessEventDispatch::Remove(Detail::g_route);
    RC::Unreal::Hook::GlobalCallbackId activeTick = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId activeGuard = RC::Unreal::Hook::ERROR_ID;
    {
        std::lock_guard lock(Detail::g_mutex);
        activeTick = std::exchange(Detail::g_tick, RC::Unreal::Hook::ERROR_ID);
        activeGuard = std::exchange(Detail::g_freezeGuardTick, RC::Unreal::Hook::ERROR_ID);
        Detail::g_pendingController = {};
        Detail::g_pendingPawn = {};
        Detail::g_watchedController = {};
        Detail::g_watchedPawn = {};
        Detail::g_frozenSinceMs = 0;
    }
    if (activeTick != RC::Unreal::Hook::ERROR_ID) RC::Unreal::Hook::UnregisterCallback(activeTick);
    if (activeGuard != RC::Unreal::Hook::ERROR_ID) RC::Unreal::Hook::UnregisterCallback(activeGuard);
}
} // namespace PS::PlayerControlRecovery
