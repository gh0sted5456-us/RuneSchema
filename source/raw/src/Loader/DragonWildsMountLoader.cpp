#include "Loader/DragonWildsMountLoader.h"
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

bool PlayerHasCompletedQuest(UObject* characterOrCtrl, const std::string& questId) {
    if (!characterOrCtrl || questId.empty()) return false;
    const auto wanted = PS::CookedPakRegistryManifest::Detail::Fold(questId);
    auto* charClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    auto* ctrlClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerControllerBase"));
    UObject* ctrl = nullptr;
    if (ctrlClass && characterOrCtrl->IsA(ctrlClass)) ctrl = characterOrCtrl;
    else if (charClass && characterOrCtrl->IsA(charClass)) ctrl = ActorHelper::GetObjectRef(characterOrCtrl, STR("Controller"));
    if (!MountRuntime::Detail::Usable(ctrl)) return false;

    auto* questCompClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.QuestProgressComponent"));
    if (!questCompClass) return false;
    auto* actorCtrl = static_cast<AActor*>(ctrl);
    const auto comps = actorCtrl->GetComponentsByClass(questCompClass);
    if (comps.Num() <= 0 || !MountRuntime::Detail::Usable(comps[0])) return false;
    UObject* questComp = comps[0];

    auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
        nullptr, nullptr, TEXT("/Script/Dominion.QuestProgressComponent:GetQuestState"), false);
    auto* questSubClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.QuestDataSubsystem"));
    auto* questDataClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.QuestData"));
    if (!fn || !questDataClass) return false;

    UObject* matchedQuest = nullptr;
    TArray<UObject*> quests;
    UECustom::UObjectGlobals::GetObjectsOfClass(questDataClass, quests, true);
    for (auto* q : quests) {
        if (MountRuntime::Detail::Usable(q) && MatchesQuestIdentifier(q, wanted)) {
            matchedQuest = q;
            break;
        }
    }
    (void)questSubClass;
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

bool PlayerMeetsSkillLevel(UObject* characterOrCtrl, const PS::MountDefinitions::MountSkillUnlockSpec& spec) {
    if (!characterOrCtrl || spec.Skill.empty()) return false;
    auto* charClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    auto* ctrlClass = MountRuntime::Detail::FindClass(TEXT("/Script/Engine.Controller"));
    UObject* character = nullptr;
    if (charClass && characterOrCtrl->IsA(charClass)) character = characterOrCtrl;
    else if (ctrlClass && characterOrCtrl->IsA(ctrlClass)) character = ActorHelper::GetObjectRef(characterOrCtrl, STR("Pawn"));
    if (!MountRuntime::Detail::Usable(character) || !charClass || !character->IsA(charClass)) return false;

    auto* skillCompClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.SkillComponent"));
    auto* skillDataClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.SkillData"));
    if (!skillCompClass || !skillDataClass) return false;

    auto* skillObj = MountRuntime::Detail::ResolveAssetBlocking(spec.Skill);
    if (!MountRuntime::Detail::Usable(skillObj) || !skillObj->IsA(skillDataClass)) return false;

    const auto comps = static_cast<AActor*>(character)->GetComponentsByClass(skillCompClass);
    if (comps.Num() <= 0 || !MountRuntime::Detail::Usable(comps[0])) return false;

    try {
        ActorHelper::FunctionCall getLevel(comps[0], TEXT("/Script/Dominion.SkillComponent:GetSkillLevel"));
        getLevel.Arg(TEXT("SkillData"), skillObj).Invoke();
        return getLevel.Result<int32>() >= spec.Level;
    } catch (...) {
        return false;
    }
}
} // namespace

DragonWildsMountLoader::DragonWildsMountLoader() : DragonWildsModLoaderBase("mounts") {
    PS::MountDefinitions::ClearAllRegistries();
}

DragonWildsMountLoader::~DragonWildsMountLoader() {
    StopRuntimeHooks();
    for (auto* obj : m_createdObjects) {
        if (obj && obj->IsRootSet()) obj->ClearRootSet();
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
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
        try {
            const auto source = to_string(relative.generic_wstring());
            const auto parsed = PS::MountDefinitions::ParseDocument(data, mod, source);

            PS::MountDefinitions::NewMountRegistry::Get().Add(parsed.NewMounts);
            PS::MountDefinitions::CookedMountRegistry::Get().Add(parsed.CookedMounts);
            PS::MountDefinitions::MountCategoryRegistry::Get().Add(parsed.Categories);
            PS::MountDefinitions::MountPlayerComponentRegistry::Get().Add(parsed.PlayerComponents);
            PS::MountDefinitions::MountBridgeProfileRegistry::Get().Add(parsed.BridgeProfiles);

            if (MountDetail()) {
                PS::ConsolidatedLog<LogLevel::Normal>(
                    STR("[RuneSchema] [MOUNTS][DECLARED] owner='{}' file='{}' new_mounts={} cooked_mounts={} categories={} player_components={}.\n"),
                    owner, relative.generic_wstring(), parsed.NewMounts.size(), parsed.CookedMounts.size(),
                    parsed.Categories.size(), parsed.PlayerComponents.size());
            }
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Error>(
                STR("[MOUNTS][REJECTED] owner='{}' file='{}': {}. No mount declaration from this file is applied.\n"),
                owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
}

void DragonWildsMountLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;

    const auto newMounts = PS::MountDefinitions::NewMountRegistry::Get().Snapshot();
    const auto cookedMounts = PS::MountDefinitions::CookedMountRegistry::Get().Snapshot();
    const auto categories = PS::MountDefinitions::MountCategoryRegistry::Get().Snapshot();
    const auto playerComponents = PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot();
    const auto totalDeclared = newMounts.size() + cookedMounts.size() + categories.size() + playerComponents.size();
    if (totalDeclared == 0) return;

    m_unlockRules.clear();
    std::vector<std::string> networkRows;
    std::size_t builtNew = 0, enrolledCooked = 0, failed = 0;

    const auto fold = [](const std::string& s) { return PS::CookedPakRegistryManifest::Detail::Fold(s); };
    const auto recordUnlockRule = [&](const std::string& mountPath, const PS::MountDefinitions::MountOverrides& cfg) {
        if (cfg.UnlockByDefault || !cfg.UnlockOnQuest.empty() || cfg.UnlockOnSkill.has_value()) {
            m_unlockRules.push_back(UnlockRule{mountPath, cfg.UnlockByDefault, cfg.UnlockOnQuest, cfg.UnlockOnSkill});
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
    PS::LoaderSummary("mounts", totalDeclared, builtNew, enrolledCooked + categories.size() + playerComponents.size(), 0, failed);
}

void DragonWildsMountLoader::EvaluateUnlockRulesForSubject(UObject* subject) {
    if (!subject || m_unlockRules.empty()) return;
    for (const auto& rule : m_unlockRules) {
        bool shouldUnlock = rule.ByDefault;
        if (!shouldUnlock && !rule.QuestId.empty()) {
            shouldUnlock = PlayerHasCompletedQuest(subject, rule.QuestId);
        }
        if (!shouldUnlock && rule.SkillUnlock.has_value()) {
            shouldUnlock = PlayerMeetsSkillLevel(subject, *rule.SkillUnlock);
        }
        if (shouldUnlock) {
            (void)MountRuntime::UnlockMountForSubject(subject, rule.MountPath);
        }
    }
}

void DragonWildsMountLoader::InstallRuntimeHooks() {
    StopRuntimeHooks();

    const bool hasCategories = !PS::MountDefinitions::MountCategoryRegistry::Get().Snapshot().empty();
    const bool hasPlayerComponents = !PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot().empty();
    const bool hasBridgeProfiles = !PS::MountDefinitions::MountBridgeProfileRegistry::Get().Snapshot().empty();
    const bool hasUnlockRules = !m_unlockRules.empty();

    if (hasCategories && !PS::Storefront::IsDedicatedServer()) {
        m_spellBookUiRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Pre,
            {TEXT("Construct"), TEXT("BP_OnActivated")},
            "MountLoaderSpellBookCategories",
            [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
                if (PS::SpellBookSkillOrderFix::IsSpellBookScreen(source)) {
                    (void)MountRuntime::SyncSpellBookMountCategories(source);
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
                if (hasPlayerComponents) (void)MountRuntime::AttachDeclaredComponentsToPlayer(actor);
                if (hasBridgeProfiles) MountBridgeRuntime::Controller::Get().ArmPlayerWatch(actor);
                if (hasUnlockRules) EvaluateUnlockRulesForSubject(actor);
            },
            options);
    }

    if (hasBridgeProfiles) {
        m_mountBridgeRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Post,
            {TEXT("RS_OnMountWatchTimer"), TEXT("RS_OnMountStateChanged"),
             TEXT("OnRep_ActiveMountActor"), TEXT("OnRep_ActiveMountId"),
             TEXT("OnRep_ReplicatedMountState"), TEXT("RS_OnClientInputTimer"),
             TEXT("ServerUpdateMountFlightInput"), TEXT("RS_OnServerFlightTimer"),
             TEXT("OnRep_MountConfigPayload"), TEXT("ReceiveEndPlay")},
            "MountLoaderSharedBridge",
            [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* fn, void* parms) {
                MountBridgeRuntime::Controller::Get().OnProcessEventPost(source, fn, parms);
            });
    }

    if (hasUnlockRules) {
        m_unlockEventRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Post,
            {TEXT("ClientRestart"), TEXT("PossessedBy"), TEXT("OnInventoryLoadedFromSave"),
             TEXT("BP_OnSkillXPChanged"), TEXT("OnQuestStateChanged")},
            "MountLoaderUnlockDelivery",
            [this](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
                if (!MountRuntime::Detail::Usable(source)) return;
                EvaluateUnlockRulesForSubject(source);
            });
    }
}

void DragonWildsMountLoader::StopRuntimeHooks() noexcept {
    MountBridgeRuntime::Controller::Get().Reset();
    if (m_beginPlayHook != Hook::ERROR_ID) {
        Hook::UnregisterCallback(m_beginPlayHook);
        m_beginPlayHook = Hook::ERROR_ID;
    }
    PS::ProcessEventDispatch::Remove(m_spellBookUiRoute);
    PS::ProcessEventDispatch::Remove(m_unlockEventRoute);
    PS::ProcessEventDispatch::Remove(m_mountBridgeRoute);
}

} // namespace DragonWilds
