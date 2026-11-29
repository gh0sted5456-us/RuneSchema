#include "Loader/EquipmentAmmoFamilies.h"
#include "Runtime/ProcessEventDispatch.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "Unreal/UObject.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FStructProperty.hpp"
#include "Unreal/Property/FObjectProperty.hpp"
#include "Helpers/Casting.hpp"
#include "Helpers/String.hpp"
#include "Utility/Logging.h"
#include <mutex>

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
namespace {
std::mutex Gate;
std::map<std::string, std::string> Listed;      // weapon path -> family tag
PS::ProcessEventDispatch::Route SpawnRoute;
UClass* HeldEquipmentDataClass{};
UClass* HeldEquipmentActorClass{};

struct WeaponFields {
    FProperty* ammoType{};
    FProperty* required{};
};

// RequiredAmmoCategory must be a GameplayTag (one FName); AmmoType must be the EHeldEquipmentAmmoType enum.
std::optional<WeaponFields> Fields(UObject* weapon) {
    auto* cls = weapon ? weapon->GetClassPrivate() : nullptr;
    if (!cls) return std::nullopt;
    WeaponFields fields{PropertyHelper::GetPropertyByName(cls, TEXT("AmmoType")),
                        PropertyHelper::GetPropertyByName(cls, TEXT("RequiredAmmoCategory"))};
    auto* tag = CastField<FStructProperty>(fields.required);
    if (!fields.ammoType || !tag || !tag->GetStruct().Get() || tag->GetStruct()->GetName() != STR("GameplayTag")
        || tag->GetElementSize() != static_cast<int32>(sizeof(FName)) || tag->GetArrayDim() != 1)
        return std::nullopt;
    return fields;
}

AmmoFamilyRules::Slot SlotOf(UObject* weapon, FProperty* field) {
    UEnum* enumeration{};
    int64 value{};
    if (auto* p = CastField<FEnumProperty>(field); p && p->GetUnderlyingProperty()) {
        enumeration = p->GetEnum();
        value = p->GetUnderlyingProperty()->GetSignedIntPropertyValue(p->ContainerPtrToValuePtr<void>(weapon));
    } else if (auto* p = CastField<FByteProperty>(field)) {
        enumeration = p->GetEnum().Get();
        value = p->GetUnsignedIntPropertyValue(p->ContainerPtrToValuePtr<void>(weapon));
    }
    if (!enumeration || enumeration->GetName() != STR("EHeldEquipmentAmmoType")) return AmmoFamilyRules::Slot::Other;
    return AmmoFamilyRules::SlotFromEnumName(to_string(enumeration->GetNameByValue(value).ToString()));
}

enum class Outcome { Unchanged, Written, Unsupported };

// Decides and, when needed, writes RequiredAmmoCategory. The caller holds Gate.
Outcome Apply(UObject* weapon, const std::string* listedTag) {
    const auto fields = Fields(weapon);
    if (!fields) return Outcome::Unsupported;
    auto* tag = fields->required->ContainerPtrToValuePtr<FName>(weapon);
    const auto current = to_string(tag->ToString());
    const auto decision = AmmoFamilyRules::Decide(SlotOf(weapon, fields->ammoType), current, listedTag);
    if (!decision) return Outcome::Unchanged;
    const auto wide = to_generic_string(*decision);
    *tag = FName(wide.c_str(), FNAME_Add);
    PS::Log<LogLevel::Verbose>(STR("[equipment.ammo-families] {} requires {} (was {}).\n"),
        weapon->GetPathName(), wide, to_generic_string(AmmoFamilyRules::IsEmptyTag(current) ? std::string("none") : current));
    return Outcome::Written;
}

// Start-up scan or a spawning held actor. Deciding again is harmless: a weapon already set is left alone.
bool Visit(UObject* weapon) {
    if (!weapon || weapon->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
        return false;
    const auto path = to_string(weapon->GetPathName());
    const auto listed = Listed.find(path);
    return Apply(weapon, listed == Listed.end() ? nullptr : &listed->second) == Outcome::Written;
}

UObject* Resolve(const std::string& path) {
    const auto wide = to_generic_string(path);
    if (auto* object = UECustom::UObjectGlobals::StaticFindObject(nullptr, nullptr, wide.c_str(), false)) return object;
    UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(wide)};
    return UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
}

UObject* HeldData(UObject* actor) {
    auto* field = CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(actor->GetClassPrivate(), TEXT("HeldEquipmentData")));
    if (!field || field->GetElementSize() != static_cast<int32>(sizeof(UObject*))) return nullptr;
    return *field->ContainerPtrToValuePtr<UObject*>(actor);
}
}

EquipmentAmmoFamiliesStatus InitializeEquipmentAmmoFamilies(AmmoFamilyRules::Rules rules) {
    EquipmentAmmoFamiliesStatus status;
    if (rules.empty()) return status;
    std::scoped_lock lock{Gate};
    status.families = rules.size();
    Listed = AmmoFamilyRules::ListedWeapons(rules);
    HeldEquipmentDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.HeldEquipmentData"), false);
    HeldEquipmentActorClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.HeldEquipmentActor"), false);
    if (!HeldEquipmentDataClass || !HeldEquipmentActorClass) {
        PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families][inactive] Dominion HeldEquipmentData/HeldEquipmentActor classes are unavailable; {} ammo families ignored.\n"), status.families);
        Listed.clear();
        return status;
    }
    // Listed weapons first: they must require their family, loaded or not.
    for (const auto& [path, tag] : Listed) {
        auto* weapon = Resolve(path);
        if (!weapon || !weapon->IsA(HeldEquipmentDataClass)) {
            ++status.unresolved;
            PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families] Listed weapon {} did not resolve to HeldEquipmentData; it keeps its own ammo rules.\n"), to_generic_string(path));
            continue;
        }
        const auto outcome = Apply(weapon, &tag);
        if (outcome == Outcome::Unsupported) {
            ++status.unresolved;
            PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families] {} has no AmmoType/RequiredAmmoCategory fields.\n"), to_generic_string(path));
        } else ++status.listedWeapons;
    }
    // Every bow and crossbow already in memory.
    TArray<UObject*> loaded;
    UECustom::UObjectGlobals::GetObjectsOfClass(HeldEquipmentDataClass, loaded, true);
    for (auto* weapon : loaded) if (Visit(weapon)) ++status.defaulted;
    // Weapons that load later are decided when their held actor spawns, before its BeginPlay reads the data.
    // The ranged actor's inventory and ammo handlers run before it rebuilds its usable ammo, as a second chance.
    SpawnRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre,
        {TEXT("ReceiveBeginPlay"), TEXT("OnInventoryChanged"), TEXT("OnExternalAmmoChanged")}, "EquipmentAmmoFamilies",
        [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
            if (!source || !HeldEquipmentActorClass || !source->IsA(HeldEquipmentActorClass)) return;
            std::scoped_lock guard{Gate};
            Visit(HeldData(source));
        });
    status.spawnHook = static_cast<bool>(SpawnRoute);
    if (!status.spawnHook)
        PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families][partial] Spawn hook unavailable: weapons loaded after start-up keep their own ammo rules.\n"));
    return status;
}

void ShutdownEquipmentAmmoFamilies() {
    PS::ProcessEventDispatch::Remove(SpawnRoute);
    std::scoped_lock lock{Gate};
    Listed.clear();
    HeldEquipmentDataClass = HeldEquipmentActorClass = nullptr;
}
}
