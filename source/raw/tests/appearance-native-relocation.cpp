#include <Windows.h>
#include <safetyhook.hpp>
#include "Generator/AppearanceTraceContract.h"
#include <array>
#include <cstring>
#include <iostream>
using namespace PS::AppearanceTraceContract;
void Observe(safetyhook::Context&) {}
int VerifySet(uint32_t imgSize, const Site (&siteSet)[5]) {
    auto* image = static_cast<unsigned char*>(VirtualAlloc(nullptr, imgSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!image) return 2;
    std::array<safetyhook::MidHook, 5> hooks;
    for (const auto& site : siteSet) {
        std::memcpy(image + site.rva, site.bytes.data(), site.bytes.size());
    }
    for (size_t i = 0; i < hooks.size(); ++i) {
        auto hook = safetyhook::MidHook::create(image + siteSet[i].rva, Observe, safetyhook::MidHook::StartDisabled);
        if (!hook) { std::cerr << "Cannot relocate site " << i << " (" << siteSet[i].name << ")\n"; VirtualFree(image, 0, MEM_RELEASE); return 3; }
        hooks[i] = std::move(*hook);
    }
    for (auto& hook : hooks) if (!hook.enable()) { VirtualFree(image, 0, MEM_RELEASE); return 4; }
    for (auto& hook : hooks) hook = {};
    for (const auto& site : siteSet) {
        if (std::memcmp(image + site.rva, site.bytes.data(), site.bytes.size())) { VirtualFree(image, 0, MEM_RELEASE); return 5; }
    }
    VirtualFree(image, 0, MEM_RELEASE);
    return 0;
}
int main() {
    if (int rc = VerifySet(ImageSize, Sites)) return rc;
    if (int rc = VerifySet(LuminanceImageSize, LuminanceSites)) return rc;
    std::cout << "PASS: all 5 appearance trace hook sequences relocate, enable and restore across legacy and Luminance profiles.\n";
}
