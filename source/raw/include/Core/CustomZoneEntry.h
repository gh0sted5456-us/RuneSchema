#pragma once
#include "Core/EntryGround.h"
#include "Loader/RegionSpawns.h"

namespace PS::CustomEntry {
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
        double distance,double normal,bool blocking,bool walkable,bool penetrating) noexcept {
    if (!blocking || !walkable || penetrating || !std::isfinite(distance) || distance<0) return {};
    EntryGround::Sample hit{x,y,feet,feet+LandingRise-distance,normal,false};
    if (!hit.Supported(EntryGround::MaxDrop,LandingRise)) return {};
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

struct StreamedSupport {
    EntryGround::Gate gate{};
    bool Ready(std::uint64_t now, const std::optional<EntryGround::Sample>& line,
               const std::optional<EntryGround::Sample>& sweep) noexcept {
        if (!line || !sweep || !RaisedContact(*line) || !RaisedContact(*sweep) ||
            line->x != sweep->x || line->y != sweep->y || line->feet != sweep->feet ||
            std::abs(line->floor - sweep->floor) > 2.0) {
            gate = {};
            return false;
        }
        return gate.Observe(now,sweep,0,0,RetryLift);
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
