#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <map>
#include <string>
#include <string_view>

namespace RuneSchema::RegionBridge::Discovery {
using Used = std::array<bool, 256>;
constexpr int Bits = 64; // Dominion.RevealedMapFogComponent.RevealedMapRegionsBitmap is UInt64
inline bool Valid(int id) { return id > 0 && id < Bits; }

// Explicit IDs are saved identities. Only Plan may resolve a collision.
inline std::optional<std::uint8_t> Claim(Used& used, int requested, const Used& reserved = {}) {
    if (requested != 0) {
        if (!Valid(requested) || used[requested]) return std::nullopt;
        used[requested] = true;
        return static_cast<std::uint8_t>(requested);
    }
    // Keep previous ordering when available. Current L_World occupies 0 through 33.
    for (int high : {31, Bits - 1}) {
        for (int id = high; id >= (high == 31 ? 1 : 32); --id) {
            if (used[id] || reserved[id]) continue;
            used[id] = true;
            return static_cast<std::uint8_t>(id);
        }
    }
    return std::nullopt;
}

// Only strip the engine's PIE package-leaf prefix. Preserve full paths for
// other maps, even when their short name also happens to be L_World.
inline std::string WorldPath(std::string path) {
    const auto start = path.rfind('/') + 1;
    if (path.compare(start,7,"UEDPIE_")!=0) return path;
    const auto end = path.find_first_not_of("0123456789",start+7);
    if (end!=std::string::npos && end>start+7 && path[end]=='_') path.erase(start,end-start+1);
    return path;
}

// Map keys are persistent area keys, or package-relative identities for actors
// with no declaration. Sorting removes registry and UObject iteration order.
using Requests = std::map<std::string, int>;
enum class Result { Assigned, Displaced, Duplicate, Invalid, Full };
struct Assignment {
    int id = 0;
    Result result = Result::Full;
    bool operator==(const Assignment&) const = default;
};
using Assignments = std::map<std::string,Assignment>;

// Allocate the entire declared roster before assigning unlisted streamed
// actors. A distant actor appearing on the server must never move a local
// JSON region. Never mutate a native ID or a character's saved fog bitmap.
inline Assignments Plan(Used occupied, const Requests& declared, const Requests& streamed = {}) {
    Assignments result;
    occupied[0] = true;
    for (const auto* batch : {&declared,&streamed}) {
        Used reserved{};
        std::map<int,std::string> owners;
        for (const auto& [key,id] : *batch) {
            if (result.contains(key) || !Valid(id)) continue;
            reserved[id] = true;
            owners.try_emplace(id,key);
        }
        // Uncontested pins first. Numeric order keeps earlier displacements
        // stable when the mainland expands by another consecutive ID.
        for (const auto& [id,key] : owners) {
            if (auto slot = Claim(occupied,id)) result[key] = {*slot,Result::Assigned};
        }
        for (const auto& [id,key] : owners) {
            if (result.contains(key)) continue;
            if (auto slot = Claim(occupied,0,reserved)) result[key] = {*slot,Result::Displaced};
            else result[key] = {};
        }
        for (const auto& [key,id] : *batch) {
            if (result.contains(key)) continue;
            if (id && !Valid(id)) { result[key] = {0,Result::Invalid}; continue; }
            if (id && batch == &declared) { result[key] = {0,Result::Duplicate}; continue; }
            if (auto slot = Claim(occupied,0,reserved))
                result[key] = {*slot,id ? Result::Displaced : Result::Assigned};
            else result[key] = {};
        }
    }
    return result;
}
}
