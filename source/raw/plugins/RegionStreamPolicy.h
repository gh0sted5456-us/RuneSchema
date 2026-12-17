#pragma once
#include "MapAreas.h"
#include "Core/CustomZoneEntry.h"
#include <algorithm>
#include <span>
#include <cmath>
#include <optional>

namespace RuneSchema::RegionBridge::Streaming {
// Unreal centimetres. A broad apron starts a normal-priority load on approach.
// Bounds are intentionally 2D so aircraft and high travel anchors also count.
inline constexpr double Approach = 30000.0;
struct Window {
    double x, y, halfX, halfY;
    bool Near(double px, double py) const noexcept {
        return std::abs(px-x) <= halfX && std::abs(py-y) <= halfY;
    }
    bool operator==(const Window&) const = default;
};

inline std::optional<Window> DistantWindow(const PS::MapAreas::Area& a,
                                           std::span<const PS::MapAreas::Area> areas={}) {
    if (!a.Mainland || (a.Mainland->Level.empty() && a.Mainland->Levels.empty())) return {};
    const auto width=a.Max.X-a.Min.X, height=a.Max.Y-a.Min.Y;
    if (!(width>0 && height>0 && width<=500000 && height<=500000 && a.MinZ>=-200000 && a.MaxZ<=200000)) return {};
    // Preserve mainland edits and mixed packages. Only a wholly detached footprint qualifies.
    if (!(a.Max.X+Approach < -450000 || a.Min.X-Approach > 408000 ||
          a.Max.Y+Approach < -250000 || a.Min.Y-Approach > 301450)) return {};
    Window w{a.Min.X+width/2, a.Min.Y+height/2, width/2+Approach, height/2+Approach};
    const auto& att=*a.Mainland;
    if (!att.Level.empty() && !w.Near(att.Origin[0],att.Origin[1])) return {};
    for (const auto& level:att.Levels)
        if (!w.Near(level.Origin[0],level.Origin[1])) return {};
    // One approach trigger per cooked attachment, including visits to its
    // satellite islands. Avoid treating blank atlas margins as terrain.
    if (att.Layer && !a.Group.empty()) {
        auto lo=a.Min,hi=a.Max;
        for (const auto& member:areas) {
            if (!PS::CustomEntry::SharesFloor(a,member,areas)) continue;
            lo.X=std::min(lo.X,member.Min.X);
            lo.Y=std::min(lo.Y,member.Min.Y);
            hi.X=std::max(hi.X,member.Max.X);
            hi.Y=std::max(hi.Y,member.Max.Y);
            if (member.MinZ < -200000 || member.MaxZ > 200000) return {};
        }
        if (!(hi.X+Approach < -450000 || lo.X-Approach > 408000 ||
              hi.Y+Approach < -250000 || lo.Y-Approach > 301450)) return {};
        w={(lo.X+hi.X)/2,(lo.Y+hi.Y)/2,(hi.X-lo.X)/2+Approach,(hi.Y-lo.Y)/2+Approach};
    }
    return w;
}

// Helpy's travel anchor belongs to the authority. A replicated relocation
// can skip every client overlap. Only solo play has both local signals.
inline bool WaitForVisit(const Window& w, bool standalone, bool requested,
                         double playerX, double playerY) noexcept {
    return standalone && !requested && std::isfinite(playerX) && std::isfinite(playerY)
        && !w.Near(playerX,playerY);
}

// Only actual failures get follow-up passes. Waiting for possession never
// accrues a retry budget, and a successful sync schedules no further work.
struct Retry {
    unsigned failures = 0;
    float Next(bool complete) noexcept {
        if (complete) { failures=0; return 0; }
        if (failures>=3) return 0;
        return static_cast<float>(1u << failures++);
    }
};
} // namespace RuneSchema::RegionBridge::Streaming
