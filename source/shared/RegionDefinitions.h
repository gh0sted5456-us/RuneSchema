#pragma once
#include "MapAreas.h"
#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Pure parser and validator for RuneSchema mods/<Mod>/regions/*.json(c) files.
// Each top-level key (except $schema/$Comment metadata) declares one custom region
// (world bounds, display name, optional map image/texture, landing point, tags,
// cross-loader hooks for quests/journal, and embedded map markers).
namespace PS::RegionDefinitions {
using Json = nlohmann::json;

struct Document {
    std::vector<MapAreas::Area> Areas;
    std::vector<MapAreas::Marker> Markers;
};

namespace Detail {
inline constexpr std::array<std::string_view, 32> AllowedAreaKeys{{
    "Id", "Title", "Group", "RegionTag", "WeatherTag", "WeatherType", "WeatherProfileAsset",
    "Description", "World", "Min", "Max", "MinZ", "MaxZ", "Overview", "Polygon",
    "Image", "MapTexture", "MapLayer", "LandingLocation", "TeleportTargetName",
    "QuestRegion", "JournalMapRegion", "JournalRegionId",
    "RegionId", "PowerLevel", "SpawnNativeRegion", "ShowBanner",
    "BannerOnEveryEntry", "BannerCooldownSeconds", "EnableFarSystems",
    "RegionBridge", "Patrols"
}};
inline constexpr std::array<std::string_view, 5> AllowedMarkerKeys{{
    "Id", "Label", "Kind", "World", "Location"
}};
inline bool IsAllowed(std::string_view key, const auto& allowed) {
    return key.starts_with('$') || std::find(allowed.begin(), allowed.end(), key) != allowed.end();
}
}

inline Document ParseDocument(const Json& data, const std::string& owner) {
    if (!data.is_object())
        throw std::runtime_error("A /regions file must be a JSON object mapping region IDs to definitions");
    if (!MapAreas::Owner(owner))
        throw std::runtime_error("Region owner '" + owner + "' is not a valid mod name");

    Document out;
    std::set<std::string> seenAreas, seenMarkers;
    for (const auto& [key, entry] : data.items()) {
        if (key.starts_with('$')) continue;
        if (!MapAreas::Id(key))
            throw std::runtime_error("Region key '" + key + "' must be 1-64 letters, digits, '_', '-' or '.'");
        if (!entry.is_object())
            throw std::runtime_error("Region '" + key + "' must be a JSON object");

        for (const auto& [field, _] : entry.items()) {
            if (field == "Markers") continue;
            if (!Detail::IsAllowed(field, Detail::AllowedAreaKeys))
                throw std::runtime_error("Region '" + key + "' has unknown field '" + field + "'");
        }

        Json normalized = entry;
        normalized.erase("Markers");
        if (normalized.contains("Id")) {
            if (!normalized["Id"].is_string() || normalized["Id"].get<std::string>() != key)
                throw std::runtime_error("Region '" + key + "' Id field must match its object key");
        } else {
            normalized["Id"] = key;
        }

        auto area = MapAreas::ParseArea(normalized, owner);
        if (!seenAreas.insert(area.Id).second)
            throw std::runtime_error("Duplicate region ID '" + area.Id + "' in the same file");

        if (entry.contains("Markers") && !entry["Markers"].is_null()) {
            const auto& markers = entry["Markers"];
            if (!markers.is_array())
                throw std::runtime_error("Region '" + key + "' Markers must be an array");
            if (markers.size() > MapAreas::MaxMarkersPerOwner)
                throw std::runtime_error("Region '" + key + "' defines more than 1024 markers");
            for (const auto& rawMarker : markers) {
                if (!rawMarker.is_object())
                    throw std::runtime_error("Region '" + key + "' marker entries must be objects");
                for (const auto& [field, _] : rawMarker.items()) {
                    if (!Detail::IsAllowed(field, Detail::AllowedMarkerKeys))
                        throw std::runtime_error("Region '" + key + "' marker has unknown field '" + field + "'");
                }
                Json markerBody = rawMarker;
                if (!markerBody.contains("World") || markerBody["World"].is_null())
                    markerBody["World"] = area.World;
                auto marker = MapAreas::ParseMarker(markerBody, owner);
                if (!seenMarkers.insert(marker.Id).second)
                    throw std::runtime_error("Duplicate marker ID '" + marker.Id + "' in /regions file");
                out.Markers.push_back(std::move(marker));
            }
        }
        out.Areas.push_back(std::move(area));
    }
    return out;
}
}
