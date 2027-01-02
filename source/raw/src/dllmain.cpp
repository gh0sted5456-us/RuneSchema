#include "Runtime/HelpyHudInterfaces.h"
#include "Runtime/BuildingPolicy/Bridge.h"
#include "Runtime/FarmLua.h"
#include "Runtime/HelpyModMenu.h"
#include "Runtime/HelpyPlayerAccess.h"
#include "Core/ProcessExitFuture.h"
#include "Utility/StructuredDiagnostics.h"
#include "Utility/StructuredDiagnosticB3D.h"
#include <atomic>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <mutex>
#include <unordered_map>
#include <vector>
#include "imgui.h"
#include "Runtime/UE4SSCompatibility.h"
#include "Unreal/Hooks.hpp"
#include "Mod/CppUserModBase.hpp"
#include "LuaMadeSimple/LuaMadeSimple.hpp"
#include "Runtime/MapRegistryLua.h"
#include "Core/PlayerStateRetry.h"
#include "Loader/MovieSubloader.h"
#include "Runtime/HostServices.h"
#include "Generator/JsonSchemaGenerator.h"
#include "Generator/InspectionTools.h"
#include "Core/HelpyAuthoringProtocol.h"
#include "Runtime/SearchJobs.h"
#include "Runtime/NetworkRoleMonitor.h"
#include "Generator/NiagaraTest.h"
#include "Generator/LoaderTemplate.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Generator/AppearanceTrace.h"
#include "Generator/PlayerTrace.h"
#include "Loader/DragonWildsMainLoader.h"
#include "Runtime/PakLoader.h"
#include "Runtime/PluginHost.h"
#include "Runtime/QuickLoad.h"
#include "Runtime/GamePassDirectConnect.h"
#include "Runtime/AdditionalLogging.h"
#include "Runtime/ModHealthService.h"
#include "Loader/ModLoadOrder.h"
#include "Loader/ModOrderPolicy.h"
#include "Utility/Config.h"
#include "Core/GarbageCollectionTuning.h"
#include "Utility/BuildInfo.h"
#include "Runtime/Storefront.h"
#include "Runtime/BPModLoaderIntegration.h"
#include "Runtime/UE4SSPackageIntegration.h"
#include "Runtime/MappingBackbone.h"
#include "Runtime/AutoMapping.h"
#include "Core/NativeInventoryMarkInput.h"
#include "Runtime/ConsoleCommands.h"
#include "Utility/Logging.h"
#include "Utility/StartupTrace.h"
#include "Runtime/PluginActivation.h"
#include "SDK/DragonWildsSignatures.h"
#include "SDK/UnrealOffsets.h"

using namespace RC;
using namespace RC::Unreal;

namespace {
enum class TabRole { Settings, Diagnostics, SavedData, Exports };

struct LoadOrderRow {
    std::string name;
    bool enabled = true;
    bool installed = true;
    std::vector<size_t> loaders;
    std::vector<std::string> patches;
};
struct LoadOrderEditorState {
    bool loaded = false;
    bool dirty = false;
    std::string status;
    std::vector<LoadOrderRow> rows;
    DragonWilds::ModOrderState::Snapshot snapshot;
};

constexpr auto KnownLoaders=[] {
    std::array<const char*,PS::LoaderCapabilities.size()> names{};
    for(size_t i=0;i<names.size();++i)names[i]=PS::LoaderCapabilities[i].Name;
    return names;
}();
constexpr ImVec4 loaderColors[]{
    {0.44f,0.34f,0.62f,1}, // abilities
    {0.55f,0.28f,0.28f,1}, // ai
    {0.22f,0.43f,0.64f,1}, // assets
    {0.22f,0.37f,0.58f,1}, // blueprints
    {0.50f,0.38f,0.22f,1}, // buildings
    {0.26f,0.46f,0.54f,1}, // containers
    {0.32f,0.43f,0.24f,1}, // courses
    {0.40f,0.36f,0.52f,1}, // dialogue
    {0.52f,0.35f,0.24f,1}, // difficulty
    {0.54f,0.29f,0.38f,1}, // effects
    {0.48f,0.36f,0.54f,1}, // emotes
    {0.38f,0.36f,0.55f,1}, // enums
    {0.46f,0.29f,0.35f,1}, // equipment
    {0.55f,0.31f,0.22f,1}, // events
    {0.28f,0.50f,0.26f,1}, // farming
    {0.34f,0.48f,0.46f,1}, // followers
    {0.40f,0.42f,0.56f,1}, // hooks
    {0.46f,0.39f,0.25f,1}, // journal
    {0.56f,0.44f,0.20f,1}, // loot
    {0.42f,0.34f,0.25f,1}, // lore
    {0.51f,0.37f,0.21f,1}, // mounts
    {0.48f,0.34f,0.58f,1}, // nameplates
    {0.57f,0.32f,0.18f,1}, // niagara
    {0.36f,0.46f,0.58f,1}, // notifications
    {0.35f,0.45f,0.55f,1}, // npc
    {0.48f,0.42f,0.24f,1}, // perks
    {0.43f,0.32f,0.59f,1}, // players
    {0.58f,0.47f,0.22f,1}, // prayers
    {0.47f,0.40f,0.24f,1}, // quests
    {0.28f,0.43f,0.49f,1}, // raw
    {0.24f,0.44f,0.32f,1}, // recipes
    {0.24f,0.46f,0.44f,1}, // regions
    {0.36f,0.39f,0.57f,1}, // registry
    {0.34f,0.36f,0.62f,1}, // runecrafting
    {0.52f,0.30f,0.23f,1}, // skills
    {0.29f,0.47f,0.37f,1}, // spawns
    {0.44f,0.34f,0.62f,1}, // spells
    {0.52f,0.30f,0.44f,1}, // statuseffects
    {0.48f,0.32f,0.43f,1}, // strings
    {0.24f,0.46f,0.28f,1}, // trees
    {0.30f,0.43f,0.43f,1}, // vendors
    {0.56f,0.34f,0.28f,1}, // weaponeffects
    {0.30f,0.44f,0.56f,1}};// weather
constexpr ImVec4 niagaraColor{0.57f,0.32f,0.18f,1};


std::filesystem::path RuneSchemaModsRoot() {
    return std::filesystem::path(PS::HostServices::WorkingDirectory()) / "Mods" / "RuneSchema" / "mods";
}

void RefreshLoadOrderEditor(LoadOrderEditorState& state, const std::filesystem::path& modsRoot,
    bool /*strictValues*/) {
    state.rows.clear();
    state.dirty = false;
    state.loaded = false;
    try {
    state.snapshot=DragonWilds::ModOrderState::Read(DragonWilds::ModLoadOrder::GetOrderPath(modsRoot));
    std::vector<std::string> discovered;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(modsRoot, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        const auto name = it->path().filename().string();
        if (name != "RuneSchema") discovered.push_back(name);
    }
    std::sort(discovered.begin(), discovered.end());
    if(ec)throw std::runtime_error("Cannot scan mod folders");
    const auto plan=DragonWilds::ModOrderState::Reconcile(
        DragonWilds::ModOrderState::Parse(state.snapshot.Contents),discovered);
    for (const auto& entry : plan.Entries) {
        const auto& name=entry.Name;
        const auto mod = modsRoot / name;
        LoadOrderRow row{name, entry.Enabled, std::filesystem::is_directory(mod, ec)};
        ec.clear();
        for (size_t loader = 0; loader < std::size(KnownLoaders); ++loader) {
            const auto folder = mod / KnownLoaders[loader];
            if (!std::filesystem::is_directory(folder, ec)) { ec.clear(); continue; }
            row.loaders.push_back(loader);
            size_t inspected = 0;
            for (std::filesystem::directory_iterator files(folder, ec), end;
                !ec && files != end && inspected < 2048; files.increment(ec), ++inspected) {
                if (!files->is_regular_file(ec)) continue;
                const auto extension = files->path().extension().string();
                if (extension != ".json" && extension != ".jsonc") continue;
                const auto size = files->file_size(ec);
                if (ec || size > 1024 * 1024) { ec.clear(); continue; }
                std::ifstream input(files->path(), std::ios::binary);
                const std::string text((std::istreambuf_iterator<char>(input)), {});
                if (text.find("\"$Patch\"") != std::string::npos)
                    row.patches.push_back(name + "/" + KnownLoaders[loader] + "/" + files->path().filename().string());
            }
            ec.clear();
        }
        state.rows.push_back(std::move(row));
    }
    state.loaded = true;
    state.status = ec ? "Load-order scan completed with filesystem warnings." : "Load order loaded from disk.";
    } catch(const std::exception& error) {
        state.rows.clear();state.status=std::string("Cannot read load order: ")+error.what()+". No changes saved.";
    }
}

bool BeginRuneSchemaTab(const char* label, TabRole role, const ImVec4* custom = nullptr,
    const ImVec4* labelColor = nullptr) {
    constexpr ImVec4 accents[]{
        {0.22f, 0.43f, 0.64f, 1.0f},
        {0.55f, 0.37f, 0.15f, 1.0f},
        {0.43f, 0.32f, 0.59f, 1.0f},
        {0.16f, 0.46f, 0.40f, 1.0f}
    };
    const auto accent = custom ? *custom : accents[static_cast<int>(role)];
    const auto shade = [&](float scale) {
        return ImVec4(accent.x * scale, accent.y * scale, accent.z * scale, 1.0f);
    };
    ImGui::PushStyleColor(ImGuiCol_Tab, shade(0.55f));
    ImGui::PushStyleColor(ImGuiCol_TabHovered, shade(1.1f));
    ImGui::PushStyleColor(ImGuiCol_TabSelected, accent);
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, shade(1.4f));
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, shade(0.45f));
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, shade(0.8f));
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, accent);
    ImGui::PushStyleColor(ImGuiCol_Text,
        labelColor ? *labelColor : ImVec4(0.96f, 0.96f, 0.96f, 1.0f));
    const bool selected = ImGui::BeginTabItem(label);
    ImGui::PopStyleColor(8);
    if (selected) {
        const auto tabMin = ImGui::GetItemRectMin();
        const auto tabMax = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(
            ImVec2(tabMin.x + 1.0f, tabMin.y + 1.0f),
            ImVec2(tabMax.x - 1.0f, tabMax.y - 1.0f),
            ImGui::GetColorU32(accent), 3.0f, 0, 1.5f);
        const auto light = [&](float amount) {
            return ImVec4(accent.x + (1.0f - accent.x) * amount,
                accent.y + (1.0f - accent.y) * amount,
                accent.z + (1.0f - accent.z) * amount, 1.0f);
        };
        for (const auto color : {ImGuiCol_FrameBg, ImGuiCol_Button, ImGuiCol_Header})
            ImGui::PushStyleColor(color, shade(0.85f));
        for (const auto color : {ImGuiCol_FrameBgHovered, ImGuiCol_ButtonHovered, ImGuiCol_HeaderHovered})
            ImGui::PushStyleColor(color, accent);
        for (const auto color : {ImGuiCol_FrameBgActive, ImGuiCol_ButtonActive, ImGuiCol_HeaderActive})
            ImGui::PushStyleColor(color, shade(0.7f));
        ImGui::PushStyleColor(ImGuiCol_CheckMark, light(0.8f));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, light(0.6f));
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, light(0.85f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, shade(0.85f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, accent);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, light(0.3f));
        ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, shade(0.65f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.96f, 0.96f, 1.0f));
    }
    return selected;
}

void EndRuneSchemaTab() {
    // Nested tabs restore their parent's colors; outer tabs restore the host theme.
    ImGui::PopStyleColor(17);
    ImGui::EndTabItem();
}

}

class RuneSchema : public RC::CppUserModBase
{
public:
    RuneSchema() : CppUserModBase()
    {
        ModName = STR("RuneSchema");
        ModVersion = RC::to_generic_string(PS::BuildInfo::Version);
        ModDescription = STR("Allows modifying of DragonWilds's assets dynamically.");
        ModAuthors = STR("See RuneSchema Settings > Attribution");

        auto config = PS::PSConfig::Get();
        PS::StartupTrace::Mark("config load begin");
        config->Load();
        ApplySafeGarbageCollectionTuning("startup");
        PS::QuickLoad::InitializeEarly();
        PS::AutoMapping::Prepare();
        if(!PS::Storefront::IsDedicatedServer()){
            for(int key=0;key<256;++key)if(PS::NativeInventoryMarkInput::Bindable(key)||key==VK_ESCAPE){
                for(int modifiers=0;modifiers<4;++modifiers){
                    Input::Handler::ModifierKeyArray keys{};
                    if(modifiers&1)keys[0]=Input::ModifierKey::CONTROL;
                    if(modifiers&2)keys[1]=Input::ModifierKey::SHIFT;
                    register_keydown_event(static_cast<Input::Key>(key),keys,[key,modifiers]{
                        DWORD process=0;GetWindowThreadProcessId(GetForegroundWindow(),&process);
                        if(process==GetCurrentProcessId())PS::InventoryMarkInput.Push(key,modifiers);
                    });
                }
            }
        }
        try {
            for(const auto& diagnostic:PS::UE4SSPackageIntegration::Prepare(std::filesystem::path(PS::HostServices::WorkingDirectory())))
                PS::Log<LogLevel::Warning>(STR("[UE4SS-PACKAGES] {}\n"),PS::ToWideSafe(diagnostic.c_str()));
            const auto root=PS::HostServices::ModDirectory();
            const auto discovery=PS::ConfigFiles::Read(root/"scripts"/"package-discovery.lua",128*1024);
            m_packageDiscoveryBootstrap="local install=(function()\n"+discovery+"\nend)();install("
                +nlohmann::json(RC::to_string(root.generic_wstring())).dump()+")";
        }catch(const std::exception& error){
            (void)PS::LogStructuredFallback<LogLevel::Warning>(
                PS::StructuredDiagnosticB3D::Report("RS-CORE-030","Warning","Partial",
                "UE4SS package preparation interrupted",error.what(),"UE4SSPackageIntegration","Application"),
                STR("[UE4SS-PACKAGES][PARTIAL] {}\n"),PS::ToWideSafe(error.what()));
        }
        const auto& storefront=PS::Storefront::CurrentDetection();
        if (!storefront.DedicatedServer) {
            try {
                const auto ue4ssRoot = std::filesystem::path(PS::HostServices::WorkingDirectory());
                auto content = storefront.Executable.parent_path();
                if (!content.empty()) content = content.parent_path();
                if (!content.empty()) content = content.parent_path();
                const auto& bpSettings = config->GetSettings().bpModLoader;
                const auto result = bpSettings.luaActorLoader
                    ? PS::BPModLoaderIntegration::PrepareLua(
                        ue4ssRoot, content / "Content" / "Paks" / "LogicMods")
                    : PS::BPModLoaderIntegration::Prepare(
                        ue4ssRoot, content / "Content" / "Paks" / "LogicMods",
                        bpSettings.patchScript);
                if (result.Active && bpSettings.luaActorLoader)
                    PS::Log<LogLevel::Normal>(TEXT(
                        "[LOGIC-PAK][RUNE-LUA] {} RuneSchema package(s) queued for the Lua ModActor loader; BPModLoaderMod is untouched.\n"),
                        result.Submitted);
                else if (result.Active)
                    PS::Log<LogLevel::Normal>(TEXT(
                        "[LOGIC-PAK][BP-LOADER] {} RuneSchema package(s) submitted before Lua startup. {}.\n"),
                        result.Submitted, PS::ToWideSafe(result.Detail.c_str()));
                if (result.Patched)
                    PS::Log<LogLevel::Normal>(TEXT(
                        "[LOGIC-PAK][BP-LOADER][UPDATED] BPModLoaderMod integration refreshed atomically. This game launch will use it; restart after changing either mod during play.\n"));
                if (!result.Active && result.Detail == "script patch disabled by settings; native ModActor fallback owns startup")
                    PS::Log<LogLevel::Normal>(TEXT(
                        "[LOGIC-PAK][BP-LOADER] Script patch disabled; BPModLoaderMod is untouched and native ModActor fallback owns RuneSchema packages.\n"));
                else if (!result.Active && result.Detail != "RuneSchema is disabled")
                    PS::Log<LogLevel::Warning>(TEXT(
                        "[LOGIC-PAK][BP-LOADER][PARTIAL] {}. Native ModActor fallback remains available.\n"),
                        PS::ToWideSafe(result.Detail.c_str()));
            } catch (const std::exception& error) {
                (void)PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3D::Report("RS-CORE-031","Warning","Skipped",
                    "BP Mod Loader integration skipped",error.what(),"BPModLoaderIntegration","Application"),
                    TEXT(
                    "[LOGIC-PAK][BP-LOADER][PARTIAL] Integration skipped: {}. Native ModActor fallback remains available.\n"),
                    PS::ToWideSafe(error.what()));
            }
        } else {
            const auto result = PS::BPModLoaderIntegration::PrepareDedicatedServer(
                std::filesystem::path(PS::HostServices::WorkingDirectory()));
            if (result.Detail == "client LogicMod handoff lists cleared for dedicated server")
                PS::Log<LogLevel::Normal>(TEXT("[LOGIC-PAK][SERVER] Client ModActor handoff cleared.\n"));
            else
                PS::Log<LogLevel::Warning>(TEXT("[LOGIC-PAK][SERVER][PARTIAL] {}.\n"),
                    PS::ToWideSafe(result.Detail.c_str()));
        }
        {
            const auto pluginRoot=std::filesystem::path(PS::HostServices::WorkingDirectory())/"Mods"/"RuneSchema";
            {
                // Hold the update lock through recovery and the plugin scan/load. Without it,
                // Helpy/plugins is skipped for this session (fail closed); core plugins still load.
                PS::PluginActivation::StartupLease lease(pluginRoot);
                for(const auto& note:lease.Notes())
                    PS::Log<LogLevel::Warning>(STR("[PLUGIN-ACTIVATION] {}.\n"),PS::ToWideSafe(note));
                m_pluginHost.Load(pluginRoot);
            }
            m_pluginHost.StartDesktop();
            for(const auto& message:m_pluginHost.Diagnostics())
                PS::Log<LogLevel::Normal>(TEXT("Plugin host: {}\n"),PS::ToWideSafe(message.c_str()));
            for(const auto& connection:m_pluginHost.Connections())
                PS::Log<LogLevel::Normal>(TEXT("Plugin connection enabled: {}\n"),PS::ToWideSafe(connection.c_str()));
            if(!m_pluginHost.HasCapability("bridge.registry"))
                PS::Log<LogLevel::Normal>(TEXT("RSNetworking is not active. Local loaders remain enabled.\n"));
            if(m_pluginHost.HasCapability("helpy.navigation"))try {
                const auto about=m_pluginHost.Call("RuneSchema.Core","helpy.about","{}");
                PS::Log<LogLevel::Normal>(TEXT("Helpy plugin service: {}\n"),PS::ToWideSafe(about.c_str()));
            } catch(const std::exception& error) {
                (void)PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3D::Report("RS-CORE-032","Warning","Skipped",
                    "HELPY service validation failed",error.what(),"HelpyPluginService","Validation"),
                    TEXT("Helpy plugin service validation failed: {}\n"),PS::ToWideSafe(error.what()));
            }
        }
        if (storefront.DedicatedServer) {
            PS::Log<LogLevel::Normal>(TEXT(
                "[SERVER][SAFE-MODE] Dedicated server detected. Desktop Helpy is allowed; other client plugins remain suppressed. Authoritative registry loaders remain enabled.\n"));
        }
        PS::UE4SSCompatibility::Report();
        // Storefront selection controls native signature lookup.
        PS::ConsolidatedLog<RC::LogLevel::Normal>(TEXT("[RuneSchema] Runtime storefront: {} | reason: {} | package profile: Universal.\n"),
            PS::ToWideSafe(PS::Storefront::Name(storefront.Value)),storefront.Reason);
        PS::ConsolidatedLog<RC::LogLevel::Normal>(TEXT("[RuneSchema] Native binding lane: {}.\n"),
            PS::ToWideSafe(PS::Storefront::NativeLaneName(PS::Storefront::CurrentNativeLane())));
        if(storefront.Value==PS::Storefront::Kind::GamePass) {
            const auto signatureState=storefront.HasGamePassSignatures?TEXT("available"):TEXT("missing");
            PS::ConsolidatedLog<RC::LogLevel::Normal>(TEXT("[RuneSchema] Game Pass pivot: UE4SS_Signatures={} at {} | isolated WinGDK native lane selected.\n"),
                signatureState,storefront.SignatureRoot.wstring());
        }
        const auto& mapping=PS::MappingBackbone::Current(std::filesystem::path(PS::HostServices::WorkingDirectory()));
        if(mapping.Available)
            PS::ConsolidatedLog<RC::LogLevel::Normal>(TEXT("[RuneSchema] Mapping backbone: {} | bytes={} | fingerprint={}.\n"),
                mapping.Path.wstring(),mapping.Size,PS::ToWideSafe(mapping.Fingerprint.c_str()));
        else
            PS::ConsolidatedLog<RC::LogLevel::Normal>(TEXT("[RuneSchema] Mapping backbone: no validated runtime mapping available yet; live reflection remains authoritative.\n"));
        PS::StartupTrace::Mark("signature scan begin");

        DragonWilds::SignatureManager::Initialize();
        PS::StartupTrace::Mark("signature scan complete; offsets begin");

        DragonWilds::UnrealOffsets::Initialize();
        PS::StartupTrace::Mark("offsets complete; early hooks begin");

        MainLoader.PreInitialize(m_pluginHost.HasCapability("ue4ss.sister-content"));
        PS::StartupTrace::Mark("early hooks complete");

        PS::ConsoleNotice(STR("[RuneSchema] v{} loaded | {} | Details in RuneSchema.log\n"),
            ModVersion, PS::ToWideSafe(PS::Storefront::Name(storefront.Value)));
    }

    ~RuneSchema() override
    {
        m_buildingPolicy.Stop();
        PS::InventoryMarkInput.Reset();
        StopRuntimeServices();
        if (m_apiExportCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_apiExportCallbackId);
        if (m_toolsWorldCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_toolsWorldCallbackId);
        m_apiExportCallbackId = Hook::ERROR_ID;
        m_toolsWorldCallbackId = Hook::ERROR_ID;
        PS::AutoMapping::Stop();
        ShutdownLoadersThenPlugins();
        // Shared ProcessEvent callbacks; loaders removed their own routes when destroyed.
        PS::ProcessEventDispatch::Shutdown();
        PS::PlayerTrace::Cancel();
        PS::AppearanceTrace::Cancel();
        PS::NiagaraTest::Unbind();
        ApplySafeGarbageCollectionTuning("shutdown");
        PS::StructuredDiagnostics::Shutdown();
        PS::DiagnosticLog::Shutdown();
    }

    static void ApplySafeGarbageCollectionTuning(const char* phase) noexcept
    {
        try {
            const auto* config = PS::PSConfig::Get();
            if (!config || !config->GetSettings().garbageCollection.enabled) return;
            const auto result = PS::GarbageCollectionTuning::ApplyForCurrentStorefront(
                config->ServerSavedDirectory());
            using Status = PS::GarbageCollectionTuning::ApplyResult::Status;
            if (result.Outcome == Status::Updated) {
                PS::Log<LogLevel::Normal>(STR("[GC-TUNING][{}] Added {} safe UE5 GC flag(s) to {}: {}.\n"),
                    PS::ToWideSafe(phase), result.AddedCount, result.Path.wstring(),
                    PS::ToWideSafe(result.Detail));
            } else if (result.Outcome == Status::Failed) {
                PS::Log<LogLevel::Warning>(STR("[GC-TUNING][{}] Skipped Engine.ini update ({}): {}.\n"),
                    PS::ToWideSafe(phase), result.Path.wstring(), PS::ToWideSafe(result.Detail));
            }
        } catch (...) {}
    }

    // Shared by the startup-failure handler, the on_unreal_init catch and the destructor; runs once.
    void StopRuntimeServices()
    {
        if (m_runtimeServicesStopped.exchange(true, std::memory_order_acq_rel)) return;
        m_consoleCommands.Shutdown();
        PS::ModHealthService::Shutdown();
        PS::QuickLoad::Shutdown();
        PS::GamePassDirectConnect::Shutdown();
        PS::AdditionalLogging::Shutdown();
        PS::MovieSubloader::Stop();
        m_networkRoleMonitor.Stop();
        PS::RuntimeJobs::Shutdown();
    }

    // MainLoader hooks and loader callbacks can call into plugins: stop them before FreeLibrary. Loaders are freed
    // only after plugins shut down, because a plugin's shutdown may still call core services backed by a loader.
    void ShutdownLoadersThenPlugins()
    {
        MainLoader.StopCallbacks();
        m_pluginHost.Shutdown();
        MainLoader.Shutdown();
    }

    auto on_ui_init() -> void override
    {
        if (m_startupFailed.load(std::memory_order_acquire)) return;
        PS::StartupTrace::Mark("UE4SS on_ui_init begin");
        if (!PS::HostServices::GuiEnabled())
        {
            PS::StartupTrace::Mark("UE4SS on_ui_init skipped: GUI unavailable");
            return;
        }

        PS::HostServices::InitializeGui();

        // The core diagnostics/settings tab is safe on a dedicated server.
        // Native GUI plugins remain client-only because they own viewport,
        // input, UMG, and local-player presentation behavior.
        if (!PS::Storefront::IsDedicatedServer())
            m_pluginHost.OnUiInit();

        register_tab(STR("RuneSchema"), [](CppUserModBase* instance) {
            auto mod = dynamic_cast<RuneSchema*>(instance);
            if (!mod)
            {
                return;
            }

            mod->render_settings();
        });

        PS::StartupTrace::Mark("UE4SS RuneSchema tab registered");

    }

    auto render_settings() -> void
    {
        auto* config = PS::PSConfig::Get();
        auto& settings = config->GetMutableSettings();
        if (ImGui::Button("Save settings")) {
            if (config->Save())
                PS::Log<LogLevel::Normal>(STR("RuneSchema settings saved. Restart for startup settings.\n"));
        }
        if (!config->GetStatus().empty()) ImGui::TextWrapped("%s", config->GetStatus().c_str());
        ImGui::Separator();
        // The OS client area can be smaller than the host's reported window size.
        const auto clientBottom = ImGui::GetMainViewport()->Pos.y + ImGui::GetIO().DisplaySize.y;
        const auto visibleHeight = clientBottom - ImGui::GetCursorScreenPos().y
            - ImGui::GetStyle().WindowPadding.y - ImGui::GetFrameHeightWithSpacing();
        const auto viewportHeight = std::max(1.0f, std::min(ImGui::GetContentRegionAvail().y, visibleHeight));
        ImGui::BeginChild("SettingsViewport", ImVec2(0, viewportHeight), false,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        if (ImGui::BeginTabBar("RuneSchemaSettings")) {
        if (BeginRuneSchemaTab("General", TabRole::Settings)) {
        static int settingsPage = 0;
        ImGui::BeginChild("SettingsRail", ImVec2(125, 0), true);
        constexpr const char* settingsLabels[]{"General", "Runtime", "About"};
        for (int i = 0; i < 3; ++i) {
            const bool active = settingsPage == i;
            if (active) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            if (ImGui::Button(settingsLabels[i], ImVec2(-1, 0))) settingsPage = i;
            if (active) ImGui::PopStyleColor();
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("SettingsContent", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        ImGui::PushID("Settings");
        if (settingsPage == 0) {
            ImGui::SeparatorText("General RuneSchema behavior");
            ImGui::TextWrapped("Core settings that affect the whole RuneSchema runtime.");
            ImGui::SeparatorText("Messages");
            ImGui::Checkbox("Advanced logging", &settings.advancedLogging);
            ImGui::TextWrapped("RuneSchema.log mirrors normal messages in the selected log folder. Advanced logging adds detailed loader and bridge traces to that file only; UE4SS keeps concise output.");
            ImGui::Checkbox("Keep logs in UE4SS (next launch)", &settings.logsInUE4SS);
            ImGui::Checkbox("Archive RuneSchema logs (restart required)", &settings.archiveLogs);
            ImGui::TextWrapped("Each launch starts a fresh continuous RuneSchema.log. Archiving keeps the previous run in logs/ with a UTC date-time filename. No mid-run size rotation or automatic archive deletion. UE4SS.log is unchanged.");
            ImGui::Checkbox("Color-code loader annotations", &settings.colorCodeLoaderAnnotations);
            ImGui::TextWrapped("When enabled, /loader annotations in Server & Loaders > Installed Mods use the matching loader color.");
        } else if(settingsPage==1) {
            ImGui::SeparatorText("Runtime and reload");
            ImGui::Checkbox("Automatic JSON reload", &settings.enableAutoReload);
            ImGui::Checkbox("Mod authoring tools (restart required)", &settings.authoringTools);
            ImGui::TextWrapped("Enables presets, traces, inspection, exports, save cleanup, and guided loader authoring. It uses only the live job, export, and saved-result folders required by those tools.");
            ImGui::Checkbox("Advanced diagnostics (restart required)", &settings.advancedRuntime);
            ImGui::TextWrapped("Enables full catalog scans, diagnostic caches, and heavyweight troubleshooting. It is not required for normal authoring or gameplay.");
            ImGui::BeginDisabled(!settings.advancedRuntime);
            ImGui::Checkbox("Enable diagnostic jobs (restart required)", &settings.diagnosticJobs.enabled);
            ImGui::TextWrapped("Trace jobs are defined by JSON/JSONC profiles under settings/jobs. Event results are written under runtime/live/jobs/exports without console spam unless a profile explicitly enables consoleEvents.");
            ImGui::TextWrapped("Jobs run from settings/jobs recursively and do not require a player. Turning Advanced diagnostics off disables every job.");
            ImGui::Checkbox("Export persistence ledger (restart required)", &settings.diagnostics.persistenceLedger);
            ImGui::TextWrapped("Writes a diagnostic inventory of RuneSchema mod PersistenceIDs, InternalNames, owners, and source paths. The ledger is never used for cleanup or loading decisions.");
            ImGui::EndDisabled();
            ImGui::Checkbox("Warn about large recipe catalogs", &settings.diagnostics.largeRecipeWorkloadWarning);
            ImGui::Checkbox("Performance diagnostics", &settings.diagnostics.performance);
            ImGui::InputInt("Recipe warning threshold", &settings.diagnostics.largeRecipeWarningThreshold);
            settings.diagnostics.largeRecipeWarningThreshold = std::clamp(
                settings.diagnostics.largeRecipeWarningThreshold, 1, 10000000);
            ImGui::TextWrapped("Default: warn only above 50,000 authored recipes. This advisory setting never limits, skips, or changes recipe loading and works independently of Advanced diagnostics.");
            ImGui::SeparatorText("Optional combat fallback");
            ImGui::Checkbox("Enable combat fallback helpers (restart required)", &settings.combatFallback.enabled);
            ImGui::TextWrapped("These switches affect only RuneSchema's optional weapon attack helpers. Item, recipe, quest, spell persistence, and save cleanup registries are not changed by them.");
            ImGui::BeginDisabled(!settings.combatFallback.enabled);
            ImGui::Checkbox("AdditionalWeapons melee bridge", &settings.combatFallback.additionalWeapons);
            ImGui::Checkbox("Cooked-manifest melee collections", &settings.combatFallback.manifestMelee);
            ImGui::Checkbox("Item-owned ranged collections", &settings.combatFallback.rangedEquipment);
            ImGui::Checkbox("Allow first-world live component mutation", &settings.combatFallback.initialWorldMutation);
            ImGui::TextWrapped("Turn the last option off to keep startup component-default registration but prevent RuneSchema from changing combat components that already exist in the first gameplay world.");
            ImGui::EndDisabled();
            ImGui::SeparatorText("Custom region arrival");
            auto& grace=settings.playerControl.buildingPieceGraceSeconds;
            ImGui::InputDouble("Building floor grace (seconds)", &grace, 0.25, 1.0, "%.2f");
            grace=std::clamp(grace,0.0,10.0);
            ImGui::TextWrapped("After world readiness, release the entry hold on a confirmed building floor while scenery loads. Zero still requires stable ground. Applies on the next arrival.");
            ImGui::SeparatorText("Progress persistence");
            ImGui::Checkbox("Blanket save cleanup (fallback)", &settings.persistence.blanketCleanup);
            ImGui::Checkbox("Apply cleanup changes at next world entry", &settings.persistence.cleanupOnWorldEntry);
            ImGui::TextWrapped("Blanket cleanup uses the original broad pass at a safe load boundary; off limits cleanup to the selected character/world. Activation on reads the saved choice at the next world entry; off retains the session policy until restart. Save these choices below. Preview alone never authorizes cleanup. Both modes require verified backups.");
            ImGui::Checkbox("Save RuneSchema character customization", &settings.persistence.characterCustomization);
            ImGui::TextWrapped("Off by default. Character option and data-table loaders remain active, but automatic /players appearance assignments do not rewrite CustomizationSaveData.");
            ImGui::Checkbox("Save Bypass by default (restart required)", &settings.persistence.allowCorruptCharacterEntry);
            ImGui::TextWrapped("Unchecked: Normal and Quick Launch use bypass only after a rejected character check, including direct native loads; a character whose saved state the game refused stays out of the world. Checked: prefer bypass by default, and also enter a refused saved state with default progress. Native loading runs once. Dedicated servers use only this toggle. This does not repair damaged data or guarantee a complete load. Keep backups and disable any standalone bypass. Restart required.");
            ImGui::TextWrapped("Normal RuneSchema recipe unlocks may persist once their live RecipeData has a valid PersistenceID. Generated vendor recipes remain transient. Safe Clean removes orphaned RuneSchema progress after content registration.");
            ImGui::Checkbox("Save RuneSchema quest progress", &settings.persistence.quests);
            ImGui::TextWrapped("On by default. Off leaves quest definitions available to other loaders but blocks RuneSchema quest actions because native quest progress is save-backed.");
            ImGui::SeparatorText("World save cleanup");
                ImGui::TextWrapped("World cleanup runs independently of optional world backups. Enable world recovery in Helpy to archive the original payload in AppData before repair.");
            ImGui::SeparatorText("Default baseline recovery");
            ImGui::Checkbox("Enable baseline recovery (restart required)", &settings.defaultRecovery.enabled);
            ImGui::TextWrapped("Off by default. When enabled, RuneSchema fills only missing or invalid selected fields after live-registry orphan pruning. Healthy live values and later progress always win.");
            ImGui::BeginDisabled(!settings.defaultRecovery.enabled);
            ImGui::Checkbox("Use settings/defaults/default.json", &settings.defaultRecovery.useExternalDefault);
            ImGui::TextWrapped("Reads that exact file once; there is no defaults-folder scan. A missing or invalid file falls back only to the DLL's baked appearance safety profile.");
            ImGui::Checkbox("Recover appearance", &settings.defaultRecovery.appearance);
            ImGui::Checkbox("Merge missing baseline quests", &settings.defaultRecovery.quests);
            ImGui::Checkbox("Merge missing baseline items", &settings.defaultRecovery.items);
            ImGui::Checkbox("Merge missing baseline progress", &settings.defaultRecovery.progress);
            ImGui::EndDisabled();
            ImGui::TextWrapped("Corrupt-entry bypass is separate and never enabled by baseline recovery.");
            ImGui::SeparatorText("Server Helpy permissions");
            ImGui::TextWrapped("These permissions are disabled by default. Allowed client requests are executed and validated by server authority; clients can never export files or create permanent placements through this bridge.");
            ImGui::Checkbox("Allow client item grants", &settings.helpyAuthority.allowClientItemGrants);
            ImGui::Checkbox("Allow client self-teleport", &settings.helpyAuthority.allowClientTeleport);
            ImGui::Checkbox("Allow client temporary spawns", &settings.helpyAuthority.allowClientTemporarySpawns);
            ImGui::SetNextItemWidth(140.0f);
            ImGui::InputInt("Maximum items per request (0 = no limit)", &settings.helpyAuthority.maximumItemCount);
            ImGui::SetNextItemWidth(140.0f);
            ImGui::InputInt("Maximum actors per request", &settings.helpyAuthority.maximumSpawnCount);
            ImGui::SetNextItemWidth(140.0f);
            ImGui::InputInt("Maximum temporary NPC seconds", &settings.helpyAuthority.maximumNpcDurationSeconds);
            settings.helpyAuthority.maximumItemCount=std::max(settings.helpyAuthority.maximumItemCount,0);
            settings.helpyAuthority.maximumSpawnCount=std::clamp(settings.helpyAuthority.maximumSpawnCount,1,100);
            settings.helpyAuthority.maximumNpcDurationSeconds=std::clamp(settings.helpyAuthority.maximumNpcDurationSeconds,1,3600);
            ImGui::TextWrapped("Remote users need an allowlist entry or opted-in world PIN access. Configure the PIN in Helpy > Settings > Server access. PIN access covers only self-delivery and self-teleport; action limits and registry checks still apply. GUIDs are preferred for allowlists.");
            ImGui::TextWrapped("Plugin controls are owned by each plugin under dlls/plugins/<PluginId>/settings/ or Helpy/settings/. Helpy activation and its hotkey are managed by RuneSchema.Helpy.");
            ImGui::TextWrapped("Settings: settings/settings.ini (legacy settings.jsonc supported) | Live jobs: runtime/live/jobs | Live state: runtime/live/saved");
            ImGui::TextWrapped("Hotloading applies supported JSON changes while the game is running. Blueprint patches and ghost appearance changes still require a restart.");
            ImGui::SeparatorText("Load-order prefixes");
            ImGui::TextWrapped("AA_ loads first, then numeric prefixes such as 00_ and 01_ in ascending order, ordinary folders, and ZZ_ last. AA_ and ZZ_ folders are implied enabled and are omitted from generated runeschema.txt files unless you add an explicit override.");
        } else {
            ImGui::SeparatorText("About RuneSchema");
            ImGui::Text("RuneSchema %s", PS::BuildInfo::Version);
            ImGui::Text("Runtime: %s", PS::UE4SSCompatibility::DetectedBuild());
            ImGui::Text("Built against: %s", PS::BuildInfo::UE4SSTarget);
            ImGui::Text("Game target: %s", PS::BuildInfo::GameTarget);
            ImGui::TextWrapped("No UE4SS build-number ceiling. Runtime features use available capabilities; a future breaking native ABI change can still require a rebuilt RuneSchema.");
            ImGui::SeparatorText("Attribution");
            ImGui::TextWrapped("Based on the original RuneSchema 0.6.0 from Snorkles. This version is maintained by members of the RSDW Modding Community.");
            ImGui::TextWrapped("PalSchema foundation — Okaetsu");
            ImGui::TextWrapped("Corrupt-save bypass based on initial work by Abyss (RSDW Modding Community).");
            ImGui::TextDisabled("Release history and detailed credits are included in the documentation.");
        }
        ImGui::PopID(); ImGui::EndChild(); EndRuneSchemaTab(); }
        if (BeginRuneSchemaTab("Server & Loaders", TabRole::Settings)) {
            static int loadPage = 1;
            ImGui::BeginChild("LoadNavigation", ImVec2(125, 0), true);
            constexpr const char* loadLabels[]{"Installed Mods", "Loader Controls", "Load Order"};
            for (int i = 0; i < 3; ++i) {
                const bool active = loadPage == i;
                if (active) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                if (ImGui::Button(loadLabels[i], ImVec2(-1, 0))) loadPage = i;
                if (active) ImGui::PopStyleColor();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("LoadWorkspace", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
            if (loadPage == 0) {
                ImGui::SeparatorText("Installed mods");
                ImGui::TextWrapped("Server overview: each mod is annotated with the loader folders currently present beneath its mod directory. This page is read-only; use Load Order to control priority.");
                struct InstalledModSummary { std::string name; std::vector<size_t> loaders; };
                static std::vector<InstalledModSummary> cachedMods;
                static std::string cachedScanError;
                static std::filesystem::path cachedModsRoot;
                static std::chrono::steady_clock::time_point nextModsScan{};
                const auto modsRoot = RuneSchemaModsRoot();
                const auto now = std::chrono::steady_clock::now();
                const bool forceScan = ImGui::Button("Refresh installed mods");
                if (forceScan || modsRoot != cachedModsRoot || now >= nextModsScan) {
                    cachedModsRoot = modsRoot;
                    nextModsScan = now + std::chrono::seconds(2);
                    cachedMods.clear();
                    cachedScanError.clear();
                    try {
                        for (const auto& entry : std::filesystem::directory_iterator(modsRoot)) {
                            if (!entry.is_directory() || entry.path().filename() == "RuneSchema") continue;
                            InstalledModSummary mod{entry.path().filename().string(), {}};
                            for (size_t loaderIndex = 0; loaderIndex < std::size(KnownLoaders); ++loaderIndex) {
                                std::error_code lec;
                                if (std::filesystem::exists(entry.path() / KnownLoaders[loaderIndex], lec) && !lec)
                                    mod.loaders.push_back(loaderIndex);
                            }
                            cachedMods.push_back(std::move(mod));
                        }
                        std::sort(cachedMods.begin(), cachedMods.end(),
                            [](const auto& a, const auto& b) { return a.name < b.name; });
                    } catch (const std::exception& error) {
                        cachedScanError = error.what();
                    }
                }
                if (!cachedScanError.empty()) {
                    ImGui::TextWrapped("Could not scan the Mods folder: %s", cachedScanError.c_str());
                } else {
                    for (const auto& mod : cachedMods) {
                        ImGui::PushID(mod.name.c_str());
                        ImGui::SeparatorText(mod.name.c_str());
                        if (mod.loaders.empty()) {
                            ImGui::TextDisabled("No recognized loader folders");
                        } else {
                            for (const size_t loaderIndex : mod.loaders) {
                                ImGui::SameLine();
                                const auto color = settings.colorCodeLoaderAnnotations
                                    ? (loaderIndex < std::size(loaderColors) ? loaderColors[loaderIndex] : niagaraColor)
                                    : ImVec4(.75f, .75f, .75f, 1);
                                ImGui::TextColored(color, "/%s", KnownLoaders[loaderIndex]);
                            }
                        }
                        ImGui::PopID();
                    }
                }
            } else if (loadPage == 1) {
            ImGui::SeparatorText("Loader controls and authoring map");
            ImGui::TextWrapped("Choose a loader on the left. Enable/disable controls affect startup; authoring guidance explains ownership and points to Helpy > Authoring Tools. Restart remains the acceptance boundary for server changes unless the loader explicitly supports reload.");
            bool* enabled[]{
                &settings.loaders.abilities,
                &settings.loaders.ai,
                &settings.loaders.assets,
                &settings.loaders.blueprints,
                &settings.loaders.buildings,
                &settings.loaders.containers,
                &settings.loaders.courses,
                &settings.loaders.dialogue,
                &settings.loaders.difficulty,
                &settings.loaders.effects,
                &settings.loaders.emotes,
                &settings.loaders.enums,
                &settings.loaders.equipment,
                &settings.loaders.events,
                &settings.loaders.farming,
                &settings.loaders.followers,
                &settings.loaders.hooks,
                &settings.loaders.journal,
                &settings.loaders.loot,
                &settings.loaders.lore,
                &settings.loaders.mounts,
                &settings.loaders.nameplates,
                &settings.loaders.niagara,
                &settings.loaders.notifications,
                &settings.loaders.npc,
                &settings.loaders.perks,
                &settings.loaders.players,
                &settings.loaders.prayers,
                &settings.loaders.quests,
                &settings.loaders.raw,
                &settings.loaders.recipes,
                &settings.loaders.regions,
                &settings.loaders.registry,
                &settings.loaders.runecrafting,
                &settings.loaders.skills,
                &settings.loaders.spawns,
                &settings.loaders.spells,
                &settings.loaders.statuseffects,
                &settings.loaders.strings,
                &settings.loaders.trees,
                &settings.loaders.vendors,
                &settings.loaders.weaponeffects,
                &settings.loaders.weather};
            bool* detailed[]{
                &settings.loaderLogging.abilities,
                &settings.loaderLogging.ai,
                &settings.loaderLogging.assets,
                &settings.loaderLogging.blueprints,
                &settings.loaderLogging.buildings,
                &settings.loaderLogging.containers,
                &settings.loaderLogging.courses,
                &settings.loaderLogging.dialogue,
                &settings.loaderLogging.difficulty,
                &settings.loaderLogging.effects,
                &settings.loaderLogging.emotes,
                &settings.loaderLogging.enums,
                &settings.loaderLogging.equipment,
                &settings.loaderLogging.events,
                &settings.loaderLogging.farming,
                &settings.loaderLogging.followers,
                &settings.loaderLogging.hooks,
                &settings.loaderLogging.journal,
                &settings.loaderLogging.loot,
                &settings.loaderLogging.lore,
                &settings.loaderLogging.mounts,
                &settings.loaderLogging.nameplates,
                &settings.loaderLogging.niagara,
                &settings.loaderLogging.notifications,
                &settings.loaderLogging.npc,
                &settings.loaderLogging.perks,
                &settings.loaderLogging.players,
                &settings.loaderLogging.prayers,
                &settings.loaderLogging.quests,
                &settings.loaderLogging.raw,
                &settings.loaderLogging.recipes,
                &settings.loaderLogging.regions,
                &settings.loaderLogging.registry,
                &settings.loaderLogging.runecrafting,
                &settings.loaderLogging.skills,
                &settings.loaderLogging.spawns,
                &settings.loaderLogging.spells,
                &settings.loaderLogging.statuseffects,
                &settings.loaderLogging.strings,
                &settings.loaderLogging.trees,
                &settings.loaderLogging.vendors,
                &settings.loaderLogging.weaponeffects,
                &settings.loaderLogging.weather};
            static_assert(std::size(enabled)==PS::LoaderCapabilities.size());
            static_assert(std::size(detailed)==PS::LoaderCapabilities.size());
            static_assert(std::size(loaderColors)==PS::LoaderCapabilities.size());
            static size_t selectedLoader{};
            ImGui::BeginChild("LoaderRail",ImVec2(150,0),true);
            for(size_t i=0;i<PS::LoaderCapabilities.size();++i) {
                const auto& color=i<PS::LoaderCapabilities.size()?loaderColors[i]
                    :niagaraColor;
                ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(color.x*.72f,color.y*.72f,color.z*.72f,1));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,color);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(color.x*.55f,color.y*.55f,color.z*.55f,1));
                const bool active=selectedLoader==i;
                if(active)ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,1,1,1));
                if(ImGui::Button(PS::LoaderCapabilities[i].DisplayName,ImVec2(-1,0)))selectedLoader=i;
                if(active)ImGui::PopStyleColor();
                ImGui::PopStyleColor(3);
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("LoaderPage",ImVec2(0,0),false);
            if(selectedLoader<PS::LoaderCapabilities.size()) {
                for(size_t i=0;i<PS::LoaderCapabilities.size();++i) {
                    if(i!=selectedLoader)continue;
                    const auto& capability=PS::LoaderCapabilities[i];
                    {
                        const auto loaderColor=loaderColors[i];
                        const auto shadeLoader=[&](float scale) {
                            return ImVec4(loaderColor.x*scale,loaderColor.y*scale,loaderColor.z*scale,loaderColor.w);
                        };
                        ImGui::PushStyleColor(ImGuiCol_Header,shadeLoader(.72f));
                        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,loaderColor);
                        ImGui::PushStyleColor(ImGuiCol_HeaderActive,shadeLoader(.58f));
                        ImGui::PushStyleColor(ImGuiCol_Button,shadeLoader(.72f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,loaderColor);
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive,shadeLoader(.58f));
                        ImGui::PushStyleColor(ImGuiCol_FrameBg,shadeLoader(.50f));
                        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,shadeLoader(.72f));
                        ImGui::PushID(capability.Name);
                        ImGui::BeginChild("LoaderContent",ImVec2(0,0),false,ImGuiWindowFlags_AlwaysVerticalScrollbar);
                        ImGui::TextColored(loaderColor, "/%s", capability.Name);
                        ImGui::SameLine();
                        ImGui::Text("loader");
                         ImGui::SeparatorText("Basic options");
                        ImGui::Checkbox("Enable loader (restart required)",enabled[i]);
                        ImGui::Checkbox("Detailed logging (restart required)",detailed[i]);
                        if(ImGui::IsItemHovered())ImGui::SetTooltip("Logs this loader's routine per-file, per-entry and per-hook lines. Off keeps only summaries, warnings and errors.");
                        const std::string_view loaderName=capability.Name;
                        if(ImGui::CollapsingHeader("Runtime options and capabilities",ImGuiTreeNodeFlags_DefaultOpen)) {
                            ImGui::TextWrapped("%s",capability.Purpose);
                            if(loaderName=="spawns") {
                                ImGui::Checkbox("Experimental spawn drop scaling", &settings.enableExperimentalDropScaling);
                                ImGui::Checkbox("Allow native roaming", &settings.spawnBehavior.enableNativeRoaming);
                                ImGui::InputDouble("Default roam radius", &settings.spawnBehavior.defaultRoamRadius, 50.0, 250.0, "%.0f");
                                ImGui::InputDouble("Default vertical tolerance", &settings.spawnBehavior.defaultRoamMaxZTolerance, 25.0, 100.0, "%.0f");
                                ImGui::TextWrapped("Roaming defaults apply when omitted from a spawn definition. Live spawn changes are rejected once that mod has a live spawn; restart to apply them. No temporary summon/unload tool is available.");
                            }
                            if(loaderName=="recipes" || loaderName=="journal" || loaderName=="lore")ImGui::TextWrapped("Automatic reload can apply definitions and unlocks. This is not a temporary preview; saved progression may remain after removing a file.");
                            if(loaderName=="raw")ImGui::TextWrapped("Automatic reload edits shared DataTables. Removing a test file does not provide a transactional rollback.");
                            if(loaderName=="assets")ImGui::TextWrapped("Cloned items may be referenced by inventory or saves. No temporary item unload is available.");
                            if(loaderName=="players")ImGui::TextWrapped("Player runtime also requires the spawns loader. No general temporary player-rule rollback is available.");
                            if(loaderName=="npc")ImGui::TextWrapped("AI visuals and human previews share persistent identity. VendorID opens a store; DialogueID starts Talk. Human Pose presets support held poses, looping idles and one-shot emotes. Full-body idles do not preserve every weapon grip.");
                            if(loaderName=="dialogue")ImGui::TextWrapped("Experimental native dialogue for the local authoritative player. Next/End choices, one-time Completion rewards, and per-character store gates. Interrupted grants remain pending to prevent duplicates. Generic take-item actions are not enabled. Requires NPCs; restart after changes.");
                            if(loaderName=="vendors")ImGui::TextWrapped("Requires NPCs and Recipes. Bind stores through NPC VendorID; recipe VendorID adds offers. Banner override is optional; the Death banner is the default.");
                            if(loaderName=="vendors")ImGui::TextDisabled("Optional vendor reports: NPCs > Advanced diagnostics.");
                            ImGui::TextWrapped("%s",PS::LoaderTemplate::Help(capability.Name).c_str());
                             ImGui::Text("Starter formats:");
                             ImGui::SameLine();
                             ImGui::TextColored(loaderColor, "Basic");
                             ImGui::SameLine();
                             ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.20f, 1.0f), "Fields reference");
                             if (capability.StarterPatch) {
                                 ImGui::SameLine();
                                 ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "$Patch");
                             }
                             if (capability.Clone) {
                                 ImGui::SameLine();
                                 ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "$Clone");
                             }
                            ImGui::TextWrapped("Array append: %s.", capability.Append ? "supported" : "not supported");
                            ImGui::TextWrapped("Starter formats are not the full runtime contract. Buildings and players can patch authored definitions even without live-record patch starters.");
                        }
                        if(ImGui::CollapsingHeader("Authoring flow",ImGuiTreeNodeFlags_DefaultOpen)) {
                            ImGui::TextWrapped("Open Helpy > Authoring Tools > Content & schemas to search this loader, inspect its schema, choose a supported starter format, and export editable JSONC. Export does not install or activate a mod.");
                            ImGui::Text("Patch vanilla: %s",capability.StarterPatch?"starter available":"loader-specific or unavailable");
                            ImGui::Text("Clone: %s",capability.Clone?"supported":"not supported");
                            ImGui::Text("Create authored definition: supported where this loader owns a stable identity");
                            if(loaderName=="players") {
                                ImGui::SeparatorText("Player authoring coverage");
                                ImGui::TextWrapped("Direct page: Helpy > Authoring Tools > Content & schemas > players. Implemented fields include name/GUID/all-player/load-slot targeting; scale; health and stamina; movement and carry weight; attack, defense and named attributes; appearance rows with fallbacks; visual effects; archetype; and inline or reusable nameplates.");
                                ImGui::TextWrapped("Use a stable Id for later $Patch operations. Inventory and quest/journal progress remain with their owning loaders.");
                            }
                            if(loaderName=="nameplates") {
                                ImGui::SeparatorText("Nameplate relationships");
                                ImGui::TextWrapped("Direct page: Helpy > Authoring Tools > Content & schemas > nameplates. /players selects a reusable definition with Nameplate.Definition and may override Mode, Icon, Scale, Distance, audience, states, events, SkillXP and timeout.");
                                ImGui::TextWrapped("Each current activity state owns a cooked icon. Event rules Pulse, Activate or Deactivate that state. Displayed counters require the next runtime phase and are not serialized by this checkpoint.");
                            }
                        }
                        if(loaderName=="npc" && ImGui::CollapsingHeader("Advanced diagnostics")) {
                            ImGui::Checkbox("Export NPC/vendor status", &settings.npcDiagnostics.statusExport);
                            ImGui::Checkbox("Export vendor interaction trace", &settings.npcDiagnostics.interactionTraceExport);
                            ImGui::TextWrapped("Off by default. These reports are not required for NPCs or shops. Status writes on setup/interaction events; the trace records at most 64 unique event keys per world. Changes apply to subsequent events; save settings to retain them.");
                            ImGui::TextDisabled("Output: runtime/live/jobs/exports/VendorStatus.json and VendorInteractionTrace.json.");
                            ImGui::TextWrapped("Turning a diagnostic off stops future writes; existing files are not automatically deleted. Manual preset and trace exports remain separate.");
                        }
                        ImGui::EndChild();ImGui::PopID();ImGui::PopStyleColor(8);
                    }
                }
            }
            ImGui::EndChild(); // LoaderPage
            }
        if (loadPage == 2) {
        ImGui::BeginChild("Load orderContent", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        ImGui::PushID("Load order");
        static LoadOrderEditorState editor;
        const auto modsRoot = RuneSchemaModsRoot();
        ImGui::SeparatorText("runeschema.txt load order");
        ImGui::Checkbox("Use runeschema.txt", &settings.loadOrder.enabled);
        ImGui::Checkbox("Create the file automatically", &settings.loadOrder.autoCreate);
        if(ImGui::CollapsingHeader("Advanced file handling")) {
        ImGui::Checkbox("Add new folders (retain saved choices for missing folders)", &settings.loadOrder.reconcileFolders);
        ImGui::Checkbox("Preserve comments when reconciling", &settings.loadOrder.preserveComments);
        ImGui::TextDisabled("Only 1 enables a mod; 0 and invalid values disable it.");
        ImGui::Checkbox("Sort folders when no order file is used", &settings.loadOrder.deterministicFallback);
        }
         ImGui::TextWrapped("Folder order is top-to-bottom. Set a mod to 0 to disable it. Directive documents are queued and applied after ordinary definitions.");
         ImGui::Text("Directive syntax:");
         ImGui::SameLine(); ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "$Patch");
         ImGui::SameLine(); ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "$Target");
        ImGui::TextWrapped("Explicit runeschema.txt rows load top-to-bottom exactly as written. Prefix tiers are used only for unlisted/default discovery. Omitted AA_ folders remain implicit-first and omitted ZZ_ folders implicit-last; explicitly listing either makes its row authoritative. Changes take effect on the next game load.");
        if (ImGui::Button("Reload from disk") || !editor.loaded)
            RefreshLoadOrderEditor(editor, modsRoot, settings.loadOrder.strictValues);
        ImGui::SameLine();
        ImGui::BeginDisabled(!editor.loaded);
        if (ImGui::Button("Save load order")) {
            std::vector<DragonWilds::ModOrderEntry> entries;
            entries.reserve(editor.rows.size());
            for (const auto& row : editor.rows)
                entries.push_back({PS::ToWideSafe(row.name.c_str()), row.enabled});
            const auto path = DragonWilds::ModLoadOrder::GetOrderPath(modsRoot);
            const bool saved = settings.loadOrder.preserveComments && editor.snapshot.Exists
                ? DragonWilds::ModLoadOrder::SavePreservingComments(path, entries, &editor.snapshot)
                : DragonWilds::ModLoadOrder::Save(path, entries, &editor.snapshot);
            editor.status = saved ? "Saved runeschema.txt. The new order takes effect on the next game load."
                                  : "Save not applied: the file changed or could not be written. Reload from disk before retrying.";
            editor.dirty = !saved;
            // Our baseline must be the bytes we saved, not a potentially newer
            // file read after another writer has changed a setting.
            if(saved) {
                std::vector<DragonWilds::ModOrderState::Entry> serialized;
                for(const auto& row:editor.rows)serialized.push_back({row.name,row.enabled});
                editor.snapshot={true,DragonWilds::ModOrderState::Serialize(serialized,editor.snapshot,settings.loadOrder.preserveComments)};
            }
        }
        ImGui::EndDisabled();
        if (!editor.status.empty()) ImGui::TextWrapped("%s", editor.status.c_str());
        ImGui::SeparatorText("Mods");
        for (size_t index = 0; index < editor.rows.size(); ++index) {
            auto& row = editor.rows[index];
            ImGui::PushID(static_cast<int>(index));
            if (ImGui::Checkbox("##enabled", &row.enabled)) editor.dirty = true;
            ImGui::SameLine();
            ImGui::TextUnformatted(row.name.c_str());
            if (!row.installed) { ImGui::SameLine(); ImGui::TextDisabled("(not installed; choice retained)"); }
            for (const auto loader : row.loaders) {
                ImGui::SameLine();
                const auto color = settings.colorCodeLoaderAnnotations
                    ? loaderColors[loader] : ImVec4(.75f, .75f, .75f, 1);
                ImGui::TextColored(color, "/%s", KnownLoaders[loader]);
            }
            ImGui::SameLine();
            const auto priority = DragonWilds::ModOrderPolicy::Priority(row.name);
            const bool canUp = index > 0
                && DragonWilds::ModOrderPolicy::Priority(editor.rows[index - 1].name) == priority;
            ImGui::BeginDisabled(!canUp);
            if (ImGui::SmallButton("Up")) { std::swap(editor.rows[index], editor.rows[index - 1]); editor.dirty = true; }
            ImGui::EndDisabled(); ImGui::SameLine();
            const bool canDown = index + 1 < editor.rows.size()
                && DragonWilds::ModOrderPolicy::Priority(editor.rows[index + 1].name) == priority;
            ImGui::BeginDisabled(!canDown);
            if (ImGui::SmallButton("Down")) { std::swap(editor.rows[index], editor.rows[index + 1]); editor.dirty = true; }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        if (editor.dirty) ImGui::TextColored(ImVec4(1.0f,.72f,.20f,1.0f), "Unsaved load-order changes");
        ImGui::SeparatorText("Patch documents (always applied last)");
        bool anyPatches = false;
        for (const auto& row : editor.rows) for (const auto& patch : row.patches) {
            anyPatches = true;
            ImGui::TextColored(ImVec4(.95f,.24f,.24f,1.0f), "%s", patch.c_str());
        }
        if (!anyPatches) ImGui::TextDisabled("No top-level $Patch documents found in recognized loader folders.");

        ImGui::PopID(); ImGui::EndChild(); }
        ImGui::EndChild();
        EndRuneSchemaTab(); }
        ImGui::EndTabBar();
        }
        ImGui::EndChild(); // SettingsViewport
    }

    void InstallPackageDiscovery(RC::StringViewType modName,RC::LuaMadeSimple::Lua& lua) {
        if (m_startupFailed.load(std::memory_order_acquire)) return;
        if (PS::ModFolderLayout::EqualsInsensitive(RC::to_string(modName), "RuneSchema"))
            PS::AutoMapping::InstallLua(lua);
        // Every Lua mod gets RuneSchemaMap.* for registering map areas and markers under its own name.
        try{PS::MapRegistryLua::Install(RC::to_string(modName),lua);}catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[MAP][LUA] {}: {}\n"),modName,PS::ToWideSafe(error.what()));}
        // ... and RuneSchemaFarm.* for reading and working real farm plots on the host.
        try{PS::FarmLua::Install(lua);}catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[FARM][LUA] {}: {}\n"),modName,PS::ToWideSafe(error.what()));}
        if (m_packageDiscoveryBootstrap.empty()) return;
        if(PS::ModFolderLayout::EqualsInsensitive(RC::to_string(modName),"RuneSchema"))try{PS::HelpyHudInterfaces::Install(PS::HostServices::ModDirectory(),lua);}catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RuneSchema][HUD][INACTIVE] {}\n"),PS::ToWideSafe(error.what()));}
        if(PS::ModFolderLayout::EqualsInsensitive(RC::to_string(modName),"RuneSchema"))try{PS::HelpyModMenu::Install(PS::HostServices::ModDirectory(),lua);}catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RuneSchema][MOD-MENU][INACTIVE] {}\n"),PS::ToWideSafe(error.what()));}
        try {lua.execute_string(m_packageDiscoveryBootstrap);}
        catch(const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[UE4SS-PACKAGES][DISCOVERY][DEFERRED] {}: {}. Native discovery retained.\n"),
                modName,PS::ToWideSafe(error.what()));
        }
    }
    // Plugins see each Lua start once: UE4SS v4 also calls the deprecated overload below, which does
    // not forward.
    void on_lua_start(RC::StringViewType name,RC::LuaMadeSimple::Lua& lua,RC::LuaMadeSimple::Lua& main,
            RC::LuaMadeSimple::Lua&,RC::LuaMadeSimple::Lua*) override {
        InstallPackageDiscovery(name,main);
        if(m_startupFailed.load(std::memory_order_acquire))return;
        const std::wstring modName(name.begin(),name.end());
        m_pluginHost.OnLuaStart(modName.c_str(),&lua,&main);
    }
    // Older stock hosts call the vector overload; installation is idempotent on hosts calling both.
    void on_lua_start(RC::StringViewType name,RC::LuaMadeSimple::Lua&,RC::LuaMadeSimple::Lua& main,
            RC::LuaMadeSimple::Lua&,std::vector<RC::LuaMadeSimple::Lua*>&) override {InstallPackageDiscovery(name,main);}

    auto on_unreal_init() -> void override
    {
        if (m_startupFailed.load(std::memory_order_acquire)) return;
        try {
            PS::StartupTrace::Mark("UE4SS on_unreal_init begin");
            PS::UE4SSCompatibility::PrepareLuaPropertySizes();
            MainLoader.SetFatalStartupHandler([this](std::string) {
                // AbortStartup has already stopped MainLoader's hooks and callbacks.
                m_startupFailed.store(true,std::memory_order_release);
                StopRuntimeServices();
                m_pluginHost.Shutdown();
            });
            MainLoader.SetModsReadyHandler([this]{
                const auto enabledRoots = MainLoader.EnabledModRoots();
                PS::MovieSubloader::IndexModRoots(enabledRoots);
                m_pluginHost.LoadOwned(PS::HostServices::ModDirectory(), enabledRoots);
            });
            MainLoader.Initialize();
            PS::PlayerStateRetry::OnUnrealInit();
            m_buildingPolicy.Start();
            PS::ModHealthService::Initialize();
            PS::QuickLoad::Initialize();
            PS::GamePassDirectConnect::Initialize();
            PS::AdditionalLogging::Initialize();
            PrepareAuthoringBridge();
            m_pluginHost.OnUnrealInit();
            MainLoader.EnsureNativeLoadHooksAfterPlugins();
            PS::AutoMapping::Start();
            m_consoleCommands.Start(m_pluginHost);
            if (!PS::Storefront::IsDedicatedServer()) {
                m_networkRoleMonitor.Start();
                PS::RuntimeJobs::Initialize();
            }
            PS::StartupTrace::Mark("UE4SS on_unreal_init complete");
        } catch (const std::exception& error) {
            m_startupFailed.store(true,std::memory_order_release);
            // AbortStartup runs the fatal handler; StopRuntimeServices is then a no-op.
            MainLoader.AbortStartup("unreal-init",error.what());
            StopRuntimeServices();
        } catch (...) {
            m_startupFailed.store(true,std::memory_order_release);
            MainLoader.AbortStartup("unreal-init","unknown exception");
            StopRuntimeServices();
        }
    }

    void PrepareAuthoringBridge()
    {
        const auto& settings=PS::PSConfig::Get()->GetSettings();
        PS::HelpyAuthoring::Bridge.Configure(settings.authoringTools,false);
        if (!settings.authoringTools || m_apiExportCallbackId != Hook::ERROR_ID) return;
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("AuthoringToolsWorldTeardown");
        m_toolsWorldCallbackId = Hook::RegisterInitGameStatePreCallback(
            [](Hook::TCallbackIterationData<void>&, AGameModeBase*) {
                PS::InspectionTools::Reset();
                PS::HelpyAuthoring::Bridge.WorldChanged();
            }, options);
        if (m_toolsWorldCallbackId == Hook::ERROR_ID) return;
        options.HookName = TEXT("ManualAuthoringTools");
        m_apiExportCallbackId = Hook::RegisterEngineTickPostCallback(
            [](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
                if(!PS::HelpyAuthoring::Bridge.TickActivation())return;
                PS::InspectionTools::Tick();
            }, options);
        if (m_apiExportCallbackId == Hook::ERROR_ID) {
            Hook::UnregisterCallback(m_toolsWorldCallbackId);
            m_toolsWorldCallbackId=Hook::ERROR_ID;
        }
        PS::HelpyAuthoring::Bridge.Configure(settings.authoringTools,m_apiExportCallbackId!=Hook::ERROR_ID);
    }

private:
    PS::Network::RoleMonitor m_networkRoleMonitor;
    DragonWilds::DragonWildsMainLoader MainLoader;
    PS::Buildings::Bridge m_buildingPolicy;
    PS::PluginHost m_pluginHost;
    PS::Console::Commands m_consoleCommands;
    std::atomic<bool> m_startupFailed = false;
    std::atomic<bool> m_runtimeServicesStopped = false;
    std::string m_packageDiscoveryBootstrap;
    Hook::GlobalCallbackId m_apiExportCallbackId = Hook::ERROR_ID;
        Hook::GlobalCallbackId m_toolsWorldCallbackId = Hook::ERROR_ID;
};

#include "Core/GameplayEventFeed.h"
#include "Runtime/ProcessEventDispatch.h"
#define RuneSchema_API __declspec(dllexport)
BOOL APIENTRY DllMain(HMODULE,DWORD reason,LPVOID reserved) {
    if(reason==DLL_PROCESS_DETACH&&reserved)PS::ProcessExitInProgress.store(true,std::memory_order_relaxed);
    return TRUE;
}
extern "C"
{
    // Trusted server-side Settings Menu calls this only after its signed PIN check succeeds.
    RuneSchema_API int32_t RuneSchema_AuthorizeSettingsMenuPlayerV1(void* playerController) noexcept
    {
        try {
            if(!RC::Unreal::IsInGameThreadRaw())return -1;
            auto* config=PS::PSConfig::Get();config->RefreshHelpyAuthority();
            if(!config->LiveHelpyAuthority().linkSettingsMenuPin)return 0;
            PS::HelpyPlayerAccess::Authorize(static_cast<RC::Unreal::UObject*>(playerController));
            return 1;
        }catch(...){return -1;}
    }
    RuneSchema_API bool RuneSchema_RegisterPakLoaderRootV1(const wchar_t* path) noexcept
    {
        return PS::PakLoader::Register(path);
    }

    // Append-only, found with GetProcAddress (shared/RuneSchemaModApi.h: RuneSchemaReportModEventV1Fn).
    // Pushes one local-player "report" event for Helpy mod achievements. Any thread; never throws.
    RuneSchema_API int32_t RuneSchema_ReportModEventV1(const char* owner, const char* name, double amount, double value,
                                                       const char* parametersJson) noexcept
    {
        return PS::GameplayEventFeed::ReportV1(PS::GameplayEventFeed::Current, owner, name, amount, value, parametersJson);
    }

    RuneSchema_API RC::CppUserModBase* start_mod()
    {
        try {
            return new RuneSchema();
        } catch (const std::exception& error) {
            PS::StartupTrace::Fatal("construction",error.what());
            try { PS::Log<LogLevel::Error>(STR("[RuneSchema][DID-NOT-START][CONSTRUCTION] {}.\n"),PS::ToWideSafe(error.what())); } catch (...) {}
            return nullptr;
        } catch (...) {
            PS::StartupTrace::Fatal("construction","unknown exception");
            try { PS::Log<LogLevel::Error>(STR("[RuneSchema][DID-NOT-START][CONSTRUCTION] Unknown exception.\n")); } catch (...) {}
            return nullptr;
        }
    }

    RuneSchema_API void uninstall_mod(RC::CppUserModBase* mod)
    {
        delete mod;
    }
}
