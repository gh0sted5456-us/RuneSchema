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
#include "Generator/HelpyMiniMap.h"
#include "Runtime/HelpyRuntimeMonitor.h"
#include "Generator/RuntimeDetailsPanel.h"
#if defined(HELPY_PREVIEW)
#include "../../tests/AuthoringPreviewFixture.h"
#else
#include "Generator/OfflineSaveEditor.h"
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
#include "Core/HelpyQuickJump.h"
#include "Core/HelpyPluginNavigation.h"
#include "Core/HelpyPluginNotices.h"
#include "Generator/HelpyWebPane.h"
#include "Generator/HelpyPluginIcons.h"
#include "Generator/HelpyCompanionSurface.h"
#include "Generator/NavigationOrder.h"
#include "Core/HelpyEnvironment.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Core/HelpyPresentationCache.h"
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
#include "Generator/RecoveryVaultPanel.h"
#include "Generator/HelpyMemory.h"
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
constexpr UINT ToggleMessage=WM_APP+0x521,StopMessage=WM_APP+0x523;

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
std::chrono::steady_clock::time_point MapRetryAt{};
void ReportMapError(const std::string& detail){
    static std::chrono::steady_clock::time_point nextLog{};
    const auto now=std::chrono::steady_clock::now();
    if(now<nextLog)return;
    nextLog=now+std::chrono::seconds(30);
    if(auto* host=PluginRuntimeServices::Host;host&&host->Log)
        host->Log(RS_LOG_ERROR,"RuneSchema.Helpy",("[RS-UI-001] World map: "+detail).c_str());
}
ID3D11ShaderResourceView* BrandTexture=nullptr;
ID3D11ShaderResourceView* BrandAccentTexture=nullptr;
ID3D11ShaderResourceView* BrandWordmarkStackedTexture=nullptr;
ID3D11ShaderResourceView* BrandWordmarkWideTexture=nullptr;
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
ID3D11ShaderResourceView* NavModsTexture=nullptr;
ID3D11ShaderResourceView* NavNotificationsTexture=nullptr;
ID3D11ShaderResourceView* NavToolsTexture=nullptr;
ID3D11ShaderResourceView* NavDiagnosticsTexture=nullptr;
ID3D11ShaderResourceView* NavWorldTexture=nullptr;
ID3D11ShaderResourceView* NavBugReportTexture=nullptr;
ID3D11ShaderResourceView* NavItemsTexture=nullptr;
ID3D11ShaderResourceView* NavSaveRecoveryTexture=nullptr;
ID3D11ShaderResourceView* NavSettingsTexture=nullptr;
ID3D11ShaderResourceView* NavServerTexture=nullptr;
ID3D11ShaderResourceView* WorldModeStandardTexture=nullptr;
ID3D11ShaderResourceView* WorldModeCreativeTexture=nullptr;
ID3D11ShaderResourceView* WorldModeCustomTexture=nullptr;
ID3D11ShaderResourceView* WorldModeHardcoreTexture=nullptr;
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
RuntimeHealth::Settings HealthSettings(){const auto& t=HelpyImGuiTheme::Current;return {t.resourceDiagnostics,t.gpuResourceDiagnostics,t.ue4ssDiagnostics,t.playTimeReminders,unsigned(t.ue4ssLogBudget),unsigned(t.ue4ssOverlapSeconds),t.startupResourceAlerts};}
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
ID3D11ShaderResourceView* PageColorTexture(Page page) {
    switch (page) {
        case Page::Mods: return NavModsTexture;
        case Page::Notifications: return NavNotificationsTexture;
        case Page::Tools: return NavToolsTexture;
        case Page::LiveLog: return NavDiagnosticsTexture;
        case Page::Map: return NavWorldTexture;
        case Page::BugReport: return NavBugReportTexture;
        case Page::Items: return NavItemsTexture;
        case Page::SaveRecovery: return NavSaveRecoveryTexture;
        case Page::Settings: return NavSettingsTexture;
        case Page::DedicatedServer: return NavServerTexture;
        default: return nullptr;
    }
}
void DrawPageIcon(ImDrawList* draw, Page page, ImVec2 center, float size, const ImVec4& fallbackColor) {
    if (auto* tex = PageColorTexture(page)) {
        const float half = size * 0.56f;
        draw->AddImage(ImTextureRef(tex), {center.x - half, center.y - half}, {center.x + half, center.y + half}, {0, 0}, {1, 1}, IM_COL32_WHITE);
        return;
    }
    HelpyImGuiTheme::DrawIcon(PageIcon(page), center, size, fallbackColor);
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
    if(!portrait)DrawPageIcon(ImGui::GetWindowDrawList(),page,iconAt,icon,active?t.accentHover:t.icon);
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
    if(parent!=Page::Items&&parent!=Page::Map&&parent!=Page::Tools&&parent!=Page::Mods)return;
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
    const auto bundledId=std::string_view(asset)=="nexus.png"?IDR_NEXUS_ICON:std::string_view(asset)=="loading-ring.png"?IDR_LOADING_WHEEL:
        std::string_view(asset)=="Scorned-Art.png"?IDR_SCORNED_ART:
        std::string_view(asset)=="nav-mods.png"?IDR_NAV_MODS:
        std::string_view(asset)=="nav-notifications.png"?IDR_NAV_NOTIFICATIONS:
        std::string_view(asset)=="nav-tools.png"?IDR_NAV_TOOLS:
        std::string_view(asset)=="nav-diagnostics.png"?IDR_NAV_DIAGNOSTICS:
        std::string_view(asset)=="nav-world.png"?IDR_NAV_WORLD:
        std::string_view(asset)=="nav-bugreport.png"?IDR_NAV_BUGREPORT:
        std::string_view(asset)=="nav-items.png"?IDR_NAV_ITEMS:
        std::string_view(asset)=="nav-saverecovery.png"?IDR_NAV_SAVERECOVERY:
        std::string_view(asset)=="nav-settings.png"?IDR_NAV_SETTINGS:
        std::string_view(asset)=="nav-server.png"?IDR_NAV_SERVER:
        std::string_view(asset)=="world-mode-standard.png"?IDR_WORLD_MODE_STANDARD:
        std::string_view(asset)=="world-mode-creative.png"?IDR_WORLD_MODE_CREATIVE:
        std::string_view(asset)=="world-mode-custom.png"?IDR_WORLD_MODE_CUSTOM:
        std::string_view(asset)=="world-mode-hardcore.png"?IDR_WORLD_MODE_HARDCORE:
        std::string_view(asset)=="runeschema-wordmark-stacked.png"?IDR_BRAND_WORDMARK_STACKED:
        std::string_view(asset)=="runeschema-wordmark.png"?IDR_BRAND_WORDMARK_WIDE:
        std::string_view(asset)=="runeschema-icon.png"?IDR_BRAND_ICON:0;
    const bool preferBundled=bundledId==IDR_BRAND_ICON||bundledId==IDR_BRAND_WORDMARK_STACKED||bundledId==IDR_BRAND_WORDMARK_WIDE;
    auto openBundled=[&]()->HRESULT{
        if(!bundledId)return E_FAIL;
        HMODULE selfModule=nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&ReadBrandPixels),&selfModule);
        for(HMODULE mod:{selfModule,static_cast<HMODULE>(nullptr)}){
            const auto resource=FindResourceW(mod,MAKEINTRESOURCEW(bundledId),RT_RCDATA);
            if(!resource)continue;
            const auto loaded=LoadResource(mod,resource);
            const auto size=SizeofResource(mod,resource);
            auto* data=loaded?static_cast<BYTE*>(LockResource(loaded)):nullptr;
            if(data&&size&&size<2*1024*1024&&SUCCEEDED(factory->CreateStream(&bundled))&&SUCCEEDED(bundled->InitializeFromMemory(data,size)))
                return factory->CreateDecoderFromStream(bundled.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder);
        }
        return E_FAIL;
    };
    HRESULT opened=preferBundled?openBundled():E_FAIL;
    if(FAILED(opened))
        opened=factory->CreateDecoderFromFilename(HelpyPaths::Asset(asset).c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder);
    if(FAILED(opened)&&!preferBundled)
        opened=openBundled();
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
ID3D11ShaderResourceView* LoadBrand(ID3D11Device* device,const char* asset="runeschema-icon.png",bool monochrome=false,int logoLayer=0,bool darkForeground=false) {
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

bool BrandTexturesLoaded=false;
ID3D11Device* ActiveMemoryDevice=nullptr;
ID3D11DeviceContext* ActiveMemoryContext=nullptr;

void EnsureStartupLogos() {
    if(StartupOverlay.HasStartupLogos())return;
    auto rsStartup=ReadStartupPng("runeschema-icon.png");
    if(rsStartup.Pixels.empty())rsStartup=ReadStartupPng("RuneSchema.png");
    StartupOverlay.StartupLogos(std::move(rsStartup),ReadStartupPng("dragonwilds.png",true),ReadStartupPng("loading-ring.png"));
}

void LoadBrandTextures(ID3D11Device* device) {
    (void)PS::RSSavesRoot::Root(true);
#if defined(HELPY_PREVIEW)
    EnsureStartupLogos();
#endif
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
    BrandWordmarkStackedTexture=LoadBrand(device,"runeschema-wordmark-stacked.png");
    BrandWordmarkWideTexture=LoadBrand(device,"runeschema-wordmark.png");
    MapPanel::LoadScornedArtwork=[device,attempted=false]() mutable{
        if(!attempted){attempted=true;ScornedReferenceTexture=LoadBrand(device,"Scorned-Art.png");}
        return ImTextureRef(ScornedReferenceTexture);
    };
#if defined(HELPY_PREVIEW)
    HomeBannerTexture=LoadBrand(device,"home-banner.png");
    const std::array detailAssets{"github-details.png","nexus-details.png","curseforge-details.png"};
    for(size_t i=0;i<detailAssets.size();++i){auto& image=HomeDetailImages[i];std::vector<unsigned char> pixels;
        if(ReadBrandPixels(detailAssets[i],image.Width,image.Height,pixels))image.Texture=UploadBrandPixels(device,image.Width,image.Height,pixels);
    }
#endif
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
    BrandTexture=LoadBrand(device,"runeschema-icon.png");
    BrandAccentTexture=nullptr;
    bool usingBundledIcon=BrandTexture!=nullptr;
    if(!BrandTexture){
        BrandTexture=LoadBrand(device,"RuneSchema.png",false,1);
        BrandAccentTexture=LoadBrand(device,"RuneSchema.png",false,2);
        if(!BrandTexture||!BrandAccentTexture){
            if(BrandTexture){BrandTexture->Release();BrandTexture=nullptr;}
            if(BrandAccentTexture){BrandAccentTexture->Release();BrandAccentTexture=nullptr;}
            BrandTexture=LoadBrand(device);
        }
    }
    UINT logoWidth=0,logoHeight=0;std::vector<unsigned char> logoPixels;
    const bool splitBundled=usingBundledIcon&&ReadBrandPixels("runeschema-icon.png",logoWidth,logoHeight,logoPixels);
    if(splitBundled||ReadBrandPixels("RuneSchema.png",logoWidth,logoHeight,logoPixels)){
        auto parts=HelpySplash::SplitLogo(logoPixels,static_cast<int>(logoWidth),static_cast<int>(logoHeight));
        for(size_t i=0;i<parts.size();++i){auto& p=parts[i];if(!p.Width||!p.Height)continue;
            // Legacy RuneSchema.png recolors its central gold R via BrandAccentTexture;
            // the consolidated stone-and-gold icon renders directly in full color.
            if(!splitBundled&&i==1)for(size_t pixel=0;pixel<p.Pixels.size();pixel+=4)HelpyBranding::LogoLayer(p.Pixels.data()+pixel,p.X+static_cast<unsigned>(pixel/4%p.Width),logoWidth,false);
            SplashSprites[i].Texture=UploadBrandPixels(device,p.Width,p.Height,p.Pixels);
            SplashSprites[i].Bounds={float(p.X)/logoWidth,float(p.Y)/logoHeight,float(p.X+p.Width)/logoWidth,float(p.Y+p.Height)/logoHeight};
        }
    }
    SteamTexture=LoadBrand(device,"steam.png",true);
    // Render the supplied black-on-white mark as an accent-tinted upload
    // mask, not a white rectangle. The original PNG is kept byte-for-byte.
    EpicTexture=LoadBrand(device,"epic.png",true,0,true);
    XboxTexture=LoadBrand(device,"xbox.png",true);
    NavModsTexture=LoadBrand(device,"nav-mods.png");
    NavNotificationsTexture=LoadBrand(device,"nav-notifications.png");
    NavToolsTexture=LoadBrand(device,"nav-tools.png");
    NavDiagnosticsTexture=LoadBrand(device,"nav-diagnostics.png");
    NavWorldTexture=LoadBrand(device,"nav-world.png");
    NavBugReportTexture=LoadBrand(device,"nav-bugreport.png");
    NavItemsTexture=LoadBrand(device,"nav-items.png");
    NavSaveRecoveryTexture=LoadBrand(device,"nav-saverecovery.png");
    NavSettingsTexture=LoadBrand(device,"nav-settings.png");
    NavServerTexture=LoadBrand(device,"nav-server.png");
    WorldModeStandardTexture=LoadBrand(device,"world-mode-standard.png");
    WorldModeCreativeTexture=LoadBrand(device,"world-mode-creative.png");
    WorldModeCustomTexture=LoadBrand(device,"world-mode-custom.png");
    WorldModeHardcoreTexture=LoadBrand(device,"world-mode-hardcore.png");
    SaveRecoveryPanel::ModeIcons={ImTextureRef(WorldModeStandardTexture),ImTextureRef(WorldModeCreativeTexture),ImTextureRef(WorldModeCustomTexture),ImTextureRef(WorldModeHardcoreTexture)};
    SaveEditorPanel::SteamIcon=ImTextureRef(SteamTexture);SaveEditorPanel::EpicIcon=ImTextureRef(EpicTexture);SaveEditorPanel::XboxIcon=ImTextureRef(XboxTexture);
    PartyMemberView::SteamIcon=ImTextureRef(SteamTexture);PartyMemberView::EpicIcon=ImTextureRef(EpicTexture);PartyMemberView::XboxIcon=ImTextureRef(XboxTexture);
    ItemGridPicker::ModLogo=ImTextureRef(BrandTexture);ItemGridPicker::ModLogoAccent=ImTextureRef(BrandAccentTexture);
    BrandTexturesLoaded=true;
}
void EnsureBrandTextures(ID3D11Device* device) {
    if(!BrandTexturesLoaded&&device)LoadBrandTextures(device);
}
void ReleaseBrandTextures(bool shutdownBackgrounds=true) {
    BrandTexturesLoaded=false;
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
    SaveRecoveryPanel::ModeIcons={};
    for(auto** view:{&BrandTexture,&BrandAccentTexture,&BrandWordmarkStackedTexture,&BrandWordmarkWideTexture,&GameBrandTexture,&LoadingRingTexture,&HomeBannerTexture,&SteamTexture,&EpicTexture,&XboxTexture,&NavModsTexture,&NavNotificationsTexture,&NavToolsTexture,&NavDiagnosticsTexture,&NavWorldTexture,&NavBugReportTexture,&NavItemsTexture,&NavSaveRecoveryTexture,&NavSettingsTexture,&NavServerTexture,&WorldModeStandardTexture,&WorldModeCreativeTexture,&WorldModeCustomTexture,&WorldModeHardcoreTexture})if(*view){(*view)->Release();*view=nullptr;}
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
void OpenVaultWorkspace(int section);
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
    HomeDestination{Page::Mods,"Mods",HelpyNavigation::Description(Page::Mods)},
    HomeDestination{Page::Items,"Items & Vault","Browse items, build carts, manage Vault boxes and saves."},
    HomeDestination{Page::Map,"World","Ashenfall map, party, spawning and journal."},
    HomeDestination{Page::Settings,"Settings","Appearance, item caches and RuneSchema settings."},
    HomeDestination{Page::Tools,"Tools",HelpyNavigation::Description(Page::Tools)},
    HomeDestination{Page::LiveLog,"Diagnostics",HelpyNavigation::Description(Page::LiveLog)},
    HomeDestination{Page::BugReport,"Report a bug",HelpyNavigation::Description(Page::BugReport)},
    HomeDestination{Page::Notifications,"Notifications",HelpyNavigation::Description(Page::Notifications)},
    HomeDestination{Page::DedicatedServer,"Server / Co-op",HelpyNavigation::Description(Page::DedicatedServer)}
};
static_assert(HomeDestinations.size()+1==HelpyNavigation::SidebarPages.size(),"Every top-level workspace needs a Home tile");
int ItemsWorkspaceSubTab=0;
bool QuickJumpRequested=false;
char QuickJumpQuery[128]={};
int QuickJumpSelected=0;
bool QuickJumpFocusInput=false;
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
bool IsExternalPluginTab(const HelpyPluginNavigation::Tab& tab){
    return !tab.Owner.empty()&&!tab.Owner.starts_with("RuneSchema.");
}
std::string ExternalPluginTagline(const HelpyPluginNavigation::Tab& tab){
    if(tab.Owner=="GrandExchange"||tab.Title.find("Grand Exchange")!=std::string::npos)
        return "Cross-world player market";
    return "Community companion";
}
// A plugin's Home tile: the same size, focus and two-line label as Helpy's own tiles, plus a tagline for External Plugins.
void RenderPluginTile(const HelpyPluginNavigation::Tab& tab,float tile,const HelpyImGuiTheme::Theme& theme,ImDrawList* draw,bool external=false){
    ImGui::PushID(tab.Route.c_str());const auto origin=ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(0,0,0,0));ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(0,0,0,0));
    ImGui::BeginDisabled(HomeExit.Active);const bool activated=HelpyImGuiTheme::SoftButton("##plugin-tile",{tile,tile});ImGui::EndDisabled();ImGui::PopStyleColor(3);
    const bool hover=ImGui::IsItemHovered()||(ImGui::IsItemFocused()&&ImGui::GetIO().NavVisible);
    const std::string tagline=external?ExternalPluginTagline(tab):std::string{};
    if(external){
        draw->AddRectFilled(origin,{origin.x+tile,origin.y+tile},ImGui::GetColorU32(ImVec4(theme.panelAlt.x,theme.panelAlt.y,theme.panelAlt.z,hover?.52f:.30f)),theme.X(6));
        draw->AddRect(origin,{origin.x+tile,origin.y+tile},ImGui::GetColorU32(hover?theme.accent:theme.border),theme.X(6));
    }
    if(hover){
        PS::HelpyImGuiTheme::BeginDetailsTooltip(210);ImGui::PushTextWrapPos(-1);
        const auto iconAt=ImGui::GetCursorScreenPos();const float iconWidth=ImGui::GetContentRegionAvail().x;
        HelpyPluginIcons::Draw(ImGui::GetWindowDrawList(),tab,{iconAt.x+iconWidth*.5f,iconAt.y+theme.Y(16)},theme.Y(28),theme.accent);ImGui::Dummy({iconWidth,theme.Y(32)});
        ImGui::PushStyleColor(ImGuiCol_Text,theme.accent);CenterHomeLines(tab.Title.c_str());ImGui::PopStyleColor();
        if(!tagline.empty()){ImGui::PushStyleColor(ImGuiCol_Text,theme.textDisabled);CenterHomeLines(tagline.c_str());ImGui::PopStyleColor();}
        ImGui::Separator();CenterHomeLines(tab.Description.empty()?"A plugin workspace.":tab.Description.c_str());ImGui::Dummy({0,0});
        ImGui::PopTextWrapPos();PS::HelpyImGuiTheme::EndDetailsTooltip();
        HelpyFocusHighlight::Draw(draw,origin,{origin.x+tile,origin.y+tile},ImGui::GetColorU32(theme.accent),theme.X(5),false);
    }
    const auto tint=hover?theme.accent:theme.text;
    const bool labels=tile>=theme.Y(96);
    HelpyPluginIcons::Draw(draw,tab,{origin.x+tile*.5f,origin.y+tile*(labels?(external?.33f:.38f):.5f)},theme.Y(external?33:36),tint);
    const auto line=[&](const std::string& text,float y,ImU32 col){const auto size=ImGui::CalcTextSize(text.c_str());draw->AddText({origin.x+(tile-size.x)*.5f,y},col,text.c_str());};
    const float labelY=origin.y+tile*(external?.58f:.66f);const auto split=tab.Title.find(' ');
    float nextY=labelY+ImGui::GetTextLineHeight();
    if(labels&&split!=std::string::npos&&ImGui::CalcTextSize(tab.Title.c_str()).x>tile-theme.X(12)){
        line(tab.Title.substr(0,split),labelY,ImGui::GetColorU32(tint));
        line(tab.Title.substr(split+1),nextY,ImGui::GetColorU32(tint));
        nextY+=ImGui::GetTextLineHeight();
    }else if(labels){
        line(tab.Title,labelY,ImGui::GetColorU32(tint));
    }
    if(external&&tile>=theme.Y(112)&&!tagline.empty()&&nextY+ImGui::GetTextLineHeight()<=origin.y+tile-theme.Y(3)){
        std::string sub=tagline;
        while(sub.size()>6&&ImGui::CalcTextSize(sub.c_str()).x>tile-theme.X(10)){sub.pop_back();}
        if(sub.size()<tagline.size()&&sub.size()>2){sub.replace(sub.size()-2,2,"..");}
        line(sub,nextY+theme.Y(1),ImGui::GetColorU32(theme.textDisabled));
    }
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
    std::vector<HelpyPluginNavigation::Tab> corePlugins,externalPlugins;
    bool hasGrandExchange=false;
    for(const auto& tab:plugins){
        if(tab.Route=="RuneSchema.RecoveryVault.vault")continue;
        if(IsExternalPluginTab(tab)){
            if(tab.Owner=="GrandExchange"||tab.Title.find("Grand Exchange")!=std::string::npos)hasGrandExchange=true;
            externalPlugins.push_back(tab);
        }else{
            corePlugins.push_back(tab);
        }
    }
#if defined(HELPY_PREVIEW)
    PreviewHomeTiles.fill({});
    PreviewHomeHoverDetails=false;
#endif
    const bool compact=ImGui::GetContentRegionAvail().y<theme.Y(500);
    const auto at=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x,height=theme.Y(compact?90:152);const ImVec2 center{at.x+width*.5f,at.y+height*.5f};
#if defined(HELPY_PREVIEW)
    PreviewHomeCenter=center.x;
#endif
    auto* draw=ImGui::GetWindowDrawList();
    // Home's chosen application background remains continuous behind the mark.
    // The supplied community banner belongs only to Discord's details card.
    auto* homeWordmark=compact&&BrandWordmarkWideTexture?BrandWordmarkWideTexture:BrandWordmarkStackedTexture;
    if(homeWordmark){
        constexpr float wordmarkAspect=341.f/1024.f;
        const float maxW=std::min(theme.X(compact?360:460),width*.82f);
        const float maxH=std::max(1.f,height-theme.Y(10));
        const float drawH=std::min(maxH,maxW*wordmarkAspect);
        const float drawW=drawH/wordmarkAspect;
        const float fade=HomeExit.Active?HomeExit.At(ImGui::GetTime(),animate!=FALSE,HelpyUiMotion::HomeExitSeconds).Fade:1.f;
        const ImVec2 a{center.x-drawW*.5f,center.y-drawH*.5f},b{a.x+drawW,a.y+drawH};
        draw->AddImage(ImTextureRef(homeWordmark),a,b,{0,0},{1,1},ImGui::GetColorU32(ImVec4(1,1,1,fade)));
    }else if(BrandTexture){const float size=height-theme.Y(12);const ImVec2 a{center.x-size*.5f,center.y-size*.5f},b{a.x+size,a.y+size};if(HomeExit.Active)DrawRuneExit(draw,a,b,theme,HomeExit.At(ImGui::GetTime(),animate!=FALSE,HelpyUiMotion::HomeExitSeconds));else DrawThemedLogo(draw,a,b,theme);}
    ImGui::Dummy({width,height});
    ImGui::Spacing();
    const float gap=theme.X(12),minimum=theme.X(84);
    const size_t total=enabled.size()+corePlugins.size();
    const int maxCols=std::clamp(int((width+gap)/(minimum+gap)),1,6);
    const int columns=std::min(int(std::max<size_t>(1,total)),maxCols);
    const int primaryRows=(int(total)+columns-1)/columns;
    const int extCols=externalPlugins.empty()?1:std::min(int(externalPlugins.size()),maxCols);
    const int extRows=externalPlugins.empty()?0:(int(externalPlugins.size())+extCols-1)/extCols;
    const int totalRows=std::max(1,primaryRows+extRows);
    const auto runtimeSize=RuntimeBadgeSize(theme);const float runtimeGap=theme.Y(12);
    const float extHeaderReserve=externalPlugins.empty()?0.f:theme.Y(54);
    const float footerReserve=theme.Y(226)+extHeaderReserve+runtimeSize.y+runtimeGap;
    const float heightBudget=std::max(theme.Y(44),(ImGui::GetContentRegionAvail().y-footerReserve-gap*(totalRows-1))/totalRows);
    const float tile=std::min({theme.X(134),(width-gap*(columns-1))/columns,heightBudget});
    for(size_t first=0;first<total;first+=columns){
        const int count=std::min(size_t(columns),total-first);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-(tile*count+gap*(count-1)))*.5f));
        for(int col=0;col<count;++col){
            if(first+col>=enabled.size()){if(col)ImGui::SameLine(0,gap);RenderPluginTile(corePlugins[first+col-enabled.size()],tile,theme,draw,false);continue;}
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
                DrawPageIcon(ImGui::GetWindowDrawList(),destination.Target,{iconAt.x+iconWidth*.5f,iconAt.y+theme.Y(16)},theme.Y(26),theme.accent);ImGui::Dummy({iconWidth,theme.Y(32)});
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
            DrawPageIcon(draw,destination.Target,{origin.x+tile*.5f,origin.y+tile*(labels?.38f:.5f)},theme.Y(33),tint);
            if(destination.Target==Page::Notifications&&NotificationsPanel::Inbox.Unread()>0){
                const std::string unreadTxt=std::to_string(NotificationsPanel::Inbox.Unread());
                const ImVec2 bsz=ImGui::CalcTextSize(unreadTxt.c_str());
                const ImVec2 bpad{theme.X(5.f),theme.Y(1.5f)};
                const ImVec2 bpos{origin.x+tile-bsz.x-bpad.x*2.f-theme.X(6.f),origin.y+theme.Y(6.f)};
                draw->AddRectFilled(bpos,{bpos.x+bsz.x+bpad.x*2.f,bpos.y+bsz.y+bpad.y*2.f},ImGui::GetColorU32(theme.accent),theme.X(7.f));
                draw->AddText({bpos.x+bpad.x,bpos.y+bpad.y},ImGui::GetColorU32(theme.onAccent),unreadTxt.c_str());
            }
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
    if(!externalPlugins.empty()){
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text,theme.accent);
        CenterHomeLines("External Plugins");
        ImGui::PopStyleColor();
        ImGui::PushStyleColor(ImGuiCol_Text,theme.textDisabled);
        CenterHomeLines(hasGrandExchange
            ? "Community companion services & cross-world extensions — Trade & browse on the Grand Exchange."
            : "Community companion services & player-driven extensions.");
        ImGui::PopStyleColor();
        ImGui::Spacing();
        for(size_t first=0;first<externalPlugins.size();first+=extCols){
            const int count=std::min(size_t(extCols),externalPlugins.size()-first);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-(tile*count+gap*(count-1)))*.5f));
            for(int col=0;col<count;++col){
                if(col)ImGui::SameLine(0,gap);
                RenderPluginTile(externalPlugins[first+col],tile,theme,draw,true);
            }
            if(first+extCols<externalPlugins.size())ImGui::SetCursorPosY(ImGui::GetCursorPosY()+std::max(0.f,gap-ImGui::GetStyle().ItemSpacing.y));
        }
    }
    ImGui::Spacing();ImGui::Separator();ImGui::Spacing();
    // Secondary tools stay below the main choices; explanatory controls are on demand.
    const float buttonWidth=std::min(width,std::max(theme.X(128),ImGui::CalcTextSize("Quick Actions").x+ImGui::GetStyle().FramePadding.x*2+theme.X(16)));
    const float profileWidth=theme.X(92),cleanupWidth=ImGui::CalcTextSize("Saves & Cleanup").x+theme.X(28);
    const bool showCleanup=!HelpyEnvironment::Server()&&HelpyNavigation::Available(Page::Items,theme.workspaces,false);
    const bool sameRow=width>=buttonWidth+profileWidth+cleanupWidth+2*gap;
    const float actionsWidth=buttonWidth+gap+profileWidth+(showCleanup&&sameRow?gap+cleanupWidth:0.f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-actionsWidth)*.5f));
    if(HelpyImGuiTheme::SoftButton("Quick Actions",{buttonWidth,theme.Y(36)})){RuneSchemaSettingsPanel::QuickSection=-1;ImGui::OpenPopup("Home quick settings");}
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
    if(showCleanup){
        if(sameRow)ImGui::SameLine(0,gap);
        else ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-cleanupWidth)*.5f));
        if(HelpyImGuiTheme::SoftButton("Saves & Cleanup",{cleanupWidth,theme.Y(36)}))OpenVaultWorkspace(6);
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::Navigation["Cleanup"]=HelpyPreviewHooks::LastRect();
#endif
    }
    ImGui::SetNextWindowSize({std::min(theme.X(600),ImGui::GetIO().DisplaySize.x-theme.X(24)),std::min(theme.Y(650),ImGui::GetIO().DisplaySize.y-theme.Y(24))},ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({0,0},{ImGui::GetIO().DisplaySize.x-theme.X(24),ImGui::GetIO().DisplaySize.y-theme.Y(24)});
    HelpyImGuiTheme::CenterNextWindow();
    bool quickSettingsOpen=true;
    if(HelpyImGuiTheme::BeginCenteredModal("Home quick settings",&quickSettingsOpen,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings)){
        ImGui::SeparatorText("Quick Actions");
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
    const bool cacheDisabled=NotificationsPanel::Busy()||ModsPanel::Dirty||ModsPanel::SnapshotGeneration!=SpawnToolRequests::CurrentGeneration()||!ModsPanel::Snapshot.contains("Root");
    const float buildBtnW=std::min(width*.55f,std::max(theme.X(178),ImGui::CalcTextSize("Build enabled mod caches").x+ImGui::GetStyle().FramePadding.x*2+theme.X(12)));
    const float resyncBtnW=std::min(width*.38f,std::max(theme.X(96),ImGui::CalcTextSize("Full resync").x+ImGui::GetStyle().FramePadding.x*2+theme.X(12)));
    const float cacheRowW=buildBtnW+gap+resyncBtnW;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-cacheRowW)*.5f));
    ImGui::BeginDisabled(cacheDisabled);
    if(HelpyImGuiTheme::SoftButton("Build enabled mod caches",{buildBtnW,0}))NotificationsPanel::BuildEnabled();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::AuthoringButtons["Home cache build"]=HelpyPreviewHooks::LastRect();
#endif
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip("Read enabled mods one at a time with the game open or closed. Uses a separate PAK worker, keeps previous caches in AppData, and supports Pause / Stop in Tools.");
    ImGui::SameLine(0,gap);
    ImGui::BeginDisabled(cacheDisabled);
    if(HelpyImGuiTheme::SoftButton("Full resync",{resyncBtnW,0}))NotificationsPanel::FullResync();
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)||ImGui::IsItemFocused())HelpyImGuiTheme::Tooltip("Rebuild every cache: the game's own files first, then each enabled mod, with their pictures. Current caches stay in use until each new one is ready; the item list reloads at the end.");
    {
        ImGui::Spacing();
        const bool liveConnected=RuntimeConnectionPanel::Read().Host||PluginRuntimeServices::GameProcessId.load()!=0;
        const std::string ver=HelpyEnvironment::RuneSchemaVersion.empty()?std::string(HelpyBranding::Version):HelpyEnvironment::RuneSchemaVersion;
        const std::string healthLabel=std::string(liveConnected?"Live":"Standalone")+" · RuneSchema "+ver+" · "+HelpyEnvironment::Label();
        const size_t unreadCount=NotificationsPanel::Inbox.Unread();
        const bool showDiag=unreadCount==0&&HelpyNavigation::Available(Page::LiveLog,theme.workspaces,HelpyEnvironment::Server());
        const std::string rightLabel=unreadCount>0?(std::to_string(unreadCount)+" unread"):(showDiag?std::string("Diagnostics"):std::string{});
        const float pillH=theme.Y(24);
        const float padX=theme.X(10);
        const float healthW=ImGui::CalcTextSize(healthLabel.c_str()).x+padX*2+theme.X(12);
        const float jumpW=ImGui::CalcTextSize("Jump (Ctrl+K)").x+padX*2;
        const float rightW=rightLabel.empty()?0.f:(ImGui::CalcTextSize(rightLabel.c_str()).x+padX*2);
        const float stripGap=theme.X(8);
        const bool showRight=!rightLabel.empty()&&(healthW+stripGap+jumpW+stripGap+rightW<=width);
        const bool showHealth=(healthW+stripGap+jumpW<=width);
        const float stripW=(showHealth?healthW+stripGap:0.f)+jumpW+(showRight?stripGap+rightW:0.f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(width-stripW)*.5f));
        auto drawPill=[&](const char* id,const std::string& label,float w,const ImVec4& dotColor,bool accentText,const char* tip)->bool{
            const auto pos=ImGui::GetCursorScreenPos();
            ImGui::PushID(id);
            const bool clicked=ImGui::InvisibleButton("##pill",{w,pillH});
            const bool hov=ImGui::IsItemHovered();
            auto bg=theme.panelAlt;bg.w=hov?.82f:.52f;
            draw->AddRectFilled(pos,{pos.x+w,pos.y+pillH},ImGui::GetColorU32(bg),pillH*.5f);
            draw->AddRect(pos,{pos.x+w,pos.y+pillH},ImGui::GetColorU32(hov?theme.accent:theme.border),pillH*.5f);
            float tx=pos.x+padX;
            if(dotColor.w>0.f){
                draw->AddCircleFilled({tx+theme.X(3.5f),pos.y+pillH*.5f},theme.X(3.5f),ImGui::GetColorU32(dotColor));
                tx+=theme.X(12);
            }
            const auto tsz=ImGui::CalcTextSize(label.c_str());
            draw->AddText({tx,pos.y+(pillH-tsz.y)*.5f},ImGui::GetColorU32(accentText?theme.accent:theme.text),label.c_str());
            if(hov&&tip)HelpyImGuiTheme::Tooltip("%s",tip);
            ImGui::PopID();
            return clicked;
        };
        if(showHealth){
            if(drawPill("home-health-status",healthLabel,healthW,liveConnected?theme.success:theme.textDisabled,false,"Inspect runtime health, startup timings, and version details."))
                RuntimeDetailsPanel::Request(RuntimeDetailsPanel::Tab::Runtime);
            ImGui::SameLine(0,stripGap);
        }
        if(drawPill("home-quick-jump","Jump (Ctrl+K)",jumpW,{0,0,0,0},false,"Open Quick Jump command palette (Ctrl+K) to search pages, tools, saves, and plugins."))
            QuickJumpRequested=true;
        if(showRight){
            ImGui::SameLine(0,stripGap);
            if(unreadCount>0){
                if(drawPill("home-unread-pill",rightLabel,rightW,theme.accent,true,"Open Notifications"))CurrentPage=Page::Notifications;
            }else if(showDiag){
                if(drawPill("home-diag-pill",rightLabel,rightW,{0,0,0,0},false,"Open Diagnostics & Live Log"))CurrentPage=Page::LiveLog;
            }
        }
    }
    ImGui::Dummy({0,theme.Y(6)});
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
    if(PluginRuntimeServices::ExternalDesktop&&!PluginRuntimeServices::GameProcessId.load()&&CurrentPage!=Page::Mods)return;
    static std::chrono::steady_clock::time_point next{};const auto now=std::chrono::steady_clock::now();if(now<next)return;next=now+std::chrono::seconds(3);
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
    if(runtimeBadge){
        (void)RenderWorldModsStatus(t,{start.x+std::max(0.0f,width-badge.x-t.X(8)),start.y+height*.5f});
        ImGui::SetCursorScreenPos({start.x+std::max(0.0f,width-badge.x),start.y+(height-badge.y)*.5f});
        RenderRuntimeBadge(t);
    }
    ImGui::SetCursorScreenPos({start.x,start.y+height});ImGui::Dummy({0,0});
    ImGui::EndGroup();
#if defined(HELPY_PREVIEW)
    HelpyPreviewHooks::InformationBar={start.x,start.y,start.x+width,start.y+height};
#endif
}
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
    // Loaded: the rune logo fades smoothly in from its latched crossfade point, the wheel stops, and the version label holds.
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
    const auto text=ItemGridPicker::Ellipsize(loaded?HelpyEnvironment::HudReadyLabel:HelpyStartupProgress::Stage,box.W*.9f);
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
    if(runeAlpha>0){
        if(BrandWordmarkStackedTexture){
            constexpr float wordmarkAspect=341.f/1024.f;
            const float maxW=std::min(theme.X(540),available.x*.84f);
            const float drawH=std::min(artHeight,maxW*wordmarkAspect);
            const float drawW=drawH/wordmarkAspect;
            const float scale=SplashExit.Active?(1.f+0.08f*exit.Travel):1.f;
            const float sw=drawW*scale,sh=drawH*scale;
            const ImVec2 a{center.x-sw*.5f,center.y-sh*.5f},b{a.x+sw,a.y+sh};
            draw->AddImage(ImTextureRef(BrandWordmarkStackedTexture),a,b,{0,0},{1,1},ImGui::GetColorU32(ImVec4(1,1,1,runeAlpha*(SplashExit.Active?exit.Fade:1.f))));
        }else{
            const float size=artHeight;const ImVec2 a{center.x-size*.5f,center.y-size*.5f},b{a.x+size,a.y+size};
            if(SplashExit.Active&&SplashExit.Kind==HelpySplash::ExitKind::RuneSchema&&SplashSprites[0].Texture&&SplashSprites[1].Texture&&SplashSprites[2].Texture){
                DrawRuneExit(draw,a,b,theme,exit,runeAlpha);
            }else DrawThemedLogo(draw,a,b,theme,runeAlpha*(SplashExit.Active?exit.Fade:1));
        }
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
ItemIconCache::DiskStats IconCacheDiskStats{};
PS::ProcessExitFuture<ItemIconCache::DiskStats> IconCacheStatsWorker;
bool IconCacheMeasured=false;
std::filesystem::path IconCacheMeasuredFolder;
std::string CachePurgeLastStatus;
bool CachePurgeBusy(){return HelpyIconPacks::Busy()||HelpyIconPacks::Building()||HelpyCachedCatalog::PruneBusy();}
std::string CachePurgeStatusText(){
    if(!HelpyCachedCatalog::PruneStatus.empty())return HelpyCachedCatalog::PruneStatus;
    return CachePurgeLastStatus;
}
void PurgeStaleHelpyCache(){
    CachePurgeLastStatus.clear();
    (void)HelpyModCacheBuilder::PruneStorage(2,2,64ull*1024*1024);
    try{
        namespace fs=std::filesystem;
        std::error_code ec;
        std::set<std::string> installedOwners;
        const auto rsRoot=HostServices::ModDirectory();
        for(const auto& base:{rsRoot/"mods",rsRoot.parent_path()}){
            if(!fs::is_directory(base,ec)||ec){ec.clear();continue;}
            for(const auto& e:fs::directory_iterator(base,ec)){
                if(ec)break;
                if(e.is_directory(ec)&&!e.is_symlink(ec)){
                    installedOwners.insert(MapPanel::LowerAsciiMap(e.path().filename().string()));
                }
            }
            ec.clear();
        }
        if(ModMapCacheStore::PruneUninstalledMods(HostServices::CacheDirectory(),installedOwners)>0){
            MapPanel::ReleaseAreaImages();
            MapPanel::SyncRegistered(true);
        }
    }catch(...){}
    HelpyCachedCatalog::PruneStaleNow();
    PushToast("Scanning for stale cache items and orphaned files...",2.5);
}
void PurgeIconHelpyCache(){
    const bool ok=ItemIconCache::CleanDiskCache();
    IconCacheDiskStats={};IconCacheMeasured=false;IconCacheMeasuredFolder.clear();
    HelpyCachedCatalog::PruneStatus.clear();
    CachePurgeLastStatus=ok?"Icon cache cleaned. Visible icons can be cached again.":"Some icon cache files could not be removed.";
    PushToast(CachePurgeLastStatus,3.0);
}
void PurgeAllHelpyCache(){
    bool ok=ItemIconCache::CleanDiskCache();
    const auto cacheDir=HostServices::CacheDirectory();
    ok=HelpyPresentationCache::Clean(cacheDir/"item-icons")&&ok;
    for(const auto* sub:{"content-bundles","item-catalogues","cache-builder","mod-maps"}){
        std::error_code ec;const auto p=cacheDir/sub;
        if(std::filesystem::exists(p,ec)){RuneSchemaData::Safe(p);std::filesystem::remove_all(p,ec);if(ec)ok=false;}
    }
    MapPanel::ReleaseAreaImages();
    MapPanel::SyncRegistered(true);
    {
        std::error_code ec;const auto sourcesFile=cacheDir/"sources.json";
        if(std::filesystem::exists(sourcesFile,ec)){RuneSchemaData::Safe(sourcesFile);std::filesystem::remove(sourcesFile,ec);if(ec)ok=false;}
    }
    {
        std::error_code ec;const auto legacy=RuneSchemaData::Directory()/"core/HELPY/runtime/saved/cache";
        if(std::filesystem::exists(legacy,ec)){RuneSchemaData::Safe(legacy);std::filesystem::remove_all(legacy,ec);if(ec)ok=false;}
    }
    (void)HelpyModCacheBuilder::PruneStorage(0,0,0);
    HelpyCachedCatalog::InvalidateAll();
    IconCacheDiskStats={};IconCacheMeasured=false;IconCacheMeasuredFolder.clear();
    HelpyCachedCatalog::PruneStatus.clear();
    CachePurgeLastStatus=ok?"All Helpy caches purged. Items and icons will rebuild on demand.":"Some cache files could not be removed while in use.";
    PushToast(CachePurgeLastStatus,3.5);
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
    const auto folder=ItemIconCache::ActiveDiskFolder();if(folder!=IconCacheMeasuredFolder){IconCacheMeasured=false;IconCacheDiskStats={};}
    if(IconCacheStatsWorker.valid()&&IconCacheStatsWorker.wait_for(std::chrono::seconds(0))==std::future_status::ready){try{IconCacheDiskStats=IconCacheStatsWorker.get();IconCacheMeasured=folder==IconCacheMeasuredFolder;}catch(...){IconCacheMeasured=false;}}
    if(HelpyImGuiTheme::BeginCard("##icon-storage","Icon storage & cache purge","Icons are kept on disk so items show pictures straight away next time.")){
        bool persistent=HelpyRuntimePreferences::IconCacheLimitMB.load()>0;
        ImGui::BeginDisabled(CachePurgeBusy());
        if(HelpyImGuiTheme::Toggle("Keep icons between launches",&persistent)){HelpyRuntimePreferences::IconCacheLimitMB.store(persistent?200:0);HelpyImGuiTheme::SaveCurrent();}
        if(advanced&&persistent){int megabytes=HelpyRuntimePreferences::IconCacheLimitMB.load();ImGui::SetNextItemWidth(HelpyImGuiTheme::Current.X(160));
            if(ImGui::InputInt("Cache limit (MB)",&megabytes,16,128)){HelpyRuntimePreferences::IconCacheLimitMB.store(std::clamp(megabytes,1,16384));HelpyImGuiTheme::SaveCurrent();}}
        ImGui::EndDisabled();
        if(IconCacheMeasured)ImGui::Text("%.2f MB · %zu icons",static_cast<double>(IconCacheDiskStats.Bytes)/(1024.0*1024.0),IconCacheDiskStats.Files);else ImGui::TextDisabled(IconCacheStatsWorker.valid()?"Measuring…":"Usage not measured yet");
        ImGui::SameLine();ImGui::BeginDisabled(IconCacheStatsWorker.valid());
        if(ImGui::SmallButton("Measure")){IconCacheMeasuredFolder=folder;IconCacheStatsWorker=std::async(std::launch::async,[folder]{return ItemIconCache::ScanDiskStats(folder);});}ImGui::EndDisabled();
        ImGui::SameLine();ImGui::BeginDisabled(CachePurgeBusy());
        if(ImGui::SmallButton("Purge stale items"))PurgeStaleHelpyCache();
        ImGui::SameLine();
        if(ImGui::SmallButton("Clean icon cache"))PurgeIconHelpyCache();
        ImGui::SameLine();
        if(ImGui::SmallButton("Purge all caches..."))ImGui::OpenPopup("Confirm purge all caches");
        ImGui::EndDisabled();
        if(HelpyImGuiTheme::BeginCenteredModal("Confirm purge all caches",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+HelpyImGuiTheme::Current.X(420));
            ImGui::TextWrapped("Delete all Helpy item catalogues, mod content libraries, bundles, source snapshots, and icon thumbnails for this runtime?");
            ImGui::Spacing();
            ImGui::TextDisabled("Your saves, worlds, Vault, and settings are never touched.");
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button,HelpyImGuiTheme::Current.error);
            if(HelpyImGuiTheme::SoftButton("Purge all caches")){PurgeAllHelpyCache();ImGui::CloseCurrentPopup();}
            ImGui::PopStyleColor();ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Cancel"))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        const auto purgeStatus=CachePurgeStatusText();
        if(!purgeStatus.empty())ImGui::TextDisabled("%s",purgeStatus.c_str());
    }HelpyImGuiTheme::EndCard();
    if(HelpyImGuiTheme::BeginCard("##helpy-memory-card","Memory optimization","Reclaims inactive catalog copies, GPU textures, WebView2 browser pages, and working-set memory.")){
        auto& theme=HelpyImGuiTheme::Current;
        if(HelpyImGuiTheme::Toggle("Reclaim memory when hidden to tray",&theme.reclaimMemoryWhenHidden))HelpyImGuiTheme::SaveCurrent();
        const auto liveMem=HelpyMemory::SampleProcess();
        ImGui::Text("Helpy live footprint: %s working set · %s private",
            HelpyMemory::FormatMiB(liveMem.WorkingSetBytes).c_str(),
            HelpyMemory::FormatMiB(liveMem.PrivateBytes).c_str());
        ImGui::SameLine();
        if(ImGui::SmallButton("Optimize memory now")){
            HelpyMemory::ActiveRoutes routes{};
            routes.Splash=!SplashEntered;
            routes.Items=ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::Creation||CurrentPage==Page::SaveEditor;
            routes.Map=WorkspaceDetached(0)||CurrentPage==Page::Map;
            routes.Minimap=HelpyFeatureSettings::Hud.Minimap;
            routes.Vault=(CurrentPage==Page::Items&&ItemsWorkspaceSubTab>=1)||(CurrentPluginRoute=="RuneSchema.RecoveryVault.vault");
            routes.Recipes=WorkspaceDetached(1)||CurrentPage==Page::Recipes;
            routes.Authoring=CurrentPage==Page::Authoring||CurrentPage==Page::Tools;
            routes.Diagnostics=CurrentPage==Page::LiveLog;
            routes.LiveLog=CurrentPage==Page::LiveLog;
            routes.Journal=CurrentPage==Page::Journal||CurrentPage==Page::Spawns;
            routes.Settings=CurrentPage==Page::Settings;
            PushToast(HelpyMemory::TrimNow(ActiveMemoryDevice,ActiveMemoryContext,false,routes,true),4.0);
        }
        if(!HelpyMemory::LastStatus.empty())ImGui::TextDisabled("%s",HelpyMemory::LastStatus.c_str());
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
int DiagnosticsSettingsSection=0;
void RenderDiagnosticsSettings(const HelpyImGuiTheme::Theme& t) {
    auto& section=DiagnosticsSettingsSection;constexpr std::array labels{"Alerts","History","Muted","Performance"};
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
        changed|=HelpyImGuiTheme::Toggle("Performance diagnostics for Helpy and Dragonwilds",&theme.resourceDiagnostics);
        ImGui::BeginDisabled(!theme.resourceDiagnostics);
        changed|=HelpyImGuiTheme::Toggle("Resource alerts during startup",&theme.startupResourceAlerts);
        ImGui::TextWrapped("By default, the first two minutes of each process are excluded from warnings. Enable startup alerts to include that time.");
        changed|=HelpyImGuiTheme::Toggle("Sample GPU engines",&theme.gpuResourceDiagnostics);
        ImGui::EndDisabled();
        ImGui::TextWrapped("Helpy checks every five seconds. Only private memory growth above 1.5 GB in 60 seconds triggers a performance warning. Helpy and Dragonwilds each have a ten-minute cooldown.");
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
        ImGui::SeparatorText("Helpy memory optimization");
        changed|=HelpyImGuiTheme::Toggle("Reclaim memory when hidden to tray",&theme.reclaimMemoryWhenHidden);
        {
            const auto liveMem=HelpyMemory::SampleProcess();
            ImGui::Text("Current Helpy process: %s working set · %s private",
                HelpyMemory::FormatMiB(liveMem.WorkingSetBytes).c_str(),
                HelpyMemory::FormatMiB(liveMem.PrivateBytes).c_str());
            if(HelpyImGuiTheme::SoftButton("Optimize Helpy memory now")){
                HelpyMemory::ActiveRoutes routes{};
                routes.Splash=!SplashEntered;
                routes.Items=ItemGridPicker::DetachedBay;
                routes.Map=WorkspaceDetached(0);
                routes.Minimap=HelpyFeatureSettings::Hud.Minimap;
                routes.Recipes=WorkspaceDetached(1);
                routes.Settings=true;
                (void)HelpyMemory::TrimNow(ActiveMemoryDevice,ActiveMemoryContext,false,routes,true);
            }
            if(!HelpyMemory::LastStatus.empty())ImGui::TextDisabled("%s",HelpyMemory::LastStatus.c_str());
        }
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
            theme.glass=defaults.glass;theme.windowOpacity=defaults.windowOpacity;theme.dpiAware=defaults.dpiAware;theme.autoReload=defaults.autoReload;theme.verboseTooltips=defaults.verboseTooltips;theme.tooltipDelay=defaults.tooltipDelay;theme.userScale=defaults.userScale;theme.fontScale=defaults.fontScale;theme.density=defaults.density;theme.itemResultHeight=defaults.itemResultHeight;theme.aiResultHeight=defaults.aiResultHeight;theme.itemGridView=defaults.itemGridView;theme.itemInternalNames=defaults.itemInternalNames;theme.itemGridColumns=defaults.itemGridColumns;theme.itemGridRows=defaults.itemGridRows;theme.itemGridFitRows=defaults.itemGridFitRows;theme.aiGridView=defaults.aiGridView;theme.itemCategory=defaults.itemCategory;theme.listIconSize=defaults.listIconSize;theme.gridIconSize=defaults.gridIconSize;theme.gridCardHeight=defaults.gridCardHeight;theme.gridMinCardWidth=defaults.gridMinCardWidth;theme.navigationItemHeight=defaults.navigationItemHeight;theme.navigationIconSize=defaults.navigationIconSize;theme.loadingSpinnerRadius=defaults.loadingSpinnerRadius;theme.loadingSpinnerThickness=defaults.loadingSpinnerThickness;});
        checkbox("DPI aware",theme.dpiAware,defaults.dpiAware);checkbox("Auto reload ui.jsonc",theme.autoReload,defaults.autoReload);checkbox("Verbose tooltips",theme.verboseTooltips,defaults.verboseTooltips);ImGui::TextDisabled("Adds internal paths, IDs, classes and other available metadata to hover tooltips without triggering extra runtime queries.");slider("Tooltip delay",theme.tooltipDelay,0.0f,2.0f,defaults.tooltipDelay,"%.2f s");
        checkbox("Glass panels",theme.glass,defaults.glass);ImGui::SameLine();ImGui::TextDisabled("Soft translucent panels without outlines.");
        slider("Window opacity",theme.windowOpacity,0.60f,1.0f,defaults.windowOpacity,"%.2f");
        slider("User scale",theme.userScale,0.60f,2.50f,defaults.userScale);slider("Font scale",theme.fontScale,0.70f,1.75f,defaults.fontScale);slider("Density",theme.density,0.65f,1.50f,defaults.density);
        sliderInt("Items per page",theme.itemPageSize,1,ItemPaging::MaximumSize,defaults.itemPageSize);
        sliderInt("Item bay columns",theme.itemGridColumns,1,ItemBayLayout::MaxColumns,defaults.itemGridColumns);sliderInt("Item bay rows",theme.itemGridRows,1,ItemBayLayout::MaxRows,defaults.itemGridRows);checkbox("Size item grid by rows",theme.itemGridFitRows,defaults.itemGridFitRows);
        ImGui::TextDisabled("Default: 20 items per page in a 5 by 4 grid. View controls are also above each item bay.");
        slider("List icon size",theme.listIconSize,16.0f,96.0f,defaults.listIconSize,"%.0f");slider("Grid icon size",theme.gridIconSize,28.0f,160.0f,defaults.gridIconSize,"%.0f");
        slider("Grid card height",theme.gridCardHeight,72.0f,260.0f,defaults.gridCardHeight,"%.0f");slider("Grid minimum card width",theme.gridMinCardWidth,92.0f,320.0f,defaults.gridMinCardWidth,"%.0f");slider("Item results pane height",theme.itemResultHeight,180.0f,900.0f,defaults.itemResultHeight,"%.0f");slider("AI results pane height",theme.aiResultHeight,180.0f,900.0f,defaults.aiResultHeight,"%.0f");slider("Navigation item height",theme.navigationItemHeight,24.0f,72.0f,defaults.navigationItemHeight,"%.0f");slider("Navigation icon size",theme.navigationIconSize,10.0f,40.0f,defaults.navigationIconSize,"%.0f");slider("Loading spinner radius",theme.loadingSpinnerRadius,6.0f,40.0f,defaults.loadingSpinnerRadius,"%.1f");slider("Loading spinner thickness",theme.loadingSpinnerThickness,1.0f,8.0f,defaults.loadingSpinnerThickness,"%.1f");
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
        sectionActions("layout",[&](){theme.frameRounding=defaults.frameRounding;theme.childRounding=defaults.childRounding;theme.scrollbarSize=defaults.scrollbarSize;theme.framePaddingX=defaults.framePaddingX;theme.framePaddingY=defaults.framePaddingY;theme.itemSpacingX=defaults.itemSpacingX;theme.itemSpacingY=defaults.itemSpacingY;theme.scrollFadeHeight=defaults.scrollFadeHeight;theme.navigationWidth=defaults.navigationWidth;theme.navigationMinWidth=defaults.navigationMinWidth;theme.navigationMaxWidth=defaults.navigationMaxWidth;theme.contentGutter=defaults.contentGutter;theme.contentPaddingX=defaults.contentPaddingX;theme.contentPaddingY=defaults.contentPaddingY;theme.splitterWidth=defaults.splitterWidth;theme.minWindowWidth=defaults.minWindowWidth;theme.minWindowHeight=defaults.minWindowHeight;});
        slider("Frame rounding",theme.frameRounding,0.0f,20.0f,defaults.frameRounding);slider("Child/card rounding",theme.childRounding,0.0f,20.0f,defaults.childRounding);slider("Scrollbar size",theme.scrollbarSize,6.0f,28.0f,defaults.scrollbarSize);
        slider("Frame padding X",theme.framePaddingX,0.0f,24.0f,defaults.framePaddingX);slider("Frame padding Y",theme.framePaddingY,0.0f,24.0f,defaults.framePaddingY);slider("Item spacing X",theme.itemSpacingX,0.0f,30.0f,defaults.itemSpacingX);slider("Item spacing Y",theme.itemSpacingY,0.0f,30.0f,defaults.itemSpacingY);
        slider("Scroll fade height",theme.scrollFadeHeight,0.0f,64.0f,defaults.scrollFadeHeight);slider("Navigation width",theme.navigationWidth,112.0f,360.0f,defaults.navigationWidth);slider("Navigation minimum width",theme.navigationMinWidth,96.0f,280.0f,defaults.navigationMinWidth);slider("Navigation maximum width",theme.navigationMaxWidth,126.0f,480.0f,defaults.navigationMaxWidth);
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
    if(!ModsPanel::UpdateServerComparison()){ImGui::TextWrapped("Server status unavailable: %s",ModsPanel::ServerError.c_str());return;}const auto access=ModsPanel::ServerSnapshot.is_object()?ModsPanel::ServerSnapshot.value("RemoteAccess",nlohmann::json::object()):nlohmann::json::object();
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
    const auto access=ModsPanel::ServerSnapshot.is_object()?ModsPanel::ServerSnapshot.value("RemoteAccess",nlohmann::json::object()):nlohmann::json::object();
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
void OpenVaultWorkspace(int section){
    RecoveryVaultPanel::OpenSection(section);
    const bool isSavesSection=(section==1||section==2||section==5||section==6);
    ItemsWorkspaceSubTab=isSavesSection?2:1;
    CurrentPluginRoute.clear();
    CurrentPage=Page::Items;
}
void RenderQuickJumpPalette(const HelpyImGuiTheme::Theme& t){
    const bool popupOpen=ImGui::IsPopupOpen("##helpy-quick-jump");
    const bool ctrlK=SplashEntered&&ImGui::GetIO().KeyCtrl&&ImGui::IsKeyPressed(ImGuiKey_K,false)&&(popupOpen||!ImGui::GetIO().WantTextInput);
    if(ctrlK&&!popupOpen)QuickJumpRequested=true;
    if(QuickJumpRequested){
        QuickJumpRequested=false;
        QuickJumpQuery[0]='\0';
        QuickJumpSelected=0;
        QuickJumpFocusInput=true;
        ImGui::OpenPopup("##helpy-quick-jump");
    }
    if(!ImGui::IsPopupOpen("##helpy-quick-jump"))return;

    const float modalW=std::min(t.X(560.f),std::max(t.X(300.f),MainSurfaceSize.x-t.X(32.f)));
    const float modalH=std::min(t.Y(440.f),std::max(t.Y(260.f),MainSurfaceSize.y-t.Y(48.f)));
    ImGui::SetNextWindowSize({modalW,modalH},ImGuiCond_Always);
    ImGui::SetNextWindowPos({MainSurfacePosition.x+MainSurfaceSize.x*.5f,MainSurfacePosition.y+MainSurfaceSize.y*.42f},ImGuiCond_Always,{.5f,.5f});
    ImGui::PushStyleColor(ImGuiCol_PopupBg,t.panelAlt);
    ImGui::PushStyleColor(ImGuiCol_Border,t.accent);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,t.X(10.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{t.X(14.f),t.Y(12.f)});
    if(ImGui::BeginPopupModal("##helpy-quick-jump",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings)){
        const auto winMin=ImGui::GetWindowPos();
        const auto winMax=ImVec2(winMin.x+ImGui::GetWindowSize().x,winMin.y+ImGui::GetWindowSize().y);
        if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)||(ctrlK&&popupOpen)||(ImGui::IsMouseClicked(ImGuiMouseButton_Left)&&!ImGui::IsMouseHoveringRect(winMin,winMax))){
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
            return;
        }

        std::vector<HelpyQuickJump::Entry> entries;
        std::vector<std::function<void()>> actions;
        auto add=[&](std::string id,std::string category,std::string title,std::string subtitle,std::string keywords,std::function<void()> fn){
            entries.push_back({std::move(id),std::move(category),std::move(title),std::move(subtitle),std::move(keywords)});
            actions.push_back(std::move(fn));
        };
        const bool isServer=HelpyEnvironment::Server();
        auto openPage=[&](Page page){
            CurrentPluginRoute.clear();
            Sidebar.Navigate();
            if(page==Page::BugReport){if(!BugReportPanel::Open())CurrentPage=Page::BugReport;return;}
            CurrentPage=page;
            if(page==Page::Items)ItemsWorkspaceSubTab=0;
        };
        const auto pageKeywords=[](Page page)->const char*{
            switch(page){
            case Page::Home:return "home start overview dashboard";
            case Page::Items:return "items delivery give cart catalog inventory";
            case Page::Creation:return "clone item lab custom";
            case Page::Recipes:return "recipes crafting stations";
            case Page::Map:return "world map teleport coordinates party";
            case Page::Spawns:return "spawns resources npcs enemies ai";
            case Page::Journal:return "journal lore wiki codex";
            case Page::Mods:return "mods pak load order workshop server";
            case Page::ModMenu2:return "mod menu 2 live controls";
            case Page::Tools:return "tools utilities cache repair";
            case Page::Authoring:return "authoring contracts drafts export";
            case Page::Profile:return "profile account portrait characters";
            case Page::SaveEditor:return "character save editor offline inventory";
            case Page::LiveLog:return "diagnostics live log errors warnings health";
            case Page::DedicatedServer:return "dedicated server coop remote pin";
            case Page::Settings:return "settings preferences theme hud shortcuts";
            case Page::Notifications:return "notifications inbox alerts updates";
            case Page::BugReport:return "bug report nexus issues";
            default:return "";
            }
        };
        for(auto page:HelpyNavigation::Pages){
            if(page==Page::SaveRecovery)continue;
            if(!HelpyNavigation::Available(page,t.workspaces,isServer))continue;
            add("page:"+std::to_string(static_cast<int>(page)),"Page",HelpyNavigation::Title(page),HelpyNavigation::Description(page),pageKeywords(page),[openPage,page]{openPage(page);});
        }
        if(!isServer&&HelpyNavigation::Available(Page::Items,t.workspaces,false)){
            add("vault:items","Saves & Vault","Item Vault","Browse and transfer stored vault items.","vault storage boxes items",[]{OpenVaultWorkspace(0);});
            add("vault:worlds","Saves & Vault","Worlds & Backups","Inspect world snapshots, SPUD saves, and backups.","worlds saves backups restore spud",[]{OpenVaultWorkspace(1);});
            add("vault:chars","Saves & Vault","Character Saves","Edit character save files and kept equipment.","character saves editor equipment",[]{OpenVaultWorkspace(2);});
            add("vault:sync","Saves & Vault","Vault Sync (LAN & Phone)","Sync vault boxes across LAN devices.","sync lan phone qr vault",[]{OpenVaultWorkspace(4);});
            add("vault:cleanup","Saves & Vault","Cleanup Log","Review pruned items, buildings, and cleanup reports.","cleanup log pruned deleted buildings",[]{OpenVaultWorkspace(6);});
        }
        if(HelpyNavigation::Available(Page::Tools,t.workspaces,isServer)){
            auto openTool=[&](HelpyNavigation::ToolSection tool){
                CurrentPluginRoute.clear();Sidebar.Navigate();CurrentPage=Page::Tools;CurrentTool=tool;
            };
            add("tool:cache-builder","Tool","Cache Builder & Authoring Tools","Build PAK caches for vanilla and enabled mods.","pak cache builder scan authoring",[openTool]{openTool(HelpyNavigation::ToolSection::CacheBuilder);});
            add("tool:item-cache","Tool","Item Cache & Purge","Manage icon/item caches and purge stale data.","icon cache purge rebuild clear",[openTool]{openTool(HelpyNavigation::ToolSection::ItemCache);});
            add("tool:repair","Tool","Repair Installation","Verify and repair RuneSchema runtime files.","repair verify install health",[openTool]{openTool(HelpyNavigation::ToolSection::Repair);});
            add("tool:extensions","Tool","HUD Extensions","Configure overlay widgets and HUD extensions.","hud overlay extensions widgets",[openTool]{openTool(HelpyNavigation::ToolSection::Extensions);});
            if(t.workspaces.Tools){
                add("tool:maintenance","Tool","Maintenance","Refresh live players and runtime maintenance.","maintenance refresh players",[openTool]{openTool(HelpyNavigation::ToolSection::Maintenance);});
                add("tool:cleanup","Tool","Session Cleanup","Clean spawned actors and temporary session state.","session cleanup despawn actors",[openTool]{openTool(HelpyNavigation::ToolSection::Cleanup);});
                if(t.advancedMode)add("tool:buildings","Tool","Building Tools","Inspect and place building pieces.","buildings pieces placement",[openTool]{openTool(HelpyNavigation::ToolSection::Buildings);});
            }
        }
        add("action:runtime","Action","Runtime & Startup Details","View live connection, version, and startup phase timings.","runtime health startup stats timings version",[]{RuntimeDetailsPanel::Request(RuntimeDetailsPanel::Tab::Runtime);});
        const bool cacheReady=!NotificationsPanel::Busy()&&!ModsPanel::Dirty&&ModsPanel::SnapshotGeneration==SpawnToolRequests::CurrentGeneration()&&ModsPanel::Snapshot.contains("Root");
        if(cacheReady){
            add("action:build-caches","Action","Build Enabled Mod Caches","Scan enabled mods incrementally in the background.","build mod caches pak scan",[]{NotificationsPanel::BuildEnabled();});
            add("action:full-resync","Action","Full Cache Resync","Rebuild vanilla and all enabled mod caches.","full resync rebuild all caches",[]{NotificationsPanel::FullResync();});
        }
        const auto pluginTabsHolder=HelpyPluginNavigation::ReadSnapshot();
        if(pluginTabsHolder){
            for(const auto& tab:*pluginTabsHolder){
                if(tab.Route=="RuneSchema.RecoveryVault.vault")continue;
                add("plugin:"+tab.Route,"Plugin",tab.Title,tab.Description.empty()?"Plugin workspace":tab.Description,tab.Owner+" "+tab.Route,[route=tab.Route]{
                    Sidebar.Navigate();CurrentPage=Page::Home;CurrentPluginRoute=route;
                });
            }
        }

        ImGui::PushStyleColor(ImGuiCol_Text,t.accent);
        ImGui::TextUnformatted("Quick Jump");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);
        ImGui::TextUnformatted("Ctrl+K");
        ImGui::PopStyleColor();
        ImGui::Spacing();

        ImGui::SetNextItemWidth(-1.f);
        if(QuickJumpFocusInput){ImGui::SetKeyboardFocusHere();QuickJumpFocusInput=false;}
        if(ImGui::InputTextWithHint("##quick-jump-input","Jump to page, tool, save, or plugin...",QuickJumpQuery,sizeof(QuickJumpQuery)))
            QuickJumpSelected=0;

        const auto matches=HelpyQuickJump::Filter(entries,QuickJumpQuery);
        if(!matches.empty()){
            QuickJumpSelected=std::clamp(QuickJumpSelected,0,static_cast<int>(matches.size())-1);
            if(ImGui::IsKeyPressed(ImGuiKey_DownArrow,true))QuickJumpSelected=(QuickJumpSelected+1)%static_cast<int>(matches.size());
            if(ImGui::IsKeyPressed(ImGuiKey_UpArrow,true))QuickJumpSelected=(QuickJumpSelected-1+static_cast<int>(matches.size()))%static_cast<int>(matches.size());
        }else{
            QuickJumpSelected=0;
        }
        bool execute=!matches.empty()&&(ImGui::IsKeyPressed(ImGuiKey_Enter,false)||ImGui::IsKeyPressed(ImGuiKey_KeypadEnter,false));

        ImGui::Spacing();
        const float footerH=ImGui::GetTextLineHeight()+t.Y(12.f);
        if(ImGui::BeginChild("##quick-jump-results",{0,-footerH},false)){
            auto* dl=ImGui::GetWindowDrawList();
            if(matches.empty()){
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);
                ImGui::TextWrapped("No matching pages, tools, saves, or plugins.");
                ImGui::PopStyleColor();
            }else{
                const float rowH=ImGui::GetTextLineHeight()*2.f+t.Y(14.f);
                for(int idx=0;idx<static_cast<int>(matches.size());++idx){
                    const auto& entry=entries[matches[idx]];
                    const bool selected=(idx==QuickJumpSelected);
                    ImGui::PushID(idx);
                    const auto rowPos=ImGui::GetCursorScreenPos();
                    const float rowW=ImGui::GetContentRegionAvail().x;
                    if(ImGui::InvisibleButton("##qj-row",{rowW,rowH})){
                        QuickJumpSelected=idx;
                        execute=true;
                    }
                    const bool hovered=ImGui::IsItemHovered();
                    if(hovered&&ImGui::GetIO().MouseDelta.x!=0.f||hovered&&ImGui::GetIO().MouseDelta.y!=0.f)QuickJumpSelected=idx;
                    if(selected||hovered){
                        dl->AddRectFilled(rowPos,{rowPos.x+rowW,rowPos.y+rowH},ImGui::GetColorU32(selected?t.navigationActive:t.navigationHover),t.X(6.f));
                    }
                    if(selected){
                        dl->AddRectFilled({rowPos.x,rowPos.y+t.Y(6.f)},{rowPos.x+t.X(3.f),rowPos.y+rowH-t.Y(6.f)},ImGui::GetColorU32(t.accent),t.X(1.5f));
                        if(ImGui::IsKeyPressed(ImGuiKey_DownArrow,true)||ImGui::IsKeyPressed(ImGuiKey_UpArrow,true))
                            ImGui::SetScrollHereY(.5f);
                    }
                    const auto catSz=ImGui::CalcTextSize(entry.Category.c_str());
                    const float catPadX=t.X(7.f),catPadY=t.Y(2.f);
                    const float catW=catSz.x+catPadX*2.f;
                    const ImVec2 catPos{rowPos.x+rowW-catW-t.X(8.f),rowPos.y+t.Y(6.f)};
                    auto catBg=t.panel;catBg.w=.85f;
                    dl->AddRectFilled(catPos,{catPos.x+catW,catPos.y+catSz.y+catPadY*2.f},ImGui::GetColorU32(catBg),t.X(4.f));
                    dl->AddText({catPos.x+catPadX,catPos.y+catPadY},ImGui::GetColorU32(selected?t.accent:t.textDisabled),entry.Category.c_str());

                    const float titleMaxX=catPos.x-t.X(8.f);
                    dl->PushClipRect({rowPos.x+t.X(10.f),rowPos.y},{titleMaxX,rowPos.y+rowH},true);
                    dl->AddText({rowPos.x+t.X(10.f),rowPos.y+t.Y(6.f)},ImGui::GetColorU32(selected?t.accent:t.text),entry.Title.c_str());
                    dl->PopClipRect();
                    if(!entry.Subtitle.empty()){
                        dl->PushClipRect({rowPos.x+t.X(10.f),rowPos.y},{rowPos.x+rowW-t.X(10.f),rowPos.y+rowH},true);
                        dl->AddText({rowPos.x+t.X(10.f),rowPos.y+t.Y(8.f)+ImGui::GetTextLineHeight()},ImGui::GetColorU32(t.textDisabled),entry.Subtitle.c_str());
                        dl->PopClipRect();
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);
        ImGui::Text("Up/Down navigate · Enter open · Esc close   (%zu)",matches.size());
        ImGui::PopStyleColor();

        if(execute&&QuickJumpSelected>=0&&QuickJumpSelected<static_cast<int>(matches.size())){
            const auto action=actions[matches[QuickJumpSelected]];
            ImGui::CloseCurrentPopup();
            action();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}
void RenderHelpyTopics(){
    static int topic=0;
    constexpr std::array labels{"Items","World Tools","Diagnostics","Mods","Vault & Saves"};
    HelpyMenu::Tabs("helpy-topics",labels,topic,false);
    auto& theme=HelpyImGuiTheme::Current;
    bool changed=false;
    const auto open=[&](const char* label,Page page){
        if(HelpyImGuiTheme::SoftButton(label))OpenSidebarPage(page,theme);
    };
    switch(topic){
    case 0:
        if(HelpyImGuiTheme::SoftButton("Item cache & purge settings"))RuneSchemaSettingsPanel::QuickSection=2;
        open("Open Items & Vault",Page::Items);
        break;
    case 1:
        if(HelpyImGuiTheme::SoftButton("Map HUD settings"))RuneSchemaSettingsPanel::QuickSection=5;
        if(HelpyImGuiTheme::SoftButton("Configure Journal & Tools workspaces"))SettingsCategory=7;
        open("Open World",Page::Map);
        break;
    case 2:
        if(HelpyImGuiTheme::SoftButton("Diagnostics settings"))SettingsCategory=4;
        if(HelpyImGuiTheme::SoftButton("Configure Diagnostics workspace"))SettingsCategory=7;
        break;
    case 3:
        changed|=HelpyImGuiTheme::Toggle("Compact mod list",&theme.modsCompact);
        open("Open Mods",Page::Mods);
        break;
    case 4:
        if(HelpyImGuiTheme::SoftButton("Save and backup settings"))RuneSchemaSettingsPanel::QuickSection=4;
        if(HelpyImGuiTheme::SoftButton("Open Saves & Cleanup — Cleanup Log"))OpenVaultWorkspace(6);
        if(HelpyImGuiTheme::SoftButton("Open Saves & Cleanup — Worlds & Backups"))OpenVaultWorkspace(1);
        if(HelpyImGuiTheme::SoftButton("Open Saves & Cleanup — Characters"))OpenVaultWorkspace(2);
        if(HelpyImGuiTheme::SoftButton("Open Item Vault — Vault Sync (LAN & Phone)"))OpenVaultWorkspace(4);
        break;
    }
    if(changed)HelpyImGuiTheme::SaveCurrent();
}
void RenderSettingsPage(const HelpyImGuiTheme::Theme& t){
    RuneSchemaSettingsPanel::TopicSettings=RenderHelpyTopics;
    RuneSchemaSettingsPanel::PurgeStaleCacheAction=PurgeStaleHelpyCache;
    RuneSchemaSettingsPanel::PurgeIconCacheAction=PurgeIconHelpyCache;
    RuneSchemaSettingsPanel::PurgeAllCacheAction=PurgeAllHelpyCache;
    RuneSchemaSettingsPanel::CacheMaintenanceBusy=CachePurgeBusy;
    RuneSchemaSettingsPanel::CacheMaintenanceStatus=CachePurgeStatusText;
    RuneSchemaSettingsPanel::OpenDiagnosticsPerformance=[]{SettingsCategory=4;DiagnosticsSettingsSection=3;};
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
            ImGui::TextWrapped("Choose the workspaces and tabs shown in navigation. Hidden workspaces keep their drafts.");
            options.Clone=false;
            options.Recipes=false;
            changed|=HelpyImGuiTheme::Toggle("Journal tab (inside World)",&options.Journal);
            changed|=HelpyImGuiTheme::Toggle("Authoring (inside Tools)",&options.Authoring);
            changed|=HelpyImGuiTheme::Toggle("Session tools (inside Tools)",&options.Tools);
            changed|=HelpyImGuiTheme::Toggle("Diagnostics",&options.LiveLog);
            changed|=HelpyImGuiTheme::Toggle("Server / Co-op",&options.ServerTools);
            if(changed){
                if(!options.Recipes){DetachedWorkspaces[1]=false;HelpyTaskbar::Current.Restore(HelpyTaskbar::Window::Recipes);}
                HelpyImGuiTheme::SaveCurrent();
            }HelpyMenu::EndBody();break;
        }
        case 8:DeliveryFlagsPanel::Render();break;
        }
    }
    PS::HelpyImGuiTheme::EndPanel();ImGui::PopID();ImGui::PopStyleColor();
}
void RenderVaultLivePlayers(){
    const auto& t=HelpyImGuiTheme::Current;
    const auto& snap=SpawnToolsPanel::UiSnapshot;
    const bool hasPlayers=snap.contains("Players")&&snap["Players"].is_array()&&!snap["Players"].empty();
    if(HelpyImGuiTheme::SoftButton("Refresh players"))QueuePlayerRefresh(false);
    ImGui::SameLine();
    if(HelpyImGuiTheme::SoftButton("Open Map & Party"))OpenSidebarPage(Page::Map,t);
    ImGui::TextDisabled("Inspect live player inventories, repair or swap equipped gear, destroy stacks safely, or open an offline copy in Character & Saves.");
    if(!hasPlayers){
        ImGui::Spacing();
        ImGui::TextWrapped("No live players detected. Join or load a world in Dragonwilds and click Refresh players.");
        return;
    }
    static std::string selectedPath;
    const nlohmann::json* chosen=nullptr;
    for(const auto& row:snap["Players"]){
        if(!row.is_object())continue;
        const auto p=row.value("Path",std::string{});
        if(selectedPath.empty()&&row.value("Local",false))selectedPath=p;
        if(p==selectedPath)chosen=&row;
    }
    if(!chosen&&!snap["Players"].empty()&&snap["Players"][0].is_object()){
        chosen=&snap["Players"][0];
        selectedPath=chosen->value("Path",std::string{});
    }
    const bool wide=ImGui::GetContentRegionAvail().x>=t.X(620);
    const bool table=wide&&ImGui::BeginTable("##vault-live-players",2,ImGuiTableFlags_Resizable|ImGuiTableFlags_SizingStretchProp);
    if(table){ImGui::TableSetupColumn("Connected Players",ImGuiTableColumnFlags_WidthStretch,.40f);ImGui::TableSetupColumn("Player Actions & Vitals",ImGuiTableColumnFlags_WidthStretch,.60f);ImGui::TableNextColumn();}
    if(HelpyImGuiTheme::BeginPanel("##vault-player-list",{0,wide?0:t.Y(180)},true,0,true)){
        for(const auto& row:snap["Players"]){
            if(!row.is_object())continue;
            const auto path=row.value("Path",std::string{});
            const auto name=row.value("Name",std::string("Player"));
            const bool isLocal=row.value("Local",false);
            const auto platform=row.value("Platform",std::string{});
            ImGui::PushID(path.c_str());
            const std::string label=name+(isLocal?" (You)":"")+(platform.empty()?"":"  ·  "+platform);
            if(ImGui::Selectable(label.c_str(),selectedPath==path)){selectedPath=path;chosen=&row;}
            ImGui::PopID();
        }
    }
    PS::HelpyImGuiTheme::EndPanel();
    if(table)ImGui::TableNextColumn();
    if(HelpyImGuiTheme::BeginPanel("##vault-player-detail",{0,0},true,0,true)){
        if(chosen){
            const auto& row=*chosen;
            const auto name=row.value("Name",std::string("Player"));
            const auto guid=row.value("Guid",std::string{});
            const auto platform=row.value("Platform",std::string{});
            ImGui::TextUnformatted(name.c_str());
            if(row.value("Local",false)){ImGui::SameLine();ImGui::TextColored(t.accent,"(Local player)");}
            if(!platform.empty())ImGui::TextDisabled("Platform: %s",platform.c_str());
            if(!guid.empty())ImGui::TextDisabled("Character GUID: %s",guid.c_str());
            if(row.contains("Health")&&row["Health"].is_number()){
                const double hp=row["Health"].get<double>();
                const double maxHp=row.value("MaxHealth",0.0);
                if(maxHp>0)ImGui::Text("Health: %.0f / %.0f",hp,maxHp);
                else ImGui::Text("Health: %.0f",hp);
            }
            if(row.contains("Position")&&row["Position"].is_object()){
                const auto& pos=row["Position"];
                ImGui::TextDisabled("Position: %.0f, %.0f, %.0f",pos.value("X",0.0),pos.value("Y",0.0),pos.value("Z",0.0));
            }
            ImGui::Spacing();
            ImGui::SeparatorText("Actions");
            if(HelpyImGuiTheme::SoftButton("Inspect Inventory & Gear")){
                PlayerInventoryPanel::Request(row);
            }
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Move Items to Vault")){
                RecoveryVaultPanel::SelectedLeftSourceId="live:"+row.value("Path",std::string{});
                RecoveryVaultPanel::OpenSection(0);
                RecoveryVaultPanel::StartLiveInventoryRead();
            }
            if(!guid.empty()){
                if(HelpyImGuiTheme::SoftButton("Edit Character & Save Copy")){
                    SaveEditorPanel::RequestProfileCharacter(guid,platform);
                    RecoveryVaultPanel::OpenSection(2);
                }
                ImGui::SameLine();
            }
            if(HelpyImGuiTheme::SoftButton("Open Delivery Cart")){
                SpawnToolsPanel::SelectedPlayer=row.value("Path",std::string{});
                SharedCartVisible=true;
            }
            if(PlayerInventoryPanel::Open&&PlayerInventoryPanel::Target.value("Path",std::string{})==row.value("Path",std::string{})){
                ImGui::Spacing();
                ImGui::TextDisabled("Live inventory & gear window is open for this player.");
            }
        }else{
            ImGui::TextDisabled("Select a connected player on the left.");
        }
    }
    PS::HelpyImGuiTheme::EndPanel();
    if(table)ImGui::EndTable();
}
void RenderWorkspace(const HelpyImGuiTheme::Theme& t) {
#if !defined(HELPY_PREVIEW)
    static bool helpTabRegistered=false;
    if(!helpTabRegistered){
        helpTabRegistered=true;
        const RuneSchemaNavTabV1 helpTab{sizeof(RuneSchemaNavTabV1),"RuneSchema.Helpy.help","Help","?",[](void*,const RuneSchemaNavUiV1*)->int32_t{return RS_PLUGIN_OK;},nullptr,"Browse Helpy's GitHub documentation in-app.",nullptr,0,nullptr};
        (void)HelpyPluginNavigation::Register("RuneSchema.Helpy",&helpTab);
    }
#endif
    HelpyImGuiTheme::Current.workspaces.Clone=false;
    HelpyImGuiTheme::Current.workspaces.Recipes=false;
    if(auto requested=HelpyPluginNavigation::TakePendingRoute();!requested.empty()){
        if(requested=="RuneSchema.SaveSync.home"){OpenVaultWorkspace(4);}
        else if(requested=="RuneSchema.RecoveryVault.vault"){OpenVaultWorkspace(0);}
        else{CurrentPage=Page::Home;CurrentPluginRoute=std::move(requested);}
    }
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
    const bool showSidebar=HelpyNavigation::ShowSidebar(CurrentPage);
#if defined(HELPY_PREVIEW)
    PreviewSidebarVisible=showSidebar;
#endif
    const auto playerRefreshFailed=[](const std::string& error){
        if(CurrentPage==Page::Map){
            ReportMapError(error);
            MapPanel::Data.Error=error;
        }else PageErrors[static_cast<size_t>(CurrentPage)]=error;
        if(!SpawnToolsPanel::UiSnapshot.is_object())SpawnToolsPanel::UiSnapshot=nlohmann::json::object();
        SpawnToolsPanel::UiSnapshot.erase("Players");
        SpawnToolsPanel::ReconcileCartRecipients(SpawnToolsPanel::UiSnapshot);
    };
    try{SpawnToolsPanel::RefreshSnapshot(SpawnToolsPanel::UiCategory==-99?0:SpawnToolsPanel::UiCategory);
        if(const auto* local=PlayerStatus::LocalCharacter(SpawnToolsPanel::UiSnapshot))RuneSchemaProfile::Observe(*local);}
    catch(const std::exception& error){
        playerRefreshFailed(error.what());
    }catch(...){playerRefreshFailed("The player snapshot could not be refreshed.");}
    SpawnToolsPanel::PollCartDelivery();
    if(RecoveryVaultPanel::LiveTransfer.Active)RecoveryVaultPanel::AdvanceLiveTransfer();
    if(MapPanel::Data.PartyDetached)try{MapPanel::Poll();}
    catch(const std::exception& error){MapPanel::MapRefreshFailed(error.what());ReportMapError(error.what());}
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
        if(CurrentPluginRoute=="RuneSchema.RecoveryVault.vault"){
            if(!SaveEditorPanel::OpenDeliveriesSettings)SaveEditorPanel::OpenDeliveriesSettings=[]{CurrentPluginRoute.clear();CurrentPage=Page::Settings;SettingsCategory=8;};
#if !defined(HELPY_PREVIEW)
            if(!AuthoringClient::OfflineFallback){
                AuthoringClient::OfflineFallback=[](const nlohmann::json& req,nlohmann::json& rep){
                    const auto act=req.value("Action",std::string{});
                    if(act=="AuthoringSnapshot"){rep=OfflineSaveEditor::Snapshot();return true;}
                    if(act=="AuthoringSubmit"&&req.contains("Request")){rep=OfflineSaveEditor::Submit(req["Request"]);return true;}
                    if(act=="AuthoringActivate"){rep={{"Accepted",true}};return true;}
                    return false;
                };
            }
#endif
            if(!RecoveryVaultPanel::RenderWorldsBackups)RecoveryVaultPanel::RenderWorldsBackups=[]{SaveRecoveryPanel::Render(true);};
            if(!RecoveryVaultPanel::RenderCharacterSaves)RecoveryVaultPanel::RenderCharacterSaves=[]{SpawnToolsPanel::RefreshSnapshot(0);SaveEditorPanel::Render(SpawnToolsPanel::UiSnapshot,SpawnToolsPanel::UiRevision);};
            if(!RecoveryVaultPanel::RenderLivePlayers)RecoveryVaultPanel::RenderLivePlayers=RenderVaultLivePlayers;
            RecoveryVaultPanel::Render();
            return;
        }
        if(CurrentPluginRoute=="RuneSchema.Helpy.help"){
            static std::string helpNavigate;
            static uint64_t helpNavigateId=0;
            if(HelpyImGuiTheme::SoftButton("Helpy Guide##help-web-guide")){helpNavigate="https://gh0sted5456-us.github.io/RuneSchema/experimental/HELPY-SUPPORT/";++helpNavigateId;}
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Docs Home##help-web-home")){helpNavigate="https://gh0sted5456-us.github.io/RuneSchema/";++helpNavigateId;}
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Diagnostic Codes##help-web-codes")){helpNavigate="https://gh0sted5456-us.github.io/RuneSchema/ERROR-CODES/";++helpNavigateId;}
            ImGui::SameLine();
            if(HelpyImGuiTheme::SoftButton("Open in browser##help-web-ext")){ShellExecuteW(nullptr,L"open",L"https://gh0sted5456-us.github.io/RuneSchema/experimental/HELPY-SUPPORT/",nullptr,nullptr,SW_SHOWNORMAL);}
            ImGui::Separator();
            const RuneSchemaWebPageV1 page{sizeof(RuneSchemaWebPageV1),"https://gh0sted5456-us.github.io","https://gh0sted5456-us.github.io/RuneSchema/experimental/HELPY-SUPPORT/",helpNavigate.empty()?nullptr:helpNavigate.c_str(),helpNavigateId};
            const auto state=HelpyWebPane::Draw("RuneSchema.Helpy.help",&page);
            if(state==RS_WEB_UNAVAILABLE||state==RS_WEB_FAILED){
                ImGui::Separator();
                HelpySupportPage::Render();
            }
            return;
        }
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
    ImGui::Dummy(ImVec2(1,t.Y(4.0f)));
    {
        const float jumpW=std::max(1.f,ImGui::GetContentRegionAvail().x);
        const float jumpH=ImGui::GetFrameHeight();
        const auto at=ImGui::GetCursorScreenPos();
        if(HelpyImGuiTheme::SoftButton(collapsed?"K##nav-quick-jump":"Jump...##nav-quick-jump",{jumpW,jumpH}))
            QuickJumpRequested=true;
        if(!collapsed&&jumpW>=t.X(130.f)){
            const char* hint="Ctrl+K";
            const auto hsz=ImGui::CalcTextSize(hint);
            ImGui::GetWindowDrawList()->AddText({at.x+jumpW-hsz.x-t.X(8.f),at.y+(jumpH-hsz.y)*.5f},ImGui::GetColorU32(t.textDisabled),hint);
        }
        if(ImGui::IsItemHovered()||ImGui::IsItemFocused())
            HelpyImGuiTheme::Tooltip("Quick Jump (Ctrl+K)\nSearch pages, tools, saves, and plugins.");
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
    const bool hasSidebarExternal=std::any_of(pluginTabs.begin(),pluginTabs.end(),IsExternalPluginTab);
    float routeHeight=pluginTabs.size()*(t.Y(t.navigationItemHeight)+spacing)+(hasSidebarExternal&&!collapsed?t.Y(34):0),lowerHeight=0;for(auto page:routes)routeHeight+=rowHeight(page);for(auto page:lowerRoutes)lowerHeight+=rowHeight(page);
    const float budget=std::max(1.f,ImGui::GetContentRegionAvail().y-t.Y(84)-t.Y(8)-spacing*3);
    lowerHeight=std::min(lowerHeight,budget*(routes.empty()?1.f:.5f));
    const float routeLimit=std::max(1.f,budget-lowerHeight);
    if(HelpyImGuiTheme::BeginPanel("##helpy-destinations",ImVec2(0,std::max(1.f,std::min(routeHeight,routeLimit))),false)) {
        for(auto page:routes)NavItem(page,t,sidebarDefaults,reveal);
        const auto drawSidebarPlugin=[&](const HelpyPluginNavigation::Tab& tab){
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
        };
        for(const auto& tab:pluginTabs)if(!IsExternalPluginTab(tab)&&tab.Route!="RuneSchema.RecoveryVault.vault")drawSidebarPlugin(tab);
        if(hasSidebarExternal){
            if(!collapsed){
                ImGui::Spacing();
                ImGui::TextColored(t.accent,"External Plugins");
                ImGui::TextDisabled("Cross-world market & companions");
            }
            for(const auto& tab:pluginTabs)if(IsExternalPluginTab(tab))drawSidebarPlugin(tab);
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
    const bool pinned=(CurrentPage==Page::Items&&ItemsWorkspaceSubTab>=1)||CurrentPage==Page::Settings||CurrentPage==Page::Mods||CurrentPage==Page::ModMenu2||CurrentPage==Page::Tools||CurrentPage==Page::Spawns||CurrentPage==Page::LiveLog||CurrentPage==Page::Journal||CurrentPage==Page::Authoring||CurrentPage==Page::Notifications;
    HelpyMenu::FocusContent();
    // Confirm enters a contained pane; D-pad movement does not leave the current section.
    const bool scrollVisible=pinned?HelpyImGuiTheme::BeginPanel(scrollId.c_str(),{0,editorHeight},false,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse,!pinned):HelpyImGuiTheme::BeginScroll(scrollId.c_str(),ImVec2(0,editorHeight),false,true);
    if(scrollVisible&&!(dockBay&&ItemGridPicker::Bay.Expanded)) {
        ImGui::Dummy(ImVec2(1,t.Y(4.0f)));
        auto& pageError=PageErrors[static_cast<size_t>(CurrentPage)];
        if(CurrentPage==Page::Map&&!pageError.empty()&&std::chrono::steady_clock::now()>=MapRetryAt){
            pageError.clear();
            MapPanel::Data.Next={};
        }
        if(!pageError.empty()) {
            ImGui::TextColored(t.error,"This page could not finish loading.");ImGui::TextWrapped("%s",pageError.c_str());
            if(HelpyImGuiTheme::SoftButton("Retry page"))pageError.clear();
        } else {
            ImGuiErrorRecoveryState recovery;ImGui::ErrorRecoveryStoreState(&recovery);
            try {
                switch(CurrentPage) {
                case Page::Home:RenderHome(t,pluginTabs);break;
                case Page::Profile:if(ProfilePanel::Render(SpawnToolsPanel::UiSnapshot)){
                    const bool hasVault=std::any_of(pluginTabs.begin(),pluginTabs.end(),[](const auto& tab){return tab.Route=="RuneSchema.RecoveryVault.vault";});
                    if(hasVault)OpenVaultWorkspace(2);else CurrentPage=Page::SaveEditor;
                }break;
                case Page::Items:{
                    constexpr std::array itemsTabs{"Item Delivery","Item Vault","Saves & Cleanup"};
                    HelpyMenu::Tabs("items-vault-tabs",itemsTabs,ItemsWorkspaceSubTab,false);
                    if(ItemsWorkspaceSubTab==1||ItemsWorkspaceSubTab==2){
                        if(!SaveEditorPanel::OpenDeliveriesSettings)SaveEditorPanel::OpenDeliveriesSettings=[]{CurrentPluginRoute.clear();CurrentPage=Page::Settings;SettingsCategory=8;};
#if !defined(HELPY_PREVIEW)
                        if(!AuthoringClient::OfflineFallback){
                            AuthoringClient::OfflineFallback=[](const nlohmann::json& req,nlohmann::json& rep){
                                const auto act=req.value("Action",std::string{});
                                if(act=="AuthoringSnapshot"){rep=OfflineSaveEditor::Snapshot();return true;}
                                if(act=="AuthoringSubmit"&&req.contains("Request")){rep=OfflineSaveEditor::Submit(req["Request"]);return true;}
                                if(act=="AuthoringActivate"){rep={{"Accepted",true}};return true;}
                                return false;
                            };
                        }
#endif
                        if(!SaveRecoveryPanel::OnCleanupPurged)SaveRecoveryPanel::OnCleanupPurged=[]{RecoveryVaultPanel::RefreshAll();};
                        if(!RecoveryVaultPanel::RenderCleanupLog)RecoveryVaultPanel::RenderCleanupLog=[]{SaveRecoveryPanel::RenderCleanupLogStandalone();};
                        if(!RecoveryVaultPanel::RenderWorldsBackups)RecoveryVaultPanel::RenderWorldsBackups=[]{SaveRecoveryPanel::Render(true);};
                        if(!RecoveryVaultPanel::RenderCharacterSaves)RecoveryVaultPanel::RenderCharacterSaves=[]{SpawnToolsPanel::RefreshSnapshot(0);SaveEditorPanel::Render(SpawnToolsPanel::UiSnapshot,SpawnToolsPanel::UiRevision);};
                        if(!RecoveryVaultPanel::RenderLivePlayers)RecoveryVaultPanel::RenderLivePlayers=RenderVaultLivePlayers;
                        if(ItemsWorkspaceSubTab==1)RecoveryVaultPanel::RenderVaultHub();
                        else RecoveryVaultPanel::RenderSavesHub();
                    }else{
                        SpawnToolsPanel::Render(SpawnToolsPanel::View::Items);
                    }
                    break;
                }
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
                    case Tool::Maintenance:{
                        ImGui::TextWrapped("Refresh live players or jump to Item cache for full catalog scans and cache purging.");
                        if(HelpyImGuiTheme::SoftButton("Refresh players"))QueuePlayerRefresh(false);
                        ImGui::SameLine();
                        if(HelpyImGuiTheme::SoftButton("Open Item cache & Purge"))CurrentTool=Tool::ItemCache;
                        ImGui::TextWrapped("%s",SpawnToolsPanel::UiSnapshot.value("Status",std::string{}).c_str());break;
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
                if(CurrentPage==Page::Map){
                    ReportMapError(pageError);
                    MapRetryAt=std::chrono::steady_clock::now()+std::chrono::milliseconds(1500);
                }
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
        if(ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::SaveEditor)LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());QueuePlayerRefresh(true);return true;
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
    if(ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::SaveEditor)LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());QueuePlayerRefresh(true);return true;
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
#if !defined(HELPY_PREVIEW)
    if(HelpyImGuiTheme::Current.reclaimMemoryWhenHidden){
        const auto minimized=HelpyTaskbar::Current;
        DestroyItemBay();DestroyIconCache();
        for(size_t i=0;i<m_workspaces.size();++i)DestroyWorkspacePanel(i);
        HelpyTaskbar::Current=minimized;
        if(BrandTexturesLoaded)ReleaseBrandTextures(true);
        HelpyMemory::ActiveRoutes routes{};
        routes.Minimap=HelpyFeatureSettings::Hud.Minimap&&PluginRuntimeServices::GameProcessId.load()!=0;
        (void)HelpyMemory::TrimNow(m_device,m_context,true,routes,true);
    }
#endif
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
    ActiveMemoryDevice=m_device;ActiveMemoryContext=m_context;
    if(!PluginRuntimeServices::StartHidden)EnsureBrandTextures(m_device);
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
        if(m_visible.load()){if(ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::SaveEditor)LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());QueuePlayerRefresh(true);}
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
            if(m_visible.load())if(ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::SaveEditor)LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());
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
                if(m_nativeOverlay.Wanted()||(m_visible.load()&&!IsIconic(m_hwnd)))ClosePopup();
                else if(!(HonestPlay::DisplayMask.load()&HonestPlay::Hotkey))OpenPopup();
                continue;
            }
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
        if(renderable&&SplashEntered){
            if(NotificationsPanel::Poll())PushToast("RuneSchema and Helpy update available. See Notifications.",6.0);
            const bool itemWorkspaceActive=ItemGridPicker::DetachedBay||WorkspaceDetached(1)||CurrentPage==Page::Items||CurrentPage==Page::Creation||CurrentPage==Page::Recipes||CurrentPage==Page::SaveEditor||CurrentPluginRoute=="RuneSchema.RecoveryVault.vault";
            if(itemWorkspaceActive)HelpyCachedCatalog::WarmStartup(HelpyIconPacks::ReferencesRevision);
        }
        static bool wasRenderableForTrim=false;
        static auto hiddenTrimDue=std::chrono::steady_clock::time_point{};
        if(renderable){
            wasRenderableForTrim=true;
            hiddenTrimDue={};
        }else if(wasRenderableForTrim){
            wasRenderableForTrim=false;
            if(HelpyImGuiTheme::Current.reclaimMemoryWhenHidden){
                hiddenTrimDue=std::chrono::steady_clock::now()+std::chrono::milliseconds(1800);
            }
        }else if(hiddenTrimDue!=std::chrono::steady_clock::time_point{}&&std::chrono::steady_clock::now()>=hiddenTrimDue){
            if(HelpyCachedCatalog::Files.Busy()||HelpyMapCache::Busy()||ModsPanel::Worker.valid()){
                hiddenTrimDue=std::chrono::steady_clock::now()+std::chrono::milliseconds(500);
            }else{
                hiddenTrimDue={};
                if(HelpyImGuiTheme::Current.reclaimMemoryWhenHidden){
                    const auto minimized=HelpyTaskbar::Current;
                    DestroyItemBay();DestroyIconCache();
                    for(size_t i=0;i<m_workspaces.size();++i)DestroyWorkspacePanel(i);
                    HelpyTaskbar::Current=minimized;
                    if(BrandTexturesLoaded)ReleaseBrandTextures(true);
                    HelpyMemory::ActiveRoutes routes{};
                    routes.Minimap=HelpyFeatureSettings::Hud.Minimap&&PluginRuntimeServices::GameProcessId.load()!=0;
                    (void)HelpyMemory::TrimNow(m_device,m_context,true,routes,true);
                }
            }
        }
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
        const bool showWin32Startup=startupFocused&&!renderable&&starting&&!nativeStartupLive;
        if(showWin32Startup)EnsureStartupLogos();
        else if(!starting&&StartupOverlay.HasStartupLogos())StartupOverlay.StartupLogos({},{},{});
        const double startupPresented=HelpyStartupProgress::PresentedElapsed();
        const float startupRawIn=startupPresented>=0.?float(std::clamp(startupPresented/.30,0.,1.)):1.f;
        const HelpyDiagnosticOverlay::StartupSync startupSync{HelpyStartupProgress::Elapsed(),HelpyStartupProgress::ReadyElapsed(),HelpyStartupProgress::ReadySeconds,startupRawIn*startupRawIn*(3.f-2.f*startupRawIn),HelpyEnvironment::HudReadyLabel.c_str()};
        StartupOverlay.Update(m_module,startupTarget,noGameToasts,performance,showWin32Startup,HelpyStartupProgress::Label(),{},HelpyDiagnosticOverlay::Mode::Startup,HelpyFeatureSettings::Hud,startupSync);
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
#include "../../tests/HelpyPreviewRunner.inl"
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
    ActiveMemoryDevice=m_device;ActiveMemoryContext=m_context;
    if(m_nativeOverlay.NotificationsVisible()){
        if(HelpyStartupProgress::Visible()||AchievementOverlay.Animating())EnsureBrandTextures(m_device);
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
    EnsureBrandTextures(m_device);
    HelpyDownloads::Initialize();
#if defined(HELPY_PREVIEW)
    HelpyMapCache::Initialize();HelpyMapCache::Poll();
    HelpyWikiIcons::Initialize();
#else
    if(CurrentPage==Page::Map||WorkspaceDetached(0)||HelpyFeatureSettings::Hud.Minimap||PendingWikiInitialAssets||!SplashEntered){
        if(CurrentPage==Page::Map||WorkspaceDetached(0)||HelpyFeatureSettings::Hud.Minimap||PendingWikiInitialAssets){
            HelpyMapCache::Initialize();HelpyMapCache::Poll();
        }
    }
    if(CurrentPage==Page::Journal||CurrentPage==Page::Spawns||CurrentPage==Page::Map||PendingWikiInitialAssets)HelpyWikiIcons::Initialize();
#endif
    static Page lastTrimPage=CurrentPage;
    static std::string lastTrimPlugin=CurrentPluginRoute;
    static bool lastSplashEntered=SplashEntered;
    static auto trimSettleAt=std::chrono::steady_clock::time_point{};
    if(lastTrimPage!=CurrentPage||lastTrimPlugin!=CurrentPluginRoute||lastSplashEntered!=SplashEntered){
        lastTrimPage=CurrentPage;lastTrimPlugin=CurrentPluginRoute;lastSplashEntered=SplashEntered;
        trimSettleAt=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    }else if(trimSettleAt!=std::chrono::steady_clock::time_point{}&&std::chrono::steady_clock::now()>=trimSettleAt){
        trimSettleAt={};
#if !defined(HELPY_PREVIEW)
        HelpyMemory::ActiveRoutes routes{};
        routes.Splash=!SplashEntered;
        routes.Items=ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::Creation||CurrentPage==Page::SaveEditor;
        routes.Map=WorkspaceDetached(0)||CurrentPage==Page::Map;
        routes.Minimap=HelpyFeatureSettings::Hud.Minimap;
        routes.Vault=(CurrentPage==Page::Items&&ItemsWorkspaceSubTab>=1)||(CurrentPluginRoute=="RuneSchema.RecoveryVault.vault");
        routes.Recipes=WorkspaceDetached(1)||CurrentPage==Page::Recipes;
        routes.Authoring=CurrentPage==Page::Authoring||CurrentPage==Page::Tools;
        routes.Diagnostics=CurrentPage==Page::LiveLog;
        routes.LiveLog=CurrentPage==Page::LiveLog;
        routes.Journal=CurrentPage==Page::Journal||CurrentPage==Page::Spawns;
        routes.Settings=CurrentPage==Page::Settings;
        (void)HelpyMemory::TrimNow(m_device,m_context,false,routes,true);
#endif
    }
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
    if(ItemGridPicker::DetachedBay||CurrentPage==Page::Items||CurrentPage==Page::SaveEditor)LazyCatalog::FirstOpen(SpawnToolRequests::CurrentGeneration());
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
        RenderQuickJumpPalette(t);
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
    if(MapPanel::Data.Texture){mapFile=MapPanel::Data.ImageFile;MapPanel::Data.Texture->SetStatus(ImTextureStatus_WantDestroy);MapPanel::Data.Retired.push_back(MapPanel::Data.Texture);MapPanel::Data.Texture=nullptr;MapPanel::Data.ImageFile.clear();}
    HelpyMiniMap::Poll(false);
    HelpyWikiIcons::TrimTextures();
    MapPanel::ReleaseAreaImages(false);
    HelpyBackgrounds::TrimMemory(true);
    SourceBanners::TrimMemory(true);
    PlayerPortraitPicker::ReleaseTextures();
    m_nativeOverlay.AdapterChanged();const auto minimized=HelpyTaskbar::Current;
    DestroyItemBay();DestroyIconCache();for(size_t i=0;i<m_workspaces.size();++i)DestroyWorkspacePanel(i);HelpyTaskbar::Current=minimized;
    m_context->ClearState();m_context->Flush();ImGui_ImplDX11_Shutdown();
    ItemIconCache::ReleaseTextures();MapPanel::Reap();HelpyMiniMap::Reap();HelpyWikiIcons::TrimTextures();
    ReleaseBrandTextures();DestroyDevice();
    bool aligned=CreateDevice(&adapter);
    if(!aligned){DestroyDevice();if(!CreateDevice())throw std::runtime_error("Helpy's graphics device could not be restored");}
    if(!ImGui_ImplDX11_Init(m_device,m_context))throw std::runtime_error("Helpy's renderer could not be restored");
    if(auto* fonts=ImGui::GetIO().Fonts){
        for(auto* texture:fonts->TexList){
            if(texture&&!texture->BackendUserData&&!texture->WantDestroyNextFrame&&texture->Pixels!=nullptr)
                texture->SetStatus(ImTextureStatus_WantCreate);
        }
    }
    LoadBrandTextures(m_device);
    if(!mapFile.empty())try{MapPanel::LoadImage({{"File",mapFile},{"Status","Ready"}},false);}catch(const std::exception& error){SetError(std::string("Map image reload: ")+error.what());}
    if(!aligned)m_nativeOverlay.Fail("The game's graphics adapter is unavailable; desktop presentation remains available");
}
void HelpyStandaloneWindow::DestroyDevice(){ActiveMemoryDevice=nullptr;ActiveMemoryContext=nullptr;HelpySupportPage::ReleaseImages();HelpyPluginIcons::Release();HelpyPluginIcons::Device=nullptr;DestroyTarget();m_composition.Reset();if(m_swapChain){m_swapChain->Release();m_swapChain=nullptr;}if(m_context){m_context->Release();m_context=nullptr;}if(m_device){m_device->Release();m_device=nullptr;}}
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
        if(self&&(HelpyEnvironment::Server()||PluginRuntimeServices::ExternalDesktop)){
            const bool nowVisible=(wParam!=SIZE_MINIMIZED);
            const bool wasVisible=self->m_visible.exchange(nowVisible);
            if(wasVisible&&!nowVisible){self->ClosePopup();return 0;}
        }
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
