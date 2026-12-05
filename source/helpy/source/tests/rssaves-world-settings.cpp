#include "RSSavesWorldSettings.h"
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
namespace fs = std::filesystem;
using namespace PS::RSSavesWorldSettings;

std::string MakeChunk(const char tag[4], const std::string& payload) {
    std::string out;
    out.append(tag, 4);
    detail::AppendU32(out, static_cast<std::uint32_t>(payload.size()));
    out.append(payload);
    return out;
}

std::string MakeSyntheticSpudWorld(const std::string& worldName, bool friendlyFire,
    std::uint32_t survivalDiff, std::uint32_t hardcoreState,
    const std::map<std::string, float>& customSettings) {
    // 1. Build INFO -> CINF
    std::vector<std::pair<std::string, std::string>> cinfEntries;
    cinfEntries.emplace_back("WorldName", detail::EncodeFStringAscii(worldName));
    cinfEntries.emplace_back("FriendlyFire", std::string(1, friendlyFire ? '\x01' : '\x00'));
    { std::string b; detail::AppendU32(b, survivalDiff); cinfEntries.emplace_back("SurvivalDifficulty", b); }
    { std::string b; detail::AppendU32(b, hardcoreState); cinfEntries.emplace_back("HardcoreState", b); }
    for (const auto& [tag, val] : customSettings) {
        std::string b; detail::AppendF32(b, val);
        cinfEntries.emplace_back(tag, b);
    }
    cinfEntries.emplace_back("MapName", detail::EncodeFStringAscii("L_World"));

    std::string cinfPayload;
    detail::AppendU32(cinfPayload, static_cast<std::uint32_t>(cinfEntries.size()));
    for (const auto& [k, v] : cinfEntries) detail::AppendFStringAscii(cinfPayload, k);
    detail::AppendU32(cinfPayload, static_cast<std::uint32_t>(cinfEntries.size()));
    std::uint32_t off = 0;
    for (const auto& [k, v] : cinfEntries) {
        detail::AppendU32(cinfPayload, off);
        off += static_cast<std::uint32_t>(v.size());
    }
    detail::AppendU32(cinfPayload, off);
    for (const auto& [k, v] : cinfEntries) cinfPayload.append(v);
    const std::string infoChunk = MakeChunk("INFO", MakeChunk("CINF", cinfPayload));

    // 2. Build GLOB -> GOBS -> NOBJ("DomPersistence") -> PROP (13 properties)
    std::vector<std::string> props(13);
    props[0] = "dummy0";
    props[1] = "dummy1";
    props[2] = detail::EncodeFStringAscii(worldName);
    props[3] = "guid0123456789ab";
    props[4] = "owner";
    props[5].assign(1, friendlyFire ? '\x01' : '\x00');
    detail::AppendU16(props[6], static_cast<std::uint16_t>(survivalDiff));
    detail::AppendU16(props[7], static_cast<std::uint16_t>(hardcoreState));
    props[8] = detail::EncodeCustomMap(customSettings);
    props[9] = "p9";
    props[10] = "p10";
    props[11] = "p11";
    props[12] = "p12";

    std::string propPayload;
    detail::AppendU32(propPayload, static_cast<std::uint32_t>(props.size()));
    std::uint32_t poff = 0;
    for (const auto& p : props) {
        detail::AppendU32(propPayload, poff);
        poff += static_cast<std::uint32_t>(p.size());
    }
    detail::AppendU32(propPayload, poff);
    for (const auto& p : props) propPayload.append(p);

    std::string nobjPayload;
    detail::AppendU32(nobjPayload, 1);
    detail::AppendFStringAscii(nobjPayload, "DomPersistence");
    nobjPayload.append(MakeChunk("PROP", propPayload));

    const std::string gobsChunk = MakeChunk("GOBS", MakeChunk("NOBJ", nobjPayload));
    const std::string globChunk = MakeChunk("GLOB", MakeChunk("META", "meta") + gobsChunk);
    const std::string lvlsChunk = MakeChunk("LVLS", "fake-level-data");

    return MakeChunk("SAVE", infoChunk + globChunk + lvlsChunk);
}

void TestSyntheticRoundTrip(const fs::path& tempRoot) {
    const auto original = MakeSyntheticSpudWorld("Ashenfall Prime", false, 0, 1, {});
    const auto parsed = ReadWorldSettingsFromBytes(original);
    assert(parsed.Loaded);
    assert(parsed.HasPropBlock);
    assert(parsed.WorldName == "Ashenfall Prime");
    assert(!parsed.FriendlyFire);
    assert(parsed.SurvivalDifficulty == 0);
    assert(parsed.HardcoreState == 1);
    assert(parsed.CustomSettings.empty());

    // Patch to Custom mode with renamed world, FriendlyFire on, and 4 Difficulty.* rules
    WorldConfig edited = parsed;
    edited.WorldName = "A Much Longer Custom World Name For Testing Chunk Resize";
    edited.FriendlyFire = true;
    edited.SurvivalDifficulty = 3;
    edited.HardcoreState = 1;
    edited.CustomSettings["Difficulty.Player.HealthScale"] = 2.5f;
    edited.CustomSettings["Difficulty.Player.KeepInventoryOnDeath"] = 1.f;
    edited.CustomSettings["Difficulty.Progression.XPGainScale"] = 3.f;
    edited.CustomSettings["Difficulty.AI.DisableAggressiveAI"] = 1.f;

    const auto patched1 = PatchWorldSettingsBytes(original, edited);
    PS::RSSavesWorldStore::ValidateSpudArchive(patched1);
    const auto round1 = ReadWorldSettingsFromBytes(patched1);
    assert(round1.Loaded && round1.HasPropBlock);
    assert(round1.WorldName == edited.WorldName);
    assert(round1.FriendlyFire == true);
    assert(round1.SurvivalDifficulty == 3);
    assert(round1.HardcoreState == 1);
    assert(round1.CustomSettings.size() == 4);
    assert(std::fabs(round1.CustomSettings.at("Difficulty.Player.HealthScale") - 2.5f) < 1e-5f);
    assert(std::fabs(round1.CustomSettings.at("Difficulty.Player.KeepInventoryOnDeath") - 1.f) < 1e-5f);
    assert(std::fabs(round1.CustomSettings.at("Difficulty.Progression.XPGainScale") - 3.f) < 1e-5f);
    assert(std::fabs(round1.CustomSettings.at("Difficulty.AI.DisableAggressiveAI") - 1.f) < 1e-5f);

    // Patch back to Creative with shorter name and 0 custom overrides (exercises negative chunk delta)
    WorldConfig creative = round1;
    creative.WorldName = "Tiny";
    creative.FriendlyFire = false;
    creative.SurvivalDifficulty = 2;
    creative.HardcoreState = 1;
    creative.CustomSettings.clear();

    const auto patched2 = PatchWorldSettingsBytes(patched1, creative);
    PS::RSSavesWorldStore::ValidateSpudArchive(patched2);
    const auto round2 = ReadWorldSettingsFromBytes(patched2);
    assert(round2.WorldName == "Tiny");
    assert(!round2.FriendlyFire);
    assert(round2.SurvivalDifficulty == 2);
    assert(round2.HardcoreState == 1);
    assert(round2.CustomSettings.empty());

    // Patch to Hardcore Active
    WorldConfig hc = round2;
    hc.SurvivalDifficulty = 0;
    hc.HardcoreState = 2;
    const auto patched3 = PatchWorldSettingsBytes(patched2, hc);
    const auto round3 = ReadWorldSettingsFromBytes(patched3);
    assert(round3.SurvivalDifficulty == 0);
    assert(round3.HardcoreState == 2);

    // Verify SaveWorldSettingsToFile safety gate + rolling backup + mirror sync
    std::error_code ec;
    fs::remove_all(tempRoot, ec);
    const auto mirrorRoot = tempRoot / L"RSSaves" / L"worlds";
    const auto steamFile = tempRoot / L"SaveGames" / L"TestWorld.sav";
    PS::RSSavesWorldStore::WriteAtomicVerified(steamFile, original);

    bool blockedWhileRunning = false;
    try {
        SaveWorldSettingsToFile(mirrorRoot, "TestWorld", steamFile, edited, [] { return false; }, true);
    } catch (const std::exception&) {
        blockedWhileRunning = true;
    }
    assert(blockedWhileRunning);

    SaveWorldSettingsToFile(mirrorRoot, "TestWorld", steamFile, edited, [] { return true; }, true);
    const auto reloaded = ReadWorldSettings(steamFile);
    assert(reloaded.WorldName == edited.WorldName);
    assert(reloaded.SurvivalDifficulty == 3);
    assert(reloaded.CustomSettings.size() == 4);

    // Verify mirror file was updated and rolling backup of original exists
    const auto mirrorFile = PS::RSSavesWorldStore::MirrorPath(mirrorRoot, "TestWorld");
    assert(fs::is_regular_file(mirrorFile));
    const auto mirrorCfg = ReadWorldSettings(mirrorFile);
    assert(mirrorCfg.WorldName == edited.WorldName);
    const auto listed = PS::RSSavesWorldStore::ListWorlds(mirrorRoot);
    assert(listed.size() == 1);
    assert(listed[0].Backups.size() >= 2); // before-edit + after-edit snapshots

    // Test CopyWorldToSlot (fresh World GUID + optional world type conversion + collision protection)
    const auto localDir = steamFile.parent_path();
    const auto copied = CopyWorldToSlot(
        mirrorRoot, localDir, steamFile,
        "TestWorld Creative Copy", "TestWorld_Copy",
        [] { return true; }, true, false,
        true, 2, 1); // convert copy to Creative
    assert(copied.NewSlot == "TestWorld_Copy");
    assert(fs::is_regular_file(localDir / L"TestWorld_Copy.sav"));
    assert(fs::is_regular_file(PS::RSSavesWorldStore::MirrorPath(mirrorRoot, "TestWorld_Copy")));
    const auto copyCfg = ReadWorldSettings(localDir / L"TestWorld_Copy.sav");
    assert(copyCfg.Loaded && copyCfg.HasPropBlock);
    assert(copyCfg.WorldName == "TestWorld Creative Copy");
    assert(copyCfg.SurvivalDifficulty == 2 && copyCfg.HardcoreState == 1);
    // Copying again to the same slot must be refused (no accidental overwrite)
    bool collisionBlocked = false;
    try {
        (void)CopyWorldToSlot(mirrorRoot, localDir, steamFile, "Dup", "TestWorld_Copy", [] { return true; });
    } catch (...) {
        collisionBlocked = true;
    }
    assert(collisionBlocked);

    fs::remove_all(tempRoot, ec);
}

void TestOfficialCatalogSanity() {
    assert(OfficialSettings.size() == 67);
    for (const auto& def : OfficialSettings) {
        assert(def.Category && *def.Category);
        assert(def.Tag && std::string_view(def.Tag).starts_with("Difficulty."));
        assert(def.Name && *def.Name);
        assert(def.MinValue <= def.MaxValue);
    }
}

void TestRealLocalSavesInMemoryOnly() {
    // Non-destructive read-only verification on real Dragonwilds saves if present on this PC.
    const char* localAppData = std::getenv("LOCALAPPDATA");
    if (!localAppData || !*localAppData) return;
    const fs::path saveDir = fs::path(localAppData) / "RSDragonwilds" / "Saved" / "SaveGames";
    if (!fs::is_directory(saveDir)) return;

    int checked = 0;
    for (const auto& name : {"Test3.sav", "CUSTOM-TEST-1.sav", "CREATIVE-TEST-1.sav"}) {
        const auto p = saveDir / name;
        if (!fs::is_regular_file(p)) continue;
        const auto raw = PS::RSSavesWorldStore::ReadBinary(p);
        PS::RSSavesWorldStore::WorldSummary beforeStats;
        PS::RSSavesWorldStore::InspectSpudStats(p, beforeStats);
        assert(beforeStats.StatsLoaded);

        const auto cfg = ReadWorldSettingsFromBytes(raw);
        assert(cfg.Loaded && cfg.HasPropBlock);

        WorldConfig mod = cfg;
        mod.WorldName = cfg.WorldName + " (Edited)";
        mod.FriendlyFire = !cfg.FriendlyFire;
        mod.SurvivalDifficulty = 3;
        mod.CustomSettings["Difficulty.Player.HealthScale"] = 2.0f;
        mod.CustomSettings["Difficulty.Progression.XPGainScale"] = 2.5f;

        const auto patched = PatchWorldSettingsBytes(raw, mod);
        PS::RSSavesWorldStore::ValidateSpudArchive(patched);

        const auto after = ReadWorldSettingsFromBytes(patched);
        assert(after.Loaded && after.HasPropBlock);
        assert(after.WorldName == mod.WorldName);
        assert(after.FriendlyFire == mod.FriendlyFire);
        assert(after.SurvivalDifficulty == 3);
        assert(std::fabs(after.CustomSettings.at("Difficulty.Player.HealthScale") - 2.0f) < 1e-5f);
        assert(std::fabs(after.CustomSettings.at("Difficulty.Progression.XPGainScale") - 2.5f) < 1e-5f);

        // Write patched bytes ONLY to a temp file and verify building counts & explored regions are untouched!
        const auto tmp = fs::temp_directory_path() / (std::string("rs-world-settings-verify-") + name);
        PS::RSSavesWorldStore::WriteAtomicVerified(tmp, patched);
        PS::RSSavesWorldStore::WorldSummary afterStats;
        PS::RSSavesWorldStore::InspectSpudStats(tmp, afterStats);
        std::error_code ec;
        fs::remove(tmp, ec);

        assert(afterStats.StatsLoaded);
        assert(afterStats.WorldName == mod.WorldName);
        assert(afterStats.SurvivalDifficulty == 3);
        assert(afterStats.BuildingCount == beforeStats.BuildingCount);
        assert(afterStats.ExploredRegions == beforeStats.ExploredRegions);
        assert(afterStats.SavedObjects == beforeStats.SavedObjects);
        assert(afterStats.WorldGuid == beforeStats.WorldGuid);

        // Also verify DuplicateWorldBytes on real saves: fresh World GUID, new WorldName, changed World Type, buildings intact!
        const auto dupBytes = DuplicateWorldBytes(raw, cfg.WorldName + " Copy", std::string("CopySlot_") + std::to_string(checked), true, 2, 1);
        PS::RSSavesWorldStore::ValidateSpudArchive(dupBytes);
        const auto dupTmp = fs::temp_directory_path() / (std::string("rs-world-dup-verify-") + name);
        PS::RSSavesWorldStore::WriteAtomicVerified(dupTmp, dupBytes);
        PS::RSSavesWorldStore::WorldSummary dupStats;
        PS::RSSavesWorldStore::InspectSpudStats(dupTmp, dupStats);
        fs::remove(dupTmp, ec);
        assert(dupStats.StatsLoaded);
        assert(dupStats.WorldName == cfg.WorldName + " Copy");
        assert(dupStats.SurvivalDifficulty == 2 && dupStats.HardcoreState == 1);
        assert(dupStats.BuildingCount == beforeStats.BuildingCount);
        assert(dupStats.ExploredRegions == beforeStats.ExploredRegions);
        assert(dupStats.SavedObjects == beforeStats.SavedObjects);
        assert(!dupStats.WorldGuid.empty() && dupStats.WorldGuid != beforeStats.WorldGuid);
        ++checked;
    }
    if (checked > 0) {
        std::cout << "Verified in-memory round-trip on " << checked << " real Dragonwilds world save(s).\n";
    }
}
} // namespace

int main(int argc, char** argv) {
    const fs::path tempRoot = (argc > 1)
        ? (fs::path(argv[1]) / L"rssaves-world-settings")
        : (fs::temp_directory_path() / L"rssaves-world-settings-test");
    TestOfficialCatalogSanity();
    TestSyntheticRoundTrip(tempRoot);
    TestRealLocalSavesInMemoryOnly();
    std::cout << "rssaves-world-settings: PASS\n";
    return 0;
}
