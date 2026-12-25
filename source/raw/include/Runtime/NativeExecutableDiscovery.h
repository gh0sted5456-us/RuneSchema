#pragma once
#include <Windows.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include "Core/NativeFunctionDiscovery.h"
namespace PS::NativeExecutableDiscovery {
inline bool Readable(const void* value,size_t length) {
    auto address=reinterpret_cast<uintptr_t>(value);
    if(!address||length>SIZE_MAX-address)return false;
    const auto end=address+length;
    while(address<end) {
        MEMORY_BASIC_INFORMATION page{};
        if(!VirtualQuery(reinterpret_cast<void*>(address),&page,sizeof(page))||page.State!=MEM_COMMIT
            ||(page.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
        const auto next=reinterpret_cast<uintptr_t>(page.BaseAddress)+page.RegionSize;
        if(next<=address)return false;address=next;
    }
    return true;
}
namespace Detail {
struct MainImageIndex {
    const std::uint8_t* Base = nullptr;
    std::vector<NativeFunctionDiscovery::Region> Regions;
    struct EntryRef { std::uint32_t Rva; std::uint32_t RegionIndex; std::uint32_t Offset; };
    std::array<std::vector<EntryRef>, 256> Buckets;
    bool Valid = false;
};
inline const MainImageIndex& GetMainImageIndex() noexcept {
    static MainImageIndex index;
    static std::once_flag once;
    std::call_once(once, []() noexcept {
        try {
            const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
            if (!base || !Readable(base, sizeof(IMAGE_DOS_HEADER))) return;
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096) return;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
            if (!Readable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE
                || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64
                || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC
                || nt->OptionalHeader.SizeOfImage > 512 * 1024 * 1024
                || nt->FileHeader.NumberOfSections > 96
                || nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXCEPTION) return;
            const auto imageSize = nt->OptionalHeader.SizeOfImage;
            const auto within = [&](std::uint32_t rva, size_t count) {
                return rva < imageSize && count <= imageSize - rva && Readable(base + rva, count);
            };
            const auto& exception = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
            if (exception.Size % sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY)
                || !within(exception.VirtualAddress, exception.Size)) return;
            const auto* table = reinterpret_cast<const IMAGE_RUNTIME_FUNCTION_ENTRY*>(base + exception.VirtualAddress);
            const size_t entryCount = exception.Size / sizeof(*table);
            std::vector<std::uint32_t> entries;
            entries.reserve(entryCount);
            for (size_t i = 0; i < entryCount; ++i) {
                if (table[i].BeginAddress >= table[i].EndAddress || table[i].EndAddress > imageSize) return;
                entries.push_back(table[i].BeginAddress);
            }
            if (!std::is_sorted(entries.begin(), entries.end())) return;
            const auto* sections = IMAGE_FIRST_SECTION(nt);
            if (!Readable(sections, nt->FileHeader.NumberOfSections * sizeof(*sections))) return;
            for (size_t i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
                const auto& section = sections[i];
                if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE)
                    || (section.Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
                if (!within(section.VirtualAddress, section.Misc.VirtualSize)) return;
                index.Regions.push_back({section.VirtualAddress, {base + section.VirtualAddress, section.Misc.VirtualSize}});
            }
            // Index deduplicated unwind entries once by their first opcode byte so every Resolve()
            // call only inspects matching prologues without re-parsing .pdata or re-scanning .text.
            for (std::uint32_t r = 0; r < static_cast<std::uint32_t>(index.Regions.size()); ++r) {
                const auto& region = index.Regions[r];
                const auto first = std::lower_bound(entries.begin(), entries.end(), region.Rva);
                for (auto it = first; it != entries.end(); ++it) {
                    const auto offset = static_cast<size_t>(*it - region.Rva);
                    if (offset >= region.Bytes.size()) break;
                    if (it != first && *it == it[-1]) continue;
                    const auto b0 = region.Bytes[offset];
                    index.Buckets[b0].push_back({*it, r, static_cast<std::uint32_t>(offset)});
                }
            }
            index.Base = base;
            index.Valid = true;
        } catch (...) {
            index.Valid = false;
        }
    });
    return index;
}

inline std::uint64_t HashSignature(std::string_view signature) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : signature) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

struct RvaCacheStore {
    std::mutex Mutex;
    bool Loaded = false;
    std::uint32_t Stamp = 0;
    std::uint32_t ImageSize = 0;
    std::filesystem::path Path;
    std::unordered_map<std::uint64_t, std::uint32_t> Entries;
};

inline RvaCacheStore& GetRvaCache() noexcept {
    static RvaCacheStore store;
    return store;
}

inline std::filesystem::path ComputeRvaCachePath(std::uint32_t stamp, std::uint32_t imageSize) {
    wchar_t exeBuf[MAX_PATH * 2]{};
    const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
    bool isServer = false;
    std::filesystem::path cacheDir;
    if (exeLen > 0 && exeLen < std::size(exeBuf)) {
        const std::filesystem::path exePath(std::wstring(exeBuf, exeLen));
        std::wstring fileLower = exePath.filename().wstring();
        for (auto& ch : fileLower) if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch + 32);
        if (fileLower.ends_with(L"server-win64-shipping.exe")) {
            isServer = true;
            cacheDir = exePath.parent_path().parent_path().parent_path() / L"Saved" / L"RuneSchema" / L"cache";
        }
    }
    if (!isServer) {
        wchar_t buf[MAX_PATH * 2]{};
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
        if (n == 0 || n >= std::size(buf)) return {};
        cacheDir = std::filesystem::path(buf) / L"RSDragonwilds" / L"RuneSchema" / L"cache";
    }
    wchar_t name[96]{};
    std::swprintf(name, std::size(name), isServer ? L"server_native-discovery-rva-%08x-%08x.txt" : L"native-discovery-rva-%08x-%08x.txt", stamp, imageSize);
    return cacheDir / name;
}

inline void EnsureRvaCacheLoadedLocked(RvaCacheStore& store, std::uint32_t stamp, std::uint32_t imageSize) {
    if (store.Loaded && store.Stamp == stamp && store.ImageSize == imageSize) return;
    store.Loaded = true;
    store.Stamp = stamp;
    store.ImageSize = imageSize;
    store.Entries.clear();
    store.Path = ComputeRvaCachePath(stamp, imageSize);
    if (store.Path.empty()) return;
    std::ifstream in(store.Path);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        unsigned long s = 0, sz = 0, rva = 0;
        unsigned long long h = 0;
        if (std::sscanf(line.c_str(), "%lx:%lx:%llx:%lx", &s, &sz, &h, &rva) == 4
            && s == stamp && sz == imageSize && rva < imageSize) {
            store.Entries[static_cast<std::uint64_t>(h)] = static_cast<std::uint32_t>(rva);
        }
    }
}

inline void PersistRvaCacheLocked(const RvaCacheStore& store) {
    if (store.Path.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(store.Path.parent_path(), ec);
    auto tmpPath = store.Path;
    tmpPath += L".tmp." + std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream out(tmpPath, std::ios::trunc);
        if (!out) return;
        for (const auto& [h, rva] : store.Entries) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "%x:%x:%llx:%x\n",
                store.Stamp, store.ImageSize, static_cast<unsigned long long>(h), rva);
            out << buf;
        }
        out.flush();
        if (!out.good()) {
            std::filesystem::remove(tmpPath, ec);
            return;
        }
    }
    if (!MoveFileExW(tmpPath.c_str(), store.Path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        std::filesystem::remove(tmpPath, ec);
    }
}

inline bool ReadMainImageStamp(const std::uint8_t* base, std::uint32_t& stamp, std::uint32_t& imageSize) noexcept {
    if (!base || !Readable(base, sizeof(IMAGE_DOS_HEADER))) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (!Readable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE
        || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64
        || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC
        || nt->OptionalHeader.SizeOfImage > 512 * 1024 * 1024) return false;
    stamp = nt->FileHeader.TimeDateStamp;
    imageSize = nt->OptionalHeader.SizeOfImage;
    return true;
}

inline std::optional<void*> TryResolveCached(const std::uint8_t* base, std::uint32_t stamp, std::uint32_t imageSize,
    std::uint64_t sigHash, const std::vector<int>& pattern) noexcept {
    try {
        std::uint32_t cachedRva = 0;
        {
            auto& store = GetRvaCache();
            std::scoped_lock lock(store.Mutex);
            EnsureRvaCacheLoadedLocked(store, stamp, imageSize);
            const auto it = store.Entries.find(sigHash);
            if (it == store.Entries.end()) return std::nullopt;
            cachedRva = it->second;
        }
        if (cachedRva == 0) return std::optional<void*>{nullptr};
        if (pattern.empty() || cachedRva >= imageSize
            || pattern.size() > imageSize - cachedRva
            || !Readable(base + cachedRva, pattern.size())) return std::nullopt;
        const auto* bytes = base + cachedRva;
        for (size_t i = 0; i < pattern.size(); ++i) {
            if (pattern[i] >= 0 && bytes[i] != pattern[i]) return std::nullopt;
        }
        DWORD64 imgBase = 0;
        const auto* fn = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(bytes), &imgBase, nullptr);
        if (!fn || imgBase != reinterpret_cast<DWORD64>(base) || fn->BeginAddress != cachedRva) return std::nullopt;
        return std::optional<void*>{const_cast<std::uint8_t*>(bytes)};
    } catch (...) {
        return std::nullopt;
    }
}
}
inline void* ResolveImage(const std::uint8_t* base,std::string_view signature) noexcept {
    try {
        if(!Readable(base,sizeof(IMAGE_DOS_HEADER)))return nullptr;
        const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>4096)return nullptr;
        const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
        if(!Readable(nt,sizeof(*nt))||nt->Signature!=IMAGE_NT_SIGNATURE||nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64
            ||nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||nt->OptionalHeader.SizeOfImage>512*1024*1024
            ||nt->FileHeader.NumberOfSections>96||nt->OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_EXCEPTION)return nullptr;
        const auto imageSize=nt->OptionalHeader.SizeOfImage;
        const auto within=[&](std::uint32_t rva,size_t count){return rva<imageSize&&count<=imageSize-rva&&Readable(base+rva,count);};
        const auto& exception=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        if(exception.Size%sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY)||!within(exception.VirtualAddress,exception.Size))return nullptr;
        const auto* table=reinterpret_cast<const IMAGE_RUNTIME_FUNCTION_ENTRY*>(base+exception.VirtualAddress);
        std::vector<std::uint32_t> entries;
        entries.reserve(exception.Size/sizeof(*table));
        for(size_t i=0;i<exception.Size/sizeof(*table);++i) {
            if(table[i].BeginAddress>=table[i].EndAddress||table[i].EndAddress>imageSize)return nullptr;
            entries.push_back(table[i].BeginAddress);
        }
        if(!std::is_sorted(entries.begin(),entries.end()))return nullptr;
        const auto* sections=IMAGE_FIRST_SECTION(nt);
        if(!Readable(sections,nt->FileHeader.NumberOfSections*sizeof(*sections)))return nullptr;
        std::vector<NativeFunctionDiscovery::Region> regions;
        for(size_t i=0;i<nt->FileHeader.NumberOfSections;++i) {
            const auto& section=sections[i];
            if(!(section.Characteristics&IMAGE_SCN_MEM_EXECUTE)||(section.Characteristics&IMAGE_SCN_MEM_WRITE))continue;
            if(!within(section.VirtualAddress,section.Misc.VirtualSize))return nullptr;
            regions.push_back({section.VirtualAddress,{base+section.VirtualAddress,section.Misc.VirtualSize}});
        }
        const auto found=NativeFunctionDiscovery::FindUnique(regions,entries,signature);
        return found?const_cast<std::uint8_t*>(base+*found):nullptr;
    } catch(...) {return nullptr;}
}
inline void* Resolve(std::string_view signature) noexcept {
    try {
        const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
        const auto pattern = NativeFunctionDiscovery::Parse(signature);
        std::uint32_t stamp = 0, imageSize = 0;
        const bool hasStamp = Detail::ReadMainImageStamp(base, stamp, imageSize);
        const std::uint64_t sigHash = Detail::HashSignature(signature);
        if (hasStamp) {
            if (const auto hit = Detail::TryResolveCached(base, stamp, imageSize, sigHash, pattern))
                return *hit;
        }
        if (pattern.empty()) return nullptr;
        const auto& idx = Detail::GetMainImageIndex();
        if (!idx.Valid) return ResolveImage(base, signature);
        const auto& bucket = idx.Buckets[static_cast<std::uint8_t>(pattern[0])];
        std::optional<std::uint32_t> result;
        for (const auto& ref : bucket) {
            const auto& region = idx.Regions[ref.RegionIndex];
            if (region.Bytes.size() < pattern.size() || ref.Offset > region.Bytes.size() - pattern.size()) continue;
            const auto* bytes = region.Bytes.data() + ref.Offset;
            bool matched = true;
            for (size_t i = 1; i < pattern.size(); ++i) {
                if (pattern[i] >= 0 && bytes[i] != pattern[i]) { matched = false; break; }
            }
            if (matched) {
                if (result) { result.reset(); break; }
                result = ref.Rva;
            }
        }
        if (hasStamp) {
            const std::uint32_t cachedValue = result.value_or(0);
            auto& store = Detail::GetRvaCache();
            std::scoped_lock lock(store.Mutex);
            Detail::EnsureRvaCacheLoadedLocked(store, stamp, imageSize);
            const auto it = store.Entries.find(sigHash);
            if (it == store.Entries.end() || it->second != cachedValue) {
                store.Entries[sigHash] = cachedValue;
                Detail::PersistRvaCacheLocked(store);
            }
        }
        return result ? const_cast<std::uint8_t*>(idx.Base + *result) : nullptr;
    } catch (...) { return nullptr; }
}
}
