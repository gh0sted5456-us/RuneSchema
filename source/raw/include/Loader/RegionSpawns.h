#pragma once
#include "MapAreas.h"
#include <optional>
#include <bitset>

namespace DragonWilds::RegionSpawns {
using PS::MapAreas::Point;

// Only copy the geometry. Registry entries can also own large terrain edit lists.
struct Zone {
    Point Min, Max;
    double MinZ, MaxZ;
    std::vector<Point> Polygon;

    bool Contains(Point point, std::optional<double> z) const {
        if (!std::isfinite(point.X) || !std::isfinite(point.Y)
            || point.X < Min.X || point.X > Max.X || point.Y < Min.Y || point.Y > Max.Y
            || (z && (!std::isfinite(*z) || *z < MinZ || *z > MaxZ))) return false;
        if (Polygon.empty()) return true;
        bool inside = false;
        for (size_t i = 0, j = Polygon.size()-1; i < Polygon.size(); j = i++) {
            const auto& a = Polygon[j];
            const auto& b = Polygon[i];
            const auto cross = (b.X-a.X)*(point.Y-a.Y) - (b.Y-a.Y)*(point.X-a.X);
            if (cross == 0 && point.X >= std::min(a.X,b.X) && point.X <= std::max(a.X,b.X)
                && point.Y >= std::min(a.Y,b.Y) && point.Y <= std::max(a.Y,b.Y)) return true;
            if ((a.Y > point.Y) != (b.Y > point.Y) && (cross > 0) == (b.Y > a.Y))
                inside = !inside;
        }
        return inside;
    }
};

struct Visits {
    using Membership = std::bitset<PS::MapAreas::MaxAreas>;
    std::vector<Zone> Zones;
    Membership Occupied;

    void Add(const PS::MapAreas::Area& area, std::string_view world) {
        if (!world.empty() && PS::MapAreas::SameWorld(area.World,world)
            && Zones.size() < PS::MapAreas::MaxAreas)
            Zones.push_back({area.Min,area.Max,area.MinZ,area.MaxZ,area.Polygon});
    }
    Membership Mask(Point xy, std::optional<double> z) const {
        Membership mask;
        for (size_t i=0; i<Zones.size(); ++i)
            if (Zones[i].Contains(xy,z)) mask.set(i);
        return mask;
    }
    void Visit(Point xy, double z) { Occupied |= Mask(xy,z); }
    bool Eligible(const Membership& membership, bool authoritative, bool cellShown, bool placed, bool failed) const {
        return authoritative && !cellShown && !placed && !failed && (Occupied & membership).any();
    }
};
}
