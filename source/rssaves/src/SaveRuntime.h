#pragma once
#include <string_view>
#include <cwchar>

namespace j4s {
enum class SaveRuntime { Other, Steam, GamePass };

inline SaveRuntime DetectSaveRuntime(const wchar_t* executableName) {
    if (_wcsicmp(executableName, L"RSDragonwilds-WinGDK-Shipping.exe") == 0) return SaveRuntime::GamePass;
    if (_wcsicmp(executableName, L"RSDragonwilds-Win64-Shipping.exe") == 0) return SaveRuntime::Steam;
    return SaveRuntime::Other;
}
}
