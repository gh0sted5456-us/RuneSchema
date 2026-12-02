#include "Loader/DragonWildsSpellLoader.h"
#include "Utility/Config.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Helpers/String.hpp"

using namespace RC;

namespace DragonWilds {
namespace {
bool SpellDetail() {
    const auto* config = PS::PSConfig::Get();
    return config && config->IsLoaderLoggingEnabled("spells");
}
} // namespace

DragonWildsSpellLoader::DragonWildsSpellLoader() : DragonWildsModLoaderBase("spells") {
    PS::SpellDefinitions::ClearAllRegistries();
}

DragonWildsSpellLoader::~DragonWildsSpellLoader() {
    PS::SpellDefinitions::ClearAllRegistries();
}

bool DragonWildsSpellLoader::CanInitialize(const EEngineLifecyclePhase& phase) {
    return phase == EEngineLifecyclePhase::GameInstanceInit;
}

bool DragonWildsSpellLoader::OnInitialize() { return true; }

void DragonWildsSpellLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[SPELLS] {}: utility spell declarations apply after a game restart.\n"), owner);
}

void DragonWildsSpellLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto mod = to_string(owner);
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
        try {
            const auto source = to_string(relative.generic_wstring());
            const auto newSpells = PS::SpellDefinitions::ParseNewSpells(data, mod, source);
            const auto patches = PS::SpellDefinitions::ParseUtilitySpellPatches(data, mod, source);
            const auto combinations = PS::SpellDefinitions::ParseCombinations(data, mod, source);
            const auto detectionFX = PS::SpellDefinitions::ParseDetectionFX(data, mod, source);
            const auto requirementText = PS::SpellDefinitions::ParseRequirementText(data, mod, source);

            PS::SpellDefinitions::NewSpellRegistry::Get().Add(newSpells);
            PS::SpellDefinitions::UtilitySpellPatchRegistry::Get().Add(patches);
            PS::SpellDefinitions::CombinationRegistry::Get().Add(combinations);
            PS::SpellDefinitions::DetectionFXRegistry::Get().Add(detectionFX);
            PS::SpellDefinitions::RequirementTextRegistry::Get().Add(requirementText);

            if (SpellDetail()) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [SPELLS][DECLARED] owner='{}' file='{}' new_spells={} patches={} combinations={} detection_fx={} requirement_text={}; utility spells enroll at startup through the data registrar.\n"),
                    owner, relative.generic_wstring(), newSpells.size(), patches.size(),
                    combinations.size(), detectionFX.size(), requirementText.size());
            }
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Error>(
                STR("[SPELLS][REJECTED] owner='{}' file='{}': {}. No spell declaration from this file is applied.\n"),
                owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
}

void DragonWildsSpellLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto newSpells = PS::SpellDefinitions::NewSpellRegistry::Get().Snapshot().size();
    const auto patches = PS::SpellDefinitions::UtilitySpellPatchRegistry::Get().Snapshot().size();
    const auto combinations = PS::SpellDefinitions::CombinationRegistry::Get().Snapshot().size();
    const auto detectionFX = PS::SpellDefinitions::DetectionFXRegistry::Get().Snapshot().size();
    const auto requirementText = PS::SpellDefinitions::RequirementTextRegistry::Get().Snapshot().size();
    const auto total = newSpells + patches + combinations + detectionFX + requirementText;
    if (total > 0) {
        PS::LoaderSummary("spells", total, newSpells, patches + combinations + detectionFX + requirementText, 0, 0);
    }
}
} // namespace DragonWilds
