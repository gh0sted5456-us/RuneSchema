#pragma once
#include "Loader/DragonWildsModLoaderBase.h"
#include "Core/SkillDefinitions.h"
#include "Runtime/ProcessEventDispatch.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace DragonWilds {
// `skills` loader: mods/<Mod>/skills/*.json(c) declares the mod's cooked SkillData and the game
// functions that award XP to them. Declarations are read at GameInstance startup; the data
// registrar then enrolls the skills into SkillSubsystem before any character is built.
class DragonWildsSkillLoader final : public DragonWildsModLoaderBase {
public:
    DragonWildsSkillLoader();
    ~DragonWildsSkillLoader() override;
protected:
    bool CanInitialize(const EEngineLifecyclePhase&) override;
    bool OnInitialize() override;
    void OnLoad(const std::filesystem::path&, const RC::StringType&, const EEngineLifecyclePhase&) override;
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override;
    void OnAutoReload(const RC::StringType&, const std::filesystem::path&) override;
private:
    struct Binding { PS::SkillDefinitions::Skill Skill; PS::SkillDefinitions::XPSource Source; };
    void InstallXPSources();
    void Observe(RC::Unreal::UObject* source, RC::Unreal::UFunction* function, void* parameters);

    std::map<std::string, std::vector<Binding>> m_bindings; // Keyed by full function path.
    PS::ProcessEventDispatch::Route m_route{};
    PS::SkillDefinitions::Cooldowns m_cooldowns;
    std::set<std::string> m_reported;
};
}
