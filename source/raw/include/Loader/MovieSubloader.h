#pragma once
#include "Loader/PakRuneSchemaStage.h"
// First-class /movies subloader for RuneSchema mods (sibling to /paks).
// Indexes <EnabledMod>/movies/**/*.bk2 in exact RuneSchema load order, rebinds cooked
// UBinkMediaPlayer assets whose URL points to ./<clip>.bk2 (which otherwise expects
// read-only Content/Movies/ on Game Pass), and hooks UBinkMediaPlayer:OpenUrl so
// lazily-loaded Bink players also resolve to mod-owned .bk2 files on disk.
#include "Runtime/ProcessEventDispatch.h"
#include "Runtime/Storefront.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "Utility/Logging.h"
#include "Utility/ModFolderLayout.h"
#include "Utility/NativeFunctionHook.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/FString.hpp"
#include "Unreal/UFunction.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include "Unreal/UObject.hpp"
#include <algorithm>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace PS::MovieSubloader {
namespace Detail {
using namespace RC;
using namespace RC::Unreal;

struct State {
    std::mutex Mutex;
    std::map<std::string, std::wstring> ByRelative; // folded relative path under movies/ -> absolute disk path
    std::map<std::string, std::wstring> ByFilename; // folded basename -> absolute disk path
    std::size_t IndexedMods = 0;
    UFunction* OpenUrlFn = nullptr;
    int32_t OpenUrlPreHookId = 0;
    ProcessEventDispatch::Route ProcessEventRoute;
};

inline State& Get() {
    static auto* instance = new State();
    return *instance;
}

inline bool IsLive(UObject* obj) noexcept {
    return obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed));
}

inline std::string FoldAscii(std::string_view input) {
    std::string out(input);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c);
    });
    return out;
}

inline std::string NormalizeMovieLookupKey(std::string_view raw) {
    // Trim surrounding whitespace.
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t' || raw.front() == '\r' || raw.front() == '\n'))
        raw.remove_prefix(1);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t' || raw.back() == '\r' || raw.back() == '\n'))
        raw.remove_suffix(1);
    if (raw.empty()) return {};

    std::string s = FoldAscii(raw);
    std::replace(s.begin(), s.end(), '\\', '/');

    if (s.starts_with("file:///")) s.erase(0, 8);
    else if (s.starts_with("file://")) s.erase(0, 7);

    // Already an absolute Windows drive path (e.g. d:/xboxgames/...): leave untouched.
    if (s.size() >= 2 && s[1] == ':') return {};

    bool stripped = true;
    while (stripped) {
        stripped = false;
        if (s.starts_with("./")) { s.erase(0, 2); stripped = true; }
        else if (s.starts_with("/")) { s.erase(0, 1); stripped = true; }
        else if (s.starts_with("content/movies/")) { s.erase(0, 15); stripped = true; }
        else if (s.starts_with("movies/")) { s.erase(0, 7); stripped = true; }
    }
    if (!s.ends_with(".bk2")) return {};
    return s;
}

inline std::optional<std::wstring> ResolveLocked(const State& st, std::string_view rawUtf8) {
    const auto key = NormalizeMovieLookupKey(rawUtf8);
    if (key.empty()) return std::nullopt;
    if (const auto it = st.ByRelative.find(key); it != st.ByRelative.end()) return it->second;
    const auto slash = key.rfind('/');
    const std::string base = (slash == std::string::npos) ? key : key.substr(slash + 1);
    if (const auto it = st.ByFilename.find(base); it != st.ByFilename.end()) return it->second;
    return std::nullopt;
}

inline bool RewritePlayerUrlProperty(UObject* player) {
    if (!IsLive(player)) return false;
    auto* prop = CastField<FStrProperty>(
        DragonWilds::PropertyHelper::GetPropertyByName(player->GetClassPrivate(), TEXT("URL")));
    if (!prop || prop->GetElementSize() != sizeof(FString)) return false;
    auto* addr = prop->ContainerPtrToValuePtr<void>(player);
    if (!addr) return false;
    const auto cur = prop->GetPropertyValue(addr);
    const auto& chars = cur.GetCharArray();
    if (chars.Num() <= 1 || !chars.GetData()) return false;
    const std::wstring curWide(chars.GetData(), static_cast<std::size_t>(chars.Num() - 1));
    const auto curUtf8 = RC::to_string(curWide);
    std::optional<std::wstring> resolved;
    {
        std::lock_guard lock(Get().Mutex);
        resolved = ResolveLocked(Get(), curUtf8);
    }
    if (!resolved || *resolved == curWide) return false;
    FString updated(resolved->c_str());
    prop->SetPropertyValue(addr, updated);
    return true;
}

inline void RewriteOpenUrlParams(UObject* player, UFunction* fn, void* parameters) {
    if (!IsLive(player) || !fn || !parameters) return;
    RewritePlayerUrlProperty(player);
    for (auto* field : TFieldRange<FProperty>(fn, EFieldIterationFlags::IncludeDeprecated)) {
        if (!field->HasAnyPropertyFlags(CPF_Parm) || field->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
        auto* strProp = CastField<FStrProperty>(field);
        if (!strProp || strProp->GetElementSize() != sizeof(FString)) continue;
        auto* addr = strProp->ContainerPtrToValuePtr<void>(parameters);
        if (!addr) continue;
        const auto cur = strProp->GetPropertyValue(addr);
        const auto& chars = cur.GetCharArray();
        if (chars.Num() <= 1 || !chars.GetData()) continue;
        const std::wstring curWide(chars.GetData(), static_cast<std::size_t>(chars.Num() - 1));
        std::optional<std::wstring> resolved;
        {
            std::lock_guard lock(Get().Mutex);
            resolved = ResolveLocked(Get(), RC::to_string(curWide));
        }
        if (!resolved || *resolved == curWide) continue;
        FString updated(resolved->c_str());
        strProp->SetPropertyValue(addr, updated);
        break;
    }
}
} // namespace Detail

inline void IndexModRoots(const std::vector<std::filesystem::path>& enabledModRoots) {
    namespace fs = std::filesystem;
    std::map<std::string, std::wstring> byRelative;
    std::map<std::string, std::wstring> byFilename;
    std::size_t modCount = 0;

    for (const auto& modRoot : enabledModRoots) {
        std::vector<fs::path> searchRoots;
        try {
            if (const auto stageRoot = PakRuneSchemaStage::StageDirForMod(modRoot, modRoot.filename().string())) {
                if (auto pakMovies = ModFolderLayout::ResolveLoaderDirectory(*stageRoot, ModFolderLayout::MoviesDirectory)) {
                    searchRoots.push_back(std::move(*pakMovies));
                }
            }
            if (auto looseMovies = ModFolderLayout::ResolveLoaderDirectory(modRoot, ModFolderLayout::MoviesDirectory)) {
                searchRoots.push_back(std::move(*looseMovies));
            }
        } catch (...) {
            continue;
        }
        if (searchRoots.empty()) continue;
        std::size_t foundInMod = 0;
        for (const auto& moviesDir : searchRoots) {
            std::error_code ec;
            for (fs::recursive_directory_iterator it(moviesDir, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end; it.increment(ec)) {
                std::error_code itemEc;
                if (!it->is_regular_file(itemEc) || itemEc || it->is_symlink(itemEc)) continue;
                const auto ext = Detail::FoldAscii(it->path().extension().string());
                if (ext != ".bk2") continue;
                const auto rel = fs::relative(it->path(), moviesDir, itemEc);
                if (itemEc || rel.empty()) continue;
                const auto abs = fs::weakly_canonical(it->path(), itemEc);
                const auto finalPath = (!itemEc && !abs.empty()) ? abs : it->path();
                const std::string relKey = Detail::FoldAscii(rel.generic_string());
                const std::string fileKey = Detail::FoldAscii(it->path().filename().string());
                byRelative[relKey] = finalPath.wstring();
                byFilename[fileKey] = finalPath.wstring();
                ++foundInMod;
            }
        }
        if (foundInMod > 0) ++modCount;
    }

    const std::size_t total = byRelative.size();
    {
        auto& st = Detail::Get();
        std::lock_guard lock(st.Mutex);
        st.ByRelative = std::move(byRelative);
        st.ByFilename = std::move(byFilename);
        st.IndexedMods = modCount;
    }
    if (total > 0) {
        Log<RC::LogLevel::Normal>(STR("[MOVIES] Indexed {} .bk2 movie(s) from {} mod(s) (/movies subloader ready).\n"),
            total, modCount);
    }
}

inline std::optional<std::wstring> ResolveUrl(std::string_view rawUtf8) {
    auto& st = Detail::Get();
    std::lock_guard lock(st.Mutex);
    return Detail::ResolveLocked(st, rawUtf8);
}

inline bool RewritePlayer(RC::Unreal::UObject* player) {
    if (Storefront::IsDedicatedServer()) return false;
    try { return Detail::RewritePlayerUrlProperty(player); }
    catch (...) { return false; }
}

inline std::size_t RewriteLoadedPlayers() {
    if (Storefront::IsDedicatedServer()) return 0;
    {
        auto& st = Detail::Get();
        std::lock_guard lock(st.Mutex);
        if (st.ByRelative.empty()) return 0;
    }
    auto* binkClass = DragonWilds::ActorHelper::ResolveClass(TEXT("/Script/BinkMediaPlayer.BinkMediaPlayer"));
    if (!binkClass) return 0;
    RC::Unreal::TArray<RC::Unreal::UObject*> players;
    UECustom::UObjectGlobals::GetObjectsOfClass(binkClass, players, true);
    std::size_t rebound = 0;
    for (auto* obj : players) {
        try {
            if (Detail::RewritePlayerUrlProperty(obj)) ++rebound;
        } catch (...) {}
    }
    if (rebound > 0) {
        Log<RC::LogLevel::Normal>(STR("[MOVIES] Rebound {} UBinkMediaPlayer asset(s) to mod /movies/*.bk2 files.\n"), rebound);
    }
    return rebound;
}

inline void InstallHooks() {
    if (Storefront::IsDedicatedServer()) return;
    auto& st = Detail::Get();
    {
        std::lock_guard lock(st.Mutex);
        if (st.ByRelative.empty()) return;
    }
    if (!st.OpenUrlPreHookId) {
        if (auto* fn = UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UFunction*>(
                nullptr, nullptr, TEXT("/Script/BinkMediaPlayer.BinkMediaPlayer:OpenUrl"), false)) {
            const auto id = RegisterNativePreHook(fn,
                [fn](RC::Unreal::UnrealScriptFunctionCallableContext& context, void*) {
                    try { Detail::RewriteOpenUrlParams(context.Context, fn, context.TheStack.Locals()); }
                    catch (...) {}
                });
            if (id) {
                st.OpenUrlFn = fn;
                st.OpenUrlPreHookId = id;
            }
        }
    }
    if (!st.ProcessEventRoute) {
        st.ProcessEventRoute = ProcessEventDispatch::Add(
            ProcessEventDispatch::Phase::Pre,
            {TEXT("OpenUrl"), TEXT("Play"), TEXT("InitializePlayer")},
            "MovieSubloader",
            [](RC::Unreal::Hook::TCallbackIterationData<void>&, RC::Unreal::UObject* source,
               RC::Unreal::UFunction* fn, void* parameters) {
                if (!Detail::IsLive(source) || !fn) return;
                static auto* binkClass = DragonWilds::ActorHelper::ResolveClass(TEXT("/Script/BinkMediaPlayer.BinkMediaPlayer"));
                if (!binkClass || !source->IsA(binkClass)) return;
                try {
                    if (fn->GetName() == TEXT("OpenUrl")) {
                        Detail::RewriteOpenUrlParams(source, fn, parameters);
                    } else {
                        Detail::RewritePlayerUrlProperty(source);
                    }
                } catch (...) {}
            });
    }
}

inline void Stop() noexcept {
    auto& st = Detail::Get();
    if (st.OpenUrlFn && st.OpenUrlPreHookId) {
        try { st.OpenUrlFn->UnregisterHook(st.OpenUrlPreHookId); } catch (...) {}
        st.OpenUrlFn = nullptr;
        st.OpenUrlPreHookId = 0;
    }
    ProcessEventDispatch::Remove(st.ProcessEventRoute);
}
} // namespace PS::MovieSubloader
