#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace PS::EntryGround {
// Unreal units (cm). A distant floor in an unloaded cell is not support.
inline constexpr double MaxDrop = 40.0;
inline constexpr double MaxRise = 4.0;
inline constexpr std::uint64_t IntervalMs = 200;
inline constexpr std::uint64_t TimeoutMs = 45000;
inline constexpr std::uint64_t StallGraceMs = 15000;
inline constexpr std::uint64_t ConfirmationMs = 2000;

enum class Path { Wait, Normal, Stalled };

struct Readiness {
    bool player, world, frozen, movementNone, noInput;
    bool gameplay = true;
    // The player has gameplay input but the native partition wait still
    // owns movement. Only this state can bypass the generic stall grace.
    bool PartitionWait() const noexcept {
        return player && !world && frozen && movementNone && !noInput;
    }
    bool CanProbe(std::uint64_t elapsed) const noexcept {
        return elapsed < TimeoutMs && (PartitionWait() || elapsed >= StallGraceMs);
    }
    Path Route() const noexcept {
        if (player && world && !frozen && !noInput) return Path::Normal;
        // Never substitute a clock or a floor hit for both readiness signals.
        return (player || world) ? Path::Stalled : Path::Wait;
    }
    bool operator==(const Readiness&) const = default;
};

// Reuse the local movement watchdog's existing sample. No timer or scan.
// A continuous false flag gets one budget even across hitches, menus and
// repeat freezes. Late native completion remains observable after expiry.
enum class FollowUp { None, Stream, RefreshAfterLanding, RefreshInput, Exhausted };
struct WorldReadiness {
    static constexpr std::uint64_t WindowMs = 15000;
    static constexpr std::uint64_t InitialDelayMs = 2000;
    static constexpr std::uint64_t RetryDelayMs = 6000;
    static constexpr unsigned Limit = 2;
    bool pending = false, expired = false;
    bool landingOffered = false;
    std::uint64_t landingDeadline = 0;
    unsigned attempts = 0;
    std::uint64_t started = 0, next = 0;

    void Begin(std::uint64_t now) noexcept {
        if (pending) return;
        pending = true;
        started = now;
        next = now + InitialDelayMs;
    }
    // Only the verified partition release can arm this handoff. An ordinary
    // false world flag is insufficient. Expire it across travel or a long pause.
    void AfterLanding(std::uint64_t now) noexcept {
        Begin(now);
        if (!landingOffered && !expired) {
            landingOffered = true;
            landingDeadline = now + InitialDelayMs;
        }
    }
    // A local bridge notification can advance the first existing request
    // only. It never clears an exhausted budget or shortens the retry delay.
    bool RequestRegionCheck(std::uint64_t now, const Readiness& state) noexcept {
        if (state.world || !state.player || !state.gameplay || state.movementNone ||
            state.frozen || state.noInput || attempts || expired || (pending && next<=now)) return false;
        Begin(now);
        next = now;
        return true;
    }
    FollowUp Observe(std::uint64_t now, const Readiness& state) noexcept {
        if (!state.player || state.frozen || state.movementNone || state.noInput || !state.gameplay)
            return FollowUp::None;
        if (state.world) {
            if (!pending) return FollowUp::None;
            *this = {};
            return FollowUp::RefreshInput;
        }
        Begin(now);
        if (expired) return FollowUp::None;
        if (now - started >= WindowMs) {
            expired = true;
            return FollowUp::Exhausted;
        }
        if (landingDeadline && now < landingDeadline) {
            landingDeadline = 0;
            return FollowUp::RefreshAfterLanding;
        }
        if (attempts >= Limit || now < next) return FollowUp::None;
        ++attempts;
        next = now + RetryDelayMs; // never catch up with a burst after a hitch
        return FollowUp::Stream;
    }
};

enum class Block { None, Input, Travel, Unavailable, Player, Partition, Movement };
inline const char* BlockName(Block reason) noexcept {
    switch (reason) {
        case Block::Input: return "input_mode";
        case Block::Travel: return "native_teleport";
        case Block::Unavailable: return "missing_query";
        case Block::Player: return "player_not_ready";
        case Block::Partition: return "partition_wait";
        case Block::Movement: return "movement_disabled";
        default: return "none";
    }
}
struct BorderTrace {
    Block last = Block::None;
    std::uint64_t since = 0;
    unsigned count = 0;
    bool Record(std::uint64_t now, Block reason) noexcept {
        if (reason == Block::None) { *this = {}; return false; }
        if (reason == last || count >= 5) return false;
        if (count++ == 0) since = now;
        last = reason;
        return true;
    }
};

struct Sample {
    double x, y, feet, floor, normalZ;
    bool penetrating;

    bool Supported(double maxDrop = MaxDrop, double maxRise = MaxRise) const noexcept {
        return !penetrating && std::isfinite(x) && std::isfinite(y) &&
            std::isfinite(feet) && std::isfinite(floor) &&
            normalZ >= 0.71 && normalZ <= 1.001 &&
            feet - floor >= -maxRise && feet - floor <= maxDrop;
    }
};

// One observation per engine tick. A long load stall cannot earn samples.
class Gate {
    Sample anchor{};
    std::uint64_t last = 0;
    unsigned count = 0;
    std::uint64_t first = 0;
public:
    bool Observe(std::uint64_t now, const std::optional<Sample>& sample, std::uint64_t duration = 0,
                 double maxDrop = MaxDrop, double maxRise = MaxRise) noexcept {
        if (!sample || !sample->Supported(maxDrop, maxRise)) {
            count = 0;
            return false;
        }
        const auto& s = *sample;
        if (!count || now - last > 1000 || std::abs(s.x - anchor.x) > 8.0 ||
            std::abs(s.y - anchor.y) > 8.0 || std::abs(s.feet - anchor.feet) > 4.0 ||
            std::abs(s.floor - anchor.floor) > 4.0) {
            anchor = s;
            last = now;
            first = now;
            count = 1;
            return false;
        }
        if (now - last < IntervalMs) return false;
        last = now;
        return ++count >= 3 && now - first >= duration;
    }
};

// Exact vertical offset between a capsule of radius r resting on a walkable
// plane with normal Z and the plane height at the capsule's centre axis.
inline double SlopeRise(double radius, double normalZ) noexcept {
    if (!std::isfinite(radius) || radius <= 0.0 ||
        !std::isfinite(normalZ) || normalZ < 0.71 || normalZ >= 1.0)
        return 0.0;
    return radius * (1.0 - normalZ) / normalZ;
}

inline bool SlopeConsistent(const Sample& centre, const Sample& wide,
                            double radius = 0.0, double tolerance = 2.0) noexcept {
    if (centre.x != wide.x || centre.y != wide.y || centre.feet != wide.feet) return false;
    const double minNormal = centre.normalZ < wide.normalZ ? centre.normalZ : wide.normalZ;
    const double slope = SlopeRise(radius, minNormal);
    const double delta = wide.floor - centre.floor;
    return delta >= -tolerance && delta <= slope + tolerance;
}

// A saved position in a streamed world can predate the first blocking heightfield.
// Measure safe support above an embedded capsule, accounting for walkable slopes.
struct LocalSupport {
    static constexpr double Limit=64.0;
    static constexpr double EntryLimit=180.0;
    static constexpr double Clearance=6.0;
    Gate gate{};

    static bool Distant(const Sample& hit) noexcept {
        return hit.feet-hit.floor > MaxDrop;
    }
    static bool AgreeBelow(const Sample& sweep, const Sample& line, double radius = 0.0) noexcept {
        // The caller already established two stable, walkable hits.
        return SlopeConsistent(line, sweep, radius, 2.0);
    }
    static std::optional<double> Lift(const std::optional<Sample>& line, double radius = 0.0) noexcept {
        if (!line || !line->Supported(0,Limit)) return {};
        const double rise=line->floor-line->feet;
        if (rise<=0.0) return {};
        return rise+SlopeRise(radius,line->normalZ)+Clearance;
    }
    bool ReadyEmbedded(std::uint64_t now,const std::optional<Sample>& full,
                       const std::optional<Sample>& centre,double radius = 0.0,
                       double limit = EntryLimit) noexcept {
        if (!full || !centre) {
            gate={};
            return false;
        }
        const double minNormal=full->normalZ<centre->normalZ ? full->normalZ : centre->normalZ;
        const double maxFloor=limit+SlopeRise(radius,minNormal);
        if (!full->Supported(0,maxFloor) || !centre->Supported(0,maxFloor) ||
            full->floor<=full->feet || !SlopeConsistent(*centre,*full,radius,2.0)) {
            gate={};
            return false;
        }
        return gate.Observe(now,full,0,0,maxFloor);
    }
};

// Keep evidence separate across readiness, freeze and input-mode changes.
// A stalled load needs *continuous* activation and support, even after a hitch.
class RecoveryGate {
    Gate floor;
    std::optional<Readiness> previous;
public:
    Path Observe(std::uint64_t now, std::uint64_t elapsed, Readiness state,
                 const std::optional<Sample>& sample, bool activated) noexcept {
        const auto path = state.Route();
        if (elapsed >= TimeoutMs || path == Path::Wait ||
            (path == Path::Stalled && (!state.CanProbe(elapsed) || !activated))) {
            *this = {};
            return Path::Wait;
        }
        if (previous != state) floor = {};
        previous = state;
        // Three independent samples at least 200 ms apart are sufficient for
        // a partition wait. Keep the longer confirmation for unrelated stalls.
        const auto duration = path == Path::Stalled && !state.PartitionWait() ? ConfirmationMs : 0;
        return floor.Observe(now, sample, duration) ? path : Path::Wait;
    }
};
} // namespace PS::EntryGround
