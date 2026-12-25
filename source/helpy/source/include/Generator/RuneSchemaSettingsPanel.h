#include "Generator/ControllerSettingsPanel.h"
#include "RuntimePaths.h"
#include "Generator/HelpyBindingActions.h"
#pragma once
#include <format>
#include "Generator/HelpySupportPage.h"
#include "Generator/HelpyTextInput.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/HelpyMenu.h"
#include "Generator/HelpyHudPanel.h"
#include "Core/HelpyControllerDevice.h"
#include "Runtime/HelpySettings.h"
#include "Runtime/HelpyPaths.h"
#include "Runtime/PluginRuntimeServices.h"
#include <shellapi.h>
#include "Generator/LazyCatalog.h"
#include "Core/HelpyEnvironment.h"
#include "Core/HelpyPreviewHooks.h"
#include "Core/HelpyVulkanSetup.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Core/SettingsFieldState.h"
#include "SaveBackupStore.h"
#include <nlohmann/json.hpp>
#include <functional>
#include <map>
#include <vector>
#include <array>
#include <cctype>
#include <algorithm>

namespace PS::RuneSchemaSettingsPanel {
using json=nlohmann::json;
inline std::function<bool(const json&,json&)> Remote;
inline json Snapshot=json::object(),Draft=json::object();
inline bool Loaded=false,Dirty=false;
inline bool QuickToggleError=false;
inline std::string Status;
inline char Filter[128]{};
inline bool ModifiedOnly=false; // Show only fields that differ from the shipped defaults or have unsaved edits.
inline std::map<std::string,std::string> ArrayText;
inline std::map<std::string,bool> ArrayErrors;
// The bundled RSSaves plugin's [rssaves] options, with J4SSaves' menu wording.
struct NamedSetting { const char* Path; const char* Label; const char* Help; };
inline constexpr std::array RSSavesSettings{
    NamedSetting{"/rssaves/portableJson","Keep a shareable character JSON",
        "Export character JSON to %LOCALAPPDATA%\\RSDragonwilds\\RuneSchema\\RSSaves\\saves. Game Pass updates the copy after a successful load. Applies on the next character load or save."},
    NamedSetting{"/rssaves/followSaveFolderLink","Allow a linked saves folder",
        "Use a folder junction to store exports on another drive. Used only with a shareable character JSON."},
    NamedSetting{"/rssaves/companionSections","Keep mod data in a companion save",
        "Keep data written through the RSSaves API in a local companion save. Native inventory and progress stay in the character slot."},
    NamedSetting{"/rssaves/skipNewCharacterIntro","Skip the opening cinematic on new characters",
        "New characters go straight into the world. Existing characters are unaffected, and nothing is written to the save."}};
inline const NamedSetting* Named(const std::string& path){
    for(const auto& setting:RSSavesSettings)if(path==setting.Path)return &setting;
    return nullptr;
}
inline std::string Label(std::string value){
    if(value=="rssaves")return "RSSaves character saves";
    std::string result;for(size_t i=0;i<value.size();++i){const auto c=static_cast<unsigned char>(value[i]);
        if(i&&std::isupper(c)&&!std::isupper(static_cast<unsigned char>(value[i-1])))result+=' ';
        result+=i?static_cast<char>(std::tolower(c)):static_cast<char>(std::toupper(c));}return result;
}
inline std::string Lower(std::string value){for(auto& c:value)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;}
inline void Accept(const json& result){
    Snapshot=result;Draft=result.at("Document");Loaded=true;Dirty=false;ArrayText.clear();ArrayErrors.clear();
    HelpySettings::ApplyHotkey(Draft.value("helpyHotkey",std::string("F2")));
    HelpyEnvironment::ApplyHudVersion(Draft);
}
inline void Load(){
    json result;if(!Remote||!Remote({{"Action","SettingsRead"}},result)){Status="RuneSchema settings service is unavailable. Update the matching core and RSMK together.";return;}
    if(!result.value("Ok",false)){Status=result.value("Status",std::string("Could not read settings.ini."));return;}
    Accept(result);Status="Helpy shortcuts and server access settings apply live. Cleanup follows its activation choice. Startup settings require a restart.";
}
inline json Patch(){json result=json::object();if(!Loaded)return result;
    for(const auto& [path,type]:Snapshot.at("Editable").items()){
        const auto pointer=json::json_pointer(path);if(Draft.at(pointer)!=Snapshot.at("Document").at(pointer))result[path]=Draft.at(pointer);
    }return result;
}
inline void Save(){
    const auto patch=Patch();if(patch.empty())return;
    json result;if(!Remote||!Remote({{"Action","SettingsSave"},{"ExpectedContents",Snapshot.at("ExpectedContents")},{"Patch",patch}},result)){
        Status="Save was not confirmed. Reload settings from disk before retrying.";return;}
    if(!result.value("Ok",false)){Status=result.value("Status",std::string("Settings were not saved."));return;}
    Accept(result);Status=result.value("Status",std::string("Saved. Restart Dragonwilds to apply."))+" The Helpy shortcut is active now.";
}
inline void SaveQuick(const std::string& path,const json& value){
    QuickToggleError=true;
    if(!Loaded||!Patch().empty()){Status="Finish or discard the Settings draft before using quick toggles.";return;}
    json result;if(!Remote||!Remote({{"Action","SettingsSave"},{"ExpectedContents",Snapshot.at("ExpectedContents")},{"Patch",{{path,value}}}},result)){
        Status="Save was not confirmed; reload settings before retrying.";return;}
    if(!result.value("Ok",false)){Status=result.value("Status",std::string("Setting was not saved."));return;}
    Accept(result);QuickToggleError=false;Status=path=="/helpyHotkey"?"Saved. "+HelpySettings::HotkeyHint()+"; active now.":
        (path=="/persistence/blanketCleanup"||path=="/persistence/cleanupOnWorldEntry")?result.value("Status",std::string("Saved. Cleanup follows its activation choice.")):"Saved for the next game launch. The running session has not changed.";
}
inline void QuickToggle(const char* label,const char* path,bool risky=false){
    const auto pointer=json::json_pointer(path);if(!Snapshot.at("Editable").contains(path)||!Snapshot.at("Document").contains(pointer))return;
    ImGui::PushID(path);bool value=Snapshot.at("Document").at(pointer).get<bool>();const bool dirty=!Patch().empty();ImGui::BeginDisabled(dirty);
    if(HelpyImGuiTheme::Toggle(label,&value)){if(risky&&value)ImGui::OpenPopup("Confirm save bypass");else SaveQuick(path,value);}ImGui::EndDisabled();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AuthoringButtons[label]=HelpyPreviewHooks::LastRect();
#endif
    if(HelpyImGuiTheme::BeginCenteredModal("Confirm save bypass",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+HelpyImGuiTheme::Current.X(390));
        ImGui::TextWrapped("Use Save Bypass by default next launch, rather than failure-only fallback? Back up your character and disable any standalone bypass. This does not repair the save; later saves may persist incomplete progress.");ImGui::PopTextWrapPos();
        if(HelpyImGuiTheme::SoftButton("Save for next launch")){SaveQuick(path,true);ImGui::CloseCurrentPopup();}ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
    }ImGui::PopID();
}
inline std::function<void()> PurgeStaleCacheAction, PurgeIconCacheAction, PurgeAllCacheAction;
inline std::function<bool()> CacheMaintenanceBusy;
inline std::function<std::string()> CacheMaintenanceStatus;
inline void CachePreferences(){
    using namespace HelpyRuntimePreferences;
    ImGui::SeparatorText("Content & cache");
    int order=CacheFirst.load()?0:1;
    bool changed=ImGui::RadioButton("Cache first (recommended)",&order,0);
    changed|=ImGui::RadioButton("Game first, cache fallback",&order,1);
    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Cache first opens saved/imported item references immediately. Game first discovers loaded game items in bounded slices, using saved references when a live page is unavailable. Neither mode loads every PAK asset or bypasses gameplay validation.");
    bool passive=PassiveRefresh.load();changed|=HelpyImGuiTheme::Toggle("Passive content updates",&passive);
    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Allow bounded background item-catalogue discovery after content changes. Turn off to update through searches and explicit refresh instead. Source verification and live action checks remain active; this does not disable every map or icon update.");
    bool autoPurge=AutoPurgeStaleCache.load();changed|=HelpyImGuiTheme::Toggle("Automatically purge stale cache items on mod updates",&autoPurge);
    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("When installed mods change or remove items in a PAK update, Helpy automatically prunes outdated cached item entries and unreferenced bundle files.");
    if(changed){CacheFirst=order==0;PassiveRefresh=passive;AutoPurgeStaleCache=autoPurge;HelpyImGuiTheme::SaveCurrent();auto& list=LazyCatalog::For(0);list.Cache.clear();if(list.Started)LazyCatalog::Retry(0);}
    if(HelpyImGuiTheme::Status.starts_with("[RS-CFG-003]"))ImGui::TextWrapped("%s",HelpyImGuiTheme::Status.c_str());

    ImGui::Spacing();
    ImGui::SeparatorText("Purge cache");
    ImGui::TextWrapped("Remove outdated mod items or reset all cached items, icons, content libraries, and bundles for this runtime. Your saves, Vault, and settings are never touched.");
    const bool busy=CacheMaintenanceBusy&&CacheMaintenanceBusy();
    ImGui::BeginDisabled(busy);
    if(HelpyImGuiTheme::SoftButton("Purge stale items")&&PurgeStaleCacheAction)PurgeStaleCacheAction();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))HelpyImGuiTheme::Tooltip("Prunes stale bundle entries, deleted/renamed mod items, orphaned pixel files, and old cache-builder staging folders while keeping valid cached data.");
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Clean icon cache")&&PurgeIconCacheAction)PurgeIconCacheAction();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))HelpyImGuiTheme::Tooltip("Clears cached thumbnail images on disk. Visible icons re-cache automatically.");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button,HelpyImGuiTheme::Current.error);
    if(HelpyImGuiTheme::SoftButton("Purge entire cache..."))ImGui::OpenPopup("Confirm purge entire cache");
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if(HelpyImGuiTheme::BeginCenteredModal("Confirm purge entire cache",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+HelpyImGuiTheme::Current.X(420));
        ImGui::TextWrapped("Delete all Helpy item catalogues, mod content libraries, content bundles, source snapshots, and cached icons for this runtime?");
        ImGui::Spacing();
        ImGui::TextDisabled("Your character saves, worlds, Vault, and preferences stay intact. Helpy will re-download or rebuild cached items on demand.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button,HelpyImGuiTheme::Current.error);
        if(HelpyImGuiTheme::SoftButton("Purge entire cache")){if(PurgeAllCacheAction)PurgeAllCacheAction();ImGui::CloseCurrentPopup();}
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if(CacheMaintenanceStatus){
        const auto status=CacheMaintenanceStatus();
        if(!status.empty())ImGui::TextWrapped("%s",status.c_str());
    }
}
inline int QuickSection=-1;
inline std::function<void()> ModMenuSettings,TopicSettings,BrowserSettings,OpenDiagnosticsPerformance;
inline void QuickSettings(){
    HelpyFeatureSettings::Load();constexpr std::array allLabels{"Actions","Display","Startup","Cache","Performance","Saves","HUD","Controllers","Topics","Help","Mod Menu 2"};
    const auto labels=std::span(allLabels).first(HelpyFeatureSettings::Key&&ModMenuSettings?11:10);
    int selected=QuickSection+1;HelpyMenu::Tabs("helpy-settings",labels,selected);QuickSection=selected-1;
    const bool body=HelpyMenu::BeginBody("Quick settings body",QuickSection);
    if(body){
    if(QuickSection==5)HelpyHudPanel::Render();
    if(QuickSection==6)ControllerSettingsPanel::Render([]{QuickSection=1;});
    if(QuickSection==7&&TopicSettings)TopicSettings();
    if(QuickSection==8)HelpySupportPage::Render();
    if(QuickSection==9&&ModMenuSettings)ModMenuSettings();
    const auto hint=[](const std::string& text){if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)){
        PS::HelpyImGuiTheme::Tooltip("%s",text.c_str());}};
    if((QuickSection==-1||QuickSection==1||QuickSection==3||QuickSection==4)&&!Loaded&&Status.empty())Load();
    if(QuickSection==-1){
        ImGui::TextWrapped("Common switches are below. Every quick setting remains available in the tabs above.");
        ImGui::SeparatorText("Save recovery");
        ImGui::TextWrapped("Failed character loads retry automatically when RSSaves can prepare a retry. Normal and Quick Launch also allow protected fallback after rejection.");
        if(Loaded)QuickToggle("Save Bypass by default","/persistence/allowCorruptCharacterEntry",true);
        hint("Stronger than failure-only fallback: request bypass by default next launch. This does not repair malformed saves; keep a character backup. Automatic retry is already built in.");
        ImGui::SeparatorText("Diagnostics & authoring");
        if(Loaded){
            QuickToggle("Advanced logging","/advancedLogging");
            QuickToggle("Archive session logs","/archiveLogs");
            QuickToggle("Automatic reflection mappings","/autoUpdateMappings");
            QuickToggle("Authoring tools","/authoringTools");
        }
        ImGui::TextWrapped("These switches apply on the next game launch. Display and performance controls identify their immediate changes in their tabs.");
        if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
        if(!Loaded&&HelpyImGuiTheme::SoftButton("Retry settings connection"))Load();
    }
    if(QuickSection==0){
    ImGui::SeparatorText("Window & overlay");
    auto& theme=HelpyImGuiTheme::Current;
    ImGui::BeginDisabled(HelpyEnvironment::Server());
    bool displayChanged=HelpyImGuiTheme::Toggle("Game overlay",&theme.gameOverlay);
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::OverlayToggle=HelpyPreviewHooks::LastRect();
#endif
    hint("Disabled: a regular desktop window. Enabled: a transparent panel fitted to the attached game, opened with your Helpy shortcut. Applies immediately; does not change the game's display settings.");
    ImGui::TextWrapped("%s",theme.gameOverlay?"Enabled - game overlay":"Disabled - regular window");
    if(HelpyEnvironment::Server())ImGui::TextWrapped("Dedicated servers use the regular desktop window.");
    else if(theme.gameOverlay)ImGui::TextWrapped("Native presentation keeps the game foreground and supports exclusive fullscreen. The desktop presentation option is for borderless/windowed games.");
    ImGui::BeginDisabled(!theme.gameOverlay);
    displayChanged|=HelpyImGuiTheme::Toggle("Native in-game presentation",&theme.nativeOverlay);
    hint("Detects DX11, DX12, OpenGL or Vulkan. Native mode keeps the game foreground. Vulkan needs its startup adapter before launch. This does not change the game renderer.");
    if(theme.nativeOverlay&&!HelpyImGuiTheme::NativeOverlayStatus.empty())ImGui::TextWrapped("%s",HelpyImGuiTheme::NativeOverlayStatus.c_str());
    if(ImGui::TreeNode("Vulkan startup adapter")){
        static std::filesystem::path checkedRoot;static bool enrolled=false;static std::string message;
        const auto root=HostServices::ModDirectory();const auto directory=RuneSchemaData::Directory()/"core/HELPY/vulkan";
        if(checkedRoot!=root){checkedRoot=root;try{enrolled=HelpyVulkanSetup::Enrolled(directory,HelpyVulkanSetup::GameExecutable(root));message.clear();}catch(const std::exception& error){message=error.what();}}
        ImGui::TextWrapped("Opt in for this runtime, then restart Dragonwilds. A small per-user Vulkan selector loads the bridge only for enrolled game executables. Other renderers use their own adapter.");
        if(HelpyImGuiTheme::SoftButton(enrolled?"Remove Vulkan startup adapter for this runtime":"Enable Vulkan startup adapter for this runtime"))try{
            const auto game=HelpyVulkanSetup::GameExecutable(root);HelpyVulkanSetup::Configure(directory,game,RuntimePaths::Plugin(root,"RuneSchema.HUD")/"dll/RuneSchema.HUD.dll",RuntimePaths::HelpyBinary(root,"RuneSchema.Helpy.Vulkan.dll"),!enrolled);enrolled=!enrolled;message=enrolled?"Enabled for the next game launch.":"Removed for this runtime. Restart the game to unload its active adapter.";
        }catch(const std::exception& error){message=error.what();}
        if(!message.empty())ImGui::TextWrapped("%s",message.c_str());ImGui::TreePop();
    }
    ImGui::TextUnformatted("Background opacity");
    ImGui::SetNextItemWidth(std::min(HelpyImGuiTheme::Current.X(260),ImGui::GetContentRegionAvail().x));
    float opacity=theme.overlayOpacity*100.f;
    if(ImGui::SliderFloat("##overlay-opacity",&opacity,60.f,100.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp))theme.overlayOpacity=opacity/100.f;
    displayChanged|=ImGui::IsItemDeactivatedAfterEdit();

    ImGui::TextUnformatted("Overlay size");ImGui::SetNextItemWidth(std::min(theme.X(260),ImGui::GetContentRegionAvail().x));
    float size=theme.overlaySize*100.f;
    if(ImGui::SliderFloat("##overlay-size",&size,45.f,98.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp))theme.overlaySize=size/100.f;
    displayChanged|=ImGui::IsItemDeactivatedAfterEdit();hint("Panel size applies on the next native opening. Interface scale updates immediately.");
    ImGui::TextUnformatted("Overlay interface scale");ImGui::SetNextItemWidth(std::min(theme.X(260),ImGui::GetContentRegionAvail().x));
    float zoom=theme.overlayUiScale*100.f;
    if(ImGui::SliderFloat("##overlay-ui-scale",&zoom,65.f,150.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp))theme.overlayUiScale=zoom/100.f;
    displayChanged|=ImGui::IsItemDeactivatedAfterEdit();

#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::OverlayOpacityDisabled=!theme.gameOverlay||HelpyEnvironment::Server();
#endif
    ImGui::EndDisabled();ImGui::EndDisabled();
    if(displayChanged)HelpyImGuiTheme::SaveCurrent();
    ImGui::SeparatorText("Game HUD");ImGui::BeginDisabled(HelpyEnvironment::Server());
    if(HelpyImGuiTheme::Toggle("Show player coordinates in game",&theme.showCoordinates))HelpyImGuiTheme::SaveCurrent();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AuthoringButtons["Player coordinates"]=HelpyPreviewHooks::LastRect();
#endif
    hint("Shows your local character's X/Y/Z world coordinates at the bottom-right of the game window while Helpy is hidden. Updates twice per second. Off stops coordinate requests and drawing. Native presentation supports fullscreen; desktop presentation supports borderless/windowed games.");
    if(HelpyImGuiTheme::Toggle("Show game startup indicator",&theme.showStartupProgress))HelpyImGuiTheme::SaveCurrent();
    hint("Alternates the Dragonwilds and RuneSchema logos with a centered loading bar during startup. Uses actual RuneSchema stages and stops once the game reaches its menu/world and registration has completed. Unknown remaining work uses an animated bar instead of an invented percentage. Requires Start Helpy with Dragonwilds.");
    ImGui::EndDisabled();
    if(BrowserSettings){ImGui::SeparatorText("Web browser");BrowserSettings();}

    }
    if(QuickSection==1){
        const char* field="/playerControl/buildingPieceGraceSeconds";
        if(Loaded&&Snapshot.at("Editable").contains(field)){
            ImGui::SeparatorText("Custom region arrival");
            const double value=Snapshot.at("Document").at(json::json_pointer(field)).get<double>();
            const auto label=std::format("{:.2f} seconds",value);
            ImGui::BeginDisabled(!Patch().empty());
            ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(160));
            if(ImGui::BeginCombo("Building floor grace",label.c_str())){
                for(double delay:{0.,1.,2.,2.5,3.,5.,10.}){
                    const auto title=std::format("{:.1f} seconds{}",delay,delay==2.5?" (default)":"");
                    if(ImGui::Selectable(title.c_str(),delay==value))SaveQuick(field,delay);
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            ImGui::TextWrapped("After world readiness, allow movement on a stable building floor while scenery loads. Zero still checks collision. Applies on the next launch.");
        }
    ImGui::SeparatorText("Startup & shortcuts");
    bool alongside=HelpySettings::StartAlongsideGame();if(HelpyImGuiTheme::Toggle("Start Helpy with Dragonwilds",&alongside))HelpySettings::SetBool("startWithGame",alongside);
    int startup=HelpySettings::OpenOnGameStart()?1:0;
    ImGui::BeginDisabled(!alongside);
    ImGui::TextUnformatted("When Dragonwilds starts");
    if(ImGui::RadioButton("Start in system tray (default)",&startup,0))HelpySettings::SetOpenOnGameStart(false);
    if(ImGui::RadioButton("Open window at startup",&startup,1))HelpySettings::SetOpenOnGameStart(true);
    hint("The app runs as its own process. The system tray is beside the Windows clock; use the tray icon or your Helpy shortcut to open it. Startup changes apply next game launch.\n"+HelpySettings::Message());
    ImGui::EndDisabled();
    if(PluginRuntimeServices::ExternalDesktop){bool exit=HelpySettings::ExitWhenGameCloses();if(HelpyImGuiTheme::Toggle("Exit Helpy when the attached game closes",&exit))HelpySettings::SetBool("exitWithGame",exit);
        hint("Applies immediately. Helpy exits fully when its attached game or dedicated server process ends. A temporary bridge disconnect does not close it; starting Helpy offline still works. On by default for new settings.\n"+HelpySettings::Message());}
    bool minimize=HelpySettings::CloseToTaskbar();if(HelpyImGuiTheme::Toggle("Close to system tray",&minimize))HelpySettings::SetBool("minimizeOnClose",minimize);
    hint("X and Alt+F4 return Helpy to the system tray when enabled, or exit it when disabled. Applies immediately.\n"+HelpySettings::Message());
    auto& controllerTheme=HelpyImGuiTheme::Current;
    auto keyboard=HelpyBindingActions::Keyboard(),controller=HelpyBindingActions::Controller();
    if(HelpyBindingPicker::Edit("helpy","Helpy shortcut",keyboard,controller,HelpyBindingActions::Check("helpy"),"F2","Guide")){
        controllerTheme.helpyKeyboardBinding=keyboard;controllerTheme.controllerBinding=controller;HelpySettings::ApplyHotkey(keyboard);HelpyImGuiTheme::SaveCurrent();
    }
    hint("Keyboard and controller combinations work while your game or Helpy has focus. Saved locally and available without a connected game.");
    bool controllerChanged=false;
    ImGui::BeginDisabled(!(InputBindings::ParsePad(HelpyBindingActions::Controller())&InputBindings::Guide)||HelpyEnvironment::Server());
    controllerChanged|=HelpyImGuiTheme::Toggle("Reserve Guide button in game",&controllerTheme.reserveControllerGuide);
    ImGui::EndDisabled();
    hint("Requests exclusive Guide input from Windows GameInput while Dragonwilds or Helpy has focus. Released when Helpy exits or its five-second bridge lease expires. Steam can read controllers independently; this cannot guarantee a global Guide-button lock.");
    if(controllerChanged)HelpyImGuiTheme::SaveCurrent();
    if(InputBindings::ParsePad(HelpyBindingActions::Controller())&InputBindings::Guide){
        ImGui::TextWrapped("If Steam or Game Bar also opens, disable its Guide-button action or choose the View + Menu shortcut. Helpy does not change their settings.");
        if(!HelpyImGuiTheme::ControllerShortcutStatus.empty())ImGui::TextWrapped("%s",HelpyImGuiTheme::ControllerShortcutStatus.c_str());
    }
    if(HelpyImGuiTheme::SoftButton("Reload theme"))HelpyImGuiTheme::RequestReload();
    hint("Reload the current theme from disk. This does not reload mods or game content.");
    if(PluginRuntimeServices::ExternalDesktop&&HelpyImGuiTheme::SoftButton("Exit Helpy"))PostQuitMessage(0);
    }
    if(QuickSection==2)CachePreferences();
    const bool performanceOpen=QuickSection==3;
    if(performanceOpen){
        auto& theme=HelpyImGuiTheme::Current;
        ImGui::SeparatorText("Performance diagnostics");
        bool save=HelpyImGuiTheme::Toggle("Monitor Helpy and game resources",&theme.resourceDiagnostics);
        hint("Sample resources and warn if either process gains more than 1.5 GB of private memory in one minute.");
        if(Loaded)QuickToggle("Log RuneSchema performance timings","/diagnostics/performance");
        ImGui::TextDisabled("RuneSchema timing changes apply on the next game launch.");
        save|=HelpyImGuiTheme::Toggle("Play-time reminders",&theme.playTimeReminders);
        hint("Informational reminder after three observed hours of gameplay, then hourly. Menus, disconnected intervals and suspend gaps are excluded. Turning this off stops reminders; it never pauses the game.");
        if(OpenDiagnosticsPerformance&&HelpyImGuiTheme::SoftButton("Resource & UE4SS diagnostics..."))OpenDiagnosticsPerformance();
        hint("Configure CPU/RAM/GPU resource monitoring, startup alerts, and UE4SS activity diagnostics in Settings > Diagnostics > Performance.");
        ImGui::SeparatorText("Frame rate");
        save|=HelpyImGuiTheme::Toggle("Show FPS in Helpy's window",&theme.showFps);
        hint("Shows engine tick FPS and Helpy's own rendered FPS in the window frame. The counter reads cached game timing only while visible; it does not scan game objects. Dedicated servers show server tick rate.");
        save|=HelpyImGuiTheme::Toggle("Show game FPS in game",&theme.showGameFps);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AuthoringButtons["Game FPS overlay"]=HelpyPreviewHooks::LastRect();
#endif
        hint("A small counter over the game in windowed/borderless mode. Hiding it stops its timing requests and drawing. Helpy's window can stay closed.");
        save|=HelpyBindingPicker::Edit("fps","FPS shortcut",theme.fpsHotkey,theme.fpsControllerBinding,HelpyBindingActions::Check("fps"),"F10","None");
        hint("Toggle the counter while your game or Helpy has focus. F10 by default.");
        ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(150));
        save|=ImGui::SliderInt("Helpy FPS limit",&theme.helpyFpsLimit,15,144,"%d",ImGuiSliderFlags_AlwaysClamp);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AuthoringButtons["Helpy FPS limit"]=HelpyPreviewHooks::LastRect();
        HelpyPreviewHooks::MenuFocus["fps-limit"]={ImGui::GetItemID(),ImGui::GetCurrentWindow()->ID};
#endif
        hint("Limits Helpy rendering only. Default 60, adjustable up to 144; unfocused Helpy is limited to 10 FPS and hidden/minimized windows stop rendering. The game frame-rate limit is unchanged.");
        int interval=theme.fpsRefreshMs<=500?0:theme.fpsRefreshMs<=1000?1:2;
        const char* intervals[]{"0.5 seconds","1 second","2 seconds"};
        ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(150));
        if(ImGui::Combo("Counter refresh",&interval,intervals,3)){theme.fpsRefreshMs=interval==0?500:interval==1?1000:2000;save=true;}
        if(save)HelpyImGuiTheme::SaveCurrent();
    }
    if(QuickSection==4){
        ImGui::SeparatorText("Game launch & saves");
        static json quick=json::object();static char character[257]{},world[257]{};static int mode=1;static bool dirty=false,unconfirmed=false;static std::string message;
        static bool saved=false;static int choicePolls=0;static double nextChoicePoll=0,retryRead=0;
        const auto load=[&](bool discard){json result;if(!Remote||!Remote({{"Action","QuickLoadRead"}},result)||!result.is_object()||!result.value("Ok",false)){message=result.is_object()?result.value("Status",std::string("Launch options could not be read. Check the game connection and retry.")):"Launch options could not be read. Check the game connection and retry.";return;}
            const auto& selectionDoc=result.at("Document");
            if(!selectionDoc.value("Mode",json{}).is_string()||(selectionDoc["Mode"]!="vanilla"&&selectionDoc["Mode"]!="lessRestrictive"&&selectionDoc["Mode"]!="quickLaunch")){message="Loading modes require a matching RuneSchema core build.";unconfirmed=true;return;}
            if(!discard&&!quick.empty()){
                if(quick.at("ExpectedContents")!=result.at("ExpectedContents")){
                    if(quick.at("Document")!=result.at("Document")){message="Launch options changed on disk. Reload launch options before saving.";unconfirmed=true;return;}
                    quick["ExpectedContents"]=result.at("ExpectedContents"); // Only unrelated settings changed; retain this launch draft.
                }
                quick["Characters"]=result.value("Characters",json::array());quick["Worlds"]=result.value("Worlds",json::array());message=result.value("Status",std::string{});return;
            }
            quick=result;const auto& doc=result.at("Document");const auto selection=doc.at("Mode").get<std::string>();mode=selection=="quickLaunch"?2:selection=="lessRestrictive"?1:0;std::snprintf(character,sizeof(character),"%s",doc.value("CharacterName",std::string{}).c_str());std::snprintf(world,sizeof(world),"%s",doc.value("WorldName",std::string{}).c_str());dirty=false;unconfirmed=false;message=result.value("Status",std::string{});};
        if(quick.empty()&&ImGui::GetTime()>=retryRead){load(true);retryRead=ImGui::GetTime()+1;choicePolls=3;nextChoicePoll=ImGui::GetTime()+.5;}
        if(!quick.empty()&&choicePolls&&ImGui::GetTime()>=nextChoicePoll){load(false);--choicePolls;nextChoicePoll=ImGui::GetTime()+.5;}
        ImGui::BeginDisabled(quick.empty()||quick.value("DedicatedServer",false));
        if(!quick.value("DedicatedServer",false)){
        ImGui::TextUnformatted("Launch mode");
        if(ImGui::RadioButton("Normal",mode!=2)){mode=1;dirty=true;saved=false;}
        if(ImGui::RadioButton("Quick Launch",&mode,2)){dirty=true;saved=false;}
        hint("Both modes use Less Restrictive loading and orphan pruning, with bypass as a fallback after native rejection. Quick Launch opens your selected character/world; hold Shift to skip automatic launch. Applies next launch. Missing content may be lost when the game saves.");
        const auto choose=[&](const char* label,const char* key,char* text){
            ImGui::PushID(key);ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(250));
            if(ImGui::BeginCombo(label,*text?text:"Choose...")){
                for(const auto& row:quick.value(key,json::array())){const auto name=row.value("Name",std::string{});
                    if(ImGui::Selectable(name.c_str(),name==text)){std::snprintf(text,257,"%s",name.c_str());dirty=true;saved=false;}}
                if(quick.value(key,json::array()).empty())ImGui::TextDisabled("No choices cached. Refresh in the main menu.");ImGui::EndCombo();
            }
            hint("Saved for future launches. You can change this while playing without leaving the current world. Native choices refresh in the main menu; refresh and manual entry are under Advanced.");ImGui::PopID();
        };
        if(mode==2){choose("Character","Characters",character);choose("World","Worlds",world);}
        ImGui::BeginDisabled(!dirty||quick.empty()||unconfirmed||!Patch().empty());
        if(HelpyImGuiTheme::SoftButton("Save launch options",{ImGui::GetContentRegionAvail().x,HelpyImGuiTheme::Current.Y(28)})){
            json result;if(Remote&&Remote({{"Action","QuickLoadSave"},{"ExpectedContents",quick.at("ExpectedContents")},{"Document",{{"Mode",mode==2?"quickLaunch":mode==1?"lessRestrictive":"vanilla"},{"CharacterName",character},{"WorldName",world}}}},result)&&result.is_object()&&result.value("Ok",false)){quick=result;dirty=false;saved=true;Load();}else unconfirmed=true;
            message=result.is_object()?result.value("Status",std::string("Quick Launch save unconfirmed; reload before retrying.")):"Quick Launch save unconfirmed; reload before retrying.";
        }ImGui::EndDisabled();
        hint("Saves only launch options in RuneSchema/settings/settings.ini, with a backup. Applies on the next game launch; Save Bypass is unchanged. Finish any open Settings draft first.");
        }
        ImGui::EndDisabled();
        if(unconfirmed||quick.empty()){ImGui::TextColored(HelpyImGuiTheme::Current.error,"Launch settings need attention. Hover for details.");hint(message);}
        else if(saved){ImGui::TextDisabled("Saved for next launch");hint(message);}
        if(mode==2&&!unconfirmed&&!message.empty())ImGui::TextWrapped("Launch status: %s",message.c_str());
        ImGui::Separator();
        if(Loaded){
            QuickToggle("Blanket save cleanup (fallback)","/persistence/blanketCleanup");
            hint("Enabled: use the original broad cleanup across supported local saves at a safe entry boundary. Disabled: limit cleanup to the character/world being loaded. Preview/selection alone does not authorize cleanup. This choice stays saved until changed; backups remain mandatory.");
        const bool savedBlanket=Snapshot.at("Document").at("persistence").value("blanketCleanup",false);
            const bool atEntry=Snapshot.at("Document").at("persistence").value("cleanupOnWorldEntry",false);
            if(Snapshot.at("Editable").contains("/persistence/cleanupOnWorldEntry")){
                int apply=atEntry?0:1;
                ImGui::TextUnformatted("Apply cleanup changes");
                ImGui::BeginDisabled(!Patch().empty());
                bool changed=ImGui::RadioButton("Next character/world entry",&apply,0);
                changed|=ImGui::RadioButton("Next game launch",&apply,1);
                if(changed)SaveQuick("/persistence/cleanupOnWorldEntry",apply==0);
                ImGui::EndDisabled();
                hint("Next entry reads the saved policy at a native load boundary. Next game launch retains the current session's applied policy until restart. Changing this control never starts a background sweep.");
            }
            ImGui::TextDisabled("%s",savedBlanket
                ?"Saved scope: blanket fallback":"Saved scope: selected character/world");
        }
        if(Loaded){QuickToggle("Save Bypass","/persistence/allowCorruptCharacterEntry",true);
            hint("Enabled: use bypass by default. Disabled: Normal, Quick Launch and dedicated servers use relaxed native loading first, then fallback only after native rejection. Native loading runs once. Does not repair unreadable data; keep backups and disable any standalone bypass. Next launch only.\n\nCurrent session: "+Snapshot.value("BypassStatus",std::string("Not reported")));}
        ImGui::TextDisabled("Backup-first save pruning");
        hint("RuneSchema verifies a character backup before removing orphaned character data. World backups use the optional world recovery setting below. Active quests from disabled mods are removed when their IDs no longer resolve in the certified quest registry. Old Recovery archives are not loaded or deleted.");
        ImGui::SeparatorText("Experimental recovery");
        std::string recoveryRuntime;using Kind=HelpyEnvironment::Kind;
        switch(HelpyEnvironment::Current){case Kind::Steam:recoveryRuntime="steam";break;case Kind::Epic:recoveryRuntime="epic";break;case Kind::GamePass:recoveryRuntime="gamepass";break;case Kind::Dedicated:recoveryRuntime="server";break;default:break;}
        if(!recoveryRuntime.empty()){
            static std::filesystem::path checked;static bool enabled=false;static std::string message;
            const auto directory=SaveBackups::Directory(RuneSchemaData::Directory(),recoveryRuntime);
            if(checked!=directory){checked=directory;try{enabled=SaveBackups::ExperimentalWorldRecovery(directory);message.clear();}catch(const std::exception& error){enabled=false;message=error.what();}}
            if(HelpyImGuiTheme::Toggle("World save recovery (experimental)",&enabled))try{SaveBackups::SetWorldRecovery(directory,enabled);message.clear();}catch(const std::exception& error){enabled=!enabled;message=error.what();}
            hint("Off by default for each runtime. Enables AppData world snapshots before cleanup and unlocks restoration in Save Recovery. World cleanup continues with this off, or if a backup fails. Character backups remain enabled. Applies at the next world entry; refresh the recovery list after changing it. No periodic save scan is added.");
            if(!message.empty())ImGui::TextWrapped("%s",message.c_str());
        }else ImGui::TextDisabled("Choose a runtime to configure world recovery.");
        if(QuickToggleError||!Loaded){ImGui::TextColored(HelpyImGuiTheme::Current.error,"RuneSchema settings need attention. Hover for details.");hint(Status);}
        if(ImGui::TreeNode("Advanced")){
            ImGui::BeginDisabled(quick.empty()||quick.value("DedicatedServer",false));
            if(!quick.value("DedicatedServer",false)){
            bool vanilla=mode==0;if(HelpyImGuiTheme::Toggle("Vanilla Load",&vanilla)){mode=vanilla?0:1;dirty=true;saved=false;}
            hint("Native strictness; automatic fallback is off. Orphan pruning remains active. The Save Bypass switch can still force bypass by default. Applies next launch.");
            const auto choices=[&](const char* label,const char* key,char* text){ImGui::PushID(key);ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(250));dirty|=HelpyTextInput::InputText(label,text,257);ImGui::PopID();};
            choices("Character name","Characters",character);hint("Manual native character display name. Ambiguous names are refused at launch.");
            choices("World slot name","Worlds",world);hint("Manual native world slot name, not a save-file path.");
            if(HelpyImGuiTheme::SoftButton("Refresh choices")){load(false);choicePolls=3;nextChoicePoll=ImGui::GetTime()+.5;}hint("Refresh native character/world choices in the main menu without discarding your selection.");ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Reload launch options"))load(true);hint("Discard this launch draft and reread settings.ini. Required after an unconfirmed save.");
            }
            ImGui::EndDisabled();
            if(Loaded){QuickToggle("Automatic reflection mapping updates","/autoUpdateMappings");hint("Refreshes stale .usmap reflection mappings at startup. Does not reset content caches.");
                QuickToggle("Detailed RuneSchema logging","/advancedLogging");hint("Adds detailed RuneSchema diagnostics on the next launch.");
                QuickToggle("Archive RuneSchema logs","/archiveLogs");hint("Preserves previous sessions in logs/. Archives are not automatically deleted.");}
            if(HelpyImGuiTheme::SoftButton("Reload RuneSchema settings")){Load();QuickToggleError=false;}hint(Status);
            ImGui::TreePop();
        }
    }
    }HelpyMenu::EndBody();
}
inline void Field(const std::string& key,json& value,const std::string& path){
    const auto* named=Named(path);
    ImGui::PushID(path.c_str());const auto label=path=="/persistence/cleanupOnWorldEntry"?std::string("Apply cleanup changes at next world entry"):named?std::string(named->Label):Label(key);bool changed=false;
    if(path=="/helpyHudVersion"){
        ImGui::TextUnformatted("RuneSchema version on startup HUD");
        char text[65]{};
        const auto& current=value.get_ref<const std::string&>();
        if(current.size()<sizeof(text))std::copy(current.begin(),current.end(),text);
        ImGui::SetNextItemWidth(-1);
        if(HelpyTextInput::InputText("##value",text,sizeof(text))){value=std::string(text);changed=true;}
        ImGui::TextWrapped("Leave blank to use the installed version. This changes only the startup label.");
    }else if(path=="/itemDeliveryMode"){
        constexpr std::array modes{"off","once","always"};
        constexpr std::array choices{"Off","Deliver Once","Always Deliver"};
        ImGui::TextUnformatted("Automatic item delivery");
        for(std::size_t i=0;i<modes.size();++i)
            if(ImGui::RadioButton(choices[i],value==modes[i])){value=modes[i];changed=true;}
        ImGui::TextWrapped("The host delivers configured items from enabled RuneSchema mods after the character joins and inventory loads.");
        ImGui::TextWrapped("Deliver Once tracks each item per character. Always Deliver repeats on a new join. A full inventory leaves items pending for the next join. Changes apply at game restart.");
    }else if(value.is_boolean()){bool v=value.get<bool>();if(HelpyImGuiTheme::Toggle(label.c_str(),&v)){value=v;changed=true;}}
    else if(value.is_number_integer()||value.is_number_unsigned()){
        ImGui::TextWrapped("%s",label.c_str());int64_t v=value.get<int64_t>();ImGui::SetNextItemWidth(std::min(240.f,ImGui::GetContentRegionAvail().x));if(ImGui::InputScalar("##value",ImGuiDataType_S64,&v)){value=v;changed=true;}
    }else if(value.is_number()){ImGui::TextWrapped("%s",label.c_str());double v=value.get<double>();ImGui::SetNextItemWidth(std::min(240.f,ImGui::GetContentRegionAvail().x));if(ImGui::InputDouble("##value",&v)){value=v;changed=true;}}
    else if(value.is_string()){
        const auto current=value.get<std::string>();if(current.size()>8192){ImGui::TextWrapped("%s: value is too large for this field; edit the INI externally.",label.c_str());ImGui::PopID();return;}
        std::vector<char> text(8193);std::snprintf(text.data(),text.size(),"%s",current.c_str());ImGui::TextWrapped("%s",label.c_str());ImGui::SetNextItemWidth(-1);
        if(HelpyTextInput::InputText("##value",text.data(),text.size(),path=="/helpyAuthority/accessPin"?ImGuiInputTextFlags_Password:0)){value=std::string(text.data());changed=true;}
    }else if(value.is_array()){
        auto [it,inserted]=ArrayText.try_emplace(path,value.dump());if(it->second.size()>16384){ImGui::TextWrapped("%s: list is too large for this field; edit the INI externally.",label.c_str());ImGui::PopID();return;}
        std::vector<char> text(16385);std::snprintf(text.data(),text.size(),"%s",it->second.c_str());
        ImGui::TextUnformatted(label.c_str());ImGui::SetNextItemWidth(-1);
        if(HelpyTextInput::InputText("##array",text.data(),text.size())){it->second=text.data();const auto parsed=json::parse(it->second,nullptr,false);
            ArrayErrors[path]=!parsed.is_array();if(parsed.is_array()){value=parsed;changed=true;}}
        if(ArrayErrors[path])ImGui::TextColored(HelpyImGuiTheme::Current.error,"Enter a JSON list, for example [\"value\"].");
    }
    if(changed)Dirty=true;
    {   // Unsaved / non-default markers with a one-click reset to the shipped default.
        const auto state=SettingsFieldState::For(Snapshot,Draft,path);
        if(state.Unsaved){ImGui::TextColored(HelpyImGuiTheme::Current.accent,"Unsaved change");if(state.NonDefault)ImGui::SameLine();}
        if(state.NonDefault){
            const auto& fallback=Snapshot.at("Editable").at(path);
            ImGui::TextDisabled("Default: %s",SettingsFieldState::DefaultText(fallback,path=="/helpyAuthority/accessPin").c_str());ImGui::SameLine();
            if(ImGui::SmallButton("Reset to default")){value=fallback;ArrayText.erase(path);ArrayErrors.erase(path);Dirty=true;}
            if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Puts the shipped default in the draft. Nothing is written until you save.");
        }
    }
    if(path=="/persistence/allowCorruptCharacterEntry"){
        ImGui::TextWrapped("Use Save Bypass by default. When off, Normal and Quick Launch use failure-only fallback after native rejection. Rejected loads can retry automatically with RSSaves protection. Restart required. Disable the standalone bypass first.");
        ImGui::TextWrapped("Dedicated servers use Less Restrictive loading and failure-only fallback by default; native world startup is unchanged.");
        ImGui::TextWrapped("This does not repair unreadable data. Back up the character; later game saves can persist incomplete progress.");
        ImGui::TextWrapped("Current session: %s",Snapshot.value("BypassStatus",std::string("Not reported")).c_str());
    }
    if(named)ImGui::TextWrapped("%s",named->Help);
    if(path=="/defaultRecovery/enabled")ImGui::TextWrapped("Default recovery is separate from the validation bypass. Enabling bypass does not enable progress restoration.");
    if(path=="/persistence/blanketCleanup")ImGui::TextWrapped("Fallback across supported local saves. Off selects only the character/world being loaded. Neither choice authorizes preview cleanup. The setting persists until changed; verified backups remain mandatory.");
    if(path=="/persistence/cleanupOnWorldEntry")ImGui::TextWrapped("On: apply the saved cleanup policy at the next character/world entry. Off: retain the current session policy until the next game launch. This does not start a background scan.");
    if(path=="/archiveLogs")ImGui::TextWrapped("Starts a fresh continuous RuneSchema.log at launch. Keep the previous run in logs/ with a UTC date-time filename. Restart required. Archives are not automatically deleted; UE4SS.log is unchanged.");
    ImGui::PopID();
}
inline int ConfigSection=0;
inline int ConfigGroup(const std::string& key){
    const auto name=Lower(key);
    if(name=="persistence"||name=="quicklaunch"||name=="loadmode"||name=="rssaves")return 1;
    if(name=="itemdeliverymode")return 5;
    if(name.find("network")!=name.npos||name=="helpyauthority"||name.find("relay")!=name.npos)return 3;
    if(name.find("cache")!=name.npos||name.find("pak")!=name.npos||name.find("registry")!=name.npos||name=="autoupdatemappings")return 2;
    if(name=="enabled"||name=="helpyhotkey"||name=="helpyhudversion"||name=="advancedlogging"||name=="archivelogs")return 0;
    return 4;
}
inline void Render(){
    constexpr std::array labels{"General","Saves","Content","Network","Advanced","Item Delivery"};
    HelpyMenu::Tabs("runeschema-settings",labels,ConfigSection);
    if(!Loaded&&Status.empty())Load();
    if(Loaded)Dirty=!Patch().empty();
    ImGui::TextUnformatted("RuneSchema configuration");
    ImGui::TextWrapped("Edit this installation's settings.ini. Saves create a backup. The Helpy shortcut applies immediately; cleanup follows its activation choice. Other startup changes require a restart. These settings do not change a connected remote server.");
    if(HelpyImGuiTheme::SoftButton(Dirty?"Discard / reload":"Reload from disk"))Load();
    bool invalid=false;for(const auto& [path,error]:ArrayErrors)invalid|=error;
    ImGui::SameLine();ImGui::BeginDisabled(!Loaded||!Dirty||invalid);
    if(HelpyImGuiTheme::SoftButton("Save settings.ini")){
        const auto pointer=json::json_pointer("/persistence/allowCorruptCharacterEntry");
        if(Draft.at(pointer).get<bool>()&&!Snapshot.at("Document").at(pointer).get<bool>())ImGui::OpenPopup("Enable character validation bypass?");else Save();
    }ImGui::EndDisabled();
    if(HelpyImGuiTheme::BeginCenteredModal("Enable character validation bypass?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::TextWrapped("Use Save Bypass by default next launch? Keep an original character backup and disable CorruptCharacterBypass. This does not guarantee complete loading or progress retention.");
        if(HelpyImGuiTheme::SoftButton("Save for next launch")){Save();ImGui::CloseCurrentPopup();}ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
    }
    if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    if(!Loaded)return;
    ImGui::TextDisabled("%s",Snapshot.value("Path",std::string("settings/settings.ini")).c_str());
    HelpyTextInput::InputTextWithHint("##settings-filter","Filter settings...",Filter,sizeof(Filter));const auto filter=Lower(Filter);
    ImGui::SameLine();ImGui::Checkbox("Changed from default",&ModifiedOnly);
    ImGui::SameLine();ImGui::TextDisabled("%zu differ from defaults",SettingsFieldState::CountNonDefault(Snapshot,Draft));
    const bool searching=!filter.empty()||ModifiedOnly;
    if(!HelpyMenu::BeginBody("RuneSchema settings body",ConfigSection)){HelpyMenu::EndBody();return;}
    const auto matches=[&](const std::string& path){
        if(ModifiedOnly){const auto state=SettingsFieldState::For(Snapshot,Draft,path);if(!state.NonDefault&&!state.Unsaved)return false;}
        return filter.empty()||Lower(path+" "+Label(path.substr(path.find_last_of('/')+1))).find(filter)!=std::string::npos;};
    const auto& editable=Snapshot.at("Editable");
    const auto render=[&](auto&& self,json& object,const std::string& prefix)->void{
        for(auto& [key,value]:object.items()){
            if(prefix.empty()&&!searching&&ConfigGroup(key)!=ConfigSection)continue;
            const auto path=prefix+"/"+key;
            if(HelpyEnvironment::Server()&&path=="/quickLaunch")continue;
            if(value.is_object()){
                bool has=false;for(const auto& [field,type]:editable.items())if(field.starts_with(path+"/")&&matches(field)){has=true;break;}
                if(has&&ImGui::CollapsingHeader(Label(key).c_str(),searching?ImGuiTreeNodeFlags_DefaultOpen:0))self(self,value,path);
            }else if(editable.contains(path)&&matches(path))Field(key,value,path);
        }
    };
    if(searching)ImGui::TextDisabled("Searching across every settings category");
    if(ConfigSection==5&&filter.empty()&&!editable.contains("/itemDeliveryMode"))
        ImGui::TextWrapped("Item Delivery requires a matching RuneSchema core build.");
    render(render,Draft,"");
    if(!Snapshot.value("Backup",std::string{}).empty())ImGui::TextWrapped("Backup: %s",Snapshot["Backup"].get_ref<const std::string&>().c_str());
    HelpyMenu::EndBody();
}
}
