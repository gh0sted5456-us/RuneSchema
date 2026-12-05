#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace RuneSchema::RegionBridge::FogMath {

using Point2D = std::pair<double, double>;
using Triangle2D = std::array<Point2D, 3>;

inline Point2D WorldToBoundsUV(
    double worldX,
    double worldY,
    double minX,
    double minY,
    double maxX,
    double maxY) noexcept
{
    const double spanX = (maxX - minX);
    const double spanY = (maxY - minY);
    if (!(spanX > 1e-6) || !(spanY > 1e-6)) {
        return {0.0, 0.0};
    }
    return {
        (worldX - minX) / spanX,
        (worldY - minY) / spanY
    };
}

inline double Cross2D(const Point2D& a, const Point2D& b, const Point2D& c) noexcept {
    return (b.first - a.first) * (c.second - a.second)
         - (b.second - a.second) * (c.first - a.first);
}

inline double DistSq2D(const Point2D& a, const Point2D& b) noexcept {
    const double dx = a.first - b.first;
    const double dy = a.second - b.second;
    return dx * dx + dy * dy;
}

inline bool PointInTriangleCCW(
    const Point2D& p,
    const Point2D& a,
    const Point2D& b,
    const Point2D& c,
    double eps = 1e-7) noexcept
{
    const double c1 = Cross2D(a, b, p);
    const double c2 = Cross2D(b, c, p);
    const double c3 = Cross2D(c, a, p);
    return c1 >= -eps && c2 >= -eps && c3 >= -eps;
}

inline std::vector<Triangle2D> TriangulatePolygon2D(std::span<const Point2D> rawPoints) {
    std::vector<Point2D> pts;
    pts.reserve(rawPoints.size());
    for (const auto& pt : rawPoints) {
        if (!std::isfinite(pt.first) || !std::isfinite(pt.second)) continue;
        if (!pts.empty() && DistSq2D(pts.back(), pt) <= 1e-4) continue;
        pts.push_back(pt);
    }
    while (pts.size() >= 2 && DistSq2D(pts.front(), pts.back()) <= 1e-4) {
        pts.pop_back();
    }

    // Prune collinear vertices before ear clipping.
    bool pruned = true;
    while (pruned && pts.size() >= 3) {
        pruned = false;
        for (size_t i = 0; i < pts.size(); ++i) {
            const auto& prev = pts[(i + pts.size() - 1) % pts.size()];
            const auto& curr = pts[i];
            const auto& next = pts[(i + 1) % pts.size()];
            if (DistSq2D(prev, curr) <= 1e-4 || std::abs(Cross2D(prev, curr, next)) <= 1e-4) {
                pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
                pruned = true;
                break;
            }
        }
    }

    std::vector<Triangle2D> tris;
    if (pts.size() < 3) return tris;
    if (pts.size() == 3) {
        tris.push_back({pts[0], pts[1], pts[2]});
        return tris;
    }

    double signedArea2 = 0.0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % pts.size()];
        signedArea2 += a.first * b.second - b.first * a.second;
    }
    if (std::abs(signedArea2) <= 1e-4) {
        return tris;
    }

    std::vector<size_t> indices(pts.size());
    if (signedArea2 > 0.0) {
        for (size_t i = 0; i < pts.size(); ++i) indices[i] = i;
    } else {
        for (size_t i = 0; i < pts.size(); ++i) indices[i] = pts.size() - 1 - i;
    }

    tris.reserve(pts.size() - 2);
    const size_t maxIterations = pts.size() * pts.size() + 16;
    size_t iterations = 0;

    while (indices.size() > 3 && iterations++ < maxIterations) {
        const size_t m = indices.size();
        bool clippedEar = false;

        for (size_t i = 0; i < m; ++i) {
            const size_t iPrev = indices[(i + m - 1) % m];
            const size_t iCurr = indices[i];
            const size_t iNext = indices[(i + 1) % m];
            const auto& a = pts[iPrev];
            const auto& b = pts[iCurr];
            const auto& c = pts[iNext];

            if (Cross2D(a, b, c) <= 1e-6) continue;

            bool containsOther = false;
            for (size_t j = 0; j < m; ++j) {
                const size_t idx = indices[j];
                if (idx == iPrev || idx == iCurr || idx == iNext) continue;
                const auto& p = pts[idx];
                if (DistSq2D(p, a) <= 1e-4 || DistSq2D(p, b) <= 1e-4 || DistSq2D(p, c) <= 1e-4) {
                    continue;
                }
                if (PointInTriangleCCW(p, a, b, c)) {
                    containsOther = true;
                    break;
                }
            }

            if (!containsOther) {
                tris.push_back({a, b, c});
                indices.erase(indices.begin() + static_cast<std::ptrdiff_t>(i));
                clippedEar = true;
                break;
            }
        }

        if (!clippedEar) {
            // Self-intersecting or nearly degenerate polygon fallback: clip first positive-area ear.
            size_t fallbackIdx = 0;
            for (size_t i = 0; i < m; ++i) {
                const auto& a = pts[indices[(i + m - 1) % m]];
                const auto& b = pts[indices[i]];
                const auto& c = pts[indices[(i + 1) % m]];
                if (Cross2D(a, b, c) > 0.0) {
                    fallbackIdx = i;
                    break;
                }
            }
            const auto& a = pts[indices[(fallbackIdx + m - 1) % m]];
            const auto& b = pts[indices[fallbackIdx]];
            const auto& c = pts[indices[(fallbackIdx + 1) % m]];
            tris.push_back({a, b, c});
            indices.erase(indices.begin() + static_cast<std::ptrdiff_t>(fallbackIdx));
        }
    }

    if (indices.size() == 3) {
        tris.push_back({pts[indices[0]], pts[indices[1]], pts[indices[2]]});
    }
    return tris;
}

inline std::vector<Triangle2D> BuildRegionWorldTriangles(
    double minX,
    double minY,
    double maxX,
    double maxY,
    std::span<const Point2D> polygon)
{
    if (polygon.size() >= 3) {
        auto tris = TriangulatePolygon2D(polygon);
        if (!tris.empty()) return tris;
    }
    const Point2D p0{minX, minY};
    const Point2D p1{maxX, minY};
    const Point2D p2{maxX, maxY};
    const Point2D p3{minX, maxY};
    return {Triangle2D{p0, p1, p2}, Triangle2D{p0, p2, p3}};
}

} // namespace RuneSchema::RegionBridge::FogMath
