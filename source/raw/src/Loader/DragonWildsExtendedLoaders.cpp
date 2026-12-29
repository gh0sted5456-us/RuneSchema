#include "Loader/DragonWildsExtendedLoaders.h"
#include "Core/FarmingDefinitions.h"
#include "Core/TreeDefinitions.h"
#include "Core/LootDefinitions.h"
#include "Core/ContainerDefinitions.h"
#include "Core/PerkDefinitions.h"
#include "Core/WeaponEffectDefinitions.h"
#include "Core/AbilityDefinitions.h"
#include "Core/FollowerAndAIDefinitions.h"
#include "Core/WorldEnvironmentDefinitions.h"
#include "Core/CharacterPolishDefinitions.h"
#include "Utility/Config.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Helpers/String.hpp"

using namespace RC;

namespace DragonWilds {
namespace {
bool LoaderDetail(const char* name) {
    const auto* cfg = PS::PSConfig::Get();
    return cfg && cfg->IsLoaderLoggingEnabled(name);
}

template<typename Fn>
void LoadJsonDomain(const char* folder, const wchar_t* tag, const std::filesystem::path& path,
                    const StringType& owner, const EEngineLifecyclePhase& phase, Fn&& ingest) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto mod = to_string(owner);
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
        try {
            const auto source = to_string(relative.generic_wstring());
            const auto count = ingest(data, mod, source);
            if (LoaderDetail(folder)) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [{}][DECLARED] owner='{}' file='{}' entries={}.\n"),
                    tag, owner, relative.generic_wstring(), count);
            }
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Error>(
                STR("[{}][REJECTED] owner='{}' file='{}': {}.\n"),
                tag, owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
}
} // namespace

// 1. farming
DragonWildsFarmingLoader::DragonWildsFarmingLoader() : DragonWildsModLoaderBase("farming") { PS::FarmingDefinitions::ClearAll(); }
DragonWildsFarmingLoader::~DragonWildsFarmingLoader() { PS::FarmingDefinitions::ClearAll(); }
bool DragonWildsFarmingLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsFarmingLoader::OnInitialize() { return true; }
void DragonWildsFarmingLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[FARMING] {}: farming declarations apply after a game restart.\n"), owner);
}
void DragonWildsFarmingLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("farming", L"FARMING", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::FarmingDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewPlants.size() + parsed.Plants.size() + parsed.NewStages.size() + parsed.Stages.size()
            + parsed.NewCompost.size() + parsed.Compost.size() + parsed.NewWater.size() + parsed.Water.size()
            + parsed.Seeds.size() + parsed.CompostCharges.size();
        PS::FarmingDefinitions::NewPlantRegistry().Add(std::move(parsed.NewPlants));
        PS::FarmingDefinitions::PlantPatchRegistry().Add(std::move(parsed.Plants));
        PS::FarmingDefinitions::NewStageRegistry().Add(std::move(parsed.NewStages));
        PS::FarmingDefinitions::StagePatchRegistry().Add(std::move(parsed.Stages));
        PS::FarmingDefinitions::NewTreatmentRegistry().Add(std::move(parsed.NewCompost));
        PS::FarmingDefinitions::TreatmentPatchRegistry().Add(std::move(parsed.Compost));
        PS::FarmingDefinitions::NewTreatmentRegistry().Add(std::move(parsed.NewWater));
        PS::FarmingDefinitions::TreatmentPatchRegistry().Add(std::move(parsed.Water));
        PS::FarmingDefinitions::SeedBindingRegistry().Add(std::move(parsed.Seeds));
        PS::FarmingDefinitions::CompostChargeRegistry().Add(std::move(parsed.CompostCharges));
        return n;
    });
}
void DragonWildsFarmingLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::FarmingDefinitions::NewPlantRegistry().Size() + PS::FarmingDefinitions::NewStageRegistry().Size()
        + PS::FarmingDefinitions::NewTreatmentRegistry().Size();
    const auto patched = PS::FarmingDefinitions::PlantPatchRegistry().Size() + PS::FarmingDefinitions::StagePatchRegistry().Size()
        + PS::FarmingDefinitions::TreatmentPatchRegistry().Size() + PS::FarmingDefinitions::SeedBindingRegistry().Size()
        + PS::FarmingDefinitions::CompostChargeRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("farming", added + patched, added, patched, 0, 0);
}

// 2. trees
DragonWildsTreeLoader::DragonWildsTreeLoader() : DragonWildsModLoaderBase("trees") { PS::TreeDefinitions::ClearAll(); }
DragonWildsTreeLoader::~DragonWildsTreeLoader() { PS::TreeDefinitions::ClearAll(); }
bool DragonWildsTreeLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsTreeLoader::OnInitialize() { return true; }
void DragonWildsTreeLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[TREES] {}: tree declarations apply after a game restart.\n"), owner);
}
void DragonWildsTreeLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("trees", L"TREES", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::TreeDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewTrees.size() + parsed.Trees.size() + parsed.NewTreeGrowth.size()
            + parsed.TreeGrowth.size() + parsed.TreeSeeds.size();
        PS::TreeDefinitions::NewTreeRegistry().Add(std::move(parsed.NewTrees));
        PS::TreeDefinitions::TreePatchRegistry().Add(std::move(parsed.Trees));
        PS::TreeDefinitions::NewTreeGrowthRegistry().Add(std::move(parsed.NewTreeGrowth));
        PS::TreeDefinitions::TreeGrowthPatchRegistry().Add(std::move(parsed.TreeGrowth));
        PS::TreeDefinitions::TreeSeedRegistry().Add(std::move(parsed.TreeSeeds));
        return n;
    });
}
void DragonWildsTreeLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::TreeDefinitions::NewTreeRegistry().Size() + PS::TreeDefinitions::NewTreeGrowthRegistry().Size();
    const auto patched = PS::TreeDefinitions::TreePatchRegistry().Size() + PS::TreeDefinitions::TreeGrowthPatchRegistry().Size()
        + PS::TreeDefinitions::TreeSeedRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("trees", added + patched, added, patched, 0, 0);
}

// 3. loot
DragonWildsLootLoader::DragonWildsLootLoader() : DragonWildsModLoaderBase("loot") { PS::LootDefinitions::ClearAll(); }
DragonWildsLootLoader::~DragonWildsLootLoader() { PS::LootDefinitions::ClearAll(); }
bool DragonWildsLootLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsLootLoader::OnInitialize() { return true; }
void DragonWildsLootLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[LOOT] {}: loot declarations apply after a game restart.\n"), owner);
}
void DragonWildsLootLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("loot", L"LOOT", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::LootDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.LootTables.size() + parsed.EnemyLoot.size()
            + parsed.ItemSets.size() + parsed.ItemSetRolls.size();
        PS::LootDefinitions::LootTableRegistry().Add(std::move(parsed.LootTables));
        PS::LootDefinitions::EnemyLootRegistry().Add(std::move(parsed.EnemyLoot));
        PS::LootDefinitions::ItemSetRegistry().Add(std::move(parsed.ItemSets));
        PS::LootDefinitions::ItemSetRollRegistry().Add(std::move(parsed.ItemSetRolls));
        return n;
    });
}
void DragonWildsLootLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto total = PS::LootDefinitions::LootTableRegistry().Size() + PS::LootDefinitions::EnemyLootRegistry().Size()
        + PS::LootDefinitions::ItemSetRegistry().Size() + PS::LootDefinitions::ItemSetRollRegistry().Size();
    if (total > 0) PS::LoaderSummary("loot", total, 0, total, 0, 0);
}

// 4. containers
DragonWildsContainerLoader::DragonWildsContainerLoader() : DragonWildsModLoaderBase("containers") { PS::ContainerDefinitions::ClearAll(); }
DragonWildsContainerLoader::~DragonWildsContainerLoader() { PS::ContainerDefinitions::ClearAll(); }
bool DragonWildsContainerLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsContainerLoader::OnInitialize() { return true; }
void DragonWildsContainerLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[CONTAINERS] {}: container declarations apply after a game restart.\n"), owner);
}
void DragonWildsContainerLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("containers", L"CONTAINERS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::ContainerDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewContainers.size() + parsed.Containers.size();
        PS::ContainerDefinitions::NewContainerRegistry().Add(std::move(parsed.NewContainers));
        PS::ContainerDefinitions::ContainerPatchRegistry().Add(std::move(parsed.Containers));
        return n;
    });
}
void DragonWildsContainerLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::ContainerDefinitions::NewContainerRegistry().Size();
    const auto patched = PS::ContainerDefinitions::ContainerPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("containers", added + patched, added, patched, 0, 0);
}

// 5. perks
DragonWildsPerkLoader::DragonWildsPerkLoader() : DragonWildsModLoaderBase("perks") { PS::PerkDefinitions::ClearAll(); }
DragonWildsPerkLoader::~DragonWildsPerkLoader() { PS::PerkDefinitions::ClearAll(); }
bool DragonWildsPerkLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsPerkLoader::OnInitialize() { return true; }
void DragonWildsPerkLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[PERKS] {}: perk declarations apply after a game restart.\n"), owner);
}
void DragonWildsPerkLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("perks", L"PERKS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::PerkDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewPerks.size() + parsed.Perks.size();
        PS::PerkDefinitions::NewPerkRegistry().Add(std::move(parsed.NewPerks));
        PS::PerkDefinitions::PerkPatchRegistry().Add(std::move(parsed.Perks));
        return n;
    });
}
void DragonWildsPerkLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::PerkDefinitions::NewPerkRegistry().Size();
    const auto patched = PS::PerkDefinitions::PerkPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("perks", added + patched, added, patched, 0, 0);
}

// 6. weaponeffects
DragonWildsWeaponEffectLoader::DragonWildsWeaponEffectLoader() : DragonWildsModLoaderBase("weaponeffects") { PS::WeaponEffectDefinitions::ClearAll(); }
DragonWildsWeaponEffectLoader::~DragonWildsWeaponEffectLoader() { PS::WeaponEffectDefinitions::ClearAll(); }
bool DragonWildsWeaponEffectLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsWeaponEffectLoader::OnInitialize() { return true; }
void DragonWildsWeaponEffectLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[WEAPONEFFECTS] {}: weapon effect declarations apply after a game restart.\n"), owner);
}
void DragonWildsWeaponEffectLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("weaponeffects", L"WEAPONEFFECTS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::WeaponEffectDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewEffects.size() + parsed.Effects.size();
        PS::WeaponEffectDefinitions::NewEffectRegistry().Add(std::move(parsed.NewEffects));
        PS::WeaponEffectDefinitions::EffectPatchRegistry().Add(std::move(parsed.Effects));
        return n;
    });
}
void DragonWildsWeaponEffectLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::WeaponEffectDefinitions::NewEffectRegistry().Size();
    const auto patched = PS::WeaponEffectDefinitions::EffectPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("weaponeffects", added + patched, added, patched, 0, 0);
}

// 7. abilities
DragonWildsAbilityLoader::DragonWildsAbilityLoader() : DragonWildsModLoaderBase("abilities") { PS::AbilityDefinitions::ClearAll(); }
DragonWildsAbilityLoader::~DragonWildsAbilityLoader() { PS::AbilityDefinitions::ClearAll(); }
bool DragonWildsAbilityLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsAbilityLoader::OnInitialize() { return true; }
void DragonWildsAbilityLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[ABILITIES] {}: ability declarations apply after a game restart.\n"), owner);
}
void DragonWildsAbilityLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("abilities", L"ABILITIES", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::AbilityDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewAbilities.size() + parsed.Abilities.size();
        PS::AbilityDefinitions::NewAbilityRegistry().Add(std::move(parsed.NewAbilities));
        PS::AbilityDefinitions::AbilityPatchRegistry().Add(std::move(parsed.Abilities));
        return n;
    });
}
void DragonWildsAbilityLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::AbilityDefinitions::NewAbilityRegistry().Size();
    const auto patched = PS::AbilityDefinitions::AbilityPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("abilities", added + patched, added, patched, 0, 0);
}

// 8. followers
DragonWildsFollowerLoader::DragonWildsFollowerLoader() : DragonWildsModLoaderBase("followers") { PS::FollowerDefinitions::ClearAll(); }
DragonWildsFollowerLoader::~DragonWildsFollowerLoader() { PS::FollowerDefinitions::ClearAll(); }
bool DragonWildsFollowerLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsFollowerLoader::OnInitialize() { return true; }
void DragonWildsFollowerLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[FOLLOWERS] {}: follower declarations apply after a game restart.\n"), owner);
}
void DragonWildsFollowerLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("followers", L"FOLLOWERS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::FollowerDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewFollowers.size() + parsed.Followers.size();
        PS::FollowerDefinitions::NewFollowerRegistry().Add(std::move(parsed.NewFollowers));
        PS::FollowerDefinitions::FollowerPatchRegistry().Add(std::move(parsed.Followers));
        return n;
    });
}
void DragonWildsFollowerLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::FollowerDefinitions::NewFollowerRegistry().Size();
    const auto patched = PS::FollowerDefinitions::FollowerPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("followers", added + patched, added, patched, 0, 0);
}

// 9. ai
DragonWildsAILoader::DragonWildsAILoader() : DragonWildsModLoaderBase("ai") { PS::AIDefinitions::ClearAll(); }
DragonWildsAILoader::~DragonWildsAILoader() { PS::AIDefinitions::ClearAll(); }
bool DragonWildsAILoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsAILoader::OnInitialize() { return true; }
void DragonWildsAILoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[AI] {}: AI declarations apply after a game restart.\n"), owner);
}
void DragonWildsAILoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("ai", L"AI", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::AIDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewAI.size() + parsed.AI.size();
        PS::AIDefinitions::NewAIRegistry().Add(std::move(parsed.NewAI));
        PS::AIDefinitions::AIPatchRegistry().Add(std::move(parsed.AI));
        return n;
    });
}
void DragonWildsAILoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::AIDefinitions::NewAIRegistry().Size();
    const auto patched = PS::AIDefinitions::AIPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("ai", added + patched, added, patched, 0, 0);
}

// 10. weather
DragonWildsWeatherLoader::DragonWildsWeatherLoader() : DragonWildsModLoaderBase("weather") { PS::WeatherDefinitions::ClearAll(); }
DragonWildsWeatherLoader::~DragonWildsWeatherLoader() { PS::WeatherDefinitions::ClearAll(); }
bool DragonWildsWeatherLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsWeatherLoader::OnInitialize() { return true; }
void DragonWildsWeatherLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[WEATHER] {}: weather declarations apply after a game restart.\n"), owner);
}
void DragonWildsWeatherLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("weather", L"WEATHER", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::WeatherDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewProfiles.size() + parsed.Profiles.size() + parsed.RegionalWeather.size();
        PS::WeatherDefinitions::NewProfileRegistry().Add(std::move(parsed.NewProfiles));
        PS::WeatherDefinitions::ProfilePatchRegistry().Add(std::move(parsed.Profiles));
        PS::WeatherDefinitions::RegionalWeatherRegistry().Add(std::move(parsed.RegionalWeather));
        return n;
    });
}
void DragonWildsWeatherLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::WeatherDefinitions::NewProfileRegistry().Size();
    const auto patched = PS::WeatherDefinitions::ProfilePatchRegistry().Size() + PS::WeatherDefinitions::RegionalWeatherRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("weather", added + patched, added, patched, 0, 0);
}

// 11. notifications
DragonWildsNotificationLoader::DragonWildsNotificationLoader() : DragonWildsModLoaderBase("notifications") { PS::NotificationDefinitions::ClearAll(); }
DragonWildsNotificationLoader::~DragonWildsNotificationLoader() { PS::NotificationDefinitions::ClearAll(); }
bool DragonWildsNotificationLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsNotificationLoader::OnInitialize() { return true; }
void DragonWildsNotificationLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[NOTIFICATIONS] {}: notification declarations apply after a game restart.\n"), owner);
}
void DragonWildsNotificationLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("notifications", L"NOTIFICATIONS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::NotificationDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewFTUE.size() + parsed.FTUE.size() + parsed.NewFixedText.size() + parsed.FixedText.size();
        PS::NotificationDefinitions::NewFTUERegistry().Add(std::move(parsed.NewFTUE));
        PS::NotificationDefinitions::FTUEPatchRegistry().Add(std::move(parsed.FTUE));
        PS::NotificationDefinitions::NewFixedTextRegistry().Add(std::move(parsed.NewFixedText));
        PS::NotificationDefinitions::FixedTextPatchRegistry().Add(std::move(parsed.FixedText));
        return n;
    });
}
void DragonWildsNotificationLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::NotificationDefinitions::NewFTUERegistry().Size() + PS::NotificationDefinitions::NewFixedTextRegistry().Size();
    const auto patched = PS::NotificationDefinitions::FTUEPatchRegistry().Size() + PS::NotificationDefinitions::FixedTextPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("notifications", added + patched, added, patched, 0, 0);
}

// 12. hooks
DragonWildsHookLoader::DragonWildsHookLoader() : DragonWildsModLoaderBase("hooks") { PS::HookDefinitions::ClearAll(); }
DragonWildsHookLoader::~DragonWildsHookLoader() { PS::HookDefinitions::ClearAll(); }
bool DragonWildsHookLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsHookLoader::OnInitialize() { return true; }
void DragonWildsHookLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[HOOKS] {}: hook declarations apply after a game restart.\n"), owner);
}
void DragonWildsHookLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("hooks", L"HOOKS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::HookDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewPlayerHooks.size() + parsed.PlayerHooks.size()
            + parsed.NewWorldHooks.size() + parsed.WorldHooks.size();
        PS::HookDefinitions::NewPlayerHookRegistry().Add(std::move(parsed.NewPlayerHooks));
        PS::HookDefinitions::HookPatchRegistry().Add(std::move(parsed.PlayerHooks));
        PS::HookDefinitions::NewWorldHookRegistry().Add(std::move(parsed.NewWorldHooks));
        PS::HookDefinitions::HookPatchRegistry().Add(std::move(parsed.WorldHooks));
        return n;
    });
}
void DragonWildsHookLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::HookDefinitions::NewPlayerHookRegistry().Size() + PS::HookDefinitions::NewWorldHookRegistry().Size();
    const auto patched = PS::HookDefinitions::HookPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("hooks", added + patched, added, patched, 0, 0);
}

// 13. difficulty
DragonWildsDifficultyLoader::DragonWildsDifficultyLoader() : DragonWildsModLoaderBase("difficulty") { PS::DifficultyDefinitions::ClearAll(); }
DragonWildsDifficultyLoader::~DragonWildsDifficultyLoader() { PS::DifficultyDefinitions::ClearAll(); }
bool DragonWildsDifficultyLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsDifficultyLoader::OnInitialize() { return true; }
void DragonWildsDifficultyLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[DIFFICULTY] {}: difficulty declarations apply after a game restart.\n"), owner);
}
void DragonWildsDifficultyLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("difficulty", L"DIFFICULTY", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::DifficultyDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewSettings.size() + parsed.Settings.size();
        PS::DifficultyDefinitions::NewSettingRegistry().Add(std::move(parsed.NewSettings));
        PS::DifficultyDefinitions::SettingPatchRegistry().Add(std::move(parsed.Settings));
        return n;
    });
}
void DragonWildsDifficultyLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::DifficultyDefinitions::NewSettingRegistry().Size();
    const auto patched = PS::DifficultyDefinitions::SettingPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("difficulty", added + patched, added, patched, 0, 0);
}

// 14. emotes
DragonWildsEmoteLoader::DragonWildsEmoteLoader() : DragonWildsModLoaderBase("emotes") { PS::EmoteDefinitions::ClearAll(); }
DragonWildsEmoteLoader::~DragonWildsEmoteLoader() { PS::EmoteDefinitions::ClearAll(); }
bool DragonWildsEmoteLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsEmoteLoader::OnInitialize() { return true; }
void DragonWildsEmoteLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[EMOTES] {}: emote declarations apply after a game restart.\n"), owner);
}
void DragonWildsEmoteLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("emotes", L"EMOTES", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::EmoteDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewEmotes.size() + parsed.Emotes.size();
        PS::EmoteDefinitions::NewEmoteRegistry().Add(std::move(parsed.NewEmotes));
        PS::EmoteDefinitions::EmotePatchRegistry().Add(std::move(parsed.Emotes));
        return n;
    });
}
void DragonWildsEmoteLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::EmoteDefinitions::NewEmoteRegistry().Size();
    const auto patched = PS::EmoteDefinitions::EmotePatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("emotes", added + patched, added, patched, 0, 0);
}

// 15. statuseffects
DragonWildsStatusEffectLoader::DragonWildsStatusEffectLoader() : DragonWildsModLoaderBase("statuseffects") { PS::StatusEffectDefinitions::ClearAll(); }
DragonWildsStatusEffectLoader::~DragonWildsStatusEffectLoader() { PS::StatusEffectDefinitions::ClearAll(); }
bool DragonWildsStatusEffectLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsStatusEffectLoader::OnInitialize() { return true; }
void DragonWildsStatusEffectLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[STATUSEFFECTS] {}: status effect declarations apply after a game restart.\n"), owner);
}
void DragonWildsStatusEffectLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("statuseffects", L"STATUSEFFECTS", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::StatusEffectDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.NewStatusEffects.size() + parsed.StatusEffects.size();
        PS::StatusEffectDefinitions::NewStatusEffectRegistry().Add(std::move(parsed.NewStatusEffects));
        PS::StatusEffectDefinitions::StatusEffectPatchRegistry().Add(std::move(parsed.StatusEffects));
        return n;
    });
}
void DragonWildsStatusEffectLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto added = PS::StatusEffectDefinitions::NewStatusEffectRegistry().Size();
    const auto patched = PS::StatusEffectDefinitions::StatusEffectPatchRegistry().Size();
    if (added + patched > 0) PS::LoaderSummary("statuseffects", added + patched, added, patched, 0, 0);
}

// 16. runecrafting
DragonWildsRunecraftingLoader::DragonWildsRunecraftingLoader() : DragonWildsModLoaderBase("runecrafting") { PS::RunecraftingDefinitions::ClearAll(); }
DragonWildsRunecraftingLoader::~DragonWildsRunecraftingLoader() { PS::RunecraftingDefinitions::ClearAll(); }
bool DragonWildsRunecraftingLoader::CanInitialize(const EEngineLifecyclePhase& p) { return p == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsRunecraftingLoader::OnInitialize() { return true; }
void DragonWildsRunecraftingLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[RUNECRAFTING] {}: runecrafting declarations apply after a game restart.\n"), owner);
}
void DragonWildsRunecraftingLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    LoadJsonDomain("runecrafting", L"RUNECRAFTING", path, owner, phase, [](const nlohmann::json& data, const std::string& mod, const std::string& src) {
        auto parsed = PS::RunecraftingDefinitions::Parse(data, mod, src);
        const std::size_t n = parsed.Runecrafting.size() + parsed.Difficulty.size() + parsed.Colors.size();
        PS::RunecraftingDefinitions::RunecraftingRegistry().Add(std::move(parsed.Runecrafting));
        PS::RunecraftingDefinitions::DifficultyRegistry().Add(std::move(parsed.Difficulty));
        PS::RunecraftingDefinitions::ColorRegistry().Add(std::move(parsed.Colors));
        return n;
    });
}
void DragonWildsRunecraftingLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto total = PS::RunecraftingDefinitions::RunecraftingRegistry().Size()
        + PS::RunecraftingDefinitions::DifficultyRegistry().Size()
        + PS::RunecraftingDefinitions::ColorRegistry().Size();
    if (total > 0) PS::LoaderSummary("runecrafting", total, 0, total, 0, 0);
}

} // namespace DragonWilds
