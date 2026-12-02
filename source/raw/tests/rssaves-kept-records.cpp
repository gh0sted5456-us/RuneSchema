// RuneSchema's pre-load cleanup keeps what it removes through RSSaves, and kept items come back
// once their mod is installed again (Core/RSSavesKeptRecords.h, SaveCleanup::RestoreKeptItems).
#include "Core/RSSavesKeptRecords.h"
#include <stdexcept>

using namespace PS;
using Json = nlohmann::json;

namespace {
void Need(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }

// A stand-in for the RSSaves plugin's two services, holding one character's records.
struct FakeRSSaves {
    bool installed = true;
    Json items = Json::array();
    std::int64_t revision = 0;
    std::map<std::string, std::int64_t> skills;
    int writes = 0;
    std::string operator()(const std::string& service, const std::string& requestText) {
        if (!installed) throw std::runtime_error("Plugin service unavailable: " + service);
        const auto request = Json::parse(requestText);
        if (service == "rssaves.kept.read")
            return Json{{"Available", true}, {"Skills", skills}, {"Items", items}, {"ItemsRevision", revision}}.dump();
        Need(service == "rssaves.kept.write", "unexpected service");
        ++writes;
        if (request.contains("Items")) {
            if (request.value("ItemsRevision", std::int64_t{0}) != revision) return Json{{"Ok", false}, {"Problem", "conflict"}}.dump();
            items = request["Items"];
            revision = items.empty() ? 0 : revision + 1;
        }
        if (request.contains("KeepSkills"))
            for (const auto& row : request["KeepSkills"]) {
                auto& xp = skills[row["Id"].get<std::string>()];
                xp = std::max(xp, row["Xp"].get<std::int64_t>());
            }
        return Json{{"Ok", true}}.dump();
    }
};
}

int main() try {
    SaveCleanup::RegistrySnapshot registry;
    for (int i = 0; i < 500; ++i) registry.Items.insert("item" + std::to_string(i));
    registry.ItemsComplete = true;
    for (int i = 0; i < 12; ++i) registry.Skills.insert("skill" + std::to_string(i));
    registry.SkillsComplete = true;

    const Json character = {{"meta_data", {{"char_guid", "c0ffee"}}}, {"GameProgress", {
        {"Inventory", {{"0", {{"GUID", "g0"}, {"ItemData", "item0"}}}, {"1", {{"GUID", "g1"}, {"ItemData", "sword-from-mod"}, {"Durability", 900}}},
                       {"2", {{"GUID", "g2"}, {"ItemData", "item1"}, {"Count", 3}}}, {"MaxSlotIndex", 2}}},
        {"PersonalInventory", {{"MaxSlotIndex", -1}}},
        {"Loadout", {{"0", {{"GUID", "g3"}, {"ItemData", "helm-from-mod"}}}, {"1", {{"PlayerInventoryItemIndex", 1}}}, {"MaxSlotIndex", 1}}},
        {"Skills", {{"Skills", Json::array({{{"Id", "skill0"}, {"Xp", 10}}, {{"Id", "skill-from-mod"}, {"Xp", 4200}}})}}}}}};

    FakeRSSaves rssaves;
    const RSSavesKept::Call call = [&](const std::string& s, const std::string& r) { return rssaves(s, r); };

    // 1. The mod is gone: its items and skill leave the load and are kept, whole.
    auto document = character;
    auto session = RSSavesKept::Begin(call, "c0ffee", document, registry);
    Need(session.Available && session.Restored.empty() && document == character, "nothing to restore at first");
    auto plan = SaveCleanup::PlanAvailable(document, registry);
    Need(!plan.Save["GameProgress"]["Inventory"].contains("1") && !plan.Save["GameProgress"]["Loadout"].contains("0") &&
         !plan.Save["GameProgress"]["Loadout"].contains("1"), "unregistered items and the reference to them are removed");
    Need(RSSavesKept::Commit(call, session, plan.Removed).empty(), "kept records stored");
    Need(rssaves.items.size() == 2, "the sword and the helm are kept; the slot reference is not");
    Need(rssaves.items[0]["Section"] == "Inventory" && rssaves.items[0]["Slot"] == "1" &&
         rssaves.items[0]["Record"] == character["GameProgress"]["Inventory"]["1"], "whole bag record kept with its slot");
    Need(rssaves.items[1]["Section"] == "Loadout" && rssaves.items[1]["Record"]["ItemData"] == "helm-from-mod", "equipped item kept");
    Need(rssaves.skills.at("skill-from-mod") == 4200, "skill XP kept in RSSaves' kept-skills record");

    // 2. The same removal again (RSSaves' own complete copy at load) does not keep a second copy.
    session = RSSavesKept::Begin(call, "c0ffee", document = character, registry);
    plan = SaveCleanup::PlanAvailable(document, registry);
    Need(RSSavesKept::Commit(call, session, plan.Removed).empty() && rssaves.items.size() == 2, "kept once per item GUID");

    // 3. Still not installed: the kept records wait, and an unchanged load writes nothing.
    const auto before = rssaves.writes;
    document = plan.Save;
    session = RSSavesKept::Begin(call, "c0ffee", document, registry);
    Need(session.Remaining.size() == 2 && session.Restored.empty() && document == plan.Save, "kept items wait for their mod");
    Need(RSSavesKept::Commit(call, session, SaveCleanup::PlanAvailable(document, registry).Removed).empty() &&
         rssaves.writes == before, "nothing written when nothing changed");

    // 4. The mod is back: the sword returns to its free slot, the helm to its equipment slot.
    auto back = registry;
    back.Items.insert("sword-from-mod");
    back.Items.insert("helm-from-mod");
    session = RSSavesKept::Begin(call, "c0ffee", document, back);
    Need(session.ChangedDocument() && session.Remaining.empty(), "both kept items come back");
    Need(document["GameProgress"]["Inventory"]["1"] == character["GameProgress"]["Inventory"]["1"], "sword back in slot 1");
    Need(document["GameProgress"]["Loadout"]["0"]["GUID"] == "g3", "helm back in its equipment slot");
    plan = SaveCleanup::PlanAvailable(document, back);
    Need(plan.Removed.empty(), "restored items survive cleanup");
    Need(RSSavesKept::Commit(call, session, plan.Removed).empty() && rssaves.items.empty(), "kept records retire once restored");

    // 5. A taken slot: the item goes to a free bag slot at or below MaxSlotIndex, else it waits.
    rssaves.items = Json::array({{{"Section", "Inventory"}, {"Slot", "0"}, {"Record", {{"GUID", "g9"}, {"ItemData", "sword-from-mod"}}}},
                                 {{"Section", "Loadout"}, {"Slot", "0"}, {"Record", {{"GUID", "g8"}, {"ItemData", "helm-from-mod"}}}}});
    rssaves.revision = 7;
    auto full = character;
    full["GameProgress"]["Inventory"].erase("1");   // a gap at slot 1
    session = RSSavesKept::Begin(call, "c0ffee", full, back);
    Need(full["GameProgress"]["Inventory"]["1"]["GUID"] == "g9", "taken bag slot: first free slot");
    Need(session.Remaining.size() == 1 && session.Remaining[0]["Record"]["GUID"] == "g8", "no room for the helm: it waits");
    Need(RSSavesKept::Commit(call, session, {}).empty() && rssaves.items.size() == 1, "the waiting record stays kept");

    // 5b. Full bag, open PersonalInventory slot: kept Loadout item falls back to PersonalInventory.
    auto withPersonal = full;
    withPersonal["GameProgress"]["PersonalInventory"] = {{"MaxSlotIndex", 1}};
    session = RSSavesKept::Begin(call, "c0ffee", withPersonal, back);
    Need(session.ChangedDocument() && session.Remaining.empty(), "helm falls back to PersonalInventory");
    Need(withPersonal["GameProgress"]["PersonalInventory"]["0"]["GUID"] == "g8", "helm placed in free personal storage slot");
    // Reset rssaves state for test 6.
    rssaves.items = Json::array({{{"Section", "Loadout"}, {"Slot", "0"}, {"Record", {{"GUID", "g8"}, {"ItemData", "helm-from-mod"}}}}});
    rssaves.revision = 8;

    // 6. A GUID the save already has retires the record without touching the save.
    auto again = full;
    session = RSSavesKept::Begin(call, "c0ffee", again, back);
    Need(!session.ChangedDocument() || again["GameProgress"]["Loadout"]["0"]["GUID"] != "g8", "no duplicate");
    rssaves.items = Json::array({{{"Section", "Inventory"}, {"Slot", "5"}, {"Record", {{"GUID", "g0"}, {"ItemData", "item0"}}}}});
    session = RSSavesKept::Begin(call, "c0ffee", again, back);
    Need(!session.ChangedDocument() && session.Restored.size() == 1 && session.Restored[0].contains("Retired"), "duplicate GUID retired");
    Need(RSSavesKept::Commit(call, session, {}).empty() && rssaves.items.empty(), "retired record removed");

    // 7. No certified item registry: nothing is restored and nothing is dropped from the kept list.
    rssaves.items = Json::array({{{"Section", "Inventory"}, {"Slot", "1"}, {"Record", {{"GUID", "g7"}, {"ItemData", "sword-from-mod"}}}}});
    auto uncertified = back;
    uncertified.ItemsComplete = false;
    auto unchanged = plan.Save;
    session = RSSavesKept::Begin(call, "c0ffee", unchanged, uncertified);
    Need(!session.ChangedDocument() && session.Remaining.size() == 1, "uncertified registry keeps records");

    // 8. Without RSSaves, cleanup works as before and keeps nothing.
    rssaves.installed = false;
    document = character;
    session = RSSavesKept::Begin(call, "c0ffee", document, registry);
    Need(!session.Available && document == character, "no RSSaves: no restore");
    Need(RSSavesKept::Commit(call, session, SaveCleanup::PlanAvailable(document, registry).Removed).empty(), "no RSSaves: no write");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "rssaves-kept-records: %s\n", error.what());
    return 1;
}
