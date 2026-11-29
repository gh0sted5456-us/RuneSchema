#pragma once
#include <Windows.h>
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace j4s::steam {
template<typename Fn>
bool InstallImport(HMODULE image, const char* name, Fn replacement, Fn& original) {
    const auto* bytes = reinterpret_cast<const std::byte*>(image);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 4096) return false;
    const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(bytes + dos->e_lfanew);
    if (pe->Signature != IMAGE_NT_SIGNATURE || pe->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    const auto size = pe->OptionalHeader.SizeOfImage;
    const auto imports = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress >= size || imports.Size > size - imports.VirtualAddress) return false;
    const auto* descriptors = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(bytes + imports.VirtualAddress);
    for (size_t i = 0; i < imports.Size / sizeof(*descriptors) && descriptors[i].Name; ++i) {
        const auto& d = descriptors[i];
        if (!d.OriginalFirstThunk || !d.FirstThunk || d.OriginalFirstThunk >= size || d.FirstThunk >= size) continue;
        const auto* keys = reinterpret_cast<const IMAGE_THUNK_DATA64*>(bytes + d.OriginalFirstThunk);
        auto* entries = reinterpret_cast<IMAGE_THUNK_DATA64*>(const_cast<std::byte*>(bytes) + d.FirstThunk);
        const auto maxKeys = (size - std::max(d.FirstThunk, d.OriginalFirstThunk)) / sizeof(*keys);
        for (size_t j = 0; j < maxKeys && keys[j].u1.AddressOfData; ++j) {
            const auto address = keys[j].u1.AddressOfData;
            if (IMAGE_SNAP_BY_ORDINAL64(address) || address > size - 2 - std::strlen(name) - 1) continue;
            const auto* imported = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(bytes + address);
            if (std::strncmp(reinterpret_cast<const char*>(imported->Name), name, std::strlen(name) + 1)) continue;
            auto** slot = reinterpret_cast<void**>(&entries[j].u1.Function);
            DWORD old = 0;
            if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;

            auto* target = *slot;
            original = reinterpret_cast<Fn>(target);
            const bool installed = target && InterlockedCompareExchangePointer(
                slot, reinterpret_cast<void*>(replacement), target) == target;
            DWORD ignored = 0;
            VirtualProtect(slot, sizeof(void*), old, &ignored);
            return installed;
        }
    }
    return false;
}
}
