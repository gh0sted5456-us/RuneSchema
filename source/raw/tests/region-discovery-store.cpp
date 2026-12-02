#include "Core/RegionDiscoveryStore.h"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>

using namespace PS::RegionDiscoveryStore;

int main() {
    const auto tempDir = std::filesystem::temp_directory_path() / "rs-region-discovery-test";
    std::filesystem::remove_all(tempDir);
    std::filesystem::create_directories(tempDir);
    const auto fallback = tempDir / "discovered.json";

    const std::string guid = "b3ed6b3e4ed2cfe4f3807a8cf1630849";
    assert(NormalizeGuid(guid) == "B3ED6B3E4ED2CFE4F3807A8CF1630849");
    assert(NormalizeGuid("00000000000000000000000000000000").empty());
    assert(NormalizeGuid("bad").empty());

    struct FakeStore {
        std::map<std::string, SectionRecord> records;
        std::optional<SectionRecord> Read(const std::string& g) const {
            const auto it = records.find(g);
            if (it == records.end()) return std::nullopt;
            return it->second;
        }
        bool Write(const std::string& g, int64_t expectedRev, const std::string& payload) {
            auto& slot = records[g];
            if (slot.Revision != expectedRev) return false;
            slot.Revision += 1;
            slot.Payload = payload;
            return true;
        }
    } fake;

    const SectionReader reader = [&](const std::string& g) { return fake.Read(g); };
    const SectionWriter writer = [&](const std::string& g, int64_t rev, const std::string& p) { return fake.Write(g, rev, p); };

    // 1. Fresh character has no discovered regions.
    assert(Load(guid, reader, fallback).empty());

    // 2. First discovery persists to both RSSaves and local fallback, case-insensitively.
    assert(Save(guid, {"MyMod/FrostIsland"}, reader, writer, fallback));
    const auto afterFirst = Load(guid, reader, fallback);
    assert(afterFirst.size() == 1 && afterFirst.contains("mymod/frostisland"));
    assert(fake.records.at("B3ED6B3E4ED2CFE4F3807A8CF1630849").Revision == 1);

    // 3. Second region merges without losing the first.
    assert(Save(guid, {"MyMod/VolcanoPeak"}, reader, writer, fallback));
    const auto afterSecond = Load(guid, reader, fallback);
    assert(afterSecond.size() == 2);
    assert(afterSecond.contains("mymod/frostisland"));
    assert(afterSecond.contains("mymod/volcanopeak"));
    assert(fake.records.at("B3ED6B3E4ED2CFE4F3807A8CF1630849").Revision == 2);

    // 4. Duplicate save is idempotent (no unnecessary RSSaves write).
    assert(Save(guid, {"MYMOD/FROSTISLAND"}, reader, writer, fallback));
    assert(fake.records.at("B3ED6B3E4ED2CFE4F3807A8CF1630849").Revision == 2);

    // 5. Fallback works even when RSSaves is unavailable.
    const auto fallbackOnly = Load(guid, nullptr, fallback);
    assert(fallbackOnly == afterSecond);

    // 6. RSSaves works even when local fallback is deleted (portable save).
    std::filesystem::remove(fallback);
    const auto portableOnly = Load(guid, reader, fallback);
    assert(portableOnly == afterSecond);

    // 7. Distinct characters remain isolated.
    const std::string otherGuid = "11112222333344445555666677778888";
    assert(Load(otherGuid, reader, fallback).empty());
    assert(Save(otherGuid, {"MyMod/OtherIsland"}, reader, writer, fallback));
    assert(Load(otherGuid, reader, fallback).size() == 1);
    assert(!Load(otherGuid, reader, fallback).contains("mymod/frostisland"));

    std::filesystem::remove_all(tempDir);
    std::cout << "PASS: Region discovery persistence verified.\n";
    return 0;
}
