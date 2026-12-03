#pragma once
#include "Loader/DragonWildsModLoaderBase.h"
#include "Core/SkillDefinitions.h"
#include "Runtime/ProcessEventDispatch.h"
#include "SDK/WeakObjectHandle.h"
#include <map>
#include <memory>
#include <random>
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
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase==EEngineLifecyclePhase::GameInstanceInit; }
    void OnLoad(const std::filesystem::path&, const RC::StringType&, const EEngineLifecyclePhase&) override;
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override;
    void OnAutoReload(const RC::StringType&, const std::filesystem::path&) override;
private:
    struct Binding { PS::SkillDefinitions::Skill Skill; PS::SkillDefinitions::XPSource Source; };
    struct PerkBinding { PS::SkillDefinitions::Perk Perk; PS::SkillDefinitions::PerkTrigger Trigger; };
    // A perk's PerkUnlockInfo, read once from its cooked asset.
    struct Unlock { std::string Skill; int Level = 0; std::string Problem; };
    void InstallXPSources();
    void Observe(RC::Unreal::UObject* source, RC::Unreal::UFunction* function, void* parameters, const std::string& path);
    void ObservePerks(RC::Unreal::UObject* source, RC::Unreal::UFunction* function, void* parameters, const std::string& path);
    Unlock PerkUnlock(const std::string& perkPath);
    // Hook-time object lookup: a live cached handle, else a find; a blocking load is tried at most once per
    // path every 30 seconds, so a missing asset can't stall every hook call.
    RC::Unreal::UObject* Resolve(const std::string& path);
    struct Resolved { PS::WeakObjectHandle Handle; double RetryAt = 0; };
    std::map<std::string, Resolved> m_resolved;
    // First call of each binding: warns once when its Where names or Subject are not usable parameters.
    void CheckShape(const std::string& label, RC::Unreal::UFunction* function, void* parameters, const nlohmann::json& where, const std::string& subject);
    std::set<std::string> m_shapeChecked;
    // Player controllers for Nearby/Others targets, refreshed at most every 2 seconds.
    std::vector<RC::Unreal::UObject*> Controllers();
    std::vector<PS::WeakObjectHandle> m_controllers;
    double m_controllersAt = -1;
    bool m_installed = false;
    std::map<std::string, int> m_reportsPerLabel;
    void RunAction(const PS::SkillDefinitions::PerkAction& action, RC::Unreal::UObject* target, RC::Unreal::UObject* instigator);
    void Report(const std::string& label, bool warning, const std::string& key, const std::string& message);
    // Removes tracked effects on the player behind `source` whose EndOn lists `event`.
    void EndEffects(RC::Unreal::UObject* source, const char* event);
    // skillFunctionWatch diagnostic: native UFunction enumeration (Lua cannot enumerate functions on UE4SS v4).
    void InstallFunctionWatch();
    std::map<std::string, int> m_watchCalls;
    PS::ProcessEventDispatch::Route m_watchRoute{};
    // With skillFunctionWatch on: logs the reflected layout and live contents of the game's perk classes and
    // what the native perk lookups return per skill, so the Skills panel's perk source can be identified.
    void DumpPerkLayout(const std::string& reason);
    PS::ProcessEventDispatch::Route m_layoutRoute{};
    int m_layoutDumps = 0;
    double m_layoutLast = 0;
    struct ActiveEffects; // Every effect a perk applied, per target pawn; ended by EndOn, RemoveEffect or shutdown.
    std::unique_ptr<ActiveEffects> m_active;

    std::map<std::string, std::vector<Binding>> m_bindings; // Keyed by full function path.
    std::map<std::string, std::vector<PerkBinding>> m_perkBindings; // Keyed by full function path.
    std::map<std::string, Unlock> m_unlocks;
    std::mt19937 m_random{std::random_device{}()};
    PS::ProcessEventDispatch::Route m_route{};
    // Re-adds mod perks to the game's per-skill perk list before a character is possessed (see SkillPerkIndex.h).
    PS::ProcessEventDispatch::Route m_indexRoute{};
    // Moves CharacterSelect AchievementWarning to top-left so modded skill rows never collide with it.
    PS::ProcessEventDispatch::Route m_charSelectLayoutRoute{};
    // Ensures all spell-bearing skills sort ahead of 0-spell mod skills in DA_SkillOrderData (vanilla Spellbook cutoff workaround).
    PS::ProcessEventDispatch::Route m_spellBookOrderRoute{};
    // SpellXP rules: before each spell cast, point the caster's spell-damage XP event at the mod's row while a listed
    // item is worn, and back at the game's own row otherwise.
    void ApplySpellXP(RC::Unreal::UObject* magic);
    struct XPEventHandle { RC::Unreal::UObject* Table = nullptr; RC::Unreal::FName Row{}; PS::WeakObjectHandle Component{}; };
    std::vector<PS::SkillDefinitions::SpellXPRule> m_spellRules;
    // The game's own SpellDamageXpEvent per PlayerMagicComponent; dead components are pruned and live ones restored at shutdown.
    std::map<RC::Unreal::UObject*, XPEventHandle> m_spellOriginals;
    std::map<std::string, bool> m_spellRuleReady; // Rule key -> its table and row resolved.
    PS::ProcessEventDispatch::Route m_spellRoute{};
    PS::SkillDefinitions::Cooldowns m_cooldowns;
    std::set<std::string> m_reported;
    // NewSkills XPFromSkills: when a listed skill gains XP on the host, the JSON skill gains Share x that much.
    struct ShareRule { std::string Owner, Target, Label; double Share = 0; };
    std::map<std::string, std::vector<ShareRule>> m_shares; // Keyed by the folded source skill path.
    void ObserveShares(RC::Unreal::UObject* source, RC::Unreal::UFunction* function, void* parameters);
    // Per skill component and source skill: the last XP total already shared, so one gain is never shared twice.
    std::map<std::pair<RC::Unreal::UObject*, RC::Unreal::UObject*>, int> m_shareSeen;
    // Per controller and rule: XP below one point, carried to the next gain.
    std::map<std::pair<RC::Unreal::UObject*, std::string>, double> m_shareCarry;
};
}
