#pragma once
#include "Loader/DragonWildsModLoaderBase.h"
#include "Core/PrayerDefinitions.h"

namespace DragonWilds {
// `prayers` loader: mods/<Mod>/prayers/*.json(c) declares JSON-created PrayerDataAsset /
// GodDataAsset assets and overrides for vanilla or cooked prayers and gods. Declarations are
// read at GameInstanceInit before the data registrar enrolls PrayerDataSubsystem,
// GodDataSubsystem, and SkillPerkSubsystem.
class DragonWildsPrayerLoader final : public DragonWildsModLoaderBase {
public:
    DragonWildsPrayerLoader();
    ~DragonWildsPrayerLoader() override;
protected:
    bool CanInitialize(const EEngineLifecyclePhase&) override;
    bool OnInitialize() override;
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase == EEngineLifecyclePhase::GameInstanceInit; }
    void OnLoad(const std::filesystem::path&, const RC::StringType&, const EEngineLifecyclePhase&) override;
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override;
    void OnAutoReload(const RC::StringType&, const std::filesystem::path&) override;
};
} // namespace DragonWilds
