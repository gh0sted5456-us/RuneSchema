#pragma once
#include "Core/CookedMapImage.h"
#include "Core/MapViewport.h"
#include "ScornedTravel.h"
#include "MapAreas.h"
#include <array>
#include <limits>
#include <span>
#include <string_view>
#include <vector>
#include <set>
#include <string>
#include <algorithm>

namespace PS::MapAtlas {
using MapProjection::Point;
using MapProjection::Projection;
struct Bounds {
    Point Min, Max;
    constexpr bool Contains(Point p) const {
        return p.X >= Min.X && p.X <= Max.X && p.Y >= Min.Y && p.Y <= Max.Y;
    }
    constexpr Projection Project(double minZ, double maxZ) const {
        return {{(Min.X + Max.X) / 2, (Min.Y + Max.Y) / 2}, {1, 0}, {0, -1},
            (Max.X - Min.X) / 2, (Max.Y - Min.Y) / 2, minZ, maxZ};
    }
};
inline constexpr Bounds DefaultMainland{{-12000, -118550}, {408000, 301450}};
inline Bounds Mainland = DefaultMainland;
inline constexpr Bounds Scorned{{-850000, 608000}, {-660000, 798000}};
inline constexpr Point MainlandPortal{95654.399393, 59613.574157};
inline constexpr Point ScornedPortal=ScornedTravel::Entrance;

struct Area {
    std::string_view Name;
    std::span<const Point> Shape;
    size_t Group;
    std::string_view Key{};
};
#include "Core/MapAtlasData.inl"
#include "Core/MapAtlasInset.inl"
inline std::vector<Area> SurfaceAreas(SurveyedSurfaceAreas.begin(), SurveyedSurfaceAreas.end());

inline constexpr size_t OverviewTab = 0, ScornedTab = 1, FirstRegionTab = 2;
inline size_t TabCount = FirstRegionTab + SurfaceAreas.size();
inline constexpr std::array Groups{"Brynmoor", "Ghornfell", "Fellhollow", "Dowdun Reach", "Umbral Sands", "Other game regions"};

// Areas registered by mods (RuneSchemaMap / MapRegistry), in snapshot order. Their tabs
// follow the built-in region tabs: tab TabCount + i shows Registered[i].
inline std::vector<MapAreas::Area> Registered;
inline size_t FirstModTab = TabCount;
inline bool IsModTab(size_t tab) { return tab >= FirstModTab && tab - FirstModTab < Registered.size(); }
inline const MapAreas::Area& ModArea(size_t tab) { return Registered.at(tab - FirstModTab); }
inline bool Contains(std::span<const Point> shape, Point point);
// Match the authored footprint, not the first overlapping atlas rectangle.
inline size_t ModTabAt(Point point, size_t preferred=OverviewTab, std::string_view world={}) {
    const auto eligible=[&](const MapAreas::Area& area) {
        return MapAreas::SameWorld(area.World,world) && area.Contains(point) &&
            (area.Polygon.size()<3 || Contains(area.Polygon,point));
    };
    if (IsModTab(preferred) && eligible(ModArea(preferred))) return preferred;
    size_t rectangle=OverviewTab;
    for (size_t i = 0; i < Registered.size(); ++i) {
        const auto& area = Registered[i];
        if (!eligible(area)) continue;
        if (area.Polygon.size()>=3) return FirstModTab+i;
        if (rectangle==OverviewTab) rectangle=FirstModTab+i;
    }
    return rectangle;
}
// Only borrow imagery. The member keeps its own frame, polygon, identity and
// landing point. Reuse the parent texture with its original world calibration.
inline const MapAreas::Area& ArtworkFor(const MapAreas::Area& member) {
    if (member.ActiveLayer() || !member.Image.empty() || member.Owner.empty() ||
        member.World.empty() || member.Group.empty()) return member;
    const MapAreas::Area* match=nullptr;
    for (const auto& source:Registered) {
        const auto* layer=source.ActiveLayer();
        if (!layer || source.Owner!=member.Owner || source.Group!=member.Group ||
            !MapAreas::SameWorld(source.World,member.World)) continue;
        if (member.Min.X<layer->Min.X || member.Min.Y<layer->Min.Y ||
            member.Max.X>layer->Max.X || member.Max.Y>layer->Max.Y) continue;
        if (match) return member;
        match=&source;
    }
    return match?*match:member;
}
// The controller requests a registered area key only. Siblings share the
// survey, but navigation and teleport actions retain the selected member.
inline std::string RequestedLayer(size_t tab) {
    if(!IsModTab(tab))return {};
    const auto& art=ArtworkFor(ModArea(tab));
    return art.ActiveLayer()?art.Key():std::string{};
}
inline std::string LayerFile(const MapAreas::Area& art,const nlohmann::json& snapshot) {
    const auto* layer=art.ActiveLayer();
    const auto rows=snapshot.find("MapLayers");
    if(!layer||rows==snapshot.end()||!rows->is_array())return {};
    for(const auto& row:*rows){
        const auto texture=row.find("Texture"), file=row.find("File");
        if(texture!=row.end()&&*texture==layer->Texture&&file!=row.end()&&file->is_string())
            return file->get<std::string>();
    }
    return {};
}
inline size_t RestoreModTab(size_t previous,std::string_view key) {
    if (key.empty()) return previous<FirstModTab?previous:OverviewTab;
    for (size_t i=0;i<Registered.size();++i)
        if (Registered[i].Key()==key) return FirstModTab+i;
    return OverviewTab;
}
inline Bounds AreaBounds(const MapAreas::Area& area) { return {area.Min, area.Max}; }
inline Bounds ImageBounds(const MapAreas::Area& area) {
    if (const auto* layer = area.ActiveLayer()) return {layer->Min, layer->Max};
    return {area.Min, area.Max};
}
inline Bounds CombinedBounds(const MapAreas::Area& area) {
    const auto a = AreaBounds(area), b = ImageBounds(area);
    return {{std::min(a.Min.X, b.Min.X), std::min(a.Min.Y, b.Min.Y)},
            {std::max(a.Max.X, b.Max.X), std::max(a.Max.Y, b.Max.Y)}};
}

inline size_t PrimaryTab(size_t tab) { return tab >= FirstRegionTab && tab < FirstModTab ? OverviewTab : tab; }

inline Bounds Extent(std::span<const Point> shape) {
    Bounds bounds{shape.front(), shape.front()};
    for (const auto p : shape) {
        bounds.Min = {std::min(bounds.Min.X, p.X), std::min(bounds.Min.Y, p.Y)};
        bounds.Max = {std::max(bounds.Max.X, p.X), std::max(bounds.Max.Y, p.Y)};
    }
    return bounds;
}

// RegionBridge actors also appear in the native spline survey. Only merge
// a matching name and footprint. An official homonym elsewhere stays visible.
inline bool RegisteredMirror(const Area& live) {
    if (live.Shape.size()<3) return false;
    const auto b=Extent(live.Shape);
    for (const auto& region:Registered) {
        if (region.Title!=live.Name || !MapAreas::SameWorld(region.World,MapAreas::DefaultWorld)) continue;
        if (region.Polygon.size()>=3) {
            // HelpyMapRuntime::LiveRegions samples every ceil(N/96)th point.
            // A skipped extremum can move the reported bounds by hundreds of metres.
            const auto n=region.Polygon.size();
            const size_t step=live.Shape.size()==n?1:(n+95)/96;
            if (live.Shape.size()!=(n+step-1)/step) continue;
            bool same=true;
            for (size_t i=0;i<live.Shape.size();++i) {
                const auto p=region.Polygon[i*step],q=live.Shape[i];
                if (std::abs(p.X-q.X)>1 || std::abs(p.Y-q.Y)>1) { same=false; break; }
            }
            if (same) return true;
            continue;
        }
        const auto r=AreaBounds(region);
        if (std::abs(b.Min.X-r.Min.X)<=1 && std::abs(b.Min.Y-r.Min.Y)<=1 &&
            std::abs(b.Max.X-r.Max.X)<=1 && std::abs(b.Max.Y-r.Max.Y)<=1) return true;
    }
    return false;
}

inline Bounds Frame(size_t tab) {
    if (tab == OverviewTab) {
        // Authored map extents are stable across streaming. Live discovery
        // splines and unrelated realms must not resize the surface atlas.
        auto bounds=Mainland;
        for (const auto& area:Registered) {
            if (!MapAreas::SameWorld(area.World,MapAreas::DefaultWorld)) continue;
            const auto b=CombinedBounds(area);
            const Bounds expanded{{std::min(bounds.Min.X,b.Min.X),std::min(bounds.Min.Y,b.Min.Y)},
                                  {std::max(bounds.Max.X,b.Max.X),std::max(bounds.Max.Y,b.Max.Y)}};
            if (expanded.Project(-90000,90000).Valid()) bounds=expanded;
        }
        return bounds;
    }
    if (tab == ScornedTab) return Scorned;
    if (tab >= FirstModTab) return IsModTab(tab) ? CombinedBounds(ModArea(tab)) : Mainland;
    auto bounds = Extent(SurfaceAreas[tab - FirstRegionTab].Shape);
    const double pad = std::max(4000.0, std::max(bounds.Max.X - bounds.Min.X, bounds.Max.Y - bounds.Min.Y) * .07);
    return {{bounds.Min.X - pad, bounds.Min.Y - pad}, {bounds.Max.X + pad, bounds.Max.Y + pad}};
}

inline std::string_view Title(size_t tab) {
    if (tab == OverviewTab) return "World map";
    if (tab == ScornedTab) return "Scorned Wilderness";
    if (tab >= FirstModTab) return IsModTab(tab) ? std::string_view(ModArea(tab).Title) : std::string_view("World map");
    return SurfaceAreas[tab - FirstRegionTab].Name;
}

inline bool Contains(std::span<const Point> shape, Point point) {
    bool inside = false;
    for (size_t i = 0, j = shape.size() - 1; i < shape.size(); j = i++) {
        const auto a = shape[j], b = shape[i];
        const double cross = (point.X - a.X) * (b.Y - a.Y) - (point.Y - a.Y) * (b.X - a.X);
        if (std::abs(cross) < .01 && point.X >= std::min(a.X, b.X) && point.X <= std::max(a.X, b.X) &&
            point.Y >= std::min(a.Y, b.Y) && point.Y <= std::max(a.Y, b.Y)) return true;
        if ((a.Y > point.Y) != (b.Y > point.Y) && point.X < a.X + (point.Y - a.Y) * (b.X - a.X) / (b.Y - a.Y))
            inside = !inside;
    }
    return inside;
}

inline size_t RegionAt(Point point) {
    if (Scorned.Contains(point) && (Contains(ScornedHub, point) || Contains(ScornedRaid, point))) return ScornedTab;
    if (const auto mod = ModTabAt(point,OverviewTab,MapAreas::DefaultWorld); mod != OverviewTab) return mod;
    // Prefer the smaller, more specific named area when live splines overlap.
    double smallest = std::numeric_limits<double>::infinity();
    size_t tab = OverviewTab;
    for (size_t i = 0; i < SurfaceAreas.size(); ++i) {
        const auto b = Extent(SurfaceAreas[i].Shape);
        const double area = (b.Max.X - b.Min.X) * (b.Max.Y - b.Min.Y);
        if (area < smallest && b.Contains(point) && Contains(SurfaceAreas[i].Shape, point)) {
            tab = FirstRegionTab + i;
            smallest = area;
        }
    }
    return tab;
}

inline bool ScornedDisplayOnly(Point point) {
    if (!Mainland.Contains(point)) return false;
    const Point uv{(point.X-Mainland.Min.X)/(Mainland.Max.X-Mainland.Min.X),
        (point.Y-Mainland.Min.Y)/(Mainland.Max.Y-Mainland.Min.Y)};
    if (uv.X>.32 || uv.Y<.18 || uv.Y>.49) return false;
    // Native mainland polygons take precedence where the painted inset overlaps them.
    return (Contains(ScornedDisplayHub,uv)||Contains(ScornedDisplayRaid,uv))&&RegionAt(point)==OverviewTab;
}

inline size_t CoordinateTab(Point point) {
    if (Scorned.Contains(point)) return ScornedTab;
    if (const auto mod = ModTabAt(point); mod != OverviewTab) return mod;
    return RegionAt(point);
}

inline bool ContainsSurface(Point point) {
    return Mainland.Contains(point) || Scorned.Contains(point) || RegionAt(point) != OverviewTab;
}

inline std::string_view RegionNameAt(Point point) {
    const auto tab = RegionAt(point);
    if (tab == ScornedTab) return Contains(ScornedHub, point) ? "Rasthin's Rest" : "Scorned Wilderness";
    return tab >= FirstRegionTab ? Title(tab) : std::string_view{};
}

inline bool MatchesMainland(const Projection& p) {
    if (!p.Valid()) return false;
    if (std::abs(p.Right.X - 1) >= .0001 || std::abs(p.Right.Y) >= .0001
        || std::abs(p.Up.X) >= .0001 || std::abs(p.Up.Y + 1) >= .0001) return false;
    // Accept both stock Ashenfall bounds and updated/expanded game map bounds that overlap Ashenfall.
    const double minX = p.Center.X - p.HalfWidth, maxX = p.Center.X + p.HalfWidth;
    const double minY = p.Center.Y - p.HalfHeight, maxY = p.Center.Y + p.HalfHeight;
    if (p.HalfWidth < 50000 || p.HalfHeight < 50000) return false;
    return maxX > DefaultMainland.Min.X && minX < DefaultMainland.Max.X
        && maxY > DefaultMainland.Min.Y && minY < DefaultMainland.Max.Y;
}
inline void SyncMainland(const Projection& p) {
    if (!MatchesMainland(p)) { Mainland = DefaultMainland; return; }
    Mainland = {{p.Center.X - p.HalfWidth, p.Center.Y - p.HalfHeight},
                {p.Center.X + p.HalfWidth, p.Center.Y + p.HalfHeight}};
}

struct RasterClip { Point ScreenMin, ScreenMax, RasterMin, RasterMax; };
inline bool ClipRaster(const Projection& active, const MapProjection::Viewport& view, Bounds raster, RasterClip& clip) {
    const auto visibleMin = view.ToUV({0, 0}), visibleMax = view.ToUV({view.Width, view.Height});
    const auto a = active.ToWorld({std::clamp(visibleMin.X, 0.0, 1.0), std::clamp(visibleMin.Y, 0.0, 1.0)});
    const auto b = active.ToWorld({std::clamp(visibleMax.X, 0.0, 1.0), std::clamp(visibleMax.Y, 0.0, 1.0)});
    const Bounds visible{{std::max(a.X, raster.Min.X), std::max(a.Y, raster.Min.Y)},
        {std::min(b.X, raster.Max.X), std::min(b.Y, raster.Max.Y)}};
    if (visible.Min.X >= visible.Max.X || visible.Min.Y >= visible.Max.Y) return false;
    const auto image = raster.Project(active.MinZ, active.MaxZ);
    clip = {view.ToPixel(active.ToUV(visible.Min)), view.ToPixel(active.ToUV(visible.Max)),
        image.ToUV(visible.Min), image.ToUV(visible.Max)};
    return true;
}

struct TabState {
    size_t Active = OverviewTab, Requested = OverviewTab;
    bool Following = false;

    void Pause() {
        Following = false;
        Requested = Active;
    }
    void Show(size_t visible) {
        if (visible == Active) return;
        if (visible != Requested) Following = false;
        Active = Requested = visible;
    }
};

struct LiveArea {
    std::string Name, Key;
    std::vector<Point> Shape;
    size_t Group = Groups.size() - 1;
};
inline std::vector<LiveArea> LiveAreas;
inline nlohmann::json LastLiveRegions = nullptr;
inline bool SyncLiveRegions(const nlohmann::json& rows, TabState& tabs, bool reset=false) {
    if (!rows.is_array() || rows.size() > 256 || (!reset && rows.empty())) return false;
    std::vector<LiveArea> next;
    std::set<std::string> keys;
    for (const auto& row : rows) {
        if (!row.is_object() || !row.contains("Name") || !row["Name"].is_string()
            || !row.contains("Polygon") || !row["Polygon"].is_array()
            || row["Polygon"].size() < 3 || row["Polygon"].size() > 128) continue;
        LiveArea area;
        area.Name = row["Name"].get<std::string>();
        if (area.Name.empty() || area.Name.size() > 256) continue;
        if (row.contains("Path") && !row["Path"].is_string()) continue;
        area.Key = row.value("Path", area.Name);
        if (area.Key.empty() || area.Key.size() > 1024) continue;
        bool valid = true;
        for (const auto& point : row["Polygon"]) {
            if (!point.is_array() || point.size() < 2 || !point[0].is_number() || !point[1].is_number()) { valid = false; break; }
            const Point p{point[0].get<double>(), point[1].get<double>()};
            if (!std::isfinite(p.X) || !std::isfinite(p.Y) || std::abs(p.X) > 1e8 || std::abs(p.Y) > 1e8) { valid = false; break; }
            area.Shape.push_back(p);
        }
        if (!valid) continue;
        const auto bounds = Extent(area.Shape);
        if (bounds.Min.X >= bounds.Max.X || bounds.Min.Y >= bounds.Max.Y) continue;
        if (Scorned.Contains({(bounds.Min.X + bounds.Max.X) / 2, (bounds.Min.Y + bounds.Max.Y) / 2})) continue;
        for (const auto& known : SurveyedSurfaceAreas) if (known.Name == area.Name) { area.Group = known.Group; break; }
        if (keys.insert(area.Key).second) next.push_back(std::move(area));
    }
    if (!rows.empty() && next.empty()) return false;
    // Streaming snapshots contain loaded actors, not deletions from the world atlas.
    if(!reset)for(const auto& area:LiveAreas)if(!keys.contains(area.Key))next.push_back(area);
    if(next.size()>256)return false;
    std::sort(next.begin(),next.end(),[](const auto& a,const auto& b){return a.Key<b.Key;});
    auto signature=nlohmann::json::array();
    for(const auto& area:next){auto polygon=nlohmann::json::array();for(const auto& p:area.Shape)polygon.push_back({p.X,p.Y});signature.push_back({area.Key,area.Name,area.Group,std::move(polygon)});}
    if(!reset&&signature==LastLiveRegions)return false;
    const auto key = [](size_t tab) -> std::string {
        if (IsModTab(tab)) return "mod:" + ModArea(tab).Key();
        if (tab >= FirstRegionTab && tab < TabCount) {
            const auto& area = SurfaceAreas[tab - FirstRegionTab];
            return "region:" + std::string(area.Key.empty() ? area.Name : area.Key);
        }
        return std::to_string(tab);
    };
    const auto active = key(tabs.Active), requested = key(tabs.Requested);
    std::sort(next.begin(), next.end(), [](const auto& a, const auto& b) { return a.Key < b.Key; });
    SurfaceAreas.clear();
    LiveAreas = std::move(next);
    for (const auto& area : LiveAreas) SurfaceAreas.push_back({area.Name, area.Shape, area.Group, area.Key});
    if (LiveAreas.empty()) SurfaceAreas.assign(SurveyedSurfaceAreas.begin(), SurveyedSurfaceAreas.end());
    FirstModTab = TabCount = FirstRegionTab + SurfaceAreas.size();
    const auto restore = [&](const std::string& old) {
        for (size_t tab = 0; tab < TabCount + Registered.size(); ++tab) if (key(tab) == old) return tab;
        return OverviewTab;
    };
    tabs.Active = restore(active); tabs.Requested = restore(requested);
    LastLiveRegions = std::move(signature);
    return true;
}

}
