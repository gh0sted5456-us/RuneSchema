#include "Core/FarmingDefinitions.h"
#include "Core/TreeDefinitions.h"
#include "Core/LootDefinitions.h"
#include "Core/ContainerDefinitions.h"
#include "Core/PerkDefinitions.h"
#include "Core/WeaponEffectDefinitions.h"
#include "Core/AbilityDefinitions.h"
#include "Core/FollowerAndAIDefinitions.h"
#include "Core/WorldEnvironmentDefinitions.h"
#include "Core/CharacterPolishDefinitions.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Utility/ModFolderLayout.h"
#include "Generator/LoaderCapabilities.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
void Require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}
template<typename Fn>
void Rejects(Fn&& fn, const char* msg) {
    bool threw = false;
    try { fn(); } catch (const std::exception&) { threw = true; }
    if (!threw) throw std::runtime_error(std::string("Expected rejection: ") + msg);
}
} // namespace

int main() {
    using nlohmann::json;

    // 1. ModFolderLayout + LoaderCapabilities coverage for all 16 new loaders
    for (const auto* folder : {
        "abilities", "ai", "containers", "difficulty", "emotes", "farming", "followers", "hooks",
        "loot", "notifications", "perks", "runecrafting", "statuseffects", "trees", "weaponeffects", "weather"
    }) {
        Require(PS::ModFolderLayout::IsContentDirectoryName(folder), "Missing folder in ModFolderLayout");
        Require(std::string_view(PS::Capability(folder).Name) == folder, "Missing entry in LoaderCapabilities");
    }

    // 2. Farming
    {
        const json doc = {
            {"NewStages", {{"Sprout", {{"CyclesToGrow", 2.0}, {"DiseaseChance", 0.05}}}}},
            {"NewCompost", {{"SuperCompost", {{"DiseaseChance", -0.5}, {"YieldMultiplier", 1.5}, {"StatusText", "Super"}}}}},
            {"NewWater", {{"BlessedWater", {{"YieldMultiplier", 1.25}}}}},
            {"NewPlants", {{"Dragonfruit", {
                {"DisplayName", "Dragonfruit"}, {"Tier", 3.0}, {"BaseYield", 4},
                {"Stages", {"/Game/RuneSchema/TestMod/Farming/STAGE_Sprout.STAGE_Sprout"}},
                {"PlantableIn", {"Farming.Plot.Large"}}, {"IsBerryBush", true}
            }}}},
            {"Seeds", {{"/Game/Items/SEED_Test.SEED_Test", "/Game/RuneSchema/TestMod/Farming/PLANT_Dragonfruit.PLANT_Dragonfruit"}}},
            {"CompostCharges", {{"/Game/Items/COMPOST_Test.COMPOST_Test", 3}}}
        };
        const auto parsed = PS::FarmingDefinitions::Parse(doc, "TestMod", "farming/test.json");
        Require(parsed.NewPlants.size() == 1 && parsed.NewPlants[0].Path == "/Game/RuneSchema/TestMod/Farming/PLANT_Dragonfruit.PLANT_Dragonfruit", "FarmPlant path");
        Require(parsed.NewStages.size() == 1 && parsed.NewCompost.size() == 1 && parsed.NewWater.size() == 1, "Farm stages/treatments");
        Require(parsed.Seeds.size() == 1 && parsed.CompostCharges.size() == 1 && parsed.CompostCharges[0].CompostLevel == 3, "Farm bindings");
        Rejects([&] { PS::FarmingDefinitions::Parse(json::object(), "TestMod", "f.json"); }, "empty farming doc");
        Rejects([&] { PS::FarmingDefinitions::Parse({{"NewPlants", {{"Bad", {{"Tier", 1}}}}}}, "TestMod", "f.json"); }, "missing DisplayName");
    }

    // 3. Trees
    {
        const json doc = {
            {"NewTrees", {{"MagicTree", {{"MaxInitialToppleForce", 5000.0}}}}},
            {"NewTreeGrowth", {{"MagicSapling", {{"FullyGrownActorMinScale", 0.9}, {"FullyGrownActorMaxScale", 1.2}}}}},
            {"TreeSeeds", {{"/Game/Items/SEED_Magic.SEED_Magic", {{"TreeGrowStagesData", "/Game/RuneSchema/TestMod/Trees/TREEGROW_MagicSapling.TREEGROW_MagicSapling"}, {"ValidPlantingRegions", {"Location.Region.TempleWoods"}}}}}}
        };
        const auto parsed = PS::TreeDefinitions::Parse(doc, "TestMod", "trees/test.json");
        Require(parsed.NewTrees.size() == 1 && parsed.NewTreeGrowth.size() == 1 && parsed.TreeSeeds.size() == 1, "Trees parsed");
    }

    // 4. Loot (additive merge)
    {
        const json doc = {
            {"LootTables", {{
                {"Table", "/Game/Data/DT_Loot.DT_Loot"}, {"Row", "GoblinDrops"},
                {"Conditions", {"NightTime"}},
                {"AddResources", {{{"Item", "/Game/Items/ITEM_Coin.ITEM_Coin"}, {"MinAmount", 5}, {"MaxAmount", 15}, {"DropChance", 0.5}}}},
                {"AddRecipes", {{{"Recipe", "/Game/Recipes/RECIPE_Test.RECIPE_Test"}, {"DropChance", 0.1}}}}
            }}},
            {"EnemyLoot", {{
                {"Table", "/Game/Data/DT_EnemyLoot.DT_EnemyLoot"}, {"Row", "Goblin"},
                {"AddPowerLevelTables", {{{"MinimumPowerLevel", 1}, {"TableHandles", {{{"DataTable", "/Game/Data/DT_Loot.DT_Loot"}, {"RowName", "GoblinDrops"}}}}}}}
            }}},
            {"ItemSets", {{
                {"Table", "/Game/Data/DT_ItemSets.DT_ItemSets"}, {"Row", "RareSet"},
                {"AddItems", {{{"Item", "/Game/Items/ITEM_Gem.ITEM_Gem"}}}}
            }}},
            {"ItemSetRolls", {{
                {"Table", "/Game/Data/DT_ItemSetRolls.DT_ItemSetRolls"}, {"Row", "ChestRoll"},
                {"MinAdditionalSetRolls", 1}, {"MaxAdditionalSetRolls", 3}
            }}}
        };
        const auto parsed = PS::LootDefinitions::Parse(doc, "TestMod", "loot/test.json");
        Require(parsed.LootTables.size() == 1 && parsed.EnemyLoot.size() == 1 && parsed.ItemSets.size() == 1 && parsed.ItemSetRolls.size() == 1, "Loot parsed");
        Rejects([&] {
            PS::LootDefinitions::Parse({{"LootTables", {{{"Table", "/Game/DT.DT"}, {"Row", "R"}, {"AddResources", {{{"Item", "/Game/I.I"}, {"MinAmount", 10}, {"MaxAmount", 2}}}}}}}}, "TestMod", "l.json");
        }, "MaxAmount < MinAmount");
    }

    // 5. Containers
    {
        const json doc = {{"NewContainers", {{"Honey", {{"Name", "Honey"}, {"FillColor", {1.0, 0.8, 0.1, 1.0}}}}}}};
        const auto parsed = PS::ContainerDefinitions::Parse(doc, "TestMod", "containers/test.json");
        Require(parsed.NewContainers.size() == 1 && parsed.NewContainers[0].Path == "/Game/RuneSchema/TestMod/Containers/CONT_Honey.CONT_Honey", "Container path");
    }

    // 6. Perks (standalone for vanilla skills across all 9 modules)
    {
        const json doc = {
            {"NewPerks", {{"MasterLumberjack", {
                {"Name", "Master Lumberjack"}, {"Description", "Logs weigh less and grant bonus yield."},
                {"Skill", "/Game/Skills/SKILL_Woodcutting.SKILL_Woodcutting"}, {"Level", 45},
                {"StatBuffs", {{{"GameplayEffectData", "/Game/GE/GE_Wood.GE_Wood_C"}, {"ModifierAmount", 15.0}}}},
                {"GameplayTags", {{"Replicated", {"Perk.Woodcutting.Master"}}}},
                {"WeightReductions", {{{"Tag", "Item.Resource.Log"}, {"Multiplier", 0.5}}}},
                {"Recipes", {"/Game/Recipes/RECIPE_Log.RECIPE_Log"}},
                {"BuildingPieces", {"/Game/Build/BP_Sawmill.BP_Sawmill"}}
            }}}}
        };
        const auto parsed = PS::PerkDefinitions::Parse(doc, "TestMod", "perks/test.json");
        Require(parsed.NewPerks.size() == 1 && parsed.NewPerks[0].Modules.StatBuffs.size() == 1 && parsed.NewPerks[0].Modules.WeightReductions.size() == 1, "Perks parsed");
    }

    // 7. WeaponEffects
    {
        const json doc = {
            {"NewEffects", {{"VenomOil", {
                {"Name", "Venom Oil"}, {"EffectCategory", "Physical"}, {"TimeLimitSeconds", 300.0},
                {"AdditiveDamageMultiplier", 0.25}, {"OnHitEffect", "/Game/GE/GE_Poison.GE_Poison_C"}
            }}}}
        };
        const auto parsed = PS::WeaponEffectDefinitions::Parse(doc, "TestMod", "weaponeffects/test.json");
        Require(parsed.NewEffects.size() == 1 && parsed.NewEffects[0].Fields.HasTimeLimit == true, "WeaponEffects parsed");
        Rejects([&] { PS::WeaponEffectDefinitions::Parse({{"NewEffects", {{"Bad", {{"Name", "X"}, {"EffectCategory", "Arcane"}}}}}}, "TestMod", "w.json"); }, "invalid EffectCategory");
    }

    // 8. Abilities
    {
        const json doc = {
            {"NewAbilities", {{"FireNova", {
                {"Template", "/Game/Abilities/DA_Fireball.DA_Fireball"},
                {"AbilityTag", "Ability.Spell.FireNova"},
                {"ModulePatches", {{{"ClassName", "Damage"}, {"Properties", {{"BaseDamage", 75.0}}}}}}
            }}}}
        };
        const auto parsed = PS::AbilityDefinitions::Parse(doc, "TestMod", "abilities/test.json");
        Require(parsed.NewAbilities.size() == 1 && parsed.NewAbilities[0].Fields.ModulePatches.size() == 1, "Abilities parsed");
    }

    // 9. Followers & AI
    {
        const auto fl = PS::FollowerDefinitions::Parse({{"NewFollowers", {{"SpiritWolf", {{"FollowerClass", "/Game/Pets/BP_Wolf.BP_Wolf_C"}, {"Lifetime", 120.0}, {"PowerLevel", 3}}}}}}, "TestMod", "followers/test.json");
        Require(fl.NewFollowers.size() == 1, "Followers parsed");
        const auto ai = PS::AIDefinitions::Parse({{"NewAI", {{"ElderDragon", {{"Template", "/Game/AI/DA_Dragon.DA_Dragon"}, {"AIName", "Elder Dragon"}, {"Archetype", "Aggressive"}, {"CombatStyle", "Ranged"}, {"IsBoss", true}, {"DamageMultiplier", 1.8}}}}}}, "TestMod", "ai/test.json");
        Require(ai.NewAI.size() == 1 && ai.NewAI[0].Fields.IsBoss == true, "AI parsed");
    }

    // 10. Weather, Difficulty, Notifications, Hooks
    {
        const auto w = PS::WeatherDefinitions::Parse({{"NewProfiles", {{"Monsoon", {{"Entries", {{{"WeatherType", "Rain_Storm"}, {"WeightedProbability", 80}, {"MinActiveMinutes", 10.0}}}}}}}}}, "TestMod", "weather/test.json");
        Require(w.NewProfiles.size() == 1, "Weather parsed");
        const auto d = PS::DifficultyDefinitions::Parse({{"NewSettings", {{"LootRate", {{"SettingName", "Loot Multiplier"}, {"SettingTag", "Difficulty.Custom.LootRate"}, {"PlayerAdjustable", "AllModes"}, {"PresetDefaults", {{"Normal", 1.0}, {"Hard", 0.75}}}}}}}}, "TestMod", "difficulty/test.json");
        Require(d.NewSettings.size() == 1, "Difficulty parsed");
        const auto n = PS::NotificationDefinitions::Parse({
            {"NewFTUE", {{"Welcome", {{"Type", "Basic"}, {"Title", "Welcome"}, {"Text", "Enjoy the mod!"}}}}},
            {"NewFixedText", {{"CustomMsgs", {{"TagToText", {{"Notification.Mod.Ready", "Mod Ready!"}}}}}}}
        }, "TestMod", "notifications/test.json");
        Require(n.NewFTUE.size() == 1 && n.NewFixedText.size() == 1, "Notifications parsed");
        const auto h = PS::HookDefinitions::Parse({
            {"NewPlayerHooks", {{"StarterMsg", {{"HookType", "TextNotifications"}, {"Notifications", {{{"Tag", "Notification.Mod.Start"}, {"Text", "Hello"}}}}}}}},
            {"NewWorldHooks", {{"BossSlain", {{"CanBeTriggeredMultipleTimes", false}}}}}
        }, "TestMod", "hooks/test.json");
        Require(h.NewPlayerHooks.size() == 1 && h.NewWorldHooks.size() == 1, "Hooks parsed");
    }

    // 11. Emotes, StatusEffects, Runecrafting
    {
        const auto e = PS::EmoteDefinitions::Parse({{"NewEmotes", {{"Salute", {{"DisplayName", "Salute"}, {"Montage", "/Game/Anims/AM_Salute.AM_Salute"}}}}}}, "TestMod", "emotes/test.json");
        Require(e.NewEmotes.size() == 1, "Emotes parsed");
        const auto se = PS::StatusEffectDefinitions::Parse({{"NewStatusEffects", {{"Frostbite", {{"EffectTag", "Status.Frostbite"}, {"EffectName", "Frostbite"}, {"ShowOnHUD", true}, {"Color1", {80, 180, 255, 255}}}}}}}, "TestMod", "statuseffects/test.json");
        Require(se.NewStatusEffects.size() == 1, "StatusEffects parsed");
        const auto rc = PS::RunecraftingDefinitions::Parse({{"Runecrafting", {{"/Game/RC/DA_RC.DA_RC", {{"XPMultiplierAttune", 1.5}, {"AddBonusXPMultipliers", {{"/Game/Recipes/R_Blood.R_Blood", 2.0}}}}}}}}, "TestMod", "runecrafting/test.json");
        Require(rc.Runecrafting.size() == 1, "Runecrafting parsed");
    }

    // 12. CookedPakRegistryManifest accepts all 7 new extended lanes
    {
        PS::CookedPakRegistryManifest::Reset();
        const json cooked = {
            {"NativeRegistries", {
                {"AIDataAssets", {"/TestMod/AI/DA_Boss.DA_Boss"}},
                {"DifficultySettings", {"/TestMod/Diff/DA_Setting.DA_Setting"}},
                {"Emotes", {"/TestMod/Emotes/DA_Wave.DA_Wave"}},
                {"Followers", {"/TestMod/Pets/DA_Pet.DA_Pet"}},
                {"Runecrafting", {"/TestMod/RC/DA_RC.DA_RC"}},
                {"StatusEffects", {"/TestMod/Status/DA_Chill.DA_Chill"}},
                {"WeatherProfiles", {"/TestMod/Weather/DA_Storm.DA_Storm"}}
            }}
        };
        const auto parsed = PS::CookedPakRegistryManifest::Parse(cooked, "TestMod", "registry/extended.json");
        Require(parsed.has_value() && parsed->Dropped.empty() && parsed->AssetLanes.size() == 7, "CookedPakRegistryManifest 7 extended lanes");
    }

    // 13. Regression contracts for dedicated server safety, map fields, world-init farming sync, AI GC pinning, and summary accuracy
    {
        const auto rawRoot = std::filesystem::path(__FILE__).parent_path().parent_path();
        const auto readSource = [&](const char* rel) {
            std::ifstream in(rawRoot / rel);
            Require(in.is_open(), ("Cannot open source contract file: " + std::string(rel)).c_str());
            std::ostringstream ss;
            ss << in.rdbuf();
            return ss.str();
        };
        const auto rb = readSource("plugins/RegionBridgeRuntime.cpp");
        Require(rb.find("IsInGameThreadRaw()") != std::string::npos, "RegionBridgeRuntime uses noexcept IsInGameThreadRaw()");
        Require(rb.find("IsInGameThread()") == std::string::npos, "RegionBridgeRuntime must not call throwing IsInGameThread()");

        const auto rt = readSource("include/Loader/ExtendedLoadersRuntime.h");
        Require(rt.find("RT::WriteMapField(obj, STR(\"VariantAINames\")") != std::string::npos, "VariantAINames uses WriteMapField");
        Require(rt.find("RT::WriteMapField(obj, STR(\"PresetDefaults\")") != std::string::npos, "PresetDefaults uses WriteMapField");
        Require(rt.find("RT::WriteMapField(obj, STR(\"TagToTextMap\")") != std::string::npos, "TagToTextMap uses WriteMapField");
        Require(rt.find("RT::WriteMapField(obj, STR(\"RecipeDataToBonusXPMultiplier\")") != std::string::npos, "RecipeDataToBonusXPMultiplier uses WriteMapField");
        Require(rt.find("RT::RootPatchedAsset(") != std::string::npos, "ExtendedLoadersRuntime roots patched assets against GC reload");
        Require(rt.find("RT::ResolveAIDataAsset(") != std::string::npos, "ExtendedLoadersRuntime resolves AI Blueprint CDO paths");
        Require(rt.find("CachedSettingTagToSettingData") != std::string::npos, "DifficultyDataSubsystem tag cache synced");
        Require(rt.find("PS::LoaderSummary(loader, total, c.Created, c.Patched, 0, c.Errors)") != std::string::npos, "Accurate post-execution LoaderSummary emitted");

        const auto loadersCpp = readSource("src/Loader/DragonWildsExtendedLoaders.cpp");
        Require(loadersCpp.find("PS::LoaderSummary(") == std::string::npos, "DragonWildsExtendedLoaders must not emit premature zero-error LoaderSummary");

        const auto reg = readSource("src/Misc/DragonWildsDataRegistrar.cpp");
        Require(reg.find("InstallFarmingTreatmentWorldHooks()") != std::string::npos, "DataRegistrar installs FarmingSubsystem world-load hooks");
        Require(reg.find("FarmingTreatmentsLoadMapPost") != std::string::npos, "DataRegistrar syncs NewCompost/NewWater on LoadMapPost");
        Require(reg.find("BuildDeferredNewPerks(") != std::string::npos, "DataRegistrar builds deferred standalone perks after NewSkills");
        Require(reg.find("EnrollCookedExtendedLanes(") != std::string::npos, "DataRegistrar enrolls all 7 cooked extended NativeRegistries lanes");

        const auto prayerRt = readSource("include/Loader/PrayerRuntime.h");
        Require(prayerRt.find("FScriptMapHelper mapHelper(mapProp") != std::string::npos, "PrayerRuntime WriteFormatArgumentsMap uses FScriptMapHelper");

        const auto propHelper = readSource("src/SDK/Helper/PropertyHelper.cpp");
        Require(propHelper.find("ScriptMapHelper.GetValuePtr(ScopedPair.GetData())) - ValueProperty->GetOffset_Internal()") != std::string::npos,
            "PropertyHelper map writer compensates ValueProperty offset");
        Require(propHelper.find("Value.is_string() && Struct->GetName() == STR(\"GameplayTag\")") != std::string::npos,
            "PropertyHelper accepts string shorthand for GameplayTag structs");

        const auto modLocal = readSource("src/Runtime/ModLocalServices.cpp");
        Require(modLocal.find("bool Drop(const std::string& plugin) noexcept") != std::string::npos
            && modLocal.find("if(!IsInGameThreadRaw()){try{state.Compute.Pause(plugin);}") != std::string::npos,
            "ModLocalServices::Drop noexcept uses IsInGameThreadRaw()");

        const auto dataRt = readSource("include/Loader/DataAssetRuntime.h");
        Require(dataRt.find("else if (!templateObj && !allowFresh)") != std::string::npos,
            "ConstructDataAsset must not leak random vanilla template fields when allowFresh is true");
        Require(rt.find("RegisterFarmingSettingsTreatments(") != std::string::npos
            && rt.find("CompostDataRef") != std::string::npos && rt.find("WaterDataRef") != std::string::npos,
            "Farming treatments update FarmingSettings CompostDataRef and WaterDataRef");
        Require(rt.find("EnrollDifficultySubsystemAssets(") != std::string::npos
            && rt.find("NetIdToData") != std::string::npos && rt.find("DataToNetIdMap") != std::string::npos,
            "DifficultyDataSubsystem enrollment includes deterministic NetIdToData and DataToNetIdMap");
        Require(propHelper.find("VendorCategoryText::Write(ValContainer, ValTextProp") != std::string::npos,
            "PropertyHelper map writer uses VendorCategoryText::Write for FText values");
    }

    std::cout << "PASS: all 16 extended loaders, schemas, layout, cooked lanes, and regression contracts verified.\n";
    return 0;
}
