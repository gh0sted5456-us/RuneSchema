#include <algorithm>
#include "Core/HelpyCacheSources.h"
#include "Core/AutoReloadScope.h"
#include "Core/JsonDocument.h"
#include "../../../shared/SaveBackupStore.h"
#include "../../../shared/SaveWorldBackups.h"
#include "../../../shared/RSSavesWorldStore.h"
#include "Core/LoadProtectionNotice.h"
#include "SDK/WeakObjectHandle.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Core/PakDiscovery.h"
#include "Runtime/PakLoader.h"
#include "Runtime/GameplayTagsPak.h"
#include "Runtime/PluginHost.h"
#include "Core/NativePersistencePolicy.h"
#include "Core/ModIdentity.h"
#include "Core/ModManager.h"
#include "Core/ConfigFiles.h"
#include "Runtime/NetworkIdentityBootstrap.h"
#include "Runtime/ServerFilterStartup.h"
#include "Runtime/PlayerControlRecovery.h"
#include <array>
#include <atomic>
#include <cctype>
#include <fstream>
#include <format>
#include <filesystem>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/UObjectArray.hpp"
#include "Unreal/World.hpp"
#include "Unreal/UnrealInitializer.hpp"
#include "Unreal/AGameModeBase.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include <unordered_map>
#include <unordered_set>
#include <Windows.h>
#include <Unreal/FWorldContext.hpp>
#include "Unreal/Engine/UDataTable.hpp"
#include "Core/PersistenceDiagnosticLedger.h"
#include "SaveCleanupAttribution.h"
#include "Core/MountedModRegistryOwners.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/RegistryEnrollment.h"
#include "Unreal/Hooks.hpp"
#include "Utility/Config.h"
#include "Utility/ConfigStore.h"
#include "Utility/Logging.h"
#include "Utility/StartupTrace.h"
#include "Utility/StructuredDiagnosticB3D.h"
#include "Utility/InlineHook.h"
#include "Utility/NativeFunctionHook.h"
#include "Utility/ModFolderLayout.h"
#include "SDK/Helper/Memory.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/DragonWildsSignatures.h"
#include "SDK/StaticClassStorage.h"
#include "SDK/UnrealOffsets.h"
#include "Runtime/HostServices.h"
#include "Runtime/WorldBuildingSavePreflight.h"
#include "Runtime/WorldBuildingRegistryValidation.h"
#include "Runtime/PluginCatalog.h"
#include "Runtime/SisterContent.h"
#include "Runtime/Storefront.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include "Runtime/NativeHookPatterns.h"
#include "Runtime/WorldSpudLoadTarget.h"
#include "CookedWorldConfig.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "Loader/DragonWildsRawTableLoader.h"
#include "Loader/DragonWildsAssetModLoader.h"
#include "Loader/DragonWildsBlueprintModLoader.h"
#include "Loader/DragonWildsVendorLoader.h"
#include "Loader/DragonWildsDialogueLoader.h"
#include "Loader/DragonWildsNpcLoader.h"
#include "Loader/DragonWildsQuestLoader.h"
#include "Loader/DragonWildsEventLoader.h"
#include "Loader/DragonWildsEnumLoader.h"
#include "Loader/DragonWildsRegionLoader.h"
#include "Loader/DragonWildsRecipeModLoader.h"
#include "Loader/DragonWildsJournalModLoader.h"
#include "Loader/DragonWildsBuildingModLoader.h"
#include "Loader/DragonWildsCourseLoader.h"
#include "Loader/DragonWildsSpawnLoader.h"
#include "Loader/DragonWildsStringModLoader.h"
#include "Loader/DragonWildsEquipmentLoader.h"
#include "Loader/DragonWildsGameplayEffectLoader.h"
#include "Loader/DragonWildsNiagaraLoader.h"
#include "Loader/DragonWildsSkillLoader.h"
#include "Loader/DragonWildsSpellLoader.h"
#include "Loader/DragonWildsPrayerLoader.h"
#include "Loader/DragonWildsMountLoader.h"
#include "Loader/DragonWildsExtendedLoaders.h"
#include "Loader/DragonWildsRegistryLoader.h"
#include "Loader/DragonWildsMainLoader.h"
#include "Loader/ModLoadOrder.h"
#include "Loader/NativeAssetPrefetch.h"
#include "Loader/LoaderBootCache.h"
#include <optional>
#include "Misc/FileWatchWrapper.h"

using namespace RC;
using namespace RC::Unreal;

namespace fs = std::filesystem;

namespace {
    std::vector<PS::SisterContent::Root> SisterContentRoots;
    // Host=helpy plugins that opt in with "Content": true (Helpy/plugins/<Id>/runeschema).
    std::vector<PS::SisterContent::Root> PluginContentRoots;
    PS::CleanupNotice::WorldReceipt WorldCleanupReceipt;
    PS::WeakObjectHandle WorldCleanupReceiptWorld;
    // Bounded save-retry ticks. A slot is cleared when its callback removes itself.
    std::vector<std::shared_ptr<Hook::GlobalCallbackId>> WorldBuildingMenuRetryCallbacks;
    void StopWorldBuildingMenuRetries()
    {
        for (auto& slot : WorldBuildingMenuRetryCallbacks)
            if (slot && *slot != Hook::ERROR_ID) {
                Hook::UnregisterCallback(*slot);
                *slot = Hook::ERROR_ID;
            }
        WorldBuildingMenuRetryCallbacks.clear();
    }
    // Each world is handled independently. The complete live building registry
    // is required before an unresolved type can be removed from any save.
    std::unordered_set<std::string> ReadValidatedLiveBuildingIds(
        const std::vector<PS::WorldBuildingRegistryValidation::Expected>& expected)
    {
        auto* subsystemClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, TEXT("/Script/Dominion.BuildingPieceSubsystem"));
        if (!subsystemClass) throw std::runtime_error("building subsystem class is unavailable");
        TArray<UObject*> candidates;
        UECustom::UObjectGlobals::GetObjectsOfClass(subsystemClass, candidates, true);
        UObject* subsystem = nullptr;
        for (auto* candidate : candidates) {
            if (!candidate || candidate->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed
                | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization))) continue;
            if (subsystem) throw std::runtime_error("ambiguous live building subsystems");
            subsystem = candidate;
        }
        if (!subsystem) throw std::runtime_error("live building subsystem is unavailable");
        auto* cls = subsystem->GetClassPrivate();
        auto* mapProperty = cls ? CastField<FMapProperty>(
            DragonWilds::PropertyHelper::GetPropertyByName(
                cls, TEXT("PersistenceIDToDataMap"))) : nullptr;
        auto* arrayProperty = cls ? CastField<FArrayProperty>(
            DragonWilds::PropertyHelper::GetPropertyByName(
                cls, TEXT("NetIdToData"))) : nullptr;
        auto* reverseProperty = cls ? CastField<FMapProperty>(
            DragonWilds::PropertyHelper::GetPropertyByName(
                cls, TEXT("DataToNetIdMap"))) : nullptr;
        auto* internalProperty = cls ? CastField<FMapProperty>(
            DragonWilds::PropertyHelper::GetPropertyByName(
                cls, TEXT("InternalNameToDataMap"))) : nullptr;
        auto* mapKey = mapProperty ? mapProperty->GetKeyProp() : nullptr;
        auto* mapValue = mapProperty ? CastField<FObjectPropertyBase>(mapProperty->GetValueProp()) : nullptr;
        auto* arrayInner = arrayProperty ? CastField<FObjectPropertyBase>(arrayProperty->GetInner()) : nullptr;
        auto* reverseKey = reverseProperty ? CastField<FObjectPropertyBase>(reverseProperty->GetKeyProp()) : nullptr;
        auto* reverseValue = reverseProperty ? reverseProperty->GetValueProp() : nullptr;
        auto* internalKey = internalProperty ? internalProperty->GetKeyProp() : nullptr;
        auto* internalValue = internalProperty ? CastField<FObjectPropertyBase>(internalProperty->GetValueProp()) : nullptr;
        // A single generic failure hid which dedicated-server registry view
        // differed from the client. Keep the fail-closed contract, but report
        // the first missing field or incompatible reflected layout precisely.
        const auto textKey=[](FProperty* field) {
            return field&&field->GetArrayDim()==1
                &&((CastField<FStrProperty>(field)&&field->GetElementSize()==sizeof(FString))
                    ||(CastField<FNameProperty>(field)&&field->GetElementSize()==sizeof(FName)));
        };
        const auto readKey=[](FProperty* field,void* address) -> std::string {
            if(auto* name=CastField<FNameProperty>(field)) {
                const auto value=name->GetPropertyValue(address);
                return value==FName(NAME_None)?std::string{}:RC::to_string(value.ToString());
            }
            auto* string=CastField<FStrProperty>(field);
            if(!string)throw std::runtime_error("building registry text key type changed");
            const auto& text=string->GetPropertyValue(address);
            const auto& chars=text.GetCharArray();
            if(chars.Num()<0||chars.Num()>1025||(chars.Num()&&(!chars.GetData()||chars.GetData()[chars.Num()-1]!=0)))
                throw std::runtime_error("building registry text key bounds invalid");
            return chars.Num()>1?RC::to_string(RC::StringType(chars.GetData(),chars.Num()-1)):std::string{};
        };
        if (!mapProperty || !textKey(mapKey) || !mapValue)
            throw std::runtime_error("building PersistenceIDToDataMap field or key/value type is unavailable");
        if (!arrayProperty || !arrayInner)
            throw std::runtime_error("building NetIdToData field or element type is unavailable");
        if (!reverseProperty)
            throw std::runtime_error("building DataToNetIdMap map field is unavailable");
        if (!reverseKey)
            throw std::runtime_error("building DataToNetIdMap key is not an object property");
        if (!reverseValue)
            throw std::runtime_error("building DataToNetIdMap value is unavailable");
        // Native builds expose either an integer or a typed NetId wrapper.
        // Read the reflected value, not the wrapper's old size/zero offset;
        // every result must still round-trip to the same object/array index.
        auto* reverseStruct = CastField<FStructProperty>(reverseValue);
        auto* reverseIndex=CastField<FNumericProperty>(reverseValue);
        if(reverseStruct&&reverseStruct->GetStruct()
            &&reverseStruct->GetStruct()->GetPathName()==TEXT("/Script/Dominion.DominionDataAssetNetId")) {
            reverseIndex=CastField<FNumericProperty>(DragonWilds::PropertyHelper::GetPropertyByName(
                reverseStruct->GetStruct().Get(),TEXT("NetId")));
            if(!DragonWilds::ReflectedContract::Fits(reverseIndex,reverseStruct->GetElementSize()))reverseIndex=nullptr;
        }
        if (!reverseIndex || !reverseIndex->IsInteger() || reverseIndex->GetArrayDim()!=1
            || reverseIndex->GetElementSize()<1 || reverseIndex->GetElementSize()>8)
            throw std::runtime_error("building DataToNetIdMap value has unsupported reflected type '"
                + RC::to_string(reverseValue->GetClass().GetName()) + "'");
        if (!internalProperty || !textKey(internalKey) || !internalValue)
            throw std::runtime_error("building InternalNameToDataMap field or key/value type is unavailable");
        const auto requireWidth = [](const char* field, std::size_t actual,
            std::size_t expectedWidth) {
            if (actual != expectedWidth)
                throw std::runtime_error(std::string("building ") + field
                    + " reflected width is " + std::to_string(actual)
                    + " bytes; expected " + std::to_string(expectedWidth));
        };
        requireWidth("PersistenceIDToDataMap value", mapValue->GetElementSize(), sizeof(UObject*));
        requireWidth("NetIdToData element", arrayInner->GetElementSize(), sizeof(UObject*));
        requireWidth("DataToNetIdMap key", reverseKey->GetElementSize(), sizeof(UObject*));
        requireWidth("InternalNameToDataMap value", internalValue->GetElementSize(), sizeof(UObject*));
        auto* netIds = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        if (!netIds || netIds->Num() <= 0 || netIds->Num()>65535 || !netIds->GetData())
            throw std::runtime_error("live building NetId registry is empty");
        for(auto* property:{mapProperty,reverseProperty,internalProperty}) {
            auto* storage=property->ContainerPtrToValuePtr<FScriptMap>(subsystem);
            if(property->GetArrayDim()!=1||!storage||storage->Num()<0||storage->Num()>65535
                ||storage->GetMaxIndex()<0||storage->GetMaxIndex()>262144)
                throw std::runtime_error("building registry map bounds invalid");
        }
        std::unordered_set<std::string> live;
        std::vector<PS::WorldBuildingRegistryValidation::Entry> persistenceEntries;
        bool invalidEntry = false;
        UECustom::FScriptMapHelper map(
            mapProperty, mapProperty->ContainerPtrToValuePtr<void>(subsystem));
        map.ForEachPair([&](void* key, void* value) {
            UObject* object = nullptr;
            std::memcpy(&object, value, sizeof(object));
            const auto id=readKey(mapKey,key);
            if (!object || id.empty()) {
                invalidEntry = true;
                return;
            }
            for (const auto ch:id) {
                if (ch < 32 || ch > 126) { invalidEntry = true; return; }
            }
            auto* idProperty = CastField<FStrProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(object->GetClassPrivate(), TEXT("PersistenceID")));
            if (!idProperty || idProperty->GetArrayDim()!=1 || readKey(idProperty,
                idProperty->ContainerPtrToValuePtr<void>(object)) != id) {
                invalidEntry = true;
                return;
            }
            persistenceEntries.push_back({id, reinterpret_cast<std::uintptr_t>(object)});
            if (!live.insert(id).second) invalidEntry = true;
        });
        if (invalidEntry || live.size() < static_cast<std::size_t>(netIds->Num()))
            throw std::runtime_error("live building registry did not pass completeness checks");
        std::vector<std::uintptr_t> networkEntries;
        for (int32 index = 0; index < netIds->Num(); ++index) {
            UObject* object = nullptr;
            std::memcpy(&object, static_cast<uint8*>(netIds->GetData())
                + index * arrayInner->GetElementSize(), sizeof(object));
            networkEntries.push_back(reinterpret_cast<std::uintptr_t>(object));
        }
        std::vector<PS::WorldBuildingRegistryValidation::ReverseEntry> reverseEntries;
        UECustom::FScriptMapHelper reverse(
            reverseProperty, reverseProperty->ContainerPtrToValuePtr<void>(subsystem));
        reverse.ForEachPair([&](void* key, void* value) {
            UObject* object = nullptr;
            std::memcpy(&object, key, sizeof(object));
            const auto index=reverseIndex->GetSignedIntPropertyValue(reverseStruct
                ?reverseIndex->ContainerPtrToValuePtr<void>(value):value);
            if(index<0||index>65535)throw std::runtime_error("building reverse NetId is out of range");
            reverseEntries.push_back({reinterpret_cast<std::uintptr_t>(object), static_cast<uint16>(index)});
        });
        if(reverseEntries.size()!=networkEntries.size())
            throw std::runtime_error("live building forward/reverse registries are incomplete");
        std::vector<PS::WorldBuildingRegistryValidation::InternalEntry> internalEntries;
        UECustom::FScriptMapHelper internal(
            internalProperty, internalProperty->ContainerPtrToValuePtr<void>(subsystem));
        internal.ForEachPair([&](void* key, void* value) {
            UObject* object = nullptr;
            std::memcpy(&object, value, sizeof(object));
            internalEntries.push_back({readKey(internalKey,key),
                reinterpret_cast<std::uintptr_t>(object)});
        });
        live = PS::WorldBuildingRegistryValidation::Validate(
            persistenceEntries, networkEntries, expected, reverseEntries, internalEntries,
            // Menu preflight precedes building world registration on both
            // standalone clients and dedicated servers. Protect only enabled
            // definitions whose cooked identity and live object were already
            // certified by CleanupExpectations; conflicting registry entries
            // still abort, and disabled mods provide no protected identity.
            PS::WorldBuildingRegistryValidation::ExpectedMode::ProtectPendingDefinition);
        PS::Log<LogLevel::Verbose>(STR(
            "[PERSISTENCE-PRUNER][BUILDINGS][REGISTRY] persistence={} net={} reverse={} names={} enabled={} verified=true.\n"),
            persistenceEntries.size(), networkEntries.size(), reverseEntries.size(),
            internalEntries.size(), expected.size());
        return live;
    }

    // One world's live IDs. A broken building mod is named here instead of
    // switching the check off for every other piece in the base.
    std::unordered_set<std::string> ReadWorldLiveBuildingIds(DragonWilds::DragonWildsBuildingModLoader& buildingLoader,
        const std::wstring& slot,const std::unordered_set<std::string>& present)
    {
        std::vector<std::string> failed;
        auto live=ReadValidatedLiveBuildingIds(buildingLoader.CleanupExpectations(&present,&failed));
        if(!failed.empty()) {
            constexpr std::size_t shown=5;
            std::string names;
            for(std::size_t i=0;i<failed.size()&&i<shown;++i)names+=(i?"; ":"")+failed[i];
            if(failed.size()>shown)names+="; and "+std::to_string(failed.size()-shown)+" more";
            PS::Log<LogLevel::Warning>(STR(
                "[SAVE-CLEANUP][BUILDINGS][BROKEN-MOD] world='{}': Installed building mod content did not load: {}. Its pieces cannot load in this world; any found are archived so the rest of the base can load. Repair or update that mod, then restore them in Helpy.\n"),
                slot,PS::ToWideSafe(names));
        }
        return live;
    }

    fs::path BackupWorldBuildingPayload(const std::wstring& slot,std::span<const std::uint8_t> original,bool enteringWorld=true);

    bool RSSavesWorldMirror(const std::wstring& slot, std::span<const std::uint8_t> bytes, const char* reason)
    {
        if (slot.empty() || bytes.size() < 8) return false;
        try {
            using MirrorFn = int (*)(const wchar_t*, const std::uint8_t*, std::uint32_t, const char*);
            if (auto* mod = GetModuleHandleW(L"RSSaves.dll")) {
                if (auto* fn = reinterpret_cast<MirrorFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RSSavesWorldMirrorV1")))) {
                    if (fn(slot.c_str(), bytes.data(), static_cast<std::uint32_t>(bytes.size()), reason) == 0)
                        return true;
                }
            }
            const auto root = PS::RSSavesWorldStore::DefaultRoot();
            if (root.empty()) return false;
            const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
            (void)PS::RSSavesWorldStore::MirrorWorld(root, slotUtf8,
                std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                reason && *reason ? reason : "Load");
            return true;
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] RSSaves world mirror skipped for '{}': {}.\n"),
                slot, PS::ToWideSafe(error.what()));
            return false;
        } catch (...) {
            return false;
        }
    }

    std::vector<PS::RSSavesWorldStore::KeptBuilding> ToStoreKept(
        const std::vector<PS::WorldBuildingSavePreflight::KeptPiece>& pieces)
    {
        std::vector<PS::RSSavesWorldStore::KeptBuilding> out;
        out.reserve(pieces.size());
        for (const auto& p : pieces) out.push_back({p.id, p.persistenceId, p.rawBytes});
        return out;
    }

    std::vector<PS::WorldBuildingSavePreflight::KeptPiece> FromStoreKept(
        const std::vector<PS::RSSavesWorldStore::KeptBuilding>& pieces)
    {
        std::vector<PS::WorldBuildingSavePreflight::KeptPiece> out;
        out.reserve(pieces.size());
        for (const auto& p : pieces) out.push_back({p.Id, p.PersistenceId, p.RawBytes});
        return out;
    }

    std::vector<PS::WorldBuildingSavePreflight::KeptPiece> RSSavesWorldReadKeptBuildings(const std::wstring& slot)
    {
        if (slot.empty()) return {};
        try {
            using ReadFn = int (*)(const wchar_t*, char*, std::uint32_t, std::uint32_t*);
            if (auto* mod = GetModuleHandleW(L"RSSaves.dll")) {
                if (auto* fn = reinterpret_cast<ReadFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RSSavesWorldReadKeptBuildingsV1")))) {
                    std::uint32_t needed = 0;
                    int status = fn(slot.c_str(), nullptr, 0, &needed);
                    if (status == 2) return {}; // J4S_MISSING
                    if (status == 5 && needed > 0 && needed <= 32u * 1024u * 1024u) { // J4S_BUFFER_TOO_SMALL
                        std::string buf(needed, '\0');
                        if (fn(slot.c_str(), buf.data(), needed, &needed) == 0)
                            return FromStoreKept(PS::RSSavesWorldStore::ParseKeptBuildingsJson(buf));
                    }
                }
            }
            const auto root = PS::RSSavesWorldStore::DefaultRoot();
            if (root.empty()) return {};
            const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
            return FromStoreKept(PS::RSSavesWorldStore::ReadKeptBuildings(root, slotUtf8));
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] Could not read kept buildings for '{}': {}.\n"),
                slot, PS::ToWideSafe(error.what()));
            return {};
        } catch (...) {
            return {};
        }
    }

    void RSSavesWorldKeepBuildings(const std::wstring& slot,
        const std::vector<PS::WorldBuildingSavePreflight::KeptPiece>& pieces)
    {
        if (slot.empty() || pieces.empty()) return;
        try {
            const auto storePieces = ToStoreKept(pieces);
            using KeepFn = int (*)(const wchar_t*, const char*);
            if (auto* mod = GetModuleHandleW(L"RSSaves.dll")) {
                if (auto* fn = reinterpret_cast<KeepFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RSSavesWorldKeepBuildingsV1")))) {
                    const auto json = PS::RSSavesWorldStore::SerializeKeptBuildingsJson(storePieces);
                    if (fn(slot.c_str(), json.c_str()) == 0) return;
                }
            }
            const auto root = PS::RSSavesWorldStore::DefaultRoot();
            if (root.empty()) return;
            const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
            (void)PS::RSSavesWorldStore::KeepBuildings(root, slotUtf8, storePieces);
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] Could not store kept buildings for '{}': {}.\n"),
                slot, PS::ToWideSafe(error.what()));
        } catch (...) {}
    }

    void RSSavesWorldWriteKeptBuildings(const std::wstring& slot,
        const std::vector<PS::WorldBuildingSavePreflight::KeptPiece>& remaining)
    {
        if (slot.empty()) return;
        try {
            const auto storePieces = ToStoreKept(remaining);
            using WriteFn = int (*)(const wchar_t*, const char*);
            if (auto* mod = GetModuleHandleW(L"RSSaves.dll")) {
                if (auto* fn = reinterpret_cast<WriteFn>(reinterpret_cast<void*>(GetProcAddress(mod, "RSSavesWorldWriteKeptBuildingsV1")))) {
                    const auto json = PS::RSSavesWorldStore::SerializeKeptBuildingsJson(storePieces);
                    if (fn(slot.c_str(), json.c_str()) == 0) return;
                }
            }
            const auto root = PS::RSSavesWorldStore::DefaultRoot();
            if (root.empty()) return;
            const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
            PS::RSSavesWorldStore::WriteKeptBuildings(root, slotUtf8, storePieces);
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] Could not update kept buildings for '{}': {}.\n"),
                slot, PS::ToWideSafe(error.what()));
        } catch (...) {}
    }

    PS::WorldBuildingSavePreflight::Bytes ReadWorldSaveBytes(const fs::path& path)
    {
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) throw std::runtime_error("world save could not be read");
        const auto endPos = input.tellg();
        if (endPos < 0) throw std::runtime_error("world save size could not be read");
        const auto size = static_cast<std::uintmax_t>(endPos);
        if (size > PS::WorldCleanupPolicy::MaximumPayloadBytes)
            throw std::runtime_error("world save exceeds cleanup size limit");
        PS::WorldBuildingSavePreflight::Bytes bytes(static_cast<std::size_t>(size));
        input.seekg(0, std::ios::beg);
        if (size > 0 && !input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)))
            throw std::runtime_error("world save read failed");
        return bytes;
    }

    struct PreloadedWorldPreflight {
        fs::path Target;
        PS::WorldBuildingSavePreflight::Bytes Original;
        std::vector<PS::WorldBuildingSavePreflight::KeptPiece> Kept;
    };
    thread_local PreloadedWorldPreflight* ActivePreloadedWorldPreflight = nullptr;

    void RunLocalWorldBuildingPreflight(const fs::path& target,
        const std::unordered_set<std::string>& live,
        const std::shared_ptr<PS::WorldCleanupPolicy::MenuWindow>& window = {}, bool enteringWorld = false)
    {
        namespace Preflight = PS::WorldBuildingSavePreflight;
        if(window&&!window->MayWrite())throw std::runtime_error("startup cleanup write window has closed");
        if (!fs::is_regular_file(target) || fs::is_symlink(fs::symlink_status(target))
            || target.extension() != L".sav")
            throw std::runtime_error("world save candidate is not a regular .sav file");
        if(fs::file_size(target)>PS::WorldCleanupPolicy::MaximumPayloadBytes)
            throw std::runtime_error("world save exceeds cleanup size limit");
        const bool usePreloaded = ActivePreloadedWorldPreflight
            && ActivePreloadedWorldPreflight->Target == target
            && !ActivePreloadedWorldPreflight->Original.empty();
        Preflight::Bytes original = usePreloaded
            ? std::move(ActivePreloadedWorldPreflight->Original)
            : ReadWorldSaveBytes(target);
        const auto slotName = target.stem().wstring();
        const auto kept = usePreloaded
            ? std::move(ActivePreloadedWorldPreflight->Kept)
            : (enteringWorld ? RSSavesWorldReadKeptBuildings(slotName) : std::vector<Preflight::KeptPiece>{});
        // Never auto-restore kept world buildings on load; restoring removed buildings is a manual
        // choice in Helpy Save Management (Recovery Vault). Keep existing archived records untouched.
        Preflight::RestoreResult restored;
        restored.remaining = kept;
        const Preflight::Bytes& working = original;
        auto repair = Preflight::RemoveUnresolved(working, live);
        if (repair.removedIds.empty() && restored.restoredIds.empty()) {
            if (!kept.empty() && restored.remaining.size() != kept.size())
                RSSavesWorldWriteKeptBuildings(slotName, restored.remaining);
            if (enteringWorld) {
                static std::mutex checkedLocalMutex;
                static std::unordered_set<std::wstring> checkedLocalSlots;
                bool first = false;
                { std::lock_guard lock(checkedLocalMutex); first = checkedLocalSlots.insert(slotName).second; }
                if (first)
                    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                        "[RuneSchema] [SAVE-CLEANUP][BUILDINGS][CHECKED] world='{}' | unresolved=0 | unchanged.\n"),
                        slotName);
            } else {
                PS::Log<LogLevel::Verbose>(STR(
                    "[PERSISTENCE-PRUNER][BUILDINGS][CHECKED] '{}' has no unresolved building IDs; save unchanged.\n"),
                    target.filename().wstring());
            }
            return;
        }
        Preflight::Bytes finalBytes = !repair.removedIds.empty()
            ? std::move(repair.bytes) : std::move(restored.bytes);
        // Fail if another writer touched the world after it was read. This
        // pass runs before the game reads this world save.
        const auto current = ReadWorldSaveBytes(target);
        if (current != original) throw std::runtime_error("save changed during preflight");
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const bool rssavesBackedUp = RSSavesWorldMirror(slotName, original,
            !repair.removedIds.empty() ? "Before cleanup" : "Before restore");
        const auto backup=BackupWorldBuildingPayload(slotName,original,enteringWorld);
        const fs::path temporary = target.wstring() + L".runeschema-"
            + std::to_wstring(nonce) + L".tmp";
        if (fs::exists(temporary))
            throw std::runtime_error("preflight output path already exists");
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(finalBytes.data()),
                static_cast<std::streamsize>(finalBytes.size()));
            output.flush();
            if (!output) throw std::runtime_error("temporary repaired save write failed");
        }
        {
            const auto written = ReadWorldSaveBytes(temporary);
            if (written != finalBytes)
                throw std::runtime_error("temporary repaired save did not verify");
            (void)Preflight::Parse(written);
        }
        const auto repairedBytes = std::make_shared<const Preflight::Bytes>(std::move(finalBytes));
        const auto hadKept = !kept.empty();
        const auto restoredCount = restored.restoredIds.size();
        const auto logSuccess = [target, slotName, backup, rssavesBackedUp,
            removedIds = repair.removedIds,
            persistenceIds = repair.removedPersistenceIds,
            removedPieces = repair.removedPieces,
            stabilizedCount = repair.stabilizedIds.size(),
            remainingKept = restored.remaining,
            hadKept, restoredCount, repairedBytes]() {
            const auto saved = ReadWorldSaveBytes(target);
            if (saved != *repairedBytes)
                throw std::runtime_error("committed repaired save did not verify; preserve the source and available recovery copies");
            (void)Preflight::Parse(saved);
            if (hadKept) {
                auto merged = remainingKept;
                for (const auto& removedPiece : removedPieces) {
                    const auto it = std::find_if(merged.begin(), merged.end(),
                        [&](const Preflight::KeptPiece& cur) { return cur.id == removedPiece.id; });
                    if (it == merged.end()) merged.push_back(removedPiece);
                    else *it = removedPiece;
                }
                RSSavesWorldWriteKeptBuildings(slotName, merged);
            } else if (!removedPieces.empty()) {
                RSSavesWorldKeepBuildings(slotName, removedPieces);
            }
            const auto backupLabel = !backup.empty() ? backup.filename().wstring()
                : (rssavesBackedUp ? L"RSSaves rolling backup" : L"not created");
            if (restoredCount > 0) {
                PS::ConsoleNotice(STR(
                    "[RuneSchema] [summary] Save restore | world='{}' | restored kept buildings={} | remaining={} | backup='{}'.\n"),
                    target.filename().wstring(), restoredCount, remainingKept.size(), backupLabel);
            }
            if (!removedIds.empty()) {
                std::string compactWorldAttr;
                std::string primaryMod;
                try {
                    const auto slotUtf8 = PS::RSSavesWorldStore::WideToUtf8(slotName);
                    const auto rtStr = std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));
                    const auto bRef = PS::RSSavesWorldStore::WideToUtf8(backupLabel);
                    const auto worldEv = PS::SaveCleanupAttribution::BuildWorldBuildingEvent(
                        slotUtf8, slotUtf8, rtStr, persistenceIds,
                        PS::SaveCleanupAttribution::LoadCatalog(), !removedPieces.empty(), bRef);
                    primaryMod = PS::SaveCleanupAttribution::PrimaryModForNotice(worldEv.ModCounts);
                    compactWorldAttr = PS::SaveCleanupAttribution::FormatCompactSummary(worldEv);
                    PS::SaveCleanupAttribution::RecordCleanupEvent(worldEv);
                } catch (...) {}
                WorldCleanupReceipt.Record(slotName, removedIds.size(), primaryMod, compactWorldAttr);
                PS::ConsoleNotice(STR(
                    "[RuneSchema] [summary] Save cleanup | world='{}' | missing building IDs removed={} | stabilized={} | kept={} | {} | backup='{}'.\n"),
                    target.filename().wstring(), removedIds.size(), stabilizedCount, removedPieces.size(),
                    PS::ToWideSafe(compactWorldAttr.empty() ? "mods=unknown" : compactWorldAttr), backupLabel);
                for (std::size_t i = 0; i < removedIds.size(); ++i)
                    PS::Log<LogLevel::Verbose>(STR(
                        "[PERSISTENCE-PRUNER][BUILDINGS][REMOVED] world='{}' instance={} PersistenceID='{}' backup='{}'.\n"),
                        target.filename().wstring(),
                        removedIds[i], PS::ToWideSafe(persistenceIds[i]),
                        backupLabel);
            }
        };
        if(window&&!window->MayWrite())throw std::runtime_error("startup cleanup write window has closed; original retained");
        if (ReplaceFileW(target.c_str(), temporary.c_str(),
            nullptr,
            REPLACEFILE_WRITE_THROUGH, nullptr, nullptr)) {
            logSuccess();
            return;
        }
        const auto firstError = GetLastError();
        if (firstError != ERROR_SHARING_VIOLATION)
            throw std::runtime_error(std::format(
                "atomic save replacement failed (Windows error {}); original retained",
                firstError));

        // Another save-provider handle can still be open at GameInstanceInit.
        // Retry the already-validated bytes for at most 30 seconds, no more
        // than once per half-second, and never after the target has changed.
        struct Pending {
            fs::path Target;
            fs::path Temporary;
            fs::path Backup;
            Preflight::Bytes Original;
            std::shared_ptr<PS::WorldCleanupPolicy::MenuWindow> Window;
            std::chrono::steady_clock::time_point Next;
            std::chrono::steady_clock::time_point Deadline;
        };
        const auto now = std::chrono::steady_clock::now();
        auto pending = std::make_shared<Pending>(Pending{
            target, temporary, backup, std::move(original), window,
            now + std::chrono::milliseconds(500), now + std::chrono::seconds(30) });
        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("WorldBuildingPreflightMenuRetry");
        auto slot = std::make_shared<Hook::GlobalCallbackId>(Hook::ERROR_ID);
        const auto callback = Hook::RegisterEngineTickPostCallback(
            [pending, logSuccess, slot](Hook::TCallbackIterationData<void>&,
                UEngine*, float, bool) {
                PS::DeferredHookCleanup::Scope cleanupScope;
                if (*slot == Hook::ERROR_ID) return;
                const auto finish = [&] { PS::DeferredHookCleanup::Retire(std::exchange(*slot, Hook::ERROR_ID)); };
                const auto now = std::chrono::steady_clock::now();
                if(pending->Window&&!pending->Window->MayWrite(now)) {
                    PS::Log<LogLevel::Warning>(STR(
                        "[SAVE-CLEANUP][BUILDINGS][DEFERRED] A world started or the startup write window closed before cleanup could finish; save unchanged.\n"));
                    finish();return;
                }
                if (now < pending->Next) return;
                pending->Next = now + std::chrono::milliseconds(500);
                if (now > pending->Deadline) {
                    PS::Log<LogLevel::Warning>(STR(
                        "[PERSISTENCE-PRUNER][BUILDINGS][SKIPPED] Save cleanup could not get a safe write window; the world save was not changed.\n"));
                    finish();
                    return;
                }
                try {
                    const auto current = ReadWorldSaveBytes(pending->Target);
                    if (current != pending->Original)
                        throw std::runtime_error("world save changed before menu retry");
                    if (ReplaceFileW(pending->Target.c_str(), pending->Temporary.c_str(),
                        nullptr,
                        REPLACEFILE_WRITE_THROUGH, nullptr, nullptr)) {
                        logSuccess();
                        finish();
                        return;
                    }
                    const auto winError = GetLastError();
                    if (winError != ERROR_SHARING_VIOLATION)
                        throw std::runtime_error(std::format(
                            "atomic menu retry failed (Windows error {})", winError));
                } catch (const std::exception& error) {
                    PS::Log<LogLevel::Warning>(STR(
                        "[PERSISTENCE-PRUNER][BUILDINGS][UNVERIFIED] World cleanup could not be certified: {}. Check the retained backup before loading this world.\n"),
                        PS::ToWideSafe(error.what()));
                    finish();
                }
            }, options);
        if (callback == Hook::ERROR_ID)
            throw std::runtime_error("save is locked and bounded menu retry could not be installed");
        *slot = callback;
        std::erase_if(WorldBuildingMenuRetryCallbacks,
            [](const auto& entry) { return !entry || *entry == Hook::ERROR_ID; });
        WorldBuildingMenuRetryCallbacks.push_back(std::move(slot));
        PS::Log<LogLevel::Verbose>(STR(
            "[PERSISTENCE-PRUNER][BUILDINGS][DEFERRED] Save locked at registry initialization; bounded menu retry armed.\n"));
    }

    fs::path LocalWorldSaveDirectory()
    {
        return PS::RuneSchemaData::GameSavedDirectory()/L"SaveGames";
    }

    fs::path DedicatedLocalAppDataSaveGamesDirectory()
    {
        if (!PS::Storefront::IsDedicatedServer()) return {};
        const auto mod = PS::ServerPaths::Runtime();
        if (mod.empty() || PS::ServerPaths::HasExplicitSavedOverride(mod)) return {};
        try {
            if (const auto cmdSaved = PS::ServerPaths::ProcessCommandLineSavedDir(); !cmdSaved.empty()) {
                const auto cmdSaveGames = cmdSaved / L"SaveGames";
                if (fs::exists(cmdSaveGames) && fs::is_directory(cmdSaveGames)
                    && !fs::is_symlink(fs::symlink_status(cmdSaveGames)))
                    return cmdSaveGames;
            }
            return PS::RuneSchemaData::LocalDirectory() / L"RSDragonwilds" / L"Saved" / L"SaveGames";
        } catch (...) {
            return {};
        }
    }

    PS::WorldCleanupPolicy::SelectedWorldSave ResolveSelectedWorldSaveTarget(std::wstring_view slot)
    {
        const auto resolved = PS::WorldCleanupPolicy::SelectWorldSaveFile(
            LocalWorldSaveDirectory(), slot, DedicatedLocalAppDataSaveGamesDirectory());
        if (resolved.UsedProcessLocalAppData) {
            static std::mutex announcedFallbackMutex;
            static std::unordered_set<std::wstring> announcedFallbackSlots;
            bool first = false;
            { std::lock_guard lock(announcedFallbackMutex); first = announcedFallbackSlots.insert(std::wstring(slot)).second; }
            if (first) {
                PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                    "[RuneSchema] [SAVE-CLEANUP][BUILDINGS][SOURCE] mode=dedicated-server world='{}' resolved via process LOCALAPPDATA SaveGames (PersistentStoreLocalPlayer).\n"),
                    std::wstring(slot));
            }
        }
        return resolved;
    }

    void RunSelectedLocalWorldBuildingPreflight(DragonWilds::DragonWildsBuildingModLoader* buildingLoader,
        std::wstring_view slot,bool clientLoadingListen)
    {
        if(!PS::WorldCleanupPolicy::LocalSlotEligible(slot,clientLoadingListen))return;
        const auto resolved=ResolveSelectedWorldSaveTarget(slot);
        const auto& target=resolved.Target;
        if(target.empty()) {
            if(PS::Storefront::IsDedicatedServer()) {
                static std::mutex missingSlotMutex;
                static std::unordered_set<std::wstring> missingSlots;
                bool first=false;
                {std::lock_guard lock(missingSlotMutex);first=missingSlots.insert(std::wstring(slot)).second;}
                if(first)
                    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                        "[RuneSchema] [SAVE-CLEANUP][BUILDINGS][NEW-WORLD] world='{}' not found in server SaveGames; skipping preflight (set [serverPaths] savedDirectory if redirected).\n"),
                        std::wstring(slot));
            }
            return; // A new world has no payload to clean.
        }
        if(fs::file_size(target)>PS::WorldCleanupPolicy::MaximumPayloadBytes)
            throw std::runtime_error("world save exceeds cleanup size limit");
        if(!buildingLoader)throw std::runtime_error("building loader is unavailable for selected-world cleanup");
        std::unordered_set<std::string> present;
        PS::WorldBuildingSavePreflight::Bytes raw = ReadWorldSaveBytes(target);
        std::vector<PS::WorldBuildingSavePreflight::KeptPiece> kept;
        {
            try {
                const auto worldsRoot = PS::RSSavesWorldStore::DefaultRoot();
                const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
                if (!worldsRoot.empty()) {
                    const std::string_view rawView(reinterpret_cast<const char*>(raw.data()), raw.size());
                    if (PS::RSSavesWorldStore::ApplyQueuedWorldImport(worldsRoot, slotUtf8, rawView,
                            [&](const std::string& imported) {
                                PS::RSSavesWorldStore::WriteAtomicVerified(target, imported);
                                raw.assign(imported.begin(), imported.end());
                            })) {
                        PS::Log<LogLevel::Normal>(STR(
                            "[RS-SAVE-004] Queued portable world import loaded once into '{}'. Prior world was backed up.\n"),
                            std::wstring(slot));
                    }
                }
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] Queued world import skipped for '{}': {}.\n"),
                    std::wstring(slot), PS::ToWideSafe(error.what()));
            }
            (void)RSSavesWorldMirror(std::wstring(slot), raw, "Load");
            const auto parsed=PS::WorldBuildingSavePreflight::Parse(raw);
            kept=RSSavesWorldReadKeptBuildings(std::wstring(slot));
            if(parsed.pieces.empty()&&kept.empty())return;
            for(const auto& piece:parsed.pieces)present.insert(piece.persistenceId);
            for(const auto& piece:kept)present.insert(piece.persistenceId);
        }
        const auto live=ReadWorldLiveBuildingIds(*buildingLoader,std::wstring(slot),present);
        auto window=std::make_shared<PS::WorldCleanupPolicy::MenuWindow>();
        struct CloseBeforeNativeLoad {
            std::shared_ptr<PS::WorldCleanupPolicy::MenuWindow> Window;
            ~CloseBeforeNativeLoad(){Window->Close();}
        } close{window};
        PreloadedWorldPreflight preloaded{target, std::move(raw), std::move(kept)};
        struct ScopedPreloadedWorld {
            PreloadedWorldPreflight* Previous;
            explicit ScopedPreloadedWorld(PreloadedWorldPreflight* current) : Previous(ActivePreloadedWorldPreflight) {
                ActivePreloadedWorldPreflight = current;
            }
            ~ScopedPreloadedWorld() { ActivePreloadedWorldPreflight = Previous; }
        } scopedPreloaded{&preloaded};
        // A locked file must never be replaced later, after native loading starts.
        RunLocalWorldBuildingPreflight(target,live,window,true);
    }

    void RunAllLocalWorldBuildingPreflights(DragonWilds::DragonWildsBuildingModLoader* buildingLoader,
        const std::shared_ptr<PS::WorldCleanupPolicy::MenuWindow>& window = {})
    {
        if (!PS::Storefront::IsDedicatedServer()
            && PS::Storefront::Current() != PS::Storefront::Kind::SteamEpic) {
            PS::Log<LogLevel::Verbose>(STR(
                "[PERSISTENCE-PRUNER][BUILDINGS][PROVIDER-DEFERRED] Direct world files are not available through this save provider.\n"));
            return;
        }
        auto saves=LocalWorldSaveDirectory();
        if (PS::Storefront::IsDedicatedServer()) {
            const auto hasSav = [](const fs::path& dir) {
                if (dir.empty() || !fs::exists(dir) || !fs::is_directory(dir) || fs::is_symlink(fs::symlink_status(dir)))
                    return false;
                for (const auto& entry : fs::directory_iterator(dir))
                    if (entry.path().extension() == L".sav" && entry.path().filename() != L"EnhancedInputUserSettings.sav")
                        return true;
                return false;
            };
            if (!hasSav(saves)) {
                const auto fallback = DedicatedLocalAppDataSaveGamesDirectory();
                if (hasSav(fallback)) saves = fallback;
            }
        }
        static std::unordered_set<std::wstring> announcedSources;
        if(announcedSources.insert(saves.wstring()).second)
            PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                "[RuneSchema] [PERSISTENCE-PRUNER][BUILDINGS][SOURCE] mode={} directory='{}'.\n"),
                PS::Storefront::IsDedicatedServer() ? TEXT("dedicated-server")
                    : TEXT("local-client"), saves.wstring());
        if (!fs::exists(saves)) return;
        if (!fs::is_directory(saves) || fs::is_symlink(fs::symlink_status(saves)))
            throw std::runtime_error("world save directory is not a regular directory");
        if (!buildingLoader)
            throw std::runtime_error("building loader is unavailable; enabled building identities cannot be certified");
        const auto expected = buildingLoader->CleanupExpectations();

        std::vector<fs::path> worlds;
        std::uintmax_t totalBytes = 0;
        constexpr std::uintmax_t maximumTotalBytes = 2ull * 1024 * 1024 * 1024;
        for (const auto& entry : fs::directory_iterator(saves)) {
            if (entry.path().extension() != L".sav") continue;
            if (entry.path().filename() == L"EnhancedInputUserSettings.sav") continue;
            if (!entry.is_regular_file() || entry.is_symlink())
                throw std::runtime_error("world save candidate is not a regular file");
            const auto size = entry.file_size();
            if (size > 512ull * 1024 * 1024 || size > maximumTotalBytes - totalBytes
                || worlds.size() >= 256)
                throw std::runtime_error("world save directory exceeds safe cleanup limits");
            totalBytes += size;
            worlds.push_back(entry.path());
        }
        std::ranges::sort(worlds);
        if (worlds.empty()) return;
        // Registry readiness is shared by every local save. Validate it once
        // before visiting any file, so an unavailable menu registry is a
        // single fail-closed diagnostic rather than one warning per world.
        const auto live = ReadValidatedLiveBuildingIds(expected);
        std::vector<std::wstring> skipped;
        for (const auto& world : worlds) {
            try { RunLocalWorldBuildingPreflight(world, live, window); }
            catch (const std::exception& error) {
                skipped.push_back(world.filename().wstring());
                PS::Log<LogLevel::Warning>(STR(
                    "[PERSISTENCE-PRUNER][BUILDINGS][UNVERIFIED] '{}' cleanup could not be certified: {}.\n"),
                    world.filename().wstring(), PS::ToWideSafe(error.what()));
            }
        }
        if (!skipped.empty())
            PS::Log<LogLevel::Warning>(STR(
                "[PERSISTENCE-PRUNER][BUILDINGS][PARTIAL] {} local world save(s) did not complete verified cleanup; inspect each reason.\n"),
                skipped.size());
        else
            PS::Log<LogLevel::Normal>(STR(
                "[SAVE-CLEANUP][BUILDINGS][CHECKED] {} local world save(s) checked; unresolved IDs only.\n"),
                worlds.size());
    }

    // Game Pass save-provider hooks. The slot hook supplies the world identity;
    // the archive hook repairs a validated payload before deserialization.
    SafetyHookInline NativeSpudLoadGameProbe{};
    SafetyHookInline NativeSpudDeserializeProbe{};
    DragonWilds::DragonWildsBuildingModLoader* NativeWorldBuildingLoader = nullptr;
    thread_local std::wstring ActiveSpudLoadSlot;
    bool NativeSpudLoadSlotReady = false;
    std::function<void(std::wstring_view,bool)> PrepareNativeWorldCleanup;
    std::function<void()> FinishNativeWorldCleanup;

    bool ProbeMemoryAccess(const void* address, std::size_t bytes,bool writable)
    {
        if (!address || !bytes) return false;
        auto current=reinterpret_cast<std::uintptr_t>(address);
        if(bytes>std::numeric_limits<std::uintptr_t>::max()-current)return false;
        const auto end=current+bytes;
        while(current<end) {
            MEMORY_BASIC_INFORMATION page{};
            if(!VirtualQuery(reinterpret_cast<const void*>(current),&page,sizeof(page))||page.State!=MEM_COMMIT
                ||(page.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
            const auto protection=page.Protect&0xFF;
            const bool canWrite=protection==PAGE_READWRITE||protection==PAGE_WRITECOPY
                ||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY;
            if(!canWrite&&(writable||(protection!=PAGE_READONLY&&protection!=PAGE_EXECUTE_READ)))return false;
            const auto start=reinterpret_cast<std::uintptr_t>(page.BaseAddress);
            if(current<start||page.RegionSize>std::numeric_limits<std::uintptr_t>::max()-start)return false;
            const auto next=start+page.RegionSize;
            if(next<=current)return false;
            current=std::min(end,next);
        }
        return true;
    }

    bool ProbeMemoryReadable(const void* address, std::size_t bytes){return ProbeMemoryAccess(address,bytes,false);}

    bool ProbeMemoryWritable(const void* address, std::size_t bytes)
    {
        return ProbeMemoryAccess(address,bytes,true);
    }

    std::wstring ReadProbeFString(const void* address)
    {
        struct Layout { const wchar_t* Data; std::int32_t Count; std::int32_t Capacity; };
        if (!ProbeMemoryReadable(address, sizeof(Layout))) return L"<unavailable>";
        Layout string{};
        std::memcpy(&string, address, sizeof(string));
        if (string.Count < 1 || string.Count > 512 || string.Capacity < string.Count
            || !ProbeMemoryReadable(string.Data,
                static_cast<std::size_t>(string.Count) * sizeof(wchar_t)))
            return L"<unavailable>";
        if (string.Data[string.Count - 1] != L'\0') return L"<unavailable>";
        return std::wstring(string.Data, static_cast<std::size_t>(string.Count - 1));
    }

    struct NativeSelectedCharacter {std::wstring Name;std::string Guid;};
    NativeSelectedCharacter ReadNativeSelectedCharacter()
    {
        using Call=DragonWilds::ActorHelper::FunctionCall;
        auto* type=UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr,nullptr,TEXT("/Script/Dominion.DominionPlayerControllerBase"));
        if(!type)throw std::runtime_error("Native character controller is unavailable");
        TArray<UObject*> controllers;
        UECustom::UObjectGlobals::GetObjectsOfClass(type,controllers,true);
        if(controllers.Num()<0||controllers.Num()>16)throw std::runtime_error("Local character controller set is ambiguous");
        NativeSelectedCharacter selected;
        for(auto* controller:controllers) {
            if(!controller||controller->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed))||!controller->GetWorld())continue;
            Call local(controller,TEXT("/Script/Engine.Controller:IsLocalController"));local.Invoke();
            if(!local.Result<bool>())continue;
            if(!selected.Name.empty())throw std::runtime_error("Multiple local character controllers are active");
            Call name(controller,TEXT("/Script/Dominion.DominionPlayerControllerBase:GetCharacterName"));name.Invoke();
            FString value;name.MoveResult(&value,sizeof(value));
            selected.Name=ReadProbeFString(&value);
            Call guid(controller,TEXT("/Script/Dominion.DominionPlayerControllerBase:GetCharacterGuid"));guid.Invoke();
            uint32 lanes[4]{};guid.MoveResult(lanes,sizeof(lanes));
            if(!PS::WorldCleanupPolicy::LocalSlotEligible(selected.Name,false)
                ||!(lanes[0]|lanes[1]|lanes[2]|lanes[3]))throw std::runtime_error("Native selected character name/GUID is unavailable");
            selected.Guid=std::format("{:08X}{:08X}{:08X}{:08X}",lanes[0],lanes[1],lanes[2],lanes[3]);
        }
        if(selected.Name.empty())throw std::runtime_error("No local character selection was verified");
        return selected;
    }

    fs::path BackupWorldBuildingPayload(const std::wstring& slot,
        std::span<const std::uint8_t> original,bool enteringWorld)
    {
        try{
            const auto runtime=std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));
            const auto directory=PS::WorldBackups::Directory(PS::RuneSchemaData::Directory(),runtime);
            std::string issue;
            PS::SaveBackups::Json context={{"Mods",PS::SaveBackups::ActiveMods()}};
            if(enteringWorld)context["LastPlayedUtc"]=PS::SaveBackups::Now();
            const auto file=PS::WorldBackups::BeforeCleanup(directory,PS::WorldBackups::Slot(fs::path(slot)),
                std::string_view(reinterpret_cast<const char*>(original.data()),original.size()),
                std::move(context),issue);
            if(!issue.empty())PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] Optional world backup unavailable: {}. Validated world cleanup continues.\n"),PS::ToWideSafe(issue));
            return file;
        }catch(const std::exception& error){
            PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] Optional world backup unavailable: {}. Validated world cleanup continues.\n"),PS::ToWideSafe(error.what()));return {};
        }
    }
    void NativeSpudLoadGameReadOnly(void* subsystem, const void* slotName,
        std::uint8_t clientLoadingListen)
    {
        const auto slot = ReadProbeFString(slotName);
        struct RestoreSlot {std::wstring Previous;~RestoreSlot(){ActiveSpudLoadSlot=std::move(Previous);}};
        RestoreSlot restore{std::exchange(ActiveSpudLoadSlot, slot)};
        if(PrepareNativeWorldCleanup)PrepareNativeWorldCleanup(slot,clientLoadingListen!=0);
        NativeSpudLoadGameProbe.call<void>(subsystem, slotName, clientLoadingListen);
        if(FinishNativeWorldCleanup)FinishNativeWorldCleanup();
    }

    void* ResolveNativeSpudLoadGameFromExec(UFunction* function)
    {
        if (!function || !(function->GetFunctionFlags() & FUNC_Native))
            throw std::runtime_error("SPUD LoadGame is not a native UFunction");
        const auto start = reinterpret_cast<std::uintptr_t>(function->GetFuncPtr());
        if (!start) throw std::runtime_error("SPUD LoadGame exec pointer is null");
        const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        if (!image || !ProbeMemoryReadable(reinterpret_cast<const void*>(image), sizeof(IMAGE_DOS_HEADER)))
            throw std::runtime_error("Main executable header is unreadable");
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096)
            throw std::runtime_error("Main executable DOS header is invalid");
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
        if (!ProbeMemoryReadable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE
            || nt->OptionalHeader.SizeOfImage > 512u * 1024u * 1024u)
            throw std::runtime_error("Main executable NT header is invalid");
        const auto imageSize = nt->OptionalHeader.SizeOfImage;
        const auto inImageCode = [&](std::uintptr_t address, std::size_t count, bool executable) {
            if (address < image || address - image >= imageSize || count > imageSize - (address - image))
                return false;
            MEMORY_BASIC_INFORMATION page{};
            if (!VirtualQuery(reinterpret_cast<const void*>(address), &page, sizeof(page))
                || page.State != MEM_COMMIT || (page.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                return false;
            const auto allowed = executable
                ? (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)
                : (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY);
            return (page.Protect & allowed) != 0
                && count <= page.RegionSize - (address - reinterpret_cast<std::uintptr_t>(page.BaseAddress));
        };
        DWORD64 owner = 0;
        const auto* bounds = RtlLookupFunctionEntry(start, &owner, nullptr);
        if (!bounds || owner != image || image + bounds->BeginAddress != start)
            throw std::runtime_error("SPUD LoadGame exec unwind boundary is unavailable");
        std::uintptr_t endRva = bounds->EndAddress;
        const auto rootBegin = bounds->BeginAddress;
        const auto rootEnd = bounds->EndAddress;
        const auto rootUnwind = bounds->UnwindData;
        for (int chain = 0; chain < 16 && endRva < imageSize; ++chain) {
            DWORD64 nextOwner = 0;
            const auto* next = RtlLookupFunctionEntry(image + endRva, &nextOwner, nullptr);
            if (!next || nextOwner != image || next->BeginAddress != endRva) break;
            const auto info = image + next->UnwindData;
            if (!inImageCode(info, 4, false)) break;
            const auto* bytes = reinterpret_cast<const unsigned char*>(info);
            const auto flags = bytes[0] >> 3;
            if ((bytes[0] & 7) != 1 || flags != UNW_FLAG_CHAININFO) break;
            const auto offset = (4u + static_cast<std::size_t>(bytes[2]) * 2u + 3u) & ~static_cast<std::size_t>(3u);
            if (!inImageCode(info, offset + sizeof(RUNTIME_FUNCTION), false)) break;
            RUNTIME_FUNCTION parent{};
            std::memcpy(&parent, bytes + offset, sizeof(parent));
            if (parent.BeginAddress != rootBegin || parent.EndAddress != rootEnd || parent.UnwindData != rootUnwind)
                break;
            if (next->EndAddress <= endRva) break;
            endRva = next->EndAddress;
        }
        const auto limit = static_cast<std::size_t>(endRva - rootBegin);
        if (limit == 0 || limit > 2048 || !inImageCode(start, limit, true))
            throw std::runtime_error("SPUD LoadGame exec code bounds are invalid");
        const auto found = PS::WorldSpudLoadTarget::ResolveFromExec(
            start, {reinterpret_cast<const unsigned char*>(start), limit});
        DWORD64 targetOwner = 0;
        const auto* impl = found ? RtlLookupFunctionEntry(found, &targetOwner, nullptr) : nullptr;
        if (!impl || targetOwner != image || image + impl->BeginAddress != found || !inImageCode(found, 16, true))
            throw std::runtime_error("Resolved SPUD LoadGame target is not a verified native function entry");
        return reinterpret_cast<void*>(found);
    }

    const wchar_t* InstallNativeSpudLoadGameProbe(
        std::string_view pattern = PS::NativeHookPatterns::GamePassSpudLoad,
        UFunction* reflectedFunction = nullptr)
    {
        if (NativeSpudLoadSlotReady) return TEXT("already-installed");
        void* routine = PS::NativeExecutableDiscovery::Resolve(pattern);
        const wchar_t* source = routine ? TEXT("aob") : TEXT("unavailable");
        if (!routine && reflectedFunction) {
            try {
                routine = ResolveNativeSpudLoadGameFromExec(reflectedFunction);
                if (routine) source = TEXT("exec-thunk");
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR(
                    "[SAVE-CLEANUP][ENTRY-HOOK] Native SPUD LoadGame exec-thunk resolution failed: {}.\n"),
                    PS::ToWideSafe(error.what()));
            }
        }
        const auto installed = routine && PS::InstallInlineHook(NativeSpudLoadGameProbe,
            routine, reinterpret_cast<void*>(&NativeSpudLoadGameReadOnly));
        NativeSpudLoadSlotReady = installed;
        return installed ? source : TEXT("unavailable");
    }

    void NativeSpudDeserializeGuarded(void* state, const void* archive,
        std::uint8_t loadingListen, void* context, void* callback)
    {
        if (!NativeSpudLoadSlotReady) {
            NativeSpudDeserializeProbe.call<void>(state, archive, loadingListen,
                context, callback);
            return;
        }
        if (ProbeMemoryReadable(archive, 0x10)) {
            if (ProbeMemoryReadable(archive, 0x98)) {
                void* innerArchive{};
                std::memcpy(&innerArchive,
                    static_cast<const std::uint8_t*>(archive) + 0x90,
                    sizeof(innerArchive));
                if (ProbeMemoryReadable(innerArchive, sizeof(void*))) {
                    if (ProbeMemoryReadable(innerArchive, 0xA8)) {
                        const std::uint8_t* bytes{};
                        const void* array{};
                        std::int64_t position{};
                        std::int64_t limit{};
                        std::memcpy(&position,
                            static_cast<const std::uint8_t*>(innerArchive) + 0x90,
                            sizeof(position));
                        std::memcpy(&array,
                            static_cast<const std::uint8_t*>(innerArchive) + 0x98,
                            sizeof(array));
                        std::memcpy(&limit,
                            static_cast<const std::uint8_t*>(innerArchive) + 0xA0,
                            sizeof(limit));
                        if (ProbeMemoryReadable(array, 0x10)) {
                            std::int32_t count{};
                            std::int32_t capacity{};
                            std::memcpy(&bytes, array, sizeof(bytes));
                            std::memcpy(&count,
                                static_cast<const std::uint8_t*>(array) + 0x08,
                                sizeof(count));
                            std::memcpy(&capacity,
                                static_cast<const std::uint8_t*>(array) + 0x0C,
                                sizeof(capacity));
                            const bool bounded = count >= 8 && count <= PS::WorldCleanupPolicy::MaximumPayloadBytes
                                && capacity >= count
                                && ProbeMemoryReadable(bytes, static_cast<std::size_t>(count));
                            std::uint32_t marker{};
                            if (bounded) std::memcpy(&marker, bytes, sizeof(marker));
                            if (bounded && marker == 0x45564153u) {
                                try {
                                    std::vector<std::uint8_t> original(bytes,
                                        bytes + static_cast<std::size_t>(count));
                                    const auto replaceNativeBuffer = [&](std::vector<std::uint8_t> next) {
                                        (void)PS::WorldBuildingSavePreflight::Parse(next);
                                        if(!RC::Unreal::GMalloc||!*RC::Unreal::GMalloc||!ProbeMemoryWritable(array,0x10)||!ProbeMemoryWritable(static_cast<const std::uint8_t*>(innerArchive)+0xA0,sizeof(limit))
                                            ||std::memcmp(bytes,original.data(),original.size())!=0)throw std::runtime_error("Native world reader changed or its allocator is unavailable");
                                        auto* storage=reinterpret_cast<RC::Unreal::TArray<std::uint8_t>*>(const_cast<void*>(array));static_assert(sizeof(*storage)==0x10);
                                        if(storage->GetData()!=bytes||storage->Num()!=count||storage->Max()!=capacity)throw std::runtime_error("Native world array identity changed");
                                        RC::Unreal::TArray<std::uint8_t> replacement;replacement.SetNumUninitialized(static_cast<std::int32_t>(next.size()));
                                        if(replacement.Num()!=next.size()||!ProbeMemoryWritable(replacement.GetData(),next.size()))throw std::runtime_error("Native world restore allocation did not verify");
                                        std::memcpy(replacement.GetData(),next.data(),next.size());
                                        if(storage->GetData()!=bytes||storage->Num()!=count||storage->Max()!=capacity||std::memcmp(bytes,original.data(),original.size())!=0)
                                            throw std::runtime_error("Native world reader changed while allocating its restore");
                                        *storage=std::move(replacement);
                                        bytes=storage->GetData();count=storage->Num();capacity=storage->Max();limit=count;
                                        std::memcpy(static_cast<std::uint8_t*>(const_cast<void*>(innerArchive))+0xA0,&limit,sizeof(limit));original.swap(next);
                                    };
                                    if(PS::WorldCleanupPolicy::ArchiveEligible(ActiveSpudLoadSlot,loadingListen,position,limit,count)){
                                        try{
                                            const auto runtime=std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));
                                            const auto root=PS::RuneSchemaData::Directory(),directory=PS::WorldBackups::Directory(root,runtime);const auto slot=PS::WorldBackups::Slot(fs::path(ActiveSpudLoadSlot));
                                            const auto view=[&]{return std::string_view(reinterpret_cast<const char*>(original.data()),original.size());};
                                            if(PS::WorldBackups::Enabled(directory)){
                                            if(PS::WorldBackups::ApplyQueued(directory,slot,view(),[&](const std::string& restored){
                                                replaceNativeBuffer(std::vector<std::uint8_t>(restored.begin(),restored.end()));
                                            }))PS::Log<LogLevel::Normal>(STR("[RS-SAVE-004] Selected world snapshot loaded once through the native archive. Its prior payload was backed up; normal world saving remains game-owned.\n"));
                                            if(PS::SaveBackups::Automatic(PS::SaveBackups::Directory(root,runtime)))PS::WorldBackups::Store(directory,slot,view(),"Automatic",{{"Mods",PS::SaveBackups::ActiveMods()},{"LastPlayedUtc",PS::SaveBackups::Now()}});
                                            }
                                            // Always-on RSSaves portable world import + load mirror (independent of Helpy's experimental world toggle).
                                            const auto worldsRoot = PS::RSSavesWorldStore::DefaultRoot();
                                            if (!worldsRoot.empty()) {
                                                const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(ActiveSpudLoadSlot));
                                                if (PS::RSSavesWorldStore::ApplyQueuedWorldImport(worldsRoot, slotUtf8, view(),
                                                        [&](const std::string& imported) {
                                                            replaceNativeBuffer(std::vector<std::uint8_t>(imported.begin(), imported.end()));
                                                        })) {
                                                    PS::Log<LogLevel::Normal>(STR("[RS-SAVE-004] Queued portable world import loaded once into Game Pass world '{}'. Its prior payload was backed up.\n"), ActiveSpudLoadSlot);
                                                }
                                            }
                                            (void)RSSavesWorldMirror(ActiveSpudLoadSlot, original, "Load");
                                        }catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] lane=GamePass world='{}': World snapshot/recovery needs review: {}. Native loading continues.\n"),ActiveSpudLoadSlot,PS::ToWideSafe(error.what()));}
                                    }
                                    auto parsed = PS::WorldBuildingSavePreflight::Parse(
                                        original);
                                    try {
                                        // Never auto-restore kept world buildings on Game Pass load; restoring removed
                                        // buildings is a manual choice in Helpy Save Management (Recovery Vault).
                                        const auto repair=[&]{
                                            if(parsed.pieces.empty())return PS::WorldBuildingSavePreflight::Repair{};
                                            if(!NativeWorldBuildingLoader)throw std::runtime_error("building loader is unavailable for Game Pass world cleanup");
                                            std::unordered_set<std::string> present;for(const auto& piece:parsed.pieces)present.insert(piece.persistenceId);
                                            const auto live=ReadWorldLiveBuildingIds(*NativeWorldBuildingLoader,ActiveSpudLoadSlot,present);
                                            return PS::WorldBuildingSavePreflight::RemoveUnresolved(original,live);
                                        }();
                                        const bool loadEligible = PS::WorldCleanupPolicy::ArchiveEligible(
                                            ActiveSpudLoadSlot,loadingListen,position,limit,count)
                                            && !repair.removedIds.empty()
                                            && repair.removedIds.size()
                                                == repair.removedPersistenceIds.size()
                                            && repair.bytes.size() >= 8
                                            && repair.bytes.size() < original.size();
                                        if (loadEligible) {
                                            const auto verified = PS::WorldBuildingSavePreflight::Parse(
                                                repair.bytes);
                                            const std::unordered_set<std::uint32_t> removed(
                                                repair.removedIds.begin(), repair.removedIds.end());
                                            const std::unordered_set<std::uint32_t> stabilized(
                                                repair.stabilizedIds.begin(), repair.stabilizedIds.end());
                                            bool retainedMatch = verified.pieces.size() + removed.size()
                                                == parsed.pieces.size();
                                            std::size_t retainedIndex = 0;
                                            for (const auto& piece : parsed.pieces) {
                                                if (removed.contains(piece.id)) continue;
                                                if (retainedIndex >= verified.pieces.size()) {
                                                    retainedMatch = false;
                                                    break;
                                                }
                                                const auto& retained = verified.pieces[retainedIndex++];
                                                std::vector<std::uint32_t> expectedLinks;
                                                for (const auto link : piece.links)
                                                    if (!removed.contains(link)) expectedLinks.push_back(link);
                                                const bool expectedForceMax = piece.forceMaxStability
                                                    || stabilized.contains(piece.id);
                                                const auto prefixBytes = piece.forceMaxStabilityOffset - piece.offset;
                                                if (piece.id != retained.id
                                                    || piece.persistenceId != retained.persistenceId
                                                    || expectedLinks != retained.links
                                                    || piece.linksOffset - piece.offset
                                                        != retained.linksOffset - retained.offset
                                                    || retained.forceMaxStability != expectedForceMax
                                                    || std::memcmp(original.data() + piece.offset,
                                                        repair.bytes.data() + retained.offset,
                                                        prefixBytes) != 0) {
                                                    retainedMatch = false;
                                                    break;
                                                }
                                            }
                                            retainedMatch = retainedMatch
                                                && retainedIndex == verified.pieces.size();
                                            const bool writable = retainedMatch
                                                && ProbeMemoryWritable(array, 0x10)
                                                && ProbeMemoryWritable(static_cast<const std::uint8_t*>(innerArchive) + 0xA0, sizeof(limit))
                                                && ProbeMemoryWritable(bytes,
                                                    static_cast<std::size_t>(count));
                                            const std::uint8_t* currentBytes{};
                                            std::int32_t currentCount{};
                                            std::int32_t currentCapacity{};
                                            if (writable) {
                                                std::memcpy(&currentBytes, array,
                                                    sizeof(currentBytes));
                                                std::memcpy(&currentCount,
                                                    static_cast<const std::uint8_t*>(array) + 0x08,
                                                    sizeof(currentCount));
                                                std::memcpy(&currentCapacity,
                                                    static_cast<const std::uint8_t*>(array) + 0x0C,
                                                    sizeof(currentCapacity));
                                            }
                                            if (writable && currentBytes == bytes
                                                && currentCount == count
                                                && currentCapacity == capacity
                                                && std::memcmp(bytes, original.data(),
                                                    original.size()) == 0) {
                                                const bool rssavesBackedUp = RSSavesWorldMirror(ActiveSpudLoadSlot, original, "Before cleanup");
                                                const auto backup=BackupWorldBuildingPayload(ActiveSpudLoadSlot,original,/*enteringWorld=*/true);
                                                std::memcpy(const_cast<std::uint8_t*>(bytes),
                                                    repair.bytes.data(), repair.bytes.size());
                                                const auto repairedCount = static_cast<std::int32_t>(
                                                    repair.bytes.size());
                                                const auto repairedLimit = static_cast<std::int64_t>(
                                                    repairedCount);
                                                std::memcpy(static_cast<std::uint8_t*>(
                                                    const_cast<void*>(array)) + 0x08,
                                                    &repairedCount, sizeof(repairedCount));
                                                std::memcpy(static_cast<std::uint8_t*>(
                                                    const_cast<void*>(innerArchive)) + 0xA0,
                                                    &repairedLimit, sizeof(repairedLimit));
                                                RSSavesWorldKeepBuildings(ActiveSpudLoadSlot, repair.removedPieces);
                                                const auto backupLabel = !backup.empty() ? backup.filename().wstring()
                                                    : (rssavesBackedUp ? L"RSSaves rolling backup" : L"not created");
                                                std::string compactWorldAttr;
                                                std::string primaryMod;
                                                try {
                                                    const auto slotUtf8 = PS::RSSavesWorldStore::WideToUtf8(ActiveSpudLoadSlot);
                                                    const auto rtStr = std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));
                                                    const auto bRef = PS::RSSavesWorldStore::WideToUtf8(backupLabel);
                                                    const auto worldEv = PS::SaveCleanupAttribution::BuildWorldBuildingEvent(
                                                        slotUtf8, slotUtf8, rtStr, repair.removedPersistenceIds,
                                                        PS::SaveCleanupAttribution::LoadCatalog(), !repair.removedPieces.empty(), bRef);
                                                    primaryMod = PS::SaveCleanupAttribution::PrimaryModForNotice(worldEv.ModCounts);
                                                    compactWorldAttr = PS::SaveCleanupAttribution::FormatCompactSummary(worldEv);
                                                    PS::SaveCleanupAttribution::RecordCleanupEvent(worldEv);
                                                } catch (...) {}
                                                WorldCleanupReceipt.Record(ActiveSpudLoadSlot, removed.size(), primaryMod, compactWorldAttr);
                                                PS::ConsoleNotice(STR(
                                                    "[RuneSchema] [summary] Save cleanup | world='{}' | missing building IDs removed={} | retained={} | stabilized={} | kept={} | {} | backup='{}'.\n"),
                                                    ActiveSpudLoadSlot, removed.size(),
                                                    verified.pieces.size(), stabilized.size(), repair.removedPieces.size(),
                                                    PS::ToWideSafe(compactWorldAttr.empty() ? "mods=unknown" : compactWorldAttr),
                                                    backupLabel);
                                            } else {
                                                PS::CodedLog<RC::LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupBufferChanged,STR(
                                                    "[SAVE-CLEANUP][BUILDINGS][SKIPPED] lane=GamePass world='{}': Native buffer changed during validation; world unchanged.\n"),
                                                    ActiveSpudLoadSlot);
                                            }
                                        } else if (!repair.removedIds.empty()) {
                                            PS::CodedLog<RC::LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupContractUnsafe,STR(
                                                "[SAVE-CLEANUP][BUILDINGS][SKIPPED] lane=GamePass world='{}': World load contract was not safe for repair; world unchanged.\n"),
                                                ActiveSpudLoadSlot);
                                        } else {
                                            // One quiet confirmation per slot, not a line per frame/re-entry.
                                            static std::mutex checkedMutex;
                                            static std::unordered_set<std::wstring> checkedSlots;
                                            bool first=false;
                                            {std::lock_guard lock(checkedMutex);first=checkedSlots.insert(ActiveSpudLoadSlot).second;}
                                            if(first)PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                                                "[RuneSchema] [SAVE-CLEANUP][BUILDINGS][CHECKED] world='{}' | records={} | unresolved=0 | unchanged.\n"),
                                                ActiveSpudLoadSlot,parsed.pieces.size());
                                        }
                                    } catch (const std::exception& error) {
                                        PS::CodedLog<RC::LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupRepairFailed,STR(
                                            "[SAVE-CLEANUP][BUILDINGS][SKIPPED] lane=GamePass world='{}': World unchanged: {}.\n"),
                                            ActiveSpudLoadSlot, PS::ToWideSafe(error.what()));
                                    }
                                } catch (const std::exception& error) {
                                    PS::CodedLog<RC::LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupValidationFailed,STR(
                                        "[SAVE-CLEANUP][BUILDINGS][SKIPPED] lane=GamePass world='{}': World data could not be validated: {}.\n"),
                                        ActiveSpudLoadSlot, PS::ToWideSafe(error.what()));
                                }
                            }
                        }
                    }
                }
            }
        }
        NativeSpudDeserializeProbe.call<void>(state, archive, loadingListen,
            context, callback);
    }

    void InstallNativeSpudDeserializeProbe()
    {
        auto* routine=PS::NativeExecutableDiscovery::Resolve(PS::NativeHookPatterns::GamePassSpudDeserialize);
        const auto installed = routine && PS::InstallInlineHook(NativeSpudDeserializeProbe,
            routine, reinterpret_cast<void*>(&NativeSpudDeserializeGuarded));
        if (installed && NativeSpudLoadSlotReady)
            PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                "[RuneSchema] [SAVE-CLEANUP][BUILDINGS] Game Pass world cleanup is ready.\n"));
        else {
            const wchar_t* missingHook = (!NativeSpudLoadSlotReady && !installed) ? L"GamePassSpudLoad + GamePassSpudDeserialize"
                : (!NativeSpudLoadSlotReady ? L"GamePassSpudLoad" : L"GamePassSpudDeserialize");
            PS::CodedLog<RC::LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupHookUnavailable,STR(
                "[SAVE-CLEANUP][BUILDINGS][GAMEPASS-UNAVAILABLE] lane=GamePass failed_hook={}: Required world hooks could not be installed; saves will not be changed.\n"),
                missingHook);
        }
    }

    void ProbeGamePassWorldSaveFunctions(DragonWilds::DragonWildsBuildingModLoader* buildingLoader)
    {
        if (PS::Storefront::Current() != PS::Storefront::Kind::GamePass) return;
        NativeWorldBuildingLoader = buildingLoader;
        auto* loadFn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
            nullptr, nullptr, TEXT("/Script/SPUD.SpudSubsystem:LoadGame"));
        (void)InstallNativeSpudLoadGameProbe(PS::NativeHookPatterns::GamePassSpudLoad, loadFn);
        InstallNativeSpudDeserializeProbe();
    }

    using ModIdentity=PS::ModIdentity::Record;
    ModIdentity ReadModIdentity(const fs::path& root,const RC::StringType& folder) {
        ModIdentity result;result.Id=RC::to_string(folder);result.Name=result.Id;
        const auto file=root/"ID.txt";if(!fs::exists(file))return result;
        return PS::ModIdentity::Parse(PS::ConfigFiles::Read(file,64*1024),result.Id);
    }

    // ID.txt and mod.json are read once per boot rather than once per
    // lifecycle phase; a processed auto-reload drops both caches. A failed
    // identity read is not kept, so it is retried and reported every phase.
    DragonWilds::LoaderBootCache::Snapshot<fs::path::string_type,ModIdentity>& ModIdentityCache() {
        static DragonWilds::LoaderBootCache::Snapshot<fs::path::string_type,ModIdentity> cache;
        return cache;
    }
    DragonWilds::LoaderBootCache::Snapshot<fs::path::string_type,std::optional<nlohmann::json>>& ModMetadataCache() {
        static DragonWilds::LoaderBootCache::Snapshot<fs::path::string_type,std::optional<nlohmann::json>> cache;
        return cache;
    }
    ModIdentity CachedModIdentity(const fs::path& root,const RC::StringType& folder) {
        auto key=root.native();key.push_back(L'|');key.append(folder);
        return ModIdentityCache().Get(key,[&]{return ReadModIdentity(root,folder);});
    }
    // Throws when the metadata could not be read, like PS::ModManager::Metadata.
    nlohmann::json CachedModMetadata(const fs::path& root) {
        auto cached=ModMetadataCache().Get(root.native(),[&]()->std::optional<nlohmann::json> {
            try {return PS::ModManager::Metadata(root);} catch(...) {return std::nullopt;}
        });
        if(!cached)throw std::runtime_error("mod metadata is unavailable");
        return std::move(*cached);
    }
    void ForgetModMetadata() {ModIdentityCache().Invalidate();ModMetadataCache().Invalidate();}
}

namespace
{
    struct PendingAutoReload
    {
        fs::path FilePath;
        std::string FolderType;
        RC::StringType ModName;
        fs::path ModsRoot;
        std::chrono::steady_clock::time_point LastEvent;
    };

    std::mutex AutoReloadMutex;
    std::vector<PendingAutoReload> PendingAutoReloads;
    RC::Unreal::Hook::GlobalCallbackId AutoReloadCallbackId = RC::Unreal::Hook::ERROR_ID;
    std::atomic<bool> AutoReloadWorkPending{false};
    bool AutoReloadActive = false;
    std::function<void()> EnsureAutoReloadTickLocked;
}

namespace DragonWilds {
    DragonWildsMainLoader::DragonWildsMainLoader() {
        PS::StartupTrace::Begin(PS::HostServices::ExportsDirectory() / "startup");
        PS::StartupTrace::Mark("construct loaders begin");
        CreateLoaders();
        PS::StartupTrace::Mark("construct loaders complete");
    }

    DragonWildsMainLoader::~DragonWildsMainLoader()
    {
        Shutdown();
    }

    void DragonWildsMainLoader::Shutdown()
    {
        // Called early by the host so loader callbacks stop before plugins unload.
        if (m_shutdownComplete) return;
        m_shutdownComplete = true;
        PS::StartupTrace::Mark("shutdown begin");
        StopAll();
        // Loaders must die before their registry.
        m_loaders.clear();
        m_stringLoader = nullptr;
        m_buildingLoader = nullptr;
        m_spawnLoader = nullptr;
        m_regionLoader = nullptr;
        m_rawTableLoader = nullptr;
        PS::StartupTrace::Mark("shutdown complete");
    }

    void DragonWildsMainLoader::StopAll()
    {
        // Idempotent: every step checks its handle and clears it.
        if (m_selectedWorldLoadFunction && m_selectedWorldLoadHookId)
            m_selectedWorldLoadFunction->UnregisterHook(m_selectedWorldLoadHookId);
        if (m_selectedWorldLoadFunction && m_selectedWorldLoadPostHookId)
            m_selectedWorldLoadFunction->UnregisterHook(m_selectedWorldLoadPostHookId);
        m_selectedWorldLoadHookId = 0;
        m_selectedWorldLoadPostHookId = 0;
        m_selectedWorldLoadFunction = nullptr;
        if (m_cleanupLoadMapPreId != Hook::ERROR_ID) Hook::UnregisterCallback(m_cleanupLoadMapPreId);
        if (m_cleanupLoadMapPostId != Hook::ERROR_ID) Hook::UnregisterCallback(m_cleanupLoadMapPostId);
        m_cleanupLoadMapPreId = Hook::ERROR_ID;
        m_cleanupLoadMapPostId = Hook::ERROR_ID;
        StopWorldBuildingMenuRetries();
        // Game Pass SPUD hooks: remove the slot hook before the archive hook.
        NativeSpudLoadSlotReady = false;
        NativeSpudLoadGameProbe = {};
        NativeSpudDeserializeProbe = {};
        PrepareNativeWorldCleanup = {};
        FinishNativeWorldCleanup = {};
        NativeWorldBuildingLoader = nullptr;
        // Stop the watcher before destroying its consumers.
        m_fileWatcher.reset();
        m_logicPakBridge.Stop();
        DatatableSerialize_Hook = {};
        GameInstanceInit_Hook = {};
        GetPakFolders_Hook = {};
        DatatableSerializeCallbacks.clear();
        GameInstanceInitCallbacks.clear();
        PS::NetworkIdentityBootstrap::Stop();
        PS::ServerFilterStartup::Stop();
        m_worldComponents.Stop();
        PS::PluginHost::SetServerTransport({});
        m_registryBridge.Stop();
        DragonWildsRegistryLoader::StopBackgroundPakCensus();
        m_dataRegistrar.Shutdown();
        m_characterEntryRecovery.Shutdown();

        // A callback that is running has swapped its id out; it removes itself.
        Hook::GlobalCallbackId autoReloadId = Hook::ERROR_ID;
        {
            std::scoped_lock lock{AutoReloadMutex};
            AutoReloadActive = false;
            EnsureAutoReloadTickLocked = {};
            autoReloadId = std::exchange(AutoReloadCallbackId, Hook::ERROR_ID);
            PendingAutoReloads.clear();
            AutoReloadWorkPending.store(false, std::memory_order_release);
        }
        if (autoReloadId != Hook::ERROR_ID)
            Hook::UnregisterCallback(autoReloadId);
        if (m_coreStartupCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_coreStartupCallbackId);
        m_coreStartupCallbackId = Hook::ERROR_ID;
        if (m_dedicatedServerReadyCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_dedicatedServerReadyCallbackId);
        m_dedicatedServerReadyCallbackId = Hook::ERROR_ID;
    }

    void DragonWildsMainLoader::PreInitialize(bool sisterContentEnabled)
    {
        SisterContentRoots.clear();
        if (sisterContentEnabled) {
            try { SisterContentRoots = PS::SisterContent::Discover(GetModsPath()); }
            catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR("[SISTER-CONTENT][SKIPPED] Discovery failed: {}.\n"),
                    PS::ToWideSafe(error.what()));
            }
        }
        PluginContentRoots.clear();
        try {
            const auto runeSchemaRoot=fs::path(PS::HostServices::WorkingDirectory())/"Mods"/"RuneSchema";
            std::vector<std::string> notes;
            const auto plugins=PS::PluginCatalog::DiscoverRuntime(runeSchemaRoot);
            for (const auto& entry : PS::PluginCatalog::ContentRoots(plugins, GetModsPath(), &notes)) {
                const auto key=PS::ModFolderLayout::FoldAscii(entry.Id);
                if (std::any_of(SisterContentRoots.begin(), SisterContentRoots.end(), [&](const auto& sister) {
                        return PS::ModFolderLayout::FoldAscii(RC::to_string(sister.Name)) == key; })) {
                    notes.push_back(entry.Id + ": plugin content skipped: a UE4SS sister mod already owns this identity");
                    continue;
                }
                PluginContentRoots.push_back({fs::path(entry.Id).native(), entry.Path});
                PS::Log<LogLevel::Normal>(STR("[PLUGIN-CONTENT][REGISTERED] {}: {}\n"),
                    PS::ToWideSafe(entry.Id), entry.Path.native());
            }
            for (const auto& note : notes)
                PS::Log<LogLevel::Warning>(STR("[PLUGIN-CONTENT][SKIPPED] {}.\n"), PS::ToWideSafe(note));
        } catch (const std::exception& error) {
            PluginContentRoots.clear();
            PS::Log<LogLevel::Warning>(STR("[PLUGIN-CONTENT][SKIPPED] Discovery failed: {}.\n"),
                PS::ToWideSafe(error.what()));
        }
        const auto& settings=PS::PSConfig::Get()->GetSettings();
        if (PS::NativePersistencePolicy::BypassRequested(PS::Storefront::IsDedicatedServer(),
                settings.persistence.allowCorruptCharacterEntry,settings.quickLaunch.mode))
            m_characterEntryRecovery.Initialize();
        HookDatatableSerialize();
        SetupAlternativePakPathReader();
    }

    void DragonWildsMainLoader::Initialize()
	{
        m_readiness.MarkUnrealReady();
        // Some WinGDK builds do not materialize the DataTable CDO/vtable during
        // PreInitialize. Retry once Unreal is ready, without duplicating a hook
        // that was already installed successfully.
        if (DatatableSerializeCallbacks.empty())
            HookDatatableSerialize();
        if (!PS::Storefront::IsDedicatedServer())
            HookGameInstanceInit();
        else
        {
            Hook::FCallbackOptions serverOptions{};
            serverOptions.OwnerModName=TEXT("RuneSchema");
            serverOptions.HookName=TEXT("DedicatedServerRegistryReady");
            m_dedicatedServerReadyCallbackId=Hook::RegisterInitGameStatePostCallback(
                [this](Hook::TCallbackIterationData<void>&,AGameModeBase* gameMode) {
                    PS::DeferredHookCleanup::Scope cleanupScope;
                    if (m_dedicatedServerReadyCallbackId == Hook::ERROR_ID || !gameMode || !gameMode->GetWorld()) return;
                    m_dedicatedServerWorldReady.store(true,std::memory_order_release);
                    // A failure below runs StopAll inside this callback; unregistering
                    // a running callback waits on itself, so hide the id meanwhile.
                    const auto running=std::exchange(m_dedicatedServerReadyCallbackId,Hook::ERROR_ID);
                    if (InitCore()) {
                        m_coreStartupComplete.store(true,std::memory_order_release);
                        SetupGameInstanceInitLoadersOnce();
                        PS::DeferredHookCleanup::Retire(running);
                    } else if (m_coreStartupFailed.load(std::memory_order_acquire)) {
                        PS::DeferredHookCleanup::Retire(running);
                    } else {
                        m_dedicatedServerReadyCallbackId=running;
                    }
                },serverOptions);
            if (m_dedicatedServerReadyCallbackId==Hook::ERROR_ID) {
                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-006","Error","Blocked",
                    "Dedicated-server registry boundary unavailable",
                    "InitGameState callback installation failed; authoritative registration remains inactive to protect unsettled server state.",
                    "InitGameState","Application"))
                    PS::Log<LogLevel::Error>(STR(
                        "[SERVER][REGISTRY-DEFERRED][UNAVAILABLE] InitGameState boundary could not be installed; authoritative registration will remain inactive rather than mutate an unsettled server subsystem.\n"));
            }
            else
                PS::Log<LogLevel::Normal>(STR(
                    "[SERVER][REGISTRY-DEFERRED] Runtime cloning and registration will begin after the dedicated server reaches InitGameState.\n"));
        }
        // GameInstance::Init and the optional DataTable hook remain the earliest
        // paths.  A game-thread tick is the storefront-agnostic fallback.  It
        // avoids initializing loaders in on_unreal_init before their target
        // assets/tables are ready, while still completing before a player can
        // select and deserialize a character.
        if (m_coreStartupComplete.load(std::memory_order_acquire)) {
            if (!PS::Storefront::IsDedicatedServer()
                || m_dedicatedServerWorldReady.load(std::memory_order_acquire))
                SetupGameInstanceInitLoadersOnce();
        } else if (!m_coreStartupFailed.load(std::memory_order_acquire)) {
            Hook::FCallbackOptions startupOptions{};
            startupOptions.OwnerModName=TEXT("RuneSchema");
            startupOptions.HookName=TEXT("CoreStartupFallback");
            m_coreStartupCallbackId=Hook::RegisterEngineTickPostCallback(
                [this](Hook::TCallbackIterationData<void>&,UEngine*,float,bool) {
                    PS::DeferredHookCleanup::Scope cleanupScope;
                    if (m_coreStartupCallbackId == Hook::ERROR_ID) return;
                    // A failure below runs StopAll inside this callback; unregistering
                    // a running callback waits on itself, so hide the id meanwhile.
                    const auto running=std::exchange(m_coreStartupCallbackId,Hook::ERROR_ID);
                    if(m_coreStartupComplete.load(std::memory_order_acquire)
                        || InitCore()) {
                        m_coreStartupComplete.store(true,std::memory_order_release);
                        // GameInstance::Init may already have completed before the
                        // game-thread readiness fallback finished InitCore.  In
                        // that race the inline hook cannot fire again, so enter
                        // the GameInstance loader phase here as well.  The atomic
                        // once gate keeps the normal hook and this fallback from
                        // ever running registration twice.
                        if (!PS::Storefront::IsDedicatedServer()
                            || m_dedicatedServerWorldReady.load(std::memory_order_acquire))
                            SetupGameInstanceInitLoadersOnce();
                        PS::DeferredHookCleanup::Retire(running);
                    } else if(m_coreStartupFailed.load(std::memory_order_acquire)) {
                        PS::DeferredHookCleanup::Retire(running);
                    } else {
                        m_coreStartupCallbackId=running;
                    }
                },startupOptions);
            if(m_coreStartupCallbackId==Hook::ERROR_ID)
                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-007","Error","Blocked",
                    "Core startup fallback unavailable","Game-thread startup callback installation failed.",
                    "CoreStartupFallback","Application"))
                    PS::Log<LogLevel::Error>(STR("[DEGRADED][CORE] Game-thread startup fallback could not be installed.\n"));
        }
        PS::StartupTrace::Mark("UE4SS readiness published; awaiting engine lifecycle event");
        SetupAutoReload();
	}

    void DragonWildsMainLoader::AutoReload(const std::filesystem::path& filePath)
    {
        if (!PS::JsonHelpers::IsJsonDefinition(filePath) || PS::JsonHelpers::IsIgnoredDefinitionName(filePath))
        {
            return;
        }

        auto it = std::find_if(filePath.begin(), filePath.end(),
            [](const auto& p) { return p == "RuneSchema"; });

        if (it == filePath.end() || std::distance(it, filePath.end()) < 4)
        {
            return;
        }

        std::advance(it, 1);
        fs::path modsRoot;
        for (auto part = filePath.begin(); ; ++part) { modsRoot /= *part; if (part == it) break; }
        std::advance(it, 1);
        auto modName = it->native();

        std::advance(it, 1);
        auto folderType = PS::ModFolderLayout::AsciiLower(it->string());
        const bool supportedFolder = folderType == "players" || folderType == "nameplates"
            || std::any_of(m_loaders.begin(), m_loaders.end(), [&](const auto& loader) {
                return PS::ModFolderLayout::EqualsInsensitive(loader->GetModFolderType(), folderType);
            });
        if (!supportedFolder) return;

        // Every event, even one for a still-empty file, restarts the quiet period; content is checked when it is due.
        {
            std::scoped_lock lock{AutoReloadMutex};
            PS::AutoReloadScope::Enqueue(PendingAutoReloads,
                PendingAutoReload{ filePath, folderType, modName, modsRoot, std::chrono::steady_clock::now() },
                [](const PendingAutoReload& queued, const PendingAutoReload& incoming) {
                    return queued.FolderType == incoming.FolderType
                        && PS::AutoReloadScope::Key(queued.FilePath, queued.FolderType, queued.ModsRoot)
                            == PS::AutoReloadScope::Key(incoming.FilePath, incoming.FolderType, incoming.ModsRoot);
                });
            AutoReloadWorkPending.store(true, std::memory_order_release);
            if (AutoReloadActive && EnsureAutoReloadTickLocked)
                EnsureAutoReloadTickLocked();
        }

    }

    void DragonWildsMainLoader::IterateModsFolder(const std::function<void(const std::filesystem::path&, const RC::StringType&)>& callback)
    {
        const auto modsPath = GetModsPath();
        const auto visit = [&](const auto& load) {
            for (const auto& name : m_orderedMods) load(modsPath / name, name);
            for (const auto& root : SisterContentRoots) load(root.Content, root.Name);
            for (const auto& root : PluginContentRoots) load(root.Content, root.Name);
        };
        if (!m_orderResolved) {
            std::vector<RC::StringType> discovered;
            if (fs::exists(modsPath))
                for (const auto& entry : fs::directory_iterator(modsPath))
                    if (PS::ModFolderLayout::LooksLikeRuneSchemaMod(entry.path()))
                        discovered.push_back(entry.path().filename().native());
            m_orderedMods = ModLoadOrder::Resolve(modsPath, discovered);
            m_orderResolved = true;
            nlohmann::json enabledMods=nlohmann::json::array();
            visit([&](const fs::path& path, const RC::StringType& folder) {
                const auto id=RC::to_string(folder);std::string name=id,version,website,modId;
                try{
                    const auto metadata=CachedModMetadata(path);
                    if(metadata.contains("name")&&PS::ServerModList::Text(metadata["name"],256)&&metadata["name"]!="")name=metadata["name"].get<std::string>();
                    if(metadata.contains("version")&&PS::ServerModList::Text(metadata["version"],64))version=metadata["version"].get<std::string>();
                    if(metadata.contains("modId")&&PS::ServerModList::Text(metadata["modId"],128)&&metadata["modId"]!="")modId=metadata["modId"].get<std::string>();
                    if(metadata.contains("website")&&metadata["website"].is_string()&&PS::ModDownloadLink::Valid(metadata["website"].get_ref<const std::string&>()))website=metadata["website"].get<std::string>();
                }catch(...){}
                enabledMods.push_back({{"Id",id},{"Name",name},{"Version",version}});
                if(!modId.empty())enabledMods.back()["ModId"]=modId;
                if(!website.empty())enabledMods.back()["Website"]=website;
                PS::StartupTrace::Mark("mod order: " + id);
            });
            try{m_registryBridge.SetEnabledMods(enabledMods);}
            catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RS-NET-005] Enabled-mod list unavailable: {}. Content loading continues.\n"),PS::ToWideSafe(error.what()));}
        }
        visit(callback);
    }

    void DragonWildsMainLoader::SetupPostEngineInitLoaders()
    {
        PS::StartupTrace::Mark("PostEngineInit begin");
        {
            PropertyHelper::ReferenceCacheScope referenceCache;
            PS::LoaderSummaryScope summaryScope("PostEngineInit");
            InitializeMods(EEngineLifecyclePhase::PostEngineInit);
            LoadMods(EEngineLifecyclePhase::PostEngineInit);
        }
        SetupLogicPakBridge();
        if(m_spawnLoader&&PS::PSConfig::Get()->ItemDeliveryMode()!="off")
            IterateModsFolder([&](const fs::path& path,const RC::StringType& owner){
                m_spawnLoader->RegisterItemDeliverySource(path,owner);
            });
        if(auto ready=std::move(m_modsReady))ready();
        PS::StartupTrace::Mark("PostEngineInit complete");
    }

    void DragonWildsMainLoader::SetupLogicPakBridge()
    {
        if (PS::Storefront::IsDedicatedServer()) return;
        std::vector<std::pair<fs::path,std::string>> mods;
        IterateModsFolder([&](const fs::path& path,const RC::StringType& owner) {
            mods.emplace_back(path,RC::to_string(owner));
        });
        m_logicPakBridge.Start(mods);
    }

    void DragonWildsMainLoader::SetupGameInstanceInitLoadersOnce()
    {
        bool expected=false;
        if (!m_gameInstanceLoadersStarted.compare_exchange_strong(expected,true)) return;
        SetupGameInstanceInitLoaders();
    }

    void DragonWildsMainLoader::SetupWorldBuildingCleanup()
    {
        const auto& cleanup=PS::PSConfig::Get()->GetSettings().persistence;
        m_sessionBlanketCleanup=cleanup.blanketCleanup;m_cleanupThread=GetCurrentThreadId();
        PrepareNativeWorldCleanup=[this](std::wstring_view slot,bool listen){
            if(GetCurrentThreadId()!=m_cleanupThread)return;
            PrepareWorldSaveCleanup(slot,listen,true);
        };
        FinishNativeWorldCleanup=[this]{if(GetCurrentThreadId()==m_cleanupThread)m_cleanupPrepared=false;};
        if(PS::Storefront::Current()!=PS::Storefront::Kind::GamePass) {
            try {SetupSelectedWorldBuildingCleanup();}
            catch(const std::exception& error) {
                PS::CodedLog<LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupHookUnavailable,STR(
                    "[SAVE-CLEANUP][ENTRY-HOOK][UNAVAILABLE] Selected-world hook unavailable: {}. No blanket sweep was substituted.\n"),PS::ToWideSafe(error.what()));
            }
        }
        Hook::FCallbackOptions loadOptions{};loadOptions.OwnerModName=TEXT("RuneSchema");loadOptions.HookName=TEXT("SaveCleanupEntryPolicy");
        m_cleanupLoadMapPreId=Hook::RegisterLoadMapPreCallback(
            [this](auto&,UEngine*,FWorldContext& context,FURL url,UPendingNetGame* pending,FString&) {
                if(GetCurrentThreadId()!=m_cleanupThread)return;
                const auto map=ReadProbeFString(&url.Map);
                if(!PS::WorldCleanupPolicy::NativeGameplayMap(map)){m_cleanupPrepared=false;WorldCleanupReceipt.Begin({});WorldCleanupReceiptWorld.Reset();return;}
                if(WorldCleanupReceipt.Bound())WorldCleanupReceipt.Begin({});
                WorldCleanupReceipt.Entering(context.GetThisCurrentWorld().Get());WorldCleanupReceiptWorld.Reset();
                // Direct joins/new worlds may have no local SPUD file-read boundary.
                // Character cleanup can still run; an already-read world file is not replaced.
                if(!m_cleanupPrepared)PrepareWorldSaveCleanup({},pending!=nullptr,false);
            },loadOptions);
        loadOptions.HookName=TEXT("SaveCleanupEntryPolicyFinished");
        m_cleanupLoadMapPostId=Hook::RegisterLoadMapPostCallback(
            [this](auto&,auto*,FWorldContext& context,auto&&...){if(GetCurrentThreadId()==m_cleanupThread){m_cleanupPrepared=false;auto* world=context.GetThisCurrentWorld().Get();WorldCleanupReceipt.Entered(world);WorldCleanupReceiptWorld.Assign(world);}},loadOptions);
        if(m_cleanupLoadMapPreId==Hook::ERROR_ID||m_cleanupLoadMapPostId==Hook::ERROR_ID)
            PS::CodedLog<LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupHookUnavailable,STR(
                "[SAVE-CLEANUP][ENTRY-HOOK][PARTIAL] Map entry callbacks are unavailable; only verified native load boundaries can apply cleanup.\n"));
        PS::Log<LogLevel::Normal>(STR(
            "[SAVE-CLEANUP][ENTRY-SCOPED] Startup folder sweeps disabled. Blanket fallback={} | policy changes at {}.\n"),
            cleanup.blanketCleanup,cleanup.cleanupOnWorldEntry?TEXT("next world entry"):TEXT("next game launch"));
    }

    void DragonWildsMainLoader::SetupSelectedWorldBuildingCleanup()
    {
        auto* function=UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
            nullptr,nullptr,TEXT("/Script/SPUD.SpudSubsystem:LoadGame"));
        DragonWilds::ReflectedContract::Frame(function);
        auto* slot=CastField<FStrProperty>(function->FindProperty(FName(TEXT("SlotName"),FNAME_Find)));
        auto* listen=CastField<FBoolProperty>(function->FindProperty(FName(TEXT("bClientLoadingListen"),FNAME_Find)));
        if(!DragonWilds::ReflectedContract::Input(slot,function)||slot->GetElementSize()!=sizeof(FString)
            ||!DragonWilds::ReflectedContract::Input(listen,function))
            throw std::runtime_error("native world-load parameters are unavailable");
        const auto id=PS::RegisterNativePreHook(function,
            [this,slot,listen,thread=GetCurrentThreadId()](UnrealScriptFunctionCallableContext& context,void*) {
                auto* parameters=context.TheStack.Locals();
                if(GetCurrentThreadId()!=thread||!context.Context||!parameters)return;
                try {
                    const auto value=slot->GetPropertyValue(slot->ContainerPtrToValuePtr<void>(parameters));
                    const auto name=ReadProbeFString(&value);
                    const auto networkLoad=listen->GetPropertyValue(listen->ContainerPtrToValuePtr<void>(parameters));
                    m_cleanupPrepared=false;PrepareWorldSaveCleanup(name,networkLoad,true);
                }catch(const std::exception& error) {
                    PS::CodedLog<LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupRepairFailed,STR(
                        "[SAVE-CLEANUP][ENTRY][SKIPPED] Native entry preflight could not complete: {}. Check the per-file cleanup and backup diagnostics.\n"),PS::ToWideSafe(error.what()));
                }
            });
        if(!id)throw std::runtime_error("native world-load pre-hook could not be registered");
        m_selectedWorldLoadFunction=function;m_selectedWorldLoadHookId=id;
        m_selectedWorldLoadPostHookId=PS::RegisterNativePostHook(function,
            [this,thread=GetCurrentThreadId()](auto&,void*){if(GetCurrentThreadId()==thread)m_cleanupPrepared=false;});
        // UPersistenceSubsystem::LoadGameFromSaveGame invokes USpudSubsystem::LoadGame directly in C++,
        // bypassing the UnrealScript thunk. Attach the verified native C++ entry hook as well so Steam
        // and dedicated-server world loads always run preflight before SPUD opens the .sav file.
        const auto nativeSource = InstallNativeSpudLoadGameProbe(PS::NativeHookPatterns::SteamSpudLoad, function);
        if (!NativeSpudLoadSlotReady) {
            PS::CodedLog<LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupHookUnavailable, STR(
                "[SAVE-CLEANUP][ENTRY-HOOK][PARTIAL] Native C++ USpudSubsystem::LoadGame hook could not be installed (script=true, native=false); C++ world loads (including dedicated servers) may bypass building preflight.\n"));
        } else if (PS::Storefront::IsDedicatedServer()) {
            PS::ConsolidatedLog<LogLevel::Normal>(STR(
                "[RuneSchema] [SAVE-CLEANUP][ON-DEMAND][READY] Dedicated-server world preflight attached to native LoadGame (source={}).\n"),
                nativeSource);
        }
        PS::Log<LogLevel::Normal>(STR(
            "[SAVE-CLEANUP][ON-DEMAND][READY] Selected-world preflight attached to native LoadGame (script=true, native={}, source={}); character preflight and backups remain active.\n"),
            NativeSpudLoadSlotReady ? TEXT("true") : TEXT("false"), nativeSource);
    }

    void DragonWildsMainLoader::PrepareWorldSaveCleanup(std::wstring_view slot,bool clientLoadingListen,bool beforeWorldRead)
    {
        if(GetCurrentThreadId()!=m_cleanupThread||m_cleanupPrepared)return;
        m_cleanupPrepared=true;
        clientLoadingListen=PS::WorldCleanupPolicy::RemoteWorldLoad(clientLoadingListen,PS::Storefront::IsDedicatedServer(),beforeWorldRead);
        if(beforeWorldRead)WorldCleanupReceipt.Begin(!clientLoadingListen?std::wstring(slot):std::wstring{});
        if(beforeWorldRead&&!clientLoadingListen&&!PS::WorldCleanupPolicy::LocalSlotEligible(slot,false)) {
            PS::CodedLog<LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupContractUnsafe,STR(
                "[SAVE-CLEANUP][ENTRY][UNIDENTIFIED] Native slot could not be verified; no folder sweep or world replacement was authorized.\n"));
            return;
        }
        bool blanket=false;
        try {
            const auto directory=PS::HostServices::SettingsDirectory();
            const auto ini=directory/"settings.ini";
            const auto pending=PS::SettingsStore::Parse(fs::exists(ini)?ini:directory/"settings.jsonc",fs::exists(ini));
            blanket=PS::WorldCleanupPolicy::BlanketAtEntry(m_sessionBlanketCleanup,
                pending.Settings.persistence.blanketCleanup,pending.Settings.persistence.cleanupOnWorldEntry);
            m_sessionBlanketCleanup=blanket;
        }catch(const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[SAVE-CLEANUP][POLICY][DEFERRED] Cleanup settings could not be verified: {}. No blanket sweep was authorized.\n"),PS::ToWideSafe(error.what()));
        }
        try {
            if(blanket)m_dataRegistrar.CleanLocalCharacterSaves();
            else if(!PS::Storefront::IsDedicatedServer()
                &&PS::Storefront::CurrentNativeLane()!=PS::Storefront::NativeLane::GamePassNative) {
                const auto selected=ReadNativeSelectedCharacter();
                m_dataRegistrar.CleanLocalCharacterSaves(selected.Name,selected.Guid);
            }
        }catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[SAVE-CLEANUP][CHARACTERS][SKIPPED] Character cleanup incomplete: {}. No broader scope was substituted; native loading continues.\n"),PS::ToWideSafe(error.what()));}
        if(clientLoadingListen)return;
        if(beforeWorldRead&&PS::Storefront::Current()!=PS::Storefront::Kind::GamePass)try{
            const auto runtime=std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));const auto root=PS::RuneSchemaData::Directory();
            const auto worldBackupDir=PS::WorldBackups::Directory(root,runtime);
            const auto slotKey=PS::WorldBackups::Slot(fs::path(slot));
            const auto target=ResolveSelectedWorldSaveTarget(slot).Target;
            if(PS::WorldBackups::Enabled(worldBackupDir)&&!target.empty()&&fs::is_regular_file(target)){
                const auto prev=PS::CacheBundleIO::Read(target,PS::WorldBackups::MaximumWorldBytes);
                if(PS::WorldBackups::ApplyQueued(worldBackupDir,slotKey,prev,[&](const std::string& restored){
                    PS::CacheBundleIO::Publish(target,restored);
                })){
                    PS::ConsoleNotice(STR("[RuneSchema] [RS-SAVE-004] Applied queued world restore for world='{}'. Prior payload was backed up.\n"),slot);
                }
            }
            if(PS::WorldBackups::Enabled(worldBackupDir)&&PS::SaveBackups::Automatic(PS::SaveBackups::Directory(root,runtime))){
                if(!target.empty()&&fs::is_regular_file(target)){
                    const auto bytes=PS::CacheBundleIO::Read(target,PS::WorldBackups::MaximumWorldBytes);
                    PS::WorldBackups::Store(worldBackupDir,slotKey,bytes,"Automatic",{{"Mods",PS::SaveBackups::ActiveMods()},{"LastPlayedUtc",PS::SaveBackups::Now()}});
                    PS::Log<LogLevel::Normal>(STR("[RS-SAVE-003] Selected world entry snapshot verified (world='{}').\n"),slot);
                }
            }
        }catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RS-SAVE-005] lane={} world='{}': World snapshot/restore unavailable: {}. Native loading continues.\n"),PS::ToWideSafe(std::string(PS::Storefront::Name(PS::Storefront::Current()))),slot,PS::ToWideSafe(error.what()));}
        if(!beforeWorldRead) {
            PS::Log<LogLevel::Verbose>(STR("[SAVE-CLEANUP][BUILDINGS][PROVIDER-DEFERRED] No verified local slot read was observed; world files were not replaced after native loading started.\n"));
            return;
        }
        auto window=std::make_shared<PS::WorldCleanupPolicy::MenuWindow>();
        struct CloseBeforeRead {std::shared_ptr<PS::WorldCleanupPolicy::MenuWindow> Window;~CloseBeforeRead(){Window->Close();}}close{window};
        try {
            if(PS::Storefront::Current()!=PS::Storefront::Kind::GamePass) {
                // Always run selected-world import, load mirror, and kept-building restore for the entering slot even when blanket cleanup is enabled.
                if(!slot.empty()) RunSelectedLocalWorldBuildingPreflight(m_buildingLoader,slot,clientLoadingListen);
                if(blanket) RunAllLocalWorldBuildingPreflights(m_buildingLoader,window);
            }
        }catch(const std::exception& error) {
            PS::CodedLog<LogLevel::Warning>(PS::Diagnostics::Id::WorldCleanupRepairFailed,STR(
                "[SAVE-CLEANUP][ENTRY][SKIPPED] lane={} world='{}': World preflight incomplete: {}. Native loading continues.\n"),
                PS::ToWideSafe(std::string(PS::Storefront::Name(PS::Storefront::Current()))),slot,PS::ToWideSafe(error.what()));
        }
    }

    void DragonWildsMainLoader::SetupGameInstanceInitLoaders()
    {
        // Reached from the GameInstance::Init detour and engine callbacks; an
        // exception must not cross into engine code.
        try {
            SetupGameInstanceInitLoaderStages();
        } catch (const std::exception& error) {
            AbortStartup("game-instance-init", error.what());
        } catch (...) {
            AbortStartup("game-instance-init", "unknown exception");
        }
    }

    void DragonWildsMainLoader::SetupGameInstanceInitLoaderStages()
    {
        PS::StartupTrace::Mark("GameInstanceInit loaders begin");
        {
            PS::AssetPreload::Plan<RC::StringType> plan;
            const auto* config=PS::PSConfig::Get();
            if(config->IsLoaderEnabled("recipes"))for(auto& loader:m_loaders)if(loader->GetModFolderType()=="recipes"){
                auto& recipes=static_cast<DragonWildsRecipeModLoader&>(*loader);
                recipes.ImportCookedDefinitions();
                for(const auto& path:recipes.CookedReferencePaths())plan.Add(path);
            }
            if(config->IsLoaderEnabled("assets"))for(auto& loader:m_loaders)if(loader->GetModFolderType()=="assets")
                for(const auto& path:static_cast<DragonWildsAssetModLoader*>(loader.get())->CookedReferencePaths())plan.Add(path);
            if(config->IsLoaderEnabled("buildings")&&m_buildingLoader)
                for(const auto& path:m_buildingLoader->CookedReferencePaths())plan.Add(path);
            PS::StartupTrace::Mark("cooked asset prefetch begin");
            try {PrefetchCookedAssets(plan);}catch(const std::exception& error){PS::Log<LogLevel::Normal>(STR("[PERF][ASSETS] Native prefetch unavailable: {}. Required-asset loading continues normally.\n"),PS::ToWideSafe(error.what()));}
            PS::StartupTrace::Mark("cooked asset prefetch complete");
        }
        {
            PropertyHelper::ReferenceCacheScope referenceCache;
            PS::LoaderSummaryScope summaryScope("GameInstanceInit");
            InitializeMods(EEngineLifecyclePhase::GameInstanceInit);
            LoadMods(EEngineLifecyclePhase::GameInstanceInit);

            if (m_buildingLoader)
            {
                try {m_buildingLoader->ActivateWorldRegistration();}
                catch(const std::exception& error){
                    if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-012","Error","Failed",
                        "Building world registration disabled",error.what(),"BuildingWorldRegistration","Application"))
                        PS::Log<LogLevel::Error>(STR("[DEGRADED][LOADER:buildings] World registration disabled: {}.\n"),PS::ToWideSafe(error.what()));
                }
            }

            if (m_stringLoader)
            {
                try {m_stringLoader->ApplyPending();}
                catch(const std::exception& error){
                    if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-013","Error","Failed",
                        "Pending string application failed",error.what(),"PendingStrings","Application"))
                        PS::Log<LogLevel::Error>(STR("[DEGRADED][LOADER:strings] Pending strings were not applied: {}.\n"),PS::ToWideSafe(error.what()));
                }
            }
        }

        PS::StartupTrace::Mark("data registrar begin");
        try {
            m_dataRegistrar.Initialize();
            if(!m_dataRegistrar.IsInitialized())
                throw std::runtime_error("required live persistence registry bindings are unavailable");
            if (PS::Storefront::IsDedicatedServer())
                PS::Log<LogLevel::Normal>(STR(
                    "[SERVER][REGISTRIES-READY] Live persistence registries, cooked PAK discovery and configured combat registration completed.\n"));
        }
        catch(const std::exception& error){
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-014","Error","Failed",
                "Data registrar unavailable",
                std::string(error.what())+"; general registration and character-save cleanup unavailable. Dedicated-server building cleanup uses independent live registries.",
                "DataRegistrar","Application"))
                PS::Log<LogLevel::Error>(STR("[DEGRADED][SERVICE:data-registrar] General registration and character-save cleanup unavailable: {}. Dedicated-server building cleanup will still check its live registries independently.\n"),PS::ToWideSafe(error.what()));
        }
        m_worldComponents.Start();
        // All lanes attempt building cleanup independently of unrelated item,
        // quest or journal service health. Its own live registries must validate.
        SetupWorldBuildingCleanup();
        try { ProbeGamePassWorldSaveFunctions(m_buildingLoader); }
        catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[SAVE-CLEANUP][BUILDINGS] Game Pass world-save hooks could not start: {}.\n"),
                PS::ToWideSafe(error.what()));
        }
        try {m_registryBridge.Start();}
        catch(const std::exception& error){
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-015","Error","Failed",
                "Networking registry bridge unavailable",error.what(),"RegistryBridge","Application"))
                PS::Log<LogLevel::Error>(STR("[DEGRADED][SERVICE:registry-bridge] Networking bridge unavailable: {}.\n"),PS::ToWideSafe(error.what()));
        }
        PS::ServerFilterStartup::Start();
        try {
            PS::NetworkIdentityBootstrap::Start([this] {
                using Clock=std::chrono::steady_clock;
                const auto start=Clock::now();
                auto result = m_dataRegistrar.NetworkIdentityManifest();
                const auto data=Clock::now();
                PS::NetworkIdentitySync::Require(m_buildingLoader!=nullptr,"Building registry service is unavailable");
                result["lanes"]["BUILDING"]=m_buildingLoader->NetworkIdentityManifest();
                const auto buildings=Clock::now();
                result["registryOwners"] = m_registryBridge.RegistryOwnerFingerprints();
                result["sourceVersions"] = PS::HelpyCacheSources::Versions();
                const auto ms=[](auto d){return std::chrono::duration_cast<std::chrono::milliseconds>(d).count();};
                try { PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][IDENTITY] data_ms={} buildings_ms={} owners_versions_ms={} lanes={}\n"),
                    ms(data-start),ms(buildings-data),ms(Clock::now()-buildings),result.at("lanes").size()); } catch(...) {}
                return result;
            }, [this](const auto& order) {
                auto dataOrder=order;
                const auto building=dataOrder.find("BUILDING");
                PS::NetworkIdentitySync::Require(building!=dataOrder.end(),"Building registry order is missing");
                PS::NetworkIdentitySync::Require(m_buildingLoader!=nullptr,"Building registry service is unavailable");
                auto buildings=m_buildingLoader->PlanNetworkOrder(building->second);
                dataOrder.erase(building);
                m_dataRegistrar.ApplyNetworkIdentityOrder(dataOrder);
                m_buildingLoader->SetNetworkOrder(std::move(buildings));
            }, [this] {
                PS::NetworkIdentitySync::Require(m_buildingLoader!=nullptr,"Building registry unavailable");
                auto data=m_dataRegistrar.NetworkIdentityWitness();
                // Independently include building order, protected prefixes, fixed
                // lanes, owner fingerprints and version-only metadata changes.
                data+=nlohmann::json::array({m_buildingLoader->NetworkIdentityManifest(),
                    PS::NetworkIdentityState::Snapshot(),m_registryBridge.RegistryOwnerFingerprints(),
                    PS::HelpyCacheSources::Versions()}).dump();
                return data;
            });
        } catch (const std::exception& error) {
            PS::NetworkIdentityBootstrap::Stop();
            PS::Log<LogLevel::Warning>(STR("[NETWORK-ID-SYNC][UNAVAILABLE] {}\n"), PS::ToWideSafe(error.what()));
        }
        PS::HelpyCacheSources::Seal();
        PS::StartupTrace::Mark("GameInstanceInit loaders complete (deferred world work may remain)");
    }

    void DragonWildsMainLoader::HookDatatableSerialize()
    {
        auto DatatableSerializeFuncPtr = DragonWilds::SignatureManager::GetSignature("UDataTable::Serialize");
        if (!DatatableSerializeFuncPtr)
            DatatableSerializeFuncPtr = DragonWilds::SignatureManager::ResolveUObjectVirtual(
                "UDataTable::Serialize", TEXT("/Script/Engine.DataTable"),
                {TEXT("Serialize__Ref_FArchive"), TEXT("Serialize")});
        if (!DatatableSerializeFuncPtr)
        {
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-004","Warning","Skipped",
                "Early DataTable observation unavailable","UDataTable::Serialize could not be resolved; normal GameInstance loading continues.",
                "UDataTable::Serialize","Resolution"))
                PS::Log<LogLevel::Warning>(STR("[BINDING:UDataTable::Serialize][UNAVAILABLE] Early table observation is disabled; normal GameInstance loading continues.\n"));
            return;
        }

        PS::Log<LogLevel::Normal>(STR("Native binding UDataTable::Serialize provider: {}.\n"),
            PS::ToWideSafe(DragonWilds::SignatureManager::GetSource("UDataTable::Serialize").c_str()));

        DatatableSerializeCallbacks.push_back([&](RC::Unreal::UDataTable* datatable) {
            if (m_readiness.Observe(datatable)) m_datatableRegistry.Add(datatable);
            else if (m_readiness.IsUnrealReady() && IsInGameThreadRaw()) InitCore();
        });

        if (!PS::InstallInlineHook(DatatableSerialize_Hook, reinterpret_cast<void*>(DatatableSerializeFuncPtr), reinterpret_cast<void*>(OnDataTableSerialized))) {
            DatatableSerializeCallbacks.clear();
            PS::StartupTrace::Mark("ERROR DataTable hook installation");
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-005","Warning","Skipped",
                "Early DataTable hook unavailable","UDataTable::Serialize hook installation failed; normal GameInstance loading continues.",
                "UDataTable::Serialize","Application"))
                PS::Log<LogLevel::Warning>(STR("[BINDING:UDataTable::Serialize][UNAVAILABLE] Early table hook could not be installed; normal GameInstance loading continues.\n"));
            return;
        }
        PS::Log<LogLevel::Verbose>(STR("Core pre-initialized.\n"));
    }

    void DragonWildsMainLoader::HookGameInstanceInit()
    {
        auto VTable = DragonWilds::GetVTablePtrByClassPath(TEXT("/Script/Engine.GameInstance"));
        if (!VTable)
        {
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-002","Error","Blocked",
                "GameInstance vtable unavailable","Could not resolve the GameInstance vtable; this initialization hook cannot be installed.",
                "GameInstance::Init","Resolution"))
                PS::Log<LogLevel::Error>(STR("Something went wrong with getting VTable pointer for GameInstance."));
            return;
        }

        void* GameInstanceInitPtr = DragonWilds::GetVirtualFunctionFromVTable(VTable, 90);
        PS::Log<LogLevel::Verbose>(STR("Found GameInstance::Init: {}\n"), GameInstanceInitPtr);

        GameInstanceInitCallbacks.push_back([&](UObject* Instance) {
            if (InitCore()) SetupGameInstanceInitLoadersOnce();
        });

        if (!PS::InstallInlineHook(GameInstanceInit_Hook, GameInstanceInitPtr, reinterpret_cast<void*>(OnGameInstanceInit))) {
            GameInstanceInitCallbacks.clear();
            PS::StartupTrace::Mark("ERROR GameInstance hook installation");
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-003","Error","Blocked",
                "GameInstance initialization hook unavailable","GameInstance::Init inline hook installation failed.",
                "GameInstance::Init","Application"))
                PS::Log<LogLevel::Error>(STR("Unable to install GameInstance initialization hook.\n"));
        }
    }

    void DragonWildsMainLoader::CreateLoaders()
    {
        RegisterLoader(std::make_unique<DragonWildsRegistryLoader>(m_registryBridge));
        RegisterLoader(std::make_unique<DragonWildsGameplayEffectLoader>());
        RegisterLoader(std::make_unique<DragonWildsNiagaraLoader>());
        // Utility spell, prayer, skill, and mount declarations are read at GameInstance startup, before the data registrar enrolls them.
        RegisterLoader(std::make_unique<DragonWildsSpellLoader>());
        RegisterLoader(std::make_unique<DragonWildsPrayerLoader>());
        RegisterLoader(std::make_unique<DragonWildsSkillLoader>());
        RegisterLoader(std::make_unique<DragonWildsMountLoader>());
        RegisterLoader(std::make_unique<DragonWildsFarmingLoader>());
        RegisterLoader(std::make_unique<DragonWildsTreeLoader>());
        RegisterLoader(std::make_unique<DragonWildsLootLoader>());
        RegisterLoader(std::make_unique<DragonWildsContainerLoader>());
        RegisterLoader(std::make_unique<DragonWildsPerkLoader>());
        RegisterLoader(std::make_unique<DragonWildsWeaponEffectLoader>());
        RegisterLoader(std::make_unique<DragonWildsAbilityLoader>());
        RegisterLoader(std::make_unique<DragonWildsFollowerLoader>());
        RegisterLoader(std::make_unique<DragonWildsAILoader>());
        RegisterLoader(std::make_unique<DragonWildsWeatherLoader>());
        RegisterLoader(std::make_unique<DragonWildsNotificationLoader>());
        RegisterLoader(std::make_unique<DragonWildsHookLoader>());
        RegisterLoader(std::make_unique<DragonWildsDifficultyLoader>());
        RegisterLoader(std::make_unique<DragonWildsEmoteLoader>());
        RegisterLoader(std::make_unique<DragonWildsStatusEffectLoader>());
        RegisterLoader(std::make_unique<DragonWildsRunecraftingLoader>());
        RegisterLoader(std::make_unique<DragonWildsEnumLoader>());
        auto regionLoader = std::make_unique<DragonWildsRegionLoader>();
        m_regionLoader = regionLoader.get();
        RegisterLoader(std::move(regionLoader));

        auto rawTableLoader = std::make_unique<DragonWildsRawTableLoader>();
        m_rawTableLoader = rawTableLoader.get();
        RegisterLoader(std::move(rawTableLoader));

        auto assets=std::make_unique<DragonWildsAssetModLoader>();
        auto* assetService=assets.get();
        RegisterLoader(std::move(assets));

        RegisterLoader(std::make_unique<DragonWildsBlueprintModLoader>());
        // Equipment runs after /spells, /assets ($Clone), and /blueprints at GameInstanceInit so custom cloned
        // runes, projectiles, staves, bows, and spells are materialized before AmmoFamilies and MagicAmmo bind them.
        RegisterLoader(std::make_unique<DragonWildsEquipmentLoader>());

        auto recipes = std::make_unique<DragonWildsRecipeModLoader>();
        auto* recipeService = recipes.get();
        assetService->SetRecipeService(recipeService);
        RegisterLoader(std::move(recipes));
        auto npcs=std::make_unique<DragonWildsNpcLoader>(recipeService);
        auto* npcService=npcs.get();
        npcService->PublishCleanupNotice=[this](RC::Unreal::UObject* controller,std::size_t removed,const std::string& mod,const std::string& summary){return m_registryBridge.PublishCleanupNotice(controller,removed,mod,summary);};
        npcService->PublishPlayerActivity=[this](RC::Unreal::UObject* controller,const std::string& payload){return m_registryBridge.PublishPlayerActivity(controller,payload);};
        npcService->NotifyWorldCleanup=[this](RC::Unreal::UObject* controller){
            auto* world=WorldCleanupReceiptWorld.Get();
            if(controller&&world&&WorldCleanupReceipt.Pending(controller,controller->GetWorld())&&controller->GetWorld()==world
                &&m_registryBridge.PublishCleanupNotice(controller,WorldCleanupReceipt.Removed,WorldCleanupReceipt.Mod,WorldCleanupReceipt.Summary))WorldCleanupReceipt.Acknowledge(controller);
        };
        m_dataRegistrar.SetCharacterRegistryPreparation([npcService](RC::Unreal::UObject* context){
            npcService->PrepareQuests(context);
        });
        m_dataRegistrar.SetBuildingRegistryPreparation([this]{
            if(!m_buildingLoader){PS::SaveCleanup::WithdrawBuildingCleanup();return;}
            try{
                const auto expectations=m_buildingLoader->CleanupExpectations();
                std::vector<std::string> ids;
                ids.reserve(expectations.size());
                for(const auto& expected:expectations)
                    if(!expected.id.empty())ids.push_back(expected.id);
                if(!PS::SaveCleanup::IncludeVerifiedBuildings(ids))PS::SaveCleanup::WithdrawBuildingCleanup();
            }catch(const std::exception& error){
                PS::SaveCleanup::WithdrawBuildingCleanup();
                PS::Log<LogLevel::Warning>(STR(
                    "[SAVE-CLEANUP][BUILDINGS][DEFERRED] Declared buildings could not be verified: {}. Character building unlocks and favorites were left unchanged.\n"),
                    PS::ToWideSafe(error.what()));
            }catch(...){PS::SaveCleanup::WithdrawBuildingCleanup();}
        });
        m_registryBridge.QuestControl=[npcService](RC::Unreal::UObject* player,const std::string& quest,
            const std::string& action,const std::string& payload){
            return npcService->HandleNetworkQuestControl(player,quest,action,payload);
        };
        m_registryBridge.ClientNotification=[this,npcService](RC::Unreal::UObject* player,const std::string& channel,
            const std::string& entity,const std::string& payload){
            if(channel=="helpy.marks"){if(m_spawnLoader)m_spawnLoader->HandleNetworkHelpyMarks(player,payload);return;}
            if(channel=="helpy.activity"){(void)GameplayEventObserver::ReceiveRemote(payload);return;}
            npcService->HandleNetworkNotification(player,channel,entity,payload);
        };
        npcService->PublishWorldState=[this](const std::string& instance,const std::string& record){
            (void)m_registryBridge.UpsertWorldInstance(instance,record);
        };
        RegisterLoader(std::move(npcs));
        RegisterLoader(std::make_unique<DragonWildsVendorLoader>(npcService));
        RegisterLoader(std::make_unique<DragonWildsDialogueLoader>(npcService));
        RegisterLoader(std::make_unique<DragonWildsQuestLoader>(npcService));
        RegisterLoader(std::make_unique<DragonWildsEventLoader>(npcService));

        auto journalLoader=std::make_unique<DragonWildsJournalModLoader>();
        journalLoader->SetRecipeService(recipeService);
        auto* journalService=journalLoader.get();
        RegisterLoader(std::move(journalLoader));
        auto loreLoader=std::make_unique<DragonWildsJournalModLoader>(true);
        loreLoader->SetRecipeService(recipeService);
        auto* loreService=loreLoader.get();
        npcService->DeliverAutomaticJournals=[journalService,loreService](RC::Unreal::UObject* controller){journalService->DeliverAutomaticUnlocks(controller);loreService->DeliverAutomaticUnlocks(controller);};
        npcService->UnlockJournal=[journalService,loreService](RC::Unreal::UObject* controller,const std::string& entry){return journalService->UnlockForPlayer(controller,entry)||loreService->UnlockForPlayer(controller,entry);};
        npcService->OpenLore=[service=loreLoader.get()](RC::Unreal::UObject* controller,const std::string& entry){return service->OpenLoreForPlayer(controller,entry);};
        npcService->LoreRead=[service=loreLoader.get()](RC::Unreal::UObject* controller,const std::string& entry){return service->LoreReadForPlayer(controller,entry);};
        RegisterLoader(std::move(loreLoader));

        auto buildingModLoader = std::make_unique<DragonWildsBuildingModLoader>();
        m_buildingLoader = buildingModLoader.get();
        m_registryBridge.BuildingRegistry=[service=m_buildingLoader](RC::Unreal::UObject* context){return service->NetworkIdentity(context);};
        RegisterLoader(std::move(buildingModLoader));

        auto spawnLoader = std::make_unique<DragonWildsSpawnLoader>();
        m_spawnLoader = spawnLoader.get();
        m_spawnLoader->BuildingOwnershipRegistryReady=[service=m_buildingLoader]{
            try{(void)ReadValidatedLiveBuildingIds(service->CleanupExpectations());return true;}catch(...){return false;}
        };
        m_spawnLoader->PlanBuildingImport=[service=m_buildingLoader](const nlohmann::json& document){return service->PlanToolImport(document);};
        m_buildingLoader->ImportPlacements=[service=m_spawnLoader](const nlohmann::json& placements,const RC::StringType& mod){
            service->LoadBuildingPlacements(placements,mod);
        };
        m_spawnLoader->PublishWorldState=[this](const std::string& instance,const std::string& record){
            (void)m_registryBridge.UpsertWorldInstance(instance,record);
        };
        m_registryBridge.PersistentState=[npcService,service=m_spawnLoader](RC::Unreal::UObject*,const std::string& channel,
            const std::string&,const std::string& payload){
            if(channel!="world.state")return;
            npcService->HandleNetworkWorldState(payload);
            service->HandleNetworkWorldState(payload);
        };
        m_spawnLoader->ForwardHelpyAuthority=[this](const std::string& action,const std::string& payload){
            return m_registryBridge.RequestAuthority(action,payload);
        };
        // Network clients ask the server to release their own pawn when the server keeps
        // it in MOVE_None / frozen (e.g. a streaming cell never reports loaded).
        PS::PlayerControlRecovery::SetServerUnlockTransport([this](const std::string& action,const std::string& payload){
            return m_registryBridge.RequestAuthority(action,payload);
        });
        m_spawnLoader->PublishHelpyResult=[this](RC::Unreal::UObject* player,int64_t revision,const nlohmann::json& result){m_registryBridge.PublishHelpyResult(player,revision,result);};
        m_spawnLoader->IsQuestCompleted=[npcService](RC::Unreal::UWorld* world,const std::string& quest){
            return npcService->IsQuestCompleted(world,quest);
        };
        m_spawnLoader->IsQuestActive=[npcService](RC::Unreal::UWorld* world,const std::string& quest){
            return npcService->IsQuestActive(world,quest);
        };
        m_spawnLoader->IsEventActive=[npcService](RC::Unreal::UWorld* world,const std::string& event){
            return npcService->EventService().Running(event,world);
        };
        // runeschema.server.request: plugin requests travel on the same owning-player bridge as Helpy's.
        m_registryBridge.PluginRequest=[](RC::Unreal::UObject* pawn,const std::string& plugin,const std::string& action,const std::string& payload,bool itemIdsVerified){
            return PS::PluginHost::HandleRemotePluginRequest(pawn,plugin,action,payload,itemIdsVerified);
        };
        m_registryBridge.PluginResult=[](int64_t revision,const std::string& plugin,const std::string& payload){PS::PluginHost::DeliverPluginResult(revision,plugin,payload);};
        PS::PluginHost::SetServerTransport([this](const std::string& plugin,const std::string& action,const std::string& payload){
            return m_registryBridge.RequestPluginAction(plugin,action,payload);
        });
        m_registryBridge.AuthorityChannel=[service=m_spawnLoader](RC::Unreal::UObject* player,const std::string& channel,
            const std::string&,const std::string& action,const std::string& payload){
            if(channel!="helpy.authority")throw std::runtime_error("Unsupported RuneSchema authority channel");
            return service->HandleNetworkHelpyAuthority(player,action,payload);
        };
        m_spawnLoader->PublishEventIdentity=[npcService](RC::Unreal::AActor* actor,const std::string& payload){npcService->PublishEventIdentity(actor,payload);};
        npcService->PresentEventIdentity=[service=m_spawnLoader](RC::Unreal::AActor* actor,const std::string& payload){return service->PresentEventIdentity(actor,payload);};
        m_spawnLoader->PresentEventState=[npcService](RC::Unreal::AActor* actor,const std::string& event){npcService->ObserveClientEvent(actor,event);};
        npcService->EventService().SpawnManifest=[service=m_spawnLoader](const std::string& key){return service->EventSpawnManifest(key);};
        npcService->EventService().Validate=[service=m_spawnLoader](const std::string& key){
            if(!service->HasInitialized())throw std::runtime_error("Spawn loader is disabled or not ready");
            service->ValidateEventSpawn(key);
        };
        npcService->EventService().Spawn=[service=m_spawnLoader](const std::string& key,const std::string& event,RC::Unreal::UWorld* world,const RC::Unreal::FVector& position,std::optional<double> groundOffset){return service->SpawnEventAI(key,world,position,false,0,event,-1,groundOffset);};
        npcService->EventService().PrepareGrounded=[service=m_spawnLoader](const std::string& key,RC::Unreal::UWorld* world,const RC::Unreal::FVector& position,RC::Unreal::AActor* participant,std::vector<PS::SpawnFootprint::Reservation>& reservations,double clearance){return service->PrepareEventGrounded(key,world,position,participant,false,&reservations,clearance);};
        npcService->EventService().DisarmDrops=[service=m_spawnLoader](RC::Unreal::UObject* actor){service->ReleaseEventAdditionalDrops(actor);};
        RegisterLoader(std::move(spawnLoader));

        RegisterLoader(std::make_unique<DragonWildsCourseLoader>());

        auto stringModLoader = std::make_unique<DragonWildsStringModLoader>();
        m_stringLoader = stringModLoader.get();
        RegisterLoader(std::move(stringModLoader));

    }

    void DragonWildsMainLoader::SetupAutoReload()
    {
        auto config = PS::PSConfig::Get();
        if (!config->IsAutoReloadEnabled()) return;

        PS::Log<LogLevel::Normal>(STR("Auto-reload is enabled.\n"));

        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("DragonWildsAutoReload");

        {
            std::scoped_lock lock{AutoReloadMutex};
            AutoReloadActive = true;
            EnsureAutoReloadTickLocked = [this, options]() {
                if (AutoReloadCallbackId != Hook::ERROR_ID) return;
                AutoReloadCallbackId = Hook::RegisterEngineTickPostCallback(
                    [this](Hook::TCallbackIterationData<void>&, UEngine*, float, bool) {
                        PS::DeferredHookCleanup::Scope cleanupScope;
                        if (AutoReloadCallbackId == Hook::ERROR_ID) return;
                        std::vector<PendingAutoReload> pendingAutoReloads;
                        Hook::GlobalCallbackId retired = Hook::ERROR_ID;
                        {
                            // Only entries quiet for the debounce period are taken; the rest wait for a later tick.
                            std::scoped_lock lock{AutoReloadMutex};
                            if (PendingAutoReloads.empty()) {
                                AutoReloadWorkPending.store(false, std::memory_order_release);
                                retired = std::exchange(AutoReloadCallbackId, Hook::ERROR_ID);
                            } else {
                                pendingAutoReloads = PS::AutoReloadScope::TakeReady(PendingAutoReloads, std::chrono::steady_clock::now());
                                const bool morePending = !PendingAutoReloads.empty();
                                AutoReloadWorkPending.store(morePending, std::memory_order_release);
                                if (!morePending) {
                                    retired = std::exchange(AutoReloadCallbackId, Hook::ERROR_ID);
                                }
                            }
                        }
                        if (retired != Hook::ERROR_ID) PS::DeferredHookCleanup::Retire(retired);
                        if (pendingAutoReloads.empty()) return;
                        // A live edit may sit beside ID.txt/mod.json; the next read sees current files.
                        if (!pendingAutoReloads.empty()) ForgetModMetadata();

                        for (const auto& pendingAutoReload : pendingAutoReloads)
                        {
                            try
                            {
                                if (std::find(m_orderedMods.begin(), m_orderedMods.end(), pendingAutoReload.ModName) == m_orderedMods.end()) continue;
                                if (!PS::PSConfig::Get()->IsLoaderEnabled(pendingAutoReload.FolderType)) continue;
                                {
                                    std::ifstream f(pendingAutoReload.FilePath);
                                    if (f.peek() == std::ifstream::traits_type::eof()) continue;
                                }
                                // Whole-folder loaders reread the section folder, however deep the edited file sits.
                                auto sectionPath = PS::AutoReloadScope::SectionFolder(pendingAutoReload.FilePath, pendingAutoReload.ModsRoot);
                                if (sectionPath.empty()) sectionPath = pendingAutoReload.FilePath.parent_path();
                                bool handled = false;
                                if (pendingAutoReload.FolderType == "players" && m_spawnLoader)
                                {
                                    m_spawnLoader->LoadPlayerRules(
                                        sectionPath,
                                        pendingAutoReload.ModName, true);
                                    m_spawnLoader->FinalizePlayerRules();
                                    PS::Log<LogLevel::Normal>(
                                        STR("Auto-reloaded /players for mod {}\n"),
                                        pendingAutoReload.ModName);
                                    handled = true;
                                }
                                if (pendingAutoReload.FolderType == "nameplates" && m_spawnLoader)
                                {
                                    const auto modPath = sectionPath.parent_path();
                                    m_spawnLoader->LoadNameplateDefinitions(
                                        sectionPath, pendingAutoReload.ModName, true);
                                    m_spawnLoader->FinalizeNameplateDefinitions();
                                    const auto playersPath = PS::ModFolderLayout::ResolveLoaderDirectory(modPath,"players");
                                    if (playersPath)
                                        m_spawnLoader->LoadPlayerRules(*playersPath, pendingAutoReload.ModName, true);
                                    m_spawnLoader->FinalizePlayerRules();
                                    PS::Log<LogLevel::Normal>(
                                        STR("Auto-reloaded /nameplates for mod {}\n"),
                                        pendingAutoReload.ModName);
                                    handled = true;
                                }
                                for (auto& loader : m_loaders)
                                {
                                    if (handled) break;
                                    if (PS::ModFolderLayout::EqualsInsensitive(
                                        loader->GetModFolderType(),pendingAutoReload.FolderType))
                                    {
                                        loader->AutoReload(pendingAutoReload.ModName, pendingAutoReload.FilePath);
                                        PS::Log<LogLevel::Normal>(STR("Auto-reloaded mod {}\n"), pendingAutoReload.ModName);
                                        handled = true;
                                        break;
                                    }
                                }

                            }
                            catch (const std::exception& e)
                            {
                                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-011","Error","Failed",
                                    "Mod auto-reload failed",e.what(),pendingAutoReload.FolderType,"Reload",
                                    RC::to_string(pendingAutoReload.ModName),
                                    PS::StructuredDiagnosticB2::SourceWithinSection(pendingAutoReload.FilePath,pendingAutoReload.FolderType)))
                                    PS::Log<LogLevel::Error>(STR("Failed to auto-reload mod {} - {}\n"),
                                        pendingAutoReload.ModName, PS::ToWideSafe(e.what()));
                            }
                        }
                    },
                    options);
                if (AutoReloadCallbackId == Hook::ERROR_ID)
                {
                    if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-010","Error","Blocked",
                        "Automatic reload callback unavailable","Engine tick callback registration failed; automatic file reload cannot run.",
                        "AutoReload","Application"))
                        PS::Log<LogLevel::Error>(STR("Failed to register auto-reload engine tick callback.\n"));
                }
            };
            if (!PendingAutoReloads.empty())
                EnsureAutoReloadTickLocked();
        }

        auto modsPath = GetModsPath();

        m_fileWatcher = std::make_unique<PS::FileWatchWrapper>(modsPath, [this](efsw::WatchID watchId, const std::string& dir,
            const std::string& filename, efsw::Action action,
            std::string oldFilename) {
                // Atomic saves write a temp file and rename it over the target: a move counts as an add of the new name.
                if (action == efsw::Actions::Add || action == efsw::Actions::Modified || action == efsw::Actions::Moved)
                {
                    auto path = fs::path(dir) / filename;
                    AutoReload(path);
                }
            }
        );
        m_fileWatcher->Watch();
    }

    void DragonWildsMainLoader::SetupAlternativePakPathReader()
    {
        auto GetPakFolders_Address = DragonWilds::SignatureManager::GetSignature("FPakPlatformFile::GetPakFolders");
        if (GetPakFolders_Address)
        {
            if (!PS::InstallInlineHook(GetPakFolders_Hook, reinterpret_cast<void*>(GetPakFolders_Address), reinterpret_cast<void*>(GetPakFolders))) {
                PS::StartupTrace::Mark("ERROR pak hook installation");
                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-008","Error","Blocked",
                    "Additional PAK directory hook unavailable","FPakPlatformFile::GetPakFolders inline hook installation failed.",
                    "FPakPlatformFile::GetPakFolders","Application"))
                    PS::Log<LogLevel::Error>(STR("Unable to install additional pak-folder hook.\n"));
            }
        }
        else
        {
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-009","Error","Blocked",
                "Additional PAK directory binding unavailable","FPakPlatformFile::GetPakFolders signature could not be resolved.",
                "FPakPlatformFile::GetPakFolders","Resolution"))
                PS::Log<LogLevel::Error>(STR("Unable to setup additional .pak read directory, signature for FPakPlatformFile::GetPakFolders is outdated.\n"));
        }
    }

    bool DragonWildsMainLoader::InitCore()
    {
        using Gate = PS::UnrealReadinessGate<UDataTable*>;
        const auto begin = m_readiness.Begin();
        if (begin == Gate::BeginResult::Wait) return m_readiness.IsActive();
        if (begin == Gate::BeginResult::Overflow) {
            constexpr auto reason = "Early table queue exceeded 4096 entries";
            FailStartup(reason);
            return false;
        }
        try {
            PS::StartupTrace::Mark("InitCore after UE4SS readiness begin");
            DragonWilds::StaticClassStorage::Initialize();
            SetupPostEngineInitLoaders();
            auto pending = m_readiness.Complete();
            if (!m_readiness.IsActive()) throw std::runtime_error("Early table queue overflowed during initialization");
            // Serial zero is valid for live objects, but UE4SS weak pointers reject it.
            struct ReplayIdentity { int32_t Index = -1; int32_t Serial = 0; };
            std::unordered_map<const void*, ReplayIdentity> live;
            for (auto* table : pending) live.emplace(table, ReplayIdentity{});
            if (!live.empty()) {
                size_t remaining = live.size();
                UObjectGlobals::ForEachUObject([&](UObject* object, int32_t, int32_t) -> LoopAction {
                    const auto found = live.find(object);
                    if (found != live.end() && found->second.Index < 0 && object->IsA(UDataTable::StaticClass())) {
                        const auto index = object->GetInternalIndex();
                        auto* item = FUObjectArray::IndexToObject(index);
                        if (item && item->GetUObject() == object && item->IsValid(false)) {
                            found->second = {index, item->GetSerialNumber()};
                            if (--remaining == 0) return LoopAction::Break;
                        }
                    }
                    return LoopAction::Continue;
                });
            }
            size_t replayed = 0, zeroSerial = 0;
            for (auto* address : pending) {
                const auto identity = live.at(address);
                if (identity.Index < 0) continue;
                auto* item = FUObjectArray::IndexToObject(identity.Index);
                if (!item || item->GetUObject() != address ||
                    item->GetSerialNumber() != identity.Serial || !item->IsValid(false)) continue;
                m_datatableRegistry.Add(static_cast<UDataTable*>(item->GetUObject()));
                ++replayed;
                if (identity.Serial == 0) ++zeroSerial;
            }
            PS::Log<LogLevel::Normal>(STR("Early DataTable replay: {}/{} restored ({} with zero serial).\n"),
                replayed, pending.size(), zeroSerial);
            if (replayed != pending.size())
                PS::Log<LogLevel::Warning>(STR("Early DataTable replay skipped {} expired or changed object identities.\n"),
                    pending.size() - replayed);
            PS::StartupTrace::Mark("early table replay: " + std::to_string(replayed) + "/" + std::to_string(pending.size()));
            PS::StartupTrace::Mark("InitCore complete");
            PS::Log<LogLevel::Normal>(STR("[CORE][READY] RuneSchema loaders initialized. Advanced logging and auto-reload are optional.\n"));
            return true;
        } catch (const std::exception& error) {
            m_readiness.Fail();
            FailStartup(error.what());
            return false;
        }
    }

    void DragonWildsMainLoader::FailStartup(const std::string& reason)
    {
        AbortStartup("core", reason);
    }

    void DragonWildsMainLoader::AbortStartup(const std::string& stage, const std::string& reason)
    {
        if (m_coreStartupFailed.exchange(true,std::memory_order_acq_rel)) return;
        StopAll();
        m_loaders.clear();
        m_stringLoader = nullptr;
        m_buildingLoader = nullptr;
        m_spawnLoader = nullptr;
        PS::StartupTrace::Fatal(stage,reason);
        (void)PS::StructuredDiagnosticB3D::Report("RS-CORE-001","Error","Failed",
            "RuneSchema startup aborted",reason,stage,"Finalization");
        if (stage == "core") {
            PS::Log<LogLevel::Error>(STR("[RuneSchema][DID-NOT-START][CORE] {}. All RuneSchema runtime hooks and services were stopped.\n"),
                PS::ToWideSafe(reason.c_str()));
        } else {
            PS::Log<LogLevel::Error>(STR("[RuneSchema][DID-NOT-START] stage={} reason={}. All RuneSchema runtime hooks and services were stopped.\n"),
                PS::ToWideSafe(stage.c_str()),PS::ToWideSafe(reason.c_str()));
        }
        if (m_fatalStartupHandler) {
            try { m_fatalStartupHandler(reason); } catch (...) {}
        }
    }

    void DragonWildsMainLoader::RegisterLoader(std::unique_ptr<DragonWildsModLoaderBase> newLoader)
    {
        newLoader->AssignDatatableRegistry(m_datatableRegistry);
        newLoader->Setup();

        m_loaders.push_back(std::move(newLoader));
    }

    void DragonWildsMainLoader::InitializeMods(EEngineLifecyclePhase engineLifecyclePhase)
    {
        for (auto& loader : m_loaders)
        {
            PS::StartupTrace::Mark("initialize loader: " + loader->GetModFolderType());
            try { loader->Initialize(engineLifecyclePhase); }
            catch (const std::exception& e) {
                PS::StartupTrace::Mark("ERROR initialize: " + loader->GetModFolderType());
                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-019","Warning","Blocked",
                    "Loader initialization exception",e.what(),loader->GetModFolderType(),"Resolution"))
                    PS::Log<LogLevel::Warning>(STR("[LOADER:{}][DISABLED] Initialization failed: {}. Other loaders continue.\n"), RC::to_generic_string(loader->GetModFolderType()), PS::ToWideSafe(e.what()));
            }
            catch (...) {
                PS::StartupTrace::Mark("ERROR initialize: " + loader->GetModFolderType());
                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-019","Warning","Blocked",
                    "Loader initialization exception","An unknown exception prevented this loader from initializing; other loaders continue.",
                    loader->GetModFolderType(),"Resolution"))
                    PS::Log<LogLevel::Warning>(STR("[LOADER:{}][DISABLED] Initialization failed after an unknown error. Other loaders continue.\n"), RC::to_generic_string(loader->GetModFolderType()));
            }
        }
    }

    void DragonWildsMainLoader::LoadWorldBuilderCookedConfigs()
    {
        auto readRowTag = [](UScriptStruct* rowStruct, void* rowPtr) -> std::string {
            if (!rowStruct || !rowPtr) return {};
            auto* tagProp = DragonWilds::PropertyHelper::GetPropertyByName(rowStruct, TEXT("Tag"));
            if (!tagProp) return {};
            if (auto* nameProp = CastField<FNameProperty>(tagProp)) {
                return RC::to_string(nameProp->GetPropertyValue(nameProp->ContainerPtrToValuePtr<void>(rowPtr)).ToString());
            }
            if (auto* structProp = CastField<FStructProperty>(tagProp); structProp && structProp->GetStruct()) {
                if (auto* innerName = CastField<FNameProperty>(
                        DragonWilds::PropertyHelper::GetPropertyByName(structProp->GetStruct().Get(), TEXT("TagName")))) {
                    void* innerPtr = structProp->ContainerPtrToValuePtr<void>(rowPtr);
                    if (innerPtr) {
                        return RC::to_string(innerName->GetPropertyValue(innerName->ContainerPtrToValuePtr<void>(innerPtr)).ToString());
                    }
                }
            }
            return {};
        };

        auto readRowComment = [](UScriptStruct* rowStruct, void* rowPtr) -> std::string {
            if (!rowStruct || !rowPtr) return {};
            auto* commentProp = CastField<FStrProperty>(
                DragonWilds::PropertyHelper::GetPropertyByName(rowStruct, TEXT("DevComment")));
            if (!commentProp) return {};
            const auto& fstr = commentProp->GetPropertyValue(commentProp->ContainerPtrToValuePtr<void>(rowPtr));
            const auto& chars = fstr.GetCharArray();
            if (chars.Num() <= 1 || !chars.GetData()) return {};
            const int32_t len = chars.GetData()[chars.Num() - 1] == 0 ? chars.Num() - 1 : chars.Num();
            if (len <= 0) return {};
            return RC::to_string(RC::StringType(chars.GetData(), static_cast<size_t>(len)));
        };

        IterateModsFolder([&](const fs::path& modPath, const fs::path::string_type& modName) {
            std::string discoverError;
            const auto tablePaths = PS::CookedWorldConfig::DiscoverCookedConfigTables(modPath, &discoverError);
            if (!discoverError.empty()) {
                PS::Log<LogLevel::Warning>(STR("[cooked-config][MOD:{}] Failed to read mod.json: {}.\n"),
                    modName, PS::ToWideSafe(discoverError.c_str()));
                return;
            }
            if (tablePaths.empty()) return;

            const std::string owner = RC::to_string(modName);
            for (const auto& tablePath : tablePaths) {
                try {
                    const auto widePath = RC::to_generic_string(tablePath);
                    UObject* object = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, widePath);
                    if (!object) {
                        UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(widePath)};
                        object = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
                    }
                    if (!object || !object->IsA(UDataTable::StaticClass())) {
                        PS::Log<LogLevel::Warning>(STR("[cooked-config][MOD:{}] Could not load UDataTable '{}'.\n"),
                            modName, widePath);
                        continue;
                    }
                    auto* table = static_cast<UDataTable*>(object);
                    UScriptStruct* rowStruct = table->GetRowStruct();
                    if (!rowStruct) {
                        PS::Log<LogLevel::Warning>(STR("[cooked-config][MOD:{}] Table '{}' has no RowStruct.\n"),
                            modName, widePath);
                        continue;
                    }

                    std::vector<PS::CookedWorldConfig::Row> rows;
                    const auto& rowMap = table->GetRowMap();
                    const int32_t rowCount = rowMap.Num();
                    if (rowCount > 0) {
                        rows.reserve(static_cast<size_t>(std::min<int32_t>(rowCount, static_cast<int32_t>(PS::CookedWorldConfig::MaxRowsPerTable))));
                        for (const auto& [rowName, rowData] : rowMap) {
                            if (rows.size() >= PS::CookedWorldConfig::MaxRowsPerTable) break;
                            if (!rowData) continue;
                            PS::CookedWorldConfig::Row row;
                            row.RowName = RC::to_string(rowName.ToString());
                            row.Tag = readRowTag(rowStruct, rowData);
                            row.DevComment = readRowComment(rowStruct, rowData);
                            rows.push_back(std::move(row));
                        }
                    }

                    const auto parsed = PS::CookedWorldConfig::ParseRows(rows, owner);
                    for (const auto& warning : parsed.Warnings) {
                        PS::Log<LogLevel::Warning>(STR("[cooked-config][MOD:{}] {}.\n"),
                            modName, PS::ToWideSafe(warning.c_str()));
                    }

                    if (m_regionLoader && m_regionLoader->HasInitialized() && !parsed.RegionsDocument.empty()) {
                        m_regionLoader->ApplyCookedRegionsDocument(owner, "cooked:" + tablePath, parsed.RegionsDocument);
                    }
                    if (m_rawTableLoader && m_rawTableLoader->HasInitialized()
                        && PS::PSConfig::Get()->IsLoaderEnabled("raw")) {
                        for (const auto& rawDoc : parsed.RawPatchDocuments) {
                            m_rawTableLoader->LoadCookedDocument(rawDoc.Data, modName, "cooked:" + rawDoc.Name);
                        }
                    }
                    if (m_spawnLoader && PS::PSConfig::Get()->IsLoaderEnabled("spawns")) {
                        for (const auto& spawnDoc : parsed.SpawnDocuments) {
                            m_spawnLoader->QueueCookedSpawnDocument(modName, spawnDoc.Data, "cooked:" + spawnDoc.Name);
                        }
                    }

                    PS::RoutineLog("regions",
                        STR("[cooked-config] Loaded {} region(s), {} RegionBridge profile(s), {} spawn group(s), {} raw patch(es) from '{}'.\n"),
                        parsed.RegionCount,
                        parsed.RegionBridgeCount,
                        parsed.SpawnGroupCount,
                        parsed.RawPatchCount,
                        widePath);
                } catch (const std::exception& err) {
                    PS::Log<LogLevel::Warning>(STR("[cooked-config][MOD:{}] Failed reading '{}': {}.\n"),
                        modName, RC::to_generic_string(tablePath), PS::ToWideSafe(err.what()));
                } catch (...) {
                    PS::Log<LogLevel::Warning>(STR("[cooked-config][MOD:{}] Unknown error reading '{}'.\n"),
                        modName, RC::to_generic_string(tablePath));
                }
            }
        });
    }

    void DragonWildsMainLoader::LoadMods(EEngineLifecyclePhase engineLifecyclePhase)
    {
        PS::ModFolderLayout::ScopedDirectoryIndex directoryIndex;
        std::unordered_map<std::string, std::int64_t> loaderDurationsUs;
        bool buildingOwnershipComplete=true;
        if(engineLifecyclePhase==EEngineLifecyclePhase::GameInstanceInit){
            for(auto& loader:m_loaders){
                const auto& kind=loader->GetModFolderType();
                if(!PS::PSConfig::Get()->IsLoaderEnabled(kind)){
                    const std::string lane=kind=="recipes"?"Recipes":kind=="journal"?"Journals":kind=="lore"?"Lore":kind=="buildings"?"Buildings":"";
                    if(!lane.empty())for(const auto& manifest:PS::CookedPakRegistryManifest::ReadPublished()){
                        const bool declared=manifest.LoaderDefinitions.contains(lane)||std::any_of(manifest.AssetLanes.begin(),manifest.AssetLanes.end(),[&](const auto& value){return value.Name==lane;});
                        if(declared){
                            if(kind=="buildings")static_cast<DragonWildsBuildingModLoader*>(loader.get())->RejectCleanup("required loader is disabled: "+kind);
                            else PS::RegistryEnrollment::Reject(manifest.Source,"required loader is disabled: "+kind,PS::RegistryEnrollment::KindForLane(lane));
                        }
                    }
                    continue;
                }
                if(kind=="buildings"){
                    const auto t0 = std::chrono::steady_clock::now();
                    static_cast<DragonWildsBuildingModLoader*>(loader.get())->ImportCookedDefinitions();
                    loaderDurationsUs["buildings.import"] += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
                }
                if(kind=="journal"||kind=="lore"){
                    const auto t0 = std::chrono::steady_clock::now();
                    static_cast<DragonWildsJournalModLoader*>(loader.get())->ImportCookedDefinitions();
                    loaderDurationsUs[kind + ".import"] += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
                }
            }
        }
        if (engineLifecyclePhase == EEngineLifecyclePhase::GameInstanceInit
            && PS::PSConfig::Get()->IsLoaderEnabled("recipes")) {
            for (auto& loader : m_loaders) if (loader->GetModFolderType() == "recipes") {
                const auto t0 = std::chrono::steady_clock::now();
                try {static_cast<DragonWildsRecipeModLoader*>(loader.get())->PrepareReferences();}
                catch(const std::exception& error){
                    if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-021","Warning","Partial",
                        "Recipe reference preparation failed",error.what(),"recipes","Resolution"))
                        PS::Log<LogLevel::Warning>(STR("[LOADER:recipes][PARTIAL] Reference preparation failed: {}. Other loaders continue.\n"),PS::ToWideSafe(error.what()));
                }
                loaderDurationsUs["recipes.prepare"] += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
            }
        }
        // Definitions must exist before any mod's property or appearance consumers.
        if(engineLifecyclePhase==EEngineLifecyclePhase::PostEngineInit) {
            for(auto& loader:m_loaders) {
                const auto& kind=loader->GetModFolderType();
                if(kind!="effects" && kind!="niagara")continue;
                IterateModsFolder([&](const fs::path& path,const fs::path::string_type& owner) {
                    loader->Load(path,owner,engineLifecyclePhase);
                });
                try {loader->FinalizeLoad(engineLifecyclePhase);}
                catch(const std::exception& error){
                    (void)PS::StructuredDiagnosticB3D::Report("RS-CORE-022","Warning","Partial",
                        "Definition finalization exception",error.what(),kind,"Finalization");
                    PS::Log<LogLevel::Warning>(STR("[LOADER:{}][PARTIAL] Definition finalization failed: {}. Other loaders continue.\n"),RC::to_generic_string(kind),PS::ToWideSafe(error.what()));
                }
            }
        }
        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit && m_spawnLoader
            && PS::PSConfig::Get()->IsLoaderEnabled("players"))
        {
            m_spawnLoader->ClearAppearanceSources();
            IterateModsFolder([&](const fs::path& modPath,
                const fs::path::string_type& modName)
            {
                try
                {
                    m_spawnLoader->RegisterAppearanceSource(modPath, modName);
                }
                catch (const std::exception& e)
                {
                    if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-023","Warning","Skipped",
                        "Player appearance source skipped",e.what(),"players/appearance","Application",
                        RC::to_string(modName)))
                        PS::Log<LogLevel::Warning>(
                            STR("[LOADER:players][PARTIAL][MOD:{}] Appearance source skipped: {}. Other sections continue.\n"),
                            modName, PS::ToWideSafe(e.what()));
                }
            });
        }

        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit) {
            LoadWorldBuilderCookedConfigs();
        }

        IterateModsFolder([&](const fs::path& modPath, const fs::path::string_type& modName)
        {
            try
            {
                const auto identity=CachedModIdentity(modPath,modName);
                auto sourceName=identity.Nickname.empty()?identity.Name:identity.Nickname;
                auto sourceVersion=identity.Version;auto sourceSeries=identity.Series;
                try{const auto metadata=CachedModMetadata(modPath);sourceName=metadata.value("nickname",std::string{});if(sourceName.empty())sourceName=metadata.value("name",identity.Name);sourceVersion=metadata.value("version",sourceVersion);sourceSeries=metadata.value("series",sourceSeries);}catch(...){}
                PS::HelpyCacheSources::SetDisplayName(RC::to_string(modName),sourceName,sourceVersion);
                PS::HelpyCacheSources::SetSeries(RC::to_string(modName),sourceSeries);
                PS::SaveBackups::ObserveMod(RC::to_string(modName),sourceName,sourceVersion);
                bool modSuccessful=true;
                PS::StartupTrace::Mark("load mod: " + RC::to_string(modName));

                for (auto& loader : m_loaders)
                {
                    if(loader->GetModFolderType()=="effects" || loader->GetModFolderType()=="niagara")continue;
                    const auto loaderKind = loader->GetModFolderType();
                    PS::StartupTrace::Mark("load loader begin: " + RC::to_string(modName)
                        + "/" + loaderKind);
                    const auto t0 = std::chrono::steady_clock::now();
                    const bool ok = loader->Load(modPath, modName, engineLifecyclePhase);
                    loaderDurationsUs[loaderKind] += std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - t0).count();
                    if (!ok) {
                        buildingOwnershipComplete=false;
                        modSuccessful=false;
                        if (loaderKind == "buildings" && m_buildingLoader)
                            m_buildingLoader->RejectCleanup("building section failed for enabled mod '"
                                + RC::to_string(modName) + "'");
                    }
                    PS::StartupTrace::Mark("load loader end: " + RC::to_string(modName)
                        + "/" + loaderKind);
                }
                if(engineLifecyclePhase==EEngineLifecyclePhase::PostEngineInit && modSuccessful) {
                    PS::Log<LogLevel::Normal>(STR("[MOD:{}][OK] '{}' by '{}' loaded.\n"), modName,
                        PS::ToWideSafe(identity.DisplayName().c_str()),PS::ToWideSafe(identity.Author.c_str()));
                } else if(engineLifecyclePhase==EEngineLifecyclePhase::PostEngineInit) {
                    PS::Log<LogLevel::Warning>(STR("[MOD:{}][PARTIAL] One or more sections were skipped; successfully loaded sections remain active.\n"),modName);
                }
            }
            catch (const std::exception& e)
            {
                buildingOwnershipComplete=false;
                if(engineLifecyclePhase==EEngineLifecyclePhase::PostEngineInit &&
                    !PS::StructuredDiagnosticB3D::Report("RS-CORE-024","Warning","Partial",
                        "Mod metadata or discovery failed",e.what(),"ModDiscovery","Discovery",RC::to_string(modName)))
                    PS::Log<LogLevel::Warning>(STR("[MOD:{}][PARTIAL] Metadata or discovery failed: {}. Other mods continue.\n"), modName, PS::ToWideSafe(e.what()));
            }
        });

        for (auto& loader : m_loaders) {
            const auto loaderKind = loader->GetModFolderType();
            PS::StartupTrace::Mark("finalize loader: " + loaderKind);
            const auto t0 = std::chrono::steady_clock::now();
            try { loader->FinalizeLoad(engineLifecyclePhase); }
            catch (const std::exception& e) {
                buildingOwnershipComplete=false;
                if(engineLifecyclePhase==EEngineLifecyclePhase::PostEngineInit)
                PS::StartupTrace::Mark("ERROR finalize: " + loaderKind);
                (void)PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3D::Report("RS-CORE-020","Warning","Partial",
                    "Loader finalization exception",e.what(),loaderKind,"Finalization"),
                    STR("[LOADER:{}][PARTIAL] Finalization failed: {}. Other loaders continue.\n"), RC::to_generic_string(loaderKind), PS::ToWideSafe(e.what()));
            }
            catch (...) {
                buildingOwnershipComplete=false;
                if(engineLifecyclePhase==EEngineLifecyclePhase::PostEngineInit)
                PS::StartupTrace::Mark("ERROR finalize: " + loaderKind);
                (void)PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3D::Report("RS-CORE-020","Warning","Partial",
                    "Loader finalization exception","An unknown exception interrupted loader finalization; other loaders continue.",
                    loaderKind,"Finalization"),
                    STR("[LOADER:{}][PARTIAL] Finalization failed after an unknown error. Other loaders continue.\n"), RC::to_generic_string(loaderKind));
            }
            loaderDurationsUs[loaderKind] += std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - t0).count();
        }
        {
            std::vector<std::pair<std::string, std::int64_t>> slowLoaders;
            for (const auto& [kind, us] : loaderDurationsUs) {
                const auto ms = us / 1000;
                if (ms >= 25) slowLoaders.emplace_back(kind, ms);
            }
            if (!slowLoaders.empty()) {
                std::ranges::sort(slowLoaders, [](const auto& a, const auto& b) {
                    return a.second != b.second ? a.second > b.second : a.first < b.first;
                });
                std::string breakdown;
                for (const auto& [kind, ms] : slowLoaders) {
                    if (!breakdown.empty()) breakdown += ", ";
                    breakdown += kind + "=" + std::to_string(ms) + "ms";
                }
                const auto* phaseLabel = engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit
                    ? TEXT("PostEngineInit") : TEXT("GameInstanceInit");
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][LOADERS] phase={} {}.\n"),
                    phaseLabel, PS::ToWideSafe(breakdown));
                std::int64_t totalLoaderMs = 0;
                for (const auto& [_, ms] : slowLoaders) totalLoaderMs += ms;
                if (totalLoaderMs >= 2000) {
                    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [summary] Timing ({}): {}.\n"),
                        phaseLabel, PS::ToWideSafe(breakdown));
                }
            }
        }

        if(engineLifecyclePhase==EEngineLifecyclePhase::GameInstanceInit&&m_spawnLoader)
            m_spawnLoader->CompleteBuildingOwnershipSnapshot(buildingOwnershipComplete);

        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit && m_spawnLoader
            && PS::PSConfig::Get()->IsLoaderEnabled("players"))
        {
            if (PS::PSConfig::Get()->IsLoaderEnabled("nameplates"))
            {
                IterateModsFolder([&](const fs::path& modPath, const fs::path::string_type& modName) {
                    const auto nameplatesPath = PS::ModFolderLayout::ResolveLoaderDirectory(modPath,"nameplates");
                    if (nameplatesPath)try {m_spawnLoader->LoadNameplateDefinitions(*nameplatesPath, modName);}
                    catch(const std::exception& error){
                        if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-025","Warning","Skipped",
                            "Nameplate section skipped",error.what(),"nameplates","Application",RC::to_string(modName)))
                            PS::Log<LogLevel::Warning>(STR("[LOADER:nameplates][PARTIAL][MOD:{}] Section skipped: {}. Other mods continue.\n"),modName,PS::ToWideSafe(error.what()));
                    }
                });
                try {m_spawnLoader->FinalizeNameplateDefinitions();}
                catch(const std::exception& error){
                    (void)PS::LogStructuredFallback<LogLevel::Warning>(
                        PS::StructuredDiagnosticB3D::Report("RS-CORE-026","Warning","Partial",
                        "Nameplate finalization exception",error.what(),"nameplates","Finalization"),
                        STR("[LOADER:nameplates][PARTIAL] Finalization failed: {}. Other loaders continue.\n"),PS::ToWideSafe(error.what()));
                }
            }
            IterateModsFolder([&](const fs::path& modPath,
                const fs::path::string_type& modName)
            {
                const auto playersPath = PS::ModFolderLayout::ResolveLoaderDirectory(modPath,"players");
                if (!playersPath) return;
                try
                {
                    m_spawnLoader->LoadPlayerRules(*playersPath, modName);
                }
                catch (const std::exception& e)
                {
                    if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-027","Warning","Skipped",
                        "Player rules section skipped",e.what(),"players","Application",RC::to_string(modName)))
                        PS::Log<LogLevel::Warning>(
                            STR("[LOADER:players][PARTIAL][MOD:{}] Section skipped: {}. Other sections continue.\n"),
                            modName, PS::ToWideSafe(e.what()));
                }
            });
            try {m_spawnLoader->FinalizePlayerRules();}
            catch(const std::exception& error){
                (void)PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3D::Report("RS-CORE-028","Warning","Partial",
                    "Player rules finalization exception",error.what(),"players","Finalization"),
                    STR("[LOADER:players][PARTIAL] Finalization failed: {}. Other loaders continue.\n"),PS::ToWideSafe(error.what()));
            }
        }
        if (engineLifecyclePhase == EEngineLifecyclePhase::GameInstanceInit
            && PS::PSConfig::Get()->GetSettings().advancedRuntime
            && PS::PSConfig::Get()->GetSettings().diagnostics.persistenceLedger)
        {
            try
            {
                const auto output = PS::HostServices::ReferencesDirectory()
                    / "PersistenceLedger.json";
                PS::PersistenceDiagnostics::Write(
                    GetModsPath(), m_orderedMods, output);
                PS::SaveCleanupAttribution::ScanModsDirectory(GetModsPath());
                PS::Log<LogLevel::Normal>(
                    STR("Persistence diagnostic ledger written to '{}'. It is not a cleanup authority.\n"),
                    output.native());
            }
            catch (const std::exception& error)
            {
                if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-029","Warning","Skipped",
                    "Optional persistence ledger unavailable",error.what(),"PersistenceLedger","Finalization"))
                    PS::Log<LogLevel::Warning>(
                        STR("Persistence diagnostic ledger was not written: {}\n"),
                        PS::ToWideSafe(error.what()));
            }
        }
    }

    std::filesystem::path DragonWildsMainLoader::GetModsPath()
    {
        static auto modsPath = fs::path(PS::HostServices::WorkingDirectory()) / "Mods" / "RuneSchema" / "mods";
        return modsPath;
    }

    void DragonWildsMainLoader::GetPakFolders(const TCHAR* CmdLine, TArray<FString>* OutPakFolders)
    {
        GetPakFolders_Hook.call(CmdLine, OutPakFolders);
        if (!OutPakFolders || OutPakFolders->Num() < 0 || OutPakFolders->Num() > 4096) return;
        PS::PakDiscovery::ResetRoots();
        std::vector<fs::path> nativeRoots;
        for (const auto& folder : *OutPakFolders) {
            nativeRoots.emplace_back(folder.GetCharArray().GetData());
            PS::PakDiscovery::RememberRoot(nativeRoots.back());
        }

        try
        {
            UnrealOffsets::InitializeGMalloc();
        }
        catch (const std::exception& e)
        {
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-016","Error","Blocked",
                "Additional PAK mounting unavailable",
                std::string(e.what())+"; RuneSchema plugin and mod PAK paths cannot be added.",
                "GMalloc","Application")) {
                PS::Log<LogLevel::Error>(STR("Failed to initialize GMalloc early: {}\n"), PS::ToWideSafe(e.what()));
                PS::Log<LogLevel::Error>(STR("RuneSchema won't be able to load paks from RuneSchema/plugins or RuneSchema/mods.\n"));
            }
            return;
        }

        const auto runeSchemaRoot=fs::path(PS::HostServices::WorkingDirectory())/"Mods"/"RuneSchema";
        const auto modsRoot=GetModsPath();
        // Stage custom GameplayTags as a co-pak trio under RuneSchema.RegistryBridge/paks/GameplayTags
        // before PluginCatalog::DiscoverRuntime enumerates plugin paks so UE5 mounts the unified superset natively.
        try {
            std::map<std::string, std::string> customTags;
            const bool collectEquipmentTags = PS::PSConfig::Get()->IsLoaderEnabled("equipment");
            const bool collectMountTags = PS::PSConfig::Get()->IsLoaderEnabled("mounts");
            if (collectEquipmentTags || collectMountTags) {
                std::vector<RC::StringType> allMods;
                if (fs::is_directory(modsRoot)) {
                    for (const auto& entry : fs::directory_iterator(modsRoot))
                        if (PS::ModFolderLayout::LooksLikeRuneSchemaMod(entry.path()))
                            allMods.push_back(entry.path().filename().native());
                }
                for (const auto& name : ModLoadOrder::Resolve(modsRoot, allMods)) {
                    const auto modDir = modsRoot / name;
                    const auto ownerStr = RC::to_string(name);
                    PS::GameplayTagsPak::CollectGameplayTagsFromModPaks(modDir, ownerStr, customTags);
                    if (collectEquipmentTags) {
                        if (const auto eqDir = PS::ModFolderLayout::ResolveLoaderDirectory(modDir, "equipment"))
                            PS::GameplayTagsPak::CollectEquipmentGameplayTagsFromFolder(*eqDir, ownerStr, customTags);
                    }
                    if (collectMountTags) {
                        if (const auto mtDir = PS::ModFolderLayout::ResolveLoaderDirectory(modDir, "mounts"))
                            PS::MountDefinitions::CollectMountGameplayTagsFromFolder(*mtDir, ownerStr, customTags);
                    }
                }
                for (const auto& root : SisterContentRoots) {
                    const auto ownerStr = RC::to_string(root.Name);
                    PS::GameplayTagsPak::CollectGameplayTagsFromModPaks(root.Content, ownerStr, customTags);
                    if (collectEquipmentTags) {
                        if (const auto eqDir = PS::ModFolderLayout::ResolveLoaderDirectory(root.Content, "equipment"))
                            PS::GameplayTagsPak::CollectEquipmentGameplayTagsFromFolder(*eqDir, ownerStr, customTags);
                    }
                    if (collectMountTags) {
                        if (const auto mtDir = PS::ModFolderLayout::ResolveLoaderDirectory(root.Content, "mounts"))
                            PS::MountDefinitions::CollectMountGameplayTagsFromFolder(*mtDir, ownerStr, customTags);
                    }
                }
                for (const auto& root : PluginContentRoots) {
                    const auto ownerStr = RC::to_string(root.Name);
                    PS::GameplayTagsPak::CollectGameplayTagsFromModPaks(root.Content, ownerStr, customTags);
                    if (collectEquipmentTags) {
                        if (const auto eqDir = PS::ModFolderLayout::ResolveLoaderDirectory(root.Content, "equipment"))
                            PS::GameplayTagsPak::CollectEquipmentGameplayTagsFromFolder(*eqDir, ownerStr, customTags);
                    }
                    if (collectMountTags) {
                        if (const auto mtDir = PS::ModFolderLayout::ResolveLoaderDirectory(root.Content, "mounts"))
                            PS::MountDefinitions::CollectMountGameplayTagsFromFolder(*mtDir, ownerStr, customTags);
                    }
                }
            }
            std::error_code cleanEc;
            const auto legacyAppDataDir = PS::RuneSchemaData::PlatformDirectory(
                PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection())) / "cache" / "gameplay-tags";
            if (fs::exists(legacyAppDataDir, cleanEc)) fs::remove_all(legacyAppDataDir, cleanEc);
            cleanEc.clear();
            const auto legacyInTreeDir = runeSchemaRoot / "cache" / "gameplay-tags";
            if (fs::exists(legacyInTreeDir, cleanEc)) fs::remove_all(legacyInTreeDir, cleanEc);
            cleanEc.clear();

            fs::path registryBridgeRoot = runeSchemaRoot / "dlls" / "plugins" / "RuneSchema.RegistryBridge";
            if (!fs::is_directory(registryBridgeRoot, cleanEc)) {
                registryBridgeRoot = runeSchemaRoot / "plugins" / "RuneSchema.RegistryBridge";
            }
            if (fs::is_directory(registryBridgeRoot, cleanEc)) {
                if (PS::GameplayTagsPak::SyncCoPakTrio(registryBridgeRoot / "paks" / "GameplayTags", customTags)) {
                    PS::Log<LogLevel::Normal>(STR("[PAK-MOUNT][GAMEPLAY-TAGS] {} custom gameplay tag(s) staged in RuneSchema.RegistryBridge co-pak trio.\n"),
                        customTags.size());
                }
            }
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Warning>(STR("[PAK-MOUNT][GAMEPLAY-TAGS][SKIPPED] Custom gameplay tag co-pak trio was not staged: {}.\n"),
                PS::ToWideSafe(error.what()));
        }
        std::vector<fs::path> pakRoots;
        std::map<fs::path,std::string> pakOwners;
        const auto pluginRootBegin=pakRoots.size();
        try {
            for(const auto& plugin:PS::PluginCatalog::DiscoverRuntime(runeSchemaRoot)) {
                if(!plugin.Enabled)continue;
                try{for(const auto& package:PS::PluginCatalog::PakDirectories(plugin)){pakRoots.push_back(package);pakOwners[package]=plugin.Id;}}
                catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RS-PLUG-009] Plugin '{}' content rejected: {}; independent PAK directories continue.\n"),PS::ToWideSafe(plugin.Id),PS::ToWideSafe(error.what()));}
            }
        } catch(const std::exception& error) {
            pakRoots.resize(pluginRootBegin);
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-017","Error","Blocked",
                "Plugin PAK order rejected",error.what(),"PluginPakOrder","Planning"))
                PS::Log<LogLevel::Error>(STR(
                    "Plugin pak order rejected; no plugin PAK directories were added (fail-closed): {}\n"),
                    PS::ToWideSafe(error.what()));
        }
        std::vector<RC::StringType> discovered;
        PS::MountedModRegistryOwners::Reset();
        if(fs::is_directory(modsRoot))for(const auto& entry:fs::directory_iterator(modsRoot)) {
            if(!entry.is_directory()||entry.is_symlink())continue;
            std::error_code scanError;
            const auto paks=PS::ModFolderLayout::ResolveLoaderDirectory(entry.path(),PS::ModFolderLayout::PakDirectory);
            const auto logicMods=PS::ModFolderLayout::ResolveLoaderDirectory(entry.path(),PS::ModFolderLayout::LogicModDirectory);
            const bool legacy=PS::ModFolderLayout::ContainsLegacyPakContent(entry.path(),scanError);
            if((paks.has_value()||logicMods.has_value()||legacy)&&!scanError)discovered.push_back(entry.path().filename().native());
        }
        const auto modRootBegin=pakRoots.size();
        try {for(const auto& name:ModLoadOrder::Resolve(modsRoot,discovered)) {
            const auto modRoot=modsRoot/name;
            auto readDirectories=PS::ModFolderLayout::PakReadDirectories(modRoot);
            if(readDirectories.empty()) {
                std::error_code legacyError;
                if(PS::ModFolderLayout::ContainsLegacyPakContent(modRoot,legacyError)&&!legacyError)
                    readDirectories.push_back(modRoot);
            }
            for(const auto& directory:readDirectories){pakRoots.push_back(directory);pakOwners[directory]=RC::to_string(name);}
            const auto owner=RC::to_string(name);
            if(!readDirectories.empty())
                PS::Log<LogLevel::Normal>(STR("[PAK-MOUNT][REGISTERED][MOD:{}] {} concrete container director{} registered for Unreal startup.\n"),
                    name,readDirectories.size(),readDirectories.size()==1?STR("y"):STR("ies"));
            if(!PS::MountedModRegistryOwners::Remember(owner))
                PS::Log<LogLevel::Verbose>(STR("Mod folder '{}' cannot use conventional cooked-registry fallback; use Asset Registry metadata or an underscore-only folder name.\n"),name);
        }}
        catch(const std::exception& error) {
            pakRoots.resize(modRootBegin);
            if (!PS::StructuredDiagnosticB3D::Report("RS-CORE-018","Error","Blocked",
                "Mod PAK order rejected",error.what(),"ModPakOrder","Planning"))
                PS::Log<LogLevel::Error>(STR(
                    "Mod pak order rejected; no mod PAK directories were added (fail-closed): {}\n"),
                    PS::ToWideSafe(error.what()));
        }
        for (const auto& root : SisterContentRoots) {
            try {
                const auto directories = PS::ModFolderLayout::PakReadDirectories(root.Content);
                const auto owner = RC::to_string(root.Name);
                for (const auto& directory : directories) {
                    pakRoots.push_back(directory);
                    pakOwners[directory] = owner;
                }
                if (!directories.empty()) {
                    PS::MountedModRegistryOwners::Remember(owner);
                    PS::Log<LogLevel::Normal>(STR("[SISTER-CONTENT][PAK] {}: {} startup container directories.\n"),
                        root.Name, directories.size());
                }
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Warning>(STR("[SISTER-CONTENT][PAK][SKIPPED] {}: {}.\n"),
                    root.Name, PS::ToWideSafe(error.what()));
            }
        }
        // Plugin content shares the plugin's PAKs (mounted with the plugin roots above).
        for (const auto& root : PluginContentRoots)
            (void)PS::MountedModRegistryOwners::Remember(RC::to_string(root.Name));
        for (const auto& paks : PS::PakLoader::Roots()) {
            if (!PS::PakLoader::AlreadyRegistered(paks, nativeRoots)
                && !PS::PakLoader::AlreadyRegistered(paks, pakRoots))
                pakRoots.push_back(paks);
        }
        std::unordered_set<std::wstring> registered;
        size_t addedPakDirectories = 0;
        for (const auto& pakRoot : pakRoots) {
            if(!fs::is_directory(pakRoot))continue;
            const auto canonical=fs::weakly_canonical(pakRoot).wstring();if(!registered.emplace(canonical).second)continue;
            const auto absolute = pakRoot.native();
            const auto withSuffix = std::format(STR("{}/"), RC::to_generic_string(absolute));
            OutPakFolders->Add(FString(withSuffix.c_str()));
            PS::PakDiscovery::RememberRoot(pakRoot,pakOwners[pakRoot]);
            ++addedPakDirectories;
        }
        if (addedPakDirectories)
            PS::Log<LogLevel::Verbose>(STR("Added {} ordered RuneSchema .pak read director{}.\n"),
                addedPakDirectories, addedPakDirectories == 1 ? STR("y") : STR("ies"));
        // Pre-warm the container directory census on a background thread while Unreal finishes booting.
        DragonWildsRegistryLoader::StartBackgroundPakCensus();
    }

    void DragonWildsMainLoader::OnDataTableSerialized(RC::Unreal::UDataTable* This, RC::Unreal::FArchive* Archive)
    {
        DatatableSerialize_Hook.call(This, Archive);

        for (auto& Callback : DatatableSerializeCallbacks)
        {
            Callback(This);
        }
    }

    void DragonWildsMainLoader::OnGameInstanceInit(RC::Unreal::UObject* This)
    {
        GameInstanceInit_Hook.call(This);

        // A startup abort clears the list while a callback is running; iterate a copy.
        const auto callbacks = GameInstanceInitCallbacks;
        for (auto& Callback : callbacks)
        {
            Callback(This);
        }
    }
}
