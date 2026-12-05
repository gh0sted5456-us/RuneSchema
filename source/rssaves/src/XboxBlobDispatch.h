#pragma once
#include <Windows.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace j4s::xbox {
inline bool Read(const void* address, void* output, size_t size) {
    SIZE_T bytes = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), address, output, size, &bytes) && bytes == size;
}

// The XGameSave API object comes from xgameruntime.dll (the Windows Gaming Runtime, which Windows updates on its
// own). RSSaves does not depend on which build that is. A Game Pass game calls the save API through GDK thunks
// compiled into its executable, and those thunks call fixed vtable slots of the object returned for the
// interface GUID below; a runtime that moved a slot would break every shipped game, so the slot numbers are the
// GDK's binary contract (an incompatible interface gets a new GUID instead). RSSaves therefore hooks by slot and
// only checks that each slot it touches still points to code inside the loaded runtime: a slot that already
// points elsewhere (another hook) or at non-code is left alone and the Game Pass save lane stays off.
//
// Slots, read from xgameruntime.thunks.dll 10.0.26100.7903: Release 2, CloseUpdate 24, SubmitBlobWrite 25,
// XGameSaveSubmitUpdate 27, XGameSaveSubmitUpdateAsync 28, XGameSaveSubmitUpdateResult 29. Each receives the API
// object first, like the thunks pass it.
using SubmitBlobWrite = HRESULT (WINAPI*)(void*, void*, const char*, const uint8_t*, size_t);
using CloseUpdate = void (WINAPI*)(void*, void*);
using SubmitUpdate = HRESULT (WINAPI*)(void*, void*);
using SubmitUpdateAsync = HRESULT (WINAPI*)(void*, void*, void*);
using SubmitUpdateResult = HRESULT (WINAPI*)(void*, void*);
using QueryApi = HRESULT (WINAPI*)(const GUID&, const GUID&, void**);
using ReleaseApi = ULONG (WINAPI*)(void*);

constexpr GUID saveApi{0x704c3f58, 0xe629, 0x4cc2, {0xb1,0x97,0x30,0x51,0x1b,0x99,0x6f,0xe2}};
constexpr GUID saveInterface{0x1bfff3af, 0xf14a, 0x40a3, {0x8e,0x35,0x9a,0xda,0x90,0x65,0x93,0xf9}};
constexpr int releaseSlot = 2, closeSlot = 24, writeSlot = 25, commitSlot = 27, commitSlots = 3;

// The loaded runtime image: its bounds and which of its sections hold code.
struct Runtime {
    HMODULE module = nullptr;
    uintptr_t base = 0, size = 0;
    DWORD timestamp = 0; // reported in logs only; never used to accept or refuse a build
    std::vector<IMAGE_SECTION_HEADER> sections;

    explicit operator bool() const { return base && size; }
    bool Contains(const void* address, size_t bytes = 1) const {
        const auto value = reinterpret_cast<uintptr_t>(address);
        return value >= base && bytes <= size && value - base <= size - bytes;
    }
    bool Executable(const void* address) const {
        if (!Contains(address)) return false;
        const auto rva = reinterpret_cast<uintptr_t>(address) - base;
        for (const auto& section : sections) {
            const auto length = (std::max)(section.Misc.VirtualSize, section.SizeOfRawData);
            if (rva >= section.VirtualAddress && rva < section.VirtualAddress + static_cast<uintptr_t>(length))
                return (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
        }
        return false;
    }
    static Runtime Inspect(HMODULE module) {
        Runtime runtime;
        const auto* bytes = reinterpret_cast<const std::byte*>(module);
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 pe{};
        if (!bytes || !Read(bytes, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 4096 ||
            !Read(bytes + dos.e_lfanew, &pe, sizeof(pe)) || pe.Signature != IMAGE_NT_SIGNATURE ||
            pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || !pe.OptionalHeader.SizeOfImage ||
            pe.FileHeader.NumberOfSections == 0 || pe.FileHeader.NumberOfSections > 96)
            return runtime;
        std::vector<IMAGE_SECTION_HEADER> sections(pe.FileHeader.NumberOfSections);
        const auto* table = bytes + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + pe.FileHeader.SizeOfOptionalHeader;
        if (!Read(table, sections.data(), sections.size() * sizeof(IMAGE_SECTION_HEADER))) return runtime;
        runtime.module = module;
        runtime.base = reinterpret_cast<uintptr_t>(module);
        runtime.size = pe.OptionalHeader.SizeOfImage;
        runtime.timestamp = pe.FileHeader.TimeDateStamp;
        runtime.sections = std::move(sections);
        return runtime;
    }
    static Runtime Loaded() { return Inspect(GetModuleHandleW(L"xgameruntime.dll")); }
};

// The loaded runtime's build timestamp (0 when it is not loaded), for log lines.
inline DWORD RuntimeTimestamp() { return Runtime::Loaded().timestamp; }

// A save API object whose vtable lives in the runtime and whose Release slot is runtime code. Released on scope exit.
struct SaveApi {
    void* object = nullptr;
    void** table = nullptr;
    ReleaseApi release = nullptr;
    SaveApi() = default;
    SaveApi(const SaveApi&) = delete;
    SaveApi& operator=(const SaveApi&) = delete;
    ~SaveApi() { if (object && release) release(object); }
    // Opens the object and checks every slot up to lastSlot can be read inside the runtime image.
    bool Open(const Runtime& runtime, int lastSlot) {
        if (!runtime) return false;
        const auto query = reinterpret_cast<QueryApi>(GetProcAddress(runtime.module, "QueryApiImpl"));
        void* opened = nullptr;
        if (!query || FAILED(query(saveApi, saveInterface, &opened)) || !opened) return false;
        void** vtable = nullptr;
        void* releaseTarget = nullptr;
        if (!Read(opened, &vtable, sizeof(vtable)) || !runtime.Contains(vtable, (lastSlot + 1) * sizeof(void*)) ||
            !Read(vtable + releaseSlot, &releaseTarget, sizeof(releaseTarget)) || !runtime.Executable(releaseTarget))
            return false; // Without a trusted Release the object is left unreleased rather than called through.
        object = opened;
        table = vtable;
        release = reinterpret_cast<ReleaseApi>(releaseTarget);
        return true;
    }
    // Reads count consecutive slots and requires each to point to code inside the runtime.
    bool Slots(const Runtime& runtime, int first, int count, void** targets) const {
        if (!table || !Read(table + first, targets, count * sizeof(void*))) return false;
        for (int i = 0; i < count; ++i) if (!runtime.Executable(targets[i])) return false;
        return true;
    }
};

// Swaps count consecutive slots from originals to hooks: all of them or none.
inline bool SwapSlots(void** table, int first, int count, void* const* originals, void* const* hooks) {
    const auto span = count * sizeof(void*);
    DWORD oldProtection = 0;
    if (!VirtualProtect(table + first, span, PAGE_READWRITE, &oldProtection)) return false;
    int swapped = 0;
    while (swapped < count && InterlockedCompareExchangePointer(table + first + swapped, hooks[swapped], originals[swapped]) == originals[swapped])
        ++swapped;
    if (swapped != count)
        while (swapped-- > 0) InterlockedCompareExchangePointer(table + first + swapped, originals[swapped], hooks[swapped]);
    DWORD discarded = 0;
    const bool restored = VirtualProtect(table + first, span, oldProtection, &discarded) != 0;
    if (swapped == count && !restored) {
        for (int i = count - 1; i >= 0; --i) InterlockedCompareExchangePointer(table + first + i, originals[i], hooks[i]);
        return false;
    }
    return swapped == count;
}

inline bool Install(SubmitBlobWrite replacementWrite, CloseUpdate replacementClose,
                    SubmitBlobWrite& originalWrite, CloseUpdate& originalClose) {
    if (!replacementWrite || !replacementClose) return false;
    const auto runtime = Runtime::Loaded();
    SaveApi api;
    void* targets[2]{}; // CloseUpdate (24), SubmitBlobWrite (25)
    if (!api.Open(runtime, writeSlot) || !api.Slots(runtime, closeSlot, 2, targets)) return false;
    void* hooks[2]{reinterpret_cast<void*>(replacementClose), reinterpret_cast<void*>(replacementWrite)};
    originalClose = reinterpret_cast<CloseUpdate>(targets[0]);
    originalWrite = reinterpret_cast<SubmitBlobWrite>(targets[1]);
    return SwapSlots(api.table, closeSlot, 2, targets, hooks);
}

struct CommitHooks {
    SubmitUpdate commit = nullptr;
    SubmitUpdateAsync commitAsync = nullptr;
    SubmitUpdateResult commitResult = nullptr;
    uintptr_t rva[3]{}; // where the originals live in xgameruntime.dll, for the trace log
};
// Observe-only hooks on the three commit slots. Each original must be code in the runtime. All three are
// replaced or none are.
inline bool InstallCommitObservers(const CommitHooks& replacement, CommitHooks& original) {
    if (!replacement.commit || !replacement.commitAsync || !replacement.commitResult) return false;
    const auto runtime = Runtime::Loaded();
    SaveApi api;
    void* targets[commitSlots]{};
    if (!api.Open(runtime, commitSlot + commitSlots - 1) || !api.Slots(runtime, commitSlot, commitSlots, targets)) return false;
    for (int i = 0; i < commitSlots; ++i) original.rva[i] = reinterpret_cast<uintptr_t>(targets[i]) - runtime.base;
    void* hooks[commitSlots]{reinterpret_cast<void*>(replacement.commit), reinterpret_cast<void*>(replacement.commitAsync),
                             reinterpret_cast<void*>(replacement.commitResult)};
    original.commit = reinterpret_cast<SubmitUpdate>(targets[0]);
    original.commitAsync = reinterpret_cast<SubmitUpdateAsync>(targets[1]);
    original.commitResult = reinterpret_cast<SubmitUpdateResult>(targets[2]);
    return SwapSlots(api.table, commitSlot, commitSlots, targets, hooks);
}
}
