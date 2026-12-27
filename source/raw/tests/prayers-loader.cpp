#include "Core/PrayerDefinitions.h"
#include "Core/SkillDefinitions.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/SaveCleanup.h"
#include "Core/SaveRegistrySnapshot.h"
#include "Core/RegistryEnrollment.h"
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using nlohmann::json;

void Require(bool ok, const std::string& msg) {
    if (!ok) throw std::runtime_error(msg);
}

void Rejects(auto&& fn, const std::string& label) {
    try {
        fn();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Expected rejection: " + label);
}

PS::SaveCleanup::RegistrySnapshot CertifiedPrayerRegistry() {
    PS::SaveCleanup::RegistrySnapshot reg;
    for (int i = 0; i < 11; ++i) reg.Prayers.insert("VANILLA_PRAYER_" + std::to_string(i));
    reg.PrayersComplete = true;
    reg.Gods.insert("VANILLA_GOD_SARADOMIN");
    reg.Gods.insert("VANILLA_GOD_ZAMORAK");
    reg.GodsComplete = true;
    return reg;
}
} // namespace

int main() try {
    PS::RegistryEnrollment::Reset();

    // 1. Valid NewGods + NewPrayers + Prayers + Gods parsing
    const json doc = {
        {"NewGods", {
            {"Zaros", {
                {"Name", "Zaros"},
                {"Icon", "/SoulSplitMod/UI/T_Zaros.T_Zaros"},
                {"UnlockQuestTag", "Quest.God.Zaros.Aligned"}
            }}
        }},
        {"NewPrayers", {
            {"SoulSplit", {
                {"Name", "Soul Split"},
                {"Description", "Siphons life from your foes on hit."},
                {"EffectsDescription", "Heals for {Heal}% of damage dealt."},
                {"EffectsDescriptionFormatArguments", {{"Heal", "10"}}},
                {"Icon", "/SoulSplitMod/UI/T_SoulSplit.T_SoulSplit"},
                {"PointsCost", 2},
                {"Order", 95},
                {"GameplayEffect", "/SoulSplitMod/GE/GE_SoulSplit.GE_SoulSplit_C"},
                {"AssociatedGod", ""},
                {"Unlock", {
                    {"Skill", "/Game/Gameplay/Character/Player/Skills/SKILL_Prayer.SKILL_Prayer"},
                    {"Level", 25},
                    {"Description", "Unlocks Soul Split in the Prayer Book."}
                }}
            }},
            {"ZarosFury", {
                {"Name", "Zaros Fury"},
                {"AssociatedGod", "/Game/RuneSchema/SoulSplitMod/Prayers/GOD_Zaros.GOD_Zaros"},
                {"PointsCost", 3},
                {"OwningPerk", "/SoulSplitMod/Perks/PERK_ZarosFury.PERK_ZarosFury"}
            }}
        }},
        {"Prayers", {
            {"/Game/Gameplay/Prayer/DA_Prayer_Melee.DA_Prayer_Melee", {
                {"PointsCost", 1},
                {"Order", 10}
            }}
        }},
        {"Gods", {
            {"/Game/Gameplay/Prayer/Gods/DA_God_Saradomin.DA_God_Saradomin", {
                {"Name", "Saradomin"}
            }}
        }}
    };

    const auto gods = PS::PrayerDefinitions::ParseNewGods(doc, "SoulSplitMod", "prayers/soulsplit.json");
    Require(gods.size() == 1, "Expected 1 NewGod");
    Require(gods[0].Path == "/Game/RuneSchema/SoulSplitMod/Prayers/GOD_Zaros.GOD_Zaros", "Unexpected NewGod path");
    Require(!gods[0].PersistenceID.empty() && gods[0].InternalName == "god_soulsplitmod_zaros", "Unexpected NewGod identity");

    const auto prayers = PS::PrayerDefinitions::ParseNewPrayers(doc, "SoulSplitMod", "prayers/soulsplit.json");
    Require(prayers.size() == 2, "Expected 2 NewPrayers");
    const auto* ss = prayers[0].Id == "SoulSplit" ? &prayers[0] : &prayers[1];
    Require(ss->Path == "/Game/RuneSchema/SoulSplitMod/Prayers/PRAYER_SoulSplit.PRAYER_SoulSplit", "Unexpected NewPrayer path");
    Require(ss->AssociatedGod.has_value() && ss->AssociatedGod->empty(), "Empty AssociatedGod must clear to BasicPrayer");
    Require(ss->Unlock.has_value() && ss->Unlock->Level == 25, "Unlock spec must parse");
    Require(ss->Unlock->PerkPath == "/Game/RuneSchema/SoulSplitMod/Prayers/PERK_Prayer_SoulSplit.PERK_Prayer_SoulSplit", "Unexpected unlock perk path");
    Require(ss->EffectsFormatArgs.at("Heal") == "10", "Format arguments must parse");

    const auto prayerPatches = PS::PrayerDefinitions::ParsePrayerPatches(doc, "SoulSplitMod", "prayers/soulsplit.json");
    Require(prayerPatches.size() == 1 && prayerPatches[0].PointsCost == 1 && prayerPatches[0].Order == 10, "Prayer patch must parse");
    const auto godPatches = PS::PrayerDefinitions::ParseGodPatches(doc, "SoulSplitMod", "prayers/soulsplit.json");
    Require(godPatches.size() == 1 && godPatches[0].Name == "Saradomin", "God patch must parse");

    // 2. Validation rejections
    Rejects([&] { PS::PrayerDefinitions::ParseNewPrayers(json::object(), "Mod", "p.json"); }, "empty prayers document");
    Rejects([&] {
        PS::PrayerDefinitions::ParseNewPrayers({{"NewPrayers", {{"Bad", {
            {"Name", "Bad"},
            {"OwningPerk", "/Mod/P.P"},
            {"Unlock", {{"Skill", "/Game/S.S"}, {"Level", 5}}}
        }}}}}, "Mod", "p.json");
    }, "OwningPerk + Unlock mutual exclusion");
    Rejects([&] {
        PS::PrayerDefinitions::ParseNewPrayers({{"NewPrayers", {{"BadCost", {
            {"Name", "BadCost"}, {"PointsCost", 999}
        }}}}}, "Mod", "p.json");
    }, "PointsCost above 100");
    Rejects([&] {
        PS::PrayerDefinitions::ParseNewPrayers({{"NewPrayers", {{"SelfTpl", {
            {"Name", "SelfTpl"}, {"Template", "/Game/RuneSchema/Mod/Prayers/PRAYER_Other.PRAYER_Other"}
        }}}}}, "Mod", "p.json");
    }, "Template pointing at NewPrayers path");

    // 3. SkillDefinitions NewSkills Perks[].Prayer support (SkillPerkModule_Prayer)
    const json skillDoc = {
        {"NewSkills", {
            {"Devotion", {
                {"Name", "Devotion"},
                {"Perks", json::array({
                    {
                        {"Id", "UnlockSoulSplit"},
                        {"Level", 10},
                        {"Name", "Soul Split"},
                        {"Prayer", "/Game/RuneSchema/SoulSplitMod/Prayers/PRAYER_SoulSplit.PRAYER_SoulSplit"}
                    }
                })}
            }}
        }}
    };
    const auto newSkills = PS::SkillDefinitions::ParseNewSkills(skillDoc, "SoulSplitMod", "skills/devotion.json");
    Require(newSkills.size() == 1 && newSkills[0].Perks.size() == 1
        && newSkills[0].Perks[0].Prayer == "/Game/RuneSchema/SoulSplitMod/Prayers/PRAYER_SoulSplit.PRAYER_SoulSplit",
        "SkillDefinitions must parse NewPerk.Prayer for SkillPerkModule_Prayer");

    // 4. CookedPakRegistryManifest Prayers & Gods lanes
    const json pakDoc = {
        {"NativeRegistries", {
            {"Prayers", json::array({"/SoulSplitMod/Prayers/DA_SoulSplit.DA_SoulSplit"})},
            {"Gods", json::array({"/SoulSplitMod/Prayers/DA_Zaros.DA_Zaros"})}
        }}
    };
    const auto parsedPak = PS::CookedPakRegistryManifest::Parse(pakDoc, "SoulSplitMod", "manifest.json");
    Require(parsedPak.has_value() && parsedPak->Dropped.empty() && parsedPak->AssetLanes.size() == 2,
        "CookedPakRegistryManifest must accept Prayers and Gods lanes without dropping them");

    // 5. SaveCleanup + RSSaves KeptProgress for PrayersUnlocked, EquippedPrayer, ActivePrayer (+ timer), SelectedPrayers, AlignedGod
    auto reg = CertifiedPrayerRegistry();
    Require(reg.CanClean(PS::RegistryEnrollment::IdentityKind::Prayer), "Certified prayer registry must be cleanable");
    Require(reg.CanClean(PS::RegistryEnrollment::IdentityKind::God), "Certified god registry must be cleanable");

    // Incomplete registry (<11 prayers) must refuse to prune prayers
    PS::SaveCleanup::RegistrySnapshot partial = reg;
    partial.Prayers.erase("VANILLA_PRAYER_10");
    Require(!partial.CanClean(PS::RegistryEnrollment::IdentityKind::Prayer), "Incomplete prayer registry (<11) must refuse cleanup");

    const json save = {
        {"GameProgress", {
            {"Progress", {
                {"PrayersUnlocked", json::array({"VANILLA_PRAYER_0", "MOD_SOUL_SPLIT"})}
            }},
            {"Prayer", {
                {"PrayerPoints", 2.5},
                {"EquippedPrayer", "MOD_SOUL_SPLIT"},
                {"ActivePrayer", "MOD_SOUL_SPLIT"},
                {"ActivePrayerRemainingTime", 42.5},
                {"SelectedPrayers", json::array({"VANILLA_PRAYER_0", "MOD_SOUL_SPLIT"})},
                {"AlignedGod", "MOD_GOD_ZAROS"},
                {"PrayerPointsRefillCooldownTimeLeft", 0}
            }}
        }}
    };

    // A failed declaration elsewhere must not leave an id behind that makes the game refuse the player state.
    PS::RegistryEnrollment::Reject("prayers:Other:/Game/X", "build failed", PS::RegistryEnrollment::IdentityKind::Prayer);
    PS::RegistryEnrollment::Reject("Other:registry.json", "dropped entry");
    const auto unhealthyPlan = PS::SaveCleanup::PlanAvailable(save, reg);
    const auto unhealthy = unhealthyPlan.Save.at("GameProgress");
    Require(unhealthy.at("Progress").at("PrayersUnlocked") == json::array({"VANILLA_PRAYER_0"})
        && unhealthy.at("Prayer").at("EquippedPrayer") == "", "An unrelated failed declaration must not keep unknown prayer ids");
    Require(!partial.CanClean(PS::RegistryEnrollment::IdentityKind::Prayer), "A partly read prayer map must still refuse cleanup");

    // Still unhealthy: an installed prayer that failed to build is only kept, and returns once it builds again.
    const auto unhealthyKept = PS::SaveCleanup::KeptProgressFrom({unhealthyPlan.Removed.begin(), unhealthyPlan.Removed.end()});
    const auto waiting = PS::SaveCleanup::RestoreKeptProgress(unhealthyPlan.Save, unhealthyKept, reg);
    Require(waiting.Save == unhealthyPlan.Save && waiting.Remaining.at("PrayersUnlocked") == json::array({"MOD_SOUL_SPLIT"}),
        "A prayer that failed to build must stay kept");
    // Live reads before cleanup: a partial read never drops a startup id, an empty read removes nothing.
    auto built = reg;
    built.Prayers.insert("MOD_SOUL_SPLIT");
    PS::SaveCleanup::PublishRegistry(built);
    (void)PS::SaveCleanup::IncludeVerifiedPrayers({"VANILLA_PRAYER_0"});
    const auto returned = PS::SaveCleanup::RestoreKeptProgress(unhealthyPlan.Save, unhealthyKept, *PS::SaveCleanup::ReadRegistry()).Save.at("GameProgress");
    Require(returned.at("Progress").at("PrayersUnlocked") == json::array({"VANILLA_PRAYER_0", "MOD_SOUL_SPLIT"})
        && returned.at("Prayer").at("EquippedPrayer") == "MOD_SOUL_SPLIT" && returned.at("Prayer").at("SelectedPrayers").size() == 2,
        "A prayer that builds again must return with its unlock, favorite and equipped slot");
    PS::SaveCleanup::PublishRegistry(reg);
    (void)PS::SaveCleanup::IncludeVerifiedPrayers({});
    Require(PS::SaveCleanup::PlanAvailable(save, *PS::SaveCleanup::ReadRegistry()).Save.at("GameProgress").at("Progress").at("PrayersUnlocked")
        == save.at("GameProgress").at("Progress").at("PrayersUnlocked"), "An empty live prayer read must remove no prayer id");
    PS::SaveCleanup::PublishRegistry({});
    PS::RegistryEnrollment::Reset();

    const auto cleaned = PS::SaveCleanup::PlanAvailable(save, reg);
    Require(cleaned.Removed.size() == 5, "Expected 5 removed prayer/god entries (unlocked, equipped, active, selected, aligned god)");
    const auto& gp = cleaned.Save.at("GameProgress");
    Require(gp.at("Progress").at("PrayersUnlocked") == json::array({"VANILLA_PRAYER_0"}), "PrayersUnlocked must drop only unknown prayer");
    Require(gp.at("Prayer").at("EquippedPrayer") == "", "EquippedPrayer must reset to empty string");
    Require(gp.at("Prayer").at("ActivePrayer") == "", "ActivePrayer must reset to empty string");
    Require(gp.at("Prayer").at("ActivePrayerRemainingTime") == 0, "ActivePrayerRemainingTime must reset to 0 when ActivePrayer is cleared");
    Require(gp.at("Prayer").at("SelectedPrayers") == json::array({"VANILLA_PRAYER_0"}), "SelectedPrayers must drop only unknown prayer");
    Require(gp.at("Prayer").at("AlignedGod") == "", "AlignedGod must reset to empty string");
    Require(gp.at("Prayer").at("PrayerPoints") == 2.5, "PrayerPoints must remain untouched");

    // 6. RSSaves KeptProgress preserves and restores PrayersUnlocked, EquippedPrayer, SelectedPrayers, AlignedGod when mod returns
    std::vector<json> removedVec(cleaned.Removed.begin(), cleaned.Removed.end());
    const auto kept = PS::SaveCleanup::KeptProgressFrom(removedVec);
    Require(kept.contains("PrayersUnlocked") && kept.contains("EquippedPrayer")
        && kept.contains("SelectedPrayers") && kept.contains("AlignedGod")
        && !kept.contains("ActivePrayer"),
        "KeptProgressFrom must keep permanent prayer/god state and omit transient ActivePrayer");

    // Before mod returns, RestoreKeptProgress keeps them in Remaining
    const auto stillMissing = PS::SaveCleanup::RestoreKeptProgress(cleaned.Save, kept, reg);
    Require(stillMissing.Remaining.contains("PrayersUnlocked") && stillMissing.Remaining.contains("AlignedGod"),
        "Unregistered prayers/gods must stay in Remaining");

    // Once mod returns, RestoreKeptProgress puts all 4 back cleanly
    reg.Prayers.insert("MOD_SOUL_SPLIT");
    reg.Gods.insert("MOD_GOD_ZAROS");
    const auto restored = PS::SaveCleanup::RestoreKeptProgress(cleaned.Save, kept, reg);
    Require(restored.Remaining.empty(), "All kept prayer/god progress must restore once registered");
    const auto& rgp = restored.Save.at("GameProgress");
    Require(rgp.at("Progress").at("PrayersUnlocked").size() == 2, "PrayersUnlocked must restore MOD_SOUL_SPLIT");
    Require(rgp.at("Prayer").at("EquippedPrayer") == "MOD_SOUL_SPLIT", "EquippedPrayer must restore when empty");
    Require(rgp.at("Prayer").at("SelectedPrayers").size() == 2, "SelectedPrayers must restore MOD_SOUL_SPLIT");
    Require(rgp.at("Prayer").at("AlignedGod") == "MOD_GOD_ZAROS", "AlignedGod must restore when empty");

    std::cout << "prayers-loader: all Prayer/God definition, perk, manifest, cleanup, and RSSaves restore checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
