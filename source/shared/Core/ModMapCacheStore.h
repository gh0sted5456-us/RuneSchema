#pragma once
#if defined(RUNESCHEMA_CORE_RUST)
#include "runeschema_core.h"
#endif

#include "Core/RuneSchemaDataRoot.h"
#include "MapAreas.h"
#include "RegionDefinitions.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <Windows.h>
#endif

// Persistent Mod Map Cache shared by RuneSchema Core, RuneSchema.RegionBridge, and Helpy.
// Retains modded regions, custom realms, stackable landmass map layers, markers, and
// exported/copied PNG map tiles under <CacheDirectory>/mod-maps/ (and optional per-mod
// <ModDir>/cache/mod-maps/) so Helpy's World Map and Minimap display modded maps both
// during live gameplay (including cooked-only UTexture2D map layers) and offline afterwards.
namespace PS::ModMapCacheStore {

using Json = nlohmann::json;
inline constexpr int32_t SchemaVersion = 1;
inline constexpr std::string_view VirtualImagePrefix = "ModMapCache/";

namespace Detail {

inline std::string Lower(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

inline std::string SanitizeSegment(std::string_view sv) {
    std::string out;
    out.reserve(std::min<size_t>(sv.size(), 64));
    for (unsigned char c : sv) {
        if (std::isalnum(c) || c == '_' || c == '-') out.push_back(static_cast<char>(c));
        else if (c == '.' || c == ' ') out.push_back('_');
        if (out.size() >= 64) break;
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    return out.empty() ? std::string("map") : out;
}

inline uint32_t Crc32(const uint8_t* data, size_t len, uint32_t crc = 0u) noexcept {
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

inline void AppendU32BE(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

inline void AppendChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* payload, size_t len) {
    AppendU32BE(out, static_cast<uint32_t>(len));
    const size_t typeOffset = out.size();
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(type), reinterpret_cast<const uint8_t*>(type) + 4);
    if (len > 0 && payload) out.insert(out.end(), payload, payload + len);
    const uint32_t crc = Crc32(out.data() + typeOffset, 4 + len);
    AppendU32BE(out, crc);
}

inline bool AtomicWriteBytes(const std::filesystem::path& target, const void* data, size_t size) {
    if (target.empty()) return false;
    try {
        RuneSchemaData::Safe(target.parent_path());
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) return false;
        RuneSchemaData::Safe(target);
#if defined(_WIN32)
        const auto tmp = std::filesystem::path(
            target.wstring() + L"." + std::to_wstring(::GetCurrentProcessId()) + L"." + std::to_wstring(::GetTickCount64()) + L".tmp");
#else
        const auto tmp = std::filesystem::path(target.string() + ".tmp");
#endif
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            if (size > 0 && data) out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
            out.flush();
            if (!out) {
                std::filesystem::remove(tmp, ec);
                return false;
            }
        }
#if defined(_WIN32)
        if (!::MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
#else
        std::filesystem::rename(tmp, target, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
#endif
        return true;
    } catch (...) {
        return false;
    }
}

inline int64_t EpochSecondsNow() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace Detail

// Encodes straight RGBA8 pixels into a valid RFC-2083 PNG byte buffer (stored deflate blocks).
inline std::vector<uint8_t> EncodeRgbaPng(uint32_t width, uint32_t height, const uint8_t* rgba, size_t byteCount) {
    if (width == 0 || height == 0 || width > 8192 || height > 8192 || !rgba) return {};
    const size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (byteCount < expected) return {};

    // Raw scanlines with filter byte 0 (None) at start of each row
    const size_t rowStride = static_cast<size_t>(width) * 4u;
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (1u + rowStride));
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0u);
        const uint8_t* srcRow = rgba + static_cast<size_t>(y) * rowStride;
        raw.insert(raw.end(), srcRow, srcRow + rowStride);
    }

    // Zlib stream with stored (BTYPE=00) blocks + Adler-32 checksum
    std::vector<uint8_t> zstream;
    zstream.reserve(raw.size() + (raw.size() / 65535u + 2u) * 5u + 6u);
    zstream.push_back(0x78u);
    zstream.push_back(0x01u);

    uint32_t s1 = 1u, s2 = 0u;
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t chunk = std::min<size_t>(65535u, raw.size() - offset);
        const bool finalBlock = (offset + chunk == raw.size());
        zstream.push_back(finalBlock ? 0x01u : 0x00u);
        const uint16_t len = static_cast<uint16_t>(chunk);
        const uint16_t nlen = static_cast<uint16_t>(~len);
        zstream.push_back(static_cast<uint8_t>(len & 0xFFu));
        zstream.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
        zstream.push_back(static_cast<uint8_t>(nlen & 0xFFu));
        zstream.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFFu));
        zstream.insert(zstream.end(), raw.data() + offset, raw.data() + offset + chunk);

        size_t rem = chunk;
        const uint8_t* p = raw.data() + offset;
        while (rem > 0) {
            const size_t n = std::min<size_t>(rem, 5552u);
            for (size_t i = 0; i < n; ++i) {
                s1 += p[i];
                s2 += s1;
            }
            s1 %= 65521u;
            s2 %= 65521u;
            p += n;
            rem -= n;
        }
        offset += chunk;
    }
    Detail::AppendU32BE(zstream, (s2 << 16) | s1);

    std::vector<uint8_t> png;
    png.reserve(64u + zstream.size());
    static constexpr uint8_t kSig[8]{0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    png.insert(png.end(), kSig, kSig + 8);

    std::vector<uint8_t> ihdr;
    ihdr.reserve(13);
    Detail::AppendU32BE(ihdr, width);
    Detail::AppendU32BE(ihdr, height);
    ihdr.push_back(8u); // 8-bit depth
    ihdr.push_back(6u); // RGBA truecolor with alpha
    ihdr.push_back(0u); // compression
    ihdr.push_back(0u); // filter
    ihdr.push_back(0u); // interlace
    Detail::AppendChunk(png, "IHDR", ihdr.data(), ihdr.size());
    Detail::AppendChunk(png, "IDAT", zstream.data(), zstream.size());
    Detail::AppendChunk(png, "IEND", nullptr, 0);
    return png;
}

inline std::filesystem::path ResolveProcessCacheDirectory() {
    try {
#if defined(_WIN32)
        wchar_t exeBuf[4096]{};
        const DWORD len = ::GetModuleFileNameW(nullptr, exeBuf, 4096);
        std::string lowerExe;
        if (len > 0 && len < 4096) {
            const auto u8 = std::filesystem::path(exeBuf).generic_u8string();
            lowerExe.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
            lowerExe = Detail::Lower(lowerExe);
        }
        std::string platform = "steam";
        if (lowerExe.find("/wingdk/") != std::string::npos || lowerExe.find("gamelaunchhelper") != std::string::npos) {
            platform = "gamepass";
        } else if (lowerExe.find("server") != std::string::npos) {
            platform = "server";
        }
        return RuneSchemaData::PlatformDirectory(platform) / "cache";
#else
        return {};
#endif
    } catch (...) {
        return {};
    }
}

inline std::filesystem::path ModMapsRoot(const std::filesystem::path& cacheDir) {
    return cacheDir.empty() ? std::filesystem::path{} : (cacheDir / "mod-maps");
}

inline std::filesystem::path ImagesDir(const std::filesystem::path& cacheDir) {
    return cacheDir.empty() ? std::filesystem::path{} : (cacheDir / "mod-maps" / "images");
}

inline std::filesystem::path IndexFilePath(const std::filesystem::path& cacheDir) {
    return cacheDir.empty() ? std::filesystem::path{} : (cacheDir / "mod-maps" / "index.json");
}

inline std::string CachedPngFilename(std::string_view owner, std::string_view id) {
    return Detail::SanitizeSegment(owner) + "__" + Detail::SanitizeSegment(id) + ".png";
}

inline std::string VirtualImagePath(std::string_view owner, std::string_view id) {
    return std::string(VirtualImagePrefix) + CachedPngFilename(owner, id);
}

inline bool IsVirtualImagePath(std::string_view relImage) noexcept {
    return relImage.starts_with(VirtualImagePrefix) && relImage.size() > VirtualImagePrefix.size();
}

inline std::filesystem::path ResolveVirtualImage(const std::filesystem::path& cacheDir, std::string_view relImage) {
    if (!IsVirtualImagePath(relImage) || cacheDir.empty()) return {};
    const auto filename = relImage.substr(VirtualImagePrefix.size());
    if (filename.find('/') != std::string_view::npos || filename.find('\\') != std::string_view::npos
        || filename.find("..") != std::string_view::npos) {
        return {};
    }
    return ImagesDir(cacheDir) / std::filesystem::path(std::string(filename));
}

inline bool WriteCachedRgbaPng(
    const std::filesystem::path& cacheDir,
    std::string_view owner,
    std::string_view id,
    uint32_t width,
    uint32_t height,
    const uint8_t* rgba,
    size_t byteCount)
{
    if (cacheDir.empty()) return false;
    const auto png = EncodeRgbaPng(width, height, rgba, byteCount);
    if (png.empty()) return false;
    const auto target = ImagesDir(cacheDir) / CachedPngFilename(owner, id);
    return Detail::AtomicWriteBytes(target, png.data(), png.size());
}

inline bool CopyImageIntoCacheIfNeeded(
    const std::filesystem::path& cacheDir,
    std::string_view owner,
    std::string_view id,
    const std::filesystem::path& sourcePng)
{
    if (cacheDir.empty() || sourcePng.empty()) return false;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePng, ec) || ec) return false;
    const auto srcSize = std::filesystem::file_size(sourcePng, ec);
    if (ec || srcSize == 0 || srcSize > 32 * 1024 * 1024) return false;

    const auto dst = ImagesDir(cacheDir) / CachedPngFilename(owner, id);
    if (std::filesystem::is_regular_file(dst, ec) && !ec) {
        const auto dstSize = std::filesystem::file_size(dst, ec);
        const auto srcTime = std::filesystem::last_write_time(sourcePng, ec);
        const auto dstTime = std::filesystem::last_write_time(dst, ec);
        if (!ec && dstSize == srcSize && dstTime >= srcTime) return true;
    }

    std::ifstream in(sourcePng, std::ios::binary);
    if (!in) return false;
    std::vector<char> bytes(static_cast<size_t>(srcSize));
    in.read(bytes.data(), static_cast<std::streamsize>(srcSize));
    if (!in) return false;
    return Detail::AtomicWriteBytes(dst, bytes.data(), bytes.size());
}

inline bool HasCachedImage(const std::filesystem::path& cacheDir, std::string_view owner, std::string_view id) noexcept {
    if (cacheDir.empty()) return false;
    std::error_code ec;
    const auto p = ImagesDir(cacheDir) / CachedPngFilename(owner, id);
    return std::filesystem::is_regular_file(p, ec) && !ec && std::filesystem::file_size(p, ec) > 32;
}

inline Json ReadIndexDocument(const std::filesystem::path& cacheDir) {
    const auto indexPath = IndexFilePath(cacheDir);
    std::error_code ec;
    if (indexPath.empty() || !std::filesystem::is_regular_file(indexPath, ec) || ec) {
        return Json{{"SchemaVersion", SchemaVersion}, {"Areas", Json::object()}, {"Markers", Json::object()}};
    }
    const auto sz = std::filesystem::file_size(indexPath, ec);
    if (ec || sz == 0 || sz > 8 * 1024 * 1024) {
        return Json{{"SchemaVersion", SchemaVersion}, {"Areas", Json::object()}, {"Markers", Json::object()}};
    }
    try {
        std::ifstream in(indexPath, std::ios::binary);
        auto doc = Json::parse(in, nullptr, false, true);
        if (doc.is_discarded() || !doc.is_object()) {
            return Json{{"SchemaVersion", SchemaVersion}, {"Areas", Json::object()}, {"Markers", Json::object()}};
        }
        if (!doc.contains("Areas") || !doc["Areas"].is_object()) doc["Areas"] = Json::object();
        if (!doc.contains("Markers") || !doc["Markers"].is_object()) doc["Markers"] = Json::object();
        doc["SchemaVersion"] = SchemaVersion;
        return doc;
    } catch (...) {
        return Json{{"SchemaVersion", SchemaVersion}, {"Areas", Json::object()}, {"Markers", Json::object()}};
    }
}

inline bool WriteIndexDocument(const std::filesystem::path& cacheDir, const Json& doc) {
    const auto indexPath = IndexFilePath(cacheDir);
    if (indexPath.empty()) return false;
    const auto text = doc.dump(2);
    return Detail::AtomicWriteBytes(indexPath, text.data(), text.size());
}

inline std::string PrimaryCookedTextureForArea(const MapAreas::Area& area) {
    if (const auto* layer = area.ActiveLayer(); layer && !layer->Texture.empty()) return layer->Texture;
    if (area.Mainland && area.Mainland->Atlas && !area.Mainland->Atlas->Texture.empty()) return area.Mainland->Atlas->Texture;
    if (!area.MapTexture.empty()) return area.MapTexture;
    return {};
}

// Upserts discovered/live modded areas & markers into <CacheDir>/mod-maps/index.json.
// Only writes to disk when the normalized area/marker payload or cached image availability actually changed.
inline bool Upsert(
    const std::filesystem::path& cacheDir,
    const std::vector<MapAreas::Area>& areas,
    const std::vector<MapAreas::Marker>& markers = {})
{
    if (cacheDir.empty() || (areas.empty() && markers.empty())) return false;
    Json doc = ReadIndexDocument(cacheDir);
    auto& areasObj = doc["Areas"];
    auto& markersObj = doc["Markers"];
    bool mutated = false;
    const int64_t now = Detail::EpochSecondsNow();

    for (const auto& rawArea : areas) {
        MapAreas::Area area = rawArea;
        const bool hasCachedPng = HasCachedImage(cacheDir, area.Owner, area.Id);
        if (area.Image.empty() && hasCachedPng) {
            area.Image = VirtualImagePath(area.Owner, area.Id);
        }
        // If this area has a cooked MapLayer/Atlas texture (or MapTexture) and a cached PNG,
        // ensure an active Layer bounds entry exists when on Ashenfall so overview rendering works offline too.
        const std::string key = area.Key();
        Json serializedArea = MapAreas::ToJson(area);
        const std::string cachedRel = hasCachedPng ? ("images/" + CachedPngFilename(area.Owner, area.Id)) : std::string{};
        const std::string srcTex = PrimaryCookedTextureForArea(area);

        const auto existingIt = areasObj.find(key);
        if (existingIt != areasObj.end() && existingIt->is_object()) {
            const auto& ex = *existingIt;
            // Preserve previously cached image reference if the incoming area omitted Image
            if (area.Image.empty() && ex.contains("Area") && ex["Area"].is_object()) {
                const auto prevImg = ex["Area"].value("Image", std::string{});
                if (!prevImg.empty() && (!IsVirtualImagePath(prevImg) || hasCachedPng)) {
                    serializedArea["Image"] = prevImg;
                }
            }
            if (ex.value("Area", Json::object()) == serializedArea
                && ex.value("CachedImage", std::string{}) == cachedRel
                && ex.value("SourceTexture", std::string{}) == srcTex) {
                continue;
            }
        }
        if (areasObj.size() >= 256 && !areasObj.contains(key)) continue;
        areasObj[key] = Json{
            {"Area", std::move(serializedArea)},
            {"CachedImage", cachedRel},
            {"SourceTexture", srcTex},
            {"UpdatedAt", now}
        };
        mutated = true;
    }

    for (const auto& marker : markers) {
        const std::string key = marker.Key();
        Json serializedMarker = MapAreas::ToJson(marker);
        if (const auto exIt = markersObj.find(key); exIt != markersObj.end() && *exIt == serializedMarker) {
            continue;
        }
        if (markersObj.size() >= MapAreas::MaxMarkers && !markersObj.contains(key)) continue;
        markersObj[key] = std::move(serializedMarker);
        mutated = true;
    }

    return mutated ? WriteIndexDocument(cacheDir, doc) : false;
}

struct RetainedSnapshot {
    std::vector<MapAreas::Area> Areas;
    std::vector<MapAreas::Marker> Markers;
};

// Computes a fast mtime+size fingerprint of <CacheDir>/mod-maps/ so Helpy detects
// new in-game cooked map PNG captures automatically during gameplay.
inline uint64_t ComputeCacheFingerprint(const std::filesystem::path& cacheDir) noexcept {
    uint64_t hash = 14695981039346656037ull;
    if (cacheDir.empty()) return hash;
    const auto mix = [&](uint64_t v) { hash ^= v; hash *= 1099511628211ull; };
    std::error_code ec;
    const auto idx = IndexFilePath(cacheDir);
    if (std::filesystem::is_regular_file(idx, ec) && !ec) {
        mix(static_cast<uint64_t>(std::filesystem::file_size(idx, ec)));
        mix(static_cast<uint64_t>(std::filesystem::last_write_time(idx, ec).time_since_epoch().count()));
    }
    ec.clear();
    const auto imgDir = ImagesDir(cacheDir);
    if (std::filesystem::is_directory(imgDir, ec) && !ec) {
        std::vector<std::filesystem::path> files;
        for (const auto& e : std::filesystem::directory_iterator(imgDir, ec)) {
            if (ec) break;
            if (e.is_regular_file(ec)) files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            for (unsigned char c : f.filename().string()) mix(c);
            mix(static_cast<uint64_t>(std::filesystem::file_size(f, ec)));
            mix(static_cast<uint64_t>(std::filesystem::last_write_time(f, ec).time_since_epoch().count()));
        }
    }
    return hash;
}

inline RetainedSnapshot LoadRetained(
    const std::filesystem::path& cacheDir,
    const std::set<std::string>& disabledLowerOwners = {})
{
    RetainedSnapshot out;
    if (cacheDir.empty()) return out;
    const Json doc = ReadIndexDocument(cacheDir);

    if (doc.contains("Areas") && doc["Areas"].is_object()) {
        for (const auto& [key, entry] : doc["Areas"].items()) {
            if (!entry.is_object() || !entry.contains("Area") || !entry["Area"].is_object()) continue;
            try {
                auto area = MapAreas::AreaFrom(entry["Area"]);
                if (disabledLowerOwners.contains(Detail::Lower(area.Owner))) continue;
                const bool hasCached = HasCachedImage(cacheDir, area.Owner, area.Id);
                if (hasCached && area.Image.empty()) {
                    area.Image = VirtualImagePath(area.Owner, area.Id);
                } else if (IsVirtualImagePath(area.Image) && !hasCached) {
                    area.Image.clear();
                }
                if (out.Areas.size() < MapAreas::MaxAreas) {
                    out.Areas.push_back(std::move(area));
                }
            } catch (...) {}
        }
    }
    if (doc.contains("Markers") && doc["Markers"].is_object()) {
        for (const auto& [key, row] : doc["Markers"].items()) {
            if (!row.is_object()) continue;
            try {
                auto marker = MapAreas::MarkerFrom(row);
                if (disabledLowerOwners.contains(Detail::Lower(marker.Owner))) continue;
                if (out.Markers.size() < MapAreas::MaxMarkers) {
                    out.Markers.push_back(std::move(marker));
                }
            } catch (...) {}
        }
    }
    return out;
}

// Snapshots a mod folder's regions/*.json(c), *.map_meta.json, and map/*.png into both
// <ModDir>/cache/mod-maps/ and <CacheDir>/mod-maps/ when building or refreshing mod caches.
inline size_t SyncModFolderCache(
    const std::filesystem::path& modDir,
    const std::string& owner,
    const std::filesystem::path& runtimeCacheDir)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!MapAreas::Owner(owner) || !fs::is_directory(modDir, ec) || ec) return 0;

    std::vector<MapAreas::Area> areas;
    std::vector<MapAreas::Marker> markers;

    const auto regionsDir = modDir / "regions";
    if (fs::is_directory(regionsDir, ec) && !ec) {
        std::vector<fs::path> files;
        for (const auto& f : fs::recursive_directory_iterator(regionsDir, ec)) {
            if (ec) break;
            if (!f.is_regular_file(ec)) continue;
            const auto ext = Detail::Lower(f.path().extension().string());
            if (ext == ".json" || ext == ".jsonc") files.push_back(f.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            try {
                std::ifstream in(f, std::ios::binary);
                const auto doc = Json::parse(in, nullptr, true, true);
                auto parsed = RegionDefinitions::ParseDocument(doc, owner);
                for (auto& a : parsed.Areas) areas.push_back(std::move(a));
                for (auto& m : parsed.Markers) markers.push_back(std::move(m));
            } catch (...) {}
        }
    }
    ec.clear();

    std::vector<fs::path> pngFiles;
    for (const char* sub : {"map", "maps"}) {
        const auto subDir = modDir / sub;
        if (!fs::is_directory(subDir, ec) || ec) { ec.clear(); continue; }
        for (const auto& f : fs::recursive_directory_iterator(subDir, ec)) {
            if (ec) break;
            if (f.is_regular_file(ec) && Detail::Lower(f.path().extension().string()) == ".png") {
                pngFiles.push_back(f.path());
            }
        }
        ec.clear();
    }
    std::sort(pngFiles.begin(), pngFiles.end());

    const fs::path perModCacheDir = modDir / "cache";
    for (auto& area : areas) {
        fs::path chosenPng;
        if (!area.Image.empty()) {
            const fs::path fname = fs::path(area.Image).filename();
            for (const auto& p : pngFiles) {
                if (Detail::Lower(p.filename().string()) == Detail::Lower(fname.string())) { chosenPng = p; break; }
            }
        }
        if (chosenPng.empty()) {
            for (const auto& p : pngFiles) {
                if (Detail::Lower(p.stem().string()) == Detail::Lower(area.Id)) { chosenPng = p; break; }
            }
        }
        if (chosenPng.empty() && areas.size() == 1 && pngFiles.size() == 1) {
            chosenPng = pngFiles.front();
        }
        if (!chosenPng.empty()) {
            if (!runtimeCacheDir.empty()) CopyImageIntoCacheIfNeeded(runtimeCacheDir, owner, area.Id, chosenPng);
            CopyImageIntoCacheIfNeeded(perModCacheDir, owner, area.Id, chosenPng);
        } else if (!runtimeCacheDir.empty() && HasCachedImage(runtimeCacheDir, owner, area.Id)) {
            // Also mirror any in-game exported cooked map PNG into the mod's portable cache folder!
            CopyImageIntoCacheIfNeeded(perModCacheDir, owner, area.Id, ImagesDir(runtimeCacheDir) / CachedPngFilename(owner, area.Id));
        }
        if (area.Image.empty() && ((!runtimeCacheDir.empty() && HasCachedImage(runtimeCacheDir, owner, area.Id))
            || HasCachedImage(perModCacheDir, owner, area.Id))) {
            area.Image = VirtualImagePath(owner, area.Id);
        }
    }

    if (!areas.empty() || !markers.empty()) {
        if (!runtimeCacheDir.empty()) Upsert(runtimeCacheDir, areas, markers);
        Upsert(perModCacheDir, areas, markers);
    }
    return areas.size();
}

// Imports any prebuilt <ModDir>/cache/mod-maps/ entries into <CacheDir>/mod-maps/ if missing.
inline void ImportFromModFolderCache(
    const std::filesystem::path& modDir,
    const std::filesystem::path& runtimeCacheDir)
{
    if (modDir.empty() || runtimeCacheDir.empty()) return;
    const auto perModCacheDir = modDir / "cache";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(IndexFilePath(perModCacheDir), ec) || ec) return;
    const auto retained = LoadRetained(perModCacheDir);
    if (retained.Areas.empty() && retained.Markers.empty()) return;
    for (const auto& area : retained.Areas) {
        const auto srcImg = ImagesDir(perModCacheDir) / CachedPngFilename(area.Owner, area.Id);
        if (std::filesystem::is_regular_file(srcImg, ec) && !ec) {
            CopyImageIntoCacheIfNeeded(runtimeCacheDir, area.Owner, area.Id, srcImg);
        }
    }
    Upsert(runtimeCacheDir, retained.Areas, retained.Markers);
}

// Prunes cached mod maps whose owning mod folder is no longer installed in either mods/ root.
inline size_t PruneUninstalledMods(
    const std::filesystem::path& cacheDir,
    const std::set<std::string>& installedLowerOwners)
{
    if (cacheDir.empty()) return 0;
#if defined(RUNESCHEMA_CORE_RUST)
    const auto dirU8 = cacheDir.u8string();
    const std::string dirStr(reinterpret_cast<const char*>(dirU8.data()), dirU8.size());
    Json arr = Json::array();
    for (const auto& o : installedLowerOwners) arr.push_back(o);
    return rs_core_mod_maps_prune_uninstalled(dirStr.c_str(), arr.dump().c_str());
#else
    Json doc = ReadIndexDocument(cacheDir);
    size_t removed = 0;
    std::set<std::string> keptFiles;

    if (doc.contains("Areas") && doc["Areas"].is_object()) {
        auto& areasObj = doc["Areas"];
        for (auto it = areasObj.begin(); it != areasObj.end();) {
            std::string owner;
            std::string id;
            if (it->is_object() && it->contains("Area") && (*it)["Area"].is_object()) {
                owner = (*it)["Area"].value("Owner", std::string{});
                id = (*it)["Area"].value("Id", std::string{});
            }
            if (owner.empty() || !installedLowerOwners.contains(Detail::Lower(owner))) {
                it = areasObj.erase(it);
                ++removed;
            } else {
                keptFiles.insert(Detail::Lower(CachedPngFilename(owner, id)));
                ++it;
            }
        }
    }
    if (doc.contains("Markers") && doc["Markers"].is_object()) {
        auto& markersObj = doc["Markers"];
        for (auto it = markersObj.begin(); it != markersObj.end();) {
            const std::string owner = it->is_object() ? it->value("Owner", std::string{}) : std::string{};
            if (owner.empty() || !installedLowerOwners.contains(Detail::Lower(owner))) {
                it = markersObj.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
    }

    std::error_code ec;
    const auto imgDir = ImagesDir(cacheDir);
    if (std::filesystem::is_directory(imgDir, ec) && !ec) {
        for (const auto& entry : std::filesystem::directory_iterator(imgDir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            if (!keptFiles.contains(Detail::Lower(entry.path().filename().string()))) {
                std::error_code rmEc;
                std::filesystem::remove(entry.path(), rmEc);
                if (!rmEc) ++removed;
            }
        }
    }

    if (removed > 0) WriteIndexDocument(cacheDir, doc);
    return removed;
#endif
}

// Reconciles the persistent Mod Map Cache against an authoritative live session snapshot:
// upserts every currently loaded area/marker and prunes any stale/unloaded entries and orphaned PNGs.
inline size_t ReconcileLive(
    const std::filesystem::path& cacheDir,
    const std::vector<MapAreas::Area>& liveAreas,
    const std::vector<MapAreas::Marker>& liveMarkers = {})
{
    if (cacheDir.empty()) return 0;
    if (!liveAreas.empty() || !liveMarkers.empty()) {
        Upsert(cacheDir, liveAreas, liveMarkers);
    }
#if defined(RUNESCHEMA_CORE_RUST)
    const auto dirU8 = cacheDir.u8string();
    const std::string dirStr(reinterpret_cast<const char*>(dirU8.data()), dirU8.size());
    Json areaArr = Json::array();
    for (const auto& a : liveAreas) areaArr.push_back(Detail::Lower(a.Key()));
    Json markerArr = Json::array();
    for (const auto& m : liveMarkers) markerArr.push_back(Detail::Lower(m.Key()));
    return rs_core_mod_maps_reconcile_live(dirStr.c_str(), areaArr.dump().c_str(), markerArr.dump().c_str());
#else
    std::set<std::string> liveAreaKeys;
    for (const auto& a : liveAreas) liveAreaKeys.insert(Detail::Lower(a.Key()));
    std::set<std::string> liveMarkerKeys;
    for (const auto& m : liveMarkers) liveMarkerKeys.insert(Detail::Lower(m.Key()));

    Json doc = ReadIndexDocument(cacheDir);
    size_t removed = 0;
    std::set<std::string> keptFiles;

    if (doc.contains("Areas") && doc["Areas"].is_object()) {
        auto& areasObj = doc["Areas"];
        for (auto it = areasObj.begin(); it != areasObj.end();) {
            std::string owner, id;
            if (it->is_object() && it->contains("Area") && (*it)["Area"].is_object()) {
                owner = (*it)["Area"].value("Owner", std::string{});
                id = (*it)["Area"].value("Id", std::string{});
            }
            const std::string key = (!owner.empty() && !id.empty()) ? Detail::Lower(owner + "/" + id) : Detail::Lower(it.key());
            if (!liveAreaKeys.contains(key)) {
                it = areasObj.erase(it);
                ++removed;
            } else {
                keptFiles.insert(Detail::Lower(CachedPngFilename(owner, id)));
                ++it;
            }
        }
    }
    if (doc.contains("Markers") && doc["Markers"].is_object()) {
        auto& markersObj = doc["Markers"];
        for (auto it = markersObj.begin(); it != markersObj.end();) {
            const std::string owner = it->is_object() ? it->value("Owner", std::string{}) : std::string{};
            const std::string id = it->is_object() ? it->value("Id", std::string{}) : std::string{};
            const std::string key = (!owner.empty() && !id.empty()) ? Detail::Lower(owner + "/" + id) : Detail::Lower(it.key());
            if (!liveMarkerKeys.contains(key)) {
                it = markersObj.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
    }

    std::error_code ec;
    const auto imgDir = ImagesDir(cacheDir);
    if (std::filesystem::is_directory(imgDir, ec) && !ec) {
        for (const auto& entry : std::filesystem::directory_iterator(imgDir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            if (!keptFiles.contains(Detail::Lower(entry.path().filename().string()))) {
                std::error_code rmEc;
                std::filesystem::remove(entry.path(), rmEc);
                if (!rmEc) ++removed;
            }
        }
    }

    if (removed > 0) WriteIndexDocument(cacheDir, doc);
    return removed;
#endif
}

} // namespace PS::ModMapCacheStore
