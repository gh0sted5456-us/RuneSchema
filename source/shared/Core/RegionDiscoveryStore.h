#pragma once
#include "Core/RuneSchemaDataRoot.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <Windows.h>
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#endif

// Per-character persistence of discovered custom map regions so RegionBridge shows
// "New Region Discovered" only on a character's first-ever visit and shows the normal
// vanilla region-name revisit banner on every subsequent visit (across reloads & restarts).
// Primary store: RSSaves character section ("runeschema.regions.discovered", travels with saves).
// Fallback store: local per-character JSON under RuneSchemaData::Directory()/core/regions/discovered.json.
namespace PS::RegionDiscoveryStore {
using Json = nlohmann::json;
inline constexpr const char* SectionOwner = "runeschema.regions.discovered";
inline constexpr int32_t SectionSchema = 1;
inline constexpr size_t MaxRegionsPerCharacter = 1024;
inline constexpr size_t MaxCharactersInFallback = 256;
inline constexpr size_t MaxFallbackBytes = 2 * 1024 * 1024;

inline std::string NormalizeKey(std::string_view key) {
    std::string out;
    out.reserve(key.size());
    for (unsigned char c : key) {
        if (c < 32 || c == 127) continue;
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    if (out.size() > 256) out.resize(256);
    return out;
}

inline std::string NormalizeGuid(std::string_view guid) {
    std::string out;
    out.reserve(guid.size());
    for (unsigned char c : guid) {
        if (std::isxdigit(c)) out.push_back(static_cast<char>(std::toupper(c)));
    }
    if (out.size() != 32 || out.find_first_not_of('0') == std::string::npos) return {};
    return out;
}

inline std::set<std::string> ParseSection(std::string_view payload) {
    std::set<std::string> result;
    if (payload.empty()) return result;
    const auto parsed = Json::parse(payload.begin(), payload.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) return result;
    const auto regions = parsed.find("Regions");
    if (regions == parsed.end() || !regions->is_array()) return result;
    for (const auto& entry : *regions) {
        if (!entry.is_string()) continue;
        auto key = NormalizeKey(entry.get<std::string>());
        if (!key.empty()) {
            result.insert(std::move(key));
            if (result.size() >= MaxRegionsPerCharacter) break;
        }
    }
    return result;
}

inline std::string SerializeSection(const std::set<std::string>& regions) {
    Json list = Json::array();
    size_t count = 0;
    for (const auto& raw : regions) {
        const auto key = NormalizeKey(raw);
        if (key.empty()) continue;
        list.push_back(key);
        if (++count >= MaxRegionsPerCharacter) break;
    }
    return Json{{"Version", SectionSchema}, {"Regions", std::move(list)}}.dump();
}

struct SectionRecord {
    int64_t Revision = 0;
    std::string Payload;
};

using SectionReader = std::function<std::optional<SectionRecord>(const std::string& characterGuid)>;
using SectionWriter = std::function<bool(const std::string& characterGuid, int64_t expectedRevision, const std::string& payload)>;

inline std::filesystem::path DefaultFallbackPath() {
    return RuneSchemaData::Directory() / "core" / "regions" / "discovered.json";
}

inline Json ReadFallbackDocument(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec) || ec) return Json{{"Version", 1}, {"Characters", Json::object()}};
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > MaxFallbackBytes) return Json{{"Version", 1}, {"Characters", Json::object()}};
    std::ifstream in(path, std::ios::binary);
    if (!in) return Json{{"Version", 1}, {"Characters", Json::object()}};
    std::ostringstream ss;
    ss << in.rdbuf();
    auto doc = Json::parse(ss.str(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("Characters") || !doc["Characters"].is_object())
        return Json{{"Version", 1}, {"Characters", Json::object()}};
    return doc;
}

inline bool WriteFallbackDocument(const std::filesystem::path& path, const Json& doc) {
    if (path.empty()) return false;
    try {
        std::filesystem::create_directories(path.parent_path());
        const auto tmp = std::filesystem::path(path.wstring() + L".incoming");
        const auto serialized = doc.dump(2);
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
            if (!out) return false;
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(tmp, path, ec);
        }
        return !ec;
    } catch (...) {
        return false;
    }
}

inline std::set<std::string> Load(const std::string& rawGuid, const SectionReader& reader, const std::filesystem::path& fallbackPath) {
    std::set<std::string> merged;
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) return merged;
    if (reader) {
        try {
            if (const auto rec = reader(guid)) {
                for (auto& k : ParseSection(rec->Payload)) merged.insert(k);
            }
        } catch (...) {}
    }
    try {
        const auto doc = ReadFallbackDocument(fallbackPath);
        const auto& chars = doc["Characters"];
        if (chars.contains(guid) && chars[guid].is_array()) {
            for (const auto& entry : chars[guid]) {
                if (!entry.is_string()) continue;
                auto k = NormalizeKey(entry.get<std::string>());
                if (!k.empty() && merged.size() < MaxRegionsPerCharacter) merged.insert(std::move(k));
            }
        }
    } catch (...) {}
    return merged;
}

inline bool Save(const std::string& rawGuid, const std::set<std::string>& regions,
                 const SectionReader& reader, const SectionWriter& writer,
                 const std::filesystem::path& fallbackPath) {
    const auto guid = NormalizeGuid(rawGuid);
    if (guid.empty()) return false;
    // Merge with any already-persisted set so concurrent/older sessions never lose unlocked regions.
    auto merged = Load(guid, reader, fallbackPath);
    for (const auto& raw : regions) {
        auto k = NormalizeKey(raw);
        if (!k.empty() && merged.size() < MaxRegionsPerCharacter) merged.insert(std::move(k));
    }
    const auto payload = SerializeSection(merged);
    bool rssavesOk = false;
    if (reader && writer) {
        try {
            for (int attempt = 0; attempt < 2; ++attempt) {
                const auto existing = reader(guid);
                if (existing && ParseSection(existing->Payload) == merged) {
                    rssavesOk = true;
                    break;
                }
                const int64_t expectedRev = existing ? existing->Revision : 0;
                if (writer(guid, expectedRev, payload)) {
                    rssavesOk = true;
                    break;
                }
            }
        } catch (...) {}
    }
    bool fallbackOk = false;
    try {
        auto doc = ReadFallbackDocument(fallbackPath);
        auto& chars = doc["Characters"];
        if (chars.contains(guid) || chars.size() < MaxCharactersInFallback) {
            Json list = Json::array();
            for (const auto& k : merged) list.push_back(k);
            chars[guid] = std::move(list);
            fallbackOk = WriteFallbackDocument(fallbackPath, doc);
        }
    } catch (...) {}
    return rssavesOk || fallbackOk;
}

#if defined(_WIN32)
namespace detail {
using ReadFn = int(*)(const char*, const char*, int64_t*, int32_t*, void*, uint32_t, uint32_t*);
using WriteFn = int(*)(const char*, const char*, int64_t, int32_t, const void*, uint32_t, int64_t*);

inline std::optional<SectionRecord> ReadFromRSSaves(const std::string& guid) {
    HMODULE mod = GetModuleHandleW(L"RSSaves.dll");
    if (!mod) return std::nullopt;
    auto read = reinterpret_cast<ReadFn>(GetProcAddress(mod, "RSSavesReadV1"));
    if (!read) return std::nullopt;
    int64_t rev = 0;
    int32_t schema = 0;
    uint32_t size = 0;
    const int probe = read(guid.c_str(), SectionOwner, &rev, &schema, nullptr, 0, &size);
    if (probe != 0 && probe != 4 /* BUFFER_TOO_SMALL */) return std::nullopt;
    if (size == 0 || size > 1024 * 1024) return std::nullopt;
    std::string buf(size, '\0');
    const int rc = read(guid.c_str(), SectionOwner, &rev, &schema, buf.data(), size, &size);
    if (rc != 0) return std::nullopt;
    buf.resize(size);
    return SectionRecord{rev, std::move(buf)};
}

inline bool WriteToRSSaves(const std::string& guid, int64_t expectedRevision, const std::string& payload) {
    HMODULE mod = GetModuleHandleW(L"RSSaves.dll");
    if (!mod) return false;
    auto write = reinterpret_cast<WriteFn>(GetProcAddress(mod, "RSSavesWriteV1"));
    if (!write) return false;
    int64_t outRev = 0;
    const int rc = write(guid.c_str(), SectionOwner, expectedRevision, SectionSchema,
                         payload.data(), static_cast<uint32_t>(payload.size()), &outRev);
    return rc == 0;
}
} // namespace detail

inline std::set<std::string> LoadLive(const std::string& characterGuid) {
    return Load(characterGuid, detail::ReadFromRSSaves, DefaultFallbackPath());
}

inline bool SaveLive(const std::string& characterGuid, const std::set<std::string>& regions) {
    return Save(characterGuid, regions, detail::ReadFromRSSaves, detail::WriteToRSSaves, DefaultFallbackPath());
}
#endif
} // namespace PS::RegionDiscoveryStore
