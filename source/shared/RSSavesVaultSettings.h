#pragma once
// Shared Recovery Vault preferences stored beside RSSaves data (%LOCALAPPDATA%\J4SSaves\vault-settings.json).
// Pure Win32 + STL + nlohmann::json so RuneSchema core and RuneSchema.RecoveryVault share one contract.

#include "RSSavesRoot.h"
#include <Windows.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace PS::RSSavesVaultSettings {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline fs::path RSSavesRoot() {
    return PS::RSSavesRoot::Root(true);
}

inline fs::path J4SSavesRoot() {
    return RSSavesRoot();
}

inline fs::path SettingsPath(const fs::path& root = {}) {
    const fs::path base = root.empty() ? J4SSavesRoot() : root;
    return base.empty() ? fs::path{} : base / L"vault-settings.json";
}

inline bool HoldItemsInVault(const fs::path& root = {}) noexcept {
    try {
        const auto path = SettingsPath(root);
        if (path.empty() || !fs::is_regular_file(path)) return false;
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        const auto doc = Json::parse(in, nullptr, false);
        return doc.is_object() && doc.value("format", 0) == 1 && doc.value("holdItemsInVault", false);
    } catch (...) {
        return false;
    }
}

inline void SetHoldItemsInVault(bool enabled, const fs::path& root = {}) {
    static std::atomic<std::uint64_t> seq{0};
    const auto path = SettingsPath(root);
    if (path.empty()) throw std::runtime_error("J4SSaves directory is unavailable");
    fs::create_directories(path.parent_path());
    const Json doc = {{"format", 1}, {"holdItemsInVault", enabled}};
    const auto bytes = doc.dump(2);
    const fs::path temp = fs::path(path.wstring() + L".incoming-" + std::to_wstring(GetCurrentProcessId())
        + L"-" + std::to_wstring(++seq));
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Could not write vault settings");
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            std::error_code ec;
            fs::remove(temp, ec);
            throw std::runtime_error("Vault settings write failed");
        }
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw std::runtime_error("Vault settings publish failed");
    }
}

inline std::string NormalizeVaultGuid(std::string_view raw) {
    std::string out;
    out.reserve(32);
    for (unsigned char c : raw) {
        if (c == '-') continue;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) out.push_back(static_cast<char>(c));
        else if (c >= 'A' && c <= 'F') out.push_back(static_cast<char>(c + ('a' - 'A')));
        else return {};
    }
    return out.size() == 32 ? out : std::string{};
}

inline fs::path GamePassQueueDir(const fs::path& root = {}) {
    const fs::path base = root.empty() ? J4SSavesRoot() : root;
    return base.empty() ? fs::path{} : base / L"vault-gamepass-queue";
}

inline fs::path GamePassQueuePath(std::string_view rawGuid, const fs::path& root = {}) {
    const auto guid = NormalizeVaultGuid(rawGuid);
    const auto dir = GamePassQueueDir(root);
    if (guid.empty() || dir.empty()) return {};
    std::wstring wguid(guid.begin(), guid.end());
    return dir / (wguid + L".json");
}

inline bool HasQueuedGamePassTransfers(const fs::path& root = {}) noexcept {
    try {
        const auto dir = GamePassQueueDir(root);
        std::error_code ec;
        if (dir.empty() || !fs::is_directory(dir, ec)) return false;
        for (const auto& entry : fs::directory_iterator(dir, ec))
            if (entry.is_regular_file() && entry.path().extension() == L".json") return true;
    } catch (...) {}
    return false;
}

// Consumes a queued one-shot Recovery Vault transfer for a Game Pass character on native load.
// Merges only Inventory / PersonalInventory / Loadout onto liveOriginalJson so the live
// character's save_generation, Skills, Progress, Journal, Quests, and J4SSaves envelope stay intact.
inline bool ApplyQueuedGamePassCharacter(const fs::path& root, std::string_view rawGuid,
    std::string_view liveOriginalJson, const std::function<void(const std::string&)>& apply) {
    const auto guid = NormalizeVaultGuid(rawGuid);
    const auto pending = GamePassQueuePath(guid, root);
    std::error_code ec;
    if (pending.empty() || !fs::is_regular_file(pending, ec)) return false;

    std::ifstream in(pending, std::ios::binary);
    if (!in) throw std::runtime_error("Could not read queued Game Pass vault transfer");
    const std::string queuedText((std::istreambuf_iterator<char>(in)), {});
    in.close();

    auto liveDoc = Json::parse(liveOriginalJson.begin(), liveOriginalJson.end());
    const auto queuedDoc = Json::parse(queuedText);
    if (!liveDoc.is_object() || !liveDoc.contains("GameProgress") || !liveDoc["GameProgress"].is_object()
        || !queuedDoc.is_object() || !queuedDoc.contains("GameProgress") || !queuedDoc["GameProgress"].is_object())
        throw std::runtime_error("Queued Game Pass vault transfer is not a valid character document");

    const std::string liveGuid = liveDoc.contains("meta_data") && liveDoc["meta_data"].is_object()
        ? NormalizeVaultGuid(liveDoc["meta_data"].value("char_guid", std::string{})) : std::string{};
    const std::string queuedGuid = queuedDoc.contains("meta_data") && queuedDoc["meta_data"].is_object()
        ? NormalizeVaultGuid(queuedDoc["meta_data"].value("char_guid", std::string{})) : std::string{};
    if (liveGuid != guid || (!queuedGuid.empty() && queuedGuid != guid))
        throw std::runtime_error("Queued Game Pass vault transfer GUID mismatch");

    // Back up live original before modifying
    const fs::path base = root.empty() ? J4SSavesRoot() : root;
    if (!base.empty()) {
        try {
            const auto backupDir = base / L"vault-backups";
            fs::create_directories(backupDir);
            SYSTEMTIME st{};
            GetSystemTime(&st);
            char stamp[32]{};
            std::snprintf(stamp, sizeof(stamp), "%04u%02u%02u-%02u%02u%02u",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            const std::string bname = "gamepass-before-apply-" + guid + "-" + stamp + ".json";
            std::wstring wbname(bname.begin(), bname.end());
            std::ofstream bout(backupDir / wbname, std::ios::binary | std::ios::trunc);
            if (bout) bout.write(liveOriginalJson.data(), static_cast<std::streamsize>(liveOriginalJson.size()));
        } catch (...) {}
    }

    // Merge transferred Inventory / PersonalInventory / Loadout onto live document
    auto& liveGame = liveDoc["GameProgress"];
    const auto& queuedGame = queuedDoc["GameProgress"];
    for (const auto* sec : {"Inventory", "PersonalInventory", "Loadout"}) {
        if (queuedGame.contains(sec) && queuedGame[sec].is_object())
            liveGame[sec] = queuedGame[sec];
    }
    const std::string merged = liveDoc.dump();

    const fs::path processing = fs::path(pending.wstring() + L".processing");
    if (!MoveFileExW(pending.c_str(), processing.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not claim queued Game Pass vault transfer");
    apply(merged);
    const fs::path loaded = fs::path(pending.wstring() + L".loaded");
    MoveFileExW(processing.c_str(), loaded.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    return true;
}

} // namespace PS::RSSavesVaultSettings
