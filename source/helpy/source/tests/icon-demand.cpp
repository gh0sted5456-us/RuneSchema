#include "Generator/ItemIconCache.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/RuneSchemaSettingsPanel.h"
#include "Generator/RuntimeConnectionPanel.h"
#include "Generator/ItemBayBrowser.h"
#include "Generator/DragFeedback.h"
#include "Generator/HelpyLoadingIndicator.h"
#include <cassert>
#include <deque>
#include <fstream>
#include <thread>
#include <iostream>
#undef assert
#define assert(value) ((value)?static_cast<void>(0):throw std::runtime_error("line "+std::to_string(__LINE__)+": "+#value))

struct TrackedImGuiAllocations {
    ImGuiMemAllocFunc Allocate{};ImGuiMemFreeFunc Free{};void* User{};
    std::map<void*,size_t> Live;
    TrackedImGuiAllocations(){
        ImGui::GetAllocatorFunctions(&Allocate,&Free,&User);
        ImGui::SetAllocatorFunctions([](size_t bytes,void* user){auto& self=*static_cast<TrackedImGuiAllocations*>(user);auto* value=self.Allocate(bytes,self.User);if(value)self.Live[value]=bytes;return value;},
            [](void* value,void* user){auto& self=*static_cast<TrackedImGuiAllocations*>(user);self.Live.erase(value);self.Free(value,self.User);},this);
    }
    ~TrackedImGuiAllocations(){ImGui::SetAllocatorFunctions(Allocate,Free,User);}
};

int Run() {
    using namespace PS;
    HelpyPaths::Configure(std::filesystem::temp_directory_path()/("HelpyIconDemand-"+std::to_string(GetCurrentProcessId()))/"RuneSchema/plugins/RuneSchema.Helpy");
    {namespace quick=RuneSchemaSettingsPanel;unsigned writes=0;
        const nlohmann::json settings={{"advancedLogging",false},{"autoUpdateMappings",true},{"persistence",{{"allowCorruptCharacterEntry",false}}}};
        quick::Accept({{"Document",settings},{"Editable",{{"/advancedLogging","boolean"},{"/autoUpdateMappings","boolean"},{"/persistence/allowCorruptCharacterEntry","boolean"}}},{"ExpectedContents","original fixture"}});
        quick::Remote=[&](const nlohmann::json& request,nlohmann::json& reply){++writes;assert(request.at("Action")=="SettingsSave"&&request.at("ExpectedContents")=="original fixture");
            assert(request.at("Patch").size()==1&&request.at("Patch").at("/advancedLogging")==true);auto saved=quick::Snapshot;saved["Document"]["advancedLogging"]=true;saved["Ok"]=true;reply=saved;return true;};
        quick::SaveQuick("/advancedLogging",true);assert(writes==1&&quick::Snapshot["Document"]["advancedLogging"]==true&&quick::Snapshot["Document"]["persistence"]["allowCorruptCharacterEntry"]==false);
        quick::Draft["autoUpdateMappings"]=false;quick::SaveQuick("/advancedLogging",false);assert(writes==1); // Never save an unrelated pending Settings draft.
        quick::Loaded=false;quick::Snapshot=quick::Draft=nlohmann::json::object();quick::Status.clear();quick::Remote={};}
    {namespace quick=RuneSchemaSettingsPanel;unsigned writes=0;
        quick::Accept({{"Document",{{"helpyHotkey","F3"},{"helpyHudVersion","2.0-RC1"}}},{"Editable",{{"/helpyHotkey","F2"}}},{"ExpectedContents","shortcut fixture"}});
        assert(HelpyEnvironment::HudReadyLabel=="RuneSchema 2.0-RC1");
        assert(HelpySettings::HotkeyName()=="F3"&&HelpySettings::HotkeyHint()=="F3 for Helpy");
        quick::Remote=[&](const nlohmann::json& request,nlohmann::json& reply){++writes;assert(request.at("Patch")==nlohmann::json({{"/helpyHotkey","X"}}));
            reply=quick::Snapshot;reply["Ok"]=true;reply["Document"]["helpyHotkey"]="X";return true;};
        quick::SaveQuick("/helpyHotkey","X");assert(writes==1&&HelpySettings::Hotkey=='X'&&quick::Status.find("X for Helpy")!=std::string::npos);
        quick::Remote=[](const nlohmann::json&,nlohmann::json& reply){reply={{"Ok",false},{"Status","Disk changed"}};return true;};
        quick::SaveQuick("/helpyHotkey","F2");assert(HelpySettings::Hotkey=='X'&&quick::QuickToggleError);
        quick::Loaded=false;quick::Snapshot=quick::Draft=nlohmann::json::object();quick::Status.clear();quick::QuickToggleError=false;quick::Remote={};HelpySettings::ApplyHotkey("F2");}
    namespace icons=ItemIconCache;
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;
    {auto theme=HelpyImGuiTheme::Current;theme.workspaces={true,false,true,true,true};theme.itemShowPlaceholders=true;
        const auto document=HelpyImGuiTheme::DocumentFrom(theme,265);
        assert(document["workspaces"]["authoring"]==true&&document["workspaces"]["tools"]==false&&document["workspaces"]["liveLog"]==true&&document["workspaces"]["saveEditor"]==true&&document["workspaces"]["serverTools"]==true&&document["views"]["itemShowPlaceholders"]==true);}
    {auto theme=HelpyImGuiTheme::Current;theme.accent={.15f,.5f,.95f,1};theme.accentHover={.3f,.7f,1,1};
        HelpyImGuiTheme::Scope skin(theme);const auto& colors=ImGui::GetStyle().Colors;
        assert(colors[ImGuiCol_PlotHistogram].z==theme.accent.z&&colors[ImGuiCol_TextLink].y==theme.accentHover.y&&colors[ImGuiCol_ResizeGripActive].y==theme.accentHover.y);}
    HelpyImGuiTheme::PictureBackingActive=true;
    {HelpyImGuiTheme::Scope skin(HelpyImGuiTheme::Current);assert(ImGui::GetStyle().Colors[ImGuiCol_ChildBg].w==0&&ImGui::GetStyle().Colors[ImGuiCol_PopupBg].w==HelpyImGuiTheme::Current.panelAlt.w);}
    HelpyImGuiTheme::PictureBackingActive=false;
    // Glass panels (the default) are translucent; the bordered look keeps the theme's panel opacity.
    {HelpyImGuiTheme::Scope skin(HelpyImGuiTheme::Current);assert(ImGui::GetStyle().Colors[ImGuiCol_ChildBg].w==(HelpyImGuiTheme::Current.glass?HelpyImGuiTheme::Glass(HelpyImGuiTheme::Current).Panel.w:HelpyImGuiTheme::Current.panel.w));}
    {auto bordered=HelpyImGuiTheme::Current;bordered.glass=false;HelpyImGuiTheme::Scope skin(bordered);assert(ImGui::GetStyle().Colors[ImGuiCol_ChildBg].w==bordered.panel.w&&ImGui::GetStyle().FrameBorderSize==1.f);}
    io.DisplaySize={640,480};io.DeltaTime=1.0f/60.0f;
    unsigned char* pixels;int width,height;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    SpawnToolRequests::Generation=41;
    {namespace connection=RuntimeConnectionPanel;const auto now=std::chrono::steady_clock::now();
        connection::Generation=41;connection::Received=now;
        connection::Snapshot={{"Available",true},{"Fresh",true},{"Role","listen-server"},{"AgeMs",0},{"KnownPlayers",2}};
        assert(connection::Read(now).Host&&connection::Read(now).Players==2);
        assert(!connection::Read(now+std::chrono::seconds(13)).Host);
        SpawnToolRequests::Generation=42;assert(!connection::Read(now).Host);SpawnToolRequests::Generation=41;
        connection::Snapshot["Role"]="client";assert(!connection::Read(now).Host&&connection::Read(now).Session=="Multiplayer client");
        connection::Snapshot=nlohmann::json::object();connection::Generation=0;}
    {namespace connection=RuntimeConnectionPanel;std::promise<void> release;const auto ready=release.get_future().share();
        RuneSchemaSettingsPanel::Remote=[ready](const nlohmann::json&,nlohmann::json& reply){ready.wait();reply={{"Generation",41},{"Available",true},{"Fresh",true},{"Role","listen-server"},{"AgeMs",0}};return true;};
        connection::Next={};SpawnToolRequests::Generation=41;
        auto poll=std::async(std::launch::async,[]{connection::Poll();});const bool responsive=poll.wait_for(std::chrono::milliseconds(100))==std::future_status::ready;
        release.set_value();poll.get();assert(responsive);RuneSchemaSettingsPanel::Remote={};SpawnToolRequests::Generation=42;
        if(connection::Pending.valid())connection::Pending.wait();connection::Poll();assert(!connection::Read().Host);
        connection::Snapshot=nlohmann::json::object();connection::Generation=0;connection::Next={};SpawnToolRequests::Generation=41;}
    {namespace picker=ItemGridPicker;const auto previous=picker::SharedCart;picker::SharedCart.Clear();picker::State selection;char primary[1025]{};
        const nlohmann::json first={{"Path","/Game/Test/One.One"},{"Name","First"}},second={{"Path","/Game/Test/Two.Two"},{"Name","Second"}};
        assert(picker::ApplySelection(selection,first.at("Path").get<std::string>(),primary,sizeof(primary),false,true,&first));
        assert(picker::ApplySelection(selection,second.at("Path").get<std::string>(),primary,sizeof(primary),true,true,&second));assert(selection.SelectedPaths.size()==2);
        assert(picker::SendSelectionToCart({{"Items",nlohmann::json::array({first})}},selection,primary,sizeof(primary))==2);assert(picker::SharedCart.Entries().size()==2);
        assert(selection.SelectedPaths.empty()&&selection.SelectedRows.empty()&&selection.SelectedPath.empty()&&!primary[0]);
        picker::SyncLegacySelection(selection,primary);assert(selection.SelectedPaths.empty());
        assert(picker::SendSelectionToCart(nlohmann::json::object(),selection,primary,sizeof(primary))==0&&picker::SharedCart.Entries()[0].Quantity==1);
        assert(picker::ApplySelection(selection,second.at("Path").get<std::string>(),primary,sizeof(primary),true,true,&second));assert(selection.SelectedPaths.size()==1&&selection.SelectedRows.size()==1);
        assert(picker::ApplySelection(selection,second.at("Path").get<std::string>(),primary,sizeof(primary),true,false,&second));assert(selection.SelectedPaths.size()==1&&selection.SelectedPaths.front()==second.at("Path").get<std::string>());
        picker::SharedCart.Clear();for(size_t i=0;i<ItemCart::Model::Limit;++i)assert(picker::SharedCart.Add({{"Path","/Game/Full"+std::to_string(i)}}));
        const nlohmann::json existing={{"Path","/Game/Full0"},{"Name","Existing"}};
        assert(picker::ApplySelection(selection,existing.at("Path"),primary,sizeof(primary),true,true,&existing));
        assert(picker::SendSelectionToCart(nlohmann::json::object(),selection,primary,sizeof(primary))==1);
        assert(selection.SelectedPaths.size()==1&&selection.SelectedPaths.front()==second.at("Path").get<std::string>()&&primary==second.at("Path").get<std::string>()&&selection.SelectedRows.size()==1);
        picker::SharedCart=previous;}
    auto& state=icons::detail::State();state.Generation=41;
    unsigned submissions=0;std::deque<nlohmann::json> replies;
    icons::ConfigureRemote([&](const std::string&){++submissions;return true;},[&](nlohmann::json& result){if(replies.empty())return false;result=std::move(replies.front());replies.pop_front();return true;});
    const auto begin=[] {ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({640,480});ImGui::Begin("test");};
    const auto end=[] {ImGui::End();ImGui::EndFrame();assert(GImGui->ErrorCountCurrentFrame==0);};
    {const auto previousBay=ItemGridPicker::Bay;const auto previousWindow=LazyCatalog::For(0);const auto previousTheme=HelpyImGuiTheme::Current;
        ItemGridPicker::Bay=ItemGridPicker::SharedBay{};auto& window=LazyCatalog::For(0);window=LazyCatalog::State{};window.Started=true;window.RuntimeGeneration=41;window.HasMore=false;
        window.Rows=nlohmann::json::array({{{"Path","/Game/UIFixture/Row.Row"},{"Name","Row"}}});window.RowsRevision=++LazyCatalog::RowsClock;
        HelpyImGuiTheme::Current.itemSource="all";HelpyImGuiTheme::Current.itemCategory="All";
        const auto drawBay=[&](uint64_t revision){begin();ItemGridPicker::RenderShared({{"Status","metadata"}},revision);end();};
        drawBay(1);const auto rowsRevision=ItemGridPicker::Bay.Revision;const auto* storage=&ItemGridPicker::Bay.Catalog["Items"].get_ref<const nlohmann::json::array_t&>();
        drawBay(1);assert(ItemGridPicker::Bay.Revision==rowsRevision&& &ItemGridPicker::Bay.Catalog["Items"].get_ref<const nlohmann::json::array_t&>()==storage);
        drawBay(2);assert(ItemGridPicker::Bay.Revision==rowsRevision&&ItemGridPicker::Bay.Picker.CatalogRevision==rowsRevision);
        LazyCatalog::RecordNativeIcon("/Game/UIFixture/Row.Row","");drawBay(2);
        assert(ItemGridPicker::Bay.Revision>rowsRevision&&ItemGridPicker::Bay.Catalog["Items"][0]["Icon"]=="");
        std::snprintf(ItemGridPicker::Bay.Selected,sizeof(ItemGridPicker::Bay.Selected),"%s","/Game/UIFixture/Row.Row");drawBay(2);
        const auto* detailsStorage=&ItemGridPicker::Bay.DetailsRow["Name"].get_ref<const std::string&>();
        drawBay(2);assert(&ItemGridPicker::Bay.DetailsRow["Name"].get_ref<const std::string&>()==detailsStorage);
        window.Rows[0]["Name"]="Updated row";window.RowsRevision=++LazyCatalog::RowsClock;drawBay(2);
        assert(ItemGridPicker::Bay.DetailsRow["Name"]=="Updated row");
        ItemGridPicker::Bay=previousBay;LazyCatalog::For(0)=previousWindow;HelpyImGuiTheme::Current=previousTheme;LazyCatalog::NativeIcons.erase("/Game/UIFixture/Row.Row");}
    {   // Appended matches merge into the sorted list in the order one stable sort over all rows gives.
        using Entry=std::pair<ItemGridPicker::SortKey,size_t>;
        const auto entry=[](const char* key,size_t index){return Entry{ItemGridPicker::SortKey{key,""},index};};
        std::vector<Entry> merged{entry("b",0),entry("d",1)};
        ItemGridPicker::MergeAppended(merged,std::vector<Entry>{entry("c",2),entry("a",3),entry("b",4)});
        std::vector<size_t> order;for(const auto& entry:merged)order.push_back(entry.second);
        assert((order==std::vector<size_t>{3,0,4,2,1}));
        nlohmann::json catalog={{"Items",nlohmann::json::array()}};
        const auto add=[&](const std::string& name){catalog["Items"].push_back({{"Path","/Game/Merge/"+name+"."+name},{"Name",name}});};
        for(const auto* name:{"Fizz","Plain","Buzz"})add(name);
        ItemGridPicker::State picker;picker.TrackedRevisions=true;picker.Query="zz";
        ItemGridPicker::Refresh(catalog,picker,1);assert((picker.Matches==std::vector<size_t>{2,0})&&picker.IndexedRows==3&&picker.Search[0].Folded);
        for(const auto* name:{"Jazz","Other","Azz"})add(name);
        // An incremental refresh reads only the appended rows: this edit to an earlier row is not re-read.
        catalog["Items"][1]["Name"]="Plainzz";
        picker.AppendedFrom=1;picker.AppendedRevision=2;ItemGridPicker::Refresh(catalog,picker,2);
        assert((picker.Matches==std::vector<size_t>{5,2,0,3})&&picker.CatalogRevision==2&&picker.IndexedRows==6&&picker.Search.size()==6);
        ItemGridPicker::State full;full.Query="zz";ItemGridPicker::Rebuild(catalog,full,2);
        assert((full.Matches==std::vector<size_t>{5,2,0,3,1}));
        // Without an append report, or after a filter change, it rebuilds from every row.
        ItemGridPicker::Refresh(catalog,picker,3);assert(picker.Matches==full.Matches);
        picker.Query="fi";picker.AppendedFrom=3;picker.AppendedRevision=4;ItemGridPicker::Refresh(catalog,picker,4);assert((picker.Matches==std::vector<size_t>{0}));
    }
    {
        const auto savedBay=ItemGridPicker::Bay;
        auto& window=LazyCatalog::For(0);
        const auto savedWindow=window;
        const auto savedTheme=HelpyImGuiTheme::Current;
        const auto savedSubmit=LazyCatalog::RemoteSubmit;
        const auto savedCancel=LazyCatalog::RemoteCancel;
        const auto savedGeneration=SpawnToolRequests::Generation.load();
        SpawnToolRequests::Generation=71;
        window={};window.Started=true;window.RuntimeGeneration=71;window.HasMore=false;
        ItemGridPicker::Bay={};
        auto& theme=HelpyImGuiTheme::Current;
        theme.itemSource="vanilla";theme.itemCategory="Weapons";
        std::vector<nlohmann::json> requests;
        bool accept=true;
        LazyCatalog::RemoteCancel={};
        LazyCatalog::RemoteSubmit=[&](nlohmann::json request){requests.push_back(std::move(request));return accept;};
        ItemGridPicker::State embedded;
        char filter[257]{},selected[1025]{};
        const nlohmann::json catalog={{"Items",nlohmann::json::array()}};
        const auto draw=[&](int frames){
            for(int frame=0;frame<frames;++frame){
                begin();
                ItemBayBrowser::Controls(embedded,catalog,1,filter,sizeof(filter));
                ItemGridPicker::Render("embedded-search-loop",catalog,filter,sizeof(filter),selected,sizeof(selected),embedded,1,false,false,true,true,false,160);
                end();
            }
        };
        draw(8);
        assert(requests.size()==1&&window.Query==ItemGridPicker::BackendQuery(embedded));
        assert(embedded.ActiveCategory=="Weapons"&&ItemGridPicker::Bay.Picker.ActiveCategory=="Weapons");

        embedded.PendingFamilyKey="iron_set";embedded.PendingFamilyProvider="mods/dye";
        draw(8);
        assert(requests.size()==2&&window.Query==ItemGridPicker::BackendQuery(embedded));
        assert(embedded.FamilyKey=="iron_set"&&ItemGridPicker::Bay.Picker.FamilyKey=="iron_set");
        assert(embedded.SourceProvider=="mods/dye"&&ItemGridPicker::Bay.Picker.SourceProvider=="mods/dye");

        LazyCatalog::CancelLoading(0);
        const auto stoppedGeneration=window.CancelGeneration;
        theme.itemSource="vanilla";theme.itemCategory="Weapons";
        draw(8);
        assert(requests.size()==2&&window.Stopped&&window.CancelGeneration==stoppedGeneration);

        window.Stopped=false;accept=false;
        draw(8);
        assert(requests.size()==3&&!window.Pending&&!window.LastError.empty());
        LazyCatalog::RemoteSubmit=savedSubmit;LazyCatalog::RemoteCancel=savedCancel;
        SpawnToolRequests::Generation=savedGeneration;
        window=savedWindow;ItemGridPicker::Bay=savedBay;theme=savedTheme;
    }
    for(const float paneWidth:{192.f,240.f,480.f})for(int frame=0;frame<3;++frame){
        begin();PS::HelpyImGuiTheme::BeginPanel("pagination",{paneWidth,120});ItemGridPicker::State page;page.PageIndex=1;
        const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
        ItemGridPicker::PageControls(page,80,false,false);assert(ImGui::GetItemRectMax().x<=right+1.f);
        PS::HelpyImGuiTheme::EndPanel();end();
    }
    {
        ItemGridPicker::State picker;char filter[257]{},selected[1025]{};LazyCatalog::State local;local.Started=true;
        const nlohmann::json catalog={{"Items",nlohmann::json::array()}};const bool previous=HelpyControllerInput::Selection.Controller;HelpyControllerInput::Selection.Controller=true;
        io.ConfigFlags|=ImGuiConfigFlags_NavEnableGamepad;io.BackendFlags|=ImGuiBackendFlags_HasGamepad;
        const auto draw=[&](bool editing=false){begin();ImGui::SetWindowFocus();if(editing)io.WantTextInput=true;
            ItemGridPicker::Render("thumb-selection",catalog,filter,sizeof(filter),selected,sizeof(selected),picker,1,true,true,false,false,false,0,&local);end();};
        draw();io.AddKeyEvent(ImGuiKey_GamepadL3,true);draw();assert(picker.MultiSelect&&HelpyControllerInput::ItemBayMultiSelect);draw();assert(picker.MultiSelect);
        io.AddKeyEvent(ImGuiKey_GamepadL3,false);draw();io.AddKeyEvent(ImGuiKey_GamepadL3,true);draw();assert(!picker.MultiSelect);
        io.AddKeyEvent(ImGuiKey_GamepadL3,false);draw();io.AddKeyEvent(ImGuiKey_GamepadL3,true);draw(true);assert(!picker.MultiSelect);
        io.AddKeyEvent(ImGuiKey_GamepadL3,false);draw();HelpyControllerInput::Selection.Controller=previous;
    }
    {
        ItemGridPicker::State picker;char filter[257]{},selected[1025]{};uint64_t revision=1;
        const auto liveTyping=HelpyImGuiTheme::Current.itemSearchAsYouType;HelpyImGuiTheme::Current.itemSearchAsYouType=false;
        LazyCatalog::State local;local.Started=true;const nlohmann::json catalog={{"Items",nlohmann::json::array()}};
        const auto draw=[&](bool focus=false){begin();if(focus)ImGui::SetKeyboardFocusHere();
            ItemGridPicker::Render("typing-regression",catalog,filter,sizeof(filter),selected,sizeof(selected),picker,revision++,true,false,false,false,true,0,&local);end();};
        io.AddFocusEvent(true);draw(true);draw();std::string expected;
        for(const auto c:std::string("fuel")){io.AddInputCharacter(c);draw();expected+=c;assert(filter==expected);}
        io.AddKeyEvent(ImGuiKey_Backspace,true);draw();assert(std::string(filter)=="fue");
        io.AddKeyEvent(ImGuiKey_Backspace,false);draw();io.AddInputCharacter('l');draw();assert(std::string(filter)=="fuel");
        for(int frame=0;frame<120;++frame){draw();assert(std::string(filter)=="fuel");}
        io.ClearInputKeys();io.ClearInputMouse();draw();assert(std::string(filter)=="fuel");
        HelpyImGuiTheme::Current.itemSearchAsYouType=liveTyping;
    }
    {namespace quick=RuneSchemaSettingsPanel;unsigned reads=0;
        quick::Remote=[&](const nlohmann::json&,nlohmann::json&){++reads;return false;};
        quick::Loaded=false;quick::Status.clear();
        // Display and Cache are local. Performance and Startup need the INI
        // snapshot, but a failed request must not be repeated on every frame.
        for(int section:{0,2}){quick::QuickSection=section;for(int frame=0;frame<3;++frame){begin();quick::QuickSettings();end();}}
        assert(reads==0);
        for(int section:{3,1}){
            quick::Status.clear();quick::QuickSection=section;const auto before=reads;
            for(int frame=0;frame<3;++frame){begin();quick::QuickSettings();end();}
            assert(reads==before+1);
        }
        assert(quick::ConfigGroup("helpyHudVersion")==0);
        quick::Accept({{"Document",{{"helpyHudVersion","1.0.7 HF1"}}},{"Editable",{{"/helpyHudVersion",""}}}});
        for(float width:{240.f,600.f}){
            begin();ImGui::BeginChild("HUD settings",{width,300});
            quick::Field("helpyHudVersion",quick::Draft["helpyHudVersion"],"/helpyHudVersion");
            ImGui::EndChild();end();
        }
        assert(reads==2&&quick::Patch().empty()&&HelpyEnvironment::HudReadyLabel=="RuneSchema 1.0.7 HF1");
        quick::Loaded=false;
        quick::QuickSection=0;quick::Status.clear();quick::Remote={};
        assert(quick::ConfigGroup("persistence")==1&&quick::ConfigGroup("quickLaunch")==1&&quick::ConfigGroup("registry")==2&&quick::ConfigGroup("network")==3&&quick::ConfigGroup("futureUnknownOption")==4);
    }
    {constexpr std::array labels{"Display","Startup","Cache","Performance","Saves"};int selected=0;ImVec2 target{};
        const auto draw=[&]{begin();PS::HelpyImGuiTheme::BeginPanel("narrow tabs",{175,180});float used=0;float previousY=0;bool wrapped=false;
            for(int i=0;i<int(labels.size());++i){if(HelpyMenu::Tab(labels[i],selected==i,used,150))selected=i;
                const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();assert(b.x-a.x<=150);if(previousY&&a.y>previousY)wrapped=true;previousY=a.y;
                if(i==3)target={(a.x+b.x)*.5f,(a.y+b.y)*.5f};}
            assert(wrapped);PS::HelpyImGuiTheme::EndPanel();end();};
        draw();io.AddMousePosEvent(target.x,target.y);draw();io.AddMouseButtonEvent(0,true);draw();io.AddMouseButtonEvent(0,false);draw();assert(selected==3);
    }
    begin();ImGui::Dummy({50,40});const auto sourceRect=ImGui::GetItemRectMin();const auto vertices=ImGui::GetForegroundDrawList()->VtxBuffer.Size;
    ImGui::GetIO().MousePos={639,479};DragFeedback::Held("Item","A very long held item name that wraps without changing its source layout");
    assert(ImGui::GetForegroundDrawList()->VtxBuffer.Size>vertices&&ImGui::GetMouseCursor()==ImGuiMouseCursor_Hand);
    assert(ImGui::GetItemRectMin().x==sourceRect.x&&ImGui::GetItemRectMin().y==sourceRect.y&&state.Queued.empty()&&submissions==0);end();
    const auto until=[&](auto ready){const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!ready()){assert(std::chrono::steady_clock::now()<deadline);const auto before=state.Textures.size();icons::Update();assert(state.Textures.size()<=before+icons::detail::MaxDiskBatch);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};
    const auto cached=[&](const std::string& icon){icons::Queue(icon,true);until([&]{return state.Textures.contains(icon);});};
    // Reproduce a tooltip opened from a tiny Save Editor table cell for many
    // frames. Width must be viewport-bounded and invariant, not self-shrinking.
    for(const ImVec2 viewport:std::array{ImVec2{640,480},ImVec2{760,560},ImVec2{1280,800}}){
        io.DisplaySize=viewport;float previous=0;
        for(int frame=0;frame<160;++frame){begin();PS::HelpyImGuiTheme::BeginPanel("tiny-cell",{18,90});
            HelpyImGuiTheme::BeginDetailsTooltip();
            const auto textLeft=ImGui::GetCursorScreenPos().x,textRight=textLeft+ImGui::GetContentRegionAvail().x;
            auto* draw=ImGui::GetWindowDrawList();const auto firstVertex=draw->VtxBuffer.Size;
            HelpyImGuiTheme::DetailsTextUnformatted(std::string(4096,'W').c_str());
            for(int i=firstVertex;i<draw->VtxBuffer.Size;++i)assert(draw->VtxBuffer[i].pos.x>=textLeft-2&&draw->VtxBuffer[i].pos.x<=textRight+2);
            const auto size=ImGui::GetWindowSize();if(frame>3){assert(size.x>=300&&size.x<=viewport.x&&size.y<=viewport.y);if(previous)assert(std::abs(size.x-previous)<1);previous=size.x;}
            HelpyImGuiTheme::EndDetailsTooltip();PS::HelpyImGuiTheme::EndPanel();end();
        }
    }io.DisplaySize={640,480};
    for(const ImVec2 anchor:std::array{ImVec2{300,120},ImVec2{0,420},ImVec2{580,420}}){
        for(int frame=0;frame<6;++frame){begin();ImGui::SetCursorScreenPos(anchor);ImGui::Dummy({60,24});
            const auto minimum=ImGui::GetItemRectMin(),maximum=ImGui::GetItemRectMax();
            HelpyImGuiTheme::BeginDetailsTooltip();
            const float textCenter=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x*.5f,startX=ImGui::GetCursorPosX();
            HelpyImGuiTheme::DetailsTextUnformatted("Common RuneSchema switches without leaving Home.\nHome.");
            const auto textMin=ImGui::GetItemRectMin(),textMax=ImGui::GetItemRectMax();
            assert(std::abs((textMin.x+textMax.x)*.5f-textCenter)<1&&ImGui::GetCursorPosX()==startX);
            HelpyImGuiTheme::DetailsTextDisabled("%s","Centered secondary details");
            HelpyImGuiTheme::DetailsTextColored({1,1,0,1},"%s","Centered warning details");
            const auto position=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
            if(frame>2){assert(position.x>=0&&position.x+size.x<=640&&position.y>=0&&position.y+size.y<=480);
                if(anchor.x==300)assert(std::abs(position.x+size.x*.5f-(minimum.x+maximum.x)*.5f)<1);
                if(anchor.y==420)assert(position.y+size.y<=minimum.y);}
            HelpyImGuiTheme::EndDetailsTooltip();end();
        }
    }
    // Draw-list controls must anchor to their own bounds, never the last widget.
    for(const bool covered:{false,true})for(int frame=0;frame<8;++frame){
        io.MousePos={420,180};begin();ImGui::SetCursorScreenPos({16,50});ImGui::Dummy({40,20});
        const auto previous=ImGui::GetItemRectMin();
        HelpyLoadingIndicator::Draw({420,180},12,HelpyImGuiTheme::Current,"Checking cache and mounted sources","Stage: checking-cache\nCatalogue records checked: 0 (unknown total)");
        assert(ImGui::GetItemRectMin().x==previous.x&&ImGui::GetItemRectMin().y==previous.y);
        ImGuiWindow* tooltip=nullptr;for(auto* window:GImGui->Windows)if(window->Active&&(window->Flags&ImGuiWindowFlags_Tooltip))tooltip=window;
        if(frame>3){if(covered)assert(!tooltip);else{assert(tooltip);assert(std::abs(tooltip->Pos.x+tooltip->Size.x*.5f-420)<1);assert(tooltip->Pos.y>192&&tooltip->Pos.x>=0&&tooltip->Pos.x+tooltip->Size.x<=640);}}
        ImGui::End();
        if(covered){ImGui::SetNextWindowPos({350,130});ImGui::SetNextWindowSize({140,100});ImGui::Begin("hover blocker",nullptr,ImGuiWindowFlags_NoSavedSettings);ImGui::TextUnformatted("Covers the loading ring");ImGui::End();}
        ImGui::EndFrame();assert(GImGui->ErrorCountCurrentFrame==0);
    }
    io.MousePos={-100,-100};
    begin();
    assert(!icons::Draw("clipped",{900,900},{950,950},true));
    assert(state.Queued.empty());
    icons::Queue("waiting",true);icons::Update();assert(submissions==0); // source identity unavailable
    end();
    HelpySourceCache::Current.Key="icon-demand-fixture";
    begin();icons::Update();assert(submissions==0&&state.Queued.empty()); // no longer visible
    for(int i=0;i<80;++i){const auto icon="visible-"+std::to_string(i);state.DiskChecked.insert(icon);icons::Queue(icon,true);}
    assert(state.Queued.size()==32);icons::Update();assert(submissions==icons::detail::MaxActiveRemote&&state.Pending.size()==icons::detail::MaxActiveRemote);
    const auto initialFlight=submissions;
    assert(state.NextSubmit<=std::chrono::steady_clock::now());
    state.NextSubmit={};icons::Update();assert(submissions==initialFlight); // Bounded queued requests; the game still captures one icon at a time.
    const auto accepted=state.Pending;const auto active=*accepted.begin();end();
    begin();
    for(const auto& icon:accepted)replies.push_back({{"Icon",icon},{"Status","Error"},{"Retryable",true},{"Error","blank item icon"}});
    icons::Update();state.NextSubmit={};icons::Update();
    assert(submissions==initialFlight&&state.Pending.empty()&&state.Queued.empty()); // retries off-screen are discarded
    // A visible icon may retry, but never loop indefinitely while idle.
    state.DiskChecked.insert(active);icons::Queue(active,true);state.NextSubmit={};icons::Update();assert(submissions==initialFlight+1);
    replies.push_back({{"Icon",active},{"Status","Error"},{"Retryable",true},{"Error","blank item icon"}});
    icons::Update();state.NextSubmit={};icons::Update();assert(submissions==initialFlight+2);
    replies.push_back({{"Icon",active},{"Status","Error"},{"Retryable",true},{"Error","blank item icon"}});
    icons::Update();assert(state.Failed.contains(active)&&state.RetryAt.empty());
    state.NextSubmit={};icons::Queue(active,true);icons::Update();assert(submissions==initialFlight+2);
    icons::RetryFailed();state.DiskChecked.insert(active);icons::Queue(active,true);icons::Update();assert(submissions==initialFlight+3);
    end();
    // A source-scoped disk hit must install pixels without asking the engine
    // to render again. A cached file cannot stand in for source registration.
    HelpyEnvironment::Configure({{"DedicatedServer",true},{"NativeIconCaptureAvailable",true}});
    assert(HelpyEnvironment::Server()&&!HelpyEnvironment::NativeIconCaptureAvailable);
    icons::InvalidateSource();HelpySourceCache::Current={};HelpySourceCache::Current.Authoritative=true;
    HelpySourceCache::Current.Key="0123456789abcdef";HelpySourceCache::Current.SourceKeys={{"game","abcdef0123456789"}};
    const std::string cachedIcon="/Game/Art/Test/T_Cached.T_Cached";
    const auto file=icons::detail::DiskFile(cachedIcon);std::filesystem::create_directories(file.parent_path());
    const uint32_t iconWidth=64,iconHeight=64,iconBytes=iconWidth*iconHeight*4;
    std::vector<unsigned char> iconPixels(iconBytes,255);
    {std::ofstream output(file,std::ios::binary);output.write("RSI3",4);output.write(reinterpret_cast<const char*>(&iconWidth),4);
        output.write(reinterpret_cast<const char*>(&iconHeight),4);output.write(reinterpret_cast<const char*>(&iconBytes),4);
        output.write(reinterpret_cast<const char*>(iconPixels.data()),iconPixels.size());}
    const auto requestsBeforeDiskHit=submissions;
    begin();icons::Queue(cachedIcon,true);icons::Update();
    until([&]{return state.Textures.contains(cachedIcon);});
    assert(submissions==requestsBeforeDiskHit&&state.Textures.contains(cachedIcon));
    auto* retained=state.Textures.at(cachedIcon);
    // A pack update affecting another path must not flash resident icons.
    icons::InvalidateIcons({"/Game/Art/Test/T_Other.T_Other"});
    assert(state.Textures.at(cachedIcon)==retained);
    HelpySourceCache::Current.SourceKeys["newsource"]="1234567890abcdef";
    icons::InvalidateSource(true);
    assert(state.Textures.at(cachedIcon)==retained); // no flash/re-render for an unrelated source addition
    HelpySourceCache::Current.SourceKeys["game"]="fedcba0987654321";
    icons::InvalidateSource(true);assert(!state.Textures.contains(cachedIcon));
    HelpySourceCache::Current.SourceKeys["game"]="abcdef0123456789";
    cached(cachedIcon);assert(state.Textures.contains(cachedIcon));
    icons::InvalidateIcons({cachedIcon});assert(!state.Textures.contains(cachedIcon));
    cached(cachedIcon);assert(state.Textures.contains(cachedIcon));
    assert(submissions==requestsBeforeDiskHit); // refreshed pixels still bypass engine captures
    const bool previouslyExternal=PluginRuntimeServices::ExternalDesktop;const auto previousGamePid=PluginRuntimeServices::GameProcessId.load();
    PluginRuntimeServices::ExternalDesktop=true;PluginRuntimeServices::GameProcessId=0;
    icons::InvalidateIcons({cachedIcon});cached(cachedIcon);assert(state.Textures.contains(cachedIcon)&&submissions==requestsBeforeDiskHit);
    PluginRuntimeServices::ExternalDesktop=previouslyExternal;PluginRuntimeServices::GameProcessId=previousGamePid;
    // First-open client page: cached thumbnails load off-thread with bounded uploads,
    // without entering the single-flight engine capture queue, even though
    // native captures are available and the normal queue has a 32-entry cap.
    HelpyEnvironment::Configure({{"DedicatedServer",false},{"Storefront","Steam/Epic"},{"Platform","Steam"},{"NativeIconCaptureAvailable",true}});
    assert(HelpyEnvironment::NativeIconCaptureAvailable);
    HelpySourceCache::Current.Provisional=true;
    std::vector<std::string> pageIcons;
    for(int i=0;i<40;++i){const auto icon="/Game/Art/Test/T_FirstOpen_"+std::to_string(i)+".T_FirstOpen_"+std::to_string(i);
        const auto target=icons::detail::DiskFile(icon);std::filesystem::create_directories(target.parent_path());std::filesystem::copy_file(file,target,std::filesystem::copy_options::overwrite_existing);
        pageIcons.push_back(icon);}
    end();const auto pageStarted=std::chrono::steady_clock::now();unsigned pageFrames=0;
    while(std::any_of(pageIcons.begin(),pageIcons.end(),[&](const auto& icon){return !state.Textures.contains(icon);})){
        assert(++pageFrames<=12);begin();for(const auto& icon:pageIcons)icons::Queue(icon,true);
        const auto before=state.Textures.size();icons::Update();assert(state.Textures.size()<=before+icons::detail::MaxDiskBatch);end();
        assert(icons::detail::WaitDiskIdle(std::chrono::seconds(5)));
    }
    std::cout<<"Cached page: 40 pictures in "<<pageFrames<<" UI frames / "<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-pageStarted).count()<<" ms; native submissions="<<submissions-requestsBeforeDiskHit<<".\n";
    begin();for(const auto& icon:pageIcons)icons::Queue(icon,true);icons::Update();assert(state.DiskActive.empty()&&state.DiskQueue.empty());
    icons::Update();assert(submissions==requestsBeforeDiskHit&&state.Pending.empty()&&state.Queued.empty());
    const std::string provisionalMissing="/Game/Art/Test/T_ProvisionalMiss.T_ProvisionalMiss";
    icons::Queue(provisionalMissing,true);state.NextSubmit={};icons::Update();
    until([&]{return state.DiskChecked.contains(provisionalMissing);});
    assert(submissions==requestsBeforeDiskHit&&state.Pending.empty()&&state.Queued.contains(provisionalMissing));
    // Leave the guarded request queued only until the next verified demand.
    state.High.clear();state.Normal.clear();state.Queued.clear();HelpySourceCache::Current.Provisional=false;
    // Imported pixels can arrive after a visible miss was queued. Dispatch
    // must recheck AppData instead of asking the game to capture them again.
    const std::string arrivedIcon="/Game/Art/Test/T_Arrived.T_Arrived";
    icons::Queue(arrivedIcon,true);assert(state.Queued.contains(arrivedIcon));
    std::filesystem::copy_file(file,icons::detail::DiskFile(arrivedIcon),std::filesystem::copy_options::overwrite_existing);
    state.NextSubmit={};icons::Update();until([&]{return state.Textures.contains(arrivedIcon);});assert(submissions==requestsBeforeDiskHit&&state.Pending.empty());
    // A newly discovered unrelated source must not cancel and resubmit work
    // already accepted for an unchanged source, or reset its retry history.
    const std::string pendingIcon="/Game/Art/Test/T_Pending.T_Pending";
    icons::Queue(pendingIcon,true);state.NextSubmit={};icons::Update();
    until([&]{return state.Pending.contains(pendingIcon);});
    assert(state.Pending.contains(pendingIcon)&&submissions==requestsBeforeDiskHit+1);
    const std::string queuedIcon="/Game/Art/Test/T_Queued.T_Queued";
    icons::Queue(queuedIcon,true);state.Attempts[queuedIcon]=1;
    HelpySourceCache::Current.SourceKeys["unrelated"]="aaaabbbbccccdddd";
    icons::InvalidateSource(true);assert(state.Pending.contains(pendingIcon)&&state.Queued.contains(queuedIcon)&&state.Attempts.at(queuedIcon)==1);
    state.NextSubmit={};icons::Update();assert(submissions==requestsBeforeDiskHit+1);
    HelpySourceCache::Current.SourceKeys["game"]="1111222233334444";
    icons::InvalidateSource(true);assert(!state.Pending.contains(pendingIcon)&&!state.Queued.contains(queuedIcon)&&!state.Attempts.contains(queuedIcon));
    HelpySourceCache::Current.SourceKeys["game"]="abcdef0123456789";
    {   // Disk-wait head-of-line non-blocking, per-icon transient cooldown/auto-recovery,
        // pending watchdog recovery, and single-frame disk-miss draining.
        const std::string diskBusy="/Game/Art/Test/T_DiskBusy.T_DiskBusy",diskReady="/Game/Art/Test/T_DiskReady.T_DiskReady";
        state.DiskActive.insert(diskBusy);state.DiskChecked.insert(diskReady);
        icons::Queue(diskBusy,true);icons::Queue(diskReady,true);
        state.NextSubmit={};icons::Update();
        assert(state.Pending.contains(diskReady)&&state.PendingSince.contains(diskReady)&&state.Queued.contains(diskBusy));
        state.DiskActive.erase(diskBusy);state.Queued.erase(diskBusy);std::erase(state.High,diskBusy);
        // Orphaned pending watchdog frees a stuck slot after PendingTimeout.
        state.PendingSince[diskReady]=std::chrono::steady_clock::now()-icons::detail::PendingTimeout-std::chrono::seconds(1);
        icons::Update();
        assert(!state.Pending.contains(diskReady)&&!state.PendingSince.contains(diskReady)&&state.Queued.contains(diskReady));
        state.Queued.erase(diskReady);std::erase(state.High,diskReady);state.IconCooldown.erase(diskReady);state.Attempts.erase(diskReady);
        // Transient timeout uses per-icon cooldown (never stalling healthy icons) and schedules RetryAt after 5 attempts.
        const std::string flaky="/Game/Art/Test/T_Flaky.T_Flaky",healthy="/Game/Art/Test/T_Healthy.T_Healthy";
        state.DiskChecked.insert(flaky);state.DiskChecked.insert(healthy);
        icons::Queue(flaky,true);state.NextSubmit={};icons::Update();assert(state.Pending.contains(flaky));
        replies.push_back({{"Icon",flaky},{"Status","Error"},{"Retryable",true},{"Error","Item icon texture warm-up timed out"}});
        icons::Queue(healthy,true);icons::Update();
        assert(state.IconCooldown.contains(flaky)&&state.Pending.contains(healthy)&&!state.Pending.contains(flaky));
        replies.push_back({{"Icon",healthy},{"Status","World changed"}}); // clean reset tested separately below
        replies.pop_back();state.Pending.erase(healthy);state.PendingSince.erase(healthy);
        for(int attempt=2;attempt<=5;++attempt){
            state.IconCooldown.erase(flaky);icons::Queue(flaky,true);icons::Update();assert(state.Pending.contains(flaky));
            replies.push_back({{"Icon",flaky},{"Status","Error"},{"Retryable",true},{"Error","Item icon texture warm-up timed out"}});
            icons::Update();
        }
        assert(state.Failed.contains(flaky)&&state.RetryAt.contains(flaky));
        state.RetryAt[flaky]=std::chrono::steady_clock::now()-std::chrono::seconds(1);
        icons::Update();
        assert(!state.Failed.contains(flaky)&&!state.RetryAt.contains(flaky));
        // Disk cache misses drain in a single PollDisk pass instead of consuming GPU upload slots.
        const auto fp=HelpySourceCache::Fingerprint("/Game/Art/Test/T_Miss_0.T_Miss_0");
        for(int i=0;i<20;++i)state.DiskReady.push_back({"/Game/Art/Test/T_Miss_"+std::to_string(i)+".T_Miss_"+std::to_string(i),fp,{},state.DiskEpoch,0,0,{},false,false});
        icons::Update();
        assert(state.DiskReady.empty()&&state.DiskChecked.contains("/Game/Art/Test/T_Miss_19.T_Miss_19"));
    }
    const auto requestsAfterSourceChecks=submissions;
    HelpyEnvironment::Configure({{"DedicatedServer",true}});
    assert(icons::detail::DiskFile("/NotRegistered/Art/T_Stale.T_Stale").empty());
    assert(!icons::detail::Install("/Game/Art/Test/T_Wrong.T_Wrong",file));
    state.NextSubmit={};icons::Queue("/NotRegistered/Art/T_Stale.T_Stale",true);icons::Update();
    assert(submissions==requestsAfterSourceChecks&&state.Pending.empty()&&state.Failed.empty());
    icons::Queue("/Game/Art/Test/T_NotCached.T_NotCached",true);icons::Update();until([&]{return state.DiskActive.empty()&&state.DiskQueue.empty()&&state.DiskReady.empty();});
    assert(submissions==requestsAfterSourceChecks&&state.Pending.empty()&&state.Queued.empty()&&state.Failed.empty());
    end();
    unsigned accountingResets=0;icons::RemoteResetAccounting=[&]{++accountingResets;};
    {const auto cache=HelpySourceCache::Directory(false);const std::string path="/Game/Art/Test/T_Presentation.T_Presentation";
        std::vector<char> bytes(20,100);std::memcpy(bytes.data(),"RSI3",4);const uint32_t dimensions[]{1,1,4};std::memcpy(bytes.data()+4,dimensions,12);
        HelpyPresentationCache::Group group;group.Owner="core";group.Locale=CacheBundleStore::Locale();group.Fingerprint=std::string(64,'c');group.Icons[path]={{"SHA256",HelpyIconPack::Hash(bytes)},{"Bytes",uint64_t(bytes.size())}};
        HelpyPresentationCache::Commit(cache,{group},1024*1024,[&](const auto&){return bytes;});
        HelpySourceCache::Current={};icons::InvalidateSource();const auto before=submissions;
        begin();cached(path);assert(submissions==before&&state.TextureSourceKeys.at(path)=="presentation");
        auto* texture=state.Textures.at(path);icons::InvalidateSource(true);assert(state.Textures.at(path)==texture);end();
    }
    assert(!icons::RemoveDiskFolder(HostServices::CacheDirectory()));
    assert(!icons::RemoveDiskFolder(HostServices::CacheDirectory()/"unrelated"));
    assert(std::filesystem::exists(file));
    const auto diskUsage=icons::ScanDiskStats(icons::ActiveDiskFolder());assert(diskUsage.Files>=1&&diskUsage.Bytes>=std::filesystem::file_size(file));
    assert(icons::CleanDiskCache()&&accountingResets==1&&!std::filesystem::exists(file));
    icons::RemoteResetAccounting={};
    icons::Shutdown();icons::ReleaseTextures();assert(state.Textures.empty()&&state.RetiredTextures.empty());ImGui::DestroyContext();
    {
        TrackedImGuiAllocations allocations;
        for(int cycle=0;cycle<50;++cycle){
            ImGui::CreateContext();ImGui::GetIO().IniFilename=nullptr;
            auto* texture=IM_NEW(ImTextureData)();texture->Create(ImTextureFormat_RGBA32,16,16);texture->RefCount=1;texture->SetStatus(ImTextureStatus_OK);
            texture->BackendUserData=&allocations;ImGui::RegisterUserTexture(texture);state.Textures["fixture"]=texture;state.Failed.insert("old miss");state.WantedFrame["old row"]=1;
            // A read left with the persistent reader thread: Shutdown stops and joins it and drops the request.
            {icons::detail::DiskBatch read;read.Reads.push_back({"in-flight","",{},state.DiskEpoch});state.DiskActive.insert("in-flight");assert(icons::detail::SubmitRead(read));}
            icons::Shutdown();assert(state.DiskActive.empty()&&!icons::detail::Reader().Worker.joinable()&&icons::detail::Reader().Jobs.empty()&&icons::detail::Reader().Done.empty()&&state.Textures.empty());
            icons::ReleaseTextures();assert(state.RetiredTextures.size()==1); // GPU ownership must be released first.
            texture->BackendUserData=nullptr;texture->SetStatus(ImTextureStatus_Destroyed);
            icons::ReleaseTextures();assert(state.RetiredTextures.empty()&&state.Failed.empty()&&state.WantedFrame.empty());
            ImGui::DestroyContext();assert(allocations.Live.empty());
        }
        std::cout<<"50 renderer lifecycles: zero outstanding ImGui allocations after each shutdown.\n";
    }
    HelpyEnvironment::Configure(nlohmann::json::object());
    return 0;
}
int main(){try{return Run();}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
