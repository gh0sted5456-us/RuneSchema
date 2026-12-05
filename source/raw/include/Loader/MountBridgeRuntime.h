#pragma once
// Shared runtime driver for `RuneSchema.RegistryBridge`'s cooked `/Game/RuneSchema/MountBridge` Blueprints
// (`BP_RuneSchemaMountActor` + `BPC_RuneSchemaMountBridge`). Event-driven mount detection (zero idle timers
// or polling when unmounted), scene-hierarchy rider/saddle attachment, direct animation playback with
// hysteresis, and co-op predicted 3D flight for `mounts/*.json(c)` entries declaring `VisualRig` and/or `Flight`.
#include "Loader/MountRuntime.h"
#include "Unreal/Rotator.hpp"
#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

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

enum class LocomotionTier : std::uint8_t {
    Idle = 0,
    Walk = 1,
    Run = 2,
    Sprint = 3,
    Airborne = 4
};

struct ActorVisualState {
    bool Initialized = false;
    bool HasVisualRig = false;
    PS::MountDefinitions::MountVisualRigSpec Rig;
    PS::WeakObjectHandle IdleAnim;
    PS::WeakObjectHandle WalkAnim;
    PS::WeakObjectHandle RunAnim;
    PS::WeakObjectHandle SprintAnim;
    PS::WeakObjectHandle JumpAnim;
    PS::WeakObjectHandle FlyAnim;
    PS::WeakObjectHandle HoverAnim;
    PS::WeakObjectHandle CurrentAnim;
    LocomotionTier CurrentTier = LocomotionTier::Idle;
    double LastPlayRate = -1.0;
    double LastCapsuleHalfHeight = -1.0;
    bool HasAnyDirectAnim = false;
    bool HasSaddleMesh = false;
    RC::Unreal::FRotator ComposedSaddleRelRot{0.0, -90.0, 0.0};
    RC::Unreal::FRotator ComposedRiderRelRot{0.0, -90.0, 0.0};
};

struct ActiveMountSession {
    PS::WeakObjectHandle Character;
    PS::WeakObjectHandle BridgeComponent;
    PS::WeakObjectHandle MountActor;
    PS::WeakObjectHandle SavedRiderAnimClass;
    std::string MountPath;
    PS::MountDefinitions::MountBridgeProfile Profile;
    FlightInputIntent Input;
    FlightInputIntent LastSentClientInput;
    std::chrono::steady_clock::time_point LastClientRpcAt{};
    double LastYaw = 0.0;
    double SmoothedBankRoll = 0.0;
    double SmoothedClimbPitch = 0.0;
    double OriginalMaxFlySpeed = 600.0;
    double OriginalBrakingDecelFlying = 0.0;
    bool SavedMovementDefaults = false;
    bool StockHidden = false;
    bool RiderAttached = false;
    bool RiderAnimOverridden = false;
    bool RiderAnimAttempted = false;
    bool FlightModeActive = false;
    bool ClientInputTimerArmed = false;
    std::chrono::steady_clock::time_point LastTickAt{};
    // When the locally predicted client last stepped flight (its dt is measured, like the server's).
    std::chrono::steady_clock::time_point LastClientStepAt{};
    // When flight mode last switched; walking<->flying waits FlightModeSettle after a switch so a landing or
    // lift-off cannot flap between modes (and fight the server's corrections) on consecutive steps.
    std::chrono::steady_clock::time_point FlightModeChangedAt{};
};
inline constexpr std::chrono::milliseconds FlightModeSettle{350};

struct Quat4d {
    double X = 0.0, Y = 0.0, Z = 0.0, W = 1.0;
};

// Exact UE5 FRotator <-> FQuat conversion (left-handed Z-up: Yaw around +Z, Pitch around +Y, Roll around +X)
// so composing MeshRotation / -90 deg Yaw with ClimbPitch & BankRoll never swaps Pitch and Roll axes.
inline Quat4d RotatorToQuat(const RC::Unreal::FRotator& r) noexcept {
    constexpr double kDegToHalfRad = 3.14159265358979323846 / 360.0;
    const double p = std::fmod(r.GetPitch(), 360.0) * kDegToHalfRad;
    const double y = std::fmod(r.GetYaw(), 360.0) * kDegToHalfRad;
    const double rl = std::fmod(r.GetRoll(), 360.0) * kDegToHalfRad;
    const double sp = std::sin(p), cp = std::cos(p);
    const double sy = std::sin(y), cy = std::cos(y);
    const double sr = std::sin(rl), cr = std::cos(rl);
    return Quat4d{
        cr * sp * sy - sr * cp * cy,
        -cr * sp * cy - sr * cp * sy,
        cr * cp * sy - sr * sp * cy,
        cr * cp * cy + sr * sp * sy
    };
}

inline Quat4d MultiplyQuat(const Quat4d& parentQ, const Quat4d& localQ) noexcept {
    // Applies localQ first, then parentQ (matching UE FQuat::operator* when composing parent * child transforms).
    return Quat4d{
        parentQ.W * localQ.X + parentQ.X * localQ.W + parentQ.Y * localQ.Z - parentQ.Z * localQ.Y,
        parentQ.W * localQ.Y - parentQ.X * localQ.Z + parentQ.Y * localQ.W + parentQ.Z * localQ.X,
        parentQ.W * localQ.Z + parentQ.X * localQ.Y - parentQ.Y * localQ.X + parentQ.Z * localQ.W,
        parentQ.W * localQ.W - parentQ.X * localQ.X - parentQ.Y * localQ.Y - parentQ.Z * localQ.Z
    };
}

inline RC::Unreal::FRotator QuatToRotator(const Quat4d& qIn) noexcept {
    constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;
    const double norm = std::sqrt(qIn.X * qIn.X + qIn.Y * qIn.Y + qIn.Z * qIn.Z + qIn.W * qIn.W);
    const Quat4d q = (norm > 1e-12)
        ? Quat4d{qIn.X / norm, qIn.Y / norm, qIn.Z / norm, qIn.W / norm}
        : Quat4d{};

    const double singularityTest = q.Z * q.X - q.W * q.Y;
    const double yawY = 2.0 * (q.W * q.Z + q.X * q.Y);
    const double yawX = 1.0 - 2.0 * (q.Y * q.Y + q.Z * q.Z);
    constexpr double kThreshold = 0.4999995;

    double pitch = 0.0, yaw = 0.0, roll = 0.0;
    if (singularityTest < -kThreshold) {
        pitch = -90.0;
        yaw = std::atan2(yawY, yawX) * kRadToDeg;
        roll = -yaw - (2.0 * std::atan2(q.X, q.W) * kRadToDeg);
    } else if (singularityTest > kThreshold) {
        pitch = 90.0;
        yaw = std::atan2(yawY, yawX) * kRadToDeg;
        roll = yaw - (2.0 * std::atan2(q.X, q.W) * kRadToDeg);
    } else {
        pitch = std::asin(2.0 * singularityTest) * kRadToDeg;
        yaw = std::atan2(yawY, yawX) * kRadToDeg;
        roll = std::atan2(-2.0 * (q.W * q.X + q.Y * q.Z), 1.0 - 2.0 * (q.X * q.X + q.Y * q.Y)) * kRadToDeg;
    }
    return RC::Unreal::FRotator(pitch, yaw, roll);
}

inline RC::Unreal::FRotator ComposeRotators(const RC::Unreal::FRotator& baseRot,
                                            const RC::Unreal::FRotator& localDeltaRot) noexcept {
    return QuatToRotator(MultiplyQuat(RotatorToQuat(baseRot), RotatorToQuat(localDeltaRot)));
}

class Controller {
public:
    static Controller& Get() {
        static Controller instance;
        return instance;
    }

    void Reset() {
        for (auto& [key, session] : m_sessions) {
            (void)key;
            TeardownSession(session, /*destroyActor=*/true, /*keepMountHiddenForDismount=*/false);
        }
        m_sessions.clear();
        m_actorToCharacter.clear();
        m_actorVisuals.clear();
        m_dismountHiddenMountComps.clear();
        m_riderRestorePending.clear();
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
        if (!MountRuntime::Detail::Usable(target)) return;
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

    static bool IsCharacterMovingOnGround(RC::Unreal::UObject* charMove) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(charMove)) return true;
        try {
            // IsMovingOnGround is declared on UNavMovementComponent (superclass of UCharacterMovementComponent).
            ActorHelper::FunctionCall onGround(charMove, TEXT("/Script/Engine.NavMovementComponent:IsMovingOnGround"));
            onGround.Invoke();
            return onGround.Result<bool>();
        } catch (...) {}
        if (auto* modeProp = PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("MovementMode"))) {
            void* ptr = modeProp->ContainerPtrToValuePtr<void>(charMove);
            std::int64_t mode = 0;
            if (auto* ep = CastField<FEnumProperty>(modeProp); ep && ep->GetUnderlyingProperty()) {
                mode = ep->GetUnderlyingProperty()->GetSignedIntPropertyValue(ptr);
            } else if (auto* np = CastField<FNumericProperty>(modeProp)) {
                mode = np->GetSignedIntPropertyValue(ptr);
            }
            // MOVE_Walking == 1, MOVE_NavWalking == 2
            return mode == 1 || mode == 2;
        }
        return true;
    }

    static void AssignSkeletalMeshAsset(RC::Unreal::UObject* skelComp, RC::Unreal::UObject* meshAsset) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(skelComp) || !MountRuntime::Detail::Usable(meshAsset)) return;
        // SetSkeletalMeshAsset is declared on USkeletalMeshComponent (NOT USkinnedMeshComponent).
        try {
            ActorHelper::FunctionCall setMesh(skelComp, TEXT("/Script/Engine.SkeletalMeshComponent:SetSkeletalMeshAsset"));
            setMesh.Arg(TEXT("NewMesh"), meshAsset).Invoke();
            return;
        } catch (...) {}
        try {
            const bool reinitPose = true;
            ActorHelper::FunctionCall setSkinned(skelComp, TEXT("/Script/Engine.SkinnedMeshComponent:SetSkinnedAssetAndUpdate"));
            setSkinned.Arg(TEXT("NewMesh"), meshAsset).Arg(TEXT("bReinitPose"), reinitPose).Invoke();
        } catch (...) {}
    }

    static double GetDoubleField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name, double fallback = 0.0) {
        using namespace RC::Unreal;
        if (!obj) return fallback;
        if (auto* p = CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            p && p->GetArrayDim() == 1) {
            return p->GetFloatingPointPropertyValue(p->ContainerPtrToValuePtr<void>(obj));
        }
        return fallback;
    }

    static bool GetBoolField(RC::Unreal::UObject* obj, const RC::Unreal::TCHAR* name, bool fallback = false) {
        using namespace RC::Unreal;
        if (!obj) return fallback;
        if (auto* p = CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(obj->GetClassPrivate(), name));
            p && p->GetArrayDim() == 1) {
            return p->GetPropertyValueInContainer(obj);
        }
        return fallback;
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
        if (!MountRuntime::Detail::Usable(mountActor) || !MountRuntime::Detail::Usable(asset)) return;
        auto* arrProp = CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(mountActor->GetClassPrivate(), TEXT("ManagedObjects")));
        auto* inner = arrProp ? CastField<FObjectProperty>(arrProp->GetInner()) : nullptr;
        if (!arrProp || !inner || inner->GetElementSize() != sizeof(UObject*)) return;
        UECustom::FScriptArrayHelper helper(arrProp->ContainerPtrToValuePtr<void>(mountActor), arrProp);
        helper.Add(&asset);
    }

    static void ClearManagedObjects(RC::Unreal::UObject* mountActor) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountActor)) return;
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
            nlohmann::json vrj = {
                {"SkeletalMesh", vr.SkeletalMesh},
                {"AnimBP", vr.AnimBP},
                {"MaterialOverrides", vr.MaterialOverrides},
                {"SaddleMesh", vr.SaddleMesh},
                {"SaddleSocket", vr.SaddleSocket},
                {"SaddleSeatSocket", vr.SaddleSeatSocket},
                {"SaddleScale", vr.SaddleScale},
                {"SaddleOffset", {vr.SaddleOffset[0], vr.SaddleOffset[1], vr.SaddleOffset[2]}},
                {"SaddleRotation", {vr.SaddleRotation[0], vr.SaddleRotation[1], vr.SaddleRotation[2]}},
                {"RiderSocket", vr.RiderSocket},
                {"RiderAnimBP", vr.RiderAnimBP},
                {"Scale", vr.Scale},
                {"MeshOffset", {vr.MeshOffset[0], vr.MeshOffset[1], vr.MeshOffset[2]}},
                {"MeshRotation", {vr.MeshRotation[0], vr.MeshRotation[1], vr.MeshRotation[2]}},
                {"AlignToCapsuleBottom", vr.AlignToCapsuleBottom},
                {"RiderOffset", {vr.RiderOffset[0], vr.RiderOffset[1], vr.RiderOffset[2]}},
                {"RiderRotation", {vr.RiderRotation[0], vr.RiderRotation[1], vr.RiderRotation[2]}},
                {"AttachRiderToVisualRig", vr.AttachRiderToVisualRig},
                {"HideStockMountMesh", vr.HideStockMountMesh}
            };
            if (vr.Animations) {
                const auto& a = *vr.Animations;
                vrj["Animations"] = {
                    {"Idle", a.Idle}, {"Walk", a.Walk}, {"Run", a.Run}, {"Sprint", a.Sprint},
                    {"Jump", a.Jump}, {"Fly", a.Fly}, {"Hover", a.Hover},
                    {"WalkSpeedThreshold", a.WalkSpeedThreshold},
                    {"RunSpeedThreshold", a.RunSpeedThreshold},
                    {"SprintSpeedThreshold", a.SprintSpeedThreshold},
                    {"ReferenceWalkSpeed", a.ReferenceWalkSpeed},
                    {"ReferenceRunSpeed", a.ReferenceRunSpeed},
                    {"ReferenceSprintSpeed", a.ReferenceSprintSpeed},
                    {"ReferenceFlySpeed", a.ReferenceFlySpeed}
                };
            }
            j["VisualRig"] = std::move(vrj);
        }
        return j;
    }

    static PS::MountDefinitions::MountVisualRigSpec DeserializeVisualRigSpec(const nlohmann::json& vr) {
        PS::MountDefinitions::MountVisualRigSpec spec;
        if (!vr.is_object()) return spec;
        spec.SkeletalMesh = vr.value("SkeletalMesh", std::string{});
        spec.AnimBP = vr.value("AnimBP", std::string{});
        if (vr.contains("MaterialOverrides") && vr["MaterialOverrides"].is_array()) {
            for (const auto& m : vr["MaterialOverrides"]) {
                if (m.is_string()) spec.MaterialOverrides.push_back(m.get<std::string>());
                else if (m.is_null()) spec.MaterialOverrides.emplace_back();
            }
        }
        spec.SaddleMesh = vr.value("SaddleMesh", std::string{});
        spec.SaddleSocket = vr.value("SaddleSocket", std::string("Root"));
        spec.SaddleSeatSocket = vr.value("SaddleSeatSocket", std::string("Socket_Mount_Player"));
        spec.SaddleScale = vr.value("SaddleScale", 1.0);
        spec.RiderSocket = vr.value("RiderSocket", std::string("Socket_Mount_Player"));
        spec.RiderAnimBP = vr.value("RiderAnimBP", std::string{});
        spec.Scale = vr.value("Scale", 1.0);
        spec.AlignToCapsuleBottom = vr.value("AlignToCapsuleBottom", false);
        spec.AttachRiderToVisualRig = vr.value("AttachRiderToVisualRig", true);
        spec.HideStockMountMesh = vr.value("HideStockMountMesh", true);
        const auto readVec = [&](const char* key, std::array<double, 3> def) {
            if (vr.contains(key) && vr[key].is_array() && vr[key].size() == 3) {
                return std::array<double, 3>{vr[key][0].get<double>(), vr[key][1].get<double>(), vr[key][2].get<double>()};
            }
            return def;
        };
        spec.SaddleOffset = readVec("SaddleOffset", {0.0, 0.0, 0.0});
        spec.SaddleRotation = readVec("SaddleRotation", {0.0, 0.0, 0.0});
        spec.MeshOffset = readVec("MeshOffset", {0.0, 0.0, 0.0});
        spec.MeshRotation = readVec("MeshRotation", {0.0, -90.0, 0.0});
        spec.RiderOffset = readVec("RiderOffset", {0.0, 0.0, 0.0});
        spec.RiderRotation = readVec("RiderRotation", {0.0, 0.0, 0.0});
        if (vr.contains("Animations") && vr["Animations"].is_object()) {
            const auto& aj = vr["Animations"];
            PS::MountDefinitions::MountAnimationsSpec a;
            a.Idle = aj.value("Idle", std::string{});
            a.Walk = aj.value("Walk", std::string{});
            a.Run = aj.value("Run", std::string{});
            a.Sprint = aj.value("Sprint", std::string{});
            a.Jump = aj.value("Jump", std::string{});
            a.Fly = aj.value("Fly", std::string{});
            a.Hover = aj.value("Hover", std::string{});
            a.WalkSpeedThreshold = aj.value("WalkSpeedThreshold", 35.0);
            a.RunSpeedThreshold = aj.value("RunSpeedThreshold", 340.0);
            a.SprintSpeedThreshold = aj.value("SprintSpeedThreshold", 780.0);
            a.ReferenceWalkSpeed = aj.value("ReferenceWalkSpeed", 240.0);
            a.ReferenceRunSpeed = aj.value("ReferenceRunSpeed", 580.0);
            a.ReferenceSprintSpeed = aj.value("ReferenceSprintSpeed", 900.0);
            a.ReferenceFlySpeed = aj.value("ReferenceFlySpeed", 1400.0);
            spec.Animations = std::move(a);
        }
        return spec;
    }

    static void LinkCompatibleSkeletons(RC::Unreal::UObject* skelMesh, RC::Unreal::UObject* animAsset) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(skelMesh) || !MountRuntime::Detail::Usable(animAsset)) return;
        auto* meshSkel = ActorHelper::GetObjectRef(skelMesh, STR("Skeleton"));
        auto* animSkel = ActorHelper::GetObjectRef(animAsset, STR("Skeleton"));
        if (!MountRuntime::Detail::Usable(meshSkel) || !MountRuntime::Detail::Usable(animSkel) || meshSkel == animSkel) return;
        try {
            ActorHelper::FunctionCall addA(meshSkel, TEXT("/Script/Engine.Skeleton:AddCompatibleSkeleton"));
            addA.Arg(TEXT("SourceSkeleton"), animSkel).Invoke();
        } catch (...) {}
        try {
            ActorHelper::FunctionCall addB(animSkel, TEXT("/Script/Engine.Skeleton:AddCompatibleSkeleton"));
            addB.Arg(TEXT("SourceSkeleton"), meshSkel).Invoke();
        } catch (...) {}
    }

    static RC::Unreal::FVector GetSocketWorldLocation(RC::Unreal::UObject* sceneComp, const std::string& socketName) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(sceneComp)) return FVector(0.0, 0.0, 0.0);
        try {
            const FName sock = socketName.empty()
                ? FName(NAME_None)
                : FName(PS::ToWideSafe(socketName).c_str(), FNAME_Add);
            ActorHelper::FunctionCall call(sceneComp, TEXT("/Script/Engine.SceneComponent:GetSocketLocation"));
            call.Arg(TEXT("InSocketName"), sock).Invoke();
            return call.Result<FVector>();
        } catch (...) {
            return FVector(0.0, 0.0, 0.0);
        }
    }

    static bool DoesComponentSocketExist(RC::Unreal::UObject* sceneComp, const std::string& socketName) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(sceneComp) || socketName.empty()) return false;
        try {
            const FName sock(PS::ToWideSafe(socketName).c_str(), FNAME_Add);
            ActorHelper::FunctionCall call(sceneComp, TEXT("/Script/Engine.SceneComponent:DoesSocketExist"));
            call.Arg(TEXT("InSocketName"), sock).Invoke();
            return call.Result<bool>();
        } catch (...) {
            return false;
        }
    }

    static void SetComponentRelativeLocationAndRotation(RC::Unreal::UObject* sceneComp,
                                                        const RC::Unreal::FVector& loc,
                                                        const RC::Unreal::FRotator& rot) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(sceneComp)) return;
        try {
            const bool sweep = false, teleport = true;
            ActorHelper::FunctionCall call(sceneComp, TEXT("/Script/Engine.SceneComponent:K2_SetRelativeLocationAndRotation"));
            call.Arg(TEXT("NewLocation"), loc)
                .Arg(TEXT("NewRotation"), rot)
                .Arg(TEXT("bSweep"), sweep)
                .Arg(TEXT("bTeleport"), teleport)
                .Invoke();
        } catch (...) {}
    }

    static RC::Unreal::UObject* GetSceneAttachParent(RC::Unreal::UObject* sceneComp) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(sceneComp)) return nullptr;
        if (auto* p = ActorHelper::GetObjectRef(sceneComp, STR("AttachParent"))) return p;
        try {
            ActorHelper::FunctionCall getParent(sceneComp, TEXT("/Script/Engine.SceneComponent:GetAttachParent"));
            getParent.Invoke();
            return getParent.Result<UObject*>();
        } catch (...) {
            return nullptr;
        }
    }

    // Returns whether childComp ended up attached to parentComp. Callers write relative transforms only on success:
    // on an unattached component they are world transforms (a failed SceneRoot attach would put the mount actor at
    // the world origin, a failed rider attach would reset the rider's mesh).
    static bool AttachSceneComponent(RC::Unreal::UObject* childComp, RC::Unreal::UObject* parentComp,
                                     const RC::Unreal::FName& socketName,
                                     std::uint8_t locRule, std::uint8_t rotRule, std::uint8_t scaleRule) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(childComp) || !MountRuntime::Detail::Usable(parentComp)) return false;
        try {
            const bool weld = false;
            ActorHelper::FunctionCall attach(childComp, TEXT("/Script/Engine.SceneComponent:K2_AttachToComponent"));
            attach.Arg(TEXT("Parent"), parentComp)
                  .Arg(TEXT("SocketName"), socketName)
                  .Arg(TEXT("LocationRule"), locRule)
                  .Arg(TEXT("RotationRule"), rotRule)
                  .Arg(TEXT("ScaleRule"), scaleRule)
                  .Arg(TEXT("bWeldSimulatedBodies"), weld)
                  .Invoke();
        } catch (...) {}
        return GetSceneAttachParent(childComp) == parentComp;
    }

    static void AttachMountActorToCharacter(RC::Unreal::AActor* mountActor, RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountActor) || !MountRuntime::Detail::Usable(character)) return;
        auto* sceneRoot = ActorHelper::GetObjectRef(mountActor, STR("SceneRoot"));
        if (!MountRuntime::Detail::Usable(sceneRoot)) sceneRoot = ActorHelper::GetObjectRef(mountActor, STR("RootComponent"));
        auto* capComp = ActorHelper::GetObjectRef(character, STR("CapsuleComponent"));
        if (!MountRuntime::Detail::Usable(capComp)) capComp = ActorHelper::GetObjectRef(character, STR("RootComponent"));
        if (!MountRuntime::Detail::Usable(sceneRoot) || !MountRuntime::Detail::Usable(capComp)) return;
        if (GetSceneAttachParent(sceneRoot) == capComp) return;
        // SnapToTarget (2) for Location & Rotation, KeepWorld (1) for Scale so mountActor moves natively with character every frame.
        if (AttachSceneComponent(sceneRoot, capComp, FName(NAME_None), /*SnapToTarget=*/2, /*SnapToTarget=*/2, /*KeepWorld=*/1))
            SetComponentRelativeLocationAndRotation(sceneRoot, FVector(0.0, 0.0, 0.0), FRotator(0.0, 0.0, 0.0));
    }

    static double GetCharacterCapsuleHalfHeight(RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return 90.0;
        if (auto* cap = ActorHelper::GetObjectRef(character, STR("CapsuleComponent"));
            MountRuntime::Detail::Usable(cap)) {
            try {
                ActorHelper::FunctionCall call(cap, TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
                call.Invoke();
                const float h = call.Result<float>();
                if (h > 5.0f && h < 2000.0f) return static_cast<double>(h);
            } catch (...) {}
        }
        return 90.0;
    }

    // Projects a world-space point into SceneRoot's unscaled local coordinate space (X=Forward, Y=Right, Z=Up).
    static RC::Unreal::FVector WorldPointToActorLocal(const RC::Unreal::FVector& actorOrigin,
                                                      const RC::Unreal::FRotator& actorRot,
                                                      const RC::Unreal::FVector& worldPt) noexcept {
        using namespace RC::Unreal;
        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        const double sp = std::sin(actorRot.GetPitch() * kDegToRad);
        const double cp = std::cos(actorRot.GetPitch() * kDegToRad);
        const double sy = std::sin(actorRot.GetYaw() * kDegToRad);
        const double cy = std::cos(actorRot.GetYaw() * kDegToRad);
        const double sr = std::sin(actorRot.GetRoll() * kDegToRad);
        const double cr = std::cos(actorRot.GetRoll() * kDegToRad);

        const double fx = cp * cy, fy = cp * sy, fz = sp;
        const double rx = sr * sp * cy - cr * sy, ry = sr * sp * sy + cr * cy, rz = -sr * cp;
        const double ux = -(cr * sp * cy + sr * sy), uy = cy * sr - cr * sp * sy, uz = cr * cp;

        const double dx = worldPt.X() - actorOrigin.X();
        const double dy = worldPt.Y() - actorOrigin.Y();
        const double dz = worldPt.Z() - actorOrigin.Z();

        return FVector(
            dx * fx + dy * fy + dz * fz,
            dx * rx + dy * ry + dz * rz,
            dx * ux + dy * uy + dz * uz);
    }

    void ApplyVisualRigJsonToActor(RC::Unreal::AActor* mountActor, const nlohmann::json& config) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountActor)) return;

        ActorVisualState& vs = m_actorVisuals[mountActor];
        vs = ActorVisualState{};
        vs.Initialized = true;

        if (!config.is_object() || !config.contains("VisualRig") || !config["VisualRig"].is_object()) {
            return;
        }
        vs.HasVisualRig = true;
        vs.Rig = DeserializeVisualRigSpec(config["VisualRig"]);

        // Dedicated servers never render skeletal meshes or attach client camera riders.
        if (PS::Storefront::IsDedicatedServer()) {
            return;
        }

        // Precompute exact quaternion-composed relative rotations under SceneRoot (zero Pitch/Roll axis swap).
        vs.ComposedSaddleRelRot = ComposeRotators(
            FRotator(vs.Rig.MeshRotation[0], vs.Rig.MeshRotation[1], vs.Rig.MeshRotation[2]),
            FRotator(vs.Rig.SaddleRotation[0], vs.Rig.SaddleRotation[1], vs.Rig.SaddleRotation[2]));
        vs.ComposedRiderRelRot = ComposeRotators(
            FRotator(0.0, -90.0, 0.0),
            FRotator(vs.Rig.RiderRotation[0], vs.Rig.RiderRotation[1], vs.Rig.RiderRotation[2]));

        auto* displayMount = ActorHelper::GetObjectRef(mountActor, STR("DisplayMount"));
        auto* displaySaddle = ActorHelper::GetObjectRef(mountActor, STR("DisplaySaddle"));
        auto* riderAnchor = ActorHelper::GetObjectRef(mountActor, STR("RiderAnchor"));
        if (!MountRuntime::Detail::Usable(displayMount)) return;

        UObject* loadedSkelMesh = nullptr;
        if (!vs.Rig.SkeletalMesh.empty()) {
            loadedSkelMesh = MountRuntime::Detail::ResolveAssetBlocking(vs.Rig.SkeletalMesh);
            if (loadedSkelMesh) {
                AddManagedObject(mountActor, loadedSkelMesh);
                AssignSkeletalMeshAsset(displayMount, loadedSkelMesh);
            }
        }

        if (vs.Rig.Animations.has_value()) {
            const auto& animSpec = *vs.Rig.Animations;
            const auto loadAnim = [&](const std::string& p, PS::WeakObjectHandle& dst) {
                if (p.empty()) return;
                auto* a = MountRuntime::Detail::ResolveAssetBlocking(p);
                if (MountRuntime::Detail::Usable(a)) {
                    AddManagedObject(mountActor, a);
                    if (loadedSkelMesh) LinkCompatibleSkeletons(loadedSkelMesh, a);
                    dst.Assign(a);
                    vs.HasAnyDirectAnim = true;
                }
            };
            loadAnim(animSpec.Idle, vs.IdleAnim);
            loadAnim(animSpec.Walk, vs.WalkAnim);
            loadAnim(animSpec.Run, vs.RunAnim);
            loadAnim(animSpec.Sprint, vs.SprintAnim);
            loadAnim(animSpec.Jump, vs.JumpAnim);
            loadAnim(animSpec.Fly, vs.FlyAnim);
            loadAnim(animSpec.Hover, vs.HoverAnim);
        }

        if (vs.HasAnyDirectAnim) {
            try {
                const uint8 singleNodeMode = 1; // EAnimationMode::AnimationSingleNode
                const bool forceInit = true;
                ActorHelper::FunctionCall setMode(displayMount, TEXT("/Script/Engine.SkeletalMeshComponent:SetAnimationMode"));
                setMode.Arg(TEXT("InAnimationMode"), singleNodeMode)
                       .Arg(TEXT("bForceInitAnimScriptInstance"), forceInit)
                       .Invoke();
            } catch (...) {}
            UObject* initial = vs.IdleAnim.Get();
            if (!MountRuntime::Detail::Usable(initial)) initial = vs.WalkAnim.Get();
            if (!MountRuntime::Detail::Usable(initial)) initial = vs.RunAnim.Get();
            if (!MountRuntime::Detail::Usable(initial)) initial = vs.FlyAnim.Get();
            if (MountRuntime::Detail::Usable(initial)) {
                try {
                    const bool loop = true;
                    ActorHelper::FunctionCall play(displayMount, TEXT("/Script/Engine.SkeletalMeshComponent:PlayAnimation"));
                    play.Arg(TEXT("NewAnimToPlay"), initial).Arg(TEXT("bLooping"), loop).Invoke();
                    vs.CurrentAnim.Assign(initial);
                    vs.CurrentTier = LocomotionTier::Idle;
                    vs.LastPlayRate = 1.0;
                } catch (...) {}
            }
        } else if (!vs.Rig.AnimBP.empty()) {
            if (auto* animCls = MountRuntime::Detail::ResolveClassBlocking(vs.Rig.AnimBP)) {
                AddManagedObject(mountActor, animCls);
                try {
                    ActorHelper::FunctionCall setAnim(displayMount, TEXT("/Script/Engine.SkeletalMeshComponent:SetAnimInstanceClass"));
                    setAnim.Arg(TEXT("NewClass"), static_cast<UObject*>(animCls)).Invoke();
                } catch (...) {}
            }
        }

        for (std::size_t idx = 0; idx < vs.Rig.MaterialOverrides.size(); ++idx) {
            const auto& matPath = vs.Rig.MaterialOverrides[idx];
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

        const double scaleVal = std::max(0.05, vs.Rig.Scale);
        try {
            const FVector scaleVec(scaleVal, scaleVal, scaleVal);
            ActorHelper::FunctionCall setScale(displayMount, TEXT("/Script/Engine.SceneComponent:SetRelativeScale3D"));
            setScale.Arg(TEXT("NewScale3D"), scaleVec).Invoke();
        } catch (...) {}

        SetComponentRelativeLocationAndRotation(
            displayMount,
            FVector(vs.Rig.MeshOffset[0], vs.Rig.MeshOffset[1], vs.Rig.MeshOffset[2]),
            FRotator(vs.Rig.MeshRotation[0], vs.Rig.MeshRotation[1], vs.Rig.MeshRotation[2]));

        if (MountRuntime::Detail::Usable(displaySaddle)) {
            if (!vs.Rig.SaddleMesh.empty()) {
                if (auto* saddleMesh = MountRuntime::Detail::ResolveAssetBlocking(vs.Rig.SaddleMesh)) {
                    AddManagedObject(mountActor, saddleMesh);
                    AssignSkeletalMeshAsset(displaySaddle, saddleMesh);
                    vs.HasSaddleMesh = true;
                }
            }
            try {
                const bool visible = vs.HasSaddleMesh;
                const bool propagate = false;
                ActorHelper::FunctionCall setVis(displaySaddle, TEXT("/Script/Engine.SceneComponent:SetVisibility"));
                setVis.Arg(TEXT("bNewVisibility"), visible).Arg(TEXT("bPropagateToChildren"), propagate).Invoke();
            } catch (...) {}
            if (vs.HasSaddleMesh) {
                // DisplaySaddle is a direct child of unscaled SceneRoot, so SaddleScale applies directly in world units.
                const double saddleScaleVal = std::max(0.05, vs.Rig.SaddleScale);
                try {
                    const FVector sVec(saddleScaleVal, saddleScaleVal, saddleScaleVal);
                    ActorHelper::FunctionCall setScale(displaySaddle, TEXT("/Script/Engine.SceneComponent:SetRelativeScale3D"));
                    setScale.Arg(TEXT("NewScale3D"), sVec).Invoke();
                } catch (...) {}
                SetComponentRelativeLocationAndRotation(
                    displaySaddle,
                    FVector(vs.Rig.SaddleOffset[0], vs.Rig.SaddleOffset[1], vs.Rig.SaddleOffset[2]),
                    vs.ComposedSaddleRelRot);
            }
        }

        if (MountRuntime::Detail::Usable(riderAnchor)) {
            SetComponentRelativeLocationAndRotation(
                riderAnchor,
                FVector(vs.Rig.RiderOffset[0], vs.Rig.RiderOffset[1], vs.Rig.RiderOffset[2]),
                vs.ComposedRiderRelRot);
        }
    }

    // Reads active mount path & mounted/dismounting state from ADominionPlayerCharacter's UDominionMountComponent.
    static bool ReadCharacterActiveMount(RC::Unreal::AActor* character, RC::Unreal::UObject*& mountCompOut,
                                         std::string& mountPathOut, bool& isDismountingOut) {
        using namespace RC::Unreal;
        mountCompOut = nullptr;
        mountPathOut.clear();
        isDismountingOut = false;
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
            // EMountState in Dominion: 0=None, 1=Dismounted, 2=Mounting, 4=Mounted, 8=Dismounting.
            const auto foldedLabel = PS::CookedPakRegistryManifest::Detail::Fold(stateLabel);
            isDismountingOut = (rawState == 8)
                || foldedLabel.find("dismounting") != std::string::npos
                || foldedLabel.find("unmounting") != std::string::npos;
            isMounted = (rawState == 2 || rawState == 4)
                || (rawState != 0 && rawState != 1 && !isDismountingOut
                    && foldedLabel.find("unmounted") == std::string::npos
                    && foldedLabel.find("dismount") == std::string::npos
                    && foldedLabel.find("::none") == std::string::npos);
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

    static bool IsComponentDescendantOf(RC::Unreal::UObject* comp, RC::Unreal::UObject* ancestor) {
        if (!comp || !ancestor) return false;
        if (comp == ancestor) return true;
        for (int depth = 0; depth < 16 && MountRuntime::Detail::Usable(comp); ++depth) {
            comp = GetSceneAttachParent(comp);
            if (comp == ancestor) return true;
        }
        return false;
    }

    static void SetStockMountHidden(RC::Unreal::UObject* mountComp, RC::Unreal::AActor* character, bool hidden) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountComp)) return;
        const bool visible = !hidden;
        const bool propagate = false;
        try {
            // Never propagate to ADominionPlayerCharacter.Mesh (which UDominionMountComponent attaches under itself).
            ActorHelper::FunctionCall hideCall(mountComp, TEXT("/Script/Engine.SceneComponent:SetVisibility"));
            hideCall.Arg(TEXT("bNewVisibility"), visible).Arg(TEXT("bPropagateToChildren"), propagate).Invoke();
        } catch (...) {}

        // Also hide/restore any non-player child tack/FX components attached directly under mountComp.
        UObject* charMesh = MountRuntime::Detail::Usable(character)
            ? ActorHelper::GetObjectRef(character, STR("Mesh"))
            : nullptr;
        if (auto* childrenProp = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(mountComp->GetClassPrivate(), TEXT("AttachChildren")))) {
            if (auto* innerObj = CastField<FObjectPropertyBase>(childrenProp->GetInner());
                innerObj && innerObj->GetElementSize() == sizeof(UObject*)) {
                UECustom::FScriptArrayHelper arr(childrenProp->ContainerPtrToValuePtr<void>(mountComp), childrenProp);
                arr.ForEachElement([&](void* elem) {
                    if (!elem) return;
                    UObject* child = *static_cast<UObject**>(elem);
                    if (!MountRuntime::Detail::Usable(child)) return;
                    if (charMesh && IsComponentDescendantOf(child, charMesh)) return;
                    try {
                        ActorHelper::FunctionCall childVis(child, TEXT("/Script/Engine.SceneComponent:SetVisibility"));
                        childVis.Arg(TEXT("bNewVisibility"), visible).Arg(TEXT("bPropagateToChildren"), propagate).Invoke();
                    } catch (...) {}
                });
            }
        }
    }

    static void RestoreCharacterMeshTransform(RC::Unreal::AActor* character, bool forceReattachToCapsule = false) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return;
        auto* charMesh = ActorHelper::GetObjectRef(character, STR("Mesh"));
        if (!MountRuntime::Detail::Usable(charMesh)) return;
        auto* capComp = ActorHelper::GetObjectRef(character, STR("CapsuleComponent"));
        auto* attachParent = GetSceneAttachParent(charMesh);

        // A mesh whose parent is gone (RuneSchema's RiderAnchor, destroyed with the mount actor) goes back to the
        // capsule like a forced restore. A mesh the game parented elsewhere (its own mount component, with its seat
        // offset and yaw) is the game's: it is never moved or zeroed here.
        if (!MountRuntime::Detail::Usable(attachParent)) forceReattachToCapsule = true;
        if (forceReattachToCapsule && MountRuntime::Detail::Usable(capComp) && attachParent != capComp) {
            if (AttachSceneComponent(charMesh, capComp, FName(NAME_None), /*KeepRelative=*/0, /*KeepRelative=*/0, /*KeepWorld=*/1))
                attachParent = capComp;
        }

        if (capComp && attachParent == capComp) {
            FVector cdoLoc(0.0, 0.0, -GetCharacterCapsuleHalfHeight(character));
            FRotator cdoRot(0.0, -90.0, 0.0);
            if (auto* cdo = character->GetClassPrivate()->GetClassDefaultObject().Get()) {
                if (auto* cdoMesh = ActorHelper::GetObjectRef(cdo, STR("Mesh"));
                    MountRuntime::Detail::Usable(cdoMesh)) {
                    if (auto* lp = CastField<FStructProperty>(
                            PropertyHelper::GetPropertyByName(cdoMesh->GetClassPrivate(), TEXT("RelativeLocation")));
                        lp && lp->GetElementSize() == sizeof(FVector)) {
                        std::memcpy(&cdoLoc, lp->ContainerPtrToValuePtr<void>(cdoMesh), sizeof(FVector));
                    }
                    if (auto* rp = CastField<FStructProperty>(
                            PropertyHelper::GetPropertyByName(cdoMesh->GetClassPrivate(), TEXT("RelativeRotation")));
                        rp && rp->GetElementSize() == sizeof(FRotator)) {
                        std::memcpy(&cdoRot, rp->ContainerPtrToValuePtr<void>(cdoMesh), sizeof(FRotator));
                    }
                }
            }
            SetComponentRelativeLocationAndRotation(charMesh, cdoLoc, cdoRot);
            try {
                const FVector unitScale(1.0, 1.0, 1.0);
                ActorHelper::FunctionCall setScale(charMesh, TEXT("/Script/Engine.SceneComponent:SetRelativeScale3D"));
                setScale.Arg(TEXT("NewScale3D"), unitScale).Invoke();
            } catch (...) {}
        }
    }

    static void BindMountStateDelegateOnce(RC::Unreal::UObject* mountComp, RC::Unreal::UObject* bridgeComp) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountComp) || !MountRuntime::Detail::Usable(bridgeComp)) return;
        try {
            auto* field = PropertyHelper::GetPropertyByName(mountComp->GetClassPrivate(), TEXT("OnMountStateChanged"));
            // A sparse multicast delegate stores a one-byte FSparseDelegate in the object, not a script delegate list:
            // reading it as an inline delegate would read invalid memory (which catch(...) cannot catch). Only the
            // inline kind is bound; a sparse one leaves mount events to the lifecycle and ProcessEvent routes.
            if (!field || CastField<FMulticastSparseDelegateProperty>(field)) return;
            auto* delProp = CastField<FMulticastInlineDelegateProperty>(field);
            if (!delProp) return;
            void* propVal = delProp->ContainerPtrToValuePtr<void>(mountComp);
            if (!propVal) return;
            const FName cbName(TEXT("RS_OnMountStateChanged"), FNAME_Add);
            if (const auto* existing = delProp->GetMulticastDelegate(propVal)) {
                if (existing->Contains(bridgeComp, cbName)) return;
            }
            FScriptDelegate scriptDel;
            scriptDel.BindUFunction(bridgeComp, cbName);
            delProp->AddDelegate(scriptDel, mountComp, propVal);
        } catch (...) {}
    }

    // Event-driven player hookup: binds UDominionMountComponent.OnMountStateChanged -> BPC_RuneSchemaMountBridge.RS_OnMountStateChanged
    // and evaluates current state once. Starts ZERO idle timers when unmounted.
    void BindPlayerMountEvents(RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return;
        if (PS::MountDefinitions::MountBridgeProfileRegistry::Get().Snapshot().empty()) return;

        UObject* bridgeComp = nullptr;
        if (auto* bridgeClass = MountRuntime::Detail::ResolveClassBlocking(PS::MountDefinitions::SharedMountBridgeComponentClassPath)) {
            const auto comps = character->GetComponentsByClass(bridgeClass);
            if (comps.Num() > 0 && MountRuntime::Detail::Usable(comps[0])) {
                bridgeComp = comps[0];
            }
        }

        if (MountRuntime::Detail::Usable(bridgeComp)) {
            try {
                ActorHelper::FunctionCall getComp(character, TEXT("/Script/Dominion.DominionPlayerCharacter:GetMountComponent"));
                getComp.Invoke();
                if (auto* mountComp = getComp.Result<UObject*>(); MountRuntime::Detail::Usable(mountComp)) {
                    BindMountStateDelegateOnce(mountComp, bridgeComp);
                }
            } catch (...) {}
        }

        EvaluatePlayerMountState(character, bridgeComp);
    }

    void OnProcessEventPost(RC::Unreal::UObject* source, RC::Unreal::UFunction* function, void* parms) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(source) || !function) return;
        const FName fnFName = function->GetNamePrivate();

        static const FName fnOnMountStateChanged(TEXT("RS_OnMountStateChanged"), FNAME_Add);
        static const FName fnOnRepActiveMountActor(TEXT("OnRep_ActiveMountActor"), FNAME_Add);
        static const FName fnOnRepActiveMountId(TEXT("OnRep_ActiveMountId"), FNAME_Add);
        static const FName fnMount(TEXT("Mount"), FNAME_Add);
        static const FName fnServerMount(TEXT("ServerMount"), FNAME_Add);
        static const FName fnServerDismount(TEXT("ServerDismount"), FNAME_Add);
        static const FName fnOnRepReplicatedMountState(TEXT("OnRep_ReplicatedMountState"), FNAME_Add);
        static const FName fnOnRepEquippedMountData(TEXT("OnRep_EquippedMountData"), FNAME_Add);
        static const FName fnClientInputTimer(TEXT("RS_OnClientInputTimer"), FNAME_Add);
        static const FName fnServerUpdateInput(TEXT("ServerUpdateMountFlightInput"), FNAME_Add);
        static const FName fnServerFlightTimer(TEXT("RS_OnServerFlightTimer"), FNAME_Add);
        static const FName fnClientVisualTimer(TEXT("RS_OnClientVisualTimer"), FNAME_Add);
        static const FName fnOnRepMountConfig(TEXT("OnRep_MountConfigPayload"), FNAME_Add);
        static const FName fnMountActorEndPlay(TEXT("RS_OnMountActorEndPlay"), FNAME_Add);
        static const FName fnReceiveEndPlay(TEXT("ReceiveEndPlay"), FNAME_Add);

        if (fnFName == fnOnMountStateChanged || fnFName == fnOnRepActiveMountActor || fnFName == fnOnRepActiveMountId) {
            if (auto* owner = source->GetOuterPrivate(); MountRuntime::Detail::Usable(owner) && owner->IsA<AActor>()) {
                EvaluatePlayerMountState(static_cast<AActor*>(owner), source);
            }
            return;
        }

        if (fnFName == fnMount || fnFName == fnServerMount || fnFName == fnServerDismount
            || fnFName == fnOnRepReplicatedMountState || fnFName == fnOnRepEquippedMountData) {
            if (auto* owner = source->GetOuterPrivate(); MountRuntime::Detail::Usable(owner) && owner->IsA<AActor>()) {
                BindPlayerMountEvents(static_cast<AActor*>(owner));
            }
            return;
        }

        if (fnFName == fnClientInputTimer) {
            SampleAndSendClientInput(source);
            return;
        }

        if (fnFName == fnServerUpdateInput) {
            ReceiveServerFlightInput(source, function, parms);
            return;
        }

        if (fnFName == fnServerFlightTimer) {
            if (source->IsA<AActor>()) {
                TickServerMountActor(static_cast<AActor*>(source));
            }
            return;
        }

        if (fnFName == fnClientVisualTimer) {
            if (source->IsA<AActor>()) {
                TickClientMountActor(static_cast<AActor*>(source));
            }
            return;
        }

        if (fnFName == fnOnRepMountConfig) {
            if (source->IsA<AActor>()) {
                auto* mountActor = static_cast<AActor*>(source);
                if (auto* ownerObj = ActorHelper::GetObjectRef(mountActor, STR("Owner"));
                    MountRuntime::Detail::Usable(ownerObj) && ownerObj->IsA<AActor>()) {
                    AttachMountActorToCharacter(mountActor, static_cast<AActor*>(ownerObj));
                }
                const auto raw = GetStrField(mountActor, TEXT("MountConfigPayload"));
                if (!raw.empty()) {
                    const auto parsed = nlohmann::json::parse(raw, nullptr, false);
                    if (parsed.is_object()) ApplyVisualRigJsonToActor(mountActor, parsed);
                }
                if (!HasAuthority(mountActor) && !PS::Storefront::IsDedicatedServer()) {
                    SetObjectTimer(mountActor, "RS_OnClientVisualTimer", 0.033f, /*looping=*/true);
                }
            }
            return;
        }

        if (fnFName == fnMountActorEndPlay || fnFName == fnReceiveEndPlay) {
            if (source->IsA<AActor>()) {
                OnActorEndPlay(static_cast<AActor*>(source));
            }
        }
    }

private:
    std::unordered_map<RC::Unreal::AActor*, ActiveMountSession> m_sessions;
    std::unordered_map<RC::Unreal::AActor*, RC::Unreal::AActor*> m_actorToCharacter;
    std::unordered_map<RC::Unreal::AActor*, ActorVisualState> m_actorVisuals;
    std::unordered_map<RC::Unreal::AActor*, PS::WeakObjectHandle> m_dismountHiddenMountComps;
    // Characters whose rider mesh RuneSchema moved and still has to return to the capsule at Dismounted.
    std::unordered_set<RC::Unreal::AActor*> m_riderRestorePending;

    static RC::Unreal::UObject* FindPlayerBridgeComponent(RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return nullptr;
        auto* bridgeClass = MountRuntime::Detail::ResolveClassBlocking(PS::MountDefinitions::SharedMountBridgeComponentClassPath);
        if (!bridgeClass) return nullptr;
        const auto comps = character->GetComponentsByClass(bridgeClass);
        return (comps.Num() > 0 && MountRuntime::Detail::Usable(comps[0])) ? comps[0] : nullptr;
    }

    static bool IsGameplayInputActive(RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character) || !IsForegroundGameProcess()) return false;
        UObject* charObj = nullptr;
        UObject* ctrlObj = nullptr;
        MountRuntime::Detail::ResolvePlayerCharacterAndController(character, charObj, ctrlObj);
        if (!MountRuntime::Detail::Usable(ctrlObj)) return true;

        if (GetBoolField(ctrlObj, TEXT("bShowMouseCursor"), false)) {
            return false;
        }
        // ADominionPlayerController tracks CurrentInputMode vs MountedInputMode / GameplayInputMode.
        auto* curMode = ActorHelper::GetObjectRef(ctrlObj, STR("CurrentInputMode"));
        auto* mountedMode = ActorHelper::GetObjectRef(ctrlObj, STR("MountedInputMode"));
        auto* gameplayMode = ActorHelper::GetObjectRef(ctrlObj, STR("GameplayInputMode"));
        if (MountRuntime::Detail::Usable(curMode) && (MountRuntime::Detail::Usable(mountedMode) || MountRuntime::Detail::Usable(gameplayMode))) {
            return curMode == mountedMode || curMode == gameplayMode;
        }
        return true;
    }

    static void EnterFlightMovement(ActiveMountSession& sess, RC::Unreal::UObject* charMove) {
        using namespace RC::Unreal;
        if (!sess.Profile.Flight || !sess.Profile.Flight->Enabled || !MountRuntime::Detail::Usable(charMove)) return;
        if (!sess.SavedMovementDefaults) {
            sess.OriginalMaxFlySpeed = GetDoubleField(charMove, TEXT("MaxFlySpeed"), 600.0);
            sess.OriginalBrakingDecelFlying = GetDoubleField(charMove, TEXT("BrakingDecelerationFlying"), 0.0);
            sess.SavedMovementDefaults = true;
        }
        if (!sess.FlightModeActive) {
            try {
                const uint8 moveFlying = 5;
                const uint8 customMode = 0;
                ActorHelper::FunctionCall setMode(charMove, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
                setMode.Arg(TEXT("NewMovementMode"), moveFlying)
                       .Arg(TEXT("NewCustomMode"), customMode)
                       .Invoke();
                SetDoubleField(charMove, TEXT("MaxFlySpeed"), sess.Profile.Flight->MaxFlySpeed);
                SetDoubleField(charMove, TEXT("BrakingDecelerationFlying"), sess.Profile.Flight->BrakingDeceleration);
                sess.FlightModeActive = true;
            } catch (...) {}
        }
    }

    static void ExitFlightMovement(ActiveMountSession& sess, RC::Unreal::UObject* charMove, std::uint8_t newMode) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(charMove)) {
            sess.FlightModeActive = false;
            return;
        }
        if (sess.SavedMovementDefaults) {
            SetDoubleField(charMove, TEXT("MaxFlySpeed"), sess.OriginalMaxFlySpeed);
            SetDoubleField(charMove, TEXT("BrakingDecelerationFlying"), sess.OriginalBrakingDecelFlying);
        }
        if (sess.FlightModeActive) {
            try {
                const uint8 customMode = 0;
                ActorHelper::FunctionCall setMode(charMove, TEXT("/Script/Engine.CharacterMovementComponent:SetMovementMode"));
                setMode.Arg(TEXT("NewMovementMode"), newMode)
                       .Arg(TEXT("NewCustomMode"), customMode)
                       .Invoke();
            } catch (...) {}
            sess.FlightModeActive = false;
        }
    }

    static bool HasWalkableGroundDirectlyBelow(RC::Unreal::AActor* character) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return false;
        auto* ksl = KismetSystemLibraryCDO();
        if (!ksl) return false;
        try {
            const FVector loc = ActorHelper::GetActorLocation(character);
            const double halfHeight = GetCharacterCapsuleHalfHeight(character);
            const FVector start = loc;
            const FVector end(loc.X(), loc.Y(), loc.Z() - (halfHeight + 22.0));
            const uint8 traceChannel = 0; // TraceTypeQuery1 (Visibility)
            const bool traceComplex = false;
            const uint8 drawDebug = 0;
            const bool ignoreSelf = true;
            ActorHelper::FunctionCall trace(ksl, TEXT("/Script/Engine.KismetSystemLibrary:LineTraceSingle"));
            trace.Arg(TEXT("WorldContextObject"), static_cast<UObject*>(character))
                 .Arg(TEXT("Start"), start)
                 .Arg(TEXT("End"), end)
                 .Arg(TEXT("TraceChannel"), traceChannel)
                 .Arg(TEXT("bTraceComplex"), traceComplex)
                 .Arg(TEXT("DrawDebugType"), drawDebug)
                 .Arg(TEXT("bIgnoreSelf"), ignoreSelf)
                 .Invoke();
            return trace.Result<bool>();
        } catch (...) {
            return false;
        }
    }

    static void StepFlightMovementOnComponent(ActiveMountSession& sess, RC::Unreal::AActor* character,
                                              RC::Unreal::UObject* charMove, const FlightInputIntent& inp,
                                              double dt, RC::Unreal::FVector& velInOut, bool& groundedInOut) {
        using namespace RC::Unreal;
        if (!sess.Profile.Flight || !sess.Profile.Flight->Enabled || !MountRuntime::Detail::Usable(charMove)) return;

        // Allow flying mounts to stand/walk/run on terrain until Ascend is pressed or airborne!
        // Ascend always lifts off at once. Otherwise each switch waits FlightModeSettle after the previous one, and
        // leaving the ground by falling never re-enters flight while Descend is held (the rider is landing), so a
        // landing that briefly reads as airborne does not flip walking/flying on consecutive steps.
        const auto now = std::chrono::steady_clock::now();
        const bool settled = now - sess.FlightModeChangedAt >= FlightModeSettle;
        if (!sess.FlightModeActive) {
            if (inp.Vertical > 0.05 || (!groundedInOut && inp.Vertical >= -0.05 && settled)) {
                EnterFlightMovement(sess, charMove);
                sess.FlightModeChangedAt = now;
                groundedInOut = false;
            } else {
                return;
            }
        } else if (inp.Vertical < -0.05 && velInOut.Z() <= 10.0 && settled && HasWalkableGroundDirectlyBelow(character)) {
            ExitFlightMovement(sess, charMove, /*MOVE_Walking=*/1);
            sess.FlightModeChangedAt = now;
            groundedInOut = true;
            return;
        } else {
            groundedInOut = false;
        }

        const auto& fl = *sess.Profile.Flight;
        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        const double yawRad = inp.ControlYaw * kDegToRad;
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
        velInOut = FVector(stepToward(velInOut.X(), targetX), stepToward(velInOut.Y(), targetY), stepToward(velInOut.Z(), targetZ));
        SetDoubleField(charMove, TEXT("MaxFlySpeed"), maxSpeed);
        if (auto* velProp = CastField<FStructProperty>(
                PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("Velocity")));
            velProp && velProp->GetElementSize() == sizeof(FVector)) {
            std::memcpy(velProp->ContainerPtrToValuePtr<void>(charMove), &velInOut, sizeof(FVector));
        }
    }

    void EvaluatePlayerMountState(RC::Unreal::AActor* character, RC::Unreal::UObject* bridgeComp) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(character)) return;
        if (!MountRuntime::Detail::Usable(bridgeComp)) {
            bridgeComp = FindPlayerBridgeComponent(character);
        }

        UObject* mountComp = nullptr;
        std::string activePath;
        bool isDismounting = false;
        const bool mounted = ReadCharacterActiveMount(character, mountComp, activePath, isDismounting);
        if (MountRuntime::Detail::Usable(mountComp) && MountRuntime::Detail::Usable(bridgeComp)) {
            BindMountStateDelegateOnce(mountComp, bridgeComp);
        }

        const auto profileOpt = mounted
            ? PS::MountDefinitions::MountBridgeProfileRegistry::Get().Lookup(activePath)
            : std::nullopt;

        auto existingIt = m_sessions.find(character);
        if (existingIt != m_sessions.end() && existingIt->second.Character.Get() != character) {
            // Guard against stale raw-pointer reuse across destroyed actors.
            m_sessions.erase(existingIt);
            existingIt = m_sessions.end();
        }

        if (!profileOpt.has_value()) {
            if (existingIt != m_sessions.end()) {
                if (isDismounting && existingIt->second.StockHidden && MountRuntime::Detail::Usable(mountComp)) {
                    m_dismountHiddenMountComps[character].Assign(mountComp);
                }
                TeardownSession(existingIt->second, /*destroyActor=*/true, /*keepMountHiddenForDismount=*/isDismounting);
                m_sessions.erase(existingIt);
            }
            if (!isDismounting) {
                if (auto hidIt = m_dismountHiddenMountComps.find(character); hidIt != m_dismountHiddenMountComps.end()) {
                    if (auto* prevComp = hidIt->second.Get(); MountRuntime::Detail::Usable(prevComp)) {
                        SetStockMountHidden(prevComp, character, false);
                    }
                    m_dismountHiddenMountComps.erase(hidIt);
                }
                // Only a rider RuneSchema attached to its RiderAnchor and left there through Dismounting is restored
                // here; an unmanaged mount's rider belongs to the game.
                if (m_riderRestorePending.erase(character))
                    RestoreCharacterMeshTransform(character, /*forceReattachToCapsule=*/false);
            }
            return;
        }

        if (auto hidIt = m_dismountHiddenMountComps.find(character); hidIt != m_dismountHiddenMountComps.end()) {
            m_dismountHiddenMountComps.erase(hidIt);
        }

        if (existingIt != m_sessions.end()) {
            if (PS::CookedPakRegistryManifest::Detail::Fold(existingIt->second.MountPath)
                == PS::CookedPakRegistryManifest::Detail::Fold(profileOpt->MountPath)) {
                if (existingIt->second.StockHidden && MountRuntime::Detail::Usable(mountComp)) {
                    SetStockMountHidden(mountComp, character, true);
                }
                // On remote clients, bind ActiveMountActor if it replicated after the session started.
                if (!HasAuthority(character) && !MountRuntime::Detail::Usable(existingIt->second.MountActor.Get())
                    && MountRuntime::Detail::Usable(bridgeComp)) {
                    if (auto* repActor = static_cast<AActor*>(ActorHelper::GetObjectRef(bridgeComp, STR("ActiveMountActor")));
                        MountRuntime::Detail::Usable(repActor)) {
                        existingIt->second.MountActor.Assign(repActor);
                        m_actorToCharacter[repActor] = character;
                        AttachMountActorToCharacter(repActor, character);
                        if (!m_actorVisuals.contains(repActor)) {
                            const auto raw = GetStrField(repActor, TEXT("MountConfigPayload"));
                            const auto parsed = !raw.empty()
                                ? nlohmann::json::parse(raw, nullptr, false)
                                : SerializeVisualRig(*profileOpt);
                            if (parsed.is_object()) ApplyVisualRigJsonToActor(repActor, parsed);
                        }
                        if (!PS::Storefront::IsDedicatedServer()) {
                            UpdateMountActorVisuals(repActor, character, &existingIt->second);
                            SetObjectTimer(repActor, "RS_OnClientVisualTimer", 0.033f, /*looping=*/true);
                        }
                    }
                }
                // Possession can arrive after the session was built (joining while mounted, replication order).
                EnsureClientInputTimer(existingIt->second, character, bridgeComp);
                return;
            }
            TeardownSession(existingIt->second, /*destroyActor=*/true, /*keepMountHiddenForDismount=*/false);
            m_sessions.erase(existingIt);
        }

        ActiveMountSession session;
        session.Character.Assign(character);
        if (MountRuntime::Detail::Usable(bridgeComp)) session.BridgeComponent.Assign(bridgeComp);
        session.MountPath = profileOpt->MountPath;
        session.Profile = *profileOpt;
        session.LastTickAt = std::chrono::steady_clock::now();

        // Only hide the stock mount mesh when VisualRig is declared and requests HideStockMountMesh!
        if (profileOpt->VisualRig.has_value() && profileOpt->VisualRig->HideStockMountMesh) {
            SetStockMountHidden(mountComp, character, true);
            session.StockHidden = true;
        }
        session.RiderAttached = profileOpt->VisualRig.has_value() && profileOpt->VisualRig->AttachRiderToVisualRig;

        const bool flightEnabled = profileOpt->Flight.has_value() && profileOpt->Flight->Enabled;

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
                        spawned->SetFlags(RF_Transient);
                        ActorHelper::SetObjectRef(spawned, STR("Owner"), character);
                    });
                if (MountRuntime::Detail::Usable(mountActor)) {
                    session.MountActor.Assign(mountActor);
                    m_actorToCharacter[mountActor] = character;
                    AttachMountActorToCharacter(mountActor, character);
                    const auto cfgJson = SerializeVisualRig(*profileOpt);
                    ApplyVisualRigJsonToActor(mountActor, cfgJson);
                    SetStrField(mountActor, TEXT("MountConfigPayload"), cfgJson.dump());
                    SetBoolField(mountActor, TEXT("bMountActive"), true);
                    SetBoolField(mountActor, TEXT("bGrounded"), true);

                    if (MountRuntime::Detail::Usable(bridgeComp)) {
                        ActorHelper::SetObjectRef(bridgeComp, STR("ActiveMountActor"), mountActor);
                        SetStrField(bridgeComp, TEXT("ActiveMountId"), profileOpt->MountPath);
                    }
                    UpdateMountActorVisuals(mountActor, character, &session);

                    // Dedicated servers only need the server timer when 3D flight physics is enabled.
                    // Listen servers / Standalone run 60 Hz for flight or 30 Hz for ground-only VisualRig animation updates.
                    if (flightEnabled) {
                        SetObjectTimer(mountActor, "RS_OnServerFlightTimer", 0.0166f, /*looping=*/true);
                    } else if (!PS::Storefront::IsDedicatedServer() && profileOpt->VisualRig.has_value()) {
                        SetObjectTimer(mountActor, "RS_OnServerFlightTimer", 0.033f, /*looping=*/true);
                    }
                }
            }
        } else if (MountRuntime::Detail::Usable(bridgeComp)) {
            if (auto* repActor = static_cast<AActor*>(ActorHelper::GetObjectRef(bridgeComp, STR("ActiveMountActor")));
                MountRuntime::Detail::Usable(repActor)) {
                session.MountActor.Assign(repActor);
                m_actorToCharacter[repActor] = character;
                AttachMountActorToCharacter(repActor, character);
                if (!m_actorVisuals.contains(repActor)) {
                    const auto raw = GetStrField(repActor, TEXT("MountConfigPayload"));
                    const auto parsed = !raw.empty()
                        ? nlohmann::json::parse(raw, nullptr, false)
                        : SerializeVisualRig(*profileOpt);
                    if (parsed.is_object()) ApplyVisualRigJsonToActor(repActor, parsed);
                }
                if (!PS::Storefront::IsDedicatedServer()) {
                    UpdateMountActorVisuals(repActor, character, &session);
                    SetObjectTimer(repActor, "RS_OnClientVisualTimer", 0.033f, /*looping=*/true);
                }
            }
        }

        EnsureClientInputTimer(session, character, bridgeComp);

        m_sessions.emplace(character, std::move(session));
    }

    // Arms the 30 Hz input sampler once while this machine controls a flying mount's rider.
    static void EnsureClientInputTimer(ActiveMountSession& sess, RC::Unreal::AActor* character, RC::Unreal::UObject* bridgeComp) {
        if (sess.ClientInputTimerArmed) return;
        const bool flightEnabled = sess.Profile.Flight.has_value() && sess.Profile.Flight->Enabled;
        if (!flightEnabled || !MountRuntime::Detail::Usable(bridgeComp) || !IsLocallyControlled(character)) return;
        SetObjectTimer(bridgeComp, "RS_OnClientInputTimer", 0.033f, /*looping=*/true);
        sess.ClientInputTimerArmed = true;
    }

    void SampleAndSendClientInput(RC::Unreal::UObject* bridgeComp) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(bridgeComp)) return;
        auto* owner = bridgeComp->GetOuterPrivate();
        if (!MountRuntime::Detail::Usable(owner) || !owner->IsA<AActor>()) return;
        auto* character = static_cast<AActor*>(owner);
        auto sessIt = m_sessions.find(character);
        const bool session = sessIt != m_sessions.end() && sessIt->second.Character.Get() == character;
        // Control lost (pawn change, death) or no session: stop sampling instead of firing at 30 Hz until dismount.
        if (!session || !IsLocallyControlled(character)) {
            ClearObjectTimer(bridgeComp, "RS_OnClientInputTimer");
            if (session) sessIt->second.ClientInputTimerArmed = false;
            return;
        }
        auto& sess = sessIt->second;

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

        if (!PS::Storefront::IsDedicatedServer() && IsGameplayInputActive(character)) {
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

            // Controller / non-QWERTY horizontal movement fallback via Pawn::GetLastMovementInputVector.
            if (std::abs(fwd) < 0.01 && std::abs(right) < 0.01) {
                try {
                    ActorHelper::FunctionCall getMoveVec(character, TEXT("/Script/Engine.Pawn:GetLastMovementInputVector"));
                    getMoveVec.Invoke();
                    const FVector worldInput = getMoveVec.Result<FVector>();
                    if (std::hypot(worldInput.X(), worldInput.Y()) > 0.05) {
                        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
                        const double cy = std::cos(yaw * kDegToRad), sy = std::sin(yaw * kDegToRad);
                        fwd = std::clamp(worldInput.X() * cy + worldInput.Y() * sy, -1.0, 1.0);
                        right = std::clamp(-worldInput.X() * sy + worldInput.Y() * cy, -1.0, 1.0);
                    }
                } catch (...) {}
            }
        }

        const auto now = std::chrono::steady_clock::now();
        FlightInputIntent current{fwd, right, vert, yaw, pitch, boost, now};

        // On AutonomousProxy multiplayer clients, mirror flight movement mode & velocity locally to prevent prediction rubber-banding.
        if (!HasAuthority(character)) {
            if (auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
                MountRuntime::Detail::Usable(charMove)) {
                FVector vel(0.0, 0.0, 0.0);
                if (auto* velProp = CastField<FStructProperty>(
                        PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("Velocity")));
                    velProp && velProp->GetElementSize() == sizeof(FVector)) {
                    std::memcpy(&vel, velProp->ContainerPtrToValuePtr<void>(charMove), sizeof(FVector));
                }
                bool grounded = IsCharacterMovingOnGround(charMove);
                // Timers fire on frame boundaries, so the real interval differs from the nominal 33 ms; step by
                // the measured time like the server does, or the predicted client drifts from it.
                double dt = sess.LastClientStepAt.time_since_epoch().count() != 0
                    ? std::chrono::duration<double>(now - sess.LastClientStepAt).count() : 0.033;
                sess.LastClientStepAt = now;
                dt = std::clamp(dt, 0.001, 0.05);
                StepFlightMovementOnComponent(sess, character, charMove, current, dt, vel, grounded);
            }
        } else {
            // Standalone / Listen Server host: update server intent directly without RPC serialization overhead.
            sess.Input = current;
            return;
        }

        // Throttle ServerUpdateMountFlightInput RPCs when input is unchanged (150ms keepalive while active, zero spam when idle).
        const auto& prev = sess.LastSentClientInput;
        const bool inputChanged = std::abs(current.Forward - prev.Forward) > 0.01
            || std::abs(current.Right - prev.Right) > 0.01
            || std::abs(current.Vertical - prev.Vertical) > 0.01
            || current.Boosting != prev.Boosting
            || ((std::abs(current.Forward) > 0.01 || std::abs(current.Right) > 0.01 || sess.FlightModeActive)
                && (std::abs(current.ControlYaw - prev.ControlYaw) > 1.0
                    || std::abs(current.ControlPitch - prev.ControlPitch) > 1.0));
        const bool hasNonZero = std::abs(current.Forward) > 0.01 || std::abs(current.Right) > 0.01
            || std::abs(current.Vertical) > 0.01 || current.Boosting || sess.FlightModeActive;
        const double sinceLast = std::chrono::duration<double>(now - sess.LastClientRpcAt).count();
        if (!inputChanged && (!hasNonZero || sinceLast < 0.15)) {
            return;
        }

        sess.LastSentClientInput = current;
        sess.LastClientRpcAt = now;

        if (auto* fn = bridgeComp->GetFunctionByNameInChain(TEXT("ServerUpdateMountFlightInput"))) {
            try {
                ActorHelper::FunctionCall rpc(bridgeComp, fn);
                rpc.Arg(TEXT("Forward"), fwd)
                   .Arg(TEXT("Right"), right)
                   .Arg(TEXT("Vertical"), vert)
                   .Arg(TEXT("ControlYaw"), yaw)
                   .Arg(TEXT("ControlPitch"), pitch)
                   .Arg(TEXT("Boosting"), boost)
                   .Invoke();
            } catch (...) {}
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
        if (it == m_sessions.end() || it->second.Character.Get() != character) return;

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
        if (!MountRuntime::Detail::Usable(character) || character != mapIt->second || !MountRuntime::Detail::Usable(mountActor)) {
            TeardownSession(sess, /*destroyActor=*/true, /*keepMountHiddenForDismount=*/false);
            m_sessions.erase(sessIt);
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - sess.LastTickAt).count();
        sess.LastTickAt = now;
        dt = std::clamp(dt, 0.001, 0.05);

        // Expire stale remote client flight inputs after 500ms so packet loss or client freeze never causes runaway flight.
        if (sess.Input.UpdatedAt.time_since_epoch().count() != 0
            && std::chrono::duration<double>(now - sess.Input.UpdatedAt).count() > 0.5) {
            sess.Input.Forward = 0.0;
            sess.Input.Right = 0.0;
            sess.Input.Vertical = 0.0;
            sess.Input.Boosting = false;
        }

        auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
        FVector vel(0.0, 0.0, 0.0);
        bool grounded = true;

        if (MountRuntime::Detail::Usable(charMove)) {
            if (auto* velProp = CastField<FStructProperty>(
                    PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("Velocity")));
                velProp && velProp->GetElementSize() == sizeof(FVector)) {
                std::memcpy(&vel, velProp->ContainerPtrToValuePtr<void>(charMove), sizeof(FVector));
            }
            grounded = IsCharacterMovingOnGround(charMove);
        }

        const auto& inp = sess.Input;
        double yawDeg = inp.ControlYaw;
        if (sess.Profile.Flight && sess.Profile.Flight->Enabled && MountRuntime::Detail::Usable(charMove)) {
            StepFlightMovementOnComponent(sess, character, charMove, inp, dt, vel, grounded);
            if (grounded) {
                try {
                    ActorHelper::FunctionCall getRot(character, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
                    getRot.Invoke();
                    yawDeg = getRot.Result<FRotator>().GetYaw();
                } catch (...) {}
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

        const double maxBank = sess.Profile.Flight ? sess.Profile.Flight->MaxBankRoll : 0.0;
        const double horizSpeed = std::hypot(vel.X(), vel.Y());
        const double totalSpeed = std::sqrt(horizSpeed * horizSpeed + vel.Z() * vel.Z());
        const bool activeAirFlight = !grounded && sess.FlightModeActive;
        const double targetBank = activeAirFlight
            ? std::clamp((yawDelta / dt) * 0.18 * std::clamp(horizSpeed / 900.0, 0.0, 1.0), -maxBank, maxBank)
            : 0.0;
        const double targetPitch = activeAirFlight
            ? std::clamp(std::atan2(vel.Z(), std::max(200.0, horizSpeed)) * (180.0 / 3.14159265358979323846), -55.0, 55.0)
            : 0.0;

        const double interpAlpha = std::clamp(dt * 8.0, 0.0, 1.0);
        sess.SmoothedBankRoll += (targetBank - sess.SmoothedBankRoll) * interpAlpha;
        sess.SmoothedClimbPitch += (targetPitch - sess.SmoothedClimbPitch) * interpAlpha;

        // MountActor is scene-attached to character->CapsuleComponent; only update relative pitch/roll tilt when flying!
        AttachMountActorToCharacter(mountActor, character);
        if (auto* sceneRoot = ActorHelper::GetObjectRef(mountActor, STR("SceneRoot"));
            MountRuntime::Detail::Usable(sceneRoot)) {
            if (activeAirFlight || std::abs(sess.SmoothedClimbPitch) > 0.05 || std::abs(sess.SmoothedBankRoll) > 0.05) {
                SetComponentRelativeLocationAndRotation(
                    sceneRoot,
                    FVector(0.0, 0.0, 0.0),
                    FRotator(sess.SmoothedClimbPitch, 0.0, sess.SmoothedBankRoll));
            }
        }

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

        UpdateMountActorVisuals(mountActor, character, &sess);
    }

    void TickClientMountActor(RC::Unreal::AActor* mountActor) {
        using namespace RC::Unreal;
        if (!MountRuntime::Detail::Usable(mountActor) || PS::Storefront::IsDedicatedServer()) {
            ClearObjectTimer(mountActor, "RS_OnClientVisualTimer");
            return;
        }
        AActor* character = nullptr;
        if (auto mapIt = m_actorToCharacter.find(mountActor); mapIt != m_actorToCharacter.end()) {
            character = mapIt->second;
        } else if (auto* ownerObj = ActorHelper::GetObjectRef(mountActor, STR("Owner"));
                   MountRuntime::Detail::Usable(ownerObj) && ownerObj->IsA<AActor>()) {
            character = static_cast<AActor*>(ownerObj);
        }
        ActiveMountSession* sessPtr = nullptr;
        if (MountRuntime::Detail::Usable(character)) {
            AttachMountActorToCharacter(mountActor, character);
            if (auto sessIt = m_sessions.find(character);
                sessIt != m_sessions.end() && sessIt->second.Character.Get() == character) {
                sessPtr = &sessIt->second;
            }
        }
        if (auto* sceneRoot = ActorHelper::GetObjectRef(mountActor, STR("SceneRoot"));
            MountRuntime::Detail::Usable(sceneRoot)) {
            const double pitch = GetDoubleField(mountActor, TEXT("ClimbPitch"), 0.0);
            const double roll = GetDoubleField(mountActor, TEXT("BankRoll"), 0.0);
            SetComponentRelativeLocationAndRotation(sceneRoot, FVector(0.0, 0.0, 0.0), FRotator(pitch, 0.0, roll));
        }
        UpdateMountActorVisuals(mountActor, character, sessPtr);
    }

    void UpdateMountActorVisuals(RC::Unreal::AActor* mountActor, RC::Unreal::AActor* character,
                                 ActiveMountSession* sessPtr = nullptr) {
        using namespace RC::Unreal;
        if (PS::Storefront::IsDedicatedServer() || !MountRuntime::Detail::Usable(mountActor)) return;

        auto vsIt = m_actorVisuals.find(mountActor);
        if (vsIt == m_actorVisuals.end() || !vsIt->second.Initialized) {
            const auto raw = GetStrField(mountActor, TEXT("MountConfigPayload"));
            if (!raw.empty()) {
                const auto parsed = nlohmann::json::parse(raw, nullptr, false);
                if (parsed.is_object()) ApplyVisualRigJsonToActor(mountActor, parsed);
            } else {
                m_actorVisuals[mountActor].Initialized = true;
            }
            vsIt = m_actorVisuals.find(mountActor);
            if (vsIt == m_actorVisuals.end()) return;
        }
        auto& vs = vsIt->second;
        if (!vs.HasVisualRig) return;

        // Re-assert stock mount visibility hiding if native mount code toggled it back visible mid-transition.
        if (vs.Rig.HideStockMountMesh && MountRuntime::Detail::Usable(character)) {
            try {
                ActorHelper::FunctionCall getComp(character, TEXT("/Script/Dominion.DominionPlayerCharacter:GetMountComponent"));
                getComp.Invoke();
                if (auto* mountComp = getComp.Result<UObject*>(); MountRuntime::Detail::Usable(mountComp)) {
                    if (GetBoolField(mountComp, TEXT("bVisible"), false)) {
                        SetStockMountHidden(mountComp, character, true);
                    }
                }
            } catch (...) {}
        }

        auto* sceneRoot = ActorHelper::GetObjectRef(mountActor, STR("SceneRoot"));
        auto* displayMount = ActorHelper::GetObjectRef(mountActor, STR("DisplayMount"));
        auto* displaySaddle = ActorHelper::GetObjectRef(mountActor, STR("DisplaySaddle"));
        auto* riderAnchor = ActorHelper::GetObjectRef(mountActor, STR("RiderAnchor"));
        if (!MountRuntime::Detail::Usable(displayMount)) return;

        if (vs.Rig.AlignToCapsuleBottom && MountRuntime::Detail::Usable(character)) {
            const double capHalf = GetCharacterCapsuleHalfHeight(character);
            if (std::abs(capHalf - vs.LastCapsuleHalfHeight) > 0.25) {
                vs.LastCapsuleHalfHeight = capHalf;
                SetComponentRelativeLocationAndRotation(
                    displayMount,
                    FVector(vs.Rig.MeshOffset[0], vs.Rig.MeshOffset[1], -capHalf + vs.Rig.MeshOffset[2]),
                    FRotator(vs.Rig.MeshRotation[0], vs.Rig.MeshRotation[1], vs.Rig.MeshRotation[2]));
            }
        }

        if (vs.HasAnyDirectAnim && vs.Rig.Animations.has_value()) {
            const auto& animCfg = *vs.Rig.Animations;
            bool grounded = GetBoolField(mountActor, TEXT("bGrounded"), true);
            const bool hovering = GetBoolField(mountActor, TEXT("bHovering"), false);
            const bool boosting = GetBoolField(mountActor, TEXT("bBoosting"), false);
            double horizSpeed = GetDoubleField(mountActor, TEXT("ForwardSpeed"), 0.0);
            double flightSpeed = GetDoubleField(mountActor, TEXT("FlightSpeed"), horizSpeed);

            // On locally controlled clients, read live local velocity & grounded state directly for zero-latency anim response.
            if (MountRuntime::Detail::Usable(character) && !HasAuthority(character)) {
                if (auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
                    MountRuntime::Detail::Usable(charMove)) {
                    grounded = IsCharacterMovingOnGround(charMove);
                    if (auto* velProp = CastField<FStructProperty>(
                            PropertyHelper::GetPropertyByName(charMove->GetClassPrivate(), TEXT("Velocity")));
                        velProp && velProp->GetElementSize() == sizeof(FVector)) {
                        FVector localVel(0.0, 0.0, 0.0);
                        std::memcpy(&localVel, velProp->ContainerPtrToValuePtr<void>(charMove), sizeof(FVector));
                        horizSpeed = std::hypot(localVel.X(), localVel.Y());
                        flightSpeed = std::sqrt(horizSpeed * horizSpeed + localVel.Z() * localVel.Z());
                    }
                }
            }

            auto* idleAnim = vs.IdleAnim.Get();
            auto* walkAnim = vs.WalkAnim.Get();
            auto* runAnim = vs.RunAnim.Get();
            auto* sprintAnim = vs.SprintAnim.Get();
            auto* jumpAnim = vs.JumpAnim.Get();
            auto* flyAnim = vs.FlyAnim.Get();
            auto* hoverAnim = vs.HoverAnim.Get();

            const auto firstValid = [](std::initializer_list<UObject*> cands) -> UObject* {
                for (auto* c : cands) {
                    if (MountRuntime::Detail::Usable(c)) return c;
                }
                return nullptr;
            };

            UObject* desiredAnim = nullptr;
            double desiredRate = 1.0;
            LocomotionTier nextTier = vs.CurrentTier;

            if (!grounded) {
                nextTier = LocomotionTier::Airborne;
                if (MountRuntime::Detail::Usable(flyAnim) || MountRuntime::Detail::Usable(hoverAnim)) {
                    if (hovering || horizSpeed < 140.0) {
                        desiredAnim = firstValid({hoverAnim, flyAnim, jumpAnim, idleAnim});
                        desiredRate = 1.0;
                    } else {
                        desiredAnim = (boosting && MountRuntime::Detail::Usable(sprintAnim))
                            ? sprintAnim
                            : firstValid({flyAnim, runAnim, hoverAnim, idleAnim});
                        desiredRate = std::clamp(flightSpeed / std::max(50.0, animCfg.ReferenceFlySpeed), 0.75, 1.55);
                    }
                } else {
                    desiredAnim = firstValid({jumpAnim, runAnim, walkAnim, idleAnim});
                    desiredRate = (desiredAnim == jumpAnim) ? 1.0 : 0.72;
                }
            } else {
                // 15% downward deadband prevents single-frame animation restart chatter around speed thresholds.
                const double sprintThresh = (vs.CurrentTier == LocomotionTier::Sprint)
                    ? animCfg.SprintSpeedThreshold * 0.85 : animCfg.SprintSpeedThreshold;
                const double runThresh = (vs.CurrentTier == LocomotionTier::Run || vs.CurrentTier == LocomotionTier::Sprint)
                    ? animCfg.RunSpeedThreshold * 0.85 : animCfg.RunSpeedThreshold;
                const double walkThresh = (vs.CurrentTier != LocomotionTier::Idle && vs.CurrentTier != LocomotionTier::Airborne)
                    ? animCfg.WalkSpeedThreshold * 0.75 : animCfg.WalkSpeedThreshold;

                if (horizSpeed >= sprintThresh || (boosting && horizSpeed >= runThresh)) {
                    nextTier = LocomotionTier::Sprint;
                    desiredAnim = firstValid({sprintAnim, runAnim, walkAnim, idleAnim});
                    const double refSpd = (desiredAnim == sprintAnim) ? animCfg.ReferenceSprintSpeed : animCfg.ReferenceRunSpeed;
                    desiredRate = std::clamp(horizSpeed / std::max(50.0, refSpd), 0.75, 1.55);
                } else if (horizSpeed >= runThresh) {
                    nextTier = LocomotionTier::Run;
                    desiredAnim = firstValid({runAnim, walkAnim, idleAnim});
                    desiredRate = std::clamp(horizSpeed / std::max(50.0, animCfg.ReferenceRunSpeed), 0.70, 1.50);
                } else if (horizSpeed >= walkThresh) {
                    nextTier = LocomotionTier::Walk;
                    desiredAnim = firstValid({walkAnim, runAnim, idleAnim});
                    const double refSpd = (desiredAnim == walkAnim) ? animCfg.ReferenceWalkSpeed : animCfg.ReferenceRunSpeed;
                    desiredRate = std::clamp(horizSpeed / std::max(30.0, refSpd), 0.60, 1.45);
                } else {
                    nextTier = LocomotionTier::Idle;
                    desiredAnim = firstValid({idleAnim, walkAnim, runAnim});
                    desiredRate = 1.0;
                }
            }

            if (MountRuntime::Detail::Usable(desiredAnim)) {
                vs.CurrentTier = nextTier;
                if (desiredAnim != vs.CurrentAnim.Get()) {
                    try {
                        // Play JumpAnim one-shot instead of looping mid-air; loop locomotion clips.
                        const bool loop = (desiredAnim != jumpAnim);
                        ActorHelper::FunctionCall play(displayMount, TEXT("/Script/Engine.SkeletalMeshComponent:PlayAnimation"));
                        play.Arg(TEXT("NewAnimToPlay"), desiredAnim).Arg(TEXT("bLooping"), loop).Invoke();
                        vs.CurrentAnim.Assign(desiredAnim);
                        vs.LastPlayRate = -1.0;
                    } catch (...) {}
                }
                if (std::abs(desiredRate - vs.LastPlayRate) > 0.025) {
                    try {
                        const float rateF = static_cast<float>(desiredRate);
                        ActorHelper::FunctionCall setRate(displayMount, TEXT("/Script/Engine.SkeletalMeshComponent:SetPlayRate"));
                        setRate.Arg(TEXT("Rate"), rateF).Invoke();
                        vs.LastPlayRate = desiredRate;
                    } catch (...) {}
                }
            }
        }

        // Compute relative socket positions inside SceneRoot so Unreal's scene graph carries saddle & rider at full FPS!
        const FVector actorOrigin = MountRuntime::Detail::Usable(sceneRoot)
            ? GetSocketWorldLocation(sceneRoot, "")
            : ActorHelper::GetActorLocation(mountActor);
        FRotator actorRot(0.0, 0.0, 0.0);
        try {
            ActorHelper::FunctionCall getRot(mountActor, TEXT("/Script/Engine.Actor:K2_GetActorRotation"));
            getRot.Invoke();
            actorRot = getRot.Result<FRotator>();
        } catch (...) {}

        FVector saddleSeatLocal(0.0, 0.0, 0.0);
        bool hasAlignedSaddleSeat = false;

        if (vs.HasSaddleMesh && MountRuntime::Detail::Usable(displaySaddle)) {
            const FVector sockWorld = GetSocketWorldLocation(displayMount, vs.Rig.SaddleSocket);
            const FVector sockLocal = WorldPointToActorLocal(actorOrigin, actorRot, sockWorld);
            const FVector targetSeatLocal(
                sockLocal.X() + vs.Rig.SaddleOffset[0],
                sockLocal.Y() + vs.Rig.SaddleOffset[1],
                sockLocal.Z() + vs.Rig.SaddleOffset[2]);

            SetComponentRelativeLocationAndRotation(displaySaddle, targetSeatLocal, vs.ComposedSaddleRelRot);
            if (!vs.Rig.SaddleSeatSocket.empty() && DoesComponentSocketExist(displaySaddle, vs.Rig.SaddleSeatSocket)) {
                const FVector curSeatLocal = WorldPointToActorLocal(actorOrigin, actorRot, GetSocketWorldLocation(displaySaddle, vs.Rig.SaddleSeatSocket));
                const FVector curCompLocal = WorldPointToActorLocal(actorOrigin, actorRot, GetSocketWorldLocation(displaySaddle, ""));
                const FVector correctedLocal(
                    targetSeatLocal.X() - (curSeatLocal.X() - curCompLocal.X()),
                    targetSeatLocal.Y() - (curSeatLocal.Y() - curCompLocal.Y()),
                    targetSeatLocal.Z() - (curSeatLocal.Z() - curCompLocal.Z()));
                SetComponentRelativeLocationAndRotation(displaySaddle, correctedLocal, vs.ComposedSaddleRelRot);
                saddleSeatLocal = targetSeatLocal;
                hasAlignedSaddleSeat = true;
            } else {
                saddleSeatLocal = targetSeatLocal;
            }
        }

        if (vs.Rig.AttachRiderToVisualRig && MountRuntime::Detail::Usable(riderAnchor) && MountRuntime::Detail::Usable(character)) {
            const FVector baseRiderLocal = (hasAlignedSaddleSeat && vs.Rig.RiderSocket == vs.Rig.SaddleSocket)
                ? saddleSeatLocal
                : WorldPointToActorLocal(actorOrigin, actorRot, GetSocketWorldLocation(displayMount, vs.Rig.RiderSocket));
            const FVector finalRiderLocal(
                baseRiderLocal.X() + vs.Rig.RiderOffset[0],
                baseRiderLocal.Y() + vs.Rig.RiderOffset[1],
                baseRiderLocal.Z() + vs.Rig.RiderOffset[2]);
            SetComponentRelativeLocationAndRotation(riderAnchor, finalRiderLocal, vs.ComposedRiderRelRot);

            if (auto* charMesh = ActorHelper::GetObjectRef(character, STR("Mesh"));
                MountRuntime::Detail::Usable(charMesh)) {
                // One-shot Blueprint scene attachment to RiderAnchor (only re-runs if native mount component stole AttachParent).
                if (GetSceneAttachParent(charMesh) != riderAnchor) {
                    if (AttachSceneComponent(charMesh, riderAnchor, FName(NAME_None), /*SnapToTarget=*/2, /*SnapToTarget=*/2, /*KeepWorld=*/1))
                        SetComponentRelativeLocationAndRotation(charMesh, FVector(0.0, 0.0, 0.0), FRotator(0.0, 0.0, 0.0));
                }
                // One attempt per session: a class that cannot be resolved or applied is not retried every 33 ms
                // (each retry would add another managed reference and could save an already-overridden class).
                if (sessPtr && !sessPtr->RiderAnimOverridden && !sessPtr->RiderAnimAttempted && !vs.Rig.RiderAnimBP.empty()) {
                    sessPtr->RiderAnimAttempted = true;
                    if (auto* riderAnimCls = MountRuntime::Detail::ResolveClassBlocking(vs.Rig.RiderAnimBP)) {
                        AddManagedObject(mountActor, riderAnimCls);
                        auto* prevAnimCls = ActorHelper::GetObjectRef(charMesh, STR("AnimClass"));
                        try {
                            ActorHelper::FunctionCall setRiderAnim(charMesh, TEXT("/Script/Engine.SkeletalMeshComponent:SetAnimInstanceClass"));
                            setRiderAnim.Arg(TEXT("NewClass"), static_cast<UObject*>(riderAnimCls)).Invoke();
                            if (MountRuntime::Detail::Usable(prevAnimCls) && prevAnimCls != riderAnimCls)
                                sessPtr->SavedRiderAnimClass.Assign(prevAnimCls);
                            sessPtr->RiderAnimOverridden = true;
                        } catch (...) {}
                    }
                }
            }
        }
    }

    void OnActorEndPlay(RC::Unreal::AActor* actor) {
        m_dismountHiddenMountComps.erase(actor);
        m_riderRestorePending.erase(actor);
        auto sessIt = m_sessions.find(actor);
        if (sessIt != m_sessions.end()) {
            TeardownSession(sessIt->second, /*destroyActor=*/true, /*keepMountHiddenForDismount=*/false);
            m_sessions.erase(sessIt);
            return;
        }
        m_actorVisuals.erase(actor);
        auto mapIt = m_actorToCharacter.find(actor);
        if (mapIt != m_actorToCharacter.end()) {
            // TeardownSession erases this mount actor's entry itself, which invalidates mapIt: keep the character
            // key and erase by key afterwards (erasing a missing key is a no-op).
            const auto character = mapIt->second;
            auto charIt = m_sessions.find(character);
            if (charIt != m_sessions.end()) {
                TeardownSession(charIt->second, /*destroyActor=*/false, /*keepMountHiddenForDismount=*/false);
                m_sessions.erase(charIt);
            }
            m_actorToCharacter.erase(actor);
        }
    }

    void TeardownSession(ActiveMountSession& sess, bool destroyActor, bool keepMountHiddenForDismount) {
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

        if (sess.RiderAnimOverridden && MountRuntime::Detail::Usable(character)) {
            if (auto* charMesh = ActorHelper::GetObjectRef(character, STR("Mesh"));
                MountRuntime::Detail::Usable(charMesh)) {
                if (auto* origCls = sess.SavedRiderAnimClass.Get(); MountRuntime::Detail::Usable(origCls)) {
                    try {
                        ActorHelper::FunctionCall restoreAnim(charMesh, TEXT("/Script/Engine.SkeletalMeshComponent:SetAnimInstanceClass"));
                        restoreAnim.Arg(TEXT("NewClass"), origCls).Invoke();
                    } catch (...) {}
                }
            }
            sess.RiderAnimOverridden = false;
        }

        if (sess.RiderAttached && MountRuntime::Detail::Usable(character)) {
            RestoreCharacterMeshTransform(character, /*forceReattachToCapsule=*/!keepMountHiddenForDismount);
            // During Dismounting the game may still play its dismount on the mesh, so it is finished at Dismounted.
            if (keepMountHiddenForDismount) m_riderRestorePending.insert(character);
            else m_riderRestorePending.erase(character);
            sess.RiderAttached = false;
        }

        if (sess.StockHidden && MountRuntime::Detail::Usable(character)) {
            if (!keepMountHiddenForDismount) {
                try {
                    ActorHelper::FunctionCall getComp(character, TEXT("/Script/Dominion.DominionPlayerCharacter:GetMountComponent"));
                    getComp.Invoke();
                    if (auto* mountComp = getComp.Result<UObject*>(); MountRuntime::Detail::Usable(mountComp)) {
                        SetStockMountHidden(mountComp, character, false);
                    }
                } catch (...) {}
            }
            sess.StockHidden = false;
        }

        if ((sess.FlightModeActive || sess.SavedMovementDefaults) && MountRuntime::Detail::Usable(character)) {
            if (auto* charMove = ActorHelper::GetObjectRef(character, STR("CharacterMovement"));
                MountRuntime::Detail::Usable(charMove)) {
                ExitFlightMovement(sess, charMove, /*MOVE_Falling=*/3);
            }
            sess.FlightModeActive = false;
        }

        if (mountActor) {
            m_actorToCharacter.erase(mountActor);
            m_actorVisuals.erase(mountActor);
            ClearObjectTimer(mountActor, "RS_OnServerFlightTimer");
            ClearObjectTimer(mountActor, "RS_OnClientVisualTimer");
            if (MountRuntime::Detail::Usable(mountActor)) {
                ClearManagedObjects(mountActor);
                if (destroyActor && HasAuthority(mountActor)) {
                    try { ActorHelper::DestroyActor(mountActor); } catch (...) {}
                }
            }
        }
    }
};

} // namespace DragonWilds::MountBridgeRuntime
