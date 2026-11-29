// Equipment AmmoFamilies: parsing, the per-weapon decision, the equipment document key and the schema.
#include "Loader/EquipmentRules.h"
#include "Generator/LoaderSchemas.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#undef assert
#define assert(expression) do { if(!(expression)) throw std::runtime_error("Assertion failed: " #expression); } while(false)
using namespace DragonWilds;
using nlohmann::json;
namespace A = AmmoFamilyRules;

static std::string Read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    std::ostringstream text; text << in.rdbuf(); return text.str();
}

int main(int argc, char** argv) try {
    const std::string pistol = "/Game/Mods/AdditionalWeapons/Flintlocks/Pistol/ITEM_FlintlockPistol.ITEM_FlintlockPistol";
    const std::string rifle = "/Game/Mods/AdditionalWeapons/Flintlocks/Rifle/Gameplay/ITEM_Rifle.ITEM_Rifle";
    const std::string tag = "Item.Equipment.Ammo.BallBearing";

    // Decision: only empty ranged weapons get a default; listed weapons require their family.
    assert(A::SlotFromEnumName("EHeldEquipmentAmmoType::Arrows") == A::Slot::Arrows);
    assert(A::SlotFromEnumName("CrossbowBolts") == A::Slot::CrossbowBolts);
    assert(A::SlotFromEnumName("EHeldEquipmentAmmoType::Runes") == A::Slot::Other);
    assert(A::SlotFromEnumName("EHeldEquipmentAmmoType::FishingBait") == A::Slot::Other);
    assert(A::Decide(A::Slot::Arrows, "None", nullptr) == "Item.Equipment.Ammo.Arrow");
    assert(A::Decide(A::Slot::Arrows, "", nullptr) == "Item.Equipment.Ammo.Arrow");
    assert(A::Decide(A::Slot::CrossbowBolts, "None", nullptr) == "Item.Equipment.Ammo.Bolt");
    assert(!A::Decide(A::Slot::CrossbowBolts, "Item.Equipment.Ammo.Bolt.Bone", nullptr));  // author's choice kept
    assert(!A::Decide(A::Slot::Other, "None", nullptr));                                   // runes, bait, melee untouched
    assert(!A::Decide(A::Slot::Arrows, "Item.Equipment.Ammo.Arrow", nullptr));             // already set: idempotent
    assert(A::Decide(A::Slot::CrossbowBolts, "None", &tag) == tag);
    assert(A::Decide(A::Slot::CrossbowBolts, "Item.Equipment.Ammo.Bolt", &tag) == tag);
    assert(!A::Decide(A::Slot::CrossbowBolts, tag, &tag));

    // Through the equipment document, merged across documents.
    EquipmentRules::Rules rules;
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"BallBearing", {{"Tag", tag}, {"Weapons", {pistol}}}}}}});
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"BallBearing", {{"Tag", tag}, {"Weapons", {rifle, pistol}}}}}}});
    EquipmentRules::Merge(rules, {{"AmmoFamilies", {{"Shells", {{"Tag", "Item.Equipment.Ammo.Shell.Lead"}}}}}});
    assert(rules.ammo.size() == 2 && rules.ammo.at("BallBearing").weapons.size() == 2);
    assert(rules.ammo.at("Shells").weapons.empty());
    const auto listed = A::ListedWeapons(rules.ammo);
    assert(listed.size() == 2 && listed.at(rifle) == tag);

    const auto rejects = [&](const json& document) {
        const auto before = rules.ammo;
        bool rejected = false;
        try { EquipmentRules::Merge(rules, document); } catch (const std::exception&) { rejected = true; }
        assert(rejected && rules.ammo == before);
    };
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
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"Weapons", {"ITEM_Rifle"}}}}}}});
    rejects({{"AmmoFamilies", {{"X", {{"Tag", "Item.Equipment.Ammo.X"}, {"Weapons", {"/Game/Weapons/*.ITEM"}}}}}}});
    rejects({{"AmmoFamilies", {{"bad id!", {{"Tag", "Item.Equipment.Ammo.X"}}}}}});
    rejects({{"AmmoFamilies", {{"BallBearing", {{"Tag", "Item.Equipment.Ammo.Other"}}}}}});  // same Id, other tag
    rejects({{"AmmoFamilies", {{"Other", {{"Tag", "Item.Equipment.Ammo.Other"}, {"Weapons", {rifle}}}}}}}); // one weapon, two tags
    json many = json::object();
    for (int i = 0; i < 33; ++i) many["F" + std::to_string(i)] = {{"Tag", "Item.Equipment.Ammo.F" + std::to_string(i)}};
    rejects({{"AmmoFamilies", many}});
    json weapons = json::array();
    for (int i = 0; i < 257; ++i) weapons.push_back("/Game/W" + std::to_string(i) + ".W" + std::to_string(i));
    rejects({{"AmmoFamilies", {{"Wide", {{"Tag", "Item.Equipment.Ammo.Wide"}, {"Weapons", weapons}}}}}});
    // A document that fails in another section leaves ammo families untouched.
    rejects({{"AmmoFamilies", {{"Late", {{"Tag", "Item.Equipment.Ammo.Late"}}}}}, {"UnknownSpell", true}});

    // Schema: the key exists and rejects native families.
    const auto schemas = PS::JsonSchemaGenerator::LoaderSchemas();
    const auto& family = schemas.at("equipment").at("properties").at("AmmoFamilies");
    assert(family.at("maxProperties") == 32);
    const auto pattern = family.at("additionalProperties").at("properties").at("Tag").at("pattern").get<std::string>();
    assert(pattern.find("(?!(?:Arrow|Bolt|Bait)") != std::string::npos);

    // Runtime wiring (source text): applied once at GameInstanceInit, late weapons covered on spawn, empty rules are a no-op.
    if (argc >= 3) {
        const auto loader = Read(argv[1]);
        const auto runtime = Read(argv[2]);
        assert(loader.find("phase == EEngineLifecyclePhase::GameInstanceInit && m_finalized && !m_ammoApplied") != std::string::npos);
        assert(loader.find("InitializeEquipmentAmmoFamilies(std::move(m_rules.ammo))") != std::string::npos);
        assert(loader.find("ShutdownEquipmentAmmoFamilies();") != std::string::npos);
        assert(runtime.find("if (rules.empty()) return status;") != std::string::npos);
        assert(runtime.find("{TEXT(\"ReceiveBeginPlay\"), TEXT(\"OnInventoryChanged\"), TEXT(\"OnExternalAmmoChanged\")}") != std::string::npos);
        assert(runtime.find("source->IsA(HeldEquipmentActorClass)") != std::string::npos);
        assert(runtime.find("GetObjectsOfClass(HeldEquipmentDataClass, loaded, true)") != std::string::npos);
        assert(runtime.find("GetName() != STR(\"EHeldEquipmentAmmoType\")") != std::string::npos);
    } else throw std::runtime_error("expected the equipment loader and ammo module sources");

    std::cout << "Ammo family rules, schema and runtime wiring checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
