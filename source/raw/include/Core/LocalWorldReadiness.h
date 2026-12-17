#pragma once
#include "Core/EntryGround.h"
#include "Runtime/NetworkRole.h"

namespace PS::EntryGround {
// This evidence is scoped to a local character and one existing 3s activation
// request. No elapsed time alone can establish either support or readiness.
struct LocalLanding {
    Sample anchor{};
    std::uint64_t generation{}, started{};
    unsigned confirmations{};
    bool active{};

    static bool Walking(const Readiness& s) noexcept {
        return s.player && !s.world && !s.frozen && !s.movementNone && !s.noInput && s.gameplay;
    }
    static bool Allows(Network::Role mode, bool partitionComplete, bool saveIdle,
                       bool sameOwner, const Readiness& s) noexcept {
        return Network::HasLocalPresentation(mode) && partitionComplete && saveIdle &&
               sameOwner && Walking(s);
    }
    void Begin(std::uint64_t now, std::uint64_t serial, const std::optional<Sample>& sample) noexcept {
        *this = {};
        if (!sample || !sample->Supported(10.0)) return;
        anchor = *sample;
        generation = serial;
        started = now;
        active = true;
    }
    bool Confirm(std::uint64_t now, std::uint64_t serial, const Readiness& state,
                 const std::optional<Sample>& sample, bool activated) noexcept {
        if (!active) return false;
        if (generation != serial || now < started || now-started >= 3000 || !Walking(state) ||
            !activated || !sample || !sample->Supported(10.0) ||
            std::abs(sample->x-anchor.x)>8 || std::abs(sample->y-anchor.y)>8 ||
            std::abs(sample->floor-anchor.floor)>4 || std::abs(sample->feet-anchor.feet)>4) {
            active = false;
            return false;
        }
        if (now-started < 900u*(confirmations+1)) return false;
        if (++confirmations < 2) return false;
        active = false;
        return true;
    }
};
} // namespace PS::EntryGround
