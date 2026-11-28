#pragma once
#include "NativeSaveJson.h"
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <array>
#include <cstdio>
#include <filesystem>
#include <string>

namespace j4s {
// The character GUID of a gameplay player controller, read through the game's own getter with its
// layout verified. Throws when the controller or the layout cannot be verified.
inline std::string ControllerGuid(const std::string& path) {
    using namespace RC::Unreal;
    using saves::native::Require;
    Require(path.starts_with("/Game/Maps/World/") && path.size() <= 512, "unsupported world");
    const auto objectPath = std::filesystem::u8path(path).wstring();
    auto* controller = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, objectPath);
    auto* type = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, L"/Script/Dominion.DominionPlayerControllerBase");
    auto* getter = UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr,
        L"/Script/Dominion.DominionPlayerControllerBase:GetCharacterGuid");
    Require(controller && type && controller->IsA(type) && getter, "character controller unavailable");
    auto* field = CastField<FStructProperty>(getter->GetReturnProperty());
    std::array<uint32_t, 4> lanes{};
    Require(field && field->GetOffset_Internal() == 0 && field->GetArrayDim() == 1 &&
            getter->GetParmsSize() == sizeof(lanes) && field->GetElementSize() == sizeof(lanes) &&
            field->GetStruct().Get() && field->GetStruct().Get()->GetName() == L"DomCharacterGuid",
            "unverified character GUID layout");
    controller->ProcessEvent(getter, lanes.data());
    char guid[33]{};
    std::snprintf(guid, sizeof(guid), "%08x%08x%08x%08x", lanes[0], lanes[1], lanes[2], lanes[3]);
    return saves::native::Identity(guid);
}
}
