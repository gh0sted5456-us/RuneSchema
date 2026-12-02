#include "Core/SpellDefinitions.h"
#include <cassert>
#include <iostream>
#include <stdexcept>
#undef assert
#define assert(expr) do { if (!(expr)) throw std::runtime_error("Assertion failed at line " + std::to_string(__LINE__) + ": " #expr); } while (false)

using namespace PS::SpellDefinitions;
using nlohmann::json;

template <class F>
void Rejects(F fn, const char* label) {
    try {
        fn();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(std::string("Expected rejection: ") + label);
}

int main() {
    try {
        ClearAllRegistries();

        // 1. Full NewSpells document with Unlock, RuneCost, StaminaCost, Duration, CastXPEvent, Effects, SpawnActor, SpawnVFX
        const json doc = {
            {"NewSpells", {
                {"ArcaneRush", {
                    {"Name", "Arcane Rush"},
                    {"SpecialRequirementsText", "Requires open sky."},
                    {"Cooldown", 12.5},
                    {"CastType", "Instant"},
                    {"AllowWhileFalling", true},
                    {"BlockInventoryDuringCast", false},
                    {"RuneCost", json::array({
                        {{"Item", "/Game/Gameplay/Items/Runes/ITEM_Rune_Air.ITEM_Rune_Air"}, {"Count", 2}}
                    })},
                    {"StaminaCost", 15.0},
                    {"Duration", 8.0},
                    {"CastXPEvent", {
                        {"DataTable", "/MyMod/Data/DT_SpellXP.DT_SpellXP"},
                        {"RowName", "ArcaneRushCast"}
                    }},
                    {"Effects", json::array({
                        "/MyMod/GE/GE_Speed.GE_Speed_C",
                        {
                            {"Effect", "/MyMod/GE/GE_Glow.GE_Glow_C"},
                            {"Target", "SpellOwner"},
                            {"Trigger", "FinishedCasting"},
                            {"RemoveOnShutdown", true},
                            {"IgnoreOwner", false}
                        }
                    })},
                    {"SpawnActor", {
                        {"ActorClass", "/MyMod/BP/BP_Aura.BP_Aura_C"},
                        {"Attach", true},
                        {"Lifespan", 8.0}
                    }},
                    {"SpawnVFX", {
                        {"ActorClass", "/MyMod/VFX/BP_RushVFX.BP_RushVFX_C"},
                        {"BlockExpiration", false}
                    }},
                    {"BlockingTags", json::array({"State.Dead", "State.Mounted"})},
                    {"Unlock", {
                        {"Skill", "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic"},
                        {"Level", 15},
                        {"Description", "Burst forward with wind magic."}
                    }}
                }},
                {"FreeWindstep", {
                    {"Name", "Free Windstep"},
                    {"Cooldown", 3.0},
                    {"RuneCost", json::array()}
                }}
            }},
            {"UtilitySpells", {
                {"/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep", {
                    {"Cooldown", 5.0},
                    {"NeedsUnlocking", false},
                    {"RuneCost", json::array()}
                }}
            }},
            {"Combinations", json::array({
                {
                    {"Spell1", "/Game/Gameplay/UtilityMagic/PerkSpells/FireSpirit/USD_FireSpirit.USD_FireSpirit"},
                    {"Spell2", "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep"},
                    {"CombinationSpell", "/Game/RuneSchema/MyMod/Spells/USD_ArcaneRush.USD_ArcaneRush"},
                    {"TransformType", "Midpoint"}
                }
            })},
            {"DetectionFX", {
                {"Detection.Mithril", {
                    {"Color", json::array({0.1, 0.7, 1.0, 1.0})},
                    {"DepthStencilValue", 3}
                }}
            }},
            {"RequirementText", {
                {"UtilityMagic.SpecialRequirement.OpenSky", "Must be cast outdoors."}
            }}
        };

        const auto newSpells = ParseNewSpells(doc, "MyMod", "spells/10-test.jsonc");
        assert(newSpells.size() == 2);
        const auto& rush = newSpells[0].Id == "ArcaneRush" ? newSpells[0] : newSpells[1];
        const auto& freeStep = newSpells[0].Id == "FreeWindstep" ? newSpells[0] : newSpells[1];
        assert(rush.Path == "/Game/RuneSchema/MyMod/Spells/USD_ArcaneRush.USD_ArcaneRush");
        assert(IsNewSpellPath(rush.Path));
        assert(rush.PersistenceID == NewSpellPersistenceId("MyMod", "ArcaneRush"));
        assert(rush.PersistenceID.size() == 22);
        assert(rush.InternalName == "spell_mymod_arcanerush");
        assert(rush.CastType && *rush.CastType == 0);
        assert(rush.RebuildsModules());
        assert(rush.Effects.size() == 2);
        assert(rush.Effects[0].Target == 2 && rush.Effects[0].StateTrigger == 0);
        assert(rush.Effects[1].Target == 2 && rush.Effects[1].StateTrigger == 1 && rush.Effects[1].RemoveOnShutdown);
        assert(rush.Unlock.has_value());
        assert(rush.Unlock->Level == 15);
        assert(rush.Unlock->PerkPath == "/Game/RuneSchema/MyMod/Spells/PERK_Spell_ArcaneRush.PERK_Spell_ArcaneRush");
        assert(rush.NeedsUnlocking && *rush.NeedsUnlocking == true);

        // FreeWindstep only overrides Cooldown and RuneCost -> does NOT rebuild modules
        assert(!freeStep.RebuildsModules());
        assert(freeStep.RuneCost.has_value() && freeStep.RuneCost->empty());

        const auto patches = ParseUtilitySpellPatches(doc, "MyMod", "spells/10-test.jsonc");
        assert(patches.size() == 1 && patches[0].Cooldown && *patches[0].Cooldown == 5.0);
        assert(patches[0].NeedsUnlocking && !*patches[0].NeedsUnlocking);

        const auto combos = ParseCombinations(doc, "MyMod", "spells/10-test.jsonc");
        assert(combos.size() == 1 && combos[0].TransformType == 2);

        const auto fx = ParseDetectionFX(doc, "MyMod", "spells/10-test.jsonc");
        assert(fx.size() == 1 && fx[0].Tag == "Detection.Mithril" && fx[0].DepthStencilValue == 3);

        const auto reqs = ParseRequirementText(doc, "MyMod", "spells/10-test.jsonc");
        assert(reqs.size() == 1 && reqs[0].Tag == "UtilityMagic.SpecialRequirement.OpenSky");

        // Registry dedup & deterministic ordering
        NewSpellRegistry::Get().Add(newSpells);
        assert(NewSpellRegistry::Get().Snapshot().size() == 2);
        Rejects([&] { NewSpellRegistry::Get().Add(newSpells); }, "duplicate NewSpell path");

        // Validation rejections
        Rejects([&] { ParseNewSpells(json::object(), "MyMod", "s"); }, "empty document");
        Rejects([&] { ParseNewSpells(json{{"UnknownKey", 1}}, "MyMod", "s"); }, "unknown top-level key");
        Rejects([&] { ParseNewSpells(json{{"NewSpells", {{"Bad-Id", {{"Name", "X"}}}}}}, "MyMod", "s"); }, "hyphen in spell id");
        Rejects([&] { ParseNewSpells(json{{"NewSpells", {{"X", {{"Name", "X"}, {"CastType", "Teleport"}}}}}}, "MyMod", "s"); }, "invalid CastType");
        Rejects([&] { ParseNewSpells(json{{"NewSpells", {{"X", {{"Name", "X"}, {"OwningPerk", "/Game/A.A"}, {"Unlock", {{"Skill", "/Game/S.S"}, {"Level", 1}}}}}}}}, "MyMod", "s"); }, "both OwningPerk and Unlock");
        Rejects([&] { ParseNewSpells(json{{"NewSpells", {{"X", {{"Name", "X"}, {"Template", "/Game/RuneSchema/MyMod/Spells/USD_Other.USD_Other"}}}}}}, "MyMod", "s"); }, "NewSpell as Template");
        Rejects([&] { ParseNewSpells(json{{"NewSpells", {{"X", {{"Name", "X"}, {"Effects", json::array({"/MyMod/GE/GE_NotClass.GE_NotClass"})}}}}}}, "MyMod", "s"); }, "Effect missing _C");
        Rejects([&] { ParseUtilitySpellPatches(json{{"UtilitySpells", {{"/Game/A.A", json::object()}}}}, "MyMod", "s"); }, "empty UtilitySpells patch");
        Rejects([&] { ParseCombinations(json{{"Combinations", json::array({{{"Spell1", "/Game/A.A"}, {"Spell2", "/Game/B.B"}, {"CombinationSpell", "/Game/C.C"}, {"TransformType", "Nope"}}})}}, "MyMod", "s"); }, "bad TransformType");
        Rejects([&] { ParseDetectionFX(json{{"DetectionFX", {{"Bad..Tag", {{"Color", json::array({1, 1, 1})}}}}}}, "MyMod", "s"); }, "invalid GameplayTag");
        Rejects([&] { ParseDetectionFX(json{{"DetectionFX", {{"Good.Tag", {{"Color", json::array({1, 1})}}}}}}, "MyMod", "s"); }, "2-element Color");
        Rejects([&] { ParseRequirementText(json{{"RequirementText", {{"Good.Tag", ""}}}}, "MyMod", "s"); }, "empty RequirementText");

        ClearAllRegistries();
        std::cout << "spells-loader: all checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "spells-loader FAILED: " << error.what() << "\n";
        return 1;
    }
}
