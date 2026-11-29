#pragma once
#include "Core/HelpyShortcut.h"
#include "Core/HelpyControllerBindings.h"
#include "InputBindings.h"
#include "Core/RuneSchemaDataRoot.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <utility>
#include "Generator/HelpyFocusHighlight.h"
#include "Generator/HelpyControllerPanes.h"
#include "Generator/HelpyTextInput.h"
#include "Core/ConfigFiles.h"
#include "Core/HelpyBrowsePolicy.h"
#include "Core/ItemBayLayout.h"
#include "Core/ItemPaging.h"
#include "Core/ItemSource.h"
#include "Core/LiveLog.h"
#include "Core/HelpyNavigation.h"
#include "Core/BackgroundPolicy.h"
#include "Runtime/HostServices.h"
#include "Runtime/HelpyPaths.h"
#include "Generator/HelpyRuntimePreferences.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <stdexcept>
#include <unordered_map>
#include <cstdarg>
#include <cstdio>

namespace PS::HelpyImGuiTheme {

inline float RuntimeDpi=1.0f;
inline float OverlayRenderScale=1.f;
inline bool NativePresentation=false;
inline std::string NativeOverlayStatus;
inline bool PictureBackingActive=false; // Presentation state, not a saved preference.
inline void SetRuntimeDpi(float dpi){RuntimeDpi=std::clamp(dpi,0.75f,3.0f);}
inline ImVec4 Hex(unsigned value){return {((value>>16)&255)/255.0f,((value>>8)&255)/255.0f,(value&255)/255.0f,1.0f};}

struct Theme {
    // Black glass surfaces, warm gold outlines and restrained highlights.
    ImVec4 window=Hex(0x050505),panel=Hex(0x090909),panelAlt=Hex(0x10100e);
    ImVec4 navigation=Hex(0x060606),navigationHover=Hex(0x1b1810),navigationActive=Hex(0x282011);
    ImVec4 accent=Hex(0xc7a45b),accentHover=Hex(0xe5c982),accentActive=Hex(0xa47d35),onAccent=Hex(0x100d07);
    ImVec4 text=Hex(0xf3eedf),textDisabled=Hex(0xb0a58d);
    ImVec4 control=Hex(0x10100e),controlHover=Hex(0x292315),controlActive=Hex(0x352a16);
    ImVec4 button=Hex(0x121210),buttonHover=Hex(0x302719),buttonActive=Hex(0x4e3b1b);
    ImVec4 selection=Hex(0x292318),border=Hex(0x27251e),separator=Hex(0x25231d);
    ImVec4 scrollbarTrack=Hex(0x070707),scrollbar=Hex(0x64502b),scrollbarHover=Hex(0x987b40),scrollbarActive=Hex(0xc7a45b);
    ImVec4 icon=Hex(0xc7a45b);
    ImVec4 success{0.35f,0.75f,0.50f,1.0f};
    ImVec4 warning{0.95f,0.70f,0.28f,1.0f};
    ImVec4 error{0.94f,0.34f,0.38f,1.0f};
    ImVec4 info{0.36f,0.67f,0.95f,1.0f};
    ImVec4 scrollFade{0.02f,0.02f,0.02f,0.86f};
    float windowOpacity{0.94f};
    // Glass: translucent, softly rounded panels and controls with no hard outlines. Off restores the bordered look.
    bool glass{true};

    float userScale{1.0f},fontScale{1.15f},density{1.0f};
    float frameRounding{6.0f},childRounding{8.0f},scrollbarSize{11.0f};
    float framePaddingX{8.0f},framePaddingY{4.0f},itemSpacingX{8.0f},itemSpacingY{6.0f};
    float sectionSpacing{10.0f},scrollFadeHeight{18.0f},navigationWidth{204.0f},navigationMinWidth{126.0f},navigationMaxWidth{320.0f};
    float contentGutter{12.0f},contentPaddingX{10.0f},contentPaddingY{6.0f},splitterWidth{6.0f},minWindowWidth{760.0f},minWindowHeight{560.0f};
    float resultListHeight{320.0f},listIconSize{28.0f},gridIconSize{60.0f},gridCardHeight{116.0f},gridMinCardWidth{132.0f};
    float navigationItemHeight{36.0f},navigationIconSize{17.0f},loadingSpinnerRadius{13.0f},loadingSpinnerThickness{2.4f},tooltipDelay{0.35f};
    int overscanRows{4};
    int itemGridColumns{ItemBayLayout::DefaultColumns},itemGridRows{ItemBayLayout::DefaultRows};
    bool itemGridFitRows{true},itemShowPlaceholders{false},itemShowVariants{false};
    int itemPageSize{ItemPaging::DefaultSize};
    int runtimeTimeUnit{0}; // Automatic, ms, seconds, minutes.
    int helpyFpsLimit{60},fpsRefreshMs{1000};
    bool showFps{false};
    bool showGameFps{false};
    bool showCoordinates{false};
    bool showStartupProgress{true};
    // Helpy's web browser tab, its uBlock Origin Lite ad blocker and picture-in-picture: off until chosen.
    bool webBrowser{false},browserAdBlock{false};
    bool gameOverlay{true};
    bool nativeOverlay{true};
    int inputMode=0,controllerGlyphs=0,controllerShortcut=1;
    bool reserveControllerGuide=true,controllerTouchpad=true,controllerCursor=true;
    float controllerCursorSpeed=900.f;
    float controllerDeadZone=.27f;      // Right-stick radius ignored as drift (0.08-0.50).
    bool controllerCursorAssist=true;   // Slow the pointer while it is over a control.
    std::string quickSendPlayerGuid;
    bool navigationCollapsed=false,navigationPinned=false;
    bool autoInstallAuthoringDotNet{true};
    float overlayOpacity{.88f},overlaySize{.9f},overlayUiScale{1.f};
    nlohmann::json hudBindings=nlohmann::json::object(),controllerBindings=nlohmann::json::object();
    std::string fpsHotkey{"F10"},fpsControllerBinding{"None"},controllerBinding,helpyKeyboardBinding;
    std::string backgroundFile;
    float backgroundStrength{.12f};
    bool splashGameLogo=true,splashRuntimeLogo=true,splashBackgrounds=true;
    float splashLogoSeconds=8.f;
    bool dpiAware{true},autoReload{true},textBold{false},verboseTooltips{false},itemGridView{true},itemInternalNames{false},itemSearchAsYouType{true},aiGridView{false},advancedMode{false};
    bool automaticUpdateChecks{true};
    bool ue4ssManageExternal{false},modsCompact{false};
    bool resourceDiagnostics{true},gpuResourceDiagnostics{true},ue4ssDiagnostics{true},playTimeReminders{true},startupResourceAlerts{false};
    int resourceCpuThreshold{90},resourceMemoryThreshold{90},resourceGpuThreshold{98},ue4ssLogBudget{100},ue4ssOverlapSeconds{5};
    bool updateArtwork{true},updateWorldMap{true},updateMapFilters{true};
    bool scaleUsePortrait{true};
    std::string scaleReferenceIcon;
    HelpyNavigation::Workspaces workspaces;
    float itemResultHeight{320.0f},aiResultHeight{320.0f};
    float itemBayBrowseRatio{0.74f},dockedBayHeight{280.0f},itemCartWidth{270.0f};
    std::string itemCategory{"All"},itemSource{"all"};
    std::string fontFamily{"Segoe UI"};
    std::vector<LiveLog::ColorRule> logColors;
    bool diagnosticToastsEnabled{true};
    bool achievementPopups{true}, achievementSound{true};
    bool diagnosticRegistryActivity{false};
    int diagnosticToastLimit{4},diagnosticToastDuration{6};
    int diagnosticHistoryDays{14},diagnosticHistorySessions{10},diagnosticHistoryMB{20};
    float diagnosticSplitRatio{0.40f};
    bool diagnosticDeveloperMode{false};

    float Dpi() const {
        if(!dpiAware)return 1.0f;float dpi=1.0f;
#if defined(IMGUI_HAS_VIEWPORT)
        if(const auto* vp=ImGui::GetMainViewport();vp&&vp->DpiScale>0.0f)dpi=vp->DpiScale;
#endif
        const auto fb=ImGui::GetIO().DisplayFramebufferScale;dpi=std::max({dpi,std::max(fb.x,fb.y),RuntimeDpi});
        return std::clamp(dpi,0.75f,3.0f);
    }
    float Scale() const{return std::clamp(Dpi()*userScale*OverlayRenderScale,0.65f,3.0f);}
    float X(float value) const{return value*Scale();}
    float Y(float value) const{return value*Scale()*density;}
};

inline Theme Current{};
// Helpy's canvas: the window surface it draws its pages in. Dialogs and drag cards stay
// inside it instead of the whole viewport, which in the game overlay is the game screen.
inline ImVec2 CanvasMin{},CanvasSize{};
inline void SetCanvas(ImVec2 min,ImVec2 size){CanvasMin=min;CanvasSize=size;}
inline std::pair<ImVec2,ImVec2> Canvas(){
    const auto* viewport=ImGui::GetMainViewport();
    if(CanvasSize.x<1||CanvasSize.y<1)return {viewport->WorkPos,viewport->WorkSize};
    return {CanvasMin,CanvasSize};
}
inline void CenterNextWindow(){
    const auto [min,size]=Canvas();
    ImGui::SetNextWindowPos({min.x+size.x*.5f,min.y+size.y*.5f},ImGuiCond_Appearing,{.5f,.5f});
}
// A popup belongs to the page that submits it. One no longer submitted (its page closed or
// changed) would otherwise stay open and reappear later as a stray dialog, and would keep
// IsPopupOpen() true for every other control. Call once per frame after NewFrame.
inline void CloseOrphanedPopups(){
    auto& g=*ImGui::GetCurrentContext();
    for(int i=0;i<g.OpenPopupStack.Size;++i){
        const auto& popup=g.OpenPopupStack[i];
        const bool drawn=popup.Window&&popup.Window->LastFrameActive>=g.FrameCount-1;
        const bool opening=!popup.Window&&popup.OpenFrameCount>=g.FrameCount-1;
        if(!drawn&&!opening){ImGui::ClosePopupToLevel(i,true);return;}
    }
}
// Hiding Helpy ends every dialog, menu and drag it had open.
inline void CloseTransientUi(){
    if(ImGui::GetCurrentContext()->OpenPopupStack.Size)ImGui::ClosePopupToLevel(0,true);
    if(ImGui::GetDragDropPayload())ImGui::ClearDragDrop();
}
inline bool BeginCenteredModal(const char* name,bool* open,ImGuiWindowFlags flags){
    CenterNextWindow();const auto [origin,area]=Canvas();
    const ImVec2 margin{std::min(Current.X(12),std::max(0.f,(area.x-1)*.5f)),std::min(Current.Y(12),std::max(0.f,(area.y-1)*.5f))};
    const ImVec2 limit{std::max(1.f,area.x-margin.x*2),std::max(1.f,area.y-margin.y*2)};
    auto& next=ImGui::GetCurrentContext()->NextWindowData;
    if(next.HasFlags&ImGuiNextWindowDataFlags_HasSizeConstraint){
        // Keep the caller's width/callback; only tighten its bounds to the viewport.
        auto& bounds=next.SizeConstraintRect;
        for(int axis=0;axis<2;++axis)if(bounds.Min[axis]>=0&&bounds.Max[axis]>=0){bounds.Min[axis]=std::min(bounds.Min[axis],limit[axis]);bounds.Max[axis]=std::clamp(bounds.Max[axis],bounds.Min[axis],limit[axis]);}
    }else{
        ImVec2 minimum{0,0},maximum=limit;
        // Full-width controls feed auto-sized windows back into themselves unless width is fixed.
        if((flags&ImGuiWindowFlags_AlwaysAutoResize)&&(next.HasFlags&ImGuiNextWindowDataFlags_HasSize)&&next.SizeVal.x>0)minimum.x=maximum.x=std::min(next.SizeVal.x,limit.x);
        ImGui::SetNextWindowSizeConstraints(minimum,maximum);
    }
    if(const auto* window=ImGui::FindWindowByName(name);window&&window->WasActive&&ImGui::IsPopupOpen(name)){
        const ImVec2 minimum{origin.x+margin.x,origin.y+margin.y};
        const ImVec2 maximum{std::max(minimum.x,origin.x+area.x-margin.x-std::min(window->Size.x,limit.x)),
                             std::max(minimum.y,origin.y+area.y-margin.y-std::min(window->Size.y,limit.y))};
        const ImVec2 position{std::clamp(window->Pos.x,minimum.x,maximum.x),std::clamp(window->Pos.y,minimum.y,maximum.y)};
        if(position.x!=window->Pos.x||position.y!=window->Pos.y)ImGui::SetNextWindowPos(position,ImGuiCond_Always);
    }
    return ImGui::BeginPopupModal(name,open,flags);
}
inline void CenterRow(float width){ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(ImGui::GetContentRegionAvail().x-width)*.5f));}

inline void DetailsTextUnformatted(const char* text){
    const float startX=ImGui::GetCursorPosX(),width=std::max(1.f,ImGui::GetContentRegionAvail().x);
    const char* current=text;const char* end=text+std::char_traits<char>::length(text);
    ImGui::PushTextWrapPos(-1);
    while(current<end){
        if(*current=='\n'){ImGui::NewLine();++current;continue;}
        const auto* paragraph=std::find(current,end,'\n');
        const auto* next=ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(),current,paragraph,width);
        if(next<=current){next=current+1;while(next<paragraph&&(static_cast<unsigned char>(*next)&0xc0)==0x80)++next;}
        auto* lineEnd=next;while(lineEnd>current&&(lineEnd[-1]==' '||lineEnd[-1]=='\t'||lineEnd[-1]=='\r'))--lineEnd;
        const float measured=ImGui::CalcTextSize(current,lineEnd).x;
        ImGui::SetCursorPosX(startX+std::max(0.f,(width-measured)*.5f));ImGui::TextUnformatted(current,lineEnd);
        current=next;while(current<paragraph&&(*current==' '||*current=='\t'))++current;
        if(current==paragraph&&current<end)++current;
    }
    ImGui::PopTextWrapPos();
}
inline void DetailsText(const char* format,...){char text[8192]{};va_list arguments;va_start(arguments,format);std::vsnprintf(text,sizeof(text),format,arguments);va_end(arguments);DetailsTextUnformatted(text);}
inline void DetailsTextDisabled(const char* format,...){char text[8192]{};va_list arguments;va_start(arguments,format);std::vsnprintf(text,sizeof(text),format,arguments);va_end(arguments);ImGui::PushStyleColor(ImGuiCol_Text,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));DetailsTextUnformatted(text);ImGui::PopStyleColor();}
inline void DetailsTextColored(const ImVec4& color,const char* format,...){char text[8192]{};va_list arguments;va_start(arguments,format);std::vsnprintf(text,sizeof(text),format,arguments);va_end(arguments);ImGui::PushStyleColor(ImGuiCol_Text,color);DetailsTextUnformatted(text);ImGui::PopStyleColor();}
// Auto-sized tooltips must not infer their width from wrapped child content.
// In particular a tooltip opened inside a narrow table cell otherwise feeds
// its previous width back into the next frame until paths wrap character-wise.
inline void BeginDetailsTooltip(ImVec2 anchorMin,ImVec2 anchorMax,float logicalWidth=300.0f,bool followMouse=true) {
    const auto [origin,area]=Canvas();
    const float margin=Current.X(8),gap=Current.Y(6);
    const float width=std::max(1.0f,std::min(Current.X(logicalWidth),area.x-Current.X(24)));
    const float left=origin.x+margin,right=std::max(left,origin.x+area.x-margin-width);
    const bool pointer=followMouse&&ImGui::IsMousePosValid()&&ImGui::IsMouseHoveringRect(anchorMin,anchorMax,false);
    if(pointer){anchorMin=ImGui::GetIO().MousePos;anchorMax={anchorMin.x+Current.X(12),anchorMin.y+Current.Y(12)};}
    float x=(anchorMin.x+anchorMax.x-width)*.5f;
    if(pointer){x=anchorMax.x+gap;if(x+width>origin.x+area.x-margin)x=anchorMin.x-gap-width;}
    x=std::clamp(x,left,right);
    const float top=origin.y+gap,bottom=std::max(top,origin.y+area.y-gap);
    const float below=std::max(1.f,bottom-anchorMax.y-gap),above=std::max(1.f,anchorMin.y-gap-top);
    const bool flip=below<std::min(Current.Y(180),above);
    const float height=std::min(std::max(1.0f,area.y-Current.Y(24)),flip?above:below);
    ImGui::SetNextWindowPos({x,std::clamp(flip?anchorMin.y-gap:anchorMax.y+gap,top,bottom)},ImGuiCond_Always,{0,flip?1.f:0.f});
    ImGui::SetNextWindowSize({width,0},ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints({width,0},{width,height});
    auto background=Current.panelAlt;background.w=std::max(.94f,background.w);
    ImGui::PushStyleColor(ImGuiCol_PopupBg,background);ImGui::PushStyleColor(ImGuiCol_Border,Current.border);
    ImGui::BeginTooltip();
    ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextAlign,{.5f,.5f});
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+std::max(1.0f,width-ImGui::GetStyle().WindowPadding.x*2-ImGui::GetStyle().ScrollbarSize));
    if(ImGui::GetIO().MouseWheel!=0)ImGui::SetScrollY(std::clamp(ImGui::GetScrollY()-ImGui::GetIO().MouseWheel*ImGui::GetTextLineHeight()*3,0.0f,ImGui::GetScrollMaxY()));
}
inline void BeginDetailsTooltip(float logicalWidth=300.0f){BeginDetailsTooltip(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),logicalWidth);}
inline void EndDetailsTooltip(){ImGui::PopTextWrapPos();ImGui::PopStyleVar();ImGui::EndTooltip();ImGui::PopStyleColor(2);}
inline void Tooltip(const char* format,...){char text[8192]{};va_list arguments;va_start(arguments,format);std::vsnprintf(text,sizeof(text),format,arguments);va_end(arguments);BeginDetailsTooltip();DetailsTextUnformatted(text);EndDetailsTooltip();}
inline void TooltipAt(ImVec2 minimum,ImVec2 maximum,const char* text){BeginDetailsTooltip(minimum,maximum);DetailsTextUnformatted(text);EndDetailsTooltip();}
struct HoverState{float Amount=0;int Frame=-1;};
inline std::unordered_map<ImGuiID,HoverState> HoverStates;
inline ImVec4 Mix(ImVec4 from,ImVec4 to,float amount){return {from.x+(to.x-from.x)*amount,from.y+(to.y-from.y)*amount,from.z+(to.z-from.z)*amount,from.w+(to.w-from.w)*amount};}
inline float HoverFade(ImGuiID id,bool hovered){
    const int frame=ImGui::GetFrameCount();
    if(HoverStates.size()>768)std::erase_if(HoverStates,[&](const auto& entry){return entry.second.Frame<frame-2;});
    auto& state=HoverStates[id];if(state.Frame!=frame){state.Amount+=((hovered?1.0f:0.0f)-state.Amount)*std::min(1.0f,ImGui::GetIO().DeltaTime*12.0f);state.Frame=frame;}return state.Amount;
}
inline bool SoftButton(const char* label,const ImVec2& size=ImVec2(0,0)){
    const auto id=ImGui::GetID(label);const float prior=HoverStates.contains(id)?HoverStates.at(id).Amount:0.0f;
    const auto color=Mix(ImGui::GetStyleColorVec4(ImGuiCol_Button),ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered),prior);
    ImGui::PushStyleColor(ImGuiCol_Button,color);ImGui::PushStyleColor(ImGuiCol_ButtonHovered,color);
    const bool clicked=ImGui::Button(label,size);ImGui::PopStyleColor(2);
    const float fade=HoverFade(id,ImGui::IsItemHovered()||ImGui::IsItemFocused());
    if(fade>0.01f){auto outline=Current.accent;outline.w*=fade*0.65f;ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),ImGui::GetColorU32(outline),Current.X(Current.frameRounding),0,1.0f);}
    return clicked;
}
inline bool Toggle(const char* label,bool* value){
    const auto visible=std::string_view(label).substr(0,std::string_view(label).find("##"));
    const float height=ImGui::GetFrameHeight(),track=height*1.75f,gap=ImGui::GetStyle().ItemInnerSpacing.x;
    const float width=std::max(1.f,ImGui::GetContentRegionAvail().x);
    const float labelWidth=std::max(1.f,width-track-gap);
    const auto text=ImGui::CalcTextSize(visible.data(),visible.data()+visible.size(),false,labelWidth);
    const ImVec2 size{std::min(width,track+gap+text.x),std::max(height,text.y)};
    const auto at=ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(0,0,0,0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,0.f);
    const bool pressed=ImGui::Button(label,size);ImGui::PopStyleVar();ImGui::PopStyleColor(4);
    if(pressed)*value=!*value;
    auto* draw=ImGui::GetWindowDrawList();const float y=at.y+(size.y-height)*.5f;
    draw->AddRectFilled({at.x,y},{at.x+track,y+height},ImGui::GetColorU32(*value?ImGuiCol_CheckMark:ImGui::IsItemHovered()?ImGuiCol_FrameBgHovered:ImGuiCol_FrameBg),height*.5f);
    draw->AddCircleFilled({at.x+(*value?track-height*.5f:height*.5f),y+height*.5f},height*.34f,ImGui::GetColorU32(ImGuiCol_Text));
    draw->AddText(nullptr,0,{at.x+track+gap,at.y+(size.y-text.y)*.5f},ImGui::GetColorU32(ImGuiCol_Text),visible.data(),visible.data()+visible.size(),labelWidth);
    return pressed;
}
inline std::atomic<bool> ForceReload{true};
inline bool Loaded=false,HaveStamp=false;
inline std::filesystem::file_time_type Stamp{};
inline std::chrono::steady_clock::time_point NextPoll{};
inline std::string Status="Theme not loaded yet.";

inline bool UseUserAppData = true;
inline std::string ControllerShortcutStatus;
inline std::filesystem::path RootThemePath() {
    return HelpyPaths::PluginRoot()/"settings"/"ui.jsonc";
}
inline std::filesystem::path UserThemePath() {
    return RuneSchemaData::SharedDirectory("HELPY")/"ui.jsonc";
}
inline std::filesystem::path FilePath(){return UseUserAppData?UserThemePath():RootThemePath();}
inline void SelectSettingsSource(bool appData){
    if(UseUserAppData==appData)return;
    UseUserAppData=appData;
    Loaded=false;HaveStamp=false;ForceReload=true;
}

inline nlohmann::json LegacyDefaultDocument() {
    return {
        {"version",17},{"autoReload",true},
        {"display",{{"dpiAware",true},{"userScale",1.18},{"fontScale",1.34},{"density",1.14},{"fontFamily","Segoe UI"},{"textBold",false},{"verboseTooltips",false},{"tooltipDelay",0.35}}},
        {"views",{{"advancedMode",false},{"itemGrid",true},{"itemPageSize",ItemPaging::DefaultSize},{"itemGridColumns",ItemBayLayout::DefaultColumns},{"itemGridRows",ItemBayLayout::DefaultRows},{"itemGridFitRows",true},{"aiGrid",false},{"itemResultHeight",320.0},{"aiResultHeight",320.0},{"itemCategory","All"}}},
        {"cache",{{"iconCacheMB",200},{"loadOrder","cacheFirst"},{"passiveRefresh",true}}},
        {"colors",{
            {"window",{0.050,0.052,0.060,1.0}},{"panel",{0.075,0.078,0.090,1.0}},{"panelAlt",{0.100,0.104,0.120,1.0}},
            {"navigation",{0.062,0.064,0.074,1.0}},{"navigationHover",{0.125,0.115,0.155,1.0}},{"navigationActive",{0.155,0.115,0.225,1.0}},
            {"accent",{0.48,0.28,0.78,1.0}},{"accentHover",{0.60,0.39,0.92,1.0}},{"accentActive",{0.39,0.20,0.68,1.0}},
            {"text",{0.94,0.94,0.96,1.0}},{"textDisabled",{0.56,0.57,0.62,1.0}},
            {"control",{0.125,0.128,0.150,1.0}},{"controlHover",{0.175,0.178,0.205,1.0}},{"controlActive",{0.22,0.20,0.29,1.0}},
            {"button",{0.145,0.140,0.170,1.0}},{"buttonHover",{0.48,0.28,0.78,1.0}},{"buttonActive",{0.39,0.20,0.68,1.0}},
            {"selection",{0.31,0.20,0.50,1.0}},{"border",{0.24,0.22,0.31,1.0}},{"separator",{0.20,0.20,0.24,1.0}},
            {"scrollbarTrack",{0.055,0.058,0.067,1.0}},{"scrollbar",{0.26,0.24,0.32,1.0}},
            {"scrollbarHover",{0.42,0.31,0.58,1.0}},{"scrollbarActive",{0.56,0.37,0.76,1.0}},
            {"icon",{0.78,0.74,0.86,1.0}},{"success",{0.35,0.75,0.50,1.0}},{"warning",{0.95,0.70,0.28,1.0}},
            {"error",{0.94,0.34,0.38,1.0}},{"info",{0.36,0.67,0.95,1.0}},{"scrollFade",{0.050,0.052,0.060,0.86}}
        }},
        {"layout",{
            {"frameRounding",3.0},{"childRounding",4.0},{"scrollbarSize",11.0},{"framePadding",{8.0,4.0}},
            {"itemSpacing",{8.0,6.0}},{"sectionSpacing",10.0},{"scrollFadeHeight",18.0},{"navigationWidth",184.0},{"navigationMinWidth",126.0},{"navigationMaxWidth",320.0},{"contentGutter",12.0},{"contentPaddingX",10.0},{"contentPaddingY",6.0},{"splitterWidth",6.0},{"minWindowWidth",760.0},{"minWindowHeight",560.0},{"resultListHeight",320.0},{"listIconSize",28.0},{"gridIconSize",60.0},{"gridCardHeight",116.0},{"gridMinCardWidth",132.0},{"navigationItemHeight",36.0},{"navigationIconSize",17.0},{"loadingSpinnerRadius",13.0},{"loadingSpinnerThickness",2.4},{"overscanRows",4}
        }}
    };
}

inline ImVec4 ReadColor(const nlohmann::json& colors,const char* name,const ImVec4& fallback) {
    const auto it=colors.find(name);if(it==colors.end()||!it->is_array()||(it->size()!=3&&it->size()!=4))return fallback;
    try {const auto f=[&](size_t i,float d){return std::clamp((*it)[i].get<float>(),0.0f,1.0f);};
        return {f(0,fallback.x),f(1,fallback.y),f(2,fallback.z),it->size()==4?f(3,fallback.w):fallback.w};}
    catch(...){return fallback;}
}
inline float ReadFloat(const nlohmann::json& obj,const char* name,float fallback,float lo,float hi) {
    try {const auto it=obj.find(name);return it!=obj.end()&&it->is_number()?std::clamp(it->get<float>(),lo,hi):fallback;}catch(...){return fallback;}
}
inline int ReadInt(const nlohmann::json& obj,const char* name,int fallback,int lo,int hi) {
    try {const auto it=obj.find(name);return it!=obj.end()&&it->is_number_integer()?std::clamp(it->get<int>(),lo,hi):fallback;}catch(...){return fallback;}
}
inline void ReadPair(const nlohmann::json& obj,const char* name,float& x,float& y,float lo,float hi) {
    try {const auto it=obj.find(name);if(it!=obj.end()&&it->is_array()&&it->size()==2){x=std::clamp((*it)[0].get<float>(),lo,hi);y=std::clamp((*it)[1].get<float>(),lo,hi);}}catch(...){}
}

inline nlohmann::json ColorJson(const ImVec4& v){return nlohmann::json::array({v.x,v.y,v.z,v.w});}
inline nlohmann::json DocumentFrom(const Theme& t,int iconCacheMB) {
    return {
        {"version",21},{"autoReload",t.autoReload},{"windowOpacity",t.windowOpacity},
        {"workspaces",{{"authoring",t.workspaces.Authoring},{"tools",t.workspaces.Tools},{"liveLog",t.workspaces.LiveLog},{"saveEditor",t.workspaces.SaveEditor},{"serverTools",t.workspaces.ServerTools},{"journal",t.workspaces.Journal},{"clone",t.workspaces.Clone},{"recipes",t.workspaces.Recipes}}},
        {"display",{{"glass",t.glass},{"dpiAware",t.dpiAware},{"userScale",t.userScale},{"fontScale",t.fontScale},{"density",t.density},{"fontFamily",t.fontFamily},{"textBold",t.textBold},{"verboseTooltips",t.verboseTooltips},{"tooltipDelay",t.tooltipDelay}}},
        {"views",{{"quickSendPlayerGuid",t.quickSendPlayerGuid},{"advancedMode",t.advancedMode},{"itemGrid",t.itemGridView},{"itemInternalNames",t.itemInternalNames},{"itemSearchAsYouType",t.itemSearchAsYouType},{"itemPageSize",t.itemPageSize},{"itemGridColumns",t.itemGridColumns},{"itemGridRows",t.itemGridRows},{"itemGridFitRows",t.itemGridFitRows},{"itemShowPlaceholders",t.itemShowPlaceholders},{"itemShowVariants",t.itemShowVariants},{"aiGrid",t.aiGridView},{"itemResultHeight",t.itemResultHeight},{"aiResultHeight",t.aiResultHeight},{"itemCategory",t.itemCategory},{"itemSource",t.itemSource},{"itemBayBrowseRatio",t.itemBayBrowseRatio},{"dockedBayHeight",t.dockedBayHeight},{"itemCartWidth",t.itemCartWidth}}},
        {"cache",{{"iconCacheMB",std::clamp(iconCacheMB,0,16384)},{"loadOrder",HelpyRuntimePreferences::CacheFirst.load()?"cacheFirst":"gameFirst"},{"passiveRefresh",HelpyRuntimePreferences::PassiveRefresh.load()}}},
        {"monitoring",{{"resources",t.resourceDiagnostics},{"gpu",t.gpuResourceDiagnostics},{"ue4ss",t.ue4ssDiagnostics},{"playTimeReminders",t.playTimeReminders},{"startupResourceAlerts",t.startupResourceAlerts},{"cpuThreshold",t.resourceCpuThreshold},{"memoryThreshold",t.resourceMemoryThreshold},{"gpuThreshold",t.resourceGpuThreshold},{"luaMessages",t.ue4ssLogBudget},{"overlapSeconds",t.ue4ssOverlapSeconds}}},
        {"input",{{"mode",t.inputMode},{"glyphs",t.controllerGlyphs},{"shortcut",t.controllerShortcut},{"binding",t.controllerBinding},{"keyboardBinding",t.helpyKeyboardBinding},{"hudBindings",t.hudBindings},{"reserveGuide",t.reserveControllerGuide},{"touchpad",t.controllerTouchpad},{"cursor",t.controllerCursor},{"cursorSpeed",t.controllerCursorSpeed},{"deadZone",t.controllerDeadZone},{"cursorAssist",t.controllerCursorAssist},{"controllerBindings",t.controllerBindings}}},
        {"navigation",{{"collapsed",t.navigationCollapsed},{"pinned",t.navigationPinned}}},
        {"authoring",{{"autoInstallDotNet",t.autoInstallAuthoringDotNet}}},
        {"mods",{{"manageExternalUE4SS",t.ue4ssManageExternal},{"compactView",t.modsCompact}}},
        {"updates",{{"automaticChecks",t.automaticUpdateChecks},{"artwork",t.updateArtwork},{"worldMap",t.updateWorldMap},{"mapFilters",t.updateMapFilters}}},
        {"preview",{{"scaleUsePortrait",t.scaleUsePortrait},{"scaleReferenceIcon",t.scaleReferenceIcon}}},
        {"runtime",{{"timeUnit",t.runtimeTimeUnit},{"helpyFpsLimit",t.helpyFpsLimit},{"showFps",t.showFps},{"fpsRefreshMs",t.fpsRefreshMs},{"showGameFps",t.showGameFps},{"showCoordinates",t.showCoordinates},{"showStartupProgress",t.showStartupProgress},{"webBrowser",t.webBrowser},{"browserAdBlock",t.browserAdBlock},{"fpsHotkey",t.fpsHotkey},{"fpsControllerBinding",t.fpsControllerBinding},{"gameOverlay",t.gameOverlay},{"nativeOverlay",t.nativeOverlay},{"overlayOpacity",t.overlayOpacity},{"overlaySize",t.overlaySize},{"overlayUiScale",t.overlayUiScale}}},
        {"background",{{"file",t.backgroundFile},{"strength",t.backgroundStrength}}},
        {"splash",{{"gameLogo",t.splashGameLogo},{"runtimeLogo",t.splashRuntimeLogo},{"rotateBackgrounds",t.splashBackgrounds},{"logoSeconds",t.splashLogoSeconds}}},
        {"liveLog",{{"colorRules",LiveLog::WriteColors(t.logColors)}}},
        {"notifications",{{"enabled",t.diagnosticToastsEnabled},{"achievements",t.achievementPopups},{"achievementSound",t.achievementSound},{"visibleLimit",t.diagnosticToastLimit},{"durationSeconds",t.diagnosticToastDuration},{"registryActivity",t.diagnosticRegistryActivity}}},
        {"diagnosticHistory",{{"ageDays",t.diagnosticHistoryDays},{"maxSessions",t.diagnosticHistorySessions},{"maxStorageMB",t.diagnosticHistoryMB}}},
        {"diagnosticPresentation",{{"splitRatio",t.diagnosticSplitRatio},{"developerMode",t.diagnosticDeveloperMode}}},
        {"colors",{
            {"window",ColorJson(t.window)},{"panel",ColorJson(t.panel)},{"panelAlt",ColorJson(t.panelAlt)},
            {"navigation",ColorJson(t.navigation)},{"navigationHover",ColorJson(t.navigationHover)},{"navigationActive",ColorJson(t.navigationActive)},
            {"accent",ColorJson(t.accent)},{"accentHover",ColorJson(t.accentHover)},{"accentActive",ColorJson(t.accentActive)},{"onAccent",ColorJson(t.onAccent)},
            {"text",ColorJson(t.text)},{"textDisabled",ColorJson(t.textDisabled)},
            {"control",ColorJson(t.control)},{"controlHover",ColorJson(t.controlHover)},{"controlActive",ColorJson(t.controlActive)},
            {"button",ColorJson(t.button)},{"buttonHover",ColorJson(t.buttonHover)},{"buttonActive",ColorJson(t.buttonActive)},
            {"selection",ColorJson(t.selection)},{"border",ColorJson(t.border)},{"separator",ColorJson(t.separator)},
            {"scrollbarTrack",ColorJson(t.scrollbarTrack)},{"scrollbar",ColorJson(t.scrollbar)},{"scrollbarHover",ColorJson(t.scrollbarHover)},{"scrollbarActive",ColorJson(t.scrollbarActive)},
            {"icon",ColorJson(t.icon)},{"success",ColorJson(t.success)},{"warning",ColorJson(t.warning)},{"error",ColorJson(t.error)},{"info",ColorJson(t.info)},{"scrollFade",ColorJson(t.scrollFade)}
        }},
        {"layout",{
            {"frameRounding",t.frameRounding},{"childRounding",t.childRounding},{"scrollbarSize",t.scrollbarSize},
            {"framePadding",{t.framePaddingX,t.framePaddingY}},{"itemSpacing",{t.itemSpacingX,t.itemSpacingY}},
            {"sectionSpacing",t.sectionSpacing},{"scrollFadeHeight",t.scrollFadeHeight},{"navigationWidth",t.navigationWidth},
            {"navigationMinWidth",t.navigationMinWidth},{"navigationMaxWidth",t.navigationMaxWidth},{"contentGutter",t.contentGutter},{"contentPaddingX",t.contentPaddingX},{"contentPaddingY",t.contentPaddingY},
            {"splitterWidth",t.splitterWidth},{"minWindowWidth",t.minWindowWidth},{"minWindowHeight",t.minWindowHeight},
            {"resultListHeight",t.resultListHeight},{"listIconSize",t.listIconSize},{"gridIconSize",t.gridIconSize},
            {"gridCardHeight",t.gridCardHeight},{"gridMinCardWidth",t.gridMinCardWidth},{"navigationItemHeight",t.navigationItemHeight},{"navigationIconSize",t.navigationIconSize},{"loadingSpinnerRadius",t.loadingSpinnerRadius},{"loadingSpinnerThickness",t.loadingSpinnerThickness},{"overscanRows",t.overscanRows}
        }}
    };
}
inline nlohmann::json DefaultDocument(){auto doc=DocumentFrom(Theme{},200);doc["cache"]["loadOrder"]="cacheFirst";doc["cache"]["passiveRefresh"]=true;return doc;}
inline void UseSyncColors(){
    const auto source=DocumentFrom(Theme{},200).at("colors");
#define SYNC_COLOR(name) Current.name=ReadColor(source,#name,Current.name)
    SYNC_COLOR(window);SYNC_COLOR(panel);SYNC_COLOR(panelAlt);SYNC_COLOR(navigation);SYNC_COLOR(navigationHover);SYNC_COLOR(navigationActive);
    SYNC_COLOR(accent);SYNC_COLOR(accentHover);SYNC_COLOR(accentActive);SYNC_COLOR(onAccent);SYNC_COLOR(text);SYNC_COLOR(textDisabled);
    SYNC_COLOR(control);SYNC_COLOR(controlHover);SYNC_COLOR(controlActive);SYNC_COLOR(button);SYNC_COLOR(buttonHover);SYNC_COLOR(buttonActive);
    SYNC_COLOR(selection);SYNC_COLOR(border);SYNC_COLOR(separator);SYNC_COLOR(scrollbarTrack);SYNC_COLOR(scrollbar);SYNC_COLOR(scrollbarHover);SYNC_COLOR(scrollbarActive);SYNC_COLOR(icon);SYNC_COLOR(scrollFade);
#undef SYNC_COLOR
}
inline void RequestReload(){ForceReload=true;}
inline void SaveCurrent() {
    const auto file=FilePath();
    try {
        ConfigFiles::Write(file,"// RSMK ImGui skin. Settings UI and this file share the same live values.\n// Set cache.iconCacheMB to 0 for session-only live icon caching.\n"+DocumentFrom(Current,HelpyRuntimePreferences::IconCacheLimitMB.load()).dump(2)+"\n");
        std::error_code ec;const auto stamp=std::filesystem::last_write_time(file,ec);if(!ec){Stamp=stamp;HaveStamp=true;}Loaded=true;Status="Saved "+file.string();
    } catch(const std::exception& e) {Status=std::string("[RS-CFG-003] Theme save failed: ")+e.what();}
}
inline void ResetDefaults() {Current=Theme{};HelpyRuntimePreferences::CacheFirst=true;HelpyRuntimePreferences::PassiveRefresh=true;HelpyRuntimePreferences::CollapseVariants=true;HelpyRuntimePreferences::IconCacheLimitMB.store(200);SaveCurrent();}
inline void WriteDefault(const std::filesystem::path& file) {
    ConfigFiles::Write(file,"// RSMK ImGui skin. Edit while Dragonwilds is running.\n// Searches execute on Enter; style saves auto-reload. Quick settings can reload the theme.\n"+DefaultDocument().dump(2)+"\n");
}
inline void Reload(bool createIfMissing=true) {
    const auto file=FilePath();
    try {
        if(!std::filesystem::is_regular_file(file)){
            if(!createIfMissing)throw std::runtime_error("ui.jsonc does not exist");
            if(UseUserAppData&&std::filesystem::is_regular_file(RootThemePath())){
                std::filesystem::create_directories(file.parent_path());
                std::filesystem::copy_file(RootThemePath(),file,std::filesystem::copy_options::skip_existing);
            }else WriteDefault(file);
        }
        const auto doc=nlohmann::json::parse(ConfigFiles::Read(file),nullptr,true,true);Theme next{};next.autoReload=doc.value("autoReload",true);const int version=doc.value("version",0);
        next.windowOpacity=ReadFloat(doc,"windowOpacity",next.windowOpacity,0.60f,1.0f);
        const auto display=doc.value("display",nlohmann::json::object());
        const auto navigation=doc.value("navigation",nlohmann::json::object());next.navigationCollapsed=navigation.value("collapsed",false);next.navigationPinned=navigation.value("pinned",false);
        const auto mods=doc.value("mods",nlohmann::json::object());next.ue4ssManageExternal=mods.value("manageExternalUE4SS",false);next.modsCompact=mods.value("compactView",mods.value("compactUE4SS",false));
        const auto monitoring=doc.value("monitoring",nlohmann::json::object());
        next.resourceDiagnostics=monitoring.value("resources",true);next.gpuResourceDiagnostics=monitoring.value("gpu",true);next.ue4ssDiagnostics=monitoring.value("ue4ss",true);next.playTimeReminders=monitoring.value("playTimeReminders",true);
        next.startupResourceAlerts=monitoring.value("startupResourceAlerts",false);
        next.resourceCpuThreshold=ReadInt(monitoring,"cpuThreshold",90,10,100);next.resourceMemoryThreshold=ReadInt(monitoring,"memoryThreshold",90,50,100);next.resourceGpuThreshold=ReadInt(monitoring,"gpuThreshold",98,10,100);next.ue4ssLogBudget=ReadInt(monitoring,"luaMessages",100,10,5000);next.ue4ssOverlapSeconds=ReadInt(monitoring,"overlapSeconds",5,1,30);
        const auto cache=doc.value("cache",nlohmann::json::object());const auto browse=HelpyBrowsePolicy::Read(cache);
        const int cacheLimit=ReadInt(cache,"iconCacheMB",200,0,16384);
        next.automaticUpdateChecks=doc.value("updates",nlohmann::json::object()).value("automaticChecks",true);
        next.updateArtwork=doc.value("updates",nlohmann::json::object()).value("artwork",true);
        next.updateWorldMap=doc.value("updates",nlohmann::json::object()).value("worldMap",true);
        next.updateMapFilters=doc.value("updates",nlohmann::json::object()).value("mapFilters",true);
        const auto notifications=doc.value("notifications",nlohmann::json::object());
        next.diagnosticToastsEnabled=notifications.value("enabled",true);next.achievementPopups=notifications.value("achievements",true);next.achievementSound=notifications.value("achievementSound",true);
        next.diagnosticRegistryActivity=notifications.value("registryActivity",false);
        next.diagnosticToastLimit=ReadInt(notifications,"visibleLimit",4,1,10);
        next.diagnosticToastDuration=ReadInt(notifications,"durationSeconds",6,2,15);
        const auto history=doc.value("diagnosticHistory",nlohmann::json::object());
        next.diagnosticHistoryDays=ReadInt(history,"ageDays",14,1,365);
        next.diagnosticHistorySessions=ReadInt(history,"maxSessions",10,1,100);
        next.diagnosticHistoryMB=ReadInt(history,"maxStorageMB",20,5,500);
        const auto presentation=doc.value("diagnosticPresentation",nlohmann::json::object());
        next.diagnosticSplitRatio=ReadFloat(presentation,"splitRatio",.40f,.25f,.75f);
        next.diagnosticDeveloperMode=presentation.value("developerMode",false);
        try{next.logColors=LiveLog::ReadColors(doc.value("liveLog",nlohmann::json::object()).value("colorRules",nlohmann::json::array()));}catch(...){next.logColors.clear();}
        next.glass=display.value("glass",true);next.dpiAware=display.value("dpiAware",true);next.userScale=ReadFloat(display,"userScale",1.18f,0.60f,2.50f);
        next.fontScale=ReadFloat(display,"fontScale",1.34f,0.70f,1.75f);next.density=ReadFloat(display,"density",1.14f,0.65f,1.50f);try{next.fontFamily=display.value("fontFamily",std::string("Segoe UI"));}catch(...){next.fontFamily="Segoe UI";}next.textBold=display.value("textBold",false);next.verboseTooltips=display.value("verboseTooltips",false);next.tooltipDelay=ReadFloat(display,"tooltipDelay",next.tooltipDelay,0.0f,2.0f);
        const auto workspaces=doc.value("workspaces",nlohmann::json::object());next.workspaces={workspaces.value("authoring",false),workspaces.value("tools",false),workspaces.value("liveLog",false),workspaces.value("saveEditor",false),workspaces.value("serverTools",false),workspaces.value("journal",true),false,workspaces.value("clone",false),workspaces.value("recipes",false)};
        const auto preview=doc.value("preview",nlohmann::json::object());next.scaleUsePortrait=preview.value("scaleUsePortrait",true);next.scaleReferenceIcon=preview.value("scaleReferenceIcon",std::string{});
        const auto views=doc.value("views",nlohmann::json::object());next.advancedMode=views.value("advancedMode",false);next.itemGridView=views.value("itemGrid",true);next.itemInternalNames=views.value("itemInternalNames",false);next.itemSearchAsYouType=views.value("itemSearchAsYouType",true);next.aiGridView=views.value("aiGrid",false);next.itemResultHeight=ReadFloat(views,"itemResultHeight",320.0f,180.0f,900.0f);next.aiResultHeight=ReadFloat(views,"aiResultHeight",320.0f,180.0f,900.0f);try{const auto value=views.value("itemCategory",std::string("All"));if(value=="All"||value=="Weapons"||value=="Armor"||value=="Consumables"||value=="Ammo"||value=="Resources"||value=="Tools"||value=="Building"||value=="Quest"||value=="Misc")next.itemCategory=value;}catch(...){}
        try{const auto value=views.value("itemSource",std::string("all"));const auto kind=ItemSource::Decode(value);if(value==ItemSource::Token(kind)||(ContentSource::Valid(value)&&value==HelpyCacheSources::Lower(value)))next.itemSource=value;}catch(...){}
        next.itemBayBrowseRatio=ReadFloat(views,"itemBayBrowseRatio",0.74f,0.25f,0.90f);
        next.dockedBayHeight=ReadFloat(views,"dockedBayHeight",280.0f,160.0f,900.0f);
        next.itemCartWidth=ReadFloat(views,"itemCartWidth",270.0f,210.0f,500.0f);
        next.itemGridColumns=ReadInt(views,"itemGridColumns",ItemBayLayout::DefaultColumns,1,ItemBayLayout::MaxColumns);
        next.itemPageSize=ReadInt(views,"itemPageSize",ItemPaging::DefaultSize,1,ItemPaging::MaximumSize);next.quickSendPlayerGuid=views.value("quickSendPlayerGuid",std::string{});if(next.quickSendPlayerGuid.size()>128)next.quickSendPlayerGuid.clear();
        next.itemGridRows=ReadInt(views,"itemGridRows",ItemBayLayout::DefaultRows,1,ItemBayLayout::MaxRows);
        next.itemGridFitRows=views.value("itemGridFitRows",true);
        next.itemShowPlaceholders=views.value("itemShowPlaceholders",false);
        next.itemShowVariants=views.value("itemShowVariants",false);HelpyRuntimePreferences::CollapseVariants=!next.itemShowVariants;
        next.runtimeTimeUnit=ReadInt(doc.value("runtime",nlohmann::json::object()),"timeUnit",0,0,3);
        const auto runtime=doc.value("runtime",nlohmann::json::object());
        next.helpyFpsLimit=ReadInt(runtime,"helpyFpsLimit",60,15,144);
        next.fpsRefreshMs=ReadInt(runtime,"fpsRefreshMs",1000,500,2000);
        next.showFps=runtime.value("showFps",false);
        next.showGameFps=runtime.value("showGameFps",false);
        next.showCoordinates=runtime.value("showCoordinates",false);
        next.showStartupProgress=runtime.value("showStartupProgress",true);
        next.webBrowser=runtime.value("webBrowser",false);next.browserAdBlock=runtime.value("browserAdBlock",false);
        next.gameOverlay=runtime.value("gameOverlay",true);
        next.nativeOverlay=runtime.value("nativeOverlay",true);
        const auto input=doc.value("input",nlohmann::json::object());next.inputMode=ReadInt(input,"mode",0,0,2);next.controllerGlyphs=ReadInt(input,"glyphs",0,0,4);next.controllerShortcut=ReadInt(input,"shortcut",1,0,2);
        next.hudBindings=input.value("hudBindings",nlohmann::json::object());if(!next.hudBindings.is_object()||next.hudBindings.size()>256)throw std::runtime_error("Invalid HUD bindings.");
        for(auto& [id,binding]:next.hudBindings.items()){if(id.empty()||id.size()>256)throw std::runtime_error("Invalid HUD binding identity.");binding={{"Keyboard",InputBindings::Text(InputBindings::Parse(binding.value("Keyboard",std::string("None"))))},{"Controller",InputBindings::PadText(InputBindings::ParsePad(binding.value("Controller",std::string("None"))))}};}
        next.helpyKeyboardBinding=input.value("keyboardBinding",std::string{});if(!next.helpyKeyboardBinding.empty())try{next.helpyKeyboardBinding=InputBindings::Text(InputBindings::Parse(next.helpyKeyboardBinding));}catch(const std::exception&){next.helpyKeyboardBinding.clear();}
        next.controllerBinding=input.value("binding",std::string{});if(!next.controllerBinding.empty())try{next.controllerBinding=InputBindings::PadText(InputBindings::ParsePad(next.controllerBinding));}catch(const std::exception&){next.controllerBinding.clear();}next.controllerBindings=HelpyControllerBindings::Validate(input.value("controllerBindings",nlohmann::json::object()));next.reserveControllerGuide=input.value("reserveGuide",true);next.controllerTouchpad=input.value("touchpad",true);next.controllerCursor=input.value("cursor",true);next.controllerCursorSpeed=ReadFloat(input,"cursorSpeed",900.f,200.f,1800.f);next.controllerDeadZone=ReadFloat(input,"deadZone",.27f,.08f,.5f);next.controllerCursorAssist=input.value("cursorAssist",true);
        next.autoInstallAuthoringDotNet=doc.value("authoring",nlohmann::json::object()).value("autoInstallDotNet",true);
        next.overlayOpacity=ReadFloat(runtime,"overlayOpacity",.88f,.60f,1.f);
        next.overlaySize=ReadFloat(runtime,"overlaySize",.9f,.45f,.98f);
        next.overlayUiScale=ReadFloat(runtime,"overlayUiScale",1.f,.65f,1.5f);
        next.fpsHotkey=runtime.value("fpsHotkey",std::string("F10"));
        try{next.fpsHotkey=InputBindings::Text(InputBindings::Parse(next.fpsHotkey));}catch(const std::exception&){next.fpsHotkey="F10";}
        next.fpsControllerBinding=runtime.value("fpsControllerBinding",std::string("None"));try{next.fpsControllerBinding=InputBindings::PadText(InputBindings::ParsePad(next.fpsControllerBinding));}catch(const std::exception&){next.fpsControllerBinding="None";}
        const auto splash=doc.value("splash",nlohmann::json::object());
        next.splashGameLogo=splash.value("gameLogo",true);
        next.splashRuntimeLogo=splash.value("runtimeLogo",true);
        next.splashBackgrounds=splash.value("rotateBackgrounds",true);
        next.splashLogoSeconds=ReadFloat(splash,"logoSeconds",8.f,2.f,30.f);
        const auto background=doc.value("background",nlohmann::json::object());
        next.backgroundFile=background.value("file",std::string{});if(!BackgroundPolicy::Filename(next.backgroundFile))next.backgroundFile.clear();
        next.backgroundStrength=ReadFloat(background,"strength",.12f,0,.3f);
        if(version<4){if(std::abs(next.userScale-1.10f)<0.001f)next.userScale=1.18f;if(std::abs(next.fontScale-1.04f)<0.001f)next.fontScale=1.18f;if(std::abs(next.density-1.06f)<0.001f)next.density=1.14f;}
        if(version<5&&std::abs(next.fontScale-1.14f)<0.001f)next.fontScale=1.18f;
        if(version<6&&std::abs(next.fontScale-1.18f)<0.001f)next.fontScale=1.34f;
        auto c=doc.value("colors",nlohmann::json::object());
        if(version<18){
            const auto legacy=LegacyDefaultDocument().at("colors");bool unchanged=c.size()==legacy.size();
            for(const auto& [key,value]:legacy.items()){
                if(!unchanged)break;const auto old=ReadColor(legacy,key.c_str(),{}),saved=ReadColor(c,key.c_str(),{});
                unchanged=std::abs(old.x-saved.x)<0.0001f&&std::abs(old.y-saved.y)<0.0001f&&std::abs(old.z-saved.z)<0.0001f&&std::abs(old.w-saved.w)<0.0001f;
            }
            if(unchanged)c=DefaultDocument().at("colors");
        }
        if(version<20)c=DefaultDocument().at("colors");
#define HCOL(name) next.name=ReadColor(c,#name,next.name)
        HCOL(window);HCOL(panel);HCOL(panelAlt);HCOL(navigation);HCOL(navigationHover);HCOL(navigationActive);HCOL(accent);HCOL(accentHover);HCOL(accentActive);HCOL(onAccent);HCOL(text);HCOL(textDisabled);
        HCOL(control);HCOL(controlHover);HCOL(controlActive);HCOL(button);HCOL(buttonHover);HCOL(buttonActive);HCOL(selection);HCOL(border);HCOL(separator);HCOL(scrollbarTrack);HCOL(scrollbar);
        HCOL(scrollbarHover);HCOL(scrollbarActive);HCOL(icon);HCOL(success);HCOL(warning);HCOL(error);HCOL(info);HCOL(scrollFade);
#undef HCOL
        const auto l=doc.value("layout",nlohmann::json::object());
        next.frameRounding=ReadFloat(l,"frameRounding",next.frameRounding,0.0f,20.0f);next.childRounding=ReadFloat(l,"childRounding",next.childRounding,0.0f,20.0f);
        next.scrollbarSize=ReadFloat(l,"scrollbarSize",next.scrollbarSize,6.0f,28.0f);next.sectionSpacing=ReadFloat(l,"sectionSpacing",next.sectionSpacing,0.0f,40.0f);
        next.scrollFadeHeight=ReadFloat(l,"scrollFadeHeight",next.scrollFadeHeight,0.0f,64.0f);next.navigationWidth=ReadFloat(l,"navigationWidth",next.navigationWidth,112.0f,360.0f);if(version<4&&std::abs(next.navigationWidth-164.0f)<0.001f)next.navigationWidth=184.0f;
        next.navigationMinWidth=ReadFloat(l,"navigationMinWidth",next.navigationMinWidth,96.0f,280.0f);next.navigationMaxWidth=ReadFloat(l,"navigationMaxWidth",next.navigationMaxWidth,next.navigationMinWidth,480.0f);
        next.contentGutter=ReadFloat(l,"contentGutter",next.contentGutter,0.0f,40.0f);next.contentPaddingX=ReadFloat(l,"contentPaddingX",next.contentPaddingX,0.0f,40.0f);next.contentPaddingY=ReadFloat(l,"contentPaddingY",next.contentPaddingY,0.0f,24.0f);if(version<12&&std::abs(next.contentPaddingX-18.0f)<0.001f)next.contentPaddingX=10.0f;if(version<12&&std::abs(next.contentPaddingY-8.0f)<0.001f)next.contentPaddingY=6.0f;next.splitterWidth=ReadFloat(l,"splitterWidth",next.splitterWidth,3.0f,16.0f);
        next.minWindowWidth=ReadFloat(l,"minWindowWidth",next.minWindowWidth,560.0f,1600.0f);next.minWindowHeight=ReadFloat(l,"minWindowHeight",next.minWindowHeight,420.0f,1200.0f);next.resultListHeight=ReadFloat(l,"resultListHeight",next.resultListHeight,180.0f,900.0f);next.listIconSize=ReadFloat(l,"listIconSize",next.listIconSize,16.0f,96.0f);next.gridIconSize=ReadFloat(l,"gridIconSize",next.gridIconSize,28.0f,160.0f);next.gridCardHeight=ReadFloat(l,"gridCardHeight",next.gridCardHeight,72.0f,260.0f);next.gridMinCardWidth=ReadFloat(l,"gridMinCardWidth",next.gridMinCardWidth,92.0f,320.0f);next.navigationItemHeight=ReadFloat(l,"navigationItemHeight",next.navigationItemHeight,24.0f,72.0f);next.navigationIconSize=ReadFloat(l,"navigationIconSize",next.navigationIconSize,10.0f,40.0f);next.loadingSpinnerRadius=ReadFloat(l,"loadingSpinnerRadius",next.loadingSpinnerRadius,6.0f,40.0f);next.loadingSpinnerThickness=ReadFloat(l,"loadingSpinnerThickness",next.loadingSpinnerThickness,1.0f,8.0f);next.overscanRows=ReadInt(l,"overscanRows",next.overscanRows,0,16);
        ReadPair(l,"framePadding",next.framePaddingX,next.framePaddingY,0.0f,24.0f);ReadPair(l,"itemSpacing",next.itemSpacingX,next.itemSpacingY,0.0f,30.0f);
        HelpyRuntimePreferences::CacheFirst=browse.CacheFirst;HelpyRuntimePreferences::PassiveRefresh=browse.PassiveRefresh;HelpyRuntimePreferences::IconCacheLimitMB=cacheLimit;
        Current=next;Stamp=std::filesystem::last_write_time(file);HaveStamp=true;Loaded=true;Status="Loaded "+file.string();
        if(version<20){std::filesystem::copy_file(file,file.parent_path()/"ui-before-gold.jsonc",std::filesystem::copy_options::skip_existing);SaveCurrent();}
    } catch(const std::exception& e) {
        std::error_code ec;const auto stamp=std::filesystem::last_write_time(file,ec);if(!ec){Stamp=stamp;HaveStamp=true;}
        Status=std::string("Theme reload failed; keeping last valid skin: ")+e.what();
    }
}
inline void Poll() {
    const bool forced=ForceReload.exchange(false);const auto now=std::chrono::steady_clock::now();
    if(!forced&&now<NextPoll)return;NextPoll=now+std::chrono::seconds(1);
    if(!Loaded){Reload(true);return;}if(!forced&&!Current.autoReload)return;
    const auto file=FilePath();std::error_code ec;const auto stamp=std::filesystem::last_write_time(file,ec);
    if(forced||ec||!HaveStamp||stamp!=Stamp)Reload(true);
}

// Glass colours derived from the theme: panels are the window colour lifted toward the text colour and partly
// transparent, so a picture background shows through; outlines and separators become faint hairlines.
struct GlassColors {ImVec4 Panel,Popup,Control,Button,Border,Separator;};
inline ImVec4 Mix(const ImVec4& a,const ImVec4& b,float t,float alpha){return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t,alpha};}
inline GlassColors Glass(const Theme& t){
    // Popups keep the theme's own opacity so menus stay readable over anything.
    return {Mix(t.panel,t.text,.045f,.58f),Mix(t.panelAlt,t.text,.05f,t.panelAlt.w),Mix(t.control,t.text,.06f,.62f),Mix(t.button,t.text,.07f,.66f),
        ImVec4(t.text.x,t.text.y,t.text.z,.07f),ImVec4(t.text.x,t.text.y,t.text.z,.10f)};
}
struct Scope {
    int colors=0,vars=0;
    explicit Scope(const Theme& t) {
        const auto pc=[&](ImGuiCol col,const ImVec4& v){ImGui::PushStyleColor(col,v);++colors;};
        const auto pv=[&](ImGuiStyleVar var,float v){ImGui::PushStyleVar(var,v);++vars;};
        const auto pv2=[&](ImGuiStyleVar var,float x,float y){ImGui::PushStyleVar(var,ImVec2(x,y));++vars;};
        const auto glass=Glass(t);
        pc(ImGuiCol_Text,t.text);pc(ImGuiCol_TextDisabled,t.textDisabled);pc(ImGuiCol_WindowBg,t.window);
        pc(ImGuiCol_ChildBg,PictureBackingActive?ImVec4(t.panel.x,t.panel.y,t.panel.z,0.f):t.glass?glass.Panel:t.panel);pc(ImGuiCol_PopupBg,t.glass?glass.Popup:t.panelAlt);
        pc(ImGuiCol_TitleBg,t.navigation);pc(ImGuiCol_TitleBgActive,t.navigationActive);pc(ImGuiCol_TitleBgCollapsed,t.navigation);
        pc(ImGuiCol_ModalWindowDimBg,ImVec4(0,0,0,0.68f));
        pc(ImGuiCol_Border,t.glass?glass.Border:t.border);pc(ImGuiCol_FrameBg,t.glass?glass.Control:t.control);pc(ImGuiCol_FrameBgHovered,t.controlHover);pc(ImGuiCol_FrameBgActive,t.controlActive);
        pc(ImGuiCol_Button,t.glass?glass.Button:t.button);pc(ImGuiCol_ButtonHovered,t.buttonHover);pc(ImGuiCol_ButtonActive,t.buttonActive);
        pc(ImGuiCol_Header,t.control);pc(ImGuiCol_HeaderHovered,t.controlHover);pc(ImGuiCol_HeaderActive,t.controlActive);
        pc(ImGuiCol_CheckMark,t.accentHover);pc(ImGuiCol_SliderGrab,t.accent);pc(ImGuiCol_SliderGrabActive,t.accentHover);
        pc(ImGuiCol_NavCursor,t.accentHover);
        pc(ImGuiCol_TextLink,t.accentHover);pc(ImGuiCol_PlotHistogram,t.accent);pc(ImGuiCol_PlotHistogramHovered,t.accentHover);
        pc(ImGuiCol_ResizeGrip,t.border);pc(ImGuiCol_ResizeGripHovered,t.accent);pc(ImGuiCol_ResizeGripActive,t.accentHover);
        pc(ImGuiCol_DragDropTarget,t.accentHover);pc(ImGuiCol_NavCursor,t.accent);
        pc(ImGuiCol_ScrollbarBg,t.scrollbarTrack);pc(ImGuiCol_ScrollbarGrab,t.scrollbar);pc(ImGuiCol_ScrollbarGrabHovered,t.scrollbarHover);pc(ImGuiCol_ScrollbarGrabActive,t.scrollbarActive);
        pc(ImGuiCol_Separator,t.glass?glass.Separator:t.separator);pc(ImGuiCol_TextSelectedBg,t.selection);
        pc(ImGuiCol_Tab,t.control);pc(ImGuiCol_TabHovered,t.controlHover);pc(ImGuiCol_TabSelected,t.selection);pc(ImGuiCol_TabSelectedOverline,t.accent);
        pc(ImGuiCol_TabDimmed,t.navigation);pc(ImGuiCol_TabDimmedSelected,t.selection);pc(ImGuiCol_TabDimmedSelectedOverline,t.accent);
        pv2(ImGuiStyleVar_FramePadding,t.X(t.framePaddingX),t.Y(t.framePaddingY));pv2(ImGuiStyleVar_ItemSpacing,t.X(t.itemSpacingX),t.Y(t.itemSpacingY));
        const float frameRounding=t.glass?std::max(t.frameRounding,8.f):t.frameRounding,childRounding=t.glass?std::max(t.childRounding,12.f):t.childRounding;
        pv(ImGuiStyleVar_FrameRounding,t.X(frameRounding));pv(ImGuiStyleVar_ChildRounding,t.X(childRounding));pv(ImGuiStyleVar_ScrollbarSize,t.X(t.scrollbarSize));
        pv(ImGuiStyleVar_ScrollbarRounding,t.X(frameRounding));pv(ImGuiStyleVar_GrabRounding,t.X(frameRounding));
        pv(ImGuiStyleVar_PopupRounding,t.X(t.glass?childRounding:0.f));pv(ImGuiStyleVar_TabRounding,t.X(frameRounding));
        pv(ImGuiStyleVar_FrameBorderSize,t.glass?0.f:1.0f);pv(ImGuiStyleVar_ChildBorderSize,t.glass?0.f:1.0f);
        pv(ImGuiStyleVar_PopupBorderSize,t.glass?0.f:1.0f);pv(ImGuiStyleVar_WindowBorderSize,t.glass?0.f:1.0f);pv(ImGuiStyleVar_TabBorderSize,0.f);
        pv(ImGuiStyleVar_SeparatorTextBorderSize,t.glass?1.f:3.f);
    }
    ~Scope(){if(vars)ImGui::PopStyleVar(vars);if(colors)ImGui::PopStyleColor(colors);}
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
};

inline bool TooltipReady(std::string_view key,bool hovered) {
    static std::string activeKey;static double hoverStart=0.0;
    if(!hovered){if(activeKey==key)activeKey.clear();return false;}
    if(activeKey!=key){activeKey.assign(key.data(),key.size());hoverStart=ImGui::GetTime();return Current.tooltipDelay<=0.0f;}
    return (ImGui::GetTime()-hoverStart)>=static_cast<double>(Current.tooltipDelay);
}

inline bool SearchIconButton(const char* id,float logicalSize=0.0f) {
    const auto& t=Current;const float side=logicalSize>0.0f?t.Y(logicalSize):ImGui::GetFrameHeight();
    ImGui::PushID(id);const bool clicked=ImGui::InvisibleButton("##search",ImVec2(side,side),ImGuiButtonFlags_EnableNav);
    const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();auto* draw=ImGui::GetWindowDrawList();
    const ImU32 bg=ImGui::GetColorU32(ImGui::IsItemActive()?t.buttonActive:ImGui::IsItemHovered()?t.buttonHover:t.button);
    draw->AddRectFilled(a,b,bg,t.X(t.frameRounding));
    const float r=side*0.20f;const ImVec2 c(a.x+side*0.45f,a.y+side*0.43f);const ImU32 fg=ImGui::GetColorU32(t.text);const float w=std::max(1.0f,t.X(1.5f));
    draw->AddCircle(c,r,fg,16,w);draw->AddLine(ImVec2(c.x+r*0.72f,c.y+r*0.72f),ImVec2(a.x+side*0.76f,a.y+side*0.76f),fg,w);
    ImGui::PopID();return clicked;
}

// Glass cards: a rounded, slightly raised translucent group with a title and a short description.
// CardColumns picks how many fit side by side, so a row of cards reflows to a stack in narrow windows.
inline int CardColumns(float minWidth,int count){
    const float width=ImGui::GetContentRegionAvail().x,spacing=ImGui::GetStyle().ItemSpacing.x;
    return std::clamp(int((width+spacing)/(Current.X(minWidth)+spacing)),1,std::max(1,count));
}
inline bool BeginCard(const char* id,const char* title,const char* detail=nullptr){
    const auto& t=Current;auto background=t.glass?Glass(t).Panel:t.panelAlt;if(t.glass)background.w=std::min(1.f,background.w+.14f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{t.X(14),t.Y(12)});ImGui::PushStyleColor(ImGuiCol_ChildBg,background);
    const bool open=ImGui::BeginChild(id,{0,0},ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysUseWindowPadding|ImGuiChildFlags_NavFlattened|(t.glass?0:ImGuiChildFlags_Borders));
    ImGui::PopStyleColor();ImGui::PopStyleVar();
    if(title&&*title){ImGui::PushStyleColor(ImGuiCol_Text,t.accentHover);ImGui::TextUnformatted(title);ImGui::PopStyleColor();}
    if(detail&&*detail){ImGui::PushStyleColor(ImGuiCol_Text,t.textDisabled);ImGui::TextWrapped("%s",detail);ImGui::PopStyleColor();}
    if((title&&*title)||(detail&&*detail))ImGui::Dummy({0,t.Y(2)});
    return open;
}
inline void EndCard(){ImGui::EndChild();}
// A row of cards laid out by CardColumns; call NextCard() before each card.
inline bool BeginCardRow(const char* id,float minWidth,int count){
    const int columns=CardColumns(minWidth,count);
    return ImGui::BeginTable(id,columns,ImGuiTableFlags_SizingStretchSame|ImGuiTableFlags_NoSavedSettings,{0,0});
}
inline void NextCard(){ImGui::TableNextColumn();}
inline void EndCardRow(){ImGui::EndTable();}
inline bool ControllerNavigation=false,EnterNextSection=false;
struct PaneNavigationScope {ImGuiWindow* Source=nullptr;ImGuiNavItemData Saved;bool Section=false;ImGuiWindow* PreviousFocus=nullptr;};
inline std::vector<PaneNavigationScope> PaneNavigationStack;
inline ImGuiContext* PaneNavigationContext=nullptr;inline int PaneNavigationFrame=-1;
inline ImGuiWindow* PaneNavigationSource=nullptr;inline ImGuiNavItemData PaneNavigationBest;
inline bool Nearer(const ImGuiNavItemData& a,const ImGuiNavItemData& b){return a.ID&&(!b.ID||a.DistBox<b.DistBox||(a.DistBox==b.DistBox&&a.DistCenter<b.DistCenter));}
inline bool BeginPanel(const char* id,const ImVec2& size=ImVec2(0,0),ImGuiChildFlags childFlags=0,ImGuiWindowFlags windowFlags=0,bool section=false) {
    auto& context=*ImGui::GetCurrentContext();
    if(PaneNavigationContext!=&context||PaneNavigationFrame!=context.FrameCount){PaneNavigationContext=&context;PaneNavigationFrame=context.FrameCount;PaneNavigationStack.clear();PaneNavigationSource=nullptr;PaneNavigationBest.Clear();}
    const bool contained=section&&ControllerNavigation;
    const bool visible=ImGui::BeginChild(id,size,contained?childFlags:childFlags|ImGuiChildFlags_NavFlattened,windowFlags);
    PaneNavigationScope scope;scope.Section=contained;auto* window=ImGui::GetCurrentWindow();
    if(contained&&visible)HelpyControllerPanes::Register(window);
    if(contained&&EnterNextSection){
        EnterNextSection=false;scope.PreviousFocus=context.NavWindow;
        ImGui::FocusWindow(window);ImGui::NavInitWindow(window,false);ImGui::SetNavCursorVisible(true);
    }
    if(context.NavWindow&&window->RootWindowForNav==context.NavWindow->RootWindowForNav&&window!=context.NavWindow&&context.NavMoveScoringItems&&!(context.NavMoveFlags&(ImGuiNavMoveFlags_IsTabbing|ImGuiNavMoveFlags_AlsoScoreVisibleSet))&&ImGui::IsWindowChildOf(window,context.NavWindow,false)){
        scope.Source=context.NavWindow;scope.Saved=context.NavMoveResultOther;context.NavMoveResultOther.Clear();
    }
    PaneNavigationStack.push_back(scope);return visible;
}
inline void EndPanel(){
    auto& context=*ImGui::GetCurrentContext();IM_ASSERT(!PaneNavigationStack.empty());
    const auto scope=PaneNavigationStack.back();PaneNavigationStack.pop_back();
    if(scope.Source){
        const auto candidate=context.NavMoveResultOther;
        if(scope.Source==context.NavWindow&&candidate.ID&&ImGui::IsWindowChildOf(candidate.Window,scope.Source,false)){
            // Retain the best content target before a nearby sidebar can replace the shared score.
            if(PaneNavigationSource!=scope.Source){PaneNavigationSource=scope.Source;PaneNavigationBest.Clear();}
            if(Nearer(candidate,PaneNavigationBest))PaneNavigationBest=candidate;
        }
        if(Nearer(scope.Saved,context.NavMoveResultOther))context.NavMoveResultOther=scope.Saved;
    }
    auto* pane=ImGui::GetCurrentWindow();
    if(scope.PreviousFocus&&context.NavWindow==pane&&!pane->DC.NavLayersActiveMaskNext){
        ImGui::FocusWindow(scope.PreviousFocus,ImGuiFocusRequestFlags_UnlessBelowModal);
        ImGui::SetNavCursorVisible(true);
    }
    if(scope.Section&&context.NavWindow&&context.NavWindow->RootWindowForNav==pane&&context.NavInputSource==ImGuiInputSource_Gamepad){const auto* window=ImGui::GetCurrentWindow();const auto a=window->Pos,b=ImVec2(a.x+window->Size.x,a.y+window->Size.y);HelpyFocusHighlight::Draw(window->DrawList,a,b,ImGui::GetColorU32(Current.accent),Current.X(Current.childRounding),false,Current.X(2));}
    ImGui::EndChild();
}
inline bool BeginScroll(const char* id,const ImVec2& size=ImVec2(0,0),bool border=false,bool section=false) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(Current.X(Current.contentPaddingX),Current.Y(Current.contentPaddingY)));
    return BeginPanel(id,size,border?ImGuiChildFlags_Borders:0,ImGuiWindowFlags_AlwaysVerticalScrollbar|ImGuiWindowFlags_AlwaysUseWindowPadding,section);
}
inline void EndScroll(const Theme& t) {
    const float y=ImGui::GetScrollY(),max=ImGui::GetScrollMaxY(),h=t.Y(t.scrollFadeHeight);
    if(h>0.5f&&max>0.5f) {
        auto* draw=ImGui::GetWindowDrawList();const auto p=ImGui::GetWindowPos();const auto s=ImGui::GetWindowSize();const float right=p.x+s.x-t.X(t.scrollbarSize);
        const ImU32 solid=ImGui::GetColorU32(t.scrollFade),clear=ImGui::GetColorU32(ImVec4(t.scrollFade.x,t.scrollFade.y,t.scrollFade.z,0.0f));
        if(y>1.0f)draw->AddRectFilledMultiColor(p,ImVec2(right,p.y+h),solid,solid,clear,clear);
        if(y<max-1.0f)draw->AddRectFilledMultiColor(ImVec2(p.x,p.y+s.y-h),ImVec2(right,p.y+s.y),clear,clear,solid,solid);
    }
    EndPanel();
    ImGui::PopStyleVar();
}
enum class Icon : unsigned char { Ai, Resource, Item, Lab, Building, Cleanup, Appearance, Info, Map, Authoring, Tools, Settings, LiveLog, Server, Acknowledge, Copy, Export, Bell, Code, Players, Package };
inline void DrawIcon(Icon icon,const ImVec2& c,float size,const ImVec4& tint=Current.icon) {
    auto* d=ImGui::GetWindowDrawList();const ImU32 col=ImGui::GetColorU32(tint);const float r=size*0.5f,w=std::max(1.0f,size*0.09f);
    switch(icon) {
    case Icon::Players:
        d->AddCircle({c.x,c.y-r*.35f},r*.22f,col,12,w);
        d->PathArcTo({c.x,c.y+r*.5f},r*.55f,3.14159265f,6.2831853f,12);d->PathStroke(col,0,w);
        d->AddLine({c.x-r*.55f,c.y+r*.5f},{c.x+r*.55f,c.y+r*.5f},col,w);break;
    case Icon::Package:
        d->AddPolyline(std::array<ImVec2,6>{{{c.x,c.y-r*.65f},{c.x+r*.6f,c.y-r*.3f},{c.x+r*.6f,c.y+r*.35f},{c.x,c.y+r*.7f},{c.x-r*.6f,c.y+r*.35f},{c.x-r*.6f,c.y-r*.3f}}}.data(),6,col,ImDrawFlags_Closed,w);
        d->AddLine({c.x-r*.6f,c.y-r*.3f},{c.x,c.y+r*.05f},col,w);d->AddLine({c.x,c.y+r*.05f},{c.x+r*.6f,c.y-r*.3f},col,w);d->AddLine({c.x,c.y+r*.05f},{c.x,c.y+r*.7f},col,w);break;
    case Icon::Acknowledge:d->AddLine({c.x-r*.45f,c.y},{c.x-r*.1f,c.y+r*.35f},col,w);d->AddLine({c.x-r*.1f,c.y+r*.35f},{c.x+r*.45f,c.y-r*.35f},col,w);break;
    case Icon::Copy:d->AddRect({c.x-r*.4f,c.y-r*.4f},{c.x+r*.2f,c.y+r*.3f},col,0,0,w);d->AddRect({c.x-r*.1f,c.y-r*.2f},{c.x+r*.5f,c.y+r*.5f},col,0,0,w);break;
    case Icon::Export:d->AddRect({c.x-r*.5f,c.y},{c.x+r*.5f,c.y+r*.5f},col,0,0,w);d->AddLine({c.x,c.y+r*.2f},{c.x,c.y-r*.5f},col,w);d->AddLine({c.x-r*.3f,c.y-r*.2f},{c.x,c.y-r*.5f},col,w);d->AddLine({c.x+r*.3f,c.y-r*.2f},{c.x,c.y-r*.5f},col,w);break;
    case Icon::Bell:d->AddCircle({c.x,c.y-r*.1f},r*.5f,col,12,w);d->AddLine({c.x-r*.55f,c.y+r*.4f},{c.x+r*.55f,c.y+r*.4f},col,w);d->AddCircleFilled({c.x,c.y+r*.65f},w,col);break;
    case Icon::Code:d->AddLine({c.x-r*.5f,c.y},{c.x-r*.15f,c.y-r*.35f},col,w);d->AddLine({c.x-r*.5f,c.y},{c.x-r*.15f,c.y+r*.35f},col,w);d->AddLine({c.x+r*.5f,c.y},{c.x+r*.15f,c.y-r*.35f},col,w);d->AddLine({c.x+r*.5f,c.y},{c.x+r*.15f,c.y+r*.35f},col,w);break;
    case Icon::LiveLog:
        d->AddRect(ImVec2(c.x-r*.65f,c.y-r*.6f),ImVec2(c.x+r*.65f,c.y+r*.6f),col,0,0,w);
        d->AddLine(ImVec2(c.x-r*.4f,c.y-r*.25f),ImVec2(c.x-r*.15f,c.y),col,w);d->AddLine(ImVec2(c.x-r*.15f,c.y),ImVec2(c.x-r*.4f,c.y+r*.25f),col,w);
        d->AddLine(ImVec2(c.x,c.y+r*.25f),ImVec2(c.x+r*.4f,c.y+r*.25f),col,w);break;
    case Icon::Server:
        for(int i=0;i<2;++i){const auto y=c.y+r*(i? .15f:-.6f);d->AddRect(ImVec2(c.x-r*.65f,y),ImVec2(c.x+r*.65f,y+r*.5f),col,0,0,w);d->AddCircleFilled(ImVec2(c.x+r*.4f,y+r*.25f),w,col);}break;
    case Icon::Authoring:
        d->AddRect(ImVec2(c.x-r*.55f,c.y-r*.65f),ImVec2(c.x+r*.25f,c.y+r*.6f),col,0,0,w);
        for(int i=0;i<2;++i)d->AddLine(ImVec2(c.x-r*.35f,c.y-r*(.3f-i*.28f)),ImVec2(c.x+r*.02f,c.y-r*(.3f-i*.28f)),col,w);
        d->AddQuad(ImVec2(c.x-r*.08f,c.y+r*.48f),ImVec2(c.x+r*.43f,c.y-r*.35f),ImVec2(c.x+r*.63f,c.y-r*.22f),ImVec2(c.x+r*.12f,c.y+r*.58f),col,w);break;
    case Icon::Tools:
        d->AddLine(ImVec2(c.x-r*.48f,c.y+r*.52f),ImVec2(c.x+r*.18f,c.y-r*.15f),col,w*1.8f);
        d->AddPolyline(std::array<ImVec2,6>{ImVec2(c.x+r*.05f,c.y-r*.5f),ImVec2(c.x-r*.04f,c.y-r*.12f),ImVec2(c.x+r*.2f,c.y+r*.08f),ImVec2(c.x+r*.55f,c.y-r*.04f),ImVec2(c.x+r*.65f,c.y-r*.4f),ImVec2(c.x+r*.33f,c.y-r*.18f)}.data(),6,col,0,w);break;
    case Icon::Settings:
        for(int i=0;i<3;++i){const float x=c.x+r*(i-1)*.5f,y=c.y+r*(i==1?-.22f:.22f);d->AddLine(ImVec2(x,c.y-r*.65f),ImVec2(x,c.y+r*.65f),col,w);d->AddRectFilled(ImVec2(x-r*.15f,y-r*.13f),ImVec2(x+r*.15f,y+r*.13f),col);}break;
    case Icon::Ai:d->AddCircle(ImVec2(c.x,c.y-r*.28f),r*.25f,col,10,w);d->AddLine(ImVec2(c.x,c.y),ImVec2(c.x,c.y+r*.42f),col,w);d->AddLine(ImVec2(c.x-r*.32f,c.y+r*.15f),ImVec2(c.x+r*.32f,c.y+r*.15f),col,w);break;
    case Icon::Resource:d->AddQuad(ImVec2(c.x,c.y-r*.55f),ImVec2(c.x+r*.48f,c.y),ImVec2(c.x,c.y+r*.55f),ImVec2(c.x-r*.48f,c.y),col,w);break;
    case Icon::Item:d->AddRect(ImVec2(c.x-r*.46f,c.y-r*.34f),ImVec2(c.x+r*.46f,c.y+r*.38f),col,0,0,w);d->AddLine(ImVec2(c.x-r*.46f,c.y-r*.34f),ImVec2(c.x,c.y-r*.58f),col,w);d->AddLine(ImVec2(c.x+r*.46f,c.y-r*.34f),ImVec2(c.x,c.y-r*.58f),col,w);break;
    case Icon::Lab:d->AddLine(ImVec2(c.x-r*.16f,c.y-r*.55f),ImVec2(c.x-r*.16f,c.y-r*.10f),col,w);d->AddLine(ImVec2(c.x+r*.16f,c.y-r*.55f),ImVec2(c.x+r*.16f,c.y-r*.10f),col,w);d->AddLine(ImVec2(c.x-r*.16f,c.y-r*.10f),ImVec2(c.x-r*.42f,c.y+r*.48f),col,w);d->AddLine(ImVec2(c.x+r*.16f,c.y-r*.10f),ImVec2(c.x+r*.42f,c.y+r*.48f),col,w);d->AddLine(ImVec2(c.x-r*.42f,c.y+r*.48f),ImVec2(c.x+r*.42f,c.y+r*.48f),col,w);d->AddLine(ImVec2(c.x-r*.22f,c.y+r*.18f),ImVec2(c.x+r*.24f,c.y+r*.18f),col,w);break;
    case Icon::Building:d->AddLine(ImVec2(c.x-r*.52f,c.y-r*.05f),ImVec2(c.x,c.y-r*.55f),col,w);d->AddLine(ImVec2(c.x,c.y-r*.55f),ImVec2(c.x+r*.52f,c.y-r*.05f),col,w);d->AddRect(ImVec2(c.x-r*.38f,c.y-r*.05f),ImVec2(c.x+r*.38f,c.y+r*.48f),col,0,0,w);break;
    case Icon::Cleanup:d->AddLine(ImVec2(c.x-r*.30f,c.y-r*.55f),ImVec2(c.x+r*.05f,c.y+r*.22f),col,w);d->AddTriangle(ImVec2(c.x-r*.05f,c.y+r*.12f),ImVec2(c.x+r*.52f,c.y+r*.20f),ImVec2(c.x+r*.30f,c.y+r*.55f),col,w);break;
    case Icon::Appearance:d->AddCircle(c,r*.25f,col,10,w);for(int i=0;i<4;++i){const float a=i*1.5707963f;d->AddLine(ImVec2(c.x+std::cos(a)*r*.38f,c.y+std::sin(a)*r*.38f),ImVec2(c.x+std::cos(a)*r*.58f,c.y+std::sin(a)*r*.58f),col,w);}break;
    case Icon::Info:d->AddCircle(c,r*.52f,col,12,w);d->AddCircleFilled(ImVec2(c.x,c.y-r*.22f),w,col);d->AddLine(ImVec2(c.x,c.y-r*.02f),ImVec2(c.x,c.y+r*.30f),col,w);break;
    case Icon::Map:d->AddCircle(c,r*.58f,col,16,w);d->AddTriangle(ImVec2(c.x,c.y-r*.43f),ImVec2(c.x-r*.20f,c.y+r*.27f),ImVec2(c.x+r*.20f,c.y+r*.27f),col,w);break;
    }
}
inline bool SectionHeader(const char* label,Icon icon,ImGuiTreeNodeFlags flags=0) {
    const bool open=ImGui::CollapsingHeader(label,flags);const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();const float size=std::min(Current.Y(15.0f),b.y-a.y-Current.Y(4.0f));
    if(size>2.0f)DrawIcon(icon,ImVec2(b.x-Current.X(12.0f),(.5f*(a.y+b.y))),size);return open;
}
inline void SectionGap(const Theme& t){ImGui::Dummy(ImVec2(1.0f,t.Y(t.sectionSpacing)));}

}
