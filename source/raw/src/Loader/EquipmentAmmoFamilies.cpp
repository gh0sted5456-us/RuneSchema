#include "Loader/EquipmentAmmoFamilies.h"
#include "Runtime/GameplayTagAutoEnroll.h"
#include "Runtime/ProcessEventDispatch.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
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
#include <set>

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
namespace {
std::mutex Gate;
std::map<std::string, std::string> Listed;      // weapon path -> family tag
bool GuardRanged = false;
bool GuardRunes = false;
PS::ProcessEventDispatch::Route SpawnRoute;
PS::ProcessEventDispatch::Route MagicCollectionSpawnRoute;
UClass* HeldEquipmentDataClass{};
UClass* HeldEquipmentActorClass{};
UClass* AmmoDataClass{};
UClass* MagicAmmoDataClass{};
UClass* RangedAmmoDataClass{};
UClass* PlayerMagicAttackCollectionClass{};

struct LiveMagicAmmoTemplateRule {
    UObject* ammo{};
    UObject* templateAmmo{};
    UObject* explicitPrimary{};
    UObject* explicitSecondary{};
};
std::vector<LiveMagicAmmoTemplateRule> AutoCollectionRules;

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

FStructProperty* GameplayTagProperty(UObject* object, const TCHAR* fieldName) {
    auto* cls = object ? object->GetClassPrivate() : nullptr;
    if (!cls) return nullptr;
    auto* prop = CastField<FStructProperty>(PropertyHelper::GetPropertyByName(cls, fieldName));
    if (!prop || !prop->GetStruct().Get() || prop->GetStruct()->GetName() != STR("GameplayTag")
        || prop->GetElementSize() != static_cast<int32>(sizeof(FName)) || prop->GetArrayDim() != 1)
        return nullptr;
    return prop;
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
Outcome Apply(UObject* weapon, const std::string* listedTag, AmmoFamilyRules::Slot* outSlot = nullptr) {
    const auto fields = Fields(weapon);
    if (!fields) return Outcome::Unsupported;
    const auto slot = SlotOf(weapon, fields->ammoType);
    if (outSlot) *outSlot = slot;
    auto* tag = fields->required->ContainerPtrToValuePtr<FName>(weapon);
    const auto current = to_string(tag->ToString());
    const auto decision = AmmoFamilyRules::Decide(slot, current, listedTag, GuardRanged, GuardRunes);
    if (!decision) return Outcome::Unchanged;
    const auto wide = to_generic_string(*decision);
    *tag = FName(wide.c_str(), FNAME_Add);
    PS::Log<LogLevel::Verbose>(STR("[equipment.ammo-families] {} requires {} (was {}).\n"),
        weapon->GetPathName(), wide, to_generic_string(AmmoFamilyRules::IsEmptyTag(current) ? std::string("none") : current));
    return Outcome::Written;
}

Outcome StampAmmoCategory(UObject* ammoItem, const std::string& familyTag) {
    auto* prop = GameplayTagProperty(ammoItem, TEXT("Category"));
    if (!prop) return Outcome::Unsupported;
    auto* tag = prop->ContainerPtrToValuePtr<FName>(ammoItem);
    const auto current = to_string(tag->ToString());
    if (current == familyTag) return Outcome::Unchanged;
    const auto wide = to_generic_string(familyTag);
    *tag = FName(wide.c_str(), FNAME_Add);
    PS::Log<LogLevel::Verbose>(STR("[equipment.ammo-families] {} category set to {} (was {}).\n"),
        ammoItem->GetPathName(), wide, to_generic_string(AmmoFamilyRules::IsEmptyTag(current) ? std::string("none") : current));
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

// Checks whether UGameplayTagsManager knows `tagName` via BlueprintGameplayTagLibrary:MatchesTag(tag, tag).
// Returns true when registered (or when the check function is unavailable so we never false-alarm).
bool VerifyGameplayTagRegistered(const std::string& tagName) {
    auto* libClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
        nullptr, nullptr, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary"), false);
    auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
        nullptr, nullptr, TEXT("/Script/GameplayTags.BlueprintGameplayTagLibrary:MatchesTag"), false);
    UObject* cdo = libClass ? libClass->GetClassDefaultObject().Get() : nullptr;
    if (!cdo || !fn || fn->GetParmsSize() <= 0 || fn->GetParmsSize() > 256) return true;

    auto* tagOneProp = CastField<FStructProperty>(fn->GetPropertyByNameInChain(TEXT("TagOne")));
    auto* tagTwoProp = CastField<FStructProperty>(fn->GetPropertyByNameInChain(TEXT("TagTwo")));
    auto* exactProp = CastField<FBoolProperty>(fn->GetPropertyByNameInChain(TEXT("bExactMatch")));
    auto* retProp = CastField<FBoolProperty>(fn->GetPropertyByNameInChain(TEXT("ReturnValue")));
    if (!tagOneProp || !tagTwoProp || !exactProp || !retProp
        || tagOneProp->GetElementSize() != static_cast<int32>(sizeof(FName))
        || tagTwoProp->GetElementSize() != static_cast<int32>(sizeof(FName))) {
        return true;
    }

    std::vector<std::uint8_t> buf(static_cast<std::size_t>(fn->GetParmsSize()), 0);
    const FName fnTag(to_generic_string(tagName).c_str(), FNAME_Add);
    *tagOneProp->ContainerPtrToValuePtr<FName>(buf.data()) = fnTag;
    *tagTwoProp->ContainerPtrToValuePtr<FName>(buf.data()) = fnTag;
    exactProp->SetPropertyValueInContainer(buf.data(), false);
    cdo->ProcessEvent(fn, buf.data());
    return retProp->GetPropertyValueInContainer(buf.data());
}

UObject* ExtractCollectionInstance(UObject* candidate) {
    if (!candidate || !PlayerMagicAttackCollectionClass) return nullptr;
    if (candidate->IsA<UClass>()) {
        auto* cls = static_cast<UClass*>(candidate);
        if (!cls->IsChildOf(PlayerMagicAttackCollectionClass)) return nullptr;
        return cls->GetClassDefaultObject().Get();
    }
    if (candidate->IsA(PlayerMagicAttackCollectionClass)) return candidate;
    return nullptr;
}

UObject* WeaponMagicAttackCollection(UObject* weapon) {
    if (!weapon || !weapon->GetClassPrivate()) return nullptr;
    auto* prop = CastField<FObjectPropertyBase>(
        PropertyHelper::GetPropertyByName(weapon->GetClassPrivate(), TEXT("MagicAttackCollection")));
    if (!prop || prop->GetElementSize() != static_cast<int32>(sizeof(UObject*))) return nullptr;
    auto* ref = *prop->ContainerPtrToValuePtr<UObject*>(weapon);
    return ExtractCollectionInstance(ref);
}

UObject* ResolveMagicCollection(const std::string& path) {
    if (auto* direct = ExtractCollectionInstance(Resolve(path))) return direct;
    if (!path.ends_with("_C")) {
        if (auto* clsObj = ExtractCollectionInstance(Resolve(path + "_C"))) return clsObj;
    }
    return nullptr;
}

FMapProperty* MagicSpellMapProp(UObject* collection, const TCHAR* propName) {
    auto* cls = collection ? collection->GetClassPrivate() : nullptr;
    if (!cls) return nullptr;
    auto* prop = PropertyHelper::GetPropertyByName<FMapProperty>(cls, propName);
    if (!prop || !prop->GetKeyProp() || !prop->GetValueProp()) return nullptr;
    if (prop->GetKeyProp()->GetSize() != static_cast<int32>(sizeof(UObject*))
        || prop->GetValueProp()->GetSize() != static_cast<int32>(sizeof(UObject*)))
        return nullptr;
    const auto layout = FScriptMap::GetScriptLayout(
        prop->GetKeyProp()->GetSize(), prop->GetKeyProp()->GetMinAlignment(),
        prop->GetValueProp()->GetSize(), prop->GetValueProp()->GetMinAlignment());
    if (layout.ValueOffset != static_cast<int32>(sizeof(UObject*))) return nullptr;
    return prop;
}

UObject* LookupSpellInCollectionMap(UObject* collection, FMapProperty* mapProp, UObject* ammoKey) {
    if (!collection || !mapProp || !ammoKey) return nullptr;
    void* rawMap = mapProp->ContainerPtrToValuePtr<void>(collection);
    UECustom::FScriptMapHelper helper(mapProp, rawMap);
    void* foundVal = helper.FindValue(&ammoKey);
    return foundVal ? *static_cast<UObject**>(foundVal) : nullptr;
}

bool UpsertSpellInCollectionMap(UObject* collection, FMapProperty* mapProp, UObject* ammoKey, UObject* spellVal) {
    if (!collection || !mapProp || !ammoKey || !spellVal) return false;
    void* rawMap = mapProp->ContainerPtrToValuePtr<void>(collection);
    UECustom::FScriptMapHelper helper(mapProp, rawMap);
    if (void* existing = helper.FindValue(&ammoKey)) {
        if (*static_cast<UObject**>(existing) == spellVal) return false;
        *static_cast<UObject**>(existing) = spellVal;
        return true;
    }
    alignas(void*) UObject* pair[2]{ammoKey, spellVal};
    helper.Add(pair);
    helper.Rehash();
    return true;
}

std::size_t ApplyBindingToCollection(UObject* collection, UObject* ammo, UObject* templateAmmo,
    UObject* explicitPrimary, UObject* explicitSecondary, bool requireTemplatePresent) {
    if (!collection || !ammo) return 0;
    auto* primaryProp = MagicSpellMapProp(collection, TEXT("EquippedMagicAmmoToPrimaryStarterSpell"));
    auto* secondaryProp = MagicSpellMapProp(collection, TEXT("EquippedMagicAmmoToSecondaryStarterSpell"));
    if (!primaryProp && !secondaryProp) return 0;

    UObject* tplPrimary = templateAmmo ? LookupSpellInCollectionMap(collection, primaryProp, templateAmmo) : nullptr;
    UObject* tplSecondary = templateAmmo ? LookupSpellInCollectionMap(collection, secondaryProp, templateAmmo) : nullptr;
    if (requireTemplatePresent && templateAmmo && !tplPrimary && !tplSecondary) return 0;

    UObject* chosenPrimary = explicitPrimary ? explicitPrimary : tplPrimary;
    UObject* chosenSecondary = explicitSecondary ? explicitSecondary : tplSecondary;

    std::size_t writes = 0;
    if (chosenPrimary && UpsertSpellInCollectionMap(collection, primaryProp, ammo, chosenPrimary)) ++writes;
    if (chosenSecondary && UpsertSpellInCollectionMap(collection, secondaryProp, ammo, chosenSecondary)) ++writes;
    return writes;
}

void VisitWeaponAutoMagicCollections(UObject* weapon) {
    if (AutoCollectionRules.empty() || !weapon) return;
    auto* collection = WeaponMagicAttackCollection(weapon);
    if (!collection) return;
    for (const auto& rule : AutoCollectionRules) {
        ApplyBindingToCollection(collection, rule.ammo, rule.templateAmmo,
            rule.explicitPrimary, rule.explicitSecondary, rule.templateAmmo != nullptr);
    }
}
} // namespace

EquipmentAmmoFamiliesStatus InitializeEquipmentAmmoFamilies(AmmoFamilyRules::Rules rules) {
    EquipmentAmmoFamiliesStatus status;
    if (rules.empty()) return status;
    std::scoped_lock lock{Gate};
    status.families = rules.size();
    Listed = AmmoFamilyRules::ListedWeapons(rules);
    const auto listedAmmo = AmmoFamilyRules::ListedAmmo(rules);

    HeldEquipmentDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.HeldEquipmentData"), false);
    HeldEquipmentActorClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.HeldEquipmentActor"), false);
    AmmoDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.AmmoData"), false);
    MagicAmmoDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.MagicAmmoData"), false);
    RangedAmmoDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.RangedAmmoData"), false);

    if (!HeldEquipmentDataClass || !HeldEquipmentActorClass) {
        PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families][inactive] Dominion HeldEquipmentData/HeldEquipmentActor classes are unavailable; {} ammo families ignored.\n"), status.families);
        Listed.clear();
        GuardRanged = GuardRunes = false;
        return status;
    }

    GuardRanged = false;
    GuardRunes = false;

    // 1. Determine explicit domain guards and auto-enroll/verify custom tags in UGameplayTagsManager.
    std::set<std::string> verifiedTags;
    for (const auto& [id, family] : rules) {
        if (verifiedTags.emplace(family.tag).second
            && !PS::GameplayTagAutoEnroll::EnsureSingleTagRegistered(family.tag, "RuneSchema ammo family " + id)
            && !VerifyGameplayTagRegistered(family.tag)) {
            PS::Log<LogLevel::Warning>(
                STR("[equipment.ammo-families] Custom tag '{}' could not be enrolled in GameplayTagsManager.\n"),
                to_generic_string(family.tag));
        }
        switch (family.kind) {
        case AmmoFamilyRules::FamilyKind::Ranged:
        case AmmoFamilyRules::FamilyKind::Arrows:
        case AmmoFamilyRules::FamilyKind::CrossbowBolts:
            GuardRanged = true;
            break;
        case AmmoFamilyRules::FamilyKind::Runes:
            GuardRunes = true;
            break;
        case AmmoFamilyRules::FamilyKind::Auto:
            // An Auto family with no listed weapons/ammo (weapons set RequiredAmmoCategory in their own asset)
            // preserves legacy ranged-default behavior.
            if (family.weapons.empty() && family.ammo.empty()) GuardRanged = true;
            break;
        }
    }

    // 2. Stamp Category on listed Ammo items (leaving ItemFilterTags intact so inventory filters keep working).
    if (!listedAmmo.empty()) {
        for (const auto& [ammoPath, familyTag] : listedAmmo) {
            auto* item = Resolve(ammoPath);
            if (!item || (AmmoDataClass && !item->IsA(AmmoDataClass))) {
                ++status.unresolved;
                PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families] Listed ammo {} did not resolve to AmmoData; its Category was not changed.\n"),
                    to_generic_string(ammoPath));
                continue;
            }
            if (MagicAmmoDataClass && item->IsA(MagicAmmoDataClass)) GuardRunes = true;
            else if (!RangedAmmoDataClass || item->IsA(RangedAmmoDataClass)) GuardRanged = true;

            if (StampAmmoCategory(item, familyTag) == Outcome::Unsupported) {
                ++status.unresolved;
                PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families] Listed ammo {} exposes no GameplayTag Category field.\n"),
                    to_generic_string(ammoPath));
            } else {
                ++status.listedAmmo;
            }
        }
    }

    // 3. Listed weapons: they must require their family, loaded or not, and auto-detect Ranged vs Runes when AmmoType is Auto.
    for (const auto& [path, tag] : Listed) {
        auto* weapon = Resolve(path);
        if (!weapon || !weapon->IsA(HeldEquipmentDataClass)) {
            ++status.unresolved;
            PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families] Listed weapon {} did not resolve to HeldEquipmentData; it keeps its own ammo rules.\n"), to_generic_string(path));
            continue;
        }
        AmmoFamilyRules::Slot slot = AmmoFamilyRules::Slot::Other;
        const auto outcome = Apply(weapon, &tag, &slot);
        if (outcome == Outcome::Unsupported) {
            ++status.unresolved;
            PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families] {} has no AmmoType/RequiredAmmoCategory fields.\n"), to_generic_string(path));
        } else {
            ++status.listedWeapons;
            if (slot == AmmoFamilyRules::Slot::Runes) GuardRunes = true;
            else if (slot == AmmoFamilyRules::Slot::Arrows || slot == AmmoFamilyRules::Slot::CrossbowBolts) GuardRanged = true;
        }
    }

    // If every Auto family weapon failed to resolve, fall back to ranged guard so partial setups fail closed on ranged slots.
    if (!GuardRanged && !GuardRunes) GuardRanged = true;
    status.guardRanged = GuardRanged;
    status.guardRunes = GuardRunes;

    // 4. Every bow, crossbow, staff and wand already in memory gets its native category when its domain is guarded.
    TArray<UObject*> loaded;
    UECustom::UObjectGlobals::GetObjectsOfClass(HeldEquipmentDataClass, loaded, true);
    for (auto* weapon : loaded) if (Visit(weapon)) ++status.defaulted;

    // 5. Weapons that load later are decided when their held actor spawns, before its BeginPlay reads the data.
    // The ranged actor's inventory and ammo handlers run before it rebuilds its usable ammo, as a second chance.
    SpawnRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre,
        {TEXT("ReceiveBeginPlay"), TEXT("OnInventoryChanged"), TEXT("OnExternalAmmoChanged")}, "EquipmentAmmoFamilies",
        [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
            if (!source || !HeldEquipmentActorClass || !source->IsA(HeldEquipmentActorClass)) return;
            std::scoped_lock guard{Gate};
            auto* weapon = HeldData(source);
            Visit(weapon);
            VisitWeaponAutoMagicCollections(weapon);
        });
    status.spawnHook = static_cast<bool>(SpawnRoute);
    if (!status.spawnHook)
        PS::Log<LogLevel::Warning>(STR("[equipment.ammo-families][partial] Spawn hook unavailable: weapons loaded after start-up keep their own ammo rules.\n"));
    return status;
}

EquipmentMagicAmmoStatus InitializeEquipmentMagicAmmo(MagicAmmoRules::Rules rules) {
    EquipmentMagicAmmoStatus status;
    if (rules.empty()) return status;
    std::scoped_lock lock{Gate};
    status.items = rules.size();

    if (!HeldEquipmentDataClass)
        HeldEquipmentDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.HeldEquipmentData"), false);
    if (!HeldEquipmentActorClass)
        HeldEquipmentActorClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.HeldEquipmentActor"), false);
    if (!MagicAmmoDataClass)
        MagicAmmoDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.MagicAmmoData"), false);
    if (!PlayerMagicAttackCollectionClass)
        PlayerMagicAttackCollectionClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, TEXT("/Script/Dominion.PlayerMagicAttackCollection"), false);

    if (!MagicAmmoDataClass || !PlayerMagicAttackCollectionClass) {
        PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo][inactive] Dominion MagicAmmoData/PlayerMagicAttackCollection classes are unavailable; {} MagicAmmo rules ignored.\n"), status.items);
        return status;
    }

    // Pre-resolve vanilla Staff and Wand attack collections so custom runes work even before a staff/wand is equipped.
    constexpr const char* StandardCollections[]{
        "/Game/Gameplay/Character/Player/Attacks/Magic/BP_MagicAttackCollection_Staff.BP_MagicAttackCollection_Staff_C",
        "/Game/Gameplay/Character/Player/Attacks/Magic/BP_MagicAttackCollection_Wand.BP_MagicAttackCollection_Wand_C",
    };
    std::vector<UObject*> defaultCollections;
    for (const char* stdPath : StandardCollections) {
        if (auto* col = ResolveMagicCollection(stdPath)) {
            if (std::find(defaultCollections.begin(), defaultCollections.end(), col) == defaultCollections.end())
                defaultCollections.push_back(col);
        }
    }

    // Also include all loaded PlayerMagicAttackCollection CDOs (excluding the empty abstract base CDO) and loaded weapon references.
    std::vector<UObject*> allLoadedCollections = defaultCollections;
    UObject* baseCdo = PlayerMagicAttackCollectionClass->GetClassDefaultObject().Get();
    TArray<UObject*> rawCollections;
    UECustom::UObjectGlobals::GetObjectsOfClass(PlayerMagicAttackCollectionClass, rawCollections, true, RF_NoFlags);
    for (auto* obj : rawCollections) {
        if (!obj || obj == baseCdo) continue;
        if (std::find(allLoadedCollections.begin(), allLoadedCollections.end(), obj) == allLoadedCollections.end())
            allLoadedCollections.push_back(obj);
    }
    if (HeldEquipmentDataClass) {
        TArray<UObject*> loadedWeapons;
        UECustom::UObjectGlobals::GetObjectsOfClass(HeldEquipmentDataClass, loadedWeapons, true);
        for (auto* w : loadedWeapons) {
            if (auto* col = WeaponMagicAttackCollection(w)) {
                if (col != baseCdo && std::find(allLoadedCollections.begin(), allLoadedCollections.end(), col) == allLoadedCollections.end())
                    allLoadedCollections.push_back(col);
            }
        }
    }

    for (const auto& [ammoPath, binding] : rules) {
        auto* ammo = Resolve(ammoPath);
        if (!ammo || !ammo->IsA(MagicAmmoDataClass)) {
            ++status.unresolved;
            PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] '{}' did not resolve to MagicAmmoData (clone a vanilla elemental rune such as ITEM_Rune_Fire in /assets or cook a MagicAmmoData asset).\n"),
                to_generic_string(ammoPath));
            continue;
        }

        if (binding.category) {
            if (!PS::GameplayTagAutoEnroll::EnsureSingleTagRegistered(*binding.category, "RuneSchema magic ammo category")
                && !VerifyGameplayTagRegistered(*binding.category)) {
                PS::Log<LogLevel::Warning>(
                    STR("[equipment.magic-ammo] Custom Category tag '{}' on {} could not be enrolled in GameplayTagsManager.\n"),
                    to_generic_string(*binding.category), to_generic_string(ammoPath));
            }
            (void)StampAmmoCategory(ammo, *binding.category);
        }

        if (binding.ammoVfxElement) {
            if (auto* vfxProp = PropertyHelper::GetPropertyByName(ammo->GetClassPrivate(), TEXT("AmmoVfxElementValue"))) {
                try { PropertyHelper::CopyJsonValueToContainer(ammo, vfxProp, *binding.ammoVfxElement); }
                catch (const std::exception& err) {
                    PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] Could not set AmmoVfxElementValue on {}: {}.\n"),
                        to_generic_string(ammoPath), PS::ToWideSafe(err.what()));
                }
            }
        }

        const bool hasSpells = binding.templateAmmo.has_value() || binding.primarySpell.has_value() || binding.secondarySpell.has_value();
        if (!hasSpells) continue;

        UObject* tplAmmo = nullptr;
        if (binding.templateAmmo) {
            tplAmmo = Resolve(*binding.templateAmmo);
            if (!tplAmmo || !tplAmmo->IsA(MagicAmmoDataClass)) {
                ++status.unresolved;
                PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] TemplateAmmo '{}' for '{}' did not resolve to MagicAmmoData.\n"),
                    to_generic_string(*binding.templateAmmo), to_generic_string(ammoPath));
                continue;
            }
        }

        UObject* explicitPrimary = nullptr;
        if (binding.primarySpell) {
            explicitPrimary = Resolve(*binding.primarySpell);
            if (!explicitPrimary) {
                ++status.unresolved;
                PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] PrimarySpell '{}' for '{}' did not resolve.\n"),
                    to_generic_string(*binding.primarySpell), to_generic_string(ammoPath));
                continue;
            }
        }

        UObject* explicitSecondary = nullptr;
        if (binding.secondarySpell) {
            explicitSecondary = Resolve(*binding.secondarySpell);
            if (!explicitSecondary) {
                ++status.unresolved;
                PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] SecondarySpell '{}' for '{}' did not resolve.\n"),
                    to_generic_string(*binding.secondarySpell), to_generic_string(ammoPath));
                continue;
            }
        }

        const bool explicitTargets = !binding.attackCollections.empty() || !binding.weapons.empty();
        if (explicitTargets) {
            std::vector<UObject*> targets;
            for (const auto& colPath : binding.attackCollections) {
                if (auto* col = ResolveMagicCollection(colPath)) {
                    if (std::find(targets.begin(), targets.end(), col) == targets.end()) targets.push_back(col);
                } else {
                    ++status.unresolved;
                    PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] AttackCollection '{}' for '{}' did not resolve to PlayerMagicAttackCollection.\n"),
                        to_generic_string(colPath), to_generic_string(ammoPath));
                }
            }
            for (const auto& wpPath : binding.weapons) {
                auto* wp = Resolve(wpPath);
                auto* col = WeaponMagicAttackCollection(wp);
                if (col) {
                    if (std::find(targets.begin(), targets.end(), col) == targets.end()) targets.push_back(col);
                } else {
                    ++status.unresolved;
                    PS::Log<LogLevel::Warning>(STR("[equipment.magic-ammo] Weapon '{}' for '{}' has no MagicAttackCollection.\n"),
                        to_generic_string(wpPath), to_generic_string(ammoPath));
                }
            }
            for (auto* col : targets) {
                status.collections += ApplyBindingToCollection(col, ammo, tplAmmo, explicitPrimary, explicitSecondary, false);
            }
        } else {
            // Auto-enroll: if TemplateAmmo is provided, enroll into every collection that maps TemplateAmmo
            // (Staff, Wand, and compatible modded staves/wands, without touching isolated custom collections);
            // otherwise enroll into standard Staff and Wand collections.
            const auto& pool = tplAmmo ? allLoadedCollections : defaultCollections;
            for (auto* col : pool) {
                status.collections += ApplyBindingToCollection(col, ammo, tplAmmo, explicitPrimary, explicitSecondary, tplAmmo != nullptr);
            }
            AutoCollectionRules.push_back(LiveMagicAmmoTemplateRule{ammo, tplAmmo, explicitPrimary, explicitSecondary});
        }
    }

    // If MagicAmmo auto-rules exist without AmmoFamilies having installed SpawnRoute, install a lightweight BeginPlay route
    // so late-loaded staves/wands with custom MagicAttackCollections also inherit TemplateAmmo rune mappings.
    if (!AutoCollectionRules.empty() && !SpawnRoute && !MagicCollectionSpawnRoute && HeldEquipmentActorClass) {
        MagicCollectionSpawnRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre,
            {TEXT("ReceiveBeginPlay")}, "EquipmentMagicAmmoCollections",
            [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
                if (!source || !HeldEquipmentActorClass || !source->IsA(HeldEquipmentActorClass)) return;
                std::scoped_lock guard{Gate};
                VisitWeaponAutoMagicCollections(HeldData(source));
            });
    }

    return status;
}

void ShutdownEquipmentAmmoFamilies() {
    PS::ProcessEventDispatch::Remove(SpawnRoute);
    PS::ProcessEventDispatch::Remove(MagicCollectionSpawnRoute);
    std::scoped_lock lock{Gate};
    Listed.clear();
    AutoCollectionRules.clear();
    GuardRanged = GuardRunes = false;
    HeldEquipmentDataClass = HeldEquipmentActorClass = nullptr;
    AmmoDataClass = MagicAmmoDataClass = RangedAmmoDataClass = PlayerMagicAttackCollectionClass = nullptr;
}
}
