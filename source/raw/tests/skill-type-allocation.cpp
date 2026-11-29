#include "Core/SkillTypeAllocation.h"
#include "Core/SkillDefinitions.h"
#include <stdexcept>
static void Check(bool ok, const char* what) { if (!ok) throw std::runtime_error(std::string("SkillType allocation regression: ") + what); }
template<class F> static void Reject(F fn, const char* what) { bool rejected = false; try { fn(); } catch (const std::exception&) { rejected = true; } Check(rejected, what); }

int main() {
    namespace A = PS::SkillTypeAllocation;
    // The game's twelve registered skills (Fishing and Agility included) and Invalid.
    const std::map<int, std::string> game{{0, "Invalid"}, {1, "Agility"}, {2, "Artisan"}, {3, "Attack"}, {4, "Construction"}, {5, "Cooking"},
        {8, "Magic"}, {9, "Mining"}, {10, "Ranged"}, {11, "Runecrafting"}, {13, "Woodcutting"}, {14, "Farming"}, {16, "Fishing"}};
    const auto find = [](const std::vector<A::Result>& results, const std::string& path) {
        for (const auto& result : results) if (result.Path == path) return result;
        throw std::runtime_error("missing result " + path);
    };

    // RetiredSkills keeps its native 6/7/12, Necromancy keeps 15, a copied skill that reuses 15 gets 17.
    const std::string defence = "/Game/Mods/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence";
    const std::string necro = "/Game/Mods/Necromancy/Skills/SKILL_Necromancy.SKILL_Necromancy";
    const std::string piloting = "/Game/Mods/Piloting/Skills/SKILL_Piloting.SKILL_Piloting";
    std::vector<A::Request> requests{
        {piloting, "Piloting", "pil", 15, std::nullopt},
        {defence, "RetiredSkills", "def", 6, std::nullopt},
        {"/Game/Mods/RetiredSkills/Skills/SKILL_Herblore.SKILL_Herblore", "RetiredSkills", "her", 7, std::nullopt},
        {"/Game/Mods/RetiredSkills/Skills/SKILL_Thieving.SKILL_Thieving", "RetiredSkills", "thi", 12, std::nullopt},
        {necro, "Necromancy", "nec", 15, std::nullopt}};
    auto results = A::Allocate(game, requests);
    Check(find(results, defence).Value == 6 && find(results, defence).How == A::Decision::Kept && !find(results, defence).Changed(), "native value kept");
    Check(find(results, necro).Value == 15 && find(results, necro).How == A::Decision::Kept, "first owner keeps a free cooked value");
    Check(find(results, piloting).Value == 17 && find(results, piloting).How == A::Decision::Assigned && find(results, piloting).Changed(), "clash gets 17");

    // A copy that keeps the game skill's own PersistenceID wins its value over another mod's copy of the same skill,
    // even when that mod sorts first (AstralSlayer's Slayer, cooked from Defence, against RetiredSkills' Defence).
    {
        const std::string slayer = "/Game/Mods/AstralSlayer/SKILL_Slayer.SKILL_Slayer";
        auto clash = requests;
        clash.push_back({slayer, "AstralSlayer", "slayer", 6, std::nullopt, false});
        for (auto& request : clash) if (request.Path == defence) request.Native = true;
        const auto won = A::Allocate(game, clash);
        Check(find(won, defence).Value == 6 && find(won, defence).How == A::Decision::Kept, "the native identity keeps its value");
        Check(find(won, slayer).Value == 17 && find(won, slayer).How == A::Decision::Assigned, "the other copy moves past ESkill_MAX");
        Check(find(won, piloting).Value == 18, "later skills follow");
        // Without the native mark, mod order decides (AstralSlayer first).
        for (auto& request : clash) request.Native = false;
        Check(find(A::Allocate(game, clash), slayer).Value == 6, "plain copies keep mod order");
    }

    // Stable for the same mod set, whatever order the files arrive in.
    auto reversed = requests; std::ranges::reverse(reversed);
    const auto again = A::Allocate(game, reversed);
    for (const auto& result : results) Check(find(again, result.Path).Value == result.Value, "order independent");

    // A cooked value equal to a registered game skill (Mining copy) and Invalid both move past ESkill_MAX.
    results = A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 9, std::nullopt}, {"/Game/Mods/B/S.S", "B", "b", 0, std::nullopt}});
    Check(find(results, "/Game/Mods/A/S.S").Value == 17 && find(results, "/Game/Mods/B/S.S").Value == 18, "game value and Invalid reassigned");

    // Pins: used when free (also ahead of a cooked keep), refused when taken by the game or another pin.
    results = A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 40, std::nullopt}, {"/Game/Mods/B/S.S", "B", "b", 1, 40}});
    Check(find(results, "/Game/Mods/B/S.S").Value == 40 && find(results, "/Game/Mods/B/S.S").How == A::Decision::Pinned, "pin wins");
    Check(find(results, "/Game/Mods/A/S.S").Value == 17, "cooked loses to pin");
    results = A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 1, 9}, {"/Game/Mods/B/S.S", "B", "b", 1, 30}, {"/Game/Mods/C/S.S", "C", "c", 1, 30}});
    Check(find(results, "/Game/Mods/A/S.S").How == A::Decision::Refused && !find(results, "/Game/Mods/A/S.S").Problem.empty(), "pin on game value refused");
    Check(find(results, "/Game/Mods/B/S.S").Value == 30 && find(results, "/Game/Mods/C/S.S").How == A::Decision::Refused, "second pin refused");
    Check(A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 1, 0}})[0].How == A::Decision::Refused, "pin 0 refused");

    // Capacity: 239 new skills fit (17..255), the 240th is refused.
    std::vector<A::Request> many;
    for (int i = 0; i < 240; ++i) many.push_back({"/Game/Mods/M/S" + std::to_string(i) + ".S" + std::to_string(i), "M", std::to_string(1000 + i), 3, std::nullopt});
    results = A::Allocate(game, many);
    std::set<int> values; int refused = 0;
    for (const auto& result : results) { if (result.How == A::Decision::Refused) ++refused; else Check(values.insert(result.Value).second && result.Value >= 17 && result.Value <= 255, "unique in range"); }
    Check(values.size() == 239 && refused == 1, "capacity 239");
    Reject([&] { A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 1, std::nullopt}, {"/game/mods/a/s.s", "A", "b", 1, std::nullopt}}); }, "duplicate path");

    // Enumerator names.
    Check(A::EnumeratorName("SKILL_Piloting", 17, {}) == "ESkill::Piloting", "plain name");
    Check(A::EnumeratorName("SKILL_Defence", 20, {"eskill::defence"}) == "ESkill::Defence_20", "clash suffix");
    Check(A::EnumeratorName("SKILL_Max", 21, {}) == "ESkill::Max", "Max allowed");
    Check(A::EnumeratorName("SKILL_ESkill_MAX", 22, {}) == "ESkill::ESkill_MAX_22", "MAX name avoided");
    Check(A::EnumeratorName("SKILL_9Lives!", 23, {}) == "ESkill::Skill_9Lives_", "sanitised");

    // The skills file: "SkillType" pins 1..255.
    namespace S = PS::SkillDefinitions;
    const auto doc = [](nlohmann::json body) { return nlohmann::json{{"Skills", {{"/Game/Mods/Piloting/Skills/SKILL_Piloting.SKILL_Piloting", body}}}}; };
    Check(S::Parse(doc({{"SkillType", 40}}), "Piloting", "t")[0].SkillType == 40, "pin parsed");
    Check(!S::Parse(doc(nlohmann::json::object()), "Piloting", "t")[0].SkillType, "no pin");
    for (const auto& bad : {nlohmann::json(0), nlohmann::json(256), nlohmann::json("17"), nlohmann::json(1.5)})
        Reject([&] { S::Parse(doc({{"SkillType", bad}}), "Piloting", "t"); }, "bad pin");

    // ---- NewSkills: skills from JSON alone ----
    const auto mining = "/Game/Gameplay/Character/Player/Skills/SKILL_Mining.SKILL_Mining";
    const nlohmann::json spirit = {{"NewSkills", {{"Spiritcraft", {
        {"Name", "Spiritcraft"}, {"Description", "Bind spirits."}, {"MaxLevel", 50},
        {"Icons", {{"Icon", "/Game/Art/UI/Skills/Icons/T_Notification_Skill_Magic.T_Notification_Skill_Magic"}}},
        {"XPFromSkills", {{{"Skill", mining}, {"Share", 0.5}}}}}}}}};
    const auto made = S::ParseNewSkills(spirit, "SpiritMod", "t");
    Check(made.size() == 1, "one new skill");
    const auto& sc = made[0];
    Check(sc.Declared.Path == "/Game/RuneSchema/SpiritMod/Skills/SKILL_Spiritcraft.SKILL_Spiritcraft", "runtime path");
    Check(sc.Declared.Owner == "SpiritMod" && sc.Declared.MaxLevel == 50 && sc.Name == "Spiritcraft" && sc.Description == "Bind spirits.", "fields");
    Check(sc.Template == S::DefaultNewSkillTemplate, "Magic template by default");
    Check(sc.HowToLevel.empty(), "HowToLevel optional");
    { auto withLine = spirit; withLine["NewSkills"]["Spiritcraft"]["HowToLevel"] = "Mine to level this skill.";
      Check(S::ParseNewSkills(withLine, "SpiritMod", "t")[0].HowToLevel == "Mine to level this skill.", "HowToLevel parsed"); }
    Check(sc.Icons.size() == 1 && sc.Icons.at("Icon").ends_with("T_Notification_Skill_Magic"), "icon mapped to the Icon field");
    Check(sc.XPFromSkills.size() == 1 && sc.XPFromSkills[0].Skill == mining && sc.XPFromSkills[0].Share == 0.5, "XP share");
    // Derived identity: stable, mod-scoped, and different per skill.
    Check(sc.Declared.PersistenceID == S::NewSkillPersistenceId("SpiritMod", "Spiritcraft") && !sc.Declared.PersistenceID->empty(), "derived PersistenceID");
    Check(S::ParseNewSkills(spirit, "SpiritMod", "t")[0].Declared.PersistenceID == sc.Declared.PersistenceID, "PersistenceID is stable");
    Check(S::NewSkillPersistenceId("OtherMod", "Spiritcraft") != *sc.Declared.PersistenceID, "PersistenceID is per mod");
    Check(sc.Declared.InternalName == "skill_spiritmod_spiritcraft", "derived InternalName");
    Check(S::IsNewSkillPath(sc.Declared.Path) && !S::IsNewSkillPath(mining), "JSON skill paths are recognised");
    // A document with only NewSkills is not a cooked Skills document, and the pair enrolls through Registry.
    Check(S::Parse(spirit, "SpiritMod", "t").empty(), "NewSkills alone declares no cooked skill");
    S::Registry::Get().Clear();
    S::Registry::Get().Add({sc.Declared});
    Reject([&] { S::Registry::Get().Add({S::ParseNewSkills(spirit, "SpiritMod", "u")[0].Declared}); }, "the same JSON skill twice");
    S::Registry::Get().Clear();
    // Explicit identity and pin pass through.
    auto pinned = spirit; pinned["NewSkills"]["Spiritcraft"]["PersistenceID"] = "SPIRIT1"; pinned["NewSkills"]["Spiritcraft"]["SkillType"] = 40;
    Check(*S::ParseNewSkills(pinned, "SpiritMod", "t")[0].Declared.PersistenceID == "SPIRIT1" && S::ParseNewSkills(pinned, "SpiritMod", "t")[0].Declared.SkillType == 40, "explicit identity and pin");
    // Order is by owner and name, whatever order files load in.
    S::NewSkillRegistry::Get().Clear();
    S::NewSkillRegistry::Get().Add(S::ParseNewSkills({{"NewSkills", {{"Zeta", {{"Name", "Z"}}}, {"Alpha", {{"Name", "A"}}}}}}, "BMod", "t"));
    S::NewSkillRegistry::Get().Add(S::ParseNewSkills({{"NewSkills", {{"Mid", {{"Name", "M"}}}}}}, "AMod", "t"));
    const auto ordered = S::NewSkillRegistry::Get().Snapshot();
    Check(ordered.size() == 3 && ordered[0].Id == "Mid" && ordered[1].Id == "Alpha" && ordered[2].Id == "Zeta", "stable build order");
    S::NewSkillRegistry::Get().Clear();
    // Perks of a JSON skill.
    {
        const auto ge = "/Game/Gameplay/GameplayEffects/Skills/Ranged/GE_HuntersSense.GE_HuntersSense_C";
        auto withPerks = spirit;
        withPerks["NewSkills"]["Spiritcraft"]["Perks"] = nlohmann::json::array({
            {{"Id", "SpiritSight"}, {"Level", 1}, {"Name", "Spirit Sight"}, {"Description", "See spirits."}, {"Effects", {ge}}},
            {{"Id", "Echo"}, {"Level", 5}, {"Name", "Echo"}, {"PersistenceID", "ECHO1"},
             {"Triggers", {{{"Id", "echo"}, {"Function", "/Script/Dominion.SkillComponent:BP_OnSkillXPChanged"}, {"Action", {{"Type", "ApplyEffect"}, {"Effect", ge}}}}}}}});
        const auto parsed = S::ParseNewSkills(withPerks, "SpiritMod", "t")[0];
        Check(parsed.Perks.size() == 2, "two perks");
        const auto& sight = parsed.Perks[0];
        Check(sight.Path == "/Game/RuneSchema/SpiritMod/Skills/PERK_Spiritcraft_SpiritSight.PERK_Spiritcraft_SpiritSight", "perk path");
        Check(sight.Level == 1 && sight.Name == "Spirit Sight" && sight.Effects.size() == 1 && sight.Effects[0] == ge, "perk fields");
        Check(sight.Icon == S::DefaultPerkIcon && sight.Spell.empty() && sight.Recipes.empty() && sight.Triggers.Triggers.empty(), "perk defaults");
        Check(!sight.PersistenceID.empty() && sight.PersistenceID != *parsed.Declared.PersistenceID, "perk identity derived and distinct");
        Check(sight.InternalName == "perk_spiritmod_spiritcraft_spiritsight", "perk internal name");
        Check(parsed.Perks[1].PersistenceID == "ECHO1" && parsed.Perks[1].Triggers.Triggers.size() == 1 && parsed.Perks[1].Triggers.Path == parsed.Perks[1].Path, "perk triggers keep the perk path");
        const auto badPerk = [&](nlohmann::json perk, const char* what) {
            auto doc = spirit; doc["NewSkills"]["Spiritcraft"]["Perks"] = nlohmann::json::array({perk});
            Reject([&] { S::ParseNewSkills(doc, "SpiritMod", "t"); }, what);
        };
        badPerk({{"Level", 1}, {"Name", "N"}}, "perk Id required");
        badPerk({{"Id", "A"}, {"Name", "N"}}, "perk Level required");
        badPerk({{"Id", "A"}, {"Level", 51}, {"Name", "N"}}, "perk Level above the skill's MaxLevel (50)");
        badPerk({{"Id", "A"}, {"Level", 1}}, "perk Name required");
        badPerk({{"Id", "A"}, {"Level", 1}, {"Name", "N"}, {"Effects", nlohmann::json::array()}}, "empty Effects");
        badPerk({{"Id", "A"}, {"Level", 1}, {"Name", "N"}, {"Effects", {ge, ge}}}, "duplicate effect");
        badPerk({{"Id", "A"}, {"Level", 1}, {"Name", "N"}, {"Spell", "NotAPath"}}, "bad spell path");
        badPerk({{"Id", "A"}, {"Level", 1}, {"Name", "N"}, {"Bonus", 1}}, "unknown perk field");
        auto twice = spirit; twice["NewSkills"]["Spiritcraft"]["Perks"] = nlohmann::json::array({{{"Id", "A"}, {"Level", 1}, {"Name", "N"}}, {{"Id", "a"}, {"Level", 2}, {"Name", "M"}}});
        Reject([&] { S::ParseNewSkills(twice, "SpiritMod", "t"); }, "duplicate perk Id");
    }

    // Minor-perk bands and menu placement.
    {
        const auto crit = "/Game/Gameplay/GameplayEffects/PerksV2/GE_PerkV2_Mining_MiningCriticalHits.GE_PerkV2_Mining_MiningCriticalHits_C";
        auto doc = spirit;
        doc["NewSkills"]["Spiritcraft"]["MinorPerks"] = {{"Effect", crit}, {"Bands", nlohmann::json::array({
            {{"To", 25}, {"Amount", 0.01}, {"Text", "+1%"}}, {{"To", 50}, {"Amount", 0.02}, {"Text", "+2%"}}})}};
        doc["NewSkills"]["Spiritcraft"]["MenuAfter"] = mining;
        const auto parsed = S::ParseNewSkills(doc, "SpiritMod", "t")[0];
        Check(parsed.MinorEffect == crit && parsed.MinorImage.empty() && parsed.MinorBands.size() == 2, "minor perks parsed");
        Check(parsed.MinorBands[1].To == 50 && parsed.MinorBands[1].Amount == 0.02 && parsed.MinorBands[1].Text == "+2%", "band fields");
        Check(parsed.MenuAfter == mining, "MenuAfter parsed");
        const auto badMinor = [&](nlohmann::json minor, const char* what) {
            auto d = spirit; d["NewSkills"]["Spiritcraft"]["MinorPerks"] = minor;
            Reject([&] { S::ParseNewSkills(d, "SpiritMod", "t"); }, what);
        };
        const auto band = [](int to) { return nlohmann::json{{"To", to}, {"Amount", 1}, {"Text", "T"}}; };
        badMinor({{"Bands", nlohmann::json::array({band(10)})}}, "Effect required");
        badMinor({{"Effect", "/Game/X/GE.GE"}, {"Bands", nlohmann::json::array({band(10)})}}, "Effect must be a class (_C)");
        badMinor({{"Effect", crit}, {"Bands", nlohmann::json::array()}}, "no bands");
        badMinor({{"Effect", crit}, {"Bands", nlohmann::json::array({band(20), band(10)})}}, "bands must rise");
        badMinor({{"Effect", crit}, {"Bands", nlohmann::json::array({band(51)})}}, "band above MaxLevel (50)");
        badMinor({{"Effect", crit}, {"Bands", nlohmann::json::array({{{"To", 10}, {"Amount", 1}}})}}, "band Text required");
        auto self = spirit; self["NewSkills"]["Spiritcraft"]["MenuAfter"] = sc.Declared.Path;
        Reject([&] { S::ParseNewSkills(self, "SpiritMod", "t"); }, "MenuAfter itself");
    }

    // Refusals.
    const auto bad = [&](nlohmann::json body, const char* what) {
        Reject([&] { S::ParseNewSkills({{"NewSkills", {{"Spiritcraft", body}}}}, "SpiritMod", "t"); }, what);
    };
    bad(nlohmann::json::object(), "Name required");
    bad({{"Name", ""}}, "empty Name");
    bad({{"Name", "S"}, {"Colour", "red"}}, "unknown field");
    bad({{"Name", "S"}, {"MaxLevel", 0}}, "MaxLevel range");
    bad({{"Name", "S"}, {"Icons", {{"Banner", "/Game/T.T"}}}}, "unknown icon slot");
    bad({{"Name", "S"}, {"Icons", {{"Icon", "T_Icon"}}}}, "icon must be an object path");
    bad({{"Name", "S"}, {"Template", "/Game/RuneSchema/X/Skills/SKILL_Y.SKILL_Y"}}, "a JSON skill as template");
    bad({{"Name", "S"}, {"XPFromSkills", {{{"Skill", mining}, {"Share", 0}}}}}, "zero share");
    bad({{"Name", "S"}, {"XPFromSkills", {{{"Skill", "/Game/RuneSchema/X/Skills/SKILL_Y.SKILL_Y"}, {"Share", 1}}}}}, "share from a JSON skill (loop)");
    bad({{"Name", "S"}, {"XPFromSkills", {{{"Skill", mining}, {"Share", 1}}, {{"Skill", mining}, {"Share", 2}}}}}, "duplicate share source");
    Reject([&] { S::ParseNewSkills({{"NewSkills", {{"Bad-Name", {{"Name", "S"}}}}}}, "SpiritMod", "t"); }, "bad skill name");
    Reject([&] { S::ParseNewSkills({{"NewSkills", {{"Ok", {{"Name", "S"}}}}}}, "Bad-Mod", "t"); }, "mod name unusable in a path");
    Reject([&] { S::ParseNewSkills({{"NewSkills", nlohmann::json::object()}}, "SpiritMod", "t"); }, "empty NewSkills");
}
