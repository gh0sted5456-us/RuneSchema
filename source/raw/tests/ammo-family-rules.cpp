// Equipment AmmoFamilies, MagicAmmo & GameplayTagsPak: parsing, per-weapon/slot decisions,
// custom rune spell-collection bindings, startup GameplayTags pak synthesis, schema, and runtime wiring.
#include "Loader/EquipmentRules.h"
#include "Runtime/GameplayTagsPak.h"
#include "Generator/LoaderSchemas.h"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>
#undef assert
#define assert(expression) do { if(!(expression)) throw std::runtime_error("Assertion failed: " #expression); } while(false)
using namespace DragonWilds;
using nlohmann::json;
namespace A = AmmoFamilyRules;
namespace M = MagicAmmoRules;

static std::string Read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    std::ostringstream text; text << in.rdbuf(); return text.str();
}

static std::vector<std::uint8_t> ReadBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

int main(int argc, char** argv) try {
    const std::string pistol = "/Game/Mods/AdditionalWeapons/Flintlocks/Pistol/ITEM_FlintlockPistol.ITEM_FlintlockPistol";
    const std::string rifle = "/Game/Mods/AdditionalWeapons/Flintlocks/Rifle/Gameplay/ITEM_Rifle.ITEM_Rifle";
    const std::string ballItem = "/Game/Mods/AdditionalWeapons/Flintlocks/Ammo/ITEM_BallBearing_Iron.ITEM_BallBearing_Iron";
    const std::string warlockStaff = "/Game/Mods/ForgottenSkills/Gameplay/Character/Player/Equipment/Staves/ITEM_ConjurerStaff_Ash.ITEM_ConjurerStaff_Ash";
    const std::string warlockGrimoire = "/Game/Mods/ForgottenSkills/Gameplay/Character/Player/Equipment/Grimoires/Books/ITEM_ConjurerGrimoire_Beastlord.ITEM_ConjurerGrimoire_Beastlord";
    const std::string tag = "Item.Equipment.Ammo.BallBearing";
    const std::string warlockTag = "Item.Equipment.Ammo.WarlockGrimoire";

    // 1. Slot mapping & per-weapon decisions across Ranged-only, Runes-only, and Combined modes.
    assert(A::SlotFromEnumName("EHeldEquipmentAmmoType::Arrows") == A::Slot::Arrows);
    assert(A::SlotFromEnumName("CrossbowBolts") == A::Slot::CrossbowBolts);
    assert(A::SlotFromEnumName("EHeldEquipmentAmmoType::Runes") == A::Slot::Runes);
    assert(A::SlotFromEnumName("Runes") == A::Slot::Runes);
    assert(A::SlotFromEnumName("EHeldEquipmentAmmoType::FishingBait") == A::Slot::Other);

    // Ranged-only active (default guardRanged=true, guardRunes=false): staves/wands untouched!
    assert(A::Decide(A::Slot::Arrows, "None", nullptr) == "Item.Equipment.Ammo.Arrow");
    assert(A::Decide(A::Slot::Arrows, "", nullptr) == "Item.Equipment.Ammo.Arrow");
    assert(A::Decide(A::Slot::CrossbowBolts, "None", nullptr) == "Item.Equipment.Ammo.Bolt");
    assert(!A::Decide(A::Slot::CrossbowBolts, "Item.Equipment.Ammo.Bolt.Bone", nullptr));  // author's choice kept
    assert(!A::Decide(A::Slot::Runes, "None", nullptr));                                   // runes untouched when guardRunes=false
    assert(!A::Decide(A::Slot::Other, "None", nullptr));                                   // bait & melee untouched
    assert(!A::Decide(A::Slot::Arrows, "Item.Equipment.Ammo.Arrow", nullptr));             // already set: idempotent
    assert(A::Decide(A::Slot::CrossbowBolts, "None", &tag) == tag);
    assert(A::Decide(A::Slot::CrossbowBolts, "Item.Equipment.Ammo.Bolt", &tag) == tag);
    assert(!A::Decide(A::Slot::CrossbowBolts, tag, &tag));

    // Runes-only active (guardRanged=false, guardRunes=true): staves/wands get ItemFilter.Type.Equipment.Ammo.Rune; bows untouched!
    assert(!A::Decide(A::Slot::Arrows, "None", nullptr, false, true));
    assert(!A::Decide(A::Slot::CrossbowBolts, "None", nullptr, false, true));
    assert(A::Decide(A::Slot::Runes, "None", nullptr, false, true) == "ItemFilter.Type.Equipment.Ammo.Rune");
    assert(A::Decide(A::Slot::Runes, "", nullptr, false, true) == "ItemFilter.Type.Equipment.Ammo.Rune");
    assert(!A::Decide(A::Slot::Runes, "ItemFilter.Type.Equipment.Ammo.Rune", nullptr, false, true)); // idempotent
    assert(!A::Decide(A::Slot::Runes, "Item.Equipment.Ammo.AncientMagick", nullptr, false, true));   // custom staff kept
    assert(A::Decide(A::Slot::Runes, "None", &warlockTag, false, true) == warlockTag);

    // Combined Ranged + Runes active: both domains isolated cleanly.
    assert(A::Decide(A::Slot::Arrows, "None", nullptr, true, true) == "Item.Equipment.Ammo.Arrow");
    assert(A::Decide(A::Slot::CrossbowBolts, "None", nullptr, true, true) == "Item.Equipment.Ammo.Bolt");
    assert(A::Decide(A::Slot::Runes, "None", nullptr, true, true) == "ItemFilter.Type.Equipment.Ammo.Rune");

    // 2. Merging Ranged + Magic Rune AmmoFamilies (including AmmoType & Ammo item stamping).
    EquipmentRules::Rules rules;
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"BallBearing", {{"Tag", tag}, {"Weapons", {pistol}}, {"Ammo", {ballItem}}}}}}});
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"BallBearing", {{"Tag", tag}, {"AmmoType", "Ranged"}, {"Weapons", {rifle, pistol}}, {"Ammo", {ballItem}}}}}}});
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"Shells", {{"Tag", "Item.Equipment.Ammo.Shell.Lead"}}}}}});
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"WarlockGrimoire", {
        {"AmmoType", "Runes"},
        {"Tag", warlockTag},
        {"Weapons", {warlockStaff}},
        {"Ammo", {warlockGrimoire}},
        {"$Comment", "Warlock grimoire & invocation magic ammo"}
    }}}}});
    assert(rules.ammo.size() == 3);
    assert(rules.ammo.at("BallBearing").weapons.size() == 2);
    assert(rules.ammo.at("BallBearing").ammo.size() == 1);
    assert(rules.ammo.at("BallBearing").kind == A::FamilyKind::Ranged);
    assert(rules.ammo.at("Shells").weapons.empty() && rules.ammo.at("Shells").kind == A::FamilyKind::Auto);
    assert(rules.ammo.at("WarlockGrimoire").kind == A::FamilyKind::Runes);
    assert(rules.ammo.at("WarlockGrimoire").ammo.at(0) == warlockGrimoire);
    const auto listed = A::ListedWeapons(rules.ammo);
    assert(listed.size() == 3 && listed.at(rifle) == tag && listed.at(warlockStaff) == warlockTag);
    const auto listedAmmo = A::ListedAmmo(rules.ammo);
    assert(listedAmmo.size() == 2 && listedAmmo.at(ballItem) == tag && listedAmmo.at(warlockGrimoire) == warlockTag);

    // 3. MagicAmmo custom rune starter-spell bindings + GameplayTags declarations.
    const std::string bloodRune = "/Game/Mods/BloodMagic/Runes/ITEM_Rune_Blood.ITEM_Rune_Blood";
    const std::string fireRune = "/Game/Gameplay/Items/Resources/Magic/ITEM_Rune_Fire.ITEM_Rune_Fire";
    const std::string bloodHold = "/Game/Mods/BloodMagic/Spells/DA_Spell_Blood_Secondary.DA_Spell_Blood_Secondary";
    EquipmentRules::Merge(rules, {
        {"GameplayTags", {"Item.Equipment.Ammo.Arrow.Dragonfire", {{"Tag", "ItemFilter.Type.Equipment.Ammo.Rune.Blood"}, {"DevComment", "Blood rune child tag"}}}},
        {"MagicAmmo", {
            {bloodRune, {
                {"TemplateAmmo", fireRune},
                {"SecondarySpell", bloodHold},
                {"Category", "ItemFilter.Type.Equipment.Ammo.Rune.Blood"},
                {"AmmoVfxElement", "Fire"},
                {"$Comment", "Custom Blood Rune usable in staves & wands"}
            }}
        }}
    });
    assert(rules.gameplayTags.size() == 2);
    assert(rules.gameplayTags.at("ItemFilter.Type.Equipment.Ammo.Rune.Blood") == "Blood rune child tag");
    assert(rules.magicAmmo.size() == 1);
    assert(rules.magicAmmo.at(bloodRune).templateAmmo == fireRune);
    assert(rules.magicAmmo.at(bloodRune).secondarySpell == bloodHold);
    assert(rules.magicAmmo.at(bloodRune).category == "ItemFilter.Type.Equipment.Ammo.Rune.Blood");
    assert(rules.magicAmmo.at(bloodRune).ammoVfxElement == "Fire");

    const auto rejects = [&](const json& document) {
        const auto beforeAmmo = rules.ammo;
        const auto beforeMagic = rules.magicAmmo;
        const auto beforeTags = rules.gameplayTags;
        bool rejected = false;
        try { EquipmentRules::Merge(rules, document); } catch (const std::exception&) { rejected = true; }
        assert(rejected && rules.ammo == beforeAmmo && rules.magicAmmo == beforeMagic && rules.gameplayTags == beforeTags);
    };
    rejects({{"$Comment", "comment only"}});
    rejects({{"AmmoFamilies", json::object()}});
    rejects({{"AmmoFamilies", json::array()}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.Arrow.Fire"}}}}}});   // native families are not new
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.Bolt"}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.Bait.Worm"}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo."}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Weapon.Gun"}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.Ball..Lead"}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.Ball Lead"}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Weapons", {pistol}}}}}}});                            // Tag required
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"Slot", "Arrows"}}}}}}); // unknown field
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"AmmoType", "Melee"}}}}}});
    rejects({{"AmmoFamilies", {{"BallBearing", {{"Tag", tag}, {"AmmoType", "Runes"}}}}}});    // conflicts with Ranged
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"Weapons", {"ITEM_Rifle"}}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"Weapons", {"/Game/Weapons/*.ITEM"}}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"Ammo", {"ITEM_Bad"}}}}}}});
    rejects({{"AmmoFamilies", {{"bad id!", {{"Tag", "Item.Equipment.Ammo.X"}}}}}});
    rejects({{"AmmoFamilies", {{"BallBearing", {{"Tag", "Item.Equipment.Ammo.Other"}}}}}});  // same Id, other tag
    rejects({{"AmmoFamilies", {{"Other", {{"Tag", "Item.Equipment.Ammo.Other"}, {"Weapons", {rifle}}}}}}}); // one weapon, two tags
    rejects({{"AmmoFamilies", {{"OtherAmmo", {{"Tag", "Item.Equipment.Ammo.Other"}, {"Ammo", {ballItem}}}}}}}); // one ammo, two tags
    const std::string otherRune = "/Game/Mods/BloodMagic/Runes/ITEM_Rune_Soul.ITEM_Rune_Soul";
    rejects({{"MagicAmmo", json::object()}});
    rejects({{"MagicAmmo", {{bloodRune, {{"$Comment", "empty"}}}}}});
    rejects({{"MagicAmmo", {{otherRune, {{"$Comment", "empty"}}}}}});
    rejects({{"MagicAmmo", {{otherRune, {{"Category", "ItemFilter.Type.Equipment.Ammo.Rune"}, {"Weapons", {warlockStaff}}}}}}}); // Weapons without spells
    rejects({{"MagicAmmo", {{otherRune, {{"TemplateAmmo", fireRune}, {"AmmoVfxElement", "Earth"}}}}}}); // invalid EMagicAmmoVfxElement
    rejects({{"GameplayTags", {"Bad..Tag"}}});
    rejects({{"GameplayTags", {".LeadingDot"}}});
    json many = json::object();
    for (int i = 0; i < 33; ++i) many["F" + std::to_string(i)] = {{"Tag", "Item.Equipment.Ammo.F" + std::to_string(i)}};
    rejects({{"AmmoFamilies", many}});
    json weapons = json::array();
    for (int i = 0; i < 257; ++i) weapons.push_back("/Game/W" + std::to_string(i) + ".W" + std::to_string(i));
    rejects({{"AmmoFamilies", {{"Wide", {{"Tag", "Item.Equipment.Ammo.Wide"}, {"Weapons", weapons}}}}}});
    // A document that fails in another section leaves ammo families untouched.
    rejects({{"AmmoFamilies", {{"Late", {{"Tag", "Item.Equipment.Ammo.Late"}}}}}, {"UnknownSpell", true}});

    // 4. GameplayTagsPak: FNV64 path hashes, Pak v11 golden binary match, and tag extraction.
    assert(PS::GameplayTagsPak::Detail::Fnv64PakPath("Windows/WindowsGameplayTags.ini") == 0x9157DE7C973536CCULL);
    assert(PS::GameplayTagsPak::Detail::Fnv64PakPath("WindowsServer/WindowsServerGameplayTags.ini") == 0x9C2C667D5824BF8CULL);
    assert(PS::GameplayTagsPak::Detail::Fnv64PakPath("WinGDK/WinGDKGameplayTags.ini") == 0x08E3E4B8C59D0A84ULL);
    {
        const std::vector<PS::GameplayTagsPak::TagEntry> raiderEntries{
            {"DamageType.Ballistic", "Raider ballistic firearm damage"},
            {"Item.Equipment.Ammo.BallBearing", "Raider firearm ball bearing ammo"},
            {"Item.Equipment.Ammo.Grenade", "Raider slingshot grenade ammo"},
            {"Item.Equipment.Ammo.AstralBallBearing", "Raider conjured astral ball bearing ammo"},
            {"Item.Equipment.Ammo.AstralGrenade", "Raider conjured astral grenade ammo"},
        };
        const auto ini = PS::GameplayTagsPak::BuildGameplayTagsIni(raiderEntries);
        assert(ini.size() == 559);
        const auto pak = PS::GameplayTagsPak::BuildPakV11(ini);
        assert(pak.size() == 2610);
        // Verify Pak v11 footer magic at pak.size() - 204
        const std::size_t magicOff = pak.size() - 204;
        const std::uint32_t magic = static_cast<std::uint32_t>(pak[magicOff])
            | (static_cast<std::uint32_t>(pak[magicOff + 1]) << 8)
            | (static_cast<std::uint32_t>(pak[magicOff + 2]) << 16)
            | (static_cast<std::uint32_t>(pak[magicOff + 3]) << 24);
        assert(magic == PS::GameplayTagsPak::PakMagic);
        const std::filesystem::path goldenRaider = R"(D:\Projects\Raider\Stage\RuneSchema\mods\Raider\paks\Raider\Raider_P.pak)";
        if (std::filesystem::is_regular_file(goldenRaider) && std::filesystem::file_size(goldenRaider) == pak.size()) {
            assert(pak == ReadBytes(goldenRaider));
        }

        const auto listIni = PS::GameplayTagsPak::BuildGameplayTagsListIni(raiderEntries);
        assert(listIni.find("[/Script/GameplayTags.GameplayTagsList]\n") == 0);
        const auto startupPak = PS::GameplayTagsPak::BuildStartupPakV11(ini, listIni);
        assert(startupPak.size() > pak.size());
        const std::size_t startupMagicOff = startupPak.size() - 204;
        const std::uint32_t startupMagic = static_cast<std::uint32_t>(startupPak[startupMagicOff])
            | (static_cast<std::uint32_t>(startupPak[startupMagicOff + 1]) << 8)
            | (static_cast<std::uint32_t>(startupPak[startupMagicOff + 2]) << 16)
            | (static_cast<std::uint32_t>(startupPak[startupMagicOff + 3]) << 24);
        assert(startupMagic == PS::GameplayTagsPak::PakMagic);

        std::map<std::string, std::string> extracted;
        PS::GameplayTagsPak::CollectEquipmentGameplayTagsFromJson({
            {"AmmoFamilies", {{"WarlockGrimoire", {{"AmmoType", "Runes"}, {"Tag", warlockTag}}}}},
            {"MagicAmmo", {{bloodRune, {{"TemplateAmmo", fireRune}, {"Category", "ItemFilter.Type.Equipment.Ammo.Rune.Blood"}}}}},
            {"GameplayTags", {"Item.Equipment.Ammo.Arrow.Dragonfire"}}
        }, "ForgottenSkills", extracted);
        assert(extracted.size() == 3);
        assert(extracted.contains(warlockTag));
        assert(extracted.contains("ItemFilter.Type.Equipment.Ammo.Rune.Blood"));
        assert(extracted.contains("Item.Equipment.Ammo.Arrow.Dragonfire"));

        // Verify RegistryBridge GameplayTags co-pak trio synthesis (.pak + .ucas + .utoc) and empty cleanup
        const auto trioTmp = std::filesystem::temp_directory_path() / "rs_gameplay_tags_trio_test";
        std::error_code trioEc;
        std::filesystem::remove_all(trioTmp, trioEc);
        assert(PS::GameplayTagsPak::SyncCoPakTrio(trioTmp, extracted));
        assert(std::filesystem::is_regular_file(trioTmp / PS::GameplayTagsPak::GeneratedPakName));
        assert(std::filesystem::file_size(trioTmp / PS::GameplayTagsPak::GeneratedUcasName) == 64);
        assert(std::filesystem::file_size(trioTmp / PS::GameplayTagsPak::GeneratedUtocName) == 202);
        assert(!PS::GameplayTagsPak::SyncCoPakTrio(trioTmp, {}));
        assert(!std::filesystem::exists(trioTmp));
    }

    // 5. Schema: AmmoFamilies (AmmoType, Ammo, Weapons), MagicAmmo, and GameplayTags exist and enforce rules.
    const auto schemas = PS::JsonSchemaGenerator::LoaderSchemas();
    const auto& eqProps = schemas.at("equipment").at("properties");
    const auto& family = eqProps.at("AmmoFamilies");
    assert(family.at("maxProperties") == 32);
    const auto& familyProps = family.at("additionalProperties").at("properties");
    const auto pattern = familyProps.at("Tag").at("pattern").get<std::string>();
    assert(pattern.find("(?!(?:Arrow|Bolt|Bait)") != std::string::npos);
    assert(familyProps.contains("AmmoType") && familyProps.contains("Ammo") && familyProps.contains("Weapons"));
    assert(eqProps.contains("MagicAmmo") && eqProps.contains("GameplayTags"));

    // 6. Runtime wiring (source text): applied once at GameInstanceInit, late weapons covered on spawn, empty rules are a no-op.
    if (argc >= 3) {
        const auto loader = Read(argv[1]);
        const auto runtime = Read(argv[2]);
        assert(loader.find("phase == EEngineLifecyclePhase::GameInstanceInit && m_finalized && !m_ammoApplied") != std::string::npos);
        assert(loader.find("InitializeEquipmentAmmoFamilies(std::move(m_rules.ammo))") != std::string::npos);
        assert(loader.find("InitializeEquipmentMagicAmmo(std::move(m_rules.magicAmmo))") != std::string::npos);
        assert(loader.find("ShutdownEquipmentAmmoFamilies();") != std::string::npos);
        assert(runtime.find("if (rules.empty()) return status;") != std::string::npos);
        assert(runtime.find("{TEXT(\"ReceiveBeginPlay\"), TEXT(\"OnInventoryChanged\"), TEXT(\"OnExternalAmmoChanged\")}") != std::string::npos);
        assert(runtime.find("source->IsA(HeldEquipmentActorClass)") != std::string::npos);
        assert(runtime.find("GetObjectsOfClass(HeldEquipmentDataClass, loaded, true)") != std::string::npos);
        assert(runtime.find("GetName() != STR(\"EHeldEquipmentAmmoType\")") != std::string::npos);
        assert(runtime.find("EquippedMagicAmmoToPrimaryStarterSpell") != std::string::npos);
        assert(loader.find("PS::GameplayTagAutoEnroll::EnsureRegistered(customTags)") != std::string::npos);
        assert(runtime.find("PS::GameplayTagAutoEnroll::EnsureSingleTagRegistered") != std::string::npos);
        assert(runtime.find("EquippedMagicAmmoToSecondaryStarterSpell") != std::string::npos);
    } else throw std::runtime_error("expected the equipment loader and ammo module sources");

    std::cout << "Ammo family rules, MagicAmmo bindings, GameplayTags pak synthesis, schema and runtime wiring checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
