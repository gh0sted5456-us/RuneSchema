#pragma once
#include "Loader/DragonWildsModLoaderBase.h"
#include "Core/SpellDefinitions.h"

namespace DragonWilds {
// `spells` loader: mods/<Mod>/spells/*.json(c) declares JSON-created UtilitySpellData assets,
// overrides for cooked/vanilla utility spells, spell combinations, detection FX configs, and
// special-requirement tag text. Declarations are read at GameInstanceInit before the data
// registrar enrolls UtilitySpellDataSubsystem and builds skills/perks.
class DragonWildsSpellLoader final : public DragonWildsModLoaderBase {
public:
    DragonWildsSpellLoader();
    ~DragonWildsSpellLoader() override;
protected:
    bool CanInitialize(const EEngineLifecyclePhase&) override;
    bool OnInitialize() override;
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase == EEngineLifecyclePhase::GameInstanceInit; }
    void OnLoad(const std::filesystem::path&, const RC::StringType&, const EEngineLifecyclePhase&) override;
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override;
    void OnAutoReload(const RC::StringType&, const std::filesystem::path&) override;
};
} // namespace DragonWilds
