#pragma once
#include "Runtime/HostServices.h"
#include "Utility/Logging.h"
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

#if defined(RUNESCHEMA_CORE_RUST)
#include "runeschema_core.h"
#endif

namespace PS::PakRuneSchemaStage {

// Extracts cooked `RuneSchema/<subloader>/*` files from a mod's `.pak` archives into
// `<CacheDir>/pak-runeschema/<modName>/` once per session (stamp-cached on disk by pak
// size + mtime). Returns the staged directory if any pak-bundled RuneSchema files exist.
inline std::optional<std::filesystem::path> StageDirForMod(
    const std::filesystem::path& modPath,
    const std::string& modName)
{
#if defined(RUNESCHEMA_CORE_RUST)
    const auto keyU8 = modPath.u8string();
    const std::string key = std::string(reinterpret_cast<const char*>(keyU8.data()), keyU8.size()) + "|" + modName;
    static std::mutex mutex;
    static std::unordered_map<std::string, std::optional<std::filesystem::path>> cache;
    {
        std::lock_guard lock(mutex);
        if (const auto it = cache.find(key); it != cache.end()) {
            return it->second;
        }
    }

    std::optional<std::filesystem::path> result;
    const auto cacheDir = PS::HostServices::CacheDirectory();
    if (!cacheDir.empty()) {
        const auto cacheU8 = cacheDir.u8string();
        const std::string modStr(reinterpret_cast<const char*>(keyU8.data()), keyU8.size());
        const std::string cacheStr(reinterpret_cast<const char*>(cacheU8.data()), cacheU8.size());
        char* stageOut = nullptr;
        char* errOut = nullptr;
        const int32_t status = rs_core_pak_sync_runeschema(
            modStr.c_str(),
            cacheStr.c_str(),
            modName.c_str(),
            &stageOut,
            &errOut);
        if (status > 0 && stageOut) {
            result = std::filesystem::u8path(stageOut);
            PS::Log<RC::LogLevel::Verbose>(
                STR("[PakRuneSchema][MOD:{}] Staged cooked RuneSchema folders from .pak.\n"),
                PS::ToWideSafe(modName));
        } else if (status < 0 && errOut) {
            PS::Log<RC::LogLevel::Warning>(
                STR("[PakRuneSchema][MOD:{}] Could not stage cooked RuneSchema folders: {}.\n"),
                PS::ToWideSafe(modName), PS::ToWideSafe(errOut));
        }
        if (stageOut) rs_core_free_string(stageOut);
        if (errOut) rs_core_free_string(errOut);
    }

    std::lock_guard lock(mutex);
    cache[key] = result;
    return result;
#else
    (void)modPath;
    (void)modName;
    return std::nullopt;
#endif
}

} // namespace PS::PakRuneSchemaStage
