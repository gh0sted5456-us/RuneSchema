#include "Core/SkillDefinitions.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
using nlohmann::json;
using namespace PS::SkillDefinitions;
template<class F> void Rejects(F f, const char* label) {
    bool caught = false;
    try { f(); } catch (const std::exception&) { caught = true; }
    if (!caught) { std::cerr << "Accepted: " << label << "\n"; }
    assert(caught);
}
int main(int argc, char** argv) {
    // With a path argument, parse a documented example skills file instead.
    if (argc == 2) {
        std::ifstream file(argv[1]);
        const std::string text{std::istreambuf_iterator<char>(file), {}};
        assert(!text.empty());
        const auto example = Parse(json::parse(text, nullptr, true, true), "RetiredSkills", "example");
        assert(example.size() == 3);
        for (const auto& skill : example) assert(skill.PersistenceID && skill.InternalName && skill.MaxLevel == 99);
        std::cout << "Documented RetiredSkills example parsed\n";
        return 0;
    }
    const auto defence = "/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence";
    const json document = {
        {"$Comment", "Defence, restored as a mod-owned skill"},
        {"Skills", {
            {defence, {
                {"PersistenceID", "JOeGVO8aVUaGeZK7DwsDMA"}, {"InternalName", "skill_defence"}, {"MaxLevel", 99},
                {"XPSources", json::array({
                    {{"Id", "block"}, {"Function", "/Script/Dominion.CombatComponent:OnBlockSuccess"}, {"XP", 12},
                     {"Where", {{"bWasSuccessful", true}, {"BlockType", 2}, {"Source", "Melee"}}}, {"CooldownSeconds", 0.5}},
                    {{"Id", "parry"}, {"Function", "/Game/Abilities/GA_Parry.GA_Parry_C:OnParried"}, {"XP", 30}, {"Subject", "Instigator"}}
                })}
            }},
            {"/RetiredSkills/Skills/SKILL_Thieving.SKILL_Thieving", json::object()}
        }}
    };
    const auto skills = Parse(document, "RetiredSkills", "skills/10-retired.jsonc");
    assert(skills.size() == 2);
    const auto& d = skills[0].Path == defence ? skills[0] : skills[1];
    assert(d.Owner == "RetiredSkills" && d.Source == "skills/10-retired.jsonc");
    assert(d.PersistenceID == "JOeGVO8aVUaGeZK7DwsDMA" && d.InternalName == "skill_defence" && d.MaxLevel == 99);
    assert(d.XPSources.size() == 2 && d.XPSources[0].XP == 12 && d.XPSources[0].Subject == "Self" && d.XPSources[0].CooldownSeconds == 0.5);
    assert(d.XPSources[0].FunctionName() == "OnBlockSuccess" && d.XPSources[1].FunctionName() == "OnParried" && d.XPSources[1].Subject == "Instigator");

    // Where matching is strict about type and value.
    assert(Matches(true, true) && !Matches(true, false) && !Matches(true, 1));
    assert(Matches(2, 2) && !Matches(2, 3) && !Matches(2, "2"));
    assert(Matches("Melee", "Melee") && !Matches("Melee", "Ranged") && !Matches("Melee", nullptr));

    // Only the mod's own cooked paths; never the game's retired assets or another mod's.
    const auto one = [&](const std::string& path, json body = json::object()) { return json{{"Skills", {{path, body}}}}; };
    Rejects([&] { Parse(one("/Game/Gameplay/Character/Player/DeprecatedSkills/SKILL_Defence.SKILL_Defence"), "RetiredSkills", "x"); }, "game path");
    Rejects([&] { Parse(one("/OtherMod/Skills/SKILL_Defence.SKILL_Defence"), "RetiredSkills", "x"); }, "other mod");
    Rejects([&] { Parse(one("/RetiredSkills/Skills/SKILL_Defence"), "RetiredSkills", "x"); }, "no object name");
    assert(Parse(one("/Game/Mods/RetiredSkills/SKILL_Defence.SKILL_Defence"), "RetiredSkills", "x").size() == 1);

    // Field validation.
    Rejects([&] { Parse(json::array(), "RetiredSkills", "x"); }, "array document");
    Rejects([&] { Parse(json{{"Skill", json::object()}}, "RetiredSkills", "x"); }, "unknown top-level field");
    Rejects([&] { Parse(one(defence, {{"MaxLevel", 0}}), "RetiredSkills", "x"); }, "level 0");
    Rejects([&] { Parse(one(defence, {{"MaxLevel", 201}}), "RetiredSkills", "x"); }, "level 201");
    Rejects([&] { Parse(one(defence, {{"Icon", "x"}}), "RetiredSkills", "x"); }, "unknown skill field");
    Rejects([&] { Parse(one(defence, {{"PersistenceID", "has space"}}), "RetiredSkills", "x"); }, "identity with space");
    const auto withSource = [&](json source) { return one(defence, {{"XPSources", json::array({source})}}); };
    const json good = {{"Id", "hit"}, {"Function", "/Script/Dominion.A:B"}, {"XP", 5}};
    assert(Parse(withSource(good), "RetiredSkills", "x")[0].XPSources.size() == 1);
    for (const auto& [field, value] : std::vector<std::pair<std::string, json>>{
             {"Id", "has space"}, {"Function", "OnBlock"}, {"Function", "/Script/Dominion.A:B C"}, {"Function", "/Script/Dominion.A::B"},
             {"XP", 0}, {"XP", 1000001}, {"XP", 1.5}, {"Subject", "a b"}, {"Where", json::array()}, {"Where", {{"Bad Name", true}}},
             {"Where", {{"Value", 1.5}}}, {"CooldownSeconds", -1}, {"CooldownSeconds", 3601}, {"Unknown", 1}}) {
        auto source = good; source[field] = value;
        Rejects([&] { Parse(withSource(source), "RetiredSkills", "x"); }, (field + " invalid").c_str());
    }
    auto missing = good; missing.erase("XP");
    Rejects([&] { Parse(withSource(missing), "RetiredSkills", "x"); }, "missing XP");
    Rejects([&] { Parse(one(defence, {{"XPSources", json::array({good, good})}}), "RetiredSkills", "x"); }, "duplicate source Id");

    // The process-wide list refuses a second declaration of the same skill or identity.
    auto& registry = Registry::Get();
    registry.Clear();
    registry.Add(skills);
    assert(registry.Snapshot().size() == 2);
    Rejects([&] { registry.Add(Parse(one(defence), "RetiredSkills", "y")); }, "same path twice");
    Rejects([&] { registry.Add(Parse(one("/Other/SKILL_X.SKILL_X", {{"PersistenceID", "JOeGVO8aVUaGeZK7DwsDMA"}}), "Other", "z")); }, "same PersistenceID");
    Rejects([&] { registry.Add(Parse(one("/Other/SKILL_X.SKILL_X", {{"InternalName", "skill_defence"}}), "Other", "z")); }, "same InternalName");
    assert(registry.Snapshot().size() == 2);
    registry.Add(Parse(one("/Other/SKILL_X.SKILL_X"), "Other", "z"));
    assert(registry.Snapshot().size() == 3);
    registry.Clear();

    // XP sources for the game's own skills: never enrolled, never in the mod-skill registry.
    const auto artisan = "/Game/Gameplay/Character/Player/Skills/SKILL_Artisan.SKILL_Artisan";
    const auto game = [&](const std::string& path, json body) { return json{{"GameSkills", {{path, body}}}}; };
    const json gameDocument = {{"GameSkills", {
        {artisan, {{"$Comment", "Artisan XP when a repair finishes"}, {"XPSources", json::array({good})}}},
        {"/Fishing/Skills/SKILL_Fishing.SKILL_Fishing", {{"XPSources", json::array({good})}}}}}};
    assert(Parse(gameDocument, "Tweaks", "g").empty()); // A GameSkills-only document declares no new skills.
    const auto gameSkills = ParseGameSkills(gameDocument, "Tweaks", "g");
    assert(gameSkills.size() == 2);
    const auto& artisanEntry = gameSkills[0].Path == artisan ? gameSkills[0] : gameSkills[1];
    assert(artisanEntry.Owner == "Tweaks" && artisanEntry.XPSources.size() == 1 && !artisanEntry.MaxLevel && !artisanEntry.PersistenceID);
    assert(ParseGameSkills(document, "RetiredSkills", "x").empty());
    // A document may combine new skills and game skills.
    auto mixed = document; mixed["GameSkills"] = gameDocument["GameSkills"];
    assert(Parse(mixed, "RetiredSkills", "x").size() == 2 && ParseGameSkills(mixed, "RetiredSkills", "x").size() == 2);
    const json withGood = {{"XPSources", json::array({good})}};
    Rejects([&] { ParseGameSkills(game("/Game/Gameplay/Character/Player/DeprecatedSkills/SKILL_Defence.SKILL_Defence", withGood), "Tweaks", "g"); }, "retired game skill");
    Rejects([&] { ParseGameSkills(game("/Tweaks/Skills/SKILL_Mine.SKILL_Mine", withGood), "Tweaks", "g"); }, "own skill under GameSkills");
    Rejects([&] { ParseGameSkills(game("/Script/Dominion.SkillData", withGood), "Tweaks", "g"); }, "script path");
    Rejects([&] { ParseGameSkills(game("/Game/Skills/SKILL_Artisan", withGood), "Tweaks", "g"); }, "game skill without object name");
    Rejects([&] { ParseGameSkills(game(artisan, json::object()), "Tweaks", "g"); }, "game skill without XPSources");
    Rejects([&] { ParseGameSkills(game(artisan, {{"XPSources", json::array()}}), "Tweaks", "g"); }, "game skill with empty XPSources");
    for (const auto* field : {"MaxLevel", "PersistenceID", "InternalName", "Icon"}) {
        auto body = withGood; body[field] = field == std::string("MaxLevel") ? json(120) : json("x");
        Rejects([&] { ParseGameSkills(game(artisan, body), "Tweaks", "g"); }, (std::string("game skill ") + field).c_str());
    }
    Rejects([&] { ParseGameSkills(game(artisan, {{"XPSources", json::array({good, good})}}), "Tweaks", "g"); }, "game skill duplicate source Id");
    Rejects([&] { ParseGameSkills(json{{"GameSkills", json::object()}}, "Tweaks", "g"); }, "empty GameSkills");
    Rejects([&] { ParseGameSkills(json{{"GameSkills", {{artisan, withGood}, {"/game/gameplay/character/player/skills/skill_artisan.skill_artisan", withGood}}}}, "Tweaks", "g"); }, "game skill listed twice");
    auto& gameRegistry = GameSkillRegistry::Get();
    gameRegistry.Clear();
    gameRegistry.Add(gameSkills);
    gameRegistry.Add(ParseGameSkills(game(artisan, withGood), "OtherTweaks", "g")); // Another mod may add sources to the same skill.
    assert(gameRegistry.Snapshot().size() == 3);
    Rejects([&] { gameRegistry.Add(ParseGameSkills(game(artisan, withGood), "Tweaks", "h")); }, "same game skill twice in one mod");
    assert(Registry::Get().Snapshot().empty());
    gameRegistry.Clear();

    // Perk triggers.
    const auto shield = "/RetiredSkills/Perks/Defence/PERK_ShieldOnBlock.PERK_ShieldOnBlock";
    const json perkDocument = {{"Perks", {{shield, {{"Triggers", json::array({
        {{"Id", "self"}, {"Function", "/Game/Gameplay/Character/Components/BP_Components_Skill.BP_Components_Skill_C:BP_OnSkillXPChanged"},
         {"Where", {{"SkillData", "/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence"}}}, {"Chance", 0.25}, {"CooldownSeconds", 10},
         {"Action", {{"Type", "ApplyEffect"}, {"Effect", "/Game/Gameplay/Effects/GE_Defence_BlockStaminaCost.GE_Defence_BlockStaminaCost_C"}}}},
        {{"Id", "allies"}, {"Function", "/Script/Dominion.A:B"}, {"Targets", "Nearby"}, {"Radius", 15},
         {"Action", {{"Type", "GrantItem"}, {"Item", "/Game/Items/ITEM_Herb.ITEM_Herb"}, {"Count", 2}}}},
        {{"Id", "xp"}, {"Function", "/Script/Dominion.A:C"}, {"Targets", "Others"}, {"Radius", 5},
         {"Action", {{"Type", "GrantXP"}, {"Skill", "/RetiredSkills/Skills/SKILL_Thieving.SKILL_Thieving"}, {"XP", 7}}}}
    })}}}}}};
    assert(Parse(perkDocument, "RetiredSkills", "p").empty()); // A perks-only document declares no skills.
    const auto perks = ParsePerks(perkDocument, "RetiredSkills", "p");
    assert(perks.size() == 1 && perks[0].Triggers.size() == 3);
    const auto& t0 = perks[0].Triggers[0];
    assert(t0.Chance == 0.25 && t0.Targets == "Self" && t0.Hook.CooldownSeconds == 10 && t0.Hook.FunctionName() == "BP_OnSkillXPChanged");
    assert(t0.Action.Type == "ApplyEffect" && t0.Action.Asset.ends_with("_C") && t0.Hook.XP == 0);
    assert(perks[0].Triggers[1].Targets == "Nearby" && perks[0].Triggers[1].RadiusMeters == 15 && perks[0].Triggers[1].Action.Count == 2);
    assert(perks[0].Triggers[2].Action.Type == "GrantXP" && perks[0].Triggers[2].Action.XP == 7);
    const auto perkWith = [&](json trigger) { return json{{"Perks", {{shield, {{"Triggers", json::array({trigger})}}}}}}; };
    const json goodTrigger = {{"Id", "t"}, {"Function", "/Script/Dominion.A:B"}, {"Action", {{"Type", "GrantXP"}, {"Skill", "/A/B.B"}, {"XP", 1}}}};
    assert(ParsePerks(perkWith(goodTrigger), "RetiredSkills", "p").size() == 1);
    for (const auto& [field, value] : std::vector<std::pair<std::string, json>>{
             {"Chance", 0}, {"Chance", 1.5}, {"Targets", "Everyone"}, {"Radius", 0}, {"Radius", 101}, {"Radius", 5},
             {"Action", {{"Type", "CastSpell"}, {"Spell", "/A/B.B"}}}, {"Action", {{"Type", "ApplyEffect"}, {"Effect", "/A/GE.GE"}}},
             {"Action", {{"Type", "GrantItem"}, {"Item", "/A/B.B"}, {"Count", 0}}}, {"Action", {{"Type", "GrantXP"}, {"Skill", "/A/B.B"}}},
             {"Action", {{"Type", "GrantItem"}, {"Item", "not-a-path"}}}, {"Action", {{"Type", "GrantXP"}, {"Skill", "/A/B.B"}, {"XP", 1}, {"Extra", 1}}},
             {"Function", "OnBlock"}, {"Unknown", 1}}) {
        auto trigger = goodTrigger; trigger[field] = value;
        Rejects([&] { ParsePerks(perkWith(trigger), "RetiredSkills", "p"); }, ("perk trigger " + field + " invalid").c_str());
    }
    // EndOn removes an applied effect on attack or damage taken; RemoveEffect removes one directly.
    {
        auto ending = goodTrigger;
        ending["Action"] = {{"Type", "ApplyEffect"}, {"Effect", "/A/GE_X.GE_X_C"}, {"EndOn", json::array({"Attack", "DamageTaken"})}};
        const auto parsed = ParsePerks(perkWith(ending), "RetiredSkills", "p");
        assert(parsed[0].Triggers[0].Action.EndOn == std::vector<std::string>({"Attack", "DamageTaken"}));
        auto removing = goodTrigger; removing["Action"] = {{"Type", "RemoveEffect"}, {"Effect", "/A/GE_X.GE_X_C"}};
        assert(ParsePerks(perkWith(removing), "RetiredSkills", "p")[0].Triggers[0].Action.Type == "RemoveEffect");
        for (const auto& action : std::vector<json>{
                 {{"Type", "ApplyEffect"}, {"Effect", "/A/GE_X.GE_X_C"}, {"EndOn", json::array()}},
                 {{"Type", "ApplyEffect"}, {"Effect", "/A/GE_X.GE_X_C"}, {"EndOn", json::array({"Jump"})}},
                 {{"Type", "ApplyEffect"}, {"Effect", "/A/GE_X.GE_X_C"}, {"EndOn", json::array({"Attack", "Attack"})}},
                 {{"Type", "ApplyEffect"}, {"Effect", "/A/GE_X.GE_X_C"}, {"EndOn", "Attack"}},
                 {{"Type", "RemoveEffect"}, {"Effect", "/A/GE_X.GE_X_C"}, {"EndOn", json::array({"Attack"})}},
                 {{"Type", "RemoveEffect"}, {"Effect", "/A/GE_X.GE_X"}}}) {
            auto bad = goodTrigger; bad["Action"] = action;
            Rejects([&] { ParsePerks(perkWith(bad), "RetiredSkills", "p"); }, "invalid EndOn/RemoveEffect");
        }
    }
    auto nearbyWithoutRadius = goodTrigger; nearbyWithoutRadius["Targets"] = "Nearby";
    Rejects([&] { ParsePerks(perkWith(nearbyWithoutRadius), "RetiredSkills", "p"); }, "Nearby without Radius");
    auto noAction = goodTrigger; noAction.erase("Action");
    Rejects([&] { ParsePerks(perkWith(noAction), "RetiredSkills", "p"); }, "missing Action");
    Rejects([&] { ParsePerks(json{{"Perks", {{"/Game/Gameplay/Character/Player/PerksV2/Magic/PerkV2_Magic_Enfeeble.PerkV2_Magic_Enfeeble", json::object()}}}}, "RetiredSkills", "p"); }, "game perk path");
    Rejects([&] { ParsePerks(json{{"Perks", {{shield, {{"Triggers", json::array({goodTrigger, goodTrigger})}}}}}}, "RetiredSkills", "p"); }, "duplicate trigger Id");
    auto& perkRegistry = PerkRegistry::Get();
    perkRegistry.Clear();
    perkRegistry.Add(perks);
    Rejects([&] { perkRegistry.Add(perks); }, "same perk twice");
    assert(perkRegistry.Snapshot().size() == 1);
    perkRegistry.Clear();

    // SpellXP: the mod's own items and XP-event table only; a SpellXP-only document declares no skills.
    const json spellRule = {{"Id", "shadow-spells"}, {"WhileEquipped", json::array({"/Game/Mods/RetiredSkills/Items/ITEM_Hood.ITEM_Hood"})},
        {"XPEvent", {{"DataTable", "/Game/Mods/RetiredSkills/Data/DT_SpellXP.DT_SpellXP"}, {"RowName", "SpellDamage"}}}};
    const json spellDocument = {{"SpellXP", json::array({spellRule})}};
    assert(Parse(spellDocument, "RetiredSkills", "s").empty());
    const auto spellRules = ParseSpellXP(spellDocument, "RetiredSkills", "s");
    assert(spellRules.size() == 1 && spellRules[0].RowName == "SpellDamage" && spellRules[0].WhileEquipped.size() == 1);
    for (const auto& [field, value] : std::vector<std::pair<std::string, json>>{
             {"WhileEquipped", json::array({"/Game/Gameplay/Items/ITEM_Hat.ITEM_Hat"})}, {"WhileEquipped", json::array()},
             {"WhileEquipped", json::array({"/Game/Mods/RetiredSkills/Items/ITEM_Hood.ITEM_Hood", "/Game/Mods/RetiredSkills/Items/ITEM_Hood.ITEM_Hood"})},
             {"XPEvent", {{"DataTable", "/Game/Gameplay/Data/DT_XPEvents_SpellDamage.DT_XPEvents_SpellDamage"}, {"RowName", "SpellDamage"}}},
             {"XPEvent", {{"DataTable", "/Game/Mods/RetiredSkills/Data/DT_SpellXP.DT_SpellXP"}}}, {"Id", "bad id"}, {"Extra", 1}}) {
        auto bad = spellRule; bad[field] = value;
        Rejects([&] { ParseSpellXP(json{{"SpellXP", json::array({bad})}}, "RetiredSkills", "s"); }, ("SpellXP " + field + " invalid").c_str());
    }
    Rejects([&] { ParseSpellXP(json{{"SpellXP", json::array({spellRule, spellRule})}}, "RetiredSkills", "s"); }, "duplicate SpellXP Id");
    // Up to 64 worn items per rule; the 65th is refused.
    auto manyItems = [&](std::size_t count) { auto rule = spellRule; rule["WhileEquipped"] = json::array();
        for (std::size_t i = 0; i < count; ++i) rule["WhileEquipped"].push_back("/Game/Mods/RetiredSkills/Items/ITEM_" + std::to_string(i) + ".ITEM_" + std::to_string(i));
        return json{{"SpellXP", json::array({rule})}}; };
    assert(ParseSpellXP(manyItems(64), "RetiredSkills", "s")[0].WhileEquipped.size() == 64);
    Rejects([&] { ParseSpellXP(manyItems(65), "RetiredSkills", "s"); }, "SpellXP WhileEquipped over 64");
    // Two rules may share one XP event with different items.
    auto staves = spellRule, grimoires = spellRule; grimoires["Id"] = "shadow-grimoires";
    grimoires["WhileEquipped"] = json::array({"/Game/Mods/RetiredSkills/Items/ITEM_Grimoire.ITEM_Grimoire"});
    assert(ParseSpellXP(json{{"SpellXP", json::array({staves, grimoires})}}, "RetiredSkills", "s").size() == 2);
    auto& spellRegistry = SpellXPRegistry::Get();
    spellRegistry.Clear();
    spellRegistry.Add(spellRules);
    Rejects([&] { spellRegistry.Add(spellRules); }, "same SpellXP rule twice");
    spellRegistry.Clear();

    // Cooldowns are per key and only allow another award after the interval.
    Cooldowns cooldowns;
    assert(cooldowns.Allow("p1|block", 10.0, 0.5) && !cooldowns.Allow("p1|block", 10.2, 0.5) && cooldowns.Allow("p1|block", 10.6, 0.5));
    assert(cooldowns.Allow("p2|block", 10.2, 0.5));
    assert(cooldowns.Allow("p1|hit", 10.0, 0) && cooldowns.Allow("p1|hit", 10.0, 0));
    std::cout << "Skills loader declarations, ownership, validation, registry and cooldowns passed\n";
}
