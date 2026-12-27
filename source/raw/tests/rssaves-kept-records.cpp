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
    Json progress = Json::object();
    std::int64_t progressRevision = 0;
    std::map<std::string, std::int64_t> skills;
    int writes = 0;
    std::string operator()(const std::string& service, const std::string& requestText) {
        if (!installed) throw std::runtime_error("Plugin service unavailable: " + service);
        const auto request = Json::parse(requestText);
        if (service == "rssaves.kept.read")
            return Json{{"Available", true}, {"Skills", skills}, {"Items", items}, {"ItemsRevision", revision},
                        {"Progress", progress}, {"ProgressRevision", progressRevision}}.dump();
        Need(service == "rssaves.kept.write", "unexpected service");
        ++writes;
        if (request.contains("Items")) {
            if (request.value("ItemsRevision", std::int64_t{0}) != revision) return Json{{"Ok", false}, {"Problem", "conflict"}}.dump();
            items = request["Items"];
            revision = items.empty() ? 0 : revision + 1;
        }
        if (request.contains("Progress")) {
            if (request.value("ProgressRevision", std::int64_t{0}) != progressRevision) return Json{{"Ok", false}, {"Problem", "conflict"}}.dump();
            progress = request["Progress"];
            progressRevision = progress.empty() ? 0 : progressRevision + 1;
        }
        if (request.contains("KeepSkills"))
            for (const auto& row : request["KeepSkills"]) {
                auto& xp = skills[row["Id"].get<std::string>()];
                xp = std::max(xp, row["Xp"].get<std::int64_t>());
            }
        if (request.contains("RetireSkills"))
            for (const auto& id : request["RetireSkills"])
                if (id.is_string()) skills.erase(id.get<std::string>());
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
    Need(rssaves.items.size() == 2, "the sword and the helm are kept; the slot reference is not a separate item");
    Need(rssaves.items[0]["Section"] == "Inventory" && rssaves.items[0]["Slot"] == "1" &&
         rssaves.items[0]["Record"] == character["GameProgress"]["Inventory"]["1"], "whole bag record kept with its slot");
    Need(rssaves.items[0].contains("LoadoutSlots") && rssaves.items[0]["LoadoutSlots"] == Json::array({"1"}), "inventory-referenced loadout slot preserved on kept item");
    Need(rssaves.items[1]["Section"] == "Loadout" && rssaves.items[1]["Record"]["ItemData"] == "helm-from-mod", "equipped item kept");
    Need(rssaves.skills.at("skill-from-mod") == 4200, "skill XP kept in RSSaves' kept-skills record");

    {
        const auto path=RestoreAttempts::Path(std::filesystem::temp_directory_path()/"retry-test","0123456789abcdef0123456789abcdef");
        Need(RestoreAttempts::Write(path,{}),"seed isolated attempt tracker");
        auto copy=plan.Save;
        auto attempt=[&](const auto& reg,bool count=true){
            return RSSavesKept::Begin(call,"c0ffee",copy,reg,false,path,count);
        };
        attempt(registry,false);
        Need(RestoreAttempts::Read(path).empty(),"startup preflight counted as a second load");
        auto incomplete=registry;incomplete.ItemsComplete=false;incomplete.SkillsComplete=false;
        attempt(incomplete);
        Need(RestoreAttempts::Read(path).empty(),"incomplete registries counted as a miss");
        for(int i=1;i<=3;++i){
            auto result=attempt(registry);
            auto counts=RestoreAttempts::Read(path);
            Need(counts.at("Item:sword-from-mod")==std::min(i,2)&&counts.at("Skill:skill-from-mod")==std::min(i,2),"two-attempt limit");
            Need(result.Remaining.size()==2&&result.Restored.empty()&&copy==plan.Save,"held data changed");
        }
        RegistryEnrollment::Await("test",RegistryEnrollment::IdentityKind::Item,"sword-from-mod");
        Need(attempt(registry).Restored.empty(),"pending is not registration after two misses");
        RegistryEnrollment::Complete("test");
        auto returned=registry;returned.Items.insert("sword-from-mod");
        Need(attempt(returned).Remaining.size()==1&&!RestoreAttempts::Read(path).contains("Item:sword-from-mod"),"registered item did not resume");
        Need(RestoreAttempts::Read(path).at("Item:helm-from-mod")==2,"unrelated hold changed");
        RestoreAttempts::Load batch{{},true};
        auto pending=[](){return false;};
        batch.Available("Item:a",false,pending);batch.Available("Item:a",false,pending);
        Need(batch.Values.at("Item:a")==1,"duplicate IDs counted twice in one load");
        batch.Values["Skill:a"]=RestoreAttempts::Hold;
        Need(!batch.Available("Skill:a",true,pending)&&batch.Available("Item:a",true,pending),"manual holds respect record kind");
    }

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
    Need(document["GameProgress"]["Loadout"].contains("1") &&
         document["GameProgress"]["Loadout"]["1"]["PlayerInventoryItemIndex"] == 1, "sword re-equipped in its Loadout slot");
    // 4b. Missing Loadout object is created when restoring worn gear, and PlanAvailable-first frees orphaned Loadout slots.
    {
        Json orphanDoc = character;
        orphanDoc["GameProgress"]["Loadout"]["0"] = {{"GUID", "g-orphan"}, {"ItemData", "other-removed-mod-helm"}};
        auto cleanedFirst = SaveCleanup::PlanAvailable(orphanDoc, back);
        Need(!cleanedFirst.Save["GameProgress"]["Loadout"].contains("0"), "orphaned helm cleared first");
        Json keptHelm = Json::array({{{"Section", "Loadout"}, {"Slot", "0"}, {"Record", {{"GUID", "g3"}, {"ItemData", "helm-from-mod"}}}}});
        auto restoredAfterClean = SaveCleanup::RestoreKeptItems(cleanedFirst.Save, keptHelm, back);
        Need(restoredAfterClean.Remaining.empty() && restoredAfterClean.Save["GameProgress"]["Loadout"]["0"]["GUID"] == "g3",
             "returning helm reclaims Loadout slot freed by PlanAvailable");
        Json noLoadout = cleanedFirst.Save;
        noLoadout["GameProgress"].erase("Loadout");
        auto restoredNoLoadout = SaveCleanup::RestoreKeptItems(noLoadout, keptHelm, back);
        Need(restoredNoLoadout.Remaining.empty() && restoredNoLoadout.Save["GameProgress"]["Loadout"]["0"]["GUID"] == "g3",
             "missing Loadout container is recreated for restored worn gear");
    }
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

    // 9. All character save systems: recipes, building unlocks, journals, spells (incl. wheel),
    //    item pickups/milestones, quests/locations/tracked, and skill XP restore + retire.
    rssaves = FakeRSSaves{};
    SaveCleanup::RegistrySnapshot fullReg;
    for (int i = 0; i < 500; ++i) fullReg.Items.insert("item" + std::to_string(i));
    for (int i = 0; i < 300; ++i) fullReg.Recipes.insert("recipe" + std::to_string(i));
    for (int i = 0; i < 12; ++i) fullReg.Skills.insert("skill" + std::to_string(i));
    for (int i = 0; i < 12; ++i) fullReg.Spells.insert("spell" + std::to_string(i));
    for (int i = 0; i < 12; ++i) fullReg.Buildings.insert("bldg" + std::to_string(i));
    for (int i = 0; i < 11; ++i) fullReg.Prayers.insert("prayer" + std::to_string(i));
    fullReg.PrayersComplete = true;
    fullReg.Journals.insert("journal0");
    fullReg.Quests.insert("quest0");
    fullReg.QuestCompletedState = 4;
    fullReg.ItemsComplete = fullReg.RecipesComplete = fullReg.SkillsComplete = fullReg.SpellsComplete = true;
    fullReg.JournalsComplete = fullReg.QuestsComplete = fullReg.BuildingsComplete = true;

    const Json moddedChar = {
        {"meta_data", {{"char_guid", "beef01"}}},
        {"GameProgress", {
            {"Skills", {{"Skills", Json::array({{{"Id", "skill0"}, {"Xp", 10}}, {{"Id", "mod-skill"}, {"Xp", 9500}}})}}},
            {"Progress", {
                {"RecipesUnlocked", {"recipe0", "mod-recipe"}},
                {"RecipesNew", {"mod-recipe"}},
                {"BuildingsUnlocked", {"bldg0", "mod-bldg"}},
                {"BuildingPiecesNew", {"mod-bldg"}},
                {"BuildingsFavourited", {"mod-bldg"}},
                {"ItemsPickedUp", {"item0", "mod-item"}},
                {"MilestoneMaterialsPickedUp", {"mod-item"}},
                {"SpellsUnlocked", {"spell0", "mod-spell"}},
                {"SpellsNew", {"mod-spell"}},
                {"PrayersUnlocked", {"prayer0", "mod-prayer"}}
            }},
            {"Prayer", {{"EquippedPrayer", "mod-prayer"}, {"ActivePrayer", "mod-prayer"}, {"ActivePrayerRemainingTime", 3.5},
                {"SelectedPrayers", {"mod-prayer", "prayer0"}}}},
            {"Spellcasting", {{"SelectedSpells", {"spell0", "mod-spell", ""}}}},
            {"Journal", {{"UnlockedEntries", {"journal0", "mod-journal"}}, {"UnreadEntries", {"mod-journal"}}}},
            {"QuestProgress", {
                {"Quests", Json::array({
                    {{"QuestId", "quest0"}, {"QuestState", 1}, {"QuestInts", Json::array()}},
                    {{"QuestId", "mod-quest"}, {"QuestState", 2}, {"QuestInts", Json::array({
                        {{"QuestVariableName", "RuneSchema.Location:mod-loc"}, {"QuestVariableValue", DragonWilds::Quests::OwnershipVersion}}
                    })}}
                })},
                {"QuestTracked", "mod-quest"},
                {"QuestLocations", Json::array({{{"QuestLocationId", "mod-loc"}, {"Discovered", true}}})}
            }}
        }}
    };

    // 9a. Mods uninstalled: cleanup strips orphans, RSSaves keeps ALL systems (including unregistered building unlocks).
    auto doc9 = moddedChar;
    auto sess9 = RSSavesKept::Begin(call, "beef01", doc9, fullReg);
    auto plan9 = SaveCleanup::PlanAvailable(doc9, fullReg);
    Need(RSSavesKept::Commit(call, sess9, plan9.Removed).empty(), "full-system kept commit failed");
    Need(rssaves.skills.at("mod-skill") == 9500, "mod-skill XP not kept");
    Need(rssaves.progress["RecipesUnlocked"] == Json::array({"mod-recipe"}), "RecipesUnlocked not kept");
    Need(rssaves.progress["RecipesNew"] == Json::array({"mod-recipe"}), "RecipesNew not kept");
    Need(rssaves.progress["BuildingsUnlocked"] == Json::array({"mod-bldg"}), "BuildingsUnlocked not proactively kept");
    Need(rssaves.progress["BuildingPiecesNew"] == Json::array({"mod-bldg"}), "BuildingPiecesNew not proactively kept");
    Need(rssaves.progress["BuildingsFavourited"] == Json::array({"mod-bldg"}), "BuildingsFavourited not proactively kept");
    Need(rssaves.progress["ItemsPickedUp"] == Json::array({"mod-item"}), "ItemsPickedUp not kept");
    Need(rssaves.progress["MilestoneMaterialsPickedUp"] == Json::array({"mod-item"}), "MilestoneMaterialsPickedUp not kept");
    Need(rssaves.progress["SpellsUnlocked"] == Json::array({"mod-spell"}), "SpellsUnlocked not kept");
    Need(plan9.Save["GameProgress"]["Progress"]["SpellsNew"] == Json::array({"mod-spell"}) && !rssaves.progress.contains("SpellsNew"), "badge history was unnecessarily removed and stashed");
    Need(rssaves.progress["SelectedSpells"].size() == 1 && rssaves.progress["SelectedSpells"][0]["Slot"] == 1
         && rssaves.progress["SelectedSpells"][0]["Id"] == "mod-spell", "SelectedSpells slot not kept");
    Need(rssaves.progress["PrayersUnlocked"] == Json::array({"mod-prayer"}), "PrayersUnlocked not kept");
    Need(rssaves.progress["SelectedPrayers"] == Json::array({"mod-prayer"}), "SelectedPrayers not kept");
    Need(rssaves.progress["EquippedPrayer"] == Json::array({"mod-prayer"}), "EquippedPrayer not kept");
    Need(!rssaves.progress.contains("ActivePrayer"), "a running prayer timer must not be kept");
    Need(rssaves.progress["JournalUnlocked"] == Json::array({"mod-journal"}), "JournalUnlocked not kept");
    Need(rssaves.progress["JournalUnread"] == Json::array({"mod-journal"}), "JournalUnread not kept");
    Need(rssaves.progress["Quests"].size() == 1 && rssaves.progress["Quests"][0]["QuestId"] == "mod-quest", "Quest record not kept");
    Need(rssaves.progress["QuestLocations"].size() == 1 && rssaves.progress["QuestLocations"][0]["QuestLocationId"] == "mod-loc", "QuestLocation not kept");

    // 9b. Simulate Dragonwilds saving after playing without the mods (Dragonwilds also drops mod-bldg from BuildingsUnlocked).
    Json afterPlayWithoutMods = plan9.Save;
    afterPlayWithoutMods["GameProgress"]["Progress"]["BuildingsUnlocked"] = Json::array({"bldg0"});
    afterPlayWithoutMods["GameProgress"]["Progress"]["BuildingPiecesNew"] = Json::array();
    afterPlayWithoutMods["GameProgress"]["Progress"]["BuildingsFavourited"] = Json::array();
    const int writesBeforeWait = rssaves.writes;
    auto waitingDoc = afterPlayWithoutMods;
    auto waitSess = RSSavesKept::Begin(call, "beef01", waitingDoc, fullReg);
    Need(!waitSess.ChangedDocument() && waitingDoc == afterPlayWithoutMods, "kept progress restored prematurely");
    Need(RSSavesKept::Commit(call, waitSess, SaveCleanup::PlanAvailable(waitingDoc, fullReg).Removed).empty()
         && rssaves.writes == writesBeforeWait, "redundant write while waiting for mods");

    // 9b2. An uncertified prayer registry restores nothing and loses nothing, even for an id it lists.
    auto noPrayers = fullReg;
    noPrayers.Prayers.insert("mod-prayer");
    noPrayers.PrayersComplete = false;
    const auto unready = SaveCleanup::RestoreKeptProgress(afterPlayWithoutMods, rssaves.progress, noPrayers);
    Need(unready.Save == afterPlayWithoutMods && unready.Remaining["PrayersUnlocked"] == Json::array({"mod-prayer"})
         && unready.Remaining["SelectedPrayers"] == Json::array({"mod-prayer"})
         && unready.Remaining["EquippedPrayer"] == Json::array({"mod-prayer"}), "uncertified prayer registry lost kept prayers");

    // 9c. Mods reinstalled: EVERY system auto-restores cleanly before Dragonwilds loads!
    auto restoredReg = fullReg;
    restoredReg.Skills.insert("mod-skill");
    restoredReg.Recipes.insert("mod-recipe");
    restoredReg.Buildings.insert("mod-bldg");
    restoredReg.Items.insert("mod-item");
    restoredReg.Spells.insert("mod-spell");
    restoredReg.Prayers.insert("mod-prayer");
    restoredReg.Journals.insert("mod-journal");
    restoredReg.Quests.insert("mod-quest");
    // The player picked another prayer meanwhile: the unlock returns once and their choice wins.
    auto chosenDoc = afterPlayWithoutMods;
    chosenDoc["GameProgress"]["Progress"]["PrayersUnlocked"].push_back("mod-prayer");
    chosenDoc["GameProgress"]["Prayer"]["EquippedPrayer"] = "prayer0";
    const auto chosen = SaveCleanup::RestoreKeptProgress(chosenDoc, rssaves.progress, restoredReg);
    Need(chosen.Save["GameProgress"]["Progress"]["PrayersUnlocked"] == Json::array({"prayer0", "mod-prayer"}), "restored prayer was duplicated");
    Need(chosen.Save["GameProgress"]["Prayer"]["EquippedPrayer"] == "prayer0" && !chosen.Remaining.contains("EquippedPrayer"), "restore replaced the player's equipped prayer");
    auto restoredDoc = afterPlayWithoutMods;
    auto restoreSess = RSSavesKept::Begin(call, "beef01", restoredDoc, restoredReg);
    Need(restoreSess.ChangedDocument(), "full-system restore did not modify document");
    Need(restoredDoc["GameProgress"]["Progress"]["RecipesUnlocked"] == Json::array({"recipe0", "mod-recipe"}), "recipe not restored");
    Need(restoredDoc["GameProgress"]["Progress"]["BuildingsUnlocked"] == Json::array({"bldg0", "mod-bldg"}), "building unlock not restored");
    Need(restoredDoc["GameProgress"]["Progress"]["BuildingPiecesNew"] == Json::array({"mod-bldg"}), "BuildingPiecesNew not restored");
    Need(restoredDoc["GameProgress"]["Progress"]["BuildingsFavourited"] == Json::array({"mod-bldg"}), "BuildingsFavourited not restored");
    Need(restoredDoc["GameProgress"]["Progress"]["ItemsPickedUp"] == Json::array({"item0", "mod-item"}), "ItemsPickedUp not restored");
    Need(restoredDoc["GameProgress"]["Progress"]["SpellsUnlocked"] == Json::array({"spell0", "mod-spell"}), "SpellsUnlocked not restored");
    Need(restoredDoc["GameProgress"]["Spellcasting"]["SelectedSpells"][1] == "mod-spell", "SelectedSpells wheel slot not restored");
    Need(restoredDoc["GameProgress"]["Progress"]["PrayersUnlocked"] == Json::array({"prayer0", "mod-prayer"}), "PrayersUnlocked not restored");
    Need(restoredDoc["GameProgress"]["Prayer"]["SelectedPrayers"] == Json::array({"prayer0", "mod-prayer"}), "SelectedPrayers not restored");
    Need(restoredDoc["GameProgress"]["Prayer"]["EquippedPrayer"] == "mod-prayer" && restoredDoc["GameProgress"]["Prayer"]["ActivePrayer"] == "",
        "EquippedPrayer not restored, or an old prayer was reactivated");
    Need(restoredDoc["GameProgress"]["Journal"]["UnlockedEntries"] == Json::array({"journal0", "mod-journal"}), "JournalUnlocked not restored");
    Need(restoredDoc["GameProgress"]["QuestProgress"]["Quests"].size() == 2, "Quest not restored");
    Need(restoredDoc["GameProgress"]["QuestProgress"]["QuestLocations"].size() == 1, "QuestLocation not restored");
    bool skillRestored = false;
    for (const auto& s : restoredDoc["GameProgress"]["Skills"]["Skills"])
        if (s["Id"] == "mod-skill" && s["Xp"] == 9500) skillRestored = true;
    Need(skillRestored, "mod-skill XP not restored");
    Need(RSSavesKept::Commit(call, restoreSess, SaveCleanup::PlanAvailable(restoredDoc, restoredReg).Removed).empty(), "retire progress failed");
    Need(rssaves.progress.empty(), "restored progress records did not retire");

    // 9d. Next load after character saved with restored skill retires kept skill cleanly.
    auto retireSess = RSSavesKept::Begin(call, "beef01", restoredDoc, restoredReg);
    Need(!retireSess.ChangedDocument() && retireSess.RetiredSkills == Json::array({"mod-skill"}), "skill did not mark retired");
    Need(RSSavesKept::Commit(call, retireSess, {}).empty() && rssaves.skills.empty(), "retired skill not removed from store");

    // 10. GE-style Recovery Vault mode (holdItemsInVault = true): kept items wait in Vault even when
    //     their mod is installed and bag has room, while kept progress still auto-restores.
    rssaves = FakeRSSaves{};
    rssaves.items = Json::array({{{"Section", "Inventory"}, {"Slot", "1"}, {"Record", {{"GUID", "g-vault"}, {"ItemData", "mod-item"}}}}});
    rssaves.revision = 1;
    rssaves.progress = Json{{"RecipesUnlocked", Json::array({"mod-recipe"})}};
    rssaves.progressRevision = 1;
    auto vaultDoc = afterPlayWithoutMods;
    vaultDoc["GameProgress"]["Inventory"] = {{"MaxSlotIndex", 5}};
    auto vaultSess = RSSavesKept::Begin(call, "beef01", vaultDoc, restoredReg, /*holdItemsInVault=*/true);
    Need(!vaultDoc["GameProgress"]["Inventory"].contains("1") && vaultSess.Remaining.size() == 1,
        "GE-style Vault mode auto-restored item instead of holding it in Vault");
    Need(vaultDoc["GameProgress"]["Progress"]["RecipesUnlocked"] == Json::array({"recipe0", "mod-recipe"}),
        "GE-style Vault mode should still auto-restore kept recipes");

    // 10b. Manual-only mode (holdItemsInVault = true, autoRestoreProgressAndSkills = false):
    //      NOTHING is auto-restored on load (items, progress, AND skills all stay archived for manual Save Management).
    rssaves = FakeRSSaves{};
    rssaves.items = Json::array({{{"Section", "Inventory"}, {"Slot", "1"}, {"Record", {{"GUID", "g-man"}, {"ItemData", "mod-item"}}}}});
    rssaves.revision = 1;
    rssaves.progress = Json{{"RecipesUnlocked", Json::array({"mod-recipe"})}, {"PrayersUnlocked", Json::array({"mod-prayer"})}};
    rssaves.progressRevision = 1;
    rssaves.skills["mod-skill"] = 9500;
    auto manualDoc = afterPlayWithoutMods;
    manualDoc["GameProgress"]["Inventory"] = {{"MaxSlotIndex", 5}};
    const auto manualBefore = manualDoc;
    auto manualSess = RSSavesKept::Begin(call, "beef01", manualDoc, restoredReg, /*holdItemsInVault=*/true, {}, true, /*autoRestoreProgressAndSkills=*/false);
    Need(!manualSess.ChangedDocument() && manualDoc == manualBefore, "manual-only mode must not auto-restore anything");
    Need(manualSess.Remaining.size() == 1 && manualSess.RemainingProgress["RecipesUnlocked"] == Json::array({"mod-recipe"})
         && manualSess.RemainingProgress["PrayersUnlocked"] == Json::array({"mod-prayer"}), "manual-only mode must preserve all kept records");
    {RSSavesKept::Session session;session.Available=true;session.Character="marker-only";
        const auto update=RSSavesKept::Update(session, {{{"Kind","SpellsNew"},{"Id","native-ability-marker"}}});
        Need(update&&update->at("Progress").at("SpellsNew")==Json::array({"native-ability-marker"}),"new-spell marker was not kept by RSSaves");
        std::unordered_set<std::string> utility;
        for(int i=0;i<12;++i)utility.insert("utility"+std::to_string(i));
        SaveCleanup::RegistrySnapshot registry;registry.SetSpellRegistries(utility,{"native-ability-marker"},true,true);
        const Json source={{"GameProgress",{{"Progress",{{"SpellsNew",Json::array()},{"SpellsUnlocked",Json::array()}}},{"Spellcasting",{{"SelectedSpells",Json::array({"",""})}}}}}};
        const auto restored=SaveCleanup::RestoreKeptProgress(source,update->at("Progress"),registry);
        Need(restored.Save["GameProgress"]["Progress"]["SpellsNew"]==Json::array({"native-ability-marker"})&&restored.Remaining.empty(),"registered ability badge did not restore from kept progress");
        Need(restored.Save["GameProgress"]["Progress"]["SpellsUnlocked"].empty()&&restored.Save["GameProgress"]["Spellcasting"]==source["GameProgress"]["Spellcasting"],"restoring a badge unlocked a spell or changed radial slots");
        Need(SaveCleanup::RestoreKeptProgress(restored.Save,restored.Remaining,registry).Save==restored.Save,"kept badge restore was not idempotent");}
    {FakeRSSaves old;const std::string badge="xBicTfzWYkeOCtOLKtSRFQ";
        old.progress={{"SpellsNew",Json::array({badge,badge,"malformed-badge"})}};
        const RSSavesKept::Call oldCall=[&](const std::string& service,const std::string& request){return old(service,request);};
        SaveCleanup::RegistrySnapshot incomplete;
        Json doc={{"GameProgress",{{"Progress",{{"SpellsNew",Json::array()},{"SpellsUnlocked",Json::array()}}},{"Spellcasting",{{"SelectedSpells",Json::array({"",""})}}}}}};
        for(const auto& progress:Json::array({"future-layout",{{"SpellsNew",42},{"Keep","unchanged"}}})){
            auto unfamiliar=doc;unfamiliar["GameProgress"]["Progress"]=progress;
            const auto deferred=SaveCleanup::RestoreKeptProgress(unfamiliar,old.progress,incomplete);
            Need(deferred.Save==unfamiliar&&deferred.Remaining["SpellsNew"]==old.progress["SpellsNew"],"badge recovery overwrote an unfamiliar save layout");
        }
        const auto before=doc;const auto session=RSSavesKept::Begin(oldCall,"badge-history",doc,incomplete);
        Need(session.ChangedDocument()&&doc["GameProgress"]["Progress"]["SpellsNew"]==Json::array({badge}),"unindexed historical badge failed recovery or duplicated");
        Need(doc["GameProgress"]["Progress"]["SpellsUnlocked"].empty()&&doc["GameProgress"]["Spellcasting"]==before["GameProgress"]["Spellcasting"],"badge recovery granted a spell or changed wheel slots");
        Need(session.RemainingProgress["SpellsNew"]==Json::array({"malformed-badge"}),"unrecognized malformed badge was restored or discarded");
        Need(RSSavesKept::Commit(oldCall,session,{}).empty(),"badge recovery commit failed");
        const auto once=doc;const auto repeated=RSSavesKept::Begin(oldCall,"badge-history",doc,incomplete);
        Need(!repeated.ChangedDocument()&&doc==once,"badge recovery repeated on next load");}
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "rssaves-kept-records: %s\n", error.what());
    return 1;
}
