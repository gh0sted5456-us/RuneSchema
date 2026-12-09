#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace PS::GamePassDirectConnectContract {
inline constexpr std::string_view Signature="48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 44 8B 99 10 07 00 00 33 FF 48 8B D9 4C 8B 89 58 06 00 00 0F B6 F2";
inline constexpr std::size_t WindowOffset=0x197,GateOffset=0x1a9;
// The preceding online check stays intact; only the subsequent Direct-tab rejection changes.
inline constexpr std::array<std::uint8_t,31> Window{
    0x83,0xf8,0x02,0x0f,0x94,0xc0,0x84,0xc0,0x0f,0x84,0xa4,0x00,0x00,0x00,
    0x40,0x80,0xfe,0x03,0x0f,0x84,0xd7,0x00,0x00,0x00,0x48,0x8b,0x8b,0xf8,0x05,0x00,0x00};
inline bool Verify(std::span<const std::uint8_t> body){
    return body.size()>=WindowOffset+Window.size()
        &&std::equal(Window.begin(),Window.end(),body.begin()+WindowOffset);
}
inline bool Enabled(bool gamePass,bool dedicated){return gamePass&&!dedicated;}
inline std::uintptr_t Flags(std::uintptr_t flags,std::uint8_t tab){return tab==3?flags&~std::uintptr_t(0x40):flags;}
}
