#pragma once
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/Property/FEnumProperty.hpp>
#include <Unreal/Property/NumericPropertyTypes.hpp>
#include <cstring>

namespace UECustom {
// Copies one initialized value of `property` from `source` to `destination` (both already initialized).
//
// Plain-old-data values (enums, numbers, and anything the engine marks CPF_IsPlainOldData) are copied byte for byte,
// as the engine's own CopyCompleteValue does. Everything else (strings, soft references, structs, containers) goes
// through the property's CopySingleValue, which owns its storage correctly. On UE 5.6 with the pinned UE4SS,
// CopySingleValue on an FEnumProperty left the destination unchanged: a TArray<ESkill> written from JSON came out as
// all Invalid (0). Enum and numeric properties are therefore never copied through it.
inline void CopyValue(RC::Unreal::FProperty* property, void* destination, const void* source) {
    using namespace RC::Unreal;
    if (!property || !destination || !source || destination == source) return;
    if (CastField<FEnumProperty>(property) || CastField<FNumericProperty>(property) || property->HasAnyPropertyFlags(CPF_IsPlainOldData)) {
        std::memcpy(destination, source, static_cast<std::size_t>(property->GetElementSize()));
        return;
    }
    property->CopySingleValue(destination, source);
}
}
