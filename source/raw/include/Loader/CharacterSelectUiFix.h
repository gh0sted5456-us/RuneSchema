#pragma once
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/WeakObjectHandle.h"
#include "Utility/Logging.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/UObject.hpp"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <vector>

// Relocates the Character Select "Achievements are disabled in custom and creative worlds."
// warning container (MainMenuCharacterSelect::AchievementWarning and
// MainMenuInviteCharSelect::AchievementWarning) to the top-left of the screen so it never
// collides with the right-hand skills grid when modded skills add extra rows.
namespace DragonWilds::CharacterSelectUiFix {
using namespace RC::Unreal;

namespace detail {
inline bool IsLive(UObject* obj) noexcept {
    return obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

inline std::mutex& LogMutex() {
    static std::mutex m;
    return m;
}

inline std::vector<PS::WeakObjectHandle>& LoggedWidgets() {
    static std::vector<PS::WeakObjectHandle> seen;
    return seen;
}

inline bool MarkLoggedOnce(UObject* screen) {
    std::lock_guard lock(LogMutex());
    auto& seen = LoggedWidgets();
    std::erase_if(seen, [](const PS::WeakObjectHandle& h) { return !IsLive(h.Get()); });
    for (const auto& h : seen) {
        if (h.Get() == screen) return false;
    }
    seen.emplace_back(screen);
    return true;
}

inline UObject* FindTopScreenContainer(UObject* screen, UClass* canvasClass, UClass* overlayClass, UClass* panelClass) {
    UObject* tree = nullptr;
    try { tree = ActorHelper::GetObjectRef(screen, TEXT("WidgetTree")); } catch (...) {}
    if (!IsLive(tree)) return nullptr;
    UObject* cur = nullptr;
    try { cur = ActorHelper::GetObjectRef(tree, TEXT("RootWidget")); } catch (...) {}

    for (int depth = 0; depth < 8 && IsLive(cur); ++depth) {
        if ((canvasClass && cur->IsA(canvasClass)) || (overlayClass && cur->IsA(overlayClass))) {
            return cur;
        }
        if (!panelClass || !cur->IsA(panelClass)) break;
        int32_t count = 0;
        try {
            ActorHelper::FunctionCall getCount(cur, TEXT("/Script/UMG.PanelWidget:GetChildrenCount"));
            getCount.Invoke();
            count = getCount.Result<int32_t>();
        } catch (...) {
            break;
        }
        if (count != 1) break;
        UObject* child = nullptr;
        try {
            ActorHelper::FunctionCall getChild(cur, TEXT("/Script/UMG.PanelWidget:GetChildAt"));
            getChild.Arg(TEXT("Index"), int32_t{0}).Invoke();
            child = getChild.Result<UObject*>();
        } catch (...) {
            break;
        }
        cur = child;
    }
    return nullptr;
}
} // namespace detail

inline bool IsCharacterSelectScreen(UObject* obj) noexcept {
    if (!detail::IsLive(obj)) return false;
    static UClass* charSelectClass = nullptr;
    static UClass* inviteSelectClass = nullptr;
    if (!charSelectClass) charSelectClass = ActorHelper::ResolveClass(TEXT("/Script/Dominion.MainMenuCharacterSelect"));
    if (!inviteSelectClass) inviteSelectClass = ActorHelper::ResolveClass(TEXT("/Script/Dominion.MainMenuInviteCharSelect"));
    return (charSelectClass && obj->IsA(charSelectClass)) || (inviteSelectClass && obj->IsA(inviteSelectClass));
}

inline void RelocateAchievementWarning(UObject* screen) {
    if (!IsCharacterSelectScreen(screen)) return;
    try {
        UObject* warning = nullptr;
        try { warning = ActorHelper::GetObjectRef(screen, TEXT("AchievementWarning")); } catch (...) {}
        if (!detail::IsLive(warning)) return;

        auto* canvasClass = ActorHelper::ResolveClass(TEXT("/Script/UMG.CanvasPanel"));
        auto* overlayClass = ActorHelper::ResolveClass(TEXT("/Script/UMG.Overlay"));
        auto* panelClass = ActorHelper::ResolveClass(TEXT("/Script/UMG.PanelWidget"));
        auto* canvasSlotClass = ActorHelper::ResolveClass(TEXT("/Script/UMG.CanvasPanelSlot"));
        auto* overlaySlotClass = ActorHelper::ResolveClass(TEXT("/Script/UMG.OverlaySlot"));

        UObject* slot = nullptr;
        try { slot = ActorHelper::GetObjectRef(warning, TEXT("Slot")); } catch (...) {}
        UObject* oldParent = nullptr;
        if (detail::IsLive(slot)) {
            try { oldParent = ActorHelper::GetObjectRef(slot, TEXT("Parent")); } catch (...) {}
        }

        auto* topContainer = detail::FindTopScreenContainer(screen, canvasClass, overlayClass, panelClass);
        UObject* activeParent = oldParent;

        // If AchievementWarning lives inside a sub-panel (e.g., the right-side info/skills box),
        // reparent it directly into the full-screen root CanvasPanel/Overlay first.
        if (detail::IsLive(topContainer) && topContainer != warning && oldParent != topContainer) {
            if (auto* addChildFn = topContainer->GetFunctionByNameInChain(TEXT("AddChild"))) {
                ActorHelper::FunctionCall addChild(topContainer, addChildFn);
                addChild.Arg(TEXT("Content"), warning).Invoke();
                if (auto* newSlot = addChild.Result<UObject*>()) {
                    slot = newSlot;
                    activeParent = topContainer;
                }
            }
        }

        if (!detail::IsLive(slot)) {
            try { slot = ActorHelper::GetObjectRef(warning, TEXT("Slot")); } catch (...) {}
        }
        if (!detail::IsLive(slot)) return;

        constexpr double TopLeftX = 48.0;
        constexpr double TopLeftY = 16.0;
        bool applied = false;

        if (canvasSlotClass && slot->IsA(canvasSlotClass)) {
            ActorHelper::FunctionCall setAnchors(slot, TEXT("/Script/UMG.CanvasPanelSlot:SetAnchors"));
            setAnchors.JsonArg(TEXT("InAnchors"), nlohmann::json{
                {"Minimum", {{"X", 0.0}, {"Y", 0.0}}},
                {"Maximum", {{"X", 0.0}, {"Y", 0.0}}}
            }).Invoke();

            ActorHelper::FunctionCall setAlignment(slot, TEXT("/Script/UMG.CanvasPanelSlot:SetAlignment"));
            setAlignment.JsonArg(TEXT("InAlignment"), nlohmann::json{{"X", 0.0}, {"Y", 0.0}}).Invoke();

            ActorHelper::FunctionCall setAutoSize(slot, TEXT("/Script/UMG.CanvasPanelSlot:SetAutoSize"));
            setAutoSize.Arg(TEXT("InbAutoSize"), true).Invoke();

            ActorHelper::FunctionCall setPosition(slot, TEXT("/Script/UMG.CanvasPanelSlot:SetPosition"));
            setPosition.JsonArg(TEXT("InPosition"), nlohmann::json{{"X", TopLeftX}, {"Y", TopLeftY}}).Invoke();

            ActorHelper::FunctionCall setZOrder(slot, TEXT("/Script/UMG.CanvasPanelSlot:SetZOrder"));
            setZOrder.Arg(TEXT("InZOrder"), int32_t{10}).Invoke();
            applied = true;
        } else if (overlaySlotClass && slot->IsA(overlaySlotClass)) {
            ActorHelper::FunctionCall setH(slot, TEXT("/Script/UMG.OverlaySlot:SetHorizontalAlignment"));
            setH.Arg(TEXT("InHorizontalAlignment"), uint8_t{1}).Invoke(); // HAlign_Left

            ActorHelper::FunctionCall setV(slot, TEXT("/Script/UMG.OverlaySlot:SetVerticalAlignment"));
            setV.Arg(TEXT("InVerticalAlignment"), uint8_t{1}).Invoke(); // VAlign_Top

            ActorHelper::FunctionCall setPad(slot, TEXT("/Script/UMG.OverlaySlot:SetPadding"));
            setPad.JsonArg(TEXT("InPadding"), nlohmann::json{
                {"Left", TopLeftX}, {"Top", TopLeftY}, {"Right", 0.0}, {"Bottom", 0.0}
            }).Invoke();
            applied = true;
        }

        if (applied) {
            // Clear any Blueprint render-translation offset so the badge sits cleanly at top-left.
            try {
                ActorHelper::FunctionCall clearOffset(warning, TEXT("/Script/UMG.Widget:SetRenderTranslation"));
                clearOffset.JsonArg(TEXT("Translation"), nlohmann::json{{"X", 0.0}, {"Y", 0.0}}).Invoke();
            } catch (...) {}

            if (detail::MarkLoggedOnce(screen)) {
                const auto oldName = detail::IsLive(oldParent) ? RC::to_string(oldParent->GetName()) : std::string("<none>");
                const auto newName = detail::IsLive(activeParent) ? RC::to_string(activeParent->GetName()) : std::string("<none>");
                const auto slotName = slot->GetClassPrivate() ? RC::to_string(slot->GetClassPrivate()->GetName()) : std::string("<unknown>");
                PS::Log<RC::LogLevel::Normal>(STR("[SKILLS][UI] Relocated AchievementWarning on '{}' ({} -> {}, slot={}) to top-left ({}, {}).\n"),
                    screen->GetName(), PS::ToWideSafe(oldName), PS::ToWideSafe(newName), PS::ToWideSafe(slotName), TopLeftX, TopLeftY);
            }
        }
    } catch (const std::exception& error) {
        PS::Log<RC::LogLevel::Warning>(STR("[SKILLS][UI] Could not relocate CharacterSelect AchievementWarning: {}\n"),
            PS::ToWideSafe(error.what()));
    } catch (...) {}
}

inline void RelocateExistingScreens() {
    for (const auto* path : {TEXT("/Script/Dominion.MainMenuCharacterSelect"), TEXT("/Script/Dominion.MainMenuInviteCharSelect")}) {
        auto* cls = ActorHelper::ResolveClass(path);
        if (!cls) continue;
        TArray<UObject*> instances;
        UECustom::UObjectGlobals::GetObjectsOfClass(cls, instances, true);
        for (auto* instance : instances) {
            RelocateAchievementWarning(instance);
        }
    }
}
} // namespace DragonWilds::CharacterSelectUiFix
