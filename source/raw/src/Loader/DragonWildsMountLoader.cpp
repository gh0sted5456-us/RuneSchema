#include "Loader/DragonWildsMountLoader.h"
#include "Core/RegistryEnrollment.h"
#include "Generator/CharacterNativeData.h"
#include "Loader/MountRuntime.h"
#include "Loader/NativeAssetPrefetch.h"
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
    return MountRuntime::Detail::DetailLog();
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

    const auto querySkillComp = [&](UObject* actor) -> std::optional<int32> {
        if (!MountRuntime::Detail::Usable(actor) || !actor->IsA<AActor>()) return std::nullopt;
        const auto comps = static_cast<AActor*>(actor)->GetComponentsByClass(skillCompClass);
        if (comps.Num() <= 0 || !MountRuntime::Detail::Usable(comps[0])) return std::nullopt;
        try {
            ActorHelper::FunctionCall getLevel(comps[0], TEXT("/Script/Dominion.SkillComponent:GetSkillLevel"));
            getLevel.Arg(TEXT("SkillData"), skillObj).Invoke();
            return getLevel.Result<int32>();
        } catch (...) { return std::nullopt; }
    };

    // In Dominion, USkillComponent lives on ADominionPlayerControllerBase (verified in CharacterNativeData::SkillLevel).
    if (MountRuntime::Detail::Usable(ctrl)) {
        try {
            return PS::CharacterNativeData::SkillLevel(ctrl, skillObj) >= spec.Level;
        } catch (...) {}
        if (const auto lvl = querySkillComp(ctrl)) return *lvl >= spec.Level;
    }
    if (const auto lvl = querySkillComp(character)) return *lvl >= spec.Level;
    return false;
}
} // namespace

DragonWildsMountLoader::DragonWildsMountLoader() : DragonWildsModLoaderBase("mounts") {
    SetDisplayName(TEXT("Mounts Loader"));
    PS::MountDefinitions::ClearAllRegistries();
}

DragonWildsMountLoader::~DragonWildsMountLoader() {
    StopRuntimeHooks();
    MountRuntime::Detail::ClearPrewarmedPlayerComponents();
    m_attachedPlayerActors.clear();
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

    const auto totalDeclared = newMounts.size() + cookedMounts.size() + categories.size() + playerComponents.size();
    if (totalDeclared == 0) return;

    const auto totalStart = std::chrono::steady_clock::now();
    PropertyHelper::ReferenceCacheScope propertyCache;
    MountRuntime::ScopedRegistrationBatch regBatch;

    m_unlockRules.clear();
    std::vector<std::string> networkRows;
    std::size_t builtNew = 0, enrolledCooked = 0, failed = 0;

    const auto fold = [](const std::string& s) { return PS::CookedPakRegistryManifest::Detail::Fold(s); };
    const auto recordUnlockRule = [&](const std::string& mountPath, const PS::MountDefinitions::MountOverrides& cfg) {
        if (cfg.UnlockByDefault || !cfg.UnlockOnQuest.empty() || cfg.UnlockOnSkill.has_value()) {
            m_unlockRules.push_back(UnlockRule{mountPath, cfg.UnlockByDefault, cfg.UnlockOnQuest, cfg.UnlockOnSkill, {}, {}, {}});
        }
    };

    // Prefetch all declared mount assets (meshes, anims, materials, icons, cameras, unlockers,
    // spellbook categories, and player components) asynchronously so UE5 streams them concurrently.
    ScopedAsyncPrefetcher mountPrefetcher;
    std::vector<RC::StringType> mountPrefetchQueue;
    std::unordered_set<std::string> seenMountPaths;
    const bool isDedicated = PS::Storefront::IsDedicatedServer();
    if (mountPrefetcher.Ready()) {
        const auto addPath = [&](const std::string& p) {
            if (!p.empty() && p.front() == '/' && seenMountPaths.insert(p).second)
                mountPrefetchQueue.push_back(PS::ToWideSafe(p));
        };
        const auto addOpt = [&](const std::optional<std::string>& p) { if (p) addPath(*p); };
        const auto addCfg = [&](const PS::MountDefinitions::MountOverrides& cfg) {
            if (!isDedicated) addOpt(cfg.Icon);
            addOpt(cfg.SkeletalMesh);
            addOpt(cfg.AnimBP);
            if (!isDedicated && cfg.MaterialOverrides) for (const auto& m : *cfg.MaterialOverrides) addPath(m);
            addOpt(cfg.MountedBlendSpace);
            addOpt(cfg.MountingSequence);
            addOpt(cfg.MountingMontage);
            addOpt(cfg.UnmountingSequence);
            addOpt(cfg.DismountMontage);
            if (!isDedicated) {
                addOpt(cfg.IdleCameraProfile);
                addOpt(cfg.WalkingCameraProfile);
                addOpt(cfg.SprintingCameraProfile);
                addOpt(cfg.FXData);
            }
            if (cfg.UnlockerItem) {
                addPath(cfg.UnlockerItem->CookedItemPath);
                addPath(cfg.UnlockerItem->Template);
                if (!isDedicated) addPath(cfg.UnlockerItem->Icon);
                addPath(cfg.UnlockerItem->StaticMesh);
            }
        };
        // Queue PlayerComponents first so UE5's async loader streams Blueprint components in the
        // background across the rest of GameInstanceInit/DataRegistrar instead of blocking startup.
        for (const auto& comp : playerComponents) {
            if (isDedicated && !comp.Server) continue;
            if (!isDedicated && !comp.Server && !comp.Client) continue;
            addPath(comp.ClassPath);
        }
        for (const auto& mount : newMounts) { addPath(mount.Template); addCfg(mount.Config); }
        for (const auto& mount : cookedMounts) { addPath(mount.Path); addCfg(mount.Config); }
        for (const auto& cat : categories) {
            addPath(cat.DefaultMount);
            if (!isDedicated) addPath(cat.LockedIcon);
        }
        if (!isDedicated && !categories.empty()) {
            addPath("/Game/UI/InGameMenus/TopNavScreens/WBP_SpellBookScreen.WBP_SpellBookScreen_C");
            addPath(PS::MountDefinitions::DefaultLockedIcon);
        }
        addPath(PS::MountDefinitions::DefaultUnlockerCategoryIcon);
        for (std::size_t i = 0; i < std::min<std::size_t>(mountPrefetchQueue.size(), 192); ++i)
            mountPrefetcher.Queue(mountPrefetchQueue[i]);
    }
    std::size_t mountPrefetchCursor = std::min<std::size_t>(mountPrefetchQueue.size(), 192);
    const auto pumpMountPrefetch = [&]() {
        if (!mountPrefetcher.Ready()) return;
        const std::size_t target = std::min(mountPrefetchQueue.size(), mountPrefetchCursor + 32);
        while (mountPrefetchCursor < target) mountPrefetcher.Queue(mountPrefetchQueue[mountPrefetchCursor++]);
    };

    const auto newStart = std::chrono::steady_clock::now();
    for (const auto& mount : newMounts) {
        pumpMountPrefetch();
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

    const auto cookedStart = std::chrono::steady_clock::now();
    // Phase 1 for cooked mounts (client only): resolve MountDataAssets and immediately queue all
    // baked MaterialOverrides into UE5's async prefetcher so materials/textures stream concurrently
    // across all AssetManager registrations and unlocker bindings before the final PreloadMountMaterials catch-up.
    if (!isDedicated && mountPrefetcher.Ready() && cookedMounts.size() > 1) {
        std::vector<RC::StringType> bakedMaterials;
        for (const auto& mount : cookedMounts) {
            pumpMountPrefetch();
            if (auto* obj = MountRuntime::Detail::ResolveAssetBlocking(mount.Path)) {
                MountRuntime::Detail::CollectMountMaterialPaths(obj, bakedMaterials, seenMountPaths);
            }
        }
        for (const auto& mat : bakedMaterials) mountPrefetcher.Queue(mat);
    }
    std::vector<RC::Unreal::UObject*> enrolledCookedObjects;
    if (!isDedicated) enrolledCookedObjects.reserve(cookedMounts.size());
    for (const auto& mount : cookedMounts) {
        pumpMountPrefetch();
        try {
            auto* enrolled = MountRuntime::EnrollCookedMount(mount, m_createdObjects, /*preloadMaterials=*/false);
            if (!isDedicated && enrolled) enrolledCookedObjects.push_back(enrolled);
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
    if (!isDedicated) {
        for (auto* enrolled : enrolledCookedObjects) {
            (void)MountRuntime::Detail::PreloadMountMaterials(enrolled);
        }
    }

    for (const auto& comp : playerComponents) {
        networkRows.push_back("comp|" + fold(comp.ClassPath) + "|" + (comp.Client ? "1" : "0") + (comp.Server ? "1" : "0"));
    }
    if (!networkRows.empty()) {
        std::ranges::sort(networkRows);
        PS::NetworkIdentityState::Publish("mounts:Declared", PS::NetworkIdentityPlan::Fingerprint(networkRows));
    }

    const auto prewarmStart = std::chrono::steady_clock::now();
    if (!playerComponents.empty()) {
        const auto resident = MountRuntime::PrepareDeferredPlayerComponents(m_createdObjects);
        const auto prewarmMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - prewarmStart).count();
        if (MountDetail() || prewarmMs >= 50) {
            PS::Log<LogLevel::Normal>(
                STR("[MOUNTS][PLAYER-COMPONENT][PREWARM] resident={}/{} async_deferred={} elapsed={}ms.\n"),
                resident, playerComponents.size(), playerComponents.size() - resident, prewarmMs);
        }
    }

    const auto catStart = std::chrono::steady_clock::now();
    const auto injectedCategories = MountRuntime::SyncSpellBookMountCategories();
    if (injectedCategories > 0 && MountDetail()) {
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [MOUNTS][UI] Injected {} custom MountListsData categor{} into WBP_SpellBookScreen_C.\n"),
            injectedCategories, injectedCategories == 1 ? STR("y") : STR("ies"));
    }

    InstallRuntimeHooks();
    const auto doneTime = std::chrono::steady_clock::now();
    const auto totalMs = std::chrono::duration_cast<std::chrono::milliseconds>(doneTime - totalStart).count();
    if (totalMs >= 100) {
        const auto ms = [](auto a, auto b) { return std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
        PS::ConsolidatedLog<LogLevel::Normal>(STR(
            "[RuneSchema] [summary] Timing (Mounts): new={}ms, cooked={}ms, prewarm={}ms, categories={}ms, total={}ms (new={}, cooked={}, categories={}, components={}).\n"),
            ms(newStart, cookedStart), ms(cookedStart, prewarmStart), ms(prewarmStart, catStart),
            ms(catStart, doneTime), totalMs, builtNew, enrolledCooked, categories.size(), playerComponents.size());
    }
    PS::LoaderSummary(
        "mounts",
        totalDeclared,
        builtNew,
        enrolledCooked + categories.size() + playerComponents.size(),
        injectedCategories,
        failed);
    if (builtNew || enrolledCooked || injectedCategories) {
        PS::Log<LogLevel::Normal>(
            STR("[REGISTRY][MOUNTS][ADDED] count={} categories={} components={} errors={} verified={}.\n"),
            builtNew + enrolledCooked, injectedCategories, playerComponents.size(),
            failed, failed == 0);
    }
}

void DragonWildsMountLoader::InitializePlayerSubject(UObject* subject, bool hasPlayerComponents, bool hasUnlockRules) {
    if (!MountRuntime::Detail::Usable(subject)) return;
    const auto start = std::chrono::steady_clock::now();
    UObject* characterObj = nullptr;
    UObject* ctrlObj = nullptr;
    MountRuntime::Detail::ResolvePlayerCharacterAndController(subject, characterObj, ctrlObj);
    std::size_t attached = 0;
    if (hasPlayerComponents && MountRuntime::Detail::Usable(characterObj) && characterObj->IsA<AActor>()) {
        auto* playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
        if (!playerClass || characterObj->IsA(playerClass)) {
            attached = MountRuntime::AttachDeclaredComponentsToPlayer(
                static_cast<AActor*>(characterObj), &m_attachedPlayerActors);
        }
    }
    if (hasUnlockRules && (MountRuntime::Detail::Usable(characterObj) || MountRuntime::Detail::Usable(ctrlObj))) {
        EvaluateUnlockRulesForSubject(subject);
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    if (elapsedMs >= 50) {
        PS::Log<LogLevel::Normal>(
            STR("[MOUNTS][PLAYER-INIT][TIMING] subject='{}' attached={} rules={} elapsed={}ms.\n"),
            subject->GetName(), attached, m_unlockRules.size(), elapsedMs);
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
            (void)MountRuntime::UnlockMountForSubject(subject, rule.MountPath, &rule.CachedMountObj);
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
        if (!MountRuntime::Detail::Usable(player)) continue;
        EvaluateUnlockRulesForSubject(player);
    }
}

void DragonWildsMountLoader::InstallRuntimeHooks() {
    StopRuntimeHooks();

    const bool hasCategories = !PS::MountDefinitions::MountCategoryRegistry::Get().Snapshot().empty();
    const bool hasPlayerComponents = !PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot().empty();
    const bool hasUnlockRules = !m_unlockRules.empty();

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

    if (hasPlayerComponents || hasUnlockRules) {
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("RuneSchemaMountsPlayerBeginPlay");
        m_beginPlayHook = Hook::RegisterBeginPlayPostCallback(
            [this, hasPlayerComponents, hasUnlockRules](Hook::TCallbackIterationData<void>&, AActor* actor) {
                if (!MountRuntime::Detail::Usable(actor)) return;
                static UClass* playerClass = nullptr;
                if (!playerClass) playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
                if (!playerClass || !actor->IsA(playerClass)) return;
                InitializePlayerSubject(actor, hasPlayerComponents, hasUnlockRules);
            },
            options);

        // WinGDK + Steam + Co-op + Respawn + Async Save Hydration coverage:
        std::vector<FName> lifecycleNames;
        lifecycleNames.reserve(12);
        for (const auto* n : {TEXT("ReceiveBeginPlay"), TEXT("ClientRestart"), TEXT("ReceivePossessed"),
             TEXT("HandlePossessedPawnChanged"), TEXT("Multicast_Respawn"),
             TEXT("OnInventoryLoadedFromSave"), TEXT("OnPersistentStoreLoadPlayerResult"),
             TEXT("ProcessPlayerStateLoad"), TEXT("LoadStateFromJson"), TEXT("Server_ReceiveLoadFromDisk")}) {
            lifecycleNames.emplace_back(n, FNAME_Add);
        }
        if (hasUnlockRules) {
            lifecycleNames.emplace_back(TEXT("BP_OnSkillXPChanged"), FNAME_Add);
            lifecycleNames.emplace_back(TEXT("OnQuestStateChanged"), FNAME_Add);
        }
        m_playerLifecycleRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Post,
            std::move(lifecycleNames),
            "MountLoaderPlayerLifecycle",
            [this, hasPlayerComponents, hasUnlockRules](
                Hook::TCallbackIterationData<void>&, UObject* source, UFunction* fn, void*) {
                if (!MountRuntime::Detail::Usable(source) || !fn) return;
                static const FName fnSkillXp(TEXT("BP_OnSkillXPChanged"), FNAME_Add);
                static const FName fnQuestState(TEXT("OnQuestStateChanged"), FNAME_Add);
                const FName fnName = fn->GetNamePrivate();
                if (fnName == fnSkillXp || fnName == fnQuestState) {
                    if (hasUnlockRules) EvaluateUnlockRulesForSubject(source);
                    return;
                }
                static const FName fnBeginPlay(TEXT("ReceiveBeginPlay"), FNAME_Add);
                if (fnName == fnBeginPlay) {
                    static UClass* playerClass = nullptr;
                    static UClass* controllerClass = nullptr;
                    if (!playerClass) playerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
                    if (!controllerClass) controllerClass = MountRuntime::Detail::FindClass(TEXT("/Script/Engine.PlayerController"));
                    if (!(playerClass && source->IsA(playerClass)) && !(controllerClass && source->IsA(controllerClass))) return;
                }
                InitializePlayerSubject(source, hasPlayerComponents, hasUnlockRules);
            });
    }
}

void DragonWildsMountLoader::StopRuntimeHooks() noexcept {
    if (m_beginPlayHook != Hook::ERROR_ID) {
        Hook::UnregisterCallback(m_beginPlayHook);
        m_beginPlayHook = Hook::ERROR_ID;
    }
    PS::ProcessEventDispatch::Remove(m_spellBookUiRoute);
    PS::ProcessEventDispatch::Remove(m_playerLifecycleRoute);
    m_attachedPlayerActors.clear();
}

} // namespace DragonWilds
