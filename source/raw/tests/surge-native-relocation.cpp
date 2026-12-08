#include <Windows.h>
#include <safetyhook.hpp>
#include "Loader/SurgeNativeContract.h"
#include <array>
#include <cstring>
#include <iostream>
using namespace DragonWilds::SurgeNative;
void Observe(safetyhook::Context&) {}
int main() {
    for (const auto& profile : Profiles) {
        auto* image = static_cast<unsigned char*>(VirtualAlloc(nullptr, profile.imageSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        if (!image) return 2;
        std::array<safetyhook::MidHook, 8> hooks;
        for (const auto& site : profile.sites) {
            std::memcpy(image + site.rva, site.bytes.data(), site.bytes.size());
            if (site.resume) std::memcpy(image + site.resume, site.resumeBytes.data(), site.resumeBytes.size());
        }
        for (size_t i = 0; i < hooks.size(); ++i) {
            auto hook = safetyhook::MidHook::create(image + profile.sites[i].rva, Observe, safetyhook::MidHook::StartDisabled);
            if (!hook) { std::cerr << "Cannot relocate site " << i << " for profile " << std::hex << profile.timestamp << "\n"; return 3; }
            hooks[i] = std::move(*hook);
        }
        for (auto& hook : hooks) if (!hook.enable()) return 4;
        for (auto& hook : hooks) hook = {};
        for (const auto& site : profile.sites) {
            if (std::memcmp(image + site.rva, site.bytes.data(), site.bytes.size())) return 5;
            if (site.resume && std::memcmp(image + site.resume, site.resumeBytes.data(), site.resumeBytes.size())) return 6;
        }
        VirtualFree(image, 0, MEM_RELEASE);
    }
    std::cout << "PASS: all 8 native hook instruction sequences relocate, enable and restore across all profiles; resume bytes preserved.\n";
}
