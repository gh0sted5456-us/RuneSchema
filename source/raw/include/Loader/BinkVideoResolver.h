#pragma once
#include "Core/VideoReference.h"
#include "Loader/MovieSubloader.h"
#include "SDK/WeakObjectHandle.h"
#include "Runtime/HostServices.h"
#include "Runtime/Storefront.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Utility/Logging.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/World.hpp"
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>

// Runtime UBinkMediaPlayer resolver and native video-tutorial notification dispatcher.
// Supports both cooked UBinkMediaPlayer assets (/Mount/Path/Asset.Asset) and mod-local
// loose .bk2 files (videos/clip.bk2 inside the mod folder) without requiring UE cooking.
namespace DragonWilds::BinkVideoResolver {
using namespace RC::Unreal;

namespace detail {
inline std::mutex& CacheMutex() {
    static std::mutex m;
    return m;
}
inline std::map<std::string, PS::WeakObjectHandle>& RuntimePlayerCache() {
    static std::map<std::string, PS::WeakObjectHandle> cache;
    return cache;
}
inline bool IsLive(UObject* obj) noexcept {
    return obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}
inline std::optional<std::filesystem::path> FindExistingModBk2(const std::string& modOwner, std::string_view relativePath) {
    if (modOwner.empty() || !PS::VideoReference::IsModBk2Path(relativePath)) return std::nullopt;
    std::error_code ec;
    const std::array<std::filesystem::path, 2> roots{
        PS::HostServices::ModDirectory() / "mods" / modOwner,
        PS::HostServices::WorkingDirectory() / "Mods" / modOwner
    };
    for (const auto& root : roots) {
        if (auto resolved = PS::VideoReference::ResolveModBk2Path(root, relativePath)) {
            if (std::filesystem::is_regular_file(*resolved, ec) && !ec) return resolved;
        }
    }
    if (auto indexed = PS::MovieSubloader::ResolveUrl(relativePath)) {
        std::filesystem::path p(*indexed);
        if (std::filesystem::is_regular_file(p, ec) && !ec) return p;
    }
    return std::nullopt;
}
inline void SetBoolField(UObject* obj, const TCHAR* name, bool value) {
    if (auto* prop = CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name))) {
        prop->SetPropertyValueInContainer(obj, value);
    }
}
inline void SetByteEnumField(UObject* obj, const TCHAR* name, uint8_t value) {
    auto* prop = PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name);
    if (!prop) return;
    if (auto* bp = CastField<FByteProperty>(prop)) {
        bp->SetPropertyValue(bp->ContainerPtrToValuePtr<void>(obj), value);
    } else if (auto* ep = CastField<FEnumProperty>(prop)) {
        if (auto* underlying = ep->GetUnderlyingProperty()) {
            underlying->SetIntPropertyValue(prop->ContainerPtrToValuePtr<void>(obj), static_cast<uint64_t>(value));
        }
    }
}
inline void SetStringField(UObject* obj, const TCHAR* name, const std::wstring& value) {
    if (auto* prop = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name))) {
        FString str(value.c_str());
        prop->SetPropertyValue(prop->ContainerPtrToValuePtr<void>(obj), str);
    }
}
inline UObject* FindNotificationsSubsystem(UObject* controller) {
    if (!IsLive(controller) || !controller->GetWorld()) return nullptr;
    auto* type = ActorHelper::ResolveClass(TEXT("/Script/Dominion.NotificationsSubsystem"));
    if (!type) return nullptr;
    TArray<UObject*> candidates;
    UECustom::UObjectGlobals::GetObjectsOfClass(type, candidates, true);
    UObject* fallback = nullptr;
    auto* world = controller->GetWorld();
    UObject* localPlayer = nullptr;
    try { localPlayer = ActorHelper::GetObjectRef(controller, TEXT("Player")); } catch (...) {}
    for (auto* candidate : candidates) {
        if (!IsLive(candidate)) continue;
        if (localPlayer && candidate->GetOuterPrivate() == localPlayer) return candidate;
        if (candidate->GetWorld() == world || candidate->GetOuterPrivate() == world) return candidate;
        if (!fallback) fallback = candidate;
    }
    return fallback;
}
} // namespace detail

// Resolves a cooked UBinkMediaPlayer asset or creates/caches a rooted runtime UBinkMediaPlayer
// backed by a mod-local .bk2 file. Returns nullptr (with warning) on failure; never throws.
inline UObject* ResolvePlayer(const PS::VideoReference::Spec& spec, const std::string& modOwner) {
    if (!PS::VideoReference::ValidPath(spec.Path)) return nullptr;
    auto* binkClass = ActorHelper::ResolveClass(TEXT("/Script/BinkMediaPlayer.BinkMediaPlayer"));
    if (!binkClass) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] /Script/BinkMediaPlayer.BinkMediaPlayer class is unavailable.\n"));
        return nullptr;
    }

    if (PS::VideoReference::IsCookedAssetPath(spec.Path)) {
        auto* loaded = ActorHelper::ResolveObject(PS::ToWideSafe(spec.Path));
        if (!detail::IsLive(loaded) || !loaded->IsA(binkClass)) {
            PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] Cooked video '{}' did not resolve to a UBinkMediaPlayer asset.\n"),
                PS::ToWideSafe(spec.Path));
            return nullptr;
        }
        PS::MovieSubloader::RewritePlayer(loaded);
        return loaded;
    }

    const auto diskPath = detail::FindExistingModBk2(modOwner, spec.Path);
    if (!diskPath) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] Mod '{}' video file '{}' was not found inside the mod folder.\n"),
            PS::ToWideSafe(modOwner), PS::ToWideSafe(spec.Path));
        return nullptr;
    }

    const auto absWide = diskPath->wstring();
    const auto absUtf8 = diskPath->u8string();
    const std::string cacheKey = std::string(absUtf8.begin(), absUtf8.end())
        + (spec.Looping ? "|loop" : "|once")
        + (spec.Sound == PS::VideoReference::SoundMode::Simple ? "|sound" : "|mute");

    {
        std::lock_guard lock(detail::CacheMutex());
        if (const auto it = detail::RuntimePlayerCache().find(cacheKey); it != detail::RuntimePlayerCache().end()) {
            if (auto* existing = it->second.Get(); detail::IsLive(existing) && existing->IsA(binkClass)) {
                return existing;
            }
        }
    }

    auto* outer = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, TEXT("/Engine/Transient"), false);
    FStaticConstructObjectParameters params(binkClass, outer);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone);
    auto* player = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!detail::IsLive(player) || !player->IsA(binkClass)) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] Failed to construct runtime UBinkMediaPlayer for '{}'.\n"), absWide);
        return nullptr;
    }
    player->SetRootSet();
    detail::SetStringField(player, TEXT("URL"), absWide);
    detail::SetBoolField(player, TEXT("Looping"), spec.Looping);
    detail::SetBoolField(player, TEXT("StartImmediately"), false);
    detail::SetBoolField(player, TEXT("DelayedOpen"), true);
    detail::SetByteEnumField(player, TEXT("BinkSoundTrack"),
        spec.Sound == PS::VideoReference::SoundMode::Simple ? 1 : 0);
    detail::SetByteEnumField(player, TEXT("BinkDrawStyle"), 0 /* RenderToTexture */);

    {
        std::lock_guard lock(detail::CacheMutex());
        detail::RuntimePlayerCache()[cacheKey].Assign(player);
    }
    PS::Log<RC::LogLevel::Verbose>(STR("[VIDEO] Created runtime UBinkMediaPlayer for '{}' (loop={}, sound={}).\n"),
        absWide, spec.Looping, spec.Sound == PS::VideoReference::SoundMode::Simple ? STR("Simple") : STR("None"));
    return player;
}

// Writes PerkUsageVideo on a USkillPerkData object (either runtime-built or cooked).
inline bool ApplyToSkillPerk(UObject* perkObject, const PS::VideoReference::Spec& spec, const std::string& modOwner) {
    if (!detail::IsLive(perkObject)) return false;
    auto* prop = CastField<FObjectPropertyBase>(
        PropertyHelper::GetPropertyByName(perkObject->GetClassPrivate(), TEXT("PerkUsageVideo")));
    if (!prop || prop->GetElementSize() != sizeof(UObject*)
        || !ReflectedContract::Fits(prop, perkObject->GetClassPrivate()->GetPropertiesSize())) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] SkillPerkData.PerkUsageVideo property is unavailable.\n"));
        return false;
    }
    auto* player = ResolvePlayer(spec, modOwner);
    if (!player) return false;
    if (auto* expected = prop->GetPropertyClass().Get(); expected && !player->IsA(expected)) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] Resolved video '{}' does not match SkillPerkData.PerkUsageVideo class.\n"),
            PS::ToWideSafe(spec.Path));
        return false;
    }
    *prop->ContainerPtrToValuePtr<UObject*>(perkObject) = player;
    return true;
}

// Plays a video in-game via Dominion's native UNotificationsSubsystem::DispatchVideoTutorialNotification.
// Safe no-op on dedicated servers or non-local controllers.
inline bool DispatchNotification(UObject* controller, const PS::VideoReference::Spec& spec,
                                 const std::string& modOwner, const std::string& fallbackText = {}) {
    if (PS::Storefront::IsDedicatedServer() || !detail::IsLive(controller) || !controller->GetWorld()) return false;
    try {
        ActorHelper::FunctionCall local(controller, TEXT("/Script/Engine.Controller:IsLocalController"));
        local.Invoke();
        if (!local.Result<bool>()) return false;
    } catch (...) {
        return false;
    }
    auto* player = ResolvePlayer(spec, modOwner);
    if (!player) return false;
    auto* subsystem = detail::FindNotificationsSubsystem(controller);
    if (!subsystem) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] NotificationsSubsystem unavailable for video '{}'.\n"),
            PS::ToWideSafe(spec.Path));
        return false;
    }
    auto* fn = subsystem->GetFunctionByNameInChain(TEXT("DispatchVideoTutorialNotification"));
    auto* videoProp = fn ? CastField<FObjectPropertyBase>(fn->FindProperty(FName(TEXT("Video"), FNAME_Find))) : nullptr;
    auto* textProp = fn ? CastField<FTextProperty>(fn->FindProperty(FName(TEXT("TutorialText"), FNAME_Find))) : nullptr;
    if (!fn || fn->GetReturnProperty() || ReflectedContract::Count(fn) != 2
        || !ReflectedContract::Input(videoProp, fn) || videoProp->GetElementSize() != sizeof(UObject*)
        || !ReflectedContract::Input(textProp, fn) || !ReflectedContract::Text(textProp)) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] NotificationsSubsystem.DispatchVideoTutorialNotification contract changed.\n"));
        return false;
    }
    if (auto* expected = videoProp->GetPropertyClass().Get(); expected && !player->IsA(expected)) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] Video '{}' does not match DispatchVideoTutorialNotification.Video class.\n"),
            PS::ToWideSafe(spec.Path));
        return false;
    }
    const std::string caption = !spec.Text.empty() ? spec.Text : fallbackText;
    try {
        ActorHelper::FunctionCall call(subsystem, fn);
        call.Arg(TEXT("Video"), player)
            .JsonArg(TEXT("TutorialText"), caption)
            .Invoke();
        PS::Log<RC::LogLevel::Verbose>(STR("[VIDEO] Dispatched video notification '{}' (caption='{}').\n"),
            PS::ToWideSafe(spec.Path), PS::ToWideSafe(caption));
        return true;
    } catch (const std::exception& error) {
        PS::Log<RC::LogLevel::Warning>(STR("[VIDEO] Failed to dispatch video notification '{}': {}.\n"),
            PS::ToWideSafe(spec.Path), PS::ToWideSafe(error.what()));
        return false;
    }
}
} // namespace DragonWilds::BinkVideoResolver
