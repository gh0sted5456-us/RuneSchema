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
#include <algorithm>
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
inline RC::Unreal::UClass* FindClass(const RC::CharType* path) {
    return path ? UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path, false) : nullptr;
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
    static RC::Unreal::UClass* screenClass = nullptr;
    if (!screenClass) screenClass = Detail::FindClass(STR("/Script/Dominion.SpellBookScreen"));
    return screenClass && object->IsA(screenClass);
}

inline Result Sync(RC::Unreal::UObject* screenObject = nullptr) {
    using namespace RC;
    using namespace RC::Unreal;
    Result result;
    if (PS::Storefront::IsDedicatedServer()) return result;

    try {
        static UClass* spellClass = nullptr;
        static UClass* perkClass = nullptr;
        static UClass* spellModClass = nullptr;
        static UClass* skillClass = nullptr;
        static UClass* orderClass = nullptr;
        if (!spellClass) spellClass = Detail::FindClass(STR("/Script/Dominion.UtilitySpellData"));
        if (!perkClass) perkClass = Detail::FindClass(STR("/Script/Dominion.SkillPerkData"));
        if (!spellModClass) spellModClass = Detail::FindClass(STR("/Script/Dominion.SkillPerkModule_Spell"));
        if (!skillClass) skillClass = Detail::FindClass(STR("/Script/Dominion.SkillData"));
        if (!orderClass) orderClass = Detail::FindClass(STR("/Script/Dominion.SkillOrderData"));
        if (!spellClass || !perkClass || !skillClass) return result;

        auto* owningPerkProp = CastField<FObjectPropertyBase>(
            spellClass->GetPropertyByNameInChain(STR("OwningPerk")));
        auto* perkModulesProp = CastField<FArrayProperty>(
            perkClass->GetPropertyByNameInChain(STR("PerkModules")));
        auto* perkModuleInner = perkModulesProp ? CastField<FObjectPropertyBase>(perkModulesProp->GetInner()) : nullptr;
        auto* modSpellDataProp = spellModClass
            ? CastField<FObjectPropertyBase>(spellModClass->GetPropertyByNameInChain(STR("SpellData")))
            : nullptr;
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

        const auto resolvePerkSkillEnum = [&](UObject* perk) -> std::int64_t {
            if (!perk || !perk->IsA(perkClass)) return 0;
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
            if (!skill || !skill->IsA(skillClass)) return 0;
            std::int64_t skillEnum = 0;
            return (Detail::ReadEnumInt(skillTypeProp, skillTypeProp->ContainerPtrToValuePtr<void>(skill), skillEnum)
                    && skillEnum > 0)
                ? skillEnum
                : 0;
        };

        // 1. Scan all live SkillPerkData -> SkillPerkModule_Spell -> SpellData first:
        //    UtilitySpellData.OwningPerk is CPF_Transient and unset on cooked mod spells until back-linked.
        std::vector<std::int64_t> spellSkillsOrdered;
        std::set<std::int64_t> spellSkillsSet;
        const auto addSpellSkill = [&](std::int64_t skillEnum) {
            if (skillEnum > 0 && spellSkillsSet.insert(skillEnum).second) {
                spellSkillsOrdered.push_back(skillEnum);
            }
        };

        if (spellModClass && perkModulesProp && perkModuleInner && modSpellDataProp) {
            TArray<UObject*> perks;
            UECustom::UObjectGlobals::GetObjectsOfClass(perkClass, perks, true);
            const auto elemSize = perkModuleInner->GetElementSize();
            for (auto* perk : perks) {
                if (!perk || perk->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                    continue;
                auto* arr = perkModulesProp->ContainerPtrToValuePtr<FScriptArray>(perk);
                auto* base = arr ? static_cast<std::uint8_t*>(arr->GetData()) : nullptr;
                if (!base || elemSize <= 0) continue;
                bool hasSpell = false;
                for (int32 i = 0; i < arr->Num(); ++i) {
                    auto* mod = perkModuleInner->GetObjectPropertyValue(base + static_cast<std::size_t>(i) * elemSize);
                    if (!mod || !mod->IsA(spellModClass)) continue;
                    auto* spell = modSpellDataProp->GetObjectPropertyValue(modSpellDataProp->ContainerPtrToValuePtr<void>(mod));
                    if (!spell || !spell->IsA(spellClass)) continue;
                    hasSpell = true;
                    void* ownPtr = owningPerkProp->ContainerPtrToValuePtr<void>(spell);
                    if (!owningPerkProp->GetObjectPropertyValue(ownPtr)) {
                        owningPerkProp->SetObjectPropertyValue(ownPtr, perk);
                    }
                }
                if (hasSpell) {
                    addSpellSkill(resolvePerkSkillEnum(perk));
                }
            }
        }

        // 2. Also scan all live UtilitySpellData -> OwningPerk (covers vanilla & JSON NewSpells).
        TArray<UObject*> spells;
        UECustom::UObjectGlobals::GetObjectsOfClass(spellClass, spells, true);
        for (auto* spell : spells) {
            if (!spell || spell->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                continue;
            auto* perk = owningPerkProp->GetObjectPropertyValue(owningPerkProp->ContainerPtrToValuePtr<void>(spell));
            addSpellSkill(resolvePerkSkillEnum(perk));
        }

        // Collect target SkillOrderData asset(s): DA_SkillOrderData + optional screen->SkillOrderData.
        std::vector<UObject*> orderAssets;
        if (auto* globalOrder = Detail::ResolveOrderAsset()) orderAssets.push_back(globalOrder);
        if (screenObject && IsSpellBookScreen(screenObject)) {
            if (auto* screenOrderProp = CastField<FObjectPropertyBase>(
                    screenObject->GetClassPrivate()->GetPropertyByNameInChain(STR("SkillOrderData")))) {
                auto* screenOrder = screenOrderProp->GetObjectPropertyValue(
                    screenOrderProp->ContainerPtrToValuePtr<void>(screenObject));
                if (screenOrder && (!orderClass || screenOrder->IsA(orderClass))
                    && std::find(orderAssets.begin(), orderAssets.end(), screenOrder) == orderAssets.end()) {
                    orderAssets.push_back(screenOrder);
                }
            }
        }
        if (orderAssets.empty()) {
            // Luminance (CL-267676+) retired DA_SkillOrderData / SkillOrderData in favor of USkillsUIAPI::SkillsData.
            if (!orderClass) {
                if (auto* uiApiClass = Detail::FindClass(STR("/Script/Dominion.SkillsUIAPI"))) {
                    auto* skillsProp = CastField<FArrayProperty>(uiApiClass->GetPropertyByNameInChain(STR("SkillsData")));
                    auto* innerObj = skillsProp ? CastField<FObjectPropertyBase>(skillsProp->GetInner()) : nullptr;
                    if (skillsProp && innerObj && innerObj->GetElementSize() == sizeof(UObject*)) {
                        TArray<UObject*> apis;
                        UECustom::UObjectGlobals::GetObjectsOfClass(uiApiClass, apis, true);
                        for (auto* api : apis) {
                            if (!api || api->HasAnyFlags(static_cast<EObjectFlags>(
                                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                                continue;
                            auto* arr = skillsProp->ContainerPtrToValuePtr<FScriptArray>(api);
                            if (!arr || arr->Num() <= 0) continue;
                            std::vector<UObject*> spellBearers;
                            std::vector<UObject*> nonSpellBearers;
                            std::set<UObject*> seenObjs;
                            auto* raw = static_cast<UObject**>(arr->GetData());
                            for (int32 i = 0; raw && i < arr->Num(); ++i) {
                                UObject* s = raw[i];
                                if (!s || !s->IsA(skillClass) || !seenObjs.insert(s).second) continue;
                                std::int64_t se = 0;
                                const bool has = Detail::ReadEnumInt(skillTypeProp, skillTypeProp->ContainerPtrToValuePtr<void>(s), se)
                                    && se > 0 && spellSkillsSet.contains(se);
                                if (has) spellBearers.push_back(s);
                                else nonSpellBearers.push_back(s);
                            }
                            std::vector<UObject*> desired;
                            desired.reserve(spellBearers.size() + nonSpellBearers.size());
                            desired.insert(desired.end(), spellBearers.begin(), spellBearers.end());
                            desired.insert(desired.end(), nonSpellBearers.begin(), nonSpellBearers.end());
                            if (desired.size() == static_cast<std::size_t>(arr->Num())
                                && !std::memcmp(arr->GetData(), desired.data(), desired.size() * sizeof(UObject*)))
                                continue;
                            const auto count = static_cast<int32>(desired.size());
                            arr->Empty(count, sizeof(UObject*), alignof(UObject*));
                            if (count > 0) {
                                arr->Add(count, sizeof(UObject*), alignof(UObject*));
                                std::memcpy(arr->GetData(), desired.data(), static_cast<std::size_t>(count) * sizeof(UObject*));
                            }
                        }
                    }
                }
                result.Applied = true;
            }
            return result;
        }

        for (std::size_t assetIdx = 0; assetIdx < orderAssets.size(); ++assetIdx) {
            UObject* orderAsset = orderAssets[assetIdx];
            auto* orderProp = CastField<FArrayProperty>(
                orderAsset->GetClassPrivate()->GetPropertyByNameInChain(STR("SkillOrder")));
            auto* elemProp = orderProp ? orderProp->GetInner() : nullptr;
            if (!orderProp || !elemProp || elemProp->GetSize() < 1 || elemProp->GetSize() > 8)
                throw std::runtime_error("SkillOrderData.SkillOrder layout changed");

            auto* rawArray = orderProp->ContainerPtrToValuePtr<FScriptArray>(orderAsset);
            const int32 elemSize = elemProp->GetSize();
            const int32 elemAlign = elemProp->GetMinAlignment();

            // Read current entries (skipping any 0 == ESkill::Invalid).
            // Partition so ALL spell-bearing skills precede 0-spell skills (vanilla DA_SkillOrderData
            // has retired ESkill::Herblore at [8] before Runecrafting [9], which truncates PopulateSpells
            // as soon as Herblore is re-enabled by a mod!).
            std::vector<std::int64_t> currentSpellBearer;
            std::vector<std::int64_t> currentNoSpells;
            std::set<std::int64_t> seen;
            const auto* rawBytes = static_cast<const std::uint8_t*>(rawArray->GetData());
            for (int32 i = 0; rawBytes && i < rawArray->Num(); ++i) {
                std::int64_t v = 0;
                void* elemPtr = const_cast<std::uint8_t*>(rawBytes + static_cast<std::size_t>(i) * elemSize);
                if (!Detail::ReadEnumInt(elemProp, elemPtr, v) || v <= 0) continue;
                if (!seen.insert(v).second) continue;
                if (spellSkillsSet.contains(v)) currentSpellBearer.push_back(v);
                else currentNoSpells.push_back(v);
            }

            const int existingCount = static_cast<int>(seen.size());
            int addedCount = 0;
            for (const std::int64_t skillEnum : spellSkillsOrdered) {
                if (seen.insert(skillEnum).second) {
                    currentSpellBearer.push_back(skillEnum);
                    ++addedCount;
                }
            }

            std::vector<std::int64_t> desired;
            desired.reserve(currentSpellBearer.size() + currentNoSpells.size());
            desired.insert(desired.end(), currentSpellBearer.begin(), currentSpellBearer.end());
            desired.insert(desired.end(), currentNoSpells.begin(), currentNoSpells.end());

            bool needsWrite = (rawArray->Num() != static_cast<int32>(desired.size()));
            if (!needsWrite && rawBytes) {
                for (std::size_t i = 0; i < desired.size(); ++i) {
                    std::int64_t cur = 0;
                    void* elemPtr = const_cast<std::uint8_t*>(rawBytes + i * static_cast<std::size_t>(elemSize));
                    if (!Detail::ReadEnumInt(elemProp, elemPtr, cur) || cur != desired[i]) {
                        needsWrite = true;
                        break;
                    }
                }
            }

            if (needsWrite) {
                // Resize FScriptArray directly and write underlying integer bytes; UE4SS v4's
                // FScriptArrayHelper::Add on FEnumProperty leaves copied bytes as 0 on UE 5.6.
                const int32 count = static_cast<int32>(desired.size());
                rawArray->Empty(count, elemSize, elemAlign);
                if (count > 0) {
                    rawArray->Add(count, elemSize, elemAlign);
                    auto* outBytes = static_cast<std::uint8_t*>(rawArray->GetData());
                    std::memset(outBytes, 0, static_cast<std::size_t>(count) * static_cast<std::size_t>(elemSize));
                    for (int32 i = 0; i < count; ++i) {
                        Detail::WriteEnumInt(elemProp, outBytes + static_cast<std::size_t>(i) * elemSize, desired[static_cast<std::size_t>(i)]);
                    }
                }
                orderAsset->SetRootSet();
            }

            if (assetIdx == 0) {
                result.Existing = existingCount;
                result.Added = addedCount;
            }
        }
        result.Applied = true;
    } catch (const std::exception& error) {
        result.Problem = error.what();
    }
    return result;
}
} // namespace PS::SpellBookSkillOrderFix
