#pragma once
// Works around a vanilla Dragonwilds bug in USpellBookScreen::PopulateSpells:
// When PopulateSpells iterates USkillsUIAPI::GetOrderedSkills(), encountering a skill that has
// perks (outPerks.Num() > 0) but zero utility spells (SpellEntries.Num() == 0) triggers an early
// exit instead of continuing, truncating all remaining spell-bearing skills.
//
// Because DA_SkillOrderData.SkillOrder only lists the original 10 vanilla skills, every other
// skill (Farming, Fishing, Agility, Defence, plus all mod skills) ties at the end and is ordered
// arbitrarily by IntroSort — so any 0-spell mod skill (e.g. Piloting, Thieving) that sorts ahead
// of a spell-bearing skill cuts off the rest of the Spellbook.
//
// Sync() uses 100% reflected Unreal properties (no hardcoded addresses, works on both Win64 and
// WinGDK across game updates) to append every spell-bearing skill (vanilla + all loaded mods)
// uniquely to DA_SkillOrderData.SkillOrder so all spell-bearing skills always sort ahead of
// 0-spell skills. Client-only (skipped on Dedicated Servers).

#include "Runtime/Storefront.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/FSoftObjectPtr.h"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/UClass.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UScriptStruct.hpp"
#include "Helpers/String.hpp"
#include <cstdint>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace PS::SpellBookSkillOrderFix {
struct Result {
    bool Applied = false;
    int Existing = 0;
    int Added = 0;
    std::string Problem;
};

namespace Detail {
inline RC::Unreal::UClass* FindClass(const RC::StringType& path) {
    return UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path.c_str(), false);
}

inline bool ReadEnumInt(RC::Unreal::FProperty* prop, void* ptr, std::int64_t& outValue) {
    using namespace RC::Unreal;
    if (!prop || !ptr) return false;
    if (auto* enumProp = CastField<FEnumProperty>(prop)) {
        if (auto* underlying = enumProp->GetUnderlyingProperty()) {
            outValue = underlying->GetSignedIntPropertyValue(ptr);
            return true;
        }
        return false;
    }
    if (auto* byteProp = CastField<FByteProperty>(prop)) {
        outValue = static_cast<std::int64_t>(*static_cast<const std::uint8_t*>(ptr));
        return true;
    }
    if (auto* numProp = CastField<FNumericProperty>(prop)) {
        outValue = numProp->GetSignedIntPropertyValue(ptr);
        return true;
    }
    return false;
}

inline bool WriteEnumInt(RC::Unreal::FProperty* prop, void* ptr, std::int64_t value) {
    using namespace RC::Unreal;
    if (!prop || !ptr) return false;
    if (auto* enumProp = CastField<FEnumProperty>(prop)) {
        if (auto* underlying = enumProp->GetUnderlyingProperty()) {
            underlying->SetIntPropertyValue(ptr, value);
            return true;
        }
        return false;
    }
    if (auto* byteProp = CastField<FByteProperty>(prop)) {
        if (value < 0 || value > 255) return false;
        *static_cast<std::uint8_t*>(ptr) = static_cast<std::uint8_t>(value);
        return true;
    }
    if (auto* numProp = CastField<FNumericProperty>(prop)) {
        numProp->SetIntPropertyValue(ptr, value);
        return true;
    }
    return false;
}

inline RC::Unreal::UObject* ResolveOrderAsset() {
    using namespace RC::Unreal;
    constexpr const TCHAR* kOrderAssetPath =
        TEXT("/Game/UI/InGameMenus/TopNavScreens/Data/DA_SkillOrderData.DA_SkillOrderData");
    if (auto* found = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, kOrderAssetPath, false)) {
        return found;
    }
    if (auto* orderClass = FindClass(STR("/Script/Dominion.SkillOrderData"))) {
        TArray<UObject*> instances;
        UECustom::UObjectGlobals::GetObjectsOfClass(orderClass, instances, true);
        for (auto* obj : instances) {
            if (obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) {
                return obj;
            }
        }
    }
    try {
        return DragonWilds::ActorHelper::ResolveObject(kOrderAssetPath);
    } catch (...) {
        return nullptr;
    }
}
} // namespace Detail

inline bool IsSpellBookScreen(RC::Unreal::UObject* object) {
    if (!object || PS::Storefront::IsDedicatedServer()) return false;
    auto* screenClass = Detail::FindClass(STR("/Script/Dominion.SpellBookScreen"));
    return screenClass && object->IsA(screenClass);
}

inline Result Sync() {
    using namespace RC;
    using namespace RC::Unreal;
    Result result;
    if (PS::Storefront::IsDedicatedServer()) return result;

    try {
        auto* orderAsset = Detail::ResolveOrderAsset();
        if (!orderAsset) return result;

        auto* orderProp = CastField<FArrayProperty>(
            orderAsset->GetClassPrivate()->GetPropertyByNameInChain(STR("SkillOrder")));
        auto* elemProp = orderProp ? orderProp->GetInner() : nullptr;
        if (!orderProp || !elemProp || elemProp->GetSize() < 1 || elemProp->GetSize() > 8)
            throw std::runtime_error("SkillOrderData.SkillOrder layout changed");

        auto* spellClass = Detail::FindClass(STR("/Script/Dominion.UtilitySpellData"));
        auto* perkClass = Detail::FindClass(STR("/Script/Dominion.SkillPerkData"));
        auto* skillClass = Detail::FindClass(STR("/Script/Dominion.SkillData"));
        if (!spellClass || !perkClass || !skillClass) return result;

        auto* owningPerkProp = CastField<FObjectPropertyBase>(
            spellClass->GetPropertyByNameInChain(STR("OwningPerk")));
        auto* unlockInfoProp = CastField<FStructProperty>(
            perkClass->GetPropertyByNameInChain(STR("PerkUnlockInfo")));
        auto* unlockStruct = unlockInfoProp ? unlockInfoProp->GetStruct().Get() : nullptr;
        auto* assocSkillProp = unlockStruct
            ? CastField<FSoftObjectProperty>(unlockStruct->FindProperty(FName(STR("AssociatedSkill"), FNAME_Find)))
            : nullptr;
        auto* skillTypeProp = skillClass->GetPropertyByNameInChain(STR("SkillType"));
        if (!owningPerkProp || !unlockInfoProp || !assocSkillProp || !skillTypeProp
            || assocSkillProp->GetElementSize() != sizeof(UECustom::FSoftObjectPtr))
            throw std::runtime_error("UtilitySpellData/SkillPerkData/SkillData reflection layout changed");

        // Gather all distinct non-Invalid ESkill enum values owned by any loaded UtilitySpellData (vanilla + all mods).
        std::set<std::int64_t> spellSkills;
        TArray<UObject*> spells;
        UECustom::UObjectGlobals::GetObjectsOfClass(spellClass, spells, true);
        for (auto* spell : spells) {
            if (!spell || spell->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                continue;
            auto* perk = owningPerkProp->GetObjectPropertyValue(owningPerkProp->ContainerPtrToValuePtr<void>(spell));
            if (!perk || !perk->IsA(perkClass)) continue;

            void* infoPtr = unlockInfoProp->ContainerPtrToValuePtr<void>(perk);
            void* softPtr = assocSkillProp->ContainerPtrToValuePtr<void>(infoPtr);
            UObject* skill = assocSkillProp->GetObjectPropertyValue(softPtr);
            if (!skill) {
                const auto& softId = static_cast<const UECustom::FSoftObjectPtr*>(softPtr)->ObjectID;
                const auto pkg = softId.GetLongPackageFName().ToString();
                const auto asset = softId.GetAssetFName().ToString();
                if (!pkg.empty() && pkg != STR("None") && !asset.empty() && asset != STR("None")) {
                    const auto fullPath = pkg + STR(".") + asset;
                    skill = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, fullPath.c_str(), false);
                }
            }
            if (!skill || !skill->IsA(skillClass)) continue;

            std::int64_t skillEnum = 0;
            if (Detail::ReadEnumInt(skillTypeProp, skillTypeProp->ContainerPtrToValuePtr<void>(skill), skillEnum)
                && skillEnum != 0) {
                spellSkills.insert(skillEnum);
            }
        }

        // Preserve existing order verbatim; uniquely append any missing spell-bearing skills.
        UECustom::FScriptArrayHelper orderArray(orderProp->ContainerPtrToValuePtr<void>(orderAsset), orderProp);
        std::set<std::int64_t> existing;
        orderArray.ForEachElement([&](void* element) {
            std::int64_t v = 0;
            if (Detail::ReadEnumInt(elemProp, element, v)) {
                existing.insert(v);
                ++result.Existing;
            }
        });

        for (const std::int64_t skillEnum : spellSkills) {
            if (existing.contains(skillEnum)) continue;
            UECustom::FManagedValue element;
            orderArray.InitializeValue(element);
            if (!Detail::WriteEnumInt(elemProp, element.GetData(), skillEnum))
                continue;
            orderArray.Add(element);
            existing.insert(skillEnum);
            ++result.Added;
        }
        result.Applied = true;
    } catch (const std::exception& error) {
        result.Problem = error.what();
    }
    return result;
}
} // namespace PS::SpellBookSkillOrderFix
