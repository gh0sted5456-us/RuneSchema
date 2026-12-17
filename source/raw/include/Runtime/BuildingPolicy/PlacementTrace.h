#pragma once
#include <cstdint>
#include <string_view>

namespace PS::Buildings::PlacementTrace {
// EValiditySpawnState in the Dominion 269512 SDK. Keep unknown states visible.
inline constexpr std::wstring_view Reason(unsigned state) noexcept {
    constexpr std::wstring_view labels[]{
        L"Valid",L"Overlapping",L"Floating",L"NeedsFoundation",L"NeedsSnapping",
        L"Unstable",L"MissingMaterials",L"WrongPhysicalSurface",L"InsideVault",
        L"InsideProtectedArea",L"ReachedCountLimit",L"ShelterCheckFailed",
        L"InsideBlockedRegion",L"None"};
    return state<14 ? labels[state] : L"Unknown";
}
struct Budget {
    std::uint64_t start=0;
    unsigned used=0;
    bool Take(std::uint64_t now) noexcept {
        if(!used||now<start||now-start>=10000){start=now;used=0;}
        if(used>=12)return false;
        ++used;
        return true;
    }
};
} // namespace PS::Buildings::PlacementTrace
