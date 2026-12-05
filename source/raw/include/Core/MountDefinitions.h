#pragma once
// Declarations read by the `mounts` loader from mods/<Mod>/mounts/*.json(c).
// Pure validation and process-wide registries; no engine calls, so contract tests can cover it.
//
// {
//   "NewMounts": {
//     "ShadowTerrorbird": {
//       "Name": "Shadow Terrorbird",
//       "Description": "A nocturnal terrorbird bred in the Umbral Sands.",
//       "Template": "TerrorBird",
//       "Icon": "/MyMod/UI/T_Mount_ShadowBird.T_Mount_ShadowBird",
//       "MountType": "Mount.Type.ShadowBird",
//       "CategoryHeader": "Shadow Terrorbird",
//       "LockedIcon": "/MyMod/UI/T_Mount_ShadowBird_Locked.T_Mount_ShadowBird_Locked",
//       "CarryWeight": 35.0,
//       "MaterialOverrides": ["/MyMod/Materials/MI_ShadowBird.MI_ShadowBird"],
//       "UnlockerItem": {
//         "Name": "Shadow Terrorbird Whistle",
//         "Description": "Use to permanently unlock the Shadow Terrorbird mount."
//       }
//     }
//   },
//   "Mounts": {
//     "/ExampleMounts/DA_Mount_SkyDrake.DA_Mount_SkyDrake": {
//       "CategoryHeader": "Sky Drake",
//       "LockedIcon": "/ExampleMounts/T_Mount_SkyDrake_Locked.T_Mount_SkyDrake_Locked",
//       "UnlockOnQuest": "Quest_SkyDrake_Trial"
//     }
//   },
//   "Categories": {
//     "Mount.Type.SkyDrake": {
//       "HeaderText": "Sky Drake",
//       "DefaultMount": "/ExampleMounts/DA_Mount_SkyDrake.DA_Mount_SkyDrake",
//       "LockedIcon": "/ExampleMounts/T_Mount_SkyDrake_Locked.T_Mount_SkyDrake_Locked"
//     }
//   },
//   "PlayerComponents": [
//     { "Class": "/ExampleMountRuntime/BP_ExampleMountRuntime.BP_ExampleMountRuntime_C", "Client": true, "Server": true },
//     { "Class": "/ExampleMountRuntime/BP_ExampleFlightFX.BP_ExampleFlightFX_C", "Client": true, "Server": false }
//   ]
// }
#include "Core/CookedPakRegistryManifest.h"
#include "Core/SkillDefinitions.h"
#include "Core/SpellDefinitions.h"
#include "Loader/DialogueSaveIdentity.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <atomic>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

namespace PS::MountDefinitions {

inline constexpr std::size_t MaxNewMountsPerDocument = 64;
inline constexpr std::size_t MaxCookedMountsPerDocument = 64;
inline constexpr std::size_t MaxCategoriesPerDocument = 64;
inline constexpr std::size_t MaxPlayerComponentsPerDocument = 32;
inline constexpr std::size_t MaxMaterialOverrides = 32;
inline constexpr std::size_t MaxAppliedEffects = 16;

inline constexpr const char* NewMountRoot = "/Game/RuneSchema/";
inline constexpr const char* DefaultTerrorbirdTemplate =
    "/Game/Gameplay/Mounts/TerrorbirdVariants/DA_Mount_Terrorbird_00_00.DA_Mount_Terrorbird_00_00";
inline constexpr const char* DefaultMagicCarpetTemplate =
    "/UmbralSands/Gameplay/Mounts/FlyingCarpetVariants/DA_Mount_FlyingCarpet_01_01.DA_Mount_FlyingCarpet_01_01";
inline constexpr const char* DefaultUnlockerTemplate =
    "/UmbralSands/Gameplay/Items/Mounts/DA_Consumabe_Mount_TerrorBird_01_01.DA_Consumabe_Mount_TerrorBird_01_01";
inline constexpr const char* DefaultLockedIcon =
    "/Game/Art/UI/Spellcasting/Mounts/T_Mount_Terrobird_B_W.T_Mount_Terrobird_B_W";
inline constexpr const char* DefaultUnlockerCategoryIcon =
    "/Game/Art/UI/Icons/Types/T_RewardingRewards_Vestige.T_RewardingRewards_Vestige";
inline constexpr const char* DefaultUnlockerStaticMesh =
    "/Game/Art/Item/Resources/Jewelers_Box/SM_Jewelers_Box_01.SM_Jewelers_Box_01";
inline constexpr const char* ProxySkeletalMesh =
    "/Game/Art/Skeleton/Armour/Terrorbird/Mount_Terrorbird_Saddle_01/SK_Mount_Terrorbird_Saddle_01.SK_Mount_Terrorbird_Saddle_01";
inline constexpr const char* ProxyAnimBP =
    "/Game/Art/Skeleton/NPC/Avian/Terrorbird_01/ABP_Terrorbird_Mount.ABP_Terrorbird_Mount_C";
inline constexpr const char* DefaultFallbackMountId =
    "MountDataAsset:DA_Mount_Terrorbird_00_00";
inline constexpr const char* SharedMountActorClassPath =
    "/Game/RuneSchema/MountBridge/Blueprints/BP_RuneSchemaMountActor.BP_RuneSchemaMountActor_C";
inline constexpr const char* SharedMountBridgeComponentClassPath =
    "/Game/RuneSchema/MountBridge/Blueprints/BPC_RuneSchemaMountBridge.BPC_RuneSchemaMountBridge_C";

struct MountAnimationsSpec {
    std::string Idle;
    std::string Walk;
    std::string Run;
    std::string Sprint;
    std::string Jump;
    std::string Fly;
    std::string Hover;
    double WalkSpeedThreshold = 35.0;
    double RunSpeedThreshold = 340.0;
    double SprintSpeedThreshold = 780.0;
    double ReferenceWalkSpeed = 240.0;
    double ReferenceRunSpeed = 580.0;
    double ReferenceSprintSpeed = 900.0;
    double ReferenceFlySpeed = 1400.0;
};

struct MountVisualRigSpec {
    std::string SkeletalMesh;
    std::string AnimBP;
    std::optional<MountAnimationsSpec> Animations;
    std::vector<std::string> MaterialOverrides;
    std::string SaddleMesh;
    std::string SaddleSocket = "Root";
    std::string SaddleSeatSocket = "Socket_Mount_Player";
    double SaddleScale = 1.0;
    std::array<double, 3> SaddleOffset{0.0, 0.0, 0.0};
    std::array<double, 3> SaddleRotation{0.0, 0.0, 0.0};
    std::string RiderSocket = "Socket_Mount_Player";
    std::string RiderAnimBP;
    double Scale = 1.0;
    std::array<double, 3> MeshOffset{0.0, 0.0, 0.0};
    std::array<double, 3> MeshRotation{0.0, -90.0, 0.0};
    bool AlignToCapsuleBottom = false;
    std::array<double, 3> RiderOffset{0.0, 0.0, 0.0};
    std::array<double, 3> RiderRotation{0.0, 0.0, 0.0};
    bool AttachRiderToVisualRig = true;
    bool HideStockMountMesh = true;
};

struct MountFlightSpec {
    bool Enabled = true;
    double MaxFlySpeed = 1800.0;
    double BoostMultiplier = 1.45;
    double AscendSpeed = 850.0;
    double DescendSpeed = 900.0;
    double Acceleration = 2400.0;
    double BrakingDeceleration = 1200.0;
    double MaxBankRoll = 35.0;
    double PitchSpeedInfluence = 0.25;
    bool HoverAllowed = true;
};

struct MountBridgeProfile {
    std::string Owner, Source, MountPath, PrimaryAssetId;
    std::optional<MountVisualRigSpec> VisualRig;
    std::optional<MountFlightSpec> Flight;
};

struct MountCameraSpec {
    std::optional<double> ArmLength;
    std::optional<std::array<double, 3>> SocketOffset;
    std::optional<std::array<double, 3>> TargetOffset;
    std::optional<double> TransitionSpeed;
};

struct MountSkillUnlockSpec {
    std::string Skill;
    int Level = 1;
};

struct MountUnlockerItemSpec {
    // Either CookedItemPath is non-empty (binds an already-cooked UConsumableMountUnlocker)
    // OR BuildGenerated is true (clones/constructs a UConsumableMountUnlocker under /Game/RuneSchema/<Owner>/Mounts/).
    std::string CookedItemPath;
    bool BuildGenerated = false;
    std::string GeneratedPath;
    std::string Template = DefaultUnlockerTemplate;
    std::string PersistenceID;
    std::string InternalName;
    std::string Name;
    std::string Description;
    std::string Icon;
    std::string StaticMesh = DefaultUnlockerStaticMesh;
    int MaxStackSize = 99;
};

struct PlayerComponentSpec {
    std::string Owner, Source;
    std::string ClassPath;
    bool Client = true;
    bool Server = true;
};

struct MountCategorySpec {
    std::string Owner, Source;
    std::string Tag;
    std::string HeaderText;
    std::string DefaultMount;
    std::string LockedIcon;
    // A NewMounts key of the same mod not yet declared when this file was read; resolved after every file loads.
    std::string PendingDefaultMount;
};

struct MountOverrides {
    std::optional<std::string> Name;
    std::optional<std::string> Description;
    std::optional<std::string> Icon;
    std::optional<std::string> MountType;
    std::optional<std::string> CategoryHeader;
    std::optional<std::string> LockedIcon;
    std::optional<std::string> MountedTag;
    std::optional<std::vector<std::string>> MountedTags;
    std::optional<double> CarryWeight;
    bool ProxyVisuals = false;
    std::optional<std::string> SkeletalMesh;
    std::optional<std::string> AnimBP;
    std::optional<std::vector<std::string>> MaterialOverrides;
    std::optional<std::string> AttachSocketName;
    std::optional<bool> AttachImmediately;
    std::optional<std::string> MountedBlendSpace;
    std::optional<std::string> MountingSequence;
    std::optional<std::string> MountingMontage;
    std::optional<std::string> UnmountingSequence;
    std::optional<std::string> DismountMontage;
    std::optional<std::string> IdleCameraProfile;
    std::optional<std::string> WalkingCameraProfile;
    std::optional<std::string> SprintingCameraProfile;
    std::optional<MountCameraSpec> Camera;
    bool SilentFX = false;
    std::optional<std::string> FXData;
    std::optional<std::string> AudioMountTag;
    std::optional<bool> UseCustomCollision;
    std::optional<double> CapsuleRadius;
    std::optional<double> CapsuleHalfHeight;
    std::optional<double> JumpZVelocity;
    std::optional<double> GroundFriction;
    std::optional<std::array<double, 3>> RotationRate;
    std::optional<double> GravityScale;
    std::optional<double> MaxAccelerationScale;
    std::optional<double> AirControlScale;
    std::optional<double> BrakingDecelerationScale;
    std::optional<bool> CanWalkOnWater;
    std::optional<bool> WalkingToFallingMaintainsZ;
    std::optional<double> ScorchExposureScale;
    std::optional<std::vector<std::string>> AppliedEffects;
    nlohmann::json Properties = nlohmann::json::object();

    std::optional<MountUnlockerItemSpec> UnlockerItem;
    bool UnlockByDefault = false;
    std::string UnlockOnQuest;
    std::optional<MountSkillUnlockSpec> UnlockOnSkill;
    std::optional<MountVisualRigSpec> VisualRig;
    std::optional<MountFlightSpec> Flight;
    std::vector<PlayerComponentSpec> RuntimeComponents;
};

struct NewMount {
    std::string Owner, Source, Id, Path, PrimaryAssetId;
    std::string Template = DefaultTerrorbirdTemplate;
    MountOverrides Config;
};

struct CookedMount {
    std::string Owner, Source, Path, PrimaryAssetId;
    MountOverrides Config;
};

inline std::string NewMountAssetName(const std::string& id) {
    const auto folded = CookedPakRegistryManifest::Detail::Fold(id);
    if (folded.starts_with("da_mount_") && id.size() > 9) {
        return "DA_Mount_" + id.substr(9);
    }
    return "DA_Mount_" + id;
}

inline std::string NewMountPath(const std::string& owner, const std::string& id) {
    const auto object = NewMountAssetName(id);
    return std::string(NewMountRoot) + owner + "/Mounts/" + object + "." + object;
}

inline std::string NewMountPrimaryAssetId(const std::string& id) {
    return "MountDataAsset:" + NewMountAssetName(id);
}

inline std::string PrimaryAssetIdFromPath(const std::string& path) {
    const auto dot = path.rfind('.');
    const auto asset = (dot == std::string::npos) ? path : path.substr(dot + 1);
    return "MountDataAsset:" + asset;
}

inline std::string NewUnlockerItemPath(const std::string& owner, const std::string& id) {
    const auto object = "ITEM_MountUnlock_" + id;
    return std::string(NewMountRoot) + owner + "/Mounts/" + object + "." + object;
}

inline std::string NewCameraProfilePath(const std::string& owner, const std::string& id) {
    const auto object = "DA_MountCamera_" + id;
    return std::string(NewMountRoot) + owner + "/Mounts/" + object + "." + object;
}

inline std::string NewSilentFXPath(const std::string& owner, const std::string& id) {
    const auto object = "ADA_MountSilentFX_" + id;
    return std::string(NewMountRoot) + owner + "/Mounts/" + object + "." + object;
}

inline std::string NewUnlockerPersistenceId(const std::string& owner, const std::string& id) {
    return DragonWilds::DialogueSave::PersistenceIdForSeed("Mounts/" + owner + "/" + id + "/Unlocker");
}

inline bool IsNewMountPath(const std::string& path) {
    const auto folded = CookedPakRegistryManifest::Detail::Fold(path);
    return folded.starts_with(CookedPakRegistryManifest::Detail::Fold(NewMountRoot))
        && folded.find("/mounts/") != std::string::npos;
}

namespace Detail {

inline void KeysAllowSchema(const nlohmann::json& object, std::initializer_list<const char*> allowed, const std::string& where) {
    for (const auto& [key, value] : object.items()) {
        (void)value;
        if (key == "$Comment" || key == "$schema") continue;
        if (std::find_if(allowed.begin(), allowed.end(), [&](const char* name) { return key == name; }) == allowed.end())
            throw std::runtime_error(where + ": unknown field '" + key + "'");
    }
}

inline std::string ResolveTemplatePath(const std::string& raw, const std::string& where) {
    const auto folded = CookedPakRegistryManifest::Detail::Fold(raw);
    if (folded == "terrorbird") return DefaultTerrorbirdTemplate;
    if (folded == "magiccarpet" || folded == "flyingcarpet") return DefaultMagicCarpetTemplate;
    if (!SkillDefinitions::Detail::ObjectPath(raw) || IsNewMountPath(raw))
        throw std::runtime_error(where + ": Template must be 'TerrorBird', 'MagicCarpet', or a cooked MountDataAsset object path (/Mount/Path/Asset.Asset)");
    return raw;
}

inline std::array<double, 3> ParseVec3(const nlohmann::json& value, double low, double high, const std::string& what) {
    if (value.is_array() && value.size() == 3) {
        return {
            SpellDefinitions::Detail::Number(value[0], low, high, what + "[0]"),
            SpellDefinitions::Detail::Number(value[1], low, high, what + "[1]"),
            SpellDefinitions::Detail::Number(value[2], low, high, what + "[2]")
        };
    }
    if (value.is_object()) {
        SkillDefinitions::Detail::Keys(value, {"X", "Y", "Z", "Pitch", "Yaw", "Roll"}, what);
        const bool hasXyz = value.contains("X") || value.contains("Y") || value.contains("Z");
        const bool hasPyr = value.contains("Pitch") || value.contains("Yaw") || value.contains("Roll");
        if (hasXyz && hasPyr) {
            throw std::runtime_error(what + " cannot mix {X, Y, Z} and {Pitch, Yaw, Roll} keys in the same object");
        }
        if (hasXyz) {
            return {
                value.contains("X") ? SpellDefinitions::Detail::Number(value["X"], low, high, what + ".X") : 0.0,
                value.contains("Y") ? SpellDefinitions::Detail::Number(value["Y"], low, high, what + ".Y") : 0.0,
                value.contains("Z") ? SpellDefinitions::Detail::Number(value["Z"], low, high, what + ".Z") : 0.0
            };
        }
        return {
            value.contains("Pitch") ? SpellDefinitions::Detail::Number(value["Pitch"], low, high, what + ".Pitch") : 0.0,
            value.contains("Yaw") ? SpellDefinitions::Detail::Number(value["Yaw"], low, high, what + ".Yaw") : 0.0,
            value.contains("Roll") ? SpellDefinitions::Detail::Number(value["Roll"], low, high, what + ".Roll") : 0.0
        };
    }
    throw std::runtime_error(what + " must be a 3-number array [X, Y, Z] or {X, Y, Z} / {Pitch, Yaw, Roll} object");
}

inline PlayerComponentSpec ParsePlayerComponentEntry(const nlohmann::json& entry, const std::string& owner,
                                                     const std::string& source, const std::string& where) {
    PlayerComponentSpec spec{owner, source};
    if (entry.is_string()) {
        spec.ClassPath = entry.get<std::string>();
        if (!SpellDefinitions::Detail::ClassPath(spec.ClassPath))
            throw std::runtime_error(where + " must be an ActorComponent class path (/Script/... or ..._C)");
        return spec;
    }
    if (!entry.is_object())
        throw std::runtime_error(where + " must be a class path string or an object {Class, Client, Server}");
    SkillDefinitions::Detail::Keys(entry, {"Class", "Client", "Server"}, where);
    if (!entry.contains("Class") || !entry["Class"].is_string()
        || !SpellDefinitions::Detail::ClassPath(entry["Class"].get<std::string>()))
        throw std::runtime_error(where + ": Class must be an ActorComponent class path (/Script/... or ..._C)");
    spec.ClassPath = entry["Class"].get<std::string>();
    if (entry.contains("Client")) spec.Client = SpellDefinitions::Detail::Boolean(entry["Client"], where + ": Client");
    if (entry.contains("Server")) spec.Server = SpellDefinitions::Detail::Boolean(entry["Server"], where + ": Server");
    if (!spec.Client && !spec.Server)
        throw std::runtime_error(where + ": at least one of Client or Server must be true");
    return spec;
}

inline MountOverrides ParseMountOverrides(const nlohmann::json& body, const std::string& owner,
                                          const std::string& source, const std::string& idForGenerated,
                                          bool requireName, const std::string& label) {
    MountOverrides out;
    const auto text = [&](const char* field, std::size_t limit, bool allowEmpty = false) -> std::string {
        if (!body[field].is_string())
            throw std::runtime_error(label + ": " + field + " must be a string");
        const auto val = body[field].get<std::string>();
        if ((!allowEmpty && val.empty()) || val.size() > limit)
            throw std::runtime_error(label + ": " + field + " must be " + (allowEmpty ? "0" : "1") + " to " + std::to_string(limit) + " characters");
        return val;
    };
    const auto objPath = [&](const char* field) -> std::string {
        const auto val = text(field, 1024);
        if (!SkillDefinitions::Detail::ObjectPath(val))
            throw std::runtime_error(label + ": " + field + " must be a full object path (/Mount/Path/Asset.Asset)");
        return val;
    };
    const auto clsPath = [&](const char* field) -> std::string {
        const auto val = text(field, 1024);
        if (!SpellDefinitions::Detail::ClassPath(val))
            throw std::runtime_error(label + ": " + field + " must be a class path (/Script/... or ..._C)");
        return val;
    };
    const auto tagField = [&](const char* field) -> std::string {
        const auto val = text(field, 160);
        if (!SpellDefinitions::Detail::GameplayTag(val))
            throw std::runtime_error(label + ": " + field + " must be a valid GameplayTag (e.g. Mount.Type.Custom)");
        return val;
    };

    if (body.contains("Name")) out.Name = text("Name", 96);
    else if (requireName) throw std::runtime_error(label + ": Name is required");

    if (body.contains("Description")) out.Description = text("Description", 1024, true);
    if (body.contains("Icon")) out.Icon = objPath("Icon");
    if (body.contains("MountType")) out.MountType = tagField("MountType");
    if (body.contains("CategoryHeader")) out.CategoryHeader = text("CategoryHeader", 96);
    if (body.contains("LockedIcon")) out.LockedIcon = objPath("LockedIcon");
    if (body.contains("MountedTag")) out.MountedTag = tagField("MountedTag");
    if (body.contains("MountedTags")) out.MountedTags = SpellDefinitions::Detail::ParseTagList(body["MountedTags"], label + ": MountedTags");
    if (body.contains("CarryWeight")) out.CarryWeight = SpellDefinitions::Detail::Number(body["CarryWeight"], -10000.0, 100000.0, label + ": CarryWeight");
    if (body.contains("ProxyVisuals")) out.ProxyVisuals = SpellDefinitions::Detail::Boolean(body["ProxyVisuals"], label + ": ProxyVisuals");
    if (body.contains("SkeletalMesh")) out.SkeletalMesh = objPath("SkeletalMesh");
    if (body.contains("AnimBP")) out.AnimBP = clsPath("AnimBP");

    if (body.contains("MaterialOverrides")) {
        const auto& mats = body["MaterialOverrides"];
        if (!mats.is_array() || mats.size() > MaxMaterialOverrides)
            throw std::runtime_error(label + ": MaterialOverrides must be an array of at most 32 material object paths (or empty strings for unchanged slots)");
        std::vector<std::string> list;
        list.reserve(mats.size());
        for (std::size_t i = 0; i < mats.size(); ++i) {
            if (mats[i].is_null()) {
                list.emplace_back();
                continue;
            }
            if (!mats[i].is_string())
                throw std::runtime_error(label + ": MaterialOverrides[" + std::to_string(i) + "] must be a material object path or empty string");
            const auto m = mats[i].get<std::string>();
            if (!m.empty() && !SkillDefinitions::Detail::ObjectPath(m))
                throw std::runtime_error(label + ": MaterialOverrides[" + std::to_string(i) + "] must be a material object path (/Mount/Path/MI_Mat.MI_Mat)");
            list.push_back(m);
        }
        out.MaterialOverrides = std::move(list);
    }

    if (body.contains("AttachSocketName")) {
        const auto sock = text("AttachSocketName", 128);
        if (!SkillDefinitions::Detail::Identity(sock))
            throw std::runtime_error(label + ": AttachSocketName must not contain spaces or control characters");
        out.AttachSocketName = sock;
    }
    if (body.contains("AttachImmediately")) out.AttachImmediately = SpellDefinitions::Detail::Boolean(body["AttachImmediately"], label + ": AttachImmediately");
    if (body.contains("MountedBlendSpace")) out.MountedBlendSpace = objPath("MountedBlendSpace");
    if (body.contains("MountingSequence")) out.MountingSequence = objPath("MountingSequence");
    if (body.contains("MountingMontage")) out.MountingMontage = objPath("MountingMontage");
    if (body.contains("UnmountingSequence")) out.UnmountingSequence = objPath("UnmountingSequence");
    if (body.contains("DismountMontage")) out.DismountMontage = objPath("DismountMontage");
    if (body.contains("IdleCameraProfile")) out.IdleCameraProfile = objPath("IdleCameraProfile");
    if (body.contains("WalkingCameraProfile")) out.WalkingCameraProfile = objPath("WalkingCameraProfile");
    if (body.contains("SprintingCameraProfile")) out.SprintingCameraProfile = objPath("SprintingCameraProfile");

    if (body.contains("Camera")) {
        const auto& cam = body["Camera"];
        const auto where = label + " Camera";
        if (!cam.is_object() || cam.empty())
            throw std::runtime_error(where + " must be a non-empty object");
        SkillDefinitions::Detail::Keys(cam, {"ArmLength", "SocketOffset", "TargetOffset", "TransitionSpeed"}, where);
        MountCameraSpec spec;
        if (cam.contains("ArmLength")) spec.ArmLength = SpellDefinitions::Detail::Number(cam["ArmLength"], 50.0, 20000.0, where + ": ArmLength");
        if (cam.contains("SocketOffset")) spec.SocketOffset = ParseVec3(cam["SocketOffset"], -10000.0, 10000.0, where + ": SocketOffset");
        if (cam.contains("TargetOffset")) spec.TargetOffset = ParseVec3(cam["TargetOffset"], -10000.0, 10000.0, where + ": TargetOffset");
        if (cam.contains("TransitionSpeed")) spec.TransitionSpeed = SpellDefinitions::Detail::Number(cam["TransitionSpeed"], 0.01, 1000.0, where + ": TransitionSpeed");
        if (!spec.ArmLength && !spec.SocketOffset && !spec.TargetOffset && !spec.TransitionSpeed)
            throw std::runtime_error(where + " must specify at least one camera field");
        out.Camera = spec;
    }

    if (body.contains("FXData")) {
        const auto fx = text("FXData", 1024);
        if (CookedPakRegistryManifest::Detail::Fold(fx) == "silent" || CookedPakRegistryManifest::Detail::Fold(fx) == "none") {
            out.SilentFX = true;
        } else {
            if (!SkillDefinitions::Detail::ObjectPath(fx))
                throw std::runtime_error(label + ": FXData must be 'Silent' or a PlayerMountFXData object path");
            out.FXData = fx;
        }
    }
    if (body.contains("AudioMountTag")) out.AudioMountTag = tagField("AudioMountTag");
    if (body.contains("UseCustomCollision")) out.UseCustomCollision = SpellDefinitions::Detail::Boolean(body["UseCustomCollision"], label + ": UseCustomCollision");
    if (body.contains("CapsuleRadius")) out.CapsuleRadius = SpellDefinitions::Detail::Number(body["CapsuleRadius"], 1.0, 5000.0, label + ": CapsuleRadius");
    if (body.contains("CapsuleHalfHeight")) out.CapsuleHalfHeight = SpellDefinitions::Detail::Number(body["CapsuleHalfHeight"], 1.0, 5000.0, label + ": CapsuleHalfHeight");
    if (body.contains("JumpZVelocity")) out.JumpZVelocity = SpellDefinitions::Detail::Number(body["JumpZVelocity"], 0.0, 50000.0, label + ": JumpZVelocity");
    if (body.contains("GroundFriction")) out.GroundFriction = SpellDefinitions::Detail::Number(body["GroundFriction"], 0.0, 1000.0, label + ": GroundFriction");
    if (body.contains("RotationRate")) {
        if (body["RotationRate"].is_number()) {
            const double yaw = SpellDefinitions::Detail::Number(body["RotationRate"], 0.0, 36000.0, label + ": RotationRate");
            out.RotationRate = std::array<double, 3>{0.0, yaw, 0.0};
        } else {
            out.RotationRate = ParseVec3(body["RotationRate"], -36000.0, 36000.0, label + ": RotationRate");
        }
    }
    if (body.contains("GravityScale")) out.GravityScale = SpellDefinitions::Detail::Number(body["GravityScale"], 0.0, 100.0, label + ": GravityScale");
    if (body.contains("MaxAccelerationScale")) out.MaxAccelerationScale = SpellDefinitions::Detail::Number(body["MaxAccelerationScale"], 0.0, 100.0, label + ": MaxAccelerationScale");
    if (body.contains("AirControlScale")) out.AirControlScale = SpellDefinitions::Detail::Number(body["AirControlScale"], 0.0, 100.0, label + ": AirControlScale");
    if (body.contains("BrakingDecelerationScale")) out.BrakingDecelerationScale = SpellDefinitions::Detail::Number(body["BrakingDecelerationScale"], 0.0, 100.0, label + ": BrakingDecelerationScale");
    if (body.contains("CanWalkOnWater")) out.CanWalkOnWater = SpellDefinitions::Detail::Boolean(body["CanWalkOnWater"], label + ": CanWalkOnWater");
    if (body.contains("WalkingToFallingMaintainsZ")) out.WalkingToFallingMaintainsZ = SpellDefinitions::Detail::Boolean(body["WalkingToFallingMaintainsZ"], label + ": WalkingToFallingMaintainsZ");
    if (body.contains("ScorchExposureScale")) out.ScorchExposureScale = SpellDefinitions::Detail::Number(body["ScorchExposureScale"], 0.0, 100.0, label + ": ScorchExposureScale");

    if (body.contains("AppliedEffects")) {
        const auto& effs = body["AppliedEffects"];
        if (!effs.is_array() || effs.size() > MaxAppliedEffects)
            throw std::runtime_error(label + ": AppliedEffects must be an array of at most 16 DominionGameplayEffectData class paths (..._C)");
        std::vector<std::string> list;
        std::set<std::string> seen;
        for (std::size_t i = 0; i < effs.size(); ++i) {
            if (!effs[i].is_string() || !SpellDefinitions::Detail::ClassPath(effs[i].get<std::string>()))
                throw std::runtime_error(label + ": AppliedEffects[" + std::to_string(i) + "] must be a DominionGameplayEffectData class path (..._C)");
            const auto e = effs[i].get<std::string>();
            if (seen.insert(CookedPakRegistryManifest::Detail::Fold(e)).second) list.push_back(e);
        }
        out.AppliedEffects = std::move(list);
    }

    if (body.contains("Properties")) {
        if (!body["Properties"].is_object() || body["Properties"].size() > 64)
            throw std::runtime_error(label + ": Properties must be an object of at most 64 reflected fields");
        out.Properties = body["Properties"];
    }

    if (body.contains("VisualRig")) {
        const auto& vr = body["VisualRig"];
        const auto where = label + " VisualRig";
        if (!vr.is_object() || vr.empty())
            throw std::runtime_error(where + " must be a non-empty object");
        SkillDefinitions::Detail::Keys(vr, {
            "SkeletalMesh", "AnimBP", "Animations", "MaterialOverrides",
            "SaddleMesh", "SaddleSocket", "SaddleSeatSocket", "SaddleScale", "SaddleOffset", "SaddleRotation",
            "RiderSocket", "RiderAnimBP", "Scale", "MeshOffset", "MeshRotation", "AlignToCapsuleBottom",
            "RiderOffset", "RiderRotation", "AttachRiderToVisualRig", "HideStockMountMesh"
        }, where);
        if (!vr.contains("SkeletalMesh") || !vr["SkeletalMesh"].is_string()
            || !SkillDefinitions::Detail::ObjectPath(vr["SkeletalMesh"].get<std::string>()))
            throw std::runtime_error(where + ": SkeletalMesh is required and must be a SkeletalMesh object path");
        MountVisualRigSpec spec;
        spec.SkeletalMesh = vr["SkeletalMesh"].get<std::string>();
        if (vr.contains("AnimBP")) {
            if (!vr["AnimBP"].is_string() || !SpellDefinitions::Detail::ClassPath(vr["AnimBP"].get<std::string>()))
                throw std::runtime_error(where + ": AnimBP must be an AnimBlueprint generated class path (..._C)");
            spec.AnimBP = vr["AnimBP"].get<std::string>();
        }
        if (vr.contains("Animations")) {
            const auto& anims = vr["Animations"];
            const auto animWhere = where + " Animations";
            if (!anims.is_object() || anims.empty())
                throw std::runtime_error(animWhere + " must be a non-empty object");
            SkillDefinitions::Detail::Keys(anims, {
                "Idle", "Walk", "Run", "Sprint", "Jump", "Fly", "Hover",
                "WalkSpeedThreshold", "RunSpeedThreshold", "SprintSpeedThreshold",
                "ReferenceWalkSpeed", "ReferenceRunSpeed", "ReferenceSprintSpeed", "ReferenceFlySpeed"
            }, animWhere);
            MountAnimationsSpec animSpec;
            const auto animPath = [&](const char* k, std::string& dst) {
                if (!anims.contains(k)) return;
                if (!anims[k].is_string() || !SkillDefinitions::Detail::ObjectPath(anims[k].get<std::string>()))
                    throw std::runtime_error(animWhere + ": " + k + " must be an AnimationAsset object path (/Mount/Path/Anim.Anim)");
                dst = anims[k].get<std::string>();
            };
            animPath("Idle", animSpec.Idle);
            animPath("Walk", animSpec.Walk);
            animPath("Run", animSpec.Run);
            animPath("Sprint", animSpec.Sprint);
            animPath("Jump", animSpec.Jump);
            animPath("Fly", animSpec.Fly);
            animPath("Hover", animSpec.Hover);
            if (animSpec.Idle.empty() && animSpec.Walk.empty() && animSpec.Run.empty()
                && animSpec.Sprint.empty() && animSpec.Jump.empty() && animSpec.Fly.empty() && animSpec.Hover.empty())
                throw std::runtime_error(animWhere + " must specify at least one animation clip (Idle, Walk, Run, Sprint, Jump, Fly, or Hover)");
            if (anims.contains("WalkSpeedThreshold"))
                animSpec.WalkSpeedThreshold = SpellDefinitions::Detail::Number(anims["WalkSpeedThreshold"], 1.0, 10000.0, animWhere + ": WalkSpeedThreshold");
            if (anims.contains("RunSpeedThreshold"))
                animSpec.RunSpeedThreshold = SpellDefinitions::Detail::Number(anims["RunSpeedThreshold"], 1.0, 20000.0, animWhere + ": RunSpeedThreshold");
            if (anims.contains("SprintSpeedThreshold"))
                animSpec.SprintSpeedThreshold = SpellDefinitions::Detail::Number(anims["SprintSpeedThreshold"], 1.0, 20000.0, animWhere + ": SprintSpeedThreshold");
            if (anims.contains("ReferenceWalkSpeed"))
                animSpec.ReferenceWalkSpeed = SpellDefinitions::Detail::Number(anims["ReferenceWalkSpeed"], 10.0, 20000.0, animWhere + ": ReferenceWalkSpeed");
            if (anims.contains("ReferenceRunSpeed"))
                animSpec.ReferenceRunSpeed = SpellDefinitions::Detail::Number(anims["ReferenceRunSpeed"], 10.0, 20000.0, animWhere + ": ReferenceRunSpeed");
            if (anims.contains("ReferenceSprintSpeed"))
                animSpec.ReferenceSprintSpeed = SpellDefinitions::Detail::Number(anims["ReferenceSprintSpeed"], 10.0, 20000.0, animWhere + ": ReferenceSprintSpeed");
            if (anims.contains("ReferenceFlySpeed"))
                animSpec.ReferenceFlySpeed = SpellDefinitions::Detail::Number(anims["ReferenceFlySpeed"], 10.0, 20000.0, animWhere + ": ReferenceFlySpeed");
            spec.Animations = std::move(animSpec);
        }
        if (vr.contains("MaterialOverrides")) {
            const auto& mats = vr["MaterialOverrides"];
            if (!mats.is_array() || mats.size() > MaxMaterialOverrides)
                throw std::runtime_error(where + ": MaterialOverrides must be an array of at most 32 material object paths");
            for (std::size_t i = 0; i < mats.size(); ++i) {
                if (mats[i].is_null()) {
                    spec.MaterialOverrides.emplace_back();
                    continue;
                }
                if (!mats[i].is_string())
                    throw std::runtime_error(where + ": MaterialOverrides[" + std::to_string(i) + "] must be a string or null");
                const auto m = mats[i].get<std::string>();
                if (!m.empty() && m != "None" && !SkillDefinitions::Detail::ObjectPath(m))
                    throw std::runtime_error(where + ": MaterialOverrides[" + std::to_string(i) + "] must be an object path, empty string, or 'None'");
                spec.MaterialOverrides.push_back(m);
            }
        }
        if (vr.contains("SaddleMesh")) {
            if (!vr["SaddleMesh"].is_string() || !SkillDefinitions::Detail::ObjectPath(vr["SaddleMesh"].get<std::string>()))
                throw std::runtime_error(where + ": SaddleMesh must be a SkeletalMesh object path");
            spec.SaddleMesh = vr["SaddleMesh"].get<std::string>();
        }
        if (vr.contains("SaddleSocket")) {
            if (!vr["SaddleSocket"].is_string() || !SkillDefinitions::Detail::Identity(vr["SaddleSocket"].get<std::string>()))
                throw std::runtime_error(where + ": SaddleSocket must be a valid socket name");
            spec.SaddleSocket = vr["SaddleSocket"].get<std::string>();
        }
        if (vr.contains("SaddleSeatSocket")) {
            if (!vr["SaddleSeatSocket"].is_string())
                throw std::runtime_error(where + ": SaddleSeatSocket must be a socket name string");
            const auto s = vr["SaddleSeatSocket"].get<std::string>();
            if (!s.empty() && !SkillDefinitions::Detail::Identity(s))
                throw std::runtime_error(where + ": SaddleSeatSocket must be empty or a valid socket name");
            spec.SaddleSeatSocket = s;
        }
        if (vr.contains("SaddleScale")) spec.SaddleScale = SpellDefinitions::Detail::Number(vr["SaddleScale"], 0.05, 20.0, where + ": SaddleScale");
        if (vr.contains("SaddleOffset")) spec.SaddleOffset = ParseVec3(vr["SaddleOffset"], -10000.0, 10000.0, where + ": SaddleOffset");
        if (vr.contains("SaddleRotation")) spec.SaddleRotation = ParseVec3(vr["SaddleRotation"], -360.0, 360.0, where + ": SaddleRotation");
        if (vr.contains("RiderSocket")) {
            if (!vr["RiderSocket"].is_string() || !SkillDefinitions::Detail::Identity(vr["RiderSocket"].get<std::string>()))
                throw std::runtime_error(where + ": RiderSocket must be a valid socket name");
            spec.RiderSocket = vr["RiderSocket"].get<std::string>();
        }
        if (vr.contains("RiderAnimBP")) {
            if (!vr["RiderAnimBP"].is_string() || !SpellDefinitions::Detail::ClassPath(vr["RiderAnimBP"].get<std::string>()))
                throw std::runtime_error(where + ": RiderAnimBP must be an AnimBlueprint generated class path (..._C)");
            spec.RiderAnimBP = vr["RiderAnimBP"].get<std::string>();
        }
        if (vr.contains("Scale")) spec.Scale = SpellDefinitions::Detail::Number(vr["Scale"], 0.05, 20.0, where + ": Scale");
        if (vr.contains("MeshOffset")) spec.MeshOffset = ParseVec3(vr["MeshOffset"], -10000.0, 10000.0, where + ": MeshOffset");
        if (vr.contains("MeshRotation")) spec.MeshRotation = ParseVec3(vr["MeshRotation"], -360.0, 360.0, where + ": MeshRotation");
        if (vr.contains("AlignToCapsuleBottom"))
            spec.AlignToCapsuleBottom = SpellDefinitions::Detail::Boolean(vr["AlignToCapsuleBottom"], where + ": AlignToCapsuleBottom");
        if (vr.contains("RiderOffset")) spec.RiderOffset = ParseVec3(vr["RiderOffset"], -10000.0, 10000.0, where + ": RiderOffset");
        if (vr.contains("RiderRotation")) spec.RiderRotation = ParseVec3(vr["RiderRotation"], -360.0, 360.0, where + ": RiderRotation");
        if (vr.contains("AttachRiderToVisualRig"))
            spec.AttachRiderToVisualRig = SpellDefinitions::Detail::Boolean(vr["AttachRiderToVisualRig"], where + ": AttachRiderToVisualRig");
        if (vr.contains("HideStockMountMesh"))
            spec.HideStockMountMesh = SpellDefinitions::Detail::Boolean(vr["HideStockMountMesh"], where + ": HideStockMountMesh");
        out.VisualRig = std::move(spec);
        if (!body.contains("ProxyVisuals") && !out.SkeletalMesh) {
            out.ProxyVisuals = true;
        }
    }

    if (body.contains("Flight")) {
        const auto& fl = body["Flight"];
        const auto where = label + " Flight";
        if (!fl.is_object())
            throw std::runtime_error(where + " must be an object");
        SkillDefinitions::Detail::Keys(fl, {
            "Enabled", "MaxFlySpeed", "BoostMultiplier", "AscendSpeed", "DescendSpeed",
            "Acceleration", "BrakingDeceleration", "MaxBankRoll", "PitchSpeedInfluence", "HoverAllowed"
        }, where);
        MountFlightSpec spec;
        if (fl.contains("Enabled")) spec.Enabled = SpellDefinitions::Detail::Boolean(fl["Enabled"], where + ": Enabled");
        if (fl.contains("MaxFlySpeed")) spec.MaxFlySpeed = SpellDefinitions::Detail::Number(fl["MaxFlySpeed"], 100.0, 20000.0, where + ": MaxFlySpeed");
        if (fl.contains("BoostMultiplier")) spec.BoostMultiplier = SpellDefinitions::Detail::Number(fl["BoostMultiplier"], 1.0, 10.0, where + ": BoostMultiplier");
        if (fl.contains("AscendSpeed")) spec.AscendSpeed = SpellDefinitions::Detail::Number(fl["AscendSpeed"], 50.0, 20000.0, where + ": AscendSpeed");
        if (fl.contains("DescendSpeed")) spec.DescendSpeed = SpellDefinitions::Detail::Number(fl["DescendSpeed"], 50.0, 20000.0, where + ": DescendSpeed");
        if (fl.contains("Acceleration")) spec.Acceleration = SpellDefinitions::Detail::Number(fl["Acceleration"], 50.0, 50000.0, where + ": Acceleration");
        if (fl.contains("BrakingDeceleration")) spec.BrakingDeceleration = SpellDefinitions::Detail::Number(fl["BrakingDeceleration"], 0.0, 50000.0, where + ": BrakingDeceleration");
        if (fl.contains("MaxBankRoll")) spec.MaxBankRoll = SpellDefinitions::Detail::Number(fl["MaxBankRoll"], 0.0, 85.0, where + ": MaxBankRoll");
        if (fl.contains("PitchSpeedInfluence")) spec.PitchSpeedInfluence = SpellDefinitions::Detail::Number(fl["PitchSpeedInfluence"], 0.0, 2.0, where + ": PitchSpeedInfluence");
        if (fl.contains("HoverAllowed")) spec.HoverAllowed = SpellDefinitions::Detail::Boolean(fl["HoverAllowed"], where + ": HoverAllowed");
        out.Flight = spec;
    }

    if (out.ProxyVisuals) {
        if (!out.SkeletalMesh) out.SkeletalMesh = ProxySkeletalMesh;
        if (!out.AnimBP) out.AnimBP = ProxyAnimBP;
        if (!out.AttachSocketName) out.AttachSocketName = "Root";
        if (!out.AttachImmediately) out.AttachImmediately = true;
        if (!out.FXData && !out.SilentFX) out.SilentFX = true;
    }

    if (body.contains("UnlockerItem")) {
        const auto& u = body["UnlockerItem"];
        const auto where = label + " UnlockerItem";
        MountUnlockerItemSpec spec;
        if (u.is_string()) {
            spec.CookedItemPath = u.get<std::string>();
            if (!SkillDefinitions::Detail::ObjectPath(spec.CookedItemPath))
                throw std::runtime_error(where + " must be a ConsumableMountUnlocker object path or an inline item object");
        } else if (u.is_object()) {
            if (!SkillDefinitions::Detail::Token(owner, 64) || owner.find('-') != std::string::npos)
                throw std::runtime_error(where + ": inline generated UnlockerItem requires a mod folder name of letters, digits, and '_'");
            SkillDefinitions::Detail::Keys(u, {
                "Name", "Description", "Icon", "StaticMesh", "Template",
                "PersistenceID", "InternalName", "MaxStackSize"
            }, where);
            spec.BuildGenerated = true;
            spec.GeneratedPath = NewUnlockerItemPath(owner, idForGenerated);
            if (u.contains("Name")) {
                if (!u["Name"].is_string() || u["Name"].get<std::string>().empty() || u["Name"].get<std::string>().size() > 96)
                    throw std::runtime_error(where + ": Name must be 1 to 96 characters");
                spec.Name = u["Name"].get<std::string>();
            } else if (out.Name) {
                spec.Name = *out.Name + " Mount";
            } else {
                spec.Name = idForGenerated + " Mount";
            }
            if (u.contains("Description")) {
                if (!u["Description"].is_string() || u["Description"].get<std::string>().size() > 1024)
                    throw std::runtime_error(where + ": Description must be up to 1024 characters");
                spec.Description = u["Description"].get<std::string>();
            } else {
                spec.Description = "Use to permanently unlock this mount in your Spellbook Mounts tab.";
            }
            if (u.contains("Icon")) {
                if (!u["Icon"].is_string() || !SkillDefinitions::Detail::ObjectPath(u["Icon"].get<std::string>()))
                    throw std::runtime_error(where + ": Icon must be a texture object path");
                spec.Icon = u["Icon"].get<std::string>();
            } else if (out.Icon) {
                spec.Icon = *out.Icon;
            }
            if (u.contains("StaticMesh")) {
                if (!u["StaticMesh"].is_string() || !SkillDefinitions::Detail::ObjectPath(u["StaticMesh"].get<std::string>()))
                    throw std::runtime_error(where + ": StaticMesh must be a StaticMesh object path");
                spec.StaticMesh = u["StaticMesh"].get<std::string>();
            }
            if (u.contains("Template")) {
                if (!u["Template"].is_string() || !SkillDefinitions::Detail::ObjectPath(u["Template"].get<std::string>()))
                    throw std::runtime_error(where + ": Template must be a ConsumableMountUnlocker object path");
                spec.Template = u["Template"].get<std::string>();
            }
            if (u.contains("PersistenceID")) {
                if (!u["PersistenceID"].is_string() || !SkillDefinitions::Detail::Identity(u["PersistenceID"].get<std::string>()))
                    throw std::runtime_error(where + ": PersistenceID must be a non-empty string without spaces");
                spec.PersistenceID = u["PersistenceID"].get<std::string>();
            } else {
                spec.PersistenceID = NewUnlockerPersistenceId(owner, idForGenerated);
            }
            if (u.contains("InternalName")) {
                if (!u["InternalName"].is_string() || !SkillDefinitions::Detail::Identity(u["InternalName"].get<std::string>()))
                    throw std::runtime_error(where + ": InternalName must be a non-empty string without spaces");
                spec.InternalName = u["InternalName"].get<std::string>();
            } else {
                spec.InternalName = "ITEM_MountUnlock_" + owner + "_" + idForGenerated;
            }
            if (u.contains("MaxStackSize")) {
                spec.MaxStackSize = SkillDefinitions::Detail::Integer(u["MaxStackSize"], 1, 9999, where + ": MaxStackSize");
            }
        } else {
            throw std::runtime_error(where + " must be an object path string or inline object");
        }
        out.UnlockerItem = std::move(spec);
    }

    if (body.contains("UnlockByDefault"))
        out.UnlockByDefault = SpellDefinitions::Detail::Boolean(body["UnlockByDefault"], label + ": UnlockByDefault");
    if (body.contains("UnlockOnQuest")) {
        const auto q = text("UnlockOnQuest", 257);
        if (!SkillDefinitions::Detail::Identity(q))
            throw std::runtime_error(label + ": UnlockOnQuest must be a valid quest identifier without spaces");
        out.UnlockOnQuest = q;
    }
    if (body.contains("UnlockOnSkill")) {
        const auto& us = body["UnlockOnSkill"];
        const auto where = label + " UnlockOnSkill";
        if (!us.is_object()) throw std::runtime_error(where + " must be an object {Skill, Level}");
        SkillDefinitions::Detail::Keys(us, {"Skill", "Level"}, where);
        if (!us.contains("Skill") || !us["Skill"].is_string() || !SkillDefinitions::Detail::ObjectPath(us["Skill"].get<std::string>()))
            throw std::runtime_error(where + ": Skill must be a SkillData object path");
        if (!us.contains("Level"))
            throw std::runtime_error(where + ": Level is required");
        out.UnlockOnSkill = MountSkillUnlockSpec{
            us["Skill"].get<std::string>(),
            SkillDefinitions::Detail::Integer(us["Level"], 1, SkillDefinitions::MaxLevelLimit, where + ": Level")
        };
    }
    // UnlockOnQuest and UnlockOnSkill are combined with AND; UnlockByDefault would make them meaningless, and the
    // runtime ignores it when either is present. Say so instead of silently dropping it.
    if (out.UnlockByDefault && (!out.UnlockOnQuest.empty() || out.UnlockOnSkill))
        throw std::runtime_error(label + ": UnlockByDefault cannot be combined with UnlockOnQuest or UnlockOnSkill; remove UnlockByDefault "
                                 "to unlock by quest/skill, or remove the quest/skill rule to unlock for everyone");

    if (body.contains("RuntimeComponents")) {
        const auto& comps = body["RuntimeComponents"];
        if (!comps.is_array() || comps.empty() || comps.size() > MaxPlayerComponentsPerDocument)
            throw std::runtime_error(label + ": RuntimeComponents must be an array of 1 to 32 entries");
        for (std::size_t i = 0; i < comps.size(); ++i)
            out.RuntimeComponents.push_back(ParsePlayerComponentEntry(comps[i], owner, source, label + " RuntimeComponents[" + std::to_string(i) + "]"));
    }

    return out;
}

inline void ValidateTopLevel(const nlohmann::json& document) {
    if (!document.is_object()) throw std::runtime_error("A mounts document must be a JSON object");
    KeysAllowSchema(document, {"NewMounts", "Mounts", "Categories", "PlayerComponents", "GameplayTags"}, "Mounts document");
    if (!document.contains("NewMounts") && !document.contains("Mounts")
        && !document.contains("Categories") && !document.contains("PlayerComponents")
        && !document.contains("GameplayTags"))
        throw std::runtime_error("A mounts document must contain at least one of NewMounts, Mounts, Categories, PlayerComponents, or GameplayTags");
    if (document.contains("GameplayTags")) {
        const auto& gt = document["GameplayTags"];
        if (!gt.is_array() && !gt.is_object())
            throw std::runtime_error("Mounts document: GameplayTags must be an array or object");
        if (gt.is_array()) {
            for (std::size_t i = 0; i < gt.size(); ++i) {
                const auto& item = gt[i];
                if (item.is_string()) {
                    if (!SpellDefinitions::Detail::GameplayTag(item.get<std::string>()))
                        throw std::runtime_error("Mounts document GameplayTags[" + std::to_string(i) + "] is not a valid GameplayTag");
                } else if (item.is_object()) {
                    SkillDefinitions::Detail::Keys(item, {"Tag", "DevComment"}, "Mounts document GameplayTags[" + std::to_string(i) + "]");
                    if (!item.contains("Tag") || !item["Tag"].is_string() || !SpellDefinitions::Detail::GameplayTag(item["Tag"].get<std::string>()))
                        throw std::runtime_error("Mounts document GameplayTags[" + std::to_string(i) + "].Tag must be a valid GameplayTag");
                } else {
                    throw std::runtime_error("Mounts document GameplayTags[" + std::to_string(i) + "] must be a string or {Tag, DevComment} object");
                }
            }
        } else {
            for (const auto& [tag, comment] : gt.items()) {
                if (tag == "$Comment") continue;
                if (!SpellDefinitions::Detail::GameplayTag(tag) || !comment.is_string())
                    throw std::runtime_error("Mounts document GameplayTags['" + tag + "'] must map a valid GameplayTag to a comment string");
            }
        }
    }
}

} // namespace Detail

class CookedMountRegistry;

class NewMountRegistry {
public:
    static NewMountRegistry& Get() { static NewMountRegistry value; return value; }
    inline void Add(const std::vector<NewMount>& mounts);
    std::vector<NewMount> Snapshot() const {
        std::lock_guard lock(m_mutex);
        auto copy = m_mounts;
        std::sort(copy.begin(), copy.end(), [](const NewMount& a, const NewMount& b) {
            return std::make_pair(CookedPakRegistryManifest::Detail::Fold(a.Owner), CookedPakRegistryManifest::Detail::Fold(a.Id))
                 < std::make_pair(CookedPakRegistryManifest::Detail::Fold(b.Owner), CookedPakRegistryManifest::Detail::Fold(b.Id));
        });
        return copy;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_mounts.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<NewMount> m_mounts;
};

class CookedMountRegistry {
public:
    static CookedMountRegistry& Get() { static CookedMountRegistry value; return value; }
    void Add(const std::vector<CookedMount>& mounts) {
        // The other registry is read before this one is locked: each registry's Add takes the other's snapshot,
        // so holding one lock while taking the other could deadlock two concurrent Adds.
        const auto newMounts = NewMountRegistry::Get().Snapshot();
        std::lock_guard lock(m_mutex);
        std::set<std::string> paths, primaryIds, unlockerIds, unlockerNames;
        for (const auto& existing : m_mounts) {
            paths.insert(CookedPakRegistryManifest::Detail::Fold(existing.Path));
            primaryIds.insert(CookedPakRegistryManifest::Detail::Fold(existing.PrimaryAssetId));
            if (existing.Config.UnlockerItem && existing.Config.UnlockerItem->BuildGenerated) {
                unlockerIds.insert(existing.Config.UnlockerItem->PersistenceID);
                unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(existing.Config.UnlockerItem->InternalName));
            }
        }
        for (const auto& existingNew : newMounts) {
            paths.insert(CookedPakRegistryManifest::Detail::Fold(existingNew.Path));
            primaryIds.insert(CookedPakRegistryManifest::Detail::Fold(existingNew.PrimaryAssetId));
            if (existingNew.Config.UnlockerItem && existingNew.Config.UnlockerItem->BuildGenerated) {
                unlockerIds.insert(existingNew.Config.UnlockerItem->PersistenceID);
                unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(existingNew.Config.UnlockerItem->InternalName));
            }
        }
        for (const auto& m : mounts) {
            if (!paths.insert(CookedPakRegistryManifest::Detail::Fold(m.Path)).second)
                throw std::runtime_error("Mount already declared: " + m.Path);
            if (!primaryIds.insert(CookedPakRegistryManifest::Detail::Fold(m.PrimaryAssetId)).second)
                throw std::runtime_error("Mount PrimaryAssetId collision ('" + m.PrimaryAssetId + "'); each MountDataAsset must have a unique asset name");
            if (m.Config.UnlockerItem && m.Config.UnlockerItem->BuildGenerated) {
                if (!unlockerIds.insert(m.Config.UnlockerItem->PersistenceID).second)
                    throw std::runtime_error("Mount UnlockerItem PersistenceID already declared: " + m.Config.UnlockerItem->PersistenceID);
                if (!unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(m.Config.UnlockerItem->InternalName)).second)
                    throw std::runtime_error("Mount UnlockerItem InternalName already declared: " + m.Config.UnlockerItem->InternalName);
            }
        }
        m_mounts.insert(m_mounts.end(), mounts.begin(), mounts.end());
    }
    std::vector<CookedMount> Snapshot() const {
        std::lock_guard lock(m_mutex);
        return m_mounts;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_mounts.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<CookedMount> m_mounts;
};

inline void NewMountRegistry::Add(const std::vector<NewMount>& mounts) {
    const auto cookedMounts = CookedMountRegistry::Get().Snapshot(); // before locking this registry (see CookedMountRegistry::Add)
    std::lock_guard lock(m_mutex);
    std::set<std::string> paths, primaryIds, unlockerIds, unlockerNames;
    for (const auto& existing : m_mounts) {
        paths.insert(CookedPakRegistryManifest::Detail::Fold(existing.Path));
        primaryIds.insert(CookedPakRegistryManifest::Detail::Fold(existing.PrimaryAssetId));
        if (existing.Config.UnlockerItem && existing.Config.UnlockerItem->BuildGenerated) {
            unlockerIds.insert(existing.Config.UnlockerItem->PersistenceID);
            unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(existing.Config.UnlockerItem->InternalName));
        }
    }
    for (const auto& existingCooked : cookedMounts) {
        paths.insert(CookedPakRegistryManifest::Detail::Fold(existingCooked.Path));
        primaryIds.insert(CookedPakRegistryManifest::Detail::Fold(existingCooked.PrimaryAssetId));
        if (existingCooked.Config.UnlockerItem && existingCooked.Config.UnlockerItem->BuildGenerated) {
            unlockerIds.insert(existingCooked.Config.UnlockerItem->PersistenceID);
            unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(existingCooked.Config.UnlockerItem->InternalName));
        }
    }
    for (const auto& m : mounts) {
        if (!paths.insert(CookedPakRegistryManifest::Detail::Fold(m.Path)).second)
            throw std::runtime_error("NewMount already declared: " + m.Path);
        if (!primaryIds.insert(CookedPakRegistryManifest::Detail::Fold(m.PrimaryAssetId)).second)
            throw std::runtime_error("NewMount PrimaryAssetId collision ('" + m.PrimaryAssetId + "'); choose a globally unique mount Id");
        if (m.Config.UnlockerItem && m.Config.UnlockerItem->BuildGenerated) {
            if (!unlockerIds.insert(m.Config.UnlockerItem->PersistenceID).second)
                throw std::runtime_error("NewMount UnlockerItem PersistenceID already declared: " + m.Config.UnlockerItem->PersistenceID);
            if (!unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(m.Config.UnlockerItem->InternalName)).second)
                throw std::runtime_error("NewMount UnlockerItem InternalName already declared: " + m.Config.UnlockerItem->InternalName);
        }
    }
    m_mounts.insert(m_mounts.end(), mounts.begin(), mounts.end());
}

struct ParsedMountDocument {
    std::vector<NewMount> NewMounts;
    std::vector<CookedMount> CookedMounts;
    std::vector<MountCategorySpec> Categories;
    std::vector<PlayerComponentSpec> PlayerComponents;
    std::vector<MountBridgeProfile> BridgeProfiles;
};

inline ParsedMountDocument ParseDocument(const nlohmann::json& document, const std::string& owner, const std::string& source) {
    Detail::ValidateTopLevel(document);
    ParsedMountDocument result;
    std::map<std::string, std::string> localNewMountPaths; // folded Id -> NewMountPath

    if (document.contains("NewMounts")) {
        const auto& mounts = document["NewMounts"];
        if (!mounts.is_object() || mounts.empty() || mounts.size() > MaxNewMountsPerDocument)
            throw std::runtime_error("\"NewMounts\" must be an object of 1 to 64 mounts keyed by a short mount name");
        if (!SkillDefinitions::Detail::Token(owner, 64) || owner.find('-') != std::string::npos)
            throw std::runtime_error("NewMounts need a mod folder name of letters, digits and '_' (it becomes part of the mount's path)");
        std::set<std::string> seen;
        for (const auto& [id, body] : mounts.items()) {
            const auto label = "New mount '" + id + "'";
            if (!SkillDefinitions::Detail::Token(id, 48) || id.find('-') != std::string::npos)
                throw std::runtime_error(label + ": the name must be 1-48 letters, digits or '_'");
            const auto foldedId = CookedPakRegistryManifest::Detail::Fold(id);
            const auto foldedAssetName = CookedPakRegistryManifest::Detail::Fold(NewMountAssetName(id));
            if (!seen.insert(foldedAssetName).second)
                throw std::runtime_error("Duplicate new mount: " + id);
            if (!body.is_object()) throw std::runtime_error(label + " must map to an object");
            SkillDefinitions::Detail::Keys(body, {
                "Name", "Description", "Template", "Icon", "MountType", "CategoryHeader", "LockedIcon",
                "MountedTag", "MountedTags", "CarryWeight", "ProxyVisuals", "SkeletalMesh", "AnimBP",
                "MaterialOverrides", "AttachSocketName", "AttachImmediately",
                "MountedBlendSpace", "MountingSequence", "MountingMontage", "UnmountingSequence", "DismountMontage",
                "IdleCameraProfile", "WalkingCameraProfile", "SprintingCameraProfile", "Camera",
                "FXData", "AudioMountTag", "UseCustomCollision", "CapsuleRadius", "CapsuleHalfHeight",
                "JumpZVelocity", "GroundFriction", "RotationRate", "GravityScale", "MaxAccelerationScale",
                "AirControlScale", "BrakingDecelerationScale", "CanWalkOnWater", "WalkingToFallingMaintainsZ",
                "ScorchExposureScale", "AppliedEffects", "Properties", "VisualRig", "Flight",
                "UnlockerItem", "UnlockByDefault", "UnlockOnQuest", "UnlockOnSkill", "RuntimeComponents"
            }, label);
            NewMount m;
            m.Owner = owner;
            m.Source = source;
            m.Id = id;
            m.Path = NewMountPath(owner, id);
            m.PrimaryAssetId = NewMountPrimaryAssetId(id);
            if (body.contains("Template")) {
                if (!body["Template"].is_string()) throw std::runtime_error(label + ": Template must be a string");
                m.Template = Detail::ResolveTemplatePath(body["Template"].get<std::string>(), label);
            }
            m.Config = Detail::ParseMountOverrides(body, owner, source, id, true, label);
            for (const auto& comp : m.Config.RuntimeComponents) result.PlayerComponents.push_back(comp);
            if (m.Config.VisualRig.has_value() || (m.Config.Flight.has_value() && m.Config.Flight->Enabled)) {
                result.PlayerComponents.push_back(PlayerComponentSpec{
                    owner, source, SharedMountBridgeComponentClassPath, /*Client=*/true, /*Server=*/true
                });
                result.BridgeProfiles.push_back(MountBridgeProfile{
                    owner, source, m.Path, m.PrimaryAssetId, m.Config.VisualRig, m.Config.Flight
                });
            }
            if (m.Config.MountType && (m.Config.CategoryHeader || m.Config.LockedIcon)) {
                MountCategorySpec cat{
                    owner,
                    source,
                    *m.Config.MountType,
                    m.Config.CategoryHeader ? *m.Config.CategoryHeader : *m.Config.Name,
                    m.Path,
                    m.Config.LockedIcon ? *m.Config.LockedIcon : (m.Config.Icon ? *m.Config.Icon : std::string(DefaultLockedIcon))
                };
                result.Categories.push_back(std::move(cat));
            }
            localNewMountPaths.emplace(foldedId, m.Path);
            localNewMountPaths.emplace(foldedAssetName, m.Path);
            result.NewMounts.push_back(std::move(m));
        }
    }

    if (document.contains("Mounts")) {
        const auto& mounts = document["Mounts"];
        if (!mounts.is_object() || mounts.empty() || mounts.size() > MaxCookedMountsPerDocument)
            throw std::runtime_error("\"Mounts\" must be an object of 1 to 64 cooked MountDataAsset entries");
        std::set<std::string> seen;
        for (const auto& [path, body] : mounts.items()) {
            if (!SkillDefinitions::Detail::ObjectPath(path))
                throw std::runtime_error("Mounts key '" + path + "' must be a full MountDataAsset object path (/Mount/Path/Asset.Asset)");
            if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(path)).second)
                throw std::runtime_error("Mounts lists '" + path + "' twice");
            if (!body.is_object())
                throw std::runtime_error("Mounts['" + path + "'] must map to an object (use {} to enroll a cooked mount with its baked properties)");
            const auto label = "Mount '" + path + "'";
            SkillDefinitions::Detail::Keys(body, {
                "Name", "Description", "Icon", "MountType", "CategoryHeader", "LockedIcon",
                "MountedTag", "MountedTags", "CarryWeight", "ProxyVisuals", "SkeletalMesh", "AnimBP",
                "MaterialOverrides", "AttachSocketName", "AttachImmediately",
                "MountedBlendSpace", "MountingSequence", "MountingMontage", "UnmountingSequence", "DismountMontage",
                "IdleCameraProfile", "WalkingCameraProfile", "SprintingCameraProfile", "Camera",
                "FXData", "AudioMountTag", "UseCustomCollision", "CapsuleRadius", "CapsuleHalfHeight",
                "JumpZVelocity", "GroundFriction", "RotationRate", "GravityScale", "MaxAccelerationScale",
                "AirControlScale", "BrakingDecelerationScale", "CanWalkOnWater", "WalkingToFallingMaintainsZ",
                "ScorchExposureScale", "AppliedEffects", "Properties", "VisualRig", "Flight",
                "UnlockerItem", "UnlockByDefault", "UnlockOnQuest", "UnlockOnSkill", "RuntimeComponents"
            }, label);
            const auto dot = path.rfind('.');
            std::string assetToken = dot == std::string::npos ? "Mount" : path.substr(dot + 1);
            if (CookedPakRegistryManifest::Detail::Fold(assetToken).starts_with("da_mount_") && assetToken.size() > 9)
                assetToken = assetToken.substr(9);
            CookedMount m;
            m.Owner = owner;
            m.Source = source;
            m.Path = path;
            m.PrimaryAssetId = PrimaryAssetIdFromPath(path);
            m.Config = Detail::ParseMountOverrides(body, owner, source, assetToken, false, label);
            for (const auto& comp : m.Config.RuntimeComponents) result.PlayerComponents.push_back(comp);
            if (m.Config.VisualRig.has_value() || (m.Config.Flight.has_value() && m.Config.Flight->Enabled)) {
                result.PlayerComponents.push_back(PlayerComponentSpec{
                    owner, source, SharedMountBridgeComponentClassPath, /*Client=*/true, /*Server=*/true
                });
                result.BridgeProfiles.push_back(MountBridgeProfile{
                    owner, source, m.Path, m.PrimaryAssetId, m.Config.VisualRig, m.Config.Flight
                });
            }
            if (m.Config.MountType && (m.Config.CategoryHeader || m.Config.LockedIcon)) {
                MountCategorySpec cat{
                    owner,
                    source,
                    *m.Config.MountType,
                    m.Config.CategoryHeader ? *m.Config.CategoryHeader : (m.Config.Name ? *m.Config.Name : assetToken),
                    m.Path,
                    m.Config.LockedIcon ? *m.Config.LockedIcon : (m.Config.Icon ? *m.Config.Icon : std::string{})
                };
                result.Categories.push_back(std::move(cat));
            }
            result.CookedMounts.push_back(std::move(m));
        }
    }

    if (document.contains("Categories")) {
        const auto& cats = document["Categories"];
        if (!cats.is_object() || cats.empty() || cats.size() > MaxCategoriesPerDocument)
            throw std::runtime_error("\"Categories\" must be an object of 1 to 64 GameplayTag entries");
        std::set<std::string> seen;
        for (const auto& [tag, body] : cats.items()) {
            if (!SpellDefinitions::Detail::GameplayTag(tag))
                throw std::runtime_error("Categories key '" + tag + "' must be a valid GameplayTag (e.g. Mount.Type.Dragon)");
            if (!seen.insert(CookedPakRegistryManifest::Detail::Fold(tag)).second)
                throw std::runtime_error("Categories lists tag '" + tag + "' twice");
            const auto where = "Categories['" + tag + "']";
            if (!body.is_object()) throw std::runtime_error(where + " must be an object");
            SkillDefinitions::Detail::Keys(body, {"HeaderText", "DefaultMount", "LockedIcon"}, where);
            if (!body.contains("HeaderText") || !body["HeaderText"].is_string()
                || body["HeaderText"].get<std::string>().empty() || body["HeaderText"].get<std::string>().size() > 96)
                throw std::runtime_error(where + ": HeaderText is required (1 to 96 characters)");
            MountCategorySpec cat{owner, source, tag, body["HeaderText"].get<std::string>()};
            if (body.contains("DefaultMount")) {
                if (!body["DefaultMount"].is_string() || body["DefaultMount"].get<std::string>().empty())
                    throw std::runtime_error(where + ": DefaultMount must be a MountDataAsset path or local NewMounts Id");
                const auto rawRef = body["DefaultMount"].get<std::string>();
                const auto localIt = localNewMountPaths.find(CookedPakRegistryManifest::Detail::Fold(rawRef));
                if (localIt != localNewMountPaths.end()) {
                    cat.DefaultMount = localIt->second;
                } else if (SkillDefinitions::Detail::ObjectPath(rawRef)) {
                    cat.DefaultMount = rawRef;
                } else {
                    const auto foldedRef = CookedPakRegistryManifest::Detail::Fold(rawRef);
                    const auto foldedPrefixed = CookedPakRegistryManifest::Detail::Fold(NewMountAssetName(rawRef));
                    for (const auto& existingNew : NewMountRegistry::Get().Snapshot()) {
                        if (CookedPakRegistryManifest::Detail::Fold(existingNew.Owner) == CookedPakRegistryManifest::Detail::Fold(owner)
                            && (CookedPakRegistryManifest::Detail::Fold(existingNew.Id) == foldedRef
                                || CookedPakRegistryManifest::Detail::Fold(NewMountAssetName(existingNew.Id)) == foldedPrefixed)) {
                            cat.DefaultMount = existingNew.Path;
                            break;
                        }
                    }
                    // Files load in name order, so the NewMounts key may live in a file of this mod that loads later.
                    // It is resolved once every file is declared (MountCategoryRegistry::ResolvePendingDefaultMounts).
                    if (cat.DefaultMount.empty()) {
                        if (rawRef.size() > 128 || rawRef.find_first_of(" \t\r\n/\\.:") != std::string::npos)
                            throw std::runtime_error(where + ": DefaultMount '" + rawRef + "' must be a MountDataAsset object path or a NewMounts key");
                        cat.PendingDefaultMount = rawRef;
                    }
                }
            }
            if (body.contains("LockedIcon")) {
                if (!body["LockedIcon"].is_string() || !SkillDefinitions::Detail::ObjectPath(body["LockedIcon"].get<std::string>()))
                    throw std::runtime_error(where + ": LockedIcon must be a Texture2D object path");
                cat.LockedIcon = body["LockedIcon"].get<std::string>();
            }
            // Explicit Categories block overrides any inline-synthesized category for the same tag in this file.
            std::erase_if(result.Categories, [&](const MountCategorySpec& existing) {
                return CookedPakRegistryManifest::Detail::Fold(existing.Tag) == CookedPakRegistryManifest::Detail::Fold(tag);
            });
            result.Categories.push_back(std::move(cat));
        }
    }

    if (document.contains("PlayerComponents")) {
        const auto& comps = document["PlayerComponents"];
        if (!comps.is_array() || comps.empty() || comps.size() > MaxPlayerComponentsPerDocument)
            throw std::runtime_error("\"PlayerComponents\" must be an array of 1 to 32 entries");
        for (std::size_t i = 0; i < comps.size(); ++i)
            result.PlayerComponents.push_back(Detail::ParsePlayerComponentEntry(
                comps[i], owner, source, "PlayerComponents[" + std::to_string(i) + "]"));
    }

    return result;
}

// Harvests all custom GameplayTags declared or referenced in a mounts JSON document so
// FPakPlatformFile::GetPakFolders stages them into zzzz_RuneSchema_GameplayTags_999_P before GameplayTagTree builds.
inline void CollectMountGameplayTagsFromJson(const nlohmann::json& doc, std::string_view owner,
                                             std::map<std::string, std::string>& tags) {
    if (!doc.is_object()) return;
    const std::string prefix = owner.empty() ? std::string("RuneSchema") : std::string(owner);
    const auto addTag = [&](const std::string& candidate, std::string comment) {
        if (!candidate.empty() && candidate != "None" && SpellDefinitions::Detail::GameplayTag(candidate))
            tags.try_emplace(candidate, std::move(comment));
    };

    if (const auto it = doc.find("GameplayTags"); it != doc.end()) {
        if (it->is_array()) {
            for (const auto& item : *it) {
                if (item.is_string()) addTag(item.get<std::string>(), prefix + " mount gameplay tag");
                else if (item.is_object() && item.contains("Tag") && item["Tag"].is_string())
                    addTag(item["Tag"].get<std::string>(), item.value("DevComment", prefix + " mount gameplay tag"));
            }
        } else if (it->is_object()) {
            for (const auto& [tag, val] : it->items())
                if (tag != "$Comment") addTag(tag, val.is_string() ? val.get<std::string>() : (prefix + " mount gameplay tag"));
        }
    }

    if (const auto it = doc.find("Categories"); it != doc.end() && it->is_object()) {
        for (const auto& [tag, body] : it->items()) {
            (void)body;
            if (tag != "$Comment") addTag(tag, prefix + " mount category tag");
        }
    }

    for (const char* section : {"NewMounts", "Mounts"}) {
        const auto secIt = doc.find(section);
        if (secIt == doc.end() || !secIt->is_object()) continue;
        for (const auto& [key, body] : secIt->items()) {
            (void)key;
            if (!body.is_object()) continue;
            for (const char* field : {"MountType", "MountedTag", "AudioMountTag"}) {
                if (const auto fIt = body.find(field); fIt != body.end() && fIt->is_string())
                    addTag(fIt->get<std::string>(), prefix + " mount tag");
            }
            if (const auto arrIt = body.find("MountedTags"); arrIt != body.end() && arrIt->is_array()) {
                for (const auto& elem : *arrIt)
                    if (elem.is_string()) addTag(elem.get<std::string>(), prefix + " mounted tag");
            }
        }
    }
}

inline void CollectMountGameplayTagsFromFolder(const std::filesystem::path& mountsDir, std::string_view owner,
                                               std::map<std::string, std::string>& tags) {
    std::error_code ec;
    if (!std::filesystem::is_directory(mountsDir, ec)) return;
    std::vector<std::filesystem::path> files;
    for (std::filesystem::recursive_directory_iterator it(mountsDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        auto ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".json" && ext != ".jsonc") continue;
        const auto name = it->path().filename().string();
        if (name.empty() || name.front() == '.' || name.front() == '_') continue;
        const auto sz = it->file_size(ec);
        if (ec || sz == 0 || sz > 2 * 1024 * 1024) { ec.clear(); continue; }
        files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& file : files) {
        try {
            std::ifstream in(file, std::ios::binary);
            if (!in) continue;
            const std::string raw((std::istreambuf_iterator<char>(in)), {});
            const auto parsed = nlohmann::json::parse(raw, nullptr, true, true);
            CollectMountGameplayTagsFromJson(parsed, owner, tags);
        } catch (...) {
            // Invalid JSON is reported later by DragonWildsMountLoader with structured diagnostics.
        }
    }
}

class MountCategoryRegistry {
public:
    static MountCategoryRegistry& Get() { static MountCategoryRegistry value; return value; }
    void Add(const std::vector<MountCategorySpec>& categories) {
        std::lock_guard lock(m_mutex);
        for (const auto& cat : categories) {
            const auto folded = CookedPakRegistryManifest::Detail::Fold(cat.Tag);
            auto it = std::find_if(m_categories.begin(), m_categories.end(), [&](const MountCategorySpec& cur) {
                return CookedPakRegistryManifest::Detail::Fold(cur.Tag) == folded;
            });
            if (it != m_categories.end()) *it = cat;
            else m_categories.push_back(cat);
        }
    }
    std::vector<MountCategorySpec> Snapshot() const {
        std::lock_guard lock(m_mutex);
        return m_categories;
    }
    // Resolves DefaultMount keys that named a NewMount of the same mod declared in a later file. Returns the
    // categories whose key still matches nothing; their DefaultMount stays empty (the game's own default applies).
    std::vector<MountCategorySpec> ResolvePendingDefaultMounts() {
        const auto newMounts = NewMountRegistry::Get().Snapshot(); // before locking (see CookedMountRegistry::Add)
        std::lock_guard lock(m_mutex);
        std::vector<MountCategorySpec> unresolved;
        for (auto& cat : m_categories) {
            if (cat.PendingDefaultMount.empty()) continue;
            const auto owner = CookedPakRegistryManifest::Detail::Fold(cat.Owner);
            const auto ref = CookedPakRegistryManifest::Detail::Fold(cat.PendingDefaultMount);
            const auto prefixed = CookedPakRegistryManifest::Detail::Fold(NewMountAssetName(cat.PendingDefaultMount));
            for (const auto& m : newMounts) {
                if (CookedPakRegistryManifest::Detail::Fold(m.Owner) == owner
                    && (CookedPakRegistryManifest::Detail::Fold(m.Id) == ref || CookedPakRegistryManifest::Detail::Fold(NewMountAssetName(m.Id)) == prefixed)) {
                    cat.DefaultMount = m.Path;
                    break;
                }
            }
            if (cat.DefaultMount.empty()) unresolved.push_back(cat);
            cat.PendingDefaultMount.clear();
        }
        return unresolved;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_categories.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<MountCategorySpec> m_categories;
};

class MountPlayerComponentRegistry {
public:
    static MountPlayerComponentRegistry& Get() { static MountPlayerComponentRegistry value; return value; }
    void Add(const std::vector<PlayerComponentSpec>& components) {
        std::lock_guard lock(m_mutex);
        for (const auto& comp : components) {
            const auto folded = CookedPakRegistryManifest::Detail::Fold(comp.ClassPath);
            auto it = std::find_if(m_components.begin(), m_components.end(), [&](const PlayerComponentSpec& cur) {
                return CookedPakRegistryManifest::Detail::Fold(cur.ClassPath) == folded;
            });
            if (it != m_components.end()) {
                it->Client = it->Client || comp.Client;
                it->Server = it->Server || comp.Server;
            } else {
                m_components.push_back(comp);
            }
        }
    }
    std::vector<PlayerComponentSpec> Snapshot() const {
        std::lock_guard lock(m_mutex);
        return m_components;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_components.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<PlayerComponentSpec> m_components;
};

class MountBridgeProfileRegistry {
public:
    static MountBridgeProfileRegistry& Get() { static MountBridgeProfileRegistry value; return value; }
    void Add(const std::vector<MountBridgeProfile>& profiles) {
        std::lock_guard lock(m_mutex);
        for (const auto& p : profiles) {
            const auto foldedPath = CookedPakRegistryManifest::Detail::Fold(p.MountPath);
            auto it = std::find_if(m_profiles.begin(), m_profiles.end(), [&](const MountBridgeProfile& cur) {
                return CookedPakRegistryManifest::Detail::Fold(cur.MountPath) == foldedPath;
            });
            if (it != m_profiles.end()) *it = p;
            else m_profiles.push_back(p);
        }
    }
    std::vector<MountBridgeProfile> Snapshot() const {
        std::lock_guard lock(m_mutex);
        return m_profiles;
    }
    std::optional<MountBridgeProfile> Lookup(const std::string& pathOrPrimaryId) const {
        std::lock_guard lock(m_mutex);
        const auto folded = CookedPakRegistryManifest::Detail::Fold(pathOrPrimaryId);
        for (const auto& p : m_profiles) {
            if (CookedPakRegistryManifest::Detail::Fold(p.MountPath) == folded
                || CookedPakRegistryManifest::Detail::Fold(p.PrimaryAssetId) == folded) {
                return p;
            }
        }
        return std::nullopt;
    }
    void Clear() { std::lock_guard lock(m_mutex); m_profiles.clear(); }
private:
    mutable std::mutex m_mutex;
    std::vector<MountBridgeProfile> m_profiles;
};

// Applies one parsed mounts file all-or-nothing. NewMounts and CookedMounts are checked together against both
// registries (paths, PrimaryAssetIds, generated unlocker ids and names) before anything is added; only those two
// registries can refuse a declaration, so after the check every registry accepts its part. Declarations are
// serialized, so the check still holds when the parts are added.
inline std::mutex& DeclarationMutex() { static std::mutex value; return value; }
inline void Declare(const ParsedMountDocument& parsed) {
    std::lock_guard declaring(DeclarationMutex());
    {
        std::set<std::string> paths, primaryIds, unlockerIds, unlockerNames;
        const auto claim = [&](const std::string& path, const std::string& primaryId, const std::optional<MountUnlockerItemSpec>& unlocker,
                               bool existing, const char* kind) {
            const auto foldedPath = CookedPakRegistryManifest::Detail::Fold(path);
            const auto foldedId = CookedPakRegistryManifest::Detail::Fold(primaryId);
            if (!paths.insert(foldedPath).second && !existing) throw std::runtime_error(std::string(kind) + " already declared: " + path);
            if (!primaryIds.insert(foldedId).second && !existing)
                throw std::runtime_error(std::string(kind) + " PrimaryAssetId collision ('" + primaryId + "'); each mount needs a unique asset name");
            if (unlocker && unlocker->BuildGenerated) {
                if (!unlockerIds.insert(unlocker->PersistenceID).second && !existing)
                    throw std::runtime_error(std::string(kind) + " UnlockerItem PersistenceID already declared: " + unlocker->PersistenceID);
                if (!unlockerNames.insert(CookedPakRegistryManifest::Detail::Fold(unlocker->InternalName)).second && !existing)
                    throw std::runtime_error(std::string(kind) + " UnlockerItem InternalName already declared: " + unlocker->InternalName);
            }
        };
        for (const auto& m : NewMountRegistry::Get().Snapshot()) claim(m.Path, m.PrimaryAssetId, m.Config.UnlockerItem, true, "NewMount");
        for (const auto& m : CookedMountRegistry::Get().Snapshot()) claim(m.Path, m.PrimaryAssetId, m.Config.UnlockerItem, true, "Mount");
        for (const auto& m : parsed.NewMounts) claim(m.Path, m.PrimaryAssetId, m.Config.UnlockerItem, false, "NewMount");
        for (const auto& m : parsed.CookedMounts) claim(m.Path, m.PrimaryAssetId, m.Config.UnlockerItem, false, "Mount");
    }
    NewMountRegistry::Get().Add(parsed.NewMounts);
    CookedMountRegistry::Get().Add(parsed.CookedMounts);
    MountCategoryRegistry::Get().Add(parsed.Categories);
    MountPlayerComponentRegistry::Get().Add(parsed.PlayerComponents);
    MountBridgeProfileRegistry::Get().Add(parsed.BridgeProfiles);
}

// Set when the mounts loader has finished this session's declarations (every file read, generated unlockers built).
// Until then, and whenever the mounts loader is off or failed, save cleanup cannot tell which items are generated
// mount unlockers (their ids are hashed from the declarations), so it keeps every item.
inline std::atomic<bool> DeclarationsFinalized{false};

inline void ClearAllRegistries() {
    DeclarationsFinalized = false;
    NewMountRegistry::Get().Clear();
    CookedMountRegistry::Get().Clear();
    MountCategoryRegistry::Get().Clear();
    MountPlayerComponentRegistry::Get().Clear();
    MountBridgeProfileRegistry::Get().Clear();
}

} // namespace PS::MountDefinitions
