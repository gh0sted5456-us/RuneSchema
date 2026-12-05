#pragma once
// Synthesizes a deterministic, uncompressed Unreal Pak v11 containing Windows, WindowsServer,
// and WinGDK GameplayTags.ini files for custom tags declared in RuneSchema equipment rules.
// Mounted during FPakPlatformFile::GetPakFolders before UGameplayTagsManager::ConstructGameplayTagTree,
// so FGameplayTag::MatchesTag resolves custom ammo/equipment tags on Steam, Game Pass, and Dedicated Server
// without requiring modders to cook or bundle *GameplayTags.ini files manually.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace PS::GameplayTagsPak {

inline constexpr std::uint32_t PakMagic = 0x5A6F12E1u;
inline constexpr std::uint32_t PakVersionV11 = 11u;
inline constexpr std::uint64_t DefaultPathHashSeed = 0x2C9A9B4BULL;
inline constexpr std::string_view ConfigMountPoint = "../../../RSDragonwilds/Config/";
inline constexpr std::string_view GeneratedTrioStem = "zzzz_RuneSchema_GameplayTags_999_P";
inline constexpr std::string_view GeneratedPakName = "zzzz_RuneSchema_GameplayTags_999_P.pak";
inline constexpr std::string_view GeneratedUcasName = "zzzz_RuneSchema_GameplayTags_999_P.ucas";
inline constexpr std::string_view GeneratedUtocName = "zzzz_RuneSchema_GameplayTags_999_P.utoc";
inline constexpr std::string_view LegacyGeneratedPakName = "RuneSchema_GameplayTags_P.pak";

// Verified minimal empty UE 5.6 Zen IoStore companion container (.ucas = 64 B, .utoc = 202 B, ContainerId 0xF25AAE2E8418D2DC)
// so RuneSchema.RegistryBridge/paks/GameplayTags forms a complete, retoc-verified .pak + .ucas + .utoc co-pak trio.
inline constexpr std::array<std::uint8_t, 64> EmptyZenUcas64{{
    0x6E, 0x43, 0x6F, 0x49, 0x05, 0x00, 0x00, 0x00, 0xDC, 0xD2, 0x18, 0x84, 0x2E, 0xAE, 0x5A, 0xF2,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
}};

inline constexpr std::array<std::uint8_t, 202> EmptyZenUtoc202{{
    0x2D, 0x3D, 0x3D, 0x2D, 0x2D, 0x3D, 0x3D, 0x2D, 0x2D, 0x3D, 0x3D, 0x2D, 0x2D, 0x3D, 0x3D, 0x2D,
    0x08, 0x00, 0x00, 0x00, 0x90, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x0C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0xDC, 0xD2, 0x18, 0x84, 0x2E, 0xAE, 0x5A, 0xF2,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xDC, 0xD2, 0x18, 0x84, 0x2E, 0xAE, 0x5A, 0xF2, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x40, 0x00,
    0x00, 0x00, 0x19, 0x4B, 0x5F, 0x89, 0x61, 0xBE, 0x0E, 0x56, 0x4F, 0x44, 0x88, 0x22, 0xD2, 0xDC,
    0xFB, 0x0C, 0x13, 0xA6, 0x60, 0x58, 0x00, 0x00, 0x00, 0x00
}};

namespace Detail {

inline bool IsValidGameplayTag(std::string_view tag) {
    if (tag.empty() || tag.size() > 128 || tag.front() == '.' || tag.back() == '.') return false;
    bool prevDot = false;
    for (unsigned char c : tag) {
        if (c == '.') {
            if (prevDot) return false;
            prevDot = true;
            continue;
        }
        prevDot = false;
        if (!(std::isalnum(c) || c == '_' || c == '-')) return false;
    }
    return true;
}

inline std::string SanitizeComment(std::string_view raw) {
    std::string out;
    out.reserve(std::min<std::size_t>(raw.size(), 160));
    for (unsigned char c : raw) {
        if (out.size() >= 160) break;
        if (c < 0x20 || c == 0x7F || c == '"' || c == '\\' || c == '\r' || c == '\n') continue;
        out.push_back(static_cast<char>(c));
    }
    return out;
}

inline std::array<std::uint8_t, 20> Sha1(const std::uint8_t* data, std::size_t len) {
    std::uint32_t h0 = 0x67452301u;
    std::uint32_t h1 = 0xEFCDAB89u;
    std::uint32_t h2 = 0x98BADCFEu;
    std::uint32_t h3 = 0x10325476u;
    std::uint32_t h4 = 0xC3D2E1F0u;

    const auto rotl = [](std::uint32_t v, unsigned s) noexcept -> std::uint32_t {
        return (v << s) | (v >> (32u - s));
    };

    const auto processBlock = [&](const std::uint8_t block[64]) noexcept {
        std::uint32_t w[80]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24)
                 | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16)
                 | (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8)
                 | static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        std::uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0, k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const std::uint32_t temp = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = temp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    };

    std::size_t offset = 0;
    while (offset + 64 <= len) {
        processBlock(data + offset);
        offset += 64;
    }

    std::uint8_t tail[128]{};
    const std::size_t rem = len - offset;
    if (rem > 0) std::memcpy(tail, data + offset, rem);
    tail[rem] = 0x80u;
    const std::size_t totalTail = (rem < 56) ? 64 : 128;
    const std::uint64_t bitLen = static_cast<std::uint64_t>(len) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        tail[totalTail - 1 - i] = static_cast<std::uint8_t>((bitLen >> (i * 8)) & 0xFFu);
    }
    processBlock(tail);
    if (totalTail == 128) processBlock(tail + 64);

    std::array<std::uint8_t, 20> digest{};
    const std::uint32_t words[5]{h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; ++i) {
        digest[i * 4 + 0] = static_cast<std::uint8_t>((words[i] >> 24) & 0xFFu);
        digest[i * 4 + 1] = static_cast<std::uint8_t>((words[i] >> 16) & 0xFFu);
        digest[i * 4 + 2] = static_cast<std::uint8_t>((words[i] >> 8) & 0xFFu);
        digest[i * 4 + 3] = static_cast<std::uint8_t>(words[i] & 0xFFu);
    }
    return digest;
}

// Matches UE5 FPakFile::HashFilename (FNV1a-64 over lowercase UTF-16LE chars with PathHashSeed).
inline std::uint64_t Fnv64PakPath(std::string_view asciiPath, std::uint64_t seed = DefaultPathHashSeed) {
    std::uint64_t hash = 0xCBF29CE484222325ULL + seed;
    for (unsigned char ch : asciiPath) {
        const std::uint16_t codeUnit = static_cast<std::uint16_t>(std::tolower(ch));
        const std::uint8_t lo = static_cast<std::uint8_t>(codeUnit & 0xFFu);
        const std::uint8_t hi = static_cast<std::uint8_t>((codeUnit >> 8) & 0xFFu);
        hash ^= lo;
        hash *= 0x00000100000001B3ULL;
        hash ^= hi;
        hash *= 0x00000100000001B3ULL;
    }
    return hash;
}

struct ByteWriter {
    std::vector<std::uint8_t> buf;
    void U8(std::uint8_t v) { buf.push_back(v); }
    void I32(std::int32_t v) { U32(static_cast<std::uint32_t>(v)); }
    void U32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) buf.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
    }
    void U64(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) buf.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
    }
    void Bytes(const void* ptr, std::size_t n) {
        const auto* p = static_cast<const std::uint8_t*>(ptr);
        buf.insert(buf.end(), p, p + n);
    }
    void Str(std::string_view s) {
        I32(static_cast<std::int32_t>(s.size() + 1));
        Bytes(s.data(), s.size());
        U8(0);
    }
};

inline void ExtractTagFromJsonField(const nlohmann::json& field, std::map<std::string, std::string>& tags, std::string_view comment) {
    std::string candidate;
    if (field.is_string()) candidate = field.get<std::string>();
    else if (field.is_object() && field.contains("TagName") && field["TagName"].is_string())
        candidate = field["TagName"].get<std::string>();
    if (!candidate.empty() && candidate != "None" && IsValidGameplayTag(candidate))
        tags.try_emplace(std::move(candidate), SanitizeComment(comment));
}

} // namespace Detail

struct TagEntry {
    std::string tag;
    std::string devComment;
};

inline std::string BuildGameplayTagsIni(const std::vector<TagEntry>& entries) {
    std::string ini = "[/Script/GameplayTags.GameplayTagsSettings]\n";
    for (const auto& entry : entries) {
        if (!Detail::IsValidGameplayTag(entry.tag)) continue;
        ini += "+GameplayTagList=(Tag=\"";
        ini += entry.tag;
        ini += "\",DevComment=\"";
        ini += Detail::SanitizeComment(entry.devComment);
        ini += "\")\n";
    }
    return ini;
}

inline std::string BuildGameplayTagsListIni(const std::vector<TagEntry>& entries) {
    std::string ini = "[/Script/GameplayTags.GameplayTagsList]\n";
    for (const auto& entry : entries) {
        if (!Detail::IsValidGameplayTag(entry.tag)) continue;
        ini += "+GameplayTagList=(Tag=\"";
        ini += entry.tag;
        ini += "\",DevComment=\"";
        ini += Detail::SanitizeComment(entry.devComment);
        ini += "\")\n";
    }
    return ini;
}

namespace Detail {

struct VirtualPakFile {
    std::string_view dir;
    std::string_view name;
    std::string_view relPath;
    std::string_view payload;
    std::uint64_t recordOffset{};
    std::int32_t encodedOffset{};
};

inline std::vector<std::uint8_t> BuildPakV11Files(std::vector<VirtualPakFile> files, std::uint64_t pathHashSeed = DefaultPathHashSeed) {
    ByteWriter pak;
    for (auto& f : files) {
        const auto payloadSha1 = Sha1(reinterpret_cast<const std::uint8_t*>(f.payload.data()), f.payload.size());
        const auto payloadSize = static_cast<std::uint64_t>(f.payload.size());
        f.recordOffset = pak.buf.size();
        pak.U64(0);                 // Offset is always 0 inside inline FPakEntry header
        pak.U64(payloadSize);       // Compressed size
        pak.U64(payloadSize);       // Uncompressed size
        pak.U32(0);                 // CompressionMethodIndex = 0 (None)
        pak.Bytes(payloadSha1.data(), payloadSha1.size());
        pak.U8(0);                  // Flags = 0
        pak.U32(0);                 // CompressionBlocksCount = 0
        pak.Bytes(f.payload.data(), f.payload.size());
    }

    ByteWriter encodedEntries;
    for (auto& f : files) {
        f.encodedOffset = static_cast<std::int32_t>(encodedEntries.buf.size());
        encodedEntries.U32(0xE0000000u);
        encodedEntries.U32(static_cast<std::uint32_t>(f.recordOffset));
        encodedEntries.U32(static_cast<std::uint32_t>(f.payload.size()));
    }

    ByteWriter phi;
    phi.I32(static_cast<std::int32_t>(files.size()));
    for (const auto& f : files) {
        phi.U64(Fnv64PakPath(f.relPath, pathHashSeed));
        phi.I32(f.encodedOffset);
    }
    phi.I32(static_cast<std::int32_t>(files.size() + 1));
    for (const auto& f : files) {
        phi.Str(f.dir);
        phi.I32(1);
        phi.Str(f.name);
        phi.I32(f.encodedOffset);
    }
    phi.Str("/");
    phi.I32(0);

    ByteWriter fdi;
    fdi.I32(static_cast<std::int32_t>(files.size() + 1));
    fdi.Str("/");
    fdi.I32(0);
    for (const auto& f : files) {
        fdi.Str(f.dir);
        fdi.I32(1);
        fdi.Str(f.name);
        fdi.I32(f.encodedOffset);
    }

    const std::uint64_t primaryIndexOffset = pak.buf.size();
    const std::uint64_t primaryIndexSize = 4ULL + (ConfigMountPoint.size() + 1ULL) + 4ULL + 8ULL
        + (4ULL + 8ULL + 8ULL + 20ULL)
        + (4ULL + 8ULL + 8ULL + 20ULL)
        + 4ULL + encodedEntries.buf.size() + 4ULL;
    const std::uint64_t phiOffset = primaryIndexOffset + primaryIndexSize;
    const std::uint64_t phiSize = phi.buf.size();
    const std::uint64_t fdiOffset = phiOffset + phiSize;
    const std::uint64_t fdiSize = fdi.buf.size();

    const auto phiSha1 = Sha1(phi.buf.data(), phi.buf.size());
    const auto fdiSha1 = Sha1(fdi.buf.data(), fdi.buf.size());

    ByteWriter primary;
    primary.Str(ConfigMountPoint);
    primary.I32(static_cast<std::int32_t>(files.size()));
    primary.U64(pathHashSeed);
    primary.I32(1);
    primary.U64(phiOffset);
    primary.U64(phiSize);
    primary.Bytes(phiSha1.data(), phiSha1.size());
    primary.I32(1);
    primary.U64(fdiOffset);
    primary.U64(fdiSize);
    primary.Bytes(fdiSha1.data(), fdiSha1.size());
    primary.I32(static_cast<std::int32_t>(encodedEntries.buf.size()));
    primary.Bytes(encodedEntries.buf.data(), encodedEntries.buf.size());
    primary.I32(0);

    const auto primarySha1 = Sha1(primary.buf.data(), primary.buf.size());

    pak.Bytes(primary.buf.data(), primary.buf.size());
    pak.Bytes(phi.buf.data(), phi.buf.size());
    pak.Bytes(fdi.buf.data(), fdi.buf.size());

    for (int i = 0; i < 17; ++i) pak.U8(0);
    pak.U32(PakMagic);
    pak.U32(PakVersionV11);
    pak.U64(primaryIndexOffset);
    pak.U64(primary.buf.size());
    pak.Bytes(primarySha1.data(), primarySha1.size());
    for (int i = 0; i < 160; ++i) pak.U8(0);

    return std::move(pak.buf);
}

} // namespace Detail

inline std::vector<std::uint8_t> BuildPakV11(std::string_view iniPayload, std::uint64_t pathHashSeed = DefaultPathHashSeed) {
    return Detail::BuildPakV11Files({
        {"Windows/", "WindowsGameplayTags.ini", "Windows/WindowsGameplayTags.ini", iniPayload, 0, 0},
        {"WindowsServer/", "WindowsServerGameplayTags.ini", "WindowsServer/WindowsServerGameplayTags.ini", iniPayload, 0, 0},
        {"WinGDK/", "WinGDKGameplayTags.ini", "WinGDK/WinGDKGameplayTags.ini", iniPayload, 0, 0},
    }, pathHashSeed);
}

inline std::vector<std::uint8_t> BuildStartupPakV11(std::string_view settingsIniPayload, std::string_view tagsListIniPayload, std::uint64_t pathHashSeed = DefaultPathHashSeed) {
    return Detail::BuildPakV11Files({
        {"Windows/", "WindowsGameplayTags.ini", "Windows/WindowsGameplayTags.ini", settingsIniPayload, 0, 0},
        {"WindowsServer/", "WindowsServerGameplayTags.ini", "WindowsServer/WindowsServerGameplayTags.ini", settingsIniPayload, 0, 0},
        {"WinGDK/", "WinGDKGameplayTags.ini", "WinGDK/WinGDKGameplayTags.ini", settingsIniPayload, 0, 0},
        {"Tags/", "RuneSchemaGameplayTags.ini", "Tags/RuneSchemaGameplayTags.ini", tagsListIniPayload, 0, 0},
    }, pathHashSeed);
}

inline void CollectEquipmentGameplayTagsFromJson(const nlohmann::json& doc, std::string_view owner, std::map<std::string, std::string>& tags) {
    if (!doc.is_object()) return;
    const std::string prefix = owner.empty() ? std::string("RuneSchema") : std::string(owner);

    if (const auto it = doc.find("GameplayTags"); it != doc.end()) {
        if (it->is_array()) {
            for (const auto& item : *it) {
                if (item.is_string()) {
                    const auto tag = item.get<std::string>();
                    if (Detail::IsValidGameplayTag(tag))
                        tags.try_emplace(tag, Detail::SanitizeComment(prefix + " custom gameplay tag"));
                } else if (item.is_object() && item.contains("Tag") && item["Tag"].is_string()) {
                    const auto tag = item["Tag"].get<std::string>();
                    const auto comment = item.value("DevComment", prefix + " custom gameplay tag");
                    if (Detail::IsValidGameplayTag(tag))
                        tags.try_emplace(tag, Detail::SanitizeComment(comment));
                }
            }
        } else if (it->is_object()) {
            for (const auto& [tag, val] : it->items()) {
                if (!Detail::IsValidGameplayTag(tag)) continue;
                const auto comment = val.is_string() ? val.get<std::string>() : (prefix + " custom gameplay tag");
                tags.try_emplace(tag, Detail::SanitizeComment(comment));
            }
        }
    }

    if (const auto it = doc.find("AmmoFamilies"); it != doc.end() && it->is_object()) {
        for (const auto& [familyId, body] : it->items()) {
            if (!body.is_object()) continue;
            if (const auto tagIt = body.find("Tag"); tagIt != body.end() && tagIt->is_string()) {
                const auto tag = tagIt->get<std::string>();
                if (Detail::IsValidGameplayTag(tag))
                    tags.try_emplace(tag, Detail::SanitizeComment(prefix + " ammo family " + familyId));
            }
        }
    }

    if (const auto it = doc.find("MagicAmmo"); it != doc.end() && it->is_object()) {
        for (const auto& [ammoPath, body] : it->items()) {
            (void)ammoPath;
            if (!body.is_object()) continue;
            if (const auto catIt = body.find("Category"); catIt != body.end())
                Detail::ExtractTagFromJsonField(*catIt, tags, prefix + " magic ammo category");
        }
    }

    if (const auto it = doc.find("Items"); it != doc.end() && it->is_object()) {
        for (const auto& [itemPath, body] : it->items()) {
            (void)itemPath;
            if (!body.is_object()) continue;
            const auto propsIt = body.find("Properties");
            if (propsIt == body.end() || !propsIt->is_object()) continue;
            for (const char* fieldName : {"Category", "RequiredAmmoCategory", "ExcludedAmmoCategory"}) {
                if (const auto fIt = propsIt->find(fieldName); fIt != propsIt->end())
                    Detail::ExtractTagFromJsonField(*fIt, tags, prefix + " equipment tag");
            }
        }
    }
}

inline void CollectEquipmentGameplayTagsFromFolder(const std::filesystem::path& equipmentDir, std::string_view owner, std::map<std::string, std::string>& tags) {
    std::error_code ec;
    if (!std::filesystem::is_directory(equipmentDir, ec)) return;
    std::vector<std::filesystem::path> files;
    for (std::filesystem::recursive_directory_iterator it(equipmentDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        auto ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".json" && ext != ".jsonc") continue;
        const auto name = it->path().filename().string();
        if (name.empty() || name.front() == '.' || name.front() == '_') continue;
        const auto sz = it->file_size(ec);
        if (ec || sz == 0 || sz > 2 * 1024 * 1024) { ec.clear(); continue; }
        files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& file : files) {
        try {
            std::ifstream in(file, std::ios::binary);
            if (!in) continue;
            const std::string raw((std::istreambuf_iterator<char>(in)), {});
            const auto parsed = nlohmann::json::parse(raw, nullptr, true, true);
            CollectEquipmentGameplayTagsFromJson(parsed, owner, tags);
        } catch (...) {
            // Invalid JSON is reported later by EquipmentLoader with structured diagnostics.
        }
    }
}

// Extracts +GameplayTagList=(Tag="...",DevComment="...") entries from small (<256 KiB) config .pak files
// inside a mod's paks directory (e.g. Raider_P.pak) so RuneSchema's unified GameplayTags pak is a strict superset
// and never shadows tags declared inside a mod's own *GameplayTags.ini pak.
inline void CollectGameplayTagsFromModPaks(const std::filesystem::path& modRoot, std::string_view owner, std::map<std::string, std::string>& tags) {
    std::error_code ec;
    const auto paksDir = modRoot / "paks";
    if (!std::filesystem::is_directory(paksDir, ec)) return;
    const std::string fallbackComment = Detail::SanitizeComment((owner.empty() ? std::string("RuneSchema") : std::string(owner)) + " pak gameplay tag");
    for (std::filesystem::recursive_directory_iterator it(paksDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        auto ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".pak") continue;
        const auto sz = it->file_size(ec);
        if (ec || sz < 64 || sz > 256 * 1024) { ec.clear(); continue; }
        std::ifstream in(it->path(), std::ios::binary);
        if (!in) continue;
        std::string buf(static_cast<std::size_t>(sz), '\0');
        if (!in.read(buf.data(), static_cast<std::streamsize>(sz))) continue;

        static constexpr std::string_view kMarker = "GameplayTagList=(Tag=\"";
        std::size_t pos = 0;
        while ((pos = buf.find(kMarker, pos)) != std::string::npos) {
            const std::size_t tagStart = pos + kMarker.size();
            const std::size_t tagEnd = buf.find('"', tagStart);
            if (tagEnd == std::string::npos || tagEnd <= tagStart || tagEnd - tagStart > 128) {
                pos = tagStart;
                continue;
            }
            const std::string tag = buf.substr(tagStart, tagEnd - tagStart);
            std::string comment = fallbackComment;
            const std::size_t lineEnd = buf.find('\n', tagEnd);
            const std::size_t searchLimit = lineEnd == std::string::npos ? std::min(buf.size(), tagEnd + 220) : std::min(lineEnd, tagEnd + 220);
            static constexpr std::string_view kDevKey = "DevComment=\"";
            const std::size_t devPos = buf.find(kDevKey, tagEnd);
            if (devPos != std::string::npos && devPos + kDevKey.size() < searchLimit) {
                const std::size_t devStart = devPos + kDevKey.size();
                const std::size_t devEnd = buf.find('"', devStart);
                if (devEnd != std::string::npos && devEnd <= searchLimit) {
                    comment = Detail::SanitizeComment(std::string_view(buf).substr(devStart, devEnd - devStart));
                }
            }
            if (Detail::IsValidGameplayTag(tag)) {
                tags.try_emplace(tag, std::move(comment));
            }
            pos = tagEnd + 1;
        }
    }
}

// Writes or removes <paksDir>/zzzz_RuneSchema_GameplayTags_999_P.pak. Returns true if a non-empty pak is ready to mount.
inline bool SyncStartupPak(const std::filesystem::path& paksDir, const std::map<std::string, std::string>& tags) {
    std::error_code ec;
    const auto legacyPath = paksDir / LegacyGeneratedPakName;
    if (std::filesystem::exists(legacyPath, ec)) std::filesystem::remove(legacyPath, ec);
    ec.clear();
    const auto pakPath = paksDir / GeneratedPakName;
    if (tags.empty()) {
        if (std::filesystem::exists(pakPath, ec)) std::filesystem::remove(pakPath, ec);
        return false;
    }

    std::vector<TagEntry> entries;
    entries.reserve(tags.size());
    for (const auto& [tag, comment] : tags) entries.push_back(TagEntry{tag, comment});

    const auto ini = BuildGameplayTagsIni(entries);
    const auto listIni = BuildGameplayTagsListIni(entries);
    const auto bytes = BuildStartupPakV11(ini, listIni);

    std::filesystem::create_directories(paksDir, ec);
    if (ec) return false;

    if (std::filesystem::is_regular_file(pakPath, ec) && std::filesystem::file_size(pakPath, ec) == bytes.size()) {
        std::ifstream existing(pakPath, std::ios::binary);
        if (existing) {
            std::vector<std::uint8_t> current(bytes.size());
            if (existing.read(reinterpret_cast<char*>(current.data()), static_cast<std::streamsize>(current.size()))
                && current == bytes) {
                return true;
            }
        }
    }

    const auto tempPath = paksDir / "RuneSchema_GameplayTags_P.pak.tmp";
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) return false;
    }
    std::filesystem::rename(tempPath, pakPath, ec);
    if (ec) {
        ec.clear();
        std::filesystem::remove(pakPath, ec);
        ec.clear();
        std::filesystem::rename(tempPath, pakPath, ec);
        if (ec) {
            std::filesystem::remove(tempPath, ec);
            return std::filesystem::is_regular_file(pakPath, ec);
        }
    }
    return true;
}

namespace Detail {

inline bool WriteBinaryIfChanged(const std::filesystem::path& targetPath, const std::uint8_t* data, std::size_t size) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(targetPath, ec) && std::filesystem::file_size(targetPath, ec) == size) {
        std::ifstream existing(targetPath, std::ios::binary);
        if (existing) {
            std::vector<std::uint8_t> current(size);
            if (existing.read(reinterpret_cast<char*>(current.data()), static_cast<std::streamsize>(size))
                && std::memcmp(current.data(), data, size) == 0) {
                return true;
            }
        }
    }
    const auto tempPath = targetPath.parent_path() / (targetPath.filename().string() + ".tmp");
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!out.good()) return false;
    }
    std::filesystem::rename(tempPath, targetPath, ec);
    if (ec) {
        ec.clear();
        std::filesystem::remove(targetPath, ec);
        ec.clear();
        std::filesystem::rename(tempPath, targetPath, ec);
        if (ec) {
            std::filesystem::remove(tempPath, ec);
            return std::filesystem::is_regular_file(targetPath, ec);
        }
    }
    return true;
}

} // namespace Detail

// Synchronizes a complete .pak + .ucas + .utoc co-pak trio directory (such as
// RuneSchema.RegistryBridge/paks/GameplayTags) so PluginCatalog::PakDirectories and UE 5.6 IoStore
// mount it natively as a first-class plugin package. Removes trioDir cleanly when tags is empty.
inline bool SyncCoPakTrio(const std::filesystem::path& trioDir, const std::map<std::string, std::string>& tags) {
    std::error_code ec;
    if (tags.empty()) {
        if (std::filesystem::exists(trioDir, ec)) std::filesystem::remove_all(trioDir, ec);
        return false;
    }
    std::filesystem::create_directories(trioDir, ec);
    if (ec) return false;

    // Remove any non-triplet files inside trioDir so PluginCatalog::PakDirectories strict checks always pass.
    for (std::filesystem::directory_iterator it(trioDir, ec), end; !ec && it != end; it.increment(ec)) {
        const auto fn = it->path().filename().string();
        if (fn != GeneratedPakName && fn != GeneratedUcasName && fn != GeneratedUtocName) {
            std::filesystem::remove_all(it->path(), ec);
            ec.clear();
        }
    }

    std::vector<TagEntry> entries;
    entries.reserve(tags.size());
    for (const auto& [tag, comment] : tags) entries.push_back(TagEntry{tag, comment});
    const auto ini = BuildGameplayTagsIni(entries);
    const auto listIni = BuildGameplayTagsListIni(entries);
    const auto pakBytes = BuildStartupPakV11(ini, listIni);

    const bool okPak = Detail::WriteBinaryIfChanged(trioDir / GeneratedPakName, pakBytes.data(), pakBytes.size());
    const bool okUcas = Detail::WriteBinaryIfChanged(trioDir / GeneratedUcasName, EmptyZenUcas64.data(), EmptyZenUcas64.size());
    const bool okUtoc = Detail::WriteBinaryIfChanged(trioDir / GeneratedUtocName, EmptyZenUtoc202.data(), EmptyZenUtoc202.size());
    if (!okPak || !okUcas || !okUtoc) {
        std::filesystem::remove_all(trioDir, ec);
        return false;
    }
    return true;
}

} // namespace PS::GameplayTagsPak
