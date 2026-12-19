#pragma once
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace PS::CookedMapImage {
// Both processes see the platform cache. The mod's versioned object path
// identifies the pixels even when multiple islands use the same survey.
inline std::string Filename(std::string_view texture) {
    uint64_t hash=14695981039346656037ull;
    for(unsigned char c:texture){hash^=c;hash*=1099511628211ull;}
    return std::format("layer-{:016x}.rsicon",hash);
}
inline constexpr uint64_t MaxBytes=16ull+2048ull*2048ull*4ull;
inline constexpr uint64_t WorkingSet=2*MaxBytes; // mainland plus one active layer
}
