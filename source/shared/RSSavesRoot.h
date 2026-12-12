#pragma once
// Canonical RSSaves AppData location (%LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves)
// with automatic one-time migration from legacy %LOCALAPPDATA%\J4SSaves and an NTFS
// directory junction at %LOCALAPPDATA%\J4SSaves -> %LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves
// for seamless backward compatibility with older mods and scripts.
// Pure Win32 + STL header (no SQLite or UE4SS dependencies).

#include <Windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <winioctl.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>
#include "Core/RuneSchemaDataRoot.h"

namespace PS::RSSavesRoot {
namespace fs = std::filesystem;

inline fs::path LocalAppDataDir() {
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (length != 0) {
        std::wstring value(length, L'\0');
        const DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), length);
        if (copied > 0 && copied < length) {
            value.resize(copied);
            fs::path local(value);
            if (local.is_absolute()) return local;
        }
    }
    PWSTR appData = nullptr;
    fs::path root;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &appData)) && appData) {
        root = fs::path(appData);
    }
    if (appData) CoTaskMemFree(appData);
    return root;
}

inline fs::path CanonicalDir(const fs::path& localAppData) {
    return localAppData.empty() ? fs::path{} : (localAppData / L"RSDragonwilds" / L"RuneSchema" / L"RSSaves");
}

inline fs::path LegacyDir(const fs::path& localAppData) {
    return localAppData.empty() ? fs::path{} : (localAppData / L"J4SSaves");
}

inline bool IsReparsePoint(const fs::path& p) noexcept {
    const DWORD attr = GetFileAttributesW(p.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

inline bool IsPlainDirectory(const fs::path& p) noexcept {
    const DWORD attr = GetFileAttributesW(p.c_str());
    return attr != INVALID_FILE_ATTRIBUTES
        && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0
        && (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

// Creates an NTFS directory junction at `linkPath` pointing to `targetPath` (no admin rights required).
inline bool CreateDirectoryJunction(const fs::path& linkPath, const fs::path& targetPath) noexcept {
    try {
        std::error_code ec;
        std::wstring target = fs::weakly_canonical(targetPath, ec).wstring();
        if (ec || target.empty()) target = fs::absolute(targetPath, ec).wstring();
        if (target.empty()) return false;
        while (target.size() > 3 && (target.back() == L'\\' || target.back() == L'/')) target.pop_back();

        const std::wstring substitute = L"\\??\\" + target;
        const std::wstring& printName = target;

        const WORD subBytes = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
        const WORD printBytes = static_cast<WORD>(printName.size() * sizeof(wchar_t));
        const WORD dataLen = static_cast<WORD>(8 + subBytes + sizeof(wchar_t) + printBytes + sizeof(wchar_t));

        std::vector<std::uint8_t> buf(8 + dataLen, 0);
        const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        std::memcpy(buf.data() + 0, &tag, 4);
        std::memcpy(buf.data() + 4, &dataLen, 2);
        const WORD reserved = 0;
        std::memcpy(buf.data() + 6, &reserved, 2);
        const WORD subOffset = 0;
        const WORD printOffset = static_cast<WORD>(subBytes + sizeof(wchar_t));
        std::memcpy(buf.data() + 8, &subOffset, 2);
        std::memcpy(buf.data() + 10, &subBytes, 2);
        std::memcpy(buf.data() + 12, &printOffset, 2);
        std::memcpy(buf.data() + 14, &printBytes, 2);
        std::memcpy(buf.data() + 16 + subOffset, substitute.data(), subBytes);
        std::memcpy(buf.data() + 16 + printOffset, printName.data(), printBytes);

        if (!CreateDirectoryW(linkPath.c_str(), nullptr)) {
            if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
        }
        HANDLE h = CreateFileW(linkPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            RemoveDirectoryW(linkPath.c_str());
            return false;
        }
        DWORD returned = 0;
        const BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf.data(),
            static_cast<DWORD>(buf.size()), nullptr, 0, &returned, nullptr);
        CloseHandle(h);
        if (!ok) {
            RemoveDirectoryW(linkPath.c_str());
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

inline void MergeDirectoryBestEffort(const fs::path& src, const fs::path& dst) noexcept {
    std::error_code ec;
    fs::create_directories(dst, ec);
    for (const auto& entry : fs::directory_iterator(src, ec)) {
        const auto target = dst / entry.path().filename();
        if (entry.is_directory(ec) && !entry.is_symlink(ec)) {
            MergeDirectoryBestEffort(entry.path(), target);
            fs::remove(entry.path(), ec);
        } else {
            if (!fs::exists(target, ec)) {
                MoveFileExW(entry.path().c_str(), target.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH);
            }
        }
    }
}

inline void MigrateDatabaseFileName(const fs::path& rssavesDir) noexcept {
    try {
        std::error_code ec;
        const auto oldDb = rssavesDir / L"J4SSaves.sqlite3";
        const auto newDb = rssavesDir / L"RSSaves.sqlite3";
        if (fs::is_regular_file(oldDb, ec) && !fs::exists(newDb, ec)) {
            if (MoveFileExW(oldDb.c_str(), newDb.c_str(), MOVEFILE_WRITE_THROUGH)) {
                for (const auto* suffix : {L"-wal", L"-shm", L"-journal"}) {
                    const auto oldSide = fs::path(oldDb.wstring() + suffix);
                    const auto newSide = fs::path(newDb.wstring() + suffix);
                    if (fs::is_regular_file(oldSide, ec) && !fs::exists(newSide, ec)) {
                        MoveFileExW(oldSide.c_str(), newSide.c_str(), MOVEFILE_WRITE_THROUGH);
                    }
                }
            }
        }
    } catch (...) {}
}

// Ensures %LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves exists, migrates any legacy
// %LOCALAPPDATA%\J4SSaves folder into it, renames J4SSaves.sqlite3 -> RSSaves.sqlite3,
// and creates the NTFS junction %LOCALAPPDATA%\J4SSaves -> RSSaves for backward compatibility.
// Safe to call repeatedly; if a legacy folder is locked by a running process, falls back cleanly.
inline fs::path EnsureLayout(const fs::path& localAppData, bool createIfMissing = true) noexcept {
    if (localAppData.empty()) return {};
    const auto target = CanonicalDir(localAppData);
    const auto legacy = LegacyDir(localAppData);
    std::error_code ec;

    if (IsPlainDirectory(legacy)) {
        fs::create_directories(target.parent_path(), ec);
        if (!fs::exists(target, ec)) {
            // Instant atomic move on same volume when unlocked
            if (!MoveFileExW(legacy.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
                // Locked by another process: best-effort merge or keep using legacy until next restart
                MergeDirectoryBestEffort(legacy, target);
                RemoveDirectoryW(legacy.c_str());
            }
        } else {
            MergeDirectoryBestEffort(legacy, target);
            RemoveDirectoryW(legacy.c_str());
        }
    }

    if (createIfMissing || fs::exists(target, ec)) {
        fs::create_directories(target, ec);
    }

    // Create backward-compatibility junction at %LOCALAPPDATA%\J4SSaves -> RuneSchema\RSSaves
    if (fs::is_directory(target, ec) && !fs::exists(legacy, ec) && !IsReparsePoint(legacy)) {
        (void)CreateDirectoryJunction(legacy, target);
    }

    if (fs::is_directory(target, ec)) {
        MigrateDatabaseFileName(target);
        return target;
    }
    if (IsPlainDirectory(legacy)) {
        MigrateDatabaseFileName(legacy);
        return legacy;
    }
    return target;
}

inline fs::path Root(bool createIfMissing = true) noexcept {
    // A server owns its own database; never migrate or fall back to a player's AppData.
    try{if(!ServerPaths::Runtime().empty()){
        const auto target=RuneSchemaData::Directory()/L"RSSaves";RuneSchemaData::Safe(target);std::error_code error;
        if(createIfMissing){fs::create_directories(target,error);if(error)return {};MigrateDatabaseFileName(target);}
        return target;
    }}catch(...){return {};}
    static std::mutex mu;
    static fs::path cachedLocal;
    static fs::path cachedRoot;
    static bool cachedCreated = false;
    std::lock_guard lock(mu);
    const auto local = LocalAppDataDir();
    if (!cachedRoot.empty() && local == cachedLocal && (!createIfMissing || cachedCreated)) {
        std::error_code ec;
        if (!createIfMissing || fs::is_directory(cachedRoot, ec)) return cachedRoot;
    }
    cachedLocal = local;
    cachedRoot = EnsureLayout(local, createIfMissing);
    cachedCreated = createIfMissing;
    return cachedRoot;
}

// Resolves the SQLite database path inside an RSSaves root (prefers RSSaves.sqlite3,
// auto-migrates or falls back to J4SSaves.sqlite3 if present).
inline fs::path DatabaseFile(const fs::path& rssavesDir) {
    if (rssavesDir.empty()) return {};
    MigrateDatabaseFileName(rssavesDir);
    std::error_code ec;
    const auto newDb = rssavesDir / L"RSSaves.sqlite3";
    const auto oldDb = rssavesDir / L"J4SSaves.sqlite3";
    if (fs::is_regular_file(newDb, ec)) return newDb;
    if (fs::is_regular_file(oldDb, ec)) return oldDb;
    return newDb;
}

// Resolves the local RSDragonwilds SaveCharacters folder from either an RSSaves root or LOCALAPPDATA.
inline fs::path LocalSaveCharactersDir(const fs::path& rssavesRoot = {}) {
    if(!ServerPaths::Runtime().empty())return RuneSchemaData::GameSavedDirectory()/L"SaveCharacters";
    // Prefer direct LOCALAPPDATA lookup; if caller passed an isolated test root, check its siblings too.
    if (!rssavesRoot.empty()) {
        std::error_code ec;
        // Case 1: <local>/RSDragonwilds/RuneSchema/RSSaves -> parent().parent() is <local>/RSDragonwilds
        const auto p2 = rssavesRoot.parent_path().parent_path() / L"Saved" / L"SaveCharacters";
        if (fs::is_directory(p2, ec)) return p2;
        // Case 2: <local>/J4SSaves -> parent() / RSDragonwilds / Saved / SaveCharacters
        const auto p1 = rssavesRoot.parent_path() / L"RSDragonwilds" / L"Saved" / L"SaveCharacters";
        if (fs::is_directory(p1, ec)) return p1;
    }
    const auto local = LocalAppDataDir();
    return local.empty() ? fs::path{} : (local / L"RSDragonwilds" / L"Saved" / L"SaveCharacters");
}

} // namespace PS::RSSavesRoot
