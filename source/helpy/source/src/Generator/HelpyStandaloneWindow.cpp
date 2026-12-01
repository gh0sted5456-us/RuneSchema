#include "Core/ProcessExitFuture.h"
#include "Generator/HelpyStandaloneWindow.h"
#include "Runtime/HelpyGuideReservation.h"
#include "Runtime/HelpyModManager.h"
#include <optional>
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/HelpyBackgrounds.h"
#include "Generator/SpawnToolsPanel.h"
#include "Generator/MapPanel.h"
#include "Generator/AuthoringPanel.h"
#include "Generator/SaveEditorPanel.h"
#include "Generator/ProfilePanel.h"
#include "Generator/BugReportPanel.h"
#include "Generator/RuneSchemaSettingsPanel.h"
#include "Generator/DeliveryFlagsPanel.h"
#include "Generator/HudExtensionsPanel.h"
#include "Generator/HelpyPerformance.h"
#include "Generator/HelpyCoordinates.h"
#include "Generator/HelpyStartupProgress.h"
#include "Generator/ModMenu2Panel.h"
#include "Generator/DeveloperToolsPanel.h"
#include "Generator/HelpyMiniMap.h"
#include "Runtime/HelpyRuntimeMonitor.h"
#include "Generator/RuntimeDetailsPanel.h"
#if defined(HELPY_PREVIEW)
#include "../../tests/AuthoringPreviewFixture.h"
#endif
#include "Generator/LazyCatalog.h"
#include "Generator/HelpyCachedCatalog.h"
#include "Generator/ItemGridPicker.h"
#include "Generator/ToolRequest.h"
#include "Core/HelpyPopupInput.h"
#include "Core/HelpyControllerShortcut.h"
#include "Core/HelpyFramePacing.h"
#include "Core/HelpyServerAccess.h"
#include "Core/HelpyUiMotion.h"
#include "Core/HelpyNativeFrame.h"
#include "Generator/HelpySurfaceDraw.h"
#include "Core/HelpyNavigation.h"
#include "Core/HelpyPluginNavigation.h"
#include "Core/HelpyPluginNotices.h"
#include "Generator/HelpyWebPane.h"
#include "Generator/HelpyPluginIcons.h"
#include "Generator/HelpyCompanionSurface.h"
#include "Generator/NavigationOrder.h"
#include "Core/HelpyEnvironment.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Core/HelpyBranding.h"
#include "Core/HelpySplash.h"
#include "Runtime/HelpyDownloads.h"
#include "Runtime/HelpyBrowser.h"
#include "Runtime/HelpyMapCache.h"
#include <limits>
#include "Core/RuneSchemaUpdateInfo.h"
#include "Runtime/HelpyUpdates.h"
#include "Core/RsmkResources.h"
#include "Core/DesktopBayLayout.h"
#include "Core/HelpyTaskbar.h"
#include "Generator/JournalPanel.h"
#include "Generator/HelpyIconPacks.h"
#include "Generator/LiveLogPanel.h"
#include "Generator/DiagnosticsPanel.h"
#include "Generator/StructuredLogFeed.h"
#include "Core/DiagnosticSession.h"
#include "Generator/HelpyDiagnosticOverlay.h"
#include "Generator/HelpyAchievementOverlay.h"
#include "Runtime/HelpyAchievements.h"
#include "Core/HelpyCoreLink.h"
#include "Generator/ModsPanel.h"
#include "Generator/NotificationsPanel.h"
#include "Generator/HelpyControllerInput.h"
#include "Generator/HelpyOverlayInput.h"
#include "Generator/RuneSchemaRepairPanel.h"
#include "Generator/ServerControlPanel.h"
#include "Runtime/HelpyPaths.h"
#include "Runtime/PluginRuntimeServices.h"
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <imgui.h>
#include <chrono>
#include <ctime>
#include <cstring>
#include <algorithm>
#include "Generator/SaveRecoveryPanel.h"
#include "Core/HelpyWindowPlacement.h"
#include <string>
#include <vector>
#include <random>
#include <filesystem>
#include <format>
#include <wincodec.h>
#include <wrl/client.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);

namespace PS {
namespace {
constexpr UINT ToggleMessage=WM_APP+0x521,ReloadMessage=WM_APP+0x522,StopMessage=WM_APP+0x523;

HRESULT AcquireRenderTarget(ID3D11Device* device,IDXGISwapChain* swap,ID3D11RenderTargetView** target){
    Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer;
    const auto result=swap->GetBuffer(0,IID_PPV_ARGS(&buffer));
    return FAILED(result)?result:device->CreateRenderTargetView(buffer.Get(),nullptr,target);
}

HRESULT ResizeRenderTarget(ID3D11Device* device,ID3D11DeviceContext* context,IDXGISwapChain* swap,
                           ID3D11RenderTargetView*& target,UINT width,UINT height){
    if(!width||!height)return S_OK;
    context->OMSetRenderTargets(0,nullptr,nullptr);
    if(target){target->Release();target=nullptr;}
    const auto resized=swap->ResizeBuffers(0,width,height,DXGI_FORMAT_UNKNOWN,0);
    // DXGI retains the old buffers when it rejects a resize.
    const auto acquired=AcquireRenderTarget(device,swap,&target);
    return FAILED(acquired)?acquired:resized;
}

std::string GraphicsFailure(const wchar_t* surface,const char* operation,HRESULT result){
    return std::format("{} {} failed (HRESULT 0x{:08X}).",std::filesystem::path(surface).string(),
                       operation,static_cast<uint32_t>(result));
}

void PresentSurface(IDXGISwapChain* swap,const wchar_t* surface){
    const auto result=swap->Present(0,0);
    if(FAILED(result))throw std::runtime_error(GraphicsFailure(surface,"presentation",result));
}
#if defined(HELPY_PREVIEW)
bool PreviewUpdatesTab=false;
bool PreviewBackgroundsTab=false;
#endif

bool GameWindow(HWND hwnd) {
    if(HelpyEnvironment::Server())return hwnd&&hwnd==GetConsoleWindow();
    DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
    wchar_t name[128]{};GetClassNameW(hwnd,name,128);
    const auto owner=PluginRuntimeServices::ExternalDesktop?PluginRuntimeServices::GameProcessId.load():GetCurrentProcessId();
    return hwnd&&owner&&pid==owner&&std::wstring_view(name)==L"UnrealWindow";
}
using Page=HelpyNavigation::Page;
Page CurrentPage=Page::Home;
std::string CurrentPluginRoute;
Page LastPlayersPage=Page::Items,LastWorldPage=Page::Map,LastToolsPage=Page::Tools;
std::array<bool,2> DetachedWorkspaces{}; // Map, Recipes; presentation state only.
bool& WorkspaceDetached(size_t index){return index==4?PlayerInventoryPanel::Detached:index==3?MapPanel::Data.PartyDetached:index==2?RuntimeDetailsPanel::Detached:DetachedWorkspaces.at(index);}
HelpyTaskbar::Window WorkspaceTask(size_t index){return std::array{HelpyTaskbar::Window::Map,HelpyTaskbar::Window::Recipes,HelpyTaskbar::Window::Runtime,HelpyTaskbar::Window::Party,HelpyTaskbar::Window::Inventory}.at(index);}
const char* WorkspaceTitle(size_t index){return std::array{"Map","Recipes","Runtime details","Party","Inventory inspector"}.at(index);}
const char* WorkspaceImGuiId(size_t index){return std::array{"##DetachedMap","##DetachedRecipes","##DetachedRuntime","##DetachedParty","##DetachedInventory"}.at(index);}
const wchar_t* WorkspaceCaption(size_t index){return std::array{L"Helpy - Map",L"Helpy - Recipes",L"Helpy - Runtime details",L"Helpy - Party",L"Helpy - Inventory inspector"}.at(index);}
DesktopBayLayout::Rect WorkspaceRect(size_t index,const DesktopBayLayout::Canvas& canvas){return index==0?canvas.Map:index==1?canvas.Recipes:index==2?canvas.Runtime:index==3?canvas.Party:canvas.Inventory;}
bool SharedCartVisible=false;
BOOL ClientAreaAnimations=TRUE;
void RefreshMotionPreference(){BOOL enabled=TRUE;if(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0))ClientAreaAnimations=enabled;}
ImVec2 MainSurfacePosition{},MainSurfaceSize{};
HelpyNativeFrame::Metrics NativeCaption;
HelpyNavigation::SpawnSection CurrentSpawn=HelpyNavigation::SpawnSection::Resources;
HelpyNavigation::ToolSection CurrentTool=HelpyNavigation::ToolSection::CacheBuilder;
std::optional<Page> CacheReturnPage;
bool FocusAuthoringTools=false;
std::array<std::string,HelpyNavigation::Pages.size()> PageErrors;
ID3D11ShaderResourceView* BrandTexture=nullptr;
ID3D11ShaderResourceView* BrandAccentTexture=nullptr;
ID3D11ShaderResourceView* GameBrandTexture=nullptr;
ID3D11ShaderResourceView* LoadingRingTexture=nullptr;
ID3D11ShaderResourceView* ScornedReferenceTexture=nullptr;
ID3D11ShaderResourceView* HomeBannerTexture=nullptr;
struct HomeDetailImage {ID3D11ShaderResourceView* Texture=nullptr;UINT Width=0,Height=0;};
std::array<HomeDetailImage,3> HomeDetailImages{};
int HomeLinkDetails=-1;
std::array<ID3D11ShaderResourceView*,4> HomeLinkTextures{};
ID3D11ShaderResourceView* HomeNexusAccentTexture=nullptr;
struct HomeLink {const char* Name;const char* Description;const char* Url;const wchar_t* NativeUrl;const char* Asset;};
constexpr std::array HomeLinks{
    HomeLink{"GitHub","RuneSchema source, releases, and issue tracking.","https://github.com/gh0sted5456-us/RuneSchema",L"https://github.com/gh0sted5456-us/RuneSchema","github.png"},
    HomeLink{"Nexus Mods","RuneSchema downloads and mod-page information.","https://www.nexusmods.com/runescapedragonwilds/mods/570",L"https://www.nexusmods.com/runescapedragonwilds/mods/570","nexus.png"},
    HomeLink{"CurseForge","Visit RuneSchema on CurseForge.","https://www.curseforge.com/runescape-dragonwilds/ue4ss-mods/runeschema",L"https://www.curseforge.com/runescape-dragonwilds/ue4ss-mods/runeschema","curseforge.png"},
    HomeLink{"RSDW Modding Community","Join the RuneScape: Dragonwilds modding community on Discord.","https://discord.gg/AhCuNJ8sg7",L"https://discord.gg/AhCuNJ8sg7","discord.png"}
};
#if defined(HELPY_PREVIEW)
std::string PreviewHomeOpenedLink;
#endif
void OpenHomeLink(size_t index){
    HomeLinkDetails=-1;
#if defined(HELPY_PREVIEW)
    PreviewHomeOpenedLink=HomeLinks.at(index).Url;
#else
    ShellExecuteW(nullptr,L"open",HomeLinks.at(index).NativeUrl,nullptr,nullptr,SW_SHOWNORMAL);
#endif
}
double SplashStarted=std::numeric_limits<double>::quiet_NaN();
bool SplashEntered=false;
HelpySplash::Exit SplashExit;
float SplashExitPlatformAlpha=0;
HelpySplash::Exit HomeExit;
Page HomeExitTarget=Page::Home;
double HomeRevealStarted=std::numeric_limits<double>::quiet_NaN();
struct SplashSprite {ID3D11ShaderResourceView* Texture=nullptr;ImVec4 Bounds{};};
std::array<SplashSprite,3> SplashSprites;
ID3D11ShaderResourceView* SteamTexture=nullptr;
ID3D11ShaderResourceView* EpicTexture=nullptr;
ID3D11ShaderResourceView* XboxTexture=nullptr;
#if defined(HELPY_PREVIEW)
bool PreviewSelectSections=false;
HelpyNavigation::SpawnSection PreviewWantedSpawn=HelpyNavigation::SpawnSection::Resources;
HelpyNavigation::ToolSection PreviewWantedTool=HelpyNavigation::ToolSection::CacheBuilder;
std::filesystem::path PreviewCapture;
#endif
float SidebarWidthLogical=-1.0f;
HelpyNavigation::SidebarState Sidebar;
ImFont* UiRegularFont=nullptr;
ImFont* UiBoldFont=nullptr;
struct UiFontFamily {std::string Name;ImFont* Regular{};ImFont* Bold{};std::string Source,BoldSource;bool Available{};};
std::vector<UiFontFamily> UiFontFamilies;
UiFontFamily* FindUiFontFamily(const std::string& name){for(auto& f:UiFontFamilies)if(f.Name==name)return &f;return nullptr;}
UiFontFamily* ActiveUiFontFamily(const std::string& requested){
    if(auto* f=FindUiFontFamily(requested);f&&f->Available)return f;
    if(auto* f=FindUiFontFamily("Segoe UI");f&&f->Available)return f;
    for(auto& f:UiFontFamilies)if(f.Available)return &f;return nullptr;
}
void SelectUiFontFamily(const std::string& requested){
    auto& io=ImGui::GetIO();
    for(size_t attempt=0;attempt<UiFontFamilies.size();++attempt){
        auto* f=ActiveUiFontFamily(requested);if(!f)break;
        if(!f->Regular){
            f->Regular=io.Fonts->AddFontFromFileTTF(f->Source.c_str(),13.0f);
            if(!f->Regular){f->Available=false;continue;}
            f->Bold=f->BoldSource.empty()||f->BoldSource==f->Source?f->Regular:io.Fonts->AddFontFromFileTTF(f->BoldSource.c_str(),13.0f);
            if(!f->Bold)f->Bold=f->Regular;
        }
        UiRegularFont=f->Regular;UiBoldFont=f->Bold;return;
    }
    if(!UiRegularFont)UiRegularFont=io.Fonts->AddFontDefault();UiBoldFont=UiRegularFont;
}
std::filesystem::path FindRuneScapeFontFile() {
    std::vector<std::filesystem::path> roots;try{roots.push_back(HelpyPaths::FontsFolder());}catch(...){}roots.push_back(HelpyPaths::PluginRoot()/"assets"/"fonts");
    std::error_code ec;
    for(const auto& root:roots) {
        if(!std::filesystem::is_directory(root,ec))continue;
        static constexpr const char* preferred[]{"runescape_uf.ttf","runescape.ttf","runescape uf.ttf","runescape-uf.ttf","runescape_uf.otf","runescape.otf","runescape uf.otf","runescape-uf.otf"};
        for(const auto* name:preferred) {
            const auto candidate=root/name;if(std::filesystem::is_regular_file(candidate,ec))return candidate;
        }
        for(std::filesystem::directory_iterator it(root,ec),last;!ec&&it!=last;it.increment(ec)) {
            if(!it->is_regular_file(ec))continue;auto name=it->path().filename().string();
            std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
            const auto ext=it->path().extension().string();std::string lowerExt=ext;std::transform(lowerExt.begin(),lowerExt.end(),lowerExt.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
            if((lowerExt==".ttf"||lowerExt==".otf")&&name.find("runescape")!=std::string::npos)return it->path();
        }
    }
    return {};
}
void LoadUiFontFamilies(ImGuiIO& io){
    UiFontFamilies.clear();UiRegularFont=nullptr;UiBoldFont=nullptr;
    const auto add=[&](const char* name,std::vector<std::filesystem::path> regular,std::vector<std::filesystem::path> bold){
        UiFontFamily f;f.Name=name;std::filesystem::path rp,bp;std::error_code ec;
        for(const auto& x:regular)if(!x.empty()&&std::filesystem::is_regular_file(x,ec)){rp=x;break;}
        for(const auto& x:bold)if(!x.empty()&&std::filesystem::is_regular_file(x,ec)){bp=x;break;}
        // Discover every choice, but read/rasterize only the selected family.
        // Settings can load another family on demand before the next frame.
        if(!rp.empty()){f.Available=true;f.Source=rp.string();f.BoldSource=bp.string();}
        UiFontFamilies.push_back(std::move(f));
    };
    const std::filesystem::path winFonts="C:/Windows/Fonts";
    add("Segoe UI",{winFonts/"segoeui.ttf"},{winFonts/"segoeuib.ttf"});
    add("Arial",{winFonts/"arial.ttf"},{winFonts/"arialbd.ttf"});
    add("Tahoma",{winFonts/"tahoma.ttf"},{winFonts/"tahomabd.ttf"});
    add("Verdana",{winFonts/"verdana.ttf"},{winFonts/"verdanab.ttf"});
    add("Trebuchet MS",{winFonts/"trebuc.ttf"},{winFonts/"trebucbd.ttf"});
    add("Georgia",{winFonts/"georgia.ttf"},{winFonts/"georgiab.ttf"});
    add("Consolas",{winFonts/"consola.ttf"},{winFonts/"consolab.ttf"});
    add("Courier New",{winFonts/"cour.ttf"},{winFonts/"courbd.ttf"});
    add("Bahnschrift",{winFonts/"bahnschrift.ttf"},{winFonts/"bahnschrift.ttf"});
    const auto runeScape=FindRuneScapeFontFile();
    add("RuneScape",{runeScape},{runeScape});
    SelectUiFontFamily(HelpyImGuiTheme::Current.fontFamily);io.FontDefault=UiRegularFont;
}
std::atomic<bool> FontRescanRequested{false};
struct Toast {std::string Text;std::chrono::steady_clock::time_point Until;};
std::vector<Toast> Toasts;
DiagnosticToastFeed::Feed DiagnosticFeed;
RuntimeHealth::Settings HealthSettings(){const auto& t=HelpyImGuiTheme::Current;return {t.resourceDiagnostics,t.gpuResourceDiagnostics,t.ue4ssDiagnostics,t.playTimeReminders,double(t.resourceCpuThreshold),double(t.resourceMemoryThreshold),double(t.resourceGpuThreshold),unsigned(t.ue4ssLogBudget),unsigned(t.ue4ssOverlapSeconds),t.startupResourceAlerts};}
DiagnosticCenterModel::Store DiagnosticStore;
DiagnosticCenterHistory::Service DiagnosticHistory;
DiagnosticCenterMutes::Manager DiagnosticMutes;
HelpyDiagnosticOverlay DiagnosticOverlay;
HelpyDiagnosticOverlay CoordinatesOverlay;
HelpyAchievementOverlay AchievementOverlay;
HelpyDiagnosticOverlay StartupOverlay;
DiagnosticToastFeed::Options DiagnosticOptions(){const auto& t=HelpyImGuiTheme::Current;return {t.diagnosticToastsEnabled,t.diagnosticToastLimit,t.diagnosticToastDuration,t.diagnosticRegistryActivity};}
std::chrono::steady_clock::time_point NextPlayerRefresh{};
void PushToast(std::string text,double seconds=3.0){Toasts.push_back({std::move(text),std::chrono::steady_clock::now()+std::chrono::milliseconds(static_cast<int>(seconds*1000.0))});if(Toasts.size()>4)Toasts.erase(Toasts.begin());}
bool QueuePlayerRefresh(bool automatic){
    NextPlayerRefresh=std::chrono::steady_clock::now()+std::chrono::minutes(1);
    // The regular Read service now coalesces a dedicated read-only status hint.
    // Opening Helpy/background refresh must not compete with item mutations.
    if(automatic)return SpawnToolRequests::IsAvailable();
    return SpawnToolRequests::TrySubmit({{"Action","QuickPlayers"},{"_Source","HelpyStandalone"}});
}
void RenderToasts(const HelpyImGuiTheme::Theme& t){
    const auto now=std::chrono::steady_clock::now();Toasts.erase(std::remove_if(Toasts.begin(),Toasts.end(),[&](const Toast& x){return x.Until<=now;}),Toasts.end());if(Toasts.empty())return;
    float y=ImGui::GetIO().DisplaySize.y-t.Y(12.0f)-(HelpyControllerInput::Selection.Controller?ImGui::GetFrameHeightWithSpacing():0.f);for(int i=static_cast<int>(Toasts.size())-1;i>=0;--i){
        ImGui::SetNextWindowPos(ImVec2(t.X(12.0f),y),ImGuiCond_Always,ImVec2(0,1));ImGui::SetNextWindowBgAlpha(0.94f);ImGui::SetNextWindowSizeConstraints(ImVec2(t.X(180.0f),0),ImVec2(t.X(420.0f),t.Y(120.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,t.X(t.childRounding));ImGui::PushStyleColor(ImGuiCol_WindowBg,t.panelAlt);const std::string id="##helpy-toast-"+std::to_string(i);
        if(ImGui::Begin(id.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing)){ImGui::TextWrapped("%s",Toasts[static_cast<size_t>(i)].Text.c_str());y=ImGui::GetWindowPos().y-t.Y(8.0f);}
        ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();
    }
}
void RenderDiagnosticIcon(ImDrawList* dl,ImVec2 p,float size,ImU32 color,
    DiagnosticToastPresentation::Display::Icon type){
    const ImVec2 c{p.x+size*0.5f,p.y+size*0.5f};
    const float r=size*0.44f,stroke=std::max(1.0f,size*0.105f);
    using Icon=DiagnosticToastPresentation::Display::Icon;
    if(type==Icon::Warning){
        dl->AddTriangle({c.x,p.y+size*.06f},{p.x+size*.94f,p.y+size*.92f},
            {p.x+size*.06f,p.y+size*.92f},color,stroke);
        dl->AddLine({c.x,c.y-.17f*size},{c.x,c.y+.13f*size},color,stroke);
        dl->AddCircleFilled({c.x,c.y+.30f*size},stroke*.55f,color);
    }else if(type==Icon::Activity){
        for(int i=0;i<3;++i){const float n=i*size*.095f;
            dl->AddRect({p.x+size*.10f+n,p.y+size*.10f+n},
                {p.x+size*.76f+n,p.y+size*.76f+n},color,1.0f,0,stroke*.75f);}
    }else{
        dl->AddCircle(c,r,color,16,stroke);
        if(type==Icon::Error){
            dl->AddLine({c.x-r*.40f,c.y-r*.40f},{c.x+r*.40f,c.y+r*.40f},color,stroke);
            dl->AddLine({c.x+r*.40f,c.y-r*.40f},{c.x-r*.40f,c.y+r*.40f},color,stroke);
        }else if(type==Icon::Debug){
            dl->AddLine({c.x-r*.30f,c.y-r*.45f},{c.x-r*.78f,c.y},color,stroke);
            dl->AddLine({c.x-r*.78f,c.y},{c.x-r*.30f,c.y+r*.45f},color,stroke);
            dl->AddLine({c.x+r*.30f,c.y-r*.45f},{c.x+r*.78f,c.y},color,stroke);
            dl->AddLine({c.x+r*.78f,c.y},{c.x+r*.30f,c.y+r*.45f},color,stroke);
        }else if(type==Icon::Diagnostic){
            const ImVec2 wave[]={{c.x-r*.78f,c.y},{c.x-r*.36f,c.y},
                {c.x-r*.12f,c.y-r*.55f},{c.x+r*.12f,c.y+r*.55f},
                {c.x+r*.35f,c.y},{c.x+r*.78f,c.y}};
            dl->AddPolyline(wave,6,color,ImDrawFlags_None,stroke);
        }else{
            dl->AddCircleFilled({c.x,c.y-r*.48f},stroke*.52f,color);
            dl->AddLine({c.x,c.y-r*.12f},{c.x,c.y+r*.53f},color,stroke);
        }
    }
}
ImVec2 HudViewport{},HudOrigin{};
HelpyHudLayout::Rect CoordinatesBox(const HelpyImGuiTheme::Theme& theme,ImVec2 viewport){const auto label=HelpyHudLayout::CoordinateText(HelpyCoordinates::Label,HelpyFeatureSettings::Hud);const auto text=ImGui::CalcTextSize(label.c_str());return HelpyHudLayout::Coordinates(viewport.x,viewport.y,text.x+theme.X(24),text.y+theme.Y(16),HelpyFeatureSettings::Hud);}
HelpyHudLayout::Rect AwardBounds(const HelpyImGuiTheme::Theme& theme, float width, float height) {
    namespace A = AchievementToastTimeline;
    const float scale = std::min({theme.Scale(), width / (A::Width + 24), height / (A::Height + A::Margin * 2)});
    const float cardWidth = A::Width * scale, cardHeight = (A::Height + A::Margin) * scale;
    return {(width - cardWidth) * .5f, A::Top(height, scale, 0.f), cardWidth, cardHeight};
}
// Helpy's web browser: a host-owned tab beside the plugins, only while the setting is on.
constexpr char BrowserOwner[]="RuneSchema.Helpy",BrowserTabRoute[]="RuneSchema.Helpy.browser";
int32_t RS_PLUGIN_CALL DrawBrowserTab(void*,const RuneSchemaNavUiV1*){return HelpyWebPane::DrawBrowser();}
void SyncBrowser(){
    auto& theme=HelpyImGuiTheme::Current;
    const bool on=theme.webBrowser&&PluginRuntimeServices::ExternalDesktop&&!HelpyEnvironment::Server();
    HelpyBrowser::AdBlock(on&&theme.browserAdBlock);
    const auto blocker=HelpyBrowser::Current();
    HelpyWebPane::Browser({on,on&&theme.browserAdBlock&&blocker.State==HelpyBrowser::Blocker::Ready?blocker.Folder:std::filesystem::path{}});
    static bool registered=false;
    if(on==registered)return;
    if(on){
        static const RuneSchemaNavTabV1 tab{sizeof(RuneSchemaNavTabV1),BrowserTabRoute,"Browser","B",DrawBrowserTab,nullptr,
            "Watch videos and read guides while you play.",nullptr,0,
            "Web pages belong to their own sites; searches go to DuckDuckGo.\n"
            "Ad blocking uses uBlock Origin Lite by Raymond Hill and contributors (GPL-3.0), downloaded from github.com/uBlockOrigin/uBOL-home only when you turn it on. Helpy does not change it.\n"
            "The browser runs on Microsoft Edge WebView2 with its own profile, separate from plugin pages."};
        registered=HelpyPluginNavigation::Register(BrowserOwner,&tab)==RS_PLUGIN_OK;
    }else{
        HelpyPluginNavigation::Remove(BrowserOwner);registered=false;
        if(CurrentPluginRoute==BrowserTabRoute)CurrentPluginRoute.clear();
    }
}
void RenderBrowserSettings(){
    auto& theme=HelpyImGuiTheme::Current;
    const auto hint=[](const char* text){if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))HelpyImGuiTheme::Tooltip("%s",text);};
    ImGui::BeginDisabled(HelpyEnvironment::Server()||!PluginRuntimeServices::ExternalDesktop);
    if(HelpyImGuiTheme::Toggle("Web browser",&theme.webBrowser))HelpyImGuiTheme::SaveCurrent();
    hint("Adds a Browser tab beside your plugins for videos and guides while you play. It has its own profile, separate from plugin pages. Downloads, pop-ups without a click and site permission requests are blocked.");
    ImGui::BeginDisabled(!theme.webBrowser);
    if(HelpyImGuiTheme::Toggle("Block ads (uBlock Origin Lite)",&theme.browserAdBlock))HelpyImGuiTheme::SaveCurrent();
    hint("The first time you turn this on, Helpy downloads uBlock Origin Lite from its official GitHub release, checks it against the release's SHA-256 checksum and loads it into the browser only. Turning it off removes it from the browser.");
    if(theme.webBrowser&&theme.browserAdBlock){
        const auto blocker=HelpyBrowser::Current();const auto loaded=HelpyWebPane::BrowserExtensionStatus();
        if(!blocker.Message.empty())ImGui::TextWrapped("%s",blocker.Message.c_str());
        if(blocker.State==HelpyBrowser::Blocker::Ready&&!loaded.empty())ImGui::TextWrapped("%s",loaded.c_str());
        if(blocker.State==HelpyBrowser::Blocker::Ready||blocker.State==HelpyBrowser::Blocker::Failed)
            if(HelpyImGuiTheme::SoftButton(blocker.State==HelpyBrowser::Blocker::Ready?"Check for update":"Try again"))HelpyBrowser::CheckForUpdate();
    }
    if(theme.webBrowser&&!theme.browserAdBlock&&HelpyWebPane::BrowserExtensionFailed()){
        const auto status=HelpyWebPane::BrowserExtensionStatus();ImGui::TextWrapped("%s",status.c_str());
        if(HelpyImGuiTheme::SoftButton("Retry removal"))HelpyWebPane::RetryBrowserExtension();
    }
    ImGui::EndDisabled();ImGui::EndDisabled();
    if(HelpyEnvironment::Server())ImGui::TextWrapped("Dedicated servers don't have the web browser.");
}
RECT HudSurfaceBounds(int width,int height,bool map,bool coordinates,bool loading,bool diagnostics,bool award){
    float left=float(width),top=float(height),right=0,bottom=0;const auto& layout=HelpyFeatureSettings::Hud;
    const auto include=[&](HelpyHudLayout::Rect box){left=std::min(left,box.X);top=std::min(top,box.Y);right=std::max(right,box.X+box.W);bottom=std::max(bottom,box.Y+box.H);};
    if(map)include(HelpyHudLayout::Map(float(width),float(height),layout));
    if(coordinates)include(CoordinatesBox(HelpyImGuiTheme::Current,{float(width),float(height)}));
    if(loading){
        const auto startup=LoadingIndicator::FitStartup(float(width),float(height),HelpyImGuiTheme::Current.X(1),HelpyImGuiTheme::Current.fontScale);
        include(HelpyHudLayout::Place(float(width),float(height),std::max(768.f,std::ceil(startup.Width)+24.f),std::max(480.f,std::ceil(startup.Height)+24.f),layout.Loading));
    }
    if(diagnostics)include({0,0,float(width),float(height)});
    const auto card=AwardBounds(HelpyImGuiTheme::Current,float(width),float(height));
    if(award)include(card);
    const LONG w=std::clamp(LONG(std::ceil(right)-std::floor(left)),160L,LONG(HelpyOverlayFrames::MaxWidth)),h=std::clamp(LONG(std::ceil(bottom)-std::floor(top)),120L,LONG(HelpyOverlayFrames::MaxHeight));
    const LONG x=std::clamp(LONG(std::floor(left)),award?std::max(0L,LONG(std::ceil(card.X+card.W))-w):0L,std::max(0L,LONG(width)-w));
    const LONG y=std::clamp(LONG(std::floor(top)),award?std::max(0L,LONG(std::ceil(card.Y+card.H))-h):0L,std::max(0L,LONG(height)-h));
    return {x,y,x+w,y+h};
}
void RenderCoordinates(const HelpyImGuiTheme::Theme& t){
    if(!t.showCoordinates||HelpyCoordinates::Label.empty())return;
    const auto label=HelpyHudLayout::CoordinateText(HelpyCoordinates::Label,HelpyFeatureSettings::Hud);const auto text=ImGui::CalcTextSize(label.c_str());const ImVec2 padding{t.X(12),t.Y(8)};
    const auto viewport=HudViewport.x>0?HudViewport:MainSurfaceSize;const auto origin=HudViewport.x>0?HudOrigin:ImVec2{-MainSurfacePosition.x,-MainSurfacePosition.y};
    if(text.x+padding.x*4>viewport.x)return;const auto box=CoordinatesBox(t,viewport);const float scale=std::min(1.f,std::max(1.f,box.W-padding.x*2)/std::max(1.f,text.x));
    const ImVec2 start{box.X-origin.x,box.Y-origin.y},end{start.x+box.W,start.y+box.H};
    auto* draw=ImGui::GetForegroundDrawList();auto background=t.panelAlt;background.w=.94f;
    draw->AddRectFilled(start,end,ImGui::GetColorU32(background),t.X(t.childRounding));
    draw->AddText(ImGui::GetFont(),ImGui::GetFontSize()*scale,{start.x+(box.W-text.x*scale)/2,start.y+padding.y},ImGui::GetColorU32(t.text),label.c_str());
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::CoordinatesBounds={start.x,start.y,end.x,end.y};
#endif
}
void RenderDiagnosticToasts(const HelpyImGuiTheme::Theme& t,bool interactive=true){
    if(!t.diagnosticToastsEnabled||DiagnosticFeed.Empty())return;
    if(std::any_of(DiagnosticFeed.Visible().begin(),DiagnosticFeed.Visible().end(),[](const auto& notice){return DiagnosticToastPresentation::Format(notice).WorldMods;}))ModsPanel::UpdateServerComparison();
    float y=MainSurfacePosition.y+t.Y(12.0f);
    float right=MainSurfacePosition.x+MainSurfaceSize.x-t.X(12.0f);
    const float width=std::min(t.X(390.0f),std::max(t.X(220.0f),MainSurfaceSize.x-t.X(24.0f)));
    const float wrapWidth=std::max(t.X(110.0f),width-t.X(38.0f));
    const float gap=t.Y(7.0f);
    if(!interactive&&HelpyFeatureSettings::Hud.Custom){const auto viewport=HudViewport.x>0?HudViewport:MainSurfaceSize;const auto box=HelpyHudLayout::Place(viewport.x,viewport.y,width,t.Y(220),HelpyFeatureSettings::Hud.Notifications);right=box.X+box.W-HudOrigin.x;y=box.Y-HudOrigin.y;}
    size_t index=0;
    for(const auto& notice:DiagnosticFeed.Visible()){
        auto display=DiagnosticToastPresentation::Format(notice,ModsPanel::ServerComparison.Counts);
        if(display.WorldMods&&!interactive)display.Subtitle="Open Helpy to view Mods > Server comparison.";
        const bool serverMods=display.WorldMods;
        const auto color=display.Success?ImVec4(.35f,.8f,.48f,1):serverMods?(display.Alignment==ServerModVersions::Tone::Aligned?ImVec4(.35f,.8f,.48f,1):display.Alignment==ServerModVersions::Tone::Differences?t.warning:t.info):notice.Summary?t.accent:notice.Severity==LiveLog::Level::Error?t.error:
            notice.Severity==LiveLog::Level::Warning?t.warning:
            notice.Severity==LiveLog::Level::Diagnostic?t.accent:t.info;
        const float iconSize=t.Y(serverMods?24.0f:15.0f),padY=t.Y(10.0f),padX=t.X(16.0f);
        const float headerHeight=std::max(iconSize,ImGui::GetTextLineHeight());
        const float titleHeight=[&](){if(UiBoldFont)ImGui::PushFont(UiBoldFont);
            const float h=ImGui::CalcTextSize(display.Title.c_str(),nullptr,false,wrapWidth).y;
            if(UiBoldFont)ImGui::PopFont();return h;}();
        const float detailHeight=ImGui::CalcTextSize(display.Detail.c_str(),nullptr,false,wrapWidth).y;
        const float footerHeight=display.Subtitle.empty()?0.0f:ImGui::CalcTextSize(display.Subtitle.c_str(),nullptr,false,wrapWidth).y;
        const float height=padY+headerHeight+t.Y(6.0f)+titleHeight+t.Y(6.0f)+detailHeight+
            (footerHeight?t.Y(5.0f)+footerHeight:0.0f)+t.Y(14.0f);
        // The open Helpy panel must not put a partial toast under the taskbar.
        if(y+height>MainSurfacePosition.y+MainSurfaceSize.y-t.Y(10.0f))break;
        ImGui::SetNextWindowPos({right,y},ImGuiCond_Always,{1,0});
        ImGui::SetNextWindowSize({width,height},ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.96f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg,t.panelAlt);
        ImGui::PushStyleColor(ImGuiCol_Border,(serverMods||display.Success)?color:t.border);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,t.X(t.childRounding));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,t.X(1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{padX,padY});
        const std::string id="##runeschema-log-toast-"+std::to_string(index++);
        if(ImGui::Begin(id.c_str(),nullptr,ImGuiWindowFlags_NoDecoration|((serverMods&&interactive)?0:ImGuiWindowFlags_NoInputs)|
            ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoScrollbar)){
            const auto min=ImGui::GetWindowPos();
            const auto max=ImVec2(min.x+width,min.y+height);
            auto* dl=ImGui::GetWindowDrawList();
            dl->AddRectFilled({min.x+t.X(3),min.y+t.Y(8)},
                {min.x+t.X(7),max.y-t.Y(8)},ImGui::GetColorU32(color),t.X(2));
            const ImVec2 anchor{min.x+padX+t.X(5.0f),min.y+padY};
            if(serverMods&&BrandTexture){dl->AddImage(ImTextureRef(BrandTexture),anchor,{anchor.x+iconSize,anchor.y+iconSize});if(BrandAccentTexture)dl->AddImage(ImTextureRef(BrandAccentTexture),anchor,{anchor.x+iconSize,anchor.y+iconSize},{0,0},{1,1},ImGui::GetColorU32(t.accent));}
            else RenderDiagnosticIcon(dl,anchor,iconSize,ImGui::GetColorU32(color),display.Type);
            dl->AddText({anchor.x+iconSize+t.X(8.0f),anchor.y},ImGui::GetColorU32(t.textDisabled),"RuneSchema");
            std::string level=notice.Summary?"ACTIVITY":display.Level;
            if(notice.Repetitions>1&&!notice.Summary&&!(notice.BlueprintBatch&&notice.BatchCount>1))
                level+="  x"+std::to_string(notice.Repetitions);
            const auto labelSize=ImGui::CalcTextSize(level.c_str());
            dl->AddText({max.x-padX-labelSize.x,min.y+padY},ImGui::GetColorU32(color),level.c_str());
            ImGui::SetCursorScreenPos({anchor.x,anchor.y+headerHeight+t.Y(6.0f)});
            if(UiBoldFont)ImGui::PushFont(UiBoldFont);
            ImGui::PushTextWrapPos(padX+t.X(5.0f)+wrapWidth);
            ImGui::TextUnformatted(display.Title.c_str());
            ImGui::PopTextWrapPos();
            if(UiBoldFont)ImGui::PopFont();
            ImGui::SetCursorScreenPos({anchor.x,anchor.y+headerHeight+t.Y(6.0f)+titleHeight+t.Y(6.0f)});
            ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);
            ImGui::PushTextWrapPos(padX+t.X(5.0f)+wrapWidth);
            ImGui::TextUnformatted(display.Detail.c_str());
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::DiagnosticToastBounds={min.x,min.y,max.x,max.y};HelpyPreviewHooks::DiagnosticToastDetail=HelpyPreviewHooks::LastRect();
#endif
            ImGui::PopTextWrapPos();
            if(footerHeight){
                ImGui::SetCursorScreenPos({anchor.x,anchor.y+headerHeight+t.Y(6.0f)+titleHeight+
                    t.Y(6.0f)+detailHeight+t.Y(5.0f)});
                ImGui::PushTextWrapPos(padX+t.X(5.0f)+wrapWidth);
                ImGui::TextUnformatted(display.Subtitle.c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::PopStyleColor();
            if(serverMods&&interactive){ImGui::SetCursorScreenPos(min);if(ImGui::InvisibleButton("View server mods",{width,height})){SplashEntered=true;CurrentPage=Page::Mods;ModsPanel::Tab=1;}
#if defined(HELPY_PREVIEW)
                HelpyPreviewHooks::WorldModsNotice=HelpyPreviewHooks::LastRect();
#endif
            }
        }
        ImGui::End();ImGui::PopStyleVar(3);ImGui::PopStyleColor(2);
        y+=height+gap;
    }
}
const char* PageTitle(Page page) {
    return HelpyNavigation::Title(HelpyNavigation::Parent(page));
}
constexpr HelpyImGuiTheme::Icon PageIcon(Page page) {
    using I=HelpyImGuiTheme::Icon;switch(page){case Page::Home:return I::Building;case Page::Items:return I::Players;case Page::Spawns:return I::Resource;
    case Page::Creation:case Page::Recipes:return I::Lab;case Page::Map:return I::Map;case Page::Mods:return I::Package;case Page::ModMenu2:return I::Code;
    case Page::Notifications:return I::Bell;case Page::Profile:return I::Appearance;case Page::SaveRecovery:return I::Export;case Page::Authoring:case Page::SaveEditor:return I::Authoring;case Page::Tools:return I::Tools;case Page::Settings:return I::Settings;case Page::LiveLog:return I::LiveLog;case Page::DedicatedServer:return I::Server;default:return I::Info;}
}
static_assert([]{
    const auto& pages=HelpyNavigation::SidebarPages;
    for(size_t i=0;i<pages.size();++i){
        if(pages[i]!=Page::Profile&&PageIcon(pages[i])==PageIcon(Page::Profile))return false;
        for(size_t j=0;j<i;++j)if(PageIcon(pages[i])==PageIcon(pages[j]))return false;
    }return true;
}(),"Every navigation destination must have a distinct icon");
void OpenSidebarPage(Page page,const HelpyImGuiTheme::Theme& t) {
    CurrentPluginRoute.clear();
    Sidebar.Navigate();
    const auto target=page==Page::Items?LastPlayersPage:page==Page::Map?LastWorldPage:page==Page::Tools?LastToolsPage:page;
    CurrentPage=HelpyNavigation::Available(target,t.workspaces,HelpyEnvironment::Server())?target:page;
}
bool NavItem(Page page,const HelpyImGuiTheme::Theme& t,const std::vector<int>& sidebarDefaults,bool reveal) {
    const bool active=CurrentPluginRoute.empty()&&HelpyNavigation::Parent(CurrentPage)==page;ImGui::PushID(static_cast<int>(page));
    const float w=ImGui::GetContentRegionAvail().x;const bool compact=w<t.X(120.0f);
    const float textWidth=std::max(1.0f,w-t.X(46.0f));
    const auto textSize=compact?ImVec2{}:ImGui::CalcTextSize(PageTitle(page),nullptr,false,textWidth);
    const float h=std::max(t.Y(t.navigationItemHeight),textSize.y+t.Y(18.0f));
    const auto at=ImGui::GetCursorScreenPos();
    const bool hovered=ImGui::IsWindowHovered()&&ImGui::IsMouseHoveringRect(at,{at.x+w,at.y+h});
    const auto id=ImGui::GetID("hover");auto* storage=ImGui::GetStateStorage();
    const float hover=HelpyUiMotion::Hover(storage->GetFloat(id),hovered,ImGui::GetIO().DeltaTime,ClientAreaAnimations!=FALSE);storage->SetFloat(id,hover);
    const auto background=active?t.navigationActive:ImLerp(t.navigation,t.navigationHover,hover);
    ImGui::GetWindowDrawList()->AddRectFilled(at,{at.x+w,at.y+h},ImGui::GetColorU32(background),t.X(6));
    ImGui::PushStyleColor(ImGuiCol_Header,{0,0,0,0});ImGui::PushStyleColor(ImGuiCol_HeaderHovered,{0,0,0,0});ImGui::PushStyleColor(ImGuiCol_HeaderActive,{0,0,0,0});
    const bool clicked=ImGui::Selectable("##nav",active,ImGuiSelectableFlags_None,ImVec2(w,h));
    if(active&&reveal&&!ImGui::IsItemVisible())ImGui::SetScrollHereY(.5f);
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::Navigation[PageTitle(page)]=HelpyPreviewHooks::LastRect();
#endif
    const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();const float icon=t.Y(t.navigationIconSize);
    if(active){
        const ImVec2 mark{at.x,at.y+t.Y(10)},end{at.x+t.X(2),at.y+h-t.Y(10)};
        ImGui::GetWindowDrawList()->AddRectFilled(mark,end,ImGui::GetColorU32(t.accent),t.X(1));
#if defined(HELPY_PREVIEW)
        if(mark.x<ImGui::GetWindowDrawList()->GetClipRectMin().x||end.x>ImGui::GetWindowDrawList()->GetClipRectMax().x)throw std::runtime_error("Navigation selection marker is clipped");
#endif
    }
    const ImVec2 iconAt{compact?(a.x+b.x)*.5f:a.x+t.X(18),(a.y+b.y)*.5f};
    bool portrait=false;if(page==Page::Profile){const auto id=RuneSchemaProfile::Id();portrait=PlayerPortraitPicker::DrawCached(PlayerPortraitPicker::Choices.Get(id),{iconAt.x-icon*.5f,iconAt.y-icon*.5f},{iconAt.x+icon*.5f,iconAt.y+icon*.5f});}
    if(!portrait&&page==Page::Profile){ImGui::GetWindowDrawList()->AddCircle(iconAt,icon*.48f,ImGui::GetColorU32(t.accent),0,t.X(1));PortraitArt::Draw(0,{iconAt.x-icon*.32f,iconAt.y-icon*.32f},{iconAt.x+icon*.32f,iconAt.y+icon*.32f},ImGui::GetColorU32(t.accent));portrait=true;}
    if(!portrait)HelpyImGuiTheme::DrawIcon(PageIcon(page),iconAt,icon,active?t.accentHover:t.icon);
    const auto unread=page==Page::Notifications?NotificationsPanel::Inbox.Unread():size_t{};
    if(unread){const ImVec2 dot{b.x-t.X(8),a.y+t.Y(8)};ImGui::GetWindowDrawList()->AddCircleFilled(dot,t.X(3),ImGui::GetColorU32(t.accent));}
    if(!compact)ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(a.x+t.X(36.0f),a.y+(h-textSize.y)*.5f),ImGui::GetColorU32(active?t.text:t.textDisabled),PageTitle(page),nullptr,textWidth);
    else if(ImGui::IsItemHovered()||ImGui::IsItemFocused())PS::HelpyImGuiTheme::Tooltip("%s",PageTitle(page));
    NavigationOrder::Drag(HelpyNavigationOrder::SidebarSurface,page,sidebarDefaults,PageTitle(page));
    ImGui::PopStyleColor(3);ImGui::PopID();
    if(clicked){
        if(page==Page::BugReport){if(!BugReportPanel::Open())CurrentPage=Page::BugReport;return true;}
        OpenSidebarPage(page,t);
    }return clicked;
}

// Plugin pages: Helpy (Home and a page menu) on the left, the plugin tabs centred, and an "i" on the
// right whose tooltip shows each plugin's legal notice. A page with its own left navigation (the
// wiki) keeps its full width, and the player can always get back into Helpy.
void RenderPluginTopNavigation(const HelpyImGuiTheme::Theme& t,const std::vector<HelpyPluginNavigation::Tab>& tabs){
    ImGui::PushID("plugin-top-navigation");
    auto* draw=ImGui::GetWindowDrawList();
    const float icon=t.Y(18.0f),spacing=ImGui::GetStyle().ItemSpacing.x,height=std::max(icon,ImGui::GetTextLineHeight())+t.Y(10);
    const auto row=ImGui::GetCursorScreenPos();const float avail=ImGui::GetContentRegionAvail().x;
    const auto width=[&](const char* label){return t.X(8)+icon+t.X(6)+ImGui::CalcTextSize(label).x+t.X(10);};
    const auto item=[&](const char* id,float x,const char* label,bool active,const auto& drawIcon)->bool{
        const ImVec2 at{x,row.y},size{width(label),height},end{at.x+size.x,at.y+size.y};
        const bool hovered=ImGui::IsWindowHovered()&&ImGui::IsMouseHoveringRect(at,end);
        draw->AddRectFilled(at,end,ImGui::GetColorU32(active?t.navigationActive:hovered?t.navigationHover:t.navigation),t.X(6));
        ImGui::SetCursorScreenPos(at);ImGui::PushID(id);
        ImGui::PushStyleColor(ImGuiCol_Header,{0,0,0,0});ImGui::PushStyleColor(ImGuiCol_HeaderHovered,{0,0,0,0});ImGui::PushStyleColor(ImGuiCol_HeaderActive,{0,0,0,0});
        const bool clicked=ImGui::Selectable("##top-nav",active,ImGuiSelectableFlags_None,size);
        ImGui::PopStyleColor(3);ImGui::PopID();
        drawIcon(ImVec2{at.x+t.X(8)+icon*.5f,at.y+size.y*.5f},active?t.accentHover:t.icon);
        draw->AddText({at.x+t.X(8)+icon+t.X(6),at.y+(size.y-ImGui::GetTextLineHeight())*.5f},ImGui::GetColorU32(active?t.text:t.textDisabled),label);
        return clicked;
    };
    // Left: Helpy's Home, and every Helpy page in the player's order.
    float x=row.x;
    if(item("helpy-home",x,"Helpy",false,[&](ImVec2 c,const ImVec4& color){HelpyImGuiTheme::DrawIcon(PageIcon(Page::Home),c,icon,color);}))OpenSidebarPage(Page::Home,t);
    x+=width("Helpy")+t.X(2);
    if(item("helpy-pages",x,"Pages",ImGui::IsPopupOpen("##helpy-pages"),[&](ImVec2 c,const ImVec4& color){
        draw->AddTriangleFilled({c.x-icon*.3f,c.y-icon*.15f},{c.x+icon*.3f,c.y-icon*.15f},{c.x,c.y+icon*.22f},ImGui::GetColorU32(color));}))
        ImGui::OpenPopup("##helpy-pages");
    const float left=x+width("Pages")+spacing;
    if(ImGui::BeginPopup("##helpy-pages")){
        const auto defaults=HelpyNavigationOrder::SidebarDefaults();
        for(int id:HelpyNavigationOrder::Ordered(HelpyNavigationOrder::SidebarSurface,defaults)){
            if(id==HelpyNavigationOrder::SidebarDivider){ImGui::Separator();continue;}
            const auto page=static_cast<Page>(id);
            if(!HelpyNavigation::Available(page,t.workspaces,HelpyEnvironment::Server()))continue;
            if(ImGui::MenuItem(PageTitle(page))){
                if(page==Page::BugReport){if(!BugReportPanel::Open()){CurrentPage=Page::BugReport;CurrentPluginRoute.clear();}}
                else OpenSidebarPage(page,t);
            }
        }
        ImGui::EndPopup();
    }
    // Right: the legal notices of every plugin that has one.
    const bool legal=std::any_of(tabs.begin(),tabs.end(),[](const auto& tab){return !tab.Legal.empty();});
    const float right=row.x+avail-(legal?height:0.f);
    if(legal){
        const ImVec2 at{right,row.y},end{right+height,row.y+height},center{at.x+height*.5f,at.y+height*.5f};
        ImGui::SetCursorScreenPos(at);ImGui::InvisibleButton("##legal",{height,height});
        const bool hovered=ImGui::IsItemHovered();
        draw->AddCircle(center,icon*.5f,ImGui::GetColorU32(hovered?t.accentHover:t.icon),20,std::max(1.f,t.Y(1.5f)));
        const auto mark=ImGui::CalcTextSize("i");
        draw->AddText({center.x-mark.x*.5f,center.y-mark.y*.5f},ImGui::GetColorU32(hovered?t.text:t.textDisabled),"i");
        if(hovered){
            HelpyImGuiTheme::BeginDetailsTooltip(at,end,420.0f);bool first=true;
            for(const auto& tab:tabs){
                if(tab.Legal.empty())continue;
                if(!first)ImGui::Separator();first=false;
                ImGui::TextColored(t.text,"%s",tab.Title.c_str());
                HelpyImGuiTheme::DetailsTextUnformatted(tab.Legal.c_str());
            }
            HelpyImGuiTheme::EndDetailsTooltip();
        }
    }
    // Centre: the plugin tabs, kept clear of Helpy on the left and the "i" on the right.
    float total=0;for(const auto& tab:tabs)total+=width(tab.Title.c_str())+spacing;
    if(!tabs.empty())total-=spacing;
    float tabX=std::max(left,row.x+(avail-total)*.5f);
    if(tabX+total>right-spacing)tabX=std::max(left,right-spacing-total);
    for(const auto& tab:tabs){
        if(item(tab.Route.c_str(),tabX,tab.Title.c_str(),CurrentPluginRoute==tab.Route,[&](ImVec2 center,const ImVec4& color){HelpyPluginIcons::Draw(draw,tab,center,icon,color);}))
            CurrentPluginRoute=tab.Route;
        tabX+=width(tab.Title.c_str())+spacing;
    }
    ImGui::SetCursorScreenPos({row.x,row.y+height});ImGui::Dummy({std::max(1.f,avail),ImGui::GetStyle().ItemSpacing.y*.5f});
    ImGui::Separator();ImGui::PopID();
}

void RenderWorkspaceTabs(const HelpyImGuiTheme::Theme& t,bool arriving){
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::WorkspaceTabs.clear();
#endif
    const auto parent=HelpyNavigation::Parent(CurrentPage);
    if(parent!=Page::Items&&parent!=Page::Map&&parent!=Page::Tools&&parent!=Page::Profile&&parent!=Page::Mods)return;
    // Route-backed tabs change immediately and wrap on narrow windows. There
    // is no second, deferred ImGui selection that can dispatch an old editor.
    const float width=ImGui::GetContentRegionAvail().x;
    float used=0;ImGui::PushID(parent==Page::Profile?"profile-workflows":parent==Page::Items?"players-workflows":parent==Page::Tools?"tools-workflows":parent==Page::Mods?"mods-workflows":"world-workflows");
    const auto tab=[&](Page page){
        if(!HelpyNavigation::Available(page,t.workspaces,HelpyEnvironment::Server()))return;
        const auto label=HelpyNavigation::TabTitle(page);
        bool down=false;
        const bool map=page==Page::Map&&!DetachedWorkspaces[0];
        const bool clicked=HelpyMenu::Tab(label,CurrentPage==page,used,width,map?&down:nullptr,arriving);
        if(down){
            MapPanel::FocusCanvas=true;
            CurrentPage=page;
        }
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::WorkspaceTabs[label]=HelpyPreviewHooks::LastRect();
        HelpyPreviewHooks::MenuFocus[std::string("workspace/")+label]={ImGui::GetItemID(),ImGui::GetCurrentWindow()->ID};
#endif
        if(parent==Page::Items)NavigationOrder::Drag("players-tabs",page,HelpyNavigation::PlayerTabs,label);
        else if(parent==Page::Map)NavigationOrder::Drag("world-tabs",page,HelpyNavigation::WorldTabs,label);
        else if(parent==Page::Tools)NavigationOrder::Drag("tools-tabs",page,HelpyNavigation::ToolTabs,label);
        else if(parent==Page::Mods)NavigationOrder::Drag("mods-tabs",page,HelpyNavigation::ModTabs,label);
        if(clicked)CurrentPage=page;
    };
    if(parent==Page::Items)for(auto page:NavigationOrder::Pages("players-tabs",HelpyNavigation::PlayerTabs))tab(page);
    else if(parent==Page::Map)for(auto page:NavigationOrder::Pages("world-tabs",HelpyNavigation::WorldTabs))tab(page);
    else if(parent==Page::Profile)for(auto page:HelpyNavigation::ProfileTabs)tab(page);
    else if(parent==Page::Mods)for(auto page:NavigationOrder::Pages("mods-tabs",HelpyNavigation::ModTabs))tab(page);
    else for(auto page:NavigationOrder::Pages("tools-tabs",HelpyNavigation::ToolTabs))tab(page);
    if(parent==Page::Items&&NotificationsPanel::Inbox.VanillaPending()){
        const char* label="i  Game cache update";if(used+ImGui::CalcTextSize(label).x+t.X(28)<width)ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton(label))NotificationsPanel::VanillaPrompt=true;
        if(ImGui::IsItemHovered()||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip("Dragonwilds changed. Resync vanilla items and pictures while keeping your current cache available.");
    }
    ImGui::PopID();ImGui::Separator();
    if(parent==Page::Items)LastPlayersPage=CurrentPage;else if(parent==Page::Map)LastWorldPage=CurrentPage;else if(parent==Page::Tools)LastToolsPage=CurrentPage;
}

bool ReadBrandPixels(const char* asset,UINT& width,UINT& height,std::vector<unsigned char>& pixels){
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICFormatConverter> converter;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))))return false;
    ComPtr<IWICStream> bundled;
    auto opened=factory->CreateDecoderFromFilename(HelpyPaths::Asset(asset).c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder);
    const auto bundledId=std::string_view(asset)=="nexus.png"?IDR_NEXUS_ICON:std::string_view(asset)=="loading-ring.png"?IDR_LOADING_WHEEL:
        std::string_view(asset)=="Scorned-Art.png"?IDR_SCORNED_ART:0;
    if(FAILED(opened)&&bundledId){
        const auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(bundledId),RT_RCDATA);
        const auto loaded=resource?LoadResource(nullptr,resource):nullptr;const auto size=resource?SizeofResource(nullptr,resource):0;
        auto* data=loaded?static_cast<BYTE*>(LockResource(loaded)):nullptr;
        if(data&&size&&size<1024*1024&&SUCCEEDED(factory->CreateStream(&bundled))&&SUCCEEDED(bundled->InitializeFromMemory(data,size)))
            opened=factory->CreateDecoderFromStream(bundled.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder);
    }
    if(FAILED(opened)||FAILED(decoder->GetFrame(0,&frame))||FAILED(factory->CreateFormatConverter(&converter))||
       FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return false;
    if(FAILED(converter->GetSize(&width,&height))||!width||!height||width>4096||height>4096)return false;
    pixels.resize(width*height*4);
    return SUCCEEDED(converter->CopyPixels(nullptr,width*4,static_cast<UINT>(pixels.size()),pixels.data()));
}
ID3D11ShaderResourceView* UploadBrandPixels(ID3D11Device* device,UINT width,UINT height,const std::vector<unsigned char>& pixels){
    using Microsoft::WRL::ComPtr;
    if(pixels.size()!=static_cast<size_t>(width)*height*4)return nullptr;
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=1;desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{pixels.data(),width*4,0};ComPtr<ID3D11Texture2D> texture;
    ID3D11ShaderResourceView* view=nullptr;
    if(SUCCEEDED(device->CreateTexture2D(&desc,&data,&texture)))device->CreateShaderResourceView(texture.Get(),nullptr,&view);
    return view;
}
ID3D11ShaderResourceView* LoadBrand(ID3D11Device* device,const char* asset="RuneSchema.png",bool monochrome=false,int logoLayer=0,bool darkForeground=false) {
    UINT width=0,height=0;std::vector<unsigned char> pixels;if(!ReadBrandPixels(asset,width,height,pixels))return nullptr;
    if(monochrome)for(size_t index=0;index<pixels.size();index+=4)HelpyBranding::MonochromeMask(pixels.data()+index,darkForeground);
    if(logoLayer)for(size_t index=0;index<pixels.size();index+=4)HelpyBranding::LogoLayer(pixels.data()+index,static_cast<unsigned>(index/4%width),width,logoLayer==2);
    return UploadBrandPixels(device,width,height,pixels);
}
HelpyDiagnosticOverlay::StartupPng ReadStartupPng(const char* asset,bool game=false){
    HelpyDiagnosticOverlay::StartupPng result;
    UINT width=0,height=0;
    std::vector<unsigned char> pixels;
    if(!ReadBrandPixels(asset,width,height,pixels))return result;
    using G=HelpyBranding::GameWordmark;
    const int left=game?int(width*G::Left):0,top=game?int(height*G::Top):0;
    const int sourceWidth=game?std::max(1,int(width*(G::Right-G::Left))):int(width);
    const int sourceHeight=game?std::max(1,int(height*(G::Bottom-G::Top))):int(height);
    const float scale=std::min({1.f,1024.f/sourceWidth,512.f/sourceHeight});
    result.Width=std::max(1,int(sourceWidth*scale));result.Height=std::max(1,int(sourceHeight*scale));
    result.Pixels.resize(size_t(result.Width)*result.Height*4);
    for(UINT y=0;y<result.Height;++y)for(UINT x=0;x<result.Width;++x){
        const auto from=(size_t(top+y*sourceHeight/result.Height)*width+left+x*sourceWidth/result.Width)*4;
        std::memcpy(result.Pixels.data()+(size_t(y)*result.Width+x)*4,pixels.data()+from,4);
    }
    return result;
}

void LoadBrandTextures(ID3D11Device* device) {
    if(!StartupOverlay.HasStartupLogos())StartupOverlay.StartupLogos(ReadStartupPng("RuneSchema.png"),ReadStartupPng("dragonwilds.png",true),ReadStartupPng("loading-ring.png"));
    const auto vortex=HelpyModManager::FindVortex();RuntimeDetailsPanel::VortexInstalled=!vortex.empty();
    if(!vortex.empty()){
        HICON icon{};if(ExtractIconExW(vortex.c_str(),0,nullptr,&icon,1)&&icon){
            using Microsoft::WRL::ComPtr;ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmap> bitmap;ComPtr<IWICFormatConverter> converter;
            if(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->CreateBitmapFromHICON(icon,&bitmap))&&SUCCEEDED(factory->CreateFormatConverter(&converter))&&SUCCEEDED(converter->Initialize(bitmap.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))){
                UINT width=0,height=0;if(SUCCEEDED(converter->GetSize(&width,&height))&&width&&height&&width<=256&&height<=256){std::vector<unsigned char> pixels(size_t(width)*height*4);if(SUCCEEDED(converter->CopyPixels(nullptr,width*4,static_cast<UINT>(pixels.size()),pixels.data())))RuntimeDetailsPanel::ModManagerIcon=ImTextureRef(UploadBrandPixels(device,width,height,pixels));}
            }DestroyIcon(icon);
        }
    }
    HelpyBackgrounds::Decode=[](const std::filesystem::path& file){
        HelpyBackgrounds::Pixels result;
        const auto initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        struct ComLifetime{bool Active;~ComLifetime(){if(Active)CoUninitialize();}} com{SUCCEEDED(initialized)};
        try{
            const auto fileAttributes=GetFileAttributesW(file.c_str()),folderAttributes=GetFileAttributesW(file.parent_path().c_str());
            if(fileAttributes==INVALID_FILE_ATTRIBUTES||folderAttributes==INVALID_FILE_ATTRIBUTES||(fileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||(folderAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!std::filesystem::is_regular_file(file)||std::filesystem::file_size(file)>20*1024*1024)throw std::runtime_error("Background is missing, linked, or larger than 20 MiB.");
            using Microsoft::WRL::ComPtr;ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICFormatConverter> converter;
            if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||FAILED(factory->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder))||FAILED(decoder->GetFrame(0,&frame))||FAILED(factory->CreateFormatConverter(&converter))||FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))||FAILED(converter->GetSize(&result.Width,&result.Height)))throw std::runtime_error("Background could not be decoded. Use PNG, JPG or BMP.");
            if(!result.Width||!result.Height||result.Width>4096||result.Height>4096)throw std::runtime_error("Background dimensions must be at most 4096 x 4096.");
            result.Data.resize(static_cast<size_t>(result.Width)*result.Height*4);
            if(FAILED(converter->CopyPixels(nullptr,result.Width*4,static_cast<UINT>(result.Data.size()),result.Data.data())))throw std::runtime_error("Background image pixels could not be read.");
        }catch(const std::exception& error){result.Data.clear();result.Error=error.what();}return result;
    };
    HelpyBackgrounds::Upload=[device](const HelpyBackgrounds::Pixels& pixels){return UploadBrandPixels(device,pixels.Width,pixels.Height,pixels.Data);};
    GameBrandTexture=LoadBrand(device,"dragonwilds.png");
    HomeBannerTexture=LoadBrand(device,"home-banner.png");
    MapPanel::LoadScornedArtwork=[device,attempted=false]() mutable{
        if(!attempted){attempted=true;ScornedReferenceTexture=LoadBrand(device,"Scorned-Art.png");}
        return ImTextureRef(ScornedReferenceTexture);
    };
    const std::array detailAssets{"github-details.png","nexus-details.png","curseforge-details.png"};
    for(size_t i=0;i<detailAssets.size();++i){auto& image=HomeDetailImages[i];std::vector<unsigned char> pixels;
        if(ReadBrandPixels(detailAssets[i],image.Width,image.Height,pixels))image.Texture=UploadBrandPixels(device,image.Width,image.Height,pixels);
    }
    for(size_t i=0;i<HomeLinks.size();++i){
        if(i!=1){UINT width=0,height=0;std::vector<unsigned char> pixels;if(ReadBrandPixels(HomeLinks[i].Asset,width,height,pixels)){for(size_t p=0;p<pixels.size();p+=4)HelpyBranding::MonochromeMask(pixels.data()+p);HelpyBranding::NormalizeMark(width,height,pixels);HomeLinkTextures[i]=UploadBrandPixels(device,width,height,pixels);}continue;}
        UINT width=0,height=0;std::vector<unsigned char> pixels;
        if(ReadBrandPixels(HomeLinks[i].Asset,width,height,pixels)){
            // Normalize the combined silhouette once so the white and orange
            // layers remain aligned after padding is removed.
            for(size_t p=0;p<pixels.size();p+=4)if(std::max({pixels[p],pixels[p+1],pixels[p+2]})<12)pixels[p+3]=0;
            HelpyBranding::NormalizeMark(width,height,pixels);
            auto accent=pixels;for(size_t p=0;p<pixels.size();p+=4){HelpyBranding::CommunityLayer(pixels.data()+p,false);HelpyBranding::CommunityLayer(accent.data()+p,true);}
            HomeLinkTextures[i]=UploadBrandPixels(device,width,height,pixels);HomeNexusAccentTexture=UploadBrandPixels(device,width,height,accent);
        }
    }
    RuntimeDetailsPanel::GameLogo=ImTextureRef(GameBrandTexture);
    LoadingRingTexture=LoadBrand(device,"loading-ring.png",true);HelpyLoadingIndicator::Texture=ImTextureRef(LoadingRingTexture);
    BrandTexture=LoadBrand(device,"RuneSchema.png",false,1);
    BrandAccentTexture=LoadBrand(device,"RuneSchema.png",false,2);
    if(!BrandTexture||!BrandAccentTexture){
        if(BrandTexture){BrandTexture->Release();BrandTexture=nullptr;}
        if(BrandAccentTexture){BrandAccentTexture->Release();BrandAccentTexture=nullptr;}
        BrandTexture=LoadBrand(device);
    }
    UINT logoWidth=0,logoHeight=0;std::vector<unsigned char> logoPixels;
    if(ReadBrandPixels("RuneSchema.png",logoWidth,logoHeight,logoPixels)){
        auto parts=HelpySplash::SplitLogo(logoPixels,static_cast<int>(logoWidth),static_cast<int>(logoHeight));
        for(size_t i=0;i<parts.size();++i){auto& p=parts[i];if(!p.Width||!p.Height)continue;
            // Center keeps the neutral R edging; its gold uses the existing
            // theme-tinted accent texture. Brackets keep their original colors.
            if(i==1)for(size_t pixel=0;pixel<p.Pixels.size();pixel+=4)HelpyBranding::LogoLayer(p.Pixels.data()+pixel,p.X+static_cast<unsigned>(pixel/4%p.Width),logoWidth,false);
            SplashSprites[i].Texture=UploadBrandPixels(device,p.Width,p.Height,p.Pixels);
            SplashSprites[i].Bounds={float(p.X)/logoWidth,float(p.Y)/logoHeight,float(p.X+p.Width)/logoWidth,float(p.Y+p.Height)/logoHeight};
        }
    }
    SteamTexture=LoadBrand(device,"steam.png",true);
    // Render the supplied black-on-white mark as an accent-tinted upload
    // mask, not a white rectangle. The original PNG is kept byte-for-byte.
    EpicTexture=LoadBrand(device,"epic.png",true,0,true);
    XboxTexture=LoadBrand(device,"xbox.png",true);
    SaveEditorPanel::SteamIcon=ImTextureRef(SteamTexture);SaveEditorPanel::EpicIcon=ImTextureRef(EpicTexture);SaveEditorPanel::XboxIcon=ImTextureRef(XboxTexture);
    PartyMemberView::SteamIcon=ImTextureRef(SteamTexture);PartyMemberView::EpicIcon=ImTextureRef(EpicTexture);PartyMemberView::XboxIcon=ImTextureRef(XboxTexture);
    ItemGridPicker::ModLogo=ImTextureRef(BrandTexture);ItemGridPicker::ModLogoAccent=ImTextureRef(BrandAccentTexture);
}
void ReleaseBrandTextures(bool shutdownBackgrounds=true) {
    MapPanel::LoadScornedArtwork={};MapPanel::ReleaseAreaImages();
    if(ScornedReferenceTexture){ScornedReferenceTexture->Release();ScornedReferenceTexture=nullptr;}
    if(RuntimeDetailsPanel::ModManagerIcon.GetTexID()){reinterpret_cast<ID3D11ShaderResourceView*>(RuntimeDetailsPanel::ModManagerIcon.GetTexID())->Release();RuntimeDetailsPanel::ModManagerIcon={};}
    SourceBanners::Shutdown();
    PlayerPortraitPicker::ReleaseTextures();PartyMemberView::SteamIcon={};PartyMemberView::EpicIcon={};PartyMemberView::XboxIcon={};
    if(shutdownBackgrounds)HelpyBackgrounds::Shutdown();
    for(auto& image:HomeDetailImages){if(image.Texture)image.Texture->Release();image={};}
    for(auto*& texture:HomeLinkTextures)if(texture){texture->Release();texture=nullptr;}
    if(HomeNexusAccentTexture){HomeNexusAccentTexture->Release();HomeNexusAccentTexture=nullptr;}
    for(auto& part:SplashSprites){if(part.Texture)part.Texture->Release();part={};}
    ItemGridPicker::ModLogo={};ItemGridPicker::ModLogoAccent={};HelpyLoadingIndicator::Texture={};RuntimeDetailsPanel::GameLogo={};
    for(auto** view:{&BrandTexture,&BrandAccentTexture,&GameBrandTexture,&LoadingRingTexture,&HomeBannerTexture,&SteamTexture,&EpicTexture,&XboxTexture})if(*view){(*view)->Release();*view=nullptr;}
}
void DrawThemedLogo(ImDrawList* draw,ImVec2 a,ImVec2 b,const HelpyImGuiTheme::Theme& theme,float opacity=1){
    if(!BrandTexture){
        const char* text="{ R }";const float size=std::max(12.f,std::min((b.y-a.y)*.45f,(b.x-a.x)*.3f));
        const auto extent=ImGui::GetFont()->CalcTextSizeA(size,FLT_MAX,0,text);auto color=theme.accent;color.w=opacity;
        draw->AddText(ImGui::GetFont(),size,{(a.x+b.x-extent.x)*.5f,(a.y+b.y-extent.y)*.5f},ImGui::GetColorU32(color),text);return;
    }
    if(BrandTexture)draw->AddImage(ImTextureRef(BrandTexture),a,b,{0,0},{1,1},ImGui::GetColorU32(ImVec4(1,1,1,opacity)));
    if(BrandAccentTexture){auto tint=theme.accent;tint.w=opacity;draw->AddImage(ImTextureRef(BrandAccentTexture),a,b,{0,0},{1,1},ImGui::GetColorU32(tint));}
}
void RenderGamerPoints(const HelpyImGuiTheme::Theme& theme) {
    const auto* unlock = AchievementOverlay.Current();
    const auto& frame = AchievementOverlay.Frame();
    if (!unlock || !frame.Visible || frame.Alpha <= 0) return;

    const auto bounds = AwardBounds(theme, HudViewport.x, HudViewport.y);
    const float scale = bounds.W / AchievementToastTimeline::Width;
    const float x = bounds.X - HudOrigin.x;
    const float y = bounds.Y - HudOrigin.y + bounds.H * frame.Offset;
    const ImVec2 a{x, y}, b{x + bounds.W, y + AchievementToastTimeline::Height * scale};
    auto* draw = ImGui::GetForegroundDrawList();
    const auto color = [&](ImVec4 value, float opacity = 1.f) {
        value.w = frame.Alpha * opacity;
        return ImGui::GetColorU32(value);
    };
    const float rounding = 11 * scale;
    draw->AddRectFilled({a.x + 2 * scale, a.y + 4 * scale}, {b.x + 2 * scale, b.y + 4 * scale},
        color({0,0,0,1}, .55f), rounding);
    draw->AddRectFilled(a, b, color(theme.panelAlt, .98f), rounding);
    draw->AddRect(a, b, color(theme.accent, .68f), rounding);

    auto* regular = ImGui::GetFont();
    auto* bold = UiBoldFont ? UiBoldFont : regular;
    if (frame.Rune > 0 || frame.Brackets < 1) {
        const float size = 70 * scale;
        const ImVec2 mark{(a.x + b.x - size) * .5f, (a.y + b.y - size) * .5f};
        constexpr const char* pieces[] = {"[", "R", "]"};
        for (size_t i = 0; i < SplashSprites.size(); ++i) {
            const float opacity = i == 1 ? frame.Rune : 1.f - frame.Brackets;
            if (opacity <= 0) continue;
            const float step = i == 0 ? -1.f : i == 2 ? 1.f : 0.f;
            const float shift = step * frame.Brackets * 73 * scale;
            const float lift = std::abs(step) * frame.Brackets * 9 * scale;
            const auto& sprite = SplashSprites[i];
            if (sprite.Texture) {
                draw->AddImage(ImTextureRef(sprite.Texture), {mark.x + sprite.Bounds.x * size + shift, mark.y + sprite.Bounds.y * size - lift},
                    {mark.x + sprite.Bounds.z * size + shift, mark.y + sprite.Bounds.w * size - lift},
                    {0,0}, {1,1}, color({1,1,1,1}, opacity));
                if (i == 1 && BrandAccentTexture)
                    draw->AddImage(ImTextureRef(BrandAccentTexture), mark, {mark.x + size, mark.y + size},
                        {0,0}, {1,1}, color(theme.accent, opacity));
            } else {
                const float fontSize = 34 * scale;
                const float width = bold->CalcTextSizeA(fontSize, FLT_MAX, 0.f, pieces[i]).x;
                draw->AddText(bold, fontSize, {mark.x + (size - width) * .5f + step * 23 * scale + shift,
                    mark.y + (size - fontSize) * .5f - lift}, color(theme.accent, opacity), pieces[i]);
            }
        }
    }
    if (frame.Text <= 0) return;

    const auto gold = color(theme.accent, frame.Text);
    // A plugin notice (helpy.notify) has its own label and no points badge.
    ImVec2 badge{b.x - 5 * scale, y + 20 * scale};
    if (unlock->Label.empty()) {
        constexpr float valueSize = 22;
        const std::string points = "+" + std::to_string(unlock->Points);
        const float valueWidth = bold->CalcTextSizeA(valueSize * scale, FLT_MAX, 0, points.c_str()).x;
        const float badgeWidth = std::max(72 * scale, valueWidth + 20 * scale);
        badge = {b.x - badgeWidth - 15 * scale, y + 20 * scale};
        draw->AddRectFilled(badge, {badge.x + badgeWidth, badge.y + 52 * scale}, color(theme.accent, .15f * frame.Text), 8 * scale);
        draw->AddRect(badge, {badge.x + badgeWidth, badge.y + 52 * scale}, color(theme.accent, .48f * frame.Text), 8 * scale);
        draw->AddText(bold, valueSize * scale, {badge.x + (badgeWidth - valueWidth) * .5f, badge.y + 6 * scale}, gold, points.c_str());
        const float labelWidth = bold->CalcTextSizeA(10 * scale, FLT_MAX, 0, "POINTS").x;
        draw->AddText(bold, 10 * scale, {badge.x + (badgeWidth - labelWidth) * .5f, badge.y + 33 * scale}, gold, "POINTS");
    }

    const float left = x + 22 * scale;
    draw->PushClipRect({left, y}, {badge.x - 10 * scale, b.y}, true);
    draw->AddText(bold, 11 * scale, {left, y + 14 * scale}, gold, unlock->Label.empty() ? "RUNESCHEMA GAMER POINTS" : unlock->Label.c_str());
    draw->AddText(bold, 19 * scale, {left, y + 34 * scale}, color(theme.text, frame.Text), unlock->Title.c_str());
    const auto detail = unlock->Description.empty() ? unlock->ModName : unlock->Description;
    draw->AddText(regular, 12 * scale, {left, y + 62 * scale}, color(theme.textDisabled, frame.Text), detail.c_str());
    draw->PopClipRect();
}
// helpy.notify: plugin notices join the history once it has loaded, then show as a toast.
void DeliverPluginNotices(bool panelVisible){
    if(!NotificationsPanel::Loaded||HelpyPluginNotices::Pending().Empty())return;
    const auto tabs=HelpyPluginNavigation::ReadSnapshot();
    for(auto& notice:HelpyPluginNotices::Pending().Drain()){
        try{NotificationsPanel::Inbox.Plugin(notice.Owner,notice.Id,notice.Title,notice.Detail,notice.Route,NotificationsPanel::Now());}catch(...){continue;}
        if(!notice.Toast)continue;
        std::string name=notice.Owner;
        if(tabs)for(const auto& tab:*tabs)if(tab.Owner==notice.Owner){name=tab.Title;break;}
        auto label=name;for(auto& c:label)if(c>='a'&&c<='z')c=static_cast<char>(c-32);
        HelpyAchievements::Popups.push_back({"plugin:"+notice.Owner+":"+notice.Id,notice.Owner,name,notice.Title,notice.Detail,0,NotificationsPanel::Now(),label});
        while(HelpyAchievements::Popups.size()>16)HelpyAchievements::Popups.pop_front();
        if(panelVisible)PushToast(notice.Detail.empty()?notice.Title:notice.Title+": "+notice.Detail,5.0);
    }
}
struct HomeDestination { Page Target; const char* Label; const char* Description; };
void DrawRuneExit(ImDrawList* draw,ImVec2 a,ImVec2 b,const HelpyImGuiTheme::Theme& theme,const HelpySplash::ExitFrame& exit,float opacity=1){
    if(!SplashSprites[0].Texture||!SplashSprites[1].Texture||!SplashSprites[2].Texture){DrawThemedLogo(draw,a,b,theme,opacity*exit.Fade);return;}
    const float size=b.x-a.x;
    for(size_t i=0;i<SplashSprites.size();++i){const auto& sprite=SplashSprites[i];ImVec2 min{a.x+sprite.Bounds.x*size,a.y+sprite.Bounds.y*size},max{a.x+sprite.Bounds.z*size,a.y+sprite.Bounds.w*size};
        const float shift=i==0?-(max.x-MainSurfacePosition.x+theme.X(24))*exit.Travel:i==2?(MainSurfacePosition.x+MainSurfaceSize.x-min.x+theme.X(24))*exit.Travel:0;
        min.x+=shift;max.x+=shift;draw->AddImage(ImTextureRef(sprite.Texture),min,max,{0,0},{1,1},ImGui::GetColorU32(ImVec4(1,1,1,opacity*exit.Fade)));
    }
    if(BrandAccentTexture){auto tint=theme.accent;tint.w=opacity*exit.Fade;draw->AddImage(ImTextureRef(BrandAccentTexture),a,b,{0,0},{1,1},ImGui::GetColorU32(tint));}
}
constexpr std::array HomeDestinations{
    HomeDestination{Page::SaveRecovery,"Save Recovery",HelpyNavigation::Description(Page::SaveRecovery)},
    HomeDestination{Page::Mods,"Mods",HelpyNavigation::Description(Page::Mods)},
    HomeDestination{Page::Items,"Items","Browse items, build carts and inspect gear."},
    HomeDestination{Page::Map,"World","Ashenfall map, party, spawning and journal."},
    HomeDestination{Page::Settings,"Settings","Appearance, item caches and RuneSchema settings."},
    HomeDestination{Page::Tools,"Tools",HelpyNavigation::Description(Page::Tools)},
    HomeDestination{Page::LiveLog,"Diagnostics",HelpyNavigation::Description(Page::LiveLog)},
    HomeDestination{Page::BugReport,"Report a bug",HelpyNavigation::Description(Page::BugReport)},
    HomeDestination{Page::Notifications,"Notifications",HelpyNavigation::Description(Page::Notifications)},
    HomeDestination{Page::DedicatedServer,"Server / Co-op",HelpyNavigation::Description(Page::DedicatedServer)}
};
static_assert(HomeDestinations.size()+1==HelpyNavigation::SidebarPages.size(),"Every top-level workspace needs a Home tile");
size_t HomeFocused=0;
double HomeLinkTouched=0;
ImVec2 HomeLinkAnchor{};
#if defined(HELPY_PREVIEW)
std::array<ImVec4,HomeDestinations.size()> PreviewHomeTiles{};
ImVec4 PreviewHomeQuick{};
ImVec4 PreviewHomeQuickPopup{};
ImVec4 PreviewHomeQuickTooltip{};
ImVec4 PreviewHomeTooltip{};
float PreviewHomeCenter=0;
std::array<ImVec4,HomeLinks.size()> PreviewHomeLinks{};
ImVec4 PreviewHomeLinkOpen{};
bool PreviewHomeHoverDetails=false;
bool PreviewSidebarVisible=false;
bool PreviewHomeFits=false;
ImVec4 PreviewHomeCard{};
std::array<ImVec4,HomeLinks.size()> PreviewHomeCards{};
bool PreviewHomeCardImage=false;
#endif
void CenterHomeLines(const char* text){
    HelpyImGuiTheme::DetailsTextUnformatted(text);
}
void RenderRuntimeBadge(const HelpyImGuiTheme::Theme& t,float logicalSize=HelpyBranding::RuntimeIconSize);
void RenderWorldModsBanner(const HelpyImGuiTheme::Theme& t);
ImVec2 RuntimeBadgeSize(const HelpyImGuiTheme::Theme& t,float logicalSize=HelpyBranding::RuntimeIconSize) {
    const float size=std::min(t.Y(logicalSize),t.X(logicalSize));
    return { (HelpyEnvironment::SharedStoreBadge()?size*1.8f+t.X(3):size)+(RuntimeConnectionPanel::Read().Host?t.X(16):0),size };
}
// A plugin's Home tile: the same size, focus and two-line label as Helpy's own tiles.
void RenderPluginTile(const HelpyPluginNavigation::Tab& tab,float tile,const HelpyImGuiTheme::Theme& theme,ImDrawList* draw){
    ImGui::PushID(tab.Route.c_str());const auto origin=ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(0,0,0,0));ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(0,0,0,0));
    ImGui::BeginDisabled(HomeExit.Active);const bool activated=HelpyImGuiTheme::SoftButton("##plugin-tile",{tile,tile});ImGui::EndDisabled();ImGui::PopStyleColor(3);
    const bool hover=ImGui::IsItemHovered()||(ImGui::IsItemFocused()&&ImGui::GetIO().NavVisible);
    if(hover){
        PS::HelpyImGuiTheme::BeginDetailsTooltip(200);ImGui::PushTextWrapPos(-1);
        const auto iconAt=ImGui::GetCursorScreenPos();const float iconWidth=ImGui::GetContentRegionAvail().x;
        HelpyPluginIcons::Draw(ImGui::GetWindowDrawList(),tab,{iconAt.x+iconWidth*.5f,iconAt.y+theme.Y(16)},theme.Y(28),theme.accent);ImGui::Dummy({iconWidth,theme.Y(32)});
        ImGui::PushStyleColor(ImGuiCol_Text,theme.accent);CenterHomeLines(tab.Title.c_str());ImGui::PopStyleColor();
        ImGui::Separator();CenterHomeLines(tab.Description.empty()?"A plugin workspace.":tab.Description.c_str());ImGui::Dummy({0,0});
        ImGui::PopTextWrapPos();PS::HelpyImGuiTheme::EndDetailsTooltip();
        HelpyFocusHighlight::Draw(draw,origin,{origin.x+tile,origin.y+tile},ImGui::GetColorU32(theme.accent),theme.X(5),false);
    }
    const auto tint=hover?theme.accent:theme.text;
    const bool labels=tile>=theme.Y(100);
    HelpyPluginIcons::Draw(draw,tab,{origin.x+tile*.5f,origin.y+tile*(labels?.38f:.5f)},theme.Y(36),tint);
    const auto line=[&](const std::string& text,float y){const auto size=ImGui::CalcTextSize(text.c_str());draw->AddText({origin.x+(tile-size.x)*.5f,y},ImGui::GetColorU32(tint),text.c_str());};
    const float labelY=origin.y+tile*.66f;const auto split=tab.Title.find(' ');
    if(labels&&split!=std::string::npos&&ImGui::CalcTextSize(tab.Title.c_str()).x>tile-theme.X(12)){line(tab.Title.substr(0,split),labelY);line(tab.Title.substr(split+1),labelY+ImGui::GetTextLineHeight());}
    else if(labels)line(tab.Title,labelY);
    if(activated&&!HomeExit.Active){CurrentPluginRoute=tab.Route;CurrentPage=Page::Home;}
    ImGui::PopID();
}
void RenderHome(const HelpyImGuiTheme::Theme& theme,const std::vector<HelpyPluginNavigation::Tab>& plugins){
    static int lastFrame=-2;static bool focusPending=false;if(lastFrame+1!=ImGui::GetFrameCount())focusPending=true;lastFrame=ImGui::GetFrameCount();
    const BOOL animate=ClientAreaAnimations;
    if(HomeExit.Active&&HomeExit.At(ImGui::GetTime(),animate!=FALSE,HelpyUiMotion::HomeExitSeconds).Finished){CurrentPage=HomeExitTarget;HomeExit={};HomeLinkDetails=-1;return;}
    const float reveal=std::isfinite(HomeRevealStarted)?HelpySplash::Smooth(static_cast<float>((ImGui::GetTime()-HomeRevealStarted)/HelpySplash::RevealSeconds)):1;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*reveal);
    struct RevealStyle {~RevealStyle(){ImGui::PopStyleVar();}} revealStyle;
    RenderWorldModsBanner(theme);
    std::vector<Page> homePages;for(const auto& destination:HomeDestinations)homePages.push_back(destination.Target);
    std::vector<size_t> enabled;
    for(auto page:NavigationOrder::Pages("home",homePages))for(size_t index=0;index<HomeDestinations.size();++index)
        if(HomeDestinations[index].Target==page&&HelpyNavigation::Available(page,theme.workspaces,HelpyEnvironment::Server()))enabled.push_back(index);
    if(std::find(enabled.begin(),enabled.end(),HomeFocused)==enabled.end())HomeFocused=enabled.front();
#if defined(HELPY_PREVIEW)
    PreviewHomeTiles.fill({});
    PreviewHomeHoverDetails=false;
#endif
    const bool compact=ImGui::GetContentRegionAvail().y<theme.Y(500);
    const auto at=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x,height=theme.Y(compact?90:164);const ImVec2 center{at.x+width*.5f,at.y+height*.5f};
#if defined(HELPY_PREVIEW)
    PreviewHomeCenter=center.x;
#endif
    auto* draw=ImGui::GetWindowDrawList();
    // Home's chosen application background remains continuous behind the mark.
    // The supplied community banner belongs only to Discord's details card.
    if(BrandTexture){const float size=height-theme.Y(12);const ImVec2 a{center.x-size*.5f,center.y-size*.5f},b{a.x+size,a.y+size};if(HomeExit.Active)DrawRuneExit(draw,a,b,theme,HomeExit.At(ImGui::GetTime(),animate!=FALSE,HelpyUiMotion::HomeExitSeconds));else DrawThemedLogo(draw,a,b,theme);}
    ImGui::Dummy({width,height});
    ImGui::Spacing();
    const float gap=theme.X(12),minimum=theme.X(84);
    const size_t total=enabled.size()+plugins.size(); // plugin tiles follow Helpy's own
    const int columns=std::min(int(total),std::clamp(int((width+gap)/(minimum+gap)),1,6));
    const int rows=(int(total)+columns-1)/columns;
    const auto runtimeSize=RuntimeBadgeSize(theme);const float runtimeGap=theme.Y(12);
    const float footerReserve=theme.Y(268)+(NotificationsPanel::Inbox.Unread()?ImGui::GetFrameHeightWithSpacing():0)+runtimeSize.y+runtimeGap;
    const float heightBudget=std::max(theme.Y(44),(ImGui::GetContentRegionAvail().y-footerReserve-gap*(rows-1))/rows);
    const float tile=std::min({theme.X(138),(width-gap*(columns-1))/columns,heightBudget});
    for(size_t first=0;first<total;first+=columns){
        const int count=std::min(size_t(columns),total-first);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-(tile*count+gap*(count-1)))*.5f));
        for(int col=0;col<count;++col){
            if(first+col>=enabled.size()){if(col)ImGui::SameLine(0,gap);RenderPluginTile(plugins[first+col-enabled.size()],tile,theme,draw);continue;}
            const auto index=enabled[first+col];const auto& destination=HomeDestinations[index];
            if(col)ImGui::SameLine(0,gap);
            ImGui::PushID(int(index));const auto origin=ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(0,0,0,0));ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(0,0,0,0));
            ImGui::BeginDisabled(HomeExit.Active);const bool activated=HelpyImGuiTheme::SoftButton("##home-tile",{tile,tile});ImGui::EndDisabled();ImGui::PopStyleColor(3);
            if(first==0&&col==0&&!HomeExit.Active&&HelpyControllerInput::DefaultFocus(focusPending))focusPending=false;
            const auto homeRectMin=ImGui::GetItemRectMin(),homeRectMax=ImGui::GetItemRectMax();const bool homeHover=ImGui::IsItemHovered()||(ImGui::IsItemFocused()&&ImGui::GetIO().NavVisible);
            if(!HomeExit.Active)NavigationOrder::Drag("home",destination.Target,homePages,destination.Label);
            if(homeHover){
                HomeFocused=index;
                PS::HelpyImGuiTheme::BeginDetailsTooltip(200);ImGui::PushTextWrapPos(-1);
                const auto iconAt=ImGui::GetCursorScreenPos();const float iconWidth=ImGui::GetContentRegionAvail().x;
                HelpyImGuiTheme::DrawIcon(PageIcon(destination.Target),{iconAt.x+iconWidth*.5f,iconAt.y+theme.Y(16)},theme.Y(26),theme.accent);ImGui::Dummy({iconWidth,theme.Y(32)});
                ImGui::PushStyleColor(ImGuiCol_Text,theme.accent);CenterHomeLines(destination.Label);ImGui::PopStyleColor();
                ImGui::Separator();CenterHomeLines(destination.Description);ImGui::Dummy({0,0});
#if defined(HELPY_PREVIEW)
                PreviewHomeHoverDetails=true;
                PreviewHomeTooltip=HelpyPreviewHooks::WindowRect();
#endif
                ImGui::PopTextWrapPos();PS::HelpyImGuiTheme::EndDetailsTooltip();
            }
#if defined(HELPY_PREVIEW)
            PreviewHomeTiles[index]={homeRectMin.x,homeRectMin.y,homeRectMax.x,homeRectMax.y};
#endif
            const bool selected=HomeFocused==index;
            const auto tint=selected?theme.accent:theme.text;
            if(selected)HelpyFocusHighlight::Draw(draw,origin,{origin.x+tile,origin.y+tile},ImGui::GetColorU32(theme.accent),theme.X(5),false);
            const bool labels=tile>=theme.Y(100);
            HelpyImGuiTheme::DrawIcon(PageIcon(destination.Target),{origin.x+tile*.5f,origin.y+tile*(labels?.38f:.5f)},theme.Y(33),tint);
            const std::string label=destination.Label;const auto split=label.find(' ');
            const auto line=[&](const std::string& text,float y){const auto size=ImGui::CalcTextSize(text.c_str());draw->AddText({origin.x+(tile-size.x)*.5f,y},ImGui::GetColorU32(tint),text.c_str());};
            const float labelY=origin.y+tile*.66f;
            if(labels&&split!=std::string::npos&&ImGui::CalcTextSize(label.c_str()).x>tile-theme.X(12)){
                line(label.substr(0,split),labelY);line(label.substr(split+1),labelY+ImGui::GetTextLineHeight());
            }else if(labels)line(label,labelY);
            if(activated&&!HomeExit.Active){if(destination.Target==Page::BugReport){if(!BugReportPanel::Open())CurrentPage=Page::BugReport;}else{HomeExitTarget=destination.Target;HomeLinkDetails=-1;if(animate==FALSE)CurrentPage=destination.Target;else HomeExit.Begin(ImGui::GetTime(),1);}}
            ImGui::PopID();
        }
        if(first+columns<total)ImGui::SetCursorPosY(ImGui::GetCursorPosY()+std::max(0.f,gap-ImGui::GetStyle().ItemSpacing.y));
    }
    ImGui::Spacing();ImGui::Separator();ImGui::Spacing();
    // Secondary tools stay below the main choices; explanatory controls are on demand.
    const float buttonWidth=std::min(width,std::max(theme.X(128),ImGui::CalcTextSize("Quick settings").x+ImGui::GetStyle().FramePadding.x*2+theme.X(16)));
    const float profileWidth=theme.X(92),actionsWidth=buttonWidth+gap+profileWidth;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-actionsWidth)*.5f));
    if(HelpyImGuiTheme::SoftButton("Quick settings",{buttonWidth,theme.Y(36)}))ImGui::OpenPopup("Home quick settings");
#if defined(HELPY_PREVIEW)
    PreviewHomeQuick=HelpyPreviewHooks::LastRect();
#endif
    if(ImGui::IsItemHovered()){
        HelpyImGuiTheme::BeginDetailsTooltip();HelpyImGuiTheme::DetailsTextUnformatted("Common RuneSchema switches without leaving Home.");
#if defined(HELPY_PREVIEW)
        PreviewHomeQuickTooltip=HelpyPreviewHooks::WindowRect();
#endif
        HelpyImGuiTheme::EndDetailsTooltip();
    }
    ImGui::SameLine(0,gap);
    if(HelpyImGuiTheme::SoftButton("Profile",{profileWidth,theme.Y(36)}))CurrentPage=Page::Profile;
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::Navigation["Profile"]=HelpyPreviewHooks::LastRect();
#endif
    if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Your account, characters and loadouts");
    ImGui::SetNextWindowSize({std::min(theme.X(600),ImGui::GetIO().DisplaySize.x-theme.X(24)),std::min(theme.Y(650),ImGui::GetIO().DisplaySize.y-theme.Y(24))},ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({0,0},{ImGui::GetIO().DisplaySize.x-theme.X(24),ImGui::GetIO().DisplaySize.y-theme.Y(24)});
    HelpyImGuiTheme::CenterNextWindow();
    bool quickSettingsOpen=true;
    if(HelpyImGuiTheme::BeginCenteredModal("Home quick settings",&quickSettingsOpen,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings)){
        ImGui::SeparatorText("Quick settings");
        if(HelpyImGuiTheme::BeginPanel("Quick settings sections",{0,-ImGui::GetFrameHeightWithSpacing()-theme.Y(8)},ImGuiChildFlags_None,ImGuiWindowFlags_AlwaysUseWindowPadding))
            RuneSchemaSettingsPanel::QuickSettings();
        PS::HelpyImGuiTheme::EndPanel();
#if defined(HELPY_PREVIEW)
        PreviewHomeQuickPopup=HelpyPreviewHooks::WindowRect();
#endif
        ImGui::Separator();
        const bool back=!HelpyMenu::WidgetActiveAtFrameStart&&HelpyMenu::PopupDepthAtFrameStart==1&&ImGui::GetCurrentContext()->OpenPopupStack.Size==1&&ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false);
        if(HelpyImGuiTheme::SoftButton("Close",{ImGui::GetContentRegionAvail().x,0})||back)ImGui::CloseCurrentPopup();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::AuthoringButtons["Close quick settings"]=HelpyPreviewHooks::LastRect();
#endif
        ImGui::EndPopup();
    }
    ImGui::Spacing();
    const float cacheWidth=std::min(width,theme.X(248));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-cacheWidth)*.5f));
    ImGui::BeginDisabled(NotificationsPanel::Busy()||ModsPanel::Dirty||ModsPanel::SnapshotGeneration!=SpawnToolRequests::CurrentGeneration()||!ModsPanel::Snapshot.contains("Root"));
    if(HelpyImGuiTheme::SoftButton("Build enabled mod caches",{cacheWidth,0}))NotificationsPanel::BuildEnabled();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AuthoringButtons["Home cache build"]=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip("Read enabled mods one at a time with the game open or closed. Uses a separate PAK worker, keeps previous caches in AppData, and supports Pause / Stop in Tools.");
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-cacheWidth)*.5f));
    ImGui::BeginDisabled(NotificationsPanel::Busy()||ModsPanel::Dirty||ModsPanel::SnapshotGeneration!=SpawnToolRequests::CurrentGeneration()||!ModsPanel::Snapshot.contains("Root"));
    if(HelpyImGuiTheme::SoftButton("Full resync",{cacheWidth,0}))NotificationsPanel::FullResync();
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip("Rebuild every cache: the game's own files first, then each enabled mod, with their pictures. Current caches stay in use until each new one is ready; the item list reloads at the end.");
    if(NotificationsPanel::Inbox.Unread()){
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-cacheWidth)*.5f));
        if(HelpyImGuiTheme::SoftButton(("Notifications ("+std::to_string(NotificationsPanel::Inbox.Unread())+")").c_str(),{cacheWidth,0}))CurrentPage=Page::Notifications;
    }
    ImGui::Dummy({0,theme.Y(12)});
    const auto& items=LazyCatalog::For(0);
    if(items.StartupBrowse&&items.Rows.empty()&&!HelpyCachedCatalog::Check)ItemGridPicker::PopulationProgress(items,{},false,true);
    ImGui::Spacing();
    const float linkSize=theme.Y(40),linkGap=theme.X(16),linkWidth=linkSize*HomeLinks.size()+linkGap*(HomeLinks.size()-1);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()+std::max(0.f,ImGui::GetContentRegionAvail().y-linkSize-runtimeSize.y-runtimeGap-theme.Y(8)));
    const float footerX=ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(footerX+std::max(0.f,(width-runtimeSize.x)*.5f));RenderRuntimeBadge(theme);
    ImGui::SetCursorScreenPos({ImGui::GetWindowPos().x+footerX-ImGui::GetScrollX(),ImGui::GetItemRectMax().y+runtimeGap});
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-linkWidth)*.5f));
    for(size_t i=0;i<HomeLinks.size();++i){
        if(i)ImGui::SameLine(0,linkGap);ImGui::PushID(static_cast<int>(i)+900);
        const auto start=ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
        const bool clicked=HelpyImGuiTheme::SoftButton("##community-link",{linkSize,linkSize});
        ImGui::PopStyleColor();
#if defined(HELPY_PREVIEW)
        PreviewHomeLinks[i]=HelpyPreviewHooks::LastRect();
#endif
        if(HomeLinkTextures[i]){const float inset=theme.Y(5);const ImVec2 a{start.x+inset,start.y+inset},b{start.x+linkSize-inset,start.y+linkSize-inset};
            const bool hovered=ImGui::IsItemHovered()||ImGui::IsItemFocused();
            draw->AddImage(ImTextureRef(HomeLinkTextures[i]),a,b,{0,0},{1,1},i==1?IM_COL32_WHITE:ImGui::GetColorU32(hovered?theme.accentHover:theme.accent));
            if(i==1&&HomeNexusAccentTexture)draw->AddImage(ImTextureRef(HomeNexusAccentTexture),a,b,{0,0},{1,1},ImGui::GetColorU32(hovered?theme.accentHover:theme.accent));
        }
        if(ImGui::IsItemHovered()||(ImGui::IsItemFocused()&&ImGui::GetIO().NavVisible)){
            HomeLinkDetails=static_cast<int>(i);HomeLinkTouched=ImGui::GetTime();HomeLinkAnchor={start.x+linkSize*.5f,start.y-theme.Y(6)};
        }
        if(clicked)OpenHomeLink(i);ImGui::PopID();
    }
    const float footerBottom=ImGui::GetItemRectMax().y;
    // Unlike an ImGui tooltip, this hover card accepts clicks on its URL.
    // A short grace period lets the pointer cross the gap from the icon.
    if(HomeLinkDetails>=0&&ImGui::GetTime()-HomeLinkTouched<.35){
        const auto index=static_cast<size_t>(HomeLinkDetails);const auto& link=HomeLinks[index];
        const float cardWidth=std::min(theme.X(540),ImGui::GetIO().DisplaySize.x-theme.X(24));
        const float cardHeight=std::min(theme.Y(300),std::max(theme.Y(120),HomeLinkAnchor.y-theme.Y(12)));
        const float x=std::clamp(center.x,cardWidth*.5f+theme.X(8),ImGui::GetIO().DisplaySize.x-cardWidth*.5f-theme.X(8));
        ImGui::SetNextWindowSizeConstraints({cardWidth,0},{cardWidth,std::max(theme.Y(120),HomeLinkAnchor.y-theme.Y(12))});
        ImGui::SetNextWindowPos({x,HomeLinkAnchor.y},ImGuiCond_Always,{.5f,1});ImGui::SetNextWindowSize({cardWidth,cardHeight});
        if(ImGui::Begin("##home-destination-details",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing)){
            if(ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))HomeLinkTouched=ImGui::GetTime();
            ImGui::PushStyleColor(ImGuiCol_Text,theme.accent);CenterHomeLines(link.Name);ImGui::PopStyleColor();
            const auto image=index<3?HomeDetailImages[index]:HomeDetailImage{HomeBannerTexture,3122,892};
            if(image.Texture&&image.Width&&image.Height){
                const float available=ImGui::GetContentRegionAvail().x;
                const float frameHeight=std::min(available*9.f/16.f,cardHeight*.48f),scale=std::min(available/image.Width,frameHeight/image.Height);
                const ImVec2 size{image.Width*scale,image.Height*scale},at=ImGui::GetCursorScreenPos();
                ImGui::Dummy({available,frameHeight});auto* draw=ImGui::GetWindowDrawList();draw->AddRectFilled(at,{at.x+available,at.y+frameHeight},ImGui::GetColorU32(ImGuiCol_FrameBg));
                const ImVec2 a{at.x+(available-size.x)*.5f,at.y+(frameHeight-size.y)*.5f};draw->AddImage(ImTextureRef(image.Texture),a,{a.x+size.x,a.y+size.y});ImGui::Spacing();
            }
            if(index<3){ImGui::PushStyleColor(ImGuiCol_Text,theme.textDisabled);CenterHomeLines("Page preview (not live)");ImGui::PopStyleColor();}
            CenterHomeLines(link.Description);ImGui::Spacing();CenterHomeLines(link.Url);
            ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(),cardHeight-ImGui::GetStyle().WindowPadding.y-ImGui::GetFrameHeight()));
            const float linkStart=ImGui::GetCursorPosX(),linkWidth=ImGui::CalcTextSize("Open this page").x;
            ImGui::SetCursorPosX(linkStart+std::max(0.f,(ImGui::GetContentRegionAvail().x-linkWidth)*.5f));
            if(ImGui::TextLink("Open this page"))OpenHomeLink(index);
#if defined(HELPY_PREVIEW)
            PreviewHomeLinkOpen=HelpyPreviewHooks::LastRect();
            PreviewHomeCard=HelpyPreviewHooks::WindowRect();PreviewHomeCardImage=image.Texture!=nullptr;
            PreviewHomeCards[index]=PreviewHomeCard;
#endif
        }ImGui::End();
    }
#if defined(HELPY_PREVIEW)
    const auto homeBadge=HelpyPreviewHooks::RuntimeBadge;
    PreviewHomeFits=footerBottom<=ImGui::GetWindowPos().y+ImGui::GetWindowSize().y-ImGui::GetStyle().WindowPadding.y&&
        std::abs((homeBadge.x+homeBadge.z)*.5f-PreviewHomeCenter)<1&&homeBadge.w+theme.Y(6)<=PreviewHomeLinks[0].y&&HelpyPreviewHooks::RuntimeBadgeDraws==1;
#endif
}
// World mods: while you're in a world whose host sent its RuneSchema mod list, Helpy keeps comparing it with yours.
// Runs once a second from the frame loop, so the status and banner don't depend on opening the Mods page.
void PollWorldMods(){
    static std::chrono::steady_clock::time_point next{};const auto now=std::chrono::steady_clock::now();if(now<next)return;next=now+std::chrono::seconds(1);
    try{ModsPanel::UpdateServerComparison();}catch(...){}
}
bool InModdedWorld(){return ModsPanel::ServerSnapshot.contains("ServerMods")&&ModsPanel::ServerSnapshot["ServerMods"].is_array();}
void OpenWorldMods(){SplashEntered=true;CurrentPage=Page::Mods;ModsPanel::Tab=1;}
ImVec4 WorldModsColor(ServerModVersions::Risk risk){return risk==ServerModVersions::Risk::Mismatch?HelpyImGuiTheme::Current.error:risk==ServerModVersions::Risk::ClientOnly?HelpyImGuiTheme::Current.warning:HelpyImGuiTheme::Current.success;}
// A small pill right-aligned before `right` (the runtime badge); returns its width, or 0 outside a modded world.
float RenderWorldModsStatus(const HelpyImGuiTheme::Theme& t,ImVec2 right){
    if(!InModdedWorld())return 0;
    const auto& counts=ModsPanel::ServerComparison.Counts;const auto risk=ServerModVersions::RiskOf(counts);
    const auto label=!counts.Ready?std::string("World mods..."):risk==ServerModVersions::Risk::Mismatch?"World mods: "+std::to_string(ServerModVersions::Problems(counts))+" mismatched"
        :risk==ServerModVersions::Risk::ClientOnly?std::string("World mods: extra on your side"):std::string("World mods match");
    const auto size=ImGui::CalcTextSize(label.c_str());const ImVec2 pad{t.X(10),t.Y(4)};const ImVec2 box{size.x+pad.x*2+t.X(14),size.y+pad.y*2};
    const ImVec2 a{right.x-box.x,right.y-box.y*.5f};ImGui::SetCursorScreenPos(a);
    const bool clicked=ImGui::InvisibleButton("##world-mods-status",box);const bool hovered=ImGui::IsItemHovered();
    auto color=counts.Ready?WorldModsColor(risk):t.textDisabled;auto fill=color;fill.w=hovered?.28f:.16f;
    auto* draw=ImGui::GetWindowDrawList();draw->AddRectFilled(a,{a.x+box.x,a.y+box.y},ImGui::GetColorU32(fill),box.y*.5f);
    draw->AddCircleFilled({a.x+pad.x+t.X(4),a.y+box.y*.5f},t.X(4),ImGui::GetColorU32(color));
    draw->AddText({a.x+pad.x+t.X(14),a.y+pad.y},ImGui::GetColorU32(t.text),label.c_str());
    if(hovered)HelpyImGuiTheme::Tooltip("%s\n%s\nClick to review this world's mods.",ServerModVersions::Headline(counts).c_str(),ServerModVersions::Consequence(risk));
    if(clicked)OpenWorldMods();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::WorldModsStatus={a.x,a.y,a.x+box.x,a.y+box.y};
#endif
    return box.x;
}
// Home banner: shown while the host's mods and yours could give different content IDs.
void RenderWorldModsBanner(const HelpyImGuiTheme::Theme& t){
    if(!InModdedWorld())return;const auto& counts=ModsPanel::ServerComparison.Counts;const auto risk=ServerModVersions::RiskOf(counts);
    if(risk==ServerModVersions::Risk::None)return;
    const auto color=WorldModsColor(risk);auto fill=color;fill.w=.14f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg,fill);ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{t.X(16),t.Y(12)});
    const float width=std::min(ImGui::GetContentRegionAvail().x,t.X(860));ImGui::SetCursorPosX(ImGui::GetCursorPosX()+(ImGui::GetContentRegionAvail().x-width)*.5f);
    if(ImGui::BeginChild("##world-mods-banner",{width,0},ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysUseWindowPadding)){
        ImGui::PushStyleColor(ImGuiCol_Text,color);ImGui::TextWrapped("%s",ServerModVersions::Headline(counts).c_str());ImGui::PopStyleColor();
        ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextWrapped("%s",ServerModVersions::Consequence(risk));ImGui::PopStyleColor();
        if(HelpyImGuiTheme::SoftButton("Review world mods"))OpenWorldMods();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::WorldModsBanner=HelpyPreviewHooks::LastRect();
#endif
    }ImGui::EndChild();ImGui::PopStyleVar();ImGui::PopStyleColor();ImGui::Spacing();
}
void RenderInformationBar(const HelpyImGuiTheme::Theme& t,bool runtimeBadge=true) {
    // Header badges are optional; Home keeps its status action above the social links.
    ImGui::BeginGroup();
    const auto start=ImGui::GetCursorScreenPos();
    const float width=ImGui::GetContentRegionAvail().x;
    const auto badge=RuntimeBadgeSize(t);
    // Push an unscaled base size, then measure the final DPI-scaled height.
    ImGui::PushFont(nullptr,ImGui::GetStyle().FontSizeBase*1.65f);
    const float titleHeight=ImGui::GetFontSize();
    const float height=std::max(badge.y,titleHeight);
    if(CurrentPage!=Page::Home){
        ImGui::SetCursorScreenPos({start.x,start.y+(height-titleHeight)*.5f});
        ImGui::TextUnformatted(PageTitle(CurrentPage));
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::PageHeading=HelpyPreviewHooks::LastRect();
#endif
    }
    ImGui::PopFont();
    float worldWidth=0;
    if(runtimeBadge)worldWidth=RenderWorldModsStatus(t,{start.x+std::max(0.0f,width-badge.x-t.X(8)),start.y+height*.5f});
    if(runtimeBadge){
        ImGui::SetCursorScreenPos({start.x+std::max(0.0f,width-badge.x),start.y+(height-badge.y)*.5f});
        RenderRuntimeBadge(t);
    }
    (void)worldWidth;
    ImGui::SetCursorScreenPos({start.x,start.y+height});ImGui::Dummy({0,0});
    ImGui::EndGroup();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::InformationBar={start.x,start.y,start.x+width,start.y+height};
#endif
}
bool RuneSchemaUpdateAvailable(){const auto& state=HelpyUpdates::Current();return
    RuneSchemaUpdateInfo::Compare(HelpyEnvironment::RuneSchemaVersion,state.ReleaseVersion)==RuneSchemaUpdateInfo::Comparison::Newer;}
void RenderRuntimeBadge(const HelpyImGuiTheme::Theme& t,float logicalSize) {
    const float size=std::min(t.Y(logicalSize),t.X(logicalSize));
    const bool shared=HelpyEnvironment::SharedStoreBadge();
    const float marksWidth=shared?size*1.8f+t.X(3):size;
    const auto base=ImGui::GetCursorScreenPos();
    if(ImGui::InvisibleButton("##runtime-status",RuntimeBadgeSize(t,logicalSize),ImGuiButtonFlags_EnableNav))RuntimeDetailsPanel::Request();
    if(ImGui::IsItemFocused()&&ImGui::GetIO().NavVisible)ImGui::RenderNavCursor(ImRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax()),ImGui::GetItemID());
    const bool showDetails=!RuntimeDetailsPanel::Open&&(ImGui::IsItemHovered()||(ImGui::IsItemFocused()&&ImGui::GetIO().NavVisible));
    const ImVec2 start=base;
#if defined(HELPY_PREVIEW)
    ++HelpyPreviewHooks::RuntimeBadgeDraws;HelpyPreviewHooks::RuntimeBadge=HelpyPreviewHooks::LastRect();HelpyPreviewHooks::RuntimeDetailsVisible=showDetails;
#endif
    auto* texture=HelpyEnvironment::Current==HelpyEnvironment::Kind::Steam?SteamTexture:
        HelpyEnvironment::Current==HelpyEnvironment::Kind::Epic?EpicTexture:
        HelpyEnvironment::Current==HelpyEnvironment::Kind::GamePass?XboxTexture:nullptr;
    const ImVec4 gold(t.accent.x,t.accent.y,t.accent.z,0.78f);
    if(shared) {
        const float mark=size*.9f;
        for(int i=0;i<2;++i){auto* image=i?EpicTexture:SteamTexture;if(!image)continue;
            const ImVec2 point(start.x+i*(mark+t.X(3)),start.y+(size-mark)*.5f);
            ImGui::GetWindowDrawList()->AddImage(ImTextureRef(image),point,ImVec2(point.x+mark,point.y+mark),ImVec2(0,0),ImVec2(1,1),ImGui::GetColorU32(gold));}
    }
    else if(texture)ImGui::GetWindowDrawList()->AddImage(ImTextureRef(texture),start,ImVec2(start.x+size,start.y+size),ImVec2(0,0),ImVec2(1,1),ImGui::GetColorU32(gold));
    else HelpyImGuiTheme::DrawIcon(HelpyImGuiTheme::Icon::Appearance,ImVec2(start.x+size*.5f,start.y+size*.5f),size*.75f,gold);
    const bool ready=SpawnToolRequests::IsAvailable();
    const auto network=RuntimeConnectionPanel::Read();
    if(network.Host){
        const ImVec2 host{start.x+marksWidth+t.X(6),start.y+size*.4f};
        ImGui::GetWindowDrawList()->AddCircleFilled(host,t.X(8),ImGui::GetColorU32(t.panel));
        HelpyImGuiTheme::DrawIcon(HelpyImGuiTheme::Icon::Server,host,t.X(12),t.accent);
    }
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::RuntimeHostOverlay=network.Host;
#endif
    const auto status=ready?t.success:t.textDisabled;
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(start.x+marksWidth-t.X(3),start.y+size-t.Y(3)),t.X(4),ImGui::GetColorU32(status));
    if(showDetails){
        PS::HelpyImGuiTheme::BeginDetailsTooltip();ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+t.X(360));
        HelpyImGuiTheme::DetailsTextUnformatted(HelpyEnvironment::Label());ImGui::PushStyleColor(ImGuiCol_Text,status);HelpyImGuiTheme::DetailsText("%s",ready?"Runtime connected":"Runtime unavailable");ImGui::PopStyleColor();ImGui::Separator();
        HelpyImGuiTheme::DetailsText("Session: %s",network.Session.c_str());HelpyImGuiTheme::DetailsTextUnformatted(network.Health.c_str());
        HelpyImGuiTheme::DetailsTextUnformatted("Click for Runtime, Attributions and Legal");HelpyImGuiTheme::DetailsTextDisabled("%s",HelpySettings::HotkeyHint().c_str());
        ImGui::PopTextWrapPos();PS::HelpyImGuiTheme::EndDetailsTooltip();
    }
}

bool PendingWikiInitialAssets=false;
bool InitialAssetsBusy(){return HelpyDownloads::Busy()||HelpyIconPacks::Busy()||HelpyMapCache::Busy()||HelpyWikiIcons::Busy()||!HelpyMapCache::Current().Ready;}
void DownloadInitialAssets(bool all=false){
    if(InitialAssetsBusy())return;
    const auto& settings=HelpyImGuiTheme::Current;
    HelpyDownloads::StartAssets(all||settings.updateArtwork,all||settings.updateWorldMap);
    if(all||settings.updateMapFilters){
        if(!HelpyMapCache::Current().Data)HelpyMapCache::StartInitial();
        else HelpyMapCache::Refresh(true);
        PendingWikiInitialAssets=true;
    }
}
void RenderStartupProgress(const HelpyImGuiTheme::Theme& theme,ImVec2 origin,ImVec2 viewport){
    if(!theme.showStartupProgress||!HelpyStartupProgress::Visible())return;
    const double elapsed=HelpyStartupProgress::Elapsed();
    const auto animation=LoadingIndicator::Startup(elapsed,ClientAreaAnimations);
    // Loaded: the rune logo fades smoothly in from its latched crossfade point, the wheel stops, and the ready label ("RuneSchema 1.0") holds.
    const double ready=HelpyStartupProgress::ReadyElapsed();const bool loaded=ready>=0;
    if(loaded&&HelpyStartupProgress::FinishedRuneAlpha<0.f)HelpyStartupProgress::FinishedRuneAlpha=animation.RuneAlpha;
    const double presented=HelpyStartupProgress::PresentedElapsed();
    const float rawIn=presented>=0.?float(std::clamp(presented/.30,0.,1.)):1.f;
    const float fadeIn=rawIn*rawIn*(3.f-2.f*rawIn);
    const float rawSettle=loaded?float(std::clamp(ready/.45,0.,1.)):0.f;
    const float settle=rawSettle*rawSettle*(3.f-2.f*rawSettle);
    const float rawOut=loaded?float(std::clamp((HelpyStartupProgress::ReadySeconds-ready)/.55,0.,1.)):1.f;
    const float fadeOut=rawOut*rawOut*(3.f-2.f*rawOut);
    const float baseRune=loaded&&HelpyStartupProgress::FinishedRuneAlpha>=0.f?HelpyStartupProgress::FinishedRuneAlpha:animation.RuneAlpha;
    const float rune=loaded?baseRune+(1.f-baseRune)*settle:animation.RuneAlpha;
    const float alpha=fadeIn*fadeOut;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*alpha);
    auto* draw=ImGui::GetForegroundDrawList();
    const auto layout=LoadingIndicator::FitStartup(viewport.x,viewport.y,theme.X(1),theme.fontScale);
    const auto box=HelpyHudLayout::Place(viewport.x,viewport.y,layout.Width,layout.Height,HelpyFeatureSettings::Hud.Loading);
    const ImVec2 center{box.X+box.W*.5f-origin.x,box.Y+layout.LogoY-origin.y};
    const float logoHeight=layout.RuneSize,width=layout.GameWidth;
    if(GameBrandTexture&&rune<1){using G=HelpyBranding::GameWordmark;const float height=width*G::Aspect;draw->AddImage(ImTextureRef(GameBrandTexture),{center.x-width*.5f,center.y-height*.5f},{center.x+width*.5f,center.y+height*.5f},{G::Left,G::Top},{G::Right,G::Bottom},ImGui::GetColorU32({1,1,1,1-rune}));}
    if(rune>0||!GameBrandTexture)DrawThemedLogo(draw,{center.x-logoHeight*.5f,center.y-logoHeight*.5f},{center.x+logoHeight*.5f,center.y+logoHeight*.5f},theme,GameBrandTexture?rune:1.f);
    const ImVec2 wheel{center.x,box.Y+layout.WheelY-origin.y};
    if(!loaded)HelpyLoadingIndicator::Paint(draw,wheel,layout.WheelRadius,theme,animation.Angle);
    const auto text=ItemGridPicker::Ellipsize(loaded?HelpyBranding::ReadyLabel:HelpyStartupProgress::Stage,box.W*.9f);
    const float textSize=ImGui::GetFontSize()*(loaded?1.7f:1.f);const auto label=ImGui::GetFont()->CalcTextSizeA(textSize,FLT_MAX,0,text.c_str());
    const ImVec2 labelPos{center.x-label.x*.5f,box.Y+(loaded?layout.WheelY-label.y*.5f:layout.TextY)-origin.y};
    const auto tip=loaded?std::string{}:HelpyStartupProgress::Tip(elapsed);
    const float wrap=std::min(theme.X(600),box.W*.9f);
    const ImVec2 tipSize=tip.empty()?ImVec2{0,0}:ImGui::CalcTextSize(tip.c_str(),nullptr,false,wrap);
    const float tipTop=box.Y+layout.TipY-origin.y;
    // Soft translucent glass pill behind the stage/ready typography keeps it legible over bright splash or menu art.
    const float padX=theme.X(18),padY=theme.Y(8);
    const float pillHalfW=std::min(box.W*.48f,std::max(label.x,tipSize.x)*.5f+padX);
    const float pillTop=labelPos.y-padY;
    const float pillBottom=std::min(box.Y+box.H-origin.y,tip.empty()?labelPos.y+label.y+padY:tipTop+tipSize.y+padY);
    ImVec4 scrim=theme.panelAlt;scrim.w=.62f;
    ImVec4 scrimBorder=loaded?theme.accentHover:theme.border;scrimBorder.w=loaded?.45f:.28f;
    const float pillRound=theme.X(std::max(theme.childRounding,8.f));
    draw->AddRectFilled({center.x-pillHalfW,pillTop},{center.x+pillHalfW,pillBottom},ImGui::GetColorU32(scrim),pillRound);
    draw->AddRect({center.x-pillHalfW,pillTop},{center.x+pillHalfW,pillBottom},ImGui::GetColorU32(scrimBorder),pillRound,0,theme.X(1));
    const ImU32 shadowColor=ImGui::GetColorU32(ImVec4(0.f,0.f,0.f,.72f));
    draw->AddText(ImGui::GetFont(),textSize,{labelPos.x+1.f,labelPos.y+1.5f},shadowColor,text.c_str());
    draw->AddText(ImGui::GetFont(),textSize,labelPos,ImGui::GetColorU32(loaded?theme.accentHover:theme.text),text.c_str());
    if(!tip.empty()){
        draw->PushClipRect({box.X-origin.x,tipTop},{box.X+box.W-origin.x,box.Y+box.H-origin.y},true);
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{center.x-tipSize.x*.5f+1.f,tipTop+1.f},shadowColor,tip.c_str(),nullptr,wrap);
        draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{center.x-tipSize.x*.5f,tipTop},ImGui::GetColorU32(theme.textDisabled),tip.c_str(),nullptr,wrap);
        draw->PopClipRect();
    }
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::StartupBounds={box.X-origin.x,box.Y-origin.y,box.X+box.W-origin.x,box.Y+box.H-origin.y};
    HelpyPreviewHooks::StartupLogoBounds={center.x-logoHeight*.5f,center.y-logoHeight*.5f,center.x+logoHeight*.5f,center.y+logoHeight*.5f};
    HelpyPreviewHooks::StartupWheelBounds={wheel.x-layout.WheelRadius,wheel.y-layout.WheelRadius,wheel.x+layout.WheelRadius,wheel.y+layout.WheelRadius};
    HelpyPreviewHooks::StartupLabel=text;
#endif
    ImGui::PopStyleVar();
}
double SplashElapsed(){
    if(!std::isfinite(SplashStarted))SplashStarted=ImGui::GetTime();
#if defined(HELPY_PREVIEW)
    if(HelpyPreviewHooks::SplashElapsed)return *HelpyPreviewHooks::SplashElapsed;
#endif
    return ImGui::GetTime()-SplashStarted;
}
void RenderSplash(const HelpyImGuiTheme::Theme& theme){
    static int lastFrame=-2;static bool focusPending=false;if(lastFrame+1!=ImGui::GetFrameCount())focusPending=true;lastFrame=ImGui::GetFrameCount();
    RenderInformationBar(theme,false);
    const auto origin=ImGui::GetCursorScreenPos(),available=ImGui::GetContentRegionAvail();
    const BOOL animate=ClientAreaAnimations;
    const double now=ImGui::GetTime(),elapsed=SplashElapsed();
    using Kind=HelpyEnvironment::Kind;
    const auto runtime=HelpyEnvironment::Current;
    auto* platform=runtime==Kind::Steam?SteamTexture:runtime==Kind::Epic?EpicTexture:runtime==Kind::GamePass?XboxTexture:nullptr;
    const bool hasPlatform=platform||runtime==Kind::Dedicated;
    const auto logos=HelpySplash::Logos(elapsed,animate!=FALSE,theme.splashGameLogo&&GameBrandTexture,theme.splashRuntimeLogo&&hasPlatform,theme.splashLogoSeconds);
    const float platformAlpha=SplashExit.Active?SplashExitPlatformAlpha:logos[2];
    const float blend=SplashExit.Active?SplashExit.InitialBlend:logos[1];
    const auto exit=SplashExit.At(now,animate!=FALSE);
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::SplashBlend=blend;HelpyPreviewHooks::SplashPlatformAlpha=platformAlpha;HelpyPreviewHooks::SplashAnimated=animate!=FALSE;
    HelpyPreviewHooks::SplashExiting=SplashExit.Active;HelpyPreviewHooks::SplashExitProgress=SplashExit.Active?exit.Progress:0;
#endif
    const float artHeight=std::min(theme.Y(190),available.y*.38f),logoGap=std::min(theme.Y(26),available.y*.06f),buttonGap=std::min(theme.Y(16),available.y*.035f),buttonHeight=std::min(theme.Y(42),available.y*.12f);
    const auto& downloads=HelpyDownloads::Current();bool downloadHint=(downloads.NeedsArtwork||(HelpyMapCache::Current().Ready&&!HelpyMapCache::Current().Data))&&!downloads.HintDismissed;
#if defined(HELPY_PREVIEW)
    downloadHint=downloadHint||HelpyPreviewHooks::ForceArtworkHint;
    if(HelpyPreviewHooks::ArtworkHintOverride)downloadHint=*HelpyPreviewHooks::ArtworkHintOverride;
#endif
    const float tipsHeight=ImGui::GetTextLineHeightWithSpacing()*2;
    const float groupHeight=artHeight+logoGap+ImGui::GetTextLineHeight()+buttonGap+buttonHeight+tipsHeight+(downloadHint?theme.Y(100):0);
    const ImVec2 center{origin.x+available.x*.5f,origin.y+std::max(0.f,(available.y-groupHeight)*.42f)+artHeight*.5f};
    auto* draw=ImGui::GetWindowDrawList();
    const float gameAlpha=SplashExit.Active?exit.GameOpacity*(1-platformAlpha):logos[0];
    const float runeAlpha=SplashExit.Active?exit.RuneOpacity*(1-platformAlpha):blend;
    if(GameBrandTexture&&gameAlpha>0){using G=HelpyBranding::GameWordmark;const float width=std::min(theme.X(540),available.x*.84f),height=width*G::Aspect;const ImVec2 a{center.x-width*.5f,center.y-height*.5f},b{center.x+width*.5f,center.y+height*.5f};
        const auto color=ImGui::GetColorU32(ImVec4(1,1,1,gameAlpha*(SplashExit.Active?exit.Fade:1)));
        if(SplashExit.Active&&SplashExit.Kind==HelpySplash::ExitKind::Dragonwilds){
            const float seam=a.y+height*(G::Split-G::Top)/(G::Bottom-G::Top);
            const float up=(seam-MainSurfacePosition.y+theme.Y(24))*exit.Travel,down=(MainSurfacePosition.y+MainSurfaceSize.y-seam+theme.Y(24))*exit.Travel;
            draw->AddImage(ImTextureRef(GameBrandTexture),{a.x,a.y-up},{b.x,seam-up},{G::Left,G::Top},{G::Right,G::Split},color);
            draw->AddImage(ImTextureRef(GameBrandTexture),{a.x,seam+down},{b.x,b.y+down},{G::Left,G::Split},{G::Right,G::Bottom},color);
        }else draw->AddImage(ImTextureRef(GameBrandTexture),a,b,{G::Left,G::Top},{G::Right,G::Bottom},color);
    }
    if(runeAlpha>0){const float size=artHeight;const ImVec2 a{center.x-size*.5f,center.y-size*.5f},b{a.x+size,a.y+size};
        if(SplashExit.Active&&SplashExit.Kind==HelpySplash::ExitKind::RuneSchema&&SplashSprites[0].Texture&&SplashSprites[1].Texture&&SplashSprites[2].Texture){
            DrawRuneExit(draw,a,b,theme,exit,runeAlpha);
        }else DrawThemedLogo(draw,a,b,theme,runeAlpha*(SplashExit.Active?exit.Fade:1));
    }
    if(platformAlpha>0&&hasPlatform){
        auto tint=theme.accent;tint.w=platformAlpha*(SplashExit.Active?exit.Fade:1.f);
        const float side=artHeight*.68f;
        if(platform)draw->AddImage(ImTextureRef(platform),{center.x-side*.5f,center.y-side*.5f},{center.x+side*.5f,center.y+side*.5f},{0,0},{1,1},ImGui::GetColorU32(tint));
        else HelpyImGuiTheme::DrawIcon(HelpyImGuiTheme::Icon::Server,center,side,tint);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*(SplashExit.Active?exit.Fade:1));
    ImGui::SetCursorScreenPos({origin.x,center.y+artHeight*.5f+logoGap});
    RecipeStudioPanel::CenterText("Welcome to RuneSchema");ImGui::Dummy({1,buttonGap});
    const float buttonWidth=std::min(theme.X(190),available.x*.65f);ImGui::SetCursorPosX(ImGui::GetCursorPosX()+(available.x-buttonWidth)*.5f);
    const bool controller=HelpyControllerInput::Selection.Controller;
    ImGui::BeginDisabled(SplashExit.Active);const bool entered=HelpyImGuiTheme::SoftButton(controller?"###splash-enter":"Enter###splash-enter",{buttonWidth,buttonHeight});ImGui::EndDisabled();
    if(!SplashExit.Active&&HelpyControllerInput::DefaultFocus(focusPending))focusPending=false;
    const bool controllerConfirm=controller&&ImGui::IsItemFocused()&&ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown,false);
    if(controller){const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();HelpyControllerInput::DrawGlyph({(a.x+b.x)*.5f,(a.y+b.y)*.5f},std::min(ImGui::GetFrameHeight(),buttonHeight)*.35f,0,theme.controllerGlyphs);}
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::SplashEnter=HelpyPreviewHooks::LastRect();
    HelpyPreviewHooks::SplashEnterGlyph=controller?int(HelpyControllerDevice::Resolve(theme.controllerGlyphs,HelpyControllerInput::ReportedGlyphs)[0]):-1;
    HelpyPreviewHooks::SplashEnterHovered=ImGui::IsItemHovered();
    if(entered)++HelpyPreviewHooks::SplashEnterPresses;
#endif
    ImGui::SetItemDefaultFocus();
    ImGui::Dummy({1,buttonGap});
    const auto tip=HelpySplash::Tips[HelpySplash::TipIndex(elapsed)];
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::SplashTipIndex=HelpySplash::TipIndex(elapsed);
#endif
    // Center each wrapped line, not merely the fixed-width wrapping rectangle.
    const auto centeredText=[&](const char* text,bool recordTip=false,float minimumHeight=0.f){
        const float wrap=std::min(theme.X(600),available.x*.9f),fontSize=ImGui::GetFontSize();
        const auto start=ImGui::GetCursorScreenPos();const char* cursor=text;const char* end=text+std::strlen(text);float y=start.y;
        while(cursor<end){
            const char* lineEnd=ImGui::GetFont()->CalcWordWrapPosition(fontSize,cursor,end,wrap);
            if(lineEnd==cursor)lineEnd=cursor+1;
            const float width=ImGui::CalcTextSize(cursor,lineEnd).x;
            const ImVec2 at{origin.x+(available.x-width)*.5f,y};
            draw->AddText(ImGui::GetFont(),fontSize,at,ImGui::GetColorU32(theme.textDisabled),cursor,lineEnd);
#if defined(HELPY_PREVIEW)
            if(recordTip)HelpyPreviewHooks::SplashTipLines.push_back({at.x,at.y,at.x+width,at.y+fontSize});
#endif
            y+=ImGui::GetTextLineHeightWithSpacing();cursor=lineEnd;
            while(cursor<end&&(*cursor==' '||*cursor=='\t'||*cursor=='\n'||*cursor=='\r'))++cursor;
        }
        ImGui::SetCursorScreenPos({origin.x,start.y});ImGui::Dummy({available.x,std::max(minimumHeight,y-start.y)});
    };
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::SplashTipLines.clear();HelpyPreviewHooks::SplashCenterX=center.x;HelpyPreviewHooks::ArtworkHintVisible=downloadHint;
#endif
    centeredText(tip,true,tipsHeight);
    if(downloadHint){
        centeredText("Download initial UI artwork and map filters (optional).");
        const auto centeredButton=[&](const char* label){const float width=ImGui::CalcTextSize(label).x+ImGui::GetStyle().FramePadding.x*2;ImGui::SetCursorScreenPos({center.x-width*.5f,ImGui::GetCursorScreenPos().y});return HelpyImGuiTheme::SoftButton(label,{width,0});};
        ImGui::BeginDisabled(InitialAssetsBusy());
        if(centeredButton("Download Initial Assets"))DownloadInitialAssets();
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::ArtworkDownload=HelpyPreviewHooks::LastRect();
#endif
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))PS::HelpyImGuiTheme::Tooltip("Downloads the selected UI artwork, world-map background/alignment and map filters into RuneSchema AppData. Verified files are reused. Choose groups in Settings > Updates & runtime. No game/player data is sent and no timed online polling is added.");
        if(centeredButton("Hide this prompt")){
            HelpyDownloads::DismissHint();
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::ForceArtworkHint=false;
#endif
            PushToast("Prompt hidden. Downloads remain in Settings > Updates & runtime > Initial assets.",8.0);
        }
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::ArtworkHide=HelpyPreviewHooks::LastRect();
#endif
        if(ImGui::IsItemHovered())PS::HelpyImGuiTheme::Tooltip("Hide this splash prompt. Downloads remain available in Settings > Updates & runtime > Initial assets.");
        if(HelpyDownloads::Busy()){const auto progress="Artwork: "+std::to_string(HelpyDownloads::Completed())+" / "+std::to_string(HelpyDownloads::Total())+" files";centeredText(progress.c_str());}
        else if(!downloads.Status.empty())centeredText(downloads.Status.c_str());
        if(HelpyMapCache::Busy())centeredText(HelpyMapCache::Current().Status.c_str());
    }
    const auto tipBottom=ImGui::GetCursorScreenPos().y;
    const float remaining=origin.y+available.y-tipBottom;
    if(remaining>=theme.Y(48)){
        const float logicalSize=std::min(64.f,(remaining-theme.Y(16))/std::max(.01f,theme.Scale()*theme.density));
        const auto badge=RuntimeBadgeSize(theme,logicalSize);
        ImGui::SetCursorScreenPos({center.x-badge.x*.5f,tipBottom+(remaining-badge.y)*.5f});RenderRuntimeBadge(theme,logicalSize);
    }
    ImGui::PopStyleVar();
    if(!SplashExit.Active&&(entered||(!RuntimeDetailsPanel::Open&&ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)&&(ImGui::IsKeyPressed(ImGuiKey_Enter,false)||controllerConfirm)))){
        SplashExitPlatformAlpha=platformAlpha;
        SplashExit.Begin(now,platformAlpha<1?blend/(1-platformAlpha):0.f);
    }
    if(SplashExit.Active&&SplashExit.At(now,animate!=FALSE).Finished){SplashEntered=true;CurrentPage=Page::Home;HomeRevealStarted=animate?now:now-HelpySplash::RevealSeconds;}
}

void ApplyCaptionTheme(HWND window,const HelpyImGuiTheme::Theme& theme,bool force=false,bool overlay=false,HelpyCompositionSurface* composition=nullptr,bool opaque=false) {
    const auto rgb=[](const ImVec4& color){return RGB(static_cast<BYTE>(color.x*255),static_cast<BYTE>(color.y*255),static_cast<BYTE>(color.z*255));};
    const BOOL dark=(theme.window.x+theme.window.y+theme.window.z)<1.5f;
    const COLORREF caption=rgb(theme.window),text=rgb(theme.text),border=rgb(theme.border);
    struct Caption {COLORREF Color,Text,Border;BYTE Opacity;BOOL Dark;bool operator==(const Caption&)const=default;};
    static std::unordered_map<HWND,Caption> captions;
    const float presentationOpacity=opaque||(overlay&&composition&&composition->Active())?1.f:overlay?std::clamp(theme.overlayOpacity,.60f,1.f):HelpyBackgrounds::Opaque()?1.0f:std::clamp(theme.windowOpacity,0.60f,1.0f);
    const auto opacity=static_cast<BYTE>(presentationOpacity*255);
    const Caption next{caption,text,border,opacity,dark};
    if(composition&&composition->Active())composition->Opacity(presentationOpacity);
    if(const auto found=captions.find(window);!force&&found!=captions.end()&&found->second==next)return;
    std::erase_if(captions,[](const auto& value){return !IsWindow(value.first);});captions.insert_or_assign(window,next);
    if(!composition||!composition->Active()){SetWindowLongPtrW(window,GWL_EXSTYLE,GetWindowLongPtrW(window,GWL_EXSTYLE)|WS_EX_LAYERED);SetLayeredWindowAttributes(window,0,opacity,LWA_ALPHA);}
    DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
    DwmSetWindowAttribute(window,35,&caption,sizeof(caption));
    DwmSetWindowAttribute(window,36,&text,sizeof(text));
    DwmSetWindowAttribute(window,34,&border,sizeof(border));
}

struct UserColorPreset { std::string Name; nlohmann::json Colors; };

void CopyThemeColors(HelpyImGuiTheme::Theme& dst,const HelpyImGuiTheme::Theme& src) {
#define COPY_COLOR(name) dst.name=src.name
    COPY_COLOR(window);COPY_COLOR(panel);COPY_COLOR(panelAlt);COPY_COLOR(navigation);COPY_COLOR(navigationHover);COPY_COLOR(navigationActive);
    COPY_COLOR(accent);COPY_COLOR(accentHover);COPY_COLOR(accentActive);COPY_COLOR(onAccent);COPY_COLOR(text);COPY_COLOR(textDisabled);
    COPY_COLOR(control);COPY_COLOR(controlHover);COPY_COLOR(controlActive);COPY_COLOR(button);COPY_COLOR(buttonHover);COPY_COLOR(buttonActive);
    COPY_COLOR(selection);COPY_COLOR(border);COPY_COLOR(separator);COPY_COLOR(scrollbarTrack);COPY_COLOR(scrollbar);COPY_COLOR(scrollbarHover);COPY_COLOR(scrollbarActive);
    COPY_COLOR(icon);COPY_COLOR(success);COPY_COLOR(warning);COPY_COLOR(error);COPY_COLOR(info);COPY_COLOR(scrollFade);
#undef COPY_COLOR
}
nlohmann::json ThemeColorsJson(const HelpyImGuiTheme::Theme& t) {
    using HelpyImGuiTheme::ColorJson;
    return {
        {"window",ColorJson(t.window)},{"panel",ColorJson(t.panel)},{"panelAlt",ColorJson(t.panelAlt)},
        {"navigation",ColorJson(t.navigation)},{"navigationHover",ColorJson(t.navigationHover)},{"navigationActive",ColorJson(t.navigationActive)},
        {"accent",ColorJson(t.accent)},{"accentHover",ColorJson(t.accentHover)},{"accentActive",ColorJson(t.accentActive)},{"onAccent",ColorJson(t.onAccent)},
        {"text",ColorJson(t.text)},{"textDisabled",ColorJson(t.textDisabled)},
        {"control",ColorJson(t.control)},{"controlHover",ColorJson(t.controlHover)},{"controlActive",ColorJson(t.controlActive)},
        {"button",ColorJson(t.button)},{"buttonHover",ColorJson(t.buttonHover)},{"buttonActive",ColorJson(t.buttonActive)},
        {"selection",ColorJson(t.selection)},{"border",ColorJson(t.border)},{"separator",ColorJson(t.separator)},
        {"scrollbarTrack",ColorJson(t.scrollbarTrack)},{"scrollbar",ColorJson(t.scrollbar)},{"scrollbarHover",ColorJson(t.scrollbarHover)},{"scrollbarActive",ColorJson(t.scrollbarActive)},
        {"icon",ColorJson(t.icon)},{"success",ColorJson(t.success)},{"warning",ColorJson(t.warning)},{"error",ColorJson(t.error)},{"info",ColorJson(t.info)},{"scrollFade",ColorJson(t.scrollFade)}
    };
}
void ApplyThemeColorsJson(HelpyImGuiTheme::Theme& t,const nlohmann::json& c) {
    if(!c.contains("onAccent"))t.onAccent=HelpyImGuiTheme::ReadColor(c,"text",t.text);
#define READ_COLOR(name) t.name=HelpyImGuiTheme::ReadColor(c,#name,t.name)
    READ_COLOR(window);READ_COLOR(panel);READ_COLOR(panelAlt);READ_COLOR(navigation);READ_COLOR(navigationHover);READ_COLOR(navigationActive);
    READ_COLOR(accent);READ_COLOR(accentHover);READ_COLOR(accentActive);READ_COLOR(onAccent);READ_COLOR(text);READ_COLOR(textDisabled);
    READ_COLOR(control);READ_COLOR(controlHover);READ_COLOR(controlActive);READ_COLOR(button);READ_COLOR(buttonHover);READ_COLOR(buttonActive);
    READ_COLOR(selection);READ_COLOR(border);READ_COLOR(separator);READ_COLOR(scrollbarTrack);READ_COLOR(scrollbar);READ_COLOR(scrollbarHover);READ_COLOR(scrollbarActive);
    READ_COLOR(icon);READ_COLOR(success);READ_COLOR(warning);READ_COLOR(error);READ_COLOR(info);READ_COLOR(scrollFade);
#undef READ_COLOR
}
std::filesystem::path ThemePresetPath() {
    return HelpyImGuiTheme::FilePath().parent_path()/"theme-presets.jsonc";
}
std::vector<UserColorPreset> LoadUserColorPresets() {
    std::vector<UserColorPreset> result;const auto file=ThemePresetPath();
    try {
        if(!std::filesystem::is_regular_file(file))return result;
        const auto doc=nlohmann::json::parse(ConfigFiles::Read(file),nullptr,true,true);
        const auto entries=doc.value("presets",nlohmann::json::array());if(!entries.is_array())return result;
        for(const auto& entry:entries) {
            if(!entry.is_object())continue;const auto name=entry.value("name",std::string{});
            const auto colors=entry.value("colors",nlohmann::json::object());
            if(!name.empty()&&name.size()<=64&&colors.is_object())result.push_back({name,colors});
        }
    } catch(...) {}
    return result;
}
bool SaveUserColorPresets(const std::vector<UserColorPreset>& presets) {
    try {
        nlohmann::json entries=nlohmann::json::array();
        for(const auto& p:presets)entries.push_back({{"name",p.Name},{"colors",p.Colors}});
        ConfigFiles::Write(ThemePresetPath(),"// RSMK user color presets.\n"+nlohmann::json{{"version",1},{"presets",entries}}.dump(2)+"\n");
        return true;
    } catch(...) {return false;}
}
std::string TrimPresetName(std::string name) {
    const auto first=name.find_first_not_of(" \t\r\n");if(first==std::string::npos)return {};
    const auto last=name.find_last_not_of(" \t\r\n");name=name.substr(first,last-first+1);if(name.size()>48)name.resize(48);return name;
}
constexpr const char* BuiltinColorPresetNames[]={
    "OldSchool RuneScape","RuneSchema .7","Dark Mode","Light Mode",
    "Cyberpunk","Light Sky","Dark Sky","Mid Sky","Dragonwilds Sync"
};
HelpyImGuiTheme::Theme BuiltinColorPreset(int index) {
    using T=HelpyImGuiTheme::Theme;T t{};
    const auto C=[](float r,float g,float b,float a=1.0f){return ImVec4(r,g,b,a);};
    switch(index) {
    case 0:
        t.window=C(0x2E/255.0f,0x2C/255.0f,0x29/255.0f);t.panel=C(0x46/255.0f,0x43/255.0f,0x3A/255.0f);t.panelAlt=C(0x3E/255.0f,0x35/255.0f,0x30/255.0f);t.navigation=C(0x2A/255.0f,0x28/255.0f,0x24/255.0f);
        t.navigationHover=C(0x52/255.0f,0x49/255.0f,0x3F/255.0f);t.navigationActive=C(0x6B/255.0f,0x58/255.0f,0x40/255.0f);t.accent=C(0xD8/255.0f,0xA8/255.0f,0x1E/255.0f);t.accentHover=C(0xE8/255.0f,0xBE/255.0f,0x4A/255.0f);t.accentActive=C(0xB7/255.0f,0x86/255.0f,0x16/255.0f);
        t.text=C(0xF1/255.0f,0xCC/255.0f,0x4A/255.0f);t.textDisabled=C(0xA9/255.0f,0x93/255.0f,0x61/255.0f);t.control=C(0x3E/255.0f,0x35/255.0f,0x30/255.0f);t.controlHover=C(0x52/255.0f,0x49/255.0f,0x3F/255.0f);t.controlActive=C(0x6B/255.0f,0x58/255.0f,0x40/255.0f);
        t.button=C(0x3E/255.0f,0x35/255.0f,0x30/255.0f);t.buttonHover=C(0x6B/255.0f,0x58/255.0f,0x40/255.0f);t.buttonActive=C(0x7B/255.0f,0x67/255.0f,0x4B/255.0f);t.selection=C(0xC4/255.0f,0xB4/255.0f,0x8C/255.0f,0.28f);t.border=C(0x47/255.0f,0x47/255.0f,0x45/255.0f);t.separator=C(0x1C/255.0f,0x16/255.0f,0x12/255.0f);
        t.scrollbarTrack=C(0x2A/255.0f,0x28/255.0f,0x24/255.0f);t.scrollbar=C(0x47/255.0f,0x47/255.0f,0x45/255.0f);t.scrollbarHover=C(0x6B/255.0f,0x58/255.0f,0x40/255.0f);t.scrollbarActive=C(0xC4/255.0f,0xB4/255.0f,0x8C/255.0f);t.icon=C(0xE0/255.0f,0xB1/255.0f,0x2F/255.0f);
        t.success=C(0x5E/255.0f,0xA8/255.0f,0x64/255.0f);t.warning=C(0xE0/255.0f,0xB1/255.0f,0x2F/255.0f);t.error=C(0xBF/255.0f,0x55/255.0f,0x4C/255.0f);t.info=C(0x7E/255.0f,0xA8/255.0f,0xC9/255.0f);t.scrollFade=C(0x2E/255.0f,0x2C/255.0f,0x29/255.0f,.88f);break;
    case 1: ApplyThemeColorsJson(t,HelpyImGuiTheme::LegacyDefaultDocument().at("colors"));break;
    case 2:
        t.window=C(.025f,.027f,.029f);t.panel=C(.040f,.043f,.046f);t.panelAlt=C(.058f,.061f,.064f);t.navigation=C(.031f,.033f,.035f);
        t.navigationHover=C(.090f,.098f,.094f);t.navigationActive=C(.115f,.128f,.120f);t.accent=C(.330f,.470f,.390f);t.accentHover=C(.405f,.560f,.470f);t.accentActive=C(.260f,.390f,.320f);
        t.text=C(.790f,.800f,.770f);t.textDisabled=C(.455f,.465f,.445f);t.control=C(.075f,.080f,.082f);t.controlHover=C(.105f,.112f,.112f);t.controlActive=C(.135f,.145f,.142f);
        t.button=C(.085f,.092f,.092f);t.buttonHover=C(.210f,.300f,.250f);t.buttonActive=C(.175f,.250f,.210f);t.selection=C(.170f,.255f,.210f);t.border=C(.145f,.150f,.148f);t.separator=C(.110f,.115f,.113f);
        t.scrollbarTrack=C(.030f,.032f,.033f);t.scrollbar=C(.125f,.132f,.130f);t.scrollbarHover=C(.210f,.265f,.235f);t.scrollbarActive=C(.275f,.350f,.305f);t.icon=C(.610f,.665f,.625f);
        t.success=C(.350f,.620f,.410f);t.warning=C(.780f,.610f,.300f);t.error=C(.720f,.350f,.350f);t.info=C(.390f,.570f,.650f);t.scrollFade=C(.025f,.027f,.029f,.90f);break;
    case 3:
        t.window=C(.930f,.935f,.945f);t.panel=C(.975f,.978f,.984f);t.panelAlt=C(.895f,.905f,.920f);t.navigation=C(.865f,.875f,.895f);
        t.navigationHover=C(.775f,.800f,.850f);t.navigationActive=C(.675f,.715f,.805f);t.accent=C(.355f,.315f,.650f);t.accentHover=C(.430f,.390f,.760f);t.accentActive=C(.285f,.250f,.555f);
        t.text=C(.115f,.120f,.145f);t.textDisabled=C(.415f,.425f,.465f);t.control=C(.845f,.855f,.875f);t.controlHover=C(.795f,.810f,.840f);t.controlActive=C(.735f,.755f,.800f);
        t.button=C(.820f,.830f,.855f);t.buttonHover=C(.665f,.625f,.860f);t.buttonActive=C(.545f,.500f,.765f);t.selection=C(.700f,.675f,.875f,.75f);t.border=C(.655f,.670f,.710f);t.separator=C(.760f,.770f,.795f);
        t.scrollbarTrack=C(.885f,.892f,.905f);t.scrollbar=C(.650f,.665f,.700f);t.scrollbarHover=C(.500f,.485f,.675f);t.scrollbarActive=C(.405f,.380f,.610f);t.icon=C(.305f,.300f,.400f);
        t.success=C(.195f,.560f,.315f);t.warning=C(.735f,.500f,.110f);t.error=C(.745f,.245f,.270f);t.info=C(.190f,.475f,.735f);t.scrollFade=C(.930f,.935f,.945f,.88f);break;
    case 4:
        t.window=C(.018f,.020f,.045f);t.panel=C(.028f,.034f,.070f);t.panelAlt=C(.045f,.050f,.095f);t.navigation=C(.020f,.023f,.055f);
        t.navigationHover=C(.095f,.055f,.145f);t.navigationActive=C(.175f,.040f,.215f);t.accent=C(.000f,.880f,.950f);t.accentHover=C(.250f,.980f,1.000f);t.accentActive=C(.000f,.630f,.720f);
        t.text=C(.900f,.950f,.975f);t.textDisabled=C(.495f,.555f,.625f);t.control=C(.060f,.070f,.120f);t.controlHover=C(.095f,.110f,.180f);t.controlActive=C(.145f,.080f,.220f);
        t.button=C(.070f,.075f,.135f);t.buttonHover=C(.835f,.040f,.645f);t.buttonActive=C(.600f,.020f,.470f);t.selection=C(.220f,.060f,.350f,.90f);t.border=C(.120f,.520f,.610f);t.separator=C(.090f,.260f,.330f);
        t.scrollbarTrack=C(.020f,.025f,.055f);t.scrollbar=C(.080f,.300f,.370f);t.scrollbarHover=C(.000f,.650f,.740f);t.scrollbarActive=C(.850f,.055f,.660f);t.icon=C(.100f,.900f,.950f);
        t.success=C(.150f,.950f,.545f);t.warning=C(.970f,.820f,.120f);t.error=C(.980f,.145f,.390f);t.info=C(.050f,.780f,1.000f);t.scrollFade=C(.018f,.020f,.045f,.90f);break;
    case 5:
        t.window=C(.855f,.925f,.975f);t.panel=C(.925f,.960f,.988f);t.panelAlt=C(.790f,.885f,.950f);t.navigation=C(.755f,.860f,.935f);
        t.navigationHover=C(.640f,.795f,.910f);t.navigationActive=C(.505f,.700f,.865f);t.accent=C(.160f,.545f,.825f);t.accentHover=C(.245f,.650f,.920f);t.accentActive=C(.105f,.430f,.700f);
        t.text=C(.090f,.185f,.260f);t.textDisabled=C(.350f,.470f,.550f);t.control=C(.760f,.865f,.935f);t.controlHover=C(.690f,.825f,.915f);t.controlActive=C(.590f,.755f,.875f);
        t.button=C(.705f,.835f,.925f);t.buttonHover=C(.365f,.690f,.900f);t.buttonActive=C(.225f,.565f,.820f);t.selection=C(.440f,.745f,.925f,.72f);t.border=C(.455f,.675f,.805f);t.separator=C(.620f,.790f,.885f);
        t.scrollbarTrack=C(.825f,.900f,.950f);t.scrollbar=C(.505f,.705f,.830f);t.scrollbarHover=C(.300f,.610f,.820f);t.scrollbarActive=C(.185f,.505f,.750f);t.icon=C(.190f,.470f,.690f);
        t.success=C(.165f,.585f,.370f);t.warning=C(.800f,.570f,.130f);t.error=C(.780f,.275f,.310f);t.info=C(.105f,.510f,.825f);t.scrollFade=C(.855f,.925f,.975f,.88f);break;
    case 6:
        t.window=C(.025f,.055f,.090f);t.panel=C(.040f,.080f,.125f);t.panelAlt=C(.060f,.110f,.165f);t.navigation=C(.030f,.065f,.105f);
        t.navigationHover=C(.080f,.170f,.250f);t.navigationActive=C(.090f,.235f,.355f);t.accent=C(.190f,.610f,.900f);t.accentHover=C(.320f,.735f,.985f);t.accentActive=C(.120f,.480f,.760f);
        t.text=C(.880f,.935f,.970f);t.textDisabled=C(.480f,.590f,.675f);t.control=C(.070f,.125f,.180f);t.controlHover=C(.100f,.175f,.245f);t.controlActive=C(.115f,.220f,.320f);
        t.button=C(.075f,.145f,.210f);t.buttonHover=C(.175f,.525f,.790f);t.buttonActive=C(.115f,.415f,.670f);t.selection=C(.110f,.330f,.500f);t.border=C(.120f,.280f,.390f);t.separator=C(.080f,.205f,.295f);
        t.scrollbarTrack=C(.020f,.050f,.080f);t.scrollbar=C(.100f,.245f,.335f);t.scrollbarHover=C(.135f,.410f,.565f);t.scrollbarActive=C(.180f,.565f,.755f);t.icon=C(.480f,.770f,.930f);
        t.success=C(.300f,.730f,.500f);t.warning=C(.930f,.700f,.245f);t.error=C(.900f,.340f,.390f);t.info=C(.285f,.675f,.950f);t.scrollFade=C(.025f,.055f,.090f,.90f);break;
    case 7:
        t.window=C(.170f,.285f,.390f);t.panel=C(.205f,.335f,.450f);t.panelAlt=C(.245f,.385f,.505f);t.navigation=C(.145f,.250f,.345f);
        t.navigationHover=C(.260f,.440f,.575f);t.navigationActive=C(.285f,.510f,.675f);t.accent=C(.390f,.740f,.955f);t.accentHover=C(.535f,.825f,1.000f);t.accentActive=C(.285f,.620f,.875f);
        t.text=C(.925f,.960f,.980f);t.textDisabled=C(.650f,.735f,.790f);t.control=C(.255f,.400f,.520f);t.controlHover=C(.300f,.465f,.600f);t.controlActive=C(.340f,.525f,.670f);
        t.button=C(.270f,.425f,.550f);t.buttonHover=C(.350f,.650f,.845f);t.buttonActive=C(.270f,.545f,.760f);t.selection=C(.315f,.575f,.745f);t.border=C(.380f,.540f,.650f);t.separator=C(.310f,.455f,.565f);
        t.scrollbarTrack=C(.145f,.255f,.350f);t.scrollbar=C(.330f,.495f,.610f);t.scrollbarHover=C(.390f,.635f,.790f);t.scrollbarActive=C(.455f,.735f,.900f);t.icon=C(.650f,.845f,.950f);
        t.success=C(.440f,.790f,.570f);t.warning=C(.965f,.765f,.350f);t.error=C(.940f,.450f,.475f);t.info=C(.505f,.790f,.980f);t.scrollFade=C(.170f,.285f,.390f,.88f);break;
    default: break;
    }
    return t;
}

void RenderAuthorToolsDownload(){
    ImGui::SeparatorText("Authoring tools");
    ImGui::TextWrapped("Build installed-mod caches with the game open or closed. Close the game before creating packages.");
    ImGui::BeginDisabled(HelpyDownloads::Busy());
    if(HelpyImGuiTheme::SoftButton("Download authoring tools ZIP"))HelpyDownloads::StartAuthorTools();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AuthorToolsDownload=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndDisabled();
    HelpyMenu::NextControl("More");if(HelpyMenu::BeginMore("authoring-download")){
    if(HelpyImGuiTheme::SoftButton("Open authoring-tools folder")){
        const auto folder=HelpyDownloads::AuthorToolsFolder();std::error_code error;std::filesystem::create_directories(folder,error);
        if(!error)ShellExecuteW(nullptr,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        else PushToast("Could not open the authoring-tools folder: "+error.message(),4);
    }
    ImGui::TextLinkOpenURL("Usage walkthrough","https://gh0sted5456-us.github.io/RuneSchema/modders/offline-helpy-cache/");
        ImGui::EndPopup();
    }
    if(HelpyDownloads::Busy()){
        ImGui::TextDisabled("Downloads: %u / %u",HelpyDownloads::Completed(),HelpyDownloads::Total());ImGui::SameLine();
        if(ImGui::SmallButton("Cancel download"))HelpyDownloads::Cancel();
    }
    if(!HelpyDownloads::Current().Status.empty())ImGui::TextWrapped("%s",HelpyDownloads::Current().Status.c_str());
    if(!HelpyDownloads::Current().AuthorTools.empty())ImGui::TextDisabled("Saved: RuneSchema-Authoring-Tools.zip");
    ImGui::Spacing();
}
void RenderIconCacheSettings(bool advanced,bool expanded=false) {
    if(!expanded&&!ImGui::CollapsingHeader("Item cache"))return;
    CatalogProgressView::Render(SpawnToolsPanel::UiSnapshot);
    if(HelpyImGuiTheme::SoftButton("Open as a window"))HelpyIconPacks::Open=true;
    if(HelpyIconPacks::Advanced){
    static bool acknowledgeFullScan=false;
    HelpyImGuiTheme::Toggle("Allow full scan to load additional candidate assets",&acknowledgeFullScan);
    ImGui::BeginDisabled(!acknowledgeFullScan||HelpyIconPacks::Busy()||HelpyIconPacks::Building()||SpawnToolRequests::IsWaiting()||!SpawnToolRequests::IsAvailable()||SpawnToolsPanel::UiSnapshot.value("_CatalogIndexing",false));
    if(ImGui::Button("Full scan game catalogue")){if(SpawnToolRequests::TrySubmit({{"Action","IndexQuickCatalog"},{"_Source","HelpySettings"}}))acknowledgeFullScan=false;}
    ImGui::EndDisabled();
    ImGui::TextWrapped("Full scan discovers catalogue entries. Use Build & export game icons below for a portable, pre-mapped thumbnail pack, or import a shared pack to avoid recapturing its icons.");
    }
    // Storage: what is kept on disk, how much it uses, and cleaning it, in one card above the cache actions.
    static ItemIconCache::DiskStats stats{};static PS::ProcessExitFuture<ItemIconCache::DiskStats> statsWorker;static bool measured=false;static std::filesystem::path measuredFolder;
    const auto folder=ItemIconCache::ActiveDiskFolder();if(folder!=measuredFolder){measured=false;stats={};}
    if(statsWorker.valid()&&statsWorker.wait_for(std::chrono::seconds(0))==std::future_status::ready){try{stats=statsWorker.get();measured=folder==measuredFolder;}catch(...){measured=false;}}
    if(HelpyImGuiTheme::BeginCard("##icon-storage","Icon storage","Icons are kept on disk so items show pictures straight away next time.")){
        bool persistent=HelpyRuntimePreferences::IconCacheLimitMB.load()>0;
        ImGui::BeginDisabled(HelpyIconPacks::Building()||HelpyIconPacks::Busy());
        if(HelpyImGuiTheme::Toggle("Keep icons between launches",&persistent)){HelpyRuntimePreferences::IconCacheLimitMB.store(persistent?200:0);HelpyImGuiTheme::SaveCurrent();}
        if(advanced&&persistent){int megabytes=HelpyRuntimePreferences::IconCacheLimitMB.load();ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(160));
            if(ImGui::InputInt("Cache limit (MB)",&megabytes,16,128)){HelpyRuntimePreferences::IconCacheLimitMB.store(std::clamp(megabytes,1,16384));HelpyImGuiTheme::SaveCurrent();}}
        ImGui::EndDisabled();
        if(measured)ImGui::Text("%.2f MB · %zu icons",static_cast<double>(stats.Bytes)/(1024.0*1024.0),stats.Files);else ImGui::TextDisabled(statsWorker.valid()?"Measuring…":"Usage not measured yet");
        ImGui::SameLine();ImGui::BeginDisabled(statsWorker.valid());
        if(ImGui::SmallButton("Measure")){measuredFolder=folder;statsWorker=std::async(std::launch::async,[folder]{return ItemIconCache::ScanDiskStats(folder);});}ImGui::EndDisabled();
        ImGui::SameLine();ImGui::BeginDisabled(HelpyIconPacks::Busy()||HelpyIconPacks::Building());
        if(ImGui::SmallButton("Clean icon cache")){const bool ok=ItemIconCache::CleanDiskCache();stats={};measured=false;measuredFolder.clear();PushToast(ok?"Icon cache cleaned. Visible icons can be cached again.":"Some cache files could not be removed.",3.0);}
        ImGui::EndDisabled();
    }HelpyImGuiTheme::EndCard();
    HelpyIconPacks::Render(SpawnToolsPanel::UiSnapshot.value("_CatalogIndexing",false));
}
void RenderUpdatesAndRuntime(const HelpyImGuiTheme::Theme& t) {
    static int section=0;constexpr std::array labels{"Resources","RuneSchema","UE4SS"};
    HelpyMenu::Tabs("update-settings",labels,section);if(!HelpyMenu::BeginBody("Update settings body",section)){HelpyMenu::EndBody();return;}
    using namespace RuneSchemaUpdateInfo;
    const auto& state=HelpyUpdates::Current();auto& theme=HelpyImGuiTheme::Current;
    if(section==0){
    ImGui::SeparatorText("Helpy data and artwork");
    bool assetSettingsChanged=false;
    assetSettingsChanged|=HelpyImGuiTheme::Toggle("UI artwork (GitHub)",&theme.updateArtwork);
    assetSettingsChanged|=HelpyImGuiTheme::Toggle("World map and alignment (GitHub)",&theme.updateWorldMap);
    assetSettingsChanged|=HelpyImGuiTheme::Toggle("Map filters and icons (Wiki / Wildsforge)",&theme.updateMapFilters);
    if(assetSettingsChanged)HelpyImGuiTheme::SaveCurrent();
    ImGui::BeginDisabled(InitialAssetsBusy());
    ImGui::BeginDisabled(!theme.updateArtwork&&!theme.updateWorldMap&&!theme.updateMapFilters);
    if(HelpyImGuiTheme::SoftButton("Update selected"))DownloadInitialAssets();
    ImGui::EndDisabled();ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Update all"))DownloadInitialAssets(true);
    ImGui::EndDisabled();
    if(HelpyDownloads::Busy()||HelpyMapCache::Busy()||HelpyWikiIcons::Busy()){ImGui::SameLine();if(ImGui::SmallButton("Cancel asset updates")){PendingWikiInitialAssets=false;HelpyDownloads::Cancel();HelpyMapCache::Cancel();HelpyWikiIcons::Cancel();}}
    ImGui::TextWrapped("Choose one dependency or update them together. The world map includes validated coordinate alignment for clients and servers. Verified local files are reused; there are no timed online checks for these assets. Item caches remain separate.");
    auto& mapAssets=HelpyMapCache::Current();
    if(HelpyImGuiTheme::Toggle("Update map filters after confirmed game patches",&mapAssets.Filters.UpdateAfterGamePatch))HelpyMapCache::SaveFilters();
    if(!mapAssets.Status.empty())ImGui::TextWrapped("%s",mapAssets.Status.c_str());
    if(!HelpyDownloads::Current().Status.empty())ImGui::TextWrapped("%s",HelpyDownloads::Current().Status.c_str());
    }
    if(section==1){
    ImGui::SeparatorText("RuneSchema updates");
    ImGui::Text("Installed: %s",HelpyEnvironment::RuneSchemaVersion.empty()?"Not reported":HelpyEnvironment::RuneSchemaVersion.c_str());
    if(HelpyImGuiTheme::Toggle("Check automatically once a day when Helpy opens",&theme.automaticUpdateChecks)){
        if(!theme.automaticUpdateChecks)HelpyUpdates::Cancel();HelpyImGuiTheme::SaveCurrent();
    }
    ImGui::TextWrapped("Public GitHub versions and Steam update announcements. Background checks read metadata; no game/player data is sent. Hotfix downloads require your action in Notifications with the game closed.");
    const auto row=[&](const char* source,const std::string& version,const std::string& error){
        ImGui::TextUnformatted(source);
        if(!error.empty())ImGui::TextColored(t.warning,"Unable to verify: %s",error.c_str());
        else if(version.empty())ImGui::TextDisabled("Not checked yet");
        else {const auto comparison=Compare(HelpyEnvironment::RuneSchemaVersion,version);
            ImGui::TextColored(comparison==Comparison::Newer?t.warning:t.text,"%s · %s",version.c_str(),Label(comparison));}
    };
    row("GitHub main branch",state.MainVersion,state.MainError);row("Latest published stable release",state.ReleaseVersion,state.ReleaseError);
    row("Emergency hotfix",state.Hotfix.is_object()?state.Hotfix.value("tag_name",std::string{}):std::string{},state.HotfixError);
    if(HelpyUpdates::Busy())ImGui::ProgressBar(-static_cast<float>(ImGui::GetTime()),{-1,0},HelpyUpdates::Stage()<2?"Checking main branch...":HelpyUpdates::Stage()<3?"Checking latest release...":"Checking Steam update news...");
    ImGui::BeginDisabled(HelpyUpdates::Busy()||HelpyUpdates::CooldownSeconds()>0||!HelpyEnvironment::UpdateChecksAvailable);
    if(HelpyImGuiTheme::SoftButton("Check now"))HelpyUpdates::Start(HelpyEnvironment::RuneSchemaVersion);
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)&&HelpyUpdates::CooldownSeconds()>0)PS::HelpyImGuiTheme::Tooltip("Next manual check in %d seconds",HelpyUpdates::CooldownSeconds());
    const auto link=[&](const char* label,const wchar_t* url){if(HelpyImGuiTheme::SoftButton(label))ShellExecuteW(nullptr,L"open",url,nullptr,nullptr,SW_SHOWNORMAL);};
    ImGui::SameLine();link("GitHub releases",GitHubLatestUrl);
    ImGui::SameLine();link("Main branch",L"https://github.com/gh0sted5456-us/RuneSchema/tree/main");
    link("Nexus Mods",NexusFilesUrl);ImGui::SameLine();link("CurseForge",CurseForgeFilesUrl);
    ImGui::TextWrapped("Automatic checks use GitHub. Download links open in your browser.");
    if(state.CheckedAt){const auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        ImGui::TextDisabled("Last check: %lld minute(s) ago · cached between launches",std::max<std::int64_t>(0,(now-state.CheckedAt)/60));}
    if(!state.CacheError.empty())ImGui::TextWrapped("%s",state.CacheError.c_str());
    }
    if(section==2){
    ImGui::SeparatorText("Loaded UE4SS host");
    ImGui::TextWrapped("Build: %s",HelpyEnvironment::UE4SS.value("Build",std::string("Not reported")).c_str());
    ImGui::TextWrapped("Detection: %s",HelpyEnvironment::UE4SS.value("Source",std::string("Unavailable")).c_str());
    ImGui::TextWrapped("Capabilities: %s",HelpyEnvironment::UE4SS.value("Capabilities",std::string("Unavailable")).c_str());
    ImGui::TextWrapped("No build-number ceiling: newer hosts are not rejected by version. They must retain RuneSchema's required C++ exports and ABI. Missing optional capabilities use fallbacks; future breaking ABI changes may require a new RuneSchema build. UE4SS.dll is never replaced by this updater.");
    }HelpyMenu::EndBody();
}
void RenderDiagnosticsSettings(const HelpyImGuiTheme::Theme& t) {
    static int section=0;constexpr std::array labels{"Alerts","History","Muted","Performance"};
    HelpyMenu::Tabs("diagnostic-settings",labels,section);if(!HelpyMenu::BeginBody("Diagnostic settings body",section)){HelpyMenu::EndBody();return;}
    static bool pendingSave=false;bool changed=false;
    auto& theme=HelpyImGuiTheme::Current;
    if(section==0){
    ImGui::SeparatorText("Diagnostic notifications");
    changed|=HelpyImGuiTheme::Toggle("Enable on-screen log toasts",&theme.diagnosticToastsEnabled);
    changed|=HelpyImGuiTheme::Toggle("Show routine registry synchronization notices",&theme.diagnosticRegistryActivity);
    changed|=HelpyImGuiTheme::Toggle("Show RuneSchema Gamer Points popups",&theme.achievementPopups);
    changed|=HelpyImGuiTheme::Toggle("Play Gamer Points chime",&theme.achievementSound);
    ImGui::TextWrapped("Registry handshakes and nonblocking content differences stay in Diagnostics by default. Blocked operations, unrelated warnings and errors still appear.");
    ImGui::SetNextItemWidth(t.X(250));
    changed|=ImGui::SliderInt("Maximum visible toasts",&theme.diagnosticToastLimit,1,10);
    ImGui::SetNextItemWidth(t.X(250));
    changed|=ImGui::SliderInt("Toast duration (seconds)",&theme.diagnosticToastDuration,2,15);
    ImGui::TextWrapped("Repeated messages are grouped and overflowing notifications are summarized. Notifications while Helpy is closed remain click-through and do not steal game focus.");
    if(ImGui::SmallButton("Reset notification defaults")){
        const HelpyImGuiTheme::Theme defaults{};
        theme.diagnosticToastsEnabled=defaults.diagnosticToastsEnabled;
        theme.achievementPopups=defaults.achievementPopups;
        theme.achievementSound=defaults.achievementSound;
        theme.diagnosticRegistryActivity=defaults.diagnosticRegistryActivity;
        theme.diagnosticToastLimit=defaults.diagnosticToastLimit;
        theme.diagnosticToastDuration=defaults.diagnosticToastDuration;
        changed=true;
    }
    ImGui::SeparatorText("Diagnostic presentation");
    changed|=HelpyImGuiTheme::Toggle("Open raw / DMP-style technical details by default",&theme.diagnosticDeveloperMode);
    ImGui::TextWrapped("Diagnostics panels use the shared Appearance spacing, colors and window/background opacity controls. Adjust padding or opacity in Settings > Appearance.");
    if(ImGui::SmallButton("Reset presentation defaults")){
        const HelpyImGuiTheme::Theme defaults{};
        theme.diagnosticDeveloperMode=defaults.diagnosticDeveloperMode;
        changed=true;
    }
    // Same keys in the same ui.jsonc file as M4. This is a relocation of the
    // controls, not a settings migration or a separate configuration source.
    }
    if(section==1){
    ImGui::SeparatorText("Diagnostic history");
    int days=theme.diagnosticHistoryDays,sessions=theme.diagnosticHistorySessions,mb=theme.diagnosticHistoryMB;
    ImGui::SetNextItemWidth(t.X(250));changed|=ImGui::SliderInt("Retain history (days)",&days,1,365);
    ImGui::SetNextItemWidth(t.X(250));changed|=ImGui::SliderInt("Saved sessions",&sessions,1,100);
    ImGui::SetNextItemWidth(t.X(250));changed|=ImGui::SliderInt("Maximum history storage (MB)",&mb,5,500);
    if(days!=theme.diagnosticHistoryDays||sessions!=theme.diagnosticHistorySessions||mb!=theme.diagnosticHistoryMB){
        theme.diagnosticHistoryDays=days;theme.diagnosticHistorySessions=sessions;theme.diagnosticHistoryMB=mb;
        DiagnosticHistory.SetRetention({days,sessions,mb});
        pendingSave=true;
    }
    ImGui::TextWrapped("The oldest saved sessions are pruned when any limit is reached. Original RuneSchema logs and mute rules are not deleted.");
    if(!DiagnosticHistory.Error().empty())ImGui::TextColored(t.warning,"%s",DiagnosticHistory.Error().c_str());
    if(ImGui::SmallButton("Clear saved sessions"))ImGui::OpenPopup("Delete diagnostic history?");
    if(HelpyImGuiTheme::BeginCenteredModal("Delete diagnostic history?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::TextWrapped("Delete previously saved diagnostic sessions? This does not delete RuneSchema.log or persistent mute rules.");
        if(ImGui::Button("Delete saved history")){DiagnosticHistory.ClearHistory();ImGui::CloseCurrentPopup();}
        ImGui::SameLine();if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    }
    if(section==2){
    ImGui::SeparatorText("Silenced warnings & muted notifications");
    bool silenceResolver=DiagnosticMutes.SilenceItemResolverActive();
    if(HelpyImGuiTheme::Toggle("Silence failed item/icon resolver warnings",&silenceResolver))DiagnosticMutes.SetSilenceItemResolver(silenceResolver);
    ImGui::TextDisabled("Hides failed Helpy icon resolver, UE4SS object-path resolver, and RS-ITEM-002 warnings from Diagnostics and pop-ups.");
    ImGui::Spacing();
    const auto& rules=DiagnosticMutes.Rules();
    if(rules.empty())ImGui::TextDisabled("No silenced warnings or muted diagnostic notifications.");
    for(std::size_t i=0;i<rules.size();++i){
        const auto& rule=rules[i];ImGui::PushID(static_cast<int>(i));
        ImGui::TextWrapped("[%s] %s - %s - %s | %llu suppressed",
            rule.HideInDiagnostics?"Silenced in Diagnostics":"Toasts only",
            DiagnosticCenterMutes::Name(rule.Kind),
            LiveLog::Label(rule.Severity),DiagnosticCenterMutes::Name(rule.Lifetime),
            static_cast<unsigned long long>(rule.Suppressed));
        if(!rule.Label.empty())ImGui::TextWrapped("Matching: %s",rule.Label.c_str());
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Exact, code, message-family, or category match and severity are preserved; original logs are never modified.");
        if(ImGui::SmallButton(rule.HideInDiagnostics?"Unsilence":"Unmute")){DiagnosticMutes.Remove(i);ImGui::PopID();break;}
        ImGui::PopID();
    }
    if(!DiagnosticMutes.Error().empty())ImGui::TextColored(t.warning,"Mute settings: %s",DiagnosticMutes.Error().c_str());
    }
    if(section==3){
        const auto threshold=[&](const char* label,const char* id,int& value,int low,int high){ImGui::TextUnformatted(label);ImGui::SetNextItemWidth(std::min(t.X(260),ImGui::GetContentRegionAvail().x));ImGui::SliderInt(id,&value,low,high);changed|=ImGui::IsItemDeactivatedAfterEdit();};
        ImGui::SeparatorText("Process and computer resources");
        changed|=HelpyImGuiTheme::Toggle("Resource diagnostics",&theme.resourceDiagnostics);
        ImGui::BeginDisabled(!theme.resourceDiagnostics);
        changed|=HelpyImGuiTheme::Toggle("Resource alerts during startup",&theme.startupResourceAlerts);
        ImGui::EndDisabled();
        ImGui::TextWrapped("Off by default: resource measurements continue, but activity and memory-growth notices wait two minutes after monitoring starts or a new game attaches. Enable this to include startup activity. Later alerts use the thresholds below.");
        changed|=HelpyImGuiTheme::Toggle("Sample GPU engines",&theme.gpuResourceDiagnostics);
        ImGui::TextWrapped("One worker samples every five seconds while a game is attached or Helpy is visible. Three high samples are required before an activity alert; repeated alerts are limited. CPU uses total machine CPU-time capacity. GPU uses the busiest measured engine.");
        ImGui::BeginDisabled(!theme.resourceDiagnostics);
        threshold("CPU activity threshold (%)","##resource-cpu",theme.resourceCpuThreshold,10,100);
        threshold("Physical RAM threshold (%)","##resource-ram",theme.resourceMemoryThreshold,50,100);
        threshold("GPU engine threshold (%)","##resource-gpu",theme.resourceGpuThreshold,10,100);ImGui::EndDisabled();
        if(const auto& sample=HelpyRuntimeMonitor::Latest;sample){
            const auto percent=[](const auto& value){if(!value)return std::string("Unavailable");char text[32];std::snprintf(text,sizeof(text),"%.1f%%",*value);return std::string(text);};
            const auto memory=[](const auto& value){return value?std::to_string(*value/1048576)+" MiB":std::string("Unavailable");};
            if(ImGui::BeginTable("resource-observations",4,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_ScrollX,{ImGui::GetContentRegionAvail().x,t.Y(125)},std::max(ImGui::GetContentRegionAvail().x,t.X(550)))){
                ImGui::TableSetupColumn("Source");ImGui::TableSetupColumn("CPU");ImGui::TableSetupColumn("RAM");ImGui::TableSetupColumn("GPU engine");ImGui::TableHeadersRow();
                const auto row=[&](const char* name,std::string cpu,std::string ram,std::string gpu){ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::TextUnformatted(name);ImGui::TableNextColumn();ImGui::TextUnformatted(cpu.c_str());ImGui::TableNextColumn();ImGui::TextUnformatted(ram.c_str());ImGui::TableNextColumn();ImGui::TextUnformatted(gpu.c_str());};
                row("Computer",percent(sample->Cpu),percent(sample->Memory),percent(sample->Gpu));row("Helpy",percent(sample->Helpy.Cpu),memory(sample->Helpy.WorkingSet),percent(sample->Helpy.Gpu));row("Dragonwilds",percent(sample->Game.Cpu),memory(sample->Game.WorkingSet),percent(sample->Game.Gpu));ImGui::EndTable();
            }
            ImGui::TextWrapped("Private memory: Helpy %s; Dragonwilds %s. Sample age %.1f seconds.",memory(sample->Helpy.PrivateBytes).c_str(),memory(sample->Game.PrivateBytes).c_str(),std::max(0.0,WindowsResourceSample::Now()-sample->At));
            ImGui::TextWrapped("GPU: %s",sample->GpuStatus.c_str());
        }else ImGui::TextWrapped(theme.resourceDiagnostics?"Waiting for the first resource sample.":"Resource sampling is disabled.");
        ImGui::TextWrapped("Unavailable or warming counters are not zero usage. Private-memory growth can reflect normal loading or caching; it does not establish a leak. High GPU use can be expected during gameplay.");
        ImGui::SeparatorText("Stock UE4SS evidence");changed|=HelpyImGuiTheme::Toggle("UE4SS activity diagnostics",&theme.ue4ssDiagnostics);
        threshold("Log-message budget / read window","##lua-budget",theme.ue4ssLogBudget,10,5000);
        threshold("Slow-work overlap window (seconds)","##lua-overlap",theme.ue4ssOverlapSeconds,1,30);
        ImGui::TextWrapped("Log messages are attributed only to known, unambiguous UE4SS names. Prior log errors can annotate the list without being replayed as new warnings. Activity and overlap are evidence of timing, not per-mod CPU/callback measurements or proof of contention. See Mods > UE4SS mods for observed health.");
        if(HelpyImGuiTheme::SoftButton("Refresh UE4SS evidence")){HelpyRuntimeMonitor::InventoryPid=~uint32_t{};HelpyRuntimeMonitor::InventoryReady=false;HelpyRuntimeMonitor::Next=0;}
        ImGui::SeparatorText("Play time");changed|=HelpyImGuiTheme::Toggle("Play-time reminders",&theme.playTimeReminders);
        ImGui::TextWrapped("An informational reminder after three observed gameplay hours, then hourly. It never pauses the game or takes focus. You can also turn it off in Quick Settings > Performance. The observed session timer resets when Helpy or the attached game restarts.");
        if(!HelpyRuntimeMonitor::Status.empty())ImGui::TextWrapped("Monitor: %s",HelpyRuntimeMonitor::Status.c_str());
        if(HelpyRuntimeMonitor::Suppressed)ImGui::TextDisabled("%u additional monitor notices suppressed by the display/log budget; original UE4SS messages remain in their log.",HelpyRuntimeMonitor::Suppressed);
    }pendingSave|=changed;
    if(pendingSave&&!ImGui::IsAnyItemActive()){HelpyImGuiTheme::SaveCurrent();pendingSave=false;}
    HelpyMenu::EndBody();
}
void RenderSettings(const HelpyImGuiTheme::Theme& t) {
    static int section=0;constexpr std::array labels{"Theme","Layout","Colors","Advanced"};
    HelpyMenu::Tabs("appearance",labels,section);if(!HelpyMenu::BeginBody("Appearance body",section)){HelpyMenu::EndBody();return;}
    if(section==3){
    bool advanced=t.advancedMode;if(HelpyImGuiTheme::Toggle("Show advanced controls",&advanced)){HelpyImGuiTheme::Current.advancedMode=advanced;HelpyImGuiTheme::SaveCurrent();}
    ImGui::Separator();}
    auto& theme=HelpyImGuiTheme::Current;static bool pendingSave=false;const HelpyImGuiTheme::Theme defaults{};
    const auto mix=[](const ImVec4& a,const ImVec4& b,float k){return ImVec4(a.x+(b.x-a.x)*k,a.y+(b.y-a.y)*k,a.z+(b.z-a.z)*k,a.w+(b.w-a.w)*k);};
    const auto lighter=[&](const ImVec4& c,float k){return mix(c,ImVec4(1,1,1,c.w),k);};
    const auto darker=[&](const ImVec4& c,float k){return ImVec4(c.x*(1.0f-k),c.y*(1.0f-k),c.z*(1.0f-k),c.w);};
    const auto changed=[&](){pendingSave=true;};
    const auto resetAllButton=[&](){ImGui::SameLine();if(ImGui::SmallButton("Reset all"))ImGui::OpenPopup("Reset RuneSchema UI?");};
    const auto sectionActions=[&](const char* id,const auto& resetSection){ImGui::PushID(id);if(ImGui::SmallButton("Reset section")){resetSection();changed();}resetAllButton();ImGui::PopID();};
    const auto optionReset=[&](const char* id,auto& value,const auto& def){ImGui::SameLine();ImGui::PushID(id);if(ImGui::SmallButton("Reset")){value=def;changed();}ImGui::PopID();};
    const auto slider=[&](const char* label,float& value,float lo,float hi,float def,const char* fmt="%.2f"){
        ImGui::PushID(label);ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(label);
        const float avail=ImGui::GetContentRegionAvail().x;ImGui::SetNextItemWidth(std::max(t.X(40.0f),avail-t.X(72.0f)));
        if(ImGui::SliderFloat("##value",&value,lo,hi,fmt,ImGuiSliderFlags_AlwaysClamp))changed();optionReset("value-reset",value,def);ImGui::PopID();
    };
    const auto sliderInt=[&](const char* label,int& value,int lo,int hi,int def){
        ImGui::PushID(label);ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(label);
        const float avail=ImGui::GetContentRegionAvail().x;ImGui::SetNextItemWidth(std::max(t.X(40.0f),avail-t.X(72.0f)));
        if(ImGui::SliderInt("##value",&value,lo,hi))changed();optionReset("value-reset",value,def);ImGui::PopID();
    };
    const auto checkbox=[&](const char* label,bool& value,bool def){ImGui::PushID(label);if(HelpyImGuiTheme::Toggle(label,&value))changed();optionReset("value-reset",value,def);ImGui::PopID();};
    const auto color=[&](const char* label,ImVec4& value,const ImVec4& def,bool* bold=nullptr,bool boldDef=false){
        ImGui::PushID(label);ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(label);
        float v[4]{value.x,value.y,value.z,value.w};ImGui::SetNextItemWidth(t.X(58.0f));
        constexpr ImGuiColorEditFlags compactColor=ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_AlphaBar|ImGuiColorEditFlags_AlphaPreviewHalf;
        if(ImGui::ColorEdit4("##value",v,compactColor)){value={v[0],v[1],v[2],v[3]};changed();}
        if(bold){ImGui::SameLine();if(HelpyImGuiTheme::Toggle("Bold",bold))changed();}
        optionReset("value-reset",value,def);
        if(bold){ImGui::SameLine();ImGui::PushID("bold-reset");if(ImGui::SmallButton("Reset bold")){*bold=boldDef;changed();}ImGui::PopID();}
        ImGui::PopID();
    };
    static std::string previewIconPath,previewItemName="Example item";static bool previewIconChosen=false;
    if(!previewIconChosen){const auto& rows=LazyCatalog::BrowseRows();if(rows.is_array()&&!rows.empty()){std::vector<size_t> candidates;for(size_t i=0;i<rows.size();++i)if(!rows[i].value("Icon",std::string{}).empty())candidates.push_back(i);if(!candidates.empty()){static std::mt19937 rng{std::random_device{}()};const auto index=candidates[std::uniform_int_distribution<size_t>(0,candidates.size()-1)(rng)];previewIconPath=rows[index].value("Icon",std::string{});previewItemName=rows[index].value("Name",std::string("Example item"));previewIconChosen=true;}}}
    const auto drawPreviewIcon=[&](const ImVec2& a,const ImVec2& b){if(previewIconPath.empty()||!ItemIconCache::Draw(previewIconPath,a,b,true)){const auto c=ImVec2((a.x+b.x)*.5f,(a.y+b.y)*.5f);HelpyImGuiTheme::DrawIcon(HelpyImGuiTheme::Icon::Item,c,std::min(b.x-a.x,b.y-a.y)*0.72f,theme.icon);}};
    const auto sizingPreview=[&](){
        ImGui::PushID("sizing-preview");ImGui::PushStyleColor(ImGuiCol_ChildBg,theme.panel);HelpyImGuiTheme::BeginPanel("##preview",ImVec2(0,t.Y(168.0f)),true);ImGui::TextUnformatted("Sizing preview");ImGui::Separator();
        const float listIcon=t.Y(theme.listIconSize),rowH=std::max(listIcon,t.Y(32.0f));const auto row=ImGui::GetCursorScreenPos();const ImVec2 ia(row.x+t.X(6.0f),row.y+(rowH-listIcon)*.5f),ib(ia.x+listIcon,ia.y+listIcon);drawPreviewIcon(ia,ib);ImGui::SetCursorScreenPos(ImVec2(ib.x+t.X(8.0f),row.y+(rowH-ImGui::GetTextLineHeight())*.5f));ImGui::TextUnformatted(previewItemName.c_str());ImGui::SetCursorScreenPos(ImVec2(row.x,row.y+rowH+t.Y(8.0f)));
        const float cardW=std::min(t.X(theme.gridMinCardWidth),ImGui::GetContentRegionAvail().x),cardH=std::min(t.Y(theme.gridCardHeight),t.Y(88.0f));const auto a=ImGui::GetCursorScreenPos(),b=ImVec2(a.x+cardW,a.y+cardH);auto* d=ImGui::GetWindowDrawList();d->AddRectFilled(a,b,ImGui::GetColorU32(theme.panelAlt),t.X(theme.childRounding));d->AddRect(a,b,ImGui::GetColorU32(theme.border),t.X(theme.childRounding));const float gridIcon=std::min(t.Y(theme.gridIconSize),cardH-t.Y(28.0f));const ImVec2 ga(a.x+(cardW-gridIcon)*.5f,a.y+t.Y(6.0f)),gb(ga.x+gridIcon,ga.y+gridIcon);drawPreviewIcon(ga,gb);const auto label=previewItemName.size()>22?previewItemName.substr(0,19)+"...":previewItemName;const auto ts=ImGui::CalcTextSize(label.c_str());d->AddText(ImVec2(a.x+(cardW-ts.x)*.5f,b.y-t.Y(22.0f)),ImGui::GetColorU32(theme.text),label.c_str());ImGui::Dummy(ImVec2(cardW,cardH));
        PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();ImGui::PopID();
    };
    const auto surfacePreview=[&](){ImGui::PushID("surface-preview");ImGui::PushStyleColor(ImGuiCol_ChildBg,theme.panel);HelpyImGuiTheme::BeginPanel("##preview",ImVec2(0,t.Y(116.0f)),true);ImGui::TextUnformatted("Surface preview");ImGui::Separator();ImGui::PushStyleColor(ImGuiCol_ChildBg,theme.panelAlt);HelpyImGuiTheme::BeginPanel("##alt",ImVec2(t.X(220.0f),t.Y(54.0f)),true);ImGui::TextUnformatted("Panel alternate / card");HelpyImGuiTheme::SoftButton("Control surface");PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();ImGui::PopID();};
    const auto accentPreview=[&](){ImGui::PushID("accent-preview");ImGui::PushStyleColor(ImGuiCol_ChildBg,theme.panel);HelpyImGuiTheme::BeginPanel("##preview",ImVec2(0,t.Y(105.0f)),true);ImGui::TextUnformatted("Interaction preview");ImGui::Separator();ImGui::PushStyleColor(ImGuiCol_Button,theme.accent);ImGui::PushStyleColor(ImGuiCol_ButtonHovered,theme.accentHover);ImGui::PushStyleColor(ImGuiCol_ButtonActive,theme.accentActive);HelpyImGuiTheme::SoftButton("Accent action");ImGui::PopStyleColor(3);ImGui::SameLine();ImGui::PushStyleColor(ImGuiCol_Button,theme.selection);HelpyImGuiTheme::SoftButton("Selected");ImGui::PopStyleColor();ImGui::SameLine();HelpyImGuiTheme::DrawIcon(HelpyImGuiTheme::Icon::Item,ImVec2(ImGui::GetCursorScreenPos().x+t.X(12.0f),ImGui::GetCursorScreenPos().y+ImGui::GetFrameHeight()*.5f),t.Y(16.0f),theme.icon);PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();ImGui::PopID();};
    const auto typographyPreview=[&](){ImGui::PushID("type-preview");ImGui::PushStyleColor(ImGuiCol_ChildBg,theme.panel);HelpyImGuiTheme::BeginPanel("##preview",ImVec2(0,t.Y(132.0f)),true);ImGui::TextUnformatted("Typography & status preview");ImGui::Separator();ImGui::TextUnformatted("Primary text");ImGui::TextDisabled("Disabled / secondary text");ImGui::PushStyleColor(ImGuiCol_Text,theme.success);ImGui::TextUnformatted("Success");ImGui::PopStyleColor();ImGui::SameLine();ImGui::PushStyleColor(ImGuiCol_Text,theme.warning);ImGui::TextUnformatted("Warning");ImGui::PopStyleColor();ImGui::SameLine();ImGui::PushStyleColor(ImGuiCol_Text,theme.error);ImGui::TextUnformatted("Error");ImGui::PopStyleColor();ImGui::SameLine();ImGui::PushStyleColor(ImGuiCol_Text,theme.info);ImGui::TextUnformatted("Info");ImGui::PopStyleColor();PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();ImGui::PopID();};
    const auto layoutPreview=[&](){ImGui::PushID("layout-preview");ImGui::PushStyleColor(ImGuiCol_ChildBg,theme.panel);HelpyImGuiTheme::BeginPanel("##preview",ImVec2(0,t.Y(115.0f)),true);ImGui::TextUnformatted("Spacing & rounding preview");ImGui::Separator();const auto a=ImGui::GetCursorScreenPos();const float w=std::min(t.X(260.0f),ImGui::GetContentRegionAvail().x),h=t.Y(54.0f);auto* d=ImGui::GetWindowDrawList();d->AddRectFilled(a,ImVec2(a.x+w,a.y+h),ImGui::GetColorU32(theme.panelAlt),t.X(theme.childRounding));d->AddRect(a,ImVec2(a.x+w,a.y+h),ImGui::GetColorU32(theme.border),t.X(theme.childRounding));d->AddText(ImVec2(a.x+t.X(theme.contentPaddingX),a.y+t.Y(theme.contentPaddingY)),ImGui::GetColorU32(theme.text),"Content padding");ImGui::Dummy(ImVec2(w,h));PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();ImGui::PopID();};


    if(section==3){
    ImGui::SeparatorText("Settings storage");
    int settingsSource=HelpyImGuiTheme::UseUserAppData?1:0;
    ImGui::SetNextItemWidth(t.X(240.0f));
    if(ImGui::Combo("Source##theme-source",&settingsSource,"Default (Root)\0User (AppData)\0")){
        HelpyImGuiTheme::SelectSettingsSource(settingsSource==1);
        HelpyImGuiTheme::Reload(true);
        theme=HelpyImGuiTheme::Current;
    }
    ImGui::TextDisabled("Active: %s",HelpyImGuiTheme::FilePath().string().c_str());
    }
    if(section==0){
    ImGui::SeparatorText("Theme");
    ImGui::TextWrapped("Settings here and ui.jsonc edit the same live theme. Every section and option can return to the shipped RuneSchema defaults.");
    ImGui::Text("Effective font scale: %.2fx",t.Scale()*theme.fontScale);ImGui::SameLine();ImGui::TextDisabled("DPI %.2fx  density %.2fx",t.Dpi(),theme.density);

    static std::vector<UserColorPreset> userPresets=LoadUserColorPresets();
    static int selectedPreset=1;
    static char presetName[64]{};
    const int builtinCount=static_cast<int>(sizeof(BuiltinColorPresetNames)/sizeof(BuiltinColorPresetNames[0]));
    const int presetCount=builtinCount+static_cast<int>(userPresets.size());
    const auto presetLabel=[&](int index)->std::string {
        if(index<builtinCount)return BuiltinColorPresetNames[index];
        const auto custom=static_cast<size_t>(index-builtinCount);
        return custom<userPresets.size()?("[Custom] "+userPresets[custom].Name):std::string("Select preset");
    };
    if(selectedPreset<0||selectedPreset>=presetCount)selectedPreset=std::min(1,std::max(0,presetCount-1));

    if(ImGui::CollapsingHeader("Color theme presets",ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextDisabled("Presets change colors only. Your sizing, layout, cache, and browser preferences stay untouched.");
        ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Preset");ImGui::SameLine(t.X(220.0f));ImGui::SetNextItemWidth(std::max(t.X(220.0f),ImGui::GetContentRegionAvail().x-t.X(162.0f)));
        const auto preview=presetLabel(selectedPreset);
        if(ImGui::BeginCombo("##color-preset",preview.c_str())) {
            for(int i=0;i<presetCount;++i) {
                const bool selected=i==selectedPreset;const auto label=presetLabel(i);
                if(ImGui::Selectable(label.c_str(),selected))selectedPreset=i;
                if(selected)ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton("Apply")) {
            if(selectedPreset<builtinCount) {
                const auto preset=BuiltinColorPreset(selectedPreset);CopyThemeColors(theme,preset);changed();
                PushToast(std::string("Applied color preset: ")+BuiltinColorPresetNames[selectedPreset],2.5);
            } else {
                const auto custom=static_cast<size_t>(selectedPreset-builtinCount);
                if(custom<userPresets.size()){ApplyThemeColorsJson(theme,userPresets[custom].Colors);changed();PushToast("Applied custom color preset: "+userPresets[custom].Name,2.5);}
            }
        }
        if(selectedPreset>=builtinCount) {
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Delete"))ImGui::OpenPopup("Delete color preset?");
        }
        if(HelpyImGuiTheme::BeginCenteredModal("Delete color preset?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            const auto custom=selectedPreset>=builtinCount?static_cast<size_t>(selectedPreset-builtinCount):userPresets.size();
            if(custom<userPresets.size())ImGui::TextWrapped("Delete custom color preset \"%s\"?",userPresets[custom].Name.c_str());
            if(HelpyImGuiTheme::SoftButton("Delete preset")&&custom<userPresets.size()) {
                const auto deleted=userPresets[custom].Name;userPresets.erase(userPresets.begin()+custom);
                if(SaveUserColorPresets(userPresets)){selectedPreset=std::min(1,builtinCount-1);PushToast("Deleted custom color preset: "+deleted,2.5);}
                else PushToast("Could not save theme-presets.jsonc after deleting preset.",3.5);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
        }

        ImGui::Dummy(ImVec2(1,t.Y(3.0f)));
        ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Save current colors");ImGui::SameLine(t.X(220.0f));ImGui::SetNextItemWidth(std::max(t.X(180.0f),ImGui::GetContentRegionAvail().x-t.X(150.0f)));
        HelpyTextInput::InputTextWithHint("##preset-name","Preset name",presetName,sizeof(presetName));ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton("Save preset")) {
            const auto name=TrimPresetName(presetName);
            if(name.empty())PushToast("Enter a name for the custom color preset.",3.0);
            else {
                bool reserved=false;for(const auto* builtIn:BuiltinColorPresetNames)if(name==builtIn){reserved=true;break;}
                if(reserved)PushToast("That name is reserved by a built-in color preset.",3.0);
                else {
                    auto found=std::find_if(userPresets.begin(),userPresets.end(),[&](const UserColorPreset& p){return p.Name==name;});
                    if(found==userPresets.end()){userPresets.push_back({name,ThemeColorsJson(theme)});selectedPreset=builtinCount+static_cast<int>(userPresets.size())-1;}
                    else {found->Colors=ThemeColorsJson(theme);selectedPreset=builtinCount+static_cast<int>(found-userPresets.begin());}
                    if(SaveUserColorPresets(userPresets)){presetName[0]='\0';PushToast("Saved custom color preset: "+name,2.8);}
                    else PushToast("Could not write theme-presets.jsonc.",3.5);
                }
            }
        }
        ImGui::TextDisabled("Saving an existing custom name updates that preset in place.");
    }

    if(HelpyImGuiTheme::SoftButton("Use Dragonwilds Sync colors")){HelpyImGuiTheme::UseSyncColors();changed();}
    if(ImGui::CollapsingHeader("Overall style",ImGuiTreeNodeFlags_DefaultOpen)) {
        sectionActions("overall-style",[&](){
            theme.accent=defaults.accent;theme.accentHover=defaults.accentHover;theme.accentActive=defaults.accentActive;theme.buttonHover=defaults.buttonHover;theme.buttonActive=defaults.buttonActive;theme.selection=defaults.selection;theme.navigationHover=defaults.navigationHover;theme.navigationActive=defaults.navigationActive;theme.scrollbarHover=defaults.scrollbarHover;theme.scrollbarActive=defaults.scrollbarActive;theme.icon=defaults.icon;
            theme.window=defaults.window;theme.panel=defaults.panel;theme.panelAlt=defaults.panelAlt;theme.navigation=defaults.navigation;theme.control=defaults.control;theme.controlHover=defaults.controlHover;theme.controlActive=defaults.controlActive;theme.button=defaults.button;theme.scrollbarTrack=defaults.scrollbarTrack;theme.scrollbar=defaults.scrollbar;theme.border=defaults.border;theme.separator=defaults.separator;theme.scrollFade=defaults.scrollFade;
        });
        ImVec4 overallAccent=theme.accent;
        ImGui::PushID("overall-accent");ImGui::TextUnformatted("Overall accent");ImGui::SameLine(t.X(220.0f));float av[4]{overallAccent.x,overallAccent.y,overallAccent.z,overallAccent.w};
        ImGui::SetNextItemWidth(t.X(58.0f));
        if(ImGui::ColorEdit4("##value",av,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_AlphaBar|ImGuiColorEditFlags_AlphaPreviewHalf)) {overallAccent={av[0],av[1],av[2],av[3]};theme.accent=overallAccent;theme.accentHover=lighter(overallAccent,0.20f);theme.accentActive=darker(overallAccent,0.18f);theme.buttonHover=theme.accentHover;theme.buttonActive=theme.accentActive;theme.selection=darker(overallAccent,0.28f);theme.navigationHover=darker(overallAccent,0.58f);theme.navigationActive=darker(overallAccent,0.38f);theme.scrollbarHover=darker(overallAccent,0.28f);theme.scrollbarActive=lighter(overallAccent,0.08f);theme.icon=lighter(overallAccent,0.38f);changed();}
        ImGui::SameLine();if(ImGui::SmallButton("Reset")){theme.accent=defaults.accent;theme.accentHover=defaults.accentHover;theme.accentActive=defaults.accentActive;theme.buttonHover=defaults.buttonHover;theme.buttonActive=defaults.buttonActive;theme.selection=defaults.selection;theme.navigationHover=defaults.navigationHover;theme.navigationActive=defaults.navigationActive;theme.scrollbarHover=defaults.scrollbarHover;theme.scrollbarActive=defaults.scrollbarActive;theme.icon=defaults.icon;changed();}ImGui::PopID();

        ImVec4 overallBackground=theme.window;
        ImGui::PushID("overall-background");ImGui::TextUnformatted("Overall background");ImGui::SameLine(t.X(220.0f));float bv[4]{overallBackground.x,overallBackground.y,overallBackground.z,overallBackground.w};
        ImGui::SetNextItemWidth(t.X(58.0f));
        if(ImGui::ColorEdit4("##value",bv,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_AlphaBar|ImGuiColorEditFlags_AlphaPreviewHalf)) {overallBackground={bv[0],bv[1],bv[2],bv[3]};theme.window=overallBackground;theme.panel=lighter(overallBackground,0.10f);theme.panelAlt=lighter(overallBackground,0.18f);theme.navigation=lighter(overallBackground,0.045f);theme.control=lighter(overallBackground,0.20f);theme.controlHover=lighter(overallBackground,0.29f);theme.controlActive=lighter(overallBackground,0.36f);theme.button=lighter(overallBackground,0.23f);theme.scrollbarTrack=darker(overallBackground,0.05f);theme.scrollbar=lighter(overallBackground,0.28f);theme.border=lighter(overallBackground,0.34f);theme.separator=lighter(overallBackground,0.27f);theme.scrollFade=overallBackground;theme.scrollFade.w=0.86f;changed();}
        ImGui::SameLine();if(ImGui::SmallButton("Reset")){theme.window=defaults.window;theme.panel=defaults.panel;theme.panelAlt=defaults.panelAlt;theme.navigation=defaults.navigation;theme.control=defaults.control;theme.controlHover=defaults.controlHover;theme.controlActive=defaults.controlActive;theme.button=defaults.button;theme.scrollbarTrack=defaults.scrollbarTrack;theme.scrollbar=defaults.scrollbar;theme.border=defaults.border;theme.separator=defaults.separator;theme.scrollFade=defaults.scrollFade;changed();}ImGui::PopID();
    }

    }
    if(section==1&&ImGui::CollapsingHeader("Display & sizing",ImGuiTreeNodeFlags_DefaultOpen)) {
        sectionActions("display-sizing",[&](){
            theme.itemPageSize=defaults.itemPageSize;
            theme.itemBayBrowseRatio=defaults.itemBayBrowseRatio;theme.dockedBayHeight=defaults.dockedBayHeight;theme.itemCartWidth=defaults.itemCartWidth;
            theme.glass=defaults.glass;theme.windowOpacity=defaults.windowOpacity;theme.dpiAware=defaults.dpiAware;theme.autoReload=defaults.autoReload;theme.verboseTooltips=defaults.verboseTooltips;theme.tooltipDelay=defaults.tooltipDelay;theme.userScale=defaults.userScale;theme.fontScale=defaults.fontScale;theme.density=defaults.density;theme.resultListHeight=defaults.resultListHeight;theme.itemResultHeight=defaults.itemResultHeight;theme.aiResultHeight=defaults.aiResultHeight;theme.itemGridView=defaults.itemGridView;theme.itemInternalNames=defaults.itemInternalNames;theme.itemGridColumns=defaults.itemGridColumns;theme.itemGridRows=defaults.itemGridRows;theme.itemGridFitRows=defaults.itemGridFitRows;theme.aiGridView=defaults.aiGridView;theme.itemCategory=defaults.itemCategory;theme.listIconSize=defaults.listIconSize;theme.gridIconSize=defaults.gridIconSize;theme.gridCardHeight=defaults.gridCardHeight;theme.gridMinCardWidth=defaults.gridMinCardWidth;theme.navigationItemHeight=defaults.navigationItemHeight;theme.navigationIconSize=defaults.navigationIconSize;theme.loadingSpinnerRadius=defaults.loadingSpinnerRadius;theme.loadingSpinnerThickness=defaults.loadingSpinnerThickness;theme.overscanRows=defaults.overscanRows;});
        checkbox("DPI aware",theme.dpiAware,defaults.dpiAware);checkbox("Auto reload ui.jsonc",theme.autoReload,defaults.autoReload);checkbox("Verbose tooltips",theme.verboseTooltips,defaults.verboseTooltips);ImGui::TextDisabled("Adds internal paths, IDs, classes and other available metadata to hover tooltips without triggering extra runtime queries.");slider("Tooltip delay",theme.tooltipDelay,0.0f,2.0f,defaults.tooltipDelay,"%.2f s");
        checkbox("Glass panels",theme.glass,defaults.glass);ImGui::SameLine();ImGui::TextDisabled("Soft translucent panels without outlines.");
        slider("Window opacity",theme.windowOpacity,0.60f,1.0f,defaults.windowOpacity,"%.2f");
        slider("User scale",theme.userScale,0.60f,2.50f,defaults.userScale);slider("Font scale",theme.fontScale,0.70f,1.75f,defaults.fontScale);slider("Density",theme.density,0.65f,1.50f,defaults.density);
        sliderInt("Items per page",theme.itemPageSize,1,ItemPaging::MaximumSize,defaults.itemPageSize);
        sliderInt("Item bay columns",theme.itemGridColumns,1,ItemBayLayout::MaxColumns,defaults.itemGridColumns);sliderInt("Item bay rows",theme.itemGridRows,1,ItemBayLayout::MaxRows,defaults.itemGridRows);checkbox("Size item grid by rows",theme.itemGridFitRows,defaults.itemGridFitRows);
        ImGui::TextDisabled("Default: 20 items per page in a 5 by 4 grid. View controls are also above each item bay.");
        slider("List icon size",theme.listIconSize,16.0f,96.0f,defaults.listIconSize,"%.0f");slider("Grid icon size",theme.gridIconSize,28.0f,160.0f,defaults.gridIconSize,"%.0f");
        slider("Grid card height",theme.gridCardHeight,72.0f,260.0f,defaults.gridCardHeight,"%.0f");slider("Grid minimum card width",theme.gridMinCardWidth,92.0f,320.0f,defaults.gridMinCardWidth,"%.0f");slider("Item results pane height",theme.itemResultHeight,180.0f,900.0f,defaults.itemResultHeight,"%.0f");slider("AI results pane height",theme.aiResultHeight,180.0f,900.0f,defaults.aiResultHeight,"%.0f");slider("Navigation item height",theme.navigationItemHeight,24.0f,72.0f,defaults.navigationItemHeight,"%.0f");slider("Navigation icon size",theme.navigationIconSize,10.0f,40.0f,defaults.navigationIconSize,"%.0f");slider("Loading spinner radius",theme.loadingSpinnerRadius,6.0f,40.0f,defaults.loadingSpinnerRadius,"%.1f");slider("Loading spinner thickness",theme.loadingSpinnerThickness,1.0f,8.0f,defaults.loadingSpinnerThickness,"%.1f");sliderInt("Icon overscan rows",theme.overscanRows,0,16,defaults.overscanRows);
        sizingPreview();
    }

    if(section==2){
    if(ImGui::CollapsingHeader("Backgrounds & surfaces",ImGuiTreeNodeFlags_DefaultOpen)) {
        sectionActions("background-colors",[&](){theme.window=defaults.window;theme.panel=defaults.panel;theme.panelAlt=defaults.panelAlt;theme.navigation=defaults.navigation;theme.control=defaults.control;theme.controlHover=defaults.controlHover;theme.controlActive=defaults.controlActive;theme.button=defaults.button;theme.scrollbarTrack=defaults.scrollbarTrack;theme.scrollbar=defaults.scrollbar;theme.border=defaults.border;theme.separator=defaults.separator;theme.scrollFade=defaults.scrollFade;});
        color("Window",theme.window,defaults.window);color("Panel",theme.panel,defaults.panel);color("Panel alternate / cards",theme.panelAlt,defaults.panelAlt);color("Navigation",theme.navigation,defaults.navigation);color("Control",theme.control,defaults.control);color("Control hover",theme.controlHover,defaults.controlHover);color("Control active",theme.controlActive,defaults.controlActive);color("Button",theme.button,defaults.button);color("Scrollbar track",theme.scrollbarTrack,defaults.scrollbarTrack);color("Scrollbar",theme.scrollbar,defaults.scrollbar);color("Border",theme.border,defaults.border);color("Separator",theme.separator,defaults.separator);color("Scroll fade",theme.scrollFade,defaults.scrollFade);
        surfacePreview();
    }

    if(ImGui::CollapsingHeader("Accents & interaction")) {
        sectionActions("accent-colors",[&](){theme.accent=defaults.accent;theme.accentHover=defaults.accentHover;theme.accentActive=defaults.accentActive;theme.navigationHover=defaults.navigationHover;theme.navigationActive=defaults.navigationActive;theme.buttonHover=defaults.buttonHover;theme.buttonActive=defaults.buttonActive;theme.selection=defaults.selection;theme.scrollbarHover=defaults.scrollbarHover;theme.scrollbarActive=defaults.scrollbarActive;theme.icon=defaults.icon;});
        color("Accent",theme.accent,defaults.accent);color("Accent hover",theme.accentHover,defaults.accentHover);color("Accent active",theme.accentActive,defaults.accentActive);color("Navigation hover",theme.navigationHover,defaults.navigationHover);color("Navigation active",theme.navigationActive,defaults.navigationActive);color("Button hover",theme.buttonHover,defaults.buttonHover);color("Button active",theme.buttonActive,defaults.buttonActive);color("Selection",theme.selection,defaults.selection);color("Scrollbar hover",theme.scrollbarHover,defaults.scrollbarHover);color("Scrollbar active",theme.scrollbarActive,defaults.scrollbarActive);color("Non-game icon tint",theme.icon,defaults.icon);
        accentPreview();
    }

    if(ImGui::CollapsingHeader("Typography & status")) {
        sectionActions("typography",[&](){theme.fontFamily=defaults.fontFamily;theme.text=defaults.text;theme.textDisabled=defaults.textDisabled;theme.textBold=defaults.textBold;theme.success=defaults.success;theme.warning=defaults.warning;theme.error=defaults.error;theme.info=defaults.info;});
        ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Font family");ImGui::SameLine(t.X(220.0f));ImGui::SetNextItemWidth(std::max(t.X(180.0f),ImGui::GetContentRegionAvail().x-t.X(72.0f)));
        if(ImGui::BeginCombo("##font-family",theme.fontFamily.c_str())) {
            for(const auto& f:UiFontFamilies){const bool selected=theme.fontFamily==f.Name;std::string label=f.Name;if(!f.Available)label+="  [unavailable]";if(ImGui::Selectable(label.c_str(),selected)){theme.fontFamily=f.Name;changed();}if(selected)ImGui::SetItemDefaultFocus();}
            ImGui::EndCombo();
        }
        ImGui::SameLine();if(ImGui::SmallButton("Reset##font-family")){theme.fontFamily=defaults.fontFamily;changed();}
        if(const auto* chosen=FindUiFontFamily(theme.fontFamily);chosen&&chosen->Available)ImGui::TextDisabled("Font source: %s",chosen->Source.c_str());
        else if(theme.fontFamily=="RuneScape")ImGui::TextDisabled("RuneScape font not loaded. RSMK scans assets/fonts for any RuneScape TTF/OTF.");
        else ImGui::TextDisabled("Selected font is unavailable on this Windows install; Segoe UI fallback is active.");
        if(ImGui::SmallButton("Rescan font files"))FontRescanRequested=true;
        color("Text",theme.text,defaults.text,&theme.textBold,defaults.textBold);color("Disabled text",theme.textDisabled,defaults.textDisabled);color("Success",theme.success,defaults.success);color("Warning",theme.warning,defaults.warning);color("Error",theme.error,defaults.error);color("Info",theme.info,defaults.info);
        color("Primary action text",theme.onAccent,defaults.onAccent);
        typographyPreview();
    }

    LiveLogPanel::RenderColors();}
    if(section==3&&ImGui::CollapsingHeader("Granular layout")) {
        sectionActions("layout",[&](){theme.frameRounding=defaults.frameRounding;theme.childRounding=defaults.childRounding;theme.scrollbarSize=defaults.scrollbarSize;theme.framePaddingX=defaults.framePaddingX;theme.framePaddingY=defaults.framePaddingY;theme.itemSpacingX=defaults.itemSpacingX;theme.itemSpacingY=defaults.itemSpacingY;theme.sectionSpacing=defaults.sectionSpacing;theme.scrollFadeHeight=defaults.scrollFadeHeight;theme.navigationWidth=defaults.navigationWidth;theme.navigationMinWidth=defaults.navigationMinWidth;theme.navigationMaxWidth=defaults.navigationMaxWidth;theme.contentGutter=defaults.contentGutter;theme.contentPaddingX=defaults.contentPaddingX;theme.contentPaddingY=defaults.contentPaddingY;theme.splitterWidth=defaults.splitterWidth;theme.minWindowWidth=defaults.minWindowWidth;theme.minWindowHeight=defaults.minWindowHeight;});
        slider("Frame rounding",theme.frameRounding,0.0f,20.0f,defaults.frameRounding);slider("Child/card rounding",theme.childRounding,0.0f,20.0f,defaults.childRounding);slider("Scrollbar size",theme.scrollbarSize,6.0f,28.0f,defaults.scrollbarSize);
        slider("Frame padding X",theme.framePaddingX,0.0f,24.0f,defaults.framePaddingX);slider("Frame padding Y",theme.framePaddingY,0.0f,24.0f,defaults.framePaddingY);slider("Item spacing X",theme.itemSpacingX,0.0f,30.0f,defaults.itemSpacingX);slider("Item spacing Y",theme.itemSpacingY,0.0f,30.0f,defaults.itemSpacingY);
        slider("Section spacing",theme.sectionSpacing,0.0f,40.0f,defaults.sectionSpacing);slider("Scroll fade height",theme.scrollFadeHeight,0.0f,64.0f,defaults.scrollFadeHeight);slider("Navigation width",theme.navigationWidth,112.0f,360.0f,defaults.navigationWidth);slider("Navigation minimum width",theme.navigationMinWidth,96.0f,280.0f,defaults.navigationMinWidth);slider("Navigation maximum width",theme.navigationMaxWidth,126.0f,480.0f,defaults.navigationMaxWidth);
        slider("Content gutter",theme.contentGutter,0.0f,40.0f,defaults.contentGutter);slider("Content padding X",theme.contentPaddingX,0.0f,40.0f,defaults.contentPaddingX);slider("Content padding Y",theme.contentPaddingY,0.0f,24.0f,defaults.contentPaddingY);slider("Splitter width",theme.splitterWidth,3.0f,16.0f,defaults.splitterWidth);slider("Minimum window width",theme.minWindowWidth,560.0f,1600.0f,defaults.minWindowWidth,"%.0f");slider("Minimum window height",theme.minWindowHeight,420.0f,1200.0f,defaults.minWindowHeight,"%.0f");
        layoutPreview();
    }

    if(section==3){
    ImGui::Dummy(ImVec2(1,t.Y(8.0f)));ImGui::SeparatorText("Theme file & reset");
    if(HelpyImGuiTheme::SoftButton("Reload ui.jsonc")){HelpyImGuiTheme::RequestReload();pendingSave=false;}ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Open ui.jsonc")){const auto path=HelpyImGuiTheme::FilePath();ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,path.parent_path().c_str(),SW_SHOWNORMAL);}ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Reset to RuneSchema defaults"))ImGui::OpenPopup("Reset RuneSchema UI?");
    ImGui::TextWrapped("%s",HelpyImGuiTheme::Status.c_str());}
    if(HelpyImGuiTheme::BeginCenteredModal("Reset RuneSchema UI?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {ImGui::TextWrapped("Restore Helpy's appearance, spacing and icon cache limit to RuneSchema defaults?");if(HelpyImGuiTheme::SoftButton("Reset defaults")){HelpyImGuiTheme::ResetDefaults();ItemGridPicker::ResetViewPreference();SidebarWidthLogical=-1.0f;pendingSave=false;ImGui::CloseCurrentPopup();}ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();}
    if(pendingSave&&!ImGui::IsAnyItemActive()){HelpyImGuiTheme::SaveCurrent();pendingSave=false;}

    if(section==3){ImGui::Dummy(ImVec2(1,t.Y(12.0f)));ImGui::SeparatorText("Hotkeys");ImGui::TextUnformatted(HelpySettings::HotkeyHint().c_str());ImGui::TextDisabled("Change it in Settings > Helpy > Startup.");}
    HelpyMenu::EndBody();
}
char ServerPin[65]{};
void RenderServerAccess(bool hostConfiguration=true){
    if(!ModsPanel::UpdateServerComparison()){ImGui::TextWrapped("Server status unavailable: %s",ModsPanel::ServerError.c_str());return;}const auto access=ModsPanel::ServerSnapshot.value("RemoteAccess",nlohmann::json::object());
    ImGui::TextWrapped("A host can authorize your character directly, or provide a world PIN. The server executes every request and keeps its quantity and ground checks.");
    ImGui::TextUnformatted("World PIN");ImGui::SetNextItemWidth(std::min(300.f,ImGui::GetContentRegionAvail().x));
    HelpyTextInput::InputText("##world-pin",ServerPin,sizeof(ServerPin),ImGuiInputTextFlags_Password);
    ImGui::BeginDisabled(SpawnToolRequests::IsWaiting()||!SpawnToolRequests::IsAvailable());
    HelpyMenu::NextControl("Submit PIN");
    if(ImGui::Button("Submit PIN")){
        if(SpawnToolRequests::TrySubmit({{"Action","HelpyRemoteAccess"},{"Pin",std::string(ServerPin)}}))SecureZeroMemory(ServerPin,sizeof(ServerPin));
    }
    ImGui::SameLine();if(ImGui::Button("Disconnect"))SpawnToolRequests::TrySubmit({{"Action","HelpyRemoteAccess"},{"Disconnect",true}});
    ImGui::EndDisabled();
    if(!access.empty()){
        ImGui::TextWrapped("Server response: %s",access.value("Detail",std::string{}).c_str());
        const auto guid=access.value("CharacterGuid",std::string{});if(!guid.empty()){ImGui::TextWrapped("Your character: %s",guid.c_str());if(ImGui::Button("Copy character GUID"))ImGui::SetClipboardText(guid.c_str());}
        if(access.value("Allowed",false)){
            ImGui::TextWrapped("Enabled: item delivery %s; teleport %s.",access.value("ItemDelivery",false)?"yes":"no",access.value("Teleport",false)?"yes":"no");
            if(access.value("ItemDelivery",false)&&access.contains("MaximumItemCount")){
                const auto limit=access.value("MaximumItemCount",0);
                if(limit>0)ImGui::TextWrapped("Server limit: %d items per request.",limit);
                else ImGui::TextUnformatted("Server limit: none.");
            }
        }
    }
    else ImGui::TextDisabled("Connect after joining the world. A PIN is never saved by the client.");
    if(hostConfiguration&&ImGui::CollapsingHeader("Host configuration (this installation)")){
        using namespace RuneSchemaSettingsPanel;
        if(!Loaded&&Status.empty())Load();
        ImGui::TextWrapped("A running host applies these settings automatically. Choose an 8-64 character PIN and enable the actions you want. Set the maximum item count to 0 for no server limit.");
        if(Loaded){
            for(const auto* key:{"allowPinAccess","accessPin","allowClientItemGrants","allowClientTeleport","maximumItemCount","permittedPlayerGuids","permittedPlayerNames"}){
                const auto path=std::string("/helpyAuthority/")+key;
                if(Draft.contains(json::json_pointer(path)))Field(key,Draft.at(json::json_pointer(path)),path);
            }
            if(ImGui::Button("Save host settings"))Save();
        }
        if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    }
}
void RenderServerAccessPrompt(){
    static HelpyServerAccess::Prompt prompt;if(!ModsPanel::UpdateServerComparison())return;
    const auto access=ModsPanel::ServerSnapshot.value("RemoteAccess",nlohmann::json::object());
    const auto generation=SpawnToolRequests::CurrentGeneration();if(prompt.Generation!=generation)SecureZeroMemory(ServerPin,sizeof(ServerPin));
    if(prompt.Observe(generation,access))ImGui::OpenPopup("Connect to server authority");
    const auto& t=HelpyImGuiTheme::Current;
    ImGui::SetNextWindowSize({std::min(t.X(520),MainSurfaceSize.x-t.X(24)),0},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({MainSurfacePosition.x+MainSurfaceSize.x*.5f,MainSurfacePosition.y+MainSurfaceSize.y*.5f},ImGuiCond_Appearing,{.5f,.5f});
    if(ImGui::BeginPopupModal("Connect to server authority",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)){
        if(access.value("Allowed",false)){SecureZeroMemory(ServerPin,sizeof(ServerPin));ImGui::CloseCurrentPopup();}
        else {RenderServerAccess(false);if(ImGui::Button("Not now")){SecureZeroMemory(ServerPin,sizeof(ServerPin));ImGui::CloseCurrentPopup();}}
        ImGui::EndPopup();
    }
}
int SettingsCategory=0;
void RenderHelpyTopics(){
    static int topic=0;
    constexpr std::array labels{"Items","World Tools","Diagnostics","Mods","Save Recovery"};
    HelpyMenu::Tabs("helpy-topics",labels,topic,false);
    auto& theme=HelpyImGuiTheme::Current;
    bool changed=false;
    const auto open=[&](const char* label,Page page){
        if(HelpyImGuiTheme::SoftButton(label))OpenSidebarPage(page,theme);
    };
    switch(topic){
    case 0:
        changed|=HelpyImGuiTheme::Toggle("Show Clone tab",&theme.workspaces.Clone);
        changed|=HelpyImGuiTheme::Toggle("Show Recipes tab",&theme.workspaces.Recipes);
        if(HelpyImGuiTheme::SoftButton("Item cache settings"))RuneSchemaSettingsPanel::QuickSection=2;
        break;
    case 1:
        changed|=HelpyImGuiTheme::Toggle("Show Journal tab",&theme.workspaces.Journal);
        changed|=HelpyImGuiTheme::Toggle("Show session tools",&theme.workspaces.Tools);
        if(HelpyImGuiTheme::SoftButton("Map HUD settings"))RuneSchemaSettingsPanel::QuickSection=5;
        open("Open World",Page::Map);
        break;
    case 2:
        changed|=HelpyImGuiTheme::Toggle("Show Diagnostics in navigation",&theme.workspaces.LiveLog);
        if(HelpyImGuiTheme::SoftButton("Diagnostics settings"))SettingsCategory=4;
        break;
    case 3:
        changed|=HelpyImGuiTheme::Toggle("Compact mod list",&theme.modsCompact);
        open("Open Mods",Page::Mods);
        break;
    case 4:
        if(HelpyImGuiTheme::SoftButton("Save and backup settings"))RuneSchemaSettingsPanel::QuickSection=4;
        open("Open Save Recovery",Page::SaveRecovery);
        break;
    }
    if(changed){
        if(!theme.workspaces.Recipes){DetachedWorkspaces[1]=false;HelpyTaskbar::Current.Restore(HelpyTaskbar::Window::Recipes);}
        HelpyImGuiTheme::SaveCurrent();
    }
}
void RenderSettingsPage(const HelpyImGuiTheme::Theme& t){
    RuneSchemaSettingsPanel::TopicSettings=RenderHelpyTopics;
    auto& selected=SettingsCategory;
    constexpr std::array labels{"Helpy","Server access","RuneSchema","Appearance","Diagnostics","Backgrounds","Updates & runtime","Workspaces","Deliveries"};
#if defined(HELPY_PREVIEW)
    if(PreviewBackgroundsTab)selected=5;
    if(PreviewUpdatesTab)selected=6;
#endif
    HelpyMenu::Categories("settings-categories",labels,selected);
    auto surface=t.panel;surface.w=std::max(.94f,surface.w);ImGui::PushStyleColor(ImGuiCol_ChildBg,surface);
    ImGui::PushID(selected);
    if(HelpyImGuiTheme::BeginPanel("##settings-details",ImVec2(0,0),true,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse,true)){
        ImGui::SeparatorText(labels[selected]);
        switch(selected){
        case 0:{
            RuneSchemaSettingsPanel::QuickSettings();break;
        }
        case 1:if(HelpyMenu::BeginBody("Server access body",0))RenderServerAccess();HelpyMenu::EndBody();break;
        case 2:RuneSchemaSettingsPanel::Render();break;
        case 3:RenderSettings(t);break;
        case 4:RenderDiagnosticsSettings(t);break;
        case 5:if(HelpyMenu::BeginBody("Background settings body",0))HelpyBackgrounds::Render();HelpyMenu::EndBody();break;
        case 6:RenderUpdatesAndRuntime(t);break;
        case 7:{
            if(!HelpyMenu::BeginBody("Workspace settings body",0)){HelpyMenu::EndBody();break;}
            auto& options=HelpyImGuiTheme::Current.workspaces;bool changed=false;
            ImGui::TextWrapped("Choose the workspaces shown in navigation. Hidden workspaces keep their drafts.");
            changed|=HelpyImGuiTheme::Toggle("Authoring (inside Tools)",&options.Authoring);
            changed|=HelpyImGuiTheme::Toggle("Session tools (inside Tools)",&options.Tools);
            changed|=HelpyImGuiTheme::Toggle("Diagnostics",&options.LiveLog);
            changed|=HelpyImGuiTheme::Toggle("Server / Co-op",&options.ServerTools);
            changed|=HelpyImGuiTheme::Toggle("Journal",&options.Journal);
            if(changed)HelpyImGuiTheme::SaveCurrent();HelpyMenu::EndBody();break;
        }
        case 8:DeliveryFlagsPanel::Render();break;
        }
    }
    PS::HelpyImGuiTheme::EndPanel();ImGui::PopID();ImGui::PopStyleColor();
}
void RenderWorkspace(const HelpyImGuiTheme::Theme& t) {
    if(auto requested=HelpyPluginNavigation::TakePendingRoute();!requested.empty()){CurrentPage=Page::Home;CurrentPluginRoute=std::move(requested);}
    if(CurrentPage!=Page::Home)CurrentPluginRoute.clear();
    PollWorldMods();
    const auto pluginTabsHolder=HelpyPluginNavigation::ReadSnapshot();
    static const std::vector<HelpyPluginNavigation::Tab> emptyPluginTabs;
    const auto& pluginTabs=pluginTabsHolder?*pluginTabsHolder:emptyPluginTabs;
    if(!CurrentPluginRoute.empty()&&std::none_of(pluginTabs.begin(),pluginTabs.end(),[](const auto& tab){return tab.Route==CurrentPluginRoute;}))CurrentPluginRoute.clear();
    if(CacheBuilderPanel::Requested){CacheBuilderPanel::Requested=false;if(CurrentPage!=Page::Tools)CacheReturnPage=CurrentPage;CurrentPage=Page::Tools;CurrentTool=HelpyNavigation::ToolSection::CacheBuilder;FocusAuthoringTools=true;}
    if(!HelpyNavigation::Available(CurrentPage,t.workspaces,HelpyEnvironment::Server())){
        const auto parent=HelpyNavigation::Parent(CurrentPage);
        CurrentPage=parent!=CurrentPage?parent:Page::Settings;
    }
    if(HelpyNavigation::Parent(CurrentPage)==Page::Items)LastPlayersPage=CurrentPage;
    if(HelpyNavigation::Parent(CurrentPage)==Page::Map)LastWorldPage=CurrentPage;
    if(HelpyNavigation::Parent(CurrentPage)==Page::Tools)LastToolsPage=CurrentPage;
    const bool showSidebar=HelpyNavigation::ShowSidebar(CurrentPage);bool enterWorkspace=false;
#if defined(HELPY_PREVIEW)
    PreviewSidebarVisible=showSidebar;
#endif
    try{SpawnToolsPanel::RefreshSnapshot(SpawnToolsPanel::UiCategory==-99?0:SpawnToolsPanel::UiCategory);
        if(const auto* local=PlayerStatus::LocalCharacter(SpawnToolsPanel::UiSnapshot))RuneSchemaProfile::Observe(*local);}
    catch(const std::exception& error){
        PageErrors[static_cast<size_t>(CurrentPage)]=error.what();
        SpawnToolsPanel::UiSnapshot.erase("Players");SpawnToolsPanel::ReconcileCartRecipients(SpawnToolsPanel::UiSnapshot);
    }catch(...){
        PageErrors[static_cast<size_t>(CurrentPage)]="The player snapshot could not be refreshed.";
        SpawnToolsPanel::UiSnapshot.erase("Players");SpawnToolsPanel::ReconcileCartRecipients(SpawnToolsPanel::UiSnapshot);
    }
    SpawnToolsPanel::PollCartDelivery();
    if(MapPanel::Data.PartyDetached)MapPanel::Poll();
    PlayerInventoryPanel::Poll();ItemDetails::Poll();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::SplashVisible=!SplashEntered;
#endif
    if(!SplashEntered){
#if defined(HELPY_PREVIEW)
        PreviewSidebarVisible=false;
#endif
        RenderSplash(t);return;
    }
    if(!CurrentPluginRoute.empty()) {
        RenderPluginTopNavigation(t,pluginTabs);
        HelpyCompanionSurface::ActiveRoute=CurrentPluginRoute;
        const RuneSchemaNavUiV1 ui{sizeof(RuneSchemaNavUiV1),nullptr,
            [](void*,const char* text){if(text&&strnlen_s(text,16385)<=16384)ImGui::TextWrapped("%s",text);},
            [](void*,const char* label)->int32_t{return HelpyPluginNavigation::ButtonLabel(label,256)&&HelpyImGuiTheme::SoftButton(label);},
            [](void*){ImGui::Separator();},HelpyCompanionSurface::Draw,HelpyCompanionSurface::Return,
            [](void*,const char* label,char* buffer,uint32_t capacity)->int32_t{
                if(!HelpyPluginNavigation::Label(label,256)||!buffer||capacity<2||capacity>4096||!memchr(buffer,0,capacity))return 0;
                ImGui::PushID(label);ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x,HelpyImGuiTheme::Current.X(460)));
                const bool entered=HelpyTextInput::InputText(label,buffer,capacity,ImGuiInputTextFlags_EnterReturnsTrue);ImGui::PopID();return entered?1:0;},
            [](void*,const RuneSchemaWebPageV1* page)->int32_t{return HelpyWebPane::Draw(CurrentPluginRoute,page);}};
        const auto result=HelpyPluginNavigation::Draw(CurrentPluginRoute,ui);
        if(result!=RS_PLUGIN_OK)ImGui::TextWrapped("This plugin workspace could not finish loading.");
        if(result!=RS_PLUGIN_OK&&HelpyImGuiTheme::SoftButton("Return to Helpy"))HelpyCompanionSurface::Return(nullptr);
        if(HelpyCompanionSurface::Current.ReturnHome){HelpyCompanionSurface::Current.ReturnHome=false;CurrentPluginRoute.clear();HelpyCompanionSurface::ActiveRoute.clear();}
        return;
    }
    if(!HelpyCompanionSurface::ActiveRoute.empty()&&HelpyCompanionSurface::Active)HelpyCompanionSurface::Active->Suspend();
    HelpyCompanionSurface::ActiveRoute.clear();
    ItemGridPicker::ItemAction=[](const ItemGridPicker::Result& action){
        SpawnToolsPanel::RefreshSnapshot(SpawnToolsPanel::UiCategory);
        if(action.RequestedAction==ItemGridPicker::ContextAction::SendToPlayer){SpawnToolsPanel::OpenQuickSend(action.ActionRow);return;}
        if(SpawnToolsPanel::SelectedPlayer.empty()||!SpawnToolsPanel::CurrentCartPlayer(SpawnToolsPanel::UiSnapshot,SpawnToolsPanel::SelectedPlayer)){ItemGridPicker::CartStatus="Choose a current player before giving items.";SharedCartVisible=true;return;}

        auto items=action.ActionItems;if(items.empty())items=nlohmann::json::array({{{"Item",action.ActionPath},{"Count",action.ActionCount}}});
        SpawnToolsPanel::GiveDirectItems(std::move(items),SpawnToolsPanel::SelectedPlayer);
    };
    if(showSidebar){
    const bool controller=HelpyControllerInput::Selection.Controller;
    const bool collapsed=Sidebar.Collapsed(t.navigationCollapsed,t.navigationPinned,controller);
    if(SidebarWidthLogical<0.0f)SidebarWidthLogical=t.navigationWidth;
    const float totalLogical=ImGui::GetContentRegionAvail().x/std::max(0.01f,t.Scale());
    const float minimumContent=360.0f;
    const float dynamicMax=std::max(t.navigationMinWidth,totalLogical-minimumContent-t.splitterWidth-t.contentGutter);
    const float visibleWidth=std::clamp(SidebarWidthLogical,t.navigationMinWidth,std::min(t.navigationMaxWidth,dynamicMax));

    ImGui::PushStyleColor(ImGuiCol_ChildBg,t.navigation);
    HelpyImGuiTheme::BeginPanel("##helpy-nav",ImVec2(t.X(collapsed?72.f:visibleWidth),0),false,0,true);
#if defined(HELPY_PREVIEW)
    const auto railAt=ImGui::GetWindowPos(),railSize=ImGui::GetWindowSize();HelpyPreviewHooks::NavigationRail={railAt.x,railAt.y,railAt.x+railSize.x,railAt.y+railSize.y};
    HelpyPreviewHooks::NavigationCollapsed=collapsed;
#endif
    ImGui::Dummy(ImVec2(1,t.Y(10.0f)));
    {
        const float size=std::min(t.X(62.0f),ImGui::GetContentRegionAvail().x);ImGui::SetCursorPosX((ImGui::GetWindowWidth()-size)*0.5f);
        const auto at=ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_Text,{0,0,0,0});
        if(HelpyImGuiTheme::SoftButton("Welcome screen##navigation-logo",{size,size})){
            SplashEntered=false;SplashExit={};SplashStarted=ImGui::GetTime();
        }
        ImGui::PopStyleColor();DrawThemedLogo(ImGui::GetWindowDrawList(),at,{at.x+size,at.y+size},t);
        if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("Return to the welcome screen");
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::WelcomeLogo=HelpyPreviewHooks::LastRect();
#endif
    }
    const auto centered=[](const char* text){ImGui::SetCursorPosX(std::max(0.0f,(ImGui::GetWindowWidth()-ImGui::CalcTextSize(text).x)*0.5f));ImGui::TextUnformatted(text);};
    if(!collapsed)centered("RuneSchema");
    {
        const float control=std::max(1.f,std::min(ImGui::GetFrameHeight(),(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f));
        ImGui::SetCursorPosX(std::max(0.f,(ImGui::GetWindowWidth()-control*2-ImGui::GetStyle().ItemSpacing.x)*.5f));
        auto at=ImGui::GetCursorScreenPos();if(HelpyImGuiTheme::SoftButton("##navigation-collapse",{control,control})){Sidebar.Toggle(HelpyImGuiTheme::Current.navigationCollapsed,t.navigationPinned,controller);HelpyImGuiTheme::SaveCurrent();}
        const float direction=collapsed?1.f:-1.f;auto* draw=ImGui::GetWindowDrawList();const ImVec2 center{at.x+control*.5f,at.y+control*.5f};const float r=control*.19f;const auto color=ImGui::GetColorU32(t.accent);
        draw->AddLine({center.x-direction*r,center.y-r},{center.x+direction*r,center.y},color,1.5f);draw->AddLine({center.x+direction*r,center.y},{center.x-direction*r,center.y+r},color,1.5f);
        if(ImGui::IsItemHovered()||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip(collapsed?"Expand navigation":"Collapse navigation");
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::NavigationCollapse=HelpyPreviewHooks::LastRect();
#endif
        ImGui::SameLine();at=ImGui::GetCursorScreenPos();if(HelpyImGuiTheme::SoftButton("##navigation-pin",{control,control})){Sidebar.TogglePin(HelpyImGuiTheme::Current.navigationCollapsed,HelpyImGuiTheme::Current.navigationPinned);HelpyImGuiTheme::SaveCurrent();}
        const ImVec2 pin{at.x+control*.5f,at.y+control*.5f};const float p=control*.24f;const auto tint=ImGui::GetColorU32(t.navigationPinned?t.accentHover:t.textDisabled);
        draw->AddLine({pin.x-p,pin.y-p},{pin.x+p,pin.y-p},tint,1.5f);draw->AddLine({pin.x-p*.6f,pin.y-p},{pin.x-p,pin.y+p*.25f},tint,1.5f);draw->AddLine({pin.x+p*.6f,pin.y-p},{pin.x+p,pin.y+p*.25f},tint,1.5f);draw->AddLine({pin.x-p,pin.y+p*.25f},{pin.x+p,pin.y+p*.25f},tint,1.5f);draw->AddLine({pin.x,pin.y+p*.25f},{pin.x,pin.y+p*1.5f},tint,1.5f);
        if(t.navigationPinned)draw->AddCircleFilled({pin.x,pin.y-p*.3f},p*.4f,tint);
        if(ImGui::IsItemHovered()||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip(t.navigationPinned?"Unpin navigation; controller mode can collapse it":"Pin navigation open");
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::NavigationPin=HelpyPreviewHooks::LastRect();
#endif
    }
    ImGui::Dummy(ImVec2(1,t.Y(4.0f)));ImGui::Separator();ImGui::Dummy(ImVec2(1,t.Y(5.0f)));
    const auto sidebarDefaults=HelpyNavigationOrder::SidebarDefaults();
    static std::optional<Page> revealed;
    const auto route=HelpyNavigation::Parent(CurrentPage);
    const bool reveal=revealed!=route;
    revealed=route;
    std::vector<Page> routes,lowerRoutes;bool lower=false;
    for(int id:HelpyNavigationOrder::Ordered(HelpyNavigationOrder::SidebarSurface,sidebarDefaults)){
        if(id==HelpyNavigationOrder::SidebarDivider){lower=true;continue;}
        const auto page=static_cast<Page>(id);
        if(HelpyNavigation::Available(page,t.workspaces,HelpyEnvironment::Server()))(lower?lowerRoutes:routes).push_back(page);
    }
    const float spacing=ImGui::GetStyle().ItemSpacing.y;
    const auto rowHeight=[&](Page page){
        if(collapsed)return t.Y(t.navigationItemHeight)+spacing;
        const auto text=ImGui::CalcTextSize(PageTitle(page),nullptr,false,std::max(1.f,ImGui::GetContentRegionAvail().x-t.X(46)));
        return std::max(t.Y(t.navigationItemHeight),text.y+t.Y(18))+spacing;
    };
    float routeHeight=pluginTabs.size()*(t.Y(t.navigationItemHeight)+spacing),lowerHeight=0;for(auto page:routes)routeHeight+=rowHeight(page);for(auto page:lowerRoutes)lowerHeight+=rowHeight(page);
    const float budget=std::max(1.f,ImGui::GetContentRegionAvail().y-t.Y(84)-t.Y(8)-spacing*3);
    lowerHeight=std::min(lowerHeight,budget*(routes.empty()?1.f:.5f));
    const float routeLimit=std::max(1.f,budget-lowerHeight);
    if(HelpyImGuiTheme::BeginPanel("##helpy-destinations",ImVec2(0,std::max(1.f,std::min(routeHeight,routeLimit))),false)) {
        for(auto page:routes)NavItem(page,t,sidebarDefaults,reveal);
        for(const auto& tab:pluginTabs) {
            // Same row as Helpy's own pages: the plugin's icon, then its title.
            ImGui::PushID(tab.Route.c_str());
            const bool active=CurrentPluginRoute==tab.Route;const float w=ImGui::GetContentRegionAvail().x;const bool compact=collapsed||w<t.X(120.0f);
            const float h=t.Y(t.navigationItemHeight);const auto at=ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled(at,{at.x+w,at.y+h},ImGui::GetColorU32(active?t.navigationActive:t.navigation),t.X(6));
            ImGui::PushStyleColor(ImGuiCol_Header,{0,0,0,0});ImGui::PushStyleColor(ImGuiCol_HeaderHovered,{0,0,0,0});ImGui::PushStyleColor(ImGuiCol_HeaderActive,{0,0,0,0});
            if(ImGui::Selectable("##plugin-nav",active,0,{w,h})){Sidebar.Navigate();CurrentPage=Page::Home;CurrentPluginRoute=tab.Route;}
            ImGui::PopStyleColor(3);
            const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();const float icon=t.Y(t.navigationIconSize);
            HelpyPluginIcons::Draw(ImGui::GetWindowDrawList(),tab,{compact?(a.x+b.x)*.5f:a.x+t.X(18),(a.y+b.y)*.5f},icon,active?t.accentHover:t.icon);
            if(!compact){const float textWidth=std::max(1.0f,w-t.X(46.0f));const auto textSize=ImGui::CalcTextSize(tab.Title.c_str(),nullptr,false,textWidth);
                ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(a.x+t.X(36.0f),a.y+(h-textSize.y)*.5f),ImGui::GetColorU32(active?t.text:t.textDisabled),tab.Title.c_str(),nullptr,textWidth);}
            else if(ImGui::IsItemHovered()||ImGui::IsItemFocused())PS::HelpyImGuiTheme::Tooltip("%s",tab.Title.c_str());
            ImGui::PopID();
        }
    }
    PS::HelpyImGuiTheme::EndPanel();
    const auto divider=ImGui::GetCursorScreenPos();const float dividerWidth=std::max(1.f,ImGui::GetContentRegionAvail().x),dividerHeight=t.Y(8);
    ImGui::InvisibleButton("##sidebar-divider",{dividerWidth,dividerHeight});
    ImGui::GetWindowDrawList()->AddLine({divider.x,divider.y+dividerHeight*.5f},{divider.x+dividerWidth,divider.y+dividerHeight*.5f},ImGui::GetColorU32(t.separator));
    NavigationOrder::Drag(HelpyNavigationOrder::SidebarSurface,static_cast<Page>(HelpyNavigationOrder::SidebarDivider),sidebarDefaults,"Navigation divider");
    if(HelpyImGuiTheme::BeginPanel("##helpy-lower-destinations",{0,std::max(1.f,lowerHeight)},false))for(auto page:lowerRoutes)NavItem(page,t,sidebarDefaults,reveal);
    PS::HelpyImGuiTheme::EndPanel();
    const float runtimeLogical=collapsed?(HelpyEnvironment::SharedStoreBadge()?16.f:24.f):HelpyBranding::RuntimeIconSize;
    const auto runtimeSize=RuntimeBadgeSize(t,runtimeLogical);
    const float runtimeY=ImGui::GetCursorPosY()+std::max(0.f,ImGui::GetContentRegionAvail().y-t.Y(84))+(t.Y(84)-runtimeSize.y)*.5f;
    ImGui::SetCursorPos({std::max(0.f,(ImGui::GetWindowWidth()-runtimeSize.x)*.5f),runtimeY});
    RenderRuntimeBadge(t,runtimeLogical);
    PS::HelpyImGuiTheme::EndPanel();ImGui::PopStyleColor();

    ImGui::SameLine(0,0);ImGui::PushID("helpy-nav-splitter");
    const float splitHeight=ImGui::GetContentRegionAvail().y;
    ImGui::BeginDisabled(collapsed);ImGui::InvisibleButton("##split",ImVec2(t.X(t.splitterWidth),std::max(1.0f,splitHeight)));ImGui::EndDisabled();
    const bool splitHover=ImGui::IsItemHovered(),splitActive=ImGui::IsItemActive();
    if(splitHover||splitActive)ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if(splitActive&&ImGui::GetIO().MouseDelta.x!=0.0f) {
        SidebarWidthLogical=visibleWidth+ImGui::GetIO().MouseDelta.x/std::max(0.01f,t.Scale());
        SidebarWidthLogical=std::clamp(SidebarWidthLogical,t.navigationMinWidth,std::min(t.navigationMaxWidth,dynamicMax));HelpyImGuiTheme::Current.navigationWidth=SidebarWidthLogical;
    }
    static bool navDirty=false;if(splitActive)navDirty=true;if(navDirty&&!ImGui::IsMouseDown(ImGuiMouseButton_Left)){HelpyImGuiTheme::SaveCurrent();navDirty=false;}
    ImGui::PopID();

    ImGui::SameLine(0,t.X(t.contentGutter));
    }
    if(enterWorkspace)HelpyControllerInput::FocusNext();
    HelpyImGuiTheme::BeginPanel("##helpy-content",ImVec2(0,0),false,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
    static std::optional<Page> navigationPage;static bool navigationPending=false;
    if(navigationPage!=CurrentPage){navigationPage=CurrentPage;navigationPending=true;}
    const bool controllerArrival=navigationPending&&HelpyControllerInput::Selection.Controller;
    if(CurrentPage!=Page::Home&&controllerArrival&&!ImGui::IsAnyItemActive()&&!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId)){
        auto* window=ImGui::GetCurrentWindow();ImGui::FocusWindow(window,ImGuiFocusRequestFlags_UnlessBelowModal);
        if(ImGui::GetCurrentContext()->NavWindow==window){ImGui::NavInitWindow(window,true);ImGui::SetNavCursorVisible(true);navigationPending=false;}
    }
    RenderInformationBar(t,false);
    RenderWorkspaceTabs(t,controllerArrival&&!navigationPending);
    static HelpyUiMotion::PageFade pageFade;
    float pageAlpha=pageFade.Alpha(static_cast<int>(CurrentPage),ImGui::GetTime(),ClientAreaAnimations!=FALSE);
#if defined(HELPY_PREVIEW)
    pageAlpha=HelpyPreviewHooks::PageTransitionElapsed?.6f+.4f*HelpyUiMotion::Ease(*HelpyPreviewHooks::PageTransitionElapsed):1.f;
    HelpyPreviewHooks::PageTransitionAlpha=pageAlpha;
#endif
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*pageAlpha);
    if(CurrentPage==Page::Map||CurrentPage==Page::Recipes){
        const size_t index=CurrentPage==Page::Map?0:1;
        if(!HelpyImGuiTheme::NativePresentation&&HelpyImGuiTheme::SoftButton(DetachedWorkspaces[index]?"Dock back":index==0?"Detach Map":"Detach Recipes"))DetachedWorkspaces[index]=!DetachedWorkspaces[index];
    }
    const bool cartAllowed=CurrentPage==Page::Creation||CurrentPage==Page::Recipes||CurrentPage==Page::Spawns||CurrentPage==Page::Map;
    if(cartAllowed){
        const auto caption="Cart ("+std::to_string(ItemGridPicker::SharedCart.Entries().size())+")";
        if((CurrentPage==Page::Map||CurrentPage==Page::Recipes)&&ImGui::GetContentRegionAvail().x>t.X(130))ImGui::SameLine();
        if(HelpyImGuiTheme::SoftButton(caption.c_str()))SharedCartVisible=!SharedCartVisible;
    }
    if(CurrentPage!=Page::Home){HomeLinkDetails=-1;ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextWrapped("%s",HelpyNavigation::Description(CurrentPage));ImGui::PopStyleColor();ImGui::Separator();}
    const std::string scrollId="##helpy-scroll-"+std::to_string(static_cast<int>(CurrentPage));
    const bool hasBayDock=CurrentPage==Page::Creation||CurrentPage==Page::Recipes||(CurrentPage==Page::Spawns&&SpawnToolsPanel::ExtraLootBay);
    const bool dockBay=hasBayDock&&!ItemGridPicker::DetachedBay;
    ItemGridPicker::DockedBay=hasBayDock;
    // Reserve the toolbar/footer rows and one full item card before dividing editor space.
    const float minimumBayHeight=t.Y(t.gridCardHeight+2*t.contentPaddingY+48)+ImGui::GetFrameHeightWithSpacing()*8;
    const float bayHeight=ItemBayLayout::PaneHeight(t.Y(t.dockedBayHeight),std::max(1.0f,ImGui::GetContentRegionAvail().y-t.Y(150)),minimumBayHeight);
    const float editorHeight=dockBay?(ItemGridPicker::Bay.Expanded?1.f:std::max(t.Y(110),ImGui::GetContentRegionAvail().y-bayHeight-ImGui::GetFrameHeightWithSpacing())):0;
    const bool pinned=CurrentPage==Page::Settings||CurrentPage==Page::Mods||CurrentPage==Page::ModMenu2||CurrentPage==Page::Tools||CurrentPage==Page::Spawns||CurrentPage==Page::LiveLog||CurrentPage==Page::Journal||CurrentPage==Page::Authoring||CurrentPage==Page::Notifications;
    HelpyMenu::FocusContent();
    // Confirm enters a contained pane; D-pad movement does not leave the current section.
    const bool scrollVisible=pinned?HelpyImGuiTheme::BeginPanel(scrollId.c_str(),{0,editorHeight},false,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse,!pinned):HelpyImGuiTheme::BeginScroll(scrollId.c_str(),ImVec2(0,editorHeight),false,true);
    if(scrollVisible&&!(dockBay&&ItemGridPicker::Bay.Expanded)) {
        ImGui::Dummy(ImVec2(1,t.Y(4.0f)));
        auto& pageError=PageErrors[static_cast<size_t>(CurrentPage)];
        if(!pageError.empty()) {
            ImGui::TextColored(t.error,"This page could not finish loading.");ImGui::TextWrapped("%s",pageError.c_str());
            if(HelpyImGuiTheme::SoftButton("Retry page"))pageError.clear();
        } else {
            ImGuiErrorRecoveryState recovery;ImGui::ErrorRecoveryStoreState(&recovery);
            try {
                switch(CurrentPage) {
                case Page::Home:RenderHome(t,pluginTabs);break;
                case Page::Profile:if(ProfilePanel::Render(SpawnToolsPanel::UiSnapshot))CurrentPage=Page::SaveEditor;break;
                case Page::Items:SpawnToolsPanel::Render(SpawnToolsPanel::View::Items);break;
                case Page::Creation:SpawnToolsPanel::Render(SpawnToolsPanel::View::ItemLab);break;
                case Page::Recipes:if(!DetachedWorkspaces[1])SpawnToolsPanel::Render(SpawnToolsPanel::View::Recipes);else ImGui::TextWrapped("Recipes is open in a separate window. The shared Item Bay remains available below or detached.");break;
                case Page::Map:if(!DetachedWorkspaces[0])MapPanel::Render();else ImGui::TextWrapped("Map is open in a separate window. Minimized windows can be restored from Helpy's taskbar.");break;
                case Page::LiveLog:
                    DiagnosticsPanel::Render(DiagnosticStore,&DiagnosticHistory,&DiagnosticMutes);break;
                case Page::Mods:ModsPanel::Render();break;
                case Page::SaveRecovery:SaveRecoveryPanel::Render();break;
                case Page::BugReport:BugReportPanel::Render();break;
                case Page::Notifications:NotificationsPanel::Render();break;
                case Page::ModMenu2:ModMenu2Panel::Render();break;
                case Page::SaveEditor:SpawnToolsPanel::RefreshSnapshot(0);SaveEditorPanel::Render(SpawnToolsPanel::UiSnapshot,SpawnToolsPanel::UiRevision);break;
                case Page::Journal:JournalPanel::Render();break;
                case Page::DedicatedServer:
                    if(HelpyImGuiTheme::SoftButton("Items"))CurrentPage=Page::Items;
                    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Map & teleportation"))CurrentPage=Page::Map;
                    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Spawns"))CurrentPage=Page::Spawns;
                    ServerControlPanel::Render([]{RenderServerAccess(HelpyEnvironment::Server()||RuntimeConnectionPanel::Read().Host);});
                    break;
                case Page::Settings:
                    if(controllerArrival&&!navigationPending)HelpyControllerInput::EnterSection();
                    RenderSettingsPage(t);break;
                case Page::Authoring:AuthoringPanel::SessionTools=[] {SpawnToolsPanel::RenderSessionCleanup();};AuthoringPanel::OpenSpawns=[] {CurrentPage=Page::Spawns;};AuthoringPanel::Render();break;
                case Page::Spawns:{
#if defined(HELPY_PREVIEW)
                    if(PreviewSelectSections)CurrentSpawn=PreviewWantedSpawn;
#endif
                    int section=static_cast<int>(CurrentSpawn);constexpr std::array labels{"Resources","NPCs","AI / Enemies"};
                    HelpyMenu::Tabs("spawns",labels,section);CurrentSpawn=static_cast<HelpyNavigation::SpawnSection>(section);
                    if(HelpyMenu::BeginBody("Spawn body",section)){
                        SpawnToolsPanel::ForcedActorMode=section==0?-1:section==1?0:1;
                        SpawnToolsPanel::Render(section==0?SpawnToolsPanel::View::Resources:SpawnToolsPanel::View::Ai);
                    }HelpyMenu::EndBody();break;
                }
                case Page::Tools:{
#if defined(HELPY_PREVIEW)
                    if(PreviewSelectSections)CurrentTool=PreviewWantedTool;
#endif
                    if(FocusAuthoringTools){FocusAuthoringTools=false;CurrentTool=HelpyNavigation::ToolSection::CacheBuilder;}
                    using Tool=HelpyNavigation::ToolSection;
                    constexpr std::array allLabels{"Authoring tools","Item cache","Repair","Extensions","Maintenance","Session cleanup","Building tools"};
                    constexpr std::array allRoutes{Tool::CacheBuilder,Tool::ItemCache,Tool::Repair,Tool::Extensions,Tool::Maintenance,Tool::Cleanup,Tool::Buildings};
                    const size_t count=t.workspaces.Tools?(t.advancedMode?7:6):4;
                    std::vector<const char*> labels(allLabels.begin(),allLabels.begin()+count);std::vector<Tool> routes(allRoutes.begin(),allRoutes.begin()+count);
                    if(DeveloperToolsPanel::Loaded()){labels.push_back("Advanced Tooling");routes.push_back(Tool::Developer);}
                    const auto found=std::find(routes.begin(),routes.end(),CurrentTool);int section=found==routes.end()?0:static_cast<int>(found-routes.begin());
                    if(CurrentTool==Tool::CacheBuilder&&CacheReturnPage){
                        const auto label=std::string("Back to ")+HelpyNavigation::Title(*CacheReturnPage);
                        if(HelpyImGuiTheme::SoftButton(label.c_str())){CurrentPage=*CacheReturnPage;CacheReturnPage.reset();}
#if defined(HELPY_PREVIEW)
                        HelpyPreviewHooks::MenuTabs["cache-return"]=HelpyPreviewHooks::LastRect();
#endif
                    }
                    if(controllerArrival&&!navigationPending&&!ImGui::GetCurrentContext()->NavId)HelpyControllerInput::EnterSection();
                    HelpyMenu::Categories("utilities",labels,section);CurrentTool=routes[section];
                    auto surface=t.panel;surface.w=std::max(.94f,surface.w);ImGui::PushStyleColor(ImGuiCol_ChildBg,surface);
                    ImGui::PushID(section);
                    const bool details=HelpyImGuiTheme::BeginPanel("##tool-details",{0,0},true,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
                    if(details&&HelpyMenu::BeginBody("Utility body",section))switch(CurrentTool){
                    case Tool::CacheBuilder:
                        RenderAuthorToolsDownload();
                        if(ModsPanel::Snapshot.is_null()&&!ModsPanel::Worker.valid())ModsPanel::Start({{"Action","ModsRead"}});ModsPanel::Poll();
                        CacheBuilderPanel::Render(ModsPanel::Snapshot,ModsPanel::Rows);break;
                    case Tool::ItemCache:RenderIconCacheSettings(true,true);break;
                    case Tool::Repair:RuneSchemaRepairPanel::Render();break;
                    case Tool::Extensions:HudExtensionsPanel::Render();break;
                    case Tool::Developer:DeveloperToolsPanel::Render();break;
                    case Tool::Maintenance:{
                        ImGui::TextWrapped("Refresh catalogs and players when installed content changes.");
                        if(HelpyImGuiTheme::SoftButton("Refresh players"))QueuePlayerRefresh(false);
                        static bool acknowledged=false;
                        HelpyImGuiTheme::Toggle("Allow a full scan to load additional candidate assets",&acknowledged);
                        ImGui::BeginDisabled(!acknowledged||SpawnToolRequests::IsWaiting());
                        if(HelpyImGuiTheme::SoftButton("Rebuild live catalog")){SpawnToolRequests::Submit({{"Action","IndexQuickCatalog"}});acknowledged=false;}
                        ImGui::EndDisabled();ImGui::TextWrapped("%s",SpawnToolsPanel::UiSnapshot.value("Status",std::string{}).c_str());break;
                    }
                    case Tool::Cleanup:SpawnToolsPanel::RenderSessionCleanup();break;
                    case Tool::Buildings:SpawnToolsPanel::Render(SpawnToolsPanel::View::Buildings);break;
                    default:break;
                    }if(details)HelpyMenu::EndBody();PS::HelpyImGuiTheme::EndPanel();ImGui::PopID();ImGui::PopStyleColor();break;
                }
                }
            }catch(const std::exception& error){pageError=error.what();}
            catch(...){pageError="An unexpected interface error occurred.";}
            if(!pageError.empty()) {
                auto& io=ImGui::GetIO();const bool previousAssert=io.ConfigErrorRecoveryEnableAssert;io.ConfigErrorRecoveryEnableAssert=false;
                ImGui::ErrorRecoveryTryToRecoverState(&recovery);io.ConfigErrorRecoveryEnableAssert=previousAssert;
            }
        }
    }
    if(pinned)PS::HelpyImGuiTheme::EndPanel();else HelpyImGuiTheme::EndScroll(t);
    if(dockBay){
        ItemGridPicker::ResizeDivider("docked-item-bay-height",true,HelpyImGuiTheme::Current.dockedBayHeight,minimumBayHeight/std::max(.01f,t.Scale()*t.density),900,-1.0f/std::max(.01f,t.Scale()*t.density));
        ImGui::SeparatorText("Item Bay");
        if(HelpyImGuiTheme::BeginPanel("##shared-bay-dock",ImVec2(0,0),false)){
            ItemGridPicker::DockedBay=false;ItemGridPicker::RenderShared(SpawnToolsPanel::UiSnapshot,SpawnToolsPanel::UiRevision,true);
        }PS::HelpyImGuiTheme::EndPanel();
    }
    ItemGridPicker::DockedBay=false;ImGui::PopStyleVar();PS::HelpyImGuiTheme::EndPanel();
    if(SharedCartVisible&&cartAllowed){
        const float cartPad=t.X(8);const ImVec2 cartMin{MainSurfacePosition.x+cartPad,MainSurfacePosition.y+cartPad};
        const ImVec2 cartMax{MainSurfacePosition.x+MainSurfaceSize.x-cartPad,MainSurfacePosition.y+MainSurfaceSize.y-cartPad};
        ImGui::SetNextWindowSizeConstraints({std::min(t.X(240),cartMax.x-cartMin.x),std::min(t.Y(220),cartMax.y-cartMin.y)},
            {std::max(1.f,cartMax.x-cartMin.x),std::max(1.f,cartMax.y-cartMin.y)});
        ImGui::SetNextWindowSize(ImVec2(t.X(480),t.Y(540)),ImGuiCond_FirstUseEver);
        HelpyImGuiTheme::CenterNextWindow();
        if(ImGui::Begin("Your cart",&SharedCartVisible,ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoSavedSettings)){
            const auto position=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
            const ImVec2 fitted{std::clamp(position.x,cartMin.x,std::max(cartMin.x,cartMax.x-size.x)),std::clamp(position.y,cartMin.y,std::max(cartMin.y,cartMax.y-size.y))};
            if(fitted.x!=position.x||fitted.y!=position.y)ImGui::SetWindowPos(fitted);
            if(CurrentPage==Page::Tools)SpawnToolsPanel::RefreshSnapshot(-1);
            SpawnToolsPanel::RenderCartDock(ImVec2(0,0),[]{SpawnToolsPanel::RenderCartRecipient(SpawnToolsPanel::UiSnapshot);});
        }ImGui::End();
    }
}
}

bool HelpyStandaloneWindow::Start() {
    if(m_thread.joinable())return m_ready.load();m_stop=false;m_started=false;m_thread=std::thread([this]{
        try{ThreadMain();}
        catch(const std::exception& error){SetError(error.what());m_ready=false;m_started=true;m_visible=false;if(auto* host=PluginRuntimeServices::Host;host&&host->Log)host->Log(RS_LOG_ERROR,"RuneSchema.Helpy",error.what());}
        catch(...){SetError("Unexpected RSMK window failure");m_ready=false;m_started=true;m_visible=false;if(auto* host=PluginRuntimeServices::Host;host&&host->Log)host->Log(RS_LOG_ERROR,"RuneSchema.Helpy","Unexpected RSMK window failure");}
    });
    for(int i=0;i<500&&!m_started.load();++i)Sleep(2);return m_ready.load();
}
void HelpyStandaloneWindow::Toggle(){if(m_threadId)PostThreadMessageW(m_threadId,ToggleMessage,0,0);}
void HelpyStandaloneWindow::PollHotkey(bool){
    const auto foreground=GetForegroundWindow();const auto binding=HelpyBindingActions::Keyboard();
    const bool allowed=!HelpyBindingPicker::Active()&&HelpyPopupInput::CanToggle(GameWindow(foreground),OwnsWindow(foreground)||(m_nativeOverlay.Visible()&&foreground==m_gameWindow));
    if(HelpyBindingActions::KeyPressed("helpy",binding,allowed))Toggle();
}
void HelpyStandaloneWindow::ReloadTheme(){if(m_threadId)PostThreadMessageW(m_threadId,ReloadMessage,0,0);}
void HelpyStandaloneWindow::Shutdown(){if(!m_thread.joinable())return;m_stop=true;HelpyIconPacks::Progress.Cancel=true;if(m_threadId)PostThreadMessageW(m_threadId,StopMessage,0,0);m_thread.join();HudExtensionsPanel::Shutdown();HelpyModCacheBuilder::Shutdown();ModsPanel::Shutdown();HelpyIconPacks::Shutdown();LiveLogPanel::Shutdown();m_threadId=0;m_ready=false;}
std::string HelpyStandaloneWindow::Error() const{std::scoped_lock lock(m_errorMutex);return m_error;}
void HelpyStandaloneWindow::SetError(std::string value){
    {std::scoped_lock lock(m_errorMutex);if(m_error==value)return;m_error=value;}
    if(!value.empty())try{if(auto* host=PluginRuntimeServices::Host;host&&host->Log){const auto message="[RS-UI-001] "+value;host->Log(RS_LOG_ERROR,"RuneSchema.Helpy",message.c_str());}}catch(...){}
}
bool HelpyStandaloneWindow::OpenPopup(bool desktop) {
    const auto game=GetForegroundWindow();if(!PluginRuntimeServices::ExternalDesktop&&!HelpyEnvironment::Server()&&!GameWindow(game))return false;
    m_desktopWindow=desktop;
    m_gameWindow=GameWindow(game)?game:m_gameWindow;
    const bool hudWanted=!desktop&&PluginRuntimeServices::ExternalDesktop&&HelpyImGuiTheme::Current.gameOverlay&&HelpyImGuiTheme::Current.nativeOverlay&&!HelpyEnvironment::Server();
    // The game is running but Helpy hasn't attached yet (it retries every 2 s): wait up to 5 s so the
    // page opens in the HUD instead of in Helpy's desktop window. With no game running it opens at once.
    if(hudWanted&&!PluginRuntimeServices::GameProcessId.load()&&GameWindow(m_gameWindow)){
        if(m_hudOpenWait==std::chrono::steady_clock::time_point{}){m_hudOpenWait=std::chrono::steady_clock::now()+std::chrono::seconds(5);return true;}
        if(std::chrono::steady_clock::now()<m_hudOpenWait)return true;
    }
    m_hudOpenWait={};
    if(hudWanted&&PluginRuntimeServices::GameProcessId.load()){
        if(GameWindow(m_gameWindow)&&GetForegroundWindow()!=m_gameWindow)SetForegroundWindow(m_gameWindow);
        m_gameOverlay.Restore(m_hwnd);ShowWindow(m_hwnd,SW_HIDE);m_nativeOverlay.Show();m_visible=true;
        if(m_bayWindow)ShowWindow(m_bayWindow,SW_HIDE);if(m_cacheWindow)ShowWindow(m_cacheWindow,SW_HIDE);for(auto& panel:m_workspaces)if(panel.Window)ShowWindow(panel.Window,SW_HIDE);
        LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());QueuePlayerRefresh(true);return true;
    }
    m_nativeOverlay.Hide();NativeCaption.RefreshControls(m_hwnd);
    // Fit the hidden surface first; reopening the tray must not resize it twice.
    if(IsIconic(m_hwnd))ShowWindow(m_hwnd,SW_RESTORE);
    SyncGameOverlay(true);ShowWindow(m_hwnd,SW_SHOWNOACTIVATE);m_visible=true;
    if(m_bayWindow&&ItemGridPicker::DetachedBay&&!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::ItemBay))ShowWindow(m_bayWindow,SW_SHOWNOACTIVATE);
    if(m_cacheWindow&&HelpyIconPacks::Detached&&!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::IconCache))ShowWindow(m_cacheWindow,SW_SHOWNOACTIVATE);
    for(size_t i=0;i<m_workspaces.size();++i)if(m_workspaces[i].Window&&WorkspaceDetached(i)&&!HelpyTaskbar::Current.Contains(WorkspaceTask(i)))ShowWindow(m_workspaces[i].Window,SW_SHOWNOACTIVATE);
    const bool overlay=m_gameOverlay.Active()&&GameWindow(game);
    if(!HelpyGameOverlay::Focus(m_hwnd,m_gameWindow,overlay))PushToast("Click Helpy's taskbar icon to give it keyboard and mouse focus.",5.0);
    SyncGameOverlay();
#if !defined(HELPY_PREVIEW)
    if(!LazyCatalog::LocalSubmit)HelpyCachedCatalog::Configure();
#endif
    LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());QueuePlayerRefresh(true);return true;
}
void HelpyStandaloneWindow::ClosePopup(){
    HelpySupportPage::Close();HelpyWebPane::Suspend();
#if defined(HELPY_PREVIEW)
    ++HelpyPreviewHooks::HideRequests;
#endif
    HudExtensionsPanel::PanelId.clear();HudExtensionsPanel::OpenRequested=false;HudExtensionsPanel::CloseRequested=true;
    ModMenu2Panel::Visibility(false);
    if(HelpyCompanionSurface::Active)HelpyCompanionSurface::Active->Suspend();
    m_nativeOverlay.Hide();
    HelpyControllerInput::Suspend();
    HelpyTextInput::Clear();
    if(auto* ui=ImGui::GetCurrentContext()){ImGui::GetIO().ClearInputKeys();ImGui::GetIO().ClearInputMouse();HelpyImGuiTheme::CloseTransientUi();}
    // Closing Helpy must not steal focus back from an unrelated application.
    const auto foreground=GetForegroundWindow();const bool returnToGame=HelpyPopupInput::ReturnToGame(OwnsWindow(foreground),GameWindow(m_gameWindow));
    m_visible=false;ShowWindow(m_hwnd,PluginRuntimeServices::ExternalDesktop&&m_tray.Ready()?SW_HIDE:HelpyEnvironment::Server()||PluginRuntimeServices::ExternalDesktop?SW_MINIMIZE:SW_HIDE);
    SyncGameOverlay();
    if(m_bayWindow)ShowWindow(m_bayWindow,SW_HIDE);
    if(m_cacheWindow)ShowWindow(m_cacheWindow,SW_HIDE);
    for(auto& panel:m_workspaces)if(panel.Window)ShowWindow(panel.Window,SW_HIDE);
    if(OwnsWindow(GetCapture())){ReleaseCapture();if(ImGui::GetCurrentContext())ImGui::GetIO().AddMouseButtonEvent(0,false);}
    if(returnToGame)SetForegroundWindow(m_gameWindow);
}

void HelpyStandaloneWindow::SyncGameOverlay(bool opening){
    const bool enabled=HelpyImGuiTheme::Current.gameOverlay&&!m_desktopWindow&&!HelpyEnvironment::Server()&&!m_nativeOverlay.Wanted();
    const auto companions=[&](bool focused){
        HelpyGameOverlay::Companion(m_bayWindow,focused);HelpyGameOverlay::Companion(m_cacheWindow,focused);
        for(const auto& panel:m_workspaces)HelpyGameOverlay::Companion(panel.Window,focused);
    };
    if(!enabled||(!opening&&(!m_visible.load()||IsIconic(m_hwnd)))){
        if(m_gameOverlay.Focused())companions(false);
        if(enabled)m_gameOverlay.Suspend(m_hwnd);else m_gameOverlay.Restore(m_hwnd);return;
    }
    if(!GameWindow(m_gameWindow)){
        const auto now=std::chrono::steady_clock::now();
        if(now>=m_nextOverlayGame){
            m_nextOverlayGame=now+std::chrono::seconds(1);m_gameWindow=nullptr;
            EnumWindows([](HWND window,LPARAM state)->BOOL{
                if(GameWindow(window)){*reinterpret_cast<HWND*>(state)=window;return FALSE;}return TRUE;
            },reinterpret_cast<LPARAM>(&m_gameWindow));
        }
    }
    const auto foreground=GetForegroundWindow();
    m_gameOverlay.Update(m_hwnd,GameWindow(m_gameWindow)?m_gameWindow:nullptr,enabled,opening||(m_visible.load()&&!IsIconic(m_hwnd)),
        OwnsWindow(foreground),HelpyCompanionSurface::Opaque()?1.f:HelpyImGuiTheme::Current.overlayOpacity,HelpyImGuiTheme::Current.overlaySize);
    companions(m_gameOverlay.Focused());
}
void HelpyStandaloneWindow::ThreadMain() {
    m_threadId=GetCurrentThreadId();
    if(PluginRuntimeServices::ExternalDesktop)ImGui_ImplWin32_EnableDpiAwareness();
    RefreshMotionPreference();
    const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    WNDCLASSEXW wc{sizeof(wc),CS_CLASSDC,WndProc,0,0,m_module,nullptr,LoadCursorW(nullptr,IDC_ARROW),nullptr,nullptr,L"RuneSchema.Helpy.Window",nullptr};
    wc.hIcon=static_cast<HICON>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,32,32,LR_SHARED));
    wc.hIconSm=static_cast<HICON>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,16,16,LR_SHARED));
    std::string diagnosticStart;
    DWORD diagnosticPid=0;
    uint64_t nextDiagnosticAttach=0;
    const auto diagnosticOwner=[](){
        return PluginRuntimeServices::ExternalDesktop?PluginRuntimeServices::GameProcessId.load():GetCurrentProcessId();
    };
    const auto currentDiagnostic=[&](std::string_view record){
        return diagnosticPid&&diagnosticPid==diagnosticOwner()&&DiagnosticSession::Includes(diagnosticStart,record);
    };
    HelpyCoreLink::Link coreLink;
    const auto cleanup=[&](void*){
        coreLink.Stop();
        try{nlohmann::json ignored;if(PluginRuntimeServices::ExternalDesktop&&RuneSchemaSettingsPanel::Remote)RuneSchemaSettingsPanel::Remote({{"Action","HelpyNativeOverlay"},{"Payload",{{"Action","DesktopInput"},{"Enabled",false}}}},ignored);}catch(...){}
        try{nlohmann::json ignored;if(RuneSchemaSettingsPanel::Remote)RuneSchemaSettingsPanel::Remote({{"Action","HelpyNativeOverlay"},{"Payload",{{"Action","GuideReservation"},{"Enabled",false}}}},ignored);}catch(...){}
        try{nlohmann::json ignored;if(RuneSchemaSettingsPanel::Remote)RuneSchemaSettingsPanel::Remote({{"Action","HelpyVisibility"},{"Visible",false}},ignored);}catch(...){}
        m_publishedWindow=nullptr;ClosePopup();HelpyWebPane::Close();HelpyBrowser::Shutdown();m_nativeOverlay.Shutdown();HelpyControllerInput::Shutdown();m_tray.Remove();
        HelpyRuntimeMonitor::Shutdown();LiveLogPanel::DrainPending();StructuredLogFeed::DrainPending();
        NotificationsPanel::Shutdown();
        ModMetadataPanel::Shutdown();
        ModSaveFilesPanel::Shutdown();
        AchievementsPanel::CloseModWindow();
        ModMenu2Panel::Shutdown();
        if(!DiagnosticStore.Events().empty())DiagnosticHistory.Queue(DiagnosticStore,true);
        DiagnosticHistory.Close();
        HelpyAchievements::Shutdown();AchievementOverlay.Close();
        DiagnosticOverlay.Close();CoordinatesOverlay.Close();StartupOverlay.Close();HelpyCoordinates::Shutdown();HelpyStartupProgress::Shutdown();StructuredLogFeed::Shutdown();DiagnosticsPanel::Shutdown();
        LiveLogPanel::OnEntry={};LiveLogPanel::OnBackfillEntry={};LiveLogPanel::OnUE4SSEntry={};
        if(ImGui::GetCurrentContext()){
            ItemIconCache::Shutdown();
            HelpyWikiIcons::Cancel();
            if(ImGui::GetIO().BackendRendererUserData)ImGui_ImplDX11_Shutdown();
            ItemIconCache::ReleaseTextures();
            MapPanel::Shutdown();
            HelpyMiniMap::Shutdown();
            HelpyWikiIcons::Shutdown();
            if(ImGui::GetIO().BackendPlatformUserData)ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext();
        }
        DestroyItemBay();DestroyIconCache();for(size_t i=0;i<m_workspaces.size();++i)DestroyWorkspacePanel(i);ReleaseBrandTextures();DestroyDevice();
        if(m_hwnd){RememberPlacement(m_hwnd);DestroyWindow(m_hwnd);}m_hwnd=nullptr;
        UnregisterClassW(wc.lpszClassName,m_module);m_ready=false;
        if(SUCCEEDED(com))CoUninitialize();
    };
    std::unique_ptr<void,decltype(cleanup)> resources(reinterpret_cast<void*>(1),cleanup);
    coreLink.Start();
    RegisterClassExW(&wc);HelpyWindowPlacement::Load(HostServices::StateDirectory()/"window-placement.json");
    m_hwnd=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,HelpyBranding::WindowTitle,WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,1280,900,nullptr,nullptr,m_module,this);
    if(!m_hwnd){SetError("CreateWindowExW failed");m_started=true;return;}
    HelpyWindowPlacement::Restore(m_hwnd,"main",760,560);
    const UINT initialDpi=GetDpiForWindow(m_hwnd);HelpyImGuiTheme::SetRuntimeDpi(initialDpi?float(initialDpi)/96.f:1.f);
    DragAcceptFiles(m_hwnd,TRUE);
    SendMessageW(m_hwnd,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(wc.hIcon));
    SendMessageW(m_hwnd,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(wc.hIconSm));
    ApplyCaptionTheme(m_hwnd,HelpyImGuiTheme::Current,true);
    if(!CreateDevice()){SetError("Direct3D 11 initialization failed");m_started=true;return;}
    IMGUI_CHECKVERSION();ImGui::CreateContext();auto& io=ImGui::GetIO();io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;io.IniFilename=nullptr;
    static std::string layoutIni;const auto ini=HostServices::StateDirectory()/"window-layout.ini";CacheBundleIO::Safe(ini);std::filesystem::create_directories(ini.parent_path());const auto iniUtf8=ini.u8string();layoutIni.assign(iniUtf8.begin(),iniUtf8.end());io.IniFilename=layoutIni.c_str();
    HelpyImGuiTheme::Poll();
    LoadUiFontFamilies(io);
    LoadBrandTextures(m_device);
    ImGui::StyleColorsDark();ImGui_ImplWin32_Init(m_hwnd);ImGui_ImplDX11_Init(m_device,m_context);ShowWindow(m_hwnd,SW_HIDE);UpdateWindow(m_hwnd);
    m_publishedWindow=m_hwnd;
    // A dedicated host has no UnrealWindow/shortcut entry point. Expose a normal
    // taskbar window without taking focus from its launcher or console.
    if(HelpyEnvironment::Server()){
        CurrentPage=Page::DedicatedServer;
        const auto trayLabel=std::wstring(L"Helpy - ")+(HelpyEnvironment::Server()?L"Server":HelpyEnvironment::Current==HelpyEnvironment::Kind::GamePass?L"Game Pass":HelpyEnvironment::Current==HelpyEnvironment::Kind::Epic?L"Epic":L"Steam");
        const auto picture=reinterpret_cast<HICON>(SendMessageW(m_hwnd,WM_GETICON,ICON_SMALL,0));
        if(PluginRuntimeServices::ExternalDesktop&&!m_tray.Add(m_hwnd,picture,trayLabel))SetError("System tray unavailable; Helpy will minimize to the taskbar instead.");
        if(PluginRuntimeServices::StartHidden){ClosePopup();}else{ShowWindow(m_hwnd,SW_SHOWNOACTIVATE);m_visible=true;}
        if(m_visible.load()){LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());QueuePlayerRefresh(true);}
    }
    const auto kind=HelpyEnvironment::Current;
    const auto lane=kind==HelpyEnvironment::Kind::Steam?"steam":kind==HelpyEnvironment::Kind::Epic?"epic":kind==HelpyEnvironment::Kind::GamePass?"gamepass":HelpyEnvironment::Server()?"server":"unknown";
    const auto diagnosticRoot=RuneSchemaData::PlatformDirectory(lane)/"diagnostics";
    const auto& diagnosticTheme=HelpyImGuiTheme::Current;
    DiagnosticStore.Clear();DiagnosticFeed.Clear();
    DiagnosticHistory.Open(diagnosticRoot,{diagnosticTheme.diagnosticHistoryDays,diagnosticTheme.diagnosticHistorySessions,diagnosticTheme.diagnosticHistoryMB});
    DiagnosticMutes.Open(diagnosticRoot);
    StructuredLogFeed::OnRecord=[&](const StructuredDiagnostic::Record& record){
        if(!currentDiagnostic(record.Timestamp))return;
        if(record.Code==Diagnostics::Get(Diagnostics::Id::SlowWork).Code)HelpyRuntimeMonitor::SlowWork();
        const auto id=DiagnosticStore.AcceptStructured(record);if(!id)return;
        const auto* group=DiagnosticStore.FindGroup(id);if(!group||DiagnosticMutes.SuppressStructured(*group))return;
        auto toast=LiveLog::Parse(std::string("[RuneSchema] [")+(record.Severity=="Error"?"error":record.Severity=="Warning"?"warning":"info")+"] ["+record.Code+"] "+record.Title+": "+record.Message);
        toast.Scope=record.Source;DiagnosticFeed.Accept(toast,DiagnosticOptions());
    };
    LiveLogPanel::OnBackfillEntry=[&](const LiveLog::Entry& entry){
        if(currentDiagnostic(entry.Text))DiagnosticStore.Accept(entry);
    };
    LiveLogPanel::OnEntry=[&](const LiveLog::Entry& entry){
        if(!currentDiagnostic(entry.Text))return;
        if(entry.ReportedCode==Diagnostics::Get(Diagnostics::Id::SlowWork).Code)HelpyRuntimeMonitor::SlowWork();
        DiagnosticStore.Accept(entry);if(DiagnosticLegacyIntake::Eligible(entry)&&DiagnosticLegacyIntake::MirrorReference(entry).empty()&&!DiagnosticMutes.Suppress(entry))DiagnosticFeed.Accept(entry,DiagnosticOptions());
    };
    LiveLogPanel::OnUE4SSEntry=[](const LiveLog::Entry& entry,bool live){HelpyRuntimeMonitor::ObserveUE4SS(entry.Text,live,HealthSettings());};
    HelpyRuntimeMonitor::OnEvent=[&](const RuntimeHealth::Event& event){
        const auto& code=Diagnostics::Get(event.Code);
        const bool offline=!diagnosticOwner();
        if(offline||code.Severity=="info"){
            const auto entry=LiveLog::Parse("[RuneSchema] ["+std::string(code.Severity)+"] ["+std::string(code.Code)+"] "+std::string(code.Title)+": "+event.Message);
            if(offline)DiagnosticStore.Accept(entry);
            if(!DiagnosticMutes.Suppress(entry))DiagnosticFeed.Accept(entry,DiagnosticOptions());
        }
    };
    m_ready=true;m_started=true;
    // Opt-in only, once after the renderer is ready. No recurring reopen or
    // game-thread polling; dedicated servers retain their existing entry page.
    if(!HelpyEnvironment::Server()&&(PluginRuntimeServices::ExternalDesktop||HelpySettings::OpenOnGameStart())){
        const auto trayLabel=std::wstring(L"Helpy - ")+(HelpyEnvironment::Server()?L"Server":HelpyEnvironment::Current==HelpyEnvironment::Kind::GamePass?L"Game Pass":HelpyEnvironment::Current==HelpyEnvironment::Kind::Epic?L"Epic":L"Steam");
        const auto picture=reinterpret_cast<HICON>(SendMessageW(m_hwnd,WM_GETICON,ICON_SMALL,0));
        if(PluginRuntimeServices::ExternalDesktop&&!m_tray.Add(m_hwnd,picture,trayLabel))SetError("System tray unavailable; Helpy will minimize to the taskbar instead.");
        if(PluginRuntimeServices::StartHidden){ClosePopup();}else OpenPopup();
    }
    const auto closeTimer=[](void* timer){if(timer)CloseHandle(timer);};
    std::unique_ptr<void,decltype(closeTimer)> frameTimer(CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE),closeTimer);
    MSG msg{};bool done=false;HelpyFramePacing pacing;std::optional<bool> publishedVisibility,publishedCapture;
    uint64_t nextControllerShortcut=0,nextGuideReservation=0,nativeGuideUntil=0;uint32_t guidePid=~uint32_t{};bool previousGuide=false;
    HelpyGuideReservation desktopGuide;
    uint32_t desktopInputPid=0;uint64_t nextDesktopInput=0;
    uint64_t visibilityEpoch=0,nextVisibility=0;
    const auto controllerAllowed=[&]{const auto focus=GetForegroundWindow();return HelpyPopupInput::CanToggle(GameWindow(focus),OwnsWindow(focus)||(m_nativeOverlay.Visible()&&focus==m_gameWindow));};
    const auto controllerToggle=[&]{HelpyControllerInput::ShortcutActivated=true;Toggle();};
    while(!done&&!m_stop.load()) {
        if(PluginRuntimeServices::ConnectionChanged.exchange(false)){
            HelpyCachedCatalog::ResetChecks();
            RuntimeConnectionPanel::Snapshot=nlohmann::json::object();RuntimeConnectionPanel::Generation=RuntimeConnectionPanel::RequestedGeneration=~uint64_t{};RuntimeConnectionPanel::Next={};
            nlohmann::json environment;if(RuneSchemaSettingsPanel::Remote&&RuneSchemaSettingsPanel::Remote({{"Action","Environment"}},environment))HelpyEnvironment::Configure(environment);
            if(!RuneSchemaSettingsPanel::Loaded&&!RuneSchemaSettingsPanel::Dirty)RuneSchemaSettingsPanel::Load();
            HelpySourceCache::Next={};
            LazyCatalog::ResetForGeneration(0);LazyCatalog::ClearPending();SpawnToolsPanel::UiSnapshot=nlohmann::json::object();
            if(m_visible.load())LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());
        }
        // Hotkeys belong to Helpy's window thread. No engine tick callback,
        // viewport input hook, or UE4SS C++ ABI is needed by this plugin.
        if(!HelpyImGuiTheme::Current.helpyKeyboardBinding.empty()&&HelpySettings::HotkeyName()!=HelpyImGuiTheme::Current.helpyKeyboardBinding)HelpySettings::ApplyHotkey(HelpyImGuiTheme::Current.helpyKeyboardBinding);
        PollHotkey(false);
        const HWND foreground=GetForegroundWindow();
        const bool bindingsAllowed=controllerAllowed()&&!HelpyBindingPicker::Active();
        if(HelpyBindingActions::KeyPressed("fps",HelpyImGuiTheme::Current.fpsHotkey,bindingsAllowed)&&HelpyBindingActions::Conflict("fps",HelpyImGuiTheme::Current.fpsHotkey,"None").empty()){
            HelpyImGuiTheme::Current.showGameFps=!HelpyImGuiTheme::Current.showGameFps;HelpyImGuiTheme::SaveCurrent();
        }
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if(msg.message==WM_QUIT){done=true;break;}
            if(msg.hwnd==nullptr&&msg.message==HelpyControllerShortcut::GuideMessage){
                const auto now=GetTickCount64(),sent=uint64_t(msg.lParam);
                if((uint32_t(msg.wParam)==PluginRuntimeServices::GameProcessId.load()||(desktopGuide.Active()&&uint32_t(msg.wParam)==GetCurrentProcessId()))&&sent<=now&&now-sent<=1000&&controllerAllowed()&&!HelpyBindingPicker::NativeGuide())nativeGuideUntil=now+120;
                continue;
            }
            if(msg.hwnd==nullptr&&msg.message==ToggleMessage) {
                if(HelpyBindingPicker::Active())continue;
                if(m_nativeOverlay.Wanted()||(m_visible.load()&&!IsIconic(m_hwnd)))ClosePopup();else OpenPopup();
                continue;
            }
            if(msg.hwnd==nullptr&&msg.message==ReloadMessage){HelpyImGuiTheme::RequestReload();continue;}
            if(msg.hwnd==nullptr&&msg.message==StopMessage){done=true;break;}
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(done)break;
        HelpyFeatureSettings::Load();const bool modMenuLoaded=ModMenu2Panel::Loaded();HelpyImGuiTheme::Current.workspaces.ModMenu=HelpyFeatureSettings::Key&&modMenuLoaded;RuneSchemaSettingsPanel::ModMenuSettings=modMenuLoaded?ModMenu2Panel::Settings:std::function<void()>{};
        ModMenu2Panel::OpenUeMods=[]{SplashEntered=true;CurrentPage=Page::Mods;ModsPanel::Tab=2;};
        ModMenu2Panel::Poll(m_visible.load()&&CurrentPage==Page::ModMenu2);
        HudExtensionsPanel::Poll(m_visible.load()&&CurrentPage==Page::Tools&&CurrentTool==HelpyNavigation::ToolSection::Extensions);
        for(const auto& [id,action]:HelpyBindingActions::Extensions)if(HelpyBindingActions::KeyPressed(id.c_str(),action.Keyboard,bindingsAllowed)&&HelpyBindingActions::Conflict(id,action.Keyboard,action.Controller).empty())HudExtensionsPanel::Activate(id.substr(4),true,!m_visible.load());
        // A HUD open that waited for the game: open now that it attached, or on the desktop after 5 s.
        if(m_hudOpenWait!=std::chrono::steady_clock::time_point{}&&(PluginRuntimeServices::GameProcessId.load()||std::chrono::steady_clock::now()>=m_hudOpenWait))OpenPopup();
        if(HudExtensionsPanel::OpenRequested&&!m_visible.load())OpenPopup();
        if(HudExtensionsPanel::ShowRequested&&controllerAllowed()){HudExtensionsPanel::ShowRequested=false;SplashEntered=true;CurrentPage=Page::Tools;CurrentTool=HelpyNavigation::ToolSection::Extensions;OpenPopup();}
        if(ModMenu2Panel::OpenRequested){ModMenu2Panel::OpenRequested=false;SplashEntered=true;CurrentPage=Page::ModMenu2;OpenPopup();}
        const bool mmAllowed=HelpyFeatureSettings::Key&&HelpyFeatureSettings::Menu.Enabled&&ModMenu2Panel::Available&&bindingsAllowed;
        const auto openMenu=[&]{if(m_visible.load()&&CurrentPage==Page::ModMenu2)ClosePopup();else{SplashEntered=true;CurrentPage=Page::ModMenu2;OpenPopup();}};
        if(HelpyBindingActions::KeyPressed("mod-menu2",ModMenu2Settings::Keyboard(HelpyFeatureSettings::Menu),mmAllowed)&&HelpyBindingActions::Conflict("mod-menu2",ModMenu2Settings::Keyboard(HelpyFeatureSettings::Menu),HelpyFeatureSettings::Menu.Controller).empty())openMenu();
        const auto shortcutNow=GetTickCount64();const auto& shortcutTheme=HelpyImGuiTheme::Current;
        const auto padActions=HelpyBindingActions::Actions();
        const bool listenShortcut=controllerAllowed()&&(HelpyBindingPicker::Active()||std::any_of(padActions.begin(),padActions.end(),[](const auto& action){return action.Controller!="None";}));
        if(HelpyControllerInput::KeepShortcuts&&!listenShortcut){HelpyControllerInput::KeepShortcuts=false;HelpyControllerInput::Suspend();}
        HelpyControllerInput::KeepShortcuts=listenShortcut;
        if(shortcutNow>=nextControllerShortcut||!listenShortcut){
            nextControllerShortcut=shortcutNow+16;HelpyControllerDevice::Reading reading;
            if(listenShortcut){reading=HelpyControllerInput::DeviceRead(HelpyControllerInput::Refresh);HelpyControllerInput::Refresh=false;}
            const auto buttons=HelpyBindingPicker::Pad(reading)|(shortcutNow<nativeGuideUntil?InputBindings::Guide:0);
            for(const auto& action:padActions){const bool allowed=listenShortcut&&!HelpyBindingPicker::Active()&&(!io.WantTextInput||action.Controller=="Guide")&&(action.Id!="mod-menu2"||mmAllowed);
                if(!HelpyBindingActions::PadPressed(action.Id.c_str(),action.Controller,buttons,allowed))continue;
                if(action.Id!="helpy"&&!HelpyBindingActions::Conflict(action.Id,action.Keyboard,action.Controller).empty())continue;
                HelpyControllerInput::ShortcutActivated=true;
                if(action.Id=="helpy")controllerToggle();
                else if(action.Id=="fps"){HelpyImGuiTheme::Current.showGameFps=!HelpyImGuiTheme::Current.showGameFps;HelpyImGuiTheme::SaveCurrent();}
                else if(action.Id=="mod-menu2")openMenu();
                else if(action.Id.starts_with("hud:")&&HelpyBindingActions::Conflict(action.Id,action.Keyboard,action.Controller).empty())HudExtensionsPanel::Activate(action.Id.substr(4),true,!m_visible.load());
            }
        }
        HelpyBindingPicker::Tick(controllerAllowed());
        const auto shortcutPid=PluginRuntimeServices::GameProcessId.load();
#if !defined(HELPY_PREVIEW)
        const auto owner=diagnosticOwner();
        if(!owner){diagnosticPid=0;nextDiagnosticAttach=0;}
        else if(owner!=diagnosticPid&&shortcutNow>=nextDiagnosticAttach){
            if(auto start=DiagnosticSession::ProcessStart(owner);!start.empty()){
                diagnosticPid=owner;
                if(start!=diagnosticStart){
                    const bool haveHistory=!DiagnosticStore.Events().empty();
                    if(haveHistory)DiagnosticHistory.Queue(DiagnosticStore,true);
                    if(haveHistory||!diagnosticStart.empty())DiagnosticHistory.Open(diagnosticRoot,DiagnosticHistory.Limits());
                    diagnosticStart=std::move(start);
                    DiagnosticStore.Clear();DiagnosticFeed.Clear();DiagnosticMutes.ResetSession();
                    LiveLogPanel::RestartRuneSchemaRead();StructuredLogFeed::Restart();
                }
            }else nextDiagnosticAttach=shortcutNow+1000;
        }
#endif
        coreLink.Drain();
        const bool reserve=PluginRuntimeServices::ExternalDesktop&&!HelpyEnvironment::Server()&&shortcutPid&&(InputBindings::ParsePad(HelpyBindingActions::Controller())&InputBindings::Guide)&&shortcutTheme.reserveControllerGuide;
        if(guidePid!=shortcutPid||previousGuide!=reserve||(reserve&&shortcutNow>=nextGuideReservation)){
            if(reserve)desktopGuide.Start(GetCurrentProcessId(),GetCurrentThreadId(),m_hwnd);else desktopGuide.Stop();
            guidePid=shortcutPid;previousGuide=reserve;nextGuideReservation=shortcutNow+2000;
            if(shortcutPid&&RuneSchemaSettingsPanel::Remote){
                const auto epoch=PluginRuntimeServices::ConnectionEpoch.load();
                coreLink.Post("guide-reservation",{{"Action","HelpyNativeOverlay"},{"Payload",{{"Action","GuideReservation"},{"Enabled",reserve},{"AppPid",GetCurrentProcessId()},{"Thread",GetCurrentThreadId()},{"Window",uint64_t(reinterpret_cast<uintptr_t>(m_hwnd))}}}},
                    RuneSchemaSettingsPanel::Remote,[epoch](bool ok,const nlohmann::json& reply){
                        if(epoch!=PluginRuntimeServices::ConnectionEpoch.load())return;
                        HelpyImGuiTheme::ControllerShortcutStatus=ok?reply.value("Status",std::string("Guide reservation is unavailable in this bridge")):"Guide reservation unavailable; SDL shortcut remains available";
                    });
            }else HelpyImGuiTheme::ControllerShortcutStatus="Native Guide reservation needs a connected game; the SDL shortcut remains available";
        }
        if(HudExtensionsPanel::HideRequested){HudExtensionsPanel::HideRequested=false;ClosePopup();HudExtensionsPanel::AfterHide();}
        const bool wasNative=m_nativeOverlay.Wanted();
        HelpyMiniMap::Poll(HelpyFeatureSettings::Hud.Minimap&&!HelpyEnvironment::Server());
        HelpyCoordinates::Poll(((!m_visible.load()&&HelpyImGuiTheme::Current.showCoordinates)||HelpyFeatureSettings::Hud.Minimap)&&GameWindow(foreground)&&!HelpyEnvironment::Server(),shortcutPid,RuneSchemaSettingsPanel::Remote,HelpyFeatureSettings::Hud.Minimap);
        HelpyStartupProgress::Poll(HelpyImGuiTheme::Current.showStartupProgress&&!HelpyEnvironment::Server(),shortcutPid,RuneSchemaSettingsPanel::Remote);
        const bool coordinates=HelpyImGuiTheme::Current.showCoordinates&&!HelpyCoordinates::Label.empty();
        const bool minimap=HelpyFeatureSettings::Hud.Minimap&&HelpyCoordinates::HasPosition;
        const bool notices=HelpyImGuiTheme::Current.diagnosticToastsEnabled&&!DiagnosticFeed.Empty();
        const bool starting=HelpyStartupProgress::Visible();
        const bool gameFocused=GameWindow(foreground)&&!HelpyEnvironment::Server();
        // Hold onto the game's window briefly during initial boot window/fullscreen focus transitions so the intro HUD sticks.
        static HWND lastStartupGame=nullptr;static uint64_t lastStartupFocusMs=0;
        const auto startupTickMs=GetTickCount64();
        if(gameFocused){lastStartupGame=foreground;lastStartupFocusMs=startupTickMs;}
        else if(!shortcutPid||(lastStartupGame&&(!IsWindow(lastStartupGame)||!IsWindowVisible(lastStartupGame)||IsIconic(lastStartupGame)))){lastStartupGame=nullptr;}
        HWND startupTarget=gameFocused?foreground:nullptr;
        if(!startupTarget&&starting&&!HelpyEnvironment::Server()&&shortcutPid){
            if(lastStartupGame&&startupTickMs-lastStartupFocusMs<=600&&!foreground){startupTarget=lastStartupGame;}
            else if(const auto bound=m_nativeOverlay.GameWindow();bound&&IsWindow(bound)&&IsWindowVisible(bound)&&!IsIconic(bound)&&(!foreground||startupTickMs-lastStartupFocusMs<=400)){startupTarget=bound;}
        }
        const bool startupFocused=gameFocused||startupTarget!=nullptr;
        const bool pluginToast=std::any_of(HelpyAchievements::Popups.begin(),HelpyAchievements::Popups.end(),[](const auto& unlock){return !unlock.Label.empty();})||(AchievementOverlay.Current()&&!AchievementOverlay.Current()->Label.empty());
        const bool award=(HelpyImGuiTheme::Current.achievementPopups||pluginToast)&&(AchievementOverlay.Busy()||!HelpyAchievements::Popups.empty());
        const bool passiveHud=notices||coordinates||minimap||starting||award;
        const bool panelVisible=m_visible.load();
        const bool gameAward=award&&gameFocused&&!wasNative&&(!panelVisible||!m_gameOverlay.Active());
        const bool showHud=(gameFocused&&((!panelVisible&&passiveHud)||gameAward))||(starting&&startupFocused&&!panelVisible);
        const bool nativeAward=PluginRuntimeServices::ExternalDesktop&&RuneSchemaSettingsPanel::Remote;
        auto hud=HelpyNativeOverlayClient::Hud::None;
        if(showHud)hud=notices||award?HelpyNativeOverlayClient::Hud::Combined:starting?HelpyNativeOverlayClient::Hud::Startup:HelpyNativeOverlayClient::Hud::Coordinates;
        m_nativeOverlay.Notifications(showHud);
        m_nativeOverlay.Tick(RuneSchemaSettingsPanel::Remote,shortcutPid,HelpyStartupProgress::Presentation(PluginRuntimeServices::ExternalDesktop,HelpyEnvironment::Server(),HelpyImGuiTheme::Current.gameOverlay,HelpyImGuiTheme::Current.nativeOverlay,passiveHud),m_device,HelpyImGuiTheme::Current.overlaySize,1.f,hud,[&](int width,int height){return HudSurfaceBounds(width,height,minimap,coordinates,starting,notices,award);},startupTarget?startupTarget:foreground);
        if(const auto* page=m_nativeOverlay.Page();page&&page->ViewportWidth&&page->ViewportHeight){HelpyHudPanel::Viewport={float(page->ViewportWidth),float(page->ViewportHeight)};HelpyHudPanel::Detected=true;}
        else {RECT rect{};HelpyHudPanel::Detected=GameWindow(foreground)&&GetClientRect(foreground,&rect)&&rect.right>0&&rect.bottom>0;if(HelpyHudPanel::Detected)HelpyHudPanel::Viewport={float(rect.right),float(rect.bottom)};}
        LUID adapter{};if(m_nativeOverlay.AdapterChange(adapter))RebindNativeDevice(adapter);
        HelpyImGuiTheme::NativeOverlayStatus=m_nativeOverlay.Status;
        if(wasNative&&!m_nativeOverlay.Wanted()){const bool failed=m_nativeOverlay.Failed();const auto status=m_nativeOverlay.Status;ClosePopup();if(failed){SetError(status);PushToast("Overlay is unavailable: "+status+". Overlay mode is retained. Retry the shortcut, or choose Open as a separate window from the tray.",10.0);}}
        const bool renderable=m_visible.load()&&(m_nativeOverlay.Visible()||(!m_nativeOverlay.Wanted()&&!IsIconic(m_hwnd)&&IsWindowVisible(m_hwnd)));
        if(HelpyImGuiTheme::Current.gameOverlay||m_gameOverlay.Active())SyncGameOverlay();
        const bool desktopOverlay=renderable&&m_gameOverlay.Active();
        const bool captureInput=renderable&&(m_nativeOverlay.Visible()||desktopOverlay);
        const auto desktopPid=desktopOverlay?shortcutPid:0;
        if(desktopPid!=desktopInputPid||(desktopPid&&shortcutNow>=nextDesktopInput)){
            if(shortcutPid&&RuneSchemaSettingsPanel::Remote){
                const auto payload=nlohmann::json{{"Action","DesktopInput"},{"Enabled",desktopPid!=0},{"AppPid",GetCurrentProcessId()},{"Window",uint64_t(reinterpret_cast<uintptr_t>(m_hwnd))}};
                const bool warn=desktopPid&&!desktopInputPid;
                const auto epoch=PluginRuntimeServices::ConnectionEpoch.load();
                coreLink.Post("desktop-input",{{"Action","HelpyNativeOverlay"},{"Payload",payload}},RuneSchemaSettingsPanel::Remote,[warn,epoch](bool ok,const nlohmann::json& reply){
                    if(warn&&epoch==PluginRuntimeServices::ConnectionEpoch.load()&&!(ok&&reply.value("Accepted",false)))
                        PushToast("Helpy could not reserve desktop overlay input. Check the installed RuneSchema HUD plugin.",6.0);
                });
            }
            desktopInputPid=desktopPid;nextDesktopInput=shortcutNow+2000;
        }
        if(publishedVisibility&&*publishedVisibility&&!renderable)HelpyControllerInput::Suspend();
        const auto epoch=PluginRuntimeServices::ConnectionEpoch.load();
        if(visibilityEpoch!=epoch){visibilityEpoch=epoch;publishedVisibility.reset();nextVisibility=0;}
        if(shortcutNow>=nextVisibility&&(!publishedVisibility||*publishedVisibility!=renderable||!publishedCapture||*publishedCapture!=captureInput)){
            nextVisibility=shortcutNow+250;
            if(coreLink.Post("visibility",{{"Action","HelpyVisibility"},{"Visible",renderable},{"CaptureInput",captureInput}},RuneSchemaSettingsPanel::Remote,
                [&,epoch,renderable,captureInput](bool ok,const nlohmann::json&){
                    if(!ok&&epoch==visibilityEpoch&&publishedVisibility==renderable&&publishedCapture==captureInput){
                        publishedVisibility.reset();nextVisibility=GetTickCount64()+250;
                    }
                })){
                publishedVisibility=renderable;publishedCapture=captureInput;nextVisibility=0;
            }
        }
#if !defined(HELPY_PREVIEW)
        HelpyUpdates::Tick(HelpyImGuiTheme::Current.automaticUpdateChecks,HelpyEnvironment::UpdateChecksAvailable,HelpyEnvironment::RuneSchemaVersion);
        if(NotificationsPanel::Poll())PushToast("RuneSchema and Helpy update available. See Notifications.",6.0);
        HelpyCachedCatalog::WarmStartup(HelpyIconPacks::ReferencesRevision);
#endif
        const auto health=HealthSettings();static double nextHealthStatus=0;static bool observedGameplay=false;static uint32_t observedPid=0;
        const auto healthNow=WindowsResourceSample::Now();const auto gamePid=PluginRuntimeServices::GameProcessId.load();
        if(observedPid!=gamePid){observedPid=gamePid;observedGameplay=false;nextHealthStatus=0;LiveLogPanel::UE4SSLiveReady=false;}
        if(!gamePid||!health.Breaks||HelpyEnvironment::Server())observedGameplay=false;
        else if(healthNow>=nextHealthStatus){nextHealthStatus=healthNow+5;RuntimeConnectionPanel::Poll();const auto session=RuntimeConnectionPanel::Read();observedGameplay=session.Fresh&&session.Players>0;}
        HelpyRuntimeMonitor::Poll(health,gamePid,observedGameplay&&gameFocused,renderable);
        if(health.UE4SS&&gamePid&&HelpyRuntimeMonitor::InventoryReady)LiveLogPanel::Poll(1,true,5000);
        const bool gameToasts=gameFocused&&!renderable;
        const bool diagnosticBackground=!renderable||CurrentPage!=Page::LiveLog;
        if(renderable||(gameToasts&&HelpyImGuiTheme::Current.diagnosticToastsEnabled)){
            LiveLogPanel::Poll(0,diagnosticBackground);
            if(diagnosticPid&&diagnosticPid==diagnosticOwner())StructuredLogFeed::Poll(diagnosticBackground);
        }
        DiagnosticFeed.Tick(DiagnosticOptions());DiagnosticHistory.Queue(DiagnosticStore);
        const auto& performance=HelpyImGuiTheme::Current;
        const bool needFps=(gameFocused&&performance.showGameFps)||(m_visible.load()&&!IsIconic(m_hwnd)&&performance.showFps);
        HelpyPerformance::PollGame(needFps,performance.fpsRefreshMs,RuneSchemaSettingsPanel::Remote);
        static const DiagnosticToastFeed::Feed noGameToasts;
        if(gameToasts&&performance.diagnosticToastsEnabled&&std::any_of(DiagnosticFeed.Visible().begin(),DiagnosticFeed.Visible().end(),[](const auto& notice){return DiagnosticToastPresentation::Format(notice).WorldMods;}))ModsPanel::UpdateServerComparison();
        DiagnosticOverlay.Update(m_module,gameFocused?foreground:nullptr,gameToasts&&!m_nativeOverlay.NotificationsVisible()?DiagnosticFeed:noGameToasts,performance,gameFocused,gameFocused&&performance.showGameFps?HelpyPerformance::GameLabel():std::string{},ModsPanel::ServerComparison.Counts,HelpyDiagnosticOverlay::Mode::Notifications,HelpyFeatureSettings::Hud);
        CoordinatesOverlay.Update(m_module,gameFocused?foreground:nullptr,noGameToasts,performance,gameToasts&&coordinates&&!m_nativeOverlay.NotificationsVisible(),HelpyCoordinates::Label,{},HelpyDiagnosticOverlay::Mode::Coordinates,HelpyFeatureSettings::Hud);
        // Keep the Win32 startup fallback visible until the native HUD has actually composited a frame (Reading >= 0), eliminating handoff flicker.
        const bool nativeStartupLive=m_nativeOverlay.NotificationsPresented();
        const double startupPresented=HelpyStartupProgress::PresentedElapsed();
        const float startupRawIn=startupPresented>=0.?float(std::clamp(startupPresented/.30,0.,1.)):1.f;
        const HelpyDiagnosticOverlay::StartupSync startupSync{HelpyStartupProgress::Elapsed(),HelpyStartupProgress::ReadyElapsed(),HelpyStartupProgress::ReadySeconds,startupRawIn*startupRawIn*(3.f-2.f*startupRawIn),HelpyBranding::ReadyLabel};
        StartupOverlay.Update(m_module,startupTarget,noGameToasts,performance,startupFocused&&!renderable&&starting&&!nativeStartupLive,HelpyStartupProgress::Label(),{},HelpyDiagnosticOverlay::Mode::Startup,HelpyFeatureSettings::Hud,startupSync);
        if(starting&&(nativeStartupLive||StartupOverlay.Showing()))HelpyStartupProgress::MarkPresented();
        // Mod achievements: read the core's gameplay feed, then raise unlocks from the bottom of the game window.
        const bool achievementGame=gamePid&&!HelpyEnvironment::Server();
        if(achievementGame&&ModsPanel::Snapshot.is_null()&&!ModsPanel::Worker.valid()&&ModsPanel::Status.empty()&&RuneSchemaSettingsPanel::Remote)ModsPanel::Start({{"Action","ModsRead"}});
        DeliverPluginNotices(m_visible.load()&&!IsIconic(m_hwnd));
        ModsPanel::Poll();HelpyAchievements::Observe(ModsPanel::Rows,ModsPanel::SnapshotRevision);
        HelpyAchievements::Poll(coreLink,RuneSchemaSettingsPanel::Remote,achievementGame);
        AchievementOverlay.Update(m_module,foreground,performance,gameAward&&m_nativeOverlay.NotificationsVisible(),
            gameAward&&(!nativeAward||m_nativeOverlay.NotificationsUnavailable()),ClientAreaAnimations,HelpyAchievements::Popups);
        if(DiagnosticOverlay.TakeModsRequest()){SplashEntered=true;CurrentPage=Page::Mods;ModsPanel::Tab=1;OpenPopup();}
        if(renderable&&std::chrono::steady_clock::now()>=NextPlayerRefresh)QueuePlayerRefresh(true);
        const bool presenting=renderable||m_nativeOverlay.NotificationsVisible();
        const int hudFps=AchievementOverlay.Animating()?60:starting?LoadingIndicator::StartupFps(ClientAreaAnimations):minimap||award||notices?15:2;
        if(pacing.Due(std::chrono::steady_clock::now(),presenting,m_nativeOverlay.Presenting()||OwnsWindow(GetForegroundWindow()),m_nativeOverlay.NotificationsVisible()?hudFps:performance.helpyFpsLimit))RenderFrame();
        const auto now=std::chrono::steady_clock::now();
        if(presenting&&pacing.Focused&&frameTimer&&pacing.Next>now){
            LARGE_INTEGER due{};due.QuadPart=-std::max<int64_t>(1,std::chrono::duration_cast<std::chrono::nanoseconds>(pacing.Next-now).count()/100);
            if(SetWaitableTimer(frameTimer.get(),&due,0,nullptr,nullptr,FALSE)){
                const auto timer=static_cast<HANDLE>(frameTimer.get());MsgWaitForMultipleObjectsEx(1,&timer,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);continue;
            }
        }
        const auto wait=pacing.WaitMs(now,presenting);
        const bool animating=(gameToasts&&starting&&ClientAreaAnimations)||(gameAward&&AchievementOverlay.Animating());
        MsgWaitForMultipleObjectsEx(0,nullptr,animating?std::min(wait,16u):wait,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
}

#if defined(HELPY_PREVIEW)
namespace {
void CapturePreview(ID3D11Device* device,ID3D11DeviceContext* context,IDXGISwapChain* swap,const std::filesystem::path& path) {
    using Microsoft::WRL::ComPtr;
    const auto check=[&](HRESULT result){if(FAILED(result))throw std::runtime_error(std::format("Preview capture {} failed: HRESULT 0x{:08X}",path.filename().string(),static_cast<uint32_t>(result)));};
    ComPtr<ID3D11Texture2D> back,staging;check(swap->GetBuffer(0,IID_PPV_ARGS(&back)));
    D3D11_TEXTURE2D_DESC desc{};back->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
    check(device->CreateTexture2D(&desc,nullptr,&staging));context->CopyResource(staging.Get(),back.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped));
    std::vector<unsigned char> pixels(desc.Width*desc.Height*4);
    for(UINT y=0;y<desc.Height;++y)std::memcpy(pixels.data()+y*desc.Width*4,static_cast<unsigned char*>(mapped.pData)+y*mapped.RowPitch,desc.Width*4);
    context->Unmap(staging.Get(),0);
    std::filesystem::create_directories(path.parent_path());
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IPropertyBag2> properties;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    check(factory->CreateStream(&stream));check(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    check(encoder->CreateNewFrame(&frame,&properties));check(frame->Initialize(properties.Get()));check(frame->SetSize(desc.Width,desc.Height));
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppRGBA;check(frame->SetPixelFormat(&format));
    // The Windows PNG encoder negotiates BGRA on some Windows builds.
    if(IsEqualGUID(format,GUID_WICPixelFormat32bppBGRA))for(size_t i=0;i<pixels.size();i+=4)std::swap(pixels[i],pixels[i+2]);
    else if(!IsEqualGUID(format,GUID_WICPixelFormat32bppRGBA))throw std::runtime_error("Unsupported preview PNG pixel format");
    check(frame->WritePixels(desc.Height,desc.Width*4,static_cast<UINT>(pixels.size()),pixels.data()));check(frame->Commit());check(encoder->Commit());
}
}

int HelpyStandaloneWindow::Preview(const std::filesystem::path& output,bool capture,int width,int height) {
    HelpyControllerInput::DeviceRead=[](bool){return HelpyControllerInput::PreviewReading;};
    AuthoringPreviewFixture authoringFixture;
    // Synthetic metadata only. These callbacks refuse every gameplay mutation.
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    m_threadId=GetCurrentThreadId();
    WNDCLASSEXW wc{sizeof(wc),CS_CLASSDC,WndProc,0,0,m_module,nullptr,LoadCursorW(nullptr,IDC_ARROW),nullptr,nullptr,L"Helpy.Preview",nullptr};
    wc.hIcon=static_cast<HICON>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,32,32,LR_SHARED));
    wc.hIconSm=static_cast<HICON>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,16,16,LR_SHARED));
    RegisterClassExW(&wc);RECT bounds{0,0,width,height};AdjustWindowRect(&bounds,WS_OVERLAPPEDWINDOW,FALSE);
    m_hwnd=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"RSMK preview - sample data, game actions disabled",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,bounds.right-bounds.left,bounds.bottom-bounds.top,nullptr,nullptr,m_module,this);
    if(!m_hwnd||!CreateDevice())return 3;
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;io.IniFilename=nullptr;
    LoadUiFontFamilies(io);ImGui_ImplWin32_Init(m_hwnd);ImGui_ImplDX11_Init(m_device,m_context);LoadBrandTextures(m_device);
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> heldBuffer;
        if(FAILED(m_swapChain->GetBuffer(0,IID_PPV_ARGS(&heldBuffer)))||
           SUCCEEDED(ResizeRenderTarget(m_device,m_context,m_swapChain,m_target,width,height))||!m_target)
            throw std::runtime_error("A rejected resize did not preserve the previous render target");
    }
    const auto beforeMissingSurface=ImGui::GetFrameCount();auto* savedTarget=m_target;m_target=nullptr;
    RenderFrame();m_target=savedTarget;
    if(ImGui::GetFrameCount()!=beforeMissingSurface||Error().empty())throw std::runtime_error("Missing render target reached rendering or lost its diagnostic");
    SetError({});
    HelpyEnvironment::Configure({{"Storefront","Game Pass/WinGDK"},{"RuneSchemaVersion","0.8.0.0"},{"GameVersion","Preview build"}});
    HelpySourceCache::Current.Key="preview-fixture";HelpyImGuiTheme::Loaded=true;HelpyImGuiTheme::Current=HelpyImGuiTheme::Theme{};HelpyImGuiTheme::Current.autoReload=false;
    HelpyImGuiTheme::Current.workspaces={true,true,true,true,false,true,false,true,true};
    HelpyImGuiTheme::ForceReload=false; // Keep this isolated fixture's explicit options.
    HelpyImGuiTheme::NextPoll=std::chrono::steady_clock::now()+std::chrono::hours(24);
    // Exercise lazy font loading through the production path. Do not restore
    // the former eager loading of every settings choice at application start.
    if(io.Fonts->Fonts.Size>2)throw std::runtime_error("Startup loaded unselected font families");
    const auto initialFont=UiRegularFont;
    if(const auto* arial=FindUiFontFamily("Arial");arial&&arial->Available){
        SelectUiFontFamily("Arial");const auto count=io.Fonts->Fonts.Size;const auto selected=UiRegularFont;
        SelectUiFontFamily("Arial");if(UiRegularFont!=selected||io.Fonts->Fonts.Size!=count)throw std::runtime_error("Repeated font selection reloaded a font");
    }
    SelectUiFontFamily("not-installed-font");if(UiRegularFont!=initialFont)throw std::runtime_error("Missing font did not use the startup fallback");
    nlohmann::json items=nlohmann::json::array(),definitions=nlohmann::json::array();
    constexpr const char* names[]{"Bronze sword","Iron pickaxe","Oak logs","Copper ore","Iron platebody","Leather boots","Healing potion","Wild berries","Steel axe","Rune staff","Ashwood bow","Bronze arrows","Campfire kit","Stone blocks","Wool cloth","Copper bar","Iron shield","Traveler's cape","Map fragment","Carved charm"};
    for(int i=0;i<40;++i){const auto id=std::to_string(i);items.push_back({{"Path","/Preview/Items/Item"+id+".Item"+id},{"Name",std::string(names[i%20])+(i>=20?" II":"")},{"Available",true},{"Cooked",true},{"PowerLevel",i*3},{"MaxStackSize",100},{"Category","Sample"}});}
    items[0]["Masterwork"]=true;items[0]["Name"]="A sample stone";items[0]["Icon"]="/Game/Art/UI/Icons/Resources_ConceptArt/T_Icon_Resource_Stone.T_Icon_Resource_Stone";
    for(size_t i=0;i<items.size();++i){items[i]["SourceKind"]=i%3==0?"vanilla":i%3==1?"expansion":"modded";items[i]["SourceName"]=i%3==0?"Dragonwilds":i%3==1?"Agility":"Example mod";}
    const char* familyNames[]{"Fallen Hoplite's Helm (Dyed Chrome)","Fallen Hoplite's Chestplate (Dyed Chrome)","Fallen Hoplite's Greaves (Dyed Chrome)","Fallen Hoplite's Helm (Dyed Gold)"};
    for(int i=1;i<=4;++i){items[i]["Name"]=familyNames[i-1];items[i]["SourceKind"]="modded";items[i]["SourceName"]="Dye";}
    for(const auto* type:{"NPC","AI","Resource"})for(int i=0;i<8;++i){const auto id=std::string(type)+std::to_string(i);definitions.push_back({{"Key",id},{"Name",std::string(type==std::string_view("Resource")?"Oak tree":type==std::string_view("NPC")?"Village trader":"Wild enemy")+" "+std::to_string(i+1)},{"Class","/Preview/Actors/"+id+"."+id+"_C"},{"Type",type},{"ResourceFamily","Tree"},{"Available",true},{"Loaded",true},{"TemporaryAllowed",false},{"PermanentAllowed",false},{"Reason","Preview data; gameplay actions disabled"}});}
    for(auto& definition:definitions){definition["SourceName"]="Fixture source";if(definition["Type"]=="AI")definition["SpawnableCharacter"]=true;}
    MapPanel::Data.PartyDetached=false; // Exercise the default party rows beneath the map.
    nlohmann::json snapshot={{"Status","Sample data preview - game actions disabled."},{"Items",items},{"Definitions",definitions},{"Players",nlohmann::json::array({{{"Path","preview-player"},{"Name","Preview player"}}})},{"CatalogReady",true},{"CatalogStatus","Sample catalog for layout review"}};
    snapshot["Players"][0]["RoleStatus"]=PlayerStatus::Describe(14,{1,2,4,8,128},true);
    std::deque<nlohmann::json> queries;uint64_t revision=10;bool previewLoading=false;
    std::map<uint64_t,nlohmann::json> detailReceipts;
    nlohmann::json mapPlacement,authoringRequest;
    size_t mapProbeCount=0;bool previewTravelWaiting=false;
    const auto* atlasFixture=std::getenv("RUNESCHEMA_ATLAS_FIXTURE");
    const bool atlasReview=capture&&atlasFixture&&*atlasFixture;
    bool scornedPlayer=false;
    std::optional<MapProjection::Point> atlasSample;
    const auto mapFixture=HostServices::CacheDirectory()/"map-fixture.rsicon";std::filesystem::create_directories(mapFixture.parent_path());
    {std::ofstream file(mapFixture,std::ios::binary);file.write("RSI3",4);const uint32_t width=8,height=8,bytes=256;file.write(reinterpret_cast<const char*>(&width),4);file.write(reinterpret_cast<const char*>(&height),4);file.write(reinterpret_cast<const char*>(&bytes),4);
        for(int i=0;i<64;++i){const unsigned char pixel[4]{static_cast<unsigned char>((i+i/8)%2?37:44),50,65,255};file.write(reinterpret_cast<const char*>(pixel),4);}}
    SpawnToolRequests::RemoteSubmit=[&](nlohmann::json request){
        const auto action=request.value("Action",std::string{});const auto id=request.value("_RequestId",uint64_t{});
        if(action=="MapSnapshot"){
            if(atlasReview){
                const auto p=atlasSample.value_or(scornedPlayer?MapProjection::Point{-715800,766000}:MapProjection::Point{96700,61000});
                const auto projection=MapAtlas::Mainland.Project(-90000,90000);
                detailReceipts[id]={{"MapSnapshot",{{"BridgeVersion",1},{"World","/Game/Maps/World/L_World.L_World"},{"ScornedTravel",true},{"CanBuildAndTeleport",true},
                    {"Projection",projection.ToJson()},{"Image",{{"File",atlasFixture},{"Status","Ready"}}},
                    {"Players",nlohmann::json::array({
                        {{"Name","Preview player"},{"Path","preview-player"},{"IsLocal",true},{"Location",{p.X,p.Y,13144}}},
                        {{"Name","Preview party member"},{"Path","preview-raid"},{"IsLocal",false},{"Location",{-797000,688000,15500}}}
                    })}}}};
                return true;
            }
            MapProjection::Projection projection{{198000,91450},{0,1},{1,0},210000,210000,-90000,90000};
            detailReceipts[id]={{"MapSnapshot",{{"BridgeVersion",1},{"CanBuildAndTeleport",true},{"PartyTravelVersion",2},{"World","/Preview/World"},{"Projection",projection.ToJson()},{"Image",{{"File",mapFixture.string()},{"Status","Ready"}}},
                {"Markers",nlohmann::json::array({{{"Name","Test lodestone"},{"Path","preview-lodestone"},{"Kind","Lodestone"},{"Managed",false},{"Location",{230000,125000,100}}},{{"Name","Placed iron node"},{"Path","preview-node"},{"Kind","Resource"},{"Managed",true},{"Location",{155000,125000,100}}}})},
                {"Players",nlohmann::json::array({{{"Name","Preview player"},{"Path","preview-player"},{"Guid","host-guid"},{"IsLocal",true},{"Location",{198000,91450,100}}},{{"Name","Party member"},{"Path","preview-other"},{"Guid","guest-guid"},{"IsLocal",false},{"Location",{210000,100000,100}}}})}}}};return true;
        }
        if(action=="InspectClone"&&!request.value("InspectDetails",false)){
            detailReceipts[id]={{"CloneSource",{{"Source",request.at("Source")},{"SoftDeleteField","bSoftDelete"},{"Fields",nlohmann::json::array({{{"Name","PowerLevel"},{"NativeName","PowerLevel"},{"Editable",true},{"HasValue",true},{"Value",5}},{{"Name","@row/WeaponStats/DamageMultiplier"},{"NativeName","DamageMultiplier"},{"Editable",true},{"HasValue",true},{"Value",1.2}}})}}}};return true;
        }
        if(action=="PrepareClone"){
            authoringRequest=request;nlohmann::json prepared={{"State","Prepared"},{"InternalName",ClonePresentation::InternalName(request.at("PersistenceID").get<std::string>())}};
            prepared["Documents"]["assets"]["/Preview/Clones/Result.Result"]={{"$Clone",request.at("Source")},{"PersistenceID",request.at("PersistenceID")}};
            prepared["Documents"]["raw"]={{"/Preview/Stats.Table",{{request.at("PersistenceID").get<std::string>(),{{"DamageMultiplier",3.5}}}}}};
            detailReceipts[id]={{"CloneResult",prepared},{"Status","Synthetic export prepared; no game actions called."}};return true;
        }
        if(action=="MapProbe"){++mapProbeCount;const auto& point=request.at("TargetLocation");detailReceipts[id]={{"MapPoint",{{"GroundAvailable",true},{"Location",{point["X"],point["Y"],100}}}}};return true;}
        if(action=="MapBuildings"){detailReceipts[id]={{"MapBuildings",{{"Rows",nlohmann::json::array({
            {{"Path","/Preview/Buildings/TeleportStone.TeleportStone"},{"Name","Teleport stone"},{"Type","Building"},{"CategoryId",0},{"Category","Utility"},{"Group","Travel"},{"Icon",items[0]["Icon"]}},
            {{"Path","/Preview/Buildings/IronChest.IronChest"},{"Name","Iron Chest"},{"Type","Building"},{"CategoryId",1},{"Category","Furniture"},{"Group","Storage"},{"Icon",items[0]["Icon"]}}})},
            {"Categories",nlohmann::json::array({{{"Id",0},{"Name","Utility"}},{{"Id",1},{"Name","Furniture"}}})},{"NextOffset",2},{"HasMore",false}}}};return true;}
        if(action=="MapTeleport"&&request.value("_Source",std::string{})=="HelpyMapParty"){mapPlacement=request;detailReceipts[id]={{"Status","Synthetic party travel checked; no game action called."}};return true;}
        if((action=="Spawn"||action=="SpawnBuilding"||action=="ImportBuildings"||action=="MapTeleport")&&request.value("_Source",std::string{})=="HelpyMap"){
            mapPlacement=request;detailReceipts[id]={{"Status","Synthetic map action checked; no game action called."}};
            if(action=="SpawnBuilding")detailReceipts[id]["SpawnResult"]={{"Active",true},{"Permanent",request.value("Permanent",false)},{"Building",request.at("Building")},{"Location",{request["TargetLocation"]["X"],request["TargetLocation"]["Y"],100}}};
            if(action=="ImportBuildings")detailReceipts[id]["SpawnResult"]={{"Active",true},{"Permanent",true},{"Created",request["Document"]["pieces"].size()},{"Location",{request["TargetLocation"]["X"],request["TargetLocation"]["Y"],100}}};
            return true;}
        if(action=="RecipeWorkspaceCatalog"){
            detailReceipts[id]={{"RecipeWorkspaceCatalog",{{"Stations",nlohmann::json::array({{{"Id","preview-station"},{"DisplayName","Crafting station"},{"Icon",QuickDecorations::CraftingStationIcon},{"Path","/Preview/Station"}}})},{"Recipes",nlohmann::json::array()}}}};return true;
        }
        if(action=="InspectPlayerInventory"||action=="InspectContainerInventory"){
            const bool storage=action=="InspectContainerInventory"||request.value("Personal",false);const int offset=request.value("Offset",0);
            auto rows=nlohmann::json::array();if(offset==0){rows.push_back({{"Name","Ash Logs"},{"Path","/Preview/Items/Ash.Ash"},{"Icon",items[0]["Icon"]},{"Slot",0},{"Count",12},{"Group","Quick slots"}});rows.push_back({{"Name","Copper ore"},{"Path",items[3]["Path"]},{"Icon",items[0]["Icon"]},{"Slot",8},{"Count",5},{"Group","Inventory"}});}
            else{rows.push_back({{"Name","Fire Rune"},{"Path",items[9]["Path"]},{"Icon",items[0]["Icon"]},{"Slot",40},{"Count",6},{"Group","Runes"}});rows.push_back({{"Name","Wooden Arrow"},{"Path",items[11]["Path"]},{"Icon",items[0]["Icon"]},{"Slot",48},{"Count",20},{"Group","Ammo"}});}
            detailReceipts[id]={{"InventorySnapshot",{{"Items",rows},{"Loadout",nlohmann::json::array()},{"Offset",offset},{"NextOffset",offset+32},{"Player",request.value("Player",std::string{})},{"PlayerGuid",request.value("PlayerGuid",std::string{})},{"Generation",uint64_t(1)},{"Container",action=="InspectContainerInventory"},{"LockState","Unknown"},{"CanDeposit",false},{"CanOverrideUnlock",false},{"Personal",request.value("Personal",false)},{"ObservedUnixMs",PartyMemberView::Now()},{"HasMore",!storage&&offset==0},{"Slots",storage?32:64}}},{"Status","Synthetic native inventory; no game actions called."}};return true;
        }
        if(request.value("Action",std::string{})!="InspectClone"||!request.value("InspectDetails",false))return false;
        const auto source=request.value("Source",std::string{});
        detailReceipts[request.at("_RequestId").get<uint64_t>()]={{"ItemDetails",{{"Source",source},{"Name","Stone"},{"PowerLevel",0},
            {"Fields",nlohmann::json::array({{{"NativeName","Description"},{"Value","Sample item description for hover-card layout review."},{"HasValue",true}},{{"NativeName","MaxStackSize"},{"Value",100},{"HasValue",true}},{{"NativeName","WindUpMaxMovementSpeedOverride"},{"Value",-1},{"HasValue",true}},{{"NativeName","PreferredLockOnCameraAimMode"},{"Value","ELockOnCameraAimMode::Default"},{"HasValue",true}},{{"NativeName","AnimationPoseType"},{"Value","EAnimationPoseType::Default"},{"HasValue",true}}})}}}};return true;
    };SpawnToolRequests::RemoteAvailable=[] {return true;};
    SpawnToolRequests::RemoteCompleted=[&](uint64_t id,nlohmann::json& receipt){const auto found=detailReceipts.find(id);if(found==detailReceipts.end())return false;receipt=std::move(found->second);detailReceipts.erase(found);return true;};
    SpawnToolRequests::RemoteWaiting=[&] {return previewTravelWaiting;};SpawnToolRequests::RemoteGeneration=[] {return uint64_t{1};};
    SpawnToolRequests::RemoteMapGroundSubmit=[&](nlohmann::json request){const auto& point=request.at("TargetLocation");
        snapshot["MapGround"]={{"RequestId",request.at("RequestId")},{"Generation",uint64_t(1)},{"GroundAvailable",true},{"Location",{point["X"],point["Y"],1234}}};return true;};
    SpawnToolRequests::RemoteReadQuick=[&](uint64_t& seen,int category,nlohmann::json& out){
        if(category==-2){out={{"ServerMods",snapshot.value("ServerMods",nlohmann::json{})},{"RemoteAccess",snapshot.value("RemoteAccess",nlohmann::json::object())}};seen=++revision;return true;}
        out=snapshot;out["PlayerRoles"]=PlayerStatus::Snapshot(snapshot["Players"],1);
        if(previewLoading){out["Items"]=nlohmann::json::array();seen=++revision;return true;}
        if(!queries.empty()){out["_QueryResults"]=nlohmann::json::array();while(!queries.empty()){
            auto request=std::move(queries.front());queries.pop_front();const int category=request.value("Category",0);auto window=request;
            auto rows=category==0?items:definitions;
            if(category==0){auto query=request.value("Query",std::string{});const auto source=ItemSource::TakeFilter(query);const auto provider=ItemSource::TakeProvider(query);
                if(query.starts_with("__helpycat:")){const auto split=query.find(' ');query=split==query.npos?std::string{}:query.substr(split+1);}
                const auto family=ItemFamily::TakeFilter(query);auto filtered=nlohmann::json::array();
                for(const auto& row:rows)if(ItemSource::Matches(source,ItemSource::Row(row),provider)&&ItemFamily::Matches(family,row.value("Name",std::string{})))filtered.push_back(row);
                rows=std::move(filtered);
            }
            window["ClientGeneration"]=1;window["HasMore"]=false;window["Reset"]=true;window["Rows"]=std::move(rows);window["Coverage"]="Sample metadata";
            out["_QueryResults"].push_back({{"CatalogWindow",window}});
        }}seen=++revision;return true;};
    LazyCatalog::ConfigureRemote([&](nlohmann::json request){queries.push_back(std::move(request));return true;},[](int,uint64_t){});
    RuneSchemaSettingsPanel::Remote=[](const nlohmann::json& request,nlohmann::json& reply){
        if(request.value("Action",std::string{})=="FrameRate"){reply={{"Available",true},{"Fps",60.0}};return true;}
        if(request.value("Action",std::string{})=="CrashDumpRead"||request.value("Action",std::string{})=="CrashDumpSave"){
            static bool full=false;if(request.at("Action")=="CrashDumpSave")full=request.at("FullMemoryDump").get<bool>();
            reply={{"Ok",true},{"ExpectedContents","preview-crash-settings"},{"FullMemoryDump",full},{"EnableDumping",true},{"RestartRequired",true},{"Status","Preview only; no UE4SS configuration was changed."}};return true;
        }
        if(request.value("Action",std::string{})=="AdditionalLoggingRead"){
            reply={{"Ok",true},{"ExpectedContents","preview"},{"Active",false},{"Document",{{"enabled",false},{"filePaths",false},{"region",false},{"networkRates",false},{"savePaths",false},{"averageLatency",false}}}};return true;
        }
        if(request.value("Action",std::string{})=="QuickLoadRead"){
            reply={{"Ok",true},{"ExpectedContents",""},{"Document",{{"Mode","vanilla"},{"CharacterName","BREWER"},{"WorldName","Preview world"}}},{"DedicatedServer",HelpyEnvironment::Server()},{"Characters",nlohmann::json::array({{{"Name","BREWER"}}})},{"Worlds",nlohmann::json::array({{{"Name","Preview world"}}})},{"Status","Synthetic save choices; no native load or file write."}};return true;
        }
        if(request.value("Action",std::string{})=="NetworkStatus"){
            reply={{"Generation",SpawnToolRequests::CurrentGeneration()},{"Available",true},{"Waiting",false},{"Fresh",true},{"AgeMs",0},
                {"Role",HelpyEnvironment::Server()?"dedicated-server":RuntimeConnectionPanel::PreviewRole},{"KnownPlayers",2}};return true;
        }
        if(request.value("Action",std::string{})=="StartupStats"){
            reply={{"Available",true},{"Complete",true},{"Dropped",0},{"Checkpoints",nlohmann::json::array({
                {{"Stage","construct loaders begin"},{"ElapsedMs",0}},{{"Stage","InitCore complete"},{"ElapsedMs",260}},
                {{"Stage","GameInstanceInit loaders complete (preview fixture)"},{"ElapsedMs",640}}})}};return true;
        }
        if(request.value("Action",std::string{})!="SettingsRead")return false;
        reply={{"Ok",true},{"ExpectedContents","preview"},{"Path","Preview only / settings/settings.ini"},
            {"Document",{{"helpyHotkey","F2"},{"advancedLogging",false},{"archiveLogs",false},{"logsInUE4SS",false},{"autoUpdateMappings",true},{"authoringTools",true},{"persistence",{{"blanketCleanup",false},{"cleanupOnWorldEntry",false},{"allowCorruptCharacterEntry",false},{"quests",true}}}}},
            {"Editable",{{"/helpyHotkey","F2"},{"/advancedLogging",false},{"/archiveLogs",false},{"/logsInUE4SS",false},{"/autoUpdateMappings",true},{"/authoringTools",true},{"/persistence/blanketCleanup",false},{"/persistence/cleanupOnWorldEntry",false},{"/persistence/allowCorruptCharacterEntry",false},{"/persistence/quests",true}}},
            {"BypassStatus","Disabled for this preview session"}};return true;
    };
    SpawnToolsPanel::SyncCartWorld();SpawnToolsPanel::SelectedPlayer="preview-player";
    int result=0;
    try {
        if(capture&&std::getenv("RUNESCHEMA_HELPY_WEB_PREVIEW")){
            std::filesystem::create_directories(output);
            SetWindowPos(m_hwnd,nullptr,-20000,-20000,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
            ShowWindow(m_hwnd,SW_SHOWNOACTIVATE);
            SplashEntered=true;CurrentPage=Page::Settings;SettingsCategory=0;RuneSchemaSettingsPanel::QuickSection=8;
            const auto pump=[&]{
                MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
                RenderFrame();Sleep(16);
            };
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
            while(!HelpySupportPage::BrowserReady()&&std::chrono::steady_clock::now()<deadline)pump();
            if(!HelpySupportPage::BrowserReady())throw std::runtime_error("Embedded support page did not load");
            const auto report=output/"web-capture.txt";
            if(!HelpySupportPage::ProbeBrowser(report))throw std::runtime_error("Embedded support capture did not start");
            while(!std::filesystem::exists(report)&&std::chrono::steady_clock::now()<deadline)pump();
            std::string result;std::ifstream(report)>>result;
            if(result!="PASS")throw std::runtime_error("Embedded support capture did not finish");
            CurrentPage=Page::Items;pump();
            if(HelpySupportPage::BrowserReady())throw std::runtime_error("Embedded support pane remained visible on another page");
            HelpySupportPage::Close();
            std::ofstream(output/"render-result.txt")<<"Embedded WebView2 rendered the support page and hid when leaving Help.\n";
        }else if(atlasReview){
            std::filesystem::create_directories(output);
            PreviewSelectSections=true;SplashEntered=true;CurrentPage=Page::Map;MapPanel::Data.ShowParty=true;
            HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={-100,-100};
            const auto frames=[&]{for(int i=0;i<8;++i)RenderFrame();};
            const auto click=[&](ImVec4 rect){
                if(rect.z<=rect.x||rect.w<=rect.y)throw std::runtime_error("Atlas control did not render");
                HelpyPreviewHooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};
                HelpyPreviewHooks::MouseDown=false;RenderFrame();
                HelpyPreviewHooks::MouseDown=true;RenderFrame();
                HelpyPreviewHooks::MouseDown=false;frames();
                HelpyPreviewHooks::Mouse={-100,-100};
            };
            const auto rightClick=[&](ImVec4 rect){
                HelpyPreviewHooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};
                RenderFrame();HelpyPreviewHooks::RightDown=true;RenderFrame();
                HelpyPreviewHooks::RightDown=false;frames();
                HelpyPreviewHooks::Mouse={-100,-100};
            };
            const auto worldPoint=[&](MapProjection::Point world){
                const auto canvas=HelpyPreviewHooks::Map;
                const auto p=MapPanel::MapScreen({canvas.x,canvas.y},world);
                return ImVec4{p.x-1,p.y-1,p.x+1,p.y+1};
            };
            frames();
            if(!MapPanel::Data.AtlasVisible||MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab||
               !MapAtlas::MatchesMainland(MapPanel::Data.Projection)||!HelpyPreviewHooks::AtlasOutlinesDrawn||
               !MapPanel::Data.Texture||MapPanel::Data.Texture->Status!=ImTextureStatus_OK)
                throw std::runtime_error("Native mainland atlas did not render");
            const auto atlasCanvas=HelpyPreviewHooks::Map;
            const auto atlasParty=HelpyPreviewHooks::MapPartyWindow;
            if(atlasParty.x>=atlasCanvas.z){
                if(std::abs(atlasParty.y-atlasCanvas.y)>1||std::abs(atlasParty.w-atlasCanvas.w)>1)
                    throw std::runtime_error("Party sidebar does not align with the atlas");
            }else if(atlasParty.y<atlasCanvas.w)throw std::runtime_error("Party panel overlaps the atlas");
            PreviewCapture=output/"atlas-overview.png";RenderFrame();PreviewCapture.clear();
            if(HelpyPreviewHooks::AtlasPartyRegions["preview-player"]!="Fractured Plains")
                throw std::runtime_error("Mainland party label did not match Fractured Plains");
            click(HelpyPreviewHooks::AtlasTransportOutlines);
            if(MapPanel::Data.ShowTransportOutlines||HelpyPreviewHooks::AtlasOutlinesDrawn)
                throw std::runtime_error("Transport filter did not hide the map outlines");
            const auto mainlandZone=MapAtlas::RegionAt(MapAtlas::MainlandPortal);
            rightClick(worldPoint(MapAtlas::MainlandPortal));
            if(!MapPanel::Data.Popup||MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab)
                throw std::runtime_error("Right-click with outlines hidden must open map actions without changing areas");
            ImGui::ClosePopupToLevel(0,true);frames();
            MapPanel::Data.HasPoint=false;
            click(worldPoint(MapAtlas::MainlandPortal));
            if(MapPanel::Data.AtlasTabs.Active!=mainlandZone||MapPanel::Data.HasPoint)
                throw std::runtime_error("Left-click with outlines hidden must open the mainland zone without selecting a point");
            PreviewCapture=output/"atlas-zone.png";RenderFrame();PreviewCapture.clear();
            click(HelpyPreviewHooks::AtlasOverview);
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab)throw std::runtime_error("World map did not return from the zone");
            click(HelpyPreviewHooks::AtlasScorned);
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::ScornedTab)throw std::runtime_error("Scorned tab did not select");
            scornedPlayer=true;MapPanel::Data.Next={};frames();
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::ScornedTab||!MapPanel::AtlasPlayer()||
               !MapAtlas::Scorned.Contains(*MapPanel::AtlasPlayer()))
                throw std::runtime_error("Manual tab or Scorned player position was lost");
            if(HelpyPreviewHooks::AtlasPartyRegions["preview-player"]!="Rasthin's Rest"||
               HelpyPreviewHooks::AtlasPartyRegions["preview-raid"]!="Scorned Wilderness")
                throw std::runtime_error("Party card region labels did not match measured native boundaries");
            HelpyPreviewHooks::MapPlayerTints.clear();
            MapPanel::Data.HasPoint=false;
            RenderFrame();
            if(!HelpyPreviewHooks::AtlasArtwork||MapPanel::Data.ShowTransportOutlines||
               !HelpyPreviewHooks::MapPlayerTints.contains("preview-player"))
                throw std::runtime_error("Scorned artwork and live pins must remain available with outlines hidden");
            MapPanel::Data.Zoom=static_cast<float>(MapPanel::Data.View.FitZoom()*1.06);
            MapPanel::Data.Center.Y=.515;
            frames();
            PreviewCapture=output/"atlas-scorned.png";RenderFrame();PreviewCapture.clear();
            mapPlacement={};
            click(HelpyPreviewHooks::AtlasScornedTravel);
            if(!MapPanel::Data.Popup||!MapPanel::Data.ScornedEntrance||MapPanel::Data.Operation!=2||!mapPlacement.empty())
                throw std::runtime_error("Scorned travel must open confirmation before submitting");
            click(HelpyPreviewHooks::MapSpawn);
            if(mapPlacement.value("Action",std::string{})!="MapTeleport"||!mapPlacement.value("ScornedEntrance",false)||
               mapPlacement.value("Player",std::string{})!="preview-player"||
               mapPlacement["TargetLocation"]!=nlohmann::json{{"X",ScornedTravel::Entrance.X},{"Y",ScornedTravel::Entrance.Y}})
                throw std::runtime_error("Scorned travel did not submit the authored Rasthin's Rest entrance");
            MapPanel::Data.HasPoint=false;
            const auto originalView=MapPanel::Data.View;
            if(originalView.Zoom<=originalView.FitZoom()||originalView.Center.Y==.5)
                throw std::runtime_error("Atlas fixture did not leave the fit camera");
            click(HelpyPreviewHooks::AtlasTransportOutlines);
            if(!HelpyPreviewHooks::AtlasArtwork||!HelpyPreviewHooks::AtlasOutlinesDrawn||
               !HelpyPreviewHooks::MapPlayerTints.contains("preview-player")||!HelpyPreviewHooks::MapPlayerTints.contains("preview-raid"))
                throw std::runtime_error("Transport outlines must preserve the artwork and live pins");
            const auto& overlayView=MapPanel::Data.View;
            if(overlayView.Zoom!=originalView.Zoom||overlayView.Center.X!=originalView.Center.X||
               overlayView.Center.Y!=originalView.Center.Y||overlayView.Width!=originalView.Width||overlayView.Height!=originalView.Height)
                throw std::runtime_error("Toggling transport outlines changed the map camera");
            const auto canvas=HelpyPreviewHooks::Map;
            const auto target=MapPanel::Data.View.ToPixel(MapPanel::Data.Projection.ToUV({-797000,688000}));
            const ImVec2 spot{canvas.x+float(target.X),canvas.y+float(target.Y)};
            click({spot.x-1,spot.y-1,spot.x+1,spot.y+1});
            if(!MapPanel::Data.HasPoint||std::abs(MapPanel::Data.Point.X+797000)>1||
               std::abs(MapPanel::Data.Point.Y-688000)>1)
                throw std::runtime_error("Scorned map did not select the world pin");
            PreviewCapture=output/"atlas-scorned-coordinates.png";RenderFrame();PreviewCapture.clear();
            click(HelpyPreviewHooks::AtlasTransportOutlines);
            HelpyPreviewHooks::MapPlayerTints.clear();RenderFrame();
            if(!HelpyPreviewHooks::AtlasArtwork||HelpyPreviewHooks::AtlasOutlinesDrawn||
               !HelpyPreviewHooks::MapPlayerTints.contains("preview-player"))
                throw std::runtime_error("Hiding transport outlines also hid the artwork or player pin");
            click(HelpyPreviewHooks::AtlasOverview);
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab)throw std::runtime_error("Overview tab did not select");
            click(HelpyPreviewHooks::AtlasFollow);
            if(!MapPanel::Data.AtlasTabs.Following||MapPanel::Data.AtlasTabs.Active!=MapAtlas::ScornedTab)
                throw std::runtime_error("Follow player did not select Scorned Wilderness");
            click(HelpyPreviewHooks::AtlasOverview);
            if(MapPanel::Data.AtlasTabs.Following||MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab)
                throw std::runtime_error("Manual overview selection did not pause follow");
            if(MapPanel::Data.ShowTransportOutlines||HelpyPreviewHooks::AtlasOutlinesDrawn)
                throw std::runtime_error("World map did not preserve the transport filter");
            MapPanel::Data.HasPoint=false;
            click(worldPoint({-1500,-21950}));
            if(MapPanel::Data.HasPoint||MapPanel::Data.AtlasTabs.Active!=MapAtlas::ScornedTab)
                throw std::runtime_error("Baked artwork must open Scorned without selecting a mainland coordinate");

            for(size_t tab=0;tab<MapAtlas::TabCount;++tab){
                const std::string title(MapAtlas::Title(tab));
                MapPanel::Data.AtlasTabs.Requested=tab;frames();
                if(MapPanel::Data.AtlasTabs.Active!=tab||MapPanel::Data.ShowTransportOutlines)
                    throw std::runtime_error("Transport filter did not carry to "+title);
                const auto frame=MapAtlas::Frame(tab);
                const double worldWidth=frame.Max.X-frame.Min.X,worldHeight=frame.Max.Y-frame.Min.Y;
                const auto local=tab==MapAtlas::OverviewTab?MapAtlas::MainlandPortal:
                    tab==MapAtlas::ScornedTab?MapProjection::Point{-790000,700000}:
                    MapProjection::Point{frame.Min.X+.46*worldWidth,frame.Min.Y+.48*worldHeight};
                MapProjection::Point hit{local.X+.08*worldWidth,local.Y+.12*worldHeight};
                if(MapAtlas::ScornedDisplayOnly(hit))hit={local.X-.08*worldWidth,local.Y-.12*worldHeight};
                if(tab==MapAtlas::ScornedTab&&!MapAtlas::Contains(MapAtlas::ScornedRaid,hit))
                    throw std::runtime_error("Scorned click fixture must be inside the measured raid area");
                atlasSample=local;
                MapPanel::Data.Next={};
                const auto uv=[&](MapProjection::Point p){
                    return MapProjection::Point{(p.X-frame.Min.X)/worldWidth,(p.Y-frame.Min.Y)/worldHeight};
                };
                const auto anchor=uv(local);
                MapPanel::Data.Zoom=static_cast<float>(MapPanel::Data.View.FitZoom()*1.7);
                MapPanel::Data.Center={anchor.X+.023,anchor.Y-.019};
                frames();
                const auto& view=MapPanel::Data.View;
                const auto area=HelpyPreviewHooks::Map;
                const auto expected=view.ToPixel(anchor);
                const auto& pin=HelpyPreviewHooks::AtlasLocalPin;
                if(!pin||std::abs(pin->x-area.x-expected.X)>.05||std::abs(pin->y-area.y-expected.Y)>.05)
                    throw std::runtime_error("Rendered player pin does not match world coordinates in "+title);
                const auto pixel=view.ToPixel(uv(hit));
                if(pixel.X<12||pixel.X>view.Width-12||pixel.Y<12||pixel.Y>view.Height-12)
                    throw std::runtime_error("Coordinate test click is outside the visible map in "+title);
                const auto span=view.Span();
                MapPanel::Data.HasPoint=false;
                const ImVec4 target{area.x+float(pixel.X)-1,area.y+float(pixel.Y)-1,area.x+float(pixel.X)+1,area.y+float(pixel.Y)+1};
                if(tab==MapAtlas::OverviewTab)rightClick(target);
                else click(target);
                if(!MapPanel::Data.HasPoint||
                   std::abs(MapPanel::Data.Point.X-hit.X)>1.1*worldWidth*span.X/view.Width||
                   std::abs(MapPanel::Data.Point.Y-hit.Y)>1.1*worldHeight*span.Y/view.Height)
                    throw std::runtime_error("Rendered click did not resolve to the expected world coordinates in "+title);
                if(tab==MapAtlas::OverviewTab){
                    if(!MapPanel::Data.Popup)throw std::runtime_error("World map right-click did not open actions");
                    ImGui::ClosePopupToLevel(0,true);frames();
                }
                if(tab==MapAtlas::FirstRegionTab){
                    PreviewCapture=output/"atlas-region-coordinates.png";RenderFrame();PreviewCapture.clear();
                }
            }
            MapPanel::Data.AtlasTabs.Requested=MapAtlas::ScornedTab;
            frames();
            MapPanel::Data.FitRequested=true;
            frames();
            rightClick(worldPoint(MapAtlas::ScornedPortal));
            if(MapPanel::Data.Popup||!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel))
                throw std::runtime_error("The Scorned map portal must open a context menu before travel");
            click(HelpyPreviewHooks::AtlasContextTravel);
            if(!MapPanel::Data.Popup||!MapPanel::Data.ScornedEntrance)
                throw std::runtime_error("The Scorned context menu must open the travel confirmation");
            ImGui::ClosePopupToLevel(0,true);frames();
            MapPanel::Data.AtlasTabs.Requested=MapAtlas::OverviewTab;frames();
            atlasSample=MapProjection::Point{-715800,766000};MapPanel::Data.Next={};frames();
            click(HelpyPreviewHooks::AtlasFindPlayer);
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::ScornedTab||MapPanel::Data.ShowTransportOutlines||
               MapPanel::Data.View.Zoom<MapPanel::Data.View.FitZoom()*1.9||!HelpyPreviewHooks::AtlasLocalPin)
                throw std::runtime_error("Find player must open the player's atlas area and reveal the local pin");
            const auto capturePage=[&](Page page,const char* name){
                CurrentPage=page;HelpyPreviewHooks::Mouse={-100,-100};frames();
                PreviewCapture=output/name;RenderFrame();PreviewCapture.clear();
            };
            auto& options=HelpyImGuiTheme::Current.workspaces;
            options.Clone=options.Recipes=false;
            capturePage(Page::Items,"support-items.png");
            if(HelpyPreviewHooks::WorkspaceTabs.contains("Clone")||HelpyPreviewHooks::WorkspaceTabs.contains("Recipes"))
                throw std::runtime_error("Advanced item tabs rendered with their settings off");
            options.Clone=true;frames();
            if(!HelpyPreviewHooks::WorkspaceTabs.contains("Clone")||HelpyPreviewHooks::WorkspaceTabs.contains("Recipes"))
                throw std::runtime_error("Clone visibility affected another Items tab");
            options.Clone=false;options.Recipes=true;frames();
            if(HelpyPreviewHooks::WorkspaceTabs.contains("Clone")||!HelpyPreviewHooks::WorkspaceTabs.contains("Recipes"))
                throw std::runtime_error("Recipes visibility affected another Items tab");
            options.Recipes=false;
            SettingsCategory=0;RuneSchemaSettingsPanel::QuickSection=7;capturePage(Page::Settings,"support-topics.png");
            RuneSchemaSettingsPanel::QuickSection=8;capturePage(Page::Settings,"support-help.png");
            NotificationsPanel::Inbox.ObserveRelease("0.8.1.0","1.0.0",NotificationsPanel::Now());
            NotificationsPanel::Loaded=true;capturePage(Page::Notifications,"support-notifications.png");
            std::ofstream(output/"render-result.txt")<<"All "<<MapAtlas::TabCount
                <<" atlas tabs passed rendered world-coordinate clicks and player pins after pan and zoom. Transport filter, world-to-zone navigation, native Scorned art, inset routing, context actions, follow/manual override and Rasthin's Rest confirmation passed.\n";
        }else if(capture){
            if(!BrandTexture||!GameBrandTexture||!SteamTexture||!EpicTexture||!XboxTexture||!LoadingRingTexture||!SplashSprites[0].Texture||!SplashSprites[1].Texture||!SplashSprites[2].Texture)throw std::runtime_error("Packaged application, split logo, loading ring or platform logo failed to load");
            HelpyDiagnosticOverlay startupFixture;
            startupFixture.StartupLogos(ReadStartupPng("RuneSchema.png"),ReadStartupPng("dragonwilds.png",true),ReadStartupPng("loading-ring.png"));
            if(!startupFixture.PreviewStartupAlpha(HelpyImGuiTheme::Current))
                throw std::runtime_error("The startup compositor must preserve transparent PNG backgrounds and visible foreground");
            UINT wordmarkWidth=0,wordmarkHeight=0;std::vector<unsigned char> wordmarkPixels;
            if(!ReadBrandPixels("dragonwilds.png",wordmarkWidth,wordmarkHeight,wordmarkPixels)||wordmarkWidth!=HelpyBranding::GameWordmark::Width||wordmarkHeight!=HelpyBranding::GameWordmark::Height)throw std::runtime_error("Dragonwilds wordmark must use the full-resolution splash artwork, not a thumbnail");
            std::filesystem::create_directories(output);std::error_code ignored;
            std::filesystem::remove(output/"render-error.txt",ignored);std::filesystem::remove(output/"render-result.txt",ignored);PreviewSelectSections=true;
            LiveLogPanel::Preview=true;LiveLogPanel::History.Clear();
            LiveLogPanel::History.Append("[2026-10-16T12:30:00.000Z thread=14] [RuneSchema] [summary] recipes loaded=46515 errors=0");
            LiveLogPanel::History.Append("[2026-10-16T12:30:01.000Z thread=14] [RuneSchema] [warning] [PERFORMANCE][SLOW-WORK] phase=npcs.spawn:ExampleVendor elapsed_ms=185");
            LiveLogPanel::History.Append("[2026-10-16T12:30:02.000Z thread=14] [RuneSchema] [error] [PERSISTENCE-PRUNER] Duplicate quest owner marker. ExampleMod and OldExampleMod declare the same quest.");
            LiveLogPanel::History.Append("[2026-10-18T12:30:03.000Z thread=14] [RuneSchema] [warning] [RS-CACHE-001] Source changed: ExampleMod. Previous presentation retained.");
            LiveLogPanel::History.Append("[2026-10-18T12:30:04.000Z thread=14] [RuneSchema] [warning] [RS-CACHE-001] Source changed: ExampleMod. Previous presentation retained.");
            LiveLogPanel::History.Append("[2026-10-18T12:30:05.000Z thread=14] [RuneSchema] [warning] [RS-CACHE-001] Source changed: ExampleMod. Previous presentation retained.");
            LiveLogPanel::Selected=LiveLogPanel::History.Rows.back().Id;
            LiveLogPanel::Streams[1].History.Clear();
            LiveLogPanel::Streams[1].History.Append("[2026-10-17 12:30:00] UE4SS - preview fixture (not an installed build)");
            LiveLogPanel::Streams[1].History.Append("[2026-10-17 12:30:01] [Lua] [ExampleMod] Fixture addon initialized");
            LiveLogPanel::Streams[1].History.Append("[2026-10-17 12:30:02] [RegisterHook] Fixture callback registered");
            LiveLogPanel::Streams[2].History.Clear();LiveLogPanel::Streams[2].History.Append("[2026.10.18-12.30.01:123][0]LogInit: Display: Preview game log fixture");
            LiveLogPanel::Streams[2].History.Append("[2026.10.18-12.30.02:123][0]LogEOSSDK: Warning: Preview connection delayed");
            LiveLogPanel::Streams[3].History.Clear();LiveLogPanel::Streams[3].History.Append("[2026.10.18-12.30.02:123][0]LogEOSSDK: Warning: Preview connection delayed");
            {
                HelpyPreviewHooks::ArtworkHintOverride=false;
                SplashEntered=false;SplashExit={};SplashStarted=ImGui::GetTime();
                for(int i=0;i<3;++i)RenderFrame();
                RECT clientBounds{};GetClientRect(m_hwnd,&clientBounds);width=clientBounds.right;height=clientBounds.bottom;
                constexpr const char* controls[]{"main/minimize","main/maximize","main/close"};
                constexpr int hits[]{HTMINBUTTON,HTMAXBUTTON,HTCLOSE};
                float previousRight=0;
                for(int column=0;column<3;++column){const auto rect=HelpyPreviewHooks::WindowControls.at(controls[column]);
                    if(rect.x<previousRight||rect.z>width||rect.y<0||rect.w>NativeCaption.Height||rect.z<=rect.x||rect.w<=rect.y||
                        NativeCaption.HitTest(int((rect.x+rect.z)*.5f),int((rect.y+rect.w)*.5f),width,false)!=hits[column])throw std::runtime_error("Visible caption controls must match native hit targets in the top-right caption");
                    previousRight=rect.z;
                }
                PreviewCapture=output/"native-window-controls.png";RenderFrame();PreviewCapture.clear();
                if(!HelpyPreviewHooks::SplashVisible||PreviewSidebarVisible||LazyCatalog::For(0).Rows.empty())throw std::runtime_error("Splash must hide navigation without blocking cache-first catalogue loading");
                for(const auto& [time,name]:std::array{std::pair{.5,"splash-dragonwilds"},std::pair{6.0,"splash-blend"},std::pair{10.0,"splash-runeschema"},std::pair{14.0,"splash-blend-platform"},std::pair{18.0,"splash-game-pass"},std::pair{22.0,"splash-blend-back"}}){
                    HelpyPreviewHooks::SplashElapsed=time;
                    SplashStarted=ImGui::GetTime()-time;RenderFrame();PreviewCapture=output/(std::string(name)+".png");RenderFrame();PreviewCapture.clear();
                    const auto expected=HelpySplash::Logos(time,HelpyPreviewHooks::SplashAnimated,true,true,8);
                    if(std::abs(HelpyPreviewHooks::SplashBlend-expected[1])>.12f||std::abs(HelpyPreviewHooks::SplashPlatformAlpha-expected[2])>.12f)
                        throw std::runtime_error("Splash rendered the wrong logo or crossfade phase");
                    const auto badge=HelpyPreviewHooks::RuntimeBadge;
                    if(badge.z>badge.x&&badge.w>badge.y){
                        if(std::abs((badge.x+badge.z)*.5f-HelpyPreviewHooks::SplashCenterX)>1.f||badge.w>height||
                            (!HelpyPreviewHooks::SplashTipLines.empty()&&badge.y<HelpyPreviewHooks::SplashTipLines.back().w))
                            throw std::runtime_error("Splash platform badge must be centered below the tips inside the viewport: "+nlohmann::json{{"Width",width},{"Height",height},{"Badge",{badge.x,badge.y,badge.z,badge.w}},{"Center",HelpyPreviewHooks::SplashCenterX}}.dump());
                    }
                }
                const auto accent=HelpyImGuiTheme::Current.accent;HelpyImGuiTheme::Current.accent={.12f,.5f,1.f,.3f};SplashStarted=ImGui::GetTime()-6.0;
                HelpyPreviewHooks::SplashElapsed=6.0;
                PreviewCapture=output/"splash-blend-blue.png";RenderFrame();PreviewCapture.clear();HelpyImGuiTheme::Current.accent=accent;
                for(const auto& [time,name]:std::array{std::pair{10.0,"runeschema"},std::pair{.5,"dragonwilds"},std::pair{6.2,"blend"}}){
                    HelpyPreviewHooks::SplashElapsed=time;
                    SplashEntered=false;SplashExit={};SplashStarted=ImGui::GetTime()-time;RenderFrame();RenderFrame();
                    auto enter=HelpyPreviewHooks::SplashEnter;
                    if(enter.x<0||enter.y<0||enter.z>width||enter.w>height||enter.z<=enter.x||enter.w<=enter.y)throw std::runtime_error("Splash Enter button escaped the visible surface");
                    HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::MouseDown=false;
                    // Route changes may settle a previous navigation scroll after the first layout.
                    for(int frame=0;frame<12;++frame){enter=HelpyPreviewHooks::SplashEnter;HelpyPreviewHooks::Mouse={(enter.x+enter.z)*.5f,(enter.y+enter.w)*.5f};RenderFrame();if(frame>=2&&HelpyPreviewHooks::SplashEnterHovered)break;}
                    HelpyPreviewHooks::MouseDown=true;for(int frame=0;frame<2;++frame)RenderFrame();HelpyPreviewHooks::MouseDown=false;for(int frame=0;frame<2;++frame)RenderFrame();
                    if(HelpyPreviewHooks::SplashAnimated){
                        if(!SplashExit.Active||SplashEntered){PreviewCapture=output/"splash-click-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Enter must start a bounded exit: phase="+std::string(name)+" active="+std::to_string(SplashExit.Active)+" entered="+std::to_string(SplashEntered)+" hovered="+std::to_string(HelpyPreviewHooks::SplashEnterHovered)+" presses="+std::to_string(HelpyPreviewHooks::SplashEnterPresses)+" rect="+std::to_string(enter.x)+","+std::to_string(enter.y)+","+std::to_string(enter.z)+","+std::to_string(enter.w));}
                        const auto kind=SplashExit.Kind;const auto started=SplashExit.Started;
                        if(SplashExit.Begin(ImGui::GetTime(),1-SplashExit.InitialBlend)||SplashExit.Started!=started)throw std::runtime_error("Repeated Enter restarted the exit animation");
                        if(std::string_view(name)=="runeschema"&&kind!=HelpySplash::ExitKind::RuneSchema)throw std::runtime_error("RuneSchema must use its bracket exit");
                        if(std::string_view(name)=="dragonwilds"&&kind!=HelpySplash::ExitKind::Dragonwilds)throw std::runtime_error("Dragonwilds must use its vertical wordmark exit");
                        SplashExit.Started=ImGui::GetTime()-HelpySplash::ExitSeconds*.25;PreviewCapture=output/(std::string("splash-exit-")+name+".png");RenderFrame();PreviewCapture.clear();
                        SplashExit.Started=ImGui::GetTime()-HelpySplash::ExitSeconds-1;RenderFrame();
                    }
                    HomeRevealStarted=ImGui::GetTime()-HelpySplash::RevealSeconds;RenderFrame();
                    if(!SplashEntered||CurrentPage!=Page::Home||HelpyPreviewHooks::SplashVisible||PreviewSidebarVisible)throw std::runtime_error("Completed exit must reveal Home without reopening the splash or navigation rail");
                }
                HelpyPreviewHooks::MouseEnabled=false;HelpyPreviewHooks::Mouse={20,20};
                HelpyPreviewHooks::SplashElapsed.reset();
                HelpyPreviewHooks::ArtworkHintOverride.reset();
            }
            {
                // Lean-package first launch: no bitmap logo is necessary to
                // enter Helpy or read the optional download hint and tips.
                auto* savedBrand=BrandTexture;auto* savedAccent=BrandAccentTexture;auto* savedGame=GameBrandTexture;
                BrandTexture=BrandAccentTexture=GameBrandTexture=nullptr;
                SplashEntered=false;SplashExit={};HelpyPreviewHooks::ForceArtworkHint=true;HelpyPreviewHooks::SplashElapsed=8.0;
                RenderFrame();PreviewCapture=output/"splash-first-run-artwork.png";RenderFrame();PreviewCapture.clear();
                for(const auto& rect:{HelpyPreviewHooks::ArtworkDownload,HelpyPreviewHooks::ArtworkHide,HelpyPreviewHooks::SplashEnter}){
                    if(rect.x<0||rect.y<0||rect.z>width||rect.w>height||rect.z<=rect.x||rect.w<=rect.y)throw std::runtime_error("Offline first-run controls escaped the viewport");
                    if(std::abs((rect.x+rect.z)*.5f-HelpyPreviewHooks::SplashCenterX)>1.f)throw std::runtime_error("Splash button is not centered");
                }
                if(HelpyPreviewHooks::SplashTipIndex!=1)throw std::runtime_error("Splash tip did not rotate independently of its logo");
                for(size_t tip=0;tip<HelpySplash::Tips.size();++tip){
                    HelpyPreviewHooks::SplashElapsed=tip*7.0+1;RenderFrame();
                    if(HelpyPreviewHooks::SplashTipLines.empty())throw std::runtime_error("Splash tip missing");
                    for(const auto& line:HelpyPreviewHooks::SplashTipLines)
                        if(std::abs((line.x+line.z)*.5f-HelpyPreviewHooks::SplashCenterX)>1.f||line.x<0||line.z>width)throw std::runtime_error("Wrapped splash tip line is not centered");
                }
                const auto hide=HelpyPreviewHooks::ArtworkHide;
                HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(hide.x+hide.z)*.5f,(hide.y+hide.w)*.5f};
                HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;RenderFrame();RenderFrame();
                if(HelpyPreviewHooks::ArtworkHintVisible||!HelpyDownloads::Current().HintDismissed||Toasts.empty()||Toasts.back().Text.find("Settings > Updates & runtime > Initial assets")==std::string::npos)throw std::runtime_error("Hiding initial-assets prompt must persist and explain Settings access");
                PreviewCapture=output/"splash-artwork-hidden.png";RenderFrame();PreviewCapture.clear();
                Toasts.clear();HelpyPreviewHooks::MouseEnabled=false;
                BrandTexture=savedBrand;BrandAccentTexture=savedAccent;GameBrandTexture=savedGame;
                HelpyPreviewHooks::ForceArtworkHint=false;HelpyPreviewHooks::SplashElapsed.reset();SplashEntered=true;SplashExit={};CurrentPage=Page::Home;
            }
            {
                CurrentPage=Page::Home;RenderFrame();RenderFrame();previewLoading=true;
                auto& loading=LazyCatalog::For(0);const auto saved=loading;loading.Started=true;loading.StartupBrowse=true;loading.Pending=true;loading.RequestedAt=std::chrono::steady_clock::now();loading.Rows=nlohmann::json::array();loading.RowsRevision=++LazyCatalog::RowsClock;loading.HasMore=true;loading.PreparingAlphabetical=true;loading.PopulationStage="discovering-items";loading.PopulationDone=0;
                const auto homeRings=HelpyPreviewHooks::LoadingRings;
                CurrentPage=Page::Home;RenderFrame();PreviewCapture=output/"home-loading.png";RenderFrame();PreviewCapture.clear();
                if(HelpyPreviewHooks::LoadingRings==homeRings)throw std::runtime_error("Home loading fixture failed to draw its centered ring");
                const auto profile=HelpyPreviewHooks::Navigation.at("Profile"),orb=HelpyPreviewHooks::LoadingRect;
                if(std::abs(profile.y-PreviewHomeQuick.y)>1||profile.x<PreviewHomeQuick.z||std::abs((PreviewHomeQuick.x+profile.z)*.5f-PreviewHomeCenter)>2)throw std::runtime_error("Home Profile and Quick settings must share a centered row");
                if(orb.y<std::max(profile.w,PreviewHomeQuick.w)+HelpyImGuiTheme::Current.Y(24))throw std::runtime_error("Home loading orb must sit below the action row with breathing room");
                HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(orb.x+orb.z)*.5f,(orb.y+orb.w)*.5f};for(int i=0;i<4;++i)RenderFrame();
                const auto homeDetails=HelpyPreviewHooks::LoadingDetailsRect;
                if(std::abs((homeDetails.x+homeDetails.z-orb.x-orb.z)*.5f)>2)throw std::runtime_error("Home loading tooltip must be anchored to its ring, not previous navigation");
                PreviewCapture=output/"home-loading-hover.png";RenderFrame();PreviewCapture.clear();HelpyPreviewHooks::MouseEnabled=false;
                const auto bayRings=HelpyPreviewHooks::LoadingRings;
                loading.StartupBrowse=false;loading.PopulationStage="searching-live-items";RenderFrame();
                if(HelpyPreviewHooks::LoadingRings!=bayRings)throw std::runtime_error("Item Bay search drew a loading ring on Home");
                CurrentPage=Page::Items;RenderFrame();PreviewCapture=output/"item-service-loading.png";RenderFrame();PreviewCapture.clear();
                if(HelpyPreviewHooks::LoadingRings==bayRings)throw std::runtime_error("Empty Item Bay failed to draw its centered loading ring");
                if(HelpyPreviewHooks::LoadingRings-bayRings!=2)throw std::runtime_error("Empty Item Bay must show only one loading wheel per frame");
                const auto ring=HelpyPreviewHooks::LoadingRect;const auto detailCount=HelpyPreviewHooks::LoadingDetailsShown;
                HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(ring.x+ring.z)*.5f,(ring.y+ring.w)*.5f};RenderFrame();RenderFrame();
                if(HelpyPreviewHooks::LoadingDetailsShown==detailCount||HelpyPreviewHooks::LoadingDetailsText.find("Stage:")==std::string::npos)throw std::runtime_error("Loading wheel hover must expose stage and work details");
                RenderFrame();RenderFrame();const auto details=HelpyPreviewHooks::LoadingDetailsRect;
                if(std::abs((details.x+details.z-ring.x-ring.z)*.5f)>2)throw std::runtime_error("Item loading tooltip must be anchored to its own ring");
                PreviewCapture=output/"item-service-loading-hover.png";RenderFrame();PreviewCapture.clear();
                HelpyPreviewHooks::MouseEnabled=false;HelpyPreviewHooks::Mouse={-100,-100};
                loading=saved;loading.RowsRevision=++LazyCatalog::RowsClock;previewLoading=false;
            }
            {
                namespace recovery=SaveRecoveryPanel;namespace Hooks=HelpyPreviewHooks;
                recovery::Initialized=true;recovery::Platform="gamepass";recovery::Current={};recovery::Current.Runtime="gamepass";recovery::Current.Stopped=true;
                recovery::Current.WorldRecovery=true;recovery::Current.Status="Synthetic save snapshots; no game saves are read or changed.";
                recovery::Row character;character.Backup.Guid="1234567890ABCDEF1234567890ABCDEF";character.Backup.Hash=std::string(64,'a');character.Backup.Name="Recovery test character";character.Backup.CreatedUtc="2026-10-31T18:20:00Z";character.Backup.LastPlayedUtc="2026-10-31T18:19:59Z";character.Backup.Reasons=nlohmann::json::array({"Automatic","Before cleanup"});
                character.Backup.Mods=nlohmann::json::array({{{"Id","ExampleArmor"},{"Name","Example armor pack"},{"Version","1.2.3"}},{{"Id","ExampleBuildings"},{"Name","Example building pack"},{"Version","2.0"}}});
                recovery::Row world=character;world.World=true;world.Slot="CreativeWorldFixture";world.Backup.Guid=WorldBackups::Key(world.Slot);world.Backup.Name=world.Slot;
                recovery::Current.Rows={character,world};recovery::Selected.clear();recovery::NarrowSection=0;recovery::Status=recovery::Current.Status;CurrentPage=Page::SaveRecovery;
                recovery::Current.WorldRecovery=false;Hooks::RecoveryRows.clear();for(int i=0;i<3;++i)RenderFrame();
                if(Hooks::RecoveryRows.contains(recovery::Key(world)))throw std::runtime_error("Experimental world recovery was visible before being enabled");
                PreviewCapture=output/"save-recovery-default.png";RenderFrame();PreviewCapture.clear();
                recovery::Current.WorldRecovery=true;recovery::Filter=0;
                for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"save-recovery-list.png";RenderFrame();PreviewCapture.clear();
                const auto row=Hooks::RecoveryRows.at(recovery::Key(character));
                if(row.z<=row.x||row.y<0||row.w>height)throw std::runtime_error("Save Recovery row is clipped");
                Hooks::MouseEnabled=true;Hooks::Mouse={(row.x+row.z)*.5f,(row.y+row.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<4;++i)RenderFrame();
                if(recovery::Selected!=recovery::Key(character))throw std::runtime_error("Save Recovery selection failed");
                Hooks::MouseEnabled=true;Hooks::Mouse={-100,-100};for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"save-recovery-details.png";RenderFrame();PreviewCapture.clear();Hooks::MouseEnabled=false;
                RECT recoveryViewport{};GetClientRect(m_hwnd,&recoveryViewport);
                if(Hooks::RecoveryRestore.z<=Hooks::RecoveryRestore.x||Hooks::RecoveryRestore.w>recoveryViewport.bottom)throw std::runtime_error("Save Recovery action is clipped: "+std::to_string(Hooks::RecoveryRestore.x)+","+std::to_string(Hooks::RecoveryRestore.y)+","+std::to_string(Hooks::RecoveryRestore.z)+","+std::to_string(Hooks::RecoveryRestore.w)+" viewport="+std::to_string(recoveryViewport.bottom));
            }
            {
                const auto notificationsLoaded=NotificationsPanel::Loaded;NotificationsPanel::Loaded=true;
                NotificationsPanel::Inbox.Observe("Game Pass build A",{{"example","Example equipment","1.0"}},1);
                NotificationsPanel::Inbox.Observe("Game Pass build B",{{"example","Example equipment","1.1"}},2);
                NotificationsPanel::Inbox.Result("preview-job","example","Example equipment",true,"Items and pictures imported into AppData.",3);
                CurrentPage=Page::Notifications;for(int i=0;i<3;++i)RenderFrame();
                const auto noticeTab=HelpyPreviewHooks::MenuTabs.at("notifications/Updates");
                if(noticeTab.x<0||noticeTab.z>width||noticeTab.y<0||noticeTab.w>height)throw std::runtime_error("Notifications category is outside the viewport");
                const auto read=HelpyPreviewHooks::AuthoringButtons.at("notifications/read-all");
                for(const auto* action:{"notifications/read-all","notifications/refresh","notifications/delete-all"}){const auto rect=HelpyPreviewHooks::AuthoringButtons.at(action);
                    if(rect.x<0||rect.z>width||rect.y<0||rect.w>height||std::abs((rect.z-rect.x)-(read.z-read.x))>1||std::abs((rect.w-rect.y)-(read.w-read.y))>1)throw std::runtime_error("Notification actions must have aligned, equal-sized buttons inside the viewport");}
                PreviewCapture=output/"notifications-updates.png";RenderFrame();PreviewCapture.clear();
                CurrentPage=Page::Home;RenderFrame();
                const auto build=HelpyPreviewHooks::AuthoringButtons.at("Home cache build");
                if(build.x<0||build.z>width||build.y<0||build.w>height)throw std::runtime_error("Home cache action is outside the viewport");
                PreviewCapture=output/"home-cache-updates.png";RenderFrame();PreviewCapture.clear();
                CurrentPage=Page::Notifications;for(int i=0;i<3;++i)RenderFrame();
                const auto versions=NotificationsPanel::Inbox.Versions;const auto game=NotificationsPanel::Inbox.Game;
                const auto clear=HelpyPreviewHooks::AuthoringButtons.at("notifications/delete-all");
                HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(clear.x+clear.z)*.5f,(clear.y+clear.w)*.5f};HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                if(!NotificationsPanel::Inbox.Notices.empty()||NotificationsPanel::Inbox.Unread()||NotificationsPanel::Inbox.Versions!=versions||NotificationsPanel::Inbox.Game!=game)throw std::runtime_error("Delete all must clear notification history while preserving version tracking");
                PreviewCapture=output/"notifications-empty.png";RenderFrame();PreviewCapture.clear();HelpyPreviewHooks::MouseEnabled=false;
                NotificationsPanel::Inbox={};NotificationsPanel::Loaded=notificationsLoaded;
            }
            {
                ModMetadataPanel::Owner="Example equipment";ModMetadataPanel::Origin="Vortex deployment manifest";ModMetadataPanel::Ready=true;ModMetadataPanel::Track=true;
                const std::string draft="ModID=ExampleEquipment\nName=Example equipment\nVersion=\nAuthor=Unknown Author\n\n[Tips]\nTip=Use the new equipment contracts to build your collection.\n";
                std::snprintf(ModMetadataPanel::Text.data(),ModMetadataPanel::Text.size(),"%s",draft.c_str());ModMetadataPanel::Requested=true;
                for(int i=0;i<4;++i)RenderFrame();const auto editor=HelpyPreviewHooks::MetadataEditorBounds;
                if(editor.x<0||editor.z>width||editor.y<0||editor.w>height)throw std::runtime_error("ID.txt editor escaped the viewport");
                PreviewCapture=output/"mods-id-editor.png";RenderFrame();PreviewCapture.clear();ImGui::ClosePopupsOverWindow(nullptr,false);ModMetadataPanel::Ready=false;
            }
            {
                ModSaveFilesPanel::Owner="Example mod";ModSaveFilesPanel::Status.clear();ModSaveFilesPanel::Output.clear();
                ModSaveFilesPanel::Current={{"Resolved",nlohmann::json::array({{{"Path","AppData/Local/RSDragonwilds/Saved/SaveGames/Example.sav"},{"Exists",false}}})}};ModSaveFilesPanel::Requested=true;
                for(int i=0;i<4;++i)RenderFrame();const auto* window=ImGui::FindWindowByName("Mod saves");
                if(!window||!window->Active||window->Size.x>width||window->Size.y>height)throw std::runtime_error("Mod save locations popup escaped the viewport");
                PreviewCapture=output/"mods-save-locations.png";RenderFrame();PreviewCapture.clear();ImGui::ClosePopupsOverWindow(nullptr,false);ModSaveFilesPanel::Current={};
            }
            const std::array pairs{std::pair{Page::Home,"home"},std::pair{Page::Items,"item-service"},std::pair{Page::SaveRecovery,"save-recovery"},std::pair{Page::Creation,"transmog-creation"},std::pair{Page::Recipes,"recipes"},std::pair{Page::Spawns,"spawns"},std::pair{Page::Map,"map"},std::pair{Page::Tools,"tools"},std::pair{Page::Authoring,"authoring-inactive"},std::pair{Page::Settings,"settings"},std::pair{Page::LiveLog,"live-log"}};
            {
                CurrentPage=Page::Settings;PreviewBackgroundsTab=true;HelpyBackgrounds::DraftReady=true;HelpyBackgrounds::Selection="RuneSchema.png";HelpyBackgrounds::SettingsVisible=true;
                for(int i=0;i<120&&!HelpyBackgrounds::Find("RuneSchema.png");++i){RenderFrame();Sleep(5);}
                if(!HelpyBackgrounds::Find("RuneSchema.png"))throw std::runtime_error("Bundled background preview did not decode asynchronously");
                if(std::find(HelpyBackgrounds::Files.begin(),HelpyBackgrounds::Files.end(),"Dragonwilds.png")==HelpyBackgrounds::Files.end())throw std::runtime_error("Background choices did not include both bundled pictures");
                RenderFrame();const auto picture=HelpyPreviewHooks::BackgroundPicture;
                if(picture.z<=picture.x||picture.w<=picture.y)throw std::runtime_error("Background settings did not show the actual picture");
                const auto uploads=HelpyBackgrounds::Uploads;for(int i=0;i<4;++i)RenderFrame();
                if(uploads!=HelpyBackgrounds::Uploads)throw std::runtime_error("Unchanged backgrounds must not upload repeatedly");
                HelpyBackgrounds::Preview=true;HelpyBackgrounds::DraftStrength=.2f;
                PreviewCapture=output/"background-settings.png";RenderFrame();PreviewCapture.clear();
                BYTE pictureOpacity=0;DWORD pictureFlags=0;COLORREF pictureKey=0;
                const bool pictureOpaque=m_composition.Active()?m_composition.AppliedOpacity()==1.f:GetLayeredWindowAttributes(m_hwnd,&pictureKey,&pictureOpacity,&pictureFlags)&&pictureOpacity==255;
                if(!pictureOpaque||!HelpyBackgrounds::Opaque())throw std::runtime_error("A picture background must block underlying native windows");
                if(!HelpyPreviewHooks::BackgroundDraws||!HelpyImGuiTheme::Current.backgroundFile.empty())throw std::runtime_error("Background preview must draw without saving the draft");
                CurrentPage=Page::Home;PreviewCapture=output/"background-home.png";RenderFrame();PreviewCapture.clear();
                if(!HelpyPreviewHooks::BackgroundDraws)throw std::runtime_error("Home must use the same preview background");
                HelpyBackgrounds::Preview=false;HelpyBackgrounds::DraftStrength=.12f;PreviewBackgroundsTab=false;RenderFrame();
                BYTE glassOpacity=0;DWORD glassFlags=0;COLORREF glassKey=0;
                const float expectedOpacity=std::clamp(HelpyImGuiTheme::Current.windowOpacity,.6f,1.f);const bool glassTransparent=m_composition.Active()?std::abs(m_composition.AppliedOpacity()-expectedOpacity)<.001f:GetLayeredWindowAttributes(m_hwnd,&glassKey,&glassOpacity,&glassFlags)&&glassOpacity==static_cast<BYTE>(expectedOpacity*255);
                if(!glassTransparent||HelpyBackgrounds::Opaque())throw std::runtime_error("Clear glass must restore configured native transparency");
            }
            {const auto previous=CurrentPage;CurrentPage=Page::Items;HelpyPreviewHooks::PageTransitionElapsed=.04;
                PreviewCapture=output/"page-transition.png";RenderFrame();PreviewCapture.clear();
                if(HelpyPreviewHooks::PageTransitionAlpha<.8f||HelpyPreviewHooks::PageTransitionAlpha>.95f)throw std::runtime_error("Page transition must fade only the content at a bounded elapsed time");
                HelpyPreviewHooks::PageTransitionElapsed.reset();RenderFrame();
                if(HelpyPreviewHooks::PageTransitionAlpha!=1.f)throw std::runtime_error("Settled pages must restore full opacity");CurrentPage=previous;
            }
            for(const auto& [page,name]:pairs){CurrentPage=page;for(int i=0;i<4;++i)RenderFrame();
                if(page==Page::Items){const auto button=HelpyPreviewHooks::BaySendToCart;
                    RECT viewport{};GetClientRect(m_hwnd,&viewport);
                    if(button.z<=button.x||button.x<0||button.y<0||button.z>viewport.right||button.w>viewport.bottom)throw std::runtime_error("Item Bay Send to cart control is missing or clipped");}
                if(page==Page::Tools){const auto button=HelpyPreviewHooks::AuthorToolsDownload;
                    if(button.z<=button.x||button.x<0||button.y<0||button.z>width||button.w>height)throw std::runtime_error("Authoring-tools download control is missing or clipped");}
                PreviewCapture=output/(std::string(name)+".png");RenderFrame();PreviewCapture.clear();}
            {
                StructuredDiagnostic::Record record;
                record.EventId="preview-e1";record.SessionId="preview";record.Timestamp="2026-10-23T12:30:00.000Z";
                record.Code="RS-ASSET-001";record.Source="AssetLoader";record.Severity="Error";record.Outcome="Failed";
                record.Title="Fixture asset unavailable";record.Message="Synthetic diagnostic; no game action was attempted.";
                record.Context={{"ModId","ExampleMod"},{"File","assets/example.jsonc"},{"Target","/Game/Mods/Example/Item"},{"Phase","Resolution"}};
                record.Cause={{"Status","Unknown"}};
                const auto id=DiagnosticStore.AcceptStructured(record);
                if(!id)throw std::runtime_error("Structured preview diagnostic was rejected");
                DiagnosticStore.Accept(LiveLog::Parse("[RuneSchema] [warning] [WEARABLE-BRIDGE][NOT-ENROLLED] Example cape"));
                CurrentPage=Page::LiveLog;
                DiagnosticsPanel::Current=DiagnosticsPanel::View::Overview;DiagnosticsPanel::RequestedTab=0;
                for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"diagnostics-overview.png";RenderFrame();PreviewCapture.clear();
                {
                    ImGuiWindow* metric=nullptr;
                    for(auto* window:ImGui::GetCurrentContext()->Windows)if(window->Active&&std::string_view(window->Name).find("##metric")!=std::string_view::npos){metric=window;break;}
                    if(!metric)throw std::runtime_error("Diagnostics metric card missing");
                    const auto oldMouse=HelpyPreviewHooks::Mouse;const bool oldEnabled=HelpyPreviewHooks::MouseEnabled;
                    HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={metric->Pos.x+metric->Size.x*.5f,metric->Pos.y+metric->Size.y*.5f};
                    for(int i=0;i<3;++i)RenderFrame();
                    ImGuiWindow* tooltip=nullptr;for(auto* window:ImGui::GetCurrentContext()->Windows)if(window->Active&&(window->Flags&ImGuiWindowFlags_Tooltip))tooltip=window;
                    if(!tooltip||tooltip->Pos.y<HelpyPreviewHooks::Mouse.y+HelpyImGuiTheme::Current.Y(12.f)-1.f)throw std::runtime_error("Metric tooltip must follow the pointer with a gap");
                    PreviewCapture=output/"diagnostics-metric-hover.png";RenderFrame();PreviewCapture.clear();
                    HelpyPreviewHooks::Mouse=oldMouse;HelpyPreviewHooks::MouseEnabled=oldEnabled;
                }
                DiagnosticsPanel::Current=DiagnosticsPanel::View::Issues;DiagnosticsPanel::RequestedTab=1;DiagnosticsPanel::SelectedGroup=id;
                for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"diagnostics-issue.png";RenderFrame();PreviewCapture.clear();
                DiagnosticsPanel::RequestReport(DiagnosticStore,DiagnosticsPanel::ExportKind::Issue,id);
                for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"diagnostics-report-review.png";RenderFrame();PreviewCapture.clear();
                ImGui::ClosePopupsOverWindow(nullptr,false);DiagnosticsPanel::Current=DiagnosticsPanel::View::LiveLog;DiagnosticsPanel::RequestedTab=2;
                for(int i=0;i<3;++i)RenderFrame();
                LiveLogPanel::PreviewOptions=true;for(int i=0;i<3;++i)RenderFrame();
                PreviewCapture=output/"diagnostics-crash-capture.png";RenderFrame();PreviewCapture.clear();
                LiveLogPanel::PreviewOptions=false;ImGui::ClosePopupsOverWindow(nullptr,false);
            }
            {
                using namespace ModsPanel;
                auto& modTheme=HelpyImGuiTheme::Current;const bool wasCompact=modTheme.modsCompact;modTheme.modsCompact=false;
                const auto oldSnapshot=Snapshot,oldRows=Rows;const auto oldStatus=Status;const auto oldHealth=Health;const auto oldRevision=HealthRevision;const bool oldDirty=Dirty;
                Rows=nlohmann::json::array();for(const auto* owner:{"Dye_Quests","Flintlocks","RSDWSpears"})Rows.push_back({{"Name",owner},{"Folder",(HostServices::ModDirectory()/"mods"/owner).string()},{"Enabled",true},{"Present",true},{"Metadata",{{"version","1.0"},{"description","Synthetic mod-manager layout fixture"}}},{"Loaders",nlohmann::json::array({"RuneSchema","Unreal PAK"})},{"HasCache",true}});
                Snapshot={{"Ok",true},{"OrderEnabled",true},{"ExpectedExists",false},{"ExpectedContents",""},{"Rows",Rows}};Status.clear();PreviewChecked=true;
                Health.clear();Health["Flintlocks"].Warnings=1;Health["RSDWSpears"].Errors=1;HealthRevision=LiveLogPanel::Streams[0].History.Revision+LiveLogPanel::Streams[2].History.Revision;
                CurrentPage=Page::Mods;for(int i=0;i<400;++i){RenderFrame();Sleep(5);if(PreviewNativeBadges==3&&PreviewArtCards==3)break;}
                if(PreviewPlacards!=3||PreviewNativeBadges!=3||PreviewArtCards!=3)throw std::runtime_error("Mod placards must show their three native health glyphs and mod artwork. Placards: "+std::to_string(PreviewPlacards)+"; glyphs: "+std::to_string(PreviewNativeBadges)+"; artwork: "+std::to_string(PreviewArtCards));
                PreviewCapture=output/"mods-placards.png";RenderFrame();PreviewCapture.clear();
                {namespace H=HelpyPreviewHooks;const auto title=H::ModTitles.at("Dye_Quests");H::MouseEnabled=true;H::Mouse={(title.x+title.z)*.5f,(title.y+title.w)*.5f};
                    RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;RenderFrame();
                    if(!ModLicensePanel::Selected(Rows.at(0)))throw std::runtime_error("Mod card activation did not select its license owner");
                    PreviewCapture=output/"mods-selected.png";RenderFrame();PreviewCapture.clear();
                    H::RightDown=true;RenderFrame();H::RightDown=false;for(int i=0;i<3;++i)RenderFrame();
                    const auto menu=H::ModDetailsMenu;H::Mouse={(menu.x+menu.z)*.5f,(menu.y+menu.w)*.5f};RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;for(int i=0;i<5;++i)RenderFrame();
                    const auto details=H::ModDetailsWindow;if(details.z-details.x<300||details.x<0||details.z>width||details.y<0||details.w>height)throw std::runtime_error("Mod details submenu must retain a readable width and fit the viewport");
                    PreviewCapture=output/"mods-details.png";RenderFrame();PreviewCapture.clear();ImGui::ClosePopupsOverWindow(nullptr,false);H::MouseEnabled=false;H::Mouse={-100,-100};RenderFrame();}
                {
                    namespace A=AchievementsPanel;
                    namespace H=HelpyPreviewHooks;
                    const auto fixture=output/"mods-achievement-fixture"/"Dye_Quests";
                    ConfigFiles::Write(fixture/"cache"/"achievements.json", R"({"format":1,"achievements":[
                        {"id":"first","title":"First dye","description":"Dye a piece of gear.","points":10,"conditions":[{"event":"death"}]},
                        {"id":"master","title":"Master dyer","description":"Dye ten pieces of gear.","points":30,"conditions":[{"event":"death","count":10}]},
                        {"id":"secret","title":"Secret recipe","points":30,"hidden":true,"conditions":[{"event":"death","count":100}]}
                    ]})");
                    const auto original=Rows[0];
                    Rows[0]["Folder"]=fixture.string();
                    Rows[0]["Enabled"]=false;
                    const auto oldProgress=HelpyAchievements::Progress;
                    const bool oldLoaded=HelpyAchievements::ProgressLoaded;
                    HelpyAchievements::Progress.Entries={
                        {"mods/dye_quests|first",{{},1700000000,8,"First dye","mods/dye_quests","Dye Quests"}},
                        {"mods/dye_quests|retired",{{},101,80,"Retired reward","mods/dye_quests","Dye Quests"}},
                        {"mods/other|first",{{},102,100,"Other mod reward","mods/other","Other"}}
                    };
                    HelpyAchievements::ProgressLoaded=true;
                    H::MouseEnabled=true;
                    for(const bool compact:{false,true}){
                        modTheme.modsCompact=compact;
                        for(int frame=0;frame<3;++frame)RenderFrame();
                        const auto title=H::ModTitles.at("Dye_Quests");
                        H::Mouse={title.x+std::min(24.f,(title.z-title.x)*.5f),(title.y+title.w)*.5f};
                        H::ModAchievementsAction={};A::PreviewModBounds={};
                        A::PreviewUnlocked=A::PreviewLocked=A::PreviewHidden=0;
                        RenderFrame();H::RightDown=true;RenderFrame();H::RightDown=false;
                        // A popup can flip above the cursor when its measured height exceeds the viewport.
                        for(int frame=0;frame<3;++frame)RenderFrame();
                        const auto action=H::ModAchievementsAction;
                        if(action.z<=action.x||action.w<=action.y)throw std::runtime_error("View achievements was missing from the mod context menu");
                        H::Mouse={(action.x+action.z)*.5f,(action.y+action.w)*.5f};
                        RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;RenderFrame();
                        for(int frame=0;frame<120&&A::PreviewLocked==0;++frame){Sleep(2);RenderFrame();}
                        const auto rect=A::PreviewModBounds;
                        if(A::PreviewBadgeValues!=std::vector<int>{188,8,80,30,-1})
                            throw std::runtime_error("Achievement placards must show the player total, stored rewards, locked value, and hidden badge");
                        if(A::PreviewUnlocked!=2||A::PreviewLocked!=2||A::PreviewHidden!=1||rect.x<0||rect.y<0||rect.z>width||rect.w>height){
                            PreviewCapture=output/"mods-achievements-failure.png";RenderFrame();PreviewCapture.clear();
                            throw std::runtime_error(std::format("Mod achievements preview (compact={}): earned={}, locked={}, hidden={}, bounds=({}, {}, {}, {}), viewport={}x{}",
                                compact,A::PreviewUnlocked,A::PreviewLocked,A::PreviewHidden,rect.x,rect.y,rect.z,rect.w,width,height));
                        }
                        if(!compact){
                            const auto hover=[&](const ImVec4& row,const std::string& expected){
                                H::Mouse={row.x+std::min(12.f,(row.z-row.x)*.5f),(row.y+row.w)*.5f};
                                for(int frame=0;frame<150&&A::PreviewTooltip!=expected;++frame){Sleep(3);RenderFrame();}
                                if(A::PreviewTooltip!=expected)throw std::runtime_error("Achievement hover showed the wrong unlock details");
                            };
                            hover(A::PreviewEarnedRow,A::Date(1700000000,"%Y-%m-%d %H:%M"));
                            hover(A::PreviewHiddenRow,"hidden");
                            hover(A::PreviewLockedRow,"master");
                            PreviewCapture=output/"mods-achievements.png";RenderFrame();PreviewCapture.clear();
                        }
                        ImGui::ClosePopupsOverWindow(nullptr,false);H::Mouse={-100,-100};RenderFrame();
                    }
                    const auto other=Rows[1];
                    const auto otherFolder=fixture.parent_path()/"Flintlocks";
                    ConfigFiles::Write(otherFolder/"cache"/"achievements.json",R"({"format":1,"achievements":[
                        {"id":"practice","title":"Target practice","points":100,"conditions":[{"event":"kill"}]}
                    ]})");
                    Rows[1]["Folder"]=otherFolder.string();
                    modTheme.modsCompact=false;RenderFrame();
                    const auto all=H::ModAchievementsAll;
                    H::Mouse={(all.x+all.z)*.5f,(all.y+all.w)*.5f};
                    A::PreviewUnlocked=A::PreviewLocked=A::PreviewHidden=0;
                    RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;RenderFrame();
                    for(int frame=0;frame<120&&A::PreviewLocked<3;++frame){Sleep(2);RenderFrame();}
                    if(!A::ModOwner.empty()||A::PreviewUnlocked!=2||A::PreviewLocked!=3||A::PreviewHidden!=1)
                        throw std::runtime_error("View All Achievements did not show exactly the installed enrolled mods");
                    PreviewCapture=output/"mods-achievements-all.png";RenderFrame();PreviewCapture.clear();
                    ImGui::ClosePopupsOverWindow(nullptr,false);
                    H::MouseEnabled=false;H::Mouse={-100,-100};Rows[0]=original;Rows[1]=other;
                    HelpyAchievements::Progress=oldProgress;HelpyAchievements::ProgressLoaded=oldLoaded;
                    RenderFrame();
                }
                ModLicensePanel::Requested=false;ModLicensePanel::Data={{{"LICENSE.txt","SYNTHETIC LICENSE PREVIEW\n\nThis notice is an automated layout fixture. It does not grant permissions for any installed mod.\n\nThe license viewer preserves each bundled notice separately and provides a copy action."},{"conditions.license","Synthetic additional conditions"}}, {}};
                Tab=3;for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"mods-license.png";RenderFrame();PreviewCapture.clear();Tab=0;RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{1,2,3})throw std::runtime_error("Enabled mods must have consecutive load-order numbers");
                Rows[1]["Enabled"]=false;for(int i=0;i<3;++i)RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{1,0,2}||PreviewBadgeTints[1]!=IM_COL32(0,0,0,255))throw std::runtime_error("Disabled mods must have a black unnumbered badge and not consume load order");
                PreviewCapture=output/"mods-disabled.png";RenderFrame();PreviewCapture.clear();
                std::strcpy(Search,"RSDWSpears");RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{2})throw std::runtime_error("Filtering mods must preserve their full-list active load-order number");
                Search[0]=0;auto inactive=Rows[1];Rows.erase(Rows.begin()+1);Rows.insert(Rows.begin(),std::move(inactive));RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{0,1,2})throw std::runtime_error("Reordering a disabled mod must not renumber enabled entries");
                Rows[0]["Enabled"]=true;RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{1,2,3}||PreviewBadgeTints[0]!=IM_COL32_WHITE)throw std::runtime_error("Re-enabling a mod must restore its numbered health badge");
                Rows[0]["Present"]=false;RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{0,1,2})throw std::runtime_error("Missing mod folders must not consume load-order numbers");
                for(auto& row:Rows)row["Enabled"]=false;RenderFrame();
                if(PreviewBadgeOrders!=std::vector<size_t>{0,0,0})throw std::runtime_error("An entirely disabled list must not display load-order numbers");
                const auto missingName=Rows[0].at("Name").get<std::string>();
                if(RemoveMissing(Rows[1].at("Name").get<std::string>())!=0||RemoveMissing(missingName)!=1||!Dirty||Rows.size()!=2)
                    throw std::runtime_error("Missing-entry removal must preserve installed rows and stage the order change");
                Rows.push_back({{"Name","Missing one"},{"Present",false}});Rows.push_back({{"Name","Missing two"},{"Present",false}});
                if(RemoveMissing()!=2||Rows.size()!=2)throw std::runtime_error("Missing-list cleanup must remove only absent folders");
                modTheme.modsCompact=true;for(int i=0;i<3;++i)RenderFrame();
                if(PreviewPlacards!=0||PreviewBadgeOrders.size()!=2)throw std::runtime_error("Compact view must render the RuneSchema rows as a table");
                PreviewCapture=output/"mods-compact.png";RenderFrame();PreviewCapture.clear();modTheme.modsCompact=wasCompact;
                Snapshot=oldSnapshot;Rows=oldRows;Status=oldStatus;Health=oldHealth;HealthRevision=oldRevision;Dirty=oldDirty;PreviewChecked=false;
            }
            {
                CurrentPage=Page::Items;auto& state=LazyCatalog::For(0);const auto saved=state;
                if(state.Rows.empty()){state.Rows=nlohmann::json::array({{{"Path","/Preview/Items/IronOre.IronOre"},{"Name","Iron ore (sample)"},{"Category","Resources"}}});state.RowsRevision=++LazyCatalog::RowsClock;}
                state.Started=true;state.Pending=true;state.RequestedAt=std::chrono::steady_clock::now();state.PopulationStage="items-ready";state.CheckingChanges=false;
                for(int i=0;i<3;++i)RenderFrame();const auto steady=HelpyPreviewHooks::Browser;const auto page=ItemGridPicker::Bay.Picker.PageIndex;
                state.PopulationStage="cached-items-verifying";state.CheckingChanges=true;
                for(int i=0;i<3;++i)RenderFrame();const auto busy=HelpyPreviewHooks::Browser;
                if(std::abs(steady.x-busy.x)>1||std::abs(steady.y-busy.y)>1||std::abs(steady.z-busy.z)>1||std::abs(steady.w-busy.w)>1||page!=ItemGridPicker::Bay.Picker.PageIndex)
                    throw std::runtime_error("Background item revalidation moved or resized the grid/page");
                PreviewCapture=output/"item-service-background-check.png";RenderFrame();PreviewCapture.clear();
                const auto searchCatalog=state;const auto searchPicker=ItemGridPicker::Bay.Picker;
                state.Pending=false;state.HasMore=false;state.PreparingAlphabetical=false;
                RenderFrame();const auto search=HelpyPreviewHooks::ItemSearchButton;
                const auto emptyBefore=HelpyPreviewHooks::ItemEmptyNotices;
                auto& searchIo=ImGui::GetIO();searchIo.AddMousePosEvent((search.x+search.z)/2,(search.y+search.w)/2);
                searchIo.AddMouseButtonEvent(0,true);RenderFrame();searchIo.AddMouseButtonEvent(0,false);RenderFrame();
                if(HelpyPreviewHooks::ItemEmptyNotices!=emptyBefore)throw std::runtime_error("Submitting an item search flashed a terminal no-results notice before rebuilding matches: rows="+std::to_string(state.Rows.size())+" rowRevision="+std::to_string(state.RowsRevision)+" bayRevision="+std::to_string(ItemGridPicker::Bay.Revision)+" matchRevision="+std::to_string(ItemGridPicker::Bay.Picker.CatalogRevision)+" error="+state.LastError);
                state=searchCatalog;state.RowsRevision=++LazyCatalog::RowsClock;ItemGridPicker::Bay.Picker=searchPicker;
                const auto modifiedBefore=HelpyPreviewHooks::ModifiedItemBadges;
                state.Rows=nlohmann::json::array({{{"Path","/Game/Preview/PatchedTea.PatchedTea"},{"Name","Tea Leaves (patched native sample)"},{"Category","Resources"},{"SourceKind","vanilla"},{"ModifiedByRuneSchema",true},{"ModifiedBy","PreviewTeaTweaks"}}});
                state.RowsRevision=++LazyCatalog::RowsClock;
                ItemGridPicker::Bay.Picker.CatalogRevision=0;
                for(int i=0;i<3;++i)RenderFrame();
                if(HelpyPreviewHooks::ModifiedItemBadges==modifiedBefore)throw std::runtime_error("Patched native item did not show its separate bottom-left edit indicator");
                PreviewCapture=output/"item-service-patched-native.png";RenderFrame();PreviewCapture.clear();state=saved;state.RowsRevision=++LazyCatalog::RowsClock;ItemGridPicker::Bay.Picker.CatalogRevision=0;
            }
            {const auto accent=HelpyImGuiTheme::Current.accent;CurrentPage=Page::Home;HelpyImGuiTheme::Current.accent={.12f,.5f,1.f,.3f};
                for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"home-blue.png";RenderFrame();PreviewCapture.clear();
                HelpyImGuiTheme::Current.accent={1.f,.35f,.25f,1.f};PreviewCapture=output/"home-coral.png";RenderFrame();PreviewCapture.clear();
                HelpyImGuiTheme::Current.accent=accent;CurrentPage=Page::LiveLog;}
            LiveLogPanel::PreviewUE4SS=true;for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"live-log-ue4ss.png";RenderFrame();PreviewCapture.clear();LiveLogPanel::PreviewUE4SS=false;
            for(const int stream:{2,3}){LiveLogPanel::PreviewStream=stream;for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/(stream==2?"live-log-game.png":"live-log-eos.png");RenderFrame();PreviewCapture.clear();}LiveLogPanel::PreviewStream=-1;
            const auto previousEnvironment=HelpyEnvironment::Current;HelpyEnvironment::Current=HelpyEnvironment::Kind::Dedicated;
            DedicatedServerPanel::Preview=true;DedicatedServerPanel::Initialized=true;DedicatedServerPanel::File=L"Preview only/RSDragonwilds/Saved/Config/WindowsServer/DedicatedServer.ini";
            DedicatedServerPanel::Draft.emplace("[/Script/Dominion.DedicatedServerSettings]\r\nOwnerId=example-account-id\r\nServerName=Example RuneSchema server\r\nAdminPassword=preview-not-a-real-password\r\nDefaultWorldName=ExampleWorld\r\nWorldPassword=\r\nKnownPlayerList=(UserId=fixture,LastAdminPassword=must-stay-redacted)\r\n");
            CurrentPage=Page::DedicatedServer;for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"dedicated-server.png";RenderFrame();PreviewCapture.clear();HelpyEnvironment::Current=previousEnvironment;
            {
                namespace P=ServerPlayersPanel;namespace H=HelpyPreviewHooks;
                const bool serverTools=HelpyImGuiTheme::Current.workspaces.ServerTools;HelpyImGuiTheme::Current.workspaces.ServerTools=true;
                const auto submit=SpawnToolRequests::RemoteSubmit;const auto completed=SpawnToolRequests::RemoteCompleted;
                nlohmann::json submitted;unsigned calls=0;bool delivered=false;const auto guid=std::string(32,'B');
                P::Generation=SpawnToolRequests::CurrentGeneration();P::Attempted=true;P::Pending=0;P::Received=std::chrono::steady_clock::now();
                P::Snapshot={{"Kind","RuneSchemaServerControl1"},{"WorldToken","10:20"},{"CanManage",false},{"Reason",""},{"Players",nlohmann::json::array({
                    {{"Name","World owner"},{"Guid",std::string(32,'A')},{"TargetToken","11:21"},{"Owner",true},{"RoleStatus",PlayerStatus::Describe(142,{1,2,4,8,128},false)}},
                    {{"Name","Example player"},{"Guid",guid},{"TargetToken","12:22"},{"Owner",false},{"RoleStatus",PlayerStatus::Describe(14,{1,2,4,8,128},false)}}})}};
                SpawnToolRequests::RemoteSubmit=[&](nlohmann::json value){if(value.value("Action",std::string{})!="NativeServerAdmin")return submit?submit(std::move(value)):false;submitted=std::move(value);++calls;return true;};
                SpawnToolRequests::RemoteCompleted=[&](uint64_t id,nlohmann::json& value){if(!submitted.empty()&&!delivered&&id==submitted.at("_RequestId")){delivered=true;auto snapshot=P::Snapshot;snapshot["Players"][1]["RoleStatus"]=PlayerStatus::Describe(15,{1,2,4,8,128},false);value={{"Status","Native role change confirmed."},{"ServerControl",snapshot}};return true;}return completed&&completed(id,value);};
                P::Tab=1;ServerControlPanel::Category=1;CurrentPage=Page::DedicatedServer;for(int i=0;i<24;++i)RenderFrame();
                const auto click=[&](ImVec4 rect){H::MouseEnabled=true;H::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};H::MouseDown=false;RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();};
                click(H::AuthoringButtons.at("server-admin-"+guid));if(calls)throw std::runtime_error("A non-owner could submit an admin change");
                P::Snapshot["CanManage"]=true;P::Received=std::chrono::steady_clock::now();RenderFrame();click(H::AuthoringButtons.at("server-admin-"+guid));
                if(calls)throw std::runtime_error("Admin action bypassed confirmation");
                click(H::AuthoringButtons.at("server-admin-confirm"));
                if(calls!=1||submitted.at("Operation")!="Grant"||submitted.at("PlayerGuid")!=guid||submitted.at("WorldToken")!="10:20"||P::Pending||P::Snapshot["Players"][1]["RoleStatus"]["Role"]!="admin")throw std::runtime_error("Admin confirmation or verified role receipt failed");
                PreviewCapture=output/"server-players.png";RenderFrame();PreviewCapture.clear();
                P::Tab=0;P::Snapshot["Players"].erase(0);P::Snapshot["CanManage"]=false;P::Snapshot["CanAuthorize"]=true;P::Snapshot["AutoAuthorize"]=false;
                P::Snapshot["Players"][0]["PlatformAccountName"]="Example account";P::Snapshot["Players"][0]["Platform"]="Game Pass";P::Snapshot["Players"][0]["PlayerId"]=42;
                SpawnToolRequests::RemoteCompleted=[&](uint64_t id,nlohmann::json& value){if(!submitted.empty()&&!delivered&&id==submitted.at("_RequestId")){delivered=true;auto snapshot=P::Snapshot;
                    const auto operation=submitted.at("Operation").get<std::string>();
                    if(operation=="AutoAuthorize")snapshot["AutoAuthorize"]=submitted.at("Enabled");
                    snapshot["Players"][0]["Authorized"]=operation!="Unauthorize";
                    value={{"Status","RuneSchema access saved and active."},{"ServerControl",snapshot}};return true;}return false;};
                for(const auto& operation:std::array{"Authorize","Unauthorize","AuthorizeAll","AutoAuthorize"}){
                    submitted=nlohmann::json::object();delivered=false;P::Received=std::chrono::steady_clock::now();RenderFrame();
                    const auto before=calls;const std::string key=operation==std::string_view("AuthorizeAll")?"server-authorize-all":operation==std::string_view("AutoAuthorize")?"server-authorize-automatic":"server-authorize-"+guid;
                    click(H::AuthoringButtons.at(key));
                    if(calls!=before+1||submitted.at("Operation")!=operation||submitted.at("WorldToken")!="10:20"||P::Pending)throw std::runtime_error(std::string("Server Helpy authorization control or receipt failed: ")+operation);
                    if(operation==std::string_view("AutoAuthorize")&&submitted.at("Enabled")!=true)throw std::runtime_error("Automatic authorization toggle did not enable");
                }
                PreviewCapture=output/"server-player-authorization.png";RenderFrame();PreviewCapture.clear();
                P::Tab=0;
                H::MouseEnabled=false;P::Snapshot=nlohmann::json::object();P::Target=nlohmann::json::object();P::Attempted=false;P::Status.clear();ServerControlPanel::Category=0;SpawnToolRequests::RemoteSubmit=submit;SpawnToolRequests::RemoteCompleted=completed;HelpyImGuiTheme::Current.workspaces.ServerTools=serverTools;
            }
            CurrentPage=Page::Settings;PreviewUpdatesTab=true;for(int i=0;i<4;++i)RenderFrame();
            PreviewCapture=output/"updates-runtime.png";RenderFrame();PreviewCapture.clear();PreviewUpdatesTab=false;
            SettingsCategory=0;for(int i=0;i<3;++i)RenderFrame();
            PreviewCapture=output/"settings-panels.png";RenderFrame();PreviewCapture.clear();
            {
                namespace Hooks=HelpyPreviewHooks;
                const bool savedOverlay=HelpyImGuiTheme::Current.gameOverlay;
                const auto draft=RuneSchemaSettingsPanel::Draft;
                const auto click=[&](ImVec4 rect){
                    if(rect.z<=rect.x||rect.w<=rect.y||rect.x<0||rect.y<0||rect.z>width||rect.w>height)throw std::runtime_error("Settings navigation control is clipped");
                    Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};
                    Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                };
                HelpyImGuiTheme::Current.gameOverlay=false;RenderFrame();
                if(!Hooks::OverlayOpacityDisabled)throw std::runtime_error("Regular window mode must disable overlay-only settings");
                click(Hooks::OverlayToggle);
                if(!HelpyImGuiTheme::Current.gameOverlay||Hooks::OverlayOpacityDisabled)throw std::runtime_error("Overlay switch did not enable the overlay controls");
                PreviewCapture=output/"settings-overlay.png";RenderFrame();PreviewCapture.clear();
                click(Hooks::OverlayToggle);
                if(HelpyImGuiTheme::Current.gameOverlay||!Hooks::OverlayOpacityDisabled)throw std::runtime_error("Overlay switch did not restore regular window mode");
                click(Hooks::WelcomeLogo);
                if(SplashEntered||!Hooks::SplashVisible||RuneSchemaSettingsPanel::Draft!=draft)throw std::runtime_error("Logo must return to the splash without discarding settings drafts");
                PreviewCapture=output/"welcome-return.png";RenderFrame();PreviewCapture.clear();
                SplashEntered=true;SplashExit={};CurrentPage=Page::Settings;
                HelpyImGuiTheme::Current.gameOverlay=savedOverlay;HelpyImGuiTheme::SaveCurrent();
                Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};for(int i=0;i<3;++i)RenderFrame();
            }
            {
                namespace Hooks=HelpyPreviewHooks;const auto saved=HelpyImGuiTheme::Current;
                auto& theme=HelpyImGuiTheme::Current;theme.helpyFpsLimit=60;theme.overlaySize=.83f;theme.overlayUiScale=1.2f;theme.overlayOpacity=.97f;
                RuneSchemaSettingsPanel::QuickSection=3;for(int i=0;i<3;++i)RenderFrame();
                const auto rect=Hooks::AuthoringButtons.at("Helpy FPS limit");
                Hooks::MouseEnabled=true;Hooks::Mouse={rect.x+theme.X(110),(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;for(int i=0;i<2;++i)RenderFrame();
                const auto selected=theme.helpyFpsLimit;
                const auto stored=nlohmann::json::parse(ConfigFiles::Read(HelpyImGuiTheme::FilePath()),nullptr,true,true);
                if(selected==60||stored.at("runtime").at("helpyFpsLimit")!=selected)throw std::runtime_error("FPS edit was not saved while the control remained active");
                Hooks::MouseDown=false;RenderFrame();theme=HelpyImGuiTheme::Theme{};HelpyImGuiTheme::Reload(false);
                if(theme.helpyFpsLimit!=selected||std::abs(theme.overlaySize-.83f)>.001f||std::abs(theme.overlayUiScale-1.2f)>.001f||std::abs(theme.overlayOpacity-.97f)>.001f)
                    throw std::runtime_error("Performance and overlay preferences did not survive restart-style reload");
                theme=saved;HelpyImGuiTheme::SaveCurrent();RuneSchemaSettingsPanel::QuickSection=0;Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};RenderFrame();
            }
            {
                RuneSchemaSettingsPanel::Load();
                namespace Hooks=HelpyPreviewHooks;const auto draft=RuneSchemaSettingsPanel::Draft;
                const auto visit=[&](int category,const char* group,const auto& labels){
                    SettingsCategory=category;for(int frame=0;frame<3;++frame)RenderFrame();
                    int index=0;for(const char* label:labels){const auto key=std::string(group)+"/"+label;const auto rect=Hooks::MenuTabs.at(key);
                        if(rect.x<0||rect.y<0||rect.z>width||rect.w>height||rect.z<=rect.x||rect.w<=rect.y)throw std::runtime_error("Settings tab is clipped: "+key);
                        Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int frame=0;frame<3;++frame)RenderFrame();
                        PreviewCapture=output/(std::string(group)+"-"+std::to_string(index++)+".png");RenderFrame();PreviewCapture.clear();
                        if(RuneSchemaSettingsPanel::Draft!=draft)throw std::runtime_error("Switching settings tabs discarded a draft");
                    }
                    Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};
                };
                visit(0,"helpy-settings",std::array{"Display","Startup","Cache","Performance","Saves","HUD"});
                visit(2,"runeschema-settings",std::array{"General","Saves","Content","Network","Advanced"});
                visit(3,"appearance",std::array{"Theme","Layout","Colors","Advanced"});
                visit(4,"diagnostic-settings",std::array{"Alerts","History","Muted","Performance"});
                visit(6,"update-settings",std::array{"Resources","RuneSchema","UE4SS"});
                RuneSchemaSettingsPanel::QuickSection=0;
            }
            {
                namespace Hooks=HelpyPreviewHooks;const auto previous=CurrentPage;const auto key=HelpyFeatureSettings::Key;const bool selectSections=PreviewSelectSections;PreviewSelectSections=false;
                const auto savedGamePid=PluginRuntimeServices::GameProcessId.load(),savedMenuPid=ModMenu2Panel::Pid;const auto savedMenuRemote=RuneSchemaSettingsPanel::Remote;
                PluginRuntimeServices::GameProcessId=GetCurrentProcessId();ModMenu2Panel::Pid=GetCurrentProcessId();RuneSchemaSettingsPanel::Remote={};
                HelpyFeatureSettings::Key=true;ModMenu2Panel::Available=true;ModMenu2Panel::SelectedId="ExampleEditor";ModMenu2Panel::LicenseSelected=false;ModMenu2Panel::Commands.clear();
                ModMenu2Panel::Snapshot={{"Pages",nlohmann::json::array({{{"Id","ExampleEditor"},{"Name","Character editor"},{"Description","Synthetic character-editor settings; no game actions."},{"Values",{{"Enabled",true},{"Shape",.5},{"Style","Short"}}},{"Settings",nlohmann::json::array({{{"type","toggle"},{"key","Enabled"},{"label","Preview changes"},{"default",true}},{{"type","slider"},{"key","Shape"},{"label","Body shape"},{"min",0.},{"max",1.},{"step",.01},{"default",.5}},{{"type","choice"},{"key","Style"},{"label","Hair style"},{"options",{"Short","Long"}},{"default","Short"}}})},{"Helpy",{{"layout","character"},{"tabs",nlohmann::json::array({{{"name","Appearance"},{"keys",{"Enabled","Shape","Style"}}}})}}}}})}};
                auto& editorPage=ModMenu2Panel::Snapshot["Pages"][0];editorPage["Revision"]=1;editorPage["TemplateContext"]="synthetic-character";
                editorPage["Settings"][1]["presentation"]="dial";editorPage["Settings"][2]["presentation"]="radial";
                editorPage["Helpy"]["templates"]={{"id","appearance"},{"version",1},{"keys",{"Enabled","Shape","Style"}},{"contextVariable","ExampleEditor.selectedTarget"}};
                editorPage["Settings"][2]["options"]={"Short","Long","Wavy","Braided","Curled","Shaved"};
                editorPage["Settings"].push_back({{"type","text"},{"key","Tint"},{"label","Skin tint"},{"presentation","color"},{"colorAlpha",false},{"maxLength",7},{"default","#C8A28B"}});
                editorPage["Settings"].push_back({{"type","text"},{"key","Accent"},{"label","Accent color"},{"presentation","color"},{"colorAlpha",true},{"maxLength",9},{"default","#5477AAE0"}});
                editorPage["Values"]["Tint"]="#C8A28B";editorPage["Values"]["Accent"]="#5477AAE0";
                editorPage["Helpy"]["tabs"].push_back({{"name","Colors"},{"keys",{"Tint","Accent"}}});
                editorPage["Helpy"]["templates"]["keys"].push_back("Tint");editorPage["Helpy"]["templates"]["keys"].push_back("Accent");
                CurrentPage=Page::Mods;for(int i=0;i<4;++i)RenderFrame();
                if(Hooks::Navigation.contains("Mod Menu 2"))throw std::runtime_error("Mod Menu 2 still has a separate main-navigation entry");
                const auto clickTab=[&](const char* label){const auto rect=Hooks::WorkspaceTabs.at(label);Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();};
                clickTab("Mod Menu 2");if(CurrentPage!=Page::ModMenu2||HelpyNavigation::Parent(CurrentPage)!=Page::Mods)throw std::runtime_error("Mods tab did not open Mod Menu 2");
                clickTab("Management");if(CurrentPage!=Page::Mods)throw std::runtime_error("Mod Menu 2 did not return to mod management");
                HelpyFeatureSettings::Key=false;RenderFrame();
                if(Hooks::WorkspaceTabs.contains("Mod Menu 2"))throw std::runtime_error("Locked Mod Menu 2 remains in the Mods tabs");
                HelpyFeatureSettings::Key=true;RenderFrame();clickTab("Mod Menu 2");
                Hooks::MouseEnabled=false;Hooks::Mouse={-1000,-1000};RenderFrame();PreviewCapture=output/"mod-menu2-character-editor.png";RenderFrame();PreviewCapture.clear();
                const auto rect=Hooks::MenuTabs.at("mod-menu2-controls/Enabled");if(rect.x<0||rect.y<0||rect.z>width||rect.w>height||rect.z<=rect.x)throw std::runtime_error("Mod Menu 2 control is clipped");
                Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();
                if(ModMenu2Panel::Commands.empty()||ModMenu2Panel::Commands.back().value("Key",std::string{})!="Enabled"||ModMenu2Panel::Commands.back().at("Value")!=false)throw std::runtime_error("Mod Menu 2 toggle did not route to its bridge");
                {
                    const auto inputMode=HelpyImGuiTheme::Current.inputMode;Hooks::MouseEnabled=false;HelpyImGuiTheme::Current.inputMode=2;
                    HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::PlayStation};
                    const auto press=[&](WORD button,int frames=1){HelpyControllerInput::PreviewReading.Pad.wButtons=button;for(int n=0;n<frames;++n)RenderFrame();HelpyControllerInput::PreviewReading.Pad={};RenderFrame();};
                    for(const auto* presentation:{"slider","dial"}){
                        editorPage["Settings"][1]["presentation"]=presentation;ModMenu2Panel::Inputs.erase("ExampleEditor|Shape");ModMenu2Panel::Commands.clear();RenderFrame();RenderFrame();
                        const auto focus=Hooks::ItemFocus.at("mod-menu2/Shape");auto* window=ImGui::FindWindowByID(focus.second);ImGui::ClearActiveID();ImGui::FocusWindow(window);ImGui::SetFocusID(focus.first,window);GImGui->NavInputSource=ImGuiInputSource_Gamepad;ImGui::SetNavCursorVisible(true);
                        const auto controlRect=Hooks::MenuTabs.at("mod-menu2-controls/Shape");window->NavRectRel[0]=ImRect({controlRect.x-window->Pos.x,controlRect.y-window->Pos.y},{controlRect.z-window->Pos.x,controlRect.w-window->Pos.y});ImGui::ScrollToRect(window,ImRect({controlRect.x,controlRect.y},{controlRect.z,controlRect.w}),ImGuiScrollFlags_KeepVisibleEdgeY);
                        press(XINPUT_GAMEPAD_A);if(GImGui->ActiveId!=focus.first){PreviewCapture=output/"controller-mod-menu-focus-failure.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error(std::string("Mod Menu controller activation failed: ")+presentation+" active="+std::to_string(GImGui->ActiveId)+" wanted="+std::to_string(focus.first)+" nav="+std::to_string(GImGui->NavId)+" window="+(GImGui->NavWindow?GImGui->NavWindow->Name:"none"));}press(XINPUT_GAMEPAD_DPAD_RIGHT,24);
                        const auto raised=ModMenu2Panel::Inputs.at("ExampleEditor|Shape").Value.get<double>();if(raised<=.5)throw std::runtime_error(std::string("Controller could not increase Mod Menu ")+presentation);
                        press(XINPUT_GAMEPAD_DPAD_LEFT,12);if(ModMenu2Panel::Inputs.at("ExampleEditor|Shape").Value.get<double>()>=raised)throw std::runtime_error(std::string("Controller could not decrease Mod Menu ")+presentation);
                        press(XINPUT_GAMEPAD_RIGHT_SHOULDER);if(!ImGui::IsAnyItemActive())throw std::runtime_error("Bumper stole an active Mod Menu slider");
                        press(XINPUT_GAMEPAD_A);if(std::none_of(ModMenu2Panel::Commands.begin(),ModMenu2Panel::Commands.end(),[](const auto& command){return command.value("Op",std::string{})=="set"&&command.value("Key",std::string{})=="Shape";}))throw std::runtime_error("Controller Mod Menu edit did not queue its bridge callback");
                    }
                    for(const auto* window:GImGui->Windows)if(window->Active&&(window->Flags&ImGuiWindowFlags_Tooltip)&&window->ContentSize.y<1)throw std::runtime_error("Mod Menu drew an empty tooltip over its controls");
                    PreviewCapture=output/"controller-mod-menu-slider.png";RenderFrame();PreviewCapture.clear();HelpyControllerInput::PreviewReading={};HelpyImGuiTheme::Current.inputMode=inputMode;
                    ModMenu2Panel::Inputs.erase("ExampleEditor|Shape");Hooks::MouseEnabled=true;Hooks::Mouse={-1000,-1000};
                    // Let the automatic rail expansion settle before choosing a pointer target.
                    for(int i=0;i<3;++i)RenderFrame();
                }
                {
                    const auto colorTab=Hooks::MenuTabs.at("editor-groups/Colors");Hooks::MouseEnabled=true;Hooks::Mouse={(colorTab.x+colorTab.z)*.5f,(colorTab.y+colorTab.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                    PreviewCapture=output/"mod-menu2-colors.png";RenderFrame();PreviewCapture.clear();
                    if(!Hooks::MenuTabs.contains("mod-menu2-controls/Tint"))throw std::runtime_error("Pointer did not activate the Colors tab after controller input");
                    ModMenu2Panel::Commands.clear();const auto color=Hooks::MenuTabs.at("mod-menu2-controls/Tint");const ImVec2 channel{color.x+HelpyImGuiTheme::Current.X(18),(color.y+color.w)*.5f};
                    Hooks::Mouse=channel;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::Mouse={channel.x+HelpyImGuiTheme::Current.X(30),channel.y};for(int i=0;i<3;++i)RenderFrame();Hooks::MouseDown=false;for(int i=0;i<4;++i)RenderFrame();
                    if(ModMenu2Panel::Commands.empty()||ModMenu2Panel::Commands.back().value("Key",std::string{})!="Tint"||!ModMenuColor::Valid(ModMenu2Panel::Commands.back().at("Value").get<std::string>(),false))throw std::runtime_error("Color component editing did not queue a validated mod callback");
                    const auto accent=Hooks::MenuTabs.at("mod-menu2-controls/Accent");Hooks::Mouse={accent.z-ImGui::GetFrameHeight()*.5f,(accent.y+accent.w)*.5f};RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                    if(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Color picker did not open inside Helpy");
                    PreviewCapture=output/"mod-menu2-color-picker.png";RenderFrame();PreviewCapture.clear();ImGui::ClosePopupsOverWindow(nullptr,false);ImGui::ClearActiveID();Hooks::Mouse={-1000,-1000};for(int i=0;i<3;++i)RenderFrame();
                    const auto appearance=Hooks::MenuTabs.at("editor-groups/Appearance");Hooks::Mouse={(appearance.x+appearance.z)*.5f,(appearance.y+appearance.w)*.5f};RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();Hooks::Mouse={-1000,-1000};RenderFrame();
                }
                ModMenu2Panel::Commands.clear();auto sharedTemplate=ModMenuTemplates::Export(editorPage,"Shared appearance");sharedTemplate["values"]["Shape"]=.75;
                const auto importButton=Hooks::MenuTabs.at("mod-menu2-template/OpenImport");Hooks::MouseEnabled=true;Hooks::Mouse={(importButton.x+importButton.z)*.5f,(importButton.y+importButton.w)*.5f};RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                if(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Import template did not open the in-app review workflow");
                ModMenuTemplatePanel::Import(editorPage,sharedTemplate.dump());Hooks::Mouse={-1000,-1000};for(int i=0;i<3;++i)RenderFrame();
                if(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Template review did not open");
                PreviewCapture=output/"mod-menu2-template-review.png";RenderFrame();PreviewCapture.clear();
                const auto apply=Hooks::MenuTabs.at("mod-menu2-template/Apply");if(apply.x<0||apply.y<0||apply.z>width||apply.w>height)throw std::runtime_error("Template apply control is clipped");
                Hooks::Mouse={(apply.x+apply.z)*.5f,(apply.y+apply.w)*.5f};Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();
                if(ModMenu2Panel::Commands.empty()||ModMenu2Panel::Commands.back().value("Op",std::string{})!="template_apply"||ModMenu2Panel::Commands.back().at("Values").at("Shape")!=.75)throw std::runtime_error("Reviewed template did not queue exactly its declared values");
                ImGui::ClosePopupsOverWindow(nullptr,false);ModMenuTemplatePanel::Reset();Hooks::Mouse={-1000,-1000};RenderFrame();
                ModMenu2Panel::Commands.clear();const auto license=Hooks::MenuTabs.at("mod-menu2-pages/License"),editor=Hooks::MenuTabs.at("mod-menu2-pages/Character editor");
                if(license.x<0||license.z>width||license.y<editor.w+8||license.w>height||license.z<=license.x)throw std::runtime_error("Mod Menu 2 License footer is clipped or not below the editor navigation");
                Hooks::Mouse={(license.x+license.z)*.5f,(license.y+license.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                if(!ModMenu2Panel::LicenseSelected||ModMenuLicense::Text().empty()||ModMenu2Panel::SelectedId!="ExampleEditor")throw std::runtime_error("License navigation must retain the editor selection and original MIT notice");
                for(const auto& command:ModMenu2Panel::Commands)if(command.value("Op",std::string{})!="page")throw std::runtime_error("Reading the Mod Menu license submitted a mod-setting action");
                PreviewCapture=output/"mod-menu2-license.png";RenderFrame();PreviewCapture.clear();
                ModMenu2Panel::Available=false;ModMenu2Panel::Snapshot=nlohmann::json::object();RenderFrame();
                if(!ModMenu2Panel::LicenseSelected)throw std::runtime_error("Mod Menu license became unavailable without a live bridge");
                PreviewCapture=output/"mod-menu2-license-offline.png";RenderFrame();PreviewCapture.clear();ModMenu2Panel::LicenseSelected=false;
                Hooks::MouseEnabled=false;ModMenu2Panel::Commands.clear();ModMenu2Panel::Available=false;ModMenu2Panel::Snapshot=nlohmann::json::object();ModMenu2Panel::Inputs.clear();HelpyFeatureSettings::Key=key;PreviewSelectSections=selectSections;CurrentPage=previous;
                PluginRuntimeServices::GameProcessId=savedGamePid;ModMenu2Panel::Pid=savedMenuPid;RuneSchemaSettingsPanel::Remote=savedMenuRemote;
            }
            SettingsCategory=1;for(int i=0;i<3;++i)RenderFrame();
            PreviewCapture=output/"settings-server-access.png";RenderFrame();PreviewCapture.clear();SettingsCategory=0;
            {
                const auto previous=CurrentPage;const auto wanted=PreviewWantedTool;
                CurrentPage=Page::Tools;PreviewWantedTool=HelpyNavigation::ToolSection::Repair;
                for(int i=0;i<4;++i)RenderFrame();
                if(!HelpyPreviewHooks::RepairConsole||HelpyPreviewHooks::RepairButton.z<=HelpyPreviewHooks::RepairButton.x)throw std::runtime_error("Repair must expose its button and console offline");
                PreviewCapture=output/"runeschema-repair.png";RenderFrame();PreviewCapture.clear();CurrentPage=previous;PreviewWantedTool=wanted;
            }
            {
                const auto previous=CurrentPage;const auto tool=CurrentTool;const bool selectSections=PreviewSelectSections;PreviewSelectSections=false;
                CurrentPage=Page::Tools;CurrentTool=HelpyNavigation::ToolSection::CacheBuilder;FocusAuthoringTools=true;
                CacheBuilderPanel::PreviewTab=0;for(int i=0;i<4;++i)RenderFrame();
                {const auto progress=HelpyPreviewHooks::MenuTabs.at("cache-builder-progress");if(progress.w-progress.y<HelpyImGuiTheme::Current.Y(140))throw std::runtime_error("Compact cache progress must retain a usable scrollable height");}
                PreviewCapture=output/"cache-builder-installed.png";RenderFrame();PreviewCapture.clear();
                CacheBuilderPanel::PreviewTab=1;for(int i=0;i<4;++i)RenderFrame();
                if(!HelpyPreviewHooks::CacheBuilderCreation)throw std::runtime_error("Creation tab must be reachable independently of the game");
                PreviewCapture=output/"cache-builder-creation.png";RenderFrame();PreviewCapture.clear();
                CacheBuilderPanel::PreviewTab=-1;
                CurrentPage=Page::Mods;CacheBuilderPanel::FocusInstalled({{"Root","C:/RuneSchema"}},{{"Name","Example"},{"Folder","C:/RuneSchema/mods/Example"}});
                for(int i=0;i<4;++i)RenderFrame();
                if(CurrentPage!=Page::Tools||CurrentTool!=HelpyNavigation::ToolSection::CacheBuilder||CacheBuilderPanel::SelectedTab)throw std::runtime_error("Mod context action must focus the installed cache builder");
                {namespace Hooks=HelpyPreviewHooks;const auto rect=Hooks::MenuTabs.at("cache-return");Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();
                    if(CurrentPage!=Page::Mods||CacheReturnPage)throw std::runtime_error("Cache builder back action must restore the originating Mods page");Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};}
                CacheBuilderPanel::Root.clear();CacheBuilderPanel::Folder.clear();CacheBuilderPanel::Owner.clear();CurrentPage=previous;CurrentTool=tool;PreviewSelectSections=selectSections;
            }
            CurrentPage=Page::Items;
            for(const auto kind:{HelpyEnvironment::Kind::Steam,HelpyEnvironment::Kind::Epic,HelpyEnvironment::Kind::SteamEpic,HelpyEnvironment::Kind::GamePass,HelpyEnvironment::Kind::Dedicated,HelpyEnvironment::Kind::Unknown}) {
                HelpyEnvironment::Current=kind;
                RuntimeConnectionPanel::Next={};
                for(int i=0;i<3;++i)RenderFrame();
                const auto badge=HelpyPreviewHooks::RuntimeBadge;
                const auto bar=HelpyPreviewHooks::InformationBar,heading=HelpyPreviewHooks::PageHeading;
                if(badge.x<MainSurfacePosition.x||badge.y<HelpyPreviewHooks::Navigation.at("Home").w||badge.z>bar.x||badge.w>MainSurfacePosition.y+MainSurfaceSize.y
                    ||badge.z-badge.x>HelpyImGuiTheme::Current.X(80)||badge.w-badge.y<HelpyImGuiTheme::Current.Y(32)
                    ||std::abs((badge.x+badge.z-HelpyPreviewHooks::NavigationRail.x-HelpyPreviewHooks::NavigationRail.z)*.5f)>HelpyImGuiTheme::Current.X(2)
                    ||MainSurfacePosition.y+MainSurfaceSize.y-badge.w>HelpyImGuiTheme::Current.Y(48))
                    throw std::runtime_error("Runtime icon must be centered at the bottom of the navigation rail: badge="+std::to_string(badge.x)+","+std::to_string(badge.y)+","+std::to_string(badge.z)+","+std::to_string(badge.w)
                        +" header="+std::to_string(bar.x)+","+std::to_string(bar.y)+","+std::to_string(bar.z)+","+std::to_string(bar.w)
                        +" title="+std::to_string(heading.x)+","+std::to_string(heading.y)+","+std::to_string(heading.z)+","+std::to_string(heading.w));
                const auto source=HelpyPreviewHooks::SourceFilter;
                if(source.x<0||source.z>ImGui::GetIO().DisplaySize.x||source.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Source filter escaped the viewport");
                const char* name=kind==HelpyEnvironment::Kind::Steam?"runtime-steam":kind==HelpyEnvironment::Kind::Epic?"runtime-epic":kind==HelpyEnvironment::Kind::SteamEpic?"runtime-steam-epic":kind==HelpyEnvironment::Kind::GamePass?"runtime-gamepass":kind==HelpyEnvironment::Kind::Dedicated?"runtime-server":"runtime-unknown";
                PreviewCapture=output/(std::string(name)+".png");RenderFrame();PreviewCapture.clear();
                HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(badge.x+badge.z)*.5f,(badge.y+badge.w)*.5f};
                for(int i=0;i<3;++i)RenderFrame();
                if(!HelpyPreviewHooks::RuntimeDetailsVisible)throw std::runtime_error("Hovering the runtime icon did not expose its details");
                PreviewCapture=output/(std::string(name)+"-details.png");RenderFrame();PreviewCapture.clear();
                if(kind==HelpyEnvironment::Kind::Steam){
                    HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                    if(!RuntimeDetailsPanel::Open||RuntimeDetailsPanel::Selected!=RuntimeDetailsPanel::Tab::Runtime)throw std::runtime_error("Runtime icon did not open Runtime details");
                    RuntimeDetailsPanel::Open=false;RenderFrame();RenderFrame();
                }
                HelpyPreviewHooks::MouseEnabled=false;HelpyPreviewHooks::Mouse={20,20};for(int i=0;i<2;++i)RenderFrame();
                CurrentPage=Page::Home;for(int i=0;i<3;++i)RenderFrame();
                if(!PreviewHomeFits)throw std::runtime_error("Home runtime badge must appear once, centered above social links for each platform");
                PreviewCapture=output/(std::string("home-")+name+".png");RenderFrame();PreviewCapture.clear();
                if(kind==HelpyEnvironment::Kind::Steam){
                    const auto homeBadge=HelpyPreviewHooks::RuntimeBadge;
                    HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(homeBadge.x+homeBadge.z)*.5f,(homeBadge.y+homeBadge.w)*.5f};
                    HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                    if(!RuntimeDetailsPanel::Open)throw std::runtime_error("Home runtime badge must still open runtime details");
                    RuntimeDetailsPanel::Open=false;HelpyPreviewHooks::MouseEnabled=false;
                }
                CurrentPage=Page::Items;for(int i=0;i<2;++i)RenderFrame();
            }
            const auto runtimeRole=[&](const char* role){
                auto until=GetTickCount64()+2000;
                while(RuntimeConnectionPanel::Pending.valid()){RenderFrame();Sleep(1);if(GetTickCount64()>until)throw std::runtime_error("Previous runtime observation did not finish");}
                RuntimeConnectionPanel::PreviewRole=role;RuntimeConnectionPanel::Next={};until=GetTickCount64()+2000;
                do{RenderFrame();Sleep(1);if(GetTickCount64()>until)throw std::runtime_error("Fresh runtime role observation timed out");}while(RuntimeConnectionPanel::Read().Role!=role);
                RenderFrame();
            };
            for(const auto kind:{HelpyEnvironment::Kind::Steam,HelpyEnvironment::Kind::GamePass}){
                HelpyEnvironment::Current=kind;runtimeRole("listen-server");
                if(!HelpyPreviewHooks::RuntimeHostOverlay||RuntimeConnectionPanel::Read().Session!="Co-op host")throw std::runtime_error("Co-op host hybrid badge did not follow native network mode");
                PreviewCapture=output/(kind==HelpyEnvironment::Kind::Steam?"runtime-steam-coop-host.png":"runtime-gamepass-coop-host.png");RenderFrame();PreviewCapture.clear();
            }
            runtimeRole("client");if(HelpyPreviewHooks::RuntimeHostOverlay)throw std::runtime_error("Client must not retain the host overlay");
            runtimeRole("standalone");
            HelpyEnvironment::Current=HelpyEnvironment::Kind::GamePass;
            for(const auto tab:{RuntimeDetailsPanel::Tab::Runtime,RuntimeDetailsPanel::Tab::Attributions,RuntimeDetailsPanel::Tab::Legal}) {
                HelpyPreviewHooks::RuntimeGameLogo={};
                RuntimeDetailsPanel::Request(tab);for(int i=0;i<4;++i)RenderFrame();
                if(RuntimeDetailsPanel::Selected!=tab)throw std::runtime_error("Runtime details tab selection was lost");
                if(tab==RuntimeDetailsPanel::Tab::Runtime&&HelpyPreviewHooks::RuntimeGameLogo.z<=HelpyPreviewHooks::RuntimeGameLogo.x)throw std::runtime_error("Runtime tab did not render its shared Dragonwilds logo");
                PreviewCapture=output/(tab==RuntimeDetailsPanel::Tab::Attributions?"attributions.png":tab==RuntimeDetailsPanel::Tab::Legal?"legal.png":"info.png");RenderFrame();PreviewCapture.clear();
                RuntimeDetailsPanel::Open=false;RenderFrame();RenderFrame();
            }
            {
                namespace Hooks=HelpyPreviewHooks;
                CurrentPage=Page::BugReport;for(int frame=0;frame<3;++frame)RenderFrame();
                if(!Hooks::Navigation.contains("Report a bug")||!PageErrors[static_cast<size_t>(Page::BugReport)].empty())throw std::runtime_error("Nexus bug-report link is not reachable");
                const auto link=Hooks::BugSubmit;if(link.y<0||link.w>height||link.z<=link.x)throw std::runtime_error("Nexus link escaped the viewport");
                BugReportPanel::OpenedUrl.clear();Hooks::MouseEnabled=true;Hooks::Mouse={(link.x+link.z)*.5f,(link.y+link.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();RenderFrame();
                if(BugReportPanel::OpenedUrl!=BugReport::NexusPage)throw std::runtime_error("Bug-report link opened the wrong destination");
                PreviewCapture=output/"bug-report-nexus.png";RenderFrame();PreviewCapture.clear();
                Hooks::MouseEnabled=false;BugReportPanel::Status.clear();BugReportPanel::OpenedUrl.clear();CurrentPage=Page::Home;
            }
            {
                const auto savedRemote=RuneSchemaSettingsPanel::Remote;const bool savedSections=PreviewSelectSections;PreviewSelectSections=false;bool activated=false;
                const auto savedPid=PluginRuntimeServices::GameProcessId.load();PluginRuntimeServices::GameProcessId=1001;
                const auto fixtureClients=nlohmann::json::array({{{"Client",42},{"Owner","Appearance.Ready"},{"UiReady",true}},{{"Client",43},{"Owner","Appearance.Pending"},{"UiReady",false}}});
                RuneSchemaSettingsPanel::Remote=[&activated,fixtureClients](const nlohmann::json& request,nlohmann::json& result){
                    const auto action=request.value("Action",std::string{});
                    if(action=="HudInterfacesRead"){result={{"Available",true},{"Revision",1},{"Interfaces",nlohmann::json::array()}};return true;}
                    if(action!="HudExtensions")return false;
                    const auto& payload=request.at("Payload");if(payload.value("Action",std::string{})=="List"){result={{"Available",true},{"Clients",fixtureClients}};return true;}
                    activated=payload.value("Action",std::string{})=="Activate"&&payload.value("Owner",std::string{})=="Appearance.Ready";result={{"Accepted",activated}};return true;
                };
                const auto drain=[&]{HudExtensionsPanel::Next={};HudExtensionsPanel::Poll(true);for(int i=0;i<200&&HudExtensionsPanel::Worker.valid();++i){Sleep(1);HudExtensionsPanel::Poll(true);}if(HudExtensionsPanel::Worker.valid())throw std::runtime_error("HUD fixture worker did not complete");};
                drain();HudExtensionsPanel::Selected=HudExtensionsPanel::Section=0;
                CurrentPage=Page::Tools;CurrentTool=HelpyNavigation::ToolSection::Extensions;for(int frame=0;frame<3;++frame)RenderFrame();
                const auto button=HelpyPreviewHooks::MenuTabs.at("hud-open-42");if(button.x<0||button.z>width||button.y<0||button.w>height)throw std::runtime_error("HUD extension action escaped the viewport");
                HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(button.x+button.z)*.5f,(button.y+button.w)*.5f};HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;RenderFrame();
                if(activated||!HudExtensionsPanel::HideRequested||HudExtensionsPanel::PendingActivation.is_null())throw std::runtime_error("HUD activation must wait until Helpy releases its surface");
                HudExtensionsPanel::HideRequested=false;ClosePopup();HudExtensionsPanel::AfterHide();drain();RenderFrame();
                if(!activated)throw std::runtime_error("HUD extension activation did not follow Helpy's surface release");
                PreviewCapture=output/"hud-extensions.png";RenderFrame();PreviewCapture.clear();
                HelpyPreviewHooks::MouseEnabled=false;HudExtensionsPanel::HideRequested=false;PluginRuntimeServices::GameProcessId=savedPid;HudExtensionsPanel::Poll(false);
                HudExtensionsPanel::Worker=std::async(std::launch::async,[]{Sleep(5);return nlohmann::json::object();});HudExtensionsPanel::Shutdown();if(HudExtensionsPanel::Worker.valid())throw std::runtime_error("HUD shutdown left a worker running");
                RuneSchemaSettingsPanel::Remote=savedRemote;PreviewSelectSections=savedSections;CurrentPage=Page::Home;
            }
            {
                namespace H=HelpyPreviewHooks;const auto savedTheme=HelpyImGuiTheme::Current;const auto savedSections=PreviewSelectSections;PreviewSelectSections=false;
                CurrentPage=Page::Settings;SettingsCategory=0;RuneSchemaSettingsPanel::QuickSection=1;H::MouseEnabled=true;
                const auto click=[&](ImVec4 rect){if(rect.z<=rect.x||rect.x<0||rect.z>width||rect.y<0||rect.w>height)throw std::runtime_error("Binding control escaped its viewport");H::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};H::MouseDown=false;RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;RenderFrame();RenderFrame();};
                for(int i=0;i<3;++i)RenderFrame();click(H::BindingEditors.at("helpy"));RenderFrame();
                if(!HelpyBindingPicker::Active())throw std::runtime_error("Settings did not open the visual binding editor");
                PreviewCapture=output/"bindings-keyboard.png";RenderFrame();PreviewCapture.clear();
                click(H::MenuTabs.at("binding-device/Controller"));
                const std::array devices{HelpyControllerDevice::Xbox,HelpyControllerDevice::PlayStation,HelpyControllerDevice::Nintendo};constexpr std::array names{"bindings-xbox.png","bindings-playstation.png","bindings-nintendo.png"};
                for(size_t i=0;i<devices.size();++i){HelpyBindingPicker::Reading.Connected=true;HelpyBindingPicker::Reading.Glyphs=devices[i];PreviewCapture=output/names[i];RenderFrame();PreviewCapture.clear();if(!H::BindingPad.contains("Guide"))throw std::runtime_error("Controller diagram has no Home binding");}
                click(H::BindingActions.at("Cancel"));if(HelpyBindingPicker::Active())throw std::runtime_error("Binding cancellation did not release input");
                const auto field=nlohmann::json{{"Id","enabled"},{"Type","toggle"},{"Label","Enable example"},{"Value",false}};
                const auto slider=nlohmann::json{{"Id","size"},{"Type","slider"},{"Label","Size"},{"Min",0},{"Max",2},{"Step",0.1},{"Value",1.0}};
                HudExtensionsPanel::Declarations=nlohmann::json::array({{{"Id","Fixture/editor"},{"LocalId","editor"},{"Owner","Fixture"},{"Name","Example mod panel"},{"Kind","panel"},{"Keyboard","Ctrl+F7"},{"Controller","View+West"},{"Ready",true},{"CallbackControls",{"enabled","size"}},{"Controls",nlohmann::json::array({field,slider})}}});
                HudExtensionsPanel::Clients=nlohmann::json::array();HudExtensionsPanel::Commands.clear();HudExtensionsPanel::Rebuild();HudExtensionsPanel::Activate("Fixture/editor");for(int i=0;i<3;++i)RenderFrame();
                PreviewCapture=output/"declared-mod-hud.png";RenderFrame();PreviewCapture.clear();
                click(H::MenuTabs.at("hud-control/enabled"));
                if(HudExtensionsPanel::Commands.size()!=1||HudExtensionsPanel::Commands.front().at("Action")!="HudInterfacesWrite"||HudExtensionsPanel::Commands.front().at("Payload").at("Value")!=true)throw std::runtime_error("Declared HUD toggle did not queue its mod-owned callback");
                const auto savedRead=HelpyControllerInput::DeviceRead;HelpyControllerInput::DeviceRead=+[](bool){return HelpyControllerInput::PreviewReading;};
                H::MouseEnabled=false;HelpyImGuiTheme::Current.inputMode=2;HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::PlayStation};RenderFrame();RenderFrame();
                {const auto focus=H::MenuFocus.at("hud-control/size");auto* window=ImGui::FindWindowByID(focus.second);const auto rect=H::MenuTabs.at("hud-control/size");ImGui::FocusWindow(window);ImGui::SetFocusID(focus.first,window);window->NavRectRel[0]=ImRect({rect.x-window->Pos.x,rect.y-window->Pos.y},{rect.z-window->Pos.x,rect.w-window->Pos.y});
                    ImGui::GetCurrentContext()->NavInputSource=ImGuiInputSource_Gamepad;ImGui::SetNavCursorVisible(true);
                    const auto press=[&](WORD button){HelpyControllerInput::PreviewReading.Pad.wButtons=button;RenderFrame();HelpyControllerInput::PreviewReading.Pad={};RenderFrame();};
                    press(XINPUT_GAMEPAD_A);if(!ImGui::IsAnyItemActive()){const auto& nav=*ImGui::GetCurrentContext();throw std::runtime_error("Controller cannot edit a declared HUD slider: focus="+std::to_string(nav.NavId)+" expected="+std::to_string(focus.first)+" window="+(nav.NavWindow?nav.NavWindow->Name:"none")+" key="+std::to_string(ImGui::GetIO().ConfigFlags));}
                    press(XINPUT_GAMEPAD_B);if(HudExtensionsPanel::PanelId.empty())throw std::runtime_error("Cancelling a HUD slider closed the panel");
                    press(XINPUT_GAMEPAD_B);if(!HudExtensionsPanel::PanelId.empty())throw std::runtime_error("Controller cannot dismiss a declared HUD panel");
                }
                HudExtensionsPanel::Commands.clear();HudExtensionsPanel::Declarations=HudExtensionsPanel::Clients=nlohmann::json::array();HudExtensionsPanel::Rebuild();HelpyControllerInput::DeviceRead=savedRead;HelpyImGuiTheme::Current=savedTheme;HelpyControllerInput::PreviewReading={};PreviewSelectSections=savedSections;CurrentPage=Page::Home;RuneSchemaSettingsPanel::QuickSection=0;H::MouseEnabled=false;RenderFrame();
            }
            // The expanded browser must remain usable at the minimum desktop
            // size, not just in the full-size interactive fixture below.
            {
                namespace Hooks=HelpyPreviewHooks;
                const auto center=[](const ImVec4& r){return ImVec2((r.x+r.z)*.5f,(r.y+r.w)*.5f);};
                const auto click=[&](const ImVec4& rect){Hooks::Mouse=center(rect);Hooks::MouseDown=true;for(int i=0;i<2;++i)RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();};
                Hooks::MouseEnabled=true;
                const auto enabledWorkspaces=HelpyImGuiTheme::Current.workspaces;
                for(int mask=0;mask<32;++mask){
                    HelpyImGuiTheme::Current.workspaces={bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8),bool(mask&16)};
                    CurrentPage=Page::Home;for(int i=0;i<2;++i)RenderFrame();
                    if(PreviewSidebarVisible)throw std::runtime_error("Home did not collapse its sidebar");
                    if(!PreviewHomeFits){PreviewCapture=output/"home-layout-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Home controls or cache progress escaped the visible area, workspace mask="+std::to_string(mask));}
                    for(auto page:HelpyNavigation::SidebarPages)if(page!=Page::Home){
                        size_t count=0;
                        for(size_t index=0;index<HomeDestinations.size();++index)if(HomeDestinations[index].Target==page&&PreviewHomeTiles[index].z>PreviewHomeTiles[index].x)++count;
                        if(count!=(HelpyNavigation::Available(page,HelpyImGuiTheme::Current.workspaces,HelpyEnvironment::Server())?1:0))
                            throw std::runtime_error("Home tiles do not match enabled workspaces");
                    }
                    if(mask==0||mask==5){PreviewCapture=output/(mask==0?"home-default.png":"home-mixed.png");RenderFrame();PreviewCapture.clear();}
                }
                HelpyImGuiTheme::Current.workspaces=enabledWorkspaces;
                for(size_t index=0;index<HomeDestinations.size();++index){
                    if(!HelpyNavigation::Available(HomeDestinations[index].Target,enabledWorkspaces,HelpyEnvironment::Server()))continue;
                    Hooks::Mouse={-100,-100};Hooks::MouseDown=false;CurrentPage=Page::Home;for(int i=0;i<24;++i)RenderFrame();const auto rect=PreviewHomeTiles[index];
                    if(rect.x<0||rect.z>ImGui::GetIO().DisplaySize.x||rect.y<0||rect.w>ImGui::GetIO().DisplaySize.y||std::abs((rect.z-rect.x)-(rect.w-rect.y))>1)
                        throw std::runtime_error("Home destination tile is clipped or not square");
                    Hooks::Mouse=center(rect);for(int i=0;i<2;++i)RenderFrame();
                    if(HomeFocused!=index||!PreviewHomeHoverDetails){PreviewCapture=output/"home-hover-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Home hover details do not follow the hovered tile: expected="+std::to_string(index)+" focused="+std::to_string(HomeFocused)+" details="+std::to_string(PreviewHomeHoverDetails)+" exit="+std::to_string(HomeExit.Active)+" rect="+std::to_string(rect.x)+","+std::to_string(rect.y)+","+std::to_string(rect.z)+","+std::to_string(rect.w));}
                    const auto tip=PreviewHomeTooltip;const float tipWidth=tip.z-tip.x;
                    if(tipWidth>HelpyImGuiTheme::Current.X(200)+1||tip.x<0||tip.y<0||tip.z>ImGui::GetIO().DisplaySize.x||tip.w>ImGui::GetIO().DisplaySize.y){
                        PreviewCapture=output/"home-tooltip-layout-failed.png";RenderFrame();PreviewCapture.clear();
                        throw std::runtime_error("Home hover details must stay narrow and within the viewport: "+std::to_string(tip.x)+","+std::to_string(tip.y)+","+std::to_string(tip.z)+","+std::to_string(tip.w));}
                    if(!(tip.z<Hooks::Mouse.x||tip.x>Hooks::Mouse.x))throw std::runtime_error("Home hover details must sit beside the pointer");
                    if(index==1){PreviewCapture=output/"home-map-details.png";RenderFrame();PreviewCapture.clear();}
                    BugReportPanel::OpenedUrl.clear();click(rect);
                    if(HomeExit.Active){if(CurrentPage!=Page::Home||HomeExitTarget!=HomeDestinations[index].Target||HomeExit.Kind!=HelpySplash::ExitKind::RuneSchema)throw std::runtime_error("Home selection failed to freeze its bracket-exit destination");
                        HomeExit.Started=ImGui::GetTime()-HelpySplash::ExitSeconds*.35;PreviewCapture=output/"home-brackets-exit.png";RenderFrame();PreviewCapture.clear();
                        HomeExit.Started=ImGui::GetTime()-HelpySplash::ExitSeconds;for(int i=0;i<3;++i)RenderFrame();}
                    if(HomeDestinations[index].Target==Page::BugReport){
                        if(CurrentPage!=Page::Home||BugReportPanel::OpenedUrl!=BugReport::NexusPage)throw std::runtime_error("Home bug-report tile did not open Nexus in the browser");
                        continue;
                    }
                    if(CurrentPage!=HomeDestinations[index].Target)throw std::runtime_error("Home destination opened the wrong tool");
                    if(!PreviewSidebarVisible)throw std::runtime_error("Opening a Home tile did not restore navigation");
                }
                // Exercise real tab and sidebar input, not only direct routes.
                const auto cartBeforeGrouping=ItemGridPicker::SharedCart.Payload();
                CurrentPage=Page::Items;for(int i=0;i<4;++i)RenderFrame();
                for(auto page:HelpyNavigation::PlayerTabs){
                    if(!HelpyNavigation::Available(page,enabledWorkspaces,HelpyEnvironment::Server()))continue;
                    const auto label=HelpyNavigation::TabTitle(page);click(Hooks::WorkspaceTabs.at(label));
                    if(CurrentPage!=page)throw std::runtime_error(std::string("Items tab did not open: ")+label);
                }
                const auto lastPlayerTab=CurrentPage;
                PreviewCapture=output/"players-grouped.png";RenderFrame();PreviewCapture.clear();
                CurrentPage=Page::Map;for(int i=0;i<4;++i)RenderFrame();
                for(auto page:HelpyNavigation::WorldTabs){
                    if(!HelpyNavigation::Available(page,enabledWorkspaces,HelpyEnvironment::Server()))continue;
                    const auto label=HelpyNavigation::TabTitle(page);click(Hooks::WorkspaceTabs.at(label));
                    if(CurrentPage!=page)throw std::runtime_error(std::string("World tab did not open: ")+label);
                }
                const auto lastWorldTab=CurrentPage;
                PreviewCapture=output/"world-grouped.png";RenderFrame();PreviewCapture.clear();
                click(Hooks::Navigation.at("Items"));
                if(CurrentPage!=lastPlayerTab)throw std::runtime_error("Items did not remember its previous workflow");
                click(Hooks::Navigation.at("World"));
                if(CurrentPage!=lastWorldTab)throw std::runtime_error("World did not remember its previous workflow");
                if(ItemGridPicker::SharedCart.Payload()!=cartBeforeGrouping)throw std::runtime_error("Grouped navigation changed the delivery cart");
                HelpyImGuiTheme::Current.workspaces.SaveEditor=false;CurrentPage=Page::SaveEditor;for(int i=0;i<4;++i)RenderFrame();
                if(CurrentPage!=Page::SaveEditor||!Hooks::WorkspaceTabs.contains("Character")||!Hooks::WorkspaceTabs.contains("Profile"))throw std::runtime_error("Character must remain available within Profile");
                click(Hooks::WorkspaceTabs.at("Profile"));if(CurrentPage!=Page::Profile)throw std::runtime_error("Profile tab did not open");
                for(int frame=0;frame<3;++frame)RenderFrame();
                if(!Hooks::AuthoringButtons.contains("Profile portrait"))throw std::runtime_error("Profile route did not render its account controls");
                const auto homeFooter=Hooks::Navigation.at("Home"),profileFooter=Hooks::Navigation.at("Profile");
                if(std::abs(profileFooter.x-homeFooter.x)>2||std::abs(profileFooter.z-homeFooter.z)>2||profileFooter.y<homeFooter.w)throw std::runtime_error("Profile must be a matching navigation row below Home");
                {
                    const auto originalProfile=RuneSchemaProfile::Read();auto sample=originalProfile;
                    {
                        namespace B=SpawnBrowserSettings;const auto folder=output/"preset-tests"/std::to_string(GetTickCount64());const auto legacy=folder/"legacy.json",central=folder/"profile/spawn-browser.json";
                        const std::string old=R"({"Version":1,"Hidden":["Resource|/Game/Tree.Tree_C"]})";ConfigFiles::Write(legacy,old);
                        const auto stored=B::ReadStored(central,legacy);if(stored.Choices.Hidden.size()!=1||ConfigFiles::Read(legacy)!=old||ConfigFiles::Read(central)!=old||B::File()!=RuneSchemaProfile::Data("spawn-browser.json"))throw std::runtime_error("Browser choices did not migrate into profile without changing the legacy source");
                        auto preset=stored.Choices;preset.SetFilter("Resources",{"yew",true,0});const auto text=preset.Json().dump();B::WriteStored(central,text,stored.Baseline);
                        if(B::ReadPreset(central).Filter("Resources").Query!="yew"||text.find("Scale")!=text.npos||text.find("ProfileId")!=text.npos)throw std::runtime_error("Portable browser preset leaked unrelated settings or lost filters");
                        ConfigFiles::Write(central,text+" ");bool stopped=false;try{B::WriteStored(central,text,text);}catch(...){stopped=true;}
                        if(!stopped||ConfigFiles::Read(central)!=text+" ")throw std::runtime_error("Concurrent browser preference changes were overwritten");
                        ConfigFiles::Write(folder/"empty.json","");stopped=false;try{(void)B::ReadStored(folder/"empty.json",{});}catch(...){stopped=true;}if(!stopped)throw std::runtime_error("An invalid empty browser file must not become a writable blank preset");
                    }
                    sample["ProfileName"]="QA Profile";sample["Social"]={{"Steam","https://steamcommunity.com/id/runeschema-qa"},{"Nexus","https://www.nexusmods.com/users/123"},{"Discord","qa.profile"}};
                    sample["Platforms"]={"Steam","Game Pass","Epic Games"};sample["Characters"]={
                        {"1234567890abcdef1234567890abcdef",{{"Name","Xbox character"},{"Platforms",{"Game Pass"}},{"LastSeen",uint64_t(0)}}},
                        {"aaaaaaaa222222223333333344444444",{{"Name","Steam character"},{"Platforms",{"Steam"}},{"LastSeen",uint64_t(0)}}},
                        {"bbbbbbbb222222223333333344444444",{{"Name","Shared character"},{"Platforms",{"Steam","Game Pass"}},{"LastSeen",uint64_t(0)}}}};
                    {std::lock_guard lock(RuneSchemaProfile::Gate);RuneSchemaProfile::Document=RuneSchemaProfile::Validate(sample);++RuneSchemaProfile::Revision;}
                    ProfilePanel::Dirty=false;ProfilePanel::PlatformFilter.clear();ProfilePanel::CharacterSearch[0]=0;for(int i=0;i<3;++i)RenderFrame();
                    if(ProfilePanel::PlatformLogos!=3||ProfilePanel::CharacterRows.size()!=3||PartyMemberView::PlatformIcon("Epic Games").GetTexID()!=PartyMemberView::EpicIcon.GetTexID()||PartyMemberView::PlatformIcon("Xbox").GetTexID()!=PartyMemberView::XboxIcon.GetTexID())throw std::runtime_error("Profile must render associated Steam, Xbox and Epic logos and linked characters");
                    for(const auto* key:{"Profile platform Steam","Profile platform Game Pass","Profile platform Epic"}){const auto rect=Hooks::AuthoringButtons.at(key);if(rect.z>ImGui::GetIO().DisplaySize.x||rect.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Profile platform buttons escaped the viewport");}
                    PreviewCapture=output/"profile.png";RenderFrame();PreviewCapture.clear();click(Hooks::AuthoringButtons.at("Profile platform Game Pass"));
                    if(ProfilePanel::PlatformFilter!="Game Pass"||ProfilePanel::CharacterRows.size()!=2||ProfilePanel::CharacterRows.contains("aaaaaaaa222222223333333344444444"))throw std::runtime_error("Profile platform filter showed an unrelated character");
                    PreviewCapture=output/"profile-filtered.png";RenderFrame();PreviewCapture.clear();std::strcpy(ProfilePanel::CharacterSearch,"Xbox");RenderFrame();
                    if(ProfilePanel::CharacterRows.size()!=1)throw std::runtime_error("Profile search must compose with platform filtering");
                    ProfilePanel::CharacterSearch[0]=0;RenderFrame();click(Hooks::AuthoringButtons.at("Profile platform Game Pass"));
                    if(!ProfilePanel::PlatformFilter.empty()||ProfilePanel::CharacterRows.size()!=3)throw std::runtime_error("Clicking an active platform must restore all characters");
                    ProfilePanel::OpenedLink.clear();ProfilePanel::OpenLink("Steam","file:///C:/private");ProfilePanel::OpenLink("Nexus","https://evil.invalid/users/123");ProfilePanel::OpenLink("Discord","calc.exe");
                    if(!ProfilePanel::OpenedLink.empty())throw std::runtime_error("Profile links must reject unsafe destinations");
                    if(height>=700){click(Hooks::AuthoringButtons.at("Profile links"));click(Hooks::AuthoringButtons.at("Profile Steam"));if(ProfilePanel::OpenedLink!="https://steamcommunity.com/id/runeschema-qa")throw std::runtime_error("Profile Steam link did not use its validated destination");}
                    {std::lock_guard lock(RuneSchemaProfile::Gate);RuneSchemaProfile::Document=originalProfile;++RuneSchemaProfile::Revision;}
                    ProfilePanel::Dirty=false;ProfilePanel::PlatformFilter.clear();for(int i=0;i<3;++i)RenderFrame();
                }
                {const nlohmann::json peer={{"Guid","aaaaaaaa222222223333333344444444"},{"Name","QA Character"},{"Platform","Game Pass"},{"PlatformAccountName","QA Xbox Account"},{"IsLocal",false}};
                    RuneSchemaProfile::ReceivePublic(peer.at("Guid").get<std::string>(),{{"ProfileId","12345678123412341234123412345678"},{"ProfileName","QA Profile"},{"Social",{{"Steam","https://steamcommunity.com/id/runeschema-qa"},{"Discord","qa.profile"}}},{"Platforms",nlohmann::json::array({"Steam","Game Pass"})}});
                    if(RuneSchemaProfile::Name(peer)!="QA Profile (QA Character)")throw std::runtime_error("Remote profile display dropped its character name");
                    PartyMemberView::ViewProfile(peer);for(int frame=0;frame<3;++frame)RenderFrame();PreviewCapture=output/"player-profile.png";RenderFrame();PreviewCapture.clear();PartyMemberView::ProfileOpen=false;RuneSchemaProfile::ClearShared();RenderFrame();
                }
                HelpyImGuiTheme::Current.workspaces=enabledWorkspaces;
                CurrentPage=Page::Home;for(int i=0;i<3;++i)RenderFrame();
                if(!HomeBannerTexture||!BrandTexture)throw std::runtime_error("Discord banner or centered Home logo is missing");
                for(size_t index=0;index<HomeLinks.size();++index){
                    if(!HomeLinkTextures[index])throw std::runtime_error("Community footer icon is missing");
                    const auto rect=PreviewHomeLinks[index];
                    if(rect.x<0||rect.z>ImGui::GetIO().DisplaySize.x||rect.y<0||rect.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Community footer icon is clipped");
                    PreviewHomeOpenedLink.clear();click(rect);
                    if(PreviewHomeOpenedLink!=HomeLinks[index].Url||CurrentPage!=Page::Home)throw std::runtime_error("Community icon did not request its exact external destination");
                    if(!PreviewHomeCardImage||std::abs((PreviewHomeCard.x+PreviewHomeCard.z)*.5f-(MainSurfacePosition.x+MainSurfaceSize.x*.5f))>HelpyImGuiTheme::Current.X(24))throw std::runtime_error("Community details image is missing or its pane is not centered");
                    if(PreviewHomeCard.y<0||PreviewHomeCard.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Community details card escaped the viewport");
                    if(PreviewHomeCard.w-PreviewHomeCard.y>HelpyImGuiTheme::Current.Y(300)+1)throw std::runtime_error("Social previews must not retain their oversized blank footer");
                    if(index&&std::abs((PreviewHomeCard.w-PreviewHomeCard.y)-(PreviewHomeCards[0].w-PreviewHomeCards[0].y))>1)throw std::runtime_error("Social page-preview cards must share the same height");
                    PreviewCapture=output/(std::string("home-details-")+std::to_string(index)+".png");RenderFrame();PreviewCapture.clear();
                    PreviewHomeOpenedLink.clear();click(PreviewHomeLinkOpen);
                    if(PreviewHomeOpenedLink!=HomeLinks[index].Url)throw std::runtime_error("Community hover-card link is not clickable");
                }
                const auto homeEnvironment=HelpyEnvironment::Current;HelpyEnvironment::Current=HelpyEnvironment::Kind::Dedicated;
                CurrentPage=Page::Home;for(int i=0;i<3;++i)RenderFrame();
                const auto serverTile=PreviewHomeTiles.back();
                if(serverTile.z<=serverTile.x||serverTile.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Dedicated-server Home tile is missing or clipped");
                PreviewCapture=output/"home-server.png";RenderFrame();PreviewCapture.clear();click(serverTile);
                if(HomeExit.Active){HomeExit.Started=ImGui::GetTime()-HelpySplash::ExitSeconds;for(int i=0;i<3;++i)RenderFrame();}
                if(CurrentPage!=Page::DedicatedServer||!PreviewSidebarVisible)throw std::runtime_error("Dedicated Home tile did not open with navigation");
                HelpyEnvironment::Current=homeEnvironment;
                CurrentPage=Page::Home;for(int i=0;i<3;++i)RenderFrame();
                Hooks::MouseEnabled=true;Hooks::Mouse=center(PreviewHomeQuick);Hooks::MouseDown=false;for(int i=0;i<4;++i)RenderFrame();
                if(!(PreviewHomeQuickTooltip.z<Hooks::Mouse.x||PreviewHomeQuickTooltip.x>Hooks::Mouse.x))throw std::runtime_error("Quick settings details must sit beside the pointer");
                PreviewCapture=output/"home-quick-tooltip.png";RenderFrame();PreviewCapture.clear();click(PreviewHomeQuick);
                if(PreviewHomeQuick.z-PreviewHomeQuick.x>HelpyImGuiTheme::Current.X(160)||std::abs((PreviewHomeQuick.x+Hooks::Navigation.at("Profile").z)*.5f-PreviewHomeCenter)>2)throw std::runtime_error("Quick settings and Profile must be compact and centered together");
                if(!ImGui::IsPopupOpen("Home quick settings",ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Home quick settings did not open");
                if(PreviewHomeQuickPopup.x<0||PreviewHomeQuickPopup.y<0||PreviewHomeQuickPopup.z>ImGui::GetIO().DisplaySize.x||PreviewHomeQuickPopup.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Quick settings escaped the viewport");
                if(PreviewHomeQuickPopup.w-PreviewHomeQuickPopup.y<HelpyImGuiTheme::Current.Y(400))throw std::runtime_error("Quick settings must open as a usable scrollable panel");
                PreviewCapture=output/"home-quick-settings.png";RenderFrame();PreviewCapture.clear();
                const auto revealQuick=[&](const char* label){for(unsigned i=0;i<8;++i){RenderFrame();const auto found=Hooks::AuthoringButtons.find(label);if(found==Hooks::AuthoringButtons.end())throw std::runtime_error(std::string("Quick settings control missing: ")+label);const auto rect=found->second;if(rect.y>=PreviewHomeQuickPopup.y+40&&rect.w<PreviewHomeQuickPopup.w-45)return;ImGuiWindow* child=nullptr;for(auto* window:ImGui::GetCurrentContext()->Windows)if(std::strstr(window->Name,"Quick settings body")){child=window;break;}if(!child)throw std::runtime_error("Quick settings scroll panel missing");ImGui::SetScrollFromPosY(child,rect.y-child->Pos.y,.25f);}throw std::runtime_error(std::string("Quick settings control is not reachable: ")+label);};
                click(Hooks::MenuTabs.at("helpy-settings/Performance"));
                revealQuick("Game FPS overlay");const auto fpsBounds=Hooks::AuthoringButtons.at("Game FPS overlay");
                if(fpsBounds.x<PreviewHomeQuickPopup.x||fpsBounds.z>PreviewHomeQuickPopup.z||fpsBounds.w>PreviewHomeQuickPopup.w)throw std::runtime_error("Performance controls escaped Quick settings");
                const auto overlayBefore=HelpyImGuiTheme::Current.showGameFps;click(fpsBounds);
                if(HelpyImGuiTheme::Current.showGameFps==overlayBefore)throw std::runtime_error("In-game FPS toggle did not apply");
                PreviewCapture=output/"home-performance.png";RenderFrame();PreviewCapture.clear();
                HelpyImGuiTheme::Current.showGameFps=overlayBefore;
                click(Hooks::AuthoringButtons.at("Close quick settings"));
                if(ImGui::IsPopupOpen("Home quick settings",ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Quick settings panel did not close");
                click(PreviewHomeQuick);
                {const auto read=HelpyControllerInput::DeviceRead;const auto mode=HelpyImGuiTheme::Current.inputMode;
                    HelpyImGuiTheme::Current.inputMode=2;HelpyControllerInput::DeviceRead=+[](bool){return HelpyControllerInput::PreviewReading;};
                    Hooks::MouseEnabled=false;HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::Xbox};RenderFrame();
                    HelpyControllerInput::PreviewReading.Pad.wButtons=XINPUT_GAMEPAD_B;RenderFrame();
                    HelpyControllerInput::PreviewReading={};HelpyControllerInput::DeviceRead=read;HelpyImGuiTheme::Current.inputMode=mode;RenderFrame();
                    if(ImGui::IsPopupOpen("Home quick settings",ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Controller Back did not close Quick settings");
                }
                HelpyImGuiTheme::Current.showFps=true;HelpyPerformance::Next={};
                PreviewCapture=output/"helpy-fps.png";RenderFrame();PreviewCapture.clear();
                if(HelpyPerformance::GameFps!=60.0)throw std::runtime_error("FPS counter did not read the cached game sample");
                HelpyImGuiTheme::Current.showFps=false;
                CurrentPage=Page::Map;for(int i=0;i<4;++i)RenderFrame();Hooks::MouseEnabled=true;
                // Exercise uncovered map space: the party overlay intentionally
                // receives clicks over its own player rows, not the map beneath.
                Hooks::Mouse={Hooks::Map.x+(Hooks::Map.z-Hooks::Map.x)*.8f,Hooks::Map.y+(Hooks::Map.w-Hooks::Map.y)*.75f};
                Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<4;++i)RenderFrame();
                if(!MapPanel::Data.Popup||Hooks::MapPopupWindow.x<0||Hooks::MapPopupWindow.y<0||Hooks::MapPopupWindow.z>width||Hooks::MapPopupWindow.w>height)
                    throw std::runtime_error("Responsive map actions are missing or clipped");
                if(std::abs((Hooks::MapOperationRow.x+Hooks::MapOperationRow.z)-(Hooks::MapOptionsBody.x+Hooks::MapOptionsBody.z))>3)
                    throw std::runtime_error("Responsive map mode controls are not centered");
                PreviewCapture=output/"map-options-responsive.png";RenderFrame();PreviewCapture.clear();
                MapPanel::Data.Operation=1;MapPanel::Data.BuildingsWanted=true;MapPanel::Data.BuildingsOffset=0;for(int i=0;i<5;++i)RenderFrame();
                click(Hooks::BuildingBrowse);
                if(!MapPanel::Data.BuildingBrowserOpen||Hooks::BuildingUse.w>ImGui::GetIO().DisplaySize.y||Hooks::BuildingClose.z>ImGui::GetIO().DisplaySize.x)
                    throw std::runtime_error("Expanded building browser actions escaped the viewport");
                PreviewCapture=output/"building-browser-responsive.png";RenderFrame();PreviewCapture.clear();click(Hooks::BuildingClose);
                Hooks::Mouse={20,20};Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();Hooks::MouseEnabled=false;
                MapPanel::Data.Operation=0;CurrentPage=Page::Items;
                // The filter popup remains fully usable at all desktop sizes.
                CurrentPage=Page::Map;Hooks::MouseEnabled=true;for(int i=0;i<3;++i)RenderFrame();
                const auto savedResponsiveCache=HelpyMapCache::Current();auto& responsiveCache=HelpyMapCache::Current();
                const std::string responsiveMarkers=R"({"source":"RuneScape: Dragonwilds Wiki","licence":"CC BY-NC-SA 3.0","built":"2026-10-16","groups":[{"id":"mining","label":"Ores and rocks","categories":[{"name":"Iron","points":[[198000,98000],[208000,98000]]}]}]})";
                responsiveCache.Data=std::make_shared<MapFilters::Dataset>(MapFilters::Parse(responsiveMarkers));responsiveCache.Filters={};++responsiveCache.Revision;
                std::strcpy(MapPanel::Data.MarkerSearch,"iron");for(int i=0;i<2;++i)RenderFrame();
                if(Hooks::MapReferenceMatches!=2)throw std::runtime_error("Responsive map search did not apply cached references");
                Hooks::MapForceGroupsOpen=true;click(Hooks::MapFiltersButton);
                if(!Hooks::MapCategoryControls.contains("mining:Iron")||Hooks::MapFiltersClose.w>height||Hooks::MapFiltersClose.z>width)throw std::runtime_error("Responsive map filter controls are missing or clipped: "+nlohmann::json{{"Width",width},{"Height",height},{"Category",Hooks::MapCategoryControls.contains("mining:Iron")},{"Close",{Hooks::MapFiltersClose.x,Hooks::MapFiltersClose.y,Hooks::MapFiltersClose.z,Hooks::MapFiltersClose.w}}}.dump());
                PreviewCapture=output/"map-filters-responsive.png";RenderFrame();PreviewCapture.clear();
                click(Hooks::MapCategoryControls.at("mining:Iron"));if(Hooks::MapReferenceMatches)throw std::runtime_error("Responsive map category hiding failed");
                click(Hooks::MapFiltersClose);Hooks::MapForceGroupsOpen=false;MapPanel::Data.MarkerSearch[0]=0;
                responsiveCache=savedResponsiveCache;++responsiveCache.Revision;HelpyMapCache::SaveFilters();Hooks::MouseEnabled=false;CurrentPage=Page::Items;
            }
            if(width>=1200&&height>=850){
                namespace Hooks=HelpyPreviewHooks;CurrentPage=Page::Items;
                const auto center=[](const ImVec4& r){return ImVec2((r.x+r.z)*.5f,(r.y+r.w)*.5f);};
                const auto click=[&](const ImVec4& rect){Hooks::MouseEnabled=true;Hooks::Mouse=center(rect);Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<4;++i)RenderFrame();};
                for(int i=0;i<4;++i)RenderFrame();
                click(Hooks::ItemBaySettings);for(int i=0;i<3;++i)RenderFrame();
                if(Hooks::IconCache.z<=Hooks::IconCache.x||Hooks::IconCache.w>height)throw std::runtime_error("Item Bay icon cache control is missing or clipped");
                click(Hooks::IconCache);PreviewCapture=output/"item-bay-icon-cache.png";RenderFrame();PreviewCapture.clear();
                if(!HelpyIconPacks::Open||HelpyIconPacks::Advanced)throw std::runtime_error("Cache window must open in its simple view");
                const auto originalWindow=Hooks::WindowControls.at("Content cache##rsmk-cache/window");
                const auto minimize=Hooks::WindowControls.at("Content cache##rsmk-cache/minimize"),maximize=Hooks::WindowControls.at("Content cache##rsmk-cache/maximize");
                if(!(minimize.z<maximize.z&&maximize.z<Hooks::IconCacheClose.x&&std::abs(maximize.y-Hooks::IconCacheClose.y)<1))throw std::runtime_error("Window controls must sit beside the title-bar X");
                click(maximize);if(!HelpyIconPacks::Chrome.Maximized)throw std::runtime_error("Docked cache maximize failed");
                const auto maximizedWindow=Hooks::WindowControls.at("Content cache##rsmk-cache/window");
                if(maximizedWindow.z-maximizedWindow.x<MainSurfaceSize.x-18||maximizedWindow.w-maximizedWindow.y<MainSurfaceSize.y-18)throw std::runtime_error("Maximize did not fill the Helpy surface");
                PreviewCapture=output/"icon-cache-maximized.png";RenderFrame();PreviewCapture.clear();
                click(Hooks::WindowControls.at("Content cache##rsmk-cache/maximize"));
                const auto restoredWindow=Hooks::WindowControls.at("Content cache##rsmk-cache/window");
                if(HelpyIconPacks::Chrome.Maximized||std::abs((originalWindow.z-originalWindow.x)-(restoredWindow.z-restoredWindow.x))>1)throw std::runtime_error("Restore did not retain the cache window size");
                click(Hooks::WindowControls.at("Content cache##rsmk-cache/minimize"));if(!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::IconCache))throw std::runtime_error("Title-bar minimize did not reach the Helpy taskbar");
                click(Hooks::AuthoringButtons.at("Restore cache"));
                // Cards read left to right when side by side and top to bottom when stacked.
                const auto before=[](ImVec4 a,ImVec4 b){return a.z<=b.x||a.w<=b.y;};
                if(!(before(Hooks::CacheImport,Hooks::CacheBuild)&&before(Hooks::CacheBuild,Hooks::CacheExport)))throw std::runtime_error("Cache controls must flow from import through optional build to export");
                click(Hooks::CacheAdvanced);PreviewCapture=output/"icon-cache-advanced.png";RenderFrame();PreviewCapture.clear();
                click(Hooks::CacheAdvanced);click(Hooks::CacheDetach);
                if(!m_cacheWindow||!m_cacheTarget||!m_cacheSwapChain)throw std::runtime_error("Cache window failed to detach into a native resizable surface");
                CapturePreview(m_device,m_context,m_cacheSwapChain,output/"icon-cache-detached.png");
                click(Hooks::CacheDetach);
                if(m_cacheWindow||HelpyIconPacks::Detached)throw std::runtime_error("Dock back must release only the cache window");
                click(Hooks::IconCacheClose);
                const auto originalBrowser=Hooks::Browser;click(Hooks::BayExpand);
                if(!ItemGridPicker::Bay.Expanded||Hooks::Browser.w-Hooks::Browser.y<originalBrowser.w-originalBrowser.y)throw std::runtime_error("Expand pane did not grow the Item Bay");
                PreviewCapture=output/"item-bay-expanded.png";RenderFrame();PreviewCapture.clear();click(Hooks::BayExpand);
                if(ItemGridPicker::Bay.Expanded)throw std::runtime_error("Restore pane failed");
                {ItemGridPicker::State placeholders;const nlohmann::json fixture={{"Items",nlohmann::json::array({{{"Path","/Game/PH"},{"Name","[PH] Test"}},{{"Path","/Game/Real"},{"Name","Real item"}}})}};
                    ItemGridPicker::Rebuild(fixture,placeholders,1);if(placeholders.Matches.size()!=1)throw std::runtime_error("Placeholder items must be hidden by default");
                    HelpyImGuiTheme::Current.itemShowPlaceholders=true;ItemGridPicker::Rebuild(fixture,placeholders,2);HelpyImGuiTheme::Current.itemShowPlaceholders=false;
                    if(placeholders.Matches.size()!=2)throw std::runtime_error("Author placeholder opt-in did not restore hidden rows");}
                click(Hooks::SourceFilter);click(Hooks::SourceSearch);ImGui::GetIO().AddInputCharactersUTF8("dYe");for(int i=0;i<3;++i)RenderFrame();
                PreviewCapture=output/"item-source-search.png";RenderFrame();PreviewCapture.clear();
                const auto sourceQuery=ItemGridPicker::Lower(ItemGridPicker::Bay.Picker.SourceSearch);
                if(sourceQuery!="dye")throw std::runtime_error("Source search did not retain typed input: "+sourceQuery);
                if(!Hooks::SourceOptions.contains("mods/dye"))throw std::runtime_error("Source search did not match the mod's label or provider without case sensitivity");
                for(const auto& [provider,rect]:Hooks::SourceOptions)if(provider.find('/')!=std::string::npos&&ItemGridPicker::Lower(ItemGridPicker::ProviderLabel(provider)+" "+provider).find(sourceQuery)==std::string::npos)throw std::runtime_error("Source search retained an unrelated provider: "+provider);
                click(Hooks::SourceOptions.at("mods/dye"));for(int i=0;i<5;++i)RenderFrame();
                if(ItemGridPicker::Bay.Picker.SourceProvider!="mods/dye")throw std::runtime_error("Searchable source picker did not select the mod");
                const auto queryBeforeClear=ItemGridPicker::Bay.Picker.Query;click(Hooks::ClearItemFilters);for(int i=0;i<4;++i)RenderFrame();
                if(!ItemGridPicker::Bay.Picker.SourceProvider.empty()||ItemGridPicker::Bay.Picker.SourceFilter!=ItemSource::Kind::All||ItemGridPicker::Bay.Picker.Query!=queryBeforeClear)throw std::runtime_error("Clear filters must restore all sources without deleting the search text");
                click(Hooks::SourceFilter);
                if(!Hooks::SourceOptions.contains("modded"))throw std::runtime_error("Source filter menu unavailable");
                PreviewCapture=output/"item-source-menu.png";RenderFrame();PreviewCapture.clear();click(Hooks::SourceOptions.at("modded"));
                for(int i=0;i<5;++i)RenderFrame();
                if(LazyCatalog::For(0).Rows.empty()||ItemGridPicker::Bay.Picker.SourceFilter!=ItemSource::Kind::Modded)throw std::runtime_error("Source filter did not execute");
                for(const auto& row:LazyCatalog::For(0).Rows)if(ItemSource::Row(row).Group!=ItemSource::Kind::Modded)throw std::runtime_error("Source filter leaked another source");
                if(!Hooks::ModBadges)throw std::runtime_error("Mod source badge did not render");
                if(ItemGridPicker::SourceTagWidth(LazyCatalog::For(0).Rows.front(),90,20)!=20)throw std::runtime_error("Modded cards must show an icon-only source badge");
                PreviewCapture=output/"item-source-modded.png";RenderFrame();PreviewCapture.clear();
                Hooks::Mouse=center(Hooks::ItemRects.at(items[1]["Path"].get<std::string>()));Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<3;++i)RenderFrame();
                PreviewCapture=output/"item-family-menu.png";RenderFrame();PreviewCapture.clear();click(Hooks::ViewFamily);
                for(int i=0;i<5;++i)RenderFrame();
                if(ItemGridPicker::Bay.Picker.FamilyKey!="fallen_hoplite_dyed_chrome"||LazyCatalog::For(0).Rows.size()!=3)throw std::runtime_error("View family did not retain exact Chrome set");
                PreviewCapture=output/"item-family-chrome.png";RenderFrame();PreviewCapture.clear();
                {auto foreign=items[1];foreign["Path"]="/Preview/Foreign/Hoplite.Hoplite";foreign["SourceName"]="AnotherPack";items.push_back(foreign);
                    Hooks::Mouse=center(Hooks::ItemRects.at(items[1]["Path"].get<std::string>()));Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<3;++i)RenderFrame();click(Hooks::ViewModFamily);
                    for(int i=0;i<5;++i)RenderFrame();if(ItemGridPicker::Bay.Picker.SourceProvider!="mods/dye"||LazyCatalog::For(0).Rows.size()!=3)throw std::runtime_error("Show Mod Family must restrict the same family to its original modpack");
                    for(const auto& row:LazyCatalog::For(0).Rows)if(row["SourceName"]!="Dye")throw std::runtime_error("Mod family leaked a different modpack");
                    PreviewCapture=output/"item-mod-family.png";RenderFrame();PreviewCapture.clear();items.erase(items.end()-1);}
                const auto badgeCount=Hooks::ModBadges;HelpyImGuiTheme::Current.itemGridView=false;for(int i=0;i<3;++i)RenderFrame();
                if(Hooks::ModBadges<=badgeCount)throw std::runtime_error("List view lost mod source badges");
                PreviewCapture=output/"item-family-list.png";RenderFrame();PreviewCapture.clear();HelpyImGuiTheme::Current.itemGridView=true;
                HelpyImGuiTheme::Current.itemSource="all";ItemGridPicker::Bay.Picker.FamilyKey.clear();LazyCatalog::Search(0,{});ItemGridPicker::Bay.Picker.CatalogRevision=0;
                Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};for(int i=0;i<4;++i)RenderFrame();
            }
            {namespace Hooks=HelpyPreviewHooks;
                CurrentPage=Page::Items;HelpyImGuiTheme::Current.itemInternalNames=false;Hooks::ItemBaySettings={};Hooks::ItemRects.clear();Hooks::ItemLabels.clear();for(int i=0;i<5;++i)RenderFrame();
                const auto click=[&](ImVec4 rect){if(rect.z<=rect.x||rect.x<0||rect.z>width||rect.w>height){PreviewCapture=output/"item-name-settings-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Item Bay setting escaped viewport: "+nlohmann::json{{"Rect",{rect.x,rect.y,rect.z,rect.w}},{"Size",{width,height}}}.dump());}Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();};
                if(Hooks::ItemRects.empty())throw std::runtime_error("Name switch needs a visible cached item");
                const auto path=Hooks::ItemRects.begin()->first;const auto display=Hooks::ItemLabels.at(path);const auto* row=ItemGridPicker::Find(ItemGridPicker::Bay.Catalog,path.c_str());if(!row)throw std::runtime_error("Name switch lost cached item identity");const auto internal=ItemPresentation::Name(*row,true);
                const auto selection=ItemGridPicker::Bay.Picker.SelectedPaths;const auto query=ItemGridPicker::Bay.Picker.Query;const auto family=ItemGridPicker::Bay.Picker.FamilyKey;
                const auto submit=LazyCatalog::RemoteSubmit;unsigned requests=0;LazyCatalog::RemoteSubmit=[&](auto request){++requests;return submit&&submit(std::move(request));};
                if(Hooks::ItemBaySettings.z<=Hooks::ItemBaySettings.x)throw std::runtime_error("The consolidated Item Bay settings control is missing");click(Hooks::ItemBaySettings);for(int i=0;i<2;++i)RenderFrame();
                PreviewCapture=output/"item-name-settings.png";RenderFrame();PreviewCapture.clear();click(Hooks::ItemNamesSwitch);
                if(!HelpyImGuiTheme::Current.itemInternalNames||Hooks::ItemLabels.at(path)!=internal)throw std::runtime_error("Item names did not switch in the release frame");
                for(int i=0;i<2;++i)RenderFrame();HelpyImGuiTheme::Reload(false);if(!HelpyImGuiTheme::Current.itemInternalNames)throw std::runtime_error("Item name preference did not survive reload");
                PreviewCapture=output/"item-internal-names.png";RenderFrame();PreviewCapture.clear();click(Hooks::ItemNamesSwitch);
                if(HelpyImGuiTheme::Current.itemInternalNames||Hooks::ItemLabels.at(path)!=display||requests||selection!=ItemGridPicker::Bay.Picker.SelectedPaths||query!=ItemGridPicker::Bay.Picker.Query||family!=ItemGridPicker::Bay.Picker.FamilyKey)throw std::runtime_error("Name switch changed browser state or requested native data");
                const bool cacheFirst=HelpyRuntimePreferences::CacheFirst.load();click(Hooks::ItemCacheFirstSwitch);for(int i=0;i<3;++i)RenderFrame();HelpyImGuiTheme::Reload(false);
                if(HelpyRuntimePreferences::CacheFirst.load()==cacheFirst)throw std::runtime_error("Item Bay cache preference did not survive reload");
                click(Hooks::ItemCacheFirstSwitch);for(int i=0;i<3;++i)RenderFrame();HelpyImGuiTheme::Reload(false);
                if(HelpyRuntimePreferences::CacheFirst.load()!=cacheFirst)throw std::runtime_error("Item Bay cache preference did not restore");
                LazyCatalog::RemoteSubmit=submit;Hooks::Mouse={20,20};Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};
            }
            {namespace Hooks=HelpyPreviewHooks;
                const auto submit=LazyCatalog::RemoteSubmit;const auto poll=LazyCatalog::LocalPoll;const bool external=PluginRuntimeServices::ExternalDesktop;const auto gamePid=PluginRuntimeServices::GameProcessId.load();
                LazyCatalog::LocalPoll=HelpyCachedCatalog::PumpCheck; // Preview supplies its own catalog; pump only the production manual-check job.
                std::vector<nlohmann::json> refreshed;LazyCatalog::RemoteSubmit=[&](auto request){refreshed.push_back(std::move(request));return false;};PluginRuntimeServices::ExternalDesktop=false;
                const auto originalPicker=ItemGridPicker::Bay.Picker;const auto originalFilter=std::string(ItemGridPicker::Bay.Filter);const auto originalQuery=LazyCatalog::For(0).Query;const bool originalMore=LazyCatalog::For(0).HasMore,originalStopped=LazyCatalog::For(0).Stopped;
                auto& cache=LazyCatalog::For(0);cache.Query="item";cache.Pending=false;cache.HasMore=false;cache.PreparingAlphabetical=false;cache.LastError.clear();
                ItemGridPicker::Bay.Picker.Query="item";ItemGridPicker::Bay.Picker.SearchInput="item";ItemGridPicker::Bay.Picker.SearchDue=0;ItemGridPicker::Bay.Picker.CatalogRevision=0;ItemGridPicker::Bay.Picker.PageIndex=0;std::snprintf(ItemGridPicker::Bay.Filter,sizeof(ItemGridPicker::Bay.Filter),"item");
                CurrentPage=Page::Items;for(int i=0;i<3;++i)RenderFrame();
                const auto click=[&](ImVec4 rect){if(rect.z<=rect.x||rect.x<0||rect.z>width||rect.w>height)throw std::runtime_error("Item Bay refresh/cart control escaped viewport");Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();};
                const auto activeQuery=ItemGridPicker::BackendQuery(ItemGridPicker::Bay.Picker);const auto rows=LazyCatalog::For(0).Rows;
                click(Hooks::RefreshSearch);for(int i=0;i<3;++i)RenderFrame();
                if(refreshed.empty()||refreshed.back().value("Query",std::string{})!=activeQuery||refreshed.back().value("Priority",0)!=1||LazyCatalog::For(0).Rows!=rows||LazyCatalog::For(0).Pending){
                    const auto evidence=nlohmann::json{{"Requests",refreshed},{"Query",activeQuery},{"Before",rows},{"After",LazyCatalog::For(0).Rows},{"Pending",LazyCatalog::For(0).Pending},{"Family",ItemGridPicker::Bay.Picker.FamilyKey},{"Check",HelpyCachedCatalog::CheckStatus},{"Rect",{Hooks::RefreshSearch.x,Hooks::RefreshSearch.y,Hooks::RefreshSearch.z,Hooks::RefreshSearch.w}}}.dump();
                    PreviewCapture=output/"item-refresh-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Refresh search did not prioritize the active filtered query and retain cached rows: "+evidence);
                }
                LazyCatalog::RemoteSubmit=[&](auto request){refreshed.push_back(std::move(request));return true;};
                click(Hooks::RefreshSearch);RenderFrame();
                const auto cartAtStop=ItemGridPicker::SharedCart.Payload();
                const auto selectedAtStop=ItemGridPicker::Bay.Picker.SelectedPaths;
                click(Hooks::StopSearch);RenderFrame();
                if(!cache.Stopped||cache.Pending||cache.Rows!=rows||ItemGridPicker::SharedCart.Payload()!=cartAtStop||ItemGridPicker::Bay.Picker.SelectedPaths!=selectedAtStop)
                    throw std::runtime_error("Stop search did not preserve the current results, selection and cart");
                cache.Stopped=originalStopped;
                PluginRuntimeServices::ExternalDesktop=true;PluginRuntimeServices::GameProcessId=0;const auto requests=refreshed.size();const auto available=SpawnToolRequests::RemoteAvailable;SpawnToolRequests::RemoteAvailable=[]{return false;};
                const auto cart=ItemGridPicker::SharedCart;const auto picker=ItemGridPicker::Bay.Picker;const auto primary=std::string(ItemGridPicker::Bay.Selected);
                ItemGridPicker::SharedCart=ItemCart::Model{};auto& selection=ItemGridPicker::Bay.Picker;selection.SelectedPaths.clear();selection.SelectedRows=nlohmann::json::object();selection.SelectedPath.clear();ItemGridPicker::Bay.Selected[0]=0;selection.MultiSelect=true;
                if(rows.empty())throw std::runtime_error("Offline Item Bay needs cached rows");const auto& row=rows[0];const auto path=row.at("Path").get<std::string>();
                ItemGridPicker::ApplySelection(selection,path,ItemGridPicker::Bay.Selected,sizeof(ItemGridPicker::Bay.Selected),false,true,&row,false);for(int i=0;i<3;++i)RenderFrame();
                click(Hooks::BaySendToCart);for(int i=0;i<3;++i)RenderFrame();click(Hooks::RefreshSearch);
                if(ItemGridPicker::SharedCart.Entries().size()!=1||ItemGridPicker::SharedCart.Entries()[0].Path!=path||!selection.SelectedPaths.empty()||refreshed.size()!=requests)throw std::runtime_error("Offline cached cart editing required a game or submitted a live search");
                PreviewCapture=output/"item-bay-offline.png";RenderFrame();PreviewCapture.clear();
                ItemGridPicker::SharedCart.Clear();
                ItemGridPicker::ApplySelection(selection,path,ItemGridPicker::Bay.Selected,sizeof(ItemGridPicker::Bay.Selected),false,true,&row,false);
                if(rows.size()>1){
                    const auto& second=rows[1];
                    ItemGridPicker::ApplySelection(selection,second.at("Path").get<std::string>(),ItemGridPicker::Bay.Selected,sizeof(ItemGridPicker::Bay.Selected),true,true,&second,false);
                }
                const auto selectedCount=selection.SelectedPaths.size();
                RenderFrame();
                const auto center=[](ImVec4 r){return ImVec2((r.x+r.z)*.5f,(r.y+r.w)*.5f);};
                const auto card=center(Hooks::ItemRects.at(path));
                Hooks::Mouse=card;Hooks::MouseDown=false;RenderFrame();
                Hooks::MouseDown=true;RenderFrame();
                Hooks::Mouse={card.x+12,card.y};RenderFrame();
                Hooks::Mouse=center(Hooks::BaySendToCart);RenderFrame();RenderFrame();
                if(ItemGridPicker::SharedCart.Entries().size())throw std::runtime_error("Cart changed before releasing an Item Bay drop");
                Hooks::MouseDown=false;RenderFrame();RenderFrame();
                if(ItemGridPicker::SharedCart.Entries().size()!=selectedCount||(selectedCount>1&&!selection.SelectedPaths.empty()))
                    throw std::runtime_error("Item Bay drop target did not stage the selected cached items exactly once");
                ItemGridPicker::SharedCart=cart;ItemGridPicker::Bay.Picker=picker;std::snprintf(ItemGridPicker::Bay.Selected,sizeof(ItemGridPicker::Bay.Selected),"%s",primary.c_str());
                ItemGridPicker::Bay.Picker=originalPicker;std::snprintf(ItemGridPicker::Bay.Filter,sizeof(ItemGridPicker::Bay.Filter),"%s",originalFilter.c_str());cache.Query=originalQuery;cache.HasMore=originalMore;
                SpawnToolRequests::RemoteAvailable=available;PluginRuntimeServices::ExternalDesktop=external;PluginRuntimeServices::GameProcessId=gamePid;LazyCatalog::RemoteSubmit=submit;LazyCatalog::LocalPoll=poll;Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};
            }
            {namespace Hooks=HelpyPreviewHooks;
                const auto saved=ModsPanel::UeSnapshot;const bool compactBefore=HelpyImGuiTheme::Current.modsCompact;HelpyImGuiTheme::Current.modsCompact=true;const auto savedGeneration=ModsPanel::UeGeneration;const auto savedStatus=ModsPanel::UeStatus;const auto savedTab=ModsPanel::Tab;
                ModsPanel::UeSnapshot={{"Ok",true},{"Rows",nlohmann::json::array({
                    {{"Name","ModMenu"},{"Owner",""},{"Folder",(output/"inventory-fixture/ModMenu").string()},{"Managed",false},{"ConfiguredEnabled",true},{"NativeUnsupported",false},{"Kind","Lua"},{"Version","2.0.2"},{"J4SPakLoader",true},{"MaxxModMenu",true},{"Metadata",{{"name","Mod Menu"},{"source","modmenu.json"}}}},
                    {{"Name","External without version"},{"Owner",""},{"Folder",(output/"inventory-fixture/External").string()},{"Managed",false},{"ConfiguredEnabled",false},{"NativeUnsupported",false},{"Kind","Native"},{"Version",""},{"Metadata",nlohmann::json::object()}},
                    {{"Name","Owned Lua companion"},{"Owner","My RuneSchema mod"},{"Folder",(output/"inventory-fixture/Owner/ue4ss/Companion").string()},{"Managed",true},{"ConfiguredEnabled",true},{"NativeUnsupported",false},{"Kind","Lua"},{"Version","1.2"},{"Metadata",{{"source","RuneSchema parent metadata"}}}}
                })}};
                ModsPanel::UeGeneration=SpawnToolRequests::CurrentGeneration();ModsPanel::UeStatus.clear();++ModsPanel::UeRevision;ModsPanel::Tab=2;CurrentPage=Page::Mods;
                for(int i=0;i<3;++i)RenderFrame();if(ModsPanel::UeRowsDrawn!=2 || ModsPanel::UeCapabilityBadgesDrawn!=2)
                    throw std::runtime_error("Compact UE4SS view must show both declared capability badges");
                for(const char* label:{"RuneSchema mods","Server comparison","UE4SS mods"}){const auto rect=Hooks::MenuTabs.at(std::string("mod-manager-sections/")+label);if(rect.z<=rect.x||rect.x<0||rect.z>width||rect.w>height)throw std::runtime_error("Mods category rail escaped the viewport");}
                PreviewCapture=output/"mods-ue4ss-external.png";RenderFrame();PreviewCapture.clear();
                HelpyImGuiTheme::Current.modsCompact=false;for(int i=0;i<3;++i)RenderFrame();if(ModsPanel::UeCapabilityBadgesDrawn!=2)throw std::runtime_error("UE4SS cards must show both declared capability badges");
                PreviewCapture=output/"mods-ue4ss-cards.png";RenderFrame();PreviewCapture.clear();HelpyImGuiTheme::Current.modsCompact=true;RenderFrame();
                {const auto rect=Hooks::MenuTabs.at("ue4ss-mod-groups/RuneSchema loaders");Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();}
                if(ModsPanel::UeRowsDrawn!=1)throw std::runtime_error("RuneSchema UE4SS view must exclude external mods");
                PreviewCapture=output/"mods-ue4ss-owned.png";RenderFrame();PreviewCapture.clear();Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};
                HelpyImGuiTheme::Current.modsCompact=compactBefore;ModsPanel::UeSnapshot=saved;ModsPanel::UeGeneration=savedGeneration;ModsPanel::UeStatus=savedStatus;++ModsPanel::UeRevision;ModsPanel::Tab=savedTab;
            }
            {
                nlohmann::json mods=nlohmann::json::array();
                const auto savedSnapshot=ModsPanel::Snapshot;const auto savedSnapshotGeneration=ModsPanel::SnapshotGeneration;
                ModsPanel::Snapshot={{"Ok",true},{"Rows",nlohmann::json::array()}};
                for(size_t i=0;i<6;++i)if(i!=2)ModsPanel::Snapshot["Rows"].push_back({{"Name","Local"+std::to_string(i)},{"Present",true},{"Enabled",i!=3},{"Metadata",{{"modId","Mod"+std::to_string(i)},{"version",i==1?"older":i==4?"":"0.4.26"}}}});
                ModsPanel::Snapshot["Rows"].push_back(ModsPanel::Snapshot["Rows"].back());ModsPanel::SnapshotGeneration=1;++ModsPanel::SnapshotRevision;
                for(size_t i=0;i<1000;++i)mods.push_back({{"Id","Mod"+std::to_string(i)},{"Name",i==0?std::string("Siege Equipment — long mod title for the server list"):"Enabled RuneSchema mod "+std::to_string(i)},{"Version","0.4.26"}});
                const std::string website="https://example.com/siege/download";mods[0]["Website"]=website;
                snapshot["ServerMods"]=std::move(mods);ModsPanel::Tab=1;CurrentPage=Page::Mods;
                for(int i=0;i<3;++i)RenderFrame();
                if(!ModsPanel::ServerRowsDrawn||ModsPanel::ServerRowsDrawn>=100)throw std::runtime_error("Server mod list did not render or bypassed row clipping");
                PreviewCapture=output/"server-mods.png";RenderFrame();PreviewCapture.clear();
                {namespace Hooks=HelpyPreviewHooks;
                    auto* table=ImGui::FindWindowByName(ModsPanel::ServerTableWindow.c_str());if(!table)throw std::runtime_error("Server mod table window is unavailable");
                    if(table->ScrollMax.x>0){ImGui::SetScrollX(table,table->ScrollMax.x);for(int i=0;i<3;++i)RenderFrame();}
                    const auto rect=ModsPanel::ServerLinkRect;if(rect.x<0||rect.z>width||rect.w>height)throw std::runtime_error("Server download action did not become visible after horizontal scrolling");
                    Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();
                    Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();
                    if(ModsPanel::PreviewOpenedModLink!=website)throw std::runtime_error("Server mod download link did not open the supplied page");
                    ModsPanel::OpenModPage("file:///private/mod.zip");if(ModsPanel::PreviewOpenedModLink!=website)throw std::runtime_error("Mod page action accepted a non-web link");
                    Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};ImGui::SetScrollX(table,0);RenderFrame();}
                snapshot["ServerMods"]=nullptr;for(int i=0;i<3;++i)RenderFrame();
                if(ModsPanel::ServerRowsDrawn)throw std::runtime_error("World reset retained old server mods");
                PreviewCapture=output/"server-mods-disconnected.png";RenderFrame();PreviewCapture.clear();ModsPanel::Tab=0;
                ModsPanel::Snapshot=savedSnapshot;ModsPanel::SnapshotGeneration=savedSnapshotGeneration;++ModsPanel::SnapshotRevision;
            }
            {namespace Hooks=HelpyPreviewHooks;
                const bool savedToasts=HelpyImGuiTheme::Current.diagnosticToastsEnabled;HelpyImGuiTheme::Current.diagnosticToastsEnabled=true;
                const auto savedServer=snapshot.value("ServerMods",nlohmann::json{}),savedClient=ModsPanel::Snapshot;const auto savedClientGeneration=ModsPanel::SnapshotGeneration;
                snapshot["ServerMods"]=nlohmann::json::array({{{"Id","shared"},{"ModId","shared"},{"Name","Shared versioned mod"},{"Version","1"}},{{"Id","unversioned"},{"Name","Unversioned host mod"},{"Version",""}}});
                ModsPanel::Snapshot={{"Rows",nlohmann::json::array({{{"Name","Shared client folder"},{"Present",true},{"Enabled",true},{"Metadata",{{"modId","shared"},{"version","1"}}}},{{"Name","Client-only utility"},{"Present",true},{"Enabled",true},{"Metadata",{{"version","5"}}}},{{"Name","Client-only unversioned"},{"Present",true},{"Enabled",true},{"Metadata",nlohmann::json::object()}}})}};
                ModsPanel::SnapshotGeneration=SpawnToolRequests::CurrentGeneration();++ModsPanel::SnapshotRevision;
                DiagnosticFeed.Clear();CurrentPage=Page::Home;ModsPanel::Tab=0;Hooks::WorldModsNotice={};
                DiagnosticFeed.Accept(LiveLog::Parse("[RuneSchema] [RS-NET-004] Server supplied 2 enabled RuneSchema mods."),{});
                for(int i=0;i<3;++i)RenderFrame();const auto rect=Hooks::WorldModsNotice;
                if(CurrentPage!=Page::Home||rect.z<=rect.x||rect.w>height||rect.z>width)throw std::runtime_error("World mod notice must stay visible without opening Helpy's mod page");
                if(ModsPanel::ServerComparison.Counts.Alignment()!=ServerModVersions::Tone::Aligned||ModsPanel::ServerComparison.Counts.Unversioned!=1||ModsPanel::ServerComparison.ClientOnly.size()!=2)throw std::runtime_error("Connection notice counted unversioned or client-only mods against alignment");
                PreviewCapture=output/"world-mods-notice.png";RenderFrame();PreviewCapture.clear();
                ModsPanel::Snapshot["Rows"][0]["Metadata"]["version"]="2";++ModsPanel::SnapshotRevision;RenderFrame();
                if(ModsPanel::ServerComparison.Counts.Alignment()!=ServerModVersions::Tone::Differences)throw std::runtime_error("Connection notice did not update after client version changed");
                PreviewCapture=output/"world-mods-versions-differ.png";RenderFrame();PreviewCapture.clear();
                snapshot["ServerMods"][0]["Version"]="";RenderFrame();
                if(ModsPanel::ServerComparison.Counts.Alignment()!=ServerModVersions::Tone::Neutral||ModsPanel::ServerComparison.Counts.Unversioned!=2)throw std::runtime_error("All-unversioned host must remain neutral");
                PreviewCapture=output/"world-mods-unversioned.png";RenderFrame();PreviewCapture.clear();
                const auto current=Hooks::WorldModsNotice;Hooks::MouseEnabled=true;Hooks::Mouse={(current.x+current.z)*.5f,(current.y+current.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();
                if(CurrentPage!=Page::Mods||ModsPanel::Tab!=1)throw std::runtime_error("World mod notice must open the server mod list when clicked");
                const auto clickReport=[&](const char* tab){const auto key=std::string("server-mod-report/")+tab;for(int frame=0;frame<30&&!Hooks::MenuTabs.contains(key);++frame)RenderFrame();
                    if(!Hooks::MenuTabs.contains(key)){PreviewCapture=output/"server-report-navigation-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Server report tab unavailable: "+key+"; "+PageErrors[static_cast<size_t>(Page::Mods)]);}
                    const auto target=Hooks::MenuTabs.at(key);Hooks::Mouse={(target.x+target.z)*.5f,(target.y+target.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;RenderFrame();};
                clickReport("Client only");if(ModsPanel::ServerRowsDrawn!=2)throw std::runtime_error("Client-only report lost installed extras");
                PreviewCapture=output/"server-mods-client-only.png";RenderFrame();PreviewCapture.clear();clickReport("Host comparison");
                DiagnosticFeed.Clear();HelpyImGuiTheme::Current.diagnosticToastsEnabled=savedToasts;Hooks::MouseEnabled=false;Hooks::Mouse={-100,-100};ModsPanel::Tab=0;
                snapshot["ServerMods"]=savedServer;ModsPanel::Snapshot=savedClient;ModsPanel::SnapshotGeneration=savedClientGeneration;++ModsPanel::SnapshotRevision;
            }
            CurrentPage=Page::Authoring;
            {namespace Hooks=HelpyPreviewHooks;
                const auto click=[&](const char* label){const auto rect=Hooks::AuthoringButtons.at(label);if(rect.w>height||rect.z>width)throw std::runtime_error("Authoring control escaped viewport");Hooks::MouseEnabled=true;Hooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<5;++i){AuthoringClient::NextPoll={};RenderFrame();}};
                click("Activate authoring");if(!authoringFixture.Host.Active()||AuthoringClient::Result("Catalogue")["Loaders"].size()!=PS::LoaderCapabilities.size())throw std::runtime_error("Authoring activation/catalogue failed");
                AuthoringPanel::Copy(AuthoringPanel::Query,sizeof(AuthoringPanel::Query),"iron ore");click("Search");
                if(authoringFixture.Last["Operation"]!="AssetSearch"||authoringFixture.Last["Arguments"]["Query"]!="iron ore"||AuthoringClient::Result("AssetSearch")["AssetMatches"].size()!=1)throw std::runtime_error("Authoring search wire failed");
                if(width>=1200&&height>=850){
                    click("Asset:/Preview/Items/IronOre.IronOre");if(AuthoringPanel::Entry.empty())throw std::runtime_error("Asset selection did not capture fields");
                    // Theme and viewport changes can leave this control submitted but clipped.
                    for(auto* window:ImGui::GetCurrentContext()->Windows)if(window->Active&&std::strstr(window->Name,"Authoring body")){
                        const auto r=Hooks::AuthoringButtons.at("Build preview");ImGui::ScrollToRectEx(window,{{r.x,r.y},{r.z,r.w}},ImGuiScrollFlags_KeepVisibleEdgeY);RenderFrame();break;
                    }
                    AuthoringPanel::Copy(AuthoringPanel::Fields,sizeof(AuthoringPanel::Fields),"{");click("Build preview");
                    if(AuthoringClient::Error.empty()||!PageErrors[static_cast<size_t>(Page::Authoring)].empty())throw std::runtime_error("Malformed draft did not stay inside the authoring form. Local error: "+AuthoringClient::Error+"; page error: "+PageErrors[static_cast<size_t>(Page::Authoring)]);
                    AuthoringPanel::Copy(AuthoringPanel::Fields,sizeof(AuthoringPanel::Fields),"{\"PowerLevel\":9}");click("Build preview");
                    if(authoringFixture.Last["Operation"]!="StarterBuild"||authoringFixture.Last["Arguments"]["Fields"]["PowerLevel"]!=9||AuthoringClient::Result("StarterBuild").contains("Error"))throw std::runtime_error("Edited starter did not build through the bridge");
                }
                Hooks::MouseEnabled=false;Hooks::Mouse={-20,-20};
                authoringFixture.Seed();
                for(size_t i=0;i<AuthoringPanel::Sections.size();++i){AuthoringPanel::Current=static_cast<AuthoringPanel::Section>(i);for(int frame=0;frame<3;++frame)RenderFrame();PreviewCapture=output/("authoring-"+std::to_string(i)+".png");RenderFrame();PreviewCapture.clear();}
                AuthoringPanel::Current=AuthoringPanel::Section::Content;
                for(const auto* loader:{"players","nameplates"}){AuthoringPanel::Copy(AuthoringPanel::Loader,sizeof(AuthoringPanel::Loader),loader);AuthoringPanel::Builder=1;RenderFrame();PreviewCapture=output/(std::string("authoring-builder-")+loader+".png");RenderFrame();PreviewCapture.clear();}
                AuthoringPanel::Copy(AuthoringPanel::Loader,sizeof(AuthoringPanel::Loader),"assets");AuthoringPanel::Builder=0;
            }
            CurrentPage=Page::Journal;
            NativeJournalCache::Initialized=true;NativeJournalCache::Loaded=true;NativeJournalCache::Refresh=false;NativeJournalCache::Generation=1;
            NativeJournalCache::Entries=nlohmann::json::array({
                {{"Native",true},{"Path","/Preview/Journal/Vanilla.Vanilla"},{"Name","Native lore sample"},{"Type","Lore"},{"PersistenceID","preview-native"},{"SourceKind","vanilla"},{"SourceName","Dragonwilds"},{"Pages",nlohmann::json::array({"Native page one: cached text remains readable without marking it discovered.","Native page two."})}},
                {{"Native",true},{"Path","/Preview/Journal/Mod.Mod"},{"Name","Modded journal sample"},{"Type","People"},{"PersistenceID","preview-mod"},{"SourceKind","modded"},{"SourceName","Preview mod"},{"Pages",nlohmann::json::array({"A separate mod-owned entry."})}}});
            NativeJournalCache::Status="Synthetic native journal preview; no game or character progress accessed.";
            NativeJournalPanel::Selected="/Preview/Journal/Vanilla.Vanilla";
            for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"journal-native.png";RenderFrame();PreviewCapture.clear();
            JournalAuthorPanel::Template(NativeJournalCache::Entries[0]);for(int i=0;i<4;++i)RenderFrame();PreviewCapture=output/"journal-author.png";RenderFrame();PreviewCapture.clear();
            CurrentPage=Page::SaveEditor;
            {
                const std::string id="1234567890abcdef1234567890abcdef";
                auto choices=nlohmann::json{{"Files",nlohmann::json::array({
                    {{"Path","xbox"},{"Provider","GamePass"},{"CharacterGuid",id}},
                    {{"Path","steam"},{"Provider","SteamEpic"},{"CharacterGuid",id}},
                    {{"Path","imported"},{"Provider","Imported"},{"CharacterGuid",id}}})}};
                const auto* xbox=SaveEditorPanel::StudioCurrentSave(choices,id,"Game Pass");
                const auto* steam=SaveEditorPanel::StudioCurrentSave(choices,id,"Steam");
                if(!xbox||xbox->at("Path")!="xbox"||!steam||steam->at("Path")!="steam"||SaveEditorPanel::StudioCurrentSave(choices,"invalid","Game Pass"))throw std::runtime_error("Current character selection guessed the wrong provider or GUID");
                choices["Files"].push_back(choices["Files"][0]);
                if(SaveEditorPanel::StudioCurrentSave(choices,id,"Game Pass"))throw std::runtime_error("Ambiguous current character saves must require selection");
            }
            const auto offlineRoster=snapshot["Players"];
            snapshot["Players"]=nlohmann::json::array({{{"Name","Example Xbox character"},{"Guid","1234567890ABCDEF1234567890ABCDEF"},{"IsLocal",true},{"Platform","Game Pass"}}});
            SaveEditorPanel::WorkflowInitialized=false;SaveEditorPanel::ViewedCurrentGuid.clear();SaveEditorPanel::FollowCurrentCharacter=true;
            authoringFixture.CharacterSaveAvailable=false;
            for(int i=0;i<14;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(SaveEditorPanel::Opened||AuthoringClient::Result("SaveEditorList").at("Files").size())throw std::runtime_error("Metadata-only character must wait for its first gameplay save");
            const auto waitingLists=authoringFixture.CharacterSaveLists;
            for(int i=0;i<14;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(authoringFixture.CharacterSaveLists!=waitingLists)throw std::runtime_error("Unmatched current character scanned saves every frame");
            authoringFixture.CharacterSaveAvailable=true;SaveEditorPanel::StudioNextSaveRefresh=ImGui::GetTime()-1;
            for(int i=0;i<14;++i){AuthoringClient::Poll(true);RenderFrame();}RenderFrame();
            if(!SaveEditorPanel::Opened||HelpyPersonalization::Guid(SaveEditorPanel::Browser.value("CharacterGuid",std::string{}))!="1234567890abcdef1234567890abcdef")
                throw std::runtime_error("Current Xbox character did not automatically open an isolated copy and bind Storage");
            const auto matchedLists=authoringFixture.CharacterSaveLists;SaveEditorPanel::StudioNextSaveRefresh=0;
            for(int i=0;i<14;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(authoringFixture.CharacterSaveLists!=matchedLists)throw std::runtime_error("Matched character must stop automatic save discovery");
            if(SaveEditorPanel::RequestProfileCharacter("not-a-guid","Game Pass"))throw std::runtime_error("Profile must reject an invalid character identity");
            SaveEditorPanel::RequestProfileCharacter("1234567890abcdef1234567890abcdef","Game Pass");
            for(int i=0;i<14;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(!SaveEditorPanel::ProfileCharacterGuid.empty()||SaveEditorPanel::FollowCurrentCharacter||!SaveEditorPanel::Opened||std::string(SaveEditorPanel::File)!="preview-character.json")throw std::runtime_error("Profile character action did not select its unique isolated Xbox copy");
            SaveEditorPanel::RequestProfileCharacter("ffffffff222222223333333344444444","Steam");
            for(int i=0;i<14;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(!SaveEditorPanel::ProfileCharacterGuid.empty()||!SaveEditorPanel::Opened||std::string(SaveEditorPanel::File)!="preview-character.json"||SaveEditorPanel::Error.empty())throw std::runtime_error("An unavailable profile character must not discard the existing draft");
            SaveEditorPanel::Error.clear();SaveEditorPanel::FollowCurrentCharacter=true;
            {
                SaveEditorPanel::StudioSelectSave("another-character.json","Another character");
                if(!SaveEditorPanel::Opened||!SaveEditorPanel::StudioSwitchSave||std::string(SaveEditorPanel::File)!="preview-character.json")throw std::runtime_error("Character switch discarded a draft without confirmation");
                SaveEditorPanel::StudioSwitchSave=false;
            }
            PreviewCapture=output/"current-character.png";RenderFrame();PreviewCapture.clear();
            snapshot["Players"]=offlineRoster;SaveEditorPanel::WorkflowInitialized=false;SaveEditorPanel::ViewedCurrentGuid.clear();RenderFrame();
            for(int i=0;i<8;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(!AuthoringClient::Submit("SaveEditorList"))throw std::runtime_error("Save editor list admission failed");AuthoringClient::Poll(true);RenderFrame();
            for(int i=0;i<8;++i){AuthoringClient::Poll(true);RenderFrame();} // Drain automatic studio startup reads before the next user action.
            if(!AuthoringClient::Submit("SaveEditorOpen",{{"Path","preview-character.json"},{"Offline",true}}))throw std::runtime_error("Save editor open admission failed");AuthoringClient::Poll(true);RenderFrame();
            for(int i=0;i<8;++i){AuthoringClient::Poll(true);RenderFrame();} // Appearance tables, inventory and one bounded preview request.
            SaveEditorPanel::StudioTab=SaveEditorPanel::StudioPage::Inventory;SaveEditorPanel::FocusInventoryGrid=true;for(int i=0;i<3;++i)RenderFrame();
            if(SaveEditorPanel::InventoryRecordTable||!SaveEditorPanel::SavedPlacardsDrawn)throw std::runtime_error("Saved inventory did not use the shared Item Bay placards");
            if(!HelpyPreviewHooks::InventorySearchId||HelpyPreviewHooks::InventorySearchId==HelpyPreviewHooks::BaySearchId||HelpyPreviewHooks::InventoryRefreshId==HelpyPreviewHooks::BayRefreshId)throw std::runtime_error("Inventory and Item Bay share Search/Refresh IDs");
            if(std::abs((HelpyPreviewHooks::InventoryViewport.w-HelpyPreviewHooks::InventoryViewport.y)-(HelpyPreviewHooks::Browser.w-HelpyPreviewHooks::Browser.y))>1.f)throw std::runtime_error("Inventory and Item Bay grid heights differ");
            for(const auto page:{SaveEditorPanel::StudioPage::SaveData,SaveEditorPanel::StudioPage::Appearance,SaveEditorPanel::StudioPage::Skills}){SaveEditorPanel::StudioTab=page;for(int i=0;i<4;++i){AuthoringClient::Poll(true);RenderFrame();}}
            if(SaveEditorPanel::StudioSections.value("Sections",nlohmann::json::array()).empty())throw std::runtime_error("Character sheet did not list the save sections");
            SaveEditorPanel::StudioTab=SaveEditorPanel::StudioPage::Inventory;RenderFrame();
            if(!AuthoringClient::Submit("SaveEditorBrowse",{{"Pointer","/GameProgress"}}))throw std::runtime_error("Save editor browse admission failed");AuthoringClient::Poll(true);RenderFrame();
            if(!AuthoringClient::Submit("SaveEditorSet",{{"Pointer","/GameProgress/Health"},{"Value",75},{"Revision",SaveEditorPanel::Browser.at("Revision")}}))throw std::runtime_error("Save editor edit admission failed");AuthoringClient::Poll(true);RenderFrame();
            for(int i=0;i<8;++i){AuthoringClient::Poll(true);RenderFrame();}
            if(!AuthoringClient::Submit("SaveEditorPreview"))throw std::runtime_error("Save editor preview admission failed");AuthoringClient::Poll(true);RenderFrame();
            if(SaveEditorPanel::Token.empty()||SaveEditorPanel::Review.at("Count")!=1||authoringFixture.Character["GameProgress"]["Health"]!=100)throw std::runtime_error("Copy editor changed its source or lost review");
            PreviewCapture=output/"save-editor.png";RenderFrame();PreviewCapture.clear();
            if(!AuthoringClient::Submit("SaveEditorExport",{{"Token",SaveEditorPanel::Token},{"Confirm",true}}))throw std::runtime_error("Save editor export admission failed");AuthoringClient::Poll(true);RenderFrame();
            if(AuthoringClient::Result("SaveEditorExport").at("Document")["GameProgress"]["Health"]!=75||authoringFixture.Character["GameProgress"]["Health"]!=100)throw std::runtime_error("Reviewed copy export did not preserve original");
            if(!AuthoringClient::Submit("SaveEditorStack",{{"Pointer","/GameProgress/Inventory/0"},{"Count",8},{"Revision",SaveEditorPanel::Items.at("Revision")}}))throw std::runtime_error("Stack edit admission failed");AuthoringClient::Poll(true);RenderFrame();
            if(SaveEditorPanel::Items["Items"][0]["Count"]!=8||authoringFixture.Character["GameProgress"]["Inventory"]["0"]["Count"]!=5)throw std::runtime_error("Stack draft changed original or did not update");
            if(!AuthoringClient::Submit("SaveEditorRemoveItems",{{"Pointers",nlohmann::json::array({"/GameProgress/Inventory/0"})},{"Revision",SaveEditorPanel::Items.at("Revision")},{"Confirm",true}}))throw std::runtime_error("Inventory removal admission failed");AuthoringClient::Poll(true);RenderFrame();
            if(!AuthoringClient::Submit("SaveEditorPreview"))throw std::runtime_error("Inventory review admission failed");AuthoringClient::Poll(true);RenderFrame();
            PreviewCapture=output/"save-editor-removal-review.png";RenderFrame();PreviewCapture.clear();
            if(!AuthoringClient::Submit("SaveEditorExport",{{"Token",SaveEditorPanel::Token},{"Confirm",true}}))throw std::runtime_error("Inventory copy export admission failed");AuthoringClient::Poll(true);RenderFrame();
            if(AuthoringClient::Result("SaveEditorExport").at("Document")["GameProgress"]["Inventory"].contains("0")||!authoringFixture.Character["GameProgress"]["Inventory"].contains("0"))throw std::runtime_error("Inventory export changed original or retained removed item");
            CurrentPage=Page::Items;ItemGridPicker::AddToCart(items[0]);
            for(int i=0;i<4;++i)RenderFrame();
            if(HelpyPreviewHooks::Give.w>ImGui::GetIO().DisplaySize.y||HelpyPreviewHooks::Give.z>ImGui::GetIO().DisplaySize.x)throw std::runtime_error("Cart delivery button is outside the viewport");
            const auto stagedPath=items[0].at("Path").get<std::string>();
            ItemGridPicker::SharedCart.ApplyValidation(nlohmann::json::array({{{"Item",stagedPath},{"Valid",true},{"Message","ItemData verified in the current runtime. Delivery rechecks inventory."}}}));
            const auto greenBefore=HelpyPreviewHooks::CartVerifiedBadges;
            PreviewCapture=output/"item-service-cart.png";RenderFrame();PreviewCapture.clear();
            if(HelpyPreviewHooks::CartVerifiedBadges==greenBefore)throw std::runtime_error("Runtime-verified cart item has no green check");
            {const auto badge=HelpyPreviewHooks::DeliveryBadge;const auto corner=HelpyPreviewHooks::DeliveryBadgeBottomLeft;const auto& t=HelpyImGuiTheme::Current;
                if(badge.x<corner.x||badge.x-corner.x>t.X(6)||badge.w>corner.y||corner.y-badge.w>t.Y(6))throw std::runtime_error("Delivery status badge must remain inside the placard bottom-left corner");}
            if(items.size()>1&&width>=1200&&height>=850){
                const auto secondPath=items[1].at("Path").get<std::string>();
                ItemGridPicker::AddToCart(items[1]);CurrentPage=Page::Map;SharedCartVisible=true;
                RenderFrame();HelpyPreviewHooks::CartRects.clear();RenderFrame();
                const auto first=HelpyPreviewHooks::CartRects.at(stagedPath),second=HelpyPreviewHooks::CartRects.at(secondPath);
                if(std::abs(first.y-second.y)>2||second.x<=first.x||first.w-first.y<HelpyImGuiTheme::Current.Y(96)){
                    std::ofstream(output/"cart-layout-debug.txt")<<"first="<<first.x<<","<<first.y<<","<<first.z<<","<<first.w<<" second="<<second.x<<","<<second.y<<","<<second.z<<","<<second.w;
                    throw std::runtime_error("Delivery cart did not render side-by-side full-height placards");
                }
                PreviewCapture=output/"delivery-cart-placards.png";RenderFrame();PreviewCapture.clear();
                ItemGridPicker::RemoveFromCart(secondPath);SharedCartVisible=false;CurrentPage=Page::Items;RenderFrame();
            }
            if(!ItemGridPicker::SharedCart.BeginDelivery(999))throw std::runtime_error("Cart receipt fixture did not start");
            ItemGridPicker::SharedCart.CompleteDelivery(999,{{"GrantResults",nlohmann::json::array({{{"Item",stagedPath},{"Count",1},{"State","Rejected"},{"Message","Item unavailable; skipped without blocking other items."}}})}});
            const auto redBefore=HelpyPreviewHooks::CartRejectedBadges;
            PreviewCapture=output/"item-service-cart-rejected.png";RenderFrame();PreviewCapture.clear();
            if(HelpyPreviewHooks::CartRejectedBadges==redBefore||!ItemGridPicker::SharedCart.Entries().empty())throw std::runtime_error("Rejected cart item was not cleaned with a retained red-X outcome");
            ItemGridPicker::ClearSharedCart();
            if(width>=1200&&height>=850){
                namespace Hooks=HelpyPreviewHooks;
                const auto check=[](bool value,const char* message){if(!value)throw std::runtime_error(message);};
                const auto center=[](const ImVec4& rect){return ImVec2((rect.x+rect.z)*0.5f,(rect.y+rect.w)*0.5f);};
                const auto mouse=[&](ImVec2 point,bool down,int frames=2){Hooks::MouseEnabled=true;Hooks::Mouse=point;Hooks::MouseDown=down;for(int i=0;i<frames;++i)RenderFrame();};
                {
                    auto& cart=ItemGridPicker::SharedCart;
                    check(cart.Add(items[0]),"Reorder fixture could not stage an item");cart.SetQuantity(stagedPath,4);
                    check(cart.BeginDelivery(1000),"Reorder fixture could not start");
                    check(cart.CompleteDelivery(1000,{{"GrantResults",nlohmann::json::array({{{"Item",stagedPath},{"Count",4},{"State","Confirmed"}}})}})==1,"Reorder fixture was not confirmed");
                    mouse({-100,-100},false,3);
                    for(int heading=0;heading<2;++heading){
                        mouse(center(heading?Hooks::DeliveryHeading:Hooks::DeliveryRects.at(stagedPath)),false);
                        Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;RenderFrame();RenderFrame();
                        check(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId),"Last delivery right-click did not open Reorder");
                        PreviewCapture=output/(heading?"cart-reorder-all.png":"cart-reorder-item.png");RenderFrame();PreviewCapture.clear();
                        const auto action=center(Hooks::ReorderAction);mouse(action,true);mouse(action,false,3);
                        check(cart.Entries().size()==1&&cart.Payload()[0]["Count"]==(heading?8:4)&&!cart.Delivery(),"Reorder did not stage sent quantities without delivering");
                    }
                    ItemGridPicker::ClearSharedCart();mouse({-100,-100},false,3);
                    check(items.size()>2,"Cart selection fixture needs three items");
                    const auto secondPath=items[1].at("Path").get<std::string>(),thirdPath=items[2].at("Path").get<std::string>();
                    for(int i=0;i<3;++i)check(cart.Add(items[i]),"Multi-select fixture could not stage items");
                    SharedCartVisible=true;CurrentPage=Page::Map;mouse({-100,-100},false,3);
                    for(const auto& entry:cart.Entries()){
                        const auto card=Hooks::CartRects.at(entry.Path),select=Hooks::CartChecks.at(entry.Path),quantity=Hooks::CartQuantities.at(entry.Path);
                        check(select.y>=card.w&&std::abs(select.y-quantity.y)<=1.f,"Cart selection must share the quantity row below its card");
                        check(select.z<=quantity.x&&quantity.z<=card.z+1.f,"Cart quantity controls overlap or extend past their card");
                    }
                    const auto click=[&](const ImVec4& rect){const auto at=center(rect);mouse(at,false);mouse(at,true);mouse(at,false,3);};
                    click(Hooks::CartRects.at(stagedPath));check(cart.Selection().size()==1,"Cart click did not select one item");
                    Hooks::ControlDown=true;click(Hooks::CartRects.at(secondPath));Hooks::ControlDown=false;RenderFrame();
                    check(cart.Selection().size()==2,"Ctrl+click did not extend cart selection");
                    click(Hooks::CartChecks.at(stagedPath));check(cart.Selection().size()==1&&cart.Selection().contains(secondPath),"Checkbox did not toggle one selected item");
                    click(Hooks::CartMoveUp);check(cart.Entries()[0].Path==secondPath,"Move Up did not reorder selected cart entry");
                    click(Hooks::CartMoveDown);check(cart.Entries()[1].Path==secondPath,"Move Down did not reorder selected cart entry");
                    PreviewCapture=output/"cart-multi-selection.png";RenderFrame();PreviewCapture.clear();
                    click(Hooks::CartExport);check(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId),"Visible Export did not open preset form");
                    {const auto at=center(Hooks::PresetDialog);const auto [origin,area]=HelpyImGuiTheme::Canvas();const ImVec2 expected{origin.x+area.x*.5f,origin.y+area.y*.5f};check(std::abs(at.x-expected.x)<2&&std::abs(at.y-expected.y)<2,"Export preset form is not centered");}
                    PreviewCapture=output/"cart-export-preset.png";RenderFrame();PreviewCapture.clear();
                    ImGui::ClosePopupToLevel(0,true);mouse({-100,-100},false,3);
                    click(Hooks::CartImport);check(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId),"Visible Import did not open preset picker");
                    {const auto at=center(Hooks::PresetDialog);const auto [origin,area]=HelpyImGuiTheme::Canvas();const ImVec2 expected{origin.x+area.x*.5f,origin.y+area.y*.5f};check(std::abs(at.x-expected.x)<2&&std::abs(at.y-expected.y)<2,"Import preset form is not centered");}
                    PreviewCapture=output/"cart-import-presets.png";RenderFrame();PreviewCapture.clear();
                    ImGui::ClosePopupToLevel(0,true);mouse({-100,-100},false,3);
                    click(Hooks::CartRemoveSelected);check(cart.Entries().size()==2&&!cart.Selection().size(),"Remove selected did not retain unselected items");
                    cart.SelectAll();check(cart.BeginDelivery(1001),"Selected reorder fixture did not start");
                    cart.CompleteDelivery(1001,{{"GrantResults",nlohmann::json::array({{{"Item",stagedPath},{"Count",1},{"State","Confirmed"}},{{"Item",thirdPath},{"Count",1},{"State","Rejected"}}})}});
                    mouse({-100,-100},false,3);click(Hooks::DeliveryChecks.at(stagedPath));
                    check(cart.OutcomeSelection().size()==1,"Delivery checkbox did not select confirmed item");
                    click(Hooks::ReorderSelected);check(cart.Entries().size()==1&&cart.Entries()[0].Path==stagedPath&&!cart.Delivery(),"Reorder selected did not stage only confirmed selection");
                    PreviewCapture=output/"cart-reorder-selected.png";RenderFrame();PreviewCapture.clear();
                    ItemGridPicker::ClearSharedCart();SharedCartVisible=false;CurrentPage=Page::Items;mouse({-100,-100},false,3);
                }
                const auto drag=[&](ImVec2 from,ImVec2 to,const char* kind=nullptr,const char* capture=nullptr){const auto savedOrder=HelpyNavigationOrder::Orders;mouse(from,false);mouse(from,true);mouse(ImVec2(from.x+12,from.y+12),true);mouse(to,true,3);
                    if(kind){check(DragFeedback::LastFrame==ImGui::GetFrameCount()&&DragFeedback::Kind==kind&&!DragFeedback::Label.empty(),"Held drag card did not identify the current payload");const auto card=DragFeedback::Card;check(card.z>card.x&&card.w>card.y,"Held drag card has no visible bounds");}
                    check(HelpyNavigationOrder::Orders==savedOrder,"Navigation was reordered before releasing the dragged item");
                    if(capture){PreviewCapture=output/capture;RenderFrame();PreviewCapture.clear();}mouse(to,false,3);};
                check(HelpyNavigationOrder::Load(output/("navigation-drag-"+std::to_string(GetCurrentProcessId())+".json")),"Navigation fixture preferences unavailable");
                CurrentPage=Page::Items;for(int i=0;i<3;++i)RenderFrame();
                float lastRouteBottom=0;for(auto page:HelpyNavigation::SidebarPages)if(page!=Page::Home&&page!=Page::Profile&&page!=Page::BugReport&&page!=Page::Notifications&&HelpyNavigation::Available(page,HelpyImGuiTheme::Current.workspaces,HelpyEnvironment::Server()))lastRouteBottom=std::max(lastRouteBottom,Hooks::Navigation.at(PageTitle(page)).w);
                check(Hooks::Navigation.at("Home").y>lastRouteBottom,"Home must stay below the visible reorderable workspace routes");
                const auto homeAtBottom=Hooks::Navigation.at("Home");check(homeAtBottom.y-lastRouteBottom<HelpyImGuiTheme::Current.Y(32),"Home must follow the draggable primary navigation divider without a bottom spacer");
                const auto primaryRow=Hooks::Navigation.at("Items");
                check(std::abs(homeAtBottom.x-primaryRow.x)<2&&std::abs(homeAtBottom.z-primaryRow.z)<2&&std::abs((homeAtBottom.w-homeAtBottom.y)-(primaryRow.w-primaryRow.y))<2&&PageIcon(Page::Home)==HelpyImGuiTheme::Icon::Building,"Home must match the primary navigation row width, height and icon alignment");
                const auto profileAtBottom=Hooks::Navigation.at("Profile");
                check(std::abs(profileAtBottom.x-homeAtBottom.x)<2&&std::abs(profileAtBottom.z-homeAtBottom.z)<2&&profileAtBottom.y>=homeAtBottom.w&&profileAtBottom.w<=MainSurfacePosition.y+MainSurfaceSize.y,"Profile must be a matching full-width row below Home");
                const auto bugBelow=Hooks::Navigation.at("Report a bug");
                check(std::abs(bugBelow.x-homeAtBottom.x)<2&&std::abs(bugBelow.z-homeAtBottom.z)<2&&bugBelow.y>=profileAtBottom.w,"Report a bug must be a matching full-width row below Profile");
                check(Hooks::Navigation.at("Settings").w<homeAtBottom.y,"Settings must default to the primary navigation");
                check(std::abs((homeAtBottom.x+bugBelow.z-Hooks::NavigationRail.x-Hooks::NavigationRail.z)*.5f)<HelpyImGuiTheme::Current.X(2),"Home/Profile/Report group must be centered in the sidebar");
                drag(center(Hooks::Navigation.at("Mods")),center(Hooks::Navigation.at("World")),"Navigation","drag-navigation.png");
                {const auto order=HelpyNavigationOrder::Sidebar();check(std::find(order.begin(),order.end(),int(Page::Mods))<std::find(order.begin(),order.end(),int(Page::Map)),"Sidebar drag did not save reordered route IDs");}
                check(HelpyNavigationOrder::Reset(HelpyNavigationOrder::SidebarSurface),"Sidebar reset failed");
                for(int i=0;i<3;++i)RenderFrame();
                drag(center(Hooks::Navigation.at("Report a bug")),center(Hooks::Navigation.at("World")),"Navigation","drag-navigation-across-divider.png");
                {const auto order=HelpyNavigationOrder::Sidebar();check(std::find(order.begin(),order.end(),int(Page::BugReport))<std::find(order.begin(),order.end(),HelpyNavigationOrder::SidebarDivider),"Footer route did not move across the divider");}
                check(HelpyNavigationOrder::Reset(HelpyNavigationOrder::SidebarSurface),"Sidebar reset failed");
                CurrentPage=Page::Items;for(int i=0;i<3;++i)RenderFrame();
                drag(center(Hooks::WorkspaceTabs.at("Recipes")),center(Hooks::WorkspaceTabs.at("Items")),"Tab","drag-tab.png");
                check(NavigationOrder::Pages("players-tabs",HelpyNavigation::PlayerTabs).front()==Page::Recipes,"Workspace tab drag did not save its route order");
                check(HelpyNavigationOrder::Reset("players-tabs"),"Workspace tab reset failed");
                CurrentPage=Page::Home;HomeExit={};for(int i=0;i<4;++i)RenderFrame();
                const auto mapTile=std::find_if(HomeDestinations.begin(),HomeDestinations.end(),[](const auto& entry){return entry.Target==Page::Map;});drag(center(PreviewHomeTiles[std::distance(HomeDestinations.begin(),mapTile)]),center(PreviewHomeTiles[0]),"Home tile","drag-home.png");
                std::vector<Page> homePages;for(const auto& destination:HomeDestinations)homePages.push_back(destination.Target);
                check(NavigationOrder::Pages("home",homePages).front()==Page::Map,"Home tile drag did not save its route order");
                check(HelpyNavigationOrder::Reset("home"),"Home order reset failed");mouse({-100,-100},false,3);HomeExit={};
                const auto path=items[0].at("Path").get<std::string>();
                CurrentPage=Page::Items;for(int i=0;i<4;++i)RenderFrame();
                const auto originalTheme=HelpyImGuiTheme::Current;
                const auto split=center(Hooks::ResizeHandles.at("item-bay-details"));
                mouse(split,false);mouse(split,true);mouse({split.x,split.y-45},true,3);mouse({split.x,split.y-45},false,3);
                check(HelpyImGuiTheme::Current.itemBayBrowseRatio<originalTheme.itemBayBrowseRatio,"Item Bay divider did not resize the browser");
                mouse(center(Hooks::ItemBaySettings),false);mouse(center(Hooks::ItemBaySettings),true);mouse(center(Hooks::ItemBaySettings),false,3);
                const auto card=Hooks::CardScale;const ImVec2 larger{card.x+std::min(110.0f,(card.z-card.x)*.6f),(card.y+card.w)*.5f};
                mouse(larger,false);mouse(larger,true);mouse(larger,false,3);
                check(HelpyImGuiTheme::Current.gridCardHeight>originalTheme.gridCardHeight,"Card size slider did not resize placards");
                ImGui::ClosePopupToLevel(0,true);RenderFrame();
                HelpyImGuiTheme::Current=originalTheme;HelpyImGuiTheme::SaveCurrent();mouse({-100,-100},false,3);
                check(Hooks::ItemRects.contains(path),"First visible item has no drag surface");
                const auto delay=HelpyImGuiTheme::Current.tooltipDelay;HelpyImGuiTheme::Current.tooltipDelay=0;
                mouse(center(Hooks::ItemRects.at(path)),false,5);
                check(Hooks::TooltipPath==path&&Hooks::TooltipFacts>0,"Hover did not show native item details");
                const auto tooltipBounds=Hooks::Tooltip;mouse(center(Hooks::ItemRects.at(path)),false,30);
                check(Hooks::Tooltip.x==tooltipBounds.x&&Hooks::Tooltip.y==tooltipBounds.y&&Hooks::Tooltip.z==tooltipBounds.z&&Hooks::Tooltip.w==tooltipBounds.w,"Hover details changed geometry while stationary");
                const auto popupOrigin=ItemGridPicker::DetailsPopup.SurfaceMin,popupArea=ItemGridPicker::DetailsPopup.SurfaceSize;
                check(tooltipBounds.x>=popupOrigin.x&&tooltipBounds.y>=popupOrigin.y&&tooltipBounds.z<=popupOrigin.x+popupArea.x&&tooltipBounds.w<=popupOrigin.y+popupArea.y,"Hover details escaped its source surface");
                mouse(center(tooltipBounds),false,1);check(!ItemGridPicker::DetailsPopup.Open||ItemGridPicker::DetailsPopup.Path!=path,"Moving off the item kept its old details open");
                mouse(center(Hooks::ItemRects.at(path)),false,5);check(ItemGridPicker::DetailsPopup.Open,"Returning to the item did not restore its details");
                PreviewCapture=output/"item-hover.png";RenderFrame();PreviewCapture.clear();
                const auto savedDetails=ItemDetails::Cache[path].Native;
                std::string longDescription;for(int i=0;i<100;++i)longDescription+="A detailed native description with wrapping and additional information. ";
                ItemDetails::Cache[path].Native["Description"]=longDescription;mouse(center(Hooks::ItemRects.at(path)),false,5);
                if(!(Hooks::TooltipScrollMax>0&&Hooks::Tooltip.w<=popupOrigin.y+popupArea.y)){
                    PreviewCapture=output/"item-hover-long-failed.png";RenderFrame();PreviewCapture.clear();
                    throw std::runtime_error("Long details did not become a source-bounded scrolling popup: scroll="+std::to_string(Hooks::TooltipScrollMax)+" bottom="+std::to_string(Hooks::Tooltip.w)+" limit="+std::to_string(popupOrigin.y+popupArea.y));
                }
                ImGui::GetIO().AddMouseWheelEvent(0,-4);RenderFrame();RenderFrame();check(Hooks::TooltipScroll>0,"Long item details cannot be scrolled");
                PreviewCapture=output/"item-hover-long.png";RenderFrame();PreviewCapture.clear();ItemDetails::Cache[path].Native=savedDetails;
                mouse({-20,-20},false,1);check(!ItemGridPicker::DetailsPopup.Open,"Hover details did not close immediately after leaving the item");
                HelpyImGuiTheme::Current.tooltipDelay=delay;
                drag(center(Hooks::ItemRects.at(path)),center(Hooks::Cart),"Item","drag-item.png");
                check(ItemGridPicker::SharedCart.Entries().size()==1,"Dragging a browser item did not stage it in the cart");
                check(ItemGridPicker::SharedCart.Payload(3)[0]["Count"]==100,"Dragging an item lost its stack metadata");
                check(Hooks::CartRects.contains(path),"Staged cart item has no return drag surface");
                drag(center(Hooks::CartRects.at(path)),ImVec2(Hooks::Browser.x+30,Hooks::Browser.y+30),"Cart item","drag-cart-item.png");
                check(ItemGridPicker::SharedCart.Entries().empty(),"Dragging a cart item back did not remove it");
                auto& bay=ItemGridPicker::Bay;auto& picker=bay.Picker;
                const auto other=std::find_if(items.begin(),items.end(),[&](const auto& row){
                    const auto candidate=row.value("Path",std::string{});
                    return candidate!=path&&Hooks::ItemRects.contains(candidate);
                });
                check(other!=items.end(),"Grouped drag needs a second Item Bay item");
                check(ItemGridPicker::ApplySelection(picker,path,bay.Selected,sizeof(bay.Selected),false,true,&items[0])
                    &&ItemGridPicker::ApplySelection(picker,other->at("Path").get<std::string>(),bay.Selected,sizeof(bay.Selected),true,true,&*other),
                    "Could not select the two Item Bay fixtures");
                drag(center(Hooks::ItemRects.at(path)),center(Hooks::Cart),"Items","drag-item-selection.png");
                check(ItemGridPicker::SharedCart.Entries().size()==2&&picker.SelectedPaths.empty(),"Dragging a selection must add both rows and clear them from the selection");
                ItemGridPicker::ClearSharedCart();
                mouse(center(Hooks::ItemRects.at(path)),false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;RenderFrame();RenderFrame();
                check(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId),"Right-click did not open item actions");
                mouse(center(Hooks::AddCart),true);mouse(center(Hooks::AddCart),false);
                check(ItemGridPicker::SharedCart.Entries().size()==1,"Context-menu Add to cart did not stage the item");ItemGridPicker::ClearSharedCart();
                CurrentPage=Page::Creation;for(int i=0;i<4;++i)RenderFrame();
                const auto visibleItemCenter=[&](const std::string& item){
                    auto rect=Hooks::ItemRects.at(item),view=Hooks::Browser;
                    if(rect.y<view.y||rect.w>view.w)if(auto* window=ImGui::FindWindowByID(Hooks::BrowserWindow)){
                        ImGui::ScrollToRectEx(window,ImRect({rect.x,rect.y},{rect.z,rect.w}),ImGuiScrollFlags_KeepVisibleEdgeY);for(int frame=0;frame<4;++frame)RenderFrame();rect=Hooks::ItemRects.at(item);view=Hooks::Browser;
                    }
                    const ImVec4 visible{std::max(rect.x,view.x),std::max(rect.y,view.y),std::min(rect.z,view.z),std::min(rect.w,view.w)};
                    if(visible.z-visible.x<20||visible.w-visible.y<20){PreviewCapture=output/"docked-bay-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Docked Item Bay has no usable drag surface: "+nlohmann::json{{"Item",item},{"Rect",{rect.x,rect.y,rect.z,rect.w}},{"View",{view.x,view.y,view.z,view.w}}}.dump());}return center(visible);
                };
                drag(visibleItemCenter(path),center(Hooks::AuthoringSource));
                // Choose a fixture on the first A-Z row in every workspace,
                // rather than an old discovery-order index now off-screen.
                const auto appearancePath=items[10].at("Path").get<std::string>();drag(visibleItemCenter(appearancePath),center(Hooks::AuthoringAppearance));
                check(ItemAuthoringPanel::Drafts[0].Source.value("Path",std::string{})==path&&ItemAuthoringPanel::Drafts[0].Appearance.value("Path",std::string{})==appearancePath,"Transmog source or appearance drop failed");
                check(ItemAuthoringPanel::Drafts[0].Ready,"Source inspection was not correlated");check(ItemAuthoringPanel::Drafts[0].Source.value("Masterwork",false),"Dropping a MW item lost its shared placard treatment");
                PreviewCapture=output/"transmog-filled.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::CreationTab),false,3);mouse(center(Hooks::CreationTab),true);mouse(center(Hooks::CreationTab),false,4);
                if(ItemAuthoringPanel::Active!=1){std::ofstream debug(output/"tab-debug.txt");const auto r=Hooks::CreationTab;debug<<r.x<<","<<r.y<<","<<r.z<<","<<r.w<<" mouse "<<Hooks::Mouse.x<<","<<Hooks::Mouse.y;PreviewCapture=output/"tab-failed.png";RenderFrame();PreviewCapture.clear();throw std::runtime_error("Creation tab did not open");}
                drag(visibleItemCenter(appearancePath),center(Hooks::AuthoringSource));
                check(ItemAuthoringPanel::Drafts[1].Source.value("Path",std::string{})==appearancePath&&ItemAuthoringPanel::Drafts[0].Source.value("Path",std::string{})==path,"Creation changed the independent transmog source");
                std::snprintf(ItemAuthoringPanel::Drafts[1].Editor.data(),ItemAuthoringPanel::Drafts[1].Editor.size(),"%s",R"({"PowerLevel": 10, "@row/WeaponStats/DamageMultiplier": 3.5})");
                PreviewCapture=output/"creation-filled.png";RenderFrame();PreviewCapture.clear();
                ItemAuthoringPanel::Submit(ItemAuthoringPanel::Drafts[1],ItemAuthoring::Request(ItemAuthoringPanel::Drafts[1],ItemAuthoring::Mode::Creation,"",true));for(int i=0;i<4;++i)RenderFrame();
                check(authoringRequest.value("Action",std::string{})=="PrepareClone"&&authoringRequest["StatOverrides"]["WeaponStats"]["DamageMultiplier"]==3.5&&!ItemAuthoringPanel::Drafts[1].Prepared.empty(),"Creation JSONC preview lost its edited native stats");
                CurrentPage=Page::Recipes;for(int i=0;i<4;++i)RenderFrame();
                drag(visibleItemCenter(path),center(Hooks::Inputs));
                check(RecipeStudioPanel::State().Inputs.size()==1,"Recipe input drop failed");
                drag(visibleItemCenter(path),center(Hooks::Outputs));
                check(RecipeStudioPanel::State().Outputs.size()==1,"Recipe output drop failed");
                check(RecipeStudioPanel::State().Inputs[0]["ItemData"]==path&&RecipeStudioPanel::State().Outputs[0]["ItemData"]==path,"Recipe drop changed item identity");
                RecipeStudioPanel::State().Inputs=nlohmann::json::array();RecipeStudioPanel::State().Outputs=nlohmann::json::array();
                ItemGridPicker::AddToCart(items[0]);ItemGridPicker::SharedCart.SetQuantity(path,7);SharedCartVisible=true;
                for(int i=0;i<4;++i)RenderFrame();
                // Keep the floating cart from covering the card this fixture drags.
                ImGui::SetWindowPos("Your cart",ImVec2(MainSurfacePosition.x+8,MainSurfacePosition.y+8));
                for(int i=0;i<4;++i)RenderFrame();
                const auto second=appearancePath;
                check(Hooks::ItemRects.contains(second),"Recipe bay item is missing its shared drag surface");
                PreviewCapture=output/"shared-cart-before.png";RenderFrame();PreviewCapture.clear();
                // Scrolling the source can reposition the floating cart; read its target afterwards.
                const auto sharedCartSource=visibleItemCenter(second);
                const ImVec2 sharedCartTarget((Hooks::Cart.x+Hooks::Cart.z)*.5f,Hooks::Cart.y+12.f);
                drag(sharedCartSource,sharedCartTarget,"Item");
                if(ItemGridPicker::SharedCart.Entries().size()!=2){
                    PreviewCapture=output/"shared-cart-failed.png";RenderFrame();PreviewCapture.clear();
                    std::ofstream debug(output/"shared-cart-debug.txt");const auto from=center(Hooks::ItemRects.at(second)),to=center(Hooks::Cart);
                    debug<<"from="<<from.x<<","<<from.y<<" to="<<to.x<<","<<to.y<<" entries="<<ItemGridPicker::SharedCart.Entries().size()<<" status="<<ItemGridPicker::CartStatus;
                }
                check(ItemGridPicker::SharedCart.Entries().size()==2,"Recipe bay could not stage an item into the shared cart");
                PreviewCapture=output/"shared-cart.png";RenderFrame();PreviewCapture.clear();
                CurrentPage=Page::Creation;for(int i=0;i<4;++i)RenderFrame();
                check(ItemGridPicker::SharedCart.Entries().size()==2&&ItemGridPicker::SharedCart.Entries()[0].Quantity==7,"Changing workspaces lost shared cart contents or quantities");
                CurrentPage=Page::Items;for(int i=0;i<4;++i)RenderFrame();
                check(ItemGridPicker::SharedCart.Entries().size()==2,"Item Service did not use the shared cart");
                const auto stagedCart=ItemGridPicker::SharedCart.Payload();
                SpawnToolsPanel::CartRecipientsChosen=true;
                SpawnToolsPanel::CartRecipients={{"preview-player","Local player"},{"preview-other","Other player"}};
                snapshot["Players"].push_back({{"Path","preview-other"},{"Name","Other player"}});
                for(int i=0;i<3;++i)RenderFrame();
                check(Hooks::RecipientRemove.contains("preview-other"),"Selected recipient has no remove control");
                mouse(center(Hooks::RecipientRemove.at("preview-other")),true);mouse(Hooks::Mouse,false,3);
                check(SpawnToolsPanel::EffectiveCartRecipients().size()==1&&ItemGridPicker::SharedCart.Payload()==stagedCart,"Removing a recipient failed or changed cart items");
                PreviewCapture=output/"cart-recipient-remove.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::RecipientsClear),true);mouse(Hooks::Mouse,false,3);
                check(SpawnToolsPanel::EffectiveCartRecipients().empty()&&SpawnToolsPanel::SelectedPlayer.empty()&&ItemGridPicker::SharedCart.Payload()==stagedCart,"Clear recipients failed or changed cart items");
                snapshot["Players"].erase(snapshot["Players"].end()-1);
                SpawnToolsPanel::CartRecipientsChosen=false;SpawnToolsPanel::SelectedPlayer="preview-player";
                SharedCartVisible=false;ItemGridPicker::ClearSharedCart();
                CurrentPage=Page::Map;for(int i=0;i<6;++i)RenderFrame();
                check(MapPanel::Data.Projection.Valid()&&MapPanel::Data.Texture&&MapPanel::Data.Texture->Status==ImTextureStatus_OK,"Map did not load native-format image and alignment");
                check(Hooks::MapPartyWindow.y>=Hooks::Map.w&&Hooks::MapPartyWindow.x>=Hooks::Map.x-1&&Hooks::MapPartyWindow.z<=Hooks::Map.z+1,"Party must occupy a separate section below the map");
                const auto partyBefore=Hooks::MapPartyWindow;for(int i=0;i<12;++i)RenderFrame();
                check(std::abs(Hooks::MapPartyWindow.w-partyBefore.w)<1&&std::abs(Hooks::MapPartyWindow.y-partyBefore.y)<1,"Docked party section drifted between frames");
                PreviewCapture=output/"world-party-docked.png";RenderFrame();PreviewCapture.clear();
                check(Hooks::MapPartyRows.contains("preview-other"),"Map party list omitted a connected member");
                mapPlacement=nlohmann::json::object();
                mouse(center(Hooks::MapPartyRows.at("preview-other")),true);mouse(Hooks::Mouse,false,3);
                check(MapPanel::Data.PartySelection=="preview-other"&&mapPlacement.empty()&&!MapPanel::Data.Popup,"Party LMB did not select without issuing travel");
                const auto partyMenu=[&]{mouse(center(Hooks::MapPartyRows.at("preview-other")),false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<3;++i)RenderFrame();};
                partyMenu();const auto contextBefore=Hooks::MapPartyContext;
                for(int i=0;i<120;++i)RenderFrame();
                check(std::abs((Hooks::MapPartyContext.z-Hooks::MapPartyContext.x)-(contextBefore.z-contextBefore.x))<1&&std::abs((Hooks::MapPartyContext.w-Hooks::MapPartyContext.y)-(contextBefore.w-contextBefore.y))<1,"Party context menu self-resized over repeated frames");
                check(Hooks::MapPartyContext.y>=0&&Hooks::MapPartyContext.w<=ImGui::GetIO().DisplaySize.y&&Hooks::MapPartyContext.z<=ImGui::GetIO().DisplaySize.x,"Party menu escaped the viewport");
                mouse(center(Hooks::MapPartyTeleport),true);mouse(Hooks::Mouse,false,3);
                check(mapPlacement.empty()&&MapPanel::Data.PartyTarget=="preview-other"&&!MapPanel::Data.PartyRecall,"Party menu must require confirmation before teleport");
                PreviewCapture=output/"map-party-confirm.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::MapPartyCancel),true);mouse(Hooks::Mouse,false,3);check(mapPlacement.empty(),"Cancelled party travel submitted a mutation");
                partyMenu();mouse(center(Hooks::MapPartyRecall),true);mouse(Hooks::Mouse,false,3);
                mouse(center(Hooks::MapPartyConfirm),true);mouse(Hooks::Mouse,false,4);
                check(mapPlacement.value("Player",std::string{})=="preview-other"&&mapPlacement.value("TargetPlayer",std::string{})=="preview-player"&&!mapPlacement.contains("TargetLocation"),"Recall did not preserve member-to-host identities");
                mapPlacement=nlohmann::json::object();
                partyMenu();mouse(center(Hooks::MapPartyTeleport),true);mouse(Hooks::Mouse,false,3);
                mouse(center(Hooks::MapPartyConfirm),true);mouse(Hooks::Mouse,false,4);
                check(mapPlacement.value("Player",std::string{})=="preview-player"&&mapPlacement.value("TargetPlayer",std::string{})=="preview-other","Teleport to reversed the moving and destination players");
                const auto savedPartyAuthority=MapPanel::Data.Snapshot["CanBuildAndTeleport"];MapPanel::Data.Snapshot["CanBuildAndTeleport"]=false;
                partyMenu();mapPlacement=nlohmann::json::object();mouse(center(Hooks::MapPartyRecall),true);mouse(Hooks::Mouse,false,3);
                check(mapPlacement.empty(),"Party menu issued travel without authority");
                mouse(ImVec2(-100,-100),true);mouse(Hooks::Mouse,false,3);MapPanel::Data.Snapshot["CanBuildAndTeleport"]=savedPartyAuthority;
                MapPanel::Data.Center={.5,.5};for(int i=0;i<3;++i)RenderFrame();
                {
                    const auto savedMapCache=HelpyMapCache::Current();auto& cache=HelpyMapCache::Current();
                    const std::string fixture=R"({"source":"RuneScape: Dragonwilds Wiki","licence":"CC BY-NC-SA 3.0","built":"2026-10-16","groups":[{"id":"mining","label":"Ores and rocks","categories":[{"name":"Iron","points":[[198000,98000],[208000,98000]]}]},{"id":"trees","label":"Trees","categories":[{"name":"Oak","points":[[190000,108000]]}]}]})";
                    cache.Data=std::make_shared<MapFilters::Dataset>(MapFilters::Parse(fixture));cache.Filters={};cache.CachedBuild="CL-251392";++cache.Revision;
                    std::strcpy(MapPanel::Data.MarkerSearch,"iron");for(int i=0;i<3;++i)RenderFrame();
                    check(Hooks::MapReferenceMatches==2&&Hooks::MapReferenceClusters>0,"Map reference search must filter cached types without a native census");
                    PreviewCapture=output/"map-resource-search.png";RenderFrame();PreviewCapture.clear();
                    Hooks::MapForceGroupsOpen=true;mouse(center(Hooks::MapFiltersButton),true);mouse(Hooks::Mouse,false,3);
                    check(Hooks::MapCategoryControls.contains("mining:Iron"),"Resource filter category control missing");
                    PreviewCapture=output/"map-resource-filters.png";RenderFrame();PreviewCapture.clear();
                    mouse(center(Hooks::MapCategoryControls.at("mining:Iron")),true);mouse(Hooks::Mouse,false,3);
                    check(cache.Filters.Hidden.contains("mining:Iron")&&Hooks::MapReferenceMatches==0,"Map category checkbox did not remove only its reference layer");
                    check(Hooks::MapFiltersClose.w<=height&&Hooks::MapFiltersClose.z<=width,"Map filter close control escaped the viewport");
                    mouse(center(Hooks::MapFiltersClose),true);mouse(Hooks::Mouse,false,3);Hooks::MapForceGroupsOpen=false;
                    MapPanel::Data.MarkerSearch[0]=0;for(int i=0;i<2;++i)RenderFrame();check(Hooks::MapReferenceMatches==1,"Clearing map query did not retain the hidden Iron filter while showing Oak");
                    cache=savedMapCache;++cache.Revision;HelpyMapCache::SaveFilters();for(int i=0;i<2;++i)RenderFrame();
                }
                // Keep the ground fixture away from selectable player/marker pins.
                const ImVec2 mapCenter{Hooks::Map.x+(Hooks::Map.z-Hooks::Map.x)*.4f,Hooks::Map.y+(Hooks::Map.w-Hooks::Map.y)*.65f};
                const auto expectedMapPoint=MapPanel::Data.Projection.ToWorld(MapPanel::Data.View.ToUV({std::floor(mapCenter.x)-Hooks::Map.x,std::floor(mapCenter.y)-Hooks::Map.y}));
                check(Hooks::Map.z-Hooks::Map.x>Hooks::Map.w-Hooks::Map.y,"Map still renders as a narrow square instead of a wide viewport");
                mouse(mapCenter,true);mouse(mapCenter,false,3);
                check(MapPanel::Data.HasPoint&&!MapPanel::Data.Popup,"Left selection unexpectedly opened map actions");
                check(Hooks::MapPartyRows.contains("preview-other"),"Map party list did not show the connected member");
                mouse(mapCenter,false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<3;++i)RenderFrame();
                check(MapPanel::Data.Popup,"Right-click did not open map placement");
                const auto popupBefore=Hooks::MapPopupWindow;for(int i=0;i<120;++i)RenderFrame();
                check(std::abs((Hooks::MapPopupWindow.z-Hooks::MapPopupWindow.x)-(popupBefore.z-popupBefore.x))<1&&std::abs((Hooks::MapPopupWindow.w-Hooks::MapPopupWindow.y)-(popupBefore.w-popupBefore.y))<1,"Map options popup shrank over repeated frames");
                const auto mapPopupCenter=ImGui::GetMainViewport()->GetWorkCenter();
                check(std::abs((Hooks::MapPopupWindow.x+Hooks::MapPopupWindow.z)*.5f-mapPopupCenter.x)<1&&std::abs((Hooks::MapPopupWindow.y+Hooks::MapPopupWindow.w)*.5f-mapPopupCenter.y)<1,"Map action details must be centered in Helpy's viewport");
                MapPanel::Data.Definition=definitions[16];MapPanel::Data.Kind=2;MapPanel::Data.Permanent=false;for(int i=0;i<3;++i)RenderFrame();
                for(int i=0;i<20&&(MapPanel::Data.ProbePending||MapPanel::Data.ProbeWanted||!MapPanel::Data.Ground.value("GroundAvailable",false));++i)RenderFrame();
                check(std::abs((Hooks::MapOperationRow.x+Hooks::MapOperationRow.z)-(Hooks::MapOptionsBody.x+Hooks::MapOptionsBody.z))<3,"Map operation controls are not centered");
                check(std::abs(Hooks::MapSearchField.x-Hooks::MapOptionsBody.x)<2&&std::abs(Hooks::MapSearchField.z-Hooks::MapOptionsBody.z)<2,"Map search field does not fill the symmetric body");
                PreviewCapture=output/"map-spawn-ready.png";RenderFrame();PreviewCapture.clear();
                check(Hooks::MapSpawn.w<=height,"Map action footer escaped the viewport");
                mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);
                if(mapPlacement.empty()){std::ofstream debug(output/"map-spawn-debug.txt");debug<<"operation="<<MapPanel::Data.Operation<<" ground="<<MapPanel::Data.Ground.dump()<<" probe="<<MapPanel::Data.ProbePending<<" wanted="<<MapPanel::Data.ProbeWanted<<" selected="<<SpawnToolsPanel::SelectedPlayer<<" button="<<Hooks::MapSpawn.x<<","<<Hooks::MapSpawn.y<<","<<Hooks::MapSpawn.z<<","<<Hooks::MapSpawn.w;}
                check(!mapPlacement.empty()&&mapPlacement["Resource"]==true&&mapPlacement["Permanent"]==false,"Map did not submit the temporary resource choice");
                check(std::abs(mapPlacement["TargetLocation"]["X"].get<double>()-expectedMapPoint.X)<1&&std::abs(mapPlacement["TargetLocation"]["Y"].get<double>()-expectedMapPoint.Y)<1,"Map click changed the selected world position");
                mouse(mapCenter,false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<3;++i)RenderFrame();
                check(MapPanel::Data.Popup,"Map placement could not be opened again");
                MapPanel::Data.Definition=definitions[16];MapPanel::Data.Kind=2;MapPanel::Data.Permanent=true;for(int i=0;i<3;++i)RenderFrame();
                PreviewCapture=output/"map-placement.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);
                check(mapPlacement["Resource"]==true&&mapPlacement["Permanent"]==true,"Map did not submit the permanent resource choice");
                mouse(center(Hooks::Map),false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<5;++i)RenderFrame();
                MapPanel::Data.Operation=1;MapPanel::Data.Buildings=nlohmann::json::array();MapPanel::Data.BuildingsWanted=false;MapPanel::Data.BuildingsMore=false;MapPanel::Data.BuildingsOffset=0;for(int i=0;i<5;++i)RenderFrame();
                mouse(center(Hooks::BuildingBrowse),true);mouse(center(Hooks::BuildingBrowse),false,4);
                check(MapPanel::Data.Buildings.size()==2&&MapPanel::Data.Ground.value("GroundAvailable",false),"Opening an empty native building menu did not request its catalogue");
                check(MapPanel::Data.BuildingBrowserOpen&&Hooks::BuildingCards.contains("/Preview/Buildings/IronChest.IronChest"),"Expanded native building menu did not expose the chest card");
                mouse(center(Hooks::BuildingCards.at("/Preview/Buildings/IronChest.IronChest")),true);mouse(center(Hooks::BuildingCards.at("/Preview/Buildings/IronChest.IronChest")),false);
                check(MapPanel::Data.Building.value("Name",std::string{})=="Iron Chest","Building icon card did not select the chest");
                PreviewCapture=output/"map-building-browser.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::BuildingUse),true);mouse(center(Hooks::BuildingUse),false,4);
                MapPanel::Data.Permanent=true;for(int i=0;i<3;++i)RenderFrame();
                const auto validGround=MapPanel::Data.Ground;MapPanel::Data.Ground={{"GroundAvailable",false},{"Error","Ground is unavailable at this point."}};mapPlacement=nlohmann::json::object();
                for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"map-building-blocked.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);check(mapPlacement.empty(),"Unloaded ground sent a building mutation");
                MapPanel::Data.Ground=validGround;for(int i=0;i<3;++i)RenderFrame();
                PreviewCapture=output/"map-buildings.png";RenderFrame();PreviewCapture.clear();mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);
                check(mapPlacement["Action"]=="SpawnBuilding"&&mapPlacement["Permanent"]==true&&mapPlacement["Building"]=="/Preview/Buildings/IronChest.IronChest","Map building placement lost its piece or save mode");
                for(int i=0;i<4;++i)RenderFrame();check(MapPanel::Data.PlacementResult.value("Active",false),"Building placement receipt was not shown");
                PreviewCapture=output/"map-building-confirmed.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::Map),false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<5;++i)RenderFrame();
                MapPanel::Data.Operation=1;MapPanel::Data.Prefab={{"schema","rsdwtools.buildings.v1"},{"pieces",nlohmann::json::array({{{"piece_id",1},{"piece_data_name","/Preview/Buildings/Wall.Wall"},{"x",0},{"y",0},{"z",0}},{{"piece_id",2},{"piece_data_name","/Preview/Buildings/IronChest.IronChest"},{"x",100},{"y",0},{"z",0}}})}};
                MapPanel::Data.PrefabName="Sample house.json";MapPanel::Data.Yaw=90;for(int i=0;i<4;++i)RenderFrame();
                PreviewCapture=output/"map-prefab-placement.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);
                check(mapPlacement["Action"]=="ImportBuildings"&&mapPlacement["Document"]["pieces"].size()==2&&mapPlacement["Yaw"]==90&&mapPlacement["Generation"]==1,"Prefab selection lost its export, rotation or world generation");
                for(int i=0;i<4;++i)RenderFrame();check(MapPanel::Data.PlacementResult.value("Active",false),"Prefab receipt was not shown");
                MapPanel::Data.Prefab=nlohmann::json::object();MapPanel::Data.PrefabName.clear();
                mouse(center(Hooks::Map),false);Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<5;++i)RenderFrame();
                MapPanel::Data.Operation=2;for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"map-teleport.png";RenderFrame();PreviewCapture.clear();
                check(Hooks::MapPopupWindow.w-Hooks::MapPopupWindow.y<=HelpyImGuiTheme::Current.Y(410),"Teleport options retained the tall spawning layout");
                mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);
                check(mapPlacement["Action"]=="MapTeleport"&&mapPlacement["Player"]=="preview-player"&&mapPlacement["TargetLocation"]["X"]==MapPanel::Data.Point.X,"Map teleport lost the named player or selected point");
                const auto probesBeforeTravel=mapProbeCount;
                MapPanel::Data.NextGroundRead={};
                mouse(center(Hooks::MapLodestone),false,3);mouse(center(Hooks::MapLodestone),true);mouse(center(Hooks::MapLodestone),false,5);
                check(!MapPanel::Data.Popup&&MapPanel::Data.HasPoint,"LMB lodestone selection opened actions");
                Hooks::RightDown=true;RenderFrame();Hooks::RightDown=false;for(int i=0;i<5;++i)RenderFrame();
                check(MapPanel::Data.Popup&&MapPanel::Data.Operation==2&&MapPanel::Data.NearMarker&&MapPanel::Data.Point.X==230000,"Lodestone click did not select its teleport destination");
                check(MapPanel::Data.Ground.value("GroundAvailable",false)&&MapPanel::Data.Ground.at("Location")[2]==1234,"Selected teleport point lost its independent native-height reply");
                check(mapProbeCount==probesBeforeTravel&&!MapPanel::Data.ProbeWanted&&!MapPanel::Data.ProbePending,"Repeat travel unnecessarily queued a placement-only ground preview");
                check(Hooks::MapSelected.z>Hooks::MapSelected.x,"Selected map point has no marker");
                PreviewCapture=output/"map-lodestone.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::MapSpawn),true);mouse(center(Hooks::MapSpawn),false);
                check(mapPlacement.value("NearMarker",false),"Lodestone teleport did not request a nearby safe landing");
                mouse(ImVec2(-100,-100),false);Hooks::MouseEnabled=false;
                MapPanel::Data.SpawnPending=999;MapPanel::Data.TravelAction=true;MapPanel::Data.CancelSent=false;
                MapPanel::Data.ActionRequested=std::chrono::steady_clock::now()-std::chrono::seconds(5);previewTravelWaiting=true;
                snapshot["_RequestId"]=uint64_t(999);snapshot["_InProgress"]=true;
                snapshot["MapTravel"]={{"Phase","Preparing"},{"ElapsedSeconds",5},{"Committed",false}};
                snapshot["Status"]="Loading destination terrain...";
                for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"map-travel-progress.png";RenderFrame();PreviewCapture.clear();
                check(MapPanel::Data.SpawnPending==999&&MapPanel::Data.TravelAction,"Travel progress completed a pending map action");
                snapshot["MapTravel"]={{"Phase","Travelling"},{"ElapsedSeconds",5},{"Committed",true}};
                snapshot["Status"]="Native travel in progress; waiting for confirmed arrival...";
                PreviewCapture=output/"map-travel-arriving.png";RenderFrame();PreviewCapture.clear();
                detailReceipts[999]={{"Status","Arrival confirmed by preview fixture."}};previewTravelWaiting=false;
                RenderFrame();check(!MapPanel::Data.SpawnPending&&!MapPanel::Data.TravelAction,"Final arrival receipt did not clear travel progress");
                snapshot.erase("MapTravel");snapshot.erase("_RequestId");snapshot.erase("_InProgress");snapshot["Status"]="Sample data preview - game actions disabled.";
                mouse(center(Hooks::Map),false,3);MapPanel::Data.HoverStableAt=std::chrono::steady_clock::now()-std::chrono::seconds(1);MapPanel::Data.NextGroundRead={};
                for(int i=0;i<4;++i)RenderFrame();check(MapPanel::Data.HoverGround.value("GroundAvailable",false),"Hover did not receive its independent native ground-height response");
                PreviewCapture=output/"map-native-ground-z.png";RenderFrame();PreviewCapture.clear();
                mouse(ImVec2(-100,-100),false);Hooks::MouseEnabled=false;
                for(const auto section:{HelpyNavigation::SpawnSection::Npcs,HelpyNavigation::SpawnSection::Ai}){
                    CurrentPage=Page::Spawns;PreviewWantedSpawn=section;for(int i=0;i<4;++i)RenderFrame();check(CurrentSpawn==section,"Requested spawn section did not render");
                    PreviewCapture=output/(section==HelpyNavigation::SpawnSection::Npcs?"spawns-npcs.png":"spawns-ai.png");RenderFrame();PreviewCapture.clear();
                }
                // The crash used a cached index after an asynchronous empty overlay.
                {SpawnStudioPanel::State state;state.ShowHidden=true;
                    auto rows=nlohmann::json::array({{{"Key","CrashAI"},{"Type","AI"}},{{"Key","CrashNPC"},{"Type","NPC"}}});
                    SpawnStudioPanel::RefreshMatches(state,rows,500,1,false,true);check(state.Matches==std::vector<size_t>{1},"Spawn match fixture did not build");
                    SpawnStudioPanel::RefreshMatches(state,nlohmann::json::array(),500,2,false,true);check(state.Matches.empty(),"Empty catalog retained stale spawn indices");
                    std::swap(rows[0],rows[1]);SpawnStudioPanel::RefreshMatches(state,rows,500,3,false,true);check(state.Matches==std::vector<size_t>{0},"Same host revision missed reordered spawn rows");
                    rows[0]={{"Key","ReplacementAI"},{"Type","AI"}};SpawnStudioPanel::RefreshMatches(state,rows,500,4,false,true);check(state.Matches.empty(),"Equal-sized catalog replacement retained spawn membership");
                    rows=nlohmann::json::array({7});SpawnStudioPanel::RefreshMatches(state,rows,500,5,false,true);check(state.Matches.empty(),"Malformed spawn row was not excluded");
                }
                // Same hide/details behavior for resources, NPCs and enemies.
                for(const auto section:{HelpyNavigation::SpawnSection::Resources,HelpyNavigation::SpawnSection::Npcs,HelpyNavigation::SpawnSection::Ai}){
                    CurrentPage=Page::Spawns;PreviewWantedSpawn=section;for(int i=0;i<5;++i)RenderFrame();
                    auto& state=section==HelpyNavigation::SpawnSection::Resources?SpawnStudioPanel::Resources:section==HelpyNavigation::SpawnSection::Npcs?SpawnStudioPanel::Npcs:SpawnStudioPanel::Enemies;
                    const auto key=section==HelpyNavigation::SpawnSection::Resources?"Resource0":section==HelpyNavigation::SpawnSection::Npcs?"NPC0":"AI0";
                    const auto row=std::find_if(definitions.begin(),definitions.end(),[&](const auto& entry){return entry.value("Key",std::string{})==key;});
                    check(row!=definitions.end(),"Missing spawn browser fixture");SpawnBrowserSettings::Choices.Set(*row,false);++SpawnBrowserSettings::Revision;
                    state.ShowHidden=false;state.Selected=key;state.Rebuild=true;for(int i=0;i<3;++i)RenderFrame();
                    check(Hooks::SpawnDetails==key,"Selected spawn details were not rendered");
                    PreviewCapture=output/(std::string("spawn-details-")+key+".png");RenderFrame();PreviewCapture.clear();
                    SpawnStudioPanel::SetHidden(state,*row,true);for(int i=0;i<3;++i)RenderFrame();
                    check(!state.Selected.size()&&std::none_of(state.Matches.begin(),state.Matches.end(),[&](size_t at){return SpawnToolsPanel::UiSnapshot["Definitions"][at].value("Key",std::string{})==key;}),"Hidden spawn remained visible or selected");
                    state.ShowHidden=true;state.Rebuild=true;for(int i=0;i<3;++i)RenderFrame();
                    check(std::any_of(state.Matches.begin(),state.Matches.end(),[&](size_t at){return SpawnToolsPanel::UiSnapshot["Definitions"][at].value("Key",std::string{})==key;}),"Show hidden did not recover the spawn entry");
                    SpawnStudioPanel::SetHidden(state,*row,false);state.ShowHidden=false;state.Rebuild=true;for(int i=0;i<3;++i)RenderFrame();
                }
                for(const auto section:{HelpyNavigation::ToolSection::ItemCache,HelpyNavigation::ToolSection::Maintenance,HelpyNavigation::ToolSection::Cleanup}){
                    CurrentPage=Page::Tools;PreviewWantedTool=section;for(int i=0;i<4;++i)RenderFrame();check(CurrentTool==section,"Requested tools section did not render");
                    PreviewCapture=output/(section==HelpyNavigation::ToolSection::ItemCache?"tools-item-cache.png":section==HelpyNavigation::ToolSection::Maintenance?"tools-maintenance.png":"tools-cleanup.png");RenderFrame();PreviewCapture.clear();
                }
                // Exercise the second native window/swapchain with the shared
                // context. Input remains synthetic; no OS cursor movement.
                CurrentPage=Page::Creation;ItemGridPicker::DetachedBay=true;
                RenderFrame();check(m_bayWindow&&m_baySwapChain&&m_bayTarget,"Detached Item Bay failed to create native rendering resources");
                RECT mainDesktop{};GetWindowRect(m_hwnd,&mainDesktop);
                SetWindowPos(m_bayWindow,nullptr,mainDesktop.left-740,mainDesktop.top,700,680,SWP_NOZORDER|SWP_NOACTIVATE);
                HelpyIconPacks::Open=HelpyIconPacks::Detached=true;RenderFrame();
                check(m_cacheWindow&&m_cacheTarget&&m_bayTarget,"Item Bay and icon cache must render simultaneously");
                SetWindowPos(m_cacheWindow,nullptr,mainDesktop.right+20,mainDesktop.top,520,480,SWP_NOZORDER|SWP_NOACTIVATE);
                RenderFrame();CapturePreview(m_device,m_context,m_cacheSwapChain,output/"icon-cache-three-windows.png");
                const auto bayHandle=m_bayWindow,cacheHandle=m_cacheWindow;const auto selected=ItemGridPicker::Bay.Selected;
                const auto checkWindowControls=[&](HWND window){
                    constexpr LONG_PTR controls=WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX|WS_THICKFRAME;
                    check((GetWindowLongPtrW(window,GWL_STYLE)&controls)==controls,"Detached windows need minimize, maximize/restore and close controls");
                    SendMessageW(window,WM_SYSCOMMAND,SC_MAXIMIZE,0);RenderFrame();check(IsZoomed(window),"Detached window did not maximize");
                    SendMessageW(window,WM_SYSCOMMAND,SC_RESTORE,0);RenderFrame();check(!IsZoomed(window),"Detached window did not restore its size");
                };
                checkWindowControls(m_bayWindow);checkWindowControls(m_cacheWindow);
                SendMessageW(m_bayWindow,WM_SYSCOMMAND,SC_MINIMIZE,0);SendMessageW(m_cacheWindow,WM_SYSCOMMAND,SC_MINIMIZE,0);RenderFrame();
                check(HelpyTaskbar::Current.Count()==2&&!IsWindowVisible(m_bayWindow)&&!IsWindowVisible(m_cacheWindow),"Detached minimize must hide to Helpy taskbar");
                PreviewCapture=output/"helpy-taskbar.png";RenderFrame();PreviewCapture.clear();
                mouse(center(Hooks::AuthoringButtons.at("Restore Item Bay")),false);mouse(center(Hooks::AuthoringButtons.at("Restore Item Bay")),true);mouse(center(Hooks::AuthoringButtons.at("Restore Item Bay")),false,3);
                mouse(center(Hooks::AuthoringButtons.at("Restore cache")),false);mouse(center(Hooks::AuthoringButtons.at("Restore cache")),true);mouse(center(Hooks::AuthoringButtons.at("Restore cache")),false,3);
                check(HelpyTaskbar::Current.Count()==0&&m_bayWindow==bayHandle&&m_cacheWindow==cacheHandle&&ItemGridPicker::Bay.Selected==selected,"Taskbar restore must preserve windows and item selection");
                const auto point=MapPanel::Data.Point;const auto zoom=MapPanel::Data.Zoom;DetachedWorkspaces={true,true};RenderFrame();
                check(m_workspaces[0].Window&&m_workspaces[1].Window&&m_workspaces[0].Target&&m_workspaces[1].Target,"Map and Recipes did not create independent native surfaces");
                checkWindowControls(m_workspaces[0].Window);checkWindowControls(m_workspaces[1].Window);
                SetWindowPos(m_workspaces[0].Window,nullptr,mainDesktop.left-1050,mainDesktop.top+50,1000,700,SWP_NOZORDER|SWP_NOACTIVATE);
                SetWindowPos(m_workspaces[1].Window,nullptr,mainDesktop.right+50,mainDesktop.top+80,900,700,SWP_NOZORDER|SWP_NOACTIVATE);RenderFrame();
                CapturePreview(m_device,m_context,m_workspaces[0].Swap,output/"map-detached.png");CapturePreview(m_device,m_context,m_workspaces[1].Swap,output/"recipes-detached.png");
                SendMessageW(m_workspaces[0].Window,WM_SYSCOMMAND,SC_MINIMIZE,0);SendMessageW(m_workspaces[1].Window,WM_SYSCOMMAND,SC_MINIMIZE,0);RenderFrame();
                check(HelpyTaskbar::Current.Count()==2&&!IsWindowVisible(m_workspaces[0].Window)&&!IsWindowVisible(m_workspaces[1].Window),"Map/Recipes minimize did not reach taskbar");
                mouse(center(Hooks::AuthoringButtons.at("Restore Map")),false);mouse(center(Hooks::AuthoringButtons.at("Restore Map")),true);mouse(center(Hooks::AuthoringButtons.at("Restore Map")),false,3);
                mouse(center(Hooks::AuthoringButtons.at("Restore Recipes")),false);mouse(center(Hooks::AuthoringButtons.at("Restore Recipes")),true);mouse(center(Hooks::AuthoringButtons.at("Restore Recipes")),false,3);
                check(HelpyTaskbar::Current.Count()==0&&MapPanel::Data.Point.X==point.X&&MapPanel::Data.Point.Y==point.Y&&MapPanel::Data.Zoom==zoom,"Detached Map lost its selection or zoom");
                SendMessageW(m_workspaces[0].Window,WM_CLOSE,0,0);SendMessageW(m_workspaces[1].Window,WM_CLOSE,0,0);RenderFrame();
                check(!m_workspaces[0].Window&&!m_workspaces[1].Window&&!DetachedWorkspaces[0]&&!DetachedWorkspaces[1]&&m_bayWindow,"Closing Map/Recipes must dock without closing other windows");
                SendMessageW(m_cacheWindow,WM_CLOSE,0,0);RenderFrame();
                check(!m_cacheWindow&&!HelpyIconPacks::Detached&&m_bayWindow,"Closing cache must dock it without touching the Item Bay");
                HelpyIconPacks::Open=false;RenderFrame();
                RuntimeDetailsPanel::Request(RuntimeDetailsPanel::Tab::Attributions);for(int i=0;i<4;++i)RenderFrame();
                mouse(center(Hooks::RuntimeDetach),false);mouse(center(Hooks::RuntimeDetach),true);mouse(center(Hooks::RuntimeDetach),false,4);
                check(RuntimeDetailsPanel::Detached&&m_workspaces[2].Window&&m_workspaces[2].Target,"Runtime details did not create a separate native surface");
                checkWindowControls(m_workspaces[2].Window);
                SetWindowPos(m_workspaces[2].Window,nullptr,mainDesktop.left-750,mainDesktop.top+40,680,640,SWP_NOZORDER|SWP_NOACTIVATE);for(int i=0;i<3;++i)RenderFrame();
                check(RuntimeDetailsPanel::Selected==RuntimeDetailsPanel::Tab::Attributions,"Detaching changed the runtime details tab");
                CapturePreview(m_device,m_context,m_workspaces[2].Swap,output/"runtime-details-detached.png");
                SendMessageW(m_workspaces[2].Window,WM_SYSCOMMAND,SC_MINIMIZE,0);RenderFrame();
                check(HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Runtime)&&!IsWindowVisible(m_workspaces[2].Window),"Runtime details did not minimize to the Helpy taskbar");
                mouse(center(Hooks::AuthoringButtons.at("Restore Runtime")),false);mouse(center(Hooks::AuthoringButtons.at("Restore Runtime")),true);mouse(center(Hooks::AuthoringButtons.at("Restore Runtime")),false,4);
                check(IsWindowVisible(m_workspaces[2].Window)&&!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Runtime),"Runtime details did not restore independently");
                mouse(center(Hooks::RuntimeDetach),false);mouse(center(Hooks::RuntimeDetach),true);mouse(center(Hooks::RuntimeDetach),false,4);
                check(!RuntimeDetailsPanel::Detached&&!m_workspaces[2].Window&&RuntimeDetailsPanel::Open&&RuntimeDetailsPanel::Selected==RuntimeDetailsPanel::Tab::Attributions,"Dock back lost the runtime details state");
                mouse(center(Hooks::RuntimeMinimize),false);mouse(center(Hooks::RuntimeMinimize),true);mouse(center(Hooks::RuntimeMinimize),false,3);
                check(HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Runtime)&&RuntimeDetailsPanel::Open&&!RuntimeDetailsPanel::Detached,"Docked Runtime details did not minimize to the Helpy taskbar");
                mouse(center(Hooks::AuthoringButtons.at("Restore Runtime")),false);mouse(center(Hooks::AuthoringButtons.at("Restore Runtime")),true);mouse(center(Hooks::AuthoringButtons.at("Restore Runtime")),false,4);
                check(!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Runtime)&&RuntimeDetailsPanel::Selected==RuntimeDetailsPanel::Tab::Attributions,"Restoring docked Runtime details lost its tab");
                mouse(center(Hooks::RuntimeClose),false);mouse(center(Hooks::RuntimeClose),true);mouse(center(Hooks::RuntimeClose),false,3);
                check(!RuntimeDetailsPanel::Open&&m_bayWindow,"Closing runtime details must preserve the Item Bay");
                RuntimeDetailsPanel::Request();RuntimeDetailsPanel::Detached=true;for(int i=0;i<3;++i)RenderFrame();
                CapturePreview(m_device,m_context,m_workspaces[2].Swap,output/"runtime-details-branded-detached.png");
                SendMessageW(m_workspaces[2].Window,WM_CLOSE,0,0);RenderFrame();
                check(!m_workspaces[2].Window&&!RuntimeDetailsPanel::Open&&!RuntimeDetailsPanel::Detached,"Native runtime close left a phantom details window");
                Hooks::ItemRects.clear();
                for(int i=0;i<4;++i)RenderFrame();
                mouse(center(Hooks::TransmogTab),false,2);mouse(center(Hooks::TransmogTab),true);mouse(center(Hooks::TransmogTab),false,4);
                check(ItemAuthoringPanel::Active==0,"Detached bay test did not select the transmog workspace");
                ItemAuthoringPanel::Drafts[0].SetSource(items[0]);for(int i=0;i<3;++i)RenderFrame();
                const auto bayPath=items[10].at("Path").get<std::string>();
                check(Hooks::ItemRects.contains(bayPath),"Detached Item Bay did not render the shared catalogue");
                drag(center(Hooks::ItemRects.at(bayPath)),center(Hooks::AuthoringSource));
                if(ItemAuthoringPanel::Drafts[0].Source.value("Path",std::string{})!=bayPath){
                    CapturePreview(m_device,m_context,m_baySwapChain,output/"item-bay-drag-failed.png");
                    PreviewCapture=output/"item-bay-main-drag-failed.png";RenderFrame();PreviewCapture.clear();
                    throw std::runtime_error("Cross-window Item Bay drag did not reach the main transmog source");
                }
                ItemDetails::Cache[bayPath].Native={{"Source",bayPath},{"Name",items[10].value("Name",bayPath)},{"Description","Selected item details remain available while detached."},
                    {"Fields",nlohmann::json::array({{{"NativeName","BaseDamage"},{"Value",12},{"HasValue",true}}})}};
                ItemGridPicker::PinDetails(items[10]);Hooks::BayDetailsFacts=0;for(int i=0;i<3;++i)RenderFrame();
                check(ItemGridPicker::Bay.DetailsExpanded&&Hooks::BayDetailsFacts>0,"Detached Item Bay lost the selected-item stats widget");
                CapturePreview(m_device,m_context,m_baySwapChain,output/"item-bay-detached.png");
                const auto selectedBeforeDock=std::string(ItemGridPicker::Bay.Selected);
                mouse(center(Hooks::BayDock),false);mouse(center(Hooks::BayDock),true);mouse(center(Hooks::BayDock),false,4);
                check(!ItemGridPicker::DetachedBay&&!m_bayWindow&&selectedBeforeDock==ItemGridPicker::Bay.Selected,"Dock back must close only the bay and preserve selection");
                check(ItemGridPicker::Bay.DetailsRow.value("Path",std::string{})==bayPath&&ItemDetails::Find(bayPath),"Docking lost selected native inspection details");
                ItemGridPicker::DetachedBay=true;RenderFrame();check(m_bayWindow!=nullptr,"Item Bay could not reopen");
                SendMessageW(m_bayWindow,WM_CLOSE,0,0);RenderFrame();check(!m_bayWindow&&!ItemGridPicker::DetachedBay,"Closing the separate bay must dock it without closing RSMK");
                const auto accentBefore=HelpyImGuiTheme::Current.accent;auto* letterTexture=BrandAccentTexture;
                const auto epochBefore=HelpyRuntimePreferences::IconCacheEpoch.load();
                HelpyImGuiTheme::Current.accent={0.25f,0.65f,1.0f,1.0f};PreviewCapture=output/"logo-accent-blue.png";RenderFrame();PreviewCapture.clear();
                check(BrandAccentTexture==letterTexture&&letterTexture&&HelpyRuntimePreferences::IconCacheEpoch.load()==epochBefore,"Logo recoloring must reuse its texture and not invalidate item icons");
                HelpyImGuiTheme::Current.accent=accentBefore;
                mouse(ImVec2(-100,-100),false);Hooks::MouseEnabled=false;
                // A failed read on one page must not poison another destination.
                const auto normalRead=SpawnToolRequests::RemoteReadQuick;
                unsigned statusReads=0;SpawnToolRequests::RemoteReadQuick=[&](uint64_t&,int category,nlohmann::json&)->bool{if(category==-2)++statusReads;throw std::runtime_error("Preview host read failure");};CurrentPage=Page::Items;
                RenderFrame();check(!PageErrors[0].empty(),"Malformed page data was not isolated");
                check(!ModsPanel::ServerError.empty()&&ModsPanel::ServerSnapshot.empty(),"Failed server reads must clear stale authority status without escaping the frame");
                ModsPanel::UpdateServerComparison();check(statusReads==1,"Failed server status reads must wait before retrying");
                SpawnToolRequests::RemoteReadQuick=normalRead;
                ModsPanel::ServerRetry={};
                CurrentPage=Page::Tools;PreviewWantedTool=HelpyNavigation::ToolSection::Maintenance;for(int i=0;i<3;++i)RenderFrame();
                check(PageErrors[static_cast<size_t>(Page::Tools)].empty(),"A failed page prevented navigation to tools");
                check(!PageErrors[0].empty(),"Page error state should persist until explicitly retried");PageErrors[0].clear();
            }
            if(width>=1200&&height>=850){
                namespace Hooks=HelpyPreviewHooks;const auto check=[](bool okay,const char* message){if(!okay)throw std::runtime_error(message);};ImGui::ClosePopupsOverWindow(nullptr,false);CurrentPage=Page::Map;MapPanel::Data.ShowParty=true;MapPanel::Data.PartyDetached=false;HelpyTaskbar::Current.Restore(HelpyTaskbar::Window::Party);auto original=snapshot["Players"];
                const auto equipmentChoice=PlayerPortraitPicker::Choices.Equipment;PlayerPortraitPicker::Choices.Equipment=true;
                const auto compactChoice=PlayerPortraitPicker::Choices.CompactParty;PlayerPortraitPicker::Choices.CompactParty=false;
                const auto powerChoice=PlayerPortraitPicker::Choices.Power;PlayerPortraitPicker::Choices.Power=true;
                // Drain an earlier map receipt before installing this phase's
                // synthetic observation; do not let it overwrite the fixture.
                MapPanel::Data.Next=MapPanel::Clock::now()+std::chrono::seconds(20);for(int i=0;i<3;++i)RenderFrame();
                auto gear=nlohmann::json::array();for(int i=0;i<8;++i)gear.push_back({{"Slot",i},{"Name","Equipped preview"},{"Icon",items[i%items.size()]["Icon"]},{"Durability",{{"Current",i==0?0:100-i*12},{"Maximum",100},{"ObservedUnixMs",PartyMemberView::Now()}}}});
                const auto originalMapPlayers=MapPanel::Data.Snapshot["Players"];
                MapPanel::Data.Snapshot["Players"][0]["Equipment"]={{"Items",gear},{"ObservedUnixMs",PartyMemberView::Now()}};
                MapPanel::Data.Snapshot["Players"][0]["Platform"]="Steam";
                for(const auto* key:{"Health","Stamina","SpecialPower","Hunger","Thirst","RestLevel"})MapPanel::Data.Snapshot["Players"][0]["Stats"][key]={{"Current",73},{"Maximum",100},{"ObservedUnixMs",PartyMemberView::Now()}};
                MapPanel::Data.Snapshot["Players"][0]["Stats"]["PowerLevel"]={{"Value",13},{"ObservedUnixMs",PartyMemberView::Now()}};
                // The synthetic host must publish the same fresh observations:
                // normal map polling/receipt merging may replace its local copy.
                snapshot["Players"]=MapPanel::Data.Snapshot["Players"];SpawnToolsPanel::UiSnapshot["Players"]=snapshot["Players"];
                MapPanel::Data.Next=MapPanel::Clock::now()+std::chrono::seconds(20);for(int i=0;i<8;++i)RenderFrame();PreviewCapture=output/"party-stats-left-gear-right.png";RenderFrame();PreviewCapture.clear();
                const auto gearKey=MapPanel::Data.Snapshot["Players"][0].value("Path",std::string{})+":0";
                const auto memberPath=MapPanel::Data.Snapshot["Players"][0].value("Path",std::string{});
                check(Hooks::PartyPower.contains(memberPath)&&Hooks::PartyPortraits.contains(memberPath),"Party power/portrait stack was not drawn");
                const auto powerRect=Hooks::PartyPower.at(memberPath),portraitRect=Hooks::PartyPortraits.at(memberPath);
                check(Hooks::PartyPlatforms.contains(memberPath)&&Hooks::PartyPlatforms.at(memberPath).y>portraitRect.w,"Player platform must sit beneath its own portrait");
                check(powerRect.w<portraitRect.y&&std::abs(powerRect.x-portraitRect.x)<1&&std::abs(powerRect.z-portraitRect.z)<1,"Power level must be centered above its profile icon without overlapping");
                check(Hooks::PartyDurabilityMeters==8&&Hooks::PartyGear.contains(gearKey),"Party equipped icons did not render native-style durability meters");
                const auto gearRect=Hooks::PartyGear.at(gearKey);check(gearRect.x>Hooks::MapPartyWindow.x+(Hooks::MapPartyWindow.z-Hooks::MapPartyWindow.x)*.3f,"Equipped icons must be on the right of party stats");
                Hooks::MouseEnabled=true;Hooks::MouseDown=false;Hooks::Mouse={(gearRect.x+gearRect.z)*.5f,(gearRect.y+gearRect.w)*.5f};for(int i=0;i<4;++i)RenderFrame();
                check(Hooks::PartyDurabilityDetails,"Equipped-item hover omitted exact durability details");PreviewCapture=output/"party-durability-hover.png";RenderFrame();PreviewCapture.clear();Hooks::MouseEnabled=false;
                PlayerPortraitPicker::Choices.CompactParty=true;Hooks::MouseEnabled=false;for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"party-compact.png";RenderFrame();PreviewCapture.clear();
                const auto compactGear=Hooks::PartyGear.at(gearKey),healthMeter=Hooks::PartyMeters.at(memberPath+":Health");
                check(compactGear.y>healthMeter.w&&healthMeter.z-healthMeter.x<HelpyImGuiTheme::Current.X(230),"Party placards must keep short critical meters above interactive equipment");
                check(!Hooks::PartyMeters.contains(memberPath+":Hunger")&&!Hooks::PartyMeters.contains(memberPath+":Thirst")&&!Hooks::PartyMeters.contains(memberPath+":RestLevel"),"Survival meters belong in party details, not the row");
                const bool oldHoverVitals=PlayerPortraitPicker::Choices.HoverVitals,oldTechnical=PlayerPortraitPicker::Choices.Technical;
                PlayerPortraitPicker::Choices.HoverVitals=true;PlayerPortraitPicker::Choices.Technical=true;
                Hooks::MouseEnabled=true;Hooks::Mouse={(healthMeter.x+healthMeter.z)*.5f,(healthMeter.y+healthMeter.w)*.5f};Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                check(Hooks::PartyDetailSections=="Hunger|Thirst|RestLevel|Skills","Member hover must show only survival gauges and skill levels, regardless of old advanced preferences");
                PreviewCapture=output/"party-survival-skills-hover.png";RenderFrame();PreviewCapture.clear();PlayerPortraitPicker::Choices.HoverVitals=oldHoverVitals;PlayerPortraitPicker::Choices.Technical=oldTechnical;
                Hooks::MouseEnabled=true;Hooks::Mouse={(compactGear.x+compactGear.z)*.5f,(compactGear.y+compactGear.w)*.5f};Hooks::MouseDown=false;for(int i=0;i<3;++i)RenderFrame();
                check(Hooks::PartyDurabilityDetails,"Compact party equipment must retain its exact hover details");Hooks::MouseEnabled=false;
                PartyMemberView::Inspect(MapPanel::Data.Snapshot["Players"][0]);for(int i=0;i<3;++i)RenderFrame();PreviewCapture=output/"party-equipment-inspector.png";RenderFrame();PreviewCapture.clear();PartyMemberView::InspectorOpen=false;
                MapPanel::Data.Snapshot["Players"]=originalMapPlayers;snapshot["Players"]=original;PlayerPortraitPicker::Choices.Equipment=equipmentChoice;PlayerPortraitPicker::Choices.Power=powerChoice;PlayerPortraitPicker::Choices.CompactParty=compactChoice;
                auto member=original[0];member["Guid"]="11223344556677889900aabbccddeeff";member["Name"]="Portrait preview";
                PlayerPortraitPicker::Request(member);if(PlayerPortraitPicker::Icons.size()<4)throw std::runtime_error("Original SVG portraits missing from shared gallery");
                for(int i=0;i<6;++i)RenderFrame();PreviewCapture=output/"portrait-themed.png";RenderFrame();PreviewCapture.clear();
                {
                    const auto image=HelpyPaths::Asset("home-banner.png");const auto before=std::filesystem::file_size(image);const auto stamp=std::filesystem::last_write_time(image);
                    POINT point{LONG((PlayerPortraitPicker::DropMin.x+PlayerPortraitPicker::DropMax.x)*.5f),LONG((PlayerPortraitPicker::DropMin.y+PlayerPortraitPicker::DropMax.y)*.5f)};ScreenToClient(m_hwnd,&point);
                    const auto path=image.wstring();const auto memory=GlobalAlloc(GHND,sizeof(DROPFILES)+(path.size()+2)*sizeof(wchar_t));check(memory!=nullptr,"Portrait drop allocation failed");auto* payload=static_cast<DROPFILES*>(GlobalLock(memory));payload->pFiles=sizeof(DROPFILES);payload->pt=point;payload->fWide=TRUE;std::memcpy(reinterpret_cast<char*>(payload)+sizeof(DROPFILES),path.c_str(),(path.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
                    SendMessageW(m_hwnd,WM_DROPFILES,reinterpret_cast<WPARAM>(memory),0);
                    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);while(PlayerPortraitPicker::ImportWorker.valid()&&std::chrono::steady_clock::now()<deadline){RenderFrame();Sleep(1);}
                    check(PlayerPortraitPicker::DraftTexture!=nullptr,"Dropped portrait was not decoded/uploaded");PlayerPortraitPicker::Crop={.65f,.45f,2};
                    PreviewCapture=output/"portrait-image-crop.png";RenderFrame();PreviewCapture.clear();PlayerPortraitPicker::SaveCrop();
                    while(PlayerPortraitPicker::CropWorker.valid()&&std::chrono::steady_clock::now()<deadline){RenderFrame();Sleep(1);}
                    const auto guid=PlayerPortraits::Identity(PlayerPortraitPicker::PictureId(member));check(PlayerPortraitPicker::Choices.Get(guid)=="/HelpyPortrait/"+guid+"."+guid,"Portrait crop preference was not committed");
                    int w=0,h=0;std::vector<unsigned char> cropped;check(ItemIconCache::detail::ReadThumbnail(PlayerPortraitPicker::PortraitFile(guid),w,h,cropped)&&w==256&&h==256,"Saved portrait must be a readable bounded thumbnail");
                    check(std::filesystem::file_size(image)==before&&std::filesystem::last_write_time(image)==stamp,"Portrait import changed the original image");
                }
                ImGui::ClosePopupsOverWindow(nullptr,false);
                {
                    const auto savedPlayers=MapPanel::Data.Snapshot["Players"];auto& avatar=MapPanel::Data.Snapshot["Players"][0];avatar["Guid"]=member["Guid"];avatar["NativePlayerColorVerified"]=true;avatar["NativePlayerColor"]={.04,.3,.8,1};
                    const auto color=PartyMemberView::NativeColor(avatar);check(color.has_value(),"Native multiplayer color was rejected");const auto expectedTint=ImGui::GetColorU32(*color);const auto key=avatar.value("Path",std::string{});
                    MapPanel::Data.Next=MapPanel::Clock::now()+std::chrono::seconds(20);for(int i=0;i<10;++i)RenderFrame();
                    check(Hooks::MapPlayerTints.contains(key)&&Hooks::MapPlayerTints.at(key)==expectedTint,"Map portrait must use its own native multiplayer tint");
                    const auto portraitKey=PlayerPortraits::Identity(PlayerPortraitPicker::PictureId(member));const auto portraitDeadline=GetTickCount64()+2000;
                    while(!PlayerPortraitPicker::Pictures.contains(portraitKey)&&GetTickCount64()<portraitDeadline){RenderFrame();Sleep(1);}
                    check(PlayerPortraitPicker::Pictures.contains(portraitKey),"Saved circular portrait did not load for the map");
                    PreviewCapture=output/"portrait-circle-map-tint.png";RenderFrame();PreviewCapture.clear();MapPanel::Data.Snapshot["Players"]=savedPlayers;
                    auto unknown=member;unknown["NativePlayerColorVerified"]=false;unknown["NativePlayerColor"]={1,0,0,1};check(!PartyMemberView::NativeColor(unknown),"Unverified color must not tint a portrait");
                }
                PlayerInventoryPanel::Request(member);for(int i=0;i<8;++i)RenderFrame();
                if(!m_workspaces[4].Window||PlayerInventoryPanel::Snapshot.value("PlayerGuid",std::string{})!=member.value("Guid",std::string{}))throw std::runtime_error("Inventory did not detach or retain the selected character");
                check(PlayerInventoryPanel::Snapshot["Items"].size()==4,"Inventory workbench did not accumulate later native pages");
                check(std::any_of(PlayerInventoryPanel::Snapshot["Items"].begin(),PlayerInventoryPanel::Snapshot["Items"].end(),[](const auto& row){return row.value("Group",std::string{})=="Runes";}),"Native rune page was missing from the unified inventory snapshot");
                check(std::abs((Hooks::LiveInventoryViewport.w-Hooks::LiveInventoryViewport.y)-(Hooks::Browser.w-Hooks::Browser.y))<2,"Live inventory and Item Bay have different viewport heights");
                CapturePreview(m_device,m_context,m_workspaces[4].Swap,output/"inventory-detached.png");
                SendMessageW(m_workspaces[4].Window,WM_SYSCOMMAND,SC_MINIMIZE,0);RenderFrame();
                if(!HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::Inventory))throw std::runtime_error("Inventory minimize missed Helpy taskbar");
                HelpyTaskbar::Current.Restore(HelpyTaskbar::Window::Inventory);RenderFrame();SendMessageW(m_workspaces[4].Window,WM_CLOSE,0,0);RenderFrame();
                if(PlayerInventoryPanel::Open||m_workspaces[4].Window)throw std::runtime_error("Inventory close did not release only its own surface");
                {
                    auto& cache=LazyCatalog::For(0);const auto savedCache=cache;const auto savedSource=HelpyImGuiTheme::Current.itemSource,savedCategory=HelpyImGuiTheme::Current.itemCategory;
                    auto cape=items[0];cape["Path"]="/Preview/CachedCape.CachedCape";cape["Name"]="Cached native cape";cape["NativeSlotVerified"]=true;cape["SlotStrategy"]="Cape";
                    auto head=cape;head["Path"]="/Preview/WrongHead.WrongHead";head["SlotStrategy"]="Head";
                    cache.Rows=nlohmann::json::array({cape,head});cache.RowsRevision=++LazyCatalog::RowsClock;cache.RuntimeGeneration=SpawnToolRequests::CurrentGeneration();
                    PlayerInventoryPanel::ChangeGear(member,{{"Slot",3},{"Location","Cape"}});
                    check(PlayerInventoryPanel::GearRows==nlohmann::json::array({cape}),"Gear picker must immediately seed only verified matching cached items");
                    HelpyImGuiTheme::Current.itemSource="vanilla";HelpyImGuiTheme::Current.itemCategory="Resources";Hooks::LiveInventoryViewport={};
                    for(int i=0;i<8;++i)RenderFrame();
                    check(m_workspaces[4].Window&&PlayerInventoryPanel::Bay.ActiveCategory=="All"&&PlayerInventoryPanel::Bay.SourceFilter==ItemSource::Kind::All,"Focused gear picker inherited unrelated global Item Bay filters");
                    check(Hooks::LiveInventoryViewport.z==0&&!PlayerInventoryPanel::Bay.Matches.empty(),"Change gear must show only a populated matching Item Bay, not an empty inventory pane");
                    CapturePreview(m_device,m_context,m_workspaces[4].Swap,output/"matching-gear-bay.png");
                    SendMessageW(m_workspaces[4].Window,WM_CLOSE,0,0);RenderFrame();cache=savedCache;cache.RowsRevision=++LazyCatalog::RowsClock;HelpyImGuiTheme::Current.itemSource=savedSource;HelpyImGuiTheme::Current.itemCategory=savedCategory;
                }
                MapPanel::Data.ShowParty=true;MapPanel::Data.PartyDetached=true;for(int i=0;i<4;++i)RenderFrame();
                check(m_workspaces[3].Window!=nullptr,"Party did not create its independent native window");
                const auto partySize=Hooks::MapPartyWindow;for(int i=0;i<12;++i)RenderFrame();
                check(std::abs((partySize.z-partySize.x)-(Hooks::MapPartyWindow.z-Hooks::MapPartyWindow.x))<1&&std::abs((partySize.w-partySize.y)-(Hooks::MapPartyWindow.w-Hooks::MapPartyWindow.y))<1,"Detached party size drifted between frames");
                CapturePreview(m_device,m_context,m_workspaces[3].Swap,output/"party-detached-stable.png");
                const nlohmann::json chest={{"Kind","Chest"},{"Path","preview-chest"},{"Name","Iron Chest"},{"ObjectIndex",42},{"ObjectSerial",7},{"Location",{190000,70000,100}},{"Managed",false},{"Loaded",true}};
                ImGui::ClosePopupsOverWindow(nullptr,false);MapPanel::Data.Popup=false;MapPanel::Data.PartyPicking.clear();MapPanel::Data.MarkerSearch[0]=0;
                MapPanel::Data.Snapshot["Markers"].push_back(chest);MapPanel::Data.ShowChests=true;MapPanel::Data.ShowParty=false;MapPanel::Data.Next=MapPanel::Clock::now()+std::chrono::seconds(20);MapPanel::Data.FitRequested=true;for(int i=0;i<4;++i)RenderFrame();
                const ImVec2 chestAt{(Hooks::MapChest.x+Hooks::MapChest.z)*.5f,(Hooks::MapChest.y+Hooks::MapChest.w)*.5f};
                Hooks::MouseEnabled=true;Hooks::Mouse=chestAt;Hooks::MouseDown=false;RenderFrame();Hooks::MouseDown=true;RenderFrame();Hooks::MouseDown=false;for(int i=0;i<8;++i)RenderFrame();Hooks::MouseEnabled=false;
                if(!PlayerInventoryPanel::Container||!m_workspaces[4].Window||PlayerInventoryPanel::Snapshot.value("Player",std::string{})!="preview-chest"||PlayerInventoryPanel::Snapshot.value("CanDeposit",true))throw std::runtime_error("Map chest click failed identity-bound read-only inspection: "+nlohmann::json{{"Target",PlayerInventoryPanel::Target},{"Snapshot",PlayerInventoryPanel::Snapshot},{"Status",PlayerInventoryPanel::Status},{"MapChest",{Hooks::MapChest.x,Hooks::MapChest.y,Hooks::MapChest.z,Hooks::MapChest.w}},{"MapError",MapPanel::Data.Error}}.dump());
                CapturePreview(m_device,m_context,m_workspaces[4].Swap,output/"map-chest-inspector.png");SendMessageW(m_workspaces[4].Window,WM_CLOSE,0,0);RenderFrame();
            }
            {
                namespace H=HelpyPreviewHooks;auto& theme=HelpyImGuiTheme::Current;const auto mode=theme.inputMode;const bool savedCollapsed=theme.navigationCollapsed,savedPinned=theme.navigationPinned;
                CurrentPage=Page::Items;theme.inputMode=1;theme.navigationCollapsed=false;theme.navigationPinned=false;Sidebar={};H::MouseEnabled=false;for(unsigned i=0;i<3;++i)RenderFrame();const auto expanded=H::NavigationRail.z-H::NavigationRail.x;
                const auto click=[&](ImVec4 rect){if(rect.z<=rect.x||rect.x<0||rect.z>width||rect.w>height)throw std::runtime_error("Navigation control escaped its viewport");H::MouseEnabled=true;H::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};H::MouseDown=false;RenderFrame();H::MouseDown=true;RenderFrame();H::MouseDown=false;RenderFrame();RenderFrame();};
                click(H::NavigationCollapse);if(!H::NavigationCollapsed||H::NavigationRail.z-H::NavigationRail.x>=expanded)throw std::runtime_error("Mouse collapse did not reclaim sidebar space");PreviewCapture=output/"navigation-collapsed.png";RenderFrame();PreviewCapture.clear();
                click(H::NavigationCollapse);if(H::NavigationCollapsed||std::abs(H::NavigationRail.z-H::NavigationRail.x-expanded)>1)throw std::runtime_error("Expanding navigation did not restore its width");
                click(H::NavigationPin);theme.inputMode=2;H::MouseEnabled=false;for(unsigned i=0;i<3;++i)RenderFrame();if(!theme.navigationPinned||H::NavigationCollapsed)throw std::runtime_error("Pinned navigation folded in controller mode");
                click(H::NavigationPin);if(!H::NavigationCollapsed)throw std::runtime_error("Unpinned controller navigation did not fold");click(H::NavigationCollapse);if(H::NavigationCollapsed)throw std::runtime_error("Controller navigation could not be expanded temporarily");click(H::Navigation.at("Items"));if(!H::NavigationCollapsed)throw std::runtime_error("Choosing a page did not fold unpinned controller navigation");
                theme.inputMode=mode;theme.navigationCollapsed=savedCollapsed;theme.navigationPinned=savedPinned;Sidebar={};H::MouseEnabled=false;HelpyImGuiTheme::SaveCurrent();RenderFrame();
            }
            {
                const auto previous=HelpyImGuiTheme::Current.inputMode;const auto glyphs=HelpyImGuiTheme::Current.controllerGlyphs;
                {
                    const auto savedPage=CurrentPage;const auto animations=ClientAreaAnimations;const auto mouse=HelpyPreviewHooks::Mouse;
                    const auto mouseEnabled=HelpyPreviewHooks::MouseEnabled;HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={-1000,-1000};HelpyPreviewHooks::MouseDown=false;
                    ClientAreaAnimations=FALSE;HelpyImGuiTheme::Current.inputMode=0;HelpyImGuiTheme::Current.controllerGlyphs=0;
                    SplashEntered=false;SplashExit={};SplashStarted=ImGui::GetTime();HomeExit={};
                    ImGui::ClearActiveID();ImGui::FocusWindow(nullptr);ImGui::GetIO().ClearInputKeys();ImGui::GetIO().ClearInputMouse();HelpyControllerInput::Selection.Controller=false;
                    HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::PlayStation};for(int frame=0;frame<3;++frame)RenderFrame();
                    HelpyControllerInput::PreviewReading.Pad.wButtons=XINPUT_GAMEPAD_DPAD_DOWN;RenderFrame();HelpyControllerInput::PreviewReading.Pad={};RenderFrame();
                    if(!HelpyControllerInput::Selection.Controller||!ImGui::GetCurrentContext()->NavId||HelpyPreviewHooks::SplashEnterGlyph!=int(HelpyControllerDevice::Button::Cross))throw std::runtime_error("PS5 splash must acquire navigation focus and show its Cross glyph without mouse input");
                    PreviewCapture=output/"controller-ps5-splash.png";RenderFrame();PreviewCapture.clear();
                    const auto press=[&](WORD button){HelpyControllerInput::PreviewReading.Pad.wButtons=button;RenderFrame();HelpyControllerInput::PreviewReading.Pad={};RenderFrame();};
                    press(XINPUT_GAMEPAD_A);if(!SplashEntered||CurrentPage!=Page::Home)throw std::runtime_error("PS5 Cross did not enter Home from the splash");
                    RenderFrame();const auto initialTile=HomeFocused;press(XINPUT_GAMEPAD_DPAD_RIGHT);
                    if(HomeFocused==initialTile)throw std::runtime_error("PS5 D-pad could not move between Home tiles without assigned test focus");
                    PreviewCapture=output/"controller-ps5-home.png";RenderFrame();PreviewCapture.clear();const auto target=HomeDestinations[HomeFocused].Target;
                    press(XINPUT_GAMEPAD_A);if(CurrentPage!=target)throw std::runtime_error("PS5 Cross did not activate the selected Home tile");
                    for(int frame=0;frame<3;++frame)RenderFrame();
                    if(!ImGui::GetCurrentContext()->NavId||!ImGui::GetCurrentContext()->NavIdIsAlive){const auto& nav=*ImGui::GetCurrentContext();throw std::runtime_error("PS5 page entry retained focus on a removed Home tile: page="+std::to_string(int(CurrentPage))+" id="+std::to_string(nav.NavId)+" window="+(nav.NavWindow?nav.NavWindow->Name:"none")+" init="+std::to_string(nav.NavInitRequest)+" result="+std::to_string(nav.NavInitResult.ID));}
                    if(target==Page::Mods){
                        press(XINPUT_GAMEPAD_A);for(int frame=0;frame<3;++frame)RenderFrame();
                        const auto category=ModsPanel::Tab;press(XINPUT_GAMEPAD_DPAD_DOWN);press(XINPUT_GAMEPAD_A);
                        PreviewCapture=output/"controller-ps5-mods-category.png";RenderFrame();PreviewCapture.clear();
                        if(CurrentPage!=Page::Mods||ModsPanel::Tab==category){const auto& nav=*ImGui::GetCurrentContext();throw std::runtime_error("PS5 could not enter Management and choose a Mods category: page="+std::to_string(int(CurrentPage))+" category="+std::to_string(ModsPanel::Tab)+" window="+(nav.NavWindow?nav.NavWindow->Name:"none"));}
                        ModsPanel::Tab=category;
                    }
                    PreviewCapture=output/"controller-ps5-page.png";RenderFrame();PreviewCapture.clear();
                    ClientAreaAnimations=animations;CurrentPage=savedPage;HelpyControllerInput::PreviewReading={};HelpyPreviewHooks::Mouse=mouse;HelpyPreviewHooks::MouseEnabled=mouseEnabled;
                }
                HelpyImGuiTheme::Current.inputMode=2;HelpyImGuiTheme::Current.controllerGlyphs=2;CurrentPage=Page::Items;
                for(unsigned i=0;i<3;++i)RenderFrame();if(!HelpyControllerInput::Selection.Controller)throw std::runtime_error("Forced controller navigation did not activate");CapturePreview(m_device,m_context,m_swapChain,output/"controller-navigation.png");
                for(const auto& [style,name]:std::array<std::pair<int,const char*>,3>{{{1,"controller-xbox.png"},{2,"controller-playstation.png"},{4,"controller-nintendo.png"}}}){
                    HelpyImGuiTheme::Current.controllerGlyphs=style;PreviewCapture=output/name;RenderFrame();PreviewCapture.clear();
                }
                {
                    const auto savedPage=CurrentPage;const auto tool=CurrentTool;const auto select=PreviewSelectSections;PreviewSelectSections=false;CurrentPage=Page::Tools;CurrentTool=HelpyNavigation::ToolSection::Developer;DeveloperToolsPanel::Section=0;
                    RenderFrame();PreviewCapture=output/"developer-tools-overview.png";RenderFrame();PreviewCapture.clear();
                    const auto advancedEntry=HelpyPreviewHooks::MenuTabs.at("utilities/Advanced Tooling");
                    if(advancedEntry.x<0||advancedEntry.y<0||advancedEntry.z>width||advancedEntry.w>height)throw std::runtime_error("Advanced Tooling capability is clipped in Tools");
                    const auto advancedItems=HelpyPreviewHooks::MenuTabs.at("advanced-tooling/Items");
                    HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(advancedItems.x+advancedItems.z)*.5f,(advancedItems.y+advancedItems.w)*.5f};HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;RenderFrame();
                    if(DeveloperToolsPanel::Section!=1||CurrentTool!=HelpyNavigation::ToolSection::Developer)throw std::runtime_error("Advanced Tooling card did not open its shared Items capability");
                    PreviewCapture=output/"advanced-tooling-items.png";RenderFrame();PreviewCapture.clear();HelpyPreviewHooks::MouseEnabled=false;HelpyPreviewHooks::Mouse={-1000,-1000};

                    DeveloperToolsPanel::Section=6;DeveloperToolsPanel::Status="Preview report; shipping-game behavior is not verified.";DeveloperToolsPanel::Report={{"ReadOnly",true},{"InvokedFunctions",0},{"Classes",nlohmann::json::array({{{"Path","/Script/Dominion.ExampleDeveloperCommands"}}})},{"Functions",nlohmann::json::array({{{"Path","/Script/Dominion.ExampleDeveloperCommands:Example"},{"Native",false},{"Parameters",nlohmann::json::array()}}})}};
                    PreviewCapture=output/"developer-tools-contracts.png";RenderFrame();PreviewCapture.clear();DeveloperToolsPanel::Report=nlohmann::json::object();DeveloperToolsPanel::Status.clear();DeveloperToolsPanel::Section=0;CurrentPage=savedPage;CurrentTool=tool;PreviewSelectSections=select;
                }
                {
                    const auto savedPage=CurrentPage;const auto category=SettingsCategory,section=RuneSchemaSettingsPanel::QuickSection;
                    CurrentPage=Page::Settings;SettingsCategory=0;RuneSchemaSettingsPanel::QuickSection=6;HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::PlayStation};HelpyImGuiTheme::Current.controllerGlyphs=2;
                    HelpyPreviewHooks::BindingEditors.clear();RenderFrame();RenderFrame();PreviewCapture=output/"controller-settings.png";RenderFrame();PreviewCapture.clear();
                    const auto found=HelpyPreviewHooks::BindingEditors.find("controller-playstation-confirm");if(found==HelpyPreviewHooks::BindingEditors.end())throw std::runtime_error("Controller settings did not expose detected PlayStation bindings");
                    const auto bindingFocus=HelpyPreviewHooks::MenuFocus.at("controller-playstation-confirm");auto* bindingWindow=ImGui::FindWindowByID(bindingFocus.second);if(!bindingWindow)throw std::runtime_error("Controller binding window is missing");
                    ImGui::ScrollToRectEx(bindingWindow,ImRect({found->second.x,found->second.y},{found->second.z,found->second.w}),ImGuiScrollFlags_KeepVisibleEdgeY);RenderFrame();RenderFrame();
                    const auto rect=HelpyPreviewHooks::BindingEditors.at("controller-playstation-confirm");HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;RenderFrame();
                    if(!HelpyBindingPicker::Active()||HelpyBindingPicker::Device!=1)throw std::runtime_error("Controller settings did not open the controller binding editor");
                    PreviewCapture=output/"controller-settings-editor.png";RenderFrame();PreviewCapture.clear();ImGui::ClosePopupsOverWindow(nullptr,false);HelpyBindingPicker::Cancel();HelpyPreviewHooks::Mouse={-1000,-1000};
                    CurrentPage=savedPage;SettingsCategory=category;RuneSchemaSettingsPanel::QuickSection=section;HelpyControllerInput::PreviewReading={};
                }
                {
                    const auto animations=ClientAreaAnimations;ClientAreaAnimations=FALSE;
                    const auto selectSections=PreviewSelectSections;PreviewSelectSections=false;
                    const auto workspaces=HelpyImGuiTheme::Current.workspaces;HelpyImGuiTheme::Current.workspaces={true,true,true,true,true,true,false,true,true};
                    HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={-1000,-1000};HelpyPreviewHooks::MouseDown=false;
                    HelpyPreviewHooks::RightDown=false;HelpyPreviewHooks::ControlDown=false;HelpyTextInput::Clear();ImGui::ClearActiveID();ImGui::ClosePopupsOverWindow(nullptr,false);ImGui::GetIO().ClearInputKeys();ImGui::GetIO().ClearInputMouse();
                    HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::PlayStation};
                    std::string routeTrace;
                    const auto frame=[&]{HelpyPreviewHooks::MenuTabs.clear();HelpyPreviewHooks::ItemFocus.clear();RenderFrame();if(HelpyControllerInput::PreviewReading.Pad.wButtons){const auto& nav=*ImGui::GetCurrentContext();routeTrace+="buttons="+std::to_string(HelpyControllerInput::PreviewReading.Pad.wButtons)+" down="+std::to_string(ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown))+" pressed="+std::to_string(ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown,false))+" id="+std::to_string(nav.NavId)+" scored="+std::to_string(nav.NavScoringDebugCount)+" active="+std::to_string(nav.ActiveId)+" focusLost="+std::to_string(ImGui::GetIO().AppFocusLost)+"\n";}};
                    const auto press=[&](WORD button){HelpyControllerInput::PreviewReading.Pad.wButtons=button;frame();HelpyControllerInput::PreviewReading.Pad={};frame();const auto& nav=*ImGui::GetCurrentContext();const auto r=nav.NavWindow?nav.NavWindow->NavRectRel[0]:ImRect{};const auto p=nav.NavWindow?nav.NavWindow->Pos:ImVec2{};routeTrace+="focus="+std::to_string(nav.NavId)+" window="+(nav.NavWindow?nav.NavWindow->Name:"none")+" at="+std::to_string(r.Min.x+p.x)+","+std::to_string(r.Min.y+p.y)+" search="+std::to_string(HelpyPreviewHooks::BaySearchFocus.first)+"\n";};
                    const auto sections=HelpyNavigationOrder::WorkspacePages(HelpyImGuiTheme::Current.workspaces,HelpyEnvironment::Server());
                    const auto players=std::find(sections.begin(),sections.end(),Page::Items);
                    if(players==sections.end())throw std::runtime_error("Players is missing from controller section navigation");
                    const auto remembered=LastPlayersPage;
                    CurrentPage=players==sections.begin()?sections.back():*(players-1);
                    LastPlayersPage=Page::Recipes;frame();
                    HelpyControllerInput::PreviewReading.Pad.bRightTrigger=255;frame();
                    HelpyControllerInput::PreviewReading.Pad={};frame();
                    if(CurrentPage!=Page::Recipes)throw std::runtime_error("Controller section navigation lost the remembered Players tab");
                    LastPlayersPage=remembered;
                    const auto insideContent=[&]{
                        const auto& nav=*ImGui::GetCurrentContext();if(!nav.NavId||!nav.NavIdIsAlive||!nav.NavWindow||!std::strstr(nav.NavWindow->Name,"##helpy-scroll-"))return false;
                        const auto rect=nav.NavWindow->NavRectRel[ImGuiNavLayer_Main];const ImVec2 center{nav.NavWindow->Pos.x+(rect.Min.x+rect.Max.x)*.5f,nav.NavWindow->Pos.y+(rect.Min.y+rect.Max.y)*.5f};
                        for(const auto& [label,tab]:HelpyPreviewHooks::MenuTabs)if(center.x>=tab.x&&center.x<=tab.z&&center.y>=tab.y&&center.y<=tab.w)return false;
                        return true;
                    };
                    const auto sectionEntryFocused=[&]{
                        const auto& nav=*ImGui::GetCurrentContext();
                        for(auto* child:nav.Windows)if(child->Active&&child->ParentWindow==nav.NavWindow&&child->ChildId==nav.NavId&&!(child->ChildFlags&ImGuiChildFlags_NavFlattened))return true;
                        for(const auto& [label,focus]:HelpyPreviewHooks::MenuFocus)if(focus.first==nav.NavId&&focus.second==(nav.NavWindow?nav.NavWindow->ID:0))return true;
                        return false;
                    };
                    const auto categoryFocused=[&]{
                        const auto* window=ImGui::GetCurrentContext()->NavWindow;if(!window)return false;
                        for(const auto& [label,rect]:HelpyPreviewHooks::MenuTabs){const auto id=label.substr(0,label.find('/'));if(std::strstr(window->Name,("/"+id+"_").c_str()))return true;}
                        return false;
                    };
                    for(const auto page:HelpyNavigation::Pages){
                        if(page==Page::Home||!HelpyNavigation::Available(page,HelpyImGuiTheme::Current.workspaces,HelpyEnvironment::Server()))continue;
                        routeTrace.clear();CurrentPage=Page::Home;frame();ImGui::ClearActiveID();
                        if(page==Page::Mods)ModsPanel::Tab=0;
                        CurrentPage=page;frame();frame();frame();
                        for(int step=0;step<24&&!insideContent();++step){
                            const auto firstMod=HelpyPreviewHooks::MenuFocus.find("mod-manager-sections/RuneSchema mods");
                            if(page==Page::Mods&&categoryFocused()&&firstMod!=HelpyPreviewHooks::MenuFocus.end()&&GImGui->NavId!=firstMod->second.first)press(XINPUT_GAMEPAD_DPAD_UP);
                            else press(categoryFocused()||sectionEntryFocused()?XINPUT_GAMEPAD_A:XINPUT_GAMEPAD_DPAD_DOWN);
                        }
                        if(!insideContent()){
                            CapturePreview(m_device,m_context,m_swapChain,output/"controller-pane-failure.png");
                            std::ofstream debug(output/"controller-pane-debug.txt");debug<<routeTrace;
                            const auto& context=*ImGui::GetCurrentContext();debug<<"active="<<context.ActiveId<<" drag="<<context.DragDropActive<<" popup="<<context.OpenPopupStack.Size<<" scoring="<<context.NavScoringDebugCount<<" pad="<<bool(ImGui::GetIO().BackendFlags&ImGuiBackendFlags_HasGamepad)<<" config="<<ImGui::GetIO().ConfigFlags<<'\n';
                            for(auto* window:context.Windows)if(window->Active)debug<<window->Name<<" root="<<window->RootWindowForNav->Name<<" child="<<window->ChildFlags<<" flags="<<window->Flags<<" mask="<<window->DC.NavLayersActiveMask<<'\n';
                            const auto& nav=*ImGui::GetCurrentContext();
                            throw std::runtime_error("Controller could not leave section tabs for content: "+std::string(HelpyNavigation::Title(page))+" id="+std::to_string(nav.NavId)+" alive="+std::to_string(nav.NavIdIsAlive)+" window="+(nav.NavWindow?nav.NavWindow->Name:"none"));
                        }
                    }
                    for(const auto page:std::array{Page::Home,Page::Items}){
                        CurrentPage=page;frame();frame();const auto hides=HelpyPreviewHooks::HideRequests;
                        for(int i=0;i<8;++i)press(XINPUT_GAMEPAD_B);
                        if(HelpyPreviewHooks::HideRequests!=hides)throw std::runtime_error("Controller Back hid Helpy at the navigation root");
                    }
                    CurrentPage=Page::Items;frame();frame();
                    const auto savedMulti=ItemGridPicker::Bay.Picker.MultiSelect;ItemGridPicker::Bay.Picker.MultiSelect=false;ItemGridPicker::Bay.Picker.SelectedPaths.clear();ItemGridPicker::Bay.Picker.SelectedRows=nlohmann::json::object();ItemGridPicker::Bay.Selected[0]=0;
                    frame();if(HelpyPreviewHooks::ItemFocus.empty())throw std::runtime_error("Controller toggle fixture has no Item Bay cards");
                    const auto item=*HelpyPreviewHooks::ItemFocus.begin();ImGuiWindow* itemWindow=ImGui::FindWindowByID(item.second.second);if(!itemWindow)throw std::runtime_error("Controller toggle card window is missing");
                    ImGui::FocusWindow(itemWindow);ImGui::SetFocusID(item.second.first,itemWindow);frame();press(XINPUT_GAMEPAD_A);
                    if(!ItemGridPicker::IsSelected(ItemGridPicker::Bay.Picker,item.first))throw std::runtime_error("Controller confirm did not select the Item Bay card");
                    press(XINPUT_GAMEPAD_A);if(ItemGridPicker::IsSelected(ItemGridPicker::Bay.Picker,item.first))throw std::runtime_error("Controller confirm did not deselect the Item Bay card");
                    ItemGridPicker::Bay.Picker.MultiSelect=savedMulti;
                    CurrentPage=Page::Tools;frame();frame();
                    for(int attempt=0;attempt<5&&(!GImGui->NavWindow||!std::strstr(GImGui->NavWindow->Name,"/utilities_"));++attempt)press(XINPUT_GAMEPAD_LEFT_SHOULDER);
                    if(!GImGui->NavWindow||!std::strstr(GImGui->NavWindow->Name,"/utilities_"))throw std::runtime_error("Controller could not reach the Tools categories with a bumper");
                    const auto oldSettingsCategory=SettingsCategory;
                    constexpr std::array settingsLabels{"Helpy","Server access","RuneSchema","Appearance","Diagnostics","Backgrounds","Updates & runtime","Workspaces","Deliveries"};
                    CurrentPage=Page::Settings;
                    for(size_t category=0;category<settingsLabels.size();++category){
                        SettingsCategory=int(category);ImGui::ClearActiveID();frame();frame();
                        const auto name=std::string("settings-categories/")+settingsLabels[category];const auto focus=HelpyPreviewHooks::MenuFocus.at(name);
                        auto* window=ImGui::FindWindowByID(focus.second);if(!window)throw std::runtime_error("Settings controller source window is missing");
                        const auto rect=HelpyPreviewHooks::MenuTabs.at(name);ImGui::FocusWindow(window);ImGui::SetFocusID(focus.first,window);window->NavRectRel[0]=ImRect({rect.x-window->Pos.x,rect.y-window->Pos.y},{rect.z-window->Pos.x,rect.w-window->Pos.y});
                        press(XINPUT_GAMEPAD_A);frame();frame();
                        const auto& nav=*ImGui::GetCurrentContext();
                        if(category==8){
                            if(!nav.NavWindow||nav.NavWindow!=window||HelpyImGuiTheme::EnterNextSection)throw std::runtime_error("Empty Deliveries pane must retain category focus");
                            continue;
                        }
                        if(!nav.NavId||!nav.NavIdIsAlive||!nav.NavWindow||!std::strstr(nav.NavWindow->Name,"##settings-details"))throw std::runtime_error("Controller is stuck entering Settings: "+std::string(settingsLabels[category])+" window="+(nav.NavWindow?nav.NavWindow->Name:"none"));
                    }
                    SettingsCategory=0;RuneSchemaSettingsPanel::QuickSection=3;ImGui::ClearActiveID();frame();frame();
                    {const auto focus=HelpyPreviewHooks::MenuFocus.at("helpy-settings/Performance");auto* window=ImGui::FindWindowByID(focus.second);
                        ImGui::FocusWindow(window);ImGui::SetFocusID(focus.first,window);frame();
                        press(XINPUT_GAMEPAD_DPAD_LEFT);if(RuneSchemaSettingsPanel::QuickSection!=2)throw std::runtime_error("Settings D-pad Left did not select Cache");
                        press(XINPUT_GAMEPAD_DPAD_RIGHT);if(RuneSchemaSettingsPanel::QuickSection!=3)throw std::runtime_error("Settings D-pad Right did not return to Performance");
                    }
                    {const auto focus=HelpyPreviewHooks::MenuFocus.at("fps-limit");auto* window=ImGui::FindWindowByID(focus.second);const auto rect=HelpyPreviewHooks::AuthoringButtons.at("Helpy FPS limit");ImGui::FocusWindow(window);ImGui::SetFocusID(focus.first,window);window->NavRectRel[0]=ImRect({rect.x-window->Pos.x,rect.y-window->Pos.y},{rect.z-window->Pos.x,rect.w-window->Pos.y});press(XINPUT_GAMEPAD_A);
                        if(!ImGui::IsAnyItemActive())throw std::runtime_error("Controller did not enter the Settings slider");
                        m_visible=true;press(XINPUT_GAMEPAD_B);if(!m_visible.load())throw std::runtime_error("Cancelling a Settings slider hides Helpy instead of returning to navigation");m_visible=false;
                    }
                    SettingsCategory=oldSettingsCategory;RuneSchemaSettingsPanel::QuickSection=0;
                    routeTrace.clear();CurrentPage=Page::Home;frame();CurrentPage=Page::Items;ItemGridPicker::Bay.Picker.MultiSelect=true;frame();frame();frame();
                    const auto bayCardFocused=[&]{const auto& nav=*ImGui::GetCurrentContext();return nav.NavId&&nav.NavIdIsAlive&&nav.NavWindow&&std::strstr(nav.NavWindow->Name,"##helpy-scroll-0_")&&std::strstr(nav.NavWindow->Name,"/Rows_");};
                    for(int step=0;step<40&&!bayCardFocused();++step)press(sectionEntryFocused()?XINPUT_GAMEPAD_A:XINPUT_GAMEPAD_DPAD_DOWN);
                    if(!bayCardFocused()){CapturePreview(m_device,m_context,m_swapChain,output/"controller-item-route-failure.png");std::ofstream(output/"controller-item-route-debug.txt")<<routeTrace;const auto& nav=*ImGui::GetCurrentContext();throw std::runtime_error("Controller cannot navigate from Players tabs into Item Bay cards: id="+std::to_string(nav.NavId)+" window="+(nav.NavWindow?nav.NavWindow->Name:"none"));}
                    ItemGridPicker::Bay.Selected[0]=0;ItemGridPicker::Bay.Picker.SelectedPath.clear();ItemGridPicker::Bay.Picker.SelectedPaths.clear();ItemGridPicker::Bay.Picker.SelectedRows=nlohmann::json::object();press(XINPUT_GAMEPAD_A);
                    if(ItemGridPicker::Bay.Picker.SelectedPaths.size()!=1)throw std::runtime_error("Naturally focused Item Bay card did not select exactly one item");const auto path=ItemGridPicker::Bay.Picker.SelectedPaths.front();
                    press(XINPUT_GAMEPAD_A);if(!ItemGridPicker::Bay.Picker.SelectedPaths.empty())throw std::runtime_error("Controller confirm did not deselect the same item");press(XINPUT_GAMEPAD_A);
                    press(XINPUT_GAMEPAD_START);if(std::none_of(ItemGridPicker::SharedCart.Entries().begin(),ItemGridPicker::SharedCart.Entries().end(),[&](const auto& row){return row.Path==path;}))throw std::runtime_error("Controller Send to cart shortcut did not stage the selection");
                    if(!ItemGridPicker::Bay.Picker.SelectedPaths.empty())throw std::runtime_error("Controller Send to cart retained its old selection");
                    if(auto* rows=GImGui->NavWindow;rows&&rows->ScrollMax.y>0){
                        ImGui::SetScrollY(rows,0.f);frame();
                        for(int step=0;step<10&&rows->Scroll.y==0;++step)press(XINPUT_GAMEPAD_DPAD_DOWN);
                        if(rows->Scroll.y<=0||GImGui->NavWindow!=rows)throw std::runtime_error("Item Bay focus did not scroll the card grid");
                    }
                    press(XINPUT_GAMEPAD_RIGHT_SHOULDER);if(!GImGui->NavWindow||!std::strstr(GImGui->NavWindow->Name,"##item-cart-dock"))throw std::runtime_error("Bumper did not move from Item Bay results to the cart");
                    PreviewCapture=output/"controller-pane-navigation.png";frame();PreviewCapture.clear();ItemGridPicker::ClearSharedCart();
                    CurrentPage=Page::Home;frame();CurrentPage=Page::Map;MapPanel::Data.Zoom=3;frame();frame();frame();
                    press(XINPUT_GAMEPAD_DPAD_DOWN);
                    if(ImGui::GetCurrentContext()->NavId!=HelpyPreviewHooks::MapCanvasID)throw std::runtime_error("Controller cannot navigate from World tabs into the map canvas");
                    const auto center=MapPanel::Data.Center;HelpyControllerInput::PreviewReading.Pad.sThumbLX=20000;frame();HelpyControllerInput::PreviewReading.Pad={};frame();
                    if(MapPanel::Data.Center.X==center.X)throw std::runtime_error("Naturally focused map cannot pan with the controller");
                    MapPanel::Data.Zoom=static_cast<float>(MapPanel::Data.View.FitZoom());
                    for(const auto axis:std::array<std::pair<SHORT,SHORT>,4>{{{24000,0},{-24000,0},{0,24000},{0,-24000}}}){
                        MapPanel::Data.Center={.5,.5};frame();const auto before=MapPanel::Data.Center;
                        HelpyControllerInput::PreviewReading.Pad.sThumbLX=axis.first;HelpyControllerInput::PreviewReading.Pad.sThumbLY=axis.second;frame();HelpyControllerInput::PreviewReading.Pad={};frame();
                        const auto after=MapPanel::Data.Center;
                        if((axis.first&&(after.X-before.X)*axis.first<=0)||(axis.second&&(after.Y-before.Y)*axis.second>=0))throw std::runtime_error("Controller map failed an axis at Fit zoom");
                        if(ImGui::GetCurrentContext()->NavId!=HelpyPreviewHooks::MapCanvasID)throw std::runtime_error("Map stick movement escaped canvas focus");
                    }
                    MapPanel::Data.Zoom=3;MapPanel::Data.Center={.5,.5};frame();
                    const auto zoom=MapPanel::Data.Zoom;press(XINPUT_GAMEPAD_LEFT_THUMB);if(MapPanel::Data.Zoom<=zoom)throw std::runtime_error("Naturally focused map cannot zoom with the controller");
                    MapPanel::Data.HasPoint=false;press(XINPUT_GAMEPAD_A);if(!MapPanel::Data.HasPoint)throw std::runtime_error("Naturally focused map cannot select a point");
                    press(XINPUT_GAMEPAD_X);if(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Naturally focused map cannot open its controller actions");press(XINPUT_GAMEPAD_B);
                    PreviewCapture=output/"controller-map-navigation.png";frame();PreviewCapture.clear();MapPanel::Data.Center=center;MapPanel::Data.Zoom=zoom;
                    HelpyImGuiTheme::Current.workspaces=workspaces;ClientAreaAnimations=animations;PreviewSelectSections=selectSections;
                    HelpyControllerInput::PreviewReading={};
                }
                if(width>=1200&&height>=850){
                    CurrentPage=Page::Items;HelpyPreviewHooks::ItemFocus.clear();HelpyPreviewHooks::ItemActionsPath.clear();RenderFrame();
                    if(HelpyPreviewHooks::ItemFocus.empty())throw std::runtime_error("Controller item focus target missing");
                    const auto [path,focus]=*HelpyPreviewHooks::ItemFocus.begin();auto* itemWindow=ImGui::FindWindowByID(focus.second);
                    if(!itemWindow)throw std::runtime_error("Controller item window missing");
                    const auto focusControl=[&](std::pair<ImGuiID,ImGuiID> target){auto* window=ImGui::FindWindowByID(target.second);if(!window||!target.first)throw std::runtime_error("Controller Item Bay control missing");ImGui::ClearActiveID();ImGui::FocusWindow(window);ImGui::SetFocusID(target.first,window);ImGui::GetCurrentContext()->NavInputSource=ImGuiInputSource_Gamepad;};
                    const auto press=[&](WORD button){HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::Nintendo};HelpyControllerInput::PreviewReading.Pad.wButtons=button;RenderFrame();HelpyControllerInput::PreviewReading.Pad={};RenderFrame();};
                    focusControl(HelpyPreviewHooks::BaySearchFocus);press(XINPUT_GAMEPAD_Y);if(HelpyTextInput::Owner!=HelpyPreviewHooks::BaySearchFocus.first)throw std::runtime_error("Controller could not open the Item Bay search keyboard");PreviewCapture=output/"controller-item-search.png";RenderFrame();PreviewCapture.clear();press(XINPUT_GAMEPAD_B);if(HelpyTextInput::Owner)throw std::runtime_error("Controller could not dismiss the Item Bay search keyboard");
                    ItemGridPicker::Bay.Picker.MultiSelect=true;ItemGridPicker::Bay.Selected[0]=0;ItemGridPicker::Bay.Picker.SelectedPath.clear();ItemGridPicker::Bay.Picker.SelectedPaths.clear();ItemGridPicker::Bay.Picker.SelectedRows=nlohmann::json::object();focusControl(focus);press(XINPUT_GAMEPAD_A);if(!ItemGridPicker::IsSelected(ItemGridPicker::Bay.Picker,path))throw std::runtime_error("Controller confirm did not select an Item Bay card");
                    focusControl(HelpyPreviewHooks::BaySendFocus);press(XINPUT_GAMEPAD_A);if(std::none_of(ItemGridPicker::SharedCart.Entries().begin(),ItemGridPicker::SharedCart.Entries().end(),[&](const auto& row){return row.Path==path;}))throw std::runtime_error("Controller Send to cart did not stage the selected item");
                    RenderFrame();focusControl(HelpyPreviewHooks::CartQuantityFocus.at(path));const auto quantityBefore=ItemGridPicker::SharedCart.Entries().back().Quantity;press(XINPUT_GAMEPAD_A);press(XINPUT_GAMEPAD_DPAD_RIGHT);
                    if(ItemGridPicker::SharedCart.Entries().back().Quantity<=quantityBefore)throw std::runtime_error("Actual cart quantity did not increase from controller input");press(XINPUT_GAMEPAD_DPAD_LEFT);press(XINPUT_GAMEPAD_A);
                    focusControl(HelpyPreviewHooks::CartRemoveFocus.at(path));press(XINPUT_GAMEPAD_A);if(std::any_of(ItemGridPicker::SharedCart.Entries().begin(),ItemGridPicker::SharedCart.Entries().end(),[&](const auto& row){return row.Path==path;}))throw std::runtime_error("Controller could not remove the cart item");ItemGridPicker::ClearSharedCart();
                    focusControl(focus);const auto rect=HelpyPreviewHooks::ItemRects.at(path);itemWindow->NavRectRel[ImGuiNavLayer_Main]=ImRect({rect.x-itemWindow->Pos.x,rect.y-itemWindow->Pos.y},{rect.z-itemWindow->Pos.x,rect.w-itemWindow->Pos.y});press(XINPUT_GAMEPAD_DPAD_RIGHT);if(ImGui::GetCurrentContext()->NavId==focus.first)throw std::runtime_error("Controller D-pad did not leave the focused Item Bay card");
                    ImGui::ClearActiveID();ImGui::FocusWindow(itemWindow);ImGui::SetFocusID(focus.first,itemWindow);ImGui::GetCurrentContext()->NavInputSource=ImGuiInputSource_Gamepad;
                    HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::Nintendo};HelpyControllerInput::PreviewReading.Pad.wButtons=XINPUT_GAMEPAD_X;RenderFrame();
                    if(HelpyPreviewHooks::ItemActionsPath!=path)throw std::runtime_error("Controller Actions did not open the focused item's menu");
                    CapturePreview(m_device,m_context,m_swapChain,output/"controller-item-actions.png");HelpyControllerInput::PreviewReading={};
                    const auto unchangedCart=ItemGridPicker::SharedCart.Payload();const auto quickSend=HelpyPreviewHooks::QuickSendMenu;
                    const auto clickQuick=[&](ImVec4 rect){HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;RenderFrame();};
                    clickQuick(quickSend);auto* sendWindow=ImGui::FindWindowByName("Send to player##item-bay");
                    if(!sendWindow||!sendWindow->Active||SpawnToolsPanel::QuickSend.Row.value("Path",std::string{})!=path)throw std::runtime_error("Item context action did not open the single-item send popup");
                    if(sendWindow->Pos.x<0||sendWindow->Pos.y<0||sendWindow->Pos.x+sendWindow->Size.x>width||sendWindow->Pos.y+sendWindow->Size.y>height)throw std::runtime_error("Single-item send popup left the viewport");
                    for(int frame=0;frame<90;++frame)RenderFrame();
                    if(std::abs(sendWindow->Size.x-std::min(HelpyImGuiTheme::Current.X(390),float(width)-HelpyImGuiTheme::Current.X(32)))>1)throw std::runtime_error("Send to player popup expanded across frames");
                    PreviewCapture=output/"item-send-to-player.png";RenderFrame();PreviewCapture.clear();clickQuick(HelpyPreviewHooks::QuickSendCancel);
                    if(ItemGridPicker::SharedCart.Payload()!=unchangedCart)throw std::runtime_error("Single-item send popup changed the staged cart");HelpyPreviewHooks::MouseEnabled=false;ImGui::ClosePopupsOverWindow(nullptr,false);RenderFrame();
                    const auto savedPage=CurrentPage;const auto zoom=MapPanel::Data.Zoom;const auto center=MapPanel::Data.Center;CurrentPage=Page::Map;
                    HelpyPreviewHooks::MouseEnabled=false;MapPanel::Data.Zoom=3;for(unsigned i=0;i<3;++i)RenderFrame();
                    auto* window=ImGui::FindWindowByID(HelpyPreviewHooks::MapCanvasWindow);if(!window||!HelpyPreviewHooks::MapCanvasID)throw std::runtime_error("Controller map focus target missing");
                    ImGui::ClearActiveID();ImGui::FocusWindow(window);ImGui::SetFocusID(HelpyPreviewHooks::MapCanvasID,window);ImGui::GetCurrentContext()->NavInputSource=ImGuiInputSource_Gamepad;
                    HelpyControllerInput::PreviewReading={true,{},HelpyControllerDevice::Nintendo};HelpyControllerInput::PreviewReading.Pad.sThumbLX=20000;
                    const auto oldCenter=MapPanel::Data.Center;for(unsigned i=0;i<3;++i)RenderFrame();
                    if(MapPanel::Data.Center.X==oldCenter.X)throw std::runtime_error("Controller right stick did not pan the focused map");
                    HelpyControllerInput::PreviewReading.Pad={};RenderFrame();const auto oldZoom=MapPanel::Data.Zoom;HelpyControllerInput::PreviewReading.Pad.wButtons=XINPUT_GAMEPAD_LEFT_THUMB;RenderFrame();
                    if(MapPanel::Data.Zoom<=oldZoom)throw std::runtime_error("Controller stick-click did not zoom the focused map");
                    HelpyControllerInput::PreviewReading.Pad={};RenderFrame();MapPanel::Data.HasPoint=false;HelpyControllerInput::PreviewReading.Pad.wButtons=XINPUT_GAMEPAD_A;RenderFrame();
                    if(!MapPanel::Data.HasPoint)throw std::runtime_error("Controller confirm did not select a map point");
                    CapturePreview(m_device,m_context,m_swapChain,output/"controller-map.png");HelpyControllerInput::PreviewReading={};MapPanel::Data.Zoom=zoom;MapPanel::Data.Center=center;CurrentPage=savedPage;
                }
                HelpyImGuiTheme::Current.inputMode=previous;HelpyImGuiTheme::Current.controllerGlyphs=glyphs;
            }
            {
                HelpyPreviewHooks::MouseEnabled=false;const auto mode=HelpyImGuiTheme::Current.inputMode;const auto opacity=HelpyImGuiTheme::Current.overlayOpacity;const auto background=HelpyImGuiTheme::Current.backgroundFile;HelpyImGuiTheme::Current.inputMode=2;HelpyImGuiTheme::Current.overlayOpacity=.65f;HelpyImGuiTheme::Current.backgroundFile.clear();CurrentPage=Page::Items;
                Microsoft::WRL::ComPtr<ID3D11Device> oldDevice=m_device;Microsoft::WRL::ComPtr<IDXGIDevice> oldDxgi;Microsoft::WRL::ComPtr<IDXGIAdapter> selected;DXGI_ADAPTER_DESC gpu{};
                if(FAILED(m_device->QueryInterface(IID_PPV_ARGS(&oldDxgi)))||FAILED(oldDxgi->GetAdapter(&selected))||FAILED(selected->GetDesc(&gpu)))throw std::runtime_error("Native adapter fixture unavailable");
                auto* retired=IM_NEW(ImTextureData)();retired->Create(ImTextureFormat_RGBA32,2,2);retired->RefCount=1;retired->SetStatus(ImTextureStatus_Destroyed);ImGui::RegisterUserTexture(retired);ImGui::GetPlatformIO().Textures.push_back(retired);ItemIconCache::detail::State().RetiredTextures.push_back(retired);
                const auto cachedRows=LazyCatalog::For(0).Rows.size();const auto mapImage=MapPanel::Data.ImageFile;
                m_nativeOverlay.Show();
                LUID recovering{};
                if(!m_nativeOverlay.PreviewDeviceRemoved(gpu.AdapterLuid)||!m_nativeOverlay.Wanted()||
                   !m_nativeOverlay.AdapterChange(recovering)||m_nativeOverlay.PreviewDeviceRemoved(gpu.AdapterLuid))
                    throw std::runtime_error("Native overlay device removal must preserve the open request and retry only once");
                RebindNativeDevice(recovering);
                if(!m_nativeOverlay.Wanted()||m_nativeOverlay.AdapterChange(recovering))
                    throw std::runtime_error("Native overlay must remain requested after device recreation");
                m_nativeOverlay.Hide();
                if(m_device==oldDevice.Get()||m_nativeOverlay.Failed()||LazyCatalog::For(0).Rows.size()!=cachedRows||(!mapImage.empty()&&(!MapPanel::Data.Texture||MapPanel::Data.ImageFile!=mapImage)))throw std::runtime_error("Native UI device migration lost cached content");oldDevice.Reset();oldDxgi.Reset();selected.Reset();
                m_nativeOverlay.PreviewSurface(m_device,width,height);RenderFrame();RenderFrame();if(!ImGui::GetIO().MouseDrawCursor)throw std::runtime_error("Native presentation did not enable its own cursor");
                const auto published=HelpyOverlayFrames::Read(m_nativeOverlay.Page()->Published);if(published<0)throw std::runtime_error("Native UI did not publish its shared surface");
                Microsoft::WRL::ComPtr<ID3D11Resource> picture;m_nativeOverlay.Target(published)->GetResource(&picture);Microsoft::WRL::ComPtr<ID3D11Texture2D> back;const auto read=m_swapChain->GetBuffer(0,IID_PPV_ARGS(&back));if(FAILED(read))throw std::runtime_error("Native UI capture target unavailable");
                m_context->OMSetRenderTargets(0,nullptr,nullptr);m_context->CopyResource(back.Get(),picture.Get());CapturePreview(m_device,m_context,m_swapChain,output/"native-controller-surface.png");
                D3D11_TEXTURE2D_DESC sample{};back->GetDesc(&sample);sample.BindFlags=0;sample.MiscFlags=0;sample.Usage=D3D11_USAGE_STAGING;sample.CPUAccessFlags=D3D11_CPU_ACCESS_READ;Microsoft::WRL::ComPtr<ID3D11Texture2D> readback;
                if(FAILED(m_device->CreateTexture2D(&sample,nullptr,&readback)))throw std::runtime_error("Native alpha readback unavailable");m_context->CopyResource(readback.Get(),picture.Get());D3D11_MAPPED_SUBRESOURCE mapped{};if(FAILED(m_context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)))throw std::runtime_error("Native alpha map unavailable");
                size_t glass=0,foreground=0;for(UINT y=0;y<height;++y){const auto* row=static_cast<const unsigned char*>(mapped.pData)+size_t(y)*mapped.RowPitch;for(UINT x=0;x<width;++x){const auto* pixel=row+x*4;if(pixel[3]>0&&pixel[3]<240)++glass;if(pixel[3]==255&&std::max({pixel[0],pixel[1],pixel[2]})>128)++foreground;}}m_context->Unmap(readback.Get(),0);
                if(glass<size_t(width)*height/20||foreground<20)throw std::runtime_error("Overlay faded foreground controls or lost its translucent backing");
                if(!HelpyControllerInput::Selection.Controller)throw std::runtime_error("Native controller surface lost its navigation mode");m_nativeOverlay.Shutdown();HelpyImGuiTheme::Current.inputMode=mode;HelpyImGuiTheme::Current.overlayOpacity=opacity;HelpyImGuiTheme::Current.backgroundFile=background;
                const auto priorFeed=DiagnosticFeed;DiagnosticFeed.Clear();auto options=DiagnosticOptions();options.Enabled=true;
                DiagnosticFeed.Accept(LiveLog::Parse("[RuneSchema] [info] [RS-NET-007] Client-server authority bridged."),options);
                const auto coordinatesBefore=HelpyImGuiTheme::Current.showCoordinates;HelpyImGuiTheme::Current.showCoordinates=true;HelpyCoordinates::Label="X 123456   Y -234567   Z 890   |   Pitch -12.5   Yaw 90.0";
                m_nativeOverlay.PreviewSurface(m_device,width,height,true);const auto queryCount=queries.size();RenderFrame();
                const auto coordinates=HelpyPreviewHooks::CoordinatesBounds;
                if(coordinates.x<0||coordinates.y<height-80||coordinates.z>width||coordinates.w>height||width-coordinates.z>40||height-coordinates.w>40||coordinates.w-coordinates.y<ImGui::CalcTextSize(HelpyCoordinates::Label.c_str()).y)throw std::runtime_error("Horizontal position and Pitch/Yaw did not fit inside the game's bottom-right corner");
                const auto coordinateSlot=HelpyOverlayFrames::Read(m_nativeOverlay.Page()->Published);if(coordinateSlot<0)throw std::runtime_error("Player coordinates surface was not published");
                m_nativeOverlay.Target(coordinateSlot)->GetResource(picture.ReleaseAndGetAddressOf());m_context->OMSetRenderTargets(0,nullptr,nullptr);m_context->CopyResource(back.Get(),picture.Get());CapturePreview(m_device,m_context,m_swapChain,output/"native-player-coordinates.png");
                HelpyImGuiTheme::Current.showCoordinates=coordinatesBefore;HelpyCoordinates::Label.clear();
                const auto detail=HelpyPreviewHooks::DiagnosticToastDetail,bounds=HelpyPreviewHooks::DiagnosticToastBounds;if(detail.z>bounds.z-4||detail.w>bounds.w-4||detail.w-detail.y<ImGui::GetTextLineHeight()*1.5f)throw std::runtime_error("Passive diagnostic text did not wrap inside its card");
                if(ImGui::GetIO().MouseDrawCursor||m_nativeOverlay.Wanted()||HelpyOverlayFrames::CapturesInput(*m_nativeOverlay.Page(),GetTickCount64())||queries.size()!=queryCount)throw std::runtime_error("Passive diagnostics captured input or woke item queries");
                const auto passiveSlot=HelpyOverlayFrames::Read(m_nativeOverlay.Page()->Published);if(passiveSlot<0)throw std::runtime_error("Passive diagnostic surface was not published");
                m_nativeOverlay.Target(passiveSlot)->GetResource(picture.ReleaseAndGetAddressOf());m_context->OMSetRenderTargets(0,nullptr,nullptr);m_context->CopyResource(back.Get(),picture.Get());CapturePreview(m_device,m_context,m_swapChain,output/"native-diagnostic-notice.png");

                namespace A = AchievementToastTimeline;
                std::deque<ModAchievements::Unlock> awards{{"fixture|builder","fixture","Builder's Guild","Master Builder","Place 100 structures",150,1}};
                const auto captureAward=[&](double elapsed,const char* file) {
                    AchievementOverlay.PreviewAt(elapsed,awards);
                    RenderFrame();
                    const auto slot=HelpyOverlayFrames::Read(m_nativeOverlay.Page()->Published);
                    if(slot<0)throw std::runtime_error("Gamer Points animation did not publish a HUD frame");
                    m_nativeOverlay.Target(slot)->GetResource(picture.ReleaseAndGetAddressOf());
                    m_context->OMSetRenderTargets(0,nullptr,nullptr);
                    m_context->CopyResource(back.Get(),picture.Get());
                    CapturePreview(m_device,m_context,m_swapChain,output/file);
                };
                captureAward(A::Rise+.05,"native-gamer-points-logo.png");
                captureAward(A::BreakAt+A::Break*.55,"native-gamer-points-brackets.png");
                captureAward(A::CloseAt+A::CloseBrackets*.55,"native-gamer-points-reassembly.png");
                AchievementOverlay.PreviewAt(A::HoldAt+.10,awards);
                RenderFrame();
                const auto awardSlot=HelpyOverlayFrames::Read(m_nativeOverlay.Page()->Published);
                if(!awards.empty()||awardSlot<0||HelpyOverlayFrames::CapturesInput(*m_nativeOverlay.Page(),GetTickCount64()))
                    throw std::runtime_error("Gamer Points award did not use the passive HUD");
                m_nativeOverlay.Target(awardSlot)->GetResource(picture.ReleaseAndGetAddressOf());
                m_context->OMSetRenderTargets(0,nullptr,nullptr);
                m_context->CopyResource(readback.Get(),picture.Get());
                if(FAILED(m_context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)))throw std::runtime_error("Gamer Points alpha map unavailable");
                const auto awardBox=AwardBounds(HelpyImGuiTheme::Current,float(width),float(height));
                const auto alphaAt=[&](UINT x,UINT y){return static_cast<const unsigned char*>(mapped.pData)[size_t(y)*mapped.RowPitch+x*4+3];};
                const bool awardDrawn=alphaAt(width/2,UINT(awardBox.Y+awardBox.H*.5f))>200&&alphaAt(0,height-1)==0;
                m_context->Unmap(readback.Get(),0);
                if(!awardDrawn)throw std::runtime_error("Gamer Points card was missing or filled the game viewport");
                m_context->CopyResource(back.Get(),picture.Get());
                CapturePreview(m_device,m_context,m_swapChain,output/"native-gamer-points.png");
                AchievementOverlay.Reset();
                m_context->CopyResource(readback.Get(),picture.Get());if(FAILED(m_context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)))throw std::runtime_error("Passive alpha map unavailable");
                const auto* center=static_cast<const unsigned char*>(mapped.pData)+size_t(height/2)*mapped.RowPitch+size_t(width/2)*4;const bool transparent=center[3]==0;m_context->Unmap(readback.Get(),0);
                if(!transparent)throw std::runtime_error("Passive notices drew the full Helpy background");
                DiagnosticFeed.Clear();
                const auto startupEnabled=HelpyImGuiTheme::Current.showStartupProgress;HelpyImGuiTheme::Current.showStartupProgress=true;HelpyStartupProgress::Pid=123;HelpyStartupProgress::Finished=false;HelpyStartupProgress::Started=HelpyStartupProgress::Clock::now();HelpyStartupProgress::Stage="Registering game content";RenderFrame();
                const auto loading=HelpyPreviewHooks::StartupBounds;if(loading.x<0||loading.y<0||loading.z>width||loading.w>height||std::abs((loading.x+loading.z)*.5f-width*.5f)>2||queries.size()!=queryCount||HelpyOverlayFrames::CapturesInput(*m_nativeOverlay.Page(),GetTickCount64()))throw std::runtime_error("Centered startup indicator lost its game bounds or captured input");
                const auto logo=HelpyPreviewHooks::StartupLogoBounds,wheel=HelpyPreviewHooks::StartupWheelBounds;
                if(!LoadingRingTexture||(logo.y+logo.w)*.5f>=height*.5f||wheel.y<=logo.w||wheel.z-wheel.x<24)throw std::runtime_error("Startup must draw larger, raised branding and the native loading-wheel texture below it");
                const auto captureStartup=[&](const char* file){const auto loadingSlot=HelpyOverlayFrames::Read(m_nativeOverlay.Page()->Published);if(loadingSlot<0)throw std::runtime_error("Startup indicator surface was not published");m_nativeOverlay.Target(loadingSlot)->GetResource(picture.ReleaseAndGetAddressOf());m_context->OMSetRenderTargets(0,nullptr,nullptr);m_context->CopyResource(back.Get(),picture.Get());CapturePreview(m_device,m_context,m_swapChain,output/file);};
                captureStartup("native-startup-loading.png");
                HelpyStartupProgress::Started-=std::chrono::seconds(4);RenderFrame();captureStartup("native-startup-runeschema.png");
                // Loaded: the last frame shows the ready label, then the indicator leaves.
                HelpyStartupProgress::Finished=true;HelpyStartupProgress::FinishedAt=HelpyStartupProgress::Clock::now()-std::chrono::milliseconds(600);RenderFrame();captureStartup("native-startup-ready.png");
                if(HelpyPreviewHooks::StartupLabel!=HelpyBranding::ReadyLabel)throw std::runtime_error("The loaded startup frame must read "+std::string(HelpyBranding::ReadyLabel));
                HelpyStartupProgress::FinishedAt=HelpyStartupProgress::Clock::now()-std::chrono::seconds(3);if(HelpyStartupProgress::Visible())throw std::runtime_error("The ready frame must leave after its hold");
                HelpyStartupProgress::Finished=false;HelpyStartupProgress::Pid=0;HelpyImGuiTheme::Current.showStartupProgress=startupEnabled;
                m_nativeOverlay.Shutdown();DiagnosticFeed=priorFeed;
            }
            for(const auto& error:PageErrors)if(!error.empty())throw std::runtime_error(error);
            std::ofstream report(output/"render-result.txt");report<<"Rendered all seven production workspaces with synthetic metadata; no game actions called.\n";
            report<<"Cart delivery button stays inside the viewport with a staged item.\n";
            report<<"Steam/Game Pass/server/unknown runtime badges, honest version labels, Credits and MIT Legal notices rendered; runtime footer stays in the viewport.\n";
            if(width>=1200&&height>=850)report<<"Native metadata hover card, browser-to-cart drag and metadata, cart-to-browser return drag, right-click Add to cart, recipe input/output drops, cross-workspace cart drag/persistence, native-format map image/player markers, map coordinates, temporary resource, permanent enemy, native building/teleport-stone and named-player teleport requests, spawn/tool sections, and page error isolation passed.\n";
        }else{
            ShowWindow(m_hwnd,SW_SHOW);m_visible=true;MSG message{};bool done=false;
            while(!done){while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){if(message.message==WM_QUIT||message.message==WM_CLOSE){done=true;break;}TranslateMessage(&message);DispatchMessageW(&message);}if(!done)RenderFrame();}
        }
    }catch(const std::exception& error){std::filesystem::create_directories(output);std::ofstream(output/"render-error.txt")<<error.what();result=4;}
    RuneSchemaSettingsPanel::Remote={};ItemIconCache::ClearRemote();LazyCatalog::ClearRemote();SpawnToolRequests::ClearRemote();
    RuneSchemaProfile::Shutdown();JournalPanel::Shutdown();SpawnBrowserSettings::Shutdown();PlayerPortraitPicker::Shutdown();ItemIconCache::Shutdown();HelpyWikiIcons::Cancel();DestroyItemBay();DestroyIconCache();for(size_t i=0;i<m_workspaces.size();++i)DestroyWorkspacePanel(i);ImGui_ImplDX11_Shutdown();ItemIconCache::ReleaseTextures();MapPanel::Shutdown();HelpyWikiIcons::Shutdown();
    if(MapPanel::Data.Texture||!MapPanel::Data.Retired.empty()||!HelpyWikiIcons::Names().empty()||MapPanel::MapCacheWriter.valid())result=4;
    ImGui_ImplWin32_Shutdown();ImGui::DestroyContext();ReleaseBrandTextures();DestroyDevice();
    DestroyWindow(m_hwnd);m_hwnd=nullptr;UnregisterClassW(wc.lpszClassName,m_module);if(SUCCEEDED(com))CoUninitialize();return result;
}
#endif

void HelpyStandaloneWindow::RenderFrame() {
    HelpyCompanionSurface::Current.Window=m_hwnd;HelpyCompanionSurface::Current.Device=m_device;HelpyCompanionSurface::Current.Context=m_context;HelpyPluginIcons::Device=m_device;
#if defined(HELPY_PREVIEW)
    const bool helpBrowser=std::getenv("RUNESCHEMA_HELPY_WEB_PREVIEW")!=nullptr;
#else
    const bool helpBrowser=PluginRuntimeServices::ExternalDesktop;
#endif
    HelpySupportPage::Frame support(m_hwnd,m_module,m_device,helpBrowser&&!m_gameOverlay.Active()&&!m_nativeOverlay.Presenting()&&!m_nativeOverlay.NotificationsVisible());
    // Plugin web pages ride in an owned window, so unlike the support page they also show in the game overlay.
    // Web pages: over Helpy's window, or captured into the native in-game overlay; none on the notifications HUD or a server.
    const auto webMode=!PluginRuntimeServices::ExternalDesktop||HelpyEnvironment::Server()?HelpyWebPane::Mode::Hidden
        :m_nativeOverlay.Visible()?HelpyWebPane::Mode::Texture
        :m_nativeOverlay.Presenting()||m_nativeOverlay.NotificationsVisible()?HelpyWebPane::Mode::Hidden:HelpyWebPane::Mode::Window;
    SyncBrowser();if(!RuneSchemaSettingsPanel::BrowserSettings)RuneSchemaSettingsPanel::BrowserSettings=RenderBrowserSettings;
    HelpyWebPane::Frame webPages(m_hwnd,m_module,webMode,m_device);
    HelpyFeatureSettings::Load();const bool modMenuLoaded=ModMenu2Panel::Loaded();HelpyImGuiTheme::Current.workspaces.ModMenu=HelpyFeatureSettings::Key&&modMenuLoaded;RuneSchemaSettingsPanel::ModMenuSettings=modMenuLoaded?ModMenu2Panel::Settings:std::function<void()>{};
    HudViewport={};HudOrigin={};
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::MenuTabs.clear();
#endif
    if(!m_device||!m_context||!m_swapChain||!m_target){SetError("Helpy render surface is unavailable after a display change; reopen Helpy after the display is ready.");ClosePopup();return;}
    if(m_nativeOverlay.NotificationsVisible()){
        ImGui_ImplDX11_NewFrame();ImGui_ImplWin32_NewFrame();auto& io=ImGui::GetIO();const auto* page=m_nativeOverlay.Page();
        io.DisplaySize={float(page->Width),float(page->Height)};io.DisplayFramebufferScale={1,1};io.MouseDrawCursor=false;
        io.ClearInputKeys();io.ClearInputMouse();io.AddMousePosEvent(-FLT_MAX,-FLT_MAX);
        MainSurfacePosition={0,0};MainSurfaceSize=io.DisplaySize;ImGui::NewFrame();
        HudViewport={page->ViewportWidth?float(page->ViewportWidth):float(page->Width),page->ViewportHeight?float(page->ViewportHeight):float(page->Height)};HudOrigin={float(page->Left),float(page->Top)};
        {HelpyImGuiTheme::Scope skin(HelpyImGuiTheme::Current);if(UiRegularFont)ImGui::PushFont(UiRegularFont);
            RenderDiagnosticToasts(HelpyImGuiTheme::Current,false);HelpyMiniMap::Draw(HelpyImGuiTheme::Current,HudViewport,HudOrigin);RenderCoordinates(HelpyImGuiTheme::Current);
            RenderStartupProgress(HelpyImGuiTheme::Current,HudOrigin,HudViewport);RenderGamerPoints(HelpyImGuiTheme::Current);
            if(UiRegularFont)ImGui::PopFont();}
        ImGui::Render();const int slot=m_nativeOverlay.Begin();if(slot>=0){auto* target=m_nativeOverlay.Target(slot);const float clear[4]{};
            m_context->OMSetRenderTargets(1,&target,nullptr);m_context->ClearRenderTargetView(target,clear);ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());m_nativeOverlay.Publish(slot);}return;
    }
#if !defined(HELPY_PREVIEW)
    if(!LazyCatalog::LocalSubmit)HelpyCachedCatalog::Configure();
#endif
    if(PluginRuntimeServices::ProfileChanged.exchange(false)){
        RuneSchemaProfile::Load(HostServices::StateDirectory());HelpyPersonalization::Load(RuneSchemaProfile::Ready?RuneSchemaProfile::Data("labels.json"):HostServices::StateDirectory()/"personalization.json");
    }
    HelpyDownloads::Initialize();
    HelpyMapCache::Initialize();HelpyMapCache::Poll();HelpyWikiIcons::Initialize();
    if(PendingWikiInitialAssets&&!HelpyMapCache::Busy()&&HelpyMapCache::Current().Data&&!HelpyWikiIcons::Busy()){
        PendingWikiInitialAssets=false;HelpyWikiIcons::Start(MapPanel::WikiNames(),HelpyMapCache::Current().CachedBuild);
    }
    if(HelpyDownloads::Poll()){ReleaseBrandTextures(false);LoadBrandTextures(m_device);}
#if defined(HELPY_PREVIEW)
    HelpyIconPacks::Poll();
#endif
    if(HelpyIconPacks::CompletionNotify){PushToast(HelpyIconPacks::Status,5.0);HelpyIconPacks::CompletionNotify=false;}
    static uint64_t importedReferences=0;
    if(importedReferences!=HelpyIconPacks::ReferencesRevision){
        importedReferences=HelpyIconPacks::ReferencesRevision;
        HelpyCachedCatalog::Files.Invalidate();NotificationsPanel::Refresh=true;NotificationsPanel::RefreshAt={};
        NativeJournalCache::NextBundle={};NativeJournalCache::BundleStamp.clear();
        auto& items=LazyCatalog::For(0);items.Cache.clear();HelpyCachedCatalog::NextWarm={};HelpyCachedCatalog::Warming=true;
    }
    static uint64_t uiGeneration=0;
    const auto generation=SpawnToolRequests::CurrentGeneration();
    if(generation!=uiGeneration){LazyCatalog::ResetForGeneration(generation);uiGeneration=generation;}
#if !defined(HELPY_PREVIEW)
    if(HelpySourceCache::Poll(HostServices::ModDirectory())){
        ItemIconCache::InvalidateSource(true);
        if(HelpySourceCache::CatalogInvalidationRevision==HelpySourceCache::Revision){
            SpawnToolsPanel::InvalidateCartChecks();
            LazyCatalog::InvalidateSources(HelpySourceCache::RemovalRevision==HelpySourceCache::Revision);
            ItemDetails::Cache.clear();ItemDetails::Pending=0;ItemGridPicker::DetailsPopup.Open=false;
            // Keep the presentation snapshot until the bounded refresh commits.
        }else{
            HelpyCacheSources::Plan sources;sources.DeclaredOwners=HelpySourceCache::Current.DeclaredOwners;
            LazyCatalog::RefreshSourceMetadata(sources,HelpySourceCache::Current.NativePlugins);
        }
    }
#endif
    LazyCatalog::PumpBackendSignal();LazyCatalog::CheckTimeouts();
#if !defined(HELPY_PREVIEW)
    // Preview rows are useful before live source inspection completes.
    // Revalidate in place; do not blank the Item Bay during this handoff.
    static auto nextPreviewCheck=std::chrono::steady_clock::time_point{};
    auto& previewCatalog=LazyCatalog::For(0);const auto previewNow=std::chrono::steady_clock::now();
    if(HelpyRuntimePreferences::PassiveRefresh.load()&&HelpyCachedCatalog::Connected()&&previewCatalog.CachePreview&&!previewCatalog.Pending&&!previewCatalog.Refreshing&&previewNow>=nextPreviewCheck){
        nextPreviewCheck=previewNow+std::chrono::seconds(15);previewCatalog.Cache.clear();LazyCatalog::Retry(0);
    }
#endif
    RuntimeConnectionPanel::Poll();
    if(FontRescanRequested.exchange(false)) {
        auto& io=ImGui::GetIO();ImGui_ImplDX11_InvalidateDeviceObjects();io.Fonts->Clear();LoadUiFontFamilies(io);SelectUiFontFamily(HelpyImGuiTheme::Current.fontFamily);io.FontDefault=UiRegularFont;
    }
    HelpyImGuiTheme::Poll();
    HelpyPerformance::Poll(HelpyImGuiTheme::Current.showFps,HelpyImGuiTheme::Current.fpsRefreshMs,RuneSchemaSettingsPanel::Remote);
    HelpyBackgrounds::Pump();
    SourceBanners::Pump();
#if !defined(HELPY_PREVIEW)
    HelpyIconPacks::PollPackaged();
#endif
    ApplyCaptionTheme(m_hwnd,HelpyImGuiTheme::Current,false,m_gameOverlay.Active(),&m_composition,HelpyCompanionSurface::Opaque());
    PlayerPortraitPicker::Pump();SpawnBrowserSettings::Pump();
    PlayerInventoryPanel::BindRecipient=[] {
        using namespace PlayerInventoryPanel;
        const auto path=ItemPresentation::Text(Target,"Path");const auto guid=ItemPresentation::Text(Target,"Guid");
        const auto* current=SpawnToolsPanel::CurrentCartPlayer(SpawnToolsPanel::UiSnapshot,path);
        if(Container||Personal||ItemGridPicker::SharedCart.Delivery()||Generation!=SpawnToolRequests::CurrentGeneration()||guid.empty()||!current||ItemPresentation::Text(*current,"Guid")!=guid)return false;
        const auto targets=SpawnToolsPanel::EffectiveCartRecipients();
        if(targets.size()!=1||targets[0].Path!=path){SpawnToolsPanel::SelectedPlayer=path;SpawnToolsPanel::CartRecipients={{path,ItemPresentation::Text(*current,"Name")}};SpawnToolsPanel::CartRecipientsChosen=true;SpawnToolsPanel::InvalidateCartChecks();}
        return true;
    };
    PlayerInventoryPanel::RenderCart=[](float height){SpawnToolsPanel::RenderCartDock({0,height},[]{ImGui::TextWrapped("%s · player inventory",PlayerInventoryPanel::Target.value("Name",std::string("Player")).c_str());});};
    const bool native=m_nativeOverlay.Visible();HelpyImGuiTheme::NativePresentation=native;
    const bool transparentOverlay=(native||m_gameOverlay.Active())&&(native||m_composition.Active());
    std::array<bool,7> detached{ItemGridPicker::DetachedBay,HelpyIconPacks::Detached,WorkspaceDetached(0),WorkspaceDetached(1),WorkspaceDetached(2),WorkspaceDetached(3),WorkspaceDetached(4)};
    if(native){ItemGridPicker::DetachedBay=false;HelpyIconPacks::Detached=false;for(size_t i=0;i<5;++i)WorkspaceDetached(i)=false;}
    const auto restoreDetached=[&](void*){if(native){ItemGridPicker::DetachedBay=detached[0];HelpyIconPacks::Detached=detached[1];for(size_t i=0;i<5;++i)WorkspaceDetached(i)=detached[i+2];}HelpyImGuiTheme::NativePresentation=false;HelpyImGuiTheme::OverlayRenderScale=1.f;};
    std::unique_ptr<void,decltype(restoreDetached)> detachedScope(reinterpret_cast<void*>(1),restoreDetached);
    const bool bayVisible=!native&&SyncItemBay(),cacheVisible=!native&&SyncIconCache();const std::array workspaceVisible{!native&&SyncWorkspacePanel(0),!native&&SyncWorkspacePanel(1),!native&&SyncWorkspacePanel(2),!native&&SyncWorkspacePanel(3),!native&&SyncWorkspacePanel(4)};
    HelpyImGuiTheme::OverlayRenderScale=(native||m_gameOverlay.Active())?HelpyImGuiTheme::Current.overlayUiScale:1.f;
    ImGui::GetIO().MouseDrawCursor=native&&!m_nativeOverlay.HardwareCursor();
    ImGui_ImplDX11_NewFrame();ImGui_ImplWin32_NewFrame();auto& frameIo=ImGui::GetIO();const auto& t=HelpyImGuiTheme::Current;SelectUiFontFamily(t.fontFamily);frameIo.FontDefault=UiRegularFont;frameIo.FontGlobalScale=std::clamp(t.Scale()*t.fontScale,0.50f,4.00f);
    const auto foreground=GetForegroundWindow();
    const bool controllerFocused=native?foreground==m_nativeOverlay.GameWindow():OwnsWindow(foreground)||(m_gameOverlay.Active()&&GameWindow(foreground));
#if !defined(HELPY_PREVIEW)
    if(native||m_gameOverlay.Active())frameIo.AddFocusEvent(controllerFocused);
#endif
    const bool pointerInteractive=m_visible.load()&&t.inputMode!=1&&controllerFocused&&!HelpyBindingPicker::Recording();
    if(native){auto* page=m_nativeOverlay.Page();HelpyOverlayInput::Feed(*page,m_nativeOverlay.GameWindow());frameIo.DisplaySize={float(page->Width),float(page->Height)};frameIo.DisplayFramebufferScale={1,1};const auto pad=HelpyOverlayInput::FreshPad(*page);
#if defined(HELPY_PREVIEW)
        const XINPUT_GAMEPAD neutral{};HelpyControllerInput::Poll(t.inputMode,&neutral,pointerInteractive);
#else
        if(controllerFocused)HelpyControllerInput::Poll(t.inputMode,pad?&*pad:nullptr,pointerInteractive);else{HelpyControllerInput::Suspend();HelpyControllerInput::Poll(1);}
#endif
        NativeCaption.Controls={LONG(page->Width)-138,NativeCaption.Border,LONG(page->Width),NativeCaption.Height};}
    else {
#if defined(HELPY_PREVIEW)
        const XINPUT_GAMEPAD neutral{};HelpyControllerInput::Poll(t.inputMode,&neutral,pointerInteractive);
#else
        if(controllerFocused)HelpyControllerInput::Poll(t.inputMode,nullptr,pointerInteractive);else{HelpyControllerInput::Suspend();HelpyControllerInput::Poll(1);}
#endif
    }
    MainSurfacePosition={0,0};MainSurfaceSize=frameIo.DisplaySize;DesktopBayLayout::Canvas bayCanvas;
    if(bayVisible||cacheVisible||std::any_of(workspaceVisible.begin(),workspaceVisible.end(),[](bool visible){return visible;})){
        const auto surface=[](HWND window){RECT r{};POINT p{};GetClientRect(window,&r);ClientToScreen(window,&p);return DesktopBayLayout::Rect{float(p.x),float(p.y),float(r.right),float(r.bottom)};};
        const auto main=surface(m_hwnd);
        bayCanvas=DesktopBayLayout::Arrange(main,bayVisible?surface(m_bayWindow):main,cacheVisible?surface(m_cacheWindow):main,workspaceVisible[0]?surface(m_workspaces[0].Window):main,workspaceVisible[1]?surface(m_workspaces[1].Window):main,workspaceVisible[2]?surface(m_workspaces[2].Window):main,workspaceVisible[3]?surface(m_workspaces[3].Window):main,workspaceVisible[4]?surface(m_workspaces[4].Window):main);
        MainSurfacePosition={bayCanvas.Main.X,bayCanvas.Main.Y};MainSurfaceSize={bayCanvas.Main.Width,bayCanvas.Main.Height};frameIo.DisplaySize={bayCanvas.Width,bayCanvas.Height};
        POINT cursor{};if(GetCursorPos(&cursor))frameIo.AddMousePosEvent(float(cursor.x)-bayCanvas.X,float(cursor.y)-bayCanvas.Y);
    }
#if defined(HELPY_PREVIEW)
    if(HelpyPreviewHooks::MouseEnabled){frameIo.ConfigInputTrickleEventQueue=false;frameIo.AddFocusEvent(true);frameIo.AddMousePosEvent(HelpyPreviewHooks::Mouse.x,HelpyPreviewHooks::Mouse.y);frameIo.AddMouseButtonEvent(0,HelpyPreviewHooks::MouseDown);frameIo.AddMouseButtonEvent(1,HelpyPreviewHooks::RightDown);frameIo.AddKeyEvent(ImGuiMod_Ctrl,HelpyPreviewHooks::ControlDown);}
#endif
#if defined(HELPY_PREVIEW)
    frameIo.DeltaTime=1.f/60.f; // Capture I/O and machine load must not advance an input-test animation.
#endif
    const auto touchPointer=HelpyControllerInput::UpdatePointer(t.controllerTouchpad&&pointerInteractive,t.controllerCursor&&pointerInteractive);
#if !defined(HELPY_PREVIEW)
    if(touchPointer&&controllerFocused&&GetForegroundWindow()==foreground){
        POINT point{LONG(touchPointer->x),LONG(touchPointer->y)};
        if(bayVisible||cacheVisible||std::any_of(workspaceVisible.begin(),workspaceVisible.end(),[](bool visible){return visible;})){point.x+=LONG(bayCanvas.X);point.y+=LONG(bayCanvas.Y);}
        else{
            if(native){RECT client{};GetClientRect(m_nativeOverlay.GameWindow(),&client);const auto mapped=HelpyOverlayInput::ClientPosition(*m_nativeOverlay.Page(),*touchPointer,{float(client.right),float(client.bottom)});point={LONG(mapped.x),LONG(mapped.y)};}
            ClientToScreen(native?m_nativeOverlay.GameWindow():m_hwnd,&point);
        }
        SetCursorPos(point.x,point.y);
    }
#endif
    const bool popupAtFrameStart=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId);
    const int popupDepthAtFrameStart=ImGui::GetCurrentContext()->OpenPopupStack.Size;HelpyMenu::PopupDepthAtFrameStart=popupDepthAtFrameStart;
    const bool activeAtFrameStart=ImGui::IsAnyItemActive();HelpyMenu::WidgetActiveAtFrameStart=activeAtFrameStart;
    if(HelpyCompanionSurface::CapturesInput())frameIo.ConfigFlags&=~ImGuiConfigFlags_NavEnableGamepad;
    ImGui::NewFrame();if(!HelpyCompanionSurface::CapturesInput())HelpyControllerInput::Observe(t.inputMode);HelpyWikiIcons::Poll();
    if(!RuneSchemaProfile::Initialized)RuneSchemaProfile::Load(HostServices::StateDirectory());
    if(!HelpyPersonalization::Initialized)HelpyPersonalization::Load(RuneSchemaProfile::Ready?RuneSchemaProfile::Data("labels.json"):HostServices::StateDirectory()/"personalization.json");
    if(!HelpyNavigationOrder::Initialized)HelpyNavigationOrder::Load(HostServices::StateDirectory()/"navigation-order.json");
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::BackgroundDraws=0;HelpyPreviewHooks::RuntimeBadgeDraws=0;
#endif
    const auto framePosition=MainSurfacePosition,frameSize=MainSurfaceSize;
    MainSurfacePosition.y+=NativeCaption.Height;MainSurfaceSize.y=std::max(1.f,MainSurfaceSize.y-NativeCaption.Height);
    ItemGridPicker::DetailsSurfaceMin=MainSurfacePosition;ItemGridPicker::DetailsSurfaceSize=MainSurfaceSize;
    LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());
    HelpyWindowChrome::Bounds(MainSurfacePosition,MainSurfaceSize);
    // Dialogs, hover cards and drags live on Helpy's own surface and end with their page.
    HelpyImGuiTheme::SetCanvas(MainSurfacePosition,MainSurfaceSize);HelpyImGuiTheme::CloseOrphanedPopups();
    ImGui::SetNextWindowPos(framePosition);ImGui::SetNextWindowSize(frameSize);
    ImGui::SetNextWindowScroll({0,0}); // Only inner page panels scroll; native caption and splash stay fixed.
    auto backing=t.window;if(transparentOverlay)backing.w=HelpyBackgrounds::Opaque()?0.f:std::clamp(t.overlayOpacity,.6f,1.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,backing);ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,0.0f);ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0.0f);
    if(ImGui::Begin("##RuneSchemaHelpyStandalone",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoBringToFrontOnFocus)) {
        const float backgroundOpacity=transparentOverlay?std::clamp(t.overlayOpacity,.6f,1.f):1.f;
        HelpyBackgrounds::DrawWindow(backgroundOpacity);
        if(!SplashEntered&&t.splashBackgrounds)HelpyBackgrounds::DrawSplash(SplashElapsed(),ClientAreaAnimations!=FALSE,backgroundOpacity);
        if(NativeCaption.Height){
            const float icon=float(NativeCaption.Icon),inset=8.f*NativeCaption.Dpi/96.f;
            const ImVec2 at{framePosition.x+inset,framePosition.y+(NativeCaption.Height-icon)*.5f};
            DrawThemedLogo(ImGui::GetWindowDrawList(),at,{at.x+icon,at.y+icon},t);
            if(native){HelpyImGuiTheme::Scope captionSkin(t);const auto cursor=ImGui::GetCursorScreenPos();const float width=t.X(64);ImGui::SetCursorScreenPos({framePosition.x+frameSize.x-width-t.X(8),framePosition.y+3});if(HelpyImGuiTheme::SoftButton("Hide",{width,float(std::max(18,NativeCaption.Height-6))}))ClosePopup();ImGui::SetCursorScreenPos(cursor);}
            else HelpyWindowChrome::RenderNativeCaption(NativeCaption,framePosition,t);
            if(t.showFps){
                const auto text=HelpyPerformance::Label(HelpyEnvironment::Server());const auto size=ImGui::CalcTextSize(text.c_str());
                const float right=framePosition.x+NativeCaption.Controls.left-inset;
                if(right-size.x>at.x+icon+inset)ImGui::GetWindowDrawList()->AddText({right-size.x,framePosition.y+(NativeCaption.Height-size.y)*.5f},ImGui::GetColorU32(t.textDisabled),text.c_str());
            }
        }
        ImGui::SetCursorPosY(ImGui::GetCursorPosY()+float(NativeCaption.Height));
        HelpyImGuiTheme::Scope skin(t);ImFont* workspaceFont=(t.textBold&&UiBoldFont)?UiBoldFont:UiRegularFont;
        if(workspaceFont)ImGui::PushFont(workspaceFont);
        const bool controller=HelpyControllerInput::Selection.Controller;
        if(controller)ImGui::SetNavCursorVisible(!HelpyControllerInput::PointerMode);
        const bool itemBay=SplashEntered&&(CurrentPage==Page::Items||bayVisible)&&HelpyControllerInput::ItemBayFrame>=ImGui::GetFrameCount()-1;
        const bool map=SplashEntered&&CurrentPage==Page::Map&&!DetachedWorkspaces[0];
        const auto hints=controller?HelpyControllerInput::HintItems(HelpyBindingActions::Controller(),!SplashEntered,itemBay)
            :HelpyControllerInput::DesktopHints(HelpyBindingActions::Keyboard(),!SplashEntered,itemBay,map,true);
        const float footer=HelpyControllerInput::HintsHeight(ImGui::GetContentRegionAvail().x,hints);
        MainSurfaceSize.y=std::max(1.f,MainSurfaceSize.y-footer);
        ItemGridPicker::DetailsSurfaceSize=MainSurfaceSize;HelpyWindowChrome::Bounds(MainSurfacePosition,MainSurfaceSize);
        HelpyImGuiTheme::BeginPanel("##workspace-with-hints",{0,std::max(1.f,ImGui::GetContentRegionAvail().y-footer)},false,ImGuiWindowFlags_NoBackground);
        const bool taskbar=HelpyTaskbar::Current.Count()!=0;
        if(taskbar)HelpyImGuiTheme::BeginPanel("##helpy-workspace-above-taskbar",{0,std::max(1.0f,ImGui::GetContentRegionAvail().y-ImGui::GetFrameHeightWithSpacing()*(HelpyTaskbar::Current.Count()>2?2:1)-t.Y(12))},false);
        RenderWorkspace(t);
        NotificationsPanel::Prompt();
        ModMetadataPanel::Render();
        ModSaveFilesPanel::Render();
        AchievementsPanel::RenderModWindow();
        if(taskbar){
            PS::HelpyImGuiTheme::EndPanel();ImGui::Separator();
            const float logoSize=ImGui::GetFrameHeight();const auto logo=ImGui::GetCursorScreenPos();
            ImGui::Dummy({logoSize,logoSize});DrawThemedLogo(ImGui::GetWindowDrawList(),logo,{logo.x+logoSize,logo.y+logoSize},t);
            if(ImGui::IsItemHovered())HelpyImGuiTheme::Tooltip("RuneSchema · minimized windows");
            const auto restore=[&](const char* label,HelpyTaskbar::Window task,HWND window){
                if(HelpyTaskbar::Current.Contains(task)){if(ImGui::GetContentRegionAvail().x>ImGui::CalcTextSize(label).x+t.X(24))ImGui::SameLine();if(HelpyImGuiTheme::SoftButton(label)){
                    HelpyTaskbar::Current.Restore(task);if(window){ShowWindow(window,SW_RESTORE);SetForegroundWindow(window);SetFocus(window);}
                }
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::AuthoringButtons[label]=HelpyPreviewHooks::LastRect();
#endif
                }
            };
            restore("Restore Item Bay",HelpyTaskbar::Window::ItemBay,m_bayWindow);
            restore("Restore cache",HelpyTaskbar::Window::IconCache,m_cacheWindow);
            restore("Restore Map",HelpyTaskbar::Window::Map,m_workspaces[0].Window);
            restore("Restore Recipes",HelpyTaskbar::Window::Recipes,m_workspaces[1].Window);
            restore("Restore Runtime",HelpyTaskbar::Window::Runtime,m_workspaces[2].Window);
            restore("Restore Party",HelpyTaskbar::Window::Party,m_workspaces[3].Window);
            restore("Restore inventory",HelpyTaskbar::Window::Inventory,m_workspaces[4].Window);
        }
        PS::HelpyImGuiTheme::EndPanel();
        HelpyControllerInput::Hints(t.controllerGlyphs,hints);
        if(controller&&!HelpyCompanionSurface::CapturesInput()){
            if(SplashEntered&&!popupAtFrameStart&&!activeAtFrameStart&&!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId)&&!frameIo.WantTextInput&&!ImGui::GetDragDropPayload()){
                const int direction=ImGui::IsAnyItemActive()?0:ImGui::IsKeyPressed(ImGuiKey_GamepadR2,false)?1:ImGui::IsKeyPressed(ImGuiKey_GamepadL2,false)?-1:0;
                if(direction){const auto pages=HelpyNavigationOrder::WorkspacePages(t.workspaces,HelpyEnvironment::Server());if(!pages.empty()){auto found=std::find(pages.begin(),pages.end(),HelpyNavigation::Parent(CurrentPage));const auto at=found==pages.end()?(direction>0?-1:0):int(found-pages.begin());OpenSidebarPage(pages[(at+direction+int(pages.size()))%int(pages.size())],t);}}
            }
        }
        if(workspaceFont)ImGui::PopFont();
    }
    ImGui::End();ImGui::PopStyleVar(2);ImGui::PopStyleColor();HudExtensionsPanel::RenderActive(activeAtFrameStart,popupDepthAtFrameStart>1);{HelpyImGuiTheme::Scope skin(t);SpawnToolsPanel::RenderQuickSend();}if(UiRegularFont)ImGui::PushFont(UiRegularFont);RenderToasts(t);RenderDiagnosticToasts(t);if(UiRegularFont)ImGui::PopFont();
    {const bool show=m_visible.load()&&CurrentPage==Page::ModMenu2&&SplashEntered;const auto* page=m_nativeOverlay.Page();const auto rect=page?"view:"+std::to_string(page->Left)+","+std::to_string(page->Top)+","+std::to_string(page->Width)+","+std::to_string(page->Height):std::string{};ModMenu2Panel::Visibility(show,rect);}
    RuntimeDetailsPanel::RenderDocked(t,MainSurfacePosition,MainSurfaceSize);
    PartyMemberView::RenderInspector();
    PersonalizationPanel::Render();
    if(bayVisible){
        ItemGridPicker::DetailsSurfaceMin={bayCanvas.Bay.X,bayCanvas.Bay.Y};ItemGridPicker::DetailsSurfaceSize={bayCanvas.Bay.Width,bayCanvas.Bay.Height};
        ImGui::SetNextWindowPos({bayCanvas.Bay.X,bayCanvas.Bay.Y});ImGui::SetNextWindowSize({bayCanvas.Bay.Width,bayCanvas.Bay.Height});
        ImGui::PushStyleColor(ImGuiCol_WindowBg,t.window);ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,0);
        if(ImGui::Begin("##RsmkDetachedItemBay",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings)){
            HelpyBackgrounds::DrawWindow();
            HelpyImGuiTheme::Scope skin(t);if(UiRegularFont)ImGui::PushFont(UiRegularFont);
            ImGui::TextUnformatted("Item Bay");ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Dock back"))ItemGridPicker::DetachedBay=false;
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::BayDock=HelpyPreviewHooks::LastRect();
#endif
            ImGui::Separator();ItemGridPicker::RenderingDetachedBay=true;
            try{ItemGridPicker::RenderShared(SpawnToolsPanel::UiSnapshot,SpawnToolsPanel::UiRevision,true);}catch(...){ItemGridPicker::RenderingDetachedBay=false;throw;}
            ItemGridPicker::RenderingDetachedBay=false;if(UiRegularFont)ImGui::PopFont();
        }ImGui::End();ImGui::PopStyleVar();ImGui::PopStyleColor();
    }
    if(HelpyIconPacks::Open&&!HelpyIconPacks::Detached)ImGui::SetNextWindowPos({MainSurfacePosition.x+MainSurfaceSize.x*.5f,MainSurfacePosition.y+MainSurfaceSize.y*.5f},ImGuiCond_Appearing,{.5f,.5f});
    HelpyIconPacks::RenderDockedWindow(SpawnToolsPanel::UiSnapshot.value("_CatalogIndexing",false));
    if(cacheVisible){
        ImGui::SetNextWindowPos({bayCanvas.Cache.X,bayCanvas.Cache.Y});ImGui::SetNextWindowSize({bayCanvas.Cache.Width,bayCanvas.Cache.Height});
        ImGui::PushStyleColor(ImGuiCol_WindowBg,t.window);ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,0);
        if(ImGui::Begin("##RsmkDetachedIconCache",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings)){
            HelpyBackgrounds::DrawWindow();
            HelpyImGuiTheme::Scope skin(t);if(UiRegularFont)ImGui::PushFont(UiRegularFont);
            HelpyIconPacks::RenderWindowContents(SpawnToolsPanel::UiSnapshot.value("_CatalogIndexing",false));if(UiRegularFont)ImGui::PopFont();
        }ImGui::End();ImGui::PopStyleVar();ImGui::PopStyleColor();
    }
    for(size_t i=0;i<m_workspaces.size();++i)if(workspaceVisible[i]){
        const auto rect=WorkspaceRect(i,bayCanvas);
        if(i==3){HelpyImGuiTheme::Scope skin(t);MapPanel::Party({rect.X,rect.Y},{rect.X+rect.Width,rect.Y+rect.Height},true);if(!MapPanel::Data.PartyDetached)CurrentPage=Page::Map;continue;}
        ItemGridPicker::DetailsSurfaceMin={rect.X,rect.Y};ItemGridPicker::DetailsSurfaceSize={rect.Width,rect.Height};
        ImGui::SetNextWindowPos({rect.X,rect.Y});ImGui::SetNextWindowSize({rect.Width,rect.Height});
        ImGui::PushStyleColor(ImGuiCol_WindowBg,t.window);ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,0);
        if(ImGui::Begin(WorkspaceImGuiId(i),nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings|(i==0?ImGuiWindowFlags_NoBringToFrontOnFocus:ImGuiWindowFlags_None))){
            HelpyBackgrounds::DrawWindow();
            HelpyImGuiTheme::Scope skin(t);
            if(i==4)PlayerInventoryPanel::Contents();else if(i==2)RuntimeDetailsPanel::RenderContents();else{
            ImGui::TextUnformatted(WorkspaceTitle(i));ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Dock back"))WorkspaceDetached(i)=false;
            ImGui::Separator();HelpyImGuiTheme::BeginPanel("##detached-workspace-body",{0,0});
            try{if(i==0)MapPanel::Render();else SpawnToolsPanel::Render(SpawnToolsPanel::View::Recipes);}catch(const std::exception& error){ImGui::TextWrapped("%s",error.what());}
            PS::HelpyImGuiTheme::EndPanel();
            }
        }ImGui::End();ImGui::PopStyleVar();ImGui::PopStyleColor();
    }
    {HelpyImGuiTheme::Scope skin(t);if(UiRegularFont)ImGui::PushFont(UiRegularFont);
    PlayerPortraitPicker::Render();PlayerInventoryPanel::RenderDocked();ItemGridPicker::RenderDetailsPopup();RenderServerAccessPrompt();
    if(PlayerInventoryPanel::AddWanted){PlayerInventoryPanel::AddWanted=false;
        const auto path=ItemPresentation::Text(PlayerInventoryPanel::Target,"Path");const auto* target=SpawnToolsPanel::CurrentCartPlayer(SpawnToolsPanel::UiSnapshot,path);
        if(!ItemGridPicker::SharedCart.Delivery()&&PlayerInventoryPanel::Generation==SpawnToolRequests::CurrentGeneration()&&target&&ItemPresentation::Text(*target,"Guid")==ItemPresentation::Text(PlayerInventoryPanel::Target,"Guid")){
            SpawnToolsPanel::SelectedPlayer=path;SpawnToolsPanel::CartRecipients={{path,ItemPresentation::Text(*target,"Name")}};SpawnToolsPanel::CartRecipientsChosen=true;CurrentPage=Page::Items;PushToast("Item Service recipient selected. Review your cart before delivery.",4);
        }else PushToast("Cannot change recipient during delivery or after a player/world change. Refresh and retry.",4);
    }
    if(UiRegularFont)ImGui::PopFont();}
    // Submit once, after every visible panel has declared this frame's demand.
    ItemIconCache::Update();
    HelpyControllerInput::ResolvePaneNavigation();
    HelpyControllerInput::DrawPointer();
    ImGui::Render();
    if(native)m_nativeOverlay.Cursor(ImGui::GetMouseCursor());
    if(native){const int slot=m_nativeOverlay.Begin();if(slot>=0){auto* target=m_nativeOverlay.Target(slot);const float clear[4]{};m_context->OMSetRenderTargets(1,&target,nullptr);m_context->ClearRenderTargetView(target,clear);ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());m_nativeOverlay.Publish(slot);}return;}
    const float clear[4]{transparentOverlay?0.f:t.window.x,transparentOverlay?0.f:t.window.y,transparentOverlay?0.f:t.window.z,transparentOverlay?0.f:t.window.w};m_context->OMSetRenderTargets(1,&m_target,nullptr);m_context->ClearRenderTargetView(m_target,clear);
    auto mainDraw=*ImGui::GetDrawData();mainDraw.DisplayPos=framePosition;mainDraw.DisplaySize=frameSize;
    HelpySurfaceDraw::Filter(mainDraw);
    ImGui_ImplDX11_RenderDrawData(&mainDraw);
    if(bayVisible){
        m_context->OMSetRenderTargets(1,&m_bayTarget,nullptr);m_context->ClearRenderTargetView(m_bayTarget,clear);
        auto bayDraw=*ImGui::GetDrawData();bayDraw.DisplayPos={bayCanvas.Bay.X,bayCanvas.Bay.Y};bayDraw.DisplaySize={bayCanvas.Bay.Width,bayCanvas.Bay.Height};
        HelpySurfaceDraw::Filter(bayDraw);
        ImGui_ImplDX11_RenderDrawData(&bayDraw);PresentSurface(m_baySwapChain,L"Item Bay");
    }
    if(cacheVisible){
        m_context->OMSetRenderTargets(1,&m_cacheTarget,nullptr);m_context->ClearRenderTargetView(m_cacheTarget,clear);
        auto cacheDraw=*ImGui::GetDrawData();cacheDraw.DisplayPos={bayCanvas.Cache.X,bayCanvas.Cache.Y};cacheDraw.DisplaySize={bayCanvas.Cache.Width,bayCanvas.Cache.Height};
        HelpySurfaceDraw::Filter(cacheDraw);
        ImGui_ImplDX11_RenderDrawData(&cacheDraw);PresentSurface(m_cacheSwapChain,L"Icon Cache");
    }
    for(size_t i=0;i<m_workspaces.size();++i)if(workspaceVisible[i]){
        auto& panel=m_workspaces[i];const auto rect=WorkspaceRect(i,bayCanvas);
        m_context->OMSetRenderTargets(1,&panel.Target,nullptr);m_context->ClearRenderTargetView(panel.Target,clear);
        auto draw=*ImGui::GetDrawData();draw.DisplayPos={rect.X,rect.Y};draw.DisplaySize={rect.Width,rect.Height};
        HelpySurfaceDraw::Filter(draw);
        ImGui_ImplDX11_RenderDrawData(&draw);PresentSurface(panel.Swap,WorkspaceCaption(i));
    }
#if defined(HELPY_PREVIEW)
    if(!PreviewCapture.empty())CapturePreview(m_device,m_context,m_swapChain,PreviewCapture);
#endif
    PresentSurface(m_swapChain,L"Helpy main window");
}

bool HelpyStandaloneWindow::SyncItemBay(){
    if(!ItemGridPicker::DetachedBay){if(m_bayWindow)DestroyItemBay();return false;}
    if(HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::ItemBay)){if(m_bayWindow)ShowWindow(m_bayWindow,SW_HIDE);return false;}
    if(!m_bayWindow){
        RECT parent{};GetWindowRect(m_hwnd,&parent);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(m_hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
        const int width=std::min(720,std::max(480,int(monitor.rcWork.right-monitor.rcWork.left))),height=std::min(700,std::max(360,int(monitor.rcWork.bottom-monitor.rcWork.top)));
        const int x=std::clamp(int((parent.left+parent.right-width)/2),int(monitor.rcWork.left),std::max(int(monitor.rcWork.left),int(monitor.rcWork.right)-width));
        const int y=std::clamp(int((parent.top+parent.bottom-height)/2),int(monitor.rcWork.top),std::max(int(monitor.rcWork.top),int(monitor.rcWork.bottom)-height));
        wchar_t windowClass[256]{};GetClassNameW(m_hwnd,windowClass,256);
        m_bayWindow=CreateWindowExW(WS_EX_TOOLWINDOW,windowClass,L"Helpy - Item Bay",WS_OVERLAPPEDWINDOW,x,y,width,height,m_hwnd,nullptr,m_module,this);
        HelpyWindowPlacement::Restore(m_bayWindow,"item-bay",420,320);if(m_bayWindow)DragAcceptFiles(m_bayWindow,TRUE);
        using Microsoft::WRL::ComPtr;ComPtr<IDXGIDevice> device;ComPtr<IDXGIAdapter> adapter;ComPtr<IDXGIFactory> factory;
        DXGI_SWAP_CHAIN_DESC description{};description.BufferCount=2;description.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        description.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;description.OutputWindow=m_bayWindow;description.SampleDesc.Count=1;description.Windowed=TRUE;description.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
        bool ready=m_bayWindow&&SUCCEEDED(m_device->QueryInterface(IID_PPV_ARGS(&device)))&&SUCCEEDED(device->GetAdapter(&adapter))
            &&SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->CreateSwapChain(m_device,&description,&m_baySwapChain));
        if(ready)ready=SUCCEEDED(AcquireRenderTarget(m_device,m_baySwapChain,&m_bayTarget));
        if(!ready){DestroyItemBay();ItemGridPicker::DetachedBay=false;PushToast("Could not open the separate Item Bay; it remains docked.",4);return false;}
        SendMessageW(m_bayWindow,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,32,32,LR_SHARED)));
        SendMessageW(m_bayWindow,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,16,16,LR_SHARED)));
        m_publishedBayWindow=m_bayWindow;
        ApplyCaptionTheme(m_bayWindow,HelpyImGuiTheme::Current,true);ShowWindow(m_bayWindow,SW_SHOWNOACTIVATE);
    }
    ApplyCaptionTheme(m_bayWindow,HelpyImGuiTheme::Current);
    return IsWindowVisible(m_bayWindow)&&!IsIconic(m_bayWindow)&&m_bayTarget;
}
void HelpyStandaloneWindow::DestroyItemBay(){
    if(m_bayWindow)RememberPlacement(m_bayWindow);
    HelpyTaskbar::Current.Forget(HelpyTaskbar::Window::ItemBay);
    m_publishedBayWindow=nullptr;
    if(m_context)m_context->OMSetRenderTargets(0,nullptr,nullptr);
    if(m_bayWindow&&GetCapture()==m_bayWindow)ReleaseCapture();
    if(m_bayTarget){m_bayTarget->Release();m_bayTarget=nullptr;}
    if(m_baySwapChain){m_baySwapChain->Release();m_baySwapChain=nullptr;}
    if(m_bayWindow){DestroyWindow(m_bayWindow);m_bayWindow=nullptr;}
    ItemGridPicker::RenderingDetachedBay=false;
}

bool HelpyStandaloneWindow::SyncIconCache(){
    if(!HelpyIconPacks::Open||!HelpyIconPacks::Detached){if(m_cacheWindow)DestroyIconCache();return false;}
    if(HelpyTaskbar::Current.Contains(HelpyTaskbar::Window::IconCache)){if(m_cacheWindow)ShowWindow(m_cacheWindow,SW_HIDE);return false;}
    if(!m_cacheWindow){
        RECT parent{};GetWindowRect(m_hwnd,&parent);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(m_hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
        const int width=std::min(640,int(monitor.rcWork.right-monitor.rcWork.left)),height=std::min(520,int(monitor.rcWork.bottom-monitor.rcWork.top));
        const int x=std::clamp(int((parent.left+parent.right-width)/2),int(monitor.rcWork.left),std::max(int(monitor.rcWork.left),int(monitor.rcWork.right)-width));
        const int y=std::clamp(int((parent.top+parent.bottom-height)/2),int(monitor.rcWork.top),std::max(int(monitor.rcWork.top),int(monitor.rcWork.bottom)-height));
        wchar_t windowClass[256]{};GetClassNameW(m_hwnd,windowClass,256);
        m_cacheWindow=CreateWindowExW(WS_EX_TOOLWINDOW,windowClass,L"Helpy - Content cache",WS_OVERLAPPEDWINDOW,x,y,width,height,m_hwnd,nullptr,m_module,this);
        HelpyWindowPlacement::Restore(m_cacheWindow,"icon-cache",420,320);if(m_cacheWindow)DragAcceptFiles(m_cacheWindow,TRUE);
        using Microsoft::WRL::ComPtr;ComPtr<IDXGIDevice> device;ComPtr<IDXGIAdapter> adapter;ComPtr<IDXGIFactory> factory;
        DXGI_SWAP_CHAIN_DESC description{};description.BufferCount=2;description.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        description.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;description.OutputWindow=m_cacheWindow;description.SampleDesc.Count=1;description.Windowed=TRUE;description.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
        bool ready=m_cacheWindow&&SUCCEEDED(m_device->QueryInterface(IID_PPV_ARGS(&device)))&&SUCCEEDED(device->GetAdapter(&adapter))
            &&SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->CreateSwapChain(m_device,&description,&m_cacheSwapChain));
        if(ready)ready=SUCCEEDED(AcquireRenderTarget(m_device,m_cacheSwapChain,&m_cacheTarget));
        if(!ready){DestroyIconCache();HelpyIconPacks::Detached=false;PushToast("Could not detach the cache window; it remains in Helpy.",4);return false;}
        SendMessageW(m_cacheWindow,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,32,32,LR_SHARED)));
        SendMessageW(m_cacheWindow,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(LoadImageW(m_module,MAKEINTRESOURCEW(IDI_RSMK),IMAGE_ICON,16,16,LR_SHARED)));
        ApplyCaptionTheme(m_cacheWindow,HelpyImGuiTheme::Current,true);
        m_publishedCacheWindow=m_cacheWindow;ShowWindow(m_cacheWindow,SW_SHOWNOACTIVATE);
    }
    ApplyCaptionTheme(m_cacheWindow,HelpyImGuiTheme::Current);
    return IsWindowVisible(m_cacheWindow)&&!IsIconic(m_cacheWindow)&&m_cacheTarget;
}
void HelpyStandaloneWindow::DestroyIconCache(){
    if(m_cacheWindow)RememberPlacement(m_cacheWindow);
    HelpyTaskbar::Current.Forget(HelpyTaskbar::Window::IconCache);
    m_publishedCacheWindow=nullptr;if(m_context)m_context->OMSetRenderTargets(0,nullptr,nullptr);
    if(m_cacheWindow&&GetCapture()==m_cacheWindow)ReleaseCapture();
    if(m_cacheTarget){m_cacheTarget->Release();m_cacheTarget=nullptr;}
    if(m_cacheSwapChain){m_cacheSwapChain->Release();m_cacheSwapChain=nullptr;}
    if(m_cacheWindow){DestroyWindow(m_cacheWindow);m_cacheWindow=nullptr;}
}

#include "DetachedWorkspaces.inl"
bool HelpyStandaloneWindow::CreateDevice(const LUID* requestedAdapter) {
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    if(requestedAdapter){
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return false;
        for(UINT index=0;SUCCEEDED(factory->EnumAdapters1(index,&adapter));++index){DXGI_ADAPTER_DESC1 desc{};if(SUCCEEDED(adapter->GetDesc1(&desc))&&desc.AdapterLuid.LowPart==requestedAdapter->LowPart&&desc.AdapterLuid.HighPart==requestedAdapter->HighPart)break;adapter.Reset();}
        if(!adapter)return false;
    }
    UINT deviceFlags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;D3D_FEATURE_LEVEL feature{};constexpr D3D_FEATURE_LEVEL requested[]{D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_0};
    auto created=D3D11CreateDevice(adapter.Get(),adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,nullptr,deviceFlags,requested,2,D3D11_SDK_VERSION,&m_device,&feature,&m_context);
    if(SUCCEEDED(created)&&m_composition.Create(m_device,m_hwnd,&m_swapChain)){CreateTarget();if(m_target)return true;}
    DestroyDevice();
    SetWindowLongPtrW(m_hwnd,GWL_EXSTYLE,(GetWindowLongPtrW(m_hwnd,GWL_EXSTYLE)&~WS_EX_NOREDIRECTIONBITMAP)|WS_EX_LAYERED);
    DXGI_SWAP_CHAIN_DESC sd{};sd.BufferCount=2;sd.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;sd.OutputWindow=m_hwnd;
    sd.SampleDesc.Count=1;sd.Windowed=TRUE;sd.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;UINT flags=0;D3D_FEATURE_LEVEL level{};
    constexpr D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_0};
    auto hr=D3D11CreateDeviceAndSwapChain(adapter.Get(),adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,nullptr,flags,levels,2,D3D11_SDK_VERSION,&sd,&m_swapChain,&m_device,&level,&m_context);
    if(FAILED(hr)&&HelpyEnvironment::Server()&&!requestedAdapter){
        DestroyDevice();
        hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,flags,levels,2,D3D11_SDK_VERSION,&sd,&m_swapChain,&m_device,&level,&m_context);
    }
    if(FAILED(hr))return false;CreateTarget();return m_target!=nullptr;
}
void HelpyStandaloneWindow::RebindNativeDevice(const LUID& adapter){
    for(auto* texture:ImGui::GetPlatformIO().Textures)if(texture->BackendUserData&&texture->RefCount!=1){m_nativeOverlay.Fail("A shared UI texture prevented graphics-adapter alignment");return;}
    ItemIconCache::InvalidateSource();std::string mapFile;
    if(MapPanel::Data.Texture&&!MapPanel::Data.Texture->Pixels){mapFile=MapPanel::Data.ImageFile;MapPanel::Data.Texture->SetStatus(ImTextureStatus_WantDestroy);MapPanel::Data.Retired.push_back(MapPanel::Data.Texture);MapPanel::Data.Texture=nullptr;MapPanel::Data.ImageFile.clear();}
    std::vector<ImTextureData*> retained;
    for(auto* texture:ImGui::GetPlatformIO().Textures){
        if(texture->RefCount==1&&texture->Status!=ImTextureStatus_WantDestroy&&texture->Status!=ImTextureStatus_Destroyed&&texture->GetPixels())retained.push_back(texture);
    }
    m_nativeOverlay.AdapterChanged();const auto minimized=HelpyTaskbar::Current;
    DestroyItemBay();DestroyIconCache();for(size_t i=0;i<m_workspaces.size();++i)DestroyWorkspacePanel(i);HelpyTaskbar::Current=minimized;
    m_context->ClearState();m_context->Flush();ImGui_ImplDX11_Shutdown();ImGui::GetPlatformIO().Textures.clear();ItemIconCache::ReleaseTextures();MapPanel::Reap();ReleaseBrandTextures();DestroyDevice();
    bool aligned=CreateDevice(&adapter);
    if(!aligned){DestroyDevice();if(!CreateDevice())throw std::runtime_error("Helpy's graphics device could not be restored");}
    if(!ImGui_ImplDX11_Init(m_device,m_context))throw std::runtime_error("Helpy's renderer could not be restored");
    for(auto* texture:retained)if(!texture->BackendUserData)texture->SetStatus(ImTextureStatus_WantCreate);
    LoadBrandTextures(m_device);
    if(!mapFile.empty())try{MapPanel::LoadImage({{"File",mapFile},{"Status","Ready"}},false);}catch(const std::exception& error){SetError(std::string("Map image reload: ")+error.what());}
    if(!aligned)m_nativeOverlay.Fail("The game's graphics adapter is unavailable; desktop presentation remains available");
}
void HelpyStandaloneWindow::DestroyDevice(){HelpySupportPage::ReleaseImages();HelpyPluginIcons::Release();HelpyPluginIcons::Device=nullptr;DestroyTarget();m_composition.Reset();if(m_swapChain){m_swapChain->Release();m_swapChain=nullptr;}if(m_context){m_context->Release();m_context=nullptr;}if(m_device){m_device->Release();m_device=nullptr;}}
void HelpyStandaloneWindow::CreateTarget(){if(m_swapChain)AcquireRenderTarget(m_device,m_swapChain,&m_target);}
void HelpyStandaloneWindow::DestroyTarget(){if(m_target){m_target->Release();m_target=nullptr;}}

LRESULT CALLBACK HelpyStandaloneWindow::WndProc(HWND hwnd,UINT msg,WPARAM wParam,LPARAM lParam) {
    auto* self=reinterpret_cast<HelpyStandaloneWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE){const auto* cs=reinterpret_cast<CREATESTRUCTW*>(lParam);self=static_cast<HelpyStandaloneWindow*>(cs->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(msg==WM_EXITSIZEMOVE&&self)self->RememberPlacement(hwnd);
    if(self&&hwnd==self->m_hwnd&&PluginRuntimeServices::ExternalDesktop){
        if(msg==HelpyTrayIcon::RestartMessage()){self->m_tray.Recreate();if(!self->m_tray.Ready()&&!self->m_visible.load()){ShowWindow(hwnd,SW_MINIMIZE);}return 0;}
        if(msg==HelpyTrayIcon::Message){const auto event=LOWORD(lParam);if(event==NIN_SELECT||event==NIN_KEYSELECT)self->OpenPopup();else if(event==WM_CONTEXTMENU){const auto command=self->m_tray.Menu(wParam);if(command)PostMessageW(hwnd,WM_COMMAND,command,0);}return 0;}
        if(msg==WM_COMMAND){if(LOWORD(wParam)==HelpyTrayIcon::Open){self->OpenPopup();return 0;}if(LOWORD(wParam)==HelpyTrayIcon::OpenWindow){self->OpenPopup(true);return 0;}if(LOWORD(wParam)==HelpyTrayIcon::Exit){self->m_stop=true;return 0;}}
        if(msg==WM_SHOWWINDOW){self->m_visible=wParam!=0&&!IsIconic(hwnd);}
        if(msg==WM_ENDSESSION&&wParam){self->m_stop=true;return 0;}
        if(msg==WM_SYSCOMMAND&&(wParam&0xfff0)==SC_MINIMIZE&&self->m_tray.Ready()){self->ClosePopup();return 0;}
    }
    // Detached workspaces retain their native, individually named captions.
    const bool main=self&&(!self->m_hwnd||hwnd==self->m_hwnd);
    if(msg==WM_SETTINGCHANGE)RefreshMotionPreference();
    if(main){
        if(msg==WM_WINDOWPOSCHANGED||msg==WM_ACTIVATE)NativeCaption.RefreshControls(hwnd);
        if(msg==WM_CREATE){
            NativeCaption.Update(hwnd,GetDpiForWindow(hwnd));
            if(NativeCaption.Height)SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        }
        if(NativeCaption.Height){
            LRESULT result{};
            if(DwmDefWindowProc(hwnd,msg,wParam,lParam,&result))return result;
            if(msg==WM_ACTIVATE||msg==WM_DWMCOMPOSITIONCHANGED)NativeCaption.Extend(hwnd);
            if(msg==WM_NCCALCSIZE&&wParam){
                auto* rect=reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);const LONG top=rect->rgrc[0].top;
                DefWindowProcW(hwnd,msg,wParam,lParam);
                rect->rgrc[0].top=top+(IsZoomed(hwnd)?NativeCaption.Border:0);return 0;
            }
            if(msg==WM_NCHITTEST){
                result=DefWindowProcW(hwnd,msg,wParam,lParam);
                if(result!=HTCLIENT&&result!=HTCAPTION)return result;
                POINT point{static_cast<short>(LOWORD(lParam)),static_cast<short>(HIWORD(lParam))};ScreenToClient(hwnd,&point);
                RECT rect{};GetClientRect(hwnd,&rect);
                return NativeCaption.HitTest(point.x,point.y,rect.right,IsZoomed(hwnd));
            }
        }
    }
    if(msg==ToggleMessage){if(self&&self->m_visible.load())self->ClosePopup();return 0;}
    if(ImGui::GetCurrentContext()&&ImGui_ImplWin32_WndProcHandler(hwnd,msg,wParam,lParam))return true;
    switch(msg) {
    case WM_DROPFILES: {
        const auto drop=reinterpret_cast<HDROP>(wParam);const auto count=DragQueryFileW(drop,0xffffffff,nullptr,0);wchar_t path[32768]{};
        if(CurrentPage==Page::Tools&&CurrentTool==HelpyNavigation::ToolSection::CacheBuilder&&CacheBuilderPanel::DropTarget()){
            if(count>64)CacheBuilderPanel::Notice="Drop at most 64 source files/folders at once.";
            else for(UINT i=0;i<count;++i){const auto length=DragQueryFileW(drop,i,path,32768);if(length&&length<32768)CacheBuilderPanel::AddInput(path);}
            DragFinish(drop);return 0;
        }
        const auto length=count==1?DragQueryFileW(drop,0,nullptr,0):0;
        bool art=false;if(length>0&&length<32768){DragQueryFileW(drop,0,path,32768);const auto extension=HelpyCacheSources::Lower(std::filesystem::path(path).extension().string());art=extension==".png"||extension==".jpg"||extension==".jpeg"||extension==".webp"||extension==".bmp";
            POINT point{};DragQueryPoint(drop,&point);ClientToScreen(hwnd,&point);
            if(art&&PlayerPortraitPicker::CanDrop({float(point.x),float(point.y)})){PlayerPortraitPicker::Import(path);DragFinish(drop);PushToast("Portrait image queued.",3.0);return 0;}
            if(art){if(!SourceBanners::DropOwner.empty()&&ImGui::GetCurrentContext()&&ImGui::GetFrameCount()-SourceBanners::DropFrame<=2)SourceBanners::SetArtFile(SourceBanners::DropOwner,path);else SourceBanners::Status="Open the cache exporter and select one source before dropping its artwork.";}
            else if(extension==".zip"){CurrentPage=Page::Mods;ModsPanel::Import(path);DragFinish(drop);PushToast("Mod ZIP queued for inspection. Imports are disabled until reviewed.",5.0);return 0;}
            else HelpyIconPacks::Start(path,true);
        }else HelpyIconPacks::Status="Drop one cache bundle or source artwork image at a time.";
        DragFinish(drop);PushToast(art?SourceBanners::Status:HelpyIconPacks::Status,5.0);return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* info=reinterpret_cast<MINMAXINFO*>(lParam);const UINT dpi=GetDpiForWindow(hwnd);const float scale=dpi?static_cast<float>(dpi)/96.0f:1.0f;
        const bool bay=self&&hwnd!=self->m_hwnd;
        info->ptMinTrackSize.x=static_cast<LONG>((bay?420.0f:HelpyImGuiTheme::Current.minWindowWidth)*scale);
        info->ptMinTrackSize.y=static_cast<LONG>((bay?320.0f:HelpyImGuiTheme::Current.minWindowHeight)*scale);return 0;
    }
    case WM_SIZE:
        if(self&&hwnd!=self->m_hwnd){
            IDXGISwapChain* swap=nullptr;ID3D11RenderTargetView** target=nullptr;
            const wchar_t* surface=nullptr;
            if(hwnd==self->m_cacheWindow){swap=self->m_cacheSwapChain;target=&self->m_cacheTarget;surface=L"Icon Cache";}
            else if(hwnd==self->m_bayWindow){swap=self->m_baySwapChain;target=&self->m_bayTarget;surface=L"Item Bay";}
            else for(size_t i=0;i<self->m_workspaces.size();++i)if(hwnd==self->m_workspaces[i].Window){
                auto& panel=self->m_workspaces[i];swap=panel.Swap;target=&panel.Target;surface=WorkspaceCaption(i);break;
            }
            if(swap&&self->m_device&&self->m_context&&wParam!=SIZE_MINIMIZED){
                const auto result=ResizeRenderTarget(self->m_device,self->m_context,swap,*target,LOWORD(lParam),HIWORD(lParam));
                if(FAILED(result))self->SetError(GraphicsFailure(surface,"resize",result));
            }return 0;
        }
        if(self&&(HelpyEnvironment::Server()||PluginRuntimeServices::ExternalDesktop))self->m_visible=wParam!=SIZE_MINIMIZED;
        if(self&&self->m_device&&self->m_context&&self->m_swapChain&&wParam!=SIZE_MINIMIZED){
            const auto result=ResizeRenderTarget(self->m_device,self->m_context,self->m_swapChain,self->m_target,LOWORD(lParam),HIWORD(lParam));
            if(FAILED(result))self->SetError(GraphicsFailure(L"Helpy main window","resize",result));
        }return 0;
    case WM_DPICHANGED:
        if(main){HelpyImGuiTheme::SetRuntimeDpi(static_cast<float>(HIWORD(wParam))/96.f);NativeCaption.Update(hwnd,HIWORD(wParam));}
        if(const auto* rect=reinterpret_cast<RECT*>(lParam))SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);return 0;
    case WM_DEVICECHANGE:HelpyControllerInput::Changed();break;
    case WM_MOVE:if(main&&self&&hwnd==self->m_hwnd)HelpyWebPane::FollowOwner(hwnd);break; // A web page follows a drag at once.
    case WM_CLOSE:if(self){if(hwnd==self->m_bayWindow){ItemGridPicker::DetachedBay=false;ShowWindow(hwnd,SW_HIDE);}else if(hwnd==self->m_cacheWindow){HelpyIconPacks::Detached=false;ShowWindow(hwnd,SW_HIDE);}else if(hwnd==self->m_hwnd){if(PluginRuntimeServices::ExternalDesktop&&!HelpySettings::CloseToTaskbar())self->m_stop=true;else self->ClosePopup();}else for(size_t i=0;i<self->m_workspaces.size();++i)if(hwnd==self->m_workspaces[i].Window){WorkspaceDetached(i)=false;if(i==2)RuntimeDetailsPanel::Open=false;if(i==3)MapPanel::Data.ShowParty=false;if(i==4)PlayerInventoryPanel::Open=false;ShowWindow(hwnd,SW_HIDE);break;}}return 0;
    case WM_SYSCOMMAND:
        if((wParam&0xfff0)==SC_KEYMENU&&lParam!=VK_SPACE)return 0;
        if(self&&(wParam&0xfff0)==SC_MINIMIZE&&(hwnd==self->m_bayWindow||hwnd==self->m_cacheWindow)){
            HelpyTaskbar::Current.Minimize(hwnd==self->m_bayWindow?HelpyTaskbar::Window::ItemBay:HelpyTaskbar::Window::IconCache);
            if(GetCapture()==hwnd)ReleaseCapture();ShowWindow(hwnd,SW_HIDE);return 0;
        }
        if(self&&(wParam&0xfff0)==SC_MINIMIZE)for(size_t i=0;i<self->m_workspaces.size();++i)if(hwnd==self->m_workspaces[i].Window){
            HelpyTaskbar::Current.Minimize(WorkspaceTask(i));if(GetCapture()==hwnd)ReleaseCapture();ShowWindow(hwnd,SW_HIDE);return 0;
        }break;
    }
    return DefWindowProcW(hwnd,msg,wParam,lParam);
}
}
