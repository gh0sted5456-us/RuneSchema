#pragma once
#include "RegionDefinitions.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Pure parser and discovery helper for WorldBuilder cooked pak config tables:
//   DT_<WorldId>_RuneSchemaConfig  (UDataTable with /Script/GameplayTags.GameplayTagTableRow)
// Declared in <ModRoot>/mod.json via "cookedConfigTable" (string or array of strings).
// Row tags:
//   RuneSchema.Config.Meta                    -> metadata JSON object
//   RuneSchema.Config.Region.<RegionId>       -> /regions entry JSON object
//   RuneSchema.Config.RegionBridge.<RegionId> -> optional per-region RegionBridge JSON object
//   RuneSchema.Config.Spawns.<Group>          -> /spawns JSON array/object (AI, Actors, Buildings)
//   RuneSchema.Config.RawPatch.<Name>         -> /raw DataTable patch JSON object
namespace PS::CookedWorldConfig {
using Json = nlohmann::json;

inline constexpr size_t MaxTablesPerMod = 32;
inline constexpr size_t MaxRowsPerTable = 4096;
inline constexpr size_t MaxPayloadBytes = 2 * 1024 * 1024;

struct Row {
    std::string RowName;
    std::string Tag;
    std::string DevComment;
};

struct Meta {
    int Schema = 1;
    std::string WorldId;
    std::string ModId;
    int Version = 0;
    std::string HostMap;
    std::string Level;
    std::optional<std::array<double, 3>> OriginCm;
};

struct NamedDocument {
    std::string Name;
    Json Data;
};

struct ParsedConfig {
    std::optional<Meta> Metadata;
    Json RegionsDocument = Json::object();
    std::vector<NamedDocument> SpawnDocuments;
    std::vector<NamedDocument> RawPatchDocuments;
    size_t RegionCount = 0;
    size_t RegionBridgeCount = 0;
    size_t SpawnGroupCount = 0;
    size_t RawPatchCount = 0;
    std::vector<std::string> Warnings;
};

namespace Detail {
inline std::string Lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

inline bool StartsWithIgnoreCase(std::string_view value, std::string_view prefix) {
    if (value.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(value[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

inline std::string Trim(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return std::string(s.substr(start, end - start));
}
} // namespace Detail

inline bool IsValidCookedTablePath(std::string_view path) {
    if (path.size() < 4 || path.size() > 512) return false;
    if (path.front() != '/') return false;
    if (path.find("..") != std::string_view::npos) return false;
    if (Detail::StartsWithIgnoreCase(path, "/Script/") || Detail::StartsWithIgnoreCase(path, "/Engine/"))
        return false;
    for (unsigned char c : path) {
        if (c <= 32 || c == 127 || c == '\\') return false;
    }
    return true;
}

// Normalizes package-only paths like /Game/Mods/Foo/RuneSchema/DT_Foo_RuneSchemaConfig
// to full object paths /Game/Mods/Foo/RuneSchema/DT_Foo_RuneSchemaConfig.DT_Foo_RuneSchemaConfig.
inline std::string NormalizeCookedTablePath(std::string_view raw) {
    const std::string trimmed = Detail::Trim(raw);
    if (!IsValidCookedTablePath(trimmed)) return {};
    const auto slash = trimmed.rfind('/');
    if (slash == std::string::npos || slash + 1 >= trimmed.size()) return {};
    const auto dot = trimmed.find('.', slash + 1);
    if (dot == std::string::npos) {
        const auto assetName = trimmed.substr(slash + 1);
        return trimmed + "." + assetName;
    }
    if (dot + 1 >= trimmed.size()) return {};
    return trimmed;
}

inline std::vector<std::string> ExtractCookedConfigTablesFromModJson(const Json& modJson) {
    std::vector<std::string> out;
    if (!modJson.is_object()) return out;
    std::set<std::string> seenLower;

    auto addPath = [&](const Json& val) {
        if (!val.is_string()) return;
        const auto normalized = NormalizeCookedTablePath(val.get<std::string>());
        if (normalized.empty()) return;
        if (out.size() >= MaxTablesPerMod) return;
        if (seenLower.insert(Detail::Lower(normalized)).second) {
            out.push_back(normalized);
        }
    };

    for (const char* key : {"cookedConfigTable", "CookedConfigTable", "cookedConfigTables", "CookedConfigTables"}) {
        auto it = modJson.find(key);
        if (it == modJson.end() || it->is_null()) continue;
        if (it->is_string()) {
            addPath(*it);
        } else if (it->is_array()) {
            for (const auto& elem : *it) addPath(elem);
        }
    }
    return out;
}

inline std::vector<std::string> DiscoverCookedConfigTables(const std::filesystem::path& modRoot,
                                                           std::string* errorOut = nullptr) {
    if (errorOut) errorOut->clear();
    std::error_code ec;
    const auto manifestPath = modRoot / "mod.json";
    if (!std::filesystem::is_regular_file(manifestPath, ec) || ec) return {};
    try {
        std::ifstream stream(manifestPath, std::ios::binary);
        if (!stream) return {};
        const auto doc = Json::parse(stream, nullptr, true, true);
        return ExtractCookedConfigTablesFromModJson(doc);
    } catch (const std::exception& err) {
        if (errorOut) *errorOut = err.what();
        return {};
    }
}

inline ParsedConfig ParseRows(const std::vector<Row>& rows, const std::string& owner) {
    ParsedConfig out;
    if (!MapAreas::Owner(owner)) {
        out.Warnings.push_back("Invalid cooked-config owner '" + owner + "'");
        return out;
    }

    std::unordered_map<std::string, Json> regionObjects;
    std::vector<std::string> regionOrder;
    std::unordered_map<std::string, Json> bridgeOverrides;

    const size_t limit = std::min(rows.size(), MaxRowsPerTable);
    if (rows.size() > MaxRowsPerTable) {
        out.Warnings.push_back("Cooked config table exceeded 4096 rows; extra rows ignored");
    }

    for (size_t i = 0; i < limit; ++i) {
        const auto& row = rows[i];
        const std::string tag = Detail::Trim(row.Tag);
        const std::string name = Detail::Trim(row.RowName);
        if (row.DevComment.empty()) continue;
        if (row.DevComment.size() > MaxPayloadBytes) {
            out.Warnings.push_back("Row '" + name + "' exceeds 2 MiB payload limit; skipped");
            continue;
        }

        Json payload;
        try {
            payload = Json::parse(row.DevComment, nullptr, true, true);
        } catch (const std::exception& err) {
            out.Warnings.push_back("Row '" + name + "' has invalid JSON: " + err.what());
            continue;
        }

        const bool isMeta = Detail::Lower(tag) == "runeschema.config.meta" || Detail::Lower(name) == "meta";
        if (isMeta) {
            if (!payload.is_object()) {
                out.Warnings.push_back("Meta row must be a JSON object");
                continue;
            }
            Meta meta;
            meta.Schema = payload.value("schema", 1);
            meta.WorldId = payload.value("worldId", std::string{});
            meta.ModId = payload.value("modId", std::string{});
            meta.Version = payload.value("version", 0);
            meta.HostMap = payload.value("hostMap", std::string{});
            meta.Level = payload.value("level", std::string{});
            if (payload.contains("originCm") && payload["originCm"].is_array() && payload["originCm"].size() == 3
                && payload["originCm"][0].is_number() && payload["originCm"][1].is_number() && payload["originCm"][2].is_number()) {
                meta.OriginCm = std::array<double, 3>{
                    payload["originCm"][0].get<double>(),
                    payload["originCm"][1].get<double>(),
                    payload["originCm"][2].get<double>()
                };
            }
            out.Metadata = std::move(meta);
            continue;
        }

        // RegionBridge_<RegionId> or Tag = RuneSchema.Config.RegionBridge.<RegionId>
        if (Detail::StartsWithIgnoreCase(tag, "RuneSchema.Config.RegionBridge.")
            || Detail::StartsWithIgnoreCase(name, "RegionBridge_")) {
            std::string regionId = Detail::StartsWithIgnoreCase(tag, "RuneSchema.Config.RegionBridge.")
                ? tag.substr(std::string_view("RuneSchema.Config.RegionBridge.").size())
                : name.substr(std::string_view("RegionBridge_").size());
            if (!MapAreas::Id(regionId) || !payload.is_object()) {
                out.Warnings.push_back("Row '" + name + "' has invalid RegionBridge ID or payload");
                continue;
            }
            bridgeOverrides[regionId] = std::move(payload);
            ++out.RegionBridgeCount;
            continue;
        }

        // Region_<RegionId> or Tag = RuneSchema.Config.Region.<RegionId>
        if (Detail::StartsWithIgnoreCase(tag, "RuneSchema.Config.Region.")
            || Detail::StartsWithIgnoreCase(name, "Region_")) {
            std::string regionId = Detail::StartsWithIgnoreCase(tag, "RuneSchema.Config.Region.")
                ? tag.substr(std::string_view("RuneSchema.Config.Region.").size())
                : name.substr(std::string_view("Region_").size());
            if (!MapAreas::Id(regionId) || !payload.is_object()) {
                out.Warnings.push_back("Row '" + name + "' has invalid Region ID or payload");
                continue;
            }
            if (!regionObjects.contains(regionId)) {
                regionOrder.push_back(regionId);
            }
            regionObjects[regionId] = std::move(payload);
            continue;
        }

        // Spawns_* or Tag = RuneSchema.Config.Spawns.*
        if (Detail::StartsWithIgnoreCase(tag, "RuneSchema.Config.Spawns.")
            || Detail::StartsWithIgnoreCase(name, "Spawns_")) {
            if (!payload.is_array() && !payload.is_object()) {
                out.Warnings.push_back("Spawns row '" + name + "' must be a JSON array or object");
                continue;
            }
            if (payload.empty()) continue;
            out.SpawnDocuments.push_back({name.empty() ? tag : name, std::move(payload)});
            ++out.SpawnGroupCount;
            continue;
        }

        // RawPatch_* or Tag = RuneSchema.Config.RawPatch.*
        if (Detail::StartsWithIgnoreCase(tag, "RuneSchema.Config.RawPatch.")
            || Detail::StartsWithIgnoreCase(name, "RawPatch_")) {
            if (!payload.is_object() && !payload.is_array()) {
                out.Warnings.push_back("RawPatch row '" + name + "' must be a JSON object or array");
                continue;
            }
            if (payload.empty()) continue;
            out.RawPatchDocuments.push_back({name.empty() ? tag : name, std::move(payload)});
            ++out.RawPatchCount;
            continue;
        }
    }

    // Merge RegionBridge_<RegionId> rows into their matching Region_<RegionId> object
    // and validate each region independently so one malformed row never discards valid regions.
    for (const auto& regionId : regionOrder) {
        auto obj = std::move(regionObjects[regionId]);
        if (auto it = bridgeOverrides.find(regionId); it != bridgeOverrides.end()) {
            if (!obj.contains("RegionBridge") || obj["RegionBridge"].is_null()) {
                obj["RegionBridge"] = it->second;
            } else if (obj["RegionBridge"].is_object() && it->second.is_object()) {
                // Separate RegionBridge_<Id> row fills missing sub-keys without clobbering inline overrides.
                for (const auto& [k, v] : it->second.items()) {
                    if (!obj["RegionBridge"].contains(k)) {
                        obj["RegionBridge"][k] = v;
                    }
                }
            }
        }
        Json single = Json::object();
        single[regionId] = obj;
        try {
            (void)RegionDefinitions::ParseDocument(single, owner);
            out.RegionsDocument[regionId] = std::move(obj);
            ++out.RegionCount;
        } catch (const std::exception& err) {
            out.Warnings.push_back("Cooked region '" + regionId + "' rejected: " + err.what());
        }
    }

    return out;
}
} // namespace PS::CookedWorldConfig
