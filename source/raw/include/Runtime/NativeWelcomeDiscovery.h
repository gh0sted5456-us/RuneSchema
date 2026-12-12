#pragma once
#include "Core/NativeWelcomeLayout.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include "Runtime/Storefront.h"
#include <cstring>

namespace PS::NativeWelcomeDiscovery {
using NativeWelcomeLayout::Lane;
inline Lane DetectLane(const Storefront::Detection& value) {
    if ((value.SteamLauncher && value.EpicLauncher)
        || (value.Value != Storefront::Kind::SteamEpic && (value.SteamLauncher || value.EpicLauncher))) return Lane::Unknown;
    if (value.DedicatedServer)
        return value.Value == Storefront::Kind::SteamEpic && !value.HasPackageIdentity
            && !value.SteamLauncher && !value.EpicLauncher ? Lane::DedicatedServer : Lane::Unknown;
    if (value.Value == Storefront::Kind::SteamEpic)
        return value.HasPackageIdentity ? Lane::Unknown : Lane::SteamClient;
    return value.Value == Storefront::Kind::GamePass ? Lane::GamePassClient : Lane::Unknown;
}
struct Result { std::size_t Offset; std::uint32_t CallsiteRva; bool Fallback; std::uint32_t Stamp,ImageSize,FunctionBegin=0,FunctionEnd=0; };
inline Result ResolveImage(const unsigned char* base, Lane lane) {
    using NetworkIdentitySync::Require;
    const auto expected = NativeWelcomeLayout::CodeFor(lane);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    std::vector<std::pair<std::size_t,std::size_t>> checkedSections;
    const auto readable = [&](std::size_t rva, std::size_t count) {
        if (!address || rva > UINTPTR_MAX - address || count > UINTPTR_MAX - address - rva) return false;
        for (const auto& [start, size] : checkedSections)
            if (rva >= start && rva - start < size && count <= size - (rva - start)) return true;
        return NativeExecutableDiscovery::Readable(reinterpret_cast<const void*>(address + rva), count);
    };
    IMAGE_DOS_HEADER dos{};
    Require(readable(0, sizeof(dos)), "Native welcome DOS header is unreadable");
    std::memcpy(&dos, base, sizeof(dos));
    Require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= sizeof(dos) && dos.e_lfanew <= 4096,
        "Native welcome DOS header is invalid");
    IMAGE_NT_HEADERS64 nt{};
    Require(readable(dos.e_lfanew, sizeof(nt)), "Native welcome PE header is unreadable");
    std::memcpy(&nt, base + dos.e_lfanew, sizeof(nt));
    Require(nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
        && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC
        && nt.FileHeader.SizeOfOptionalHeader == sizeof(IMAGE_OPTIONAL_HEADER64)
        && nt.FileHeader.NumberOfSections && nt.FileHeader.NumberOfSections <= 96,
        "Native welcome PE header is invalid");
    const auto imageSize = nt.OptionalHeader.SizeOfImage;
    const auto headers = nt.OptionalHeader.SizeOfHeaders;
    const auto sectionTable = static_cast<std::size_t>(dos.e_lfanew) + sizeof(nt);
    const auto sectionBytes = nt.FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER);
    Require(imageSize && imageSize <= 512 * 1024 * 1024 && imageSize <= UINTPTR_MAX - address
        && headers <= imageSize && sectionTable <= headers && sectionBytes <= headers - sectionTable
        && readable(0, headers), "Native welcome image/header bounds are invalid");
    const auto within = [&](std::uint32_t rva, std::size_t count) {
        return rva < imageSize && count && count <= imageSize - rva;
    };
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    std::memcpy(sections.data(), base + sectionTable, sectionBytes);
    const auto extent = [](const IMAGE_SECTION_HEADER& s) { return (std::max)(s.Misc.VirtualSize, s.SizeOfRawData); };
    const auto executable = [](const IMAGE_SECTION_HEADER& s) {
        return (s.Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_WRITE))
            == (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE);
    };
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto& s = sections[i]; const auto size = extent(s);
        Require(size && s.VirtualAddress >= headers && within(s.VirtualAddress, size),
            "Native welcome section bounds are invalid");
        for (std::size_t j = 0; j < i; ++j)
            Require(s.VirtualAddress >= sections[j].VirtualAddress + extent(sections[j])
                || sections[j].VirtualAddress >= s.VirtualAddress + size, "Native welcome sections overlap");
    }
    // Prove whole-section readability once; the loaded executable's sections remain mapped during startup.
    for (const auto& s : sections) {
        const auto permissions = s.Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE);
        if (!executable(s) && permissions != IMAGE_SCN_MEM_READ) continue;
        const auto size = extent(s);
        Require(NativeExecutableDiscovery::Readable(base + s.VirtualAddress, size), "Native welcome code/metadata section is unreadable");
        checkedSections.emplace_back(s.VirtualAddress, size);
    }
    const auto covered = [&](std::uint32_t rva, std::size_t count, bool code) {
        if (!within(rva, count)) return false;
        for (const auto& s : sections) {
            const bool eligible = code ? executable(s)
                : (s.Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE)) == IMAGE_SCN_MEM_READ;
            if (eligible && rva >= s.VirtualAddress && rva - s.VirtualAddress < extent(s)
                && count <= extent(s) - (rva - s.VirtualAddress)) return readable(rva, count);
        }
        return false;
    };
    if (const auto* site = NativeWelcomeLayout::Known(nt.FileHeader.TimeDateStamp, imageSize)) {
        Require(site->Role == lane, "Native welcome known profile has the wrong executable role");
        Require(covered(site->Address, site->Code.size(), true), "Native welcome known call site is outside readable executable code");
        return {NativeWelcomeLayout::Verify({base + site->Address, site->Code.size()}, site->Code), site->Address, false, nt.FileHeader.TimeDateStamp, imageSize};
    }

    // Count every exact code occurrence before consulting .pdata: uncontained duplicates are ambiguous too.
    std::optional<std::uint32_t> match;
    for (const auto& s : sections) {
        if (!executable(s)) continue;
        const auto size = extent(s);
        Require(readable(s.VirtualAddress, size), "Native welcome executable section is unreadable");
        if (size < expected.size()) continue;
        const auto* first = base + s.VirtualAddress;
        const auto* end = first + size;
        const auto* found = std::search(first, end, expected.begin(), expected.end());
        if (found == end) continue;
        Require(!match && std::search(found + 1, end, expected.begin(), expected.end()) == end,
            "Native welcome call site is ambiguous");
        match = static_cast<std::uint32_t>(found - base);
    }
    Require(match.has_value(), "Native welcome exact call site was not found");
    Require(nt.OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_EXCEPTION
        && nt.OptionalHeader.NumberOfRvaAndSizes <= IMAGE_NUMBEROF_DIRECTORY_ENTRIES,
        "Native welcome exception directory is missing or invalid");
    const auto& directory = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    Require(directory.VirtualAddress % 4 == 0 && directory.Size % sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY) == 0
        && covered(directory.VirtualAddress, directory.Size, false), "Native welcome exception table bounds are invalid");
    std::uint32_t previousEnd = 0;
    std::size_t containing = 0;
    std::uint32_t functionBegin=0,functionEnd=0;
    for (std::size_t offset = 0; offset < directory.Size; offset += sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY)) {
        IMAGE_RUNTIME_FUNCTION_ENTRY entry{};
        std::memcpy(&entry, base + directory.VirtualAddress + offset, sizeof(entry));
        Require(entry.BeginAddress < entry.EndAddress && entry.BeginAddress >= previousEnd
            && covered(entry.BeginAddress, entry.EndAddress - entry.BeginAddress, true),
            "Native welcome runtime-function ranges are malformed or overlap");
        previousEnd = entry.EndAddress;
        Require(entry.UnwindData % 4 == 0 && covered(entry.UnwindData, 4, false), "Native welcome unwind header is invalid");
        const auto* unwind = base + entry.UnwindData;
        const auto flags = unwind[0] >> 3;
        const auto unwindSize = (4 + 2 * static_cast<std::size_t>(unwind[2]) + 3) & ~std::size_t{3};
        const std::size_t tail = flags & 4 ? sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY) : flags & 3 ? sizeof(DWORD) : 0;
        Require((unwind[0] & 7) == 1 && flags <= 4 && (!(flags & 4) || !(flags & 3))
            && (unwind[3] & 15 || !(unwind[3] >> 4)) && covered(entry.UnwindData, unwindSize + tail, false)
            && (entry.UnwindData >= directory.VirtualAddress + directory.Size
                || entry.UnwindData + unwindSize + tail <= directory.VirtualAddress), "Native welcome unwind metadata is malformed");
        if (*match >= entry.BeginAddress && *match < entry.EndAddress) {
            Require(expected.size() <= entry.EndAddress - *match, "Native welcome call site crosses its containing function");
            functionBegin=entry.BeginAddress;functionEnd=entry.EndAddress;
            ++containing;
        }
    }
    Require(containing == 1, "Native welcome call site needs exactly one containing runtime function");
    // shortcut: exact bytes and unwind containment prove only the local call contract; re-audit disassembly for semantic ABI changes.
    return {NativeWelcomeLayout::Verify({base + *match, expected.size()}, expected), *match, true, nt.FileHeader.TimeDateStamp, imageSize, functionBegin, functionEnd};
}
}
