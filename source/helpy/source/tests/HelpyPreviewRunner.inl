// Extracted from HelpyStandaloneWindow.cpp; compiled only for HELPY_PREVIEW test targets.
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
            if(request.contains("TerrainProjection"))throw std::runtime_error("The normal world map requested a terrain survey");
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
        }else if(capture&&std::getenv("RUNESCHEMA_VAULT_REVIEW")){
            namespace vault=RecoveryVaultPanel;
            namespace hooks=HelpyPreviewHooks;
            std::filesystem::create_directories(output);
            PreviewSelectSections=true;SplashEntered=true;CurrentPage=Page::Items;ItemsWorkspaceSubTab=1;
            for(int i=0;i<6;++i)RenderFrame();
            vault::Initialized=true;vault::Online=true;
            vault::KnownCatalogGeneration=SpawnToolRequests::CurrentGeneration();
            vault::NeedLiveInventoryRead=false;vault::LiveInvReqId=0;
            vault::LeftItems.clear();vault::Vault={};vault::Status.clear();
            vault::NextVaultWatchCheck=std::chrono::steady_clock::time_point::max();
            vault::LivePlayer player;
            player.Name="Test character";player.Path="preview-player";player.Local=true;
            vault::Players={player};vault::SelectedLeftSourceId="live:"+player.Path;
            vault::Vault.Shared.BoxCount=1;
            for(int i=0;i<16;++i){
                vault::LeftItem left;
                left.Key="L"+std::to_string(i);left.ItemData=left.Key;left.Live=true;left.Count=i+2;
                left.DisplayName=i==0?"Ash logs":i==1?"Silver ore":"Rune "+std::to_string(i);
                left.Category="Resources";left.RawLiveRow=items[i];
                left.RawLiveRow["Name"]=left.DisplayName;left.Group="Inventory";
                vault::LeftItems.push_back(left);
                RecoveryVaultFile::VaultEntry entry;
                entry.VaultId="V"+std::to_string(i);entry.ItemData=entry.VaultId;entry.Slot=i;
                entry.DisplayName=i==0?"Bronze sword":"Shield "+std::to_string(i);
                entry.Count=i+1;entry.AssetPath="/Game/Test/"+entry.VaultId;
                entry.CustomTags.push_back(i%2?"Trade":"Gear");
                vault::Vault.Shared.Items.push_back(entry);
            }
            vault::Vault.Items=vault::Vault.Shared.Items;
            ++vault::VaultDataRevision;
            hooks::MouseEnabled=true;hooks::Mouse={-100,-100};
            auto frame=[&]{for(int i=0;i<4;++i)RenderFrame();};
            auto shot=[&](const char* name){PreviewCapture=output/name;RenderFrame();PreviewCapture.clear();};
            auto center=[&](const std::string& name){
                if(!hooks::Navigation.contains(name))throw std::runtime_error("Missing control "+name);
                auto r=hooks::Navigation.at(name);return ImVec2((r.x+r.z)*.5f,(r.y+r.w)*.5f);
            };
            auto drag=[&](const std::string& from,const std::string& to,const std::string& id){
                hooks::Mouse=center(from);frame();hooks::MouseDown=true;RenderFrame();
                hooks::Mouse.x+=12;RenderFrame();hooks::Mouse=center(to);hooks::Navigation.erase("Pending"+id);frame();
                if(!hooks::Navigation.contains("Pending"+id))throw std::runtime_error("No hover preview for "+id);
                if(vault::StagedDepositKeys.contains(id)||vault::StagedWithdrawIds.contains(id)||vault::StagedTrashVaultIds.contains(id))
                    throw std::runtime_error("Hover committed a move");
                shot(("hover-"+id+".png").c_str());hooks::MouseDown=false;RenderFrame();hooks::Mouse={-100,-100};frame();
            };
            frame();shot("vault.png");
            drag("CardL0","CardV0","L0");
            if(!vault::StagedDepositKeys.contains("L0"))throw std::runtime_error("Deposit was not staged");
            drag("CardV0","CardL0","V0");
            if(!vault::StagedWithdrawIds.contains("V0"))throw std::runtime_error("Withdrawal was not staged");
            shot("staged.png");
            vault::StateFilter=vault::VaultState::Pending;vault::LeftPendingOnly=true;
            hooks::Navigation.clear();frame();shot("pending.png");
            if(!hooks::Navigation.contains("CardV0")||hooks::Navigation.contains("CardV1")||hooks::Navigation.contains("CardL1"))
                throw std::runtime_error("Pending filter mismatch");
            vault::StateFilter=vault::VaultState::Any;vault::LeftPendingOnly=false;
            vault::VaultTagFilter="Trade";hooks::Navigation.clear();frame();
            if(hooks::Navigation.contains("CardV0")||!hooks::Navigation.contains("CardV1"))throw std::runtime_error("Tag filter mismatch");
            vault::VaultTagFilter="All";frame();
            hooks::Mouse=center("PendingL0");RenderFrame();hooks::MouseDown=true;RenderFrame();hooks::MouseDown=false;frame();
            if(!vault::StagedDepositKeys.empty()||!vault::StagedWithdrawIds.contains("V0"))throw std::runtime_error("Individual undo failed");
            drag("CardV1","VaultTrash","V1");
            if(!vault::StagedTrashVaultIds.contains("V1")||vault::Vault.Shared.Items.size()!=16||vault::LeftItems.size()!=16||vault::LiveTransfer.Active)
                throw std::runtime_error("Staging changed data");
            shot("trash.png");vault::ClearStagedAndSelections();
            std::ofstream(output/"render-result.txt")<<"PASS: hover, deposit, withdraw, filters, undo and trash without confirming.";
        }else if(capture&&std::getenv("RUNESCHEMA_QUICK_ACTIONS_REVIEW")){
            std::filesystem::create_directories(output);PreviewSelectSections=true;SplashEntered=true;CurrentPage=Page::Home;
            HelpyPreviewHooks::MouseEnabled=true;HelpyPreviewHooks::Mouse={-100,-100};
            const auto frames=[&]{for(int i=0;i<6;++i)RenderFrame();};
            const auto click=[&](ImVec4 rect){
                if(rect.z<=rect.x||rect.w<=rect.y)throw std::runtime_error("Quick Actions control did not render");
                HelpyPreviewHooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};
                HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::MouseDown=true;RenderFrame();HelpyPreviewHooks::MouseDown=false;frames();HelpyPreviewHooks::Mouse={-100,-100};
            };
            frames();PreviewCapture=output/"home.png";RenderFrame();PreviewCapture.clear();
            namespace recovery=SaveRecoveryPanel;
            recovery::Initialized=true;recovery::Platform="steam";recovery::Current={};
            SaveCleanupAttribution::CleanupReceiptEvent receipt;
            receipt.Scope="Character";receipt.TargetId="0123456789abcdef0123456789abcdef";
            receipt.TargetName="Preview character";receipt.TotalRemoved=2;receipt.KeptByRSSaves=true;
            receipt.Items={{"Inventory","Item_A","Example staff","Example mod"},{"Skill","Skill_B","Example skill","Example mod"}};
            recovery::Current.CleanupHistory={receipt};recovery::NarrowSection=1;
            click(HelpyPreviewHooks::Navigation.at("Cleanup"));
            if(CurrentPage!=Page::Items||ItemsWorkspaceSubTab!=2||RecoveryVaultPanel::SaveManagementTab!=0)
                throw std::runtime_error("Home cleanup shortcut opened the wrong workspace");
            click(HelpyPreviewHooks::Navigation.at("CleanupSelect"));
            if(recovery::CleanupSelection.size()!=2)throw std::runtime_error("Cleanup multi-selection failed");
            PreviewCapture=output/"cleanup.png";RenderFrame();PreviewCapture.clear();
            click(HelpyPreviewHooks::Navigation.at("CleanupActions"));
            click(HelpyPreviewHooks::Navigation.at("CleanupEdit"));
            PreviewCapture=output/"cleanup-edit.png";RenderFrame();PreviewCapture.clear();
            click(HelpyPreviewHooks::Navigation.at("CleanupCancel"));
            if(recovery::Busy())throw std::runtime_error("Cancelling an edit started a save operation");
            CurrentPage=Page::Home;frames();click(PreviewHomeQuick);
            if(!ImGui::IsPopupOpen("Home quick settings",ImGuiPopupFlags_AnyPopupId)||RuneSchemaSettingsPanel::QuickSection!=-1)throw std::runtime_error("Home must open Quick Actions first");
            for(const auto* label:{"Save Bypass by default","Advanced logging","Archive session logs","Automatic reflection mappings","Authoring tools"})if(!HelpyPreviewHooks::AuthoringButtons.contains(label))throw std::runtime_error(std::string("Quick action missing: ")+label);
            PreviewCapture=output/"quick-actions-bounds.png";RenderFrame();PreviewCapture.clear();
            if(PreviewHomeQuickPopup.x<0||PreviewHomeQuickPopup.y<0||PreviewHomeQuickPopup.z>ImGui::GetIO().DisplaySize.x||PreviewHomeQuickPopup.w>ImGui::GetIO().DisplaySize.y)throw std::runtime_error("Quick Actions escaped the viewport: "+std::to_string(PreviewHomeQuickPopup.x)+","+std::to_string(PreviewHomeQuickPopup.y)+","+std::to_string(PreviewHomeQuickPopup.z)+","+std::to_string(PreviewHomeQuickPopup.w)+" in "+std::to_string(ImGui::GetIO().DisplaySize.x)+","+std::to_string(ImGui::GetIO().DisplaySize.y));
            PreviewCapture=output/"quick-actions.png";RenderFrame();PreviewCapture.clear();
            for(const auto* tab:{"Display","Startup","Cache","Performance","Saves","HUD","Controllers","Topics","Help"}){
                const auto key=std::string("helpy-settings/")+tab;if(!HelpyPreviewHooks::MenuTabs.contains(key))throw std::runtime_error("Quick-setting group missing: "+key);
                click(HelpyPreviewHooks::MenuTabs.at(key));
                if(!PageErrors[static_cast<size_t>(Page::Home)].empty())throw std::runtime_error(PageErrors[static_cast<size_t>(Page::Home)]);
            }
            click(HelpyPreviewHooks::MenuTabs.at("helpy-settings/Actions"));
            click(HelpyPreviewHooks::AuthoringButtons.at("Close quick settings"));
            if(ImGui::IsPopupOpen("Home quick settings",ImGuiPopupFlags_AnyPopupId))throw std::runtime_error("Quick Actions did not close");
            std::ofstream(output/"render-result.txt")<<"Home Quick Actions, every quick-settings group, popup bounds and close control passed.\n";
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
            const auto selectZone=[&](const char* title){
                click(HelpyPreviewHooks::AtlasZones);
                if(!HelpyPreviewHooks::AtlasZoneChoices.contains(title))throw std::runtime_error(std::string("Zone missing from dropdown: ")+title);
                click(HelpyPreviewHooks::AtlasZoneChoices.at(title));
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
               !MapAtlas::MatchesMainland(MapPanel::Data.Projection)||HelpyPreviewHooks::AtlasOutlinesDrawn||!MapPanel::Data.ShowLandmarks||
               !MapPanel::Data.Texture||MapPanel::Data.Texture->Status!=ImTextureStatus_OK)
                throw std::runtime_error("Native mainland atlas did not render");
            const auto good=MapPanel::Data.Snapshot;
            const auto texture=MapPanel::Data.Texture;
            const auto checkMap=[&]{
                frames();
                const auto& error=PageErrors[static_cast<size_t>(Page::Map)];
                if(!error.empty())throw std::runtime_error(error);
                if(MapPanel::Data.Texture!=texture||!MapPanel::Data.NativeProjection.Valid()||!MapPanel::Data.AtlasVisible)
                    throw std::runtime_error("Lost mainland during refresh");
            };
            MapPanel::Data.Next=MapPanel::Clock::now()+std::chrono::minutes(1);
            const auto assertCleanMap=[]{
                const auto* data=ImGui::GetDrawData();
                if(!data||!data->Valid)throw std::runtime_error("No atlas draw data");
                for(int i=0;i<data->CmdListsCount;++i)for(const auto& v:data->CmdLists[i]->VtxBuffer){
                    if(v.col==IM_COL32(235,185,45,24)||v.col==IM_COL32(225,45,40,115)||
                       v.col==IM_COL32(120,192,242,48)||v.col==IM_COL32(120,192,242,42)||
                       v.col==IM_COL32(156,216,255,240)||v.col==IM_COL32(156,216,255,235))
                        throw std::runtime_error("Teleport tint or custom discovery polygon obscures map art");
                }
            };
            const int priorOperation=MapPanel::Data.Operation;
            MapPanel::Data.Operation=2;
            checkMap();assertCleanMap();
            PreviewCapture=output/"atlas-teleport-clean.png";RenderFrame();PreviewCapture.clear();
            // Optional local capture: registered areas, live layer rows and a selected area key.
            if(const char* path=std::getenv("RUNESCHEMA_LAYER_FIXTURE");path&&*path){
                std::ifstream input(path);
                auto sample=nlohmann::json::parse(input);
                auto snapshot=good;
                snapshot["Registered"]=sample.at("Registered");
                snapshot["MapLayers"]=sample.at("MapLayers");
                auto& camera=MapPanel::Data;
                camera.ResetCamera();
                auto solo=snapshot;
                solo["Players"]=nlohmann::json::array({snapshot.at("Players").at(0)});
                solo["Players"][0].erase("IsLocal");
                solo["Players"][0]["Location"]={1076700,-1815100,312};
                MapPanel::ApplyMapSnapshot(solo);checkMap();
                // The reader is asynchronous. Wait only in the fixture before
                // asserting on the actual rendered map, without switching tabs.
                const auto firstFile=snapshot.at("MapLayers").at(0).at("File").get<std::string>();
                auto& initialLayer=MapPanel::AreaImages.at("rsi3:"+firstFile);
                if(initialLayer.Work.valid())initialLayer.Work.wait();
                checkMap();assertCleanMap();
                bool drawn=false;
                const auto* draws=ImGui::GetDrawData();
                if(initialLayer.Texture)for(int i=0;i<draws->CmdListsCount;++i)
                    for(const auto& cmd:draws->CmdLists[i]->CmdBuffer)
                        if(cmd.ElemCount&&cmd.GetTexID()==ImTextureRef(initialLayer.Texture).GetTexID())drawn=true;
                if(!drawn)
                    throw std::runtime_error("World artwork required opening a region first");
                const auto centered=camera.Projection.ToWorld(camera.Center);
                if(!camera.SoloFramed||std::abs(centered.X-1076700)>1||std::abs(centered.Y+1815100)>1||
                   camera.Zoom<=camera.View.FitZoom())throw std::runtime_error("Single player was not focused");
                PreviewCapture=output/"atlas-solo.png";RenderFrame();PreviewCapture.clear();
                if(snapshot.at("Players").size()<2)snapshot["Players"].push_back(solo.at("Players").at(0));
                MapPanel::ApplyMapSnapshot(snapshot);checkMap();
                if(!camera.PartyFramed||camera.AtlasTabs.Active!=MapAtlas::OverviewTab||
                   std::abs(camera.Zoom-camera.View.FitZoom())>.0001||!camera.Projection.Contains(MapAtlas::Mainland.Max)||
                   !camera.Projection.Contains({675001,-2392687}))throw std::runtime_error("Incomplete party overview");
                PreviewCapture=output/"atlas-full-world.png";RenderFrame();PreviewCapture.clear();
                const auto rect=HelpyPreviewHooks::Map;
                const auto oldCenter=camera.Center;
                HelpyPreviewHooks::Mouse={(rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f};RenderFrame();
                HelpyPreviewHooks::MouseDown=true;RenderFrame();
                HelpyPreviewHooks::Mouse.x+=30;HelpyPreviewHooks::Mouse.y-=18;RenderFrame();
                HelpyPreviewHooks::MouseDown=false;RenderFrame();HelpyPreviewHooks::Mouse={-100,-100};
                const auto panned=camera.Center;
                MapPanel::ApplyMapSnapshot(snapshot);checkMap();
                if(!(panned.X<oldCenter.X&&panned.Y>oldCenter.Y)||camera.Center.X!=panned.X||camera.Center.Y!=panned.Y||
                   camera.AtlasTabs.Active!=MapAtlas::OverviewTab||camera.HasPoint)throw std::runtime_error("Drag lost or activated a map target");
                click(HelpyPreviewHooks::AtlasOverview);
                if(camera.Center.X!=.5||camera.Center.Y!=.5)throw std::runtime_error("World map did not reframe");
                click(HelpyPreviewHooks::AtlasZones);
                if(!HelpyPreviewHooks::AtlasZoneChoices.contains("Forgotten Glade"))throw std::runtime_error("Missing island picker");
                PreviewCapture=output/"atlas-regions.png";RenderFrame();PreviewCapture.clear();
                click(HelpyPreviewHooks::AtlasZoneChoices.at("Forgotten Glade"));
                if(MapAtlas::Title(camera.AtlasTabs.Active)!="Forgotten Glade")throw std::runtime_error("Region selection failed");
                const auto tab=MapAtlas::RestoreModTab(MapAtlas::OverviewTab,sample.at("Key").get<std::string>());
                if(!MapAtlas::IsModTab(tab))throw std::runtime_error("Missing fixture island");
                MapPanel::Data.AtlasTabs.Requested=tab;checkMap();
                const auto& area=MapAtlas::ModArea(tab);
                const auto file=MapPanel::CookedLayerFile(MapAtlas::ArtworkFor(area));
                if(file.empty()||MapPanel::Data.AtlasTabs.Active!=tab)throw std::runtime_error("Wrong island layer");
                auto& state=MapPanel::AreaImages.at("rsi3:"+file);
                if(state.Work.valid())state.Work.wait();
                checkMap();assertCleanMap();
                if(!state.Texture)throw std::runtime_error("Fixture layer failed to upload");
                PreviewCapture=output/"atlas-cooked-clean.png";RenderFrame();PreviewCapture.clear();
                click(HelpyPreviewHooks::AtlasOverview);
                MapPanel::ApplyMapSnapshot(good);checkMap();
            }
            MapPanel::Data.Operation=priorOperation;
            click(HelpyPreviewHooks::AtlasTransportOutlines);
            if(!MapPanel::Data.ShowTransportOutlines||!HelpyPreviewHooks::AtlasOutlinesDrawn)
                throw std::runtime_error("Could not enable optional boundaries");
            MapPanel::ApplyMapSnapshot({{"Error","World still loading"}});
            checkMap();
            if(MapPanel::Data.Error.empty()||MapPanel::Data.Snapshot.contains("CanBuildAndTeleport"))
                throw std::runtime_error("Failed map refresh retained stale travel permissions");
            auto bad=good;bad["Image"]["File"]="missing-map-fixture.rsmap";
            MapPanel::ApplyMapSnapshot(bad);checkMap();
            if(MapPanel::Data.Snapshot.at("Image")!=good.at("Image"))throw std::runtime_error("Bad image replaced valid map");
            bad=good;bad["Projection"]=nullptr;
            MapPanel::ApplyMapSnapshot(bad);checkMap();
            bad=good;bad["MarkersScanning"]=nullptr;
            bad["Markers"]=nlohmann::json::array({nullptr,{{"Location",{0,nullptr}}},{{"Kind","Chest"},{"Location",{120000,82000,0}}}});
            bad["MapLayers"]=nlohmann::json::array({nullptr,{{"ZOrder",nullptr}}});
            MapPanel::ApplyMapSnapshot(bad);checkMap();
            if(MapPanel::Data.Snapshot.at("Markers").size()!=1||!MapPanel::Data.Error.empty())
                throw std::runtime_error("Map did not recover with valid markers");
            bad=good;bad["Image"]={{"Status","Pending"}};
            MapPanel::ApplyMapSnapshot(bad);checkMap();
            if(MapPanel::Data.Snapshot.at("Image")!=good.at("Image")||!MapPanel::Data.Snapshot.contains("Players"))
                throw std::runtime_error("Pending image lost current map or roster");
            auto island=MapAreas::ParseArea({
                {"Id","Offshore"},{"Title","Offshore island"},{"Overview",false},
                {"Min",{999000,-1858000}},{"Max",{1161000,-1772450}},
                {"MapLayer",{{"Texture","/Game/Mods/Island/T_RegionMap.T_RegionMap"}}}
            },"Island");
            if(!HelpyMiniMap::IncludeArea(island,true,{1076700,-1815100})||
               HelpyMiniMap::IncludeArea(island,false,{1076700,-1815100})||
               HelpyMiniMap::IncludeArea(island,true,{198000,91450}))
                throw std::runtime_error("Offshore minimap layer leaked into mainland overview or did not follow player");
            bad=good;
            bad["Registered"]={{"Revision",28},{"Areas",nlohmann::json::array({MapAreas::ToJson(island)})}};
            bad["MapLayers"]=nlohmann::json::array({{{"Texture",island.ActiveLayer()->Texture},{"File",mapFixture.string()},
                {"Min",{999000,-1858000}},{"Max",{1161000,-1772450}}}});
            MapPanel::ApplyMapSnapshot(bad);checkMap();
            if(MapPanel::CookedLayerFile(island)!=mapFixture.string()||MapAtlas::Registered.empty())
                throw std::runtime_error("Missing registered island artwork");
            MapPanel::Data.AtlasTabs.Requested=MapAtlas::FirstModTab;
            checkMap();
            if(MapAtlas::Title(MapPanel::Data.AtlasTabs.Active)!="Offshore island")throw std::runtime_error("Wrong offshore area selected");
            if(!MapPanel::Data.Projection.Contains({1076700,-1815100}))throw std::runtime_error("Offshore canvas lost landing point");
            assertCleanMap();
            // Simulate a failed first read, followed by an atomically committed
            // file. Exercise the normal async decode and real GPU upload.
            const auto delayed=output/"delayed-layer.rsicon";
            {std::ofstream truncated(delayed,std::ios::binary);truncated.write("RSI3",4);}
            auto& layerState=MapPanel::AreaImages["rsi3:"+delayed.string()];
            MapPanel::LiveLayerImage(delayed.string());
            if(!layerState.Work.valid())throw std::runtime_error("Layer read did not start");
            layerState.Work.wait();
            if(MapPanel::LiveLayerImage(delayed.string()).GetTexID()||layerState.Error.empty())
                throw std::runtime_error("Incomplete map layer was accepted");
            std::filesystem::copy_file(mapFixture,delayed,std::filesystem::copy_options::overwrite_existing);
            layerState.NextCheck={};
            MapPanel::LiveLayerImage(delayed.string());
            if(!layerState.Work.valid())throw std::runtime_error("Layer read never retried");
            layerState.Work.wait();
            if(!MapPanel::LiveLayerImage(delayed.string()).GetTexID())
                throw std::runtime_error("Completed layer did not reach the GPU");
            click(HelpyPreviewHooks::AtlasOverview);
            MapPanel::Data.Next={};checkMap();
            if(!MapPanel::Data.Snapshot.value("CanBuildAndTeleport",false))throw std::runtime_error("Good refresh did not restore map actions");
            click(HelpyPreviewHooks::MapMore);
            const auto more=HelpyPreviewHooks::MapMorePopup;
            if(more.z-more.x<std::min(HelpyImGuiTheme::Current.X(310),ImGui::GetIO().DisplaySize.x-24)||more.x<0||more.z>ImGui::GetIO().DisplaySize.x)
                throw std::runtime_error("Map More menu width is outside its usable range");
            PreviewCapture=output/"atlas-more.png";RenderFrame();PreviewCapture.clear();
            click(HelpyPreviewHooks::MapMore);
            const auto atlasCanvas=HelpyPreviewHooks::Map;
            const auto atlasParty=HelpyPreviewHooks::MapPartyWindow;
            if(atlasParty.x>=atlasCanvas.z){
                if(std::abs(atlasParty.y-atlasCanvas.y)>1||std::abs(atlasParty.w-atlasCanvas.w)>1)
                    throw std::runtime_error("Party sidebar does not align with the atlas");
            }else if(atlasParty.y<atlasCanvas.w)throw std::runtime_error("Party panel overlaps the atlas");
            PreviewCapture=output/"atlas-overview.png";RenderFrame();PreviewCapture.clear();
            if(HelpyPreviewHooks::AtlasPartyRegions["preview-player"]!="Fractured Plains")
                throw std::runtime_error("Mainland party label did not match Fractured Plains");
            MapPanel::Data.Snapshot["LiveRegions"]=nlohmann::json::array({{
                {"Path","/Preview/LiveRegion"},{"Name","Live game region"},
                {"Polygon",{{80000,50000},{240000,50000},{240000,150000},{80000,150000}}}}});
            frames();
            if(MapAtlas::SurfaceAreas.size()!=1||MapAtlas::RegionNameAt({198000,91450})!="Live game region"
                ||HelpyPreviewHooks::AtlasPartyRegions["preview-player"]!="Live game region")
                throw std::runtime_error("Live game regions did not update the atlas and party label");
            PreviewCapture=output/"atlas-live-regions.png";RenderFrame();PreviewCapture.clear();
            const auto normalProjection=MapPanel::Data.Projection.ToJson();
            MapPanel::Data.AtlasTabs.Following=true;frames();
            const auto normalZoom=MapPanel::Data.Zoom;
            MapPanel::Data.Snapshot["LiveRegions"].push_back({{"Path","/Preview/NorthernRegion"},{"Name","Northern external zone"},
                {"Polygon",{{500000,700000},{510000,700000},{510000,710000},{500000,710000}}}});
            atlasSample=MapProjection::Point{505000,705000};MapPanel::Data.Next={};frames();
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab||MapPanel::Data.Projection.ToJson()!=normalProjection||MapPanel::Data.Zoom!=normalZoom)
                throw std::runtime_error("Discovering or following an external zone changed the normal world map");
            selectZone("Northern external zone");
            if(MapAtlas::Title(MapPanel::Data.AtlasTabs.Active)!="Northern external zone")throw std::runtime_error("Discovered northern zone is not manually selectable");
            click(HelpyPreviewHooks::AtlasOverview);atlasSample.reset();MapPanel::Data.Next={};frames();
            MapPanel::Data.Snapshot.erase("LiveRegions");frames();
            if(MapAtlas::RegionNameAt({198000,91450})!="Live game region")throw std::runtime_error("An empty snapshot discarded the discovered game region");
            MapAtlas::SyncLiveRegions(nlohmann::json::array(),MapPanel::Data.AtlasTabs,true);frames();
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
            selectZone("Scorned Wilderness");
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
            if(!MapPanel::Data.AtlasTabs.Following||MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab)
                throw std::runtime_error("Follow player changed the selected world map");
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
            MapPanel::Data.AtlasTabs.Requested=MapAtlas::OverviewTab;atlasSample.reset();scornedPlayer=false;MapPanel::Data.Next={};frames();
            MapPanel::Data.Operation=0;
            HelpyMapCache::Current().Filters.Terrain=true;MapPanel::Data.Next={};frames();frames();
            if(!MapPanel::Data.AtlasVisible||MapPanel::Data.AtlasTabs.Active!=MapAtlas::OverviewTab||!MapPanel::Data.Texture||MapPanel::Data.Texture->Status!=ImTextureStatus_OK||HelpyPreviewHooks::TerrainCellsDrawn)throw std::runtime_error("A retained terrain preference replaced the normal world map");
            PreviewCapture=output/"normal-world-map.png";RenderFrame();PreviewCapture.clear();
            click(HelpyPreviewHooks::AtlasZones);PreviewCapture=output/"zone-dropdown.png";RenderFrame();PreviewCapture.clear();
            if(!HelpyPreviewHooks::AtlasZoneChoices.contains("Scorned Wilderness"))throw std::runtime_error("External zone missing from dropdown");
            click(HelpyPreviewHooks::AtlasZoneChoices.at("Scorned Wilderness"));
            if(MapPanel::Data.AtlasTabs.Active!=MapAtlas::ScornedTab)throw std::runtime_error("Dropdown did not select the external zone");
            click(HelpyPreviewHooks::AtlasOverview);
            HelpyMapCache::Current().Filters.Terrain=false;
            if(!std::getenv("RUNESCHEMA_MAP_REVIEW_ONLY")){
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
            }
            std::ofstream(output/"render-result.txt")<<"Normal world artwork, explicit zone dropdown and all "<<MapAtlas::TabCount
                <<" atlas tabs passed rendered world-coordinate clicks and player pins after pan and zoom. Transport filter, world-to-zone navigation, native Scorned art, inset routing, context actions, follow/manual override and Rasthin's Rest confirmation passed.\n";
        }else if(capture){
            if(!BrandTexture||!GameBrandTexture||!SteamTexture||!EpicTexture||!XboxTexture||!LoadingRingTexture||!SplashSprites[0].Texture||!SplashSprites[1].Texture||!SplashSprites[2].Texture)throw std::runtime_error("Packaged application, split logo, loading ring or platform logo failed to load");
            HelpyDiagnosticOverlay startupFixture;
            startupFixture.StartupLogos(ReadStartupPng("runeschema-icon.png"),ReadStartupPng("dragonwilds.png",true),ReadStartupPng("loading-ring.png"));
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
                recovery::Current.WorldRecovery=true;recovery::Section=1;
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
                if(RuneSchemaSettingsPanel::QuickSection!=-1||!Hooks::AuthoringButtons.contains("Advanced logging")||!Hooks::AuthoringButtons.contains("Save Bypass by default"))throw std::runtime_error("Home Quick Actions must expose common settings first");
                for(const auto* tab:{"Display","Startup","Cache","Performance","Saves","HUD","Controllers","Topics","Help"})if(!Hooks::MenuTabs.contains(std::string("helpy-settings/")+tab))throw std::runtime_error("Home Quick Actions lost a quick-settings group");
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
                HelpyMapCache::Current().Filters.Terrain=true;MapPanel::Data.Next={};for(int i=0;i<8;++i)RenderFrame();
                if(Hooks::TerrainCellsDrawn)throw std::runtime_error("The normal map started a terrain survey");
                HelpyMapCache::Current().Filters.Terrain=false;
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
                const auto accentBefore=HelpyImGuiTheme::Current.accent;auto* brandBefore=BrandTexture;auto* letterTexture=BrandAccentTexture;
                const auto epochBefore=HelpyRuntimePreferences::IconCacheEpoch.load();
                HelpyImGuiTheme::Current.accent={0.25f,0.65f,1.0f,1.0f};PreviewCapture=output/"logo-accent-blue.png";RenderFrame();PreviewCapture.clear();
                check(BrandTexture==brandBefore&&brandBefore&&BrandAccentTexture==letterTexture&&HelpyRuntimePreferences::IconCacheEpoch.load()==epochBefore,"Logo recoloring must reuse its texture and not invalidate item icons");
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
