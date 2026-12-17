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
    const auto frame=source.find("if(dedicated)Profile.Frame(");
    require(frame!=std::string::npos && frame<source.find("if(!m_hasTimedWork && wake==m_drainedWakeEpoch)return;")
        &&source.find("Profile.Requests")!=std::string::npos && source.find("Profile.Relay")!=std::string::npos
        &&source.find("now-Since<std::chrono::seconds(10)")!=std::string::npos,
        "server timing must sample idle gaps and bound reporting while measuring requests and relay work");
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
