#pragma once
// Suppresses duplicate consecutive Client_OnRegionRevealed region-entry toasts while the player
// remains in the same region. Vanilla URevealedMapFogComponent::UpdateRegion clears
// CurrentMapRegion whenever FindCurrentRegion briefly misses for a single frame (e.g. while
// World Partition cells stream or spline boundaries refresh), then re-fires
// Client_OnRegionRevealed(SameRegion, bIsReReveal=true) every ReRevealWaitDuration (~30s) even
// while standing inside the region.
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/Storefront.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/WeakObjectHandle.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/FText.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/World.hpp"
#include "Helpers/String.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace PS::RegionRevealGuard {
namespace Detail {
using namespace RC;
using namespace RC::Unreal;
namespace AH = DragonWilds::ActorHelper;

struct TrackedFog {
    WeakObjectHandle Fog;
    WeakObjectHandle World;
    std::string LastRegionKey;
};

inline std::mutex g_mutex;
inline ProcessEventDispatch::Route g_route;
inline std::vector<TrackedFog> g_tracked;

inline bool Usable(UObject* obj) noexcept {
    return obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

inline std::string FoldLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

inline bool IsControllerLocal(UObject* candidate) noexcept {
    if (!Usable(candidate)) return false;
    for (const TCHAR* fnName : {TEXT("IsLocalPlayerController"), TEXT("IsLocalController")}) {
        try {
            if (auto* fn = candidate->GetFunctionByNameInChain(fnName)) {
                AH::FunctionCall call(candidate, fn);
                call.Invoke();
                return call.Result<bool>();
            }
        } catch (...) {}
    }
    return false;
}

inline bool IsLocalFogComponent(UObject* fog) noexcept {
    if (Storefront::IsDedicatedServer() || !Usable(fog)) return false;
    UObject* owner = nullptr;
    try {
        if (auto* fn = fog->GetFunctionByNameInChain(TEXT("GetOwner"))) {
            AH::FunctionCall call(fog, fn);
            call.Invoke();
            owner = call.Result<UObject*>();
        }
    } catch (...) {}
    if (!Usable(owner)) owner = fog->GetOuterPrivate();
    if (!Usable(owner)) return false;
    if (IsControllerLocal(owner)) return true;
    // Fallback if attached to PlayerState or Pawn rather than PlayerController.
    try {
        if (auto* fn = owner->GetFunctionByNameInChain(TEXT("GetPlayerController"))) {
            AH::FunctionCall call(owner, fn);
            call.Invoke();
            if (IsControllerLocal(call.Result<UObject*>())) return true;
        }
    } catch (...) {}
    try {
        if (auto* ownerClass = owner->GetClassPrivate();
            ownerClass && DragonWilds::PropertyHelper::GetPropertyByName(ownerClass, TEXT("Controller"))) {
            if (auto* ctrl = AH::GetObjectRef(owner, TEXT("Controller")); IsControllerLocal(ctrl)) {
                return true;
            }
        }
    } catch (...) {}
    return false;
}

inline std::string BuildRegionKey(UObject* region) {
    if (!Usable(region)) return {};
    auto* cls = region->GetClassPrivate();
    if (!cls) return {};

    std::uint8_t regionId = 0;
    try {
        if (auto* idProp = DragonWilds::PropertyHelper::GetPropertyByName(cls, TEXT("RegionID"))) {
            if (auto* bp = CastField<FByteProperty>(idProp)) {
                regionId = bp->GetPropertyValue(bp->ContainerPtrToValuePtr<void>(region));
            } else if (auto* np = CastField<FNumericProperty>(idProp)) {
                regionId = static_cast<std::uint8_t>(np->GetUnsignedIntPropertyValue(np->ContainerPtrToValuePtr<void>(region)));
            }
        }
    } catch (...) {}

    std::string tag;
    try {
        if (auto* tagProp = CastField<FStructProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(cls, TEXT("MapRegionTag")));
            tagProp && tagProp->GetStruct()) {
            if (auto* nameProp = CastField<FNameProperty>(
                    tagProp->GetStruct()->GetPropertyByNameInChain(TEXT("TagName")))) {
                void* tagPtr = tagProp->ContainerPtrToValuePtr<void>(region);
                const FName fn = nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(tagPtr));
                if (fn != NAME_None) tag = FoldLower(RC::to_string(fn.ToString()));
            }
        }
    } catch (...) {}

    std::string title;
    try {
        if (auto* textProp = CastField<FTextProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(cls, TEXT("RegionName")))) {
            const auto& val = textProp->GetPropertyValue(textProp->ContainerPtrToValuePtr<void>(region));
            title = FoldLower(RC::to_string(val.ToString()));
        }
    } catch (...) {}

    if (regionId == 0 && tag.empty() && title.empty()) {
        try { title = FoldLower(RC::to_string(region->GetName())); } catch (...) {}
    }
    return std::to_string(static_cast<unsigned>(regionId)) + "|" + tag + "|" + title;
}

inline void OnClientRegionRevealed(Hook::TCallbackIterationData<void>& iteration,
    UObject* source, UFunction* function, void* params) noexcept {
    static thread_local bool t_inGuard = false;
    if (t_inGuard || !Usable(source) || !function || !params) return;
    struct GuardScope {
        bool& Flag;
        explicit GuardScope(bool& f) noexcept : Flag(f) { Flag = true; }
        ~GuardScope() noexcept { Flag = false; }
    } scope(t_inGuard);

    try {
        auto* regParam = CastField<FObjectPropertyBase>(
            function->FindProperty(FName(TEXT("RevealedRegion"), FNAME_Find)));
        auto* reParam = CastField<FBoolProperty>(
            function->FindProperty(FName(TEXT("bIsReReveal"), FNAME_Find)));
        if (!regParam || !reParam || regParam->GetElementSize() != sizeof(UObject*)) return;

        UObject* revealedRegion = *regParam->ContainerPtrToValuePtr<UObject*>(params);
        if (!Usable(revealedRegion)) return;

        auto* world = source->GetWorld();
        if (!Usable(world)) world = revealedRegion->GetWorld();
        if (!Usable(world)) return;

        const bool isReReveal = reParam->GetPropertyValueInContainer(params);
        const bool isLocal = IsLocalFogComponent(source);
        const std::string regionKey = BuildRegionKey(revealedRegion);
        if (regionKey.empty()) return;

        bool suppress = false;
        {
            std::lock_guard lock(g_mutex);
            std::erase_if(g_tracked, [](const TrackedFog& entry) {
                return !Usable(entry.Fog.Get()) || !Usable(entry.World.Get());
            });
            auto it = std::find_if(g_tracked.begin(), g_tracked.end(),
                [&](const TrackedFog& entry) { return entry.Fog.Get() == source; });
            if (it == g_tracked.end()) {
                if (g_tracked.size() >= 64) g_tracked.erase(g_tracked.begin());
                g_tracked.push_back(TrackedFog{WeakObjectHandle(source), WeakObjectHandle(world), regionKey});
            } else if (it->World.Get() != world) {
                it->World = WeakObjectHandle(world);
                it->LastRegionKey = regionKey;
            } else if (it->LastRegionKey == regionKey && (isLocal || isReReveal)) {
                suppress = true;
            } else {
                it->LastRegionKey = regionKey;
            }
        }

        if (suppress) {
            *regParam->ContainerPtrToValuePtr<UObject*>(params) = nullptr;
            iteration.PreventOriginalFunctionCall();
        }
    } catch (...) {}
}
} // namespace Detail

inline void Start() noexcept {
    std::lock_guard lock(Detail::g_mutex);
    if (Detail::g_route) return;
    Detail::g_route = PS::ProcessEventDispatch::Add(
        ProcessEventDispatch::Phase::Pre,
        {TEXT("Client_OnRegionRevealed")},
        "RegionRevealGuard",
        [](RC::Unreal::Hook::TCallbackIterationData<void>& iteration, RC::Unreal::UObject* source,
           RC::Unreal::UFunction* function, void* params) {
            Detail::OnClientRegionRevealed(iteration, source, function, params);
        });
}

inline void Shutdown() noexcept {
    ProcessEventDispatch::Route route;
    {
        std::lock_guard lock(Detail::g_mutex);
        route = std::exchange(Detail::g_route, ProcessEventDispatch::Route{});
        Detail::g_tracked.clear();
    }
    PS::ProcessEventDispatch::Remove(route);
}
} // namespace PS::RegionRevealGuard
