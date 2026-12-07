#pragma once
// RSSaves portable world save mirror, rolling backups, kept-removed-buildings sidecar,
// and cross-storefront one-shot world import (Steam <-> Game Pass <-> Dedicated Server).
// Pure Win32 + STL + nlohmann::json so RSSaves, RuneSchema core, and Helpy share one layout.

#include "RSSavesRoot.h"
#include <Windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace PS::RSSavesWorldStore {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr std::size_t MaximumWorldBytes = 512ull * 1024ull * 1024ull;
inline constexpr std::size_t DefaultMaxBackups = 5;

struct KeptBuilding {
    std::uint32_t Id = 0;
    std::string PersistenceId;
    std::vector<std::uint8_t> RawBytes;
};

struct MirrorResult {
    bool Mirrored = false;
    bool BackupCreated = false;
    std::string Sha256;
    fs::path MirrorFile;
    fs::path BackupFile;
};

struct BackupEntry {
    fs::path Path;
    std::string Filename;
    std::uintmax_t Bytes = 0;
};

struct WorldSummary {
    std::string Slot;
    fs::path MirrorFile;
    std::uintmax_t Bytes = 0;
    std::string LastUpdatedUtc;
    std::string LastReason;
    std::vector<BackupEntry> Backups;
    std::size_t KeptBuildings = 0;
    bool ImportQueued = false;
    // Parsed from the SPUD .sav archive (INFO/CINF + LVLS + Pces):
    bool StatsLoaded = false;
    std::string WorldName;
    std::string MapName;
    std::string WorldGuid;
    std::string OwnerName;
    std::string LastSavedBy;
    std::string LastSaveTimestamp;
    std::uint32_t SaveRevision = 0;
    std::uint32_t SurvivalDifficulty = 0;
    std::uint32_t HardcoreState = 0;
    std::size_t BuildingCount = 0;
    std::size_t UniqueBuildingTypes = 0;
    std::size_t ExploredRegions = 0;
    std::size_t SavedObjects = 0;
};

inline fs::path DefaultRoot() {
    const auto base = PS::RSSavesRoot::Root(true);
    return base.empty() ? fs::path{} : (base / L"worlds");
}

inline std::string UtcStampCompact() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04u%02u%02u-%02u%02u%02u",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

inline std::string UtcStampIso() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02uZ",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

inline bool ValidSlot(std::string_view slot) {
    if (slot.empty() || slot.size() > 180 || slot == "." || slot == ".."
        || slot == "EnhancedInputUserSettings" || slot.back() == '.' || slot.back() == ' ')
        return false;
    for (unsigned char c : slot) {
        if (c < 32 || std::string_view("<>:\"/\\|?*").find(static_cast<char>(c)) != std::string_view::npos)
            return false;
    }
    return true;
}

inline std::string RequireSlot(std::string_view slot) {
    if (!ValidSlot(slot)) throw std::runtime_error("Invalid world slot name");
    return std::string(slot);
}

// Sanitizes an arbitrary blob/display name into a safe slot token when needed (e.g., Xbox WGS blob names).
inline std::string SanitizeSlot(std::string_view raw) {
    std::string out;
    out.reserve(std::min<std::size_t>(raw.size(), 180));
    for (unsigned char c : raw) {
        if (out.size() >= 180) break;
        if (c < 32 || std::string_view("<>:\"/\\|?*").find(static_cast<char>(c)) != std::string_view::npos)
            out.push_back('_');
        else
            out.push_back(static_cast<char>(c));
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    if (out.empty() || out == "." || out == ".." || out == "EnhancedInputUserSettings")
        return "World";
    return out;
}

inline std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

inline void ValidateSpudArchive(std::string_view bytes) {
    if (bytes.size() < 8 || bytes.size() > MaximumWorldBytes || bytes.substr(0, 4) != "SAVE")
        throw std::runtime_error("World payload is not a valid SPUD SAVE archive");
    const auto* p = reinterpret_cast<const std::uint8_t*>(bytes.data() + 4);
    const std::uint32_t length = std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8)
        | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
    if (static_cast<std::size_t>(length) + 8 != bytes.size())
        throw std::runtime_error("World SPUD SAVE root chunk length mismatch");
}

inline BCRYPT_ALG_HANDLE SharedSha256Provider() noexcept {
    static BCRYPT_ALG_HANDLE alg = []() noexcept -> BCRYPT_ALG_HANDLE {
        BCRYPT_ALG_HANDLE h = nullptr;
        if (BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return nullptr;
        return h;
    }();
    return alg;
}

inline std::string Sha256Hex(std::string_view bytes) {
    const BCRYPT_ALG_HANDLE alg = SharedSha256Provider();
    if (!alg) throw std::runtime_error("SHA-256 provider unavailable");
    BCRYPT_HASH_HANDLE hash = nullptr;
    auto cleanup = [&] {
        if (hash) BCryptDestroyHash(hash);
    };
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) < 0) {
        cleanup();
        throw std::runtime_error("SHA-256 hash creation failed");
    }
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto chunk = static_cast<ULONG>(std::min<std::size_t>(bytes.size() - offset, 64u * 1024u * 1024u));
        if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data() + offset)), chunk, 0) < 0) {
            cleanup();
            throw std::runtime_error("SHA-256 hash update failed");
        }
        offset += chunk;
    }
    std::array<std::uint8_t, 32> digest{};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
        cleanup();
        throw std::runtime_error("SHA-256 finish failed");
    }
    cleanup();
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (auto b : digest) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 0x0F]);
    }
    return out;
}

inline std::string Base64Encode(const std::vector<std::uint8_t>& data) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    std::size_t i = 0;
    while (i + 3 <= data.size()) {
        const std::uint32_t v = (std::uint32_t(data[i]) << 16) | (std::uint32_t(data[i + 1]) << 8) | data[i + 2];
        out.push_back(table[(v >> 18) & 63]);
        out.push_back(table[(v >> 12) & 63]);
        out.push_back(table[(v >> 6) & 63]);
        out.push_back(table[v & 63]);
        i += 3;
    }
    if (i < data.size()) {
        const std::uint32_t b0 = data[i];
        const std::uint32_t b1 = (i + 1 < data.size()) ? data[i + 1] : 0;
        const std::uint32_t v = (b0 << 16) | (b1 << 8);
        out.push_back(table[(v >> 18) & 63]);
        out.push_back(table[(v >> 12) & 63]);
        out.push_back((i + 1 < data.size()) ? table[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
    return out;
}

inline std::vector<std::uint8_t> Base64Decode(std::string_view text) {
    std::array<int, 256> rev{};
    rev.fill(-1);
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; ++i) rev[static_cast<unsigned char>(table[i])] = i;
    std::vector<std::uint8_t> out;
    out.reserve((text.size() / 4) * 3);
    std::uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : text) {
        if (c == '=') break;
        const int d = rev[c];
        if (d < 0) continue;
        val = (val << 6) | static_cast<std::uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<std::uint8_t>((val >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

inline std::string ReadBinary(const fs::path& path, std::size_t limit = MaximumWorldBytes) {
    if (!fs::is_regular_file(path) || fs::is_symlink(fs::symlink_status(path)))
        throw std::runtime_error("File is not a regular non-symlink file");
    const auto size = fs::file_size(path);
    if (size > limit) throw std::runtime_error("File exceeds size limit");
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Could not open file for reading");
    std::string out(static_cast<std::size_t>(size), '\0');
    if (size > 0) {
        in.read(out.data(), static_cast<std::streamsize>(size));
        if (!in || static_cast<std::size_t>(in.gcount()) != size)
            throw std::runtime_error("Short read while reading file");
    }
    return out;
}

inline void WriteAtomicVerified(const fs::path& path, std::string_view bytes) {
    static std::atomic<std::uint64_t> tempSeq{0};
    fs::create_directories(path.parent_path());
    const fs::path temp = fs::path(path.wstring() + L".incoming-" + std::to_wstring(GetCurrentProcessId())
        + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++tempSeq));
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Could not create temporary world file");
        if (!bytes.empty()) out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            std::error_code ec;
            fs::remove(temp, ec);
            throw std::runtime_error("Failed writing temporary world file");
        }
    }
    if (fs::file_size(temp) != bytes.size()) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw std::runtime_error("Temporary world file size mismatch");
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const auto err = GetLastError();
        std::error_code ec;
        fs::remove(temp, ec);
        throw std::runtime_error("Atomic world file publish failed (Win32 error " + std::to_string(err) + ")");
    }
}

inline fs::path MirrorPath(const fs::path& root, std::string_view slot) {
    return root / (Utf8ToWide(RequireSlot(slot)) + L".sav");
}

inline fs::path MetaPath(const fs::path& root, std::string_view slot) {
    return root / (Utf8ToWide(RequireSlot(slot)) + L".meta.json");
}

inline fs::path BackupsDir(const fs::path& root, std::string_view slot) {
    return root / L"backups" / Utf8ToWide(RequireSlot(slot));
}

inline fs::path KeptBuildingsPath(const fs::path& root, std::string_view slot) {
    return root / L"kept-buildings" / (Utf8ToWide(RequireSlot(slot)) + L".json");
}

inline fs::path ImportPath(const fs::path& root, std::string_view slot) {
    return root / L"import" / (Utf8ToWide(RequireSlot(slot)) + L".sav");
}

// Mirrors a validated SPUD world save to <root>/<slot>.sav and maintains rolling backups
// in <root>/backups/<slot>/ (deduplicated by SHA-256, pruned to maxBackups).
inline MirrorResult MirrorWorld(const fs::path& root, std::string_view slotName,
    std::string_view bytes, std::string_view reason = "Save",
    std::size_t maxBackups = DefaultMaxBackups) {
    const auto slot = RequireSlot(slotName);
    ValidateSpudArchive(bytes);
    fs::create_directories(root);

    MirrorResult result;
    result.Sha256 = Sha256Hex(bytes);
    result.MirrorFile = MirrorPath(root, slot);

    const auto metaFile = MetaPath(root, slot);
    std::string existingHash;
    if (fs::is_regular_file(result.MirrorFile) && fs::is_regular_file(metaFile)) {
        try {
            const auto meta = Json::parse(ReadBinary(metaFile, 64 * 1024));
            if (meta.is_object() && meta.value("bytes", std::size_t{0}) == bytes.size())
                existingHash = meta.value("sha256", std::string{});
        } catch (...) {}
    }

    if (existingHash != result.Sha256 || !fs::is_regular_file(result.MirrorFile)) {
        WriteAtomicVerified(result.MirrorFile, bytes);
        result.Mirrored = true;
    }

    // Rolling backup: keep up to maxBackups unique snapshots per world.
    if (maxBackups > 0) {
        const auto dir = BackupsDir(root, slot);
        fs::create_directories(dir);
        const auto shortHash = result.Sha256.substr(0, 8);
        const std::string suffix = "-" + shortHash + ".sav";
        bool hashPresent = false;
        std::vector<fs::path> existing;
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (!entry.is_regular_file() || entry.path().extension() != L".sav") continue;
            const auto name = WideToUtf8(entry.path().filename().wstring());
            if (name.size() >= suffix.size() && name.ends_with(suffix)) {
                try {
                    if (entry.file_size() == bytes.size() && Sha256Hex(ReadBinary(entry.path())) == result.Sha256)
                        hashPresent = true;
                } catch (...) {}
            }
            existing.push_back(entry.path());
        }
        if (!hashPresent) {
            const auto filename = UtcStampCompact() + "-" + shortHash + ".sav";
            result.BackupFile = dir / Utf8ToWide(filename);
            WriteAtomicVerified(result.BackupFile, bytes);
            existing.push_back(result.BackupFile);
            result.BackupCreated = true;
        }
        if (existing.size() > maxBackups) {
            std::sort(existing.begin(), existing.end(), [](const fs::path& a, const fs::path& b) {
                return a.filename().wstring() > b.filename().wstring();
            });
            for (std::size_t i = maxBackups; i < existing.size(); ++i) {
                std::error_code ec;
                fs::remove(existing[i], ec);
            }
        }
    }

    const Json meta = {
        {"format", 1},
        {"slot", slot},
        {"sha256", result.Sha256},
        {"bytes", bytes.size()},
        {"lastReason", std::string(reason)},
        {"lastUpdatedUtc", UtcStampIso()}
    };
    WriteAtomicVerified(metaFile, meta.dump(2));
    return result;
}

inline std::vector<KeptBuilding> ReadKeptBuildings(const fs::path& root, std::string_view slotName) {
    const auto path = KeptBuildingsPath(root, slotName);
    if (!fs::is_regular_file(path)) return {};
    const auto doc = Json::parse(ReadBinary(path, 32 * 1024 * 1024));
    if (!doc.is_object() || doc.value("format", 0) != 1
        || !doc.contains("pieces") || !doc["pieces"].is_array())
        return {};
    std::vector<KeptBuilding> out;
    for (const auto& row : doc["pieces"]) {
        if (!row.is_object() || !row.contains("id") || !row["id"].is_number_unsigned()
            || !row.contains("persistenceId") || !row["persistenceId"].is_string()
            || !row.contains("raw") || !row["raw"].is_string())
            continue;
        auto raw = Base64Decode(row["raw"].get<std::string>());
        if (raw.empty()) continue;
        out.push_back({row["id"].get<std::uint32_t>(), row["persistenceId"].get<std::string>(), std::move(raw)});
    }
    return out;
}

inline void WriteKeptBuildings(const fs::path& root, std::string_view slotName,
    const std::vector<KeptBuilding>& pieces) {
    const auto slot = RequireSlot(slotName);
    const auto path = KeptBuildingsPath(root, slot);
    if (pieces.empty()) {
        std::error_code ec;
        fs::remove(path, ec);
        return;
    }
    Json arr = Json::array();
    for (const auto& p : pieces) {
        if (p.PersistenceId.empty() || p.RawBytes.empty()) continue;
        arr.push_back({
            {"id", p.Id},
            {"persistenceId", p.PersistenceId},
            {"raw", Base64Encode(p.RawBytes)}
        });
    }
    if (arr.empty()) {
        std::error_code ec;
        fs::remove(path, ec);
        return;
    }
    const Json doc = {
        {"format", 1},
        {"slot", slot},
        {"updatedUtc", UtcStampIso()},
        {"pieces", std::move(arr)}
    };
    WriteAtomicVerified(path, doc.dump(2));
}

inline std::size_t KeepBuildings(const fs::path& root, std::string_view slotName,
    const std::vector<KeptBuilding>& additions) {
    if (additions.empty()) return 0;
    auto existing = ReadKeptBuildings(root, slotName);
    std::size_t added = 0;
    for (const auto& item : additions) {
        if (item.PersistenceId.empty() || item.RawBytes.empty()) continue;
        const auto it = std::find_if(existing.begin(), existing.end(),
            [&](const KeptBuilding& cur) { return cur.Id == item.Id; });
        if (it == existing.end()) {
            existing.push_back(item);
            ++added;
        } else if (it->PersistenceId != item.PersistenceId || it->RawBytes != item.RawBytes) {
            *it = item;
            ++added;
        }
    }
    if (added > 0) WriteKeptBuildings(root, slotName, existing);
    return added;
}

inline std::string SerializeKeptBuildingsJson(const std::vector<KeptBuilding>& pieces) {
    Json arr = Json::array();
    for (const auto& p : pieces) {
        if (p.PersistenceId.empty() || p.RawBytes.empty()) continue;
        arr.push_back({
            {"id", p.Id},
            {"persistenceId", p.PersistenceId},
            {"raw", Base64Encode(p.RawBytes)}
        });
    }
    return arr.dump();
}

inline std::vector<KeptBuilding> ParseKeptBuildingsJson(std::string_view jsonText) {
    std::vector<KeptBuilding> out;
    if (jsonText.empty()) return out;
    const auto arr = Json::parse(jsonText);
    if (!arr.is_array()) return out;
    for (const auto& row : arr) {
        if (!row.is_object() || !row.contains("id") || !row["id"].is_number_unsigned()
            || !row.contains("persistenceId") || !row["persistenceId"].is_string()
            || !row.contains("raw") || !row["raw"].is_string())
            continue;
        auto raw = Base64Decode(row["raw"].get<std::string>());
        if (!raw.empty())
            out.push_back({row["id"].get<std::uint32_t>(), row["persistenceId"].get<std::string>(), std::move(raw)});
    }
    return out;
}

// Queues a validated .sav file for one-shot import into targetSlot on the next native world load
// (works for Steam -> Game Pass, Game Pass -> Game Pass, or any .sav -> target slot).
inline fs::path QueueWorldImport(const fs::path& root, std::string_view targetSlot,
    const fs::path& sourceSavPath, const std::function<bool()>& gameStopped) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before queueing a world import");
    const auto slot = RequireSlot(targetSlot);
    const auto bytes = ReadBinary(sourceSavPath);
    ValidateSpudArchive(bytes);
    const auto dest = ImportPath(root, slot);
    WriteAtomicVerified(dest, bytes);
    return dest;
}

inline void CancelWorldImport(const fs::path& root, std::string_view targetSlot) {
    const auto dest = ImportPath(root, targetSlot);
    std::error_code ec;
    fs::remove(dest, ec);
    fs::remove(fs::path(dest.wstring() + L".processing"), ec);
}

inline std::size_t DeleteWorld(const fs::path& root, std::string_view targetSlot,
    const fs::path& steamWorldFile, bool deleteSteamSave, bool deleteMirrorAndBackups,
    const std::function<bool()>& gameStopped) {
    const auto slot = RequireSlot(targetSlot);
    if (deleteSteamSave && (!gameStopped || !gameStopped())) {
        throw std::runtime_error("Close Dragonwilds before deleting a local Steam/Epic world save");
    }
    std::size_t removed = 0;
    std::error_code ec;
    if (deleteSteamSave && !steamWorldFile.empty() && fs::is_regular_file(steamWorldFile, ec) && !ec) {
        if (fs::remove(steamWorldFile, ec) && !ec) ++removed;
        else if (ec) throw std::runtime_error("Could not delete local world save: " + ec.message());
    }
    if (deleteMirrorAndBackups) {
        for (const auto& p : {
            MirrorPath(root, slot),
            MetaPath(root, slot),
            KeptBuildingsPath(root, slot),
            ImportPath(root, slot),
            fs::path(ImportPath(root, slot).wstring() + L".processing"),
            fs::path(ImportPath(root, slot).wstring() + L".loaded")
        }) {
            ec.clear();
            if (fs::is_regular_file(p, ec) && !ec && fs::remove(p, ec) && !ec) ++removed;
        }
        ec.clear();
        const auto bdir = BackupsDir(root, slot);
        if (fs::is_directory(bdir, ec) && !ec) {
            const auto n = fs::remove_all(bdir, ec);
            if (!ec && n != static_cast<std::uintmax_t>(-1)) removed += static_cast<std::size_t>(n);
        }
    }
    return removed;
}

inline bool DeleteWorldBackup(const fs::path& root, std::string_view targetSlot, const fs::path& backupFile) {
    const auto slot = RequireSlot(targetSlot);
    const auto bdir = BackupsDir(root, slot);
    std::error_code ec;
    const auto canonDir = fs::weakly_canonical(bdir, ec);
    const auto canonFile = fs::weakly_canonical(backupFile, ec);
    if (ec || canonFile.parent_path() != canonDir || !fs::is_regular_file(canonFile, ec) || ec) return false;
    return fs::remove(canonFile, ec) && !ec;
}

// Consumes a queued one-shot world import for `slot`: backs up currentBytes first, runs apply(imported),
// and marks the import file as .loaded so it can never replay on subsequent loads.
inline bool ApplyQueuedWorldImport(const fs::path& root, std::string_view slotName,
    std::string_view currentBytes, const std::function<void(const std::string&)>& apply) {
    const auto slot = RequireSlot(slotName);
    const auto pending = ImportPath(root, slot);
    if (!fs::is_regular_file(pending)) return false;
    const auto imported = ReadBinary(pending);
    ValidateSpudArchive(imported);
    if (currentBytes.size() >= 8 && currentBytes.substr(0, 4) == "SAVE") {
        try { (void)MirrorWorld(root, slot, currentBytes, "Before import"); } catch (...) {}
    }
    const fs::path processing = fs::path(pending.wstring() + L".processing");
    if (!MoveFileExW(pending.c_str(), processing.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not claim queued world import");
    apply(imported);
    const fs::path loaded = fs::path(pending.wstring() + L".loaded");
    MoveFileExW(processing.c_str(), loaded.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    try { (void)MirrorWorld(root, slot, imported, "Imported"); } catch (...) {}
    return true;
}

// Direct offline import into Steam / Epic / Dedicated Server SaveGames folder.
inline fs::path ImportWorldToLocalSaveGames(const fs::path& mirrorRoot, const fs::path& sourceSavPath,
    const fs::path& saveGamesDir, std::string_view targetSlot, const std::function<bool()>& gameStopped) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before importing a world file");
    const auto slot = RequireSlot(targetSlot);
    const auto bytes = ReadBinary(sourceSavPath);
    ValidateSpudArchive(bytes);
    fs::create_directories(saveGamesDir);
    const auto target = saveGamesDir / (Utf8ToWide(slot) + L".sav");
    if (fs::is_regular_file(target)) {
        const auto existing = ReadBinary(target);
        if (existing.size() >= 8 && existing.substr(0, 4) == "SAVE")
            (void)MirrorWorld(mirrorRoot, slot, existing, "Before import");
    }
    WriteAtomicVerified(target, bytes);
    (void)MirrorWorld(mirrorRoot, slot, bytes, "Imported");
    return target;
}

// Read-only SPUD world archive inspector: extracts WorldName, MapName, Owner, GUID, SaveRevision,
// explored region count (LEVL), saved world object count (NOBJ), and placed building count + unique types (Pces).
inline void InspectSpudStatsFromBytes(std::string_view bytes, WorldSummary& out) {
    try {
        if (bytes.size() < 16 || bytes.substr(0, 4) != "SAVE") return;
        out.ExploredRegions = 0;
        out.SavedObjects = 0;
        out.BuildingCount = 0;
        out.UniqueBuildingTypes = 0;
        const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
        const std::size_t size = bytes.size();
        const auto u32 = [&](std::size_t at) -> std::uint32_t {
            if (at + 4 > size) return 0;
            return std::uint32_t(data[at]) | (std::uint32_t(data[at + 1]) << 8)
                | (std::uint32_t(data[at + 2]) << 16) | (std::uint32_t(data[at + 3]) << 24);
        };
        const auto tagAt = [&](std::size_t at, const char* tag) -> bool {
            return at + 8 <= size && std::memcmp(data + at, tag, 4) == 0;
        };
        const auto readFString = [&](std::size_t& cur, std::size_t end) -> std::string {
            if (cur + 4 > end) return {};
            const auto signedLen = static_cast<std::int32_t>(u32(cur));
            cur += 4;
            if (signedLen == 0 || signedLen < -1024 || signedLen > 1024) return {};
            const bool wide = signedLen < 0;
            const std::size_t chars = static_cast<std::size_t>(wide ? -signedLen : signedLen);
            const std::size_t byteLen = chars * (wide ? 2u : 1u);
            if (cur + byteLen > end) return {};
            std::string s;
            if (chars > 1) s.reserve(chars - 1);
            for (std::size_t i = 0; i + 1 < chars; ++i) {
                const auto ch = data[cur + i * (wide ? 2u : 1u)];
                if (ch >= 32 && ch < 127) s.push_back(static_cast<char>(ch));
            }
            cur += byteLen;
            return s;
        };

        const std::size_t rootEnd = std::min<std::size_t>(size, 8u + static_cast<std::size_t>(u32(4)));
        std::size_t pos = 8;
        while (pos + 8 <= rootEnd) {
            const std::uint32_t chunkLen = u32(pos + 4);
            const std::size_t start = pos + 8;
            if (chunkLen > rootEnd - start) break;
            const std::size_t end = start + chunkLen;

            if (tagAt(pos, "INFO")) {
                // Find embedded ISO timestamp + CINF key/value table
                for (std::size_t p = start; p + 8 <= end; ++p) {
                    if (tagAt(p, "CINF")) {
                        // Timestamp FString sits immediately before CINF (usually at start+0x13)
                        if (start + 0x17 < p) {
                            std::size_t tsCur = start + 0x13;
                            const auto ts = readFString(tsCur, p);
                            if (ts.size() >= 10 && ts[4] == '-' && ts[7] == '-') out.LastSaveTimestamp = ts;
                        }
                        const std::size_t cinfStart = p + 8;
                        const std::size_t cinfEnd = std::min(end, cinfStart + static_cast<std::size_t>(u32(p + 4)));
                        std::size_t c = cinfStart;
                        if (c + 4 <= cinfEnd) {
                            const std::uint32_t keyCount = u32(c);
                            c += 4;
                            if (keyCount > 0 && keyCount <= 128) {
                                std::vector<std::string> keys;
                                keys.reserve(keyCount);
                                for (std::uint32_t k = 0; k < keyCount && c < cinfEnd; ++k)
                                    keys.push_back(readFString(c, cinfEnd));
                                if (keys.size() == keyCount && c + 4 <= cinfEnd) {
                                    const std::uint32_t offCount = u32(c);
                                    c += 4;
                                    if (offCount == keyCount && c + (std::size_t(offCount) + 1) * 4 <= cinfEnd) {
                                        std::vector<std::uint32_t> offs(offCount + 1);
                                        for (std::uint32_t k = 0; k <= offCount; ++k) {
                                            offs[k] = u32(c);
                                            c += 4;
                                        }
                                        const std::size_t valBase = c;
                                        std::uint32_t guidWords[4]{};
                                        int guidMask = 0;
                                        for (std::uint32_t k = 0; k < keyCount; ++k) {
                                            if (offs[k] > offs[k + 1] || valBase + offs[k + 1] > cinfEnd) continue;
                                            std::size_t vc = valBase + offs[k];
                                            const std::size_t ve = valBase + offs[k + 1];
                                            const auto& name = keys[k];
                                            if (name == "GUID_A" && ve - vc == 4) { guidWords[0] = u32(vc); guidMask |= 1; }
                                            else if (name == "GUID_B" && ve - vc == 4) { guidWords[1] = u32(vc); guidMask |= 2; }
                                            else if (name == "GUID_C" && ve - vc == 4) { guidWords[2] = u32(vc); guidMask |= 4; }
                                            else if (name == "GUID_D" && ve - vc == 4) { guidWords[3] = u32(vc); guidMask |= 8; }
                                            else if (name == "WorldName") out.WorldName = readFString(vc, ve);
                                            else if (name == "WorldMapName") out.MapName = readFString(vc, ve);
                                            else if (name == "WorldNameOwner") out.OwnerName = readFString(vc, ve);
                                            else if (name == "LastSavedBy") out.LastSavedBy = readFString(vc, ve);
                                            else if (name == "SurvivalDifficulty" && ve - vc == 4) out.SurvivalDifficulty = u32(vc);
                                            else if (name == "HardcoreState" && ve - vc == 4) out.HardcoreState = u32(vc);
                                            else if (name == "Meta_SaveFileRevision" && ve - vc == 4) out.SaveRevision = u32(vc);
                                        }
                                        if (guidMask == 15) {
                                            char gbuf[33]{};
                                            std::snprintf(gbuf, sizeof(gbuf), "%08X%08X%08X%08X",
                                                guidWords[0], guidWords[1], guidWords[2], guidWords[3]);
                                            out.WorldGuid = gbuf;
                                        }
                                    }
                                }
                            }
                        }
                        break;
                    }
                }
            } else if (tagAt(pos, "LVLS")) {
                std::size_t lpos = start;
                while (lpos + 8 <= end) {
                    const std::uint32_t llen = u32(lpos + 4);
                    const std::size_t lstart = lpos + 8;
                    if (llen > end - lstart) break;
                    if (tagAt(lpos, "LEVL")) ++out.ExploredRegions;
                    lpos = lstart + llen;
                }
                // Count NOBJ chunks & parse Pces building records cleanly inside LVLS
                std::unordered_set<std::string> uniqueTypes;
                for (std::size_t scan = start; scan + 8 <= end; ++scan) {
                    if (data[scan] == 'N' && data[scan + 1] == 'O' && data[scan + 2] == 'B' && data[scan + 3] == 'J') {
                        const std::uint32_t nlen = u32(scan + 4);
                        if (nlen > 0 && nlen <= end - (scan + 8)) ++out.SavedObjects;
                    } else if (data[scan] == 'P' && data[scan + 1] == 'c' && data[scan + 2] == 'e' && data[scan + 3] == 's') {
                        const std::uint32_t plen = u32(scan + 4);
                        const std::size_t pstart = scan + 8;
                        if (plen <= end - pstart) {
                            const std::size_t pend = pstart + plen;
                            std::size_t cur = pstart;
                            std::size_t count = 0;
                            bool ok = true;
                            while (cur < pend && count < 100000) {
                                if (pend - cur < 8) { ok = false; break; }
                                const std::uint32_t pidId = u32(cur);
                                if (pidId == 0 || pidId > 100000000) { ok = false; break; }
                                cur += 4;
                                const auto pid = readFString(cur, pend);
                                if (pid.empty() || pend - cur < 40) { ok = false; break; }
                                cur += 36; // transform (3 doubles + 3 floats)
                                const std::uint32_t anchors = u32(cur);
                                if (anchors > 256) { ok = false; break; }
                                cur += 4;
                                for (std::uint32_t a = 0; a < anchors && cur < pend; ++a) (void)readFString(cur, pend);
                                if (pend - cur < std::size_t(anchors) * 8 + 5) { ok = false; break; }
                                cur += std::size_t(anchors) * 8 + 1;
                                const std::uint32_t links = u32(cur);
                                cur += 4;
                                if (links > 4096 || pend - cur < std::size_t(links) * 4) { ok = false; break; }
                                cur += std::size_t(links) * 4;
                                uniqueTypes.insert(pid);
                                ++count;
                            }
                            if (ok && cur == pend) {
                                out.BuildingCount = count;
                                out.UniqueBuildingTypes = uniqueTypes.size();
                            }
                        }
                    }
                }
            }
            pos = end;
        }
        out.StatsLoaded = true;
    } catch (...) {}
}

inline void InspectSpudStats(const fs::path& savPath, WorldSummary& out) {
    try {
        InspectSpudStatsFromBytes(ReadBinary(savPath), out);
    } catch (...) {}
}

inline std::vector<WorldSummary> ListWorlds(const fs::path& root) {
    std::vector<WorldSummary> out;
    if (!fs::is_directory(root)) return out;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (!entry.is_regular_file() || entry.path().extension() != L".sav") continue;
        const auto slot = WideToUtf8(entry.path().stem().wstring());
        if (!ValidSlot(slot)) continue;
        WorldSummary row;
        row.Slot = slot;
        row.MirrorFile = entry.path();
        row.Bytes = entry.file_size();
        const auto metaFile = MetaPath(root, slot);
        if (fs::is_regular_file(metaFile)) {
            try {
                const auto meta = Json::parse(ReadBinary(metaFile, 64 * 1024));
                row.LastUpdatedUtc = meta.value("lastUpdatedUtc", std::string{});
                row.LastReason = meta.value("lastReason", std::string{});
            } catch (...) {}
        }
        const auto bdir = BackupsDir(root, slot);
        if (fs::is_directory(bdir)) {
            for (const auto& b : fs::directory_iterator(bdir)) {
                if (!b.is_regular_file() || b.path().extension() != L".sav") continue;
                row.Backups.push_back({b.path(), WideToUtf8(b.path().filename().wstring()), b.file_size()});
            }
            std::sort(row.Backups.begin(), row.Backups.end(),
                [](const BackupEntry& a, const BackupEntry& b) { return a.Filename > b.Filename; });
        }
        try { row.KeptBuildings = ReadKeptBuildings(root, slot).size(); } catch (...) {}
        row.ImportQueued = fs::is_regular_file(ImportPath(root, slot));
        InspectSpudStats(entry.path(), row);
        out.push_back(std::move(row));
    }
    std::sort(out.begin(), out.end(), [](const WorldSummary& a, const WorldSummary& b) {
        return a.LastUpdatedUtc != b.LastUpdatedUtc ? a.LastUpdatedUtc > b.LastUpdatedUtc : a.Slot < b.Slot;
    });
    return out;
}

} // namespace PS::RSSavesWorldStore
