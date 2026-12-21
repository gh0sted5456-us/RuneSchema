#pragma once
#include "Core/EntryGround.h"
#include <string>
#include <Unreal/UObject.hpp>

namespace PS::GroundReset {
void Start();
void Shutdown() noexcept;
std::string ResetOwnedPawn(RC::Unreal::UObject* controller, RC::Unreal::UObject* pawn);
bool SeatCustomEntryPawn(RC::Unreal::UObject* controller, RC::Unreal::UObject* pawn,
                         const EntryGround::Sample& full, const EntryGround::Sample& centre,
                         RC::Unreal::UObject* support, double capsuleRadius) noexcept;
}
