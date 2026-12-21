#pragma once
#include "Core/EntryGround.h"
#include "Loader/RegionSpawns.h"

namespace PS::CustomEntry {
// One arrival owns this cache for one world. Check position on the first
// falling frame, even when the previous position was outside every island.
// Cache only geometry membership, never movement, visibility or floor hits.
struct Coverage {
    std::uint64_t revision{};
    double x{}, y{}, z{};
    bool valid{}, inside{};
    bool Contains(std::uint64_t current, double px, double py, double pz, auto&& lookup) {
        if (!valid || current != revision || px != x || py != y || pz != z) {
            inside = lookup();
            revision = current;
            x = px; y = py; z = pz;
            valid = true;
        }
        return inside;
    }
};

inline bool HasTerrain(const MapAreas::Area& area) {
    return area.Mainland && (!area.Mainland->Level.empty() || !area.Mainland->Levels.empty());
}

// A multi-island export declares the cooked level once. Only associate sibling
// regions fully enclosed by its attached layer, with a single unambiguous owner.
inline bool SharedMember(const MapAreas::Area& root,const MapAreas::Area& member) {
    if (!HasTerrain(root) || !root.Mainland->Layer || root.Group.empty() ||
        root.Owner.empty() || root.Owner!=member.Owner || root.Group!=member.Group ||
        member.Mainland || member.Layer || !member.SpawnNativeRegion ||
        member.World.empty() || !MapAreas::SameWorld(root.World,member.World)) return false;
    const auto& layer=*root.Mainland->Layer;
    return member.Min.X>=layer.Min.X && member.Min.Y>=layer.Min.Y &&
           member.Max.X<=layer.Max.X && member.Max.Y<=layer.Max.Y;
}

inline bool SharesFloor(const MapAreas::Area& root,const MapAreas::Area& member,const auto& areas) {
    if (!SharedMember(root,member)) return false;
    for (const auto& other:areas)
        if (other.Id!=root.Id && SharedMember(other,member)) return false;
    return true;
}

inline bool Inside(const MapAreas::Area& area,MapAreas::Point xy,double z) {
    if (!area.Contains(xy)) return false;
    return DragonWilds::RegionSpawns::Zone{area.Min,area.Max,area.MinZ,area.MaxZ,area.Polygon}.Contains(xy,z);
}

inline bool Covers(const MapAreas::Area& area, std::string_view world, MapAreas::Point xy, double z) {
    return HasTerrain(area) && !world.empty() && MapAreas::SameWorld(area.World,world) && Inside(area,xy,z);
}

// The layer rectangle alone never proves the character is standing on an island.
inline bool Covers(const MapAreas::Area& root,std::string_view world,MapAreas::Point xy,double z,const auto& areas) {
    if (Covers(root,world,xy,z)) return true;
    if (!HasTerrain(root) || !root.Mainland->Layer || root.Group.empty() ||
        world.empty() || !MapAreas::SameWorld(root.World,world)) return false;
    for (const auto& member:areas)
        if (member.Contains(xy) && SharesFloor(root,member,areas) && Inside(member,xy,z)) return true;
    return false;
}

// The saved capsule can be a short distance above the ground. Never use a
// trace all the way to the ocean bed to decide that an island is ready.
inline constexpr double LandingDrop = 200.0;
// Saved poses can sit slightly below the cooked surface (7.05 cm on
// Withering Glade). Never waive a penetrating hit or loosen sample stability.
inline constexpr double LandingRise = 10.0;
// Query a raised capsule without moving the player. FloorDist is measured
// from that query position, so remove the lift before checking clearance.
inline std::optional<EntryGround::Sample> WalkingFloor(double x,double y,double feet,
        double distance,double normal,bool blocking,bool walkable,bool penetrating,
        double lift=LandingRise) noexcept {
    if (!blocking || !walkable || penetrating || !std::isfinite(distance) || distance<0 ||
        !std::isfinite(lift) || lift<0 || lift>2*LandingRise) return {};
    EntryGround::Sample hit{x,y,feet,feet+lift-distance,normal,false};
    if (!hit.Supported(EntryGround::MaxDrop,lift)) return {};
    return hit;
}
// A streamed surface can appear just above the original 10 cm sweep start.
// Lift only the query by another 10 cm. Both independent hits must lie
// 1-10 cm below that origin. Never count the original overlap as support.
inline constexpr double RetryLift = 2.0 * LandingRise;
inline bool RaisedContact(const EntryGround::Sample& hit) noexcept {
    const double gap = hit.feet + RetryLift - hit.floor;
    return hit.Supported(0,RetryLift) && gap >= 1.0 && gap <= LandingRise;
}

// A saved platform can initially overlap the 10 cm probe and ignore visibility.
// A fresh Pawn sweep locates a candidate only. Ask character movement from
// just above its measured top, without changing the pawn or the allowed rise.
inline std::optional<double> PlatformLift(const EntryGround::Sample& full) noexcept {
    if (!full.Supported(0,RetryLift-1.0)) return {};
    return (std::min)(RetryLift,full.floor-full.feet+5.0);
}
inline bool PlatformPair(const EntryGround::Sample& full,
                         const EntryGround::Sample& walking) noexcept {
    const auto lift=PlatformLift(full);
    if (!lift || !walking.Supported(0,RetryLift-1.0) || full.x!=walking.x ||
        full.y!=walking.y || full.feet!=walking.feet || std::abs(full.floor-walking.floor)>2.0)
        return false;
    const double gap=walking.feet+*lift-walking.floor;
    return gap>=1.0 && gap<=LandingRise;
}

struct StreamedSupport {
    EntryGround::Gate gate{};
    bool Ready(std::uint64_t now, const std::optional<EntryGround::Sample>& line,
               const std::optional<EntryGround::Sample>& sweep, double radius = 0.0) noexcept {
        if (!line || !sweep || !RaisedContact(*line) || !RaisedContact(*sweep) ||
            !EntryGround::SlopeConsistent(*line, *sweep, radius, 2.0)) {
            gate = {};
            return false;
        }
        const double maxRise = RetryLift + EntryGround::SlopeRise(radius, sweep->normalZ);
        return gate.Observe(now,sweep,0,0,maxRise);
    }
};
// A floor can belong to another streamed level or a saved actor. Judge the
// hit itself. Reject movement beyond the position tolerances in EntryGround
// over the minimum three-sample window, even when the pawn is stationary.
inline bool StableMotion(double vx,double vy,double vz) noexcept {
    constexpr double seconds=2.0*EntryGround::IntervalMs/1000.0;
    return std::isfinite(vx) && std::isfinite(vy) && std::isfinite(vz) &&
           std::abs(vx)*seconds<=8 && std::abs(vy)*seconds<=8 && std::abs(vz)*seconds<=4;
}
// Time is permission to skip the scenery check only. Floor evidence must
// still be fresh on the release sample. A readiness loss restarts the clock.
struct BuildingGrace {
    std::optional<std::uint64_t> since;
    void Observe(std::uint64_t now,bool loaded) noexcept {
        if (!loaded) since.reset();
        else if (!since || now<*since) since=now;
    }
    bool Allows(std::uint64_t now,std::uint64_t delayMs,bool stable,auto&& isBuilding) const {
        return stable && since && now>=*since && now-*since>=delayMs && isBuilding();
    }
};
struct SurfaceSupport {
    StreamedSupport contacts{};
    bool Ready(std::uint64_t now, bool loaded, bool stationary, bool sameHit, bool sameAsLast,
               const std::optional<EntryGround::Sample>& centre,
               const std::optional<EntryGround::Sample>& full) noexcept {
        if (!sameAsLast) contacts={};
        if (!loaded || !stationary || !sameHit) {
            contacts={};
            return false;
        }
        return contacts.Ready(now,centre,full);
    }
};
inline constexpr std::uint64_t SearchMs = 10000;
struct Support {
    EntryGround::Gate gate{};
    bool Ready(std::uint64_t now, const std::optional<EntryGround::Sample>& hit) noexcept {
        return gate.Observe(now, hit, 0, LandingDrop, LandingRise);
    }
};
} // namespace PS::CustomEntry
