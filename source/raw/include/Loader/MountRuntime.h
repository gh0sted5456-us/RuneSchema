#pragma once
// Runtime materialization, UAssetManager PrimaryAsset enrollment, Spellbook MountListsData
// category injection, UConsumableMountUnlocker generation/binding, server-authority unlock
// delivery, and ADominionPlayerCharacter runtime component attachment for the `mounts` loader.
#include "Loader/BootClassSnapshot.h"
#include "Core/MountDefinitions.h"
#include "Core/MountUnlock.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/NetworkIdentityPlan.h"
#include "Core/NetworkIdentityState.h"
#include "Core/RegistryEnrollment.h"
#include "Core/RegistryProvenance.h"
#include "Loader/VendorCategoryText.h"
#include "Runtime/NetworkRoleNotice.h"
#include "Runtime/Storefront.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftClassPtr.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/WeakObjectHandle.h"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include "Unreal/AActor.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FMapProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/Property/NumericPropertyTypes.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/World.hpp"
#include "Helpers/String.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace DragonWilds::MountRuntime {

namespace Detail {

struct RegistrationBatchState {
    bool RegisteredIdsLoaded = false;
    std::unordered_set<std::string> RegisteredIds;
    bool LoadedMountsIndexed = false;
    std::unordered_map<std::string, std::string> LoadedMountPathsByFoldedName;
    bool AssetManagerResolved = false;
    RC::Unreal::UObject* AssetManager = nullptr;
    void* AddDynamicAssetFnPtr = nullptr;
    void* TypeInfoPtr = nullptr;
    RC::Unreal::FBoolProperty* DynamicProp = nullptr;
    bool DynamicPrevValue = false;
    bool DynamicUnlocked = false;
    std::unordered_map<std::string, RC::Unreal::UObject*> ResolvedAssets;
    std::unordered_map<std::string, RC::Unreal::UClass*> ResolvedClasses;
    std::unordered_set<std::string> PreloadedMaterials;
};

inline thread_local RegistrationBatchState* ActiveRegistrationBatch = nullptr;

inline bool DetailLog() {
    const auto* config = PS::PSConfig::Get();
    return config && config->IsLoaderLoggingEnabled("mounts");
}

inline RC::Unreal::UClass* FindClass(const RC::Unreal::TCHAR* path) {
    return path ? UECustom::UObjectGlobals::StaticFindObject<RC::Unreal::UClass*>(nullptr, nullptr, path, false) : nullptr;
}

inline bool Usable(RC::Unreal::UObject* object) {
    using namespace RC::Unreal;
    return object && !object->HasAnyFlags(static_cast<EObjectFlags>(
        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad));
}

inline RC::Unreal::FProperty* CheckedField(RC::Unreal::UStruct* owner, const RC::StringType& name) {
    using namespace RC::Unreal;
    if (!owner) throw std::runtime_error("null struct owner for field " + RC::to_string(name));
    auto* property = owner->GetPropertyByNameInChain(name.c_str());
    if (!property) property = owner->FindProperty(FName(name.c_str(), FNAME_Find));
    if (!property || property->GetArrayDim() != 1 || !ReflectedContract::Fits(property, owner->GetPropertiesSize()))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " changed");
    return property;
}

inline void WriteObjectPointer(void* container, RC::Unreal::UStruct* owner, const RC::StringType& name,
                               RC::Unreal::UObject* target, RC::Unreal::UClass* expectedClass = nullptr) {
    using namespace RC::Unreal;
    auto* prop = CastField<FObjectProperty>(CheckedField(owner, name));
    if (!prop || prop->GetElementSize() != sizeof(UObject*))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " is not a plain object pointer");
    if (target && expectedClass && !target->IsA(expectedClass))
        throw std::runtime_error(RC::to_string(owner->GetName()) + "." + RC::to_string(name) + " target has wrong class");
    void* ptr = prop->ContainerPtrToValuePtr<void>(container);
    std::memcpy(ptr, &target, sizeof(target));
}

inline RC::Unreal::UObject* EnsureRootedPackage(const RC::StringType& packagePath, bool networkStable) {
    using namespace RC::Unreal;
    auto* packageClass = FindClass(TEXT("/Script/CoreUObject.Package"));
    if (!packageClass) throw std::runtime_error("/Script/CoreUObject.Package class not found");
    auto* package = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, packagePath.c_str(), false);
    if (package && !package->IsA(packageClass))
        throw std::runtime_error("package path '" + RC::to_string(packagePath) + "' is used by a non-package object");
    if (!package) {
        FStaticConstructObjectParameters pkgParams(packageClass, nullptr);
        pkgParams.Name = FName(packagePath, FNAME_Add);
        pkgParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional
            | (networkStable ? (RF_WasLoaded | RF_LoadCompleted) : 0));
        package = UObjectGlobals::StaticConstructObject<UObject*>(pkgParams);
        if (!package) throw std::runtime_error("package '" + RC::to_string(packagePath) + "' could not be created");
        package->SetRootSet();
    } else if (networkStable) {
        package->SetFlags(static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_WasLoaded | RF_LoadCompleted));
        package->SetRootSet();
    }
    return package;
}

inline RC::Unreal::UObject* ResolveAssetBlocking(const std::string& path) {
    using namespace RC::Unreal;
    if (path.empty()) return nullptr;
    if (ActiveRegistrationBatch) {
        if (const auto it = ActiveRegistrationBatch->ResolvedAssets.find(path);
            it != ActiveRegistrationBatch->ResolvedAssets.end()) {
            return it->second;
        }
    }
    const auto wide = PS::ToWideSafe(path);
    UObject* found = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wide.c_str(), false);
    if (!found) {
        // ActorHelper::ResolveObject already attempts LoadAsset_Blocking when not resident;
        // avoid a duplicate blocking ProcessEvent round-trip on missing paths.
        found = ActorHelper::ResolveObject(wide);
    }
    if (ActiveRegistrationBatch) {
        ActiveRegistrationBatch->ResolvedAssets.emplace(path, found);
    }
    return found;
}

inline RC::Unreal::UClass* ResolveClassBlocking(const std::string& path) {
    using namespace RC::Unreal;
    if (path.empty()) return nullptr;
    if (ActiveRegistrationBatch) {
        if (const auto it = ActiveRegistrationBatch->ResolvedClasses.find(path);
            it != ActiveRegistrationBatch->ResolvedClasses.end()) {
            return it->second;
        }
    }
    const auto wide = PS::ToWideSafe(path);
    UClass* found = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, wide.c_str(), false);
    if (!found) {
        found = ActorHelper::ResolveClass(wide);
    }
    if (ActiveRegistrationBatch) {
        ActiveRegistrationBatch->ResolvedClasses.emplace(path, found);
    }
    return found;
}

// Collects non-empty soft material paths from MountDataAsset.MaterialOverrides for async prefetching.
inline void CollectMountMaterialPaths(RC::Unreal::UObject* mountObj, std::vector<RC::StringType>& outPaths,
                                      std::unordered_set<std::string>& seenPaths) {
    using namespace RC::Unreal;
    if (!mountObj) return;
    auto* arrayProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(
        mountObj->GetClassPrivate(), TEXT("MaterialOverrides")));
    auto* softInner = arrayProp ? CastField<FSoftObjectProperty>(arrayProp->GetInner()) : nullptr;
    if (!arrayProp || !softInner || softInner->GetElementSize() != sizeof(UECustom::TSoftObjectPtr<UObject>))
        return;
    auto* arr = arrayProp->ContainerPtrToValuePtr<FScriptArray>(mountObj);
    auto* base = arr ? static_cast<std::uint8_t*>(arr->GetData()) : nullptr;
    if (!base) return;
    const auto elemSize = softInner->GetElementSize();
    for (int32 i = 0; i < arr->Num(); ++i) {
        auto* softPtr = reinterpret_cast<UECustom::TSoftObjectPtr<UObject>*>(base + static_cast<std::size_t>(i) * elemSize);
        if (!softPtr) continue;
        const auto pkg = softPtr->Get().ObjectID.GetLongPackageFName().ToString();
        if (pkg.empty() || pkg == STR("None")) continue;
        const auto assetName = softPtr->Get().ObjectID.AssetPath.GetAssetName().ToString();
        const auto full = (!assetName.empty() && assetName != STR("None")) ? (pkg + STR(".") + assetName) : pkg;
        const auto utf8 = RC::to_string(full);
        if (!utf8.empty() && utf8.front() == '/' && seenPaths.insert(utf8).second) {
            if (!UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, full.c_str(), false)) {
                outPaths.push_back(full);
            }
        }
    }
}

// Preloads every non-empty soft material reference in MountDataAsset.MaterialOverrides so
// UDominionMountComponent never logs "Attempt to apply mount material overrides but they are not loaded".
inline std::size_t PreloadMountMaterials(RC::Unreal::UObject* mountObj) {
    using namespace RC::Unreal;
    if (!mountObj || PS::Storefront::IsDedicatedServer()) return 0;
    auto* arrayProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(
        mountObj->GetClassPrivate(), TEXT("MaterialOverrides")));
    auto* softInner = arrayProp ? CastField<FSoftObjectProperty>(arrayProp->GetInner()) : nullptr;
    if (!arrayProp || !softInner || softInner->GetElementSize() != sizeof(UECustom::TSoftObjectPtr<UObject>))
        return 0;
    auto* arr = arrayProp->ContainerPtrToValuePtr<FScriptArray>(mountObj);
    auto* base = arr ? static_cast<std::uint8_t*>(arr->GetData()) : nullptr;
    if (!base) return 0;
    std::size_t loadedCount = 0;
    const auto elemSize = softInner->GetElementSize();
    for (int32 i = 0; i < arr->Num(); ++i) {
        auto* softPtr = reinterpret_cast<UECustom::TSoftObjectPtr<UObject>*>(base + static_cast<std::size_t>(i) * elemSize);
        if (!softPtr) continue;
        const auto pkg = softPtr->Get().ObjectID.GetLongPackageFName().ToString();
        if (pkg.empty() || pkg == STR("None")) continue;
        const auto assetName = softPtr->Get().ObjectID.AssetPath.GetAssetName().ToString();
        std::string keyUtf8;
        if (!assetName.empty() && assetName != STR("None")) {
            const auto full = pkg + STR(".") + assetName;
            keyUtf8 = RC::to_string(full);
            if (ActiveRegistrationBatch && ActiveRegistrationBatch->PreloadedMaterials.contains(keyUtf8)) {
                ++loadedCount;
                continue;
            }
            if (UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, full.c_str(), false)) {
                if (ActiveRegistrationBatch) ActiveRegistrationBatch->PreloadedMaterials.insert(keyUtf8);
                ++loadedCount;
                continue;
            }
        }
        if (UECustom::UKismetSystemLibrary::LoadAsset_Blocking(*softPtr)) {
            if (ActiveRegistrationBatch && !keyUtf8.empty())
                ActiveRegistrationBatch->PreloadedMaterials.insert(std::move(keyUtf8));
            ++loadedCount;
        }
    }
    return loadedCount;
}

inline RC::Unreal::UObject* BuildCustomCameraProfile(const std::string& owner, const std::string& idForGenerated,
                                                     const PS::MountDefinitions::MountCameraSpec& spec,
                                                     RC::Unreal::UObject* mountObj,
                                                     std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* camClass = FindClass(TEXT("/Script/Dominion.CameraProfile"));
    if (!camClass) throw std::runtime_error("/Script/Dominion.CameraProfile class not found");

    // Inherit baseline values from the mount's current IdleCameraProfile if available.
    UObject* templateCam = nullptr;
    if (mountObj) {
        if (auto* idleProp = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(
                mountObj->GetClassPrivate(), TEXT("IdleCameraProfile")));
            idleProp && idleProp->GetElementSize() == sizeof(UECustom::TSoftObjectPtr<UObject>)) {
            if (const auto* softPtr = idleProp->ContainerPtrToValuePtr<UECustom::TSoftObjectPtr<UObject>>(mountObj)) {
                auto* loaded = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(*softPtr);
                if (loaded && loaded->IsA(camClass)) templateCam = loaded;
            }
        }
    }

    const auto fullPath = PS::ToWideSafe(PS::MountDefinitions::NewCameraProfilePath(owner, idForGenerated));
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, fullPath.c_str(), false)) {
        if (!createdObjects.contains(existing)) throw std::runtime_error("camera profile path already used by another object");
        return existing;
    }
    const auto dot = fullPath.rfind(TEXT('.'));
    auto* pkg = EnsureRootedPackage(fullPath.substr(0, dot), false);
    FStaticConstructObjectParameters params(camClass, pkg);
    params.Name = FName(fullPath.substr(dot + 1), FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    if (templateCam) params.Template = templateCam;
    auto* cam = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!cam || !cam->IsA(camClass)) throw std::runtime_error("CameraProfile could not be constructed");
    cam->SetRootSet();
    createdObjects.insert(cam);

    auto* type = cam->GetClassPrivate();
    const auto set = [&](const RC::StringType& field, const nlohmann::json& val) {
        PropertyHelper::CopyJsonValueToContainer(cam, CheckedField(type, field), val);
    };
    if (spec.TransitionSpeed) set(STR("TransitionSpeed"), static_cast<float>(*spec.TransitionSpeed));
    if (spec.ArmLength) {
        set(STR("bOverrideArmLength"), true);
        set(STR("ArmLength"), static_cast<float>(*spec.ArmLength));
    }
    if (spec.SocketOffset) {
        set(STR("bOverrideSocketOffset"), true);
        set(STR("SocketOffset"), nlohmann::json{
            {"X", (*spec.SocketOffset)[0]}, {"Y", (*spec.SocketOffset)[1]}, {"Z", (*spec.SocketOffset)[2]}
        });
    }
    if (spec.TargetOffset) {
        set(STR("bOverrideTargetOffset"), true);
        set(STR("TargetOffset"), nlohmann::json{
            {"X", (*spec.TargetOffset)[0]}, {"Y", (*spec.TargetOffset)[1]}, {"Z", (*spec.TargetOffset)[2]}
        });
    }
    return cam;
}

inline RC::Unreal::UObject* BuildSilentMountFXData(const std::string& owner, const std::string& idForGenerated,
                                                   std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* fxClass = FindClass(TEXT("/Script/Dominion.PlayerMountFXData"));
    if (!fxClass) throw std::runtime_error("/Script/Dominion.PlayerMountFXData class not found");
    const auto fullPath = PS::ToWideSafe(PS::MountDefinitions::NewSilentFXPath(owner, idForGenerated));
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, fullPath.c_str(), false)) {
        if (!createdObjects.contains(existing)) throw std::runtime_error("silent FXData path already used by another object");
        return existing;
    }
    const auto dot = fullPath.rfind(TEXT('.'));
    auto* pkg = EnsureRootedPackage(fullPath.substr(0, dot), false);
    FStaticConstructObjectParameters params(fxClass, pkg);
    params.Name = FName(fullPath.substr(dot + 1), FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
    auto* fx = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!fx || !fx->IsA(fxClass)) throw std::runtime_error("Silent PlayerMountFXData could not be constructed");
    fx->SetRootSet();
    createdObjects.insert(fx);
    return fx;
}

inline void ApplyMountOverrides(RC::Unreal::UObject* mountObj, const std::string& owner,
                                const std::string& idForGenerated,
                                const PS::MountDefinitions::MountOverrides& cfg,
                                std::set<RC::Unreal::UObject*>& createdObjects,
                                bool preloadMaterials = true) {
    using namespace RC::Unreal;
    if (!mountObj) throw std::runtime_error("null MountDataAsset");
    auto* type = mountObj->GetClassPrivate();
    const auto set = [&](const RC::StringType& name, const nlohmann::json& value) {
        PropertyHelper::CopyJsonValueToContainer(mountObj, CheckedField(type, name), value);
    };
    const auto writeText = [&](const RC::StringType& name, const std::string& value) {
        auto* prop = CastField<FTextProperty>(CheckedField(type, name));
        if (!prop) throw std::runtime_error("MountDataAsset." + RC::to_string(name) + " is no longer text");
        VendorCategoryText::Write(mountObj, prop, value);
    };

    if (cfg.Name) writeText(STR("DisplayName"), *cfg.Name);
    if (cfg.Description) writeText(STR("Description"), *cfg.Description);
    if (cfg.Icon) {
        (void)ResolveAssetBlocking(*cfg.Icon);
        set(STR("MountIcon"), *cfg.Icon);
    }
    if (cfg.MountType) set(STR("MountType"), nlohmann::json{{"TagName", *cfg.MountType}});
    if (cfg.MountedTag) set(STR("MountedTag"), nlohmann::json{{"TagName", *cfg.MountedTag}});
    if (cfg.MountedTags) {
        if (auto* tagsStructProp = CastField<FStructProperty>(CheckedField(type, STR("MountedTags")));
            tagsStructProp && tagsStructProp->GetStruct()) {
            void* containerPtr = tagsStructProp->ContainerPtrToValuePtr<void>(mountObj);
            if (auto* parentTagsProp = tagsStructProp->GetStruct()->GetPropertyByNameInChain(TEXT("ParentTags"))) {
                parentTagsProp->ClearValue(parentTagsProp->ContainerPtrToValuePtr<void>(containerPtr));
            }
        }
        set(STR("MountedTags"), *cfg.MountedTags);
    }
    if (cfg.CarryWeight) set(STR("CarryWeight"), static_cast<float>(*cfg.CarryWeight));
    if (cfg.SkeletalMesh) {
        if (!ResolveAssetBlocking(*cfg.SkeletalMesh))
            PS::Log<RC::LogLevel::Warning>(STR("[MOUNTS] SkeletalMesh '{}' did not preload cleanly; soft reference written as declared.\n"),
                PS::ToWideSafe(*cfg.SkeletalMesh));
        set(STR("SkeletalMesh"), *cfg.SkeletalMesh);
    }
    if (cfg.AnimBP) {
        if (!ResolveClassBlocking(*cfg.AnimBP))
            PS::Log<RC::LogLevel::Warning>(STR("[MOUNTS] AnimBP '{}' did not preload cleanly; soft class reference written as declared.\n"),
                PS::ToWideSafe(*cfg.AnimBP));
        set(STR("AnimBP"), *cfg.AnimBP);
    }
    if (cfg.MaterialOverrides) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& matPath : *cfg.MaterialOverrides) {
            if (!matPath.empty()) (void)ResolveAssetBlocking(matPath);
            arr.push_back(matPath);
        }
        set(STR("MaterialOverrides"), arr);
    }
    if (cfg.AttachSocketName) set(STR("AttachSocketName"), *cfg.AttachSocketName);
    if (cfg.AttachImmediately) set(STR("bAttachImmediately"), *cfg.AttachImmediately);
    if (cfg.MountedBlendSpace) { (void)ResolveAssetBlocking(*cfg.MountedBlendSpace); set(STR("MountedBlendSpace"), *cfg.MountedBlendSpace); }
    if (cfg.MountingSequence) { (void)ResolveAssetBlocking(*cfg.MountingSequence); set(STR("MountingSequence"), *cfg.MountingSequence); }
    if (cfg.MountingMontage) { (void)ResolveAssetBlocking(*cfg.MountingMontage); set(STR("MountingMontage"), *cfg.MountingMontage); }
    if (cfg.UnmountingSequence) { (void)ResolveAssetBlocking(*cfg.UnmountingSequence); set(STR("UnmountingSequence"), *cfg.UnmountingSequence); }
    if (cfg.DismountMontage) { (void)ResolveAssetBlocking(*cfg.DismountMontage); set(STR("DismountMontage"), *cfg.DismountMontage); }

    if (cfg.Camera) {
        auto* camObj = BuildCustomCameraProfile(owner, idForGenerated, *cfg.Camera, mountObj, createdObjects);
        const auto camPath = RC::to_string(camObj->GetPathName());
        if (!cfg.IdleCameraProfile) set(STR("IdleCameraProfile"), camPath);
        if (!cfg.WalkingCameraProfile) set(STR("WalkingCameraProfile"), camPath);
        if (!cfg.SprintingCameraProfile) set(STR("SprintingCameraProfile"), camPath);
    }
    if (cfg.IdleCameraProfile) { (void)ResolveAssetBlocking(*cfg.IdleCameraProfile); set(STR("IdleCameraProfile"), *cfg.IdleCameraProfile); }
    if (cfg.WalkingCameraProfile) { (void)ResolveAssetBlocking(*cfg.WalkingCameraProfile); set(STR("WalkingCameraProfile"), *cfg.WalkingCameraProfile); }
    if (cfg.SprintingCameraProfile) { (void)ResolveAssetBlocking(*cfg.SprintingCameraProfile); set(STR("SprintingCameraProfile"), *cfg.SprintingCameraProfile); }

    if (cfg.SilentFX) {
        auto* silentFx = BuildSilentMountFXData(owner, idForGenerated, createdObjects);
        set(STR("FXData"), RC::to_string(silentFx->GetPathName()));
    } else if (cfg.FXData) {
        (void)ResolveAssetBlocking(*cfg.FXData);
        set(STR("FXData"), *cfg.FXData);
    }
    if (cfg.AudioMountTag) set(STR("AudioMountTag"), nlohmann::json{{"TagName", *cfg.AudioMountTag}});

    if (cfg.UseCustomCollision) set(STR("bUseCustomCollisionParams"), *cfg.UseCustomCollision);
    if (cfg.CapsuleRadius) {
        if (!cfg.UseCustomCollision) set(STR("bUseCustomCollisionParams"), true);
        set(STR("CollisionCapsuleRadius"), static_cast<float>(*cfg.CapsuleRadius));
    }
    if (cfg.CapsuleHalfHeight) {
        if (!cfg.UseCustomCollision) set(STR("bUseCustomCollisionParams"), true);
        set(STR("CollisionCapsuleHalfHeight"), static_cast<float>(*cfg.CapsuleHalfHeight));
    }
    if (cfg.JumpZVelocity) set(STR("JumpZVelocity"), static_cast<float>(*cfg.JumpZVelocity));
    if (cfg.GroundFriction) {
        set(STR("bOverrideGroundFriction"), true);
        set(STR("GroundFriction"), static_cast<float>(*cfg.GroundFriction));
    }
    if (cfg.RotationRate) {
        set(STR("bOverrideRotationRate"), true);
        set(STR("RotationRate"), nlohmann::json{
            {"Pitch", (*cfg.RotationRate)[0]}, {"Yaw", (*cfg.RotationRate)[1]}, {"Roll", (*cfg.RotationRate)[2]}
        });
    }
    if (cfg.GravityScale) set(STR("GravityScale"), static_cast<float>(*cfg.GravityScale));
    if (cfg.MaxAccelerationScale) set(STR("MaxAccelerationScale"), static_cast<float>(*cfg.MaxAccelerationScale));
    if (cfg.AirControlScale) set(STR("AirControlScale"), static_cast<float>(*cfg.AirControlScale));
    if (cfg.BrakingDecelerationScale) set(STR("BrakingDecelerationScale"), static_cast<float>(*cfg.BrakingDecelerationScale));
    if (cfg.CanWalkOnWater) set(STR("bCanWalkOnWater"), *cfg.CanWalkOnWater);
    if (cfg.WalkingToFallingMaintainsZ) set(STR("bWalkingToFallingMaintainsZ"), *cfg.WalkingToFallingMaintainsZ);
    if (cfg.ScorchExposureScale) set(STR("MountedScorchExposureRatioScale"), static_cast<float>(*cfg.ScorchExposureScale));

    if (cfg.AppliedEffects) {
        nlohmann::json effArr = nlohmann::json::array();
        for (const auto& effPath : *cfg.AppliedEffects) {
            (void)ResolveClassBlocking(effPath);
            effArr.push_back(effPath);
        }
        set(STR("AppliedEffects"), effArr);
    }

    if (cfg.Properties.is_object() && !cfg.Properties.empty()) {
        for (const auto& [propName, propVal] : cfg.Properties.items()) {
            if (propName == "$Comment") continue;
            PropertyHelper::CopyJsonValueToContainer(mountObj, CheckedField(type, PS::ToWideSafe(propName)), propVal);
        }
    }

    if (preloadMaterials) {
        (void)PreloadMountMaterials(mountObj);
    }
}

inline RC::Unreal::UObject* BindOrBuildUnlockerItem(RC::Unreal::UObject* mountObj,
                                                    const PS::MountDefinitions::MountUnlockerItemSpec& spec,
                                                    std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* unlockerClass = FindClass(TEXT("/Script/Dominion.ConsumableMountUnlocker"));
    auto* mountBaseClass = FindClass(TEXT("/Script/Dominion.MountDataAsset"));
    if (!unlockerClass || !mountBaseClass)
        throw std::runtime_error("ConsumableMountUnlocker or MountDataAsset class not found");

    if (!spec.BuildGenerated) {
        auto* itemObj = ResolveAssetBlocking(spec.CookedItemPath);
        if (!itemObj || !itemObj->IsA(unlockerClass))
            throw std::runtime_error("Cooked UnlockerItem '" + spec.CookedItemPath + "' is not a loaded ConsumableMountUnlocker");
        itemObj->SetRootSet();
        WriteObjectPointer(itemObj, itemObj->GetClassPrivate(), STR("MountToUnlock"), mountObj, mountBaseClass);
        return itemObj;
    }

    const auto fullPath = PS::ToWideSafe(spec.GeneratedPath);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, fullPath.c_str(), false)) {
        if (!createdObjects.contains(existing))
            throw std::runtime_error("generated UnlockerItem path '" + spec.GeneratedPath + "' is already used by another object");
        WriteObjectPointer(existing, existing->GetClassPrivate(), STR("MountToUnlock"), mountObj, mountBaseClass);
        return existing;
    }

    UObject* templateObj = ResolveAssetBlocking(spec.Template);
    if (templateObj && !templateObj->IsA(unlockerClass)) templateObj = nullptr;

    const auto dot = fullPath.rfind(TEXT('.'));
    auto* pkg = EnsureRootedPackage(fullPath.substr(0, dot), true);
    FStaticConstructObjectParameters params(unlockerClass, pkg);
    params.Name = FName(fullPath.substr(dot + 1), FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional | RF_WasLoaded | RF_LoadCompleted);
    if (templateObj) params.Template = templateObj;
    auto* item = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!item || !item->IsA(unlockerClass))
        throw std::runtime_error("ConsumableMountUnlocker '" + spec.GeneratedPath + "' could not be constructed");
    item->SetRootSet();
    createdObjects.insert(item);

    auto* type = item->GetClassPrivate();
    const auto set = [&](const RC::StringType& field, const nlohmann::json& val) {
        PropertyHelper::CopyJsonValueToContainer(item, CheckedField(type, field), val);
    };
    const auto writeText = [&](const RC::StringType& field, const std::string& val) {
        if (auto* prop = CastField<FTextProperty>(PropertyHelper::GetPropertyByName(type, field.c_str()));
            prop && ReflectedContract::Fits(prop, type->GetPropertiesSize())) {
            VendorCategoryText::Write(item, prop, val);
        }
    };

    PS::RegistryProvenance::AnnounceRuneSchemaItem(spec.PersistenceID);
    set(STR("PersistenceID"), spec.PersistenceID);
    set(STR("InternalName"), spec.InternalName);
    WriteObjectPointer(item, type, STR("MountToUnlock"), mountObj, mountBaseClass);
    set(STR("CannotUseReasonTag"), nlohmann::json{{"TagName", "UI.ConsumeItem.AlreadyUnlocked"}});
    set(STR("Category"), nlohmann::json{{"TagName", "ItemFilter.Type.Consumable"}});
    set(STR("MaxStackSize"), spec.MaxStackSize);
    writeText(STR("Name"), spec.Name);
    if (!spec.Description.empty()) writeText(STR("FlavourText"), spec.Description);
    if (!spec.Icon.empty()) {
        (void)ResolveAssetBlocking(spec.Icon);
        set(STR("Icon"), spec.Icon);
    }
    if (!spec.StaticMesh.empty()) {
        (void)ResolveAssetBlocking(spec.StaticMesh);
        set(STR("StaticMesh"), spec.StaticMesh);
    }
    if (!templateObj) {
        (void)ResolveAssetBlocking(PS::MountDefinitions::DefaultUnlockerCategoryIcon);
        set(STR("CategoryClassIcon"), PS::MountDefinitions::DefaultUnlockerCategoryIcon);
    }
    return item;
}

struct NativePrimaryAssetId {
    RC::Unreal::FName PrimaryAssetType;
    RC::Unreal::FName PrimaryAssetName;
};
static_assert(sizeof(NativePrimaryAssetId) == 16, "FPrimaryAssetId must match UE 5.6 16-byte FName pair");

struct NativeAssetBundleData {
    RC::Unreal::TArray<std::uint8_t> Bundles;
};

inline bool IsAccessibleMemory(const void* ptr, std::size_t bytes, bool requireWritable = false) noexcept {
    if (!ptr || bytes == 0) return false;
    auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    if (addr < 0x10000) return false;
    const std::uintptr_t end = addr + bytes;
    if (end < addr) return false;

    constexpr DWORD kWritableMask =
        PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    constexpr DWORD kReadableMask = kWritableMask | PAGE_READONLY | PAGE_EXECUTE_READ;

    while (addr < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if ((mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) return false;
        const DWORD mask = requireWritable ? kWritableMask : kReadableMask;
        if ((mbi.Protect & mask) == 0) return false;
        const auto regionEnd = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= addr) return false;
        addr = regionEnd;
    }
    return true;
}

// Resolves FPrimaryAssetTypeData::Info (offset 0, reflected as /Script/Engine.PrimaryAssetTypeInfo)
// inside UAssetManager::AssetTypeMap for PrimaryAssetType "MountDataAsset" without hardcoded offsets.
// UE 5.6 UAssetManager::AddDynamicAsset requires TypeData.Info.bIsDynamicAsset == true during insertion
// when adding runtime/non-AssetRegistry primary assets to a config-scanned type.
inline void* FindMountPrimaryAssetTypeInfo(RC::Unreal::UObject* assetManager,
                                           const void* addDynamicAssetFnPtr,
                                           std::size_t expectedAssetCount,
                                           RC::Unreal::FBoolProperty*& outDynamicProp) noexcept {
    using namespace RC::Unreal;
    outDynamicProp = nullptr;
    if (!assetManager) return nullptr;

    auto* infoStruct = UECustom::UObjectGlobals::StaticFindObject<UScriptStruct*>(
        nullptr, nullptr, TEXT("/Script/Engine.PrimaryAssetTypeInfo"), false);
    auto* mountBaseClass = FindClass(TEXT("/Script/Dominion.MountDataAsset"));
    if (!infoStruct || !mountBaseClass) return nullptr;

    auto* typeNameProp = CastField<FNameProperty>(infoStruct->GetPropertyByNameInChain(TEXT("PrimaryAssetType")));
    auto* baseClassProp = CastField<FObjectPropertyBase>(infoStruct->GetPropertyByNameInChain(TEXT("AssetBaseClassLoaded")));
    auto* dynamicProp = CastField<FBoolProperty>(infoStruct->GetPropertyByNameInChain(TEXT("bIsDynamicAsset")));
    auto* numAssetsProp = CastField<FIntProperty>(infoStruct->GetPropertyByNameInChain(TEXT("NumberOfAssets")));
    if (!typeNameProp || !baseClassProp || !dynamicProp || !numAssetsProp) return nullptr;

    const FName mountTypeName(TEXT("MountDataAsset"), FNAME_Find);
    if (mountTypeName == FName(NAME_None)) return nullptr;
    const auto infoSize = static_cast<std::size_t>(std::max<int32>(infoStruct->GetPropertiesSize(), 0x88));

    std::vector<std::size_t> candidateOffsets;
    candidateOffsets.reserve(160);
    const auto pushCandidate = [&](std::size_t off) {
        if (off < 0x100 || off > 0xC00 || (off % 8) != 0) return;
        if (std::find(candidateOffsets.begin(), candidateOffsets.end(), off) == candidateOffsets.end())
            candidateOffsets.push_back(off);
    };

    // Extract `&this->AssetTypeMap` displacement directly from `UAssetManager::AddDynamicAsset` (`lea reg, [rcx/rdi/rbx + disp32]`).
    if (IsAccessibleMemory(addDynamicAssetFnPtr, 144, false)) {
        const auto* code = static_cast<const std::uint8_t*>(addDynamicAssetFnPtr);
        for (std::size_t i = 0; i + 7 <= 144; ++i) {
            if ((code[i] == 0x48 || code[i] == 0x4C) && code[i + 1] == 0x8D && (code[i + 2] & 0xC0) == 0x80) {
                const std::uint8_t rm = code[i + 2] & 0x07;
                if (rm == 1 || rm == 7 || rm == 3) {
                    std::int32_t disp = 0;
                    std::memcpy(&disp, code + i + 3, sizeof(disp));
                    if (disp >= 0x100 && disp <= 0xC00) pushCandidate(static_cast<std::size_t>(disp));
                }
            }
        }
    }

    const auto reflectedSize = static_cast<std::size_t>(std::max<int32>(
        assetManager->GetClassPrivate() ? assetManager->GetClassPrivate()->GetPropertiesSize() : 0, 0x380));
    const std::size_t scanLimit = std::min<std::size_t>(reflectedSize + 0x280, 0xA00);
    for (std::size_t off = 0x180; off + 0x50 <= scanLimit; off += 8) {
        pushCandidate(off);
    }

    const auto* mgrBytes = reinterpret_cast<const std::uint8_t*>(assetManager);
    for (const std::size_t off : candidateOffsets) {
        const auto* mapBase = mgrBytes + off;
        if (!IsAccessibleMemory(mapBase, 0x50, false)) continue;

        const void* dataPtr = nullptr;
        std::int32_t arrayNum = 0, arrayMax = 0;
        std::uint32_t inlineBits[4]{};
        const std::uint32_t* secondaryBits = nullptr;
        std::int32_t numBits = 0, maxBits = 0, numFree = 0;

        std::memcpy(&dataPtr, mapBase + 0x00, sizeof(dataPtr));
        std::memcpy(&arrayNum, mapBase + 0x08, sizeof(arrayNum));
        std::memcpy(&arrayMax, mapBase + 0x0C, sizeof(arrayMax));
        std::memcpy(inlineBits, mapBase + 0x10, sizeof(inlineBits));
        std::memcpy(&secondaryBits, mapBase + 0x20, sizeof(secondaryBits));
        std::memcpy(&numBits, mapBase + 0x28, sizeof(numBits));
        std::memcpy(&maxBits, mapBase + 0x2C, sizeof(maxBits));
        std::memcpy(&numFree, mapBase + 0x34, sizeof(numFree));

        if (!dataPtr || (reinterpret_cast<std::uintptr_t>(dataPtr) & 0x7) != 0) continue;
        if (arrayNum <= 0 || arrayNum > arrayMax || arrayMax > 4096) continue;
        if (numBits != arrayNum || maxBits < numBits || maxBits > 4096) continue;
        if (numFree < 0 || numFree >= arrayNum) continue;
        if (!IsAccessibleMemory(dataPtr, static_cast<std::size_t>(arrayNum) * 32, false)) continue;

        const std::uint32_t* bitsPtr = inlineBits;
        if (maxBits > 128) {
            const std::size_t wordBytes = static_cast<std::size_t>((numBits + 31) / 32) * sizeof(std::uint32_t);
            if (!IsAccessibleMemory(secondaryBits, wordBytes, false)) continue;
            bitsPtr = secondaryBits;
        }

        const auto* elems = static_cast<const std::uint8_t*>(dataPtr);
        for (std::int32_t i = 0; i < arrayNum; ++i) {
            if ((bitsPtr[i >> 5] & (1u << (i & 31))) == 0) continue;
            const auto* slot = elems + static_cast<std::size_t>(i) * 32;

            FName keyName{};
            void* typeDataPtr = nullptr;
            void* refCtrlPtr = nullptr;
            std::memcpy(&keyName, slot + 0x00, sizeof(keyName));
            if (keyName != mountTypeName) continue;
            std::memcpy(&typeDataPtr, slot + 0x08, sizeof(typeDataPtr));
            std::memcpy(&refCtrlPtr, slot + 0x10, sizeof(refCtrlPtr));

            if (!typeDataPtr || !refCtrlPtr || (reinterpret_cast<std::uintptr_t>(typeDataPtr) & 0x7) != 0) continue;
            if (!IsAccessibleMemory(typeDataPtr, infoSize, /*requireWritable=*/true)) continue;

            const FName infoType = typeNameProp->GetPropertyValue(
                typeNameProp->ContainerPtrToValuePtr<const void>(typeDataPtr));
            if (infoType != mountTypeName) continue;

            UObject* loadedBase = baseClassProp->GetObjectPropertyValue(
                baseClassProp->ContainerPtrToValuePtr<const void>(typeDataPtr));
            if (loadedBase != mountBaseClass) continue;

            const int32 trackedAssets = numAssetsProp->GetPropertyValue(
                numAssetsProp->ContainerPtrToValuePtr<const void>(typeDataPtr));
            if (trackedAssets < 0 || (expectedAssetCount > 0 && static_cast<std::size_t>(trackedAssets) != expectedAssetCount))
                continue;

            outDynamicProp = dynamicProp;
            return typeDataPtr;
        }
    }
    return nullptr;
}

struct ScopedDynamicAssetTypeUnlock {
    void* TypeInfoPtr = nullptr;
    RC::Unreal::FBoolProperty* DynamicProp = nullptr;
    bool PreviousValue = false;

    ScopedDynamicAssetTypeUnlock(void* typeInfoPtr, RC::Unreal::FBoolProperty* dynamicProp) noexcept
        : TypeInfoPtr(typeInfoPtr), DynamicProp(dynamicProp) {
        if (TypeInfoPtr && DynamicProp) {
            PreviousValue = DynamicProp->GetPropertyValueInContainer(TypeInfoPtr);
            if (!PreviousValue) DynamicProp->SetPropertyValueInContainer(TypeInfoPtr, true);
        }
    }
    ~ScopedDynamicAssetTypeUnlock() noexcept {
        if (TypeInfoPtr && DynamicProp && !PreviousValue) {
            DynamicProp->SetPropertyValueInContainer(TypeInfoPtr, PreviousValue);
        }
    }
    ScopedDynamicAssetTypeUnlock(const ScopedDynamicAssetTypeUnlock&) = delete;
    ScopedDynamicAssetTypeUnlock& operator=(const ScopedDynamicAssetTypeUnlock&) = delete;
};

} // namespace Detail

// Queries UAssetManager via KismetSystemLibrary::GetPrimaryAssetIdList("MountDataAsset") and returns
// every currently registered "MountDataAsset:<AssetName>" identifier.
inline std::unordered_set<std::string> QueryRegisteredMountPrimaryAssetIds() {
    using namespace RC::Unreal;
    std::unordered_set<std::string> ids;
    auto* ksl = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
        nullptr, nullptr, TEXT("/Script/Engine.Default__KismetSystemLibrary"), false);
    auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
        nullptr, nullptr, TEXT("/Script/Engine.KismetSystemLibrary:GetPrimaryAssetIdList"), false);
    if (!ksl || !fn) return ids;

    auto* inProp = CastField<FStructProperty>(fn->FindProperty(FName(TEXT("PrimaryAssetType"), FNAME_Find)));
    auto* outProp = CastField<FArrayProperty>(fn->FindProperty(FName(TEXT("OutPrimaryAssetIdList"), FNAME_Find)));
    auto* outStructProp = outProp ? CastField<FStructProperty>(outProp->GetInner()) : nullptr;
    auto* outStruct = outStructProp ? outStructProp->GetStruct().Get() : nullptr;
    auto* inStruct = inProp ? inProp->GetStruct().Get() : nullptr;
    if (!inProp || !outProp || !inStruct || !outStruct) return ids;

    auto* inTypeNameProp = CastField<FNameProperty>(PropertyHelper::GetPropertyByName(inStruct, TEXT("Name")));
    auto* outAssetNameProp = CastField<FNameProperty>(PropertyHelper::GetPropertyByName(outStruct, TEXT("PrimaryAssetName")));
    if (!inTypeNameProp || !outAssetNameProp) return ids;

    const auto parmsSize = static_cast<std::size_t>(std::max<int32>(fn->GetParmsSize(), 64));
    std::vector<std::uint8_t> parms(parmsSize, 0);
    for (auto* p : TFieldRange<FProperty>(fn, EFieldIterationFlags::IncludeDeprecated))
        p->InitializeValue_InContainer(parms.data());

    try {
        void* inStructPtr = inProp->ContainerPtrToValuePtr<void>(parms.data());
        inTypeNameProp->SetPropertyValue(inTypeNameProp->ContainerPtrToValuePtr<void>(inStructPtr), FName(TEXT("MountDataAsset"), FNAME_Find));
        ksl->ProcessEvent(fn, parms.data());

        auto* outArray = outProp->ContainerPtrToValuePtr<FScriptArray>(parms.data());
        const auto elemSize = outStructProp->GetElementSize();
        const auto* base = outArray ? static_cast<const std::uint8_t*>(outArray->GetData()) : nullptr;
        if (base && elemSize > 0) {
            for (int32 i = 0; i < outArray->Num(); ++i) {
                const void* elemPtr = base + static_cast<std::size_t>(i) * elemSize;
                const FName assetName = outAssetNameProp->GetPropertyValue(outAssetNameProp->ContainerPtrToValuePtr<const void>(elemPtr));
                if (assetName != FName(NAME_None)) {
                    ids.insert("MountDataAsset:" + RC::to_string(assetName.ToString()));
                }
            }
        }
    } catch (...) {}

    for (auto* p : TFieldRange<FProperty>(fn, EFieldIterationFlags::IncludeDeprecated))
        p->DestroyValue_InContainer(parms.data());
    return ids;
}

struct ScopedRegistrationBatch {
    Detail::RegistrationBatchState State;
    Detail::RegistrationBatchState* Previous = nullptr;

    ScopedRegistrationBatch() noexcept : Previous(Detail::ActiveRegistrationBatch) {
        Detail::ActiveRegistrationBatch = &State;
    }
    ~ScopedRegistrationBatch() noexcept {
        if (State.DynamicUnlocked && State.TypeInfoPtr && State.DynamicProp && !State.DynamicPrevValue) {
            State.DynamicProp->SetPropertyValueInContainer(State.TypeInfoPtr, State.DynamicPrevValue);
        }
        Detail::ActiveRegistrationBatch = Previous;
    }
    ScopedRegistrationBatch(const ScopedRegistrationBatch&) = delete;
    ScopedRegistrationBatch& operator=(const ScopedRegistrationBatch&) = delete;
};

// Dynamically registers a live UMountDataAsset into UAssetManager via inherited UObject vtable slot 92
// (UAssetManager::AddDynamicAsset, verified identical on UAssetManager and UDominionAssetManager on UE 5.6)
// and verifies readback via KismetSystemLibrary::GetPrimaryAssetIdList("MountDataAsset").
inline bool RegisterMountWithAssetManager(RC::Unreal::UObject* mountObj, const std::string& fullObjectPath,
                                          std::string* outProblem = nullptr) {
    using namespace RC::Unreal;
    if (!mountObj) {
        if (outProblem) *outProblem = "null MountDataAsset";
        return false;
    }
    const std::string assetNameStr = RC::to_string(mountObj->GetName());
    const std::string primaryIdStr = "MountDataAsset:" + assetNameStr;
    auto* batch = Detail::ActiveRegistrationBatch;

    std::unordered_set<std::string> localIds;
    if (batch) {
        if (!batch->RegisteredIdsLoaded) {
            batch->RegisteredIds = QueryRegisteredMountPrimaryAssetIds();
            batch->RegisteredIdsLoaded = true;
        }
    } else {
        localIds = QueryRegisteredMountPrimaryAssetIds();
    }
    auto& existingIds = batch ? batch->RegisteredIds : localIds;
    if (existingIds.contains(primaryIdStr)) {
        const auto wantedPathFolded = PS::CookedPakRegistryManifest::Detail::Fold(fullObjectPath);
        const auto wantedNameFolded = PS::CookedPakRegistryManifest::Detail::Fold(assetNameStr);
        if (batch) {
            if (!batch->LoadedMountsIndexed) {
                batch->LoadedMountsIndexed = true;
                if (auto* mountBaseClass = Detail::FindClass(TEXT("/Script/Dominion.MountDataAsset"))) {
                    TArray<UObject*> loadedMounts;
                    UECustom::UObjectGlobals::GetObjectsOfClass(mountBaseClass, loadedMounts, true);
                    for (auto* other : loadedMounts) {
                        if (!Detail::Usable(other)) continue;
                        if (other->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject))) continue;
                        batch->LoadedMountPathsByFoldedName.try_emplace(
                            PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(other->GetName())),
                            RC::to_string(other->GetPathName()));
                    }
                }
            }
            if (const auto it = batch->LoadedMountPathsByFoldedName.find(wantedNameFolded);
                it != batch->LoadedMountPathsByFoldedName.end()
                && PS::CookedPakRegistryManifest::Detail::Fold(it->second) != wantedPathFolded) {
                if (outProblem) {
                    *outProblem = "PrimaryAssetId '" + primaryIdStr + "' is already registered by '" + it->second + "'";
                }
                return false;
            }
            batch->LoadedMountPathsByFoldedName.try_emplace(wantedNameFolded, fullObjectPath);
            return true;
        }
        if (auto* mountBaseClass = Detail::FindClass(TEXT("/Script/Dominion.MountDataAsset"))) {
            TArray<UObject*> loadedMounts;
            UECustom::UObjectGlobals::GetObjectsOfClass(mountBaseClass, loadedMounts, true);
            for (auto* other : loadedMounts) {
                if (!Detail::Usable(other) || other == mountObj) continue;
                if (other->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject))) continue;
                if (PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(other->GetName())) == wantedNameFolded) {
                    const auto otherPath = RC::to_string(other->GetPathName());
                    if (PS::CookedPakRegistryManifest::Detail::Fold(otherPath) != wantedPathFolded) {
                        if (outProblem) {
                            *outProblem = "PrimaryAssetId '" + primaryIdStr + "' is already registered by '" + otherPath + "'";
                        }
                        return false;
                    }
                }
            }
        }
        return true;
    }

    using AddDynamicAssetFn = bool (*)(
        UObject* This,
        const Detail::NativePrimaryAssetId* Id,
        const UECustom::FSoftObjectPath* AssetPath,
        const Detail::NativeAssetBundleData* Bundles);

    UObject* assetManager = nullptr;
    void* addDynamicFnPtr = nullptr;
    void* typeInfoPtr = nullptr;
    FBoolProperty* dynamicProp = nullptr;

    if (batch && batch->AssetManagerResolved) {
        assetManager = batch->AssetManager;
        addDynamicFnPtr = batch->AddDynamicAssetFnPtr;
        typeInfoPtr = batch->TypeInfoPtr;
        dynamicProp = batch->DynamicProp;
    } else {
        auto* engineClass = Detail::FindClass(TEXT("/Script/Engine.Engine"));
        auto* assetMgrClass = Detail::FindClass(TEXT("/Script/Engine.AssetManager"));
        if (!engineClass || !assetMgrClass) {
            if (outProblem) *outProblem = "Engine or AssetManager class unavailable";
            return false;
        }

        UObject* liveEngine = nullptr;
        for (auto* eng : DragonWilds::BootClassSnapshot::Objects(engineClass)) {
            if (Detail::Usable(eng)) { liveEngine = eng; break; }
        }
        if (!liveEngine) {
            if (outProblem) *outProblem = "live GEngine instance unavailable";
            return false;
        }

        auto* mgrProp = CastField<FObjectPropertyBase>(
            PropertyHelper::GetPropertyByName(liveEngine->GetClassPrivate(), TEXT("AssetManager")));
        assetManager = mgrProp
            ? mgrProp->GetObjectPropertyValue(mgrProp->ContainerPtrToValuePtr<void>(liveEngine))
            : nullptr;
        if (!Detail::Usable(assetManager) || !assetManager->IsA(assetMgrClass)) {
            if (outProblem) *outProblem = "GEngine.AssetManager is unavailable";
            return false;
        }

        auto* baseCdo = assetMgrClass->GetClassDefaultObject().Get();
        auto* derivedCdo = assetManager->GetClassPrivate()->GetClassDefaultObject().Get();
        if (!baseCdo || !derivedCdo) {
            if (outProblem) *outProblem = "AssetManager CDO unavailable";
            return false;
        }

        // UAssetManager::AddDynamicAsset is virtual slot 92 on UE 5.6 (verified in Shipping PE for both
        // UAssetManager and UDominionAssetManager). Require exact vtable slot inheritance before calling.
        constexpr std::size_t kAddDynamicAssetVTableIndex = 92;
        void** baseVTable = *reinterpret_cast<void***>(baseCdo);
        void** derivedVTable = *reinterpret_cast<void***>(derivedCdo);
        void** liveVTable = *reinterpret_cast<void***>(assetManager);
        if (!baseVTable || !derivedVTable || !liveVTable
            || !baseVTable[kAddDynamicAssetVTableIndex]
            || baseVTable[kAddDynamicAssetVTableIndex] != derivedVTable[kAddDynamicAssetVTableIndex]
            || liveVTable[kAddDynamicAssetVTableIndex] != derivedVTable[kAddDynamicAssetVTableIndex]) {
            if (outProblem) *outProblem = "AssetManager::AddDynamicAsset vtable contract changed";
            return false;
        }

        addDynamicFnPtr = liveVTable[kAddDynamicAssetVTableIndex];
        typeInfoPtr = Detail::FindMountPrimaryAssetTypeInfo(
            assetManager, addDynamicFnPtr, existingIds.size(), dynamicProp);

        if (batch) {
            batch->AssetManager = assetManager;
            batch->AddDynamicAssetFnPtr = addDynamicFnPtr;
            batch->TypeInfoPtr = typeInfoPtr;
            batch->DynamicProp = dynamicProp;
            batch->AssetManagerResolved = true;
            if (typeInfoPtr && dynamicProp) {
                batch->DynamicPrevValue = dynamicProp->GetPropertyValueInContainer(typeInfoPtr);
                if (!batch->DynamicPrevValue) {
                    dynamicProp->SetPropertyValueInContainer(typeInfoPtr, true);
                    batch->DynamicUnlocked = true;
                }
            }
        }
    }

    Detail::NativePrimaryAssetId nativeId{
        FName(TEXT("MountDataAsset"), FNAME_Add),
        FName(PS::ToWideSafe(assetNameStr).c_str(), FNAME_Add)
    };
    UECustom::FSoftObjectPath softPath(PS::ToWideSafe(fullObjectPath));
    Detail::NativeAssetBundleData emptyBundles{};

    auto fn = reinterpret_cast<AddDynamicAssetFn>(addDynamicFnPtr);
    bool added = false;
    if (batch) {
        added = fn(assetManager, &nativeId, &softPath, &emptyBundles);
    } else {
        Detail::ScopedDynamicAssetTypeUnlock unlockDynamic(typeInfoPtr, dynamicProp);
        added = fn(assetManager, &nativeId, &softPath, &emptyBundles);
    }

    // In batch mode, when AddDynamicAsset returned true with unlocked TypeInfoPtr, avoid
    // an O(N) GetPrimaryAssetIdList ProcessEvent round-trip per mount; verify only on
    // fallback or at the end of the batch.
    if (batch && added && typeInfoPtr) {
        batch->RegisteredIds.insert(primaryIdStr);
        batch->LoadedMountPathsByFoldedName.try_emplace(
            PS::CookedPakRegistryManifest::Detail::Fold(assetNameStr), fullObjectPath);
        return true;
    }

    const auto confirmed = QueryRegisteredMountPrimaryAssetIds();
    if (batch) batch->RegisteredIds = confirmed;
    if (!confirmed.contains(primaryIdStr)) {
        if (outProblem) {
            *outProblem = std::string("GetPrimaryAssetIdList('MountDataAsset') did not confirm registration of ")
                + primaryIdStr + " (AddDynamicAsset=" + (added ? "true" : "false")
                + ", TypeDataResolved=" + (typeInfoPtr ? "true" : "false") + ")";
        }
        return false;
    }
    if (batch) {
        batch->LoadedMountPathsByFoldedName.try_emplace(
            PS::CookedPakRegistryManifest::Detail::Fold(assetNameStr), fullObjectPath);
    }
    return true;
}

// Constructs a JSON-declared NewMount at /Game/RuneSchema/<Owner>/Mounts/DA_Mount_<Id>.DA_Mount_<Id>
// with RF_WasLoaded | RF_LoadCompleted so UDominionMountComponent replicates it stably by path.
inline RC::Unreal::UObject* BuildNewMount(const PS::MountDefinitions::NewMount& mount,
                                          std::set<RC::Unreal::UObject*>& createdObjects) {
    using namespace RC::Unreal;
    auto* mountBaseClass = Detail::FindClass(TEXT("/Script/Dominion.MountDataAsset"));
    if (!mountBaseClass) throw std::runtime_error("/Script/Dominion.MountDataAsset class not found");

    const auto wide = PS::ToWideSafe(mount.Path);
    if (auto* existing = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wide.c_str(), false)) {
        if (!createdObjects.contains(existing))
            throw std::runtime_error("path '" + mount.Path + "' is already used by another object");
        return existing;
    }

    auto* source = Detail::ResolveAssetBlocking(mount.Template);
    if (!Detail::Usable(source) || !source->IsA(mountBaseClass))
        throw std::runtime_error("Template '" + mount.Template + "' is not a loaded MountDataAsset");

    const auto dot = wide.rfind(TEXT('.'));
    if (dot == RC::StringType::npos) throw std::runtime_error("malformed mount path: " + mount.Path);
    auto* pkg = Detail::EnsureRootedPackage(wide.substr(0, dot), true);

    FStaticConstructObjectParameters params(source->GetClassPrivate(), pkg);
    params.Name = FName(wide.substr(dot + 1), FNAME_Add);
    params.SetFlags = static_cast<EObjectFlags>(
        RF_Public | RF_Standalone | RF_Transactional | RF_WasLoaded | RF_LoadCompleted);
    params.Template = source;
    auto* object = UObjectGlobals::StaticConstructObject<UObject*>(params);
    if (!object || !object->IsA(mountBaseClass) || object->GetOuterPrivate() != pkg)
        throw std::runtime_error("MountDataAsset '" + mount.Path + "' could not be constructed");
    object->SetRootSet();
    createdObjects.insert(object);

    std::set<UObject*> stagedObjects;
    stagedObjects.insert(object);
    try {
        // Clear RequiredUnlocks inherited from the template unless explicitly set via Properties.
        if (!mount.Config.Properties.contains("RequiredUnlocks")) {
            if (auto* reqProp = PropertyHelper::GetPropertyByName(object->GetClassPrivate(), TEXT("RequiredUnlocks"));
                reqProp && ReflectedContract::Fits(reqProp, object->GetClassPrivate()->GetPropertiesSize())) {
                reqProp->ClearValue(reqProp->ContainerPtrToValuePtr<void>(object));
            }
        }
        Detail::ApplyMountOverrides(object, mount.Owner, mount.Id, mount.Config, stagedObjects);
        std::string regProblem;
        if (!RegisterMountWithAssetManager(object, mount.Path, &regProblem))
            throw std::runtime_error("AssetManager registration failed: " + regProblem);
        if (mount.Config.UnlockerItem) {
            (void)Detail::BindOrBuildUnlockerItem(object, *mount.Config.UnlockerItem, stagedObjects);
        }
        createdObjects.insert(stagedObjects.begin(), stagedObjects.end());
    } catch (...) {
        for (auto* staged : stagedObjects) {
            createdObjects.erase(staged);
            if (Detail::Usable(staged) && staged->IsRootSet()) staged->ClearRootSet();
        }
        throw;
    }
    return object;
}

// Loads a cooked MountDataAsset, applies any optional overrides, preloads MaterialOverrides,
// ensures UAssetManager registration, and binds/builds any declared UnlockerItem.
inline RC::Unreal::UObject* EnrollCookedMount(const PS::MountDefinitions::CookedMount& mount,
                                              std::set<RC::Unreal::UObject*>& createdObjects,
                                              bool preloadMaterials = true) {
    using namespace RC::Unreal;
    auto* mountBaseClass = Detail::FindClass(TEXT("/Script/Dominion.MountDataAsset"));
    if (!mountBaseClass) throw std::runtime_error("/Script/Dominion.MountDataAsset class not found");

    auto* object = Detail::ResolveAssetBlocking(mount.Path);
    if (!Detail::Usable(object) || !object->IsA(mountBaseClass))
        throw std::runtime_error("Cooked MountDataAsset '" + mount.Path + "' could not be loaded");
    object->SetRootSet();

    const auto dot = mount.Path.rfind('.');
    std::string idToken = dot == std::string::npos ? "Mount" : mount.Path.substr(dot + 1);
    if (PS::CookedPakRegistryManifest::Detail::Fold(idToken).starts_with("da_mount_") && idToken.size() > 9)
        idToken = idToken.substr(9);

    std::set<UObject*> stagedObjects;
    try {
        Detail::ApplyMountOverrides(object, mount.Owner, idToken, mount.Config, stagedObjects, preloadMaterials);
        std::string regProblem;
        if (!RegisterMountWithAssetManager(object, mount.Path, &regProblem))
            throw std::runtime_error("AssetManager registration failed: " + regProblem);
        if (mount.Config.UnlockerItem) {
            (void)Detail::BindOrBuildUnlockerItem(object, *mount.Config.UnlockerItem, stagedObjects);
        }
        createdObjects.insert(stagedObjects.begin(), stagedObjects.end());
    } catch (...) {
        for (auto* staged : stagedObjects) {
            createdObjects.erase(staged);
            if (Detail::Usable(staged) && staged->IsRootSet()) staged->ClearRootSet();
        }
        throw;
    }
    return object;
}

// Non-destructively upserts declared custom MountListsData categories into WBP_SpellBookScreen_C CDO
// and/or a live USpellBookScreen widget instance without overriding WBP_SpellBookScreen.uasset.
inline std::size_t SyncSpellBookMountCategories(RC::Unreal::UObject* screenInstance = nullptr) {
    using namespace RC::Unreal;
    if (PS::Storefront::IsDedicatedServer()) return 0;
    const auto categories = PS::MountDefinitions::MountCategoryRegistry::Get().Snapshot();
    if (categories.empty()) return 0;

    auto* screenClass = Detail::FindClass(TEXT("/Script/Dominion.SpellBookScreen"));
    if (!screenClass) return 0;

    std::vector<UObject*> targets;
    if (screenInstance && screenInstance->IsA(screenClass)) {
        targets.push_back(screenInstance);
    } else {
        constexpr const TCHAR* kWbpCdoPath =
            TEXT("/Game/UI/InGameMenus/TopNavScreens/WBP_SpellBookScreen.Default__WBP_SpellBookScreen_C");
        if (auto* cdo = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, kWbpCdoPath, false)) {
            targets.push_back(cdo);
        } else if (auto* wbpCls = Detail::ResolveClassBlocking(
                "/Game/UI/InGameMenus/TopNavScreens/WBP_SpellBookScreen.WBP_SpellBookScreen_C")) {
            if (auto* loadedCdo = wbpCls->GetClassDefaultObject().Get()) targets.push_back(loadedCdo);
        }
        TArray<UObject*> liveScreens;
        UECustom::UObjectGlobals::GetObjectsOfClass(screenClass, liveScreens, true);
        for (auto* inst : liveScreens) {
            if (Detail::Usable(inst) && std::find(targets.begin(), targets.end(), inst) == targets.end())
                targets.push_back(inst);
        }
    }

    std::size_t upsertedTotal = 0;
    for (auto* target : targets) {
        if (!target) continue;
        auto* mapProp = CastField<FMapProperty>(
            PropertyHelper::GetPropertyByName(target->GetClassPrivate(), TEXT("MountListsData")));
        auto* keyStructProp = mapProp ? CastField<FStructProperty>(mapProp->GetKeyProp()) : nullptr;
        auto* valStructProp = mapProp ? CastField<FStructProperty>(mapProp->GetValueProp()) : nullptr;
        auto* valStruct = valStructProp ? valStructProp->GetStruct().Get() : nullptr;
        if (!mapProp || !keyStructProp || !valStructProp || !valStruct) continue;

        auto* headerProp = CastField<FTextProperty>(PropertyHelper::GetPropertyByName(valStruct, TEXT("HeaderText")));
        auto* defaultMountProp = PropertyHelper::GetPropertyByName(valStruct, TEXT("DefaultMount"));
        auto* lockedProp = PropertyHelper::GetPropertyByName(valStruct, TEXT("LockedMountVersion"));
        if (!headerProp || !defaultMountProp || !lockedProp) continue;

        void* mapData = mapProp->ContainerPtrToValuePtr<void>(target);
        UECustom::FScriptMapHelper helper(mapProp, mapData);
        bool addedOrUpdated = false;

        for (const auto& cat : categories) {
            UECustom::FManagedValue pair;
            helper.InitializePair(pair);
            PropertyHelper::CopyJsonValueToContainer(pair.GetData(), mapProp->GetKeyProp(),
                nlohmann::json{{"TagName", cat.Tag}});

            void* existingVal = helper.FindValue(pair.GetData());
            const std::string lockedPath = !cat.LockedIcon.empty()
                ? cat.LockedIcon
                : std::string(PS::MountDefinitions::DefaultLockedIcon);
            (void)Detail::ResolveAssetBlocking(lockedPath);
            if (!cat.DefaultMount.empty()) (void)Detail::ResolveAssetBlocking(cat.DefaultMount);

            const auto populateValue = [&](void* valContainer) {
                VendorCategoryText::Write(valContainer, headerProp, cat.HeaderText);
                if (!cat.DefaultMount.empty())
                    PropertyHelper::CopyJsonValueToContainer(valContainer, defaultMountProp, cat.DefaultMount);
                PropertyHelper::CopyJsonValueToContainer(valContainer, lockedProp, lockedPath);
            };

            if (existingVal) {
                populateValue(existingVal);
                addedOrUpdated = true;
            } else {
                void* valPtr = valStructProp->ContainerPtrToValuePtr<void>(pair.GetData());
                populateValue(valPtr);
                helper.Add(pair);
                addedOrUpdated = true;
                ++upsertedTotal;
            }
        }
        if (addedOrUpdated) {
            helper.Rehash();
        }
    }
    return upsertedTotal;
}

// Unlocks a UMountDataAsset for the given player character, controller, or owned component on server authority
// via UDominionPlayerCharacter::GetMountComponent -> UDominionMountComponent::SetMountUnlocked.
namespace Detail {
inline void ResolvePlayerCharacterAndController(RC::Unreal::UObject* subject,
                                                RC::Unreal::UObject*& outCharacter,
                                                RC::Unreal::UObject*& outController) {
    using namespace RC::Unreal;
    outCharacter = nullptr;
    outController = nullptr;
    if (!Usable(subject)) return;
    auto* charClass = FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    auto* ctrlClass = FindClass(TEXT("/Script/Engine.Controller"));
    for (UObject* cur = subject; Usable(cur); cur = cur->GetOuterPrivate()) {
        if (!outCharacter && charClass && cur->IsA(charClass)) {
            outCharacter = cur;
        }
        if (!outController && ctrlClass && cur->IsA(ctrlClass)) {
            outController = cur;
        }
        if (outCharacter && outController) break;
    }
    if (outCharacter && !outController) {
        if (auto* ctrl = ActorHelper::GetObjectRef(outCharacter, STR("Controller"));
            Usable(ctrl) && (!ctrlClass || ctrl->IsA(ctrlClass))) {
            outController = ctrl;
        }
    }
    if (outController && !outCharacter) {
        if (auto* pawn = ActorHelper::GetObjectRef(outController, STR("Pawn"));
            Usable(pawn) && (!charClass || pawn->IsA(charClass))) {
            outCharacter = pawn;
        }
    }
}
} // namespace Detail

inline bool UnlockMountForSubject(RC::Unreal::UObject* subject, const std::string& mountPath,
                                  PS::WeakObjectHandle* cachedMountHandle = nullptr) {
    using namespace RC::Unreal;
    if (!subject || mountPath.empty()) return false;
    auto* charClass = Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    auto* mountCompClass = Detail::FindClass(TEXT("/Script/Dominion.DominionMountComponent"));
    auto* mountDataClass = Detail::FindClass(TEXT("/Script/Dominion.MountDataAsset"));
    if (!charClass || !mountCompClass || !mountDataClass) return false;

    UObject* character = nullptr;
    UObject* controller = nullptr;
    Detail::ResolvePlayerCharacterAndController(subject, character, controller);
    (void)controller;
    if (!Detail::Usable(character) || !character->IsA(charClass)) return false;

    // Only unlock on server authority (Standalone, ListenServer, or DedicatedServer).
    ActorHelper::FunctionCall hasAuth(character, TEXT("/Script/Engine.Actor:HasAuthority"));
    hasAuth.Invoke();
    if (!hasAuth.Result<bool>()) return false;

    UObject* mountObj = cachedMountHandle ? cachedMountHandle->Get() : nullptr;
    if (!Detail::Usable(mountObj) || !mountObj->IsA(mountDataClass)) {
        mountObj = Detail::ResolveAssetBlocking(mountPath);
        if (!Detail::Usable(mountObj) || !mountObj->IsA(mountDataClass)) return false;
        if (cachedMountHandle) cachedMountHandle->Assign(mountObj);
    }

    ActorHelper::FunctionCall getComp(character, TEXT("/Script/Dominion.DominionPlayerCharacter:GetMountComponent"));
    getComp.Invoke();
    auto* mountComp = getComp.Result<UObject*>();
    if (!Detail::Usable(mountComp) || !mountComp->IsA(mountCompClass)) return false;

    namespace C=DragonWilds::ReflectedContract;
    const auto ownership=[&]()->std::optional<bool>{
        try{
            auto* query=mountComp->GetFunctionByNameInChain(TEXT("IsMountUnlocked"));C::Frame(query);
            auto* result=CastField<FBoolProperty>(query->GetReturnProperty());
            if(C::Count(query)!=2||!C::Output(result,query)||!query->HasAnyFunctionFlags(FUNC_Native)||query->HasAnyFunctionFlags(FUNC_Net))throw std::runtime_error("Mount ownership query changed");
            FObjectPropertyBase* input=nullptr;
            for(auto* field:TFieldRange<FProperty>(query,EFieldIterationFlags::IncludeDeprecated))if(C::Input(field,query))input=CastField<FObjectPropertyBase>(field);
            if(!input||input->GetElementSize()!=sizeof(UObject*)||!input->GetPropertyClass()||!mountObj->IsA(input->GetPropertyClass()))throw std::runtime_error("Mount ownership argument changed");
            ActorHelper::FunctionCall read(mountComp,query);read.Arg(input->GetName().c_str(),mountObj).Invoke();return read.Result<bool>();
        }catch(const std::exception& error){
            static bool reported=false;if(!reported){reported=true;PS::Log<RC::LogLevel::Warning>(STR("[MOUNTS][UNLOCK][INACTIVE] {}. Automatic grants wait for a verified ownership query; saved unlocks are unchanged.\n"),PS::ToWideSafe(error.what()));}
            return std::nullopt;
        }catch(...){return std::nullopt;}
    };
    return PS::MountUnlock::Ensure(ownership,[&]{
        auto* setter=mountComp->GetFunctionByNameInChain(TEXT("SetMountUnlocked"));C::Frame(setter);
        if(C::Count(setter)!=2||!setter->HasAnyFunctionFlags(FUNC_Native)||setter->HasAnyFunctionFlags(FUNC_Net))return false;
        FObjectPropertyBase* mount=nullptr;FBoolProperty* flag=nullptr;
        for(auto* field:TFieldRange<FProperty>(setter,EFieldIterationFlags::IncludeDeprecated))if(C::Input(field,setter)){
            if(auto* object=CastField<FObjectPropertyBase>(field))mount=object;
            else if(auto* boolean=CastField<FBoolProperty>(field))flag=boolean;
        }
        if(!mount||!flag||mount->GetElementSize()!=sizeof(UObject*)||!mount->GetPropertyClass()||!mountObj->IsA(mount->GetPropertyClass()))return false;
        ActorHelper::FunctionCall grant(mountComp,setter);grant.Arg(mount->GetName().c_str(),mountObj).Arg(flag->GetName().c_str(),true).Invoke();return true;
    });
}

namespace Detail {
struct PrewarmedPlayerComponent {
    PS::MountDefinitions::PlayerComponentSpec Spec;
    PS::WeakObjectHandle ClassHandle;
    bool CdoReplicates = false;
    bool Valid = false;
    bool Resolved = false;
};

inline std::vector<PrewarmedPlayerComponent>& PrewarmedPlayerComponentCache() {
    static std::vector<PrewarmedPlayerComponent> cache;
    return cache;
}

inline bool& PrewarmedPlayerComponentReady() {
    static bool ready = false;
    return ready;
}

inline void ClearPrewarmedPlayerComponents() {
    PrewarmedPlayerComponentCache().clear();
    PrewarmedPlayerComponentReady() = false;
}

inline bool PopulatePrewarmedEntry(PrewarmedPlayerComponent& entry,
                                   RC::Unreal::UClass* compBaseClass,
                                   bool allowBlockingLoad,
                                   std::set<RC::Unreal::UObject*>* ownedRoots) {
    using namespace RC::Unreal;
    if (!compBaseClass) return false;
    UClass* compClass = nullptr;
    if (allowBlockingLoad) {
        compClass = ResolveClassBlocking(entry.Spec.ClassPath);
        entry.Resolved = true;
    } else {
        const auto wide = PS::ToWideSafe(entry.Spec.ClassPath);
        compClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, wide.c_str(), false);
        if (!compClass) return false;
        entry.Resolved = true;
    }
    if (Usable(compClass) && compClass->IsChildOf(compBaseClass)
        && !compClass->HasAnyClassFlags(CLASS_Abstract)) {
        if (!compClass->IsRootSet()) {
            compClass->SetRootSet();
            if (ownedRoots) ownedRoots->insert(compClass);
        }
        bool cdoReplicates = false;
        if (auto* cdo = compClass->GetClassDefaultObject().Get()) {
            if (auto* repProp = CastField<FBoolProperty>(cdo->GetPropertyByNameInChain(TEXT("bReplicates")));
                repProp && repProp->GetArrayDim() == 1) {
                cdoReplicates = repProp->GetPropertyValueInContainer(cdo);
            }
        }
        entry.ClassHandle.Assign(compClass);
        entry.CdoReplicates = cdoReplicates;
        entry.Valid = true;
        return true;
    }
    entry.Valid = false;
    return false;
}
} // namespace Detail

// Captures role-eligible PlayerComponents without blocking GameInstanceInit on cold Blueprint loads.
// Already-resident component classes are cached and rooted immediately; unloaded ones stream via
// ScopedAsyncPrefetcher in the background and resolve lazily on first gameplay player attach.
inline std::size_t PrepareDeferredPlayerComponents(std::set<RC::Unreal::UObject*>& ownedRoots) {
    using namespace RC::Unreal;
    Detail::ClearPrewarmedPlayerComponents();
    const auto components = PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot();
    if (components.empty()) {
        Detail::PrewarmedPlayerComponentReady() = true;
        return 0;
    }

    auto* compBaseClass = Detail::FindClass(TEXT("/Script/Engine.ActorComponent"));
    if (!compBaseClass) return 0;

    const bool isDedicated = PS::Storefront::IsDedicatedServer();
    auto& cache = Detail::PrewarmedPlayerComponentCache();
    cache.reserve(components.size());
    std::size_t resident = 0;

    for (const auto& spec : components) {
        if (isDedicated && !spec.Server) continue;
        if (!isDedicated && !spec.Server && !spec.Client) continue;

        Detail::PrewarmedPlayerComponent entry;
        entry.Spec = spec;
        try {
            if (Detail::PopulatePrewarmedEntry(entry, compBaseClass, /*allowBlockingLoad=*/false, &ownedRoots)) {
                ++resident;
            }
        } catch (const std::exception& error) {
            PS::Log<RC::LogLevel::Warning>(
                STR("[MOUNTS][PLAYER-COMPONENT] owner='{}' component '{}' failed resident check: {}.\n"),
                PS::ToWideSafe(spec.Owner), PS::ToWideSafe(spec.ClassPath), PS::ToWideSafe(error.what()));
        }
        cache.push_back(std::move(entry));
    }

    Detail::PrewarmedPlayerComponentReady() = true;
    return resident;
}

// Pre-resolves and roots role-eligible PlayerComponents synchronously.
inline std::size_t PrewarmPlayerComponents(std::set<RC::Unreal::UObject*>& ownedRoots) {
    using namespace RC::Unreal;
    Detail::ClearPrewarmedPlayerComponents();
    const auto components = PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot();
    if (components.empty()) {
        Detail::PrewarmedPlayerComponentReady() = true;
        return 0;
    }

    auto* compBaseClass = Detail::FindClass(TEXT("/Script/Engine.ActorComponent"));
    if (!compBaseClass) return 0;

    const bool isDedicated = PS::Storefront::IsDedicatedServer();
    auto& cache = Detail::PrewarmedPlayerComponentCache();
    cache.reserve(components.size());
    std::size_t warmed = 0;

    for (const auto& spec : components) {
        if (isDedicated && !spec.Server) continue;
        if (!isDedicated && !spec.Server && !spec.Client) continue;

        Detail::PrewarmedPlayerComponent entry;
        entry.Spec = spec;
        try {
            if (Detail::PopulatePrewarmedEntry(entry, compBaseClass, /*allowBlockingLoad=*/true, &ownedRoots)) {
                ++warmed;
            }
        } catch (const std::exception& error) {
            PS::Log<RC::LogLevel::Warning>(
                STR("[MOUNTS][PLAYER-COMPONENT] owner='{}' component '{}' failed prewarm: {}.\n"),
                PS::ToWideSafe(spec.Owner), PS::ToWideSafe(spec.ClassPath), PS::ToWideSafe(error.what()));
        }
        cache.push_back(std::move(entry));
    }

    Detail::PrewarmedPlayerComponentReady() = true;
    return warmed;
}

// Attaches declared PlayerComponents to a live gameplay ADominionPlayerCharacter (replacing
// GameFeatureAction_AddComponents without requiring a GameFeatureData asset).
// Respects Client/Server role flags and avoids duplicate construction of server-replicated components on remote clients.
inline std::size_t AttachDeclaredComponentsToPlayer(
    RC::Unreal::AActor* actor,
    std::vector<PS::WeakObjectHandle>* attachedActors = nullptr) {
    using namespace RC::Unreal;
    if (!Detail::Usable(actor)) return 0;

    if (attachedActors) {
        std::erase_if(*attachedActors, [](const PS::WeakObjectHandle& h) { return !Detail::Usable(h.Get()); });
        for (const auto& h : *attachedActors) {
            if (h.Get() == actor) return 0;
        }
    }

    const bool useCache = Detail::PrewarmedPlayerComponentReady();
    auto& cached = Detail::PrewarmedPlayerComponentCache();
    std::vector<PS::MountDefinitions::PlayerComponentSpec> uncached;
    if (useCache) {
        if (cached.empty()) return 0;
    } else {
        uncached = PS::MountDefinitions::MountPlayerComponentRegistry::Get().Snapshot();
        if (uncached.empty()) return 0;
    }

    auto* playerClass = Detail::FindClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    auto* compBaseClass = Detail::FindClass(TEXT("/Script/Engine.ActorComponent"));
    if (!playerClass || !compBaseClass || !actor->IsA(playerClass)) return 0;

    auto* world = actor->GetWorld();
    if (!Detail::Usable(world)) return 0;
    const auto worldPath = RC::to_string(world->GetPathName());
    if (!PS::Network::IsGameplayRoleWorld(worldPath)) return 0;

    const bool isDedicated = PS::Storefront::IsDedicatedServer();
    ActorHelper::FunctionCall hasAuthCall(actor, TEXT("/Script/Engine.Actor:HasAuthority"));
    hasAuthCall.Invoke();
    const bool hasAuthority = hasAuthCall.Result<bool>();

    std::size_t attached = 0;
    const auto attachOne = [&](const PS::MountDefinitions::PlayerComponentSpec& spec,
                               UClass* prewarmedClass, bool prewarmedReplicates, bool hasPrewarmed) {
        try {
            if (isDedicated && !spec.Server) return;
            if (!isDedicated && hasAuthority && !spec.Server && !spec.Client) return;
            if (!isDedicated && !hasAuthority && !spec.Client) return;

            UClass* compClass = hasPrewarmed ? prewarmedClass : nullptr;
            bool cdoReplicates = prewarmedReplicates;
            if (!Detail::Usable(compClass)) {
                compClass = Detail::ResolveClassBlocking(spec.ClassPath);
                if (!Detail::Usable(compClass) || !compClass->IsChildOf(compBaseClass)
                    || compClass->HasAnyClassFlags(CLASS_Abstract))
                    return;
                cdoReplicates = false;
                if (auto* cdo = compClass->GetClassDefaultObject().Get()) {
                    if (auto* repProp = CastField<FBoolProperty>(cdo->GetPropertyByNameInChain(TEXT("bReplicates")));
                        repProp && repProp->GetArrayDim() == 1) {
                        cdoReplicates = repProp->GetPropertyValueInContainer(cdo);
                    }
                }
            }

            // On a remote multiplayer client (!hasAuthority), replicated server components arrive
            // via ActorChannel replication from the server; constructing a second local instance would conflict.
            if (!hasAuthority && cdoReplicates && spec.Server) return;

            const auto existing = actor->GetComponentsByClass(compClass);
            if (existing.Num() > 0) return;

            const FTransform transform{};
            const bool manual = true, deferred = true;
            ActorHelper::FunctionCall add(actor, TEXT("/Script/Engine.Actor:AddComponentByClass"));
            add.Arg(TEXT("Class"), compClass)
               .Arg(TEXT("bManualAttachment"), manual)
               .Arg(TEXT("RelativeTransform"), transform)
               .Arg(TEXT("bDeferredFinish"), deferred)
               .Invoke();
            auto* created = add.Result<UObject*>();
            if (!Detail::Usable(created) || !created->IsA(compClass) || created->GetOuterPrivate() != actor)
                return;
            created->SetFlags(RF_Transient);

            ActorHelper::FunctionCall finish(actor, TEXT("/Script/Engine.Actor:FinishAddComponent"));
            finish.Arg(TEXT("Component"), created)
                  .Arg(TEXT("bManualAttachment"), manual)
                  .Arg(TEXT("RelativeTransform"), transform)
                  .Invoke();
            ++attached;
            if (Detail::DetailLog()) {
                PS::ConsolidatedLog<RC::LogLevel::Normal>(
                    STR("[RuneSchema] [MOUNTS][PLAYER-COMPONENT] owner='{}' attached '{}' to '{}'.\n"),
                    PS::ToWideSafe(spec.Owner), PS::ToWideSafe(spec.ClassPath), actor->GetPathName());
            }
        } catch (const std::exception& error) {
            PS::Log<RC::LogLevel::Warning>(
                STR("[MOUNTS][PLAYER-COMPONENT] owner='{}' component '{}' could not attach: {}.\n"),
                PS::ToWideSafe(spec.Owner), PS::ToWideSafe(spec.ClassPath), PS::ToWideSafe(error.what()));
        }
    };

    if (useCache) {
        for (auto& entry : cached) {
            if (!entry.Resolved) {
                try {
                    (void)Detail::PopulatePrewarmedEntry(entry, compBaseClass, /*allowBlockingLoad=*/true, nullptr);
                } catch (const std::exception& error) {
                    entry.Resolved = true;
                    entry.Valid = false;
                    PS::Log<RC::LogLevel::Warning>(
                        STR("[MOUNTS][PLAYER-COMPONENT] owner='{}' component '{}' could not resolve: {}.\n"),
                        PS::ToWideSafe(entry.Spec.Owner), PS::ToWideSafe(entry.Spec.ClassPath), PS::ToWideSafe(error.what()));
                }
            }
            if (!entry.Valid) continue;
            auto* cls = static_cast<UClass*>(entry.ClassHandle.Get());
            attachOne(entry.Spec, cls, entry.CdoReplicates, Detail::Usable(cls));
        }
    } else {
        for (const auto& spec : uncached) {
            attachOne(spec, nullptr, false, false);
        }
    }

    if (attachedActors) {
        PS::WeakObjectHandle handle;
        handle.Assign(actor);
        if (handle.Get() == actor) attachedActors->push_back(handle);
    }
    return attached;
}

} // namespace DragonWilds::MountRuntime
