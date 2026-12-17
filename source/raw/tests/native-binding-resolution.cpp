#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

static std::string Read(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) std::exit(2);
    std::ostringstream value;
    value << file.rdbuf();
    return value.str();
}

static void Check(bool value, const char* message)
{
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

int main(int argc, char** argv)
{
    Check(argc == 8, "seven source inputs supplied");
    const auto manager = Read(argv[1]);
    const auto loader = Read(argv[2]);
    const auto loadOrder = Read(argv[3]);
    const auto host = Read(argv[4]);
    const auto storefront = Read(argv[5]);
    const auto offsets = Read(argv[6]);
    const auto entrypoint = Read(argv[7]);
    Check(manager.find("ResolveUObjectVirtual") != std::string::npos, "vtable provider exists");
    Check(manager.find("UObject::VTableLayoutMap") != std::string::npos, "UE4SS vtable metadata used");
    Check(manager.find("VirtualQuery") != std::string::npos, "resolved target memory validated");
    Check(manager.find("live-vtable:") != std::string::npos, "provider provenance retained");
    Check(loader.find("Serialize__Ref_FArchive") != std::string::npos, "FArchive overload selected");
    Check(loader.find("if (DatatableSerializeCallbacks.empty())") != std::string::npos,
        "late Unreal-ready binding retry exists");
    Check(loader.find("normal GameInstance loading continues") != std::string::npos,
        "missing early binding is feature-scoped");
    Check(loader.find("IsDebugLoggingEnabled") == std::string::npos,
        "advanced logging never gates loader startup or execution");
    const auto autoReloadSetup = loader.find("void DragonWildsMainLoader::SetupAutoReload()");
    const auto autoReloadGate = loader.find("IsAutoReloadEnabled()");
    Check(autoReloadSetup != std::string::npos && autoReloadGate != std::string::npos
        && autoReloadGate > autoReloadSetup,
        "auto reload setting gates only watcher setup, not initial loader startup");
    Check(loader.find("WarnAboutUnknownFolders") == std::string::npos,
        "unknown mod-manager folders are not linted during normal mod loading");
    Check(loader.find("[CORE][READY] RuneSchema loaders initialized.") != std::string::npos,
        "core readiness is visible with standard logging");
    Check(loader.find("Unable to initialize RuneSchema core, signature for UDataTable::Serialize") == std::string::npos,
        "obsolete fatal diagnostic removed");
    Check(loadOrder.find("ModOrderState::WriteExpected(path,baseline,contents)") != std::string::npos,
        "load-order writes use the snapshot-checked atomic configuration writer");
    Check(host.find("runeschema.bindings") != std::string::npos, "binding discovery service registered");
    Check(host.find("binding.resolve") != std::string::npos, "binding capability registered");
    Check(host.find("ResolveBinding") != std::string::npos, "host binding resolver exported");
    Check(manager.find("CurrentNativeLane") != std::string::npos,
        "embedded executable signatures are selected by the active native lane");
    Check(manager.find("[BINDING:{}][UNAVAILABLE]") != std::string::npos,
        "a missing optional executable pattern is reported as a scoped warning");
    Check(storefront.find("NativeLane::SteamNative") != std::string::npos
        && storefront.find("NativeLane::GamePassNative") != std::string::npos
        && storefront.find("NativeLane::SharedOnly") != std::string::npos,
        "storefront selects one explicit native lane");
    Check(storefront.find("lane == NativeLane::SteamNative || lane == NativeLane::GamePassNative") != std::string::npos,
        "embedded AOBs are restricted to explicit storefront lanes");
    Check(manager.find("SteamSignatures") != std::string::npos
        && manager.find("GamePassSignatures") != std::string::npos,
        "Steam and WinGDK signatures are selected from isolated maps");
    for (const auto* oldGamePassFatal : {
            "Unable to initialize RuneSchema core, signature for UDataTable::Serialize is outdated",
            "Failed to find signature for FFieldClass::GetNameToFieldClassMap",
            "Failed to find signature for GetObjectsOfClass",
            "Failed to find signature for FName::ToString_Wchar"})
        Check(loader.find(oldGamePassFatal) == std::string::npos
                && manager.find(oldGamePassFatal) == std::string::npos,
            "0.7.5 Game Pass AOB failure cannot return");
    Check(offsets.find("if (FNameConstructorAddress)") != std::string::npos
        && offsets.find("if (FNameToStringAddress)") != std::string::npos,
        "missing storefront override preserves UE4SS host bindings");
    Check(entrypoint.find("Native binding lane:") != std::string::npos,
        "selected lane is announced for diagnostics");
    Check(storefront.find("DedicatedServer") != std::string::npos,
        "dedicated server executable detection is explicit");
    Check(entrypoint.find("[SERVER][SAFE-MODE]") != std::string::npos
        && entrypoint.find("Desktop Helpy is allowed; other client plugins remain suppressed") != std::string::npos
        && host.find("!PluginCatalog::DedicatedEligible(manifest)") != std::string::npos
        && entrypoint.find("if (m_startupFailed.load(std::memory_order_acquire)) return;") != std::string::npos
        && entrypoint.find("if (!PS::Storefront::IsDedicatedServer())") != std::string::npos
        && entrypoint.find("m_pluginHost.OnUiInit();") != std::string::npos
        && entrypoint.find("register_tab(STR(\"RuneSchema\")") != std::string::npos
        && entrypoint.find("m_pluginHost.OnUnrealInit();") != std::string::npos,
        "dedicated server permits only standalone Helpy while keeping other client plugins suppressed");
    const auto rawRoot=std::filesystem::weakly_canonical(argv[7]).parent_path().parent_path();
    const auto desktopRoot=rawRoot.parent_path()/"helpy"/"source";
    const auto navigation=Read(desktopRoot/"include/Core/HelpyNavigation.h");
    const auto desktop=Read(desktopRoot/"src/Generator/HelpyStandaloneWindow.cpp");
    const auto panel=Read(desktopRoot/"include/Generator/AuthoringPanel.h");
    const auto protocol=Read(rawRoot.parent_path()/"shared/Core/HelpyAuthoringProtocol.h");
    const auto registryBridge=Read(rawRoot/"src/Runtime/RegistryBridge.cpp");
    const auto placementStart=registryBridge.find("bool RegistryBridge::BlockBuildingRequest(");
    const auto localPlacement=registryBridge.find("if(authority&&LocalController(controller))return false;",placementStart);
    const auto placementIndex=registryBridge.find("if(!parameters||!BuildingRegistry)",placementStart);
    Check(placementStart!=std::string::npos&&localPlacement!=std::string::npos&&placementIndex!=std::string::npos
        &&localPlacement<placementIndex,"local host placement bypasses remote parameter and peer-registry checks");
    Check(registryBridge.find("BuildingNetworkGuard::Rejection(local,peer,index)",placementIndex)!=std::string::npos,
        "remote building placement still verifies registry identities");
    Check(entrypoint.find("BeginRuneSchemaTab(\"Authoring & Tools\"")==std::string::npos
        && navigation.find("case Page::Authoring:return \"Authoring\";")!=std::string::npos
        && navigation.find("case Page::Authoring:return Page::Tools;")!=std::string::npos
        && desktop.find("case Page::Authoring:")!=std::string::npos
        && desktop.find("AuthoringPanel::Render();")!=std::string::npos,
        "desktop Authoring Tools replaces the duplicate legacy authoring tab");
    const auto serverStart=desktop.find("if(HelpyEnvironment::Server())",desktop.find("void HelpyStandaloneWindow::ThreadMain()"));
    const auto serverShow=desktop.find("if(PluginRuntimeServices::StartHidden){ClosePopup();}",serverStart);
    Check(serverStart!=std::string::npos
        && desktop.find("CurrentPage=Page::DedicatedServer;",serverStart)<serverShow&&serverShow!=std::string::npos,
        "dedicated server opens its desktop configuration route without a local-player dependency");
    for(const auto* operation:{"AuthoringActivate","AuthoringSubmit","AuthoringSnapshot"})
        Check(host.find(operation)!=std::string::npos,"native host exposes all desktop authoring service routes");
    const auto bridgeStart=entrypoint.find("void PrepareAuthoringBridge()");
    Check(bridgeStart!=std::string::npos,"native authoring bridge is initialized");
    const auto bridge=entrypoint.substr(bridgeStart,entrypoint.find("\nprivate:",bridgeStart)-bridgeStart);
    Check(bridge.find("IsDedicatedServer")==std::string::npos
        && bridge.find("Bridge.Configure(settings.authoringTools,false)")!=std::string::npos
        && bridge.find("if (!settings.authoringTools || m_apiExportCallbackId != Hook::ERROR_ID) return;")!=std::string::npos
        && bridge.find("RegisterEngineTickPostCallback")!=std::string::npos
        && bridge.find("PS::InspectionTools::Tick();")!=std::string::npos
        && bridge.find("if(!PS::HelpyAuthoring::Bridge.TickActivation())return;")<bridge.find("PS::InspectionTools::Tick();")
        && bridge.find("Bridge.Configure(settings.authoringTools,m_apiExportCallbackId!=Hook::ERROR_ID)")!=std::string::npos
        && bridge.find("Bridge.WorldChanged();")!=std::string::npos,
        "dedicated-server backend preserves config, ready-hook, game-thread activation and world-reset gates");
    Check(entrypoint.find("PrepareAuthoringBridge();")<entrypoint.find("m_pluginHost.OnUnrealInit();")
        && protocol.find("if(!enabled||!ready)")!=std::string::npos
        && protocol.find("if(activation&&enabled&&ready)")!=std::string::npos
        && protocol.find("if(!enabled||!ready||!active)")!=std::string::npos
        && panel.find("AuthoringClient::Activate()")!=std::string::npos,
        "desktop uses explicit session activation after native readiness; requests cannot bypass it");
    Check(panel.find("HelpyMenu::Tabs(\"authoring-workflows\"")!=std::string::npos
        && panel.find("Export all loader schemas")!=std::string::npos
        && panel.find("SchemaExport")!=std::string::npos,
        "desktop authoring keeps workflow navigation and full schema export");
    const auto dllMain=entrypoint.find("BOOL APIENTRY DllMain(");
    const auto dllMainEnd=entrypoint.find("\n}",dllMain);
    const auto dllBody=dllMain==std::string::npos?std::string{}:entrypoint.substr(dllMain,dllMainEnd-dllMain);
    Check(!dllBody.empty() && dllBody.find("DLL_PROCESS_DETACH&&reserved")!=std::string::npos
        && dllBody.find("ProcessExitInProgress.store(true")!=std::string::npos
        && dllBody.find("DLL_PROCESS_ATTACH")==std::string::npos
        && dllBody.find("RuneSchema(")==std::string::npos && dllBody.find("MainLoader")==std::string::npos
        && entrypoint.find("return new RuneSchema();") != std::string::npos,
        "DLL entrypoint only marks process teardown; startup remains under UE4SS start_mod authority");
    Check(entrypoint.find("[RuneSchema][DID-NOT-START][CONSTRUCTION]") != std::string::npos
        && entrypoint.find("MainLoader.AbortStartup(\"unreal-init\"") != std::string::npos,
        "fatal construction and Unreal lifecycle failures are not annotated");
    Check(loader.find("[RuneSchema][DID-NOT-START][CORE]") != std::string::npos
        && loader.find("All RuneSchema runtime hooks and services were stopped") != std::string::npos
        && loader.find("[DEGRADED][SERVICE:data-registrar]") != std::string::npos
        && loader.find("Dedicated-server building cleanup will still check its live registries independently") != std::string::npos
        && loader.find("if (PS::Storefront::IsDedicatedServer()") != std::string::npos,
        "fatal core shutdown or degraded persistence startup is not correctly classified");
    Check(loader.find("[SERVER][REGISTRIES-READY]") != std::string::npos,
        "dedicated server registry readiness is announced explicitly");
    Check(loader.find("DedicatedServerRegistryReady") != std::string::npos
        && loader.find("[SERVER][REGISTRY-DEFERRED]") != std::string::npos
        && loader.find("m_dedicatedServerWorldReady.load") != std::string::npos,
        "dedicated server cloning and registration wait for InitGameState readiness");
    const auto has=[](const std::string& text,const char* value){return text.find(value)!=std::string::npos;};
    const auto policyRoot=rawRoot/"include/Runtime/BuildingPolicy";
    const auto policy=Read(policyRoot/"Policy.h"),policies=Read(policyRoot/"Bridge.h");
    const auto destruction=Read(policyRoot/"Destruction.h"),materials=Read(policyRoot/"MaterialCosts.h");
    const auto phase=Read(policyRoot/"PlayerPhasing.h"),placement=Read(policyRoot/"Placement.h");
    Check(has(policy,"RuneSchemaPlayerPhasing")&&has(policy,"RuneSchemaFreeBuildingMaterials")
        &&has(policy,"CheckPosition(fn);Check(fn,L\"ReturnValue\",L\"BoolProperty\",1)"),
        "optional cooked phase/material callbacks retain the validated v1 position/bool contract");
    Check(has(destruction,"RuneSchemaCanDismantleOwnBuilding")&&has(destruction,"permission.Object(L\"Player\",pawn.Result())")
        &&has(policies,"OwnDismantlePermission(object,")&&has(policies,"DISMANTLE_PERMISSION_FAILED"),
        "public own-actor dismantle callback must remain wired to native destruction and permission checks");
    const auto effects=policies.find("state.effects->Update(world,step)");
    Check(effects!=std::string::npos&&effects<policies.find("if(!manager)continue;")
        &&has(policies,"PLAYER_EFFECTS_UPDATE_FAILED")&&has(policies,"BUILDING_DAMAGE_UPDATE_FAILED")
        &&has(policies,"state.support.Update(")&&has(policies,"worlds[owner->GetWorld()].farming.Update("),
        "buffs must survive absent managers and independent native adapter failures without repeated failed binding");
    Check(has(materials,"~MaterialWaiver()")&&has(materials,"array->MoveAssign(saved,")
        &&has(materials,"BuildingNetworkGuard::PlacementIndexContract")&&has(materials,"void Clear()")
        &&has(policies,"materials.Before(")&&has(policies,"materials.After(")&&has(policies,"materials.Clear()")
        &&has(placement,"std::unique_ptr<MaterialWaiver> waiver"),
        "material waivers must preserve RPC index validation and restore shared recipes after native calls and cleanup");
    Check(has(phase,"Restore(it->second)")&&has(phase,"Collision(capsule,0);Mode(movement,5)")
        &&has(phase,"IsDead")&&has(policies,"phasing.clear()")
        &&has(policies,"!HasWorldPolicy(it->first,L\"RuneSchemaPlayerPhasing\")")
        &&has(policies,"it->second->Clear();it=phasing.erase(it)")&&has(policies,"if(HasWorldPolicy(world,L\"RuneSchemaPlayerPhasing\"))"),
        "disabled phasing must restore once and stop enumerating players");
    const auto damage=Read(policyRoot/"Damage.h"),world=Read(policyRoot/"WorldEffects.h");
    const auto support=Read(policyRoot/"Support.h"),ai=Read(policyRoot/"AIEffects.h"),passive=Read(policyRoot/"AIPassivity.h");
    Check(has(policy,"RuneSchemaWorldPolicyEnabled")&&has(policy,"CheckParameters(fn,2,true)")&&has(policy,"allowNamedOutput&&result->HasAnyPropertyFlags(CPF_OutParm)")&&has(policy,"L\"Policy\",L\"NameProperty\",sizeof(FName)")
        &&has(policy,"if(!fn)return {};")&&has(policy,"Providers(world,name)")&&has(world,"Providers(world,callback)")
        &&has(policies,"RefreshPolicies(world);RefreshActivity(world);"),"capabilities are optional, provider-specific and sampled after refresh");
    Check(has(damage,"!NeedsPolicyUpdate(enabled,Pending())")&&has(damage,"enabled&&PolicyBool(")
        &&has(policies,"state.damage->Update(manager,world,false)")&&has(support,"!context.originals.empty()")
        &&has(world,"if(resources)Resources(world);else if(!respawns.empty())RestoreResources();")
        &&has(world,"if(effects||vitality)UObjectGlobals::FindAllOf")&&has(world,"!presentProviders.contains(it->first)")
        &&has(world,"if(vitality||!rested.empty())Rest("),"disabling policies must drain damage, support, resource and player overrides");
    Check(has(policies,"Providers(world,L\"RuneSchemaBuildingOverlayEnabled\")")&&has(policies,"!visible.contains(it->first)")
        &&has(policies,"overlay.Clear();it=overlays.erase(it)")&&has(policies,"if(!farms.empty())")
        &&has(ai,"Providers(world,L\"RuneSchemaAIEffectCount\")")&&has(ai,"!presentOwners.contains(it->first)")
        &&has(passive,"Providers(actor->GetWorld(),L\"RuneSchemaAIPassivity\")")&&has(passive,"effects.HasState()"),
        "overlay/farm scans must idle and AI effects and attack locks must drain");
    const auto crafting=Read(policyRoot/"CraftingCosts.h");
    Check(has(policy,"RuneSchemaFreeCraftingMaterials")&&has(crafting,"L\"ItemsConsumed\"")
        &&has(crafting,"InventoryController:CraftRecipe")&&has(crafting,"InventoryController:Server_CraftRecipe")
        &&has(crafting,"CraftingFunctionLibrary:CanCraftRecipe")&&has(crafting,"CraftingFunctionLibrary:GetMaxAmountCraftableOfRecipe")
        &&has(crafting,"CraftingFunctionLibrary:HasRequiredConsumedItemsForRecipe"),
        "free crafting must cover native owning-player construction and ingredient UI validation boundaries");
    Check(has(crafting,"Ref(owner,L\"InventoryController\")==object")&&has(crafting,"Ref(owner,L\"InventoryComponent\")==inventory")
        &&has(crafting,"controller&&controller!=owner")&&has(crafting,"GetCurrentThreadId()!=thread")
        &&has(crafting,"ScopedCostSwap")&&has(crafting,"frames.pop_back()")
        &&has(policies,"crafting.Before(")&&has(policies,"crafting.After(")&&has(policies,"crafting.Clear()"),
        "crafting must retain exact player ownership, game-thread isolation and nested recipe restoration");
    Check(has(crafting,"NativeMethod(fn,i==1?4:1)")&&has(crafting,"bConsumeItemsIndividually")&&has(crafting,"savedIndividual")
        &&has(crafting,"NativeCan")&&has(crafting,"NativeMax")&&has(crafting,"NativeHas")&&has(policies,"crafting.InstallNative()"),
        "native direct crafting and AnyOf restoration must use the same scoped owner checks");
    const auto menus=Read(policyRoot/"MaterialMenus.h");
    Check(has(materials,"NativeMethod(fn,0)")&&has(materials,"ContainedItemDataRow")&&has(materials,"ScopedCostSwap")
        &&has(menus,"CurrentStation")&&has(menus,"IsActivated")&&has(menus,"IsVisible")&&has(menus,"allowed!=state.Allowed")
        &&has(policies,"menus.Update(")&&has(policies,"menus.Clear()"),
        "native material menus must refresh only active local menus on policy transitions");
    for(const auto* forbidden:{"FindAllOf","PreventOriginalFunctionCall","FuelConsumedOverride","RecipesUnlocked","XPMultiplier","BonusCount"})
        Check(!has(crafting,forbidden),"free crafting must not scan players, replace native validation or edit progression/output/fuel data");
    const auto runTick=policies.find("void RunTick(");
    const auto tickDebounce=policies.find("if(elapsed<.1f)return;",runTick);
    Check(!has(policies,"IsInGameThread")&&!has(policies,"GetGameThreadId")
        &&runTick!=std::string::npos&&tickDebounce!=std::string::npos
        &&policies.find("EnsureTick();",policies.find("void Start()"))<runTick
        &&policies.find("crafting.OnTick();",runTick)<tickDebounce
        &&policies.find("aiPassivity.CaptureGameThread();",runTick)<tickDebounce,
        "Bridge::Start runs during on_unreal_init before UGameEngine::Tick initializes GameThreadId; thread capture must happen on the first real engine tick");
    std::cout << "Native binding resolution contract passed.\n";
}
