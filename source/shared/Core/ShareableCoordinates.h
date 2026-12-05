#pragma once
// Parses, validates, and formats shareable world coordinates (cm) for Helpy Teleport.
// Supports X=.. Y=.. Z=.., X .. Y .. Z .., comma/space tuples, Unreal FVector strings,
// JSON-like {"X":..,"Y":..,"Z":..}, and builds safe local streaming projections when
// teleporting to direct coordinates outside the native mainland map or registered regions.

#include "Core/MapProjection.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::ShareableCoordinates {

inline constexpr double MaxWorldXY = 5000000.0; // +/- 50 km in Unreal cm
inline constexpr double MaxWorldZ  = 1000000.0; // +/- 10 km vertical in Unreal cm
inline constexpr double LocalStreamHalfExtent = 50000.0; // 500m x 500m local streaming window

struct Parsed {
    double X = 0.0;
    double Y = 0.0;
    std::optional<double> Z;
};

inline bool Validate(double x, double y, std::optional<double> z = {}, std::string* error = nullptr) {
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > MaxWorldXY || std::abs(y) > MaxWorldXY) {
        if (error) *error = "World X and Y must be finite coordinates within +/- 5,000,000 cm.";
        return false;
    }
    if (z.has_value() && (!std::isfinite(*z) || std::abs(*z) > MaxWorldZ)) {
        if (error) *error = "World Z height must be finite and within +/- 1,000,000 cm.";
        return false;
    }
    return true;
}

inline void RequireValid(double x, double y, std::optional<double> z = {}) {
    std::string err;
    if (!Validate(x, y, z, &err)) throw std::runtime_error(err);
}

inline std::string Format(double x, double y, std::optional<double> z = {}) {
    char buf[160]{};
    if (z.has_value() && std::isfinite(*z)) {
        std::snprintf(buf, sizeof(buf), "X=%.0f Y=%.0f Z=%.0f", x, y, *z);
    } else {
        std::snprintf(buf, sizeof(buf), "X=%.0f Y=%.0f", x, y);
    }
    return buf;
}

namespace Detail {
inline bool IsSep(char c) {
    return std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == ';' || c == '(' || c == ')'
        || c == '[' || c == ']' || c == '{' || c == '}' || c == '"' || c == '\'';
}

inline bool TryReadDouble(std::string_view sv, std::size_t& pos, double& out) {
    while (pos < sv.size() && std::isspace(static_cast<unsigned char>(sv[pos]))) ++pos;
    if (pos >= sv.size()) return false;
    const char* begin = sv.data() + pos;
    const char* end = sv.data() + sv.size();
    // Skip leading '+' because std::from_chars rejects '+'
    if (*begin == '+') {
        ++begin;
        if (begin >= end || (!std::isdigit(static_cast<unsigned char>(*begin)) && *begin != '.'))
            return false;
    }
    double val = 0.0;
    const auto res = std::from_chars(begin, end, val, std::chars_format::general);
    if (res.ec != std::errc{} || res.ptr == begin || !std::isfinite(val)) return false;
    pos = static_cast<std::size_t>(res.ptr - sv.data());
    out = val;
    return true;
}
} // namespace Detail

inline bool Parse(std::string_view input, Parsed& out, std::string* error = nullptr) {
    out = {};
    // Strip optional leading slash command like "/tp " or "/teleport "
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.front()))) input.remove_prefix(1);
    if (!input.empty() && input.front() == '/') {
        std::size_t sp = 0;
        while (sp < input.size() && !std::isspace(static_cast<unsigned char>(input[sp]))) ++sp;
        input.remove_prefix(sp);
    }

    bool hasX = false, hasY = false, hasZ = false;
    bool anyLabeled = false, anyUnlabeled = false;
    double labeledX = 0.0, labeledY = 0.0, labeledZ = 0.0;
    std::vector<double> positional;

    std::size_t i = 0;
    while (i < input.size()) {
        if (Detail::IsSep(input[i])) { ++i; continue; }

        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(input[i])));
        if (ch == 'X' || ch == 'Y' || ch == 'Z') {
            std::size_t p = i + 1;
            while (p < input.size() && (std::isspace(static_cast<unsigned char>(input[p])) || input[p] == '"' || input[p] == '\'')) ++p;
            if (p < input.size() && (input[p] == '=' || input[p] == ':')) {
                ++p;
            }
            double val = 0.0;
            if (Detail::TryReadDouble(input, p, val)) {
                anyLabeled = true;
                if (ch == 'X') {
                    if (hasX) { if (error) *error = "Duplicate X coordinate in input."; return false; }
                    hasX = true; labeledX = val;
                } else if (ch == 'Y') {
                    if (hasY) { if (error) *error = "Duplicate Y coordinate in input."; return false; }
                    hasY = true; labeledY = val;
                } else {
                    if (hasZ) { if (error) *error = "Duplicate Z coordinate in input."; return false; }
                    hasZ = true; labeledZ = val;
                }
                i = p;
                continue;
            }
        }

        double val = 0.0;
        std::size_t p = i;
        if (Detail::TryReadDouble(input, p, val)) {
            anyUnlabeled = true;
            positional.push_back(val);
            i = p;
            // Skip optional unit suffix right after a number, e.g. "cm"
            if (i + 1 < input.size()
                && std::tolower(static_cast<unsigned char>(input[i])) == 'c'
                && std::tolower(static_cast<unsigned char>(input[i + 1])) == 'm'
                && (i + 2 == input.size() || Detail::IsSep(input[i + 2]))) {
                i += 2;
            }
            continue;
        }

        // Ignore trailing annotations like "(ground)" or "| Ashenfall" once we already parsed X & Y
        if ((anyLabeled && hasX && hasY) || (!anyLabeled && positional.size() >= 2)) {
            break;
        }
        if (error) *error = "Enter coordinates like 'X=12450 Y=-38120 Z=4210' or '12450, -38120'.";
        return false;
    }

    if (anyLabeled && anyUnlabeled) {
        if (error) *error = "Do not mix labeled (X=...) and unlabeled numbers.";
        return false;
    }
    if (anyLabeled) {
        if (!hasX || !hasY) {
            if (error) *error = "Both X and Y coordinates are required.";
            return false;
        }
        out.X = labeledX;
        out.Y = labeledY;
        if (hasZ) out.Z = labeledZ;
        return Validate(out.X, out.Y, out.Z, error);
    }
    if (positional.size() < 2 || positional.size() > 3) {
        if (error) *error = "Enter 2 or 3 coordinates: 'X, Y' or 'X, Y, Z'.";
        return false;
    }
    out.X = positional[0];
    out.Y = positional[1];
    if (positional.size() == 3) out.Z = positional[2];
    return Validate(out.X, out.Y, out.Z, error);
}

inline MapProjection::Projection WidenZForHint(MapProjection::Projection proj, std::optional<double> zHint) {
    if (zHint.has_value() && std::isfinite(*zHint)) {
        proj.MinZ = std::min(proj.MinZ, *zHint - 50000.0);
        proj.MaxZ = std::max(proj.MaxZ, *zHint + 50000.0);
    }
    return proj;
}

inline MapProjection::Projection LocalProjection(MapProjection::Point point,
    const MapProjection::Projection& worldProj = {}, std::optional<double> zHint = {}) {
    RequireValid(point.X, point.Y, zHint);
    if (worldProj.Valid() && worldProj.Contains(point)) {
        return WidenZForHint(worldProj, zHint);
    }
    MapProjection::Projection local{};
    local.Center = point;
    local.Right = {1.0, 0.0};
    local.Up = {0.0, 1.0};
    local.HalfWidth = LocalStreamHalfExtent;
    local.HalfHeight = LocalStreamHalfExtent;
    local.MinZ = worldProj.Valid() ? worldProj.MinZ : -100000.0;
    local.MaxZ = worldProj.Valid() ? worldProj.MaxZ : 100000.0;
    return WidenZForHint(local, zHint);
}

} // namespace PS::ShareableCoordinates
