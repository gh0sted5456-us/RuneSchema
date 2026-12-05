#pragma once

#include "MapAreas.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

// Migrates legacy WorldBuilder region Lua companion scripts
// (ue4ss/*WorldBuilderMainland/Scripts/main.lua and ue4ss/*WorldBuilderPatrols/Scripts/main.lua)
// into native declarative MapAreas::Area fields handled directly by RuneSchema.RegionBridge.dll,
// and identifies retired Lua companion packages so UE4SS skips spinning up redundant Lua loops.
namespace PS::RegionLegacyLuaMigration {

namespace Detail {

inline std::string Lower(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

inline std::string Trim(std::string_view sv) {
    const auto first = sv.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const auto last = sv.find_last_not_of(" \t\r\n");
    return std::string(sv.substr(first, last - first + 1));
}

inline std::string ReadFileBounded(const std::filesystem::path& path, size_t maxBytes = 512 * 1024) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return {};
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz == 0 || sz > maxBytes) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::string buf(static_cast<size_t>(sz), '\0');
    in.read(buf.data(), static_cast<std::streamsize>(sz));
    return buf;
}

// Extracts the balanced `{ ... }` block starting at or after `local <varName> = {`.
inline std::string ExtractLocalTableBlock(const std::string& src, std::string_view varName) {
    const std::string needle = "local " + std::string(varName);
    size_t pos = 0;
    while ((pos = src.find(needle, pos)) != std::string::npos) {
        const size_t after = pos + needle.size();
        if (after < src.size() && (std::isalnum(static_cast<unsigned char>(src[after])) || src[after] == '_')) {
            pos = after;
            continue;
        }
        size_t eq = src.find('=', after);
        if (eq == std::string::npos) return {};
        size_t brace = src.find('{', eq + 1);
        if (brace == std::string::npos) return {};
        // Ensure only whitespace between '=' and '{'
        bool onlyWs = true;
        for (size_t i = eq + 1; i < brace; ++i) {
            if (!std::isspace(static_cast<unsigned char>(src[i]))) { onlyWs = false; break; }
        }
        if (!onlyWs) {
            pos = after;
            continue;
        }
        int depth = 0;
        bool inStr = false;
        char quote = '\0';
        for (size_t i = brace; i < src.size(); ++i) {
            const char c = src[i];
            if (inStr) {
                if (c == '\\' && i + 1 < src.size()) { ++i; continue; }
                if (c == quote) inStr = false;
                continue;
            }
            if (c == '"' || c == '\'') { inStr = true; quote = c; continue; }
            if (c == '-' && i + 1 < src.size() && src[i + 1] == '-') {
                const auto nl = src.find('\n', i + 2);
                if (nl == std::string::npos) break;
                i = nl;
                continue;
            }
            if (c == '{') ++depth;
            else if (c == '}') {
                if (--depth == 0) return src.substr(brace + 1, i - brace - 1);
            }
        }
        return {};
    }
    return {};
}

// Splits top-level `{ ... }` child blocks inside a table body.
inline std::vector<std::string> SplitChildBlocks(std::string_view tableBody) {
    std::vector<std::string> out;
    int depth = 0;
    size_t blockStart = 0;
    bool inStr = false;
    char quote = '\0';
    for (size_t i = 0; i < tableBody.size(); ++i) {
        const char c = tableBody[i];
        if (inStr) {
            if (c == '\\' && i + 1 < tableBody.size()) { ++i; continue; }
            if (c == quote) inStr = false;
            continue;
        }
        if (c == '"' || c == '\'') { inStr = true; quote = c; continue; }
        if (c == '-' && i + 1 < tableBody.size() && tableBody[i + 1] == '-') {
            const auto nl = tableBody.find('\n', i + 2);
            if (nl == std::string_view::npos) break;
            i = nl;
            continue;
        }
        if (c == '{') {
            if (depth == 0) blockStart = i + 1;
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0) {
                out.emplace_back(tableBody.substr(blockStart, i - blockStart));
            }
        }
    }
    return out;
}

inline std::optional<std::string> FindLuaStringField(const std::string& row, const std::string& key) {
    const std::regex re("\\b" + key + "\\s*=\\s*\"([^\"]*)\"");
    std::smatch m;
    if (std::regex_search(row, m, re)) return m[1].str();
    return std::nullopt;
}

inline std::optional<double> FindLuaNumberField(const std::string& row, const std::string& key) {
    const std::regex re("\\b" + key + "\\s*=\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)");
    std::smatch m;
    if (std::regex_search(row, m, re)) {
        try { return std::stod(m[1].str()); } catch (...) {}
    }
    return std::nullopt;
}

inline std::optional<std::array<double, 3>> FindLuaXYZ(const std::string& text) {
    static const std::regex re(
        "\\{\\s*X\\s*=\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)\\s*,\\s*"
        "Y\\s*=\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)\\s*,\\s*"
        "Z\\s*=\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)\\s*\\}");
    std::smatch m;
    if (std::regex_search(text, m, re)) {
        try {
            return std::array<double, 3>{std::stod(m[1].str()), std::stod(m[2].str()), std::stod(m[3].str())};
        } catch (...) {}
    }
    return std::nullopt;
}

inline std::string FindNestedBraceField(const std::string& row, const std::string& key) {
    const std::regex re("\\b" + key + "\\s*=\\s*\\{");
    std::smatch m;
    if (!std::regex_search(row, m, re)) return {};
    const size_t openBrace = static_cast<size_t>(m.position() + m.length() - 1);
    int depth = 0;
    bool inStr = false;
    char quote = '\0';
    for (size_t i = openBrace; i < row.size(); ++i) {
        const char c = row[i];
        if (inStr) {
            if (c == '\\' && i + 1 < row.size()) { ++i; continue; }
            if (c == quote) inStr = false;
            continue;
        }
        if (c == '"' || c == '\'') { inStr = true; quote = c; continue; }
        if (c == '{') ++depth;
        else if (c == '}') {
            if (--depth == 0) return row.substr(openBrace + 1, i - openBrace - 1);
        }
    }
    return {};
}

} // namespace Detail

inline bool IsRetiredRegionLuaPackageName(std::string_view packageName) noexcept {
    const auto low = Detail::Lower(packageName);
    return low.ends_with("worldbuildermainland")
        || low.ends_with("worldbuilderpatrols")
        || low.ends_with("worldbuilderboundary")
        || low.ends_with("worldbuilderwater")
        || low.ends_with("worldbuildercave");
}

inline bool IsRegionBridgePluginEnabled(const std::filesystem::path& runeSchemaRoot) noexcept {
    std::error_code ec;
    const auto deployedDir = runeSchemaRoot / "dlls" / "plugins" / "RuneSchema.RegionBridge";
    const auto sourceDir = runeSchemaRoot / "plugins" / "RuneSchema.RegionBridge";
    const bool exists = (std::filesystem::is_directory(deployedDir, ec) && !ec)
        || (ec.clear(), std::filesystem::is_directory(sourceDir, ec) && !ec);
    if (!exists) return false;
    const auto pluginsTxt = runeSchemaRoot / "settings" / "plugins.txt";
    if (!std::filesystem::is_regular_file(pluginsTxt, ec) || ec) return true;
    try {
        std::ifstream in(pluginsTxt);
        std::string line;
        while (std::getline(in, line)) {
            const auto hash = line.find('#');
            if (hash != std::string::npos) line.erase(hash);
            const auto semi = line.find(';');
            if (semi != std::string::npos) line.erase(semi);
            const auto sep = line.find_first_of("=:");
            if (sep == std::string::npos) continue;
            const auto key = Detail::Lower(Detail::Trim(std::string_view(line).substr(0, sep)));
            if (key != "runeschema.regionbridge") continue;
            const auto val = Detail::Lower(Detail::Trim(std::string_view(line).substr(sep + 1)));
            return !(val == "0" || val == "false" || val == "off" || val == "disabled");
        }
    } catch (...) {}
    return true;
}

inline void ParseMainlandLuaInto(const std::string& luaSrc, const std::string& owner, MapAreas::MainlandAttachment& dst) {
    if (luaSrc.empty()) return;

    std::string rootPrefix = "/Game/Mods/" + owner + "/";
    {
        static const std::regex rootRe(R"re(local\s+root\s*=\s*"([^"]+)")re");
        std::smatch m;
        if (std::regex_search(luaSrc, m, rootRe)) {
            rootPrefix = m[1].str();
            if (!rootPrefix.empty() && rootPrefix.back() != '/') rootPrefix.push_back('/');
        }
    }

    const auto hasLevelPkg = [&](std::string_view pkg) {
        const auto low = Detail::Lower(pkg);
        if (!dst.Level.empty() && Detail::Lower(dst.Level) == low) return true;
        return std::any_of(dst.Levels.begin(), dst.Levels.end(), [&](const MapAreas::MainlandLevelEntry& e) {
            return Detail::Lower(e.Level) == low;
        });
    };

    if (const auto levelsBody = Detail::ExtractLocalTableBlock(luaSrc, "levels"); !levelsBody.empty()) {
        for (const auto& row : Detail::SplitChildBlocks(levelsBody)) {
            std::string pkg;
            std::string instance;
            std::array<double, 3> origin{0.0, 0.0, 0.0};
            if (const auto pathOpt = Detail::FindLuaStringField(row, "path")) {
                pkg = MapAreas::NormalizeMainlandLevelPackage(*pathOpt);
                instance = Detail::FindLuaStringField(row, "instance").value_or(std::string{});
                if (const auto xyz = Detail::FindLuaXYZ(row)) origin = *xyz;
            } else {
                // Tuple syntax: {"L_RedCastleVillage", {X=138600, Y=-112400, Z=9016.45375}}
                static const std::regex firstStrRe("\"([^\"]+)\"");
                std::smatch sm;
                if (std::regex_search(row, sm, firstStrRe)) {
                    std::string rawName = sm[1].str();
                    if (!rawName.empty() && rawName.front() != '/') rawName = rootPrefix + rawName;
                    pkg = MapAreas::NormalizeMainlandLevelPackage(std::move(rawName));
                    if (const auto xyz = Detail::FindLuaXYZ(row)) origin = *xyz;
                }
            }
            if (pkg.empty() || !MapAreas::OwnedMainlandPackage(pkg, owner)) continue;
            if (dst.Level.empty()) {
                dst.Level = pkg;
                dst.Origin = origin;
            }
            if (!hasLevelPkg(pkg) || (dst.Levels.empty() && Detail::Lower(dst.Level) == Detail::Lower(pkg))) {
                const bool inList = std::any_of(dst.Levels.begin(), dst.Levels.end(), [&](const auto& e) {
                    return Detail::Lower(e.Level) == Detail::Lower(pkg);
                });
                if (!inList) {
                    dst.Levels.push_back(MapAreas::MainlandLevelEntry{std::move(pkg), origin, {0.0, 0.0, 0.0}, std::move(instance)});
                }
            }
        }
    }

    if (const auto instBody = Detail::ExtractLocalTableBlock(luaSrc, "instances"); !instBody.empty() && dst.Instances.empty()) {
        for (const auto& row : Detail::SplitChildBlocks(instBody)) {
            const auto pathOpt = Detail::FindLuaStringField(row, "path");
            const auto meshOpt = Detail::FindLuaStringField(row, "mesh");
            const auto countOpt = Detail::FindLuaNumberField(row, "count");
            if (!pathOpt || !meshOpt || !countOpt) continue;
            MapAreas::MainlandInstanceEdit ie;
            ie.Path = *pathOpt;
            ie.Type = Detail::FindLuaStringField(row, "type").value_or("FoliageInstancedStaticMeshComponent");
            ie.Mesh = *meshOpt;
            ie.Count = static_cast<int32_t>(*countOpt);
            const auto ptsBody = Detail::FindNestedBraceField(row, "points");
            for (const auto& ptRow : Detail::SplitChildBlocks(ptsBody)) {
                const auto idxOpt = Detail::FindLuaNumberField(ptRow, "index");
                const auto xyzOpt = Detail::FindLuaXYZ(ptRow);
                if (idxOpt && xyzOpt) {
                    ie.Points.push_back({static_cast<int32_t>(*idxOpt), *xyzOpt});
                }
            }
            if (!ie.Points.empty() && MapAreas::ObjectPath(ie.Path) && MapAreas::ObjectPath(ie.Mesh)) {
                dst.Instances.push_back(std::move(ie));
            }
        }
    }

    if (const auto gndBody = Detail::ExtractLocalTableBlock(luaSrc, "ground"); !gndBody.empty() && dst.Ground.empty()) {
        for (const auto& row : Detail::SplitChildBlocks(gndBody)) {
            const auto pathOpt = Detail::FindLuaStringField(row, "path");
            const auto collOpt = Detail::FindLuaStringField(row, "collision");
            const auto tagOpt = Detail::FindLuaStringField(row, "tag");
            const auto meshOpt = Detail::FindLuaStringField(row, "mesh");
            const auto xyzOpt = Detail::FindLuaXYZ(row);
            if (!pathOpt || !collOpt || !tagOpt || !meshOpt || !xyzOpt) continue;
            MapAreas::MainlandGroundEdit ge;
            ge.Path = *pathOpt;
            ge.Collision = *collOpt;
            ge.Type = Detail::FindLuaStringField(row, "type").value_or("LandscapeHeightfieldCollisionComponent");
            ge.At = *xyzOpt;
            ge.Tag = *tagOpt;
            ge.Mesh = *meshOpt;
            if (MapAreas::ObjectPath(ge.Path) && MapAreas::ObjectPath(ge.Collision) && MapAreas::ObjectPath(ge.Mesh)) {
                dst.Ground.push_back(std::move(ge));
            }
        }
    }

    if (const auto remBody = Detail::ExtractLocalTableBlock(luaSrc, "removals"); !remBody.empty() && dst.Removals.empty()) {
        for (const auto& row : Detail::SplitChildBlocks(remBody)) {
            const auto pathOpt = Detail::FindLuaStringField(row, "path");
            const auto meshOpt = Detail::FindLuaStringField(row, "mesh");
            const auto xyzOpt = Detail::FindLuaXYZ(row);
            if (!pathOpt || !meshOpt || !xyzOpt) continue;
            if (MapAreas::ObjectPath(*pathOpt) && MapAreas::ObjectPath(*meshOpt)) {
                dst.Removals.push_back({*pathOpt, *meshOpt, *xyzOpt});
            }
        }
    }

    // Legacy openTrialBoundary pattern (e.g. AstralCastleWars Withering Glade Coalridge boundary opening)
    if (dst.BoundaryOpenings.empty() && luaSrc.find("BP_WorldBoundary_C") != std::string::npos) {
        std::string actorMatch;
        {
            static const std::regex findRe(R"re(GetFullName\(\):find\("([^"]+)")re");
            std::smatch fm;
            if (std::regex_search(luaSrc, fm, findRe)) actorMatch = fm[1].str();
        }
        static const std::regex posRe(
            R"(\(\s*([-+]?\d+(?:\.\d+)?)\s*-\s*here\.X\s*\)\s*\*\s*tangent\.X\s*\+\s*\(\s*([-+]?\d+(?:\.\d+)?)\s*-\s*here\.Y\s*\)\s*\*\s*tangent\.Y)");
        std::smatch pm;
        if (std::regex_search(luaSrc, pm, posRe)) {
            try {
                MapAreas::MainlandBoundaryOpening bo;
                bo.ActorMatch = std::move(actorMatch);
                bo.At = {std::stod(pm[1].str()), std::stod(pm[2].str())};
                bo.HalfWidthCm = Detail::FindLuaNumberField(luaSrc, "gap").value_or(510.0);
                static const std::regex streamWaitRe(R"(streams\.([A-Za-z0-9_]+):IsLevelLoaded\(\))");
                std::smatch wm;
                if (std::regex_search(luaSrc, wm, streamWaitRe)) {
                    const auto candidate = MapAreas::NormalizeMainlandLevelPackage(rootPrefix + wm[1].str());
                    if (MapAreas::OwnedMainlandPackage(candidate, owner)) bo.WaitForLevel = candidate;
                }
                dst.BoundaryOpenings.push_back(std::move(bo));
            } catch (...) {}
        }
    }
}

inline void ParsePatrolsLuaInto(const std::string& luaSrc, std::vector<MapAreas::RegionPatrol>& dst) {
    if (luaSrc.empty()) return;
    const auto patrolsBody = Detail::ExtractLocalTableBlock(luaSrc, "patrols");
    if (patrolsBody.empty()) return;

    for (const auto& row : Detail::SplitChildBlocks(patrolsBody)) {
        const auto tagOpt = Detail::FindLuaStringField(row, "tag");
        const auto clsOpt = Detail::FindLuaStringField(row, "class");
        if (!tagOpt || !clsOpt || tagOpt->empty() || !MapAreas::ObjectPath(*clsOpt)) continue;
        const bool exists = std::any_of(dst.begin(), dst.end(), [&](const MapAreas::RegionPatrol& ex) {
            return Detail::Lower(ex.Tag) == Detail::Lower(*tagOpt);
        });
        if (exists) continue;

        MapAreas::RegionPatrol p;
        p.Tag = *tagOpt;
        p.Class = *clsOpt;
        const auto speed = Detail::FindLuaStringField(row, "speed").value_or("walk");
        p.Speed = (speed == "run") ? "run" : "walk";
        const auto mode = Detail::FindLuaStringField(row, "mode").value_or("loop");
        p.Mode = (mode == "pingPong" || mode == "oneWay") ? mode : "loop";
        p.Delay = std::clamp(Detail::FindLuaNumberField(row, "delay").value_or(0.0), 0.0, 86400.0);
        const auto respawn = Detail::FindLuaStringField(row, "respawn").value_or("timer");
        p.Respawn = (respawn == "onReentry" || respawn == "none") ? respawn : "timer";
        p.Seconds = std::clamp(Detail::FindLuaNumberField(row, "seconds").value_or(30.0), 0.0, 86400.0);
        p.Aggro = std::clamp(Detail::FindLuaNumberField(row, "aggro").value_or(1500.0), 0.0, 100000.0);

        const auto waitsBody = Detail::FindNestedBraceField(row, "waits");
        if (!waitsBody.empty()) {
            static const std::regex numRe(R"([-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)");
            for (std::sregex_iterator it(waitsBody.begin(), waitsBody.end(), numRe), end; it != end; ++it) {
                try {
                    p.Waits.push_back(std::clamp(std::stod(it->str()), 0.0, 86400.0));
                } catch (...) {}
            }
        }
        dst.push_back(std::move(p));
    }
}

inline void EnrichAreasFromLegacyLua(
    const std::filesystem::path& modRoot,
    const std::string& owner,
    std::vector<MapAreas::Area>& areas)
{
    if (areas.empty()) return;
    std::error_code ec;
    const auto ueDir = modRoot / "ue4ss";
    if (!std::filesystem::is_directory(ueDir, ec) || ec) return;

    std::vector<std::filesystem::path> pkgDirs;
    for (const auto& entry : std::filesystem::directory_iterator(ueDir, ec)) {
        if (ec) break;
        if (entry.is_directory(ec) && !entry.is_symlink(ec)) {
            pkgDirs.push_back(entry.path());
        }
    }
    std::sort(pkgDirs.begin(), pkgDirs.end());

    for (const auto& pkgDir : pkgDirs) {
        const auto pkgName = pkgDir.filename().string();
        if (!IsRetiredRegionLuaPackageName(pkgName)) continue;

        std::filesystem::path scriptPath = pkgDir / "Scripts" / "main.lua";
        if (!std::filesystem::is_regular_file(scriptPath, ec)) {
            scriptPath = pkgDir / "scripts" / "main.lua";
        }
        const auto luaSrc = Detail::ReadFileBounded(scriptPath);
        if (luaSrc.empty()) continue;

        const auto lowPkg = Detail::Lower(pkgName);
        if (lowPkg.ends_with("worldbuildermainland")) {
            MapAreas::Area* target = nullptr;
            for (auto& area : areas) {
                if (MapAreas::SameWorld(MapAreas::DefaultWorld, area.World)) {
                    target = &area;
                    break;
                }
            }
            if (target) {
                MapAreas::MainlandAttachment merged = target->Mainland.value_or(MapAreas::MainlandAttachment{});
                ParseMainlandLuaInto(luaSrc, owner, merged);
                if (!merged.Level.empty() || !merged.Levels.empty()) {
                    target->Mainland = std::move(merged);
                }
            }
        } else if (lowPkg.ends_with("worldbuilderpatrols")) {
            ParsePatrolsLuaInto(luaSrc, areas.front().Patrols);
        }
    }
}

} // namespace PS::RegionLegacyLuaMigration
