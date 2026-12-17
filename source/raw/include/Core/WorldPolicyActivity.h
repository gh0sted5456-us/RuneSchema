#pragma once
#include <array>
#include <cstdint>
#include <string_view>

namespace PS::Buildings {
// Only versioned entry points are queried. Dependent selectors and materials
// follow the count/enable callback. Unknown future callbacks retain v1 behavior.
struct WorldPolicyActivity {
 static constexpr std::array keys{
  L"RuneSchemaBlocksBuildingDamage",L"RuneSchemaForceBuildingSupport",
  L"RuneSchemaBlocksBuildingPlacement",L"RuneSchemaValidateBuildingPlacement",
  L"RuneSchemaBlocksBuildingDestruction",L"RuneSchemaBuildingOverlayEnabled",
  L"RuneSchemaFreeBuildingMaterials",L"RuneSchemaFreeCraftingMaterials",
  L"RuneSchemaFarmProtection",L"RuneSchemaFarmHarvestMultiplier",
  L"RuneSchemaResourceRespawnMultiplier",L"RuneSchemaResourceYieldMultiplier",
  L"RuneSchemaPlayerCarryWeight",L"RuneSchemaPlayerVitality",L"RuneSchemaPlayerEffectCount",
  L"RuneSchemaPlayerPhasing",L"RuneSchemaEnemySpawnMultiplier",
  L"RuneSchemaAIPassivity",L"RuneSchemaAIEffectCount"
 };
 static_assert(keys.size()<=32);
 std::uint32_t disabled=0;
 bool Allows(std::wstring_view name)const noexcept{
  if(!disabled)return true;
  for(std::size_t i=0;i<keys.size();++i)
   if((disabled&(1u<<i))&&name==keys[i])return false;
  return true;
 }
 template<class Query>static WorldPolicyActivity Sample(Query query)noexcept{
  WorldPolicyActivity next;
  try{
   for(std::size_t i=0;i<keys.size();++i)if(!query(keys[i]))next.disabled|=1u<<i;
  }catch(...){return {};} // Never retain partial or stale negatives after a failed sample.
  return next;
 }
};
inline constexpr bool NeedsPolicyUpdate(bool active,bool restoring)noexcept{return active||restoring;}
}
