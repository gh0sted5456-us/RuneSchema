#pragma once
// Thin GameInstanceInit mod loaders for RuneSchema's 16 extended native domains.
// Each loader parses its mods/<Mod>/<folder>/*.json(c) files into its pure C++
// registry during GameInstanceInit before DragonWildsDataRegistrar enrolls all
// native registries once at startup (zero ticks, zero polling).
#include "Loader/DragonWildsModLoaderBase.h"

namespace DragonWilds {

#define RUNESCHEMA_DECLARE_EXTENDED_LOADER(ClassName) \
class ClassName final : public DragonWildsModLoaderBase { \
public: \
    ClassName(); \
    ~ClassName() override; \
protected: \
    bool CanInitialize(const EEngineLifecyclePhase&) override; \
    bool OnInitialize() override; \
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase == EEngineLifecyclePhase::GameInstanceInit; } \
    void OnLoad(const std::filesystem::path&, const RC::StringType&, const EEngineLifecyclePhase&) override; \
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override; \
    void OnAutoReload(const RC::StringType&, const std::filesystem::path&) override; \
};

RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsFarmingLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsTreeLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsLootLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsContainerLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsPerkLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsWeaponEffectLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsAbilityLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsFollowerLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsAILoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsWeatherLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsNotificationLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsHookLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsDifficultyLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsEmoteLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsStatusEffectLoader)
RUNESCHEMA_DECLARE_EXTENDED_LOADER(DragonWildsRunecraftingLoader)

#undef RUNESCHEMA_DECLARE_EXTENDED_LOADER

} // namespace DragonWilds
