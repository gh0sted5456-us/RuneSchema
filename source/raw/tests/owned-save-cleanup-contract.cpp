#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <cstdio>
static std::string Read(const char* path){std::ifstream f(path);if(!f)throw std::runtime_error("source unavailable");return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
    if(argc!=7)throw std::runtime_error("registrar, provenance, quest service, main loader, pruner, and asset loader sources required");
    const auto registrar=Read(argv[1]),provenance=Read(argv[2]),quests=Read(argv[3]),mainLoader=Read(argv[4]),pruner=Read(argv[5]),assetLoader=Read(argv[6]);
    const auto need=[](bool ok,const char* text){if(!ok){std::fprintf(stderr,"FAIL: %s\n",text);throw std::runtime_error(text);}};
    need(registrar.find("RegisterProcessEventPostCallback")!=registrar.npos
        &&registrar.find("if(!gameplayPayload)")!=registrar.npos
        &&registrar.find("parameters!=m_nativePolicyParameters")!=registrar.npos
        &&registrar.find("GetCurrentThreadId()!=m_registrationThread")!=registrar.npos
        &&registrar.find("NativePersistenceRecovery::EnsureSessionPolicy")!=registrar.npos
        &&registrar.find("NativePersistencePolicy::Release")==registrar.npos,
        "native load audit must match its payload without restoring the session loading policy");
    const auto beforeLoad=registrar.find("void DragonWildsDataRegistrar::ScrubCharacterJsonBeforeLoad");
    const auto characterHooks=registrar.find("void DragonWildsDataRegistrar::InstallCharacterHooks()");
    const auto hooks=registrar.find("void DragonWildsDataRegistrar::InstallHooks()");
    const auto install=registrar.find("InstallCharacterHooks();",hooks);
    need(characterHooks<registrar.find("Hook::RegisterProcessEventPreCallback",characterHooks)
        &&registrar.find("Hook::RegisterProcessEventPreCallback",characterHooks)<hooks
        &&registrar.find("Hook::RegisterProcessEventPostCallback",characterHooks)<hooks
        &&registrar.rfind("AttachNativeLoadBoundary(")<hooks
        &&registrar.find("if (!PS::Storefront::IsDedicatedServer())",hooks)<install
        &&install<registrar.find("const auto& combat",hooks)
        &&registrar.find("InstallCharacterHooks();",install+1)==registrar.npos,
        "dedicated hosts must not register player JSON callbacks; combat and world hooks stay independent");
    need(registrar.find("if (PS::Storefront::IsDedicatedServer()) return;",beforeLoad)
        <registrar.find("NativePersistenceRecovery::EnsureSessionPolicy",beforeLoad),
        "dedicated character handlers must exit before touching player state");
    const auto scopedGate=registrar.find("!IsGameplayCharacterLoadContext(context)",beforeLoad);
    need(registrar.find("/Script/Dominion.DominionPlayerControllerBase:Server_ReceiveLoadFromDisk")!=registrar.npos
        &&registrar.find("name==diskResult")<registrar.find("return native&&function==native"),
        "native disk-load RPC must reach preflight through its exact function identity");
    need(scopedGate!=registrar.npos
        &&scopedGate<registrar.find("m_pruner.PruneBeforeCharacterLoad",beforeLoad)
        &&registrar.find("WorldCleanupPolicy::CharacterEntryEligible")!=registrar.npos,
        "on-demand preview/selection must return before any character cleanup or recovery");
    const auto initialize=registrar.find("void DragonWildsDataRegistrar::Initialize()");
    const auto folderSweep=registrar.find("void DragonWildsDataRegistrar::CleanLocalCharacterSaves");
    need(registrar.substr(initialize,folderSweep-initialize).find("CleanLocalCharacterSaves();")==registrar.npos,
        "startup/preview must not walk the character folder");
    need(mainLoader.find("ReadNativeSelectedCharacter()")!=mainLoader.npos
        &&mainLoader.find("GetCharacterGuid")!=mainLoader.npos
        &&mainLoader.find("CleanLocalCharacterSaves(selected.Name,selected.Guid)")!=mainLoader.npos
        &&registrar.find("Selected character GUID differs from the save file")!=registrar.npos
        &&registrar.find("directory/(std::wstring(selectedName)+L\".json\")")!=registrar.npos,
        "selected-file cleanup must use the native selected name and match the character GUID before replacement");
    const auto selectedWorld=mainLoader.find("void RunSelectedLocalWorldBuildingPreflight");
    const auto blanketWorld=mainLoader.find("void RunAllLocalWorldBuildingPreflights",selectedWorld);
    const auto selectedSource=mainLoader.substr(selectedWorld,blanketWorld-selectedWorld);
    need(selectedWorld!=mainLoader.npos&&blanketWorld!=mainLoader.npos
        &&selectedSource.find("directory_iterator")==selectedSource.npos
        &&selectedSource.find("LocalSlotEligible")!=selectedSource.npos
        &&selectedSource.find("Window->Close()")!=selectedSource.npos
        &&selectedSource.find("RunLocalWorldBuildingPreflight(target,live,window,true)")!=selectedSource.npos,
        "selected-world cleanup must visit exactly one safe slot and prevent late writes");
    const auto worldSetup=mainLoader.find("void DragonWildsMainLoader::SetupWorldBuildingCleanup");
    const auto worldSetupEnd=mainLoader.find("void DragonWildsMainLoader::SetupSelectedWorldBuildingCleanup",worldSetup);
    need(mainLoader.substr(worldSetup,worldSetupEnd-worldSetup).find("RunAllLocalWorldBuildingPreflights(m_buildingLoader")==mainLoader.npos
        &&mainLoader.find("No blanket sweep was substituted")!=mainLoader.npos
        &&mainLoader.find("m_selectedWorldLoadFunction->UnregisterHook")!=mainLoader.npos
        &&mainLoader.find("ResolveNativeSpudLoadGameFromExec")!=mainLoader.npos
        &&mainLoader.find("ResolveSelectedWorldSaveTarget")!=mainLoader.npos
        &&mainLoader.find("DedicatedLocalAppDataSaveGamesDirectory")!=mainLoader.npos
        &&mainLoader.find("Native C++ USpudSubsystem::LoadGame hook could not be installed")!=mainLoader.npos
        &&mainLoader.find("SettingsStore::Parse")!=mainLoader.npos
        &&mainLoader.find("WorldCleanupPolicy::BlanketAtEntry")!=mainLoader.npos,
        "on-demand world cleanup must stay isolated from the blanket fallback, bind native LoadGame via exec-thunk fallback, resolve dedicated-server saves, and release its hook");
    need(pruner.find("if(prepared)*prepared=false;")!=pruner.npos
        &&pruner.find("auto& value = *jsonProperty->GetPropertyValuePtr(jsonAddress);")<pruner.find("PruneCharacterJson(value,frame,&prepared)")
        &&pruner.find("loadBuffers.Publish(frame,characterJson")<pruner.find("commitKept(cleaned.Removed)")
        &&pruner.find("PruneCharacterJson(value,frame,&prepared)")<pruner.find("if(prepared)CharacterLoadAudit::Prepared();")
        &&registrar.find("m_nativeDiskResult")==registrar.npos
        &&registrar.find("DominionPlayerControllerBase:Client_LoadFromDisk")!=registrar.npos
        &&pruner.find("if(prepared)*prepared=true;")!=pruner.npos,
        "automatic bypass eligibility must follow successful gameplay preflight and native payload writeback, never mere JSON discovery");
    need(registrar.find("m_prepareCharacterRegistries(context)",beforeLoad)<registrar.find("m_pruner.PruneBeforeCharacterLoad",beforeLoad)
        &&mainLoader.find("SetCharacterRegistryPreparation")!=mainLoader.npos
        &&quests.find("RegistryEnrollment::Await(\"quest:\"")!=quests.npos
        &&quests.find("RegistryEnrollment::Complete(\"quest:\"")!=quests.npos
        &&assetLoader.find("RegistryEnrollment::Await(\"clone:\"")!=assetLoader.npos
        &&assetLoader.find("RegistryEnrollment::Complete(\"clone:\"")!=assetLoader.npos,
        "world-dependent registration is not completed before character cleanup");
    const auto cleanFiles=registrar.find("::CleanLocalCharacterSaves(");
    need(registrar.find("IncludeVerifiedPrayers(LivePrayerIds())",beforeLoad)<registrar.find("m_pruner.PruneBeforeCharacterLoad",beforeLoad)
        &&registrar.find("IncludeVerifiedPrayers(LivePrayerIds())",cleanFiles)<registrar.find("ReadRegistry()",cleanFiles)
        &&registrar.find("IncludeVerifiedGods(LiveGodIds())",beforeLoad)<registrar.find("m_pruner.PruneBeforeCharacterLoad",beforeLoad)
        &&registrar.find("IncludeVerifiedGods(LiveGodIds())",cleanFiles)<registrar.find("ReadRegistry()",cleanFiles),
        "prayers and gods registered after the startup snapshot must be read before character cleanup");
    const auto buildingSetup=mainLoader.find("SetBuildingRegistryPreparation(");
    need(registrar.find("RefreshLiveBuildingsForCleanup();",cleanFiles)<registrar.find("m_prepareBuildingRegistry();",cleanFiles)
        &&registrar.find("m_prepareBuildingRegistry();",cleanFiles)<registrar.find("ReadRegistry()",cleanFiles)
        &&registrar.find("RefreshLiveBuildingsForCleanup();",beforeLoad)<registrar.find("m_prepareBuildingRegistry();",beforeLoad)
        &&registrar.find("m_prepareBuildingRegistry();",beforeLoad)<registrar.find("m_pruner.PruneBeforeCharacterLoad",beforeLoad)
        &&registrar.find("MinimumNativeBuildingsForCleanup = 700")!=registrar.npos
        &&registrar.find("AllPiecesInCatalogue")!=registrar.npos
        &&registrar.find("live.SubsystemCount < MinimumNativeBuildingsForCleanup")!=registrar.npos
        &&registrar.find("PS::SaveCleanup::WithdrawBuildingCleanup();")!=registrar.npos
        &&buildingSetup!=mainLoader.npos
        &&mainLoader.find("CleanupExpectations()",buildingSetup)<mainLoader.find("IncludeVerifiedBuildings(ids)",buildingSetup)
        &&mainLoader.find("WithdrawBuildingCleanup()",buildingSetup)!=mainLoader.npos,
        "live native/catalogue buildings (>= 700 baseline) and declared buildings must be verified, or building cleanup withdrawn, before both character cleanup passes");
    need(registrar.find("OwnedContent::CompareSnapshot")==registrar.npos
        && registrar.find("OwnedContent::CommitSnapshot")==registrar.npos,
        "automatic pruning still depends on an ownership ledger");
    need(mainLoader.find("OwnedContent::BeginSnapshot")==mainLoader.npos,
        "startup still creates an ownership ledger");
    const auto fallbackHook=mainLoader.find("HookName=TEXT(\"CoreStartupFallback\")");
    const auto fallbackPhase=mainLoader.find(
        "SetupGameInstanceInitLoadersOnce();",fallbackHook);
    const auto fallbackRemoval=mainLoader.find("PS::DeferredHookCleanup::Retire(running);",fallbackHook);
    need(fallbackHook!=mainLoader.npos && fallbackPhase!=mainLoader.npos
        && fallbackRemoval!=mainLoader.npos && fallbackPhase<fallbackRemoval,
        "game-thread core fallback can retire before item registration and save pruning start");
    need(registrar.find("CleanLocalCharacterSaves")!=registrar.npos
        && registrar.find("ConfigFiles::Write(path, encoded)")!=registrar.npos
        && registrar.find("BackupCharacterSave(path, original,enteringWorld)")!=registrar.npos
        && registrar.find("failed post-write verification")!=registrar.npos,
        "startup cleanup is missing verified backup-first atomic replacement");
    need(registrar.find("CharacterBackupRetention = 5")!=registrar.npos
        && registrar.find("OwnedCharacterBackups(source)")!=registrar.npos
        && registrar.find("[PERSISTENCE-BACKUP][REUSED]")!=registrar.npos
        && registrar.find("PruneCharacterBackups(path)")!=registrar.npos
        && registrar.find("[PERSISTENCE-BACKUP][PRUNED]")!=registrar.npos,
        "RuneSchema character backups are not deduplicated and retention bounded");
    need(pruner.find("SaveCleanup::PlanAvailable(")!=pruner.npos
        && pruner.find("cleaned.Save, *registry")!=pruner.npos,
        "pruning is not driven by the completed native registry");
    need(registrar.find("snapshot.Items")!=registrar.npos
        && registrar.find("snapshot.Recipes")!=registrar.npos
        && registrar.find("snapshot.Quests")!=registrar.npos
        && registrar.find("snapshot.Journals")!=registrar.npos,
        "one or more persistent identity registries are absent");
    const auto firstCapture=registrar.find("RegisterAll();");
    const auto secondCapture=registrar.find("RegisterAll();",firstCapture+1);
    need(firstCapture!=registrar.npos && secondCapture!=registrar.npos
        &&firstCapture<secondCapture
        &&mainLoader.find("m_dataRegistrar.CleanLocalCharacterSaves();")!=mainLoader.npos
        &&registrar.find("data registrar cleanup deferred to world entry")!=registrar.npos,
        "registry captures must remain sealed before the entry-scoped blanket pass");
    need(registrar.find("GamePassNative")!=registrar.npos
        && registrar.find("PROVIDER-DEFERRED")!=registrar.npos,
        "startup cleaner can rewrite Xbox WGS provider storage");
    need(registrar.find("ScrubCharacterJsonBeforeLoad")!=registrar.npos,
        "provider-backed character JSON preflight is missing");
    need(quests.find("ResolvesPersistenceIdentity")!=quests.npos
        && quests.find("[QUEST-REGISTRY][REENTRY]")!=quests.npos
        && quests.find("preparedInstance==instance")!=quests.npos,
        "same-instance world reentry can skip validation of live quest persistence identities");
    need(registrar.find("ProcessPlayerStateLoad")!=registrar.npos
        && registrar.find("OnPersistentStoreLoadPlayerResult")!=registrar.npos
        && registrar.find("LoadStateFromJson")!=registrar.npos,
        "character preflight does not filter the known player JSON boundaries");
    need(pruner.find("s_cleanupConsumedForProcess")==pruner.npos
        && registrar.find("Hook::RegisterProcessEventPreCallback")!=registrar.npos
        && registrar.find("[PERSISTENCE-PRUNER][REFLECTED-BOUNDARY-READY]")!=registrar.npos,
        "automatic cleanup cannot attach to an eligible reflected character load");
    need(registrar.find("InstallInlineHook")==registrar.npos
        && registrar.find("s_playerStateLoadHook")==registrar.npos
        && registrar.find("ProcessPlayerStateLoadPreflight")==registrar.npos,
        "mandatory pruning reintroduced an unsafe executable inline detour");
    const auto mandatoryPreflight=registrar.find(
        "m_characterJsonHook = Hook::RegisterProcessEventPreCallback");
    const auto auxiliaryHooks=registrar.find(
        "for (auto* hookPath : SaveLoadHookPaths)");
    const auto preflightEnd=registrar.find(
        "void DragonWildsDataRegistrar::ScrubCharacterJsonBeforeLoad",
        mandatoryPreflight);
    need(mandatoryPreflight!=registrar.npos && auxiliaryHooks==registrar.npos
        && preflightEnd!=registrar.npos
        && registrar.find("RegisterAll();",mandatoryPreflight)==registrar.npos,
        "character preflight can refresh registries during a world transition");
    const auto registerAllDefinition=registrar.find(
        "void DragonWildsDataRegistrar::RegisterAll()");
    need(registerAllDefinition!=registrar.npos
        && registrar.find("EnsureCharacterJsonPreflightHook")==registrar.npos
        && registrar.find("ForEachUObject")==registrar.npos,
        "registry refresh still performs repeated global native-hook discovery");
    const auto readyGate=pruner.find("if (!registry || !registry->AnyCleanable())");
    const auto plan=pruner.find("SaveCleanup::PlanAvailable(",readyGate);
    need(readyGate!=pruner.npos && plan!=pruner.npos && readyGate<plan
        && pruner.find("Every incoming gameplay payload is checked")!=pruner.npos,
        "every character load must be checked after certified registry readiness, without a process-wide one-shot");
    need(pruner.find("FString replacement(")<pruner.find("characterJson=std::move(replacement)")
        && pruner.find("verified != serialized")<pruner.find("characterJson=std::move(replacement)"),
        "native cleanup writes before verifying the replacement payload");
    need(pruner.find("m_checkedCharacters")==pruner.npos
        && pruner.find("Save cleanup | missing character IDs removed=")!=pruner.npos
        && pruner.find("[PERSISTENCE-PRUNER][ORPHAN-REMOVED]")!=pruner.npos,
        "cleanup is still per-character or no longer reports removed orphan IDs");
    need(pruner.find("[PERSISTENCE-PRUNER][RESOLVED]")!=pruner.npos
        && pruner.find("Origin is irrelevant")!=pruner.npos,
        "loaded-pak item IDs are not visibly retained from the live registry");
    need(pruner.find("PersistenceDiagnosticLedger")==pruner.npos,
        "cleanup depends on the optional diagnostic ledger");
    const auto fallback=registrar.find(
        "m_characterJsonHook = Hook::RegisterProcessEventPreCallback");
    const auto fallbackGuard=registrar.find("if (!parameters",fallback);
    need(fallback!=registrar.npos && fallbackGuard!=registrar.npos
        && registrar.find("ForEachUObject")==registrar.npos,
        "global ProcessEvent fallback performs native-hook discovery before filtering the event");
    need(registrar.find("RegisterInitGameStatePreCallback")==registrar.npos
        && registrar.find("SaveLoadHookPaths")==registrar.npos
        && registrar.find("[REGISTRY][LIFECYCLE][SEALED]")!=registrar.npos,
        "registry mutation is not sealed to the one-time startup boundary");
    need(registrar.find("fingerprint != m_registryCandidateFingerprint")!=registrar.npos
        && registrar.find("PublishRegistry({});\n                return;")!=registrar.npos,
        "character cleanup can consume an unsettled registry snapshot");
    need(registrar.find("const auto registered = RegisterMissing")!=registrar.npos
        && registrar.find("const bool cleanBinding=foundSubsystem&&foundIdentityMap&&bindingVerified")!=registrar.npos
        && registrar.find("itemsReady=itemsReady&&cleanBinding")!=registrar.npos
        && registrar.find("snapshot.AnyCleanable()")!=registrar.npos
        && registrar.find("primary persistence registry rejected the asset")!=registrar.npos
        && registrar.find("network registry rejected the asset")!=registrar.npos
        && registrar.find("does not round-trip to one live data asset")!=registrar.npos
        && registrar.find("duplicate PersistenceID resolves to multiple live assets")!=registrar.npos,
        "cleanup readiness ignores a loaded asset that failed identity round-trip, uniqueness, primary, or network registration");
    need(registrar.find("snapshot.SetSpellRegistries(std::move(utilitySpellIds), std::move(combatSpellIds)")!=registrar.npos
        &&registrar.find("target = &combatSpellIds;")!=registrar.npos
        &&registrar.find("combatSpellsReady = combatSpellsReady && cleanBinding;")!=registrar.npos,
        "spell cleanup must use both certified utility and combat/ability registries");
    need(registrar.find("ModularAbilityDataSubsystem")!=registrar.npos
        && registrar.find("CombatSpellDataSubsystem")!=registrar.npos
        && registrar.find("UtilitySpellDataSubsystem")!=registrar.npos
        && registrar.find("HeldEquipmentEffectDataSubsystem")!=registrar.npos
        && registrar.find("false,")!=registrar.npos,
        "combat persistence registries are missing or can become cleanup authority");
    need(registrar.find("[REGISTRY][{}][ADDED]")!=registrar.npos
        && registrar.find("[REGISTRY][{}][SOURCE-SUMMARY]")!=registrar.npos
        && registrar.find("TEXT(\"ITEM\")")!=registrar.npos
        && registrar.find("TEXT(\"RECIPE\")")!=registrar.npos
        && registrar.find("TEXT(\"QUEST\")")!=registrar.npos
        && registrar.find("TEXT(\"COMBAT-SPELL\")")!=registrar.npos
        && registrar.find("TEXT(\"UTILITY-SPELL\")")!=registrar.npos
        && registrar.find("TEXT(\"EQUIPMENT-EFFECT\")")!=registrar.npos
        && registrar.find("source='{}' added={} existing={}")!=registrar.npos
        && registrar.find("ordered_fingerprint={}")!=registrar.npos
        && registrar.find("[COMBAT-REGISTRY][{}][{}]")!=registrar.npos
        && registrar.find("TEXT(\"MELEE-ATTACK\")")!=registrar.npos
        && registrar.find("TEXT(\"RANGED-EQUIPMENT\")")!=registrar.npos,
        "combat registry counts, content sources and identity fingerprint are not reported without per-asset spam");
    need(provenance.find("AnnounceRuneSchemaItem")!=provenance.npos
        && provenance.find("RuneSchemaItems")!=provenance.npos
        && assetLoader.find("RegistryProvenance::AnnounceRuneSchemaItem")!=assetLoader.npos
        && assetLoader.find("source=runeschema")!=assetLoader.npos
        && registrar.find("[REGISTRY][ITEM][PROVENANCE]")!=registrar.npos
        && registrar.find("[REGISTRY][ITEM][UNRESOLVED-RUNESCHEMA]")!=registrar.npos
        && registrar.find("cooked_or_pak_added")!=registrar.npos,
        "item registration does not verify or report RuneSchema versus cooked/PAK provenance");
    need(assetLoader.find("networkId=deferred-to-settled-registrar")!=assetLoader.npos
        && assetLoader.find("const bool networkDeferred = PS::NetworkIdentityState::DeferItemEnrollment()")!=assetLoader.npos
        && registrar.find("PS::NetworkIdentityState::FinishStartupBatch();")!=registrar.npos
        && assetLoader.find("auto* stored = map.FindValue(&key)")!=assetLoader.npos
        && assetLoader.find("reverse.Rehash()") == assetLoader.npos,
        "startup peers still differ in early clone network enrollment or map insertion is not round-trip verified");
    need(registrar.find("[REGISTRY][LIFECYCLE][SEALED]")!=registrar.npos
        && registrar.find("world transitions are read-only")!=registrar.npos,
        "one-time registry lifecycle is not announced");
    const auto pakPreload=registrar.find("PreloadMountedPersistenceAssets();");
    const auto firstRegistration=registrar.find("RegisterAll();",pakPreload);
    need(pakPreload!=registrar.npos && firstRegistration!=registrar.npos
        && pakPreload<firstRegistration
        && registrar.find("MaxPersistencePreloads = 32768")!=registrar.npos
        && registrar.find("PersistenceLoadTranche = 512")!=registrar.npos
        && registrar.find("UAssetRegistryHelpers::GetAsset(asset)")!=registrar.npos
        && registrar.find("[REGISTRY][PAK-DISCOVERY][SUMMARY]")!=registrar.npos
        && registrar.find("bFAssetDataAvailable")==registrar.npos
        && registrar.find("Live Asset Registry query failed")!=registrar.npos
        && registrar.find("asset.AssetClass().ToString()")!=registrar.npos
        && registrar.find("[REGISTRY][PAK-DISCOVERY][NO-CANDIDATES]")!=registrar.npos
        && registrar.find("mounted_records={}")!=registrar.npos
        && registrar.find("FailureDetailLimit = 12")!=registrar.npos
        && registrar.find("m_pakDiscoveryComplete")==registrar.npos
        && registrar.find("snapshot.ItemsComplete=itemsReady")!=registrar.npos,
        "mounted persistence assets are not bounded, condensed, and loaded before registry sealing");
    need(registrar.find("[LIFECYCLE][COMBAT-COMPONENT][READY]")!=registrar.npos
        && registrar.find("Hook::RegisterProcessEventPostCallback")!=registrar.npos
        && registrar.find("IsCombatComponentReadyFunction")!=registrar.npos
        && registrar.find("component->GetWorld() != world")!=registrar.npos
        && registrar.find("m_ownedAdditionalWeaponAttackRoots")!=registrar.npos
        && registrar.find("attack->SetRootSet()")!=registrar.npos
        && registrar.find("attack->ClearRootSet()")!=registrar.npos
        && registrar.find("m_initialCombatFallbackAttempted")!=registrar.npos
        && registrar.find("INITIAL-WORLD-FALLBACK")!=registrar.npos
        && registrar.find("combat.enabled && combat.initialWorldMutation")!=registrar.npos
        && registrar.find("m_initialCombatFallbackAttempted = true")!=registrar.npos
        && registrar.find("GetClassDefaultObject().Get()")!=registrar.npos
        && registrar.find("const bool defaultTemplate = world == nullptr")!=registrar.npos
        && registrar.find("defaultTemplate\n                || allowInitialWorldFallback")!=registrar.npos
        && registrar.find("declared->IsChildOf(expectedAttackClass)")!=registrar.npos
        && registrar.find("runtime mutation is intentionally disabled")!=registrar.npos
        && registrar.find("QuickAttackData")!=registrar.npos
        && registrar.find("FullAttackData")!=registrar.npos,
        "custom melee and item-owned ranged attacks are not installed once on component defaults with read-only world validation");
    need(pruner.find("if (cleaned.Removed.empty() && restored.empty() && !kept.ChangedDocument() && !restoredUnlocksChanged) {")!=pruner.npos,
        "an unchanged character is not a strict no-op");
    need(pruner.find("SaveSnapshotRestore")==pruner.npos
        && pruner.find("defaultRecovery")!=pruner.npos
        && pruner.find("MergeBaseline")!=pruner.npos,
        "baseline recovery is missing or old snapshot replacement machinery returned");
    need(registrar.find("m_pruner.PruneBeforeCharacterLoad")!=registrar.npos
        && pruner.find("PruneCharacterJson(value,frame,&prepared)")!=pruner.npos
        && registrar.find("SaveCleanup::PlanAvailable(source")!=registrar.npos
        && registrar.find("startupRegistry.QuestsComplete = false")!=registrar.npos
        && registrar.find("startupRegistry.JournalsComplete = false")!=registrar.npos
        && registrar.find("source,startupRegistry")!=registrar.npos,
        "startup and provider-boundary pruning do not share the unresolved-only plan");
    need(registrar.find("RestoreCharacterLoad(context.Context,fn,parameters)")!=registrar.npos
        && registrar.find("RestoreCharacterLoad(source,function,parameters)")!=registrar.npos
        && registrar.find("if (m_characterJsonPostHook==Hook::ERROR_ID) return;")!=registrar.npos
        && pruner.find("jsonProperty->SetPropertyValue(jsonAddress")==pruner.npos
        && pruner.find("loadBuffers.Publish(frame,value,restored,bytes,ReadCharacterText)")!=pruner.npos,
        "both return hooks and queued transfers must respect borrowed character buffers");
    const auto reflectedPreflight=pruner.find("bool PersistencePruner::PruneBeforeCharacterLoad");
    const auto characterFilter=registrar.substr(registrar.find("static bool IsCharacterJsonLoadFunction"),registrar.find("static bool IsCombatComponentReadyFunction")-registrar.find("static bool IsCharacterJsonLoadFunction"));
    need(characterFilter.find("static const FName playerState")!=characterFilter.npos&&characterFilter.find("return name==playerState")!=characterFilter.npos,"global character hook must cache its name keys");
    const auto combatFilter=registrar.substr(registrar.find("static bool IsCombatComponentReadyFunction"),registrar.find("static void RememberRecoveryBinding")-registrar.find("static bool IsCombatComponentReadyFunction"));
    need(combatFilter.find("if(name!=restart&&name!=inventory&&name!=personal)return false")<combatFilter.find("GetPathName()"),"unrelated Lua/UI events must not allocate a full function path in the combat hook");
    const auto directPreflight=pruner.find("std::size_t PersistencePruner::PruneCharacterJson");
    need(pruner.find("if (Storefront::IsDedicatedServer()) return false;",reflectedPreflight)
            <pruner.find("SaveCleanup::ReadRegistry()",reflectedPreflight)
        &&pruner.find("if (Storefront::IsDedicatedServer()) return 0;",directPreflight)
            <pruner.find("SaveCleanup::ReadRegistry()",directPreflight),
        "never read, archive or rewrite dedicated player documents via either cleanup entry point");
    const auto registryGuard=pruner.find("if ((!registry || !registry->AnyCleanable())&&!backupWork)",reflectedPreflight);
    need(registryGuard!=pruner.npos&&registryGuard<pruner.find("ReflectedContract::Frame(function)",reflectedPreflight)
        &&pruner.find("if(CharacterLoadAudit::Token()&&!backups.empty())",reflectedPreflight)!=pruner.npos,
        "uncertified cleanup must return before reflection unless selected-entry backup/recovery work is requested");
    need(pruner.find("if (!registry || !registry->AnyCleanable())",directPreflight)<pruner.find("json::parse(utf8",directPreflight),
        "uncertified cleanup parses a character payload even though it cannot modify it");
    need(registrar.find("Non-blocking: native loading continues")!=registrar.npos
        &&pruner.find("Non-blocking: native character loading continues")!=pruner.npos,
        "deferred cleanup diagnostics must distinguish a skipped optional cleanup from a rejected character");
}
