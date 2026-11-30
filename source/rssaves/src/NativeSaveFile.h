#pragma once
#include "NativeSaveJson.h"
#include <Windows.h>
#include <objbase.h>
#include <filesystem>

namespace saves::native {
namespace fs = std::filesystem;

struct File {
    HANDLE handle;
    ~File() { if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    File(HANDLE value) : handle(value) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};

inline File OpenSlot(const fs::path& path) {
    return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                       nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
}

inline std::string ReadSlot(const File& file) {
    BY_HANDLE_FILE_INFORMATION info{};
    Require(GetFileInformationByHandle(file.handle, &info) && info.nNumberOfLinks == 1 &&
            !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
            !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow <= maxDocument,
            "save file unavailable, redirected, or too large");
    std::string bytes(info.nFileSizeLow, '\0');
    DWORD got = 0;
    Require(ReadFile(file.handle, bytes.data(), info.nFileSizeLow, &got, nullptr) && got == bytes.size(),
            "could not read complete save file");
    return bytes;
}

enum class PublishMode { Create, Replace, Upsert };

inline void Publish(const fs::path& target, std::string_view bytes, PublishMode mode) {
    GUID nonce{};
    wchar_t suffix[39]{};
    Require(SUCCEEDED(CoCreateGuid(&nonce)) && StringFromGUID2(nonce, suffix, 39), "cannot create staging name");
    auto staging = target;
    staging += suffix;
    staging += L".tmp";
    bool created = false;
    try {
        {
            File file = CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            Require(file.handle != INVALID_HANDLE_VALUE, "cannot stage save file");
            created = true;
            DWORD written = 0;
            Require(WriteFile(file.handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                    written == bytes.size() && FlushFileBuffers(file.handle), "cannot flush staged save file");
        }
        const BOOL moved = mode == PublishMode::Replace
            ? ReplaceFileW(target.c_str(), staging.c_str(), nullptr, 0, nullptr, nullptr)
            : MoveFileExW(staging.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH |
                          (mode == PublishMode::Upsert ? MOVEFILE_REPLACE_EXISTING : 0));
        Require(moved != FALSE, "cannot publish staged save file");
    } catch (...) {
        if (created) DeleteFileW(staging.c_str());
        throw;
    }
}

inline void MirrorPortable(const fs::path& modRoot, std::string_view bytes, const Document& current,
                           bool followFolderLink = false, const fs::path& nativeSteam = {}) {
    const auto folder = modRoot / L"saves";
    if (!fs::exists(folder)) fs::create_directory(folder);
    // Keep the directory in place until the atomic write finishes.
    File directory = CreateFileW(folder.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS |
                                 (followFolderLink ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    Require(GetFileInformationByHandle(directory.handle, &info) &&
            (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT), "portable saves folder redirected");
    auto destination = folder;
    if (followFolderLink) {
        std::wstring resolved(32768, L'\0');
        const auto count = GetFinalPathNameByHandleW(directory.handle, resolved.data(),
                                                    static_cast<DWORD>(resolved.size()), FILE_NAME_NORMALIZED);
        Require(count && count < resolved.size(), "cannot resolve the linked portable saves folder");
        resolved.resize(count);
        destination = resolved;
        Require(nativeSteam.empty() || !fs::exists(nativeSteam) || !fs::equivalent(destination, nativeSteam),
                "portable saves cannot point at Steam's live character folder");
    }
    File mutex = CreateMutexW(nullptr, FALSE, L"Local\\J4SSaves.PortableJson");
    Require(mutex.handle != nullptr, "cannot open the portable save lock");
    const auto wait = WaitForSingleObject(mutex.handle, 0);
    if (wait == WAIT_TIMEOUT) return;
    Require(wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED, "cannot lock the portable save folder");
    const auto unlock = std::unique_ptr<void, decltype([](void* handle) { ReleaseMutex(handle); })>(mutex.handle);
    const auto path = destination / fs::u8path(current.guid + ".json");
    const auto file = OpenSlot(path);
    if (file.handle == INVALID_HANDLE_VALUE) {
        Require(GetLastError() == ERROR_FILE_NOT_FOUND, "cannot open portable save");
        Publish(path, bytes, PublishMode::Create);
        return;
    }
    const auto previous = ReadSlot(file);
    if (previous == bytes) return;
    const auto old = Inspect(previous);
    Require(old.guid == current.guid, "portable save has a different GUID");
    if (old.generation > current.generation) return;
    Require(old.generation < current.generation, "portable save has a conflicting copy at this generation");
    Publish(path, bytes, PublishMode::Replace);
}

inline const fs::path& PortableModRoot() {
    static const auto root = [] {
        HMODULE module = nullptr;
        Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                  GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(&PortableModRoot), &module) != FALSE,
                "cannot locate the RSSaves data folder");
        wchar_t path[32768]{};
        const auto count = GetModuleFileNameW(module, path, _countof(path));
        Require(count && count < _countof(path), "cannot locate the RSSaves data folder");
        return fs::path(path).parent_path().parent_path();
    }();
    return root;
}
}
