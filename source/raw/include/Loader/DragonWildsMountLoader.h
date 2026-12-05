#pragma once
#include "Loader/DragonWildsModLoaderBase.h"
#include "Core/MountDefinitions.h"
#include "Runtime/ProcessEventDispatch.h"
#include "SDK/WeakObjectHandle.h"
#include "Unreal/Hooks.hpp"
#include <chrono>
#include <set>
#include <string>
#include <vector>

namespace DragonWilds {
// `mounts` loader: mods/<Mod>/mounts/*.json(c) declares JSON-created MountDataAsset variants,
// native cooked custom MountDataAsset enrollments (without requiring GameFeatureData or AssetRegistry.bin),
// non-destructive Spellbook MountListsData category injection, ConsumableMountUnlocker generation/binding,
// server-authority unlock triggers (UnlockByDefault, UnlockOnQuest, UnlockOnSkill), and player runtime
// ActorComponent attachment on ADominionPlayerCharacter.
class DragonWildsMountLoader final : public DragonWildsModLoaderBase {
public:
    DragonWildsMountLoader();
    ~DragonWildsMountLoader() override;

    struct UnlockRule {
        std::string MountPath;
        bool ByDefault = false;
        std::string QuestId;
        std::optional<PS::MountDefinitions::MountSkillUnlockSpec> SkillUnlock;
        mutable PS::WeakObjectHandle CachedQuestObj;
        mutable PS::WeakObjectHandle CachedSkillObj;
        // A quest or skill that is not found is searched again only after this, not on every XP or quest event
        // (an id that never matches would otherwise rescan every QuestData object per tick).
        mutable std::chrono::steady_clock::time_point QuestMissUntil{}, SkillMissUntil{};
    };
    static constexpr std::chrono::seconds UnlockLookupRetry{10};

protected:
    bool CanInitialize(const EEngineLifecyclePhase&) override;
    bool OnInitialize() override;
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase == EEngineLifecyclePhase::GameInstanceInit; }
    void OnLoad(const std::filesystem::path&, const RC::StringType&, const EEngineLifecyclePhase&) override;
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override;
    void OnAutoReload(const RC::StringType&, const std::filesystem::path&) override;

private:
    void InstallRuntimeHooks();
    void StopRuntimeHooks() noexcept;
    void InitializePlayerSubject(RC::Unreal::UObject* subject, bool hasPlayerComponents, bool hasBridgeProfiles, bool hasUnlockRules);
    void EvaluateUnlockRulesForSubject(RC::Unreal::UObject* subject);
    void EvaluateUnlockRulesForAllPlayers();

    std::set<RC::Unreal::UObject*> m_createdObjects;
    std::vector<UnlockRule> m_unlockRules;
    RC::Unreal::Hook::GlobalCallbackId m_beginPlayHook = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_initGameStateHook = RC::Unreal::Hook::ERROR_ID;
    PS::ProcessEventDispatch::Route m_spellBookUiRoute;
    PS::ProcessEventDispatch::Route m_playerLifecycleRoute;
    PS::ProcessEventDispatch::Route m_mountBridgeRoute;
};
} // namespace DragonWilds
