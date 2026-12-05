#include "Loader/DragonWildsMountLoader.h"
#include "Core/RegistryEnrollment.h"
#include "Generator/CharacterNativeData.h"
#include "Loader/MountBridgeRuntime.h"
#include "Loader/MountRuntime.h"
#include "Loader/SpellBookSkillOrderFix.h"
#include "Utility/Config.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Helpers/String.hpp"

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
namespace {
bool MountDetail() {
    const auto* config = PS::PSConfig::Get();
    return config && config->IsLoaderLoggingEnabled("mounts");
}

bool MatchesQuestIdentifier(UObject* questObj, const std::string& wantedFolded) {
    if (!questObj || wantedFolded.empty()) return false;
    if (PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(questObj->GetName())) == wantedFolded) return true;
    if (PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(questObj->GetPathName())) == wantedFolded) return true;
    for (const auto* field : {TEXT("PersistenceID"), TEXT("InternalName")}) {
        if (auto* prop = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(questObj->GetClassPrivate(), field));
            prop && prop->GetArrayDim() == 1) {
            const auto& chars = prop->GetPropertyValue(prop->ContainerPtrToValuePtr<void>(questObj)).GetCharArray();
            if (chars.Num() > 1 && chars.GetData()) {
                const auto val = RC::to_string(RC::StringType(chars.GetData(), chars.Num() - 1));
                if (PS::CookedPakRegistryManifest::Detail::Fold(val) == wantedFolded) return true;
            }
        }
    }
    return false;
}

bool PlayerHasCompletedQuest(UObject* characterOrCtrl, const DragonWildsMountLoader::UnlockRule& rule) {
    if (!characterOrCtrl || rule.QuestId.empty()) return false;
    auto* ctrlClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerControllerBase"));
    UObject* character = nullptr;
    UObject* ctrl = nullptr;
    MountRuntime::Detail::ResolvePlayerCharacterAndController(characterOrCtrl, character, ctrl);
    (void)character;
    if (!MountRuntime::Detail::Usable(ctrl) || (ctrlClass && !ctrl->IsA(ctrlClass))) return false;

    auto* questCompClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.QuestProgressComponent"));
    if (!questCompClass) return false;
    auto* actorCtrl = static_cast<AActor*>(ctrl);
    const auto comps = actorCtrl->GetComponentsByClass(questCompClass);
    if (comps.Num() <= 0 || !MountRuntime::Detail::Usable(comps[0])) return false;
    UObject* questComp = comps[0];

    auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
        nullptr, nullptr, TEXT("/Script/Dominion.QuestProgressComponent:GetQuestState"), false);
    auto* questDataClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.QuestData"));
    if (!fn || !questDataClass) return false;

    UObject* matchedQuest = rule.CachedQuestObj.Get();
    if (!MountRuntime::Detail::Usable(matchedQuest) || !matchedQuest->IsA(questDataClass)) {
        matchedQuest = nullptr;
        const auto now = std::chrono::steady_clock::now();
        if (now < rule.QuestMissUntil) return false;
        rule.QuestMissUntil = now + DragonWildsMountLoader::UnlockLookupRetry; // cleared below when the quest is found
        const auto wanted = PS::CookedPakRegistryManifest::Detail::Fold(rule.QuestId);
        TArray<UObject*> quests;
        UECustom::UObjectGlobals::GetObjectsOfClass(questDataClass, quests, true);
        for (auto* q : quests) {
            if (MountRuntime::Detail::Usable(q) && MatchesQuestIdentifier(q, wanted)) {
                matchedQuest = q;
                rule.CachedQuestObj.Assign(q);
                rule.QuestMissUntil = {};
                break;
            }
        }
    }
    if (!matchedQuest) return false;

    try {
        ActorHelper::FunctionCall getState(questComp, TEXT("/Script/Dominion.QuestProgressComponent:GetQuestState"));
        getState.Arg(TEXT("QuestData"), matchedQuest).Invoke();
        // EQuestState::Completed == 2 in Dominion
        return getState.Result<std::uint8_t>() == 2;
    } catch (...) {
        return false;
    }
}

bool PlayerMeetsSkillLevel(UObject* characterOrCtrl, const DragonWildsMountLoader::UnlockRule& rule) {
    if (!characterOrCtrl || !rule.SkillUnlock.has_value() || rule.SkillUnlock->Skill.empty()) return false;
    const auto& spec = *rule.SkillUnlock;
    UObject* character = nullptr;
    UObject* ctrl = nullptr;
    MountRuntime::Detail::ResolvePlayerCharacterAndController(characterOrCtrl, character, ctrl);
    if (!MountRuntime::Detail::Usable(ctrl) && !MountRuntime::Detail::Usable(character)) return false;

    auto* skillCompClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.SkillComponent"));
    auto* skillDataClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.SkillData"));
    if (!skillCompClass || !skillDataClass) return false;

    UObject* skillObj = rule.CachedSkillObj.Get();
    if (!MountRuntime::Detail::Usable(skillObj) || !skillObj->IsA(skillDataClass)) {
        const auto now = std::chrono::steady_clock::now();
        if (now < rule.SkillMissUntil) return false;
        skillObj = MountRuntime::Detail::ResolveAssetBlocking(spec.Skill);
        if (!MountRuntime::Detail::Usable(skillObj) || !skillObj->IsA(skillDataClass)) {
            rule.SkillMissUntil = now + DragonWildsMountLoader::UnlockLookupRetry;
            return false;
        }
        rule.CachedSkillObj.Assign(skillObj);
        rule.SkillMissUntil = {};
    }

    // In Dominion, USkillComponent lives on ADominionPlayerControllerBase (verified in CharacterNativeData::SkillLevel).
    if (MountRuntime::Detail::Usable(ctrl)) {
        try {
            return PS::CharacterNativeData::SkillLevel(ctrl, skillObj) >= spec.Level;
        } catch (...) {}
        if (ctrl->IsA<AActor>()) {
            const auto comps = static_cast<AActor*>(ctrl)->GetComponentsByClass(skillCompClass);
            if (comps.Num() > 0 && MountRuntime::Detail::Usable(comps[0])) {
                try {
                    ActorHelper::FunctionCall getLevel(comps[0], TEXT("/Script/Dominion.SkillComponent:GetSkillLevel"));
                    getLevel.Arg(TEXT("SkillData"), skillObj).Invoke();
                    return getLevel.Result<int32>() >= spec.Level;
                } catch (...) {}
            }
        }
    }
    if (MountRuntime::Detail::Usable(character) && character->IsA<AActor>()) {
        const auto comps = static_cast<AActor*>(character)->GetComponentsByClass(skillCompClass);
        if (comps.Num() > 0 && MountRuntime::Detail::Usable(comps[0])) {
            try {
                ActorHelper::FunctionCall getLevel(comps[0], TEXT("/Script/Dominion.SkillComponent:GetSkillLevel"));
                getLevel.Arg(TEXT("SkillData"), skillObj).Invoke();
                return getLevel.Result<int32>() >= spec.Level;
            } catch (...) {}
        }
    }
    return false;
}
} // namespace

DragonWildsMountLoader::DragonWildsMountLoader() : DragonWildsModLoaderBase("mounts") {
    SetDisplayName(TEXT("Mounts Loader"));
    PS::MountDefinitions::ClearAllRegistries();
}

DragonWildsMountLoader::~DragonWildsMountLoader() {
    StopRuntimeHooks();
    for (auto* obj : m_createdObjects) {
        if (MountRuntime::Detail::Usable(obj) && obj->IsRootSet()) obj->ClearRootSet();
    }
    m_createdObjects.clear();
    PS::MountDefinitions::ClearAllRegistries();
}

bool DragonWildsMountLoader::CanInitialize(const EEngineLifecyclePhase& phase) {
    return phase == EEngineLifecyclePhase::GameInstanceInit;
}

bool DragonWildsMountLoader::OnInitialize() { return true; }

void DragonWildsMountLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[MOUNTS] {}: mount declarations apply after a game restart.\n"), owner);
}

void DragonWildsMountLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto mod = to_string(owner);
    try {
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
        const auto source = to_string(relative.generic_wstring());
        try {
            const auto parsed = PS::MountDefinitions::ParseDocument(data, mod, source);
            // All-or-nothing: nothing from this file is registered unless every declaration in it is accepted.
            PS::MountDefinitions::Declare(parsed);

            if (MountDetail()) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [MOUNTS][DECLARED] owner='{}' file='{}' new_mounts={} cooked_mounts={} categories={} player_components={}.\n"),
                    owner, relative.generic_wstring(), parsed.NewMounts.size(), parsed.CookedMounts.size(),
                    parsed.Categories.size(), parsed.PlayerComponents.size());
            }
        } catch (const std::exception& error) {
            PS::RegistryEnrollment::Reject(mod + "/" + source, error.what(), PS::RegistryEnrollment::IdentityKind::Mount);
            PS::Log<LogLevel::Error>(
                STR("[MOUNTS][REJECTED] owner='{}' file='{}': {}. No mount declaration from this file is applied.\n"),
                owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
    } catch (const std::exception& error) {
        // Files that could not be read or parsed (and an unreadable mounts folder) never reach the callback above.
        // Their mounts are missing from this session's registry, so save cleanup must not treat saved mount records
        // as orphaned: rejecting the Mount identity lane keeps them.
        PS::RegistryEnrollment::Reject(mod + "/mounts", error.what(), PS::RegistryEnrollment::IdentityKind::Mount);
        throw;
    }
}

void DragonWildsMountLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    // Every return below means this session's declarations are complete; an exception leaves them unfinished, so
    // save cleanup keeps generated unlocker items (MountDefinitions::DeclarationsFinalized).
    struct Finalized { ~Finalized() { if (!std::uncaught_exceptions()) PS::MountDefinitions::DeclarationsFinalized = true; } } finalized;

    // Category DefaultMount keys may name a NewMount from a file of the same mod that loaded later.
    for (const auto& cat : PS::MountDefinitions::MountCategoryRegistry::Get().ResolvePendingDefaultMounts()) {
        const auto reason = "Category '" + cat.Tag + "' DefaultMount names no NewMounts key of mod '" + cat.Owner + "'";
        PS::RegistryEnrollment::Reject(cat.Owner + "/" + cat.Source, reason, PS::RegistryEnrollment::IdentityKind::Mount);
        PS::Log<LogLevel::Error>(STR("[MOUNTS][REJECTED] owner='{}' file='{}': {}. The category keeps the game's default mount.\n"),
            PS::ToWideSafe(cat.Owner), PS::ToWideSafe(cat.Source), PS::ToWideSafe(reason));
    }

    const auto newMounts = PS::MountDefinitions::NewMountRegistry::Get().Snapshot();
    const auto cookedMounts = PS::MountDefinitions::CookedMountRegistry::Get().Snapshot();
    const auto categories = PS::MountDefinitions::MountCategoryRegistry::Get().Snapshot();
    const auto playerComponents = PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot();
    const auto bridgeProfiles = PS::MountDefinitions::MountBridgeProfileRegistry::Get().Snapshot();

    // Exclude internal auto-injected BPC_RuneSchemaMountBridge_C when counting user-declared entries.
    std::size_t userComponents = 0;
    const auto sharedBridgeFolded = PS::CookedPakRegistryManifest::Detail::Fold(
        PS::MountDefinitions::SharedMountBridgeComponentClassPath);
    for (const auto& comp : playerComponents) {
        if (PS::CookedPakRegistryManifest::Detail::Fold(comp.ClassPath) != sharedBridgeFolded) {
            ++userComponents;
        }
    }
    const auto totalDeclared = newMounts.size() + cookedMounts.size() + categories.size() + userComponents;
    if (totalDeclared == 0 && bridgeProfiles.empty()) return;

    m_unlockRules.clear();
    std::vector<std::string> networkRows;
    std::size_t builtNew = 0, enrolledCooked = 0, failed = 0;

    const auto fold = [](const std::string& s) { return PS::CookedPakRegistryManifest::Detail::Fold(s); };
    const auto recordUnlockRule = [&](const std::string& mountPath, const PS::MountDefinitions::MountOverrides& cfg) {
        if (cfg.UnlockByDefault || !cfg.UnlockOnQuest.empty() || cfg.UnlockOnSkill.has_value()) {
            m_unlockRules.push_back(UnlockRule{mountPath, cfg.UnlockByDefault, cfg.UnlockOnQuest, cfg.UnlockOnSkill, {}, {}});
        }
    };

    for (const auto& mount : newMounts) {
        try {
            (void)MountRuntime::BuildNewMount(mount, m_createdObjects);
            recordUnlockRule(mount.Path, mount.Config);
            networkRows.push_back("new|" + fold(mount.Path) + "|" + fold(mount.PrimaryAssetId));
            ++builtNew;
            if (MountDetail()) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [MOUNTS][NEW] owner='{}' mount='{}' primary_id='{}' registered with AssetManager.\n"),
                    PS::ToWideSafe(mount.Owner), PS::ToWideSafe(mount.Path), PS::ToWideSafe(mount.PrimaryAssetId));
            }
        } catch (const std::exception& error) {
            ++failed;
            PS::RegistryEnrollment::Reject(mount.Owner + "/" + mount.Source, error.what(), PS::RegistryEnrollment::IdentityKind::Mount);
            PS::RegistryEnrollment::RecordDeclaration(mount.Owner, mount.Source, "NewMounts: " + std::string(error.what()));
            PS::Log<LogLevel::Warning>(
                STR("[MOUNTS][NEW][SKIPPED] owner='{}' mount='{}': {}.\n"),
                PS::ToWideSafe(mount.Owner), PS::ToWideSafe(mount.Path), PS::ToWideSafe(error.what()));
        }
    }

    for (const auto& mount : cookedMounts) {
        try {
            (void)MountRuntime::EnrollCookedMount(mount, m_createdObjects);
            recordUnlockRule(mount.Path, mount.Config);
            networkRows.push_back("cooked|" + fold(mount.Path) + "|" + fold(mount.PrimaryAssetId));
            ++enrolledCooked;
            if (MountDetail()) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [MOUNTS][COOKED] owner='{}' mount='{}' primary_id='{}' registered with AssetManager.\n"),
                    PS::ToWideSafe(mount.Owner), PS::ToWideSafe(mount.Path), PS::ToWideSafe(mount.PrimaryAssetId));
            }
        } catch (const std::exception& error) {
            ++failed;
            PS::RegistryEnrollment::Reject(mount.Owner + "/" + mount.Source, error.what(), PS::RegistryEnrollment::IdentityKind::Mount);
            PS::RegistryEnrollment::RecordDeclaration(mount.Owner, mount.Source, "Mounts: " + std::string(error.what()));
            PS::Log<LogLevel::Warning>(
                STR("[MOUNTS][COOKED][SKIPPED] owner='{}' mount='{}': {}.\n"),
                PS::ToWideSafe(mount.Owner), PS::ToWideSafe(mount.Path), PS::ToWideSafe(error.what()));
        }
    }

    for (const auto& comp : playerComponents) {
        networkRows.push_back("comp|" + fold(comp.ClassPath) + "|" + (comp.Client ? "1" : "0") + (comp.Server ? "1" : "0"));
    }
    if (!networkRows.empty()) {
        std::ranges::sort(networkRows);
        PS::NetworkIdentityState::Publish("mounts:Declared", PS::NetworkIdentityPlan::Fingerprint(networkRows));
    }

    const auto injectedCategories = MountRuntime::SyncSpellBookMountCategories();
    if (injectedCategories > 0 && MountDetail()) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [MOUNTS][UI] Injected {} custom MountListsData categor{} into WBP_SpellBookScreen_C.\n"),
            injectedCategories, injectedCategories == 1 ? STR("y") : STR("ies"));
    }

    InstallRuntimeHooks();
    PS::LoaderSummary(
        "mounts",
        totalDeclared,
        builtNew,
        enrolledCooked + categories.size() + userComponents,
        injectedCategories,
        failed);
    if (builtNew || enrolledCooked || injectedCategories) {
        PS::Log<LogLevel::Normal>(
            STR("[REGISTRY][MOUNTS][ADDED] count={} categories={} components={} bridge_profiles={} errors={} verified={}.\n"),
            builtNew + enrolledCooked, injectedCategories, playerComponents.size(),
            bridgeProfiles.size(), failed, failed == 0);
    }
}

void DragonWildsMountLoader::InitializePlayerSubject(UObject* subject, bool hasPlayerComponents,
                                                     bool hasBridgeProfiles, bool hasUnlockRules) {
    if (!MountRuntime::Detail::Usable(subject)) return;
    UObject* characterObj = nullptr;
    UObject* ctrlObj = nullptr;
    MountRuntime::Detail::ResolvePlayerCharacterAndController(subject, characterObj, ctrlObj);
    if (MountRuntime::Detail::Usable(characterObj) && characterObj->IsA<AActor>()) {
        auto* playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
        if (!playerClass || characterObj->IsA(playerClass)) {
            auto* charActor = static_cast<AActor*>(characterObj);
            if (hasPlayerComponents) (void)MountRuntime::AttachDeclaredComponentsToPlayer(charActor);
            if (hasBridgeProfiles) MountBridgeRuntime::Controller::Get().BindPlayerMountEvents(charActor);
        }
    }
    if (hasUnlockRules && (MountRuntime::Detail::Usable(characterObj) || MountRuntime::Detail::Usable(ctrlObj))) {
        EvaluateUnlockRulesForSubject(subject);
    }
}

void DragonWildsMountLoader::EvaluateUnlockRulesForSubject(UObject* subject) {
    if (!subject || m_unlockRules.empty()) return;
    for (const auto& rule : m_unlockRules) {
        const bool hasQuestCond = !rule.QuestId.empty();
        const bool hasSkillCond = rule.SkillUnlock.has_value();
        bool shouldUnlock = false;
        if (!hasQuestCond && !hasSkillCond) {
            shouldUnlock = rule.ByDefault;
        } else {
            // Require ALL explicitly authored conditions on the rule (AND semantics) unless ByDefault is explicitly set alone.
            shouldUnlock = true;
            if (hasQuestCond && !PlayerHasCompletedQuest(subject, rule)) {
                shouldUnlock = false;
            }
            if (shouldUnlock && hasSkillCond && !PlayerMeetsSkillLevel(subject, rule)) {
                shouldUnlock = false;
            }
        }
        if (shouldUnlock) {
            (void)MountRuntime::UnlockMountForSubject(subject, rule.MountPath);
        }
    }
}

void DragonWildsMountLoader::EvaluateUnlockRulesForAllPlayers() {
    if (m_unlockRules.empty()) return;
    auto* playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    if (!playerClass) return;
    TArray<UObject*> players;
    UECustom::UObjectGlobals::GetObjectsOfClass(playerClass, players, true);
    for (auto* player : players) {
        if (!MountRuntime::Detail::Usable(player)
            || player->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject))) continue;
        EvaluateUnlockRulesForSubject(player);
    }
}

void DragonWildsMountLoader::InstallRuntimeHooks() {
    StopRuntimeHooks();

    const bool hasCategories = !PS::MountDefinitions::MountCategoryRegistry::Get().Snapshot().empty();
    const bool hasPlayerComponents = !PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot().empty();
    const bool hasBridgeProfiles = !PS::MountDefinitions::MountBridgeProfileRegistry::Get().Snapshot().empty();
    const bool hasUnlockRules = !m_unlockRules.empty();

    if (hasBridgeProfiles) {
        Hook::FCallbackOptions resetOpts{};
        resetOpts.OwnerModName = TEXT("RuneSchema");
        resetOpts.HookName = TEXT("RuneSchemaMountsWorldReset");
        m_initGameStateHook = Hook::RegisterInitGameStatePreCallback(
            [](Hook::TCallbackIterationData<void>&, AGameModeBase*) {
                MountBridgeRuntime::Controller::Get().Reset();
            },
            resetOpts);
    }

    if ((hasCategories || hasUnlockRules) && !PS::Storefront::IsDedicatedServer()) {
        m_spellBookUiRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Pre,
            {TEXT("Construct"), TEXT("BP_OnActivated")},
            "MountLoaderSpellBookCategories",
            [this, hasCategories, hasUnlockRules](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
                if (PS::SpellBookSkillOrderFix::IsSpellBookScreen(source)) {
                    if (hasUnlockRules) EvaluateUnlockRulesForAllPlayers();
                    if (hasCategories) (void)MountRuntime::SyncSpellBookMountCategories(source);
                }
            });
    }

    if (hasPlayerComponents || hasUnlockRules || hasBridgeProfiles) {
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("RuneSchemaMountsPlayerBeginPlay");
        m_beginPlayHook = Hook::RegisterBeginPlayPostCallback(
            [this, hasPlayerComponents, hasUnlockRules, hasBridgeProfiles](Hook::TCallbackIterationData<void>&, AActor* actor) {
                if (!MountRuntime::Detail::Usable(actor)) return;
                auto* playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
                if (!playerClass || !actor->IsA(playerClass)) return;
                InitializePlayerSubject(actor, hasPlayerComponents, hasBridgeProfiles, hasUnlockRules);
            },
            options);

        // WinGDK + Steam + Co-op + Respawn + Async Save Hydration coverage:
        // Hook::RegisterBeginPlayPostCallback does not fire for gameplay actors in L_World on WinGDK,
        // and APawn::PossessedBy is native C++. ProcessEvent lifecycle/save/progression callbacks
        // reliably initialize PlayerComponents, BPC_RuneSchemaMountBridge, and UnlockOnSkill/UnlockOnQuest
        // across Standalone, Listen Server, Dedicated Server, and Remote Clients with zero idle polling!
        m_playerLifecycleRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Post,
            {TEXT("ReceiveBeginPlay"), TEXT("ClientRestart"), TEXT("ReceivePossessed"),
             TEXT("HandlePossessedPawnChanged"), TEXT("Multicast_Respawn"),
             TEXT("OnInventoryLoadedFromSave"), TEXT("OnPersistentStoreLoadPlayerResult"),
             TEXT("ProcessPlayerStateLoad"), TEXT("LoadStateFromJson"), TEXT("Server_ReceiveLoadFromDisk"),
             TEXT("BP_OnSkillXPChanged"), TEXT("OnQuestStateChanged")},
            "MountLoaderPlayerLifecycle",
            [this, hasPlayerComponents, hasUnlockRules, hasBridgeProfiles](
                Hook::TCallbackIterationData<void>&, UObject* source, UFunction* fn, void*) {
                if (!MountRuntime::Detail::Usable(source) || !fn) return;
                static const FName fnSkillXp(TEXT("BP_OnSkillXPChanged"), FNAME_Add);
                static const FName fnQuestState(TEXT("OnQuestStateChanged"), FNAME_Add);
                const FName fnName = fn->GetNamePrivate();
                if (fnName == fnSkillXp || fnName == fnQuestState) {
                    if (hasUnlockRules) EvaluateUnlockRulesForSubject(source);
                    return;
                }
                // ReceiveBeginPlay fires for every actor in the world: only a player character or controller can
                // be a mount subject, so check that with two cached class tests before any player resolution.
                static const FName fnBeginPlay(TEXT("ReceiveBeginPlay"), FNAME_Add);
                if (fnName == fnBeginPlay) {
                    static UClass* playerClass = nullptr;
                    static UClass* controllerClass = nullptr;
                    if (!playerClass) playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
                    if (!controllerClass) controllerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Engine.PlayerController"));
                    if (!(playerClass && source->IsA(playerClass)) && !(controllerClass && source->IsA(controllerClass))) return;
                }
                InitializePlayerSubject(source, hasPlayerComponents, hasBridgeProfiles, hasUnlockRules);
            });
    }

    if (hasBridgeProfiles) {
        m_mountBridgeRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Post,
            {TEXT("RS_OnMountStateChanged"), TEXT("OnRep_ActiveMountActor"), TEXT("OnRep_ActiveMountId"),
             TEXT("Mount"), TEXT("ServerMount"), TEXT("ServerDismount"),
             TEXT("OnRep_ReplicatedMountState"), TEXT("OnRep_EquippedMountData"),
             TEXT("RS_OnClientInputTimer"), TEXT("ServerUpdateMountFlightInput"),
             TEXT("RS_OnServerFlightTimer"), TEXT("RS_OnClientVisualTimer"),
             TEXT("OnRep_MountConfigPayload"), TEXT("RS_OnMountActorEndPlay"), TEXT("ReceiveEndPlay")},
            "MountLoaderSharedBridge",
            [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* fn, void* parms) {
                MountBridgeRuntime::Controller::Get().OnProcessEventPost(source, fn, parms);
            });
    }
}

void DragonWildsMountLoader::StopRuntimeHooks() noexcept {
    MountBridgeRuntime::Controller::Get().Reset();
    if (m_initGameStateHook != Hook::ERROR_ID) {
        Hook::UnregisterCallback(m_initGameStateHook);
        m_initGameStateHook = Hook::ERROR_ID;
    }
    if (m_beginPlayHook != Hook::ERROR_ID) {
        Hook::UnregisterCallback(m_beginPlayHook);
        m_beginPlayHook = Hook::ERROR_ID;
    }
    PS::ProcessEventDispatch::Remove(m_spellBookUiRoute);
    PS::ProcessEventDispatch::Remove(m_playerLifecycleRoute);
    PS::ProcessEventDispatch::Remove(m_mountBridgeRoute);
}

} // namespace DragonWilds
