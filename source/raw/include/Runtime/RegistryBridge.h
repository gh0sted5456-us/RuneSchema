#pragma once
#include "Runtime/RegistryManifestSummary.h"
#include "Core/HelpyRemoteResult.h"

#include <atomic>
#include <cstdint>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "SDK/WeakObjectHandle.h"
#include "Core/DedicatedNetSpeed.h"
#include "Runtime/BridgeDiagnostics.h"
#include "Core/ModDataRelay.h"
#include "Core/ConsumedOwnerPresentation.h"
#include "Core/CharacterAppearance.h"
#include "Core/ServerModList.h"
#include "Runtime/ServerModNotice.h"
#include "Core/BuildingNetworkGuard.h"
#include "Unreal/Hooks.hpp"

namespace RC::Unreal {
    class AGameModeBase;
    class AActor;
    class UObject;
    class UClass;
    class UFunction;
    class UEngine;
    class FIntProperty;
    class FStrProperty;
    struct FFrame;
}

namespace PS::Network {
class RegistryBridge {
public:
    using AuthorityChannelHandler = std::function<std::string(
        RC::Unreal::UObject*, const std::string&, const std::string&, const std::string&)>;
    using GenericAuthorityHandler = std::function<std::string(
        RC::Unreal::UObject*, const std::string&, const std::string&, const std::string&,const std::string&)>;
    using ClientNotificationHandler = std::function<void(
        RC::Unreal::UObject*, const std::string&, const std::string&, const std::string&)>;

    void Start();
    void Stop();
    // Receives the validated, merged mod-owned registry contract directly
    // from the registry loader. No runtime manifest file is involved.
    void SetRegistrySnapshot(std::string snapshot);
    void SetEnabledMods(const nlohmann::json& mods);
    std::map<std::string, std::string> RegistryOwnerFingerprints() const;
    ~RegistryBridge() { Stop(); }

    // Authority-only transport entry points for captured presentation events.
    // Payloads are compact JSON objects whose keys resolve through the local
    // manifest. They never carry or execute gameplay authority.
    bool PublishActivation(const std::string& envelope);
    bool PublishPersistentState(const std::string& envelope);
    // Durable, authority-owned world state. Each loader contributes a bounded
    // record keyed by stable instance id; the bridge republishes one snapshot
    // so late joiners receive the same state as connected clients.
    bool UpsertWorldInstance(const std::string& instanceId,const std::string& record);
    bool RemoveWorldInstance(const std::string& instanceId,const std::string& reason = "removed");
    // Sends a bounded request through the bridge component owned by the local
    // player. The server remains the only executor and applies its own policy.
    bool RequestAuthority(const std::string& action,const std::string& payload);
    // runeschema.server.request: send one plugin request to the server; returns its revision or 0.
    int64_t RequestPluginAction(const std::string& plugin,const std::string& action,const std::string& payload);
    void PublishHelpyResult(RC::Unreal::UObject* player,int64_t revision,const nlohmann::json& result);
    bool PublishCleanupNotice(RC::Unreal::UObject* controller,std::size_t removed,const std::string& mod,const std::string& summary={});
    // Host -> owning client: a confirmed kill for that player's Helpy achievements (channel helpy.activity).
    bool PublishPlayerActivity(RC::Unreal::UObject* controller,const std::string& payload);
    // Publishes an allow-listed presentation event through the replicated
    // GameState bridge. The payload contains semantic cue data only; asset
    // paths are rejected and client consumers remain mod-owned.
    bool PublishPresentation(const std::string& pluginId,const std::string& connection,
        const std::string& entityId,const std::string& payload,int64_t revision);
    // Sanitized, read-only, bounded snapshot for UE4SS support dumps/tests.
    std::string DiagnosticSnapshot() const;

    // Optional authority services are supplied by their owning loaders. The
    // transport validates/rate-limits the envelope; the service revalidates
    // gameplay state and returns a bounded receipt detail.
    AuthorityChannelHandler QuestControl;
    GenericAuthorityHandler AuthorityChannel;
    ClientNotificationHandler ClientNotification;
    ClientNotificationHandler PersistentState;
    // Server: run a plugin.request for the sending pawn and return the result JSON text.
    std::function<std::string(RC::Unreal::UObject* pawn,const std::string& plugin,const std::string& action,const std::string& payload,bool itemIdsVerified)> PluginRequest;
    // Sending game: a plugin.result answer for one of its requests.
    std::function<void(int64_t revision,const std::string& plugin,const std::string& payload)> PluginResult;
    std::function<void(const PS::ModDataRelay::Message&)> ModDataReceived;
    std::function<PS::BuildingNetworkGuard::Registry(RC::Unreal::UObject*)> BuildingRegistry;

private:
    int64_t m_helpyAccessRevision=0;
    uint64_t m_helpyAccessGeneration=0;
    bool m_helpyPinNoticeSent=false;
    PS::WeakObjectHandle m_helpyAccessComponent;
    PS::WeakObjectHandle m_helpyPolicyController;
    uint64_t m_helpyPolicyGeneration=0,m_sentHelpyAuthorityVersion=0;
    int64_t m_receivedHelpyPolicyRevision=0;
    std::unordered_map<RC::Unreal::UObject*,PS::WeakObjectHandle> m_helpyPolicyPeers;
    int64_t m_helpyMutationRevision=0;
    uint64_t m_helpyMutationGeneration=0;
    PS::WeakObjectHandle m_helpyMutationComponent;
    PS::HelpyRemoteResult::Assembly m_helpyResultParts;
    std::chrono::steady_clock::time_point m_helpyMutationDeadline{};
    struct Contract {
        RC::Unreal::UClass* Type = nullptr;
        // 0.7.0 can use the compact, proven IdentityPayload RepNotify contract
        // shipped by RuneSchemaEssentials.  The expanded fields remain
        // supported for forward-compatible cooked bridge assets.
        bool Compact = false;
        RC::Unreal::FStrProperty* IdentityPayload = nullptr;
        RC::Unreal::FIntProperty* ProtocolVersion = nullptr;
        RC::Unreal::FStrProperty* RegistryFingerprint = nullptr;
        RC::Unreal::FIntProperty* RegistryRevision = nullptr;
        RC::Unreal::FStrProperty* ActivationEnvelope = nullptr;
        RC::Unreal::FIntProperty* ActivationRevision = nullptr;
        RC::Unreal::FStrProperty* PersistentStateEnvelope = nullptr;
        RC::Unreal::FIntProperty* PersistentStateRevision = nullptr;
    };
    struct WorldContract {
        RC::Unreal::UClass* Type = nullptr;
        RC::Unreal::FIntProperty* ProtocolVersion = nullptr;
        RC::Unreal::FStrProperty* WorldStateEnvelope = nullptr;
        RC::Unreal::FIntProperty* WorldStateRevision = nullptr;
        RC::Unreal::FStrProperty* ActivationEnvelope = nullptr;
        RC::Unreal::FIntProperty* ActivationRevision = nullptr;
    };

    RC::Unreal::Hook::GlobalCallbackId m_worldStarting = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_worldReady = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_authorityPre = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_processEvent = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_retryTick = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::Hook::GlobalCallbackId m_localProfileHook = RC::Unreal::Hook::ERROR_ID;
    RC::Unreal::UObject* m_authorityComponent = nullptr;
    RC::Unreal::UObject* m_worldAuthorityComponent = nullptr;
    RC::Unreal::UObject* m_presentationAuthorityComponent = nullptr;
    PS::WeakObjectHandle m_pendingMode;
    PS::WeakObjectHandle m_helpyRosterComponent;
    int64_t m_helpyRosterRevision=0;
    uint64_t m_helpyRosterGeneration=0;
    std::chrono::steady_clock::time_point m_helpyRosterRequestedAt{};
    float m_retryElapsed = 0.0f;
    float m_retryInterval = 0.0f;
    uint32_t m_seenRegistryRevision = 0;
    uint32_t m_seenActivationRevision = 0;
    uint32_t m_seenPersistentRevision = 0;
    bool m_started = false;
    // One deferred startup wake if UE4SS has no game-thread ID yet. A client
    // owns the defaults until shutdown, a server owns the current driver only.
    bool m_ratePending = false;
    PS::WeakObjectHandle m_rateMode,m_rateOwner;
    DedicatedRate::Rates m_rateBefore{},m_rateApplied{};
    void QueueNetworkRates(RC::Unreal::UObject* mode) noexcept;
    void PrepareNetworkRates() noexcept;
    void RestoreNetworkRates() noexcept;
    std::atomic<uint64_t> m_workWakeEpoch{1};
    uint64_t m_drainedWakeEpoch = 0;
    bool m_hasTimedWork = false;
    void SignalWork() noexcept { m_workWakeEpoch.fetch_add(1, std::memory_order_release); }
    void PruneCharacterAppearances();
    PS::ModDataRelay::Server m_modDataRelay;
    std::string m_enabledMods=PS::ServerModList::Encode(nlohmann::json::array());
    PS::ModDataRelay::Assembler m_serverModAssembly;
    PS::WeakObjectHandle m_serverModComponent;
    bool m_serverModsAvailable=false;
    bool m_serverModsReady=false;
    bool m_serverModsPublished=false;
    int64_t m_serverModSequence=0;
    int64_t m_receivedServerModSequence=0;
    ServerModNotice m_serverModNotice;
    std::unordered_map<std::string,PS::WeakObjectHandle> m_relayPeers;
    float m_relayElapsed=0;
    void TickModDataRelay(float deltaSeconds);
    std::map<std::string,PS::CharacterAppearance::Route> m_characterAppearanceRoutes;
    PS::CharacterAppearance::Ledger m_characterAppearances;
    std::map<std::string,PS::WeakObjectHandle> m_appearanceSubjects;
    struct AppearancePeer {PS::WeakObjectHandle Component;PS::CharacterAppearance::Recipient Delivery;};
    std::map<std::string,AppearancePeer> m_appearancePeers;
    std::map<std::pair<std::string,std::string>,int64_t> m_appearanceClientSeen;
    PS::WeakObjectHandle m_appearanceLocalBridge,m_appearanceClientWorld;
    std::map<std::string,PS::WeakObjectHandle> m_appearanceClientSubjects;
    std::unordered_set<std::string> m_appearanceAdvertisedSubjects;
    bool m_appearancePending=false,m_appearanceResyncPending=false;
    uint32_t m_appearanceResyncAttempts=0;
    std::chrono::steady_clock::time_point m_appearanceMaintenance{},m_appearanceResyncAt{};
    void LoadCharacterAppearances();
    void HandleCharacterAppearance(RC::Unreal::UObject*,RC::Unreal::UObject*,RC::Unreal::UFunction*,const std::string&,const std::string&,const std::string&,int64_t);
    void TickCharacterAppearances();
    void ReceiveCharacterAppearance(RC::Unreal::UObject*,RC::Unreal::UFunction*,void*);
    void RequestCharacterAppearances(RC::Unreal::UObject*);
    void SetCharacterAppearanceSubject(RC::Unreal::UObject*,RC::Unreal::UFunction*,void*);
    void AdvertiseCharacterAppearanceSubject(RC::Unreal::UObject*,bool);
    struct AuthorityAction {
        std::string Action;
        std::string DataAsset;
        std::string Key;
        std::string GraphClass;
        std::string EntryFunction = "Trigger";
        std::unordered_map<std::string,std::string> Bindings;
        std::string OwnerConnection,OwnerKey;
        RC::Unreal::FName EntryName;
        PS::WeakObjectHandle GraphType;
    };
    std::unordered_map<std::string,AuthorityAction> m_authorityActions;
    std::vector<RC::Unreal::FName> m_authorityEntryNames;
    bool AuthorityEntry(RC::Unreal::FName name) const;
    struct GraphRoutes {PS::WeakObjectHandle Type;std::vector<std::string> Keys;};
    std::unordered_map<RC::Unreal::UClass*,GraphRoutes> m_authorityGraphRoutes;
    AuthorityAction* MatchAuthorityGraph(RC::Unreal::UObject* source,RC::Unreal::FName name);
    // Exact cooked asset identities which select an authoritative registry
    // action.  The client resolves these from its live player components at
    // the attack notify boundary; paths are never accepted from the wire.
    std::unordered_map<std::string,std::string> m_authoritySelectionPaths;
    struct ConsumptionPermit {
        uint32_t Count = 0;
        std::chrono::steady_clock::time_point Expires{};
        std::string Owner, Correlation;
        int64_t Revision = 0;
    };
    struct PendingAuthorityAction {
        PS::WeakObjectHandle Caster;
        std::string Key;
        float Remaining = 5.0f;
        std::string Owner, Correlation;
        int64_t Revision = 0;
        std::chrono::steady_clock::time_point Started{};
    };
    struct PendingClientAction {
        PS::WeakObjectHandle Caster;
        std::string Key;
        float Delay = 0.5f;
        float Remaining = 5.0f;
        std::string Owner, Correlation;
        int64_t Revision = 0;
        uint32_t Retries = 0;
        std::chrono::steady_clock::time_point Started{};
    };
    std::unordered_map<std::string,ConsumptionPermit> m_consumptionPermits;
    PS::ConsumedOwnerPresentation::Ledger m_consumedOwnerLedger;
    PS::ConsumedOwnerPresentation::ReplayWindow m_consumedOwnerReplay;
    std::unordered_map<std::string,PS::WeakObjectHandle> m_consumedOwnerActors;
    RC::Unreal::UObject* m_invokingConsumedItem=nullptr;
    uint64_t m_consumedOwnerClaim=0;
    bool m_consumedOwnerAlreadyNative=false;
    bool m_consumedOwnerPending=false;
    std::vector<PendingAuthorityAction> m_pendingAuthorityActions;
    std::vector<PendingClientAction> m_pendingClientActions;
    bool m_lastAuthorityDeferred = false;
    RC::Unreal::UObject* m_activeAuthorityGraph = nullptr;
    bool m_nativeAuthorityActionObserved = false;
    std::string m_manifestFingerprint;
    std::string m_registrySnapshot;
    PS::RegistryManifestSummary::Fingerprints m_registryOwners;
    PS::RegistryManifestSummary::NetworkPrefix m_networkPrefix;
    std::string EffectiveRegistryFingerprint() const;
    // The merged registry, parsed once when it is set (it can be several MiB).
    nlohmann::json m_registryParsed;
    const nlohmann::json& RegistryParsed();
    // Connection-scoped authority baseline. It never rewrites the local
    // manifests or unloads client-only mods; missing owners remain permissive
    // and each received action is still validated independently.
    std::map<std::string,std::string> m_sessionRegistryOwners;
    std::map<std::string,std::string> m_sessionNetworkOwners;
    std::string m_sessionAuthorityFingerprint;
    std::string m_sessionComparisonFingerprint;
    std::string m_activationEnvelope;
    std::string m_persistentStateEnvelope;
    uint32_t m_registryRevision = 0;
    uint32_t m_activationRevision = 0;
    uint32_t m_persistentRevision = 0;
    int64_t m_outboundRevision = 0;
    int64_t m_receivedCleanupRevision = 0;
    int64_t m_activeRequestRevision = 0;
    std::string m_activeRequestCorrelation;
    struct RequestWindow {std::chrono::steady_clock::time_point Started{};uint32_t Count=0;int64_t Revision=0;bool RegistryRejected=false,ItemIdsVerified=false;std::string ItemFingerprint;};
    std::unordered_map<std::string,RequestWindow> m_requestWindows;
    struct BuildingPeer {PS::WeakObjectHandle Actor;PS::BuildingNetworkGuard::Registry Registry;};
    std::unordered_map<RC::Unreal::UObject*,BuildingPeer> m_buildingPeers;
    PS::WeakObjectHandle m_buildingAuthorityWorld;
    PS::BuildingNetworkGuard::Registry m_buildingAuthority;
    PS::BuildingNetworkGuard::HandshakeRetry m_buildingHandshake;
    std::string m_buildingAckFingerprint;
    std::chrono::steady_clock::time_point m_buildingAckAt{};
    std::unordered_set<std::string> m_buildingRejections;
    bool BlockBuildingRequest(RC::Unreal::UObject*,RC::Unreal::UFunction*,void*);
    struct PresentationRoute {
        std::string PluginId;
        std::string Connection;
        std::string ClassPath;
        std::string Function = "OnRuneSchemaPresentation";
        std::unordered_set<std::string> AllowedKeys;
        bool OwnerOnly=false;
    };
    std::unordered_map<std::string,PresentationRoute> m_presentationRoutes;
    std::unordered_set<std::string> m_reportedMissingPresentationRoutes;
    std::unordered_map<std::string,PS::WeakObjectHandle> m_presentationConsumers;
    std::unordered_map<std::string,int64_t> m_presentationAuthorityRevisions;
    std::unordered_map<std::string,int64_t> m_presentationClientRevisions;
    std::unordered_map<std::string,std::string> m_worldInstances;
    uint64_t m_worldLedgerRevision = 0;
    BridgeDiagnostics m_diagnostics;
    std::unordered_map<const void*,uint64_t> m_diagnosticOwners;
    uint64_t m_nextDiagnosticOwner = 0;

    Contract ResolveContract() const;
    WorldContract ResolveWorldContract() const;
    RC::Unreal::UClass* ResolvePresentationClass() const;
    RC::Unreal::UObject* EnsureWorldComponent(RC::Unreal::AActor* actor);
    RC::Unreal::UObject* EnsurePresentationComponent(RC::Unreal::AActor* actor,bool replicated);
    void LoadAuthorityActions();
    void LoadPresentationRoutes();
    void LoadLocalProfiles();
    bool HandleLocalProfile(RC::Unreal::UObject*,RC::Unreal::FFrame&);
    std::unordered_map<std::string,std::string> m_localProfiles;
    void EnsurePlayerBridges();
    RC::Unreal::UObject* EnsureBridgeComponent(RC::Unreal::AActor* actor,bool publishRegistry);
    bool Attach(RC::Unreal::AGameModeBase* mode);
    void StartRetryTick();
    void RetryAttach(float deltaSeconds);
    void CatchUpAuthorityWorld();
    void Observe(RC::Unreal::UObject* source, RC::Unreal::UFunction* function);
    void ObservePlayerLifecycle(RC::Unreal::UObject* source, RC::Unreal::UFunction* function);
    void ObserveAuthorityPre(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ObservePresentationPre(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ObserveSelectionNotify(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ObserveAuthorityPost(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ObserveConsumedItemAuthority(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ObserveInventoryRemoval(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void TickAuthorityActions(float deltaSeconds);
    bool ConsumeAuthorityPermit(RC::Unreal::UObject* caster,const AuthorityAction& action);
    void InvokeConsumedItemAuthority(RC::Unreal::UObject* caster,const AuthorityAction& action);
    void ObserveConsumedOwnerPresentation(RC::Unreal::UObject*,RC::Unreal::UFunction*,void*);
    void TickConsumedOwnerPresentations();
    void ReceiveConsumedOwnerPresentation(RC::Unreal::UObject*,RC::Unreal::UFunction*,const std::string&,int64_t,const nlohmann::json&);
    void HandleGenericRequest(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ObserveClientTransport(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void ApplyHelpyAccessStatus(const nlohmann::json& access,bool success,const std::string& detail);
    void PublishHelpyPolicy();
    void ResetHelpyClientAccess();
    void ObservePresentationTransport(RC::Unreal::UObject* source,RC::Unreal::UFunction* function,void* parameters);
    void DeliverPresentation(RC::Unreal::UObject* context,const std::string& pluginId,const std::string& connection,
        const std::string& entityId,const std::string& payload,int64_t revision,RC::Unreal::UObject* ownerPawn=nullptr);
    void AcknowledgePresentation(const PresentationRoute& route,const std::string& entityId,
        int64_t revision,bool success,const std::string& detail);
    void ReplayPresentationSnapshot(RC::Unreal::UObject* context,const std::string& payload);
    void SendReceipt(RC::Unreal::UObject* component,const std::string& channel,const std::string& entity,int64_t revision,bool success,const std::string& detail);
    void SendNotification(RC::Unreal::UObject* component,const std::string& channel,const std::string& entity,int64_t revision,const std::string& payload);
    int64_t ForwardRegistryRequest(RC::Unreal::UObject* component,const std::string& key,int64_t revision=0);
    void SendCompatibilityAck(const std::string& remoteFingerprint,bool resync=true);
    void InvokeAuthorityAction(RC::Unreal::UObject* graph,const AuthorityAction& action);
    void InvokeAuthorityActionForCaster(RC::Unreal::UObject* caster,const AuthorityAction& action);
    void PublishActionActivation(RC::Unreal::UObject* caster,const AuthorityAction& action);
    std::string CompactPayload(RC::Unreal::UObject* buildingContext) const;
    void PublishCompactPayload();
    bool PublishWorldSnapshot();
    void RecordDiagnostic(const std::string& channel,const std::string& entity,int64_t revision,
        const std::string& result,const std::string& detail);
    std::string DiagnosticOwner(RC::Unreal::UObject* object);
    uint64_t DiagnosticInstance(RC::Unreal::UObject* object);
    std::string DiagnosticCorrelation(RC::Unreal::UObject* object,int64_t revision);
    void Trace(const std::string& channel,RC::Unreal::UObject* owner,const std::string& entity,
        const std::string& action,int64_t revision,const std::string& correlation,
        const std::string& stage,const std::string& outcome,const std::string& reason,
        uint32_t retries=0,uint64_t elapsedMs=0,bool warning=false);
    void ResetWorld();
};
}
