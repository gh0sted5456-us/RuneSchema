#pragma once
#include "Core/EntryGround.h"
#include <algorithm>

namespace PS::GroundReset {
using EntryGround::Sample;
using EntryGround::LocalSupport;

// A press carried into the menu, a held key, or regaining focus while
// holding Z must never count as a request.
struct Key {
    bool armed = false;
    bool Press(bool eligible, bool down) noexcept {
        const bool fire = armed && eligible && down;
        armed = eligible && !down;
        return fire;
    }
};

// A manual correction cannot become a step-up or an arbitrary teleport.
// Require the original capsule to intersect the same measured support.
inline std::optional<double> Rise(const Sample& line, const Sample& full, const Sample& centre,
                                  bool overlapping, bool sameSurface,
                                  double radius = 0.0, double limit = LocalSupport::Limit) noexcept {
    const double maxFloor = limit + EntryGround::SlopeRise(radius, line.normalZ);
    if (!overlapping || !sameSurface || !line.Supported(0,limit) ||
        !full.Supported(0,maxFloor) || !centre.Supported(0,maxFloor) ||
        !EntryGround::SlopeConsistent(line,full,radius,2.0) ||
        !EntryGround::SlopeConsistent(line,centre,0.0,2.0) ||
        !EntryGround::SlopeConsistent(centre,full,radius,2.0) || line.floor <= line.feet) return {};
    return (std::max)({line.floor,full.floor,centre.floor}) - line.feet + 3.0;
}

// Authoritative custom-entry seating when a newly streamed sublevel floor
// spawns around a frozen pawn capsule. Strictly upward, bounded, slope-aware.
inline std::optional<double> EntryRise(const Sample& full, const Sample& centre,
                                       bool overlapping, double radius = 0.0,
                                       double limit = LocalSupport::EntryLimit) noexcept {
    const double minNormal = full.normalZ < centre.normalZ ? full.normalZ : centre.normalZ;
    const double maxFloor = limit + EntryGround::SlopeRise(radius, minNormal);
    if (!overlapping || !full.Supported(0,maxFloor) || !centre.Supported(0,maxFloor) ||
        !EntryGround::SlopeConsistent(centre,full,radius,2.0) || full.floor <= full.feet) return {};
    return (std::max)(full.floor,centre.floor) - full.feet + 3.0;
}
}
