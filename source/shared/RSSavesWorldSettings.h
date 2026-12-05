#pragma once
// Read/write editor for Dragonwilds SPUD world configuration (INFO/CINF + GLOB/GOBS/NOBJ(DomPersistence)/PROP).
// Covers WorldName, FriendlyFire, SurvivalDifficulty (0=Normal, 1=Hard, 2=Creative, 3=Custom),
// HardcoreState (1=Inactive, 2=Active, 3=Failed, 4=Succeeded), and all 67 official Difficulty.* settings.

#include "RSSavesWorldStore.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::RSSavesWorldSettings {
namespace fs = std::filesystem;

struct SettingDef {
    const char* Category;
    const char* Tag;
    const char* Name;
    bool IsBool;
    float MinValue;
    float MaxValue;
    const char* Postfix;
    float DefaultNormal;
    float DefaultHard;
    float DefaultCreative;
};

// All 67 official DifficultySettingData assets extracted from Dragonwilds' Gameplay/DifficultySettings.
inline constexpr std::array<SettingDef, 67> OfficialSettings{{
    // Environment
    {"Environment", "Difficulty.Environment.FriendlyFire", "Friendly Fire", true, 0.f, 1.f, "", 0.f, 0.f, 0.f},
    {"Environment", "Difficulty.WorldEvents.MajorWorldEventFrequencyScale", "Major World Event Frequency Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Environment", "Difficulty.WorldEvents.MinorWorldEventFrequencyScale", "Minor World Event Frequency Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},

    // Player
    {"Player", "Difficulty.Player.HealthScale", "Player Health Scale", false, 0.5f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.StaminaScale", "Player Stamina Scale", false, 0.5f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.DamageScale", "Player Damage Scale", false, 0.5f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.ResistancesScale", "Player Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"Player", "Difficulty.Player.LifewardScale", "Lifeward Scale", false, 1.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.Invulnerable", "Invulnerable", true, 0.f, 1.f, "", 0.f, 0.f, 1.f},
    {"Player", "Difficulty.Player.InventoryCarryCapacityScale", "Inventory Carry Capacity Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.KeepInventoryOnDeath", "Retain Inventory On Death", true, 0.f, 1.f, "", 0.f, 0.f, 1.f},
    {"Player", "Difficulty.Player.MaxNumberOfGravestonesPerPlayer", "Max Gravestones Per Player", false, 0.f, 20.f, "", 10.f, 1.f, 10.f},
    {"Player", "Difficulty.Player.ResetLastCompletedXPLevelOnDeath", "Reset Last Completed XP Level On Death", true, 0.f, 1.f, "", 0.f, 1.f, 0.f},
    {"Player", "Difficulty.Player.SpellCostScale", "Spell Cost Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.SpellCooldownScale", "Spell Cooldown Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Player.TeleportationCostScale", "Teleportation Cost Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Progression.XPGainScale", "XP Gain Scale", false, 0.5f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Player", "Difficulty.Progression.AllSkillsMaxed", "All Skills Maxed", true, 0.f, 1.f, "", 0.f, 0.f, 1.f},

    // Survival Core
    {"Survival Core", "Difficulty.SurvivalCore.EnduranceDrainScale", "Endurance Drain Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Survival Core", "Difficulty.SurvivalCore.HydrationDrainScale", "Hydration Drain Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Survival Core", "Difficulty.SurvivalCore.SustenanceDrainScale", "Sustenance Drain Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Survival Core", "Difficulty.SurvivalCore.HungerKills", "Hunger Kills", true, 0.f, 1.f, "", 0.f, 1.f, 0.f},
    {"Survival Core", "Difficulty.SurvivalCore.ThirstKills", "Thirst Kills", true, 0.f, 1.f, "", 0.f, 1.f, 0.f},

    // Building & Crafting
    {"Building & Crafting", "Difficulty.Progression.AllBuildingPiecesUnlocked", "All Building Pieces Unlocked", true, 0.f, 1.f, "", 0.f, 0.f, 1.f},
    {"Building & Crafting", "Difficulty.Player.NoBuildingStability", "No Building Stability", true, 0.f, 1.f, "", 0.f, 0.f, 0.f},
    {"Building & Crafting", "Difficulty.Progression.BuildingMaterialCostScale", "Building Material Cost Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Building & Crafting", "Difficulty.Progression.AllCraftingRecipesUnlocked", "All Crafting Recipes Unlocked", true, 0.f, 1.f, "", 0.f, 0.f, 1.f},
    {"Building & Crafting", "Difficulty.Progression.CraftingCostScale", "Crafting Cost Scale", false, 0.f, 3.f, "x", 1.f, 1.f, 1.f},
    {"Building & Crafting", "Difficulty.Progression.ProcessingSpeedScale", "Processing Speed Scale", false, 0.5f, 3.f, "x", 1.f, 1.f, 1.f},

    // AI & Global
    {"AI & Global", "Difficulty.AI.DisableAggressiveAI", "Disable Aggressive AI", true, 0.f, 1.f, "", 0.f, 0.f, 1.f},
    {"AI & Global", "Difficulty.AI.Global", "Extra Player Difficulty Scaling", false, 0.f, 2.f, "x", 1.f, 1.f, 1.f},

    // AI Factions (12 factions x Damage / Health / Resistances)
    {"AI Factions", "Difficulty.AI.Beast.Damage", "Beast — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Beast.Health", "Beast — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Beast.Resistances", "Beast — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Boss.Damage", "Boss — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Boss.Health", "Boss — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Boss.Resistances", "Boss — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Construct.Damage", "Construct — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Construct.Health", "Construct — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Construct.Resistances", "Construct — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Critter.Damage", "Critter — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Critter.Health", "Critter — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Critter.Resistances", "Critter — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Garou.Damage", "Garou — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Garou.Health", "Garou — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Garou.Resistances", "Garou — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Goblin.Damage", "Goblin — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Goblin.Health", "Goblin — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Goblin.Resistances", "Goblin — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Kalphite.Damage", "Kalphite — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Kalphite.Health", "Kalphite — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Kalphite.Resistances", "Kalphite — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Kothaar.Damage", "Kothaar — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Kothaar.Health", "Kothaar — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Kothaar.Resistances", "Kothaar — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.MiniBoss.Damage", "Mini-Boss — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.MiniBoss.Health", "Mini-Boss — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.MiniBoss.Resistances", "Mini-Boss — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Skeleton.Damage", "Skeleton — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Skeleton.Health", "Skeleton — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Skeleton.Resistances", "Skeleton — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Undead.Damage", "Undead — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Undead.Health", "Undead — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Undead.Resistances", "Undead — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Zamorak.Damage", "Zamorak — Damage Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Zamorak.Health", "Zamorak — Health Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
    {"AI Factions", "Difficulty.AI.Zamorak.Resistances", "Zamorak — Resistances Scale", false, 0.5f, 3.f, "x", 1.f, 2.f, 1.f},
}};

inline float PresetDefaultFor(const SettingDef& def, std::uint32_t survivalDifficulty) {
    if (survivalDifficulty == 1) return def.DefaultHard;
    if (survivalDifficulty == 2) return def.DefaultCreative;
    return def.DefaultNormal;
}

struct WorldConfig {
    bool Loaded = false;
    bool HasPropBlock = false;
    std::string WorldName;
    std::string SlotNameOverride;         // Optional: updates DomPersistence PROP[3] when duplicating/renaming slot
    bool FriendlyFire = false;
    std::uint32_t SurvivalDifficulty = 0; // 0=Normal, 1=Hard, 2=Creative, 3=Custom
    std::uint32_t HardcoreState = 1;      // 1=Inactive, 2=Active, 3=Failed, 4=Succeeded
    bool HasWorldGuid = false;
    std::array<std::uint32_t, 4> WorldGuid{0, 0, 0, 0}; // GUID_A..D (CINF + DomPersistence PROP[1])
    bool HasSessionPrivacy = false;
    std::uint32_t SessionPrivacy = 0;
    bool HasCrossplay = false;
    bool CrossplayEnabled = false;
    std::map<std::string, float> CustomSettings;
};

inline std::array<std::uint32_t, 4> GenerateFreshWorldGuid(const std::array<std::uint32_t, 4>& avoid = {0, 0, 0, 0}) {
    std::array<std::uint32_t, 4> guid{0, 0, 0, 0};
    for (int attempt = 0; attempt < 16; ++attempt) {
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(guid.data()), sizeof(guid), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
            std::random_device rd;
            for (auto& w : guid) w = rd();
        }
        const bool allZero = (guid[0] == 0 && guid[1] == 0 && guid[2] == 0 && guid[3] == 0);
        if (!allZero && guid != avoid) return guid;
    }
    guid[0] ^= 0x9E3779B9u;
    if (guid == avoid) ++guid[1];
    return guid;
}

namespace detail {
inline std::uint32_t ReadU32(const std::uint8_t* p, std::size_t at, std::size_t end) {
    if (at + 4 > end) throw std::runtime_error("Unexpected end of SPUD archive");
    return std::uint32_t(p[at]) | (std::uint32_t(p[at + 1]) << 8)
        | (std::uint32_t(p[at + 2]) << 16) | (std::uint32_t(p[at + 3]) << 24);
}
inline float ReadF32(const std::uint8_t* p, std::size_t at, std::size_t end) {
    const std::uint32_t bits = ReadU32(p, at, end);
    float v = 0.f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}
inline void AppendU32(std::string& out, std::uint32_t v) {
    const char b[4]{
        static_cast<char>(v & 0xFFu),
        static_cast<char>((v >> 8) & 0xFFu),
        static_cast<char>((v >> 16) & 0xFFu),
        static_cast<char>((v >> 24) & 0xFFu)
    };
    out.append(b, 4);
}
inline void AppendU16(std::string& out, std::uint16_t v) {
    const char b[2]{static_cast<char>(v & 0xFFu), static_cast<char>((v >> 8) & 0xFFu)};
    out.append(b, 2);
}
inline void AppendF32(std::string& out, float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    AppendU32(out, bits);
}
inline void PatchU32(std::string& buf, std::size_t at, std::uint32_t v) {
    if (at + 4 > buf.size()) throw std::runtime_error("SPUD chunk length patch out of bounds");
    buf[at]     = static_cast<char>(v & 0xFFu);
    buf[at + 1] = static_cast<char>((v >> 8) & 0xFFu);
    buf[at + 2] = static_cast<char>((v >> 16) & 0xFFu);
    buf[at + 3] = static_cast<char>((v >> 24) & 0xFFu);
}
inline std::string ReadFString(const std::uint8_t* data, std::size_t& cur, std::size_t end) {
    if (cur + 4 > end) return {};
    const auto signedLen = static_cast<std::int32_t>(ReadU32(data, cur, end));
    cur += 4;
    if (signedLen == 0 || signedLen < -4096 || signedLen > 4096) return {};
    const bool wide = signedLen < 0;
    const std::size_t chars = static_cast<std::size_t>(wide ? -signedLen : signedLen);
    const std::size_t byteLen = chars * (wide ? 2u : 1u);
    if (cur + byteLen > end) return {};
    std::string s;
    if (chars > 1) s.reserve(chars - 1);
    for (std::size_t i = 0; i + 1 < chars; ++i) {
        const auto ch = data[cur + i * (wide ? 2u : 1u)];
        if (ch >= 32 && ch < 127) s.push_back(static_cast<char>(ch));
    }
    cur += byteLen;
    return s;
}
inline void AppendFStringAscii(std::string& out, std::string_view s) {
    if (s.empty()) { AppendU32(out, 0); return; }
    AppendU32(out, static_cast<std::uint32_t>(s.size() + 1));
    out.append(s.data(), s.size());
    out.push_back('\0');
}
inline std::string EncodeFStringAscii(std::string_view s) {
    std::string out;
    AppendFStringAscii(out, s);
    return out;
}
inline bool TagAt(const std::uint8_t* data, std::size_t size, std::size_t at, const char* tag) {
    return at + 8 <= size && std::memcmp(data + at, tag, 4) == 0;
}

// Decodes Unreal's TMap<FGameplayTag, float> stored inside DomPersistence PROP[8].
inline std::map<std::string, float> DecodeCustomMap(const std::uint8_t* data, std::size_t start, std::size_t end) {
    std::map<std::string, float> result;
    if (end - start < 8) return result;
    std::size_t cur = start;
    (void)ReadU32(data, cur, end); cur += 4; // map header (0)
    const std::uint32_t count = ReadU32(data, cur, end); cur += 4;
    if (count > 256) return result;
    for (std::uint32_t i = 0; i < count && cur < end; ++i) {
        std::string tagName;
        // Tagged struct properties terminated by FString("None")
        for (int guard = 0; guard < 16 && cur + 4 <= end; ++guard) {
            const auto propName = ReadFString(data, cur, end);
            if (propName.empty() || propName == "None") break;
            const auto propType = ReadFString(data, cur, end);
            if (cur + 9 > end) return result;
            (void)ReadU32(data, cur, end); cur += 4; // ArrayIndex
            const std::uint32_t valBytes = ReadU32(data, cur, end); cur += 4;
            const std::uint8_t hasGuid = data[cur++];
            if (hasGuid) {
                if (cur + 16 > end) return result;
                cur += 16;
            }
            if (cur + valBytes > end) return result;
            if (propName == "TagName" && propType == "NameProperty") {
                std::size_t tc = cur;
                tagName = ReadFString(data, tc, cur + valBytes);
            }
            cur += valBytes;
        }
        if (cur + 4 > end) break;
        const float val = ReadF32(data, cur, end); cur += 4;
        if (!tagName.empty() && std::isfinite(val)) result[tagName] = val;
    }
    return result;
}

// Bit-exact encoder matching UE5/SPUD's TMap<FGameplayTag, float> in DomPersistence PROP[8].
inline std::string EncodeCustomMap(const std::map<std::string, float>& entries) {
    std::string out;
    AppendU32(out, 0); // header
    AppendU32(out, static_cast<std::uint32_t>(entries.size()));
    for (const auto& [tag, val] : entries) {
        AppendFStringAscii(out, "TagName");
        AppendFStringAscii(out, "NameProperty");
        AppendU32(out, 0); // ArrayIndex
        const std::string encodedTag = EncodeFStringAscii(tag);
        AppendU32(out, static_cast<std::uint32_t>(encodedTag.size()));
        out.push_back('\0'); // HasPropertyGuid = 0
        out.append(encodedTag);
        AppendFStringAscii(out, "None");
        AppendF32(out, val);
    }
    return out;
}

struct ChunkSpan {
    std::size_t TagPos = 0;   // offset of 4-char tag
    std::size_t DataStart = 0; // TagPos + 8
    std::size_t DataEnd = 0;   // DataStart + len
};

inline bool FindTopChunk(const std::uint8_t* data, std::size_t size, const char* tag, ChunkSpan& out) {
    if (size < 16 || std::memcmp(data, "SAVE", 4) != 0) return false;
    const std::size_t rootEnd = std::min<std::size_t>(size, 8u + ReadU32(data, 4, size));
    std::size_t pos = 8;
    while (pos + 8 <= rootEnd) {
        const std::uint32_t len = ReadU32(data, pos + 4, rootEnd);
        const std::size_t start = pos + 8;
        if (len > rootEnd - start) break;
        if (std::memcmp(data + pos, tag, 4) == 0) {
            out = {pos, start, start + len};
            return true;
        }
        pos = start + len;
    }
    return false;
}

struct DomPropLoc {
    ChunkSpan Glob, Gobs, Nobj, Prop;
    bool Valid = false;
};

// Locates GLOB -> GOBS -> NOBJ("DomPersistence") -> PROP cleanly by walking SPUD chunk boundaries.
inline DomPropLoc LocateDomPersistenceProp(const std::uint8_t* data, std::size_t size) {
    DomPropLoc loc{};
    if (!FindTopChunk(data, size, "GLOB", loc.Glob)) return loc;
    // Scan inside GLOB for GOBS chunk (after META)
    std::size_t gobsPos = 0;
    for (std::size_t p = loc.Glob.DataStart; p + 8 <= loc.Glob.DataEnd; ++p) {
        if (std::memcmp(data + p, "GOBS", 4) == 0) {
            const std::uint32_t len = ReadU32(data, p + 4, loc.Glob.DataEnd);
            if (len > 0 && p + 8 + len <= loc.Glob.DataEnd) {
                // Verify first child inside GOBS is NOBJ
                if (p + 16 <= loc.Glob.DataEnd && std::memcmp(data + p + 8, "NOBJ", 4) == 0) {
                    loc.Gobs = {p, p + 8, p + 8 + len};
                    gobsPos = p;
                    break;
                }
            }
        }
    }
    if (!gobsPos) return loc;

    // Walk NOBJ chunks inside GOBS to find DomPersistence
    std::size_t cur = loc.Gobs.DataStart;
    while (cur + 8 <= loc.Gobs.DataEnd) {
        if (std::memcmp(data + cur, "NOBJ", 4) != 0) break;
        const std::uint32_t nlen = ReadU32(data, cur + 4, loc.Gobs.DataEnd);
        const std::size_t nstart = cur + 8;
        if (nlen > loc.Gobs.DataEnd - nstart) break;
        const std::size_t nend = nstart + nlen;
        // NOBJ header: 4-byte flags/id + FString object name
        if (nstart + 8 <= nend) {
            std::size_t nameCur = nstart + 4;
            const auto objName = ReadFString(data, nameCur, nend);
            if (objName == "DomPersistence") {
                loc.Nobj = {cur, nstart, nend};
                for (std::size_t pp = nameCur; pp + 8 <= nend; ++pp) {
                    if (std::memcmp(data + pp, "PROP", 4) == 0) {
                        const std::uint32_t plen = ReadU32(data, pp + 4, nend);
                        if (plen >= 60 && pp + 8 + plen <= nend) {
                            loc.Prop = {pp, pp + 8, pp + 8 + plen};
                            loc.Valid = true;
                            return loc;
                        }
                    }
                }
            }
        }
        cur = nend;
    }
    return loc;
}
} // namespace detail

inline WorldConfig ReadWorldSettingsFromBytes(std::string_view bytes) {
    WorldConfig cfg;
    RSSavesWorldStore::ValidateSpudArchive(bytes);
    const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
    const std::size_t size = bytes.size();

    // 1. Read INFO -> CINF (World Select summary table)
    detail::ChunkSpan info{};
    if (detail::FindTopChunk(data, size, "INFO", info)) {
        for (std::size_t p = info.DataStart; p + 8 <= info.DataEnd; ++p) {
            if (!detail::TagAt(data, info.DataEnd, p, "CINF")) continue;
            const std::size_t cs = p + 8;
            const std::size_t ce = std::min(info.DataEnd, cs + std::size_t(detail::ReadU32(data, p + 4, info.DataEnd)));
            std::size_t c = cs;
            if (c + 4 > ce) break;
            const std::uint32_t keyCount = detail::ReadU32(data, c, ce); c += 4;
            if (keyCount == 0 || keyCount > 256) break;
            std::vector<std::string> keys;
            keys.reserve(keyCount);
            for (std::uint32_t k = 0; k < keyCount && c < ce; ++k) keys.push_back(detail::ReadFString(data, c, ce));
            if (keys.size() != keyCount || c + 4 > ce) break;
            const std::uint32_t offCount = detail::ReadU32(data, c, ce); c += 4;
            if (offCount != keyCount || c + (std::size_t(offCount) + 1) * 4 > ce) break;
            std::vector<std::uint32_t> offs(offCount + 1);
            for (std::uint32_t k = 0; k <= offCount; ++k) { offs[k] = detail::ReadU32(data, c, ce); c += 4; }
            const std::size_t valBase = c;
            for (std::uint32_t k = 0; k < keyCount; ++k) {
                if (offs[k] > offs[k + 1] || valBase + offs[k + 1] > ce) continue;
                std::size_t vc = valBase + offs[k];
                const std::size_t ve = valBase + offs[k + 1];
                const auto& name = keys[k];
                if (name == "WorldName") cfg.WorldName = detail::ReadFString(data, vc, ve);
                else if (name == "GUID_A" && ve - vc == 4) { cfg.WorldGuid[0] = detail::ReadU32(data, vc, ve); cfg.HasWorldGuid = true; }
                else if (name == "GUID_B" && ve - vc == 4) { cfg.WorldGuid[1] = detail::ReadU32(data, vc, ve); cfg.HasWorldGuid = true; }
                else if (name == "GUID_C" && ve - vc == 4) { cfg.WorldGuid[2] = detail::ReadU32(data, vc, ve); cfg.HasWorldGuid = true; }
                else if (name == "GUID_D" && ve - vc == 4) { cfg.WorldGuid[3] = detail::ReadU32(data, vc, ve); cfg.HasWorldGuid = true; }
                else if (name == "FriendlyFire" && ve - vc == 1) cfg.FriendlyFire = (data[vc] != 0);
                else if (name == "SurvivalDifficulty" && ve - vc == 4) cfg.SurvivalDifficulty = detail::ReadU32(data, vc, ve);
                else if (name == "HardcoreState" && ve - vc == 4) cfg.HardcoreState = detail::ReadU32(data, vc, ve);
                else if (name == "SessionPrivacy" && ve - vc == 4) { cfg.SessionPrivacy = detail::ReadU32(data, vc, ve); cfg.HasSessionPrivacy = true; }
                else if (name == "CrossplayEnabled" && ve - vc == 4) { cfg.CrossplayEnabled = (detail::ReadU32(data, vc, ve) != 0); cfg.HasCrossplay = true; }
                else if (name.starts_with("Difficulty.") && ve - vc == 4) {
                    const float fv = detail::ReadF32(data, vc, ve);
                    if (std::isfinite(fv)) cfg.CustomSettings[name] = fv;
                }
            }
            cfg.Loaded = true;
            break;
        }
    }

    // 2. Read GLOB -> GOBS -> NOBJ(DomPersistence) -> PROP (authoritative gameplay settings)
    const auto dom = detail::LocateDomPersistenceProp(data, size);
    if (dom.Valid) {
        const std::size_t ps = dom.Prop.DataStart, pe = dom.Prop.DataEnd;
        const std::uint32_t nProps = detail::ReadU32(data, ps, pe);
        if (nProps >= 13 && ps + 4 + (std::size_t(nProps) + 1) * 4 <= pe) {
            std::vector<std::uint32_t> offs(nProps + 1);
            for (std::uint32_t i = 0; i <= nProps; ++i) offs[i] = detail::ReadU32(data, ps + 4 + i * 4, pe);
            const std::size_t valBase = ps + 4 + (std::size_t(nProps) + 1) * 4;
            if (valBase + offs[nProps] <= pe
                && (offs[6] - offs[5]) == 1
                && (offs[7] - offs[6]) == 2
                && (offs[8] - offs[7]) == 2) {
                cfg.HasPropBlock = true;
                std::size_t wc = valBase + offs[2];
                const auto propName = detail::ReadFString(data, wc, valBase + offs[3]);
                if (!propName.empty()) cfg.WorldName = propName;
                cfg.FriendlyFire = (data[valBase + offs[5]] != 0);
                cfg.SurvivalDifficulty = std::uint32_t(data[valBase + offs[6]]) | (std::uint32_t(data[valBase + offs[6] + 1]) << 8);
                cfg.HardcoreState = std::uint32_t(data[valBase + offs[7]]) | (std::uint32_t(data[valBase + offs[7] + 1]) << 8);
                auto propMap = detail::DecodeCustomMap(data, valBase + offs[8], valBase + offs[9]);
                for (const auto& [k, v] : propMap) cfg.CustomSettings[k] = v;
                cfg.Loaded = true;
            }
        }
    }
    return cfg;
}

inline WorldConfig ReadWorldSettings(const fs::path& savPath) {
    return ReadWorldSettingsFromBytes(RSSavesWorldStore::ReadBinary(savPath));
}

// Rewrites BOTH INFO/CINF and GLOB/GOBS/NOBJ(DomPersistence)/PROP cleanly, recalculating all chunk lengths
// and verifying SPUD integrity before returning the updated binary payload.
inline std::string PatchWorldSettingsBytes(std::string_view inputBytes, const WorldConfig& cfg) {
    RSSavesWorldStore::ValidateSpudArchive(inputBytes);
    if (cfg.WorldName.empty() || cfg.WorldName.size() > 128)
        throw std::runtime_error("World name must be 1 to 128 characters.");
    if (cfg.SurvivalDifficulty > 3)
        throw std::runtime_error("Unsupported world difficulty preset.");
    if (cfg.HardcoreState < 1 || cfg.HardcoreState > 4)
        throw std::runtime_error("Unsupported hardcore state.");

    std::string out(inputBytes);

    // Keep FriendlyFire mirrored in CustomSettings if present, or sync bool
    std::map<std::string, float> custom = cfg.CustomSettings;
    if (custom.contains("Difficulty.Environment.FriendlyFire")) {
        custom["Difficulty.Environment.FriendlyFire"] = cfg.FriendlyFire ? 1.f : 0.f;
    }

    // ---- PASS 1: Patch GLOB -> GOBS -> NOBJ(DomPersistence) -> PROP (done first so INFO offsets stay valid!) ----
    {
        const auto* data = reinterpret_cast<const std::uint8_t*>(out.data());
        const auto dom = detail::LocateDomPersistenceProp(data, out.size());
        if (dom.Valid) {
            const std::size_t ps = dom.Prop.DataStart, pe = dom.Prop.DataEnd;
            const std::uint32_t nProps = detail::ReadU32(data, ps, pe);
            if (nProps >= 13 && ps + 4 + (std::size_t(nProps) + 1) * 4 <= pe) {
                std::vector<std::uint32_t> offs(nProps + 1);
                for (std::uint32_t i = 0; i <= nProps; ++i) offs[i] = detail::ReadU32(data, ps + 4 + i * 4, pe);
                const std::size_t valBase = ps + 4 + (std::size_t(nProps) + 1) * 4;
                if (valBase + offs[nProps] <= pe
                    && (offs[6] - offs[5]) == 1
                    && (offs[7] - offs[6]) == 2
                    && (offs[8] - offs[7]) == 2) {
                    std::vector<std::string> propBlobs(nProps);
                    for (std::uint32_t i = 0; i < nProps; ++i) {
                        propBlobs[i].assign(out.data() + valBase + offs[i], offs[i + 1] - offs[i]);
                    }
                    // Update Prop[1] WorldGuid (optional), Prop[2] WorldName, Prop[3] SlotName (optional),
                    // Prop[5] bFriendlyFire, Prop[6] SurvivalDifficulty, Prop[7] HardcoreState, Prop[8] CustomDifficultySettings
                    if (cfg.HasWorldGuid && propBlobs[1].size() == 16) {
                        propBlobs[1].clear();
                        for (std::uint32_t w : cfg.WorldGuid) detail::AppendU32(propBlobs[1], w);
                    }
                    propBlobs[2] = detail::EncodeFStringAscii(cfg.WorldName);
                    if (!cfg.SlotNameOverride.empty()) {
                        propBlobs[3] = detail::EncodeFStringAscii(cfg.SlotNameOverride);
                    }
                    propBlobs[5].assign(1, cfg.FriendlyFire ? '\x01' : '\x00');
                    propBlobs[6].clear(); detail::AppendU16(propBlobs[6], static_cast<std::uint16_t>(cfg.SurvivalDifficulty));
                    propBlobs[7].clear(); detail::AppendU16(propBlobs[7], static_cast<std::uint16_t>(cfg.HardcoreState));
                    propBlobs[8] = detail::EncodeCustomMap(custom);

                    std::string newPropData;
                    detail::AppendU32(newPropData, nProps);
                    std::uint32_t curOff = 0;
                    for (std::uint32_t i = 0; i < nProps; ++i) {
                        detail::AppendU32(newPropData, curOff);
                        curOff += static_cast<std::uint32_t>(propBlobs[i].size());
                    }
                    detail::AppendU32(newPropData, curOff);
                    for (const auto& blob : propBlobs) newPropData.append(blob);

                    // Preserve any trailing bytes inside PROP after the original valBase+offs[nProps]
                    const std::size_t origPropTailStart = valBase + offs[nProps];
                    if (origPropTailStart < pe) newPropData.append(out.data() + origPropTailStart, pe - origPropTailStart);

                    const std::int64_t delta = static_cast<std::int64_t>(newPropData.size())
                        - static_cast<std::int64_t>(dom.Prop.DataEnd - dom.Prop.DataStart);
                    out.replace(dom.Prop.DataStart, dom.Prop.DataEnd - dom.Prop.DataStart, newPropData);

                    // Update chunk lengths: PROP, NOBJ, GOBS, GLOB, and root SAVE
                    auto addLen = [&](std::size_t tagPos) {
                        const auto* raw = reinterpret_cast<const std::uint8_t*>(out.data());
                        const std::int64_t curLen = static_cast<std::int64_t>(detail::ReadU32(raw, tagPos + 4, out.size()));
                        if (curLen + delta < 0) throw std::runtime_error("SPUD chunk underflow while patching PROP");
                        detail::PatchU32(out, tagPos + 4, static_cast<std::uint32_t>(curLen + delta));
                    };
                    addLen(dom.Prop.TagPos);
                    addLen(dom.Nobj.TagPos);
                    addLen(dom.Gobs.TagPos);
                    addLen(dom.Glob.TagPos);
                    addLen(0); // Root SAVE
                }
            }
        }
    }

    // ---- PASS 2: Patch INFO -> CINF ----
    {
        const auto* data = reinterpret_cast<const std::uint8_t*>(out.data());
        detail::ChunkSpan info{};
        if (!detail::FindTopChunk(data, out.size(), "INFO", info))
            throw std::runtime_error("World archive has no INFO chunk");
        std::size_t cinfTag = 0, cinfStart = 0, cinfEnd = 0;
        for (std::size_t p = info.DataStart; p + 8 <= info.DataEnd; ++p) {
            if (detail::TagAt(data, info.DataEnd, p, "CINF")) {
                cinfTag = p;
                cinfStart = p + 8;
                cinfEnd = cinfStart + detail::ReadU32(data, p + 4, info.DataEnd);
                break;
            }
        }
        if (!cinfTag || cinfEnd > info.DataEnd)
            throw std::runtime_error("World archive has no valid CINF metadata block");

        std::size_t c = cinfStart;
        const std::uint32_t keyCount = detail::ReadU32(data, c, cinfEnd); c += 4;
        if (keyCount == 0 || keyCount > 256) throw std::runtime_error("Invalid CINF key count");
        std::vector<std::string> keys;
        keys.reserve(keyCount);
        for (std::uint32_t k = 0; k < keyCount; ++k) keys.push_back(detail::ReadFString(data, c, cinfEnd));
        const std::uint32_t offCount = detail::ReadU32(data, c, cinfEnd); c += 4;
        if (offCount != keyCount) throw std::runtime_error("Invalid CINF offset table");
        std::vector<std::uint32_t> offs(offCount + 1);
        for (std::uint32_t k = 0; k <= offCount; ++k) { offs[k] = detail::ReadU32(data, c, cinfEnd); c += 4; }
        const std::size_t valBase = c;
        if (valBase + offs[keyCount] > cinfEnd) throw std::runtime_error("Truncated CINF values");

        // Rebuild ordered key/value table: preserve all non-Difficulty.* keys in original order,
        // update WorldName / FriendlyFire / SurvivalDifficulty / HardcoreState, and insert custom Difficulty.* floats right after HardcoreState!
        std::vector<std::pair<std::string, std::string>> entries;
        entries.reserve(keyCount + custom.size());
        bool insertedCustom = false;
        auto pushCustom = [&] {
            if (insertedCustom) return;
            insertedCustom = true;
            for (const auto& [tag, fval] : custom) {
                std::string fb;
                detail::AppendF32(fb, fval);
                entries.emplace_back(tag, std::move(fb));
            }
        };
        for (std::uint32_t k = 0; k < keyCount; ++k) {
            const auto& name = keys[k];
            if (name.starts_with("Difficulty.")) continue; // replaced by current custom map
            std::string val(out.data() + valBase + offs[k], offs[k + 1] - offs[k]);
            if (name == "WorldName") {
                val = detail::EncodeFStringAscii(cfg.WorldName);
            } else if (cfg.HasWorldGuid && name == "GUID_A") {
                val.clear(); detail::AppendU32(val, cfg.WorldGuid[0]);
            } else if (cfg.HasWorldGuid && name == "GUID_B") {
                val.clear(); detail::AppendU32(val, cfg.WorldGuid[1]);
            } else if (cfg.HasWorldGuid && name == "GUID_C") {
                val.clear(); detail::AppendU32(val, cfg.WorldGuid[2]);
            } else if (cfg.HasWorldGuid && name == "GUID_D") {
                val.clear(); detail::AppendU32(val, cfg.WorldGuid[3]);
            } else if (name == "FriendlyFire") {
                val.assign(1, cfg.FriendlyFire ? '\x01' : '\x00');
            } else if (name == "SurvivalDifficulty") {
                val.clear(); detail::AppendU32(val, cfg.SurvivalDifficulty);
            } else if (name == "HardcoreState") {
                val.clear(); detail::AppendU32(val, cfg.HardcoreState);
            } else if (cfg.HasSessionPrivacy && name == "SessionPrivacy") {
                val.clear(); detail::AppendU32(val, cfg.SessionPrivacy);
            } else if (cfg.HasCrossplay && name == "CrossplayEnabled") {
                val.clear(); detail::AppendU32(val, cfg.CrossplayEnabled ? 1u : 0u);
            }
            entries.emplace_back(name, std::move(val));
            if (name == "HardcoreState") pushCustom();
        }
        pushCustom();

        std::string newCinf;
        detail::AppendU32(newCinf, static_cast<std::uint32_t>(entries.size()));
        for (const auto& [k, v] : entries) detail::AppendFStringAscii(newCinf, k);
        detail::AppendU32(newCinf, static_cast<std::uint32_t>(entries.size()));
        std::uint32_t curOff = 0;
        for (const auto& [k, v] : entries) {
            detail::AppendU32(newCinf, curOff);
            curOff += static_cast<std::uint32_t>(v.size());
        }
        detail::AppendU32(newCinf, curOff);
        for (const auto& [k, v] : entries) newCinf.append(v);

        const std::int64_t delta = static_cast<std::int64_t>(newCinf.size())
            - static_cast<std::int64_t>(cinfEnd - cinfStart);
        out.replace(cinfStart, cinfEnd - cinfStart, newCinf);

        auto addLen = [&](std::size_t tagPos) {
            const auto* raw = reinterpret_cast<const std::uint8_t*>(out.data());
            const std::int64_t curLen = static_cast<std::int64_t>(detail::ReadU32(raw, tagPos + 4, out.size()));
            if (curLen + delta < 0) throw std::runtime_error("SPUD chunk underflow while patching CINF");
            detail::PatchU32(out, tagPos + 4, static_cast<std::uint32_t>(curLen + delta));
        };
        addLen(cinfTag);
        addLen(info.TagPos);
        addLen(0); // Root SAVE
    }

    RSSavesWorldStore::ValidateSpudArchive(out);
    return out;
}

inline void SaveWorldSettingsToFile(const fs::path& mirrorRoot, std::string_view slotName,
    const fs::path& targetSavPath, const WorldConfig& cfg, const std::function<bool()>& gameStopped,
    bool alsoMirror = true) {
    if (!gameStopped || !gameStopped())
        throw std::runtime_error("Close Dragonwilds before modifying world settings.");
    const auto slot = RSSavesWorldStore::RequireSlot(slotName);
    const auto original = RSSavesWorldStore::ReadBinary(targetSavPath);
    if (alsoMirror && !mirrorRoot.empty()) {
        try { (void)RSSavesWorldStore::MirrorWorld(mirrorRoot, slot, original, "Before world settings edit"); } catch (...) {}
    }
    const auto patched = PatchWorldSettingsBytes(original, cfg);
    RSSavesWorldStore::WriteAtomicVerified(targetSavPath, patched);
    if (alsoMirror && !mirrorRoot.empty()) {
        try { (void)RSSavesWorldStore::MirrorWorld(mirrorRoot, slot, patched, "World settings edited"); } catch (...) {}
    }
}

// Duplicates a SPUD world archive with a new WorldName, new SlotName, fresh 128-bit WorldGuid
// (in both INFO/CINF and DomPersistence PROP[1]), and optional world type override.
inline std::string DuplicateWorldBytes(std::string_view inputBytes, std::string_view newWorldName,
    std::string_view newSlotName, bool overrideWorldType = false,
    std::uint32_t newSurvivalDifficulty = 0, std::uint32_t newHardcoreState = 1) {
    RSSavesWorldStore::ValidateSpudArchive(inputBytes);
    const auto slot = RSSavesWorldStore::RequireSlot(newSlotName);
    if (newWorldName.empty() || newWorldName.size() > 128)
        throw std::runtime_error("Copied world name must be 1 to 128 characters.");
    auto cfg = ReadWorldSettingsFromBytes(inputBytes);
    cfg.WorldName = std::string(newWorldName);
    cfg.SlotNameOverride = slot;
    cfg.WorldGuid = GenerateFreshWorldGuid(cfg.WorldGuid);
    cfg.HasWorldGuid = true;
    if (overrideWorldType) {
        cfg.SurvivalDifficulty = newSurvivalDifficulty;
        cfg.HardcoreState = newHardcoreState;
    }
    return PatchWorldSettingsBytes(inputBytes, cfg);
}

struct CopyWorldResult {
    std::string NewSlot;
    std::string NewWorldName;
    fs::path LocalSavFile;
    fs::path MirrorSavFile;
    bool QueuedGamePass = false;
};

// Safely copies an existing world .sav to a brand-new slot with a unique World GUID.
// Never overwrites an existing world slot; writes atomically to Steam SaveGames and/or RSSaves mirror.
inline CopyWorldResult CopyWorldToSlot(const fs::path& mirrorRoot, const fs::path& localSaveGamesDir,
    const fs::path& sourceSavPath, std::string_view newWorldName, std::string_view newSlotName,
    const std::function<bool()>& gameStopped,
    bool writeToLocalSaveGames = true, bool queueForGamePass = false,
    bool overrideWorldType = false, std::uint32_t newSurvivalDifficulty = 0, std::uint32_t newHardcoreState = 1) {
    if ((writeToLocalSaveGames || queueForGamePass) && (!gameStopped || !gameStopped()))
        throw std::runtime_error("Close Dragonwilds before copying a world into SaveGames or Game Pass queue.");
    const auto slot = RSSavesWorldStore::RequireSlot(newSlotName);
    const fs::path localTarget = (!localSaveGamesDir.empty() && writeToLocalSaveGames)
        ? (localSaveGamesDir / (RSSavesWorldStore::Utf8ToWide(slot) + L".sav"))
        : fs::path{};
    const fs::path mirrorTarget = !mirrorRoot.empty() ? RSSavesWorldStore::MirrorPath(mirrorRoot, slot) : fs::path{};

    std::error_code ec;
    if (!localTarget.empty() && fs::exists(localTarget, ec))
        throw std::runtime_error("A Steam/Epic world named '" + slot + "' already exists. Choose a different slot name.");
    if (!mirrorTarget.empty() && fs::exists(mirrorTarget, ec))
        throw std::runtime_error("A world mirror named '" + slot + "' already exists. Choose a different slot name.");

    const auto sourceBytes = RSSavesWorldStore::ReadBinary(sourceSavPath);
    const auto copiedBytes = DuplicateWorldBytes(sourceBytes, newWorldName, slot,
        overrideWorldType, newSurvivalDifficulty, newHardcoreState);

    CopyWorldResult res;
    res.NewSlot = slot;
    res.NewWorldName = std::string(newWorldName);
    if (!localTarget.empty()) {
        RSSavesWorldStore::WriteAtomicVerified(localTarget, copiedBytes);
        res.LocalSavFile = localTarget;
    }
    if (!mirrorRoot.empty()) {
        const auto m = RSSavesWorldStore::MirrorWorld(mirrorRoot, slot, copiedBytes, "Copied world");
        res.MirrorSavFile = m.MirrorFile;
        if (queueForGamePass) {
            RSSavesWorldStore::QueueWorldImport(mirrorRoot, slot, m.MirrorFile, gameStopped);
            res.QueuedGamePass = true;
        }
    }
    return res;
}

} // namespace PS::RSSavesWorldSettings
