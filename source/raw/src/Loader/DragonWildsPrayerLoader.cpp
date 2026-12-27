#include "Loader/DragonWildsPrayerLoader.h"
#include "Utility/Config.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Helpers/String.hpp"

using namespace RC;

namespace DragonWilds {
namespace {
bool PrayerDetail() {
    const auto* config = PS::PSConfig::Get();
    return config && config->IsLoaderLoggingEnabled("prayers");
}
} // namespace

DragonWildsPrayerLoader::DragonWildsPrayerLoader() : DragonWildsModLoaderBase("prayers") {
    PS::PrayerDefinitions::ClearAllRegistries();
}

DragonWildsPrayerLoader::~DragonWildsPrayerLoader() {
    PS::PrayerDefinitions::ClearAllRegistries();
}

bool DragonWildsPrayerLoader::CanInitialize(const EEngineLifecyclePhase& phase) {
    return phase == EEngineLifecyclePhase::GameInstanceInit;
}

bool DragonWildsPrayerLoader::OnInitialize() { return true; }

void DragonWildsPrayerLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[PRAYERS] {}: prayer declarations apply after a game restart.\n"), owner);
}

void DragonWildsPrayerLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto mod = to_string(owner);
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
        try {
            const auto source = to_string(relative.generic_wstring());
            const auto newGods = PS::PrayerDefinitions::ParseNewGods(data, mod, source);
            const auto godPatches = PS::PrayerDefinitions::ParseGodPatches(data, mod, source);
            const auto newPrayers = PS::PrayerDefinitions::ParseNewPrayers(data, mod, source);
            const auto prayerPatches = PS::PrayerDefinitions::ParsePrayerPatches(data, mod, source);

            PS::PrayerDefinitions::NewGodRegistry::Get().Add(newGods);
            PS::PrayerDefinitions::GodPatchRegistry::Get().Add(godPatches);
            PS::PrayerDefinitions::NewPrayerRegistry::Get().Add(newPrayers);
            PS::PrayerDefinitions::PrayerPatchRegistry::Get().Add(prayerPatches);

            if (PrayerDetail()) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [PRAYERS][DECLARED] owner='{}' file='{}' new_prayers={} prayer_patches={} new_gods={} god_patches={}; prayers enroll at startup through the data registrar.\n"),
                    owner, relative.generic_wstring(), newPrayers.size(), prayerPatches.size(),
                    newGods.size(), godPatches.size());
            }
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Error>(
                STR("[PRAYERS][REJECTED] owner='{}' file='{}': {}. No prayer declaration from this file is applied.\n"),
                owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
}

void DragonWildsPrayerLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto newPrayers = PS::PrayerDefinitions::NewPrayerRegistry::Get().Snapshot().size();
    const auto prayerPatches = PS::PrayerDefinitions::PrayerPatchRegistry::Get().Snapshot().size();
    const auto newGods = PS::PrayerDefinitions::NewGodRegistry::Get().Snapshot().size();
    const auto godPatches = PS::PrayerDefinitions::GodPatchRegistry::Get().Snapshot().size();
    const auto total = newPrayers + prayerPatches + newGods + godPatches;
    if (total > 0) {
        PS::LoaderSummary("prayers", total, newPrayers + newGods, prayerPatches + godPatches, 0, 0);
    }
}
} // namespace DragonWilds
