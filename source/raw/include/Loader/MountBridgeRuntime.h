#pragma once
// Shared runtime driver for `RuneSchema.RegistryBridge`'s cooked `/RuneSchemaMountBridge` Blueprints
// (`BP_RuneSchemaMountActor` + `BPC_RuneSchemaMountBridge`). Provides event/timer-driven, zero-idle-tick
// custom skeletal visual rigs and server-authoritative co-op 3D flight for `mounts/*.json(c)` entries
// declaring `VisualRig` and/or `Flight`.
#include "Loader/MountRuntime.h"
#include "Unreal/Rotator.hpp"
#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace DragonWilds::MountBridgeRuntime {

struct FlightInputIntent {
    double Forward = 0.0;
    double Right = 0.0;
    double Vertical = 0.0;
    double ControlYaw = 0.0;
    double ControlPitch = 0.0;
    bool Boosting = false;
    std::chrono::steady_clock::time_point UpdatedAt{};
};

struct ActiveMountSession {
    PS::WeakObjectHandle Character;
    PS::WeakObjectHandle BridgeComponent;
    PS::WeakObjectHandle MountActor;
    std::string MountPath;
    PS::MountDefinitions::MountBridgeProfile Profile;
    FlightInputIntent Input;
    double LastYaw = 0.0;
    double SmoothedBankRoll = 0.0;
    double SmoothedClimbPitch = 0.0;
    bool StockHidden = false;
    bool FlightModeActive = false;
    std::chrono::steady_clock::time_point LastTickAt{};
};

class Controller {
public:
    static Controller& Get() {
        static Controller instance;
        return instance;
    }

    void Reset() {
        for (auto& [key, session] : m_sessions) {
            (void)key;
            TeardownSession(session, /*destroyActor=*/true);
        }
        m_sessions.clear();
        m_actorToCharacter.clear();
    }

    static bool IsForegroundGameProcess() noexcept {
        DWORD fgPid = 0;
        if (HWND hwnd = GetForegroundWindow()) {
            GetWindowThreadProcessId(hwnd, &fgPid);
        }
        return fgPid != 0 && fgPid == GetCurrentProcessId();
    }

    static RC::Unreal::UObject* KismetSystemLibraryCDO() {
        if (auto* cdo = UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UObject*>(
                nullptr, nullptr, TEXT("/Script/Engine.Default__KismetSystemLibrary"), false)) {
            return cdo;
        }
        if (auto* cls = MountRuntime::Detail::FindClass(TEXT("/Script/Engine.KismetSystemLibrary"))) {
            return cls->GetClassDefaultObject().Get();
        }
        return nullptr;
    }

    static void SetObjectTimer(RC::Unreal::UObject* target, const std::string& fnName, float seconds, bool looping) {
        if (!MountRuntime::Detail::Usable(target)) return;
        auto* ksl = KismetSystemLibraryCDO();
        if (!ksl) return;
        try {
            const float interval = std::max(0.01f, seconds);
            ActorHelper::FunctionCall call(ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_SetTimer"));
            call.Arg(TEXT("Object"), target)
                .StringArg(TEXT("FunctionName"), fnName)
                .Arg(TEXT("Time"), interval)
                .Arg(TEXT("bLooping"), looping)
                .Invoke();
        } catch (...) {}
    }

    static void ClearObjectTimer(RC::Unreal::UObject* target, const std::string& fnName) {
        if (!target) return;
        auto* ksl = KismetSystemLibraryCDO();
        if (!ksl) return;
        try {
            ActorHelper::FunctionCall call(ksl, TEXT("/Script/Engine.KismetSystemLibrary:K2_ClearTimer"));
            call.Arg(TEXT("Object"), target)
                .StringArg(TEXT("FunctionName"), fnName)
                .Invoke();
        } catch (...) {}
    }

    static bool HasAuthority(RC::Unreal::UObject* actorObj) {
        if (!MountRuntime::Detail::Usable(actorObj)) return false;
        try {
            ActorHelper::FunctionCall call(actorObj, TEXT("/Script/Engine.Actor:HasAuthority"));
            call.Invoke();
            return call.Result<bool>();
        } catch (...) {
            return false;
        }
    }

    static bool IsLocallyControlled(RC::Unreal::UObject* pawnObj) {
        if (!MountRuntime::Detail::Usable(pawnObj)) return false;
        try {
            ActorHelper::FunctionCall call(pawnObj, TEXT("/Script/Engine.Pawn:IsLocallyControlled"));
            call.Invoke();
            return call.Result<bool>();
        } catch (...) {
            return false;
        }
    }

    static void SetDoubleField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name, double val) {
        using namespace RC::Unreal;
        if (!obj) return;
        if (auto* p = CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            p && p->GetArrayDim() == 1) {
            p->SetFloatingPointPropertyValue(p->ContainerPtrToValuePtr<void>(obj), val);
        }
    }

    static void SetBoolField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name, bool val) {
        using namespace RC::Unreal;
        if (!obj) return;
        if (auto* p = CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            p && p->GetArrayDim() == 1) {
            p->SetPropertyValueInContainer(obj, val);
        }
    }

    static void SetIntField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name, std::int32_t val) {
        using namespace RC::Unreal;
        if (!obj) return;
        if (auto* p = CastField<FIntProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            p && p->GetArrayDim() == 1) {
            p->SetPropertyValue(p->ContainerPtrToValuePtr<void>(obj), val);
        }
    }

    static void SetStrField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name, const std::string& val) {
        using namespace RC::Unreal;
        if (!obj) return;
        if (auto* p = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            p && p->GetArrayDim() == 1) {
            PropertyHelper::CopyJsonValueToContainer(obj, p, val);
        }
    }

    static std::string GetStrField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name) {
        using namespace RC::Unreal;
        if (!obj) return {};
        auto* p = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
        if (!p || p->GetArrayDim() != 1) return {};
        const auto& chars = p->GetPropertyValue(p->ContainerPtrToValuePtr<void>(obj)).GetCharArray();
        if (chars.Num() <= 1 || !chars.GetData()) return {};
        return RC::to_string(RC::StringType(chars.GetData(), chars.Num() - 1));
    }

    static void AddManagedObject(RC::Unreal::UObject* mountActor, RC::Unreal::UObject* asset) {
        using namespace RC::Unreal;
        if (!mountActor || !asset) return;
        auto* arrProp = CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(mountActor->GetClassPrivate(), TEXT("ManagedObjects")));
        auto* inner = arrProp ? CastField<FObjectProperty>(arrProp->GetInner()) : nullptr;
        if (!arrProp || !inner || inner->GetElementSize() != sizeof(UObject*)) return;
        UECustom::FScriptArrayHelper helper(arrProp->ContainerPtrToValuePtr<void>(mountActor), arrProp);
        helper.Add(&asset);
    }

    static void ClearManagedObjects(RC::Unreal::UObject* mountActor) {
        using namespace RC::Unreal;
        if (!mountActor) return;
        if (auto* arrProp = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(mountActor->GetClassPrivate(), TEXT("ManagedObjects")))) {
            UECustom::FScriptArrayHelper helper(arrProp->ContainerPtrToValuePtr<void>(mountActor), arrProp);
            helper.Empty();
        }
    }

    static nlohmann::json SerializeVisualRig(const PS::MountDefinitions::MountBridgeProfile& profile) {
        nlohmann::json j = {{"MountPath", profile.MountPath}};
        if (profile.VisualRig) {
            const auto& vr = *profile.VisualRig;
            j["VisualRig"] = {
                {"SkeletalMesh", vr.SkeletalMesh},
                {"AnimBP", vr.AnimBP},
                {"MaterialOverrides", vr.MaterialOverrides},
                {"SaddleMesh", vr.SaddleMesh},
                {"SaddleSocket", vr.SaddleSocket},
                {"RiderSocket", vr.RiderSocket},
                {"Scale", vr.Scale},
                {"MeshOffset", {vr.MeshOffset[0], vr.MeshOffset[1], vr.MeshOffset[2]}},
                {"RiderOffset", {vr.RiderOffset[0], vr.RiderOffset[1], vr.RiderOffset[2]}}
            };
        }
        return j;
    }

    static void ApplyVisualRigJsonToActor(RC::Unreal::AActor* mountActor, const nlohmann::json& config) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountActor) || !config.is_object() || !config.contains("VisualRig")) return;
        const auto& vr = config["VisualRig"];
        if (!vr.is_object()) return;

        auto* displayMount = ActorHelper::GetObjectRef(mountActor, STR("DisplayMount"));
        auto* displaySaddle = ActorHelper::GetObjectRef(mountActor, STR("DisplaySaddle"));
        auto* riderAnchor = ActorHelper::GetObjectRef(mountActor, STR("RiderAnchor"));
        if (!MountRuntime::Detail::Usable(displayMount)) return;

        if (const auto meshPath = vr.value("SkeletalMesh", std::string{}); !meshPath.empty()) {
            if (auto* skelMesh = MountRuntime::Detail::ResolveAssetBlocking(meshPath)) {
                AddManagedObject(mountActor, skelMesh);
                try {
                    ActorHelper::FunctionCall setMesh(displayMount, TEXT("/Script/Engine.SkinnedMeshComponent:SetSkeletalMeshAsset"));
                    setMesh.Arg(TEXT("NewMesh"), skelMesh).Invoke();
                } catch (...) {}
            }
        }

        if (const auto animBpPath = vr.value("AnimBP", std::string{}); !animBpPath.empty()) {
            if (auto* animCls = MountRuntime::Detail::ResolveClassBlocking(animBpPath)) {
                AddManagedObject(mountActor, animCls);
                try {
                    ActorHelper::FunctionCall setAnim(displayMount, TEXT("/Script/Engine.SkeletalMeshComponent:SetAnimInstanceClass"));
                    setAnim.Arg(TEXT("NewClass"), static_cast<UObject*>(animCls)).Invoke();
                } catch (...) {}
            }
        }

        if (vr.contains("MaterialOverrides") && vr["MaterialOverrides"].is_array()) {
            const auto& mats = vr["MaterialOverrides"];
            for (std::size_t idx = 0; idx < mats.size(); ++idx) {
                if (!mats[idx].is_string()) continue;
                const auto matPath = mats[idx].get<std::string>();
                if (matPath.empty() || matPath == "None") continue;
                if (auto* matObj = MountRuntime::Detail::ResolveAssetBlocking(matPath)) {
                    AddManagedObject(mountActor, matObj);
                    try {
                        const int32 slotIdx = static_cast<int32>(idx);
                        ActorHelper::FunctionCall setMat(displayMount, TEXT("/Script/Engine.PrimitiveComponent:SetMaterial"));
                        setMat.Arg(TEXT("ElementIndex"), slotIdx).Arg(TEXT("Material"), matObj).Invoke();
                    } catch (...) {}
                }
            }
        }

        const double scaleVal = vr.value("Scale", 1.0);
        try {
            const FVector scaleVec(scaleVal, scaleVal, scaleVal);
            ActorHelper::FunctionCall setScale(displayMount, TEXT("/Script/Engine.SceneComponent:SetRelativeScale3D"));
            setScale.Arg(TEXT("NewScale3D"), scaleVec).Invoke();
        } catch (...) {}

        if (vr.contains("MeshOffset") && vr["MeshOffset"].is_array() && vr["MeshOffset"].size() == 3) {
            try {
                const FVector offset(vr["MeshOffset"][0].get<double>(), vr["MeshOffset"][1].get<double>(), vr["MeshOffset"][2].get<double>());
                const bool sweep = false, teleport = true;
                ActorHelper::FunctionCall setLoc(displayMount, TEXT("/Script/Engine.SceneComponent:K2_SetRelativeLocation"));
                setLoc.Arg(TEXT("NewLocation"), offset).Arg(TEXT("bSweep"), sweep).Arg(TEXT("bTeleport"), teleport).Invoke();
            } catch (...) {}
        }

        if (MountRuntime::Detail::Usable(displaySaddle)) {
            const auto saddlePath = vr.value("SaddleMesh", std::string{});
            if (!saddlePath.empty()) {
                if (auto* saddleMesh = MountRuntime::Detail::ResolveAssetBlocking(saddlePath)) {
                    AddManagedObject(mountActor, saddleMesh);
                    try {
                        ActorHelper::FunctionCall setMesh(displaySaddle, TEXT("/Script/Engine.SkinnedMeshComponent:SetSkeletalMeshAsset"));
                        setMesh.Arg(TEXT("NewMesh"), saddleMesh).Invoke();
                    } catch (...) {}
                }
            }
        }

        if (MountRuntime::Detail::Usable(riderAnchor)) {
            const auto riderSocket = vr.value("RiderSocket", std::string("Socket_Mount_Player"));
            try {
                const FName sockName(PS::ToWideSafe(riderSocket).c_str(), FNAME_Add);
                const uint8 snapRule = 0; // EAttachmentRule::KeepRelative
                const bool weld = false;
                ActorHelper::FunctionCall attach(riderAnchor, TEXT("/Script/Engine.SceneComponent:K2_AttachToComponent"));
                attach.Arg(TEXT("Parent"), displayMount)
                      .Arg(TEXT("SocketName"), sockName)
                      .Arg(TEXT("LocationRule"), snapRule)
                      .Arg(TEXT("RotationRule"), snapRule)
                      .Arg(TEXT("ScaleRule"), snapRule)
                      .Arg(TEXT("bWeldSimulatedBodies"), weld)
                      .Invoke();
            } catch (...) {}
            if (vr.contains("RiderOffset") && vr["RiderOffset"].is_array() && vr["RiderOffset"].size() == 3) {
                try {
                    const FVector offset(vr["RiderOffset"][0].get<double>(), vr["RiderOffset"][1].get<double>(), vr["RiderOffset"][2].get<double>());
                    const bool sweep = false, teleport = true;
                    ActorHelper::FunctionCall setLoc(riderAnchor, TEXT("/Script/Engine.SceneComponent:K2_SetRelativeLocation"));
                    setLoc.Arg(TEXT("NewLocation"), offset).Arg(TEXT("bSweep"), sweep).Arg(TEXT("bTeleport"), teleport).Invoke();
                } catch (...) {}
            }
        }
    }

    // Reads active mount path & mounted flag from ADominionPlayerCharacter's UDominionMountComponent.
    static bool ReadCharacterActiveMount(RC::Unreal::AActor* character, RC::Unreal::UObject*& mountCompOut, std::string& mountPathOut) {
        using namespace RC::Unreal;
        mountCompOut = nullptr;
        mountPathOut.clear();
        if (!MountRuntime::Detail::Usable(character)) return false;

        try {
            ActorHelper::FunctionCall getComp(character, TEXT("/Script/Dominion.DominionPlayerCharacter:GetMountComponent"));
            getComp.Invoke();
            mountCompOut = getComp.Result<UObject*>();
        } catch (...) {
            return false;
        }
        if (!MountRuntime::Detail::Usable(mountCompOut)) return false;

        const bool auth = HasAuthority(character);
        const TCHAR* stateFieldName = auth ? TEXT("MountState") : TEXT("ReplicatedMountState");
        auto* stateStructProp = CastField<FStructProperty>(
            PropertyHelper::GetPropertyByName(mountCompOut->GetClassPrivate(), stateFieldName));
        if (!stateStructProp) {
            stateStructProp = CastField<FStructProperty>(
                PropertyHelper::GetPropertyByName(mountCompOut->GetClassPrivate(), TEXT("MountState")));
        }
        if (!stateStructProp || !stateStructProp->GetStruct()) return false;

        UStruct* stateStruct = stateStructProp->GetStruct().Get();
        void* statePtr = stateStructProp->ContainerPtrToValuePtr<void>(mountCompOut);

        bool isMounted = false;
        if (auto* stateEnumField = stateStruct->GetPropertyByNameInChain(TEXT("State"))) {
            void* valPtr = stateEnumField->ContainerPtrToValuePtr<void>(statePtr);
            std::int64_t rawState = 0;
            std::string stateLabel;
            if (auto* ep = CastField<FEnumProperty>(stateEnumField); ep && ep->GetUnderlyingProperty()) {
                rawState = ep->GetUnderlyingProperty()->GetSignedIntPropertyValue(valPtr);
                if (auto* uenum = ep->GetEnum().Get()) {
                    stateLabel = RC::to_string(uenum->GetNameByValue(rawState).ToString());
                }
            } else if (auto* np = CastField<FNumericProperty>(stateEnumField)) {
                rawState = np->GetSignedIntPropertyValue(valPtr);
            }
            const auto foldedLabel = PS::CookedPakRegistryManifest::Detail::Fold(stateLabel);
            isMounted = (rawState != 0)
                && foldedLabel.find("unmounted") == std::string::npos
                && foldedLabel.find("dismounted") == std::string::npos
                && foldedLabel.find("::none") == std::string::npos;
        }
        if (!isMounted) return false;

        UObject* mountData = nullptr;
        if (auto* assetField = CastField<FObjectProperty>(stateStruct->GetPropertyByNameInChain(TEXT("MountDataAsset")));
            assetField && assetField->GetElementSize() == sizeof(UObject*)) {
            mountData = assetField->GetObjectPropertyValue(assetField->ContainerPtrToValuePtr<void>(statePtr));
        }
        if (!MountRuntime::Detail::Usable(mountData)) {
            mountData = ActorHelper::GetObjectRef(mountCompOut, STR("EquippedMountData"));
        }
        if (!MountRuntime::Detail::Usable(mountData)) return false;

        mountPathOut = RC::to_string(mountData->GetPathName());
        return !mountPathOut.empty();
    }

    static void SetStockMountHidden(RC::Unreal::UObject* mountComp, bool hidden) {
        if (!MountRuntime::Detail::Usable(mountComp)) return;
        try {
            const bool propagate = true;
            ActorHelper::FunctionCall hideCall(mountComp, TEXT("/Script/Engine.SceneComponent:SetVisibility"));
            const bool visible = !hidden;
            hideCall.Arg(TEXT("bNewVisibility"), visible).Arg(TEXT("bPropagateToChildren"), propagate).Invoke();
        } catch (...) {}
    }

    void ArmPlayerWatch(RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return;
        if (PS::MountDefinitions::MountBridgeProfileRegistry::Get().Snapshot().empty()) return;
        auto* bridgeClass = MountRuntime::Detail::ResolveClassBlocking(PS::MountDefinitions::SharedMountBridgeComponentClassPath);
        if (!bridgeClass) return;
        const auto comps = character->GetComponentsByClass(bridgeClass);
        if (comps.Num() <= 0 || !MountRuntime::Detail::Usable(comps[0])) return;
        SetObjectTimer(comps[0], "RS_OnMountWatchTimer", 0.15f, /*looping=*/true);
        EvaluatePlayerMountState(character, comps[0]);
    }

    void OnProcessEventPost(RC::Unreal::UObject* source, RC::Unreal::UFunction* function, void* parms) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(source) || !function) return;
        const auto fnName = RC::to_string(function->GetName());

        if (fnName == "RS_OnMountWatchTimer" || fnName == "RS_OnMountStateChanged"
            || fnName == "OnRep_ActiveMountActor" || fnName == "OnRep_ActiveMountId") {
            if (auto* owner = source->GetOuterPrivate(); MountRuntime::Detail::Usable(owner) && owner->IsA<AActor>()) {
                EvaluatePlayerMountState(static_cast<AActor*>(owner), source);
            }
            return;
        }

        if (fnName == "OnRep_ReplicatedMountState") {
            if (auto* owner = source->GetOuterPrivate(); MountRuntime::Detail::Usable(owner) && owner->IsA<AActor>()) {
                ArmPlayerWatch(static_cast<AActor*>(owner));
            }
            return;
        }

        if (fnName == "RS_OnClientInputTimer") {
            SampleAndSendClientInput(source);
            return;
        }

        if (fnName == "ServerUpdateMountFlightInput") {
            ReceiveServerFlightInput(source, function, parms);
            return;
        }

        if (fnName == "RS_OnServerFlightTimer") {
            if (source->IsA<AActor>()) {
                TickServerMountActor(static_cast<AActor*>(source));
            }
            return;
        }

        if (fnName == "OnRep_MountConfigPayload") {
            if (source->IsA<AActor>()) {
                const auto raw = GetStrField(source, TEXT("MountConfigPayload"));
                if (!raw.empty()) {
                    const auto parsed = nlohmann::json::parse(raw, nullptr, false);
                    if (parsed.is_object()) ApplyVisualRigJsonToActor(static_cast<AActor*>(source), parsed);
                }
            }
            return;
        }

        if (fnName == "ReceiveEndPlay") {
            if (source->IsA<AActor>()) {
                OnActorEndPlay(static_cast<AActor*>(source));
            }
        }
    }

private:
    std::unordered_map<RC::Unreal::AActor*, ActiveMountSession> m_sessions;
    std::unordered_map<RC::Unreal::AActor*, RC::Unreal::AActor*> m_actorToCharacter;

    void EvaluatePlayerMountState(RC::Unreal::AActor* character, RC::Unreal::UObject* bridgeComp) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return;

        UObject* mountComp = nullptr;
        std::string activePath;
        const bool mounted = ReadCharacterActiveMount(character, mountComp, activePath);
        const auto profileOpt = mounted
            ? PS::MountDefinitions::MountBridgeProfileRegistry::Get().Lookup(activePath)
            : std::nullopt;

        auto existingIt = m_sessions.find(character);
        if (!profileOpt.has_value()) {
            if (existingIt != m_sessions.end()) {
                TeardownSession(existingIt->second, /*destroyActor=*/true);
                m_sessions.erase(existingIt);
            }
            return;
        }

        if (existingIt != m_sessions.end()) {
            if (PS::CookedPakRegistryManifest::Detail::Fold(existingIt->second.MountPath)
                == PS::CookedPakRegistryManifest::Detail::Fold(profileOpt->MountPath)) {
                return; // Already active on this exact profile.
            }
            TeardownSession(existingIt->second, /*destroyActor=*/true);
            m_sessions.erase(existingIt);
        }

        ActiveMountSession session;
        session.Character.Assign(character);
        if (MountRuntime::Detail::Usable(bridgeComp)) session.BridgeComponent.Assign(bridgeComp);
        session.MountPath = profileOpt->MountPath;
        session.Profile = *profileOpt;
        session.LastTickAt = std::chrono::steady_clock::now();

        if (!profileOpt->VisualRig || profileOpt->VisualRig->HideStockMountMesh) {
            SetStockMountHidden(mountComp, true);
            session.StockHidden = true;
        }

        if (HasAuthority(character)) {
            if (auto* actorCls = MountRuntime::Detail::ResolveClassBlocking(PS::MountDefinitions::SharedMountActorClassPath)) {
                const FVector spawnLoc = ActorHelper::GetActorLocation(character);
                FRotator spawnRot{};
                try {
                    ActorHelper::FunctionCall getRot(character, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                    getRot.Invoke();
                    spawnRot = getRot.Result<FRotator>();
                } catch (...) {}

                auto* mountActor = ActorHelper::SpawnActor(character->GetWorld(), actorCls, spawnLoc, spawnRot,
                    [character](AActor* spawned) {
                        ActorHelper::SetObjectRef(spawned, STR("Owner"), character);
                    });
                if (MountRuntime::Detail::Usable(mountActor)) {
                    session.MountActor.Assign(mountActor);
                    m_actorToCharacter[mountActor] = character;
                    const auto cfgJson = SerializeVisualRig(*profileOpt);
                    ApplyVisualRigJsonToActor(mountActor, cfgJson);
                    SetStrField(mountActor, TEXT("MountConfigPayload"), cfgJson.dump());
                    SetBoolField(mountActor, TEXT("bMountActive"), true);

                    if (MountRuntime::Detail::Usable(bridgeComp)) {
                        ActorHelper::SetObjectRef(bridgeComp, STR("ActiveMountActor"), mountActor);
                        SetStrField(bridgeComp, TEXT("ActiveMountId"), profileOpt->MountPath);
                    }
                    SetObjectTimer(mountActor, "RS_OnServerFlightTimer", 0.0166f, /*looping=*/true);
                }
            }

            if (profileOpt->Flight && profileOpt->Flight->Enabled) {
                if (auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
                    MountRuntime::Detail::Usable(charMove)) {
                    try {
                        const uint8 moveFlying = 5;
                        const uint8 customMode = 0;
                        ActorHelper::FunctionCall setMode(charMove, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
                        setMode.Arg(TEXT("NewMovementMode"), moveFlying)
                               .Arg(TEXT("NewCustomMode"), customMode)
                               .Invoke();
                        SetDoubleField(charMove, TEXT("MaxFlySpeed"), profileOpt->Flight->MaxFlySpeed);
                        SetDoubleField(charMove, TEXT("BrakingDecelerationFlying"), profileOpt->Flight->BrakingDeceleration);
                        session.FlightModeActive = true;
                    } catch (...) {}
                }
            }
        }

        if (IsLocallyControlled(character) && MountRuntime::Detail::Usable(bridgeComp)
            && profileOpt->Flight && profileOpt->Flight->Enabled) {
            SetObjectTimer(bridgeComp, "RS_OnClientInputTimer", 0.033f, /*looping=*/true);
        }

        m_sessions.emplace(character, std::move(session));
    }

    void SampleAndSendClientInput(RC::Unreal::UObject* bridgeComp) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(bridgeComp)) return;
        auto* owner = bridgeComp->GetOuterPrivate();
        if (!MountRuntime::Detail::Usable(owner) || !owner->IsA<AActor>()) return;
        auto* character = static_cast<AActor*>(owner);
        if (!IsLocallyControlled(character)) return;

        double fwd = 0.0, right = 0.0, vert = 0.0, yaw = 0.0, pitch = 0.0;
        bool boost = false;

        try {
            ActorHelper::FunctionCall getCtrlRot(character, TEXT("/Script/Engine.Pawn:GetControlRotation"));
            getCtrlRot.Invoke();
            const auto rot = getCtrlRot.Result<FRotator>();
            yaw = rot.GetYaw();
            pitch = rot.GetPitch();
            if (pitch > 180.0) pitch -= 360.0;
        } catch (...) {}

        if (!PS::Storefront::IsDedicatedServer() && IsForegroundGameProcess()) {
            const bool keyW = (GetAsyncKeyState('W') & 0x8000) != 0;
            const bool keyS = (GetAsyncKeyState('S') & 0x8000) != 0;
            const bool keyD = (GetAsyncKeyState('D') & 0x8000) != 0;
            const bool keyA = (GetAsyncKeyState('A') & 0x8000) != 0;
            const bool keySpace = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
            const bool keyCtrl = (GetAsyncKeyState(VK_LCONTROL) & 0x8000) != 0 || (GetAsyncKeyState('C') & 0x8000) != 0;
            boost = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0;
            fwd = (keyW ? 1.0 : 0.0) - (keyS ? 1.0 : 0.0);
            right = (keyD ? 1.0 : 0.0) - (keyA ? 1.0 : 0.0);
            vert = (keySpace ? 1.0 : 0.0) - (keyCtrl ? 1.0 : 0.0);
        }

        try {
            ActorHelper::FunctionCall rpc(bridgeComp,
                STR("/RuneSchemaMountBridge/Blueprints/BPC_RuneSchemaMountBridge.BPC_RuneSchemaMountBridge_C:ServerUpdateMountFlightInput"));
            rpc.Arg(TEXT("Forward"), fwd)
               .Arg(TEXT("Right"), right)
               .Arg(TEXT("Vertical"), vert)
               .Arg(TEXT("ControlYaw"), yaw)
               .Arg(TEXT("ControlPitch"), pitch)
               .Arg(TEXT("Boosting"), boost)
               .Invoke();
        } catch (...) {
            if (auto* fn = bridgeComp->GetFunctionByNameInChain(TEXT("ServerUpdateMountFlightInput"))) {
                try {
                    ActorHelper::FunctionCall rpcFallback(bridgeComp, fn);
                    rpcFallback.Arg(TEXT("Forward"), fwd)
                               .Arg(TEXT("Right"), right)
                               .Arg(TEXT("Vertical"), vert)
                               .Arg(TEXT("ControlYaw"), yaw)
                               .Arg(TEXT("ControlPitch"), pitch)
                               .Arg(TEXT("Boosting"), boost)
                               .Invoke();
                } catch (...) {}
            }
        }
    }

    void ReceiveServerFlightInput(RC::Unreal::UObject* bridgeComp, RC::Unreal::UFunction* fn, void* parms) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(bridgeComp) || !fn || !parms) return;
        auto* owner = bridgeComp->GetOuterPrivate();
        if (!MountRuntime::Detail::Usable(owner) || !owner->IsA<AActor>()) return;
        auto* character = static_cast<AActor*>(owner);
        if (!HasAuthority(character)) return;

        auto it = m_sessions.find(character);
        if (it == m_sessions.end()) return;

        const auto readNum = [&](const TCHAR* name) -> double {
            if (auto* p = CastField<FNumericProperty>(fn->GetPropertyByNameInChain(name)))
                return std::clamp(p->GetFloatingPointPropertyValue(p->ContainerPtrToValuePtr<void>(parms)), -360.0, 360.0);
            return 0.0;
        };
        auto& inp = it->second.Input;
        inp.Forward = std::clamp(readNum(TEXT("Forward")), -1.0, 1.0);
        inp.Right = std::clamp(readNum(TEXT("Right")), -1.0, 1.0);
        inp.Vertical = std::clamp(readNum(TEXT("Vertical")), -1.0, 1.0);
        inp.ControlYaw = readNum(TEXT("ControlYaw"));
        inp.ControlPitch = std::clamp(readNum(TEXT("ControlPitch")), -85.0, 85.0);
        if (auto* bp = CastField<FBoolProperty>(fn->GetPropertyByNameInChain(TEXT("Boosting")))) {
            inp.Boosting = bp->GetPropertyValueInContainer(parms);
        }
        inp.UpdatedAt = std::chrono::steady_clock::now();
    }

    void TickServerMountActor(RC::Unreal::AActor* mountActor) {
        using namespace RC::Unreal;
        auto mapIt = m_actorToCharacter.find(mountActor);
        if (mapIt == m_actorToCharacter.end()) {
            ClearObjectTimer(mountActor, "RS_OnServerFlightTimer");
            return;
        }
        auto sessIt = m_sessions.find(mapIt->second);
        if (sessIt == m_sessions.end()) {
            m_actorToCharacter.erase(mapIt);
            ClearObjectTimer(mountActor, "RS_OnServerFlightTimer");
            return;
        }

        auto& sess = sessIt->second;
        auto* character = static_cast<AActor*>(sess.Character.Get());
        if (!MountRuntime::Detail::Usable(character) || !MountRuntime::Detail::Usable(mountActor)) {
            TeardownSession(sess, /*destroyActor=*/true);
            m_sessions.erase(sessIt);
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - sess.LastTickAt).count();
        sess.LastTickAt = now;
        dt = std::clamp(dt, 0.001, 0.05);

        auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
        FVector vel(0.0, 0.0, 0.0);
        bool grounded = false;

        if (MountRuntime::Detail::Usable(charMove)) {
            if (auto* velProp = CastField<FStructProperty>(
                    PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("Velocity")));
                velProp && velProp->GetElementSize() == sizeof(FVector)) {
                std::memcpy(&vel, velProp->ContainerPtrToValuePtr<void>(charMove), sizeof(FVector));
            }
            try {
                ActorHelper::FunctionCall onGround(charMove, TEXT("/Script/Engine.CharacterMovementComponent:IsMovingOnGround"));
                onGround.Invoke();
                grounded = onGround.Result<bool>();
            } catch (...) {}
        }

        const auto& inp = sess.Input;
        double yawDeg = inp.ControlYaw;
        if (sess.Profile.Flight && sess.Profile.Flight->Enabled && MountRuntime::Detail::Usable(charMove)) {
            const auto& fl = *sess.Profile.Flight;
            constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
            const double yawRad = yawDeg * kDegToRad;
            const double pitchRad = inp.ControlPitch * kDegToRad;

            const double cosYaw = std::cos(yawRad), sinYaw = std::sin(yawRad);
            const double cosPitch = std::cos(pitchRad), sinPitch = std::sin(pitchRad);

            const double boostScale = inp.Boosting ? fl.BoostMultiplier : 1.0;
            const double pitchBoost = 1.0 + std::clamp(-sinPitch * fl.PitchSpeedInfluence, -0.25, 0.45);
            const double maxSpeed = fl.MaxFlySpeed * boostScale * pitchBoost;

            const double fwdX = cosYaw * cosPitch;
            const double fwdY = sinYaw * cosPitch;
            const double fwdZ = sinPitch;
            const double rightX = -sinYaw;
            const double rightY = cosYaw;

            double targetX = (fwdX * inp.Forward + rightX * inp.Right) * maxSpeed;
            double targetY = (fwdY * inp.Forward + rightY * inp.Right) * maxSpeed;
            double targetZ = (fwdZ * inp.Forward * maxSpeed)
                + (inp.Vertical >= 0.0 ? inp.Vertical * fl.AscendSpeed : inp.Vertical * fl.DescendSpeed);

            if (!fl.HoverAllowed && std::abs(inp.Forward) < 0.05 && std::abs(inp.Vertical) < 0.05) {
                targetZ -= 250.0;
            }

            const bool hasInput = std::abs(inp.Forward) > 0.01 || std::abs(inp.Right) > 0.01 || std::abs(inp.Vertical) > 0.01;
            const double rate = (hasInput ? fl.Acceleration : fl.BrakingDeceleration) * dt;
            const auto stepToward = [&](double cur, double tgt) {
                const double diff = tgt - cur;
                if (std::abs(diff) <= rate) return tgt;
                return cur + (diff > 0.0 ? rate : -rate);
            };
            vel = FVector(stepToward(vel.X(), targetX), stepToward(vel.Y(), targetY), stepToward(vel.Z(), targetZ));
            SetDoubleField(charMove, TEXT("MaxFlySpeed"), maxSpeed);
            if (auto* velProp = CastField<FStructProperty>(
                    PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("Velocity")));
                velProp && velProp->GetElementSize() == sizeof(FVector)) {
                std::memcpy(velProp->ContainerPtrToValuePtr<void>(charMove), &vel, sizeof(FVector));
            }
        } else {
            try {
                ActorHelper::FunctionCall getRot(character, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                getRot.Invoke();
                yawDeg = getRot.Result<FRotator>().GetYaw();
            } catch (...) {}
        }

        double yawDelta = yawDeg - sess.LastYaw;
        while (yawDelta > 180.0) yawDelta -= 360.0;
        while (yawDelta < -180.0) yawDelta += 360.0;
        sess.LastYaw = yawDeg;

        const double maxBank = sess.Profile.Flight ? sess.Profile.Flight->MaxBankRoll : 20.0;
        const double horizSpeed = std::hypot(vel.X(), vel.Y());
        const double totalSpeed = std::sqrt(horizSpeed * horizSpeed + vel.Z() * vel.Z());
        const double targetBank = grounded ? 0.0 : std::clamp((yawDelta / dt) * 0.18 * std::clamp(horizSpeed / 900.0, 0.0, 1.0), -maxBank, maxBank);
        const double targetPitch = grounded ? 0.0 : std::clamp(std::atan2(vel.Z(), std::max(200.0, horizSpeed)) * (180.0 / 3.14159265358979323846), -55.0, 55.0);

        const double interpAlpha = std::clamp(dt * 8.0, 0.0, 1.0);
        sess.SmoothedBankRoll += (targetBank - sess.SmoothedBankRoll) * interpAlpha;
        sess.SmoothedClimbPitch += (targetPitch - sess.SmoothedClimbPitch) * interpAlpha;

        const FVector charLoc = ActorHelper::GetActorLocation(character);
        const FRotator actorRot(sess.SmoothedClimbPitch, yawDeg, sess.SmoothedBankRoll);
        try {
            const bool sweep = false, teleport = false;
            ActorHelper::FunctionCall moveActor(mountActor, TEXT("/Script/Engine.Actor:K2_SetActorLocationAndRotation"));
            moveActor.Arg(TEXT("NewLocation"), charLoc)
                     .Arg(TEXT("NewRotation"), actorRot)
                     .Arg(TEXT("bSweep"), sweep)
                     .Arg(TEXT("bTeleport"), teleport)
                     .Invoke();
        } catch (...) {}

        const bool hovering = !grounded && horizSpeed < 120.0 && std::abs(vel.Z()) < 160.0;
        const std::int32_t flightMode = grounded ? 0 : (hovering ? 3 : 2);
        SetBoolField(mountActor, TEXT("bGrounded"), grounded);
        SetBoolField(mountActor, TEXT("bBoosting"), inp.Boosting);
        SetBoolField(mountActor, TEXT("bHovering"), hovering);
        SetIntField(mountActor, TEXT("FlightMode"), flightMode);
        SetDoubleField(mountActor, TEXT("FlightSpeed"), totalSpeed);
        SetDoubleField(mountActor, TEXT("ForwardSpeed"), horizSpeed);
        SetDoubleField(mountActor, TEXT("VerticalSpeed"), vel.Z());
        SetDoubleField(mountActor, TEXT("ClimbPitch"), sess.SmoothedClimbPitch);
        SetDoubleField(mountActor, TEXT("BankRoll"), sess.SmoothedBankRoll);
        SetDoubleField(mountActor, TEXT("BoostAlpha"), inp.Boosting ? 1.0 : 0.0);
        SetDoubleField(mountActor, TEXT("ForwardInput"), inp.Forward);
        SetDoubleField(mountActor, TEXT("RightInput"), inp.Right);
        SetDoubleField(mountActor, TEXT("VerticalInput"), inp.Vertical);
    }

    void OnActorEndPlay(RC::Unreal::AActor* actor) {
        auto sessIt = m_sessions.find(actor);
        if (sessIt != m_sessions.end()) {
            TeardownSession(sessIt->second, /*destroyActor=*/true);
            m_sessions.erase(sessIt);
            return;
        }
        auto mapIt = m_actorToCharacter.find(actor);
        if (mapIt != m_actorToCharacter.end()) {
            auto charIt = m_sessions.find(mapIt->second);
            if (charIt != m_sessions.end()) {
                TeardownSession(charIt->second, /*destroyActor=*/false);
                m_sessions.erase(charIt);
            }
            m_actorToCharacter.erase(mapIt);
        }
    }

    void TeardownSession(ActiveMountSession& sess, bool destroyActor) {
        using namespace RC::Unreal;
        auto* character = static_cast<AActor*>(sess.Character.Get());
        auto* bridgeComp = sess.BridgeComponent.Get();
        auto* mountActor = static_cast<AActor*>(sess.MountActor.Get());

        if (bridgeComp) {
            ClearObjectTimer(bridgeComp, "RS_OnClientInputTimer");
            if (MountRuntime::Detail::Usable(bridgeComp) && MountRuntime::Detail::Usable(character) && HasAuthority(character)) {
                ActorHelper::SetObjectRef(bridgeComp, STR("ActiveMountActor"), nullptr);
                SetStrField(bridgeComp, TEXT("ActiveMountId"), "");
            }
        }

        if (sess.StockHidden && MountRuntime::Detail::Usable(character)) {
            try {
                ActorHelper::FunctionCall getComp(character, TEXT("/Script/Dominion.DominionPlayerCharacter:GetMountComponent"));
                getComp.Invoke();
                if (auto* mountComp = getComp.Result<UObject*>(); MountRuntime::Detail::Usable(mountComp)) {
                    SetStockMountHidden(mountComp, false);
                }
            } catch (...) {}
            sess.StockHidden = false;
        }

        if (sess.FlightModeActive && MountRuntime::Detail::Usable(character) && HasAuthority(character)) {
            if (auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
                MountRuntime::Detail::Usable(charMove)) {
                try {
                    const uint8 moveFalling = 3;
                    const uint8 customMode = 0;
                    ActorHelper::FunctionCall setMode(charMove, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
                    setMode.Arg(TEXT("NewMovementMode"), moveFalling)
                           .Arg(TEXT("NewCustomMode"), customMode)
                           .Invoke();
                } catch (...) {}
            }
            sess.FlightModeActive = false;
        }

        if (mountActor) {
            m_actorToCharacter.erase(mountActor);
            ClearObjectTimer(mountActor, "RS_OnServerFlightTimer");
            if (MountRuntime::Detail::Usable(mountActor)) {
                ClearManagedObjects(mountActor);
                if (destroyActor) {
                    try { ActorHelper::DestroyActor(mountActor); } catch (...) {}
                }
            }
        }
    }
};

} // namespace DragonWilds::MountBridgeRuntime
