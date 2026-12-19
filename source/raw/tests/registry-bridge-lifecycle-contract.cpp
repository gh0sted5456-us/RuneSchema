#include "../include/Core/DedicatedNetSpeed.h"
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

static std::string Read(const char* path) {
    std::ifstream file(path);
    if(!file) throw std::runtime_error(std::string("Cannot read ")+path);
    return {std::istreambuf_iterator<char>(file),{}};
}

int main(int argc,char** argv) {
    if(argc!=4) throw std::runtime_error("Expected RegistryBridge source, header and PluginHost source");
    const auto source=Read(argv[1]),header=Read(argv[2]);
    const auto require=[](bool value,const char* message) {
        if(!value) throw std::runtime_error(std::string("Registry bridge lifecycle regression: ")+message);
    };
    namespace Rate=PS::Network::DedicatedRate;
    constexpr Rate::Rates stock{100000,100000}, raised{1000000,1000000}, desktop{1048576,1048576};
    static_assert(Rate::Same(Rate::ClientDefaults(1000000,stock),raised),"stock clients must request higher Internet and LAN rates");
    static_assert(Rate::Same(Rate::ClientDefaults(1000000,desktop),desktop),"higher existing client speeds must survive");
    static_assert(Rate::Same(Rate::ClientDefaults(0,stock),stock),"disabled clients must retain both native settings");
    static_assert(Rate::Same(Rate::ClientDefaults(800000,{50000,100000}),{50000,800000}),"don't replace custom Internet settings");
    static_assert(Rate::Same(Rate::ClientDefaults(700000,{100000,400000}),{700000,400000}),"don't replace custom LAN settings");
    static_assert(Rate::Same(Rate::DriverLimits(1000000,stock),raised),"stock driver must be ready before login");
    static_assert(Rate::Same(Rate::DriverLimits(1000000,desktop),desktop),"configured higher driver limits must survive");
    static_assert(Rate::Same(Rate::DriverLimits(1000000,{100000,350000}),{350000,350000}),"respect server Internet ceiling");
    static_assert(Rate::Same(Rate::DriverLimits(1000000,{40000,100000}),{40000,100000}),"do not relax a low server ceiling");
    static_assert(Rate::Same(Rate::DriverLimits(0,stock),stock),"disable server changes independently");
    static_assert(Rate::Same(Rate::Restore(stock,raised,{300000,1000000}),{300000,100000}),"preserve subsequent changes");
    // Model UWorld's clamp before ClientCapBandwidth, including two cases
    // where the post-login callback can no longer fix the initial client cap.
    const auto negotiate=[](Rate::Rates client,Rate::Rates server,bool lan){
        const auto request=Rate::ClientDefaults(1000000,client);
        const auto driver=Rate::DriverLimits(1000000,server);
        return (std::min)(lan?request.second:request.first,driver.first);
    };
    require(negotiate(stock,stock,false)==1000000 && negotiate(stock,stock,true)==1000000,"stock pair still limited at handshake");
    require(negotiate(desktop,stock,false)==1000000 && negotiate(stock,desktop,false)==1000000,"mixed pair stuck at stock");
    require(negotiate({65000,100000},stock,false)==65000 && negotiate(stock,{250000,250000},true)==250000,"custom caps ignored");
    Rate::Rates simulated=stock;
    int pairWrites=0;
    const auto partial=Rate::ApplyPair(stock,raised,[&]{return simulated;},[&](auto from,auto to){
        ++pairWrites;
        simulated={to.first,from.second};
    });
    require(partial==Rate::Result::ReadbackFailed && Rate::Same(simulated,stock) && pairWrites==2,"failed second field left a partial change");
    const auto unchanged=Rate::ApplyPair(desktop,desktop,[&]{return desktop;},[&](auto,auto){++pairWrites;});
    require(unchanged==Rate::Result::Unchanged && pairWrites==2,"rewrote custom defaults");
    require(source.find("QueueNetworkRates(nullptr)")!=std::string::npos &&
        source.find("QueueNetworkRates(selected)")!=std::string::npos &&
        source.find("QueueNetworkRates(mode)")!=std::string::npos &&
        source.find("ConfiguredInternetSpeed")!=std::string::npos &&
        source.find("ConfiguredLanSpeed")!=std::string::npos &&
        source.find("GetClassDefaultObject().Get()")!=std::string::npos &&
        source.find("if(!dedicated && (name==Names().ClientCap || name==Names().ClientRestart))")!=std::string::npos,
        "pre-join rate preparation or client rate check missing");
    const auto capStart=source.find("void ReconcileClientCap(");
    const auto hook=source.find("ReconcileClientCap(source,function,name==Names().ClientRestart)");
    require(capStart!=std::string::npos && hook!=std::string::npos &&
        source.find("RegisterProcessEventPostCallback",capStart)<hook,
        "client correction must follow the original RPC");
    const auto client=source.substr(capStart,source.find("void ObserveDedicatedRate(",capStart)-capStart);
    require(client.find("RateLink(driver,TEXT(\"ServerConnection\"))")!=std::string::npos &&
        client.find("RateLink(upstream,TEXT(\"Driver\"))!=driver")!=std::string::npos &&
        client.find("RateLink(player,TEXT(\"PlayerController\"))!=source")!=std::string::npos &&
        client.find("RateLink(source,TEXT(\"NetConnection\"))!=upstream")!=std::string::npos &&
        client.find("RateLink(upstream,TEXT(\"PlayerController\"))!=source")!=std::string::npos &&
        client.find("player->IsA(localType)")!=std::string::npos &&
        client.find("ApplyClient(configured,serverCap,before,read,write)")!=std::string::npos &&
        client.find("WriteInt(source")==std::string::npos && client.find("PreventOriginalFunctionCall")==std::string::npos,
        "client adjustment lost ownership, cap or native RPC protection");

    // Replay ClientCapBandwidth -> SetNetSpeed from the WinGDK join. The
    // requested 1 MiB/s exceeded a 1 MB/s server cap on a stock driver.
    using Link=Rate::ClientLink;
    constexpr Link limited{100000,100000,100000},full{1000000,1000000,1000000};
    Link live{100000,1048576,1048576};
    const int cap=1000000;
    if(live.player>cap)live.connection=live.player=(std::min)(cap,live.driver);
    require(Rate::SameLink(live,limited),"initial client clamp missing from replay");
    int corrections=0;
    const auto correct=[&](int limit){
        return Rate::ApplyClient(1000000,limit,live,[&]{return live;},[&](Link from,Link to){
            require(Rate::SameLink(from,live),"stale client correction");
            ++corrections;live=to;
        });
    };
    require(correct(cap)==Rate::Result::Applied && Rate::SameLink(live,full),"Game Pass live connection remained clamped");
    require(correct(cap)==Rate::Result::Unchanged && corrections==1,"restart rewrote a correct connection");
    live={1048576,100000,100000};
    require(correct(cap)==Rate::Result::Applied && Rate::SameLink(live,{1048576,1000000,1000000}),
        "client with higher driver limit lost custom settings");
    live={1000000,1000000,100000};
    require(correct(cap)==Rate::Result::Applied && Rate::SameLink(live,full),"restart did not recover connection-only reset");
    live={1000000,100000,1000000};
    require(correct(cap)==Rate::Result::Applied && Rate::SameLink(live,full),"local player speed was left behind");
    for(int limit:{-1,0,50000,100000})
        require(Rate::SameLink(Rate::ClientTarget(1000000,limit,limited),limited),"low or missing server cap raised");
    for(int setting:{0,100000,1000001})
        require(Rate::SameLink(Rate::ClientTarget(setting,cap,limited),limited),"client opt-out or invalid setting ignored");
    for(Link value:{Link{50000,100000,100000},Link{100000,50000,100000},Link{100000,100000,90000},Link{0,100000,100000},Link{100000,0,0},Link{1000000,250000,250000}})
        require(Rate::SameLink(Rate::ClientTarget(1000000,cap,value),value),"nonstock or unavailable speed changed");
    for(int requested:{100001,250000,1000000})for(int remote:{100001,500000,1000000,2147483647})
        for(int driver:{100000,350000,1048576}){
            const auto result=Rate::ClientTarget(requested,remote,{driver,100000,100000});
            const auto expected=(std::min)({requested,remote,driver==100000?1000000:driver});
            require(result.connection==expected && result.player==expected &&
                result.driver==(driver==100000?expected:driver),"exceeded client, driver or server limit");
        }
    live=limited;
    const auto rejected=Rate::ApplyClient(1000000,cap,live,[&]{return live;},[&](Link,Link to){
        live.driver=to.driver;live.player=to.player; // Simulate a rejected connection write.
    });
    require(rejected==Rate::Result::ReadbackFailed && Rate::SameLink(live,limited),
        "partial client adjustment was not rolled back");
    static_assert(Rate::Target(1000000,100000,100000,100000)==1000000);
    static_assert(Rate::Target(1000000,100000,1048576,1048576)==1000000);
    static_assert(Rate::Target(1000000,100000,100000,350000)==350000);
    static_assert(Rate::Target(1000000,100000,250000,350000)==250000);
    static_assert(Rate::Target(1000000,100000,250000,90000)==100000);
    static_assert(Rate::Target(1000000,100000,0,1048576)==100000);
    static_assert(Rate::Target(325000,100000,1048576,1048576)==325000);
    for(int config:{-1,0,99999,100000,1000001})
        require(Rate::Target(config,100000,100000,100000)==100000,"invalid or disabled rate changed negotiation");
    for(int initial:{0,25000,99999,100001,300000,1500000})
        require(Rate::Target(1000000,initial,100000,100000)==initial,"custom negotiated rate was overwritten");
    int rate=100000,writes=0;
    const auto apply=[&](bool sabotage){
        return Rate::Apply(1000000,100000,100000,[&]{return rate;},[&](int value){
            ++writes;
            rate=(sabotage && value!=100000)?123456:value;
        });
    };
    require(apply(false)==Rate::Result::Applied && rate==1000000 && writes==1,"stock rate not raised");
    require(apply(false)==Rate::Result::Unchanged && writes==1,"possession rewrote an adjusted rate");
    rate=100000;
    require(apply(true)==Rate::Result::ReadbackFailed && rate==100000 && writes==3,"failed write was not restored");
    const auto observe=source.find("void ObserveDedicatedRate(");
    const auto post=source.find("if(dedicated && (name==Names().PostLogin || name==Names().PossessionAck))");
    require(observe!=std::string::npos && post!=std::string::npos &&
        source.find("RegisterProcessEventPostCallback",observe)<post &&
        source.find("ObserveDedicatedRate(source,function,parameters",post)!=std::string::npos,
        "rate adjustment must run after dedicated login or possession");
    const auto adjustment=source.substr(observe,source.find("void RegistryBridge::Start()",observe)-observe);
    require(adjustment.find("RateLink(connection,TEXT(\"PlayerController\"))!=controller")!=std::string::npos &&
        adjustment.find("RateLink(world,TEXT(\"NetDriver\"))!=driver")!=std::string::npos &&
        adjustment.find("WriteInt(connection,current,rate)")!=std::string::npos &&
        adjustment.find("WriteInt(driver")==std::string::npos &&
        adjustment.find("PreventOriginalFunctionCall")==std::string::npos,"connection ownership or write scope changed");
    require(source.find("at->Delay=0.5f;")!=std::string::npos,
        "failed authority attachment retries can hammer reflection every frame");
    require(source.find("const std::string BuildIdentity{PS::BuildInfo::Version};")!=std::string::npos,
        "numeric release versions must not lose their last character on the wire");
    require(source.find("SlowWork::Measure(\"network.attach\"")!=std::string::npos,
        "slow join attachment work has no phase attribution");
    require(source.find("CatchUpAuthorityWorld();")!=std::string::npos
        &&source.find("modes.Num()>64")!=std::string::npos
        &&source.find("Existing authority worlds are ambiguous")!=std::string::npos,
        "late dedicated startup can miss the existing world or select an arbitrary one");
    require(source.find("CompactPayload(actor)")!=std::string::npos
        &&source.find("BuildingRegistry(buildingContext)")!=std::string::npos,
        "initial registry announcement uses an unassigned authority component for building IDs");
    require(source.find("m_buildingHandshake.Due(")!=std::string::npos
        &&source.find("SendCompatibilityAck(m_sessionAuthorityFingerprint,false)")!=std::string::npos
        &&source.find("if(!resync)return;")!=std::string::npos
        &&source.find("m_buildingHandshake={};")!=std::string::npos,
        "owned building handshake retry, resync isolation or world cleanup is missing");
    const auto pluginBegin=source.find("if(channel==\"plugin.request\")");
    require(pluginBegin!=std::string::npos,"plugin transport is missing");
    const auto pluginBlock=source.substr(pluginBegin,source.find("if(AuthorityChannel)",pluginBegin)-pluginBegin);
    require(pluginBlock.find("reason=\"NotReady\"")==std::string::npos
        &&pluginBlock.find("PluginRequest(caster,entity,action,payloadText,itemIdsVerified)")!=std::string::npos,
        "general plugin requests must run without item parity and pass trusted parity to item services");
    const auto host=Read(argv[3]);
    require(host.find("if(itemGrant||std::string_view(name)==ItemDestroy::Service)")!=std::string::npos
        &&host.find("PluginServerRequest::RequireItemIds(CurrentServing)")!=std::string::npos
        &&host.find("const P::Serving serving{plugin,character,remote,sender,itemIdsVerified}")!=std::string::npos
        &&host.find("ServePluginRequest(controller,true,plugin,request,sender,itemIdsVerified)")!=std::string::npos,
        "both item mutation services must enforce server-derived connection parity");
    require(header.find("PS::WeakObjectHandle m_pendingMode")!=std::string::npos,
        "pending GameMode is not serial validated");
    require(source.find("m_pendingMode.Assign(mode)")!=std::string::npos
        && source.find("m_pendingMode.Get()")!=std::string::npos,
        "world attachment does not use the weak pending GameMode");
    require(source.find("StartRetryTick();\n    m_started=")!=std::string::npos,
        "the single retry callback is not installed during process startup");
    require(source.find("IsGameplayRoleWorld(RC::to_string(world->GetPathName()))")!=std::string::npos,
        "front-end GameModes can still schedule a registry bridge attachment");
    require(source.find("iteration.RemoveSelf()") == std::string::npos,
        "the retry callback still removes and re-registers itself during world travel");
    require(source.find("m_retryTick=Hook::ERROR_ID;iteration") == std::string::npos,
        "callback identity is cleared from inside its own invocation");
    require(header.find("m_sessionRegistryOwners")!=std::string::npos
        && header.find("m_sessionNetworkOwners")!=std::string::npos
        && header.find("m_sessionAuthorityFingerprint")!=std::string::npos,
        "connection-scoped authority manifest state is missing");
    require(source.find("server-baseline-permissive")!=std::string::npos
        && source.find("clientExtras\",\"allowed")!=std::string::npos
        && source.find("missingContent\",\"allowed")!=std::string::npos
        && source.find("actionValidation\",\"independent")!=std::string::npos,
        "the server does not publish the permissive session policy");
    require(source.find("SendReceipt(source,channel,entity,revision,compatible,detail)")!=std::string::npos
        && source.find("const bool compatible=protocolMatch;")!=std::string::npos
        && source.find("MatchesAuthorityOrderProof")!=std::string::npos
        && source.find("m_requestWindows.find(DiagnosticOwner(caster)+\"|system.compat\")")!=std::string::npos
        && source.find("compatibility->second.RegistryRejected")!=std::string::npos
        && source.find("protocolMatch&&buildMatch&&registryMatch")==std::string::npos,
        "content/version differences must remain warnings; verified shared IDs must not be invalidated by client-only content");
    require(source.find("RuneSchema mapping differs from authority")==std::string::npos
        && source.find("RuneSchema platform mapping telemetry")!=std::string::npos
        && source.find("m_sessionComparisonFingerprint!=comparison")!=std::string::npos
        && source.find("legacy registry parity unverified")!=std::string::npos,
        "mapping telemetry must be informational and deduplicated; legacy mismatches cannot be called resolved");
    require(source.find("client extras remain active, unavailable local content is permitted")!=std::string::npos
        && source.find("m_sessionRegistryOwners.clear();m_sessionNetworkOwners.clear();m_sessionAuthorityFingerprint.clear()")!=std::string::npos,
        "the permissive session is not announced once or cleared on world reset");
    require(source.find("static const BridgeFunctionNames names;")!=std::string::npos
        &&source.find("static thread_local PS::WeakObjectHandle cached;")!=std::string::npos
        &&source.find("actual==cached.Get()")!=std::string::npos,
        "bridge names must be interned once and class caches must be serial validated");
    const auto method=[&](const std::string& name){const auto begin=source.find("void RegistryBridge::"+name+"(");require(begin!=std::string::npos,"observer is missing");const auto end=source.find("\nvoid RegistryBridge::",begin+1);return source.substr(begin,end-begin);};
    for(const auto* name:{"ObservePresentationPre","ObserveClientTransport","ObservePresentationTransport","Observe","ObserveAuthorityPre","ObserveAuthorityPost","ObserveConsumedItemAuthority","ObserveSelectionNotify","ObserveInventoryRemoval"}){
        const auto body=method(name);
        require(body.find("FNAME_Add")==std::string::npos,"global observer repeats a name-table lookup");
        require(body.find("RC::to_string(source->GetClassPrivate()->GetPathName())")==std::string::npos,"global observer allocates a class path before filtering");
        const auto filter=body.find("GetFName()");
        const auto expensive=body.find("ExactClass(")!=std::string::npos?body.find("ExactClass("):body.find("BridgeClassMatches<");
        require(filter!=std::string::npos&&(expensive==std::string::npos||filter<expensive),"name filtering must precede class resolution");
    }
    require(source.find("if(!Names().Pre(name)&&!AuthorityEntry(name)&&source!=m_activeAuthorityGraph)return;")!=std::string::npos
        &&source.find("if(!Names().Post(name)&&!AuthorityEntry(name))return;")!=std::string::npos,
        "unrelated ProcessEvent calls still reach the bridge observers");
    require(header.find("FName EntryName;")!=std::string::npos&&header.find("WeakObjectHandle GraphType;")!=std::string::npos
        &&source.find("if(!source||!AuthorityEntry(name))return nullptr;")<source.find("m_authorityGraphRoutes.find(type)")
        &&source.find("found->second.Type.Get()!=type")!=std::string::npos&&source.find("m_authorityGraphRoutes.size()>=1024")!=std::string::npos
        &&source.find("action.GraphClass==path")!=std::string::npos&&source.find("m_authorityGraphRoutes.clear();")!=std::string::npos,
        "graph routes must filter names first and use bounded, serial-validated class caches invalidated on manifest/world changes");
    const auto profile=source.substr(source.find("struct BridgeProfile {"),source.find("thread_local BridgeProfile")-source.find("struct BridgeProfile {"));
    const auto fallback=profile.find("if(!PS::DiagnosticLog::Write(row))");
    const auto output=profile.find("RC::Output::send");
    require(fallback<output && output!=std::string::npos && profile.find("RC::Output::send",output+1)==std::string::npos
        && profile.find("peak_gap_us=")!=std::string::npos && profile.find("Frame gap")==std::string::npos
        && profile.find("IsDebugLoggingEnabled")==std::string::npos,
        "keep frame gaps in the bridge file and use console output only if writing failed");
    const auto frame=source.find("if(dedicated && PS::PerformanceDiagnosticsEnabled())Profile.Frame(");
    require(profile.find("bool Enabled=PS::PerformanceDiagnosticsEnabled();")!=std::string::npos &&
            profile.find("if(!Enabled)return;")!=std::string::npos &&
            source.find("if(measure.Enabled)++Profile.Packets;")!=std::string::npos,
            "bridge timings and packet counters must be opt-in");
    require(frame!=std::string::npos && frame<source.find("if(!m_hasTimedWork && wake==m_drainedWakeEpoch)return;")
        &&source.find("Profile.Requests")!=std::string::npos && source.find("Profile.Relay")!=std::string::npos
        &&source.find("now-Since<std::chrono::seconds(10)")!=std::string::npos,
        "opted-in server timing must sample idle gaps and bound reporting while measuring requests and relay work");
    const auto lifecycle=method("ObservePlayerLifecycle");
    require(lifecycle.find("source->IsA(playerType)")<lifecycle.find("for(auto at=m_relayPeers")
        &&lifecycle.find("m_diagnosticOwners.erase(owner)")!=std::string::npos
        &&lifecycle.find("std::erase_if(m_requestWindows")!=std::string::npos,
        "non-player teardown scans relay peers or a reconnect inherits old request state");
    require(source.find("if(!dedicated){\n                ObserveClientTransport")!=std::string::npos
        &&source.find("if(!dedicated)try{m_serverModNotice.Observe")!=std::string::npos
        &&source.find("if(remoteFingerprint.empty()||Storefront::IsDedicatedServer())return;")!=std::string::npos,
        "dedicated servers must not consume client receipts, discover dialogs or initiate local player handshakes");
    require(method("HandleGenericRequest").find("relayChunk?\"|chunk\":\"\"")!=std::string::npos,
        "subscription requests can consume chunk rate slots");
    require(source.find("identity.ObjectSerialNumber")!=std::string::npos
        &&source.find("m_modDataRelay.Receive(peer,payload,local.Result<bool>()")!=std::string::npos
        &&source.find("channel!=\"mod.data\"&&revision<=window.Revision")!=std::string::npos
        &&source.find("m_modDataRelay.Drain(PS::ModDataRelay::MaxDrainPackets,")!=std::string::npos&&source.find("m_modDataRelay.Remove(at->first)")!=std::string::npos
        &&source.find("m_modDataRelay.Reset();m_relayPeers.clear();")!=std::string::npos,
        "relay native sender/authority, independent channel sequences, bounded drain or session cleanup is missing");
}
