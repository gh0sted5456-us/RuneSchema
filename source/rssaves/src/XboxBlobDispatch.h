#pragma once
#include <Windows.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace j4s::xbox {
inline bool Read(const void* address, void* output, size_t size) {
    SIZE_T bytes = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), address, output, size, &bytes) && bytes == size;
}

// Verified against the Xbox GDK save thunk and Windows Gaming Runtime 10.0.26100.9656.
using SubmitBlobWrite = HRESULT (WINAPI*)(void*, void*, const char*, const uint8_t*, size_t);
using CloseUpdate = void (WINAPI*)(void*, void*);
// Commit slots, read from xgameruntime.thunks.dll 10.0.26100.7903: XGameSaveSubmitUpdate is slot 27,
// XGameSaveSubmitUpdateAsync slot 28 and XGameSaveSubmitUpdateResult slot 29, after CloseUpdate (24)
// and SubmitBlobWrite (25). Each receives the API object first, like the thunks pass it.
using SubmitUpdate = HRESULT (WINAPI*)(void*, void*);
using SubmitUpdateAsync = HRESULT (WINAPI*)(void*, void*, void*);
using SubmitUpdateResult = HRESULT (WINAPI*)(void*, void*);
using QueryApi = HRESULT (WINAPI*)(const GUID&, const GUID&, void**);
using ReleaseApi = ULONG (WINAPI*)(void*);

constexpr GUID saveApi{0x704c3f58, 0xe629, 0x4cc2, {0xb1,0x97,0x30,0x51,0x1b,0x99,0x6f,0xe2}};
constexpr GUID saveInterface{0x1bfff3af, 0xf14a, 0x40a3, {0x8e,0x35,0x9a,0xda,0x90,0x65,0x93,0xf9}};
constexpr uintptr_t expectedWrite = 0x7b380;
constexpr uintptr_t expectedClose = 0x79b90;
constexpr uintptr_t expectedRelease = 0x799e0;
constexpr DWORD runtimeSize = 0x475000;
// Gaming Runtime builds verified to have the image size above and these exact Release (slot 2), CloseUpdate
// (24) and SubmitBlobWrite (25) addresses. Windows updates the runtime on its own; an unlisted build turns
// the Game Pass save lane off (and with it RSSaves' protection of refused characters), so add each new
// build after reading its slots.
//   0x1f76b015  10.0.26100.9656
//   0x7e5622b5  10.0.26100.9681 (Gaming Services 39.119.25001.0, installed 2026-12-05; same slots and size)
constexpr DWORD knownRuntimeTimestamps[]{0x1f76b015, 0x7e5622b5};
constexpr bool KnownRuntime(DWORD timestamp) {
    for (const auto known : knownRuntimeTimestamps) if (known == timestamp) return true;
    return false;
}
// The loaded runtime's build timestamp (0 when it is not loaded), for the log line when the lane stays off.
inline DWORD RuntimeTimestamp() {
    const auto* base = reinterpret_cast<const std::byte*>(GetModuleHandleW(L"xgameruntime.dll"));
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    if (!base || !Read(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<int>(sizeof(dos)) ||
        dos.e_lfanew > 4096 || !Read(base + dos.e_lfanew, &pe, sizeof(pe)) || pe.Signature != IMAGE_NT_SIGNATURE) return 0;
    return pe.FileHeader.TimeDateStamp;
}

inline bool Install(SubmitBlobWrite replacementWrite, CloseUpdate replacementClose,
                    SubmitBlobWrite& originalWrite, CloseUpdate& originalClose) {
    const auto runtime = GetModuleHandleW(L"xgameruntime.dll");
    const auto* base = reinterpret_cast<const std::byte*>(runtime);
    if (!base) return false;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    if (!Read(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < static_cast<int>(sizeof(dos)) || dos.e_lfanew > 4096 ||
        !Read(base + dos.e_lfanew, &pe, sizeof(pe)) || pe.Signature != IMAGE_NT_SIGNATURE ||
        pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        !KnownRuntime(pe.FileHeader.TimeDateStamp) || pe.OptionalHeader.SizeOfImage != runtimeSize)
        return false;
    const auto query = reinterpret_cast<QueryApi>(GetProcAddress(runtime, "QueryApiImpl"));
    void* object = nullptr;
    if (!query || FAILED(query(saveApi, saveInterface, &object)) || !object) return false;

    void** table = nullptr;
    if (!Read(object, &table, sizeof(table)) || !table) return false;
    void* release = nullptr;
    if (!Read(table + 2, &release, sizeof(release)) || release != base + expectedRelease) return false;
    auto cleanup = std::unique_ptr<void, ReleaseApi>(object, reinterpret_cast<ReleaseApi>(release));
    void* targets[2]{};
    const auto address = reinterpret_cast<uintptr_t>(table);
    const auto image = reinterpret_cast<uintptr_t>(base);
    if (address < image || address - image > runtimeSize - 26 * sizeof(void*) ||
        !Read(table + 24, targets, sizeof(targets)) ||
        targets[0] != base + expectedClose || targets[1] != base + expectedWrite) return false;

    DWORD oldProtection = 0;
    if (!VirtualProtect(table + 24, sizeof(targets), PAGE_READWRITE, &oldProtection)) return false;
    originalClose = reinterpret_cast<CloseUpdate>(targets[0]);
    originalWrite = reinterpret_cast<SubmitBlobWrite>(targets[1]);
    const auto close = reinterpret_cast<void*>(replacementClose);
    const auto write = reinterpret_cast<void*>(replacementWrite);
    const bool closed = InterlockedCompareExchangePointer(table + 24, close, targets[0]) == targets[0];
    const bool written = closed && InterlockedCompareExchangePointer(table + 25, write, targets[1]) == targets[1];
    if (closed && !written) InterlockedCompareExchangePointer(table + 24, targets[0], close);
    DWORD discarded = 0;
    if (!VirtualProtect(table + 24, sizeof(targets), oldProtection, &discarded)) {
        if (written) {
            InterlockedCompareExchangePointer(table + 25, targets[1], write);
            InterlockedCompareExchangePointer(table + 24, targets[0], close);
        }
        return false;
    }
    return written;
}

struct CommitHooks {
    SubmitUpdate commit = nullptr;
    SubmitUpdateAsync commitAsync = nullptr;
    SubmitUpdateResult commitResult = nullptr;
    uintptr_t rva[3]{}; // where the originals live in xgameruntime.dll, for the trace log
};
// Observe-only hooks on the three commit slots of the same pinned runtime as Install. Each original
// must be code in xgameruntime.dll's executable sections. All three are replaced or none are.
inline bool InstallCommitObservers(const CommitHooks& replacement, CommitHooks& original) {
    const auto runtime = GetModuleHandleW(L"xgameruntime.dll");
    const auto* base = reinterpret_cast<const std::byte*>(runtime);
    if (!base || !replacement.commit || !replacement.commitAsync || !replacement.commitResult) return false;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    if (!Read(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < static_cast<int>(sizeof(dos)) || dos.e_lfanew > 4096 ||
        !Read(base + dos.e_lfanew, &pe, sizeof(pe)) || pe.Signature != IMAGE_NT_SIGNATURE ||
        pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        !KnownRuntime(pe.FileHeader.TimeDateStamp) || pe.OptionalHeader.SizeOfImage != runtimeSize ||
        pe.FileHeader.NumberOfSections == 0 || pe.FileHeader.NumberOfSections > 96)
        return false;
    const auto* sections = base + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + pe.FileHeader.SizeOfOptionalHeader;
    const auto executable = [&](uintptr_t rva) {
        for (WORD i = 0; i < pe.FileHeader.NumberOfSections; ++i) {
            IMAGE_SECTION_HEADER section{};
            if (!Read(sections + i * sizeof(section), &section, sizeof(section))) return false;
            const auto size = (std::max)(section.Misc.VirtualSize, section.SizeOfRawData);
            if (rva >= section.VirtualAddress && rva < section.VirtualAddress + size)
                return (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
        }
        return false;
    };
    const auto query = reinterpret_cast<QueryApi>(GetProcAddress(runtime, "QueryApiImpl"));
    void* object = nullptr;
    if (!query || FAILED(query(saveApi, saveInterface, &object)) || !object) return false;
    void** table = nullptr;
    if (!Read(object, &table, sizeof(table)) || !table) return false;
    void* release = nullptr;
    if (!Read(table + 2, &release, sizeof(release)) || release != base + expectedRelease) return false;
    auto cleanup = std::unique_ptr<void, ReleaseApi>(object, reinterpret_cast<ReleaseApi>(release));
    const auto address = reinterpret_cast<uintptr_t>(table);
    const auto image = reinterpret_cast<uintptr_t>(base);
    void* targets[3]{};
    if (address < image || address - image > runtimeSize - 30 * sizeof(void*) || !Read(table + 27, targets, sizeof(targets)))
        return false;
    for (int i = 0; i < 3; ++i) {
        const auto target = reinterpret_cast<uintptr_t>(targets[i]);
        if (target <= image || target - image >= runtimeSize || !executable(target - image)) return false;
        original.rva[i] = target - image;
    }
    void* hooks[3]{reinterpret_cast<void*>(replacement.commit), reinterpret_cast<void*>(replacement.commitAsync),
                   reinterpret_cast<void*>(replacement.commitResult)};
    DWORD oldProtection = 0;
    if (!VirtualProtect(table + 27, sizeof(targets), PAGE_READWRITE, &oldProtection)) return false;
    original.commit = reinterpret_cast<SubmitUpdate>(targets[0]);
    original.commitAsync = reinterpret_cast<SubmitUpdateAsync>(targets[1]);
    original.commitResult = reinterpret_cast<SubmitUpdateResult>(targets[2]);
    int swapped = 0;
    while (swapped < 3 && InterlockedCompareExchangePointer(table + 27 + swapped, hooks[swapped], targets[swapped]) == targets[swapped]) ++swapped;
    if (swapped != 3)
        while (swapped-- > 0) InterlockedCompareExchangePointer(table + 27 + swapped, targets[swapped], hooks[swapped]);
    DWORD discarded = 0;
    const bool restored = VirtualProtect(table + 27, sizeof(targets), oldProtection, &discarded) != 0;
    if (swapped == 3 && !restored) {
        for (int i = 2; i >= 0; --i) InterlockedCompareExchangePointer(table + 27 + i, targets[i], hooks[i]);
        return false;
    }
    return swapped == 3;
}
}
