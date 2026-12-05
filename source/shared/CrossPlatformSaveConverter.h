#pragma once
// Built-in bidirectional Game Pass <-> Steam/Epic Save Converter & Vault Sync Game Pass bridge.
// Supports both Characters (JSON) and Worlds (SPUD .sav <-> Xbox WGS .xav) with automatic backups
// and unlock-annotation preservation so converted characters never re-trigger unlock banners.
// Pure Win32 + STL + nlohmann::json (zero SQLite or Unreal dependency).

#include "GamePassXavCodec.h"
#include "RSSavesVaultSettings.h"
#include "RSSavesWorldSettings.h"
#include "RSSavesWorldStore.h"
#include "SaveUnlockAnnotations.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::CrossPlatformSaveConverter {
namespace fs = std::filesystem;
using Json = nlohmann::json;

enum class Platform {
    SteamEpic,
    GamePass
};

struct CharacterEntry {
    Platform SourcePlatform = Platform::SteamEpic;
    std::string Id;
    std::string CharacterName;
    std::string CharacterGuid;  // normalized 32-char lowercase hex
    std::int64_t SaveCount = 0;
    int ItemCount = 0;
    fs::path SourceFile;
    std::string StorageNote;
    bool QueuedPending = false;
};

struct WorldEntry {
    Platform SourcePlatform = Platform::SteamEpic;
    std::string Id;
    std::string Slot;
    std::string WorldName;
    std::string WorldGuid;
    std::uint32_t SurvivalDifficulty = 0;
    std::uint32_t HardcoreState = 1;
    std::size_t BuildingCount = 0;
    std::string LastSaveTimestamp;
    fs::path SourceFile;
    bool FromCompressedWgsXav = false;
    bool ImportQueued = false;
    std::string StorageNote;
};

struct ConvertResult {
    bool Ok = false;
    bool NeedsConfirm = false;
    bool QueuedForGamePass = false;
    fs::path OutputFile;
    std::string ExistingName;
    std::string Message;
};

namespace detail {

inline std::string SafeCharacterFileName(std::string_view rawName) {
    std::string safe;
    for (unsigned char c : rawName) {
        if (c >= 0x20 && c != '/' && c != '\\' && c != ':' && c != '*'
            && c != '?' && c != '"' && c != '<' && c != '>' && c != '|') {
            safe.push_back(static_cast<char>(c));
        }
    }
    while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.')) safe.pop_back();
    if (safe.empty()) safe = "Character";
    if (safe.size() > 64) safe.resize(64);
    return safe;
}

inline int CountSavedItems(const Json& doc) {
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()) return 0;
    int total = 0;
    const auto& gp = doc["GameProgress"];
    for (const char* sec : {"Inventory", "PersonalInventory", "Loadout"}) {
        if (!gp.contains(sec) || !gp[sec].is_object()) continue;
        for (const auto& [slot, rec] : gp[sec].items()) {
            if (slot == "MaxSlotIndex" || !rec.is_object()) continue;
            if (std::string_view(sec) == "Loadout" && rec.contains("PlayerInventoryItemIndex") && !rec.contains("ItemData"))
                continue;
            if (rec.contains("ItemData") && rec["ItemData"].is_string() && !rec["ItemData"].get<std::string>().empty())
                ++total;
        }
    }
    return total;
}

inline bool ParseCharacterSummary(std::string_view rawJson, std::string& outGuid, std::string& outName,
    std::int64_t& outSaveCount, int& outItems) {
    const auto doc = Json::parse(rawJson.begin(), rawJson.end(), nullptr, false);
    if (!doc.is_object() || !doc.contains("Version") || !doc["Version"].is_number_integer()
        || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()
        || !doc.contains("meta_data") || !doc["meta_data"].is_object())
        return false;
    outGuid = RSSavesVaultSettings::NormalizeVaultGuid(doc["meta_data"].value("char_guid", std::string{}));
    if (outGuid.empty()) return false;
    outName = doc["meta_data"].value("char_name", std::string{});
    outSaveCount = doc.value("SaveCount", std::int64_t{0});
    outItems = CountSavedItems(doc);
    return true;
}

inline void BackupJson(const fs::path& rsSavesRoot, std::string_view prefix, std::string_view rawBytes) {
    if (rsSavesRoot.empty() || rawBytes.empty()) return;
    const fs::path dir = rsSavesRoot / L"vault-backups";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string fname = RSSavesWorldStore::SanitizeSlot(prefix) + "-" + RSSavesWorldStore::UtcStampCompact() + ".json";
    RSSavesWorldStore::WriteAtomicVerified(dir / RSSavesWorldStore::Utf8ToWide(fname), rawBytes);
}

inline fs::path DefaultSteamCharactersDir(const fs::path& rsSavesRoot) {
    return PS::RSSavesRoot::LocalSaveCharactersDir(rsSavesRoot);
}

inline fs::path DefaultSteamWorldsDir(const fs::path& rsSavesRoot) {
    const auto charsDir = PS::RSSavesRoot::LocalSaveCharactersDir(rsSavesRoot);
    return charsDir.empty() ? fs::path{} : (charsDir.parent_path() / L"SaveGames");
}

} // namespace detail

inline std::vector<CharacterEntry> DiscoverCharacters(
    const fs::path& rsSavesRoot = PS::RSSavesVaultSettings::RSSavesRoot(),
    const fs::path& wgsRoot = GamePassXavCodec::DefaultXboxWgsRoot(),
    const fs::path& steamCharsDirOverride = {}) {
    std::vector<CharacterEntry> out;
    std::error_code ec;

    // 1. Steam / Epic local character JSONs
    const fs::path steamDir = steamCharsDirOverride.empty()
        ? detail::DefaultSteamCharactersDir(rsSavesRoot) : steamCharsDirOverride;
    if (!steamDir.empty() && fs::is_directory(steamDir, ec)) {
        std::size_t count = 0;
        for (const auto& f : fs::directory_iterator(steamDir, ec)) {
            if (++count > 256) break;
            if (!f.is_regular_file(ec) || f.path().extension() != L".json") continue;
            if (f.file_size(ec) > 16 * 1024 * 1024) continue;
            try {
                const auto raw = RSSavesWorldStore::ReadBinary(f.path(), 16 * 1024 * 1024);
                std::string guid, name;
                std::int64_t saveCount = 0;
                int items = 0;
                if (!detail::ParseCharacterSummary(raw, guid, name, saveCount, items)) continue;
                if (name.empty()) name = RSSavesWorldStore::WideToUtf8(f.path().stem().wstring());
                CharacterEntry entry;
                entry.SourcePlatform = Platform::SteamEpic;
                entry.Id = "steam:" + RSSavesWorldStore::WideToUtf8(f.path().filename().wstring());
                entry.CharacterName = std::move(name);
                entry.CharacterGuid = std::move(guid);
                entry.SaveCount = saveCount;
                entry.ItemCount = items;
                entry.SourceFile = f.path();
                entry.StorageNote = "Steam / Epic (" + RSSavesWorldStore::WideToUtf8(f.path().filename().wstring()) + ")";
                out.push_back(std::move(entry));
            } catch (...) {}
        }
    }

    // 2. Xbox / Game Pass character JSONs (from WGS containers + queued pending transfers + portable copies)
    std::map<std::string, CharacterEntry> gpByGuid;
    const auto considerGpJson = [&](const fs::path& path, const std::string& note, bool sharedRead, bool isQueued) {
        try {
            const std::string raw = sharedRead
                ? GamePassXavCodec::ReadWgsBlobShared(path, 16 * 1024 * 1024)
                : RSSavesWorldStore::ReadBinary(path, 16 * 1024 * 1024);
            std::string guid, name;
            std::int64_t saveCount = 0;
            int items = 0;
            if (!detail::ParseCharacterSummary(raw, guid, name, saveCount, items)) return;
            if (name.empty()) name = guid.substr(0, 8);
            const auto qPath = RSSavesVaultSettings::GamePassQueuePath(guid, rsSavesRoot);
            const bool hasQueue = isQueued || (!qPath.empty() && fs::is_regular_file(qPath, ec));

            auto it = gpByGuid.find(guid);
            if (it == gpByGuid.end() || isQueued || (!it->second.QueuedPending && saveCount >= it->second.SaveCount)) {
                CharacterEntry entry;
                entry.SourcePlatform = Platform::GamePass;
                entry.Id = "gamepass:" + guid;
                entry.CharacterName = std::move(name);
                entry.CharacterGuid = guid;
                entry.SaveCount = saveCount;
                entry.ItemCount = items;
                entry.SourceFile = path;
                entry.StorageNote = note;
                entry.QueuedPending = hasQueue;
                gpByGuid[guid] = std::move(entry);
            }
        } catch (...) {}
    };

    for (const auto& c : GamePassXavCodec::ListWgsContainers(wgsRoot)) {
        if (!c.IsCharacterJson) continue;
        considerGpJson(c.BlobPath, "Xbox / Game Pass (" + c.DecodedSlot + ")", true, false);
    }
    // Fallback raw WGS directory walk if containers.index omitted a newly staged blob
    if (!wgsRoot.empty() && fs::is_directory(wgsRoot, ec)) {
        std::size_t scanned = 0;
        for (fs::recursive_directory_iterator it(wgsRoot, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end && ++scanned <= 4096; it.increment(ec)) {
            if (it.depth() > 2) { it.disable_recursion_pending(); continue; }
            if (it.depth() != 2 || !it->is_regular_file(ec) || it->path().has_extension()) continue;
            const auto fn = it->path().filename().wstring();
            if (fn.starts_with(L"container.")) continue;
            const auto sz = it->file_size(ec);
            if (ec || sz < 128 || sz > 8 * 1024 * 1024) { ec.clear(); continue; }
            considerGpJson(it->path(), "Xbox / Game Pass (WGS container)", true, false);
        }
    }
    // Check queued Game Pass updates so queued conversions show their latest state
    const auto qDir = RSSavesVaultSettings::GamePassQueueDir(rsSavesRoot);
    if (!qDir.empty() && fs::is_directory(qDir, ec)) {
        for (const auto& f : fs::directory_iterator(qDir, ec)) {
            if (f.is_regular_file(ec) && f.path().extension() == L".json")
                considerGpJson(f.path(), "Xbox / Game Pass (Update queued for next launch)", false, true);
        }
    }

    for (auto& [guid, entry] : gpByGuid) out.push_back(std::move(entry));

    std::sort(out.begin(), out.end(), [](const CharacterEntry& a, const CharacterEntry& b) {
        if (a.SourcePlatform != b.SourcePlatform) return a.SourcePlatform < b.SourcePlatform;
        if (a.CharacterName != b.CharacterName) return a.CharacterName < b.CharacterName;
        return a.CharacterGuid < b.CharacterGuid;
    });
    return out;
}

inline std::vector<WorldEntry> DiscoverWorlds(
    const fs::path& rsSavesRoot = PS::RSSavesVaultSettings::RSSavesRoot(),
    const fs::path& wgsRoot = GamePassXavCodec::DefaultXboxWgsRoot(),
    const fs::path& steamWorldsDirOverride = {}) {
    std::vector<WorldEntry> out;
    std::error_code ec;

    // 1. Steam / Epic SaveGames/*.sav
    const fs::path steamDir = steamWorldsDirOverride.empty()
        ? detail::DefaultSteamWorldsDir(rsSavesRoot) : steamWorldsDirOverride;
    if (!steamDir.empty() && fs::is_directory(steamDir, ec)) {
        std::size_t count = 0;
        for (const auto& f : fs::directory_iterator(steamDir, ec)) {
            if (++count > 256) break;
            if (!f.is_regular_file(ec) || f.path().extension() != L".sav") continue;
            const auto slot = RSSavesWorldStore::WideToUtf8(f.path().stem().wstring());
            if (!RSSavesWorldStore::ValidSlot(slot) || slot.starts_with("JBBM_")) continue;
            try {
                const auto bytes = RSSavesWorldStore::ReadBinary(f.path());
                RSSavesWorldStore::WorldSummary sum;
                RSSavesWorldStore::InspectSpudStatsFromBytes(bytes, sum);
                if (!sum.StatsLoaded) continue;
                WorldEntry we;
                we.SourcePlatform = Platform::SteamEpic;
                we.Id = "steam:" + slot;
                we.Slot = slot;
                we.WorldName = sum.WorldName.empty() ? slot : sum.WorldName;
                we.WorldGuid = sum.WorldGuid;
                we.SurvivalDifficulty = sum.SurvivalDifficulty;
                we.HardcoreState = sum.HardcoreState;
                we.BuildingCount = sum.BuildingCount;
                we.LastSaveTimestamp = sum.LastSaveTimestamp;
                we.SourceFile = f.path();
                we.StorageNote = "Steam / Epic (" + slot + ".sav)";
                out.push_back(std::move(we));
            } catch (...) {}
        }
    }

    // 2. Game Pass Worlds (both RSSaves/worlds/*.sav mirrors and raw SystemAppData\wgs <slot>Qxav containers)
    std::map<std::string, WorldEntry> gpWorlds;
    const fs::path mirrorRoot = rsSavesRoot.empty() ? fs::path{} : (rsSavesRoot / L"worlds");
    if (!mirrorRoot.empty() && fs::is_directory(mirrorRoot, ec)) {
        for (const auto& sum : RSSavesWorldStore::ListWorlds(mirrorRoot)) {
            if (!sum.StatsLoaded) continue;
            WorldEntry we;
            we.SourcePlatform = Platform::GamePass;
            we.Id = "gamepass:" + sum.Slot;
            we.Slot = sum.Slot;
            we.WorldName = sum.WorldName.empty() ? sum.Slot : sum.WorldName;
            we.WorldGuid = sum.WorldGuid;
            we.SurvivalDifficulty = sum.SurvivalDifficulty;
            we.HardcoreState = sum.HardcoreState;
            we.BuildingCount = sum.BuildingCount;
            we.LastSaveTimestamp = sum.LastSaveTimestamp;
            we.SourceFile = sum.MirrorFile;
            we.FromCompressedWgsXav = false;
            we.ImportQueued = sum.ImportQueued;
            we.StorageNote = "Game Pass / RSSaves Mirror (" + sum.Slot + ".sav)";
            gpWorlds[sum.Slot] = std::move(we);
        }
    }

    for (const auto& c : GamePassXavCodec::ListWgsContainers(wgsRoot)) {
        if (!c.IsWorldXav || !RSSavesWorldStore::ValidSlot(c.DecodedSlot)) continue;
        try {
            const auto rawBlob = GamePassXavCodec::ReadWgsBlobShared(c.BlobPath);
            std::string spud;
            if (rawBlob.size() >= 8 && std::memcmp(rawBlob.data(), "SAVE", 4) == 0) {
                spud = rawBlob;
            } else if (GamePassXavCodec::IsXavWorldBlob(rawBlob.data(), rawBlob.size())) {
                spud = GamePassXavCodec::DecompressXavToSpud(rawBlob);
            } else {
                continue;
            }
            RSSavesWorldStore::WorldSummary sum;
            RSSavesWorldStore::InspectSpudStatsFromBytes(spud, sum);
            if (!sum.StatsLoaded) continue;

            const bool importQueued = !mirrorRoot.empty()
                && fs::is_regular_file(RSSavesWorldStore::ImportPath(mirrorRoot, c.DecodedSlot), ec);

            auto existing = gpWorlds.find(c.DecodedSlot);
            // Prefer WGS container if no mirror exists or if WGS timestamp is newer and no queued import is waiting
            if (existing == gpWorlds.end()
                || (!existing->second.ImportQueued && sum.LastSaveTimestamp > existing->second.LastSaveTimestamp)) {
                WorldEntry we;
                we.SourcePlatform = Platform::GamePass;
                we.Id = "gamepass:" + c.DecodedSlot;
                we.Slot = c.DecodedSlot;
                we.WorldName = sum.WorldName.empty() ? c.DecodedSlot : sum.WorldName;
                we.WorldGuid = sum.WorldGuid;
                we.SurvivalDifficulty = sum.SurvivalDifficulty;
                we.HardcoreState = sum.HardcoreState;
                we.BuildingCount = sum.BuildingCount;
                we.LastSaveTimestamp = sum.LastSaveTimestamp;
                we.SourceFile = c.BlobPath;
                we.FromCompressedWgsXav = GamePassXavCodec::IsXavWorldBlob(rawBlob.data(), rawBlob.size());
                we.ImportQueued = importQueued;
                we.StorageNote = "Xbox / Game Pass WGS (" + c.DecodedSlot + ".xav)";
                gpWorlds[c.DecodedSlot] = std::move(we);
            }
        } catch (...) {}
    }

    for (auto& [slot, we] : gpWorlds) out.push_back(std::move(we));

    std::sort(out.begin(), out.end(), [](const WorldEntry& a, const WorldEntry& b) {
        if (a.SourcePlatform != b.SourcePlatform) return a.SourcePlatform < b.SourcePlatform;
        if (a.WorldName != b.WorldName) return a.WorldName < b.WorldName;
        return a.Slot < b.Slot;
    });
    return out;
}

inline std::string ReadCharacterJson(const CharacterEntry& entry) {
    if (entry.SourcePlatform == Platform::GamePass && !entry.SourceFile.has_extension())
        return GamePassXavCodec::ReadWgsBlobShared(entry.SourceFile, 16 * 1024 * 1024);
    return RSSavesWorldStore::ReadBinary(entry.SourceFile, 16 * 1024 * 1024);
}

inline std::string ReadWorldSpudBytes(const WorldEntry& entry) {
    const std::string raw = entry.FromCompressedWgsXav
        ? GamePassXavCodec::ReadWgsBlobShared(entry.SourceFile)
        : RSSavesWorldStore::ReadBinary(entry.SourceFile);
    if (GamePassXavCodec::IsXavWorldBlob(raw.data(), raw.size()))
        return GamePassXavCodec::DecompressXavToSpud(raw);
    RSSavesWorldStore::ValidateSpudArchive(raw);
    return raw;
}

// Converts any Character JSON (typically Game Pass -> Steam/Epic) into Saved/SaveCharacters/<CharName>.json.
inline ConvertResult ConvertCharacterToSteam(
    std::string_view rawCharacterJson,
    bool replaceExisting,
    const std::function<bool()>& gameStopped,
    const fs::path& rsSavesRoot = PS::RSSavesVaultSettings::RSSavesRoot(),
    const fs::path& steamCharsDirOverride = {}) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before converting character saves.");

    auto doc = Json::parse(rawCharacterJson.begin(), rawCharacterJson.end());
    if (!doc.is_object() || !doc.contains("Version") || !doc["Version"].is_number_integer()
        || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()
        || !doc.contains("meta_data") || !doc["meta_data"].is_object())
        throw std::runtime_error("Source file is not a valid Dragonwilds character save.");

    doc.erase("__rs_full_character_replace");
    doc.erase("J4SSavesTransferTicket");

    const std::string guid = RSSavesVaultSettings::NormalizeVaultGuid(doc["meta_data"].value("char_guid", std::string{}));
    if (guid.empty()) throw std::runtime_error("Source character save has no valid char_guid.");
    const std::string charName = doc["meta_data"].value("char_name", std::string("Character"));

    SaveUnlockAnnotations::EnsureInventoryItemsAnnotated(doc, false);
    const std::string normalizedJson = doc.dump(1, '\t');

    const fs::path steamDir = steamCharsDirOverride.empty()
        ? detail::DefaultSteamCharactersDir(rsSavesRoot) : steamCharsDirOverride;
    if (steamDir.empty()) throw std::runtime_error("Could not locate %LOCALAPPDATA%\\RSDragonwilds\\Saved\\SaveCharacters.");
    std::error_code ec;
    fs::create_directories(steamDir, ec);

    fs::path existing;
    for (const auto& f : fs::directory_iterator(steamDir, ec)) {
        if (!f.is_regular_file(ec) || f.path().extension() != L".json") continue;
        try {
            const auto existingRaw = RSSavesWorldStore::ReadBinary(f.path(), 16 * 1024 * 1024);
            std::string eGuid, eName;
            std::int64_t eCount = 0;
            int eItems = 0;
            if (detail::ParseCharacterSummary(existingRaw, eGuid, eName, eCount, eItems) && eGuid == guid) {
                existing = f.path();
                break;
            }
        } catch (...) {}
    }

    if (!existing.empty()) {
        const std::string fname = RSSavesWorldStore::WideToUtf8(existing.filename().wstring());
        if (!replaceExisting) {
            ConvertResult prompt;
            prompt.Ok = false;
            prompt.NeedsConfirm = true;
            prompt.ExistingName = fname;
            prompt.Message = "Steam/Epic already has '" + charName + "' (" + fname + "). Click Confirm Replace to back up and update it.";
            return prompt;
        }
        detail::BackupJson(rsSavesRoot, "steam-before-convert-" + charName, RSSavesWorldStore::ReadBinary(existing, 16 * 1024 * 1024));
    }

    fs::path output = existing;
    if (output.empty()) {
        const std::string base = detail::SafeCharacterFileName(charName);
        output = steamDir / RSSavesWorldStore::Utf8ToWide(base + ".json");
        for (int i = 2; fs::exists(output, ec) && i < 100; ++i)
            output = steamDir / RSSavesWorldStore::Utf8ToWide(base + " " + std::to_string(i) + ".json");
    }

    RSSavesWorldStore::WriteAtomicVerified(output, normalizedJson);
    ConvertResult res;
    res.Ok = true;
    res.OutputFile = output;
    res.Message = "Converted '" + charName + "' to Steam/Epic as "
        + RSSavesWorldStore::WideToUtf8(output.filename().wstring())
        + (existing.empty() ? "." : " (previous Steam save backed up).");
    return res;
}

// Converts any Character JSON (typically Steam/Epic -> Game Pass):
// - If the character GUID already exists on Game Pass, queues a full character update at
//   vault-gamepass-queue/<guid>.json (applied seamlessly on next Game Pass character load!).
// - If the character GUID is new to Game Pass, queues import-character.json so RSSaves creates
//   a new Xbox character slot when opening character selection!
inline ConvertResult ConvertCharacterToGamePass(
    std::string_view rawCharacterJson,
    bool replaceExisting,
    const std::function<bool()>& gameStopped,
    const fs::path& rsSavesRoot = PS::RSSavesVaultSettings::RSSavesRoot(),
    const fs::path& wgsRoot = GamePassXavCodec::DefaultXboxWgsRoot()) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before converting character saves.");
    if (rsSavesRoot.empty())
        throw std::runtime_error("RSSaves directory is unavailable.");

    auto doc = Json::parse(rawCharacterJson.begin(), rawCharacterJson.end());
    if (!doc.is_object() || !doc.contains("Version") || !doc["Version"].is_number_integer()
        || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()
        || !doc.contains("meta_data") || !doc["meta_data"].is_object())
        throw std::runtime_error("Source file is not a valid Dragonwilds character save.");

    doc.erase("J4SSavesTransferTicket");
    const std::string guid = RSSavesVaultSettings::NormalizeVaultGuid(doc["meta_data"].value("char_guid", std::string{}));
    if (guid.empty()) throw std::runtime_error("Source character save has no valid char_guid.");
    const std::string charName = doc["meta_data"].value("char_name", std::string("Character"));

    SaveUnlockAnnotations::EnsureInventoryItemsAnnotated(doc, false);
    std::error_code ec;
    fs::create_directories(rsSavesRoot, ec);

    // Check whether this character GUID already exists on Game Pass
    bool existsOnGamePass = false;
    std::string existingGpRaw;
    for (const auto& entry : DiscoverCharacters(rsSavesRoot, wgsRoot, fs::path{"__skip_steam__"})) {
        if (entry.SourcePlatform == Platform::GamePass && entry.CharacterGuid == guid) {
            existsOnGamePass = true;
            try { existingGpRaw = ReadCharacterJson(entry); } catch (...) {}
            break;
        }
    }

    if (existsOnGamePass) {
        if (!replaceExisting) {
            ConvertResult prompt;
            prompt.Ok = false;
            prompt.NeedsConfirm = true;
            prompt.ExistingName = charName;
            prompt.Message = "Game Pass already has '" + charName + "'. Click Confirm Replace to queue a full update for that Xbox character slot (backed up first).";
            return prompt;
        }
        if (!existingGpRaw.empty())
            detail::BackupJson(rsSavesRoot, "gamepass-before-convert-" + charName, existingGpRaw);
        doc["__rs_full_character_replace"] = true;
        const auto qPath = RSSavesVaultSettings::GamePassQueuePath(guid, rsSavesRoot);
        RSSavesWorldStore::WriteAtomicVerified(qPath, doc.dump());

        ConvertResult res;
        res.Ok = true;
        res.QueuedForGamePass = true;
        res.OutputFile = qPath;
        res.Message = "Queued full character update for '" + charName + "' on Game Pass. Launch Game Pass and load '" + charName + "' to apply and save it to Xbox Cloud.";
        return res;
    }

    // Brand-new character for Game Pass -> queue import-character.json for RSSaves slot importer
    const fs::path importReq = rsSavesRoot / L"import-character.json";
    if (fs::is_regular_file(importReq, ec) && !replaceExisting) {
        ConvertResult prompt;
        prompt.Ok = false;
        prompt.NeedsConfirm = true;
        prompt.ExistingName = "import-character.json";
        prompt.Message = "Another new-character Game Pass import is currently waiting in import-character.json. Click Confirm Replace to replace that queued import.";
        return prompt;
    }
    if (fs::is_regular_file(importReq, ec)) {
        try { detail::BackupJson(rsSavesRoot, "replaced-import-character", RSSavesWorldStore::ReadBinary(importReq, 16 * 1024 * 1024)); }
        catch (...) {}
    }
    doc.erase("__rs_full_character_replace");
    RSSavesWorldStore::WriteAtomicVerified(importReq, doc.dump());

    ConvertResult res;
    res.Ok = true;
    res.QueuedForGamePass = true;
    res.OutputFile = importReq;
    res.Message = "Queued new Game Pass character '" + charName + "'. Launch Game Pass with RuneSchema and open Character Selection so RSSaves creates the new Xbox slot.";
    return res;
}

// Converts a Game Pass world (from .xav WGS container or RSSaves mirror) to Steam/Epic Saved/SaveGames/<TargetSlot>.sav.
inline ConvertResult ConvertWorldToSteam(
    const WorldEntry& gpWorld,
    std::string_view targetSlotOverride,
    bool assignFreshGuidIfNewSlot,
    bool replaceExisting,
    const std::function<bool()>& gameStopped,
    const fs::path& rsSavesRoot = PS::RSSavesVaultSettings::RSSavesRoot(),
    const fs::path& steamWorldsDirOverride = {}) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before converting world saves.");

    std::string spud = ReadWorldSpudBytes(gpWorld);
    const std::string targetSlot = RSSavesWorldStore::RequireSlot(
        targetSlotOverride.empty() ? std::string_view(gpWorld.Slot) : targetSlotOverride);

    if (targetSlot != gpWorld.Slot || assignFreshGuidIfNewSlot) {
        auto cfg = RSSavesWorldSettings::ReadWorldSettingsFromBytes(spud);
        cfg.SlotNameOverride = targetSlot;
        if (assignFreshGuidIfNewSlot && targetSlot != gpWorld.Slot) {
            cfg.WorldGuid = RSSavesWorldSettings::GenerateFreshWorldGuid(cfg.WorldGuid);
            cfg.HasWorldGuid = true;
        }
        spud = RSSavesWorldSettings::PatchWorldSettingsBytes(spud, cfg);
    }

    const fs::path steamDir = steamWorldsDirOverride.empty()
        ? detail::DefaultSteamWorldsDir(rsSavesRoot) : steamWorldsDirOverride;
    if (steamDir.empty()) throw std::runtime_error("Could not locate %LOCALAPPDATA%\\RSDragonwilds\\Saved\\SaveGames.");
    std::error_code ec;
    fs::create_directories(steamDir, ec);

    const fs::path dst = steamDir / (RSSavesWorldStore::Utf8ToWide(targetSlot) + L".sav");
    const bool existed = fs::is_regular_file(dst, ec);
    if (existed && !replaceExisting) {
        ConvertResult prompt;
        prompt.Ok = false;
        prompt.NeedsConfirm = true;
        prompt.ExistingName = targetSlot + ".sav";
        prompt.Message = "Steam/Epic already has world slot '" + targetSlot + ".sav'. Click Confirm Replace to back up and overwrite it, or enter a new Target Slot name.";
        return prompt;
    }

    const fs::path worldsMirrorRoot = rsSavesRoot.empty() ? fs::path{} : (rsSavesRoot / L"worlds");
    if (existed && !worldsMirrorRoot.empty()) {
        try {
            const auto oldBytes = RSSavesWorldStore::ReadBinary(dst);
            (void)RSSavesWorldStore::MirrorWorld(worldsMirrorRoot, targetSlot, oldBytes, "Before GamePass->Steam convert");
        } catch (...) {}
    }

    RSSavesWorldStore::WriteAtomicVerified(dst, spud);
    if (!worldsMirrorRoot.empty()) {
        try { (void)RSSavesWorldStore::MirrorWorld(worldsMirrorRoot, targetSlot, spud, "Converted to Steam"); }
        catch (...) {}
    }

    ConvertResult res;
    res.Ok = true;
    res.OutputFile = dst;
    res.Message = "Converted world '" + gpWorld.WorldName + "' to Steam/Epic as " + targetSlot + ".sav"
        + (existed ? " (previous Steam world backed up)." : ".");
    return res;
}

// Converts a Steam/Epic world (.sav) into a target Game Pass world slot via RSSaves' one-shot world import queue,
// and also mirrors it into RSSaves/worlds/<TargetGamePassSlot>.sav.
inline ConvertResult ConvertWorldToGamePass(
    const WorldEntry& steamWorld,
    std::string_view targetGamePassSlot,
    const std::function<bool()>& gameStopped,
    const fs::path& rsSavesRoot = PS::RSSavesVaultSettings::RSSavesRoot()) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before converting world saves.");
    if (rsSavesRoot.empty())
        throw std::runtime_error("RSSaves directory is unavailable.");

    const std::string slot = RSSavesWorldStore::RequireSlot(
        targetGamePassSlot.empty() ? std::string_view(steamWorld.Slot) : targetGamePassSlot);
    std::string spud = ReadWorldSpudBytes(steamWorld);

    // Ensure DomPersistence PROP[3] SlotName matches the target Game Pass world slot
    if (slot != steamWorld.Slot) {
        try {
            auto cfg = RSSavesWorldSettings::ReadWorldSettingsFromBytes(spud);
            cfg.SlotNameOverride = slot;
            spud = RSSavesWorldSettings::PatchWorldSettingsBytes(spud, cfg);
        } catch (...) {}
    }

    const fs::path worldsRoot = rsSavesRoot / L"worlds";
    std::error_code ec;
    fs::create_directories(worldsRoot, ec);
    const fs::path stagedTemp = worldsRoot / (L".convert-staging-" + RSSavesWorldStore::Utf8ToWide(slot) + L".sav");
    RSSavesWorldStore::WriteAtomicVerified(stagedTemp, spud);
    const fs::path queuedPath = RSSavesWorldStore::QueueWorldImport(worldsRoot, slot, stagedTemp, gameStopped);
    fs::remove(stagedTemp, ec);
    (void)RSSavesWorldStore::MirrorWorld(worldsRoot, slot, spud, "Queued Steam->GamePass convert");

    ConvertResult res;
    res.Ok = true;
    res.QueuedForGamePass = true;
    res.OutputFile = queuedPath;
    res.Message = "Queued Steam world '" + steamWorld.WorldName + "' into Game Pass world slot '" + slot
        + "'. Launch Game Pass and open that world slot to load and save the converted world.";
    return res;
}

// ---- Vault Sync Automatic Game Pass Staging ----
// Exports active Game Pass characters (from SystemAppData\wgs) into RSSaves/characters/*.json
// and active Game Pass .xav worlds into RSSaves/worlds/*.sav so LAN Sync, Phone Pocket Relay,
// and Save Bundles carry Game Pass saves automatically alongside Steam saves.
inline void ExportGamePassSavesForSync(const fs::path& rsSavesRoot,
    const fs::path& wgsRoot = GamePassXavCodec::DefaultXboxWgsRoot()) {
    if (rsSavesRoot.empty() || wgsRoot.empty()) return;
    std::error_code ec;
    if (!fs::is_directory(wgsRoot, ec)) return;

    const fs::path portableChars = rsSavesRoot / L"characters";
    fs::create_directories(portableChars, ec);
    for (const auto& entry : DiscoverCharacters(rsSavesRoot, wgsRoot, fs::path{"__skip_steam__"})) {
        if (entry.SourcePlatform != Platform::GamePass || entry.CharacterGuid.empty()) continue;
        try {
            const std::string raw = ReadCharacterJson(entry);
            const std::string fname = detail::SafeCharacterFileName(entry.CharacterName)
                + "_" + entry.CharacterGuid.substr(0, 8) + ".json";
            const fs::path dst = portableChars / RSSavesWorldStore::Utf8ToWide(fname);
            if (fs::is_regular_file(dst, ec)) {
                const auto curRaw = RSSavesWorldStore::ReadBinary(dst, 16 * 1024 * 1024);
                std::string curGuid, curName;
                std::int64_t curSaveCount = 0;
                int curItems = 0;
                if (detail::ParseCharacterSummary(curRaw, curGuid, curName, curSaveCount, curItems)
                    && curGuid == entry.CharacterGuid && curSaveCount > entry.SaveCount) {
                    continue; // Keep newer synced portable copy
                }
                if (curRaw == raw) continue;
            }
            RSSavesWorldStore::WriteAtomicVerified(dst, raw);
        } catch (...) {}
    }

    const fs::path portableWorlds = rsSavesRoot / L"worlds";
    fs::create_directories(portableWorlds, ec);
    for (const auto& c : GamePassXavCodec::ListWgsContainers(wgsRoot)) {
        if (!c.IsWorldXav || !RSSavesWorldStore::ValidSlot(c.DecodedSlot)) continue;
        try {
            const fs::path mirrorFile = portableWorlds / (RSSavesWorldStore::Utf8ToWide(c.DecodedSlot) + L".sav");
            // Skip decompression if mirror file already exists and is at least as recent as the WGS blob
            if (fs::is_regular_file(mirrorFile, ec)) {
                std::error_code t1, t2;
                const auto mTime = fs::last_write_time(mirrorFile, t1);
                const auto wTime = fs::last_write_time(c.BlobPath, t2);
                if (!t1 && !t2 && mTime >= wTime) continue;
            }
            const auto rawBlob = GamePassXavCodec::ReadWgsBlobShared(c.BlobPath);
            std::string spud;
            if (rawBlob.size() >= 8 && std::memcmp(rawBlob.data(), "SAVE", 4) == 0) spud = rawBlob;
            else if (GamePassXavCodec::IsXavWorldBlob(rawBlob.data(), rawBlob.size())) spud = GamePassXavCodec::DecompressXavToSpud(rawBlob);
            else continue;
            (void)RSSavesWorldStore::MirrorWorld(portableWorlds, c.DecodedSlot, spud, "GamePass WGS Sync");
        } catch (...) {}
    }
}

// After Vault Sync pulls updated files into RSSaves/characters/*.json or Steam SaveCharacters/*.json
// and RSSaves/worlds/*.sav, queues any newer matching characters/worlds into Game Pass when the game is stopped.
inline void ApplySyncedSavesToGamePass(const fs::path& rsSavesRoot,
    const std::function<bool()>& gameStopped,
    const fs::path& wgsRoot = GamePassXavCodec::DefaultXboxWgsRoot()) {
    if (rsSavesRoot.empty() || wgsRoot.empty() || !gameStopped || !gameStopped()) return;
    std::error_code ec;
    if (!fs::is_directory(wgsRoot, ec)) return;

    // Build map of current Game Pass characters by GUID
    std::map<std::string, CharacterEntry> gpChars;
    for (auto& c : DiscoverCharacters(rsSavesRoot, wgsRoot, fs::path{"__skip_steam__"})) {
        if (c.SourcePlatform == Platform::GamePass && !c.CharacterGuid.empty())
            gpChars[c.CharacterGuid] = std::move(c);
    }

    // Check RSSaves/characters/*.json and Saved/SaveCharacters/*.json for newer SaveCount of matching GUIDs
    const std::array<fs::path, 2> charDirs{{
        rsSavesRoot / L"characters",
        detail::DefaultSteamCharactersDir(rsSavesRoot)
    }};
    for (const auto& dir : charDirs) {
        if (dir.empty() || !fs::is_directory(dir, ec)) continue;
        for (const auto& f : fs::directory_iterator(dir, ec)) {
            if (!f.is_regular_file(ec) || f.path().extension() != L".json") continue;
            try {
                const auto raw = RSSavesWorldStore::ReadBinary(f.path(), 16 * 1024 * 1024);
                std::string guid, name;
                std::int64_t saveCount = 0;
                int items = 0;
                if (!detail::ParseCharacterSummary(raw, guid, name, saveCount, items)) continue;
                const auto gpIt = gpChars.find(guid);
                if (gpIt != gpChars.end() && saveCount > gpIt->second.SaveCount) {
                    (void)ConvertCharacterToGamePass(raw, true, gameStopped, rsSavesRoot, wgsRoot);
                    gpIt->second.SaveCount = saveCount;
                }
            } catch (...) {}
        }
    }

    // Check RSSaves/worlds/*.sav for worlds matching an active Game Pass WGS world slot with newer SaveRevision/Timestamp
    const fs::path worldsRoot = rsSavesRoot / L"worlds";
    if (!fs::is_directory(worldsRoot, ec)) return;
    for (const auto& c : GamePassXavCodec::ListWgsContainers(wgsRoot)) {
        if (!c.IsWorldXav || !RSSavesWorldStore::ValidSlot(c.DecodedSlot)) continue;
        const fs::path mirrorSav = worldsRoot / (RSSavesWorldStore::Utf8ToWide(c.DecodedSlot) + L".sav");
        if (!fs::is_regular_file(mirrorSav, ec)) continue;
        try {
            const auto mirrorBytes = RSSavesWorldStore::ReadBinary(mirrorSav);
            const auto rawWgs = GamePassXavCodec::ReadWgsBlobShared(c.BlobPath);
            const std::string wgsSpud = GamePassXavCodec::IsXavWorldBlob(rawWgs.data(), rawWgs.size())
                ? GamePassXavCodec::DecompressXavToSpud(rawWgs) : rawWgs;
            if (mirrorBytes == wgsSpud) continue;

            RSSavesWorldStore::WorldSummary mSum, wSum;
            RSSavesWorldStore::InspectSpudStatsFromBytes(mirrorBytes, mSum);
            RSSavesWorldStore::InspectSpudStatsFromBytes(wgsSpud, wSum);
            if (mSum.StatsLoaded && wSum.StatsLoaded
                && (mSum.LastSaveTimestamp > wSum.LastSaveTimestamp || mSum.SaveRevision > wSum.SaveRevision)) {
                (void)RSSavesWorldStore::QueueWorldImport(worldsRoot, c.DecodedSlot, mirrorSav, gameStopped);
            }
        } catch (...) {}
    }
}

} // namespace PS::CrossPlatformSaveConverter
