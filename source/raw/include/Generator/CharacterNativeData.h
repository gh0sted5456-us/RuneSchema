#pragma once
#include <nlohmann/json.hpp>
#include <string>
namespace RC::Unreal {class UObject;}
namespace PS::CharacterNativeData {
// Game-thread-only reads of native character data for Helpy's character sheet.
nlohmann::json Choices();
nlohmann::json InventoryLayout();
nlohmann::json Skills(const nlohmann::json& draft);
std::string LoadoutSlot(int index);
// Authority game thread; requests the owning client's native provider save.
nlohmann::json SaveSkillLevel(RC::Unreal::UObject* controller,const nlohmann::json& request);
// Authority game thread: adds XP to the character's record for this SkillData, capped at its max level,
// and notifies the game through OnRep_Skills. No save request; the game saves progression itself.
nlohmann::json AwardSkillXP(RC::Unreal::UObject* controller,RC::Unreal::UObject* skillData,int amount);
// Game thread: the character's current level in this SkillData, from the game's own getter.
int SkillLevel(RC::Unreal::UObject* controller,RC::Unreal::UObject* skillData);
}
