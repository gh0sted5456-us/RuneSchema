#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <span>
#include "Core/NetworkIdentitySync.h"

namespace PS::NativeWelcomeLayout {
    inline constexpr unsigned char SteamCode[]{0x48,0x8b,0x8e,0xa8,0x01,0x00,0x00,0x4c,0x8d,0x45,0x90,0x48,0x8b,0xd3,0x48,0x8b,0x01,0xff,0x90,0x60,0x08,0x00,0x00};
    inline constexpr unsigned char GamePassCode[]{0x4c,0x8d,0x45,0x90,0x48,0x8b,0x8e,0xa8,0x01,0x00,0x00,0x49,0x8b,0xd6,0x48,0x8b,0x5c,0x24,0x60,0x89,0x44,0x24,0x58,0x8b,0x44,0x24,0x6c,0x89,0x44,0x24,0x5c,0x48,0x8b,0x01,0x48,0x89,0x5c,0x24,0x50,0xff,0x90,0x60,0x08,0x00,0x00};
    enum class Lane { Unknown, SteamClient, GamePassClient, DedicatedServer };
    inline const char* Name(Lane lane) {
        switch (lane) {
        case Lane::SteamClient: return "steam-client";
        case Lane::GamePassClient: return "gamepass-client";
        case Lane::DedicatedServer: return "dedicated-server";
        default: return "unknown";
        }
    }
    inline std::span<const unsigned char> CodeFor(Lane lane) {
        switch (lane) {
        case Lane::SteamClient: case Lane::DedicatedServer: return SteamCode;
        case Lane::GamePassClient: return GamePassCode;
        default: throw std::runtime_error("Native welcome executable role is unknown or conflicting");
        }
    }
    struct Site { std::uint32_t Stamp, ImageSize, Address; std::span<const unsigned char> Code; Lane Role; };
    // Known identities must verify their own role and bytes; discovery cannot rescue a failed profile.
    inline constexpr std::array Sites{
        Site{0x2b8b37bd, 0x0c982000, 0x03fd329a, SteamCode, Lane::DedicatedServer}, // Dedicated server hotfix CL-269512
        Site{0x1dda6671, 0x0dfd6000, 0x047869fa, SteamCode, Lane::SteamClient}, // Steam hotfix CL-269512
        Site{0xc25162a0, 0x0dd6f000, 0x04f6b581, GamePassCode, Lane::GamePassClient}, // Game Pass 101.2, code-only capture
        Site{0x7dd5db8a, 0x0dfdf000, 0x04787a6a, SteamCode, Lane::SteamClient}, // Luminance Steam CL-267676
        Site{0x65a36e69, 0x0c983000, 0x03fd2a1a, SteamCode, Lane::DedicatedServer}, // Luminance dedicated server CL-267676
        Site{0x219ee837, 0x0dd6d000, 0x04f6a911, GamePassCode, Lane::GamePassClient}, // Luminance Game Pass 101.1, code-only capture
        Site{0x00a58497, 0x0de46000, 0x0476b5ba, SteamCode, Lane::SteamClient}, // Steam
        Site{0x30e25127, 0x0c7fb000, 0x03fba12a, SteamCode, Lane::DedicatedServer}, // Windows dedicated server
        Site{0x315b2d33, 0x0dbc7000, 0x04f32fe1, GamePassCode, Lane::GamePassClient}, // Game Pass, read from its loaded image
    };
    inline const Site* Known(std::uint32_t stamp, std::uint32_t imageSize) {
        for (const auto& site : Sites) if (site.Stamp == stamp && site.ImageSize == imageSize) return &site;
        return nullptr;
    }
    inline const Site& Find(std::uint32_t stamp, std::uint32_t imageSize) {
        if (const auto* site = Known(stamp, imageSize)) return *site;
        throw std::runtime_error("This executable's native welcome layout has not been verified");
    }
    inline std::size_t Verify(std::span<const unsigned char> code, std::span<const unsigned char> expected = SteamCode) {
        NetworkIdentitySync::Require(code.size() == expected.size() && std::equal(code.begin(), code.end(), expected.begin()), "Native welcome call-site verification failed");
        return 0x860;
    }
}
