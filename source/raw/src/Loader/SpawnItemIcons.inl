void DragonWildsSpawnLoader::PumpItemIcons(PS::WorkSlice& work) {
    if(PS::HelpyActivity::BackgroundAllowed(BulkIconJob.Active||PS::IconCacheBuild::HasWork())&&PS::HelpySourceCache::Requested.load()&&PS::SlowWork::Measure("helpy.sources.publish",[&]{return PS::HelpySourceCache::Poll(PS::HostServices::ModDirectory());})){
        const auto& sources=PS::HelpySourceCache::Current;size_t indexed=0,metadata=0,unavailable=0;
        for(const auto& [file,entry]:sources.Containers.items()){
            if(entry.value("Status",std::string{})=="Indexed")++indexed;
            else if(entry.value("Status",std::string{})=="MetadataOnly")++metadata;
            else {++unavailable;PS::Log<LogLevel::Verbose>(STR("[CACHE][PAK-DISCOVERY][UNAVAILABLE] {}: {}\n"),PS::ToWideSafe(file),PS::ToWideSafe(entry.value("Reason",std::string{})));}
        }
        PS::Log<LogLevel::Normal>(STR("[CACHE][PAK-DISCOVERY] {} containers indexed, {} native metadata-only, {} unavailable; {} exact package associations. Live item checks remain required; conflicting mount precedence stays unverified.\n"),
            indexed,metadata,unavailable,sources.ContainerAssets?sources.ContainerAssets->size():0);
    }
    if(!BulkIconJob.Active&&!PS::IconCacheBuild::HasWork()&&m_activeItemIcons.empty()&&!PS::ItemIconRequests::HasPending())return;
    if(!work.MayStart()||PS::SpawnToolRequests::Waiting.load())return;
    work.Started();
    auto* iconWorld=MenuIconWorld(m_readyWorld&&IsWorldStillLoaded(m_readyWorld)?m_readyWorld:nullptr);
    BulkIconJob.Tick(iconWorld,m_activeItemIcons.empty()&&!PS::ItemIconRequests::HasPending());
    // The bulk job owns its own capture; Helpy's requests no longer wait behind it.
    if(m_activeItemIcons.empty()&&!PS::ItemIconRequests::HasPending())return;
    const bool worldReady=iconWorld!=nullptr;PS::ItemIconRequests::SetAvailable(worldReady);
    static uint64_t iconRevision=1;
    if(!worldReady){
        if(!m_activeItemIcons.empty()&&PS::SpawnToolRequests::PushUpdate)
            PS::SpawnToolRequests::PushUpdate("icon",{{"Icon","*"},{"Status","World changed"}},++iconRevision);
        m_activeItemIcons.clear();PS::ItemIconThumbnail::Reset();return;
    }
    // Several icons are in flight at once. One waiting on a cold load, a
    // texture warm-up or its file write only holds its own slot; cached and
    // ready icons behind it are still answered this tick.
    constexpr std::size_t MaxActiveIcons=16;
    const auto frameDeadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(4);
    std::vector<std::string> newlyAdded;
    const auto refill=[&]{
        while(m_activeItemIcons.size()<MaxActiveIcons) {
            auto iconRequest=PS::ItemIconRequests::Take();if(!iconRequest)break;
            auto icon=iconRequest->value("Icon",std::string{});
            if(!icon.empty())newlyAdded.push_back(icon);
            m_activeItemIcons.push_back(std::move(icon));
        }
    };
    refill();
    if(!newlyAdded.empty()){PS::ItemIconThumbnail::PrefetchBatch(newlyAdded);newlyAdded.clear();}
    std::size_t visited=0;
    for(std::size_t slot=0;slot<m_activeItemIcons.size();) {
        if(visited++>0&&std::chrono::steady_clock::now()>=frameDeadline)break;
        const auto icon=m_activeItemIcons[slot];
        if(PS::HelpyIconTrace::Enabled())PS::HelpyIconTrace::Event("core-received",icon,"worldReady=true");
        nlohmann::json result;
        try {
            if(icon.empty())throw std::runtime_error("Item icon request did not contain an icon path");
            result=PS::ItemIconThumbnail::Render(iconWorld,icon);
            if(result.value("Status",std::string{})=="Pending"){++slot;continue;}
            if(PS::HelpyIconTrace::Enabled())PS::HelpyIconTrace::Event("core-render-ready",icon,"cacheHit="+(result.value("CacheHit",false)?std::string("true"):std::string("false"))+" file='"+result.value("File",std::string{})+"'");
        } catch(const std::exception& error) {
            PS::ItemIconThumbnail::Forget(icon);
            const auto message=std::string(error.what());
            result={{"Icon",icon},{"Status","Error"},{"Error",message},
                {"Retryable",PS::IconCapture::Retryable(message)}};
            if(PS::HelpyIconTrace::Enabled())PS::HelpyIconTrace::Event("core-render-error",icon,"error='"+message+"'");
            static std::set<std::string> diagnosed;
            if(diagnosed.size()<4096&&diagnosed.insert(icon).second)
                PS::Log<LogLevel::Warning>(STR("Helpy icon resolver: '{}' -> {}\n"),PS::ToWideSafe(icon.c_str()),PS::ToWideSafe(error.what()));
        }
        m_activeItemIcons.erase(m_activeItemIcons.begin()+static_cast<std::ptrdiff_t>(slot));
        PS::ItemIconRequests::Publish(result);
        if(PS::SpawnToolRequests::PushUpdate)PS::SpawnToolRequests::PushUpdate("icon",result,++iconRevision);
        refill();
    }
    if(!newlyAdded.empty())PS::ItemIconThumbnail::PrefetchBatch(newlyAdded);
    // Start next tick from a different icon so a slow one is never always first.
    if(m_activeItemIcons.size()>1)std::rotate(m_activeItemIcons.begin(),m_activeItemIcons.begin()+1,m_activeItemIcons.end());
}
