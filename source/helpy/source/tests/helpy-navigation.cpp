#include "Core/HelpyNavigation.h"
#include "Core/HelpyQuickJump.h"
#include "Core/HelpyEnvironment.h"
#include "Core/HelpyBranding.h"
#include "Core/HelpySplash.h"
#include "Core/RuntimeDuration.h"
#include "Core/BackgroundPolicy.h"
#include "Core/DesktopBayLayout.h"
#include "Core/HelpyTaskbar.h"
#include <stdexcept>
#include <set>
#include <iostream>
int main()try{
    {PS::HelpySplash::Exit exit;exit.Begin(0,1);if(!exit.At(.2,true,.2).Finished||exit.At(.2).Finished)throw std::runtime_error("Home exit must be shorter than the welcome animation");}
    {using namespace PS::BackgroundPolicy;
        if(!Filename("My art.PNG")||!Filename("Scene.jpeg")||Filename("../Scene.png")||Filename("C:\\Scene.png")||Filename("Scene.png.exe")||Filename("Scene.svg")||Filename(std::string("a\0.png",6)))throw std::runtime_error("Backgrounds must be local supported image filenames");
        const auto wide=Cover(1000,500,500,500),tall=Cover(500,1000,500,500);
        if(wide.Left!=.25f||wide.Right!=.75f||wide.Top!=0||tall.Top!=.25f||tall.Bottom!=.75f||Strength(-1)!=0||Strength(1)!=.3f)throw std::runtime_error("Background fitting must preserve aspect and stay subdued");
        for(float opacity:{0.f,.6f,.88f,.93f,1.f})for(float strength:{0.f,.12f,.3f}){
            const auto layers=TintLayers(opacity,strength);const float alpha=layers.Image+layers.Base*(1-layers.Image);
            const float color=.8f*layers.Image+.04f*layers.Base*(1-layers.Image);
            const float expected=opacity*(.8f*strength+.04f*(1-strength));
            if(std::abs(alpha-opacity)>.00001f||std::abs(color-expected)>.00001f)throw std::runtime_error("Overlay background must retain the desktop tint at every opacity");
        }
    }
    {using namespace PS::RuntimeDuration;
        if(Format(0)!="0 ms"||Format(999)!="999 ms"||Format(1000)!="1 s"||Format(26327)!="26.3 s"||Format(90000)!="1.5 min"||Format(-1)!="Not available"||Format(26327,Unit::Milliseconds)!="26327 ms"||Format(26327,Unit::Seconds)!="26.327 s"||Format(26327,Unit::Minutes)!="0.439 min"||Format(1,Unit::Seconds)!="0.001 s"||Format(60000,Unit::Minutes)!="1 min")throw std::runtime_error("Startup durations must support readable automatic and explicit units");
    }
    using PS::HelpySplash::Blend;
    using PS::HelpySplash::Logos;
    const auto near=[](float a,float b){return std::abs(a-b)<.0001f;};
    if(!near(Blend(0),0)||!near(Blend(3.9),0)||!near(Blend(6),.5f)||!near(Blend(8),1)||!near(Blend(11.9),1)||!near(Blend(14),.5f)||!near(Blend(16),0)||!near(Blend(22),.5f))throw std::runtime_error("Splash must repeat four-second hold, slow four-second crossfade, hold, crossfade");
    for(int step=0;step<=200;++step){const auto time=4.0+step*.02;const auto forward=Blend(time),back=Blend(time+8.0);
        if(forward<0||forward>1||back<0||back>1||!near(forward+back,1)|| (step&&forward<Blend(time-.02)))throw std::runtime_error("Splash crossfade must be smooth, monotonic and complementary");
    }
    if(Logos(6,true,true,true,8)!=std::array<float,3>{.5f,.5f,0.f}
        ||Logos(14,true,true,true,8)!=std::array<float,3>{0.f,.5f,.5f}
        ||Logos(22,true,true,true,8)!=std::array<float,3>{.5f,0.f,.5f}
        ||Logos(4,true,false,true,4)!=std::array<float,3>{0.f,0.f,1.f}
        ||Logos(0,false,true,true,8)!=std::array<float,3>{0.f,1.f,0.f})
        throw std::runtime_error("Welcome carousel must honor platform and game choices, timing and reduced motion");
    if(Blend(-1)!=0||Blend(0,false)!=1||Blend(14,false)!=1)throw std::runtime_error("Reduced-motion splash must hold the RuneSchema logo");
    {
        using namespace PS::HelpySplash;Exit exit;
        if(!exit.Begin(100,1)||exit.Kind!=ExitKind::RuneSchema||exit.Begin(101,0)||exit.Started!=100)throw std::runtime_error("Exit must freeze its selected logo and reject repeated Enter");
        const auto first=exit.At(100),middle=exit.At(100+ExitSeconds*.5),last=exit.At(101);
        if(first.Finished||first.Travel!=0||!near(first.Fade,1)||middle.Finished||middle.Travel<=middle.Progress||!last.Finished||last.Travel!=1||last.Fade!=0||!exit.At(100,false).Finished)throw std::runtime_error("Exit easing, duration or reduced-motion completion regressed");
        Exit game;game.Begin(0,.49f);if(game.Kind!=ExitKind::Dragonwilds)throw std::runtime_error("Mixed-logo Enter must select the dominant wordmark");
        const int w=32,h=24;std::vector<std::uint8_t> pixels(w*h*4);
        const auto block=[&](int left,int top,int right,int bottom){for(int y=top;y<bottom;++y)for(int x=left;x<right;++x){const auto i=(y*w+x)*4;pixels[i]=pixels[i+1]=pixels[i+2]=180;pixels[i+3]=255;}};
        block(1,3,6,21);block(11,2,23,22);block(27,3,31,21);const auto original=pixels;auto parts=SplitLogo(pixels,w,h);
        if(pixels!=original||parts[0].X!=1||parts[1].X!=11||parts[2].X!=27||parts[0].Width!=5||parts[1].Width!=12||parts[2].Width!=4)throw std::runtime_error("Logo splitting must isolate complete brackets without modifying the asset");
        size_t retained=0;for(const auto& part:parts)for(size_t i=3;i<part.Pixels.size();i+=4)if(part.Pixels[i])++retained;
        if(retained!=5*18+12*20+4*18||SplitLogo({},w,h)[0].Width)throw std::runtime_error("Logo layers lost or duplicated pixels, or accepted malformed input");
        // Thin antialiased shadow contact must not glue the right bracket to R.
        for(int x=23;x<27;++x){const auto i=(12*w+x)*4;pixels[i]=pixels[i+1]=pixels[i+2]=10;pixels[i+3]=30;}
        parts=SplitLogo(pixels,w,h);
        const auto alphaAt=[](const Part& p,int x,int y){return x>=p.X&&x<p.X+p.Width&&y>=p.Y&&y<p.Y+p.Height?p.Pixels[((y-p.Y)*p.Width+x-p.X)*4+3]:0;};
        if(alphaAt(parts[2],29,12)!=255||alphaAt(parts[1],29,12)!=0||alphaAt(parts[1],20,12)!=255)throw std::runtime_error("Shadow-connected bracket must move independently of the R");
        retained=0;for(const auto& part:parts)for(size_t i=3;i<part.Pixels.size();i+=4)if(part.Pixels[i])++retained;
        if(retained!=5*18+12*20+4*18+4)throw std::runtime_error("Shadow separation must preserve every artwork pixel exactly once");
        pixels=original;
        for(size_t i=3;i<pixels.size();i+=4)pixels[i]=255;parts=SplitLogo(pixels,w,h);
        if(parts[0].X!=1||parts[1].X!=11||parts[2].X!=27)throw std::runtime_error("Opaque black logo backgrounds must not join the three parts");
    }
    if(PS::HelpyBranding::RuntimeIconSize<32)throw std::runtime_error("Runtime icon must remain larger than the old 24-pixel mark");
    {using G=PS::HelpyBranding::GameWordmark;
        if(G::Width<1500||G::Height<1000||G::Left<0||G::Top<0||G::Right>1||G::Bottom>1||G::Left>=G::Right||G::Top>=G::Split||G::Split>=G::Bottom||!near(G::Aspect,(G::Bottom-G::Top)*G::Height/((G::Right-G::Left)*G::Width)))throw std::runtime_error("Full-resolution wordmark crop, line split and display aspect must agree");
    }
    PS::HelpyTaskbar::State tasks;using Window=PS::HelpyTaskbar::Window;
    tasks.Minimize(Window::ItemBay);tasks.Minimize(Window::IconCache);tasks.Minimize(Window::ItemBay);
    if(tasks.Count()!=2)throw std::runtime_error("Taskbar must not duplicate minimized windows");
    tasks.Restore(Window::ItemBay);if(tasks.Count()!=1||tasks.Contains(Window::ItemBay))throw std::runtime_error("Restoring one task must preserve others");
    tasks.Forget(Window::IconCache);if(tasks.Count())throw std::runtime_error("Closing/docking must remove stale taskbar entries");
    tasks.Minimize(Window::Runtime);if(tasks.Count()!=1||!tasks.Contains(Window::Runtime))throw std::runtime_error("Runtime details must have an independent taskbar entry");tasks.Restore(Window::Runtime);
    tasks.Minimize(Window::Party);if(tasks.Count()!=1||!tasks.Contains(Window::Party))throw std::runtime_error("Party must minimize independently");tasks.Restore(Window::Party);
    const auto left=PS::DesktopBayLayout::Arrange({100,200,1000,700},{-600,100,600,500});
    if(left.X!=-600||left.Y!=100||left.Main.X!=700||left.Main.Y!=100||left.Bay.X!=0||left.Width!=1700||left.Height!=800)throw std::runtime_error("Detached bay canvas must support negative desktop coordinates");
    const auto right=PS::DesktopBayLayout::Arrange({0,0,1000,700},{1100,0,600,800});
    if(right.Width!=1700||right.Height!=800||right.Bay.X!=1100)throw std::runtime_error("Detached bay desktop projection must preserve both client rectangles");
    const auto three=PS::DesktopBayLayout::Arrange({0,0,1000,700},{-700,50,600,800},{100,900,500,400});
    if(three.Width!=1700||three.Height!=1300||three.Main.X!=700||three.Bay.X!=0||three.Cache.X!=800||three.Cache.Y!=900)
        throw std::runtime_error("Main, bay and cache surfaces must preserve independent desktop projection");
    const auto five=PS::DesktopBayLayout::Arrange({0,0,1000,700},{-700,50,600,800},{100,900,500,400},{-1700,-100,900,700},{1200,-200,800,700});
    if(five.X!=-1700||five.Y!=-200||five.Width!=3700||five.Height!=1500||five.Map.X!=0||five.Recipes.X!=2900||five.Main.X!=1700)
        throw std::runtime_error("Five detached surfaces must preserve negative coordinates and independent mapping");
    const auto six=PS::DesktopBayLayout::Arrange({0,0,1000,700},{-700,50,600,800},{100,900,500,400},{-1700,-100,900,700},{1200,-200,800,700},{-2400,1400,680,640});
    if(six.X!=-2400||six.Y!=-200||six.Runtime.X!=0||six.Runtime.Y!=1600||six.Width!=4400||six.Height!=2240||six.Main.X!=2400)
        throw std::runtime_error("Runtime details must project independently on a six-surface desktop canvas");
    const auto seven=PS::DesktopBayLayout::Arrange({0,0,1000,700},{0,0,1000,700},{0,0,1000,700},{0,0,1000,700},{0,0,1000,700},{0,0,1000,700},{-400,-200,360,360});
    if(seven.X!=-400||seven.Y!=-200||seven.Party.X!=0||seven.Main.X!=400||seven.Width!=1400)throw std::runtime_error("Party must have an independent detached surface");
    using namespace PS::HelpyBranding;
    {unsigned width=8,height=4;std::vector<std::uint8_t> pixels(width*height*4);for(unsigned y=1;y<3;++y)for(unsigned x=2;x<6;++x){const auto at=(y*width+x)*4;pixels[at]=pixels[at+1]=pixels[at+2]=pixels[at+3]=255;}
        NormalizeMark(width,height,pixels);if(width!=96||height!=96||pixels.size()!=96*96*4||pixels[3]!=0||pixels[(48*96+48)*4+3]!=255)throw std::runtime_error("Social marks must be trimmed, centered and square without stretching");}
    {std::uint8_t orange[]{220,140,40,255},whiteMark[]{255,255,255,255},accentWhite[]{255,255,255,255},baseOrange[]{220,140,40,255};
        CommunityLayer(orange,true);CommunityLayer(whiteMark,false);CommunityLayer(accentWhite,true);CommunityLayer(baseOrange,false);
        if(orange[0]!=255||orange[3]==0||whiteMark[3]!=255||accentWhite[3]!=0||baseOrange[3]!=0)throw std::runtime_error("Community theme layers did not separate accent and foreground");
    }
    {std::uint8_t shadowGold[]{80,60,55,255};LogoLayer(shadowGold,50,100,true);if(shadowGold[0]!=shadowGold[1]||shadowGold[1]!=shadowGold[2]||shadowGold[3]!=255)throw std::runtime_error("The logo's shaded gold must be recolorable too");}
    if(BuildLabel("++dominion+staging-CL-248854")!="CL 248854"||BuildLabel("")!="Not reported"||BuildLabel("0.11.0")!="0.11.0"||BuildLabel("bad-CL-x")!="bad-CL-x")throw std::runtime_error("Build labels must not invent a version");
    std::uint8_t white[]{255,255,255,255},black[]{0,0,0,255},edge[]{255,255,255,100},transparent[]{255,255,255,0};
    MonochromeMask(white);MonochromeMask(black);MonochromeMask(edge);MonochromeMask(transparent);
    std::uint8_t silver[]{110,115,120,200},gold[]{240,180,50,150},letter[]{240,180,50,150},bracket[]{240,180,50,150};
    LogoLayer(silver,50,100,false);LogoLayer(gold,50,100,false);LogoLayer(letter,50,100,true);LogoLayer(bracket,10,100,false);
    if(silver[0]!=110||silver[1]!=115||silver[2]!=120||silver[3]!=200||gold[3]!=0||letter[0]!=240||letter[1]!=240||letter[2]!=240||letter[3]!=150||bracket[3]!=150)
        throw std::runtime_error("Only the central gold letter may move to the accent-tinted layer");
    if(white[3]!=255||black[3]!=0||edge[3]!=100||transparent[3]!=0||black[0]!=255)throw std::runtime_error("Gold logo upload mask must preserve alpha and remove black backgrounds");
    std::uint8_t epicBackground[]{255,255,255,255},epicLetter[]{0,0,0,255},epicShield[]{211,211,211,255};
    MonochromeMask(epicBackground,true);MonochromeMask(epicLetter,true);MonochromeMask(epicShield,true);
    if(epicBackground[3]!=0||epicLetter[3]!=255||epicShield[3]!=44||epicLetter[0]!=255)
        throw std::runtime_error("Epic mark must tint its dark letters and translucent shield, not its white canvas");
    if(std::string_view(Legal).find("RSMK shares RuneSchema's MIT License")==std::string_view::npos||std::string_view(Credits).find("NuLL and Jonesing")==std::string_view::npos)throw std::runtime_error("Credits and project license must remain accessible");
    PS::HelpyEnvironment::Configure({{"Storefront","Game Pass/WinGDK"},{"RuneSchemaVersion","0.8.0.0"},{"GameVersion","test-build"}});
    if(PS::HelpyEnvironment::RuneSchemaVersion!="0.8.0.0"||PS::HelpyEnvironment::GameVersion!="test-build")throw std::runtime_error("Host runtime versions were not retained");
    {
        using namespace PS::HelpyEnvironment;
        if(HudReadyLabel!="RuneSchema 0.8.0.0")throw std::runtime_error("Startup HUD must follow the host version");
        ApplyHudVersion({{"helpyHudVersion"," 1.0.7 HF1  "}});
        if(HudReadyLabel!="RuneSchema 1.0.7 HF1"||RuneSchemaVersion!="0.8.0.0")throw std::runtime_error("HUD override changed the host identity");
        for(const auto& invalid:nlohmann::json::array({"","   ","1.0\nBad",std::string(65,'x'),7,nullptr})){
            ApplyHudVersion({{"helpyHudVersion",invalid}});
            if(HudReadyLabel!="RuneSchema 0.8.0.0")throw std::runtime_error("Invalid HUD setting must use host version");
        }
        ApplyHudVersion({{"helpyHudVersion","2.0-RC1"}});
    }
    PS::HelpyEnvironment::Configure({{"RuneSchemaVersion",7},{"GameVersion",nullptr}});
    if(PS::HelpyEnvironment::HudReadyLabel!=std::string("RuneSchema ")+PS::HelpyBranding::Version)throw std::runtime_error("A new session must discard previous HUD overrides");
    if(!PS::HelpyEnvironment::RuneSchemaVersion.empty()||!PS::HelpyEnvironment::GameVersion.empty())throw std::runtime_error("Malformed version metadata must not appear as a fake version");
    using K=PS::HelpyEnvironment::Kind;
    PS::HelpyEnvironment::Configure({{"DedicatedServer",true}});
    if(PS::HelpyEnvironment::NativeIconCaptureAvailable)throw std::runtime_error("Server desktop must not poll a headless game GPU");
    PS::HelpyEnvironment::Configure({{"Storefront","Game Pass/WinGDK"}});
    if(!PS::HelpyEnvironment::NativeIconCaptureAvailable)throw std::runtime_error("Client renderer capture must remain available");
    PS::HelpyEnvironment::Current=K::SteamEpic;if(!PS::HelpyEnvironment::SharedStoreBadge())throw std::runtime_error("Shared Win64 badge must show Steam and Epic together");
    for(const auto kind:{K::Steam,K::Epic,K::GamePass,K::Dedicated}){PS::HelpyEnvironment::Current=kind;if(PS::HelpyEnvironment::SharedStoreBadge())throw std::runtime_error("Identified runtime must keep its own platform badge");}
    if(PS::HelpyEnvironment::Decode({{"Storefront","Steam/Epic"}})!=K::SteamEpic
        ||PS::HelpyEnvironment::Decode({{"Storefront","Steam/Epic"},{"Platform","Steam"}})!=K::Steam
        ||PS::HelpyEnvironment::Decode({{"Storefront","Steam/Epic"},{"Platform","Epic Games"}})!=K::Epic
        ||PS::HelpyEnvironment::Decode({{"Storefront","Steam/GOG"}})!=K::SteamEpic
        ||PS::HelpyEnvironment::Decode({{"Storefront","Steam/GOG"},{"Steam",{{"BuildId",25812671}}}})!=K::Steam
        ||PS::HelpyEnvironment::Decode({{"Storefront","Game Pass/WinGDK"}})!=K::GamePass
        ||PS::HelpyEnvironment::Decode({{"Storefront","Steam/Epic"},{"DedicatedServer",true},{"Platform","Steam"}})!=K::Dedicated
        ||PS::HelpyEnvironment::Decode(nlohmann::json::object())!=K::Unknown)
        throw std::runtime_error("Environment detection must prefer dedicated server over its store lane");
    PS::HelpyEnvironment::Configure({{"Storefront","Steam/Epic"},{"Platform","Epic Games"},{"Steam",{{"BuildId",123}}}});
    if(std::string_view(PS::HelpyEnvironment::Label())!="Epic Games"||!PS::HelpyEnvironment::Steam.empty())
        throw std::runtime_error("Epic must not present Steam build metadata as its own installed build");
    using namespace PS::HelpyNavigation;
    {SidebarState rail;bool collapsed=false,pinned=false;
        if(rail.Collapsed(collapsed,pinned,false)||!rail.Collapsed(collapsed,pinned,true))throw std::runtime_error("Controller navigation must collapse an unpinned rail");
        rail.Toggle(collapsed,pinned,true);if(rail.Collapsed(collapsed,pinned,true))throw std::runtime_error("The controller must be able to expand navigation");
        rail.Navigate();if(!rail.Collapsed(collapsed,pinned,true))throw std::runtime_error("Unpinned controller navigation must fold after choosing a page");
        rail.TogglePin(collapsed,pinned);if(!pinned||rail.Collapsed(collapsed,pinned,true))throw std::runtime_error("Pinned navigation must remain expanded");
        rail.Toggle(collapsed,pinned,true);if(!rail.Collapsed(collapsed,pinned,true))throw std::runtime_error("Explicit collapse must remain available when pinned");
        rail.Toggle(collapsed,pinned,true);rail.TogglePin(collapsed,pinned);if(pinned||!rail.Collapsed(collapsed,pinned,true)||rail.Collapsed(collapsed,pinned,false))throw std::runtime_error("Input changes must restore the user's mouse navigation preference");}
    std::set<std::string_view> titles;
    for(auto page:Pages){
        if(!Visible(page,{true,true,true,true,true,true,true,true,true})||std::string_view(Description(page)).empty())throw std::runtime_error("Enabled workspace is unreachable or unexplained");
        titles.insert(Title(page));
    }
    const std::set<std::string_view> expected{"Home","Items","Clone","Recipes","Spawns","World","Journal","Tools","Settings","Authoring","Diagnostics","Server / Co-op","Character","Mods","Profile","Report a bug","Save Recovery","Notifications","Mod Menu 2"};
    if(Visible(Page::Creation)||TopLevel(Page::Creation)||TopLevel(Page::Recipes)||TopLevel(Page::SaveEditor)||TopLevel(Page::Spawns)||TopLevel(Page::Journal))throw std::runtime_error("Nested workflows must stay reachable without duplicate sidebar entries");
    if(SidebarPages.size()!=10||!TopLevel(Page::Notifications)||!Visible(Page::Notifications)||std::find(SidebarPages.begin(),SidebarPages.end(),Page::SaveRecovery)!=SidebarPages.end()||!TopLevel(Page::BugReport)||!Visible(Page::BugReport)||std::find(SidebarPages.begin(),SidebarPages.end(),Page::BugReport)==SidebarPages.end()||!TopLevel(Page::Mods)||!Visible(Page::Mods)||PlayerTabs.size()!=3||ProfileTabs.size()!=1||Parent(Page::SaveEditor)!=Page::Profile||WorldTabs.size()!=3||ToolTabs.size()!=2||Parent(Page::Authoring)!=Page::Tools||TopLevel(Page::Authoring)||std::string_view(TabTitle(Page::Items))!="Items"||std::string_view(TabTitle(Page::Map))!="Map")throw std::runtime_error("Bug reports and Mods must be top-level while Save Recovery is consolidated into Vault and Players, World and Tools retain nested workflow tabs");
    if(!Visible(Page::Tools,{true,false})||!Visible(Page::Authoring,{true,false})||Visible(Page::Authoring,{false,true}))throw std::runtime_error("Legacy authoring-only settings must expose Tools without enabling Authoring for tools-only users");
    for(auto page:SidebarPages)if(!TopLevel(page))throw std::runtime_error("Sidebar contains a nested workflow");
    for(auto page:PlayerTabs)if(Parent(page)!=Page::Items)throw std::runtime_error("Player workflow has the wrong parent");
    for(auto page:WorldTabs)if(Parent(page)!=Page::Map)throw std::runtime_error("World workflow has the wrong parent");
    if(ModTabs.size()!=2||Parent(Page::ModMenu2)!=Page::Mods||TopLevel(Page::ModMenu2)||std::string_view(TabTitle(Page::Mods))!="Management"||std::find(SidebarPages.begin(),SidebarPages.end(),Page::ModMenu2)!=SidebarPages.end())throw std::runtime_error("Mod Menu 2 must remain a gated Mods workflow without a duplicate main entry");
    for(auto page:ModTabs)if(Parent(page)!=Page::Mods)throw std::runtime_error("Mods workflow has the wrong parent");
    if(titles!=expected)throw std::runtime_error("All destinations must stay reachable");
    for(auto page:{Page::Authoring,Page::LiveLog,Page::ModMenu2})if(Visible(page))throw std::runtime_error("Optional workspace must require opt-in");
    if(!Visible(Page::Settings)||!Visible(Page::Items)||!Visible(Page::LiveLog,{false,false,true,false})||!Visible(Page::Tools))throw std::runtime_error("Settings and the Tools Item Cache must stay reachable without optional workspaces");
    for(int mask=0;mask<128;++mask){
        const Workspaces enabled{bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8),bool(mask&16),bool(mask&32),bool(mask&64)};
        for(auto page:Pages){
            if(Available(page,enabled,false)!=(Visible(page,enabled)&&(page!=Page::DedicatedServer||enabled.ServerTools))||Available(page,enabled,true)!=Visible(page,enabled))
                throw std::runtime_error("Home and sidebar must share workspace and server availability");
            if(ShowSidebar(page)==(page==Page::Home))throw std::runtime_error("Home must collapse the sidebar; tools must restore it");
        }
    }
    {
        using namespace PS::HelpyQuickJump;
        const std::vector<Entry> items{
            {"page:items","Page","Items","Browse items and delivery cart","give cart catalog"},
            {"vault:cleanup","Saves & Vault","Cleanup Log","Review pruned items and buildings","cleanup log deleted buildings spud"},
            {"tool:item-cache","Tool","Item Cache & Purge","Manage cached icons and purge stale data","icon cache purge rebuild"},
            {"page:mods","Page","Mods","Manage load order and PAKs","pak workshop server"}
        };
        if(Filter(items,"").size()!=items.size())throw std::runtime_error("Empty Quick Jump query must return all entries");
        const auto itemHits=Filter(items,"item");
        if(itemHits.size()!=3||itemHits[0]!=0||itemHits[1]!=2||itemHits[2]!=1)throw std::runtime_error("Quick Jump must rank title prefix matches ahead of subtitle matches");
        const auto multiToken=Filter(items,"buildings log");
        if(multiToken.size()!=1||multiToken[0]!=1)throw std::runtime_error("Quick Jump must support case-insensitive multi-token matching across title and keywords");
        const auto upper=Filter(items,"PURGE CACHE");
        if(upper.size()!=1||upper[0]!=2)throw std::runtime_error("Quick Jump must match uppercase queries case-insensitively");
        if(!Filter(items,"nonexistent-destination").empty())throw std::runtime_error("Quick Jump must exclude non-matching entries");
    }
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
