#pragma once
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "Unreal/UClass.hpp"
#include "Unreal/UScriptStruct.hpp"
#include "Unreal/Property/FMapProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Loader/BootClassSnapshot.h"
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

// SkillPerkSubsystem keeps a native, unreflected list of perks per skill. SkillPerkComponent::GetPerksForSkill
// and the Skills panel read it, and the game builds it once, before RuneSchema enrolls mod perks. So mod skills
// showed no perk rows and their perks never reached the per-skill runtime state.
//
// Refresh() adds every enrolled perk that is missing from that list, under its PerkUnlockInfo.AssociatedSkill.
// It only appends; it never removes or reorders entries. The layout, a
// TMap<TSoftObjectPtr<USkillData>, TArray<TSoftObjectPtr<USkillPerkData>>> at offset 0x1E0 with 64-byte pairs and
// the value at +0x28, was read from the game's GetPerksForSkill. Every call first proves it against the live
// map (sizes, the hash of every existing key, and object types) and changes nothing on any mismatch.
namespace PS::SkillPerkIndex {
struct Result {
    bool Applied = false;
    int Existing = 0;   // Skills already in the index.
    int NewSkills = 0;  // Skills added to the index.
    int Added = 0;      // Perks appended.
    std::string Problem;
};

namespace Detail {
inline constexpr int MapOffset = 0x1E0;
inline constexpr int ClassSize = 560;
inline RC::Unreal::UClass* Class(const RC::StringType& path) {
    return UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path.c_str(), false);
}
// A reflected TArray<TSoftObjectPtr<...>> whose property operations (init, copy, destroy) match the index values.
inline RC::Unreal::FArrayProperty* SoftArrayProperty(RC::Unreal::UClass* perkClass) {
    using namespace RC::Unreal;
    static UClass* cachedPerkClass = nullptr;
    static FArrayProperty* cachedResult = nullptr;
    if (cachedResult && cachedPerkClass == perkClass) return cachedResult;
    FArrayProperty* fallback = nullptr;
    for (auto* metaPath : {STR("/Script/CoreUObject.ScriptStruct"), STR("/Script/CoreUObject.Class")}) {
        auto* meta = Class(metaPath);
        if (!meta) continue;
        TArray<UObject*> types;
        UECustom::UObjectGlobals::GetObjectsOfClass(meta, types, false);
        for (auto* object : types) {
            if (!object || !RC::to_string(object->GetPathName()).starts_with("/Script/Dominion.")) continue;
            for (auto* field : TFieldRange<FProperty>(static_cast<UStruct*>(object), EFieldIterationFlags::None)) {
                auto* array = CastField<FArrayProperty>(field);
                auto* inner = array ? CastField<FSoftObjectProperty>(array->GetInner()) : nullptr;
                if (!inner || array->GetSize() != 16 || inner->GetSize() != 40 || CastField<FSoftClassProperty>(inner)) continue;
                if (inner->GetPropertyClass().Get() == perkClass) {
                    cachedPerkClass = perkClass;
                    cachedResult = array;
                    return array;
                }
                if (!fallback) fallback = array;
            }
        }
    }
    if (fallback) {
        cachedPerkClass = perkClass;
        cachedResult = fallback;
    }
    return fallback;
}
} // namespace Detail

inline Result Refresh() {
    using namespace RC;
    using namespace RC::Unreal;
    Result result;
    try {
        auto* subsystemClass = Detail::Class(STR("/Script/Dominion.SkillPerkSubsystem"));
        auto* perkClass = Detail::Class(STR("/Script/Dominion.SkillPerkData"));
        auto* skillClass = Detail::Class(STR("/Script/Dominion.SkillData"));
        if (!subsystemClass || !perkClass || !skillClass) throw std::runtime_error("skill or perk classes not found");
        if (subsystemClass->GetPropertiesSize() != Detail::ClassSize)
            throw std::runtime_error("SkillPerkSubsystem is " + std::to_string(subsystemClass->GetPropertiesSize()) + " bytes, expected " + std::to_string(Detail::ClassSize));
        for (auto* field : TFieldRange<FProperty>(subsystemClass, EFieldIterationFlags::IncludeSuper))
            if (field->GetOffset_Internal() + field->GetSize() > Detail::MapOffset) throw std::runtime_error("a reflected field overlaps the perk index");
        UObject* subsystem = nullptr;
        {
            const auto live = DragonWilds::BootClassSnapshot::Objects(subsystemClass);
            for (auto* object : live)
                if (object && !object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) {
                    if (subsystem) throw std::runtime_error("more than one SkillPerkSubsystem");
                    subsystem = object;
                }
        }
        if (!subsystem) throw std::runtime_error("SkillPerkSubsystem not created yet");

        auto* info = CastField<FStructProperty>(perkClass->GetPropertyByNameInChain(STR("PerkUnlockInfo")));
        auto* key = info && info->GetStruct() ? CastField<FSoftObjectProperty>(info->GetStruct()->FindProperty(FName(STR("AssociatedSkill"), FNAME_Find))) : nullptr;
        if (!key || key->GetSize() != 40 || key->GetPropertyClass().Get() != skillClass) throw std::runtime_error("PerkUnlockInfo.AssociatedSkill changed");
        auto* value = Detail::SoftArrayProperty(perkClass);
        auto* inner = value ? CastField<FSoftObjectProperty>(value->GetInner()) : nullptr;
        if (!inner) throw std::runtime_error("no reflected soft-pointer array to model the index values");
        const auto layout = FScriptMap::GetScriptLayout(key->GetSize(), key->GetMinAlignment(), value->GetSize(), value->GetMinAlignment());
        if (layout.ValueOffset != 0x28 || layout.SetLayout.Size != 64) throw std::runtime_error("index pair layout differs from the game's");

        auto* map = reinterpret_cast<FScriptMap*>(reinterpret_cast<std::uint8_t*>(subsystem) + Detail::MapOffset);
        if (map->Num() < 1 || map->Num() > 512 || map->GetMaxIndex() < map->Num() || map->GetMaxIndex() > 4096)
            throw std::runtime_error("perk index is empty or out of bounds (" + std::to_string(map->Num()) + ")");
        UECustom::FScriptMapHelper index(map, layout, key, value);
        // Proof: every existing key is a SkillData our hash finds again, and every value holds SkillPerkData.
        index.ForEachPair([&](void* pair, void* list) {
            auto* skill = key->GetObjectPropertyValue(pair);
            if (!skill || !skill->IsA(skillClass)) throw std::runtime_error("an index key is not a SkillData");
            if (index.FindValue(pair) != list) throw std::runtime_error("index hash differs from the game's");
            auto* raw = static_cast<FScriptArray*>(list);
            if (raw->Num() < 0 || raw->Num() > 1024) throw std::runtime_error("an index entry is out of bounds");
            UECustom::FScriptArrayHelper perks(raw, value);
            perks.ForEachElement([&](void* element) {
                auto* perk = inner->GetObjectPropertyValue(element);
                if (perk && !perk->IsA(perkClass)) throw std::runtime_error("an index entry is not a SkillPerkData");
            });
            ++result.Existing;
        });

        // Every enrolled perk, from the subsystem's own persistence map.
        auto* ids = CastField<FMapProperty>(subsystemClass->GetPropertyByNameInChain(STR("PersistenceIDToDataMap")));
        auto* idValue = ids ? CastField<FObjectPropertyBase>(ids->GetValueProp()) : nullptr;
        if (!idValue) throw std::runtime_error("PersistenceIDToDataMap changed");
        std::vector<UObject*> enrolled;
        UECustom::FScriptMapHelper(ids, ids->ContainerPtrToValuePtr<void>(subsystem)).ForEachPair([&](void*, void* item) {
            if (auto* perk = idValue->GetObjectPropertyValue(item); perk && perk->IsA(perkClass)) enrolled.push_back(perk);
        });
        for (auto* perk : enrolled) {
            auto* skillPath = key->ContainerPtrToValuePtr<void>(info->ContainerPtrToValuePtr<void>(perk));
            auto* skill = key->GetObjectPropertyValue(skillPath);
            if (!skill || !skill->IsA(skillClass)) continue; // The skill is not loaded; the game skips such perks too.
            auto* list = index.FindValue(skillPath);
            if (!list) {
                const auto slot = map->AddUninitialized(layout);
                auto* pair = static_cast<std::uint8_t*>(map->GetData(slot, layout));
                key->InitializeValue(pair);
                value->InitializeValue(pair + layout.ValueOffset);
                key->CopyCompleteValue(pair, skillPath);
                index.Rehash();
                list = index.FindValue(skillPath);
                if (!list) throw std::runtime_error("added skill is not found in the index");
                ++result.NewSkills;
            }
            UECustom::FScriptArrayHelper perks(static_cast<FScriptArray*>(list), value);
            bool present = false;
            perks.ForEachElement([&](void* element) { present = present || inner->GetObjectPropertyValue(element) == perk; });
            if (present) continue;
            UECustom::FManagedValue element;
            perks.InitializeValue(element);
            // UE4SS v4 has no SetObjectPropertyValue for soft properties on UE 5.6; import the path text instead.
            const auto path = perk->GetPathName();
            if (!inner->ImportText_Direct(path.c_str(), element.GetData(), nullptr, 0, nullptr))
                throw std::runtime_error("soft perk reference was not accepted: " + RC::to_string(path));
            if (inner->GetObjectPropertyValue(element.GetData()) != perk) throw std::runtime_error("soft perk reference did not resolve");
            perks.Add(element);
            ++result.Added;
        }
        result.Applied = true;
    } catch (const std::exception& error) {
        result.Problem = error.what();
    }
    return result;
}
} // namespace PS::SkillPerkIndex
