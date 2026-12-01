#pragma once
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <string>
#include <string_view>

namespace PS::WineRuntime {
inline const char* Version() noexcept {
    using WineGetVersionFn = const char* (__cdecl*)();
    static const char* const cached = []() noexcept -> const char* {
        const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return nullptr;
        const auto fn = reinterpret_cast<WineGetVersionFn>(::GetProcAddress(ntdll, "wine_get_version"));
        return fn ? fn() : nullptr;
    }();
    return cached;
}

inline bool Active() noexcept {
    return Version() != nullptr;
}

inline std::string HostSummary() noexcept {
    using WineGetHostVersionFn = void (__cdecl*)(const char**, const char**);
    try {
        const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return {};
        const auto fn = reinterpret_cast<WineGetHostVersionFn>(::GetProcAddress(ntdll, "wine_get_host_version"));
        if (!fn) return {};
        const char* sysname = nullptr;
        const char* release = nullptr;
        fn(&sysname, &release);
        if (!sysname || !*sysname) return {};
        std::string out(sysname);
        if (release && *release) {
            out.push_back(' ');
            out += release;
        }
        return out;
    } catch (...) {
        return {};
    }
}

// Removes UE4SS proxy DLL entries (dwmapi, dinput8, xinput1_3, version) from a WINEDLLOVERRIDES
// string so child helper processes (such as Helpy.exe) never load a UE4SS proxy from a launch option.
inline std::wstring StripProxyDllOverrides(std::wstring_view value) {
    auto lower = [](std::wstring_view text) {
        std::wstring out(text.begin(), text.end());
        std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(::towlower(c)); });
        return out;
    };
    auto trim = [](std::wstring_view text) {
        while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.remove_prefix(1);
        while (!text.empty() && (text.back() == L' ' || text.back() == L'\t')) text.remove_suffix(1);
        return text;
    };
    auto isProxy = [&](std::wstring_view raw) {
        auto name = lower(trim(raw));
        if (name.ends_with(L".dll")) name.resize(name.size() - 4);
        return name == L"dwmapi" || name == L"dinput8" || name == L"xinput1_3" || name == L"version";
    };

    std::wstring result;
    size_t pos = 0;
    while (pos <= value.size()) {
        const size_t semi = value.find(L';', pos);
        const std::wstring_view entry = trim(semi == std::wstring_view::npos ? value.substr(pos) : value.substr(pos, semi - pos));
        if (!entry.empty()) {
            const size_t eq = entry.find(L'=');
            const std::wstring_view names = eq == std::wstring_view::npos ? entry : entry.substr(0, eq);
            const std::wstring_view mode = eq == std::wstring_view::npos ? std::wstring_view{} : entry.substr(eq);
            std::wstring keptNames;
            size_t npos = 0;
            while (npos <= names.size()) {
                const size_t comma = names.find(L',', npos);
                const std::wstring_view part = trim(comma == std::wstring_view::npos ? names.substr(npos) : names.substr(npos, comma - npos));
                if (!part.empty() && !isProxy(part)) {
                    if (!keptNames.empty()) keptNames.push_back(L',');
                    keptNames.append(part);
                }
                if (comma == std::wstring_view::npos) break;
                npos = comma + 1;
            }
            if (!keptNames.empty()) {
                if (!result.empty()) result.push_back(L';');
                result.append(keptNames);
                result.append(mode);
            }
        }
        if (semi == std::wstring_view::npos) break;
        pos = semi + 1;
    }
    return result;
}
}
