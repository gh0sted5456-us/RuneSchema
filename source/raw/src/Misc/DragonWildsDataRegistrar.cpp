#include "Core/RuneSchemaDataRoot.h"
#include "Loader/SkillPerkIndex.h"
#include "Loader/NativeAssetPrefetch.h"
#include "Loader/SpellBookSkillOrderFix.h"
#include "Loader/UtilitySpellRuntime.h"
#include "Loader/MountRuntime.h"
#include "Utility/NativeFunctionHook.h"
#include <Windows.h>
#include <charconv>
#include <chrono>
#include <cstring>
#include <cctype>
#include <algorithm>
#include <array>
#include <fstream>
#include <filesystem>
#include <limits>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include "Unreal/Hooks.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/World.hpp"
#include "Unreal/Engine/UDataTable.hpp"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftClassPtr.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Structs/Custom/FScriptSetHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Utility/Logging.h"
#include "Utility/StartupTrace.h"
#include "Utility/StructuredDiagnosticB3C.h"
#include "Utility/Config.h"
#include "Utility/AssetAliases.h"
#include "Core/ConfigFiles.h"
#include "Core/AssetPreloadPlan.h"
#include "RSSavesVaultSettings.h"
#ifdef interface
#undef interface
#endif
#include "Core/RecipeBatchWork.h"
#include "Core/NativeAssetLoadTiming.h"
#include "Core/CharacterSaveEditor.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/CookedEnumContract.h"
#include "Core/SkillTypeAllocation.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "Loader/VendorCategoryText.h"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/Property/NumericPropertyTypes.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Core/HelpyCacheSources.h"
#include "Core/RegistryEnrollment.h"
#include "Core/NetworkIdentityPlan.h"
#include "Core/CacheBundleIO.h"
#include "Core/RegistrationDiagnostics.h"
#include "Core/NetworkIdentityState.h"
#include "Loader/AssetProvenance.h"
#include "Loader/AssetAuthoringMetadata.h"
#include "Loader/QuestNativeRegistry.h"
#include "Core/RegistryProvenance.h"
#include "Core/SaveCleanup.h"
#include "Core/RSSavesKeptRecords.h"
#include "SaveCleanupAttribution.h"
#include "Runtime/PluginHost.h"
#include "Loader/BootClassSnapshot.h"
#include "Core/WorldCleanupPolicy.h"
#include "Core/LoadProtectionNotice.h"
#include "Core/SaveRegistrySnapshot.h"
#include "Core/SavePruneBackup.h"
#include "Core/HelpySourceCache.h"
#include "Core/ItemSource.h"
#include "Runtime/Storefront.h"
#include "Runtime/HostServices.h"
#include "Runtime/NativePersistenceRecovery.h"
#include "Core/CharacterLoadAudit.h"
#include "Misc/DragonWildsDataRegistrar.h"
#include "Loader/BinkVideoResolver.h"
#include "Loader/MovieSubloader.h"
#include "Core/SkillDefinitions.h"
#include "Core/PrayerDefinitions.h"
#include "Loader/PrayerRuntime.h"
#include "Loader/ExtendedLoadersRuntime.h"
#include "Loader/EquipmentWearableBridge.h"
#include "Unreal/UAssetRegistryHelpers.hpp"
#include "Unreal/UAssetRegistry.hpp"
#include "Unreal/FAssetData.hpp"
#include "Runtime/NetworkContext.h"

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
    namespace {
        constexpr std::size_t CharacterSaveLimit = 8 * 1024 * 1024;
        constexpr std::size_t CharacterBackupRetention = 5;
        thread_local std::unordered_map<UObject*, std::string>* ActiveStartupObjectPathCache = nullptr;

        struct TransparentWideHash {
            using is_transparent = void;
            std::size_t operator()(std::wstring_view value) const noexcept {
                return std::hash<std::wstring_view>{}(value);
            }
            std::size_t operator()(const RC::StringType& value) const noexcept {
                return std::hash<std::wstring_view>{}(value);
            }
        };
        struct TransparentWideEqual {
            using is_transparent = void;
            bool operator()(std::wstring_view a, std::wstring_view b) const noexcept { return a == b; }
        };

        std::wstring_view FStringView(const FString* value) noexcept {
            if (!value) return {};
            const auto& chars = value->GetCharArray();
            if (chars.Num() <= 1 || !chars.GetData()) return {};
            const auto count = static_cast<std::size_t>(chars.Num() - 1);
            return std::wstring_view(chars.GetData(), count);
        }

        std::string FStringViewToUtf8(std::wstring_view wide) {
            if (wide.empty()) return {};
            std::string out;
            out.reserve(wide.size());
            bool pureAscii = true;
            for (const wchar_t ch : wide) {
                if (static_cast<std::uint16_t>(ch) >= 0x80u) {
                    pureAscii = false;
                    break;
                }
                out.push_back(static_cast<char>(ch));
            }
            if (pureAscii) return out;
            return RC::to_string(RC::StringType(wide));
        }

        std::string FStringToUtf8(const FString* value) {
            return FStringViewToUtf8(FStringView(value));
        }

        struct NetworkRegistryAudit {
            bool Valid = false;
            std::size_t Count = 0;
            FMapProperty* ReverseProperty = nullptr;
            FArrayProperty* ArrayProperty = nullptr;
            std::unordered_set<UObject*> Objects;
            std::vector<UObject*> OrderedObjects;
            std::vector<std::string> OrderedPaths;
            std::string Fingerprint;
            std::string Detail;
        };

        const std::string& CachedObjectPath(UObject* object,
            std::unordered_map<UObject*, std::string>* pathCache,
            std::string& scratch)
        {
            if (!pathCache)
            {
                scratch = FStringViewToUtf8(object->GetPathName());
                return scratch;
            }
            auto [it, inserted] = pathCache->try_emplace(object);
            if (inserted)
                it->second = FStringViewToUtf8(object->GetPathName());
            return it->second;
        }

        bool InsertIntoMapHelper(UECustom::FScriptMapHelper& helper,
            const FString& key, UObject* value)
        {
            UECustom::FManagedValue pair;
            helper.InitializePair(pair);
            *static_cast<FString*>(helper.GetKeyPtr(pair.GetData())) = key;
            *static_cast<UObject**>(helper.GetValuePtr(pair.GetData())) = value;
            helper.Add(pair);
            auto* stored = helper.FindValue(&key);
            UObject* existingValue = nullptr;
            if (stored) std::memcpy(&existingValue, stored, sizeof(existingValue));
            return existingValue == value;
        }

        NetworkRegistryAudit AuditNetworkRegistry(UObject* subsystem,
            std::unordered_map<UObject*, std::string>* pathCache = nullptr,
            bool includeOrdered = true,
            bool computeFingerprint = true)
        {
            NetworkRegistryAudit result;
            if (!subsystem || !subsystem->GetClassPrivate())
            {
                result.Detail = "subsystem is unavailable";
                return result;
            }
            auto* reverseProperty = CastField<FMapProperty>(
                PropertyHelper::GetPropertyByName(
                    subsystem->GetClassPrivate(), TEXT("DataToNetIdMap")));
            auto* arrayProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(
                    subsystem->GetClassPrivate(), TEXT("NetIdToData")));
            if (!reverseProperty || !arrayProperty)
            {
                result.Detail = "forward or reverse network registry is unavailable";
                return result;
            }
            auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
            if (!array || array->Num() < 0
                || static_cast<std::size_t>(array->Num()) > PS::NetworkIdentityPlan::Capacity)
            {
                result.Detail = "network registry array has an invalid size";
                return result;
            }

            UECustom::FScriptMapHelper reverse(reverseProperty,
                reverseProperty->ContainerPtrToValuePtr<void>(subsystem));
            FScriptArrayHelper entries(arrayProperty, array);
            const auto count = static_cast<std::size_t>(entries.Num());
            const auto subsystemPath = RC::to_string(subsystem->GetClassPrivate()->GetPathName());
            const bool isItemSubsystem = (subsystemPath == "/Script/Dominion.ItemSubsystem");
            std::vector<UObject*> entryObjects;
            entryObjects.reserve(count);
            std::vector<std::string> orderedPaths;
            if (includeOrdered) {
                orderedPaths.reserve(count);
                result.OrderedObjects.reserve(count);
            }
            std::unordered_set<UObject*> seen;
            seen.reserve(count);
            PS::NetworkIdentityPlan::FingerprintHasher hasher;
            std::string pathScratch;
            std::string normScratch;
            for (int32 index = 0; index < entries.Num(); ++index)
            {
                UObject* object = nullptr;
                std::memcpy(&object, entries.GetRawPtr(index), sizeof(object));
                if (!object || !seen.emplace(object).second)
                {
                    result.Detail = "network registry contains a null or duplicate object";
                    return result;
                }
                entryObjects.push_back(object);
                if (includeOrdered) {
                    const auto& cachedPath = CachedObjectPath(object, pathCache, pathScratch);
                    orderedPaths.push_back(cachedPath);
                    if (isItemSubsystem) PS::NetworkIdentityPlan::NormalizeItemPath(orderedPaths.back(), subsystemPath);
                    if (computeFingerprint) hasher.Add(orderedPaths.back());
                    result.OrderedObjects.push_back(object);
                } else if (computeFingerprint) {
                    const auto& cachedPath = CachedObjectPath(object, pathCache, pathScratch);
                    if (isItemSubsystem) {
                        normScratch = cachedPath;
                        PS::NetworkIdentityPlan::NormalizeItemPath(normScratch, subsystemPath);
                        hasher.Add(normScratch);
                    } else {
                        hasher.Add(cachedPath);
                    }
                }
            }

            // Single pass over reverse map proves exact bijection with entries[] without
            // count virtual FindValue/GetValueTypeHash/Identical calls.
            std::vector<std::uint8_t> reverseSeen(count, 0);
            std::size_t reverseCount = 0;
            bool reverseValid = true;
            std::string reverseError;
            reverse.ForEachPair([&](void* keyPtr, void* valuePtr) {
                ++reverseCount;
                if (!reverseValid) return;
                UObject* revObj = nullptr;
                std::uint16_t reverseId = 0;
                std::memcpy(&revObj, keyPtr, sizeof(revObj));
                std::memcpy(&reverseId, valuePtr, sizeof(reverseId));
                if (reverseId >= count || entryObjects[reverseId] != revObj)
                {
                    reverseValid = false;
                    reverseError = "network registry forward/reverse IDs disagree";
                    return;
                }
                if (reverseSeen[reverseId]++ != 0)
                {
                    reverseValid = false;
                    reverseError = "network registry reverse map has extra or invalid entries";
                }
            });
            if (!reverseValid)
            {
                result.Detail = std::move(reverseError);
                return result;
            }
            if (reverseCount != count)
            {
                result.Detail = reverseCount < count
                    ? "network registry reverse entry is missing"
                    : "network registry reverse map has extra or invalid entries";
                return result;
            }
            result.Valid = true;
            result.ReverseProperty = reverseProperty;
            result.ArrayProperty = arrayProperty;
            result.Count = count;
            result.Objects = std::move(seen);
            if (computeFingerprint) result.Fingerprint = hasher.Finalize();
            if (includeOrdered) result.OrderedPaths = std::move(orderedPaths);
            return result;
        }

        struct CharacterText {
            std::string Utf8;
            bool Utf16Le = false;
        };

        CharacterText DecodeCharacterText(const std::string& bytes)
        {
            if (bytes.size() < 2
                || static_cast<unsigned char>(bytes[0]) != 0xff
                || static_cast<unsigned char>(bytes[1]) != 0xfe)
                return {bytes, false};
            if ((bytes.size() - 2) % sizeof(wchar_t))
                throw std::runtime_error("UTF-16 character save has an incomplete code unit");
            std::wstring wide((bytes.size() - 2) / sizeof(wchar_t), L'\0');
            std::memcpy(wide.data(), bytes.data() + 2,
                wide.size() * sizeof(wchar_t));
            const auto length = WideCharToMultiByte(CP_UTF8,
                WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(wide.size()),
                nullptr, 0, nullptr, nullptr);
            if (length <= 0) throw std::runtime_error(
                "UTF-16 character save could not be decoded");
            std::string utf8(length, '\0');
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                    wide.data(), static_cast<int>(wide.size()), utf8.data(),
                    length, nullptr, nullptr) != length)
                throw std::runtime_error("UTF-16 character save decoding changed");
            return {std::move(utf8), true};
        }

        std::string EncodeCharacterText(const nlohmann::json& document,
            bool utf16Le)
        {
            auto text = document.dump(1, '\t', false,
                nlohmann::json::error_handler_t::strict);
            if (!utf16Le) return text;
            const auto length = MultiByteToWideChar(CP_UTF8,
                MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                nullptr, 0);
            if (length <= 0) throw std::runtime_error(
                "Clean character save could not be encoded as UTF-16");
            std::wstring wide(length, L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                    text.data(), static_cast<int>(text.size()), wide.data(),
                    length) != length)
                throw std::runtime_error("Clean character save encoding changed");
            std::string encoded("\xff\xfe", 2);
            encoded.append(reinterpret_cast<const char*>(wide.data()),
                wide.size() * sizeof(wchar_t));
            return encoded;
        }

        nlohmann::json ParseCharacterText(const std::string& bytes)
        {
            const auto decoded = DecodeCharacterText(bytes);
            return nlohmann::json::parse(decoded.Utf8, nullptr, true, true);
        }

        std::string LowerAscii(std::string value)
        {
            std::ranges::transform(value, value.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return value;
        }

        std::unordered_set<std::string> MountedModRootNames()
        {
            std::unordered_set<std::string> roots;
            const auto mods = PS::HostServices::WorkingDirectory()
                / L"Mods" / L"RuneSchema" / L"mods";
            std::error_code error;
            if (!std::filesystem::is_directory(mods, error)) return roots;
            for (std::filesystem::recursive_directory_iterator iterator(
                    mods, std::filesystem::directory_options::skip_permission_denied,
                    error), end;
                iterator != end && !error; iterator.increment(error))
            {
                const auto& entry = *iterator;
                if (entry.is_directory(error))
                {
                    roots.insert(LowerAscii(
                        entry.path().filename().string()));
                    continue;
                }
                if (!entry.is_regular_file(error)
                    || LowerAscii(entry.path().extension().string()) != ".pak")
                    continue;
                auto stem = LowerAscii(entry.path().stem().string());
                if (stem.ends_with("_p")) stem.resize(stem.size() - 2);
                if (!stem.empty()) roots.insert(std::move(stem));
            }
            return roots;
        }

        bool IsPersistenceAssetClass(const std::string& assetClass)
        {
            static const std::unordered_set<std::string> classes{
                "ItemData", "RecipeData", "QuestData",
                "JournalEntryWorldData", "DominionSpellData", "ModularAbilityData",
                "UtilitySpellData", "HeldEquipmentEffectData",
                "PrayerDataAsset", "GodDataAsset",
                "MountData", "SkillData"
            };
            return classes.contains(assetClass);
        }

        std::string AssetClassName(FAssetData& asset)
        {
            auto value = RC::to_string(
                asset.AssetClassPath().GetAssetName().ToString());
            // Modern UE builds retain the legacy AssetClass FName but can
            // expose an empty AssetClassPath through compatibility wrappers.
            if (value.empty() || value == "None")
                value = RC::to_string(asset.AssetClass().ToString());
            const auto separator = value.find_last_of("./:");
            if (separator != std::string::npos)
                value.erase(0, separator + 1);
            return value;
        }

        std::filesystem::path LocalCharacterSaveDirectory()
        {
            return PS::RuneSchemaData::GameSavedDirectory()/L"SaveCharacters";
        }

        struct CharacterBackup {
            std::filesystem::path Path;
            std::filesystem::file_time_type Modified{};
        };

        std::vector<CharacterBackup> OwnedCharacterBackups(
            const std::filesystem::path& source)
        {
            std::vector<CharacterBackup> backups;
            const auto parent = source.parent_path();
            const auto prefix = source.filename().wstring()
                + L".runeschema-startup-";
            std::error_code error;
            for (std::filesystem::directory_iterator iterator(
                    parent, std::filesystem::directory_options::skip_permission_denied,
                    error), end;
                iterator != end && !error; iterator.increment(error))
            {
                const auto& entry = *iterator;
                std::error_code entryError;
                if (!entry.is_regular_file(entryError)) continue;
                const auto name = entry.path().filename().wstring();
                if (!name.starts_with(prefix) || !name.ends_with(L".bak"))
                    continue;
                backups.push_back({entry.path(), entry.last_write_time(entryError)});
            }
            std::ranges::sort(backups, [](const auto& left, const auto& right) {
                return left.Modified > right.Modified;
            });
            return backups;
        }

        std::filesystem::path BackupCharacterSave(
            const std::filesystem::path& source, const std::string& original,bool enteringWorld=false)
        {
            const auto guid=PS::CharacterSaveEditor::Identity(PS::SavePruneBackup::Decode(original));
            const auto runtime=std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));
            PS::SavePruneBackup::Write(PS::SavePruneBackup::Directory(runtime),original,guid,enteringWorld);
            for (const auto& existing : OwnedCharacterBackups(source))
            {
                try
                {
                    if (PS::ConfigFiles::Read(existing.Path, CharacterSaveLimit)
                            == original)
                    {
                        PS::Log<LogLevel::Verbose>(STR(
                            "[PERSISTENCE-BACKUP][REUSED] '{}'.\n"),
                            existing.Path.filename().wstring());
                        return existing.Path;
                    }
                }
                catch (...) {}
            }

            auto backup = source;
            backup += L".runeschema-startup-" + std::to_wstring(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count())
                + L".bak";
            if (!std::filesystem::copy_file(source, backup,
                    std::filesystem::copy_options::none))
                throw std::runtime_error("Character save backup was not created");
            if(PS::ConfigFiles::Read(backup,CharacterSaveLimit)!=original)
                throw std::runtime_error("Character save backup did not verify; original retained");
            return backup;
        }

        void PruneCharacterBackups(const std::filesystem::path& source)
        {
            auto backups = OwnedCharacterBackups(source);
            std::size_t removed = 0;
            for (std::size_t index = CharacterBackupRetention;
                index < backups.size(); ++index)
            {
                std::error_code error;
                if (std::filesystem::remove(backups[index].Path, error)) ++removed;
                else if (error)
                    PS::Log<LogLevel::Warning>(STR(
                        "[PERSISTENCE-BACKUP][RETAINED] Old RuneSchema backup '{}' could not be removed: {}.\n"),
                        backups[index].Path.filename().wstring(),
                        PS::ToWideSafe(error.message()));
            }
            if (removed)
                PS::Log<LogLevel::Normal>(STR(
                    "[PERSISTENCE-BACKUP][PRUNED] removed={} retained={} character='{}'.\n"),
                    removed, std::min(backups.size(), CharacterBackupRetention),
                    source.filename().wstring());
        }

        void ReplaceCharacterSave(const std::filesystem::path& path,
            const std::string& original, const nlohmann::json& clean,
            bool utf16Le,bool enteringWorld=false)
        {
            const auto encoded = EncodeCharacterText(clean, utf16Le);
            if (ParseCharacterText(encoded) != clean)
                throw std::runtime_error("Clean character save failed pre-write verification");
            if (PS::ConfigFiles::Read(path, CharacterSaveLimit) != original)
                throw std::runtime_error("Character save changed during cleanup");
            const auto backup = BackupCharacterSave(path, original,enteringWorld);
            try {
                PS::ConfigFiles::Write(path, encoded);
                if (ParseCharacterText(PS::ConfigFiles::Read(
                        path, CharacterSaveLimit)) != clean)
                    throw std::runtime_error(
                        "Character save failed post-write verification");
                PruneCharacterBackups(path);
            } catch (...) {
                try {
                    if (PS::ConfigFiles::Read(path, CharacterSaveLimit)
                            != original)
                        PS::ConfigFiles::Write(path, original);
                } catch (...) {
                    PS::Log<LogLevel::Error>(STR(
                        "[PERSISTENCE-PRUNER][FATAL-RESTORE] '{}' could not be restored automatically; use backup '{}'.\n"),
                        path.filename().wstring(), backup.filename().wstring());
                }
                throw;
            }
        }
    }

    static constexpr const TCHAR* ItemDataClassPath = TEXT("/Script/Dominion.ItemData");
    static constexpr const TCHAR* RecipeDataClassPath = TEXT("/Script/Dominion.RecipeData");
    static constexpr const TCHAR* QuestDataClassPath = TEXT("/Script/Dominion.QuestData");
    static constexpr const TCHAR* UtilitySpellDataClassPath = TEXT("/Script/Dominion.UtilitySpellData");
    static constexpr const TCHAR* PrayerDataClassPath = TEXT("/Script/Dominion.PrayerDataAsset");
    static constexpr const TCHAR* GodDataClassPath = TEXT("/Script/Dominion.GodDataAsset");
    static constexpr const TCHAR* JournalSubsystemClassPath = TEXT("/Script/Dominion.JournalSubsystem");

    static constexpr struct {
        const TCHAR* DataClassPath;
        const TCHAR* SubsystemClassPath;
        const TCHAR* ExcludedClassPath;
        bool CleanupAuthority;
        const TCHAR* StatusTag;
        const TCHAR* LegacyDataClassPath = nullptr;
        const TCHAR* LegacySubsystemClassPath = nullptr;
    } RegistryBindings[] = {
        { TEXT("/Script/Dominion.ItemData"), TEXT("/Script/Dominion.ItemSubsystem"), nullptr, true, TEXT("ITEM") },
        { TEXT("/Script/Dominion.RecipeData"), TEXT("/Script/Dominion.RecipeSubsystem"), nullptr, true, TEXT("RECIPE") },
        { TEXT("/Script/Dominion.QuestData"), TEXT("/Script/Dominion.QuestDataSubsystem"), nullptr, true, TEXT("QUEST") },
        // Combat spells / modular abilities derive directly from ModularAbilityData (Luminance)
        // or DominionSpellData (pre-Luminance). Utility spells form a derived branch and must
        // never receive combat net IDs as well.
        { TEXT("/Script/Dominion.ModularAbilityData"),
            TEXT("/Script/Dominion.ModularAbilityDataSubsystem"),
            TEXT("/Script/Dominion.UtilitySpellData"), false,
            TEXT("COMBAT-SPELL"),
            TEXT("/Script/Dominion.DominionSpellData"),
            TEXT("/Script/Dominion.CombatSpellDataSubsystem") },
        { TEXT("/Script/Dominion.UtilitySpellData"),
            TEXT("/Script/Dominion.UtilitySpellDataSubsystem"), nullptr, false,
            TEXT("UTILITY-SPELL") },
        { TEXT("/Script/Dominion.HeldEquipmentEffectData"),
            TEXT("/Script/Dominion.HeldEquipmentEffectDataSubsystem"), nullptr, false,
            TEXT("EQUIPMENT-EFFECT") },
        { TEXT("/Script/Dominion.GodDataAsset"),
            TEXT("/Script/Dominion.GodDataSubsystem"), nullptr, true,
            TEXT("GOD") },
        { TEXT("/Script/Dominion.PrayerDataAsset"),
            TEXT("/Script/Dominion.PrayerDataSubsystem"), nullptr, true,
            TEXT("PRAYER") },
    };

    static bool IsCharacterJsonLoadFunction(UFunction* function)
    {
        if (!function) return false;
        static const FName playerState(TEXT("ProcessPlayerStateLoad"),FNAME_Add),persistentResult(TEXT("OnPersistentStoreLoadPlayerResult"),FNAME_Add),loadingComplete(TEXT("OnLoadingComplete"),FNAME_Add),jsonState(TEXT("LoadStateFromJson"),FNAME_Add),diskResult(TEXT("Server_ReceiveLoadFromDisk"),FNAME_Add);
        const auto name = function->GetFName();
        if(name==diskResult) {
            static auto* native=UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
                nullptr,nullptr,TEXT("/Script/Dominion.DominionPlayerControllerBase:Server_ReceiveLoadFromDisk"));
            return native&&function==native;
        }
        if(name==loadingComplete) {
            static auto* native=UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
                nullptr,nullptr,TEXT("/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete"));
            return native&&function==native;
        }
        return name==playerState||name==persistentResult||name==jsonState;
    }

    static bool IsGameplayCharacterLoadContext(UObject* context)
    {
        auto* world=context?context->GetWorld():nullptr;
        if(!world||world->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed|RF_FinishDestroyed)))return false;
        auto* field=CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(world->GetClassPrivate(),TEXT("GameState")));
        if(!DragonWilds::ReflectedContract::Fits(field,world->GetClassPrivate()->GetPropertiesSize())
            ||field->GetElementSize()!=sizeof(UObject*))return false;
        auto* state=field->GetObjectPropertyValue(field->ContainerPtrToValuePtr<void>(world));
        static auto* gameplayClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr,nullptr,TEXT("/Script/Engine.GameStateBase"));
        const bool gameplay=gameplayClass&&state&&state->IsA(gameplayClass)&&state->GetWorld()==world
            &&!state->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed));
        return PS::WorldCleanupPolicy::CharacterEntryEligible(gameplay,world->GetName());
    }

    static bool IsCombatComponentReadyFunction(UFunction* function)
    {
        if (!function) return false;
        static const FName restart(TEXT("ClientRestart"),FNAME_Add),inventory(TEXT("OnInventoryLoadedFromSave"),FNAME_Add),personal(TEXT("OnPersonalInventoryLoadedFromSave"),FNAME_Add);
        const auto name=function->GetFName();
        if(name!=restart&&name!=inventory&&name!=personal)return false;
        const auto path = function->GetPathName();
        return path == TEXT("/Script/Engine.PlayerController:ClientRestart")
            || path == TEXT("/Script/Dominion.DominionPlayerController:OnInventoryLoadedFromSave")
            || path == TEXT("/Script/Dominion.DominionPlayerController:OnPersonalInventoryLoadedFromSave");
    }

    // Read-only: live PersistenceIDs in PrayerDataSubsystem / GodDataSubsystem so Lua mods that
    // register prayers or gods after the startup snapshot are never treated as orphans.
    static std::vector<std::string> LiveSubsystemPersistenceIds(const TCHAR* subsystemClassPath)
    {
        std::vector<std::string> ids;
        auto* subsystemClass = ActorHelper::ResolveClass(subsystemClassPath);
        if (!subsystemClass) return ids;
        TArray<UObject*> subsystems;
        UECustom::UObjectGlobals::GetObjectsOfClass(subsystemClass, subsystems, true);
        for (auto* subsystem : subsystems)
        {
            if (!subsystem || subsystem->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                continue;
            auto* map = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
                subsystem->GetClassPrivate(), TEXT("PersistenceIDToDataMap")));
            if (!map || !CastField<FStrProperty>(map->GetKeyProp())) continue;
            UECustom::FScriptMapHelper view(map, map->ContainerPtrToValuePtr<void>(subsystem));
            view.ForEachPair([&](void* keyPtr, void*) {
                auto* key = static_cast<FString*>(keyPtr);
                if (key && key->GetCharArray().Num() > 1) ids.push_back(FStringToUtf8(key));
            });
        }
        return ids;
    }

    static std::vector<std::string> LivePrayerIds()
    {
        return LiveSubsystemPersistenceIds(TEXT("/Script/Dominion.PrayerDataSubsystem"));
    }

    static std::vector<std::string> LiveGodIds()
    {
        return LiveSubsystemPersistenceIds(TEXT("/Script/Dominion.GodDataSubsystem"));
    }

    static std::vector<std::string> LiveSkillIds()
    {
        return LiveSubsystemPersistenceIds(TEXT("/Script/Dominion.SkillSubsystem"));
    }

    static std::vector<std::string> LiveEquipmentEffectIds()
    {
        return LiveSubsystemPersistenceIds(TEXT("/Script/Dominion.HeldEquipmentEffectDataSubsystem"));
    }

    // Match DragonWildsBuildingModLoader's native building registry baseline (>= 700 pieces;
    // base game registers 1,100+). Never certify or prune character building unlocks from a
    // partial BuildingPieceSubsystem view.
    static constexpr std::size_t MinimumNativeBuildingsForCleanup = 700;
    static constexpr const TCHAR* BuildCatalogueAssetPath =
        TEXT("/Game/Gameplay/BaseBuilding_New/BuildingPieces/DA_BuildPieceCatalogue_Default.DA_BuildPieceCatalogue_Default");

    static void CollectBuildCataloguePersistenceIds(std::unordered_set<std::string>& out)
    {
        auto* catalogue = UECustom::UObjectGlobals::StaticFindObject(
            nullptr, nullptr, BuildCatalogueAssetPath, false);
        if (!catalogue || catalogue->HasAnyFlags(static_cast<EObjectFlags>(
                RF_BeginDestroyed | RF_FinishDestroyed)))
            return;
        auto* setProperty = CastField<FSetProperty>(PropertyHelper::GetPropertyByName(
            catalogue->GetClassPrivate(), TEXT("AllPiecesInCatalogue")));
        if (!setProperty) return;
        auto* elemProp = setProperty->GetElementProp();
        if (!elemProp || !CastField<FStrProperty>(elemProp)) return;
        auto* rawSet = static_cast<FScriptSet*>(setProperty->ContainerPtrToValuePtr<void>(catalogue));
        if (!rawSet || rawSet->Num() <= 0) return;
        const auto layout = FScriptSet::GetScriptLayout(elemProp->GetSize(), elemProp->GetMinAlignment());
        out.reserve(out.size() + static_cast<std::size_t>(rawSet->Num()));
        for (int32 i = 0; i < rawSet->GetMaxIndex(); ++i)
        {
            if (!rawSet->IsValidIndex(i)) continue;
            const auto* existing = static_cast<const FString*>(rawSet->GetData(i, layout));
            if (existing && existing->GetCharArray().Num() > 1 && existing->GetCharArray().GetData())
                out.insert(FStringToUtf8(existing));
        }
    }

    struct LiveBuildingSnapshot
    {
        std::size_t SubsystemCount = 0;
        std::vector<std::string> Ids;
    };

    // Read-only: live PersistenceIDs from BuildingPieceSubsystem and DA_BuildPieceCatalogue_Default
    // so vanilla, DLC, or late-registered building pieces are never mistaken for orphans.
    static LiveBuildingSnapshot LiveBuildingIds()
    {
        LiveBuildingSnapshot result;
        std::unordered_set<std::string> unique;
        if (auto* buildingClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, TEXT("/Script/Dominion.BuildingPieceSubsystem"), false))
        {
            TArray<UObject*> subsystems;
            UECustom::UObjectGlobals::GetObjectsOfClass(buildingClass, subsystems, true);
            for (auto* subsystem : subsystems)
            {
                if (!subsystem || subsystem->HasAnyFlags(static_cast<EObjectFlags>(
                        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                    continue;
                auto* buildingMap = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
                    subsystem->GetClassPrivate(), TEXT("PersistenceIDToDataMap")));
                if (!buildingMap) continue;
                auto* keyProp = buildingMap->GetKeyProp();
                UECustom::FScriptMapHelper view(buildingMap, buildingMap->ContainerPtrToValuePtr<void>(subsystem));
                if (CastField<FStrProperty>(keyProp))
                {
                    view.ForEachPair([&](void* keyPtr, void*) {
                        auto* key = static_cast<FString*>(keyPtr);
                        if (key && key->GetCharArray().Num() > 1)
                            unique.insert(FStringToUtf8(key));
                    });
                }
                else if (auto* nameProp = CastField<FNameProperty>(keyProp))
                {
                    view.ForEachPair([&](void* keyPtr, void*) {
                        const auto val = nameProp->GetPropertyValue(keyPtr);
                        if (val != FName(NAME_None))
                            unique.insert(RC::to_string(val.ToString()));
                    });
                }
            }
        }
        result.SubsystemCount = unique.size();
        CollectBuildCataloguePersistenceIds(unique);
        result.Ids.assign(unique.begin(), unique.end());
        return result;
    }

    static void RefreshLiveBuildingsForCleanup()
    {
        const auto live = LiveBuildingIds();
        if (live.SubsystemCount < MinimumNativeBuildingsForCleanup
            || !PS::SaveCleanup::IncludeVerifiedBuildings(live.Ids))
        {
            PS::SaveCleanup::WithdrawBuildingCleanup();
        }
    }

    static std::string RegistryFingerprint(
        const PS::SaveCleanup::RegistrySnapshot& snapshot)
    {
        std::uint64_t h1 = 14695981039346656037ULL;
        std::uint64_t h2 = 0x9e3779b97f4a7c15ULL;
        const auto mixByte = [&](unsigned char b) noexcept {
            h1 ^= b;
            h1 *= 1099511628211ULL;
            h2 ^= static_cast<std::uint64_t>(b) + 0x517cc1b727220a95ULL + (h2 << 6) + (h2 >> 2);
        };
        const auto mixBytes = [&](std::string_view sv) noexcept {
            for (const unsigned char b : sv) mixByte(b);
            mixByte(0xff);
        };
        const auto mixInt = [&](std::uint64_t v) noexcept {
            for (int i = 0; i < 8; ++i) {
                mixByte(static_cast<unsigned char>(v & 0xff));
                v >>= 8;
            }
        };
        mixByte(snapshot.ItemsComplete ? 1 : 0);
        mixByte(snapshot.RecipesComplete ? 1 : 0);
        mixByte(snapshot.QuestsComplete ? 1 : 0);
        mixByte(snapshot.JournalsComplete ? 1 : 0);
        mixByte(snapshot.SkillsComplete ? 1 : 0);
        mixByte(snapshot.SpellsComplete ? 1 : 0);
        mixByte(snapshot.MountsComplete ? 1 : 0);
        mixByte(snapshot.MountUnlockersKnown ? 1 : 0);
        mixByte(snapshot.PrayersComplete ? 1 : 0);
        mixByte(snapshot.GodsComplete ? 1 : 0);
        mixByte(snapshot.EquipmentEffectsComplete ? 1 : 0);
        mixInt(static_cast<std::uint64_t>(snapshot.QuestCompletedState.value_or(-1)));

        std::vector<std::string_view> sorted;
        const auto appendSet = [&](unsigned char label,
            const std::unordered_set<std::string>& values) {
            sorted.clear();
            sorted.reserve(values.size());
            for (const auto& value : values) sorted.push_back(value);
            std::ranges::sort(sorted);
            mixByte(label);
            mixInt(sorted.size());
            for (const auto value : sorted) {
                mixInt(value.size());
                mixBytes(value);
            }
        };
        appendSet('I', snapshot.Items);
        appendSet('R', snapshot.Recipes);
        appendSet('Q', snapshot.Quests);
        appendSet('J', snapshot.Journals);
        appendSet('S', snapshot.Skills);
        appendSet('U', snapshot.Spells);
        appendSet('M', snapshot.Mounts);
        appendSet('P', snapshot.Prayers);
        appendSet('G', snapshot.Gods);
        appendSet('E', snapshot.EquipmentEffects);
        mixByte('B');
        mixInt(snapshot.Bindings.size());
        for (const auto& [key, binding] : snapshot.Bindings) {
            mixBytes(key);
            mixBytes(binding.Asset);
            mixBytes(binding.Class);
            mixBytes(binding.Owner);
        }
        constexpr char Hex[] = "0123456789abcdef";
        std::string out(32, '0');
        for (int i = 15; i >= 0; --i) { out[static_cast<std::size_t>(i)] = Hex[h1 & 0xf]; h1 >>= 4; }
        for (int i = 31; i >= 16; --i) { out[static_cast<std::size_t>(i)] = Hex[h2 & 0xf]; h2 >>= 4; }
        return out;
    }

    void DragonWildsDataRegistrar::AttachNativeLoadBoundary(const TCHAR* fullPath, const TCHAR* label,
        UFunction*& outFn, int32_t& outPreId, int32_t& outPostId)
    {
        auto* fn = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, fullPath);
        if (!fn) return;
        const auto preId = PS::RegisterNativePreHook(fn,
            [this, fn](UnrealScriptFunctionCallableContext& context, void*) {
                auto* parameters = context.TheStack.Locals();
                if (!parameters || m_preflightingCharacterJson
                    || (m_nativePolicyContext == context.Context && m_nativePolicyFunction == fn && m_nativePolicyParameters == parameters))
                    return;
                m_preflightingCharacterJson = true;
                try { ScrubCharacterJsonBeforeLoad(context.Context, fn, parameters); }
                catch (const std::exception& error) {
                    PS::Log<LogLevel::Error>(STR(
                        "[PERSISTENCE-PRUNER][PREFLIGHT][UNCHANGED] Character JSON was not modified: {}.\n"),
                        PS::ToWideSafe(error.what()));
                }
                catch (...) {}
                m_preflightingCharacterJson = false;
            });
        const auto postId = preId ? PS::RegisterNativePostHook(fn,
            [this, fn](UnrealScriptFunctionCallableContext& context, void*) {
                auto* parameters = context.TheStack.Locals();
                PS::PersistencePruner::RestoreCharacterLoad(context.Context,fn,parameters);
                if (!m_nativePolicyContext || context.Context != m_nativePolicyContext
                    || fn != m_nativePolicyFunction || parameters != m_nativePolicyParameters
                    || GetCurrentThreadId() != m_registrationThread)
                    return;
                m_nativePolicyContext = nullptr; m_nativePolicyFunction = nullptr; m_nativePolicyParameters = nullptr;
                PS::NativePersistenceRecovery::EnsureSessionPolicy(context.Context);
                if (const auto receipt = PS::CharacterLoadAudit::End(m_nativePolicyAttempt)) {
                    const auto report = [&]<auto Level>() {
                        PS::Log<Level>(STR("[CHARACTER-LOAD][HANDLER-RETURNED] load={} registry_pruned={} validation_bypasses={} player_state_bypasses={} attribution_ambiguous={}; world entry and persisted save are not yet verified.\n"),
                            receipt->Token, receipt->RegistryPruned, receipt->ValidationBypasses, receipt->PlayerStateBypasses, receipt->Ambiguous);
                    };
                    if (receipt->RegistryPruned || receipt->ValidationBypasses || receipt->PlayerStateBypasses || receipt->Ambiguous)
                        report.template operator()<LogLevel::Normal>();
                    else report.template operator()<LogLevel::Verbose>();
                }
            }) : 0;
        if (preId && postId) {
            outFn = fn;
            outPreId = preId;
            outPostId = postId;
            PS::Log<LogLevel::Normal>(STR(
                "[PERSISTENCE-PRUNER][NATIVE-BOUNDARY-READY] Native character load preflight attached to {}.\n"), label);
        } else if (preId) {
            fn->UnregisterHook(preId);
        }
    }

    void DragonWildsDataRegistrar::ReattachNativeLoadingCompleteHook()
    {
        if (!m_initialized) return;
        // UE4SS executes native UFunction pre-callbacks in ascending CallbackId (FIFO) order.
        // Re-attaching OnLoadingComplete after PluginHost::OnUnrealInit guarantees RSSaves supplies
        // its authoritative primary character JSON before PersistencePruner restores kept records and
        // prunes any genuinely missing-mod entries.
        if (m_nativeLoadingCompleteFunction) {
            if (m_nativeLoadingCompletePreHookId) m_nativeLoadingCompleteFunction->UnregisterHook(m_nativeLoadingCompletePreHookId);
            if (m_nativeLoadingCompletePostHookId) m_nativeLoadingCompleteFunction->UnregisterHook(m_nativeLoadingCompletePostHookId);
            m_nativeLoadingCompleteFunction = nullptr;
            m_nativeLoadingCompletePreHookId = 0;
            m_nativeLoadingCompletePostHookId = 0;
        }
        AttachNativeLoadBoundary(
            TEXT("/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete"),
            TEXT("PersistentStoreLocalPlayer:OnLoadingComplete (post-plugin)"),
            m_nativeLoadingCompleteFunction, m_nativeLoadingCompletePreHookId, m_nativeLoadingCompletePostHookId);
    }

    void DragonWildsDataRegistrar::Initialize()
    {
        // Registry mutation is process-startup work, not world lifecycle work.
        // Re-running it while an outgoing world is being destroyed can touch
        // stale subsystem maps and destabilize menu -> world re-entry.
        if (m_initialized) return;

        const auto began=std::chrono::steady_clock::now();
        m_pruner.PrepareForStartup();
        m_registrationThread=GetCurrentThreadId();
        if (!ResolveBindings()) return;
        PropertyHelper::ReferenceCacheScope propertyCache;

        const auto& combat = PS::PSConfig::Get()->GetSettings().combatFallback;
        PS::Log<LogLevel::Normal>(STR(
            "[COMBAT-REGISTRY][FALLBACK-SETTINGS] enabled={} additional_weapons={} manifest_melee={} ranged_equipment={} initial_world_mutation={}; persistence registries are unaffected.\n"),
            combat.enabled, combat.additionalWeapons, combat.manifestMelee,
            combat.rangedEquipment, combat.initialWorldMutation);

        // Share one UObject* -> UTF-8 path cache across PreloadMountedPersistenceAssets and all RegisterAll passes.
        std::unordered_map<UObject*, std::string> startupPathCache;
        startupPathCache.reserve(98304);
        struct ScopedStartupPathCache {
            std::unordered_map<UObject*, std::string>* Previous;
            explicit ScopedStartupPathCache(std::unordered_map<UObject*, std::string>* cur)
                : Previous(ActiveStartupObjectPathCache) { ActiveStartupObjectPathCache = cur; }
            ~ScopedStartupPathCache() { ActiveStartupObjectPathCache = Previous; }
        } scopedPathCache{&startupPathCache};

        PreloadMountedPersistenceAssets();
        const auto discovered=std::chrono::steady_clock::now();
        PS::StartupTrace::Mark("data registrar discovery complete");

        InstallHooks();
        m_initialized = true;

        RegisterAll();
        const auto registered=std::chrono::steady_clock::now();
        PS::StartupTrace::Mark("data registrar registration complete");
        // Capture twice during this single startup boundary so only an
        // identical, settled registry can authorize pruning. If pass 1 mutated
        // registries so pass 2 saw a new settled candidate (passes == 1), run
        // one bounded 3rd confirmation pass to certify it. Nothing refreshes
        // or mutates the registries on later menu/world transitions.
        RegisterAll();
        int confirmPasses = 1;
        if (!PS::SaveCleanup::ReadRegistry() && m_registryCandidatePasses == 1) {
            ++confirmPasses;
            RegisterAll();
        }
        const auto confirmed=std::chrono::steady_clock::now();
        PS::StartupTrace::Mark("data registrar confirmation complete");
        PS::MovieSubloader::InstallHooks();
        PS::MovieSubloader::RewriteLoadedPlayers();
        EquipmentWearableBridge::ReportDiagnostics();
        PS::NetworkIdentityState::FinishStartupBatch();
        PS::Log<LogLevel::Normal>(STR(
            "[SAVE-CLEANUP][ENTRY-SCOPED] Character cleanup waits for world entry; preview/selection does not authorize cleanup.\n"));
        const auto cleaned=std::chrono::steady_clock::now();
        PS::StartupTrace::Mark("data registrar cleanup deferred to world entry");
        const auto milliseconds=[](auto start,auto end){return std::chrono::duration_cast<std::chrono::milliseconds>(end-start).count();};
        const auto totalMs = milliseconds(began, cleaned);
        PS::ConsolidatedLog<LogLevel::Normal>(STR(
            "[RuneSchema] [PERF][REGISTRY] discovery_ms={} registration_ms={} confirmation_ms={} confirm_passes={} cleanup_ms={} total_ms={}; required startup work only, not total game loading.\n"),
            milliseconds(began,discovered),milliseconds(discovered,registered),
            milliseconds(registered,confirmed),confirmPasses,milliseconds(confirmed,cleaned),totalMs);
        if (totalMs >= 2000) {
            PS::ConsolidatedLog<LogLevel::Normal>(STR(
                "[RuneSchema] [summary] Timing (DataRegistrar): discovery={}ms, registration={}ms, confirmation={}ms (passes={}), total={}ms.\n"),
                milliseconds(began,discovered),milliseconds(discovered,registered),
                milliseconds(registered,confirmed),confirmPasses,totalMs);
        }
        if (const auto published = PS::SaveCleanup::ReadRegistry()) {
            PS::ConsolidatedLog<LogLevel::Normal>(STR(
                "[RuneSchema] [REGISTRY][HEALTH] certified={} items={}({}) recipes={}({}) quests={}({}) journal={}({}) skills={}({}) spells={}({}) mounts={}({}) prayers={}({}) gods={}({}) effects={}({}) buildings={}({}) pending_declarations={} enrollment_healthy={}.\n"),
                published->AnyCleanable(),
                published->Items.size(), published->ItemsComplete ? TEXT("ok") : TEXT("off"),
                published->Recipes.size(), published->RecipesComplete ? TEXT("ok") : TEXT("off"),
                published->Quests.size(), published->QuestsComplete ? TEXT("ok") : TEXT("off"),
                published->Journals.size(), published->JournalsComplete ? TEXT("ok") : TEXT("off"),
                published->Skills.size(), published->SkillsComplete ? TEXT("ok") : TEXT("off"),
                published->Spells.size(), published->SpellsComplete ? TEXT("ok") : TEXT("off"),
                published->Mounts.size(), published->MountsComplete ? TEXT("ok") : TEXT("off"),
                published->Prayers.size(), published->PrayersComplete ? TEXT("ok") : TEXT("off"),
                published->Gods.size(), published->GodsComplete ? TEXT("ok") : TEXT("off"),
                published->EquipmentEffects.size(), published->EquipmentEffectsComplete ? TEXT("ok") : TEXT("off"),
                published->Buildings.size(), published->BuildingsComplete ? TEXT("ok") : TEXT("off"),
                PS::RegistryEnrollment::PendingCount(), PS::RegistryEnrollment::Healthy());
        } else {
            PS::ConsolidatedLog<LogLevel::Warning>(STR(
                "[RuneSchema] [REGISTRY][HEALTH] certified=false pending_declarations={} enrollment_healthy={}; automatic character cleanup deferred.\n"),
                PS::RegistryEnrollment::PendingCount(), PS::RegistryEnrollment::Healthy());
        }
        PS::Log<LogLevel::Normal>(STR(
            "[REGISTRY][LIFECYCLE][SEALED] Startup registration completed once for this game execution; world transitions are read-only.\n"));
        PS::NativePersistenceRecovery::EnsureSessionPolicy(nullptr);
    }

    void DragonWildsDataRegistrar::CleanLocalCharacterSaves(std::wstring_view selectedName,std::string_view expectedGuid)
    {
        if(PS::Storefront::IsDedicatedServer()) {
            PS::Log<LogLevel::Normal>(STR(
                "[SAVE-CLEANUP][PROVIDER-DEFERRED] Dedicated servers leave character saves to the game.\n"));
            return;
        }
        if (PS::Storefront::CurrentNativeLane()
            == PS::Storefront::NativeLane::GamePassNative)
        {
            PS::Log<LogLevel::Normal>(STR(
                "[PERSISTENCE-PRUNER][ENTRY][PROVIDER-DEFERRED] Xbox WGS character files were not edited directly.\n"));
            return;
        }

        // An installed Lua mod can register a prayer or god after the startup snapshot; include live IDs before cleanup.
        PS::SaveCleanup::IncludeVerifiedPrayers(LivePrayerIds());
        PS::SaveCleanup::IncludeVerifiedGods(LiveGodIds());
        PS::SaveCleanup::IncludeVerifiedSkills(LiveSkillIds());
        PS::SaveCleanup::IncludeVerifiedEquipmentEffects(LiveEquipmentEffectIds());
        // Added or late-loaded buildings (vanilla, DLC, Lua, or RuneSchema) may reach the native
        // map/catalogue after the startup snapshot; refresh live IDs and fail closed if incomplete.
        RefreshLiveBuildingsForCleanup();
        if(m_prepareBuildingRegistry)m_prepareBuildingRegistry();
        const auto registry = PS::SaveCleanup::ReadRegistry();
        if (!registry || !registry->AnyCleanable())
        {
            const auto why = registry ? registry->ReadinessReport() : std::string("registry_snapshot_not_published");
            PS::Log<LogLevel::Warning>(STR(
                "[PERSISTENCE-PRUNER][ENTRY][UNCHANGED] Cleanup skipped (not ready: {}); no character file was modified. Non-blocking: native loading continues.\n"),
                PS::ToWideSafe(why));
            return;
        }

        std::size_t scanned = 0;
        std::size_t changed = 0;
        std::size_t removed = 0;
        std::uintmax_t bytes = 0;
        const auto directory = LocalCharacterSaveDirectory();
        if (!std::filesystem::is_directory(directory)) return;
        std::vector<std::filesystem::path> candidates;
        if(!selectedName.empty()||!expectedGuid.empty()) {
            if(!PS::WorldCleanupPolicy::LocalSlotEligible(selectedName,false)
                ||PS::CharacterSaveEditor::Guid(std::string(expectedGuid)).empty())
                throw std::runtime_error("Selected character name/GUID was not verified");
            const auto target=directory/(std::wstring(selectedName)+L".json");
            if(!std::filesystem::exists(target))return;
            if(std::filesystem::is_symlink(target)||!std::filesystem::is_regular_file(target))
                throw std::runtime_error("Selected character is not a regular save file");
            candidates.push_back(target);
        }else for(const auto& entry:std::filesystem::directory_iterator(directory)) {
            if(entry.is_regular_file()&&!entry.is_symlink()&&entry.path().extension()==L".json")
                candidates.push_back(entry.path());
            if(candidates.size()>64)throw std::runtime_error("Character save directory exceeds cleanup limits");
        }
        for (const auto& path : candidates)
        {
            if (++scanned > 64 || (bytes += std::filesystem::file_size(path)) > 64 * 1024 * 1024)
                throw std::runtime_error(
                    "Character save directory exceeds safe entry cleanup limits");
            try
            {
                const auto original = PS::ConfigFiles::Read(
                    path, CharacterSaveLimit);
                const auto decoded = DecodeCharacterText(original);
                auto source = nlohmann::json::parse(
                    decoded.Utf8, nullptr, true, true);
                if (PS::SaveCleanup::ClassifyCharacterDocument(source)
                    != PS::SaveCleanup::CharacterDocumentKind::Gameplay)
                    continue;
                if(!expectedGuid.empty()&&PS::CharacterSaveEditor::Identity(source)
                    !=PS::CharacterSaveEditor::Guid(std::string(expectedGuid)))
                    throw std::runtime_error("Selected character GUID differs from the save file");
                if(!expectedGuid.empty()){
                    const auto runtime=std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));const auto backups=PS::SavePruneBackup::Directory(runtime);
                    if(PS::SaveBackups::Automatic(backups))PS::SaveBackups::Store(backups,original,std::string(expectedGuid),"Automatic",{{"Mods",PS::SaveBackups::ActiveMods()},{"LastPlayedUtc",PS::SaveBackups::Now()}});
                }
                // Entry still precedes world-dependent quest registration;
                // those adapters validate quests/journals after world readiness.
                auto startupRegistry = *registry;
                startupRegistry.QuestsComplete = false;
                startupRegistry.JournalsComplete = false;
                // RSSaves archives what this removes without automatically re-injecting removed items, skills, or unlocks.
                const PS::RSSavesKept::Call keptCall=[](const std::string& service,const std::string& request){return PS::PluginHost::Call("RuneSchema.Core",service,request);};
                const auto characterGuid=source.contains("meta_data")&&source["meta_data"].is_object()?source["meta_data"].value("char_guid",std::string{}):std::string{};
                const auto characterName=source.contains("meta_data")&&source["meta_data"].is_object()?source["meta_data"].value("char_name",std::string{}):path.stem().string();
                const auto runtimeName=std::string(PS::Storefront::MappingCachePlatform(PS::Storefront::CurrentDetection()));
                bool restoredUnlocksChanged=false;
                try{restoredUnlocksChanged=PS::SaveBackups::ConsumeRestoredUnlocks(PS::SavePruneBackup::Directory(runtimeName),characterGuid,source);}catch(...){}
                const auto kept=PS::RSSavesKept::Begin(keptCall,characterGuid,source,startupRegistry,/*holdItemsInVault=*/true,
                    PS::RestoreAttempts::Path(PS::RSSavesVaultSettings::RSSavesRoot(),characterGuid),/*countMisses=*/false,/*autoRestoreProgressAndSkills=*/false);
                const auto commitKept=[&](const std::vector<nlohmann::json>& rows){
                    if(!kept.Available)return;
                    const auto problem=PS::RSSavesKept::Commit(keptCall,kept,rows);
                    if(problem.empty())PS::Log<LogLevel::Normal>(STR("[PERSISTENCE-PRUNER][ENTRY][RSSAVES] {} in '{}'.\n"),PS::ToWideSafe(PS::RSSavesKept::Summary(kept,rows)),path.filename().wstring());
                    else PS::Log<LogLevel::Warning>(STR("[PERSISTENCE-PRUNER][ENTRY][RSSAVES][NOT-KEPT] {} in '{}': {}. The original save is backed up.\n"),PS::ToWideSafe(PS::RSSavesKept::Summary(kept,rows)),path.filename().wstring(),PS::ToWideSafe(problem));
                };
                auto plan = PS::SaveCleanup::PlanAvailable(source,startupRegistry);
                if (!plan.Removed.empty()) {
                    try { PS::SaveCleanupAttribution::AnnotateRemovedRows(plan.Removed, plan.Owners, PS::SaveCleanupAttribution::LoadCatalog()); } catch (...) {}
                }
                for(const auto& skipped:plan.Skipped)PS::Log<LogLevel::Verbose>(STR("[PERSISTENCE-PRUNER][ENTRY][SECTION-SKIPPED] {}: {}. Other sections continue.\n"),
                    PS::ToWideSafe(skipped.at("Section").get<std::string>()),PS::ToWideSafe(skipped.at("Reason").get<std::string>()));
                if (plan.Removed.empty() && !kept.ChangedDocument() && !restoredUnlocksChanged) { commitKept({}); continue; }
                ReplaceCharacterSave(path, original, plan.Save,
                    decoded.Utf16Le,!expectedGuid.empty());
                commitKept(plan.Removed);
                std::string compactAttribution;
                if (!plan.Removed.empty()) {
                    try {
                        const auto receiptEv = PS::SaveCleanupAttribution::BuildCharacterEvent(
                            characterGuid, characterName, runtimeName, plan.Removed, kept.Available, path.filename().string());
                        compactAttribution = PS::SaveCleanupAttribution::FormatCompactSummary(receiptEv);
                        PS::SaveCleanupAttribution::RecordCleanupEvent(receiptEv);
                    } catch (...) {}
                }
                if(source.contains("meta_data")&&source["meta_data"].is_object())PS::LoadProtectionNotice::Record(source["meta_data"].value("char_guid",std::string{}),plan.Removed.size(),0,false,PS::LoadProtectionNotice::UninstalledOwners(plan.Removed,plan.Owners,PS::SaveBackups::ActiveMods(),PS::HostServices::ModDirectory()/"mods"),false,compactAttribution);
                ++changed;
                removed += plan.Removed.size();
                for (const auto& row : plan.Removed)
                    PS::Log<LogLevel::Verbose>(STR(
                        "[PERSISTENCE-PRUNER][ENTRY][ORPHAN-REMOVED] {} '{}' (name='{}', mod='{}') from '{}'.\n"),
                        PS::ToWideSafe(row.value("Kind", std::string("Unknown")).c_str()),
                        PS::ToWideSafe(row.value("Id", std::string("<unknown>")).c_str()),
                        PS::ToWideSafe(row.value("Name", std::string{}).c_str()),
                        PS::ToWideSafe(row.value("Mod", std::string("Unknown")).c_str()),
                        path.filename().wstring());
            }
            catch (const std::exception& error)
            {
                PS::Log<LogLevel::Error>(STR(
                    "[PERSISTENCE-PRUNER][ENTRY][UNCHANGED] '{}' was not modified: {}.\n"),
                    path.filename().wstring(),
                    PS::ToWideSafe(error.what()));
            }
        }
        if (changed)
            PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                "[RuneSchema] [summary] Save cleanup | missing character IDs removed={} | saves updated={}. Valid IDs kept; originals backed up.\n"),
                removed, changed);
        else
            PS::Log<LogLevel::Verbose>(STR(
                "[PERSISTENCE-PRUNER][ENTRY][CHECKED] {} character save(s) checked; every applicable persistence ID resolved.\n"),
                scanned);
    }

    bool DragonWildsDataRegistrar::ResolveBindings()
    {
        for (const auto& binding : RegistryBindings)
        {
            const TCHAR* usedDataPath = binding.DataClassPath;
            const TCHAR* usedSubsystemPath = binding.SubsystemClassPath;
            auto* dataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, usedDataPath);
            auto* subsystemClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, usedSubsystemPath);
            if ((!dataClass || !subsystemClass) && binding.LegacyDataClassPath && binding.LegacySubsystemClassPath)
            {
                auto* legacyData = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, binding.LegacyDataClassPath);
                auto* legacySubsystem = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, binding.LegacySubsystemClassPath);
                if (legacyData && legacySubsystem)
                {
                    dataClass = legacyData;
                    subsystemClass = legacySubsystem;
                    usedDataPath = binding.LegacyDataClassPath;
                    usedSubsystemPath = binding.LegacySubsystemClassPath;
                }
            }
            auto* excludedClass = binding.ExcludedClassPath
                ? UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                    nullptr, nullptr, binding.ExcludedClassPath)
                : nullptr;
            if (!dataClass || !subsystemClass)
            {
                PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3C::Report("RS-RGST-008","Warning","Skipped","RegistryLoader",
                    "Native registry binding unavailable","A configured DataClass / Subsystem pair could not be resolved.",{}, {},RC::to_string(usedDataPath),"Resolution"),
                    STR("Registry pair {} -> {} was not found and won't be handled.\n"),
                    usedDataPath, usedSubsystemPath);
                continue;
            }
            if (binding.ExcludedClassPath && !excludedClass)
            {
                PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3C::Report("RS-RGST-009","Warning","Blocked","RegistryLoader",
                    "Native registry exclusion unavailable","Registration is disabled to avoid cross-registry identities.",{}, {},RC::to_string(usedDataPath),"Validation"),
                    STR(
                    "Registry exclusion {} was not found; {} registration is disabled to prevent cross-registry IDs.\n"),
                    binding.ExcludedClassPath, usedDataPath);
                continue;
            }

            m_bindings.push_back({dataClass, subsystemClass, excludedClass,
                binding.CleanupAuthority, binding.StatusTag});
        }

        if (m_bindings.empty())
        {
            PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3C::Report("RS-RGST-010","Error","Blocked","RegistryLoader",
                "Native registrar unavailable","No supported native registry subsystems could be initialized.",{}, {},"DataRegistrar","Resolution"),
                STR("Unable to initialize the Data Registrar, no registry subsystems were found.\n"));
            return false;
        }

        return true;
    }

    void DragonWildsDataRegistrar::PreloadMountedPersistenceAssets()
    {
        const auto started=std::chrono::steady_clock::now();
        PS::NativeAssetLoadTiming::Batch loads;
        // PAK mounting only exposes package metadata. Unreal does not create a
        // UObject until something references the asset, so GetObjectsOfClass
        // alone misses otherwise-unreferenced mod ItemData/RecipeData/etc.
        // Restrict preloading to persistence classes in RuneSchema-owned mount
        // namespaces; loading every cooked asset caused unacceptable stalls.
        const auto& combat = PS::PSConfig::Get()->GetSettings().combatFallback;
        const auto manifests = PS::CookedPakRegistryManifest::ReadPublished();
        PS::RecipeBatchWork::References<RC::StringType,PS::WeakObjectHandle> references;
        std::size_t indexedObjects=0;
        ScopedAsyncPrefetcher manifestPrefetcher;
        constexpr std::size_t ManifestPrefetchWindow = 192;
        // Build one continuous cross-manifest prefetch list so UE's async loader
        // never drains between small mod lanes.
        std::vector<RC::StringType> globalManifestPrefetch;
        if (manifestPrefetcher.Ready()) {
            const bool skillsEnabled = PS::PSConfig::Get()->IsLoaderEnabled("skills");
            for (const auto& manifest : manifests) {
                for (const auto& path : manifest.WearableMeshData)
                    globalManifestPrefetch.push_back(PS::ToWideSafe(path.c_str()));
                for (const auto& lane : manifest.AssetLanes) {
                    if (lane.Name == "Buildings" || lane.Name == "Skills" || lane.Name == "SkillPerks"
                        || lane.Name == "Enums" || lane.Name == "Journals" || lane.Name == "Lore")
                        continue;
                    if (PS::NativeDataFamilies::Gated(lane.Name, skillsEnabled)) continue;
                    globalManifestPrefetch.reserve(globalManifestPrefetch.size() + lane.Paths.size());
                    for (const auto& path : lane.Paths)
                        globalManifestPrefetch.push_back(PS::ToWideSafe(path.c_str()));
                }
            }
        }
        std::size_t globalPrefetchCursor = 0;
        std::size_t globalConsumedCursor = 0;
        const auto pumpGlobalPrefetch = [&](std::size_t step) {
            globalConsumedCursor += step;
            if (!manifestPrefetcher.Ready()) return;
            const std::size_t target = std::min(globalManifestPrefetch.size(), globalConsumedCursor + ManifestPrefetchWindow);
            while (globalPrefetchCursor < target) {
                manifestPrefetcher.Queue(globalManifestPrefetch[globalPrefetchCursor++]);
            }
        };
        pumpGlobalPrefetch(0);
        // StaticFindObject checks Unreal's native O(1) hash table directly for both
        // manifest lanes and mounted mod candidates, avoiding an eager 70k-object
        // GetPathName() + WeakObjectHandle pre-index over vanilla assets.
        for (const auto& manifest : manifests)
        {
            const auto collectAttackLane = [&](const std::string& lane,
                const std::vector<std::string>& paths,
                std::vector<ManifestAttackCollection>& collections) {
                if (paths.empty() || !combat.enabled
                    || (lane == "MeleeAttackClasses" && !combat.manifestMelee)
                    || (lane == "RangedAttackClasses" && !combat.rangedEquipment))
                    return;
                const auto duplicate = std::ranges::find_if(
                    collections, [&](const auto& existing) {
                        return existing.Owner == manifest.Owner
                            && existing.Source == manifest.Source;
                    });
                if (duplicate == collections.end())
                    collections.push_back({manifest.Owner, manifest.Source,
                        lane, paths});
            };
            collectAttackLane("MeleeAttackClasses", manifest.MeleeAttackClasses,
                m_manifestMeleeCollections);
            collectAttackLane("RangedAttackClasses", manifest.RangedAttackClasses,
                m_manifestRangedCollections);

            // Wearable mesh data is a dependency of an item, not a persistence
            // registry entry. Resolve only explicitly declared cooked assets;
            // the game's equipment component remains the hide-map authority.
            if (!manifest.WearableMeshData.empty())
            {
                auto* meshDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                    nullptr, nullptr, TEXT("/Script/Dominion.WearableEquipmentMeshData"));
                std::size_t alreadyLoaded = 0;
                std::size_t newlyLoaded = 0;
                std::string failedPath;
                if (!meshDataClass) failedPath = "<native WearableEquipmentMeshData class unavailable>";
                for (const auto& path : manifest.WearableMeshData)
                {
                    pumpGlobalPrefetch(1);
                    if (!failedPath.empty()) break;
                    const auto widePath = PS::ToWideSafe(path.c_str());
                    auto* object = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                        nullptr, nullptr, widePath.c_str(), false);
                    const bool wasLoaded = object != nullptr;
                    if (!object) object = ActorHelper::ResolveObject(widePath);
                    if (!object || !object->IsA(meshDataClass))
                    {
                        failedPath = path;
                        break;
                    }
                    if (wasLoaded) ++alreadyLoaded;
                    else ++newlyLoaded;
                }
                if (!failedPath.empty())
                    PS::Log<LogLevel::Warning>(STR(
                        "[PAK-PRESENTATION][REJECTED] owner='{}' lane='WearableMeshData' unresolved_or_wrong_class='{}'; no equipment hide map was modified.\n"),
                        PS::ToWideSafe(manifest.Owner.c_str()),
                        PS::ToWideSafe(failedPath.c_str()));
                else
                    PS::Log<LogLevel::Normal>(STR(
                        "[PAK-PRESENTATION][RESOLVED] owner='{}' wearable_mesh_data={} newly_loaded={} already_loaded={}; live equipment hide map remains game-owned.\n"),
                        PS::ToWideSafe(manifest.Owner.c_str()),
                        manifest.WearableMeshData.size(), newlyLoaded, alreadyLoaded);
            }

            for (const auto& lane : manifest.AssetLanes)
            {
                // BuildingPieceData uses its catalogue/world registrar, never ItemSubsystem.
                if(lane.Name=="Buildings")continue;
                // Dedicated cooked-only enrollment runs at the existing startup boundary.
                if(PS::NativeDataFamilies::Gated(lane.Name,PS::PSConfig::Get()->IsLoaderEnabled("skills")))continue;
                // Reflected base maps alone do not verify a subsystem's startup caches or consumers.
                if(lane.Name=="Skills"||lane.Name=="SkillPerks"){
                    const std::string reason="the skills loader is disabled (loaders.skills = false)";
                    PS::RegistryEnrollment::RecordDeclaration(manifest.Owner,manifest.Source,reason);
                    PS::Log<LogLevel::Warning>(STR("[NATIVE-REGISTRY][UNVERIFIED] owner='{}' lane='{}' declared={}: {}; no skill/perk registry or progress was modified.\n"),
                        PS::ToWideSafe(manifest.Owner),PS::ToWideSafe(lane.Name),lane.Paths.size(),PS::ToWideSafe(reason));
                    continue;
                }
                if(lane.Name=="Enums"){
                    for(const auto& path:lane.Paths)try{
                        auto* object=ActorHelper::ResolveObject(PS::ToWideSafe(path));
                        auto* type=ActorHelper::ResolveClass(TEXT("/Script/Engine.UserDefinedEnum"));
                        if(!object||!type||!object->IsA(type)||object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed|RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization))
                            ||PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(object->GetPathName()))!=PS::CookedPakRegistryManifest::Detail::Fold(path))
                            throw std::runtime_error("Declared enum must resolve to its exact mod-owned, fully loaded UserDefinedEnum asset");
                        auto* enumeration=static_cast<UEnum*>(object);const auto count=enumeration->NumEnums();
                        if(count<1||count>256)throw std::runtime_error("Cooked enum symbol count exceeds byte bounds");
                        PS::CookedEnumContract::Symbols symbols;for(const auto& pair:enumeration->ForEachName())symbols.emplace_back(RC::to_string(pair.Key.ToString()),pair.Value);
                        if(symbols.size()!=static_cast<size_t>(count))throw std::runtime_error("Cooked enum symbol table changed while reading");
                        const auto fingerprint=PS::CookedEnumContract::Fingerprint(manifest.Owner,path,symbols);
                        const auto key="cooked-enum:"+PS::CookedPakRegistryManifest::Detail::Fold(path);
                        PS::NetworkIdentityState::Publish(key,fingerprint);PS::NetworkIdentityState::PublishOwner(key,manifest.Owner,fingerprint);
                        PS::Log<LogLevel::Normal>(STR("[COOKED-ENUM][VERIFIED] owner='{}' enum='{}' symbols={} fingerprint={}; cooked values retained without append/reindex or native property writes.\n"),
                            PS::ToWideSafe(manifest.Owner),PS::ToWideSafe(path),symbols.size(),PS::ToWideSafe(fingerprint));
                    }catch(const std::exception& error){
                        PS::RegistryEnrollment::RecordDeclaration(manifest.Owner,manifest.Source,error.what());
                        PS::Log<LogLevel::Warning>(STR("[COOKED-ENUM][REJECTED] owner='{}' enum='{}': {}; no enum or registry was modified.\n"),PS::ToWideSafe(manifest.Owner),PS::ToWideSafe(path),PS::ToWideSafe(error.what()));
                    }
                    continue;
                }
                // These lanes use the established journal/lore service for
                // native registration, placement and unlock triggers.
                if(lane.Name=="Journals"||lane.Name=="Lore"){
                    // One subsystem lookup (a class scan) per lane, not one per journal entry.
                    UObject* subsystem=nullptr;
                    try{
                        auto* type=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.JournalSubsystem"));
                        subsystem=type?FindSubsystemInstance(type):nullptr;
                    }catch(...){}
                    for(const auto& path:lane.Paths)if(manifest.SchemaPaths.contains(PS::CookedPakRegistryManifest::Detail::Fold(path))){
                        bool verified=false;
                        try{
                            auto* entry=ActorHelper::ResolveObject(PS::ToWideSafe(path.c_str()));
                            verified=entry&&subsystem&&QuestRegistry::NativeRegistry::ResolvesPersistenceIdentity(subsystem,entry,true);
                        }catch(...){}
                        if(!verified){PS::RegistryEnrollment::Reject(manifest.Source,"schema journal/lore identity is not registered: "+path);
                            PS::LogStructuredFallback<LogLevel::Error>(
                                PS::StructuredDiagnosticB3C::Report("RS-RGST-011","Error","Blocked","RegistryLoader",
                                "Journal native identity unverified","The cooked journal entry has no verified native persistence identity; cleanup remains deferred.",
                                manifest.Owner,manifest.Source,path,"Validation"),
                                STR("[NATIVE-REGISTRY][REJECTED] owner='{}' lane='{}' asset='{}': schema entry has no verified native journal identity; cleanup deferred.\n"),
                                PS::ToWideSafe(manifest.Owner),PS::ToWideSafe(lane.Name),PS::ToWideSafe(path));}
                    }
                    continue;
                }
                if(lane.Name=="AIDataAssets"||lane.Name=="DifficultySettings"||lane.Name=="Emotes"
                    ||lane.Name=="Followers"||lane.Name=="Runecrafting"||lane.Name=="StatusEffects"||lane.Name=="WeatherProfiles"){
                    std::size_t loaded=0;
                    for(const auto& path:lane.Paths){
                        pumpGlobalPrefetch(1);
                        if(auto* obj=ActorHelper::ResolveObject(PS::ToWideSafe(path.c_str()))){
                            ++loaded;
                            if(lane.Name=="AIDataAssets")m_extendedAIAssets.push_back(obj);
                            else if(lane.Name=="DifficultySettings")m_extendedDifficultyAssets.push_back(obj);
                        }
                    }
                    if(m_registryStatusReported.insert("cooked-extended:"+manifest.Source+":"+lane.Name).second)
                        PS::Log<LogLevel::Normal>(STR("[NATIVE-REGISTRY][EXTENDED] owner='{}' lane='{}' resolved={}/{}.\n"),
                            PS::ToWideSafe(manifest.Owner),PS::ToWideSafe(lane.Name),loaded,lane.Paths.size());
                    continue;
                }
                const auto binding = std::ranges::find_if(m_bindings,
                    [&](const RegistryBinding& value) {
                        const auto tag = RC::to_string(value.StatusTag);
                        if (lane.Name == "Items") return tag == "ITEM";
                        if (lane.Name == "Recipes") return tag == "RECIPE";
                        if (lane.Name == "Quests") return tag == "QUEST";
                        if (lane.Name == "CombatSpells") return tag == "COMBAT-SPELL";
                        if (lane.Name == "UtilitySpells") return tag == "UTILITY-SPELL";
                        if (lane.Name == "Prayers") return tag == "PRAYER";
                        if (lane.Name == "Gods") return tag == "GOD";
                        if (lane.Name == "EquipmentEffects") return tag == "EQUIPMENT-EFFECT";
                        return false;
                    });
                if (binding == m_bindings.end())
                {
                    if(lane.Name=="Items"||lane.Name=="Recipes"||lane.Name=="Quests")
                        if(const auto kind=PS::RegistryEnrollment::KindForLane(lane.Name))PS::RegistryEnrollment::Reject(manifest.Source,"required native registry binding is unavailable: "+lane.Name,kind);
                    PS::LogStructuredFallback<LogLevel::Error>(
                        PS::StructuredDiagnosticB3C::Report("RS-RGST-012","Error","Blocked","RegistryLoader",
                        "Cooked registry lane unavailable","Authoritative live registry binding is unavailable; nothing in this lane was registered.",
                        manifest.Owner,manifest.Source,lane.Name,"Validation"),
                        STR(
                        "[PAK-REGISTRY][REJECTED] owner='{}' lane='{}': authoritative live registry binding is unavailable; no registry was modified.\n"),
                        PS::ToWideSafe(manifest.Owner.c_str()),
                        PS::ToWideSafe(lane.Name.c_str()));
                    continue;
                }

                std::vector<UObject*> resolvedObjects;
                resolvedObjects.reserve(lane.Paths.size());
                bool valid = true;
                std::string failedPath;
                std::string livePathScratch;
                const auto isValidManifestObject = [&](UObject* value, const std::string& expectedUtf8, const RC::StringType& expectedWide) -> bool {
                    if (!value || value->HasAnyFlags(static_cast<EObjectFlags>(
                            RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization)))
                        return false;
                    const auto& liveUtf8 = CachedObjectPath(value, ActiveStartupObjectPathCache, livePathScratch);
                    if (liveUtf8.size() == expectedUtf8.size() && _stricmp(liveUtf8.c_str(), expectedUtf8.c_str()) == 0)
                        return true;
                    const auto live = PS::ToWideSafe(liveUtf8);
                    const auto matches = [&](const RC::StringType& expected) {
                        return CompareStringOrdinal(live.c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
                    };
                    return matches(expectedWide) || matches(PS::AssetAliases::Resolve(ActorHelper::NormalizeObjectPath(expectedWide)));
                };
                for (std::size_t pathIndex = 0; pathIndex < lane.Paths.size(); ++pathIndex)
                {
                    pumpGlobalPrefetch(1);
                    const auto& path = lane.Paths[pathIndex];
                    const auto widePath = PS::ToWideSafe(path.c_str());
                    UObject* object = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                        nullptr, nullptr, widePath.c_str(), false);
                    if (object && isValidManifestObject(object, path, widePath))
                    {
                        ++references.LiveHits;
                    }
                    else
                    {
                        ++references.Loads;
                        object = ActorHelper::ResolveObject(widePath);
                        if (!object || !isValidManifestObject(object, path, widePath))
                            object = nullptr;
                    }
                    if (!object || !object->IsA(binding->DataClass)
                        || (binding->ExcludedClass && object->IsA(binding->ExcludedClass))
                        || PS::AssetMetadata::IsIncomplete(object))
                    {
                        valid = false;
                        failedPath = path;
                        break;
                    }
                    if (PS::AssetProvenance::HasFailedCloneRegistration(object)) {
                        valid = false; failedPath = path; break;
                    }
                    resolvedObjects.push_back(object);
                }
                if (!valid)
                {
                    if(lane.Name=="Items"||lane.Name=="Recipes"||lane.Name=="Quests")
                        if(const auto kind=PS::RegistryEnrollment::KindForLane(lane.Name))PS::RegistryEnrollment::Reject(manifest.Source,"unresolved or wrong-class "+lane.Name+": "+failedPath,kind);
                    m_rejectedManifestAssets.insert(
                        resolvedObjects.begin(), resolvedObjects.end());
                    PS::LogStructuredFallback<LogLevel::Error>(
                        PS::StructuredDiagnosticB3C::Report("RS-RGST-013","Error","Blocked","RegistryLoader",
                        "Cooked registry lane rejected","One or more declared objects are unresolved or of the wrong class; the lane is atomic.",
                        manifest.Owner,manifest.Source,failedPath,"Validation"),
                        STR(
                        "[PAK-REGISTRY][REJECTED] owner='{}' lane='{}' unresolved_or_wrong_class='{}': the lane is atomic and no declared object from it will be registered.\n"),
                        PS::ToWideSafe(manifest.Owner.c_str()),
                        PS::ToWideSafe(lane.Name.c_str()),
                        PS::ToWideSafe(failedPath.c_str()));
                    continue;
                }
                PS::Log<LogLevel::Normal>(STR(
                    "[PAK-REGISTRY][VALIDATED] owner='{}' lane='{}' declared={}; live registry remains authoritative.\n"),
                    PS::ToWideSafe(manifest.Owner.c_str()),
                    PS::ToWideSafe(lane.Name.c_str()), lane.Paths.size());
            }
        }

        const auto manifestsComplete=std::chrono::steady_clock::now();
        PS::Log<LogLevel::Normal>(STR("[PERF][REGISTRY][LOAD-COST] calls={} wrapper_ms={} native_ms={}; native includes engine loading and ProcessEvent callbacks.\n"),loads.Cost.Calls,loads.Cost.WrapperMs(),loads.Cost.NativeMs());
        PS::Log<LogLevel::Normal>(STR("[PERF][REGISTRY][REFERENCES] indexed={} snapshot_hits={} live_hits={} resolve_requests={}; weak identity and live asset paths rechecked before lane validation.\n"),
            indexedObjects,references.Hits,references.LiveHits,references.Loads);
        TArray<FAssetData> assets;
        try
        {
            // UE4SS's metadata-readiness flag is an inline implementation
            // detail. Reading it from a separately linked mod DLL observes a
            // different module-local copy, so use the live registry call as
            // the readiness probe instead.
            auto interface = UAssetRegistryHelpers::GetAssetRegistry();
            auto* registry = static_cast<UAssetRegistry*>(interface.ObjectPointer);
            if (!registry || !registry->GetAllAssets(assets, true)
                || assets.Num() < 0 || assets.Num() > 262144)
                throw std::runtime_error(
                    "mounted registry unavailable or outside the 262144-record safety bound");
        }
        catch (const std::exception& error)
        {
            PS::LogStructuredFallback<LogLevel::Warning>(
                PS::StructuredDiagnosticB3C::Report("RS-RGST-014","Warning","Partial","RegistryLoader",
                "Cooked asset discovery unavailable",error.what(),{}, {},"MountedAssetRegistry","Discovery"),
                STR(
                "[REGISTRY][PAK-DISCOVERY][SKIPPED] Live Asset Registry query failed: {}; already-loaded PAK assets will still be registered.\n"),
                PS::ToWideSafe(error.what()));
            return;
        }
        catch (...)
        {
            PS::LogStructuredFallback<LogLevel::Warning>(
                PS::StructuredDiagnosticB3C::Report("RS-RGST-014","Warning","Partial","RegistryLoader",
                "Cooked asset discovery unavailable","An unknown exception interrupted enumeration; already loaded assets remain available.",
                {},{},"MountedAssetRegistry","Discovery"),
                STR(
                "[REGISTRY][PAK-DISCOVERY][SKIPPED] Live Asset Registry query failed with an unknown error; already-loaded PAK assets will still be registered.\n"));
            return;
        }

        const auto queryComplete=std::chrono::steady_clock::now();
        const auto roots = MountedModRootNames();
        // A single large content pack can legitimately contain ten thousand
        // ItemData assets. Stay below the uint16 network-ID ceiling while
        // leaving enough headroom for the native registry and other mods.
        constexpr std::size_t MaxPersistencePreloads = 32768;
        constexpr std::size_t PersistenceLoadTranche = 512;
        struct CandidateAsset {
            FAssetData* Asset{};
            std::string AssetClass;
            std::string Path;
        };
        std::vector<CandidateAsset> candidates;
        candidates.reserve(1024);
        std::unordered_set<std::string> candidatePaths;
        std::unordered_map<std::string, std::size_t> mountedClassCounts;
        std::unordered_map<std::string, std::size_t> registryRootCounts;
        std::unordered_map<std::string, bool> persistenceClassCache;
        struct ClassCacheEntry {
            bool Match = false;
            std::string Name;
            std::size_t Count = 0;
        };
        std::unordered_map<FName, ClassCacheEntry> persistenceClassByFName;
        persistenceClassByFName.reserve(512);
        const auto isPersistenceClass = [&](FAssetData& asset, const std::string& assetClass) -> bool {
            if (assetClass.empty() || assetClass == "<missing>") return false;
            if (IsPersistenceAssetClass(assetClass)) return true;
            if (const auto cached = persistenceClassCache.find(assetClass); cached != persistenceClassCache.end())
                return cached->second;
            bool match = false;
            try {
                UClass* cls = nullptr;
                const auto pkgName = RC::to_string(asset.AssetClassPath().GetPackageName().ToString());
                if (!pkgName.empty() && pkgName != "None" && pkgName.front() == '/') {
                    const auto fullPath = PS::ToWideSafe(pkgName + "." + assetClass);
                    cls = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, fullPath.c_str(), false);
                }
                if (!cls) {
                    const auto domPath = PS::ToWideSafe("/Script/Dominion." + assetClass);
                    cls = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, domPath.c_str(), false);
                }
                if (cls) {
                    for (const auto& binding : m_bindings) {
                        if (!binding.DataClass) continue;
                        if (cls->IsChildOf(binding.DataClass)
                            && (!binding.ExcludedClass || !cls->IsChildOf(binding.ExcludedClass))) {
                            match = true;
                            break;
                        }
                    }
                }
            } catch (...) { match = false; }
            persistenceClassCache.emplace(assetClass, match);
            return match;
        };
        struct Directory {std::string Root;bool Mounted=false;std::size_t Count=0;};
        std::unordered_map<FName,Directory> directories;
        directories.reserve(4096);
        std::size_t mountedRecords = 0;
        std::size_t unreadableRecords = 0;
        for (auto& asset : assets)
        {
            try
            {
                // PackagePath is the registry's containing directory. Convert it
                // once per directory instead of formatting every package name.
                const auto directoryName=asset.PackagePath();
                bool isMounted=false;
                std::string package;
                if(directoryName!=NAME_None)
                {
                    auto found=directories.find(directoryName);
                    if(found==directories.end())
                    {
                        auto path=RC::to_string(directoryName.ToString());
                        if(!path.ends_with('/'))path+='/';
                        const auto slash=path.find('/',1);
                        Directory entry;
                        if(path.size()>1&&path.front()=='/')entry.Root=LowerAscii(path.substr(1,slash-1));
                        entry.Mounted=PS::AssetPreload::IsMountedPackage(path,roots);
                        found=directories.emplace(directoryName,std::move(entry)).first;
                    }
                    ++found->second.Count;
                    isMounted=found->second.Mounted;
                }
                else
                {
                    package=RC::to_string(asset.PackageName().ToString());
                    if(package.size()>1&&package.front()=='/')
                    {
                        const auto root=LowerAscii(package.substr(1,package.find('/',1)-1));
                        if(!root.empty()&&(registryRootCounts.contains(root)||registryRootCounts.size()<256))
                            ++registryRootCounts[root];
                    }
                    isMounted=PS::AssetPreload::IsMountedPackage(package,roots);
                }
                if(!isMounted)continue;
                ++mountedRecords;
                const auto classFName = asset.AssetClassPath().GetAssetName();
                bool persistenceMatch = false;
                std::string assetClass;
                if (classFName != NAME_None)
                {
                    auto [classIt, classInserted] = persistenceClassByFName.try_emplace(classFName);
                    if (classInserted)
                    {
                        auto nameStr = AssetClassName(asset);
                        if (nameStr.empty()) nameStr = "<missing>";
                        const bool matched = isPersistenceClass(asset, nameStr);
                        classIt->second = {matched, std::move(nameStr), 0};
                    }
                    ++classIt->second.Count;
                    persistenceMatch = classIt->second.Match;
                    if (!persistenceMatch) continue;
                    assetClass = classIt->second.Name;
                }
                else
                {
                    assetClass = AssetClassName(asset);
                    if (assetClass.empty()) assetClass = "<missing>";
                    ++mountedClassCounts[assetClass];
                    if (!isPersistenceClass(asset, assetClass)) continue;
                }
                if(package.empty())
                {
                    package=FStringViewToUtf8(asset.PackageName().ToString());
                    if(!PS::AssetPreload::IsMountedPackage(package,roots))continue;
                }
                const auto name = FStringViewToUtf8(asset.AssetName().ToString());
                if (name.empty()) continue;
                std::string fullPath;
                fullPath.reserve(package.size() + 1 + name.size());
                fullPath.append(package);
                fullPath.push_back('.');
                fullPath.append(name);
                if (!candidatePaths.emplace(fullPath).second)
                    continue;
                candidates.push_back({&asset, std::move(assetClass), std::move(fullPath)});
            }
            catch (...)
            {
                ++unreadableRecords;
                continue;
            }
            if (candidates.size() > MaxPersistencePreloads)
            {
                PS::LogStructuredFallback<LogLevel::Error>(
                    PS::StructuredDiagnosticB3C::Report("RS-RGST-015","Error","Blocked","RegistryLoader",
                    "Cooked discovery safety cap exceeded","Candidate persistence assets exceeded the 32768-entry safety limit; no partial catalog was loaded.",
                    {},{},"MountedAssetRegistry","Validation"),
                    STR(
                    "[REGISTRY][PAK-DISCOVERY][ABORTED] {} mod persistence assets exceed the safe ceiling of {}; no partial catalog was loaded.\n"),
                    candidates.size(), MaxPersistencePreloads);
                return;
            }
        }

        const auto scanComplete=std::chrono::steady_clock::now();
        const auto discovered = candidates.size();
        if (!discovered)
        {
            for (const auto& [className, entry] : persistenceClassByFName)
            {
                (void)className;
                if (entry.Count) mountedClassCounts[entry.Name] += entry.Count;
            }
            for (const auto& [dirName, entry] : directories)
            {
                (void)dirName;
                if (!entry.Root.empty()
                    && (registryRootCounts.contains(entry.Root) || registryRootCounts.size() < 256))
                    registryRootCounts[entry.Root] += entry.Count;
            }
            std::vector<std::pair<std::string, std::size_t>> classes(
                mountedClassCounts.begin(), mountedClassCounts.end());
            std::ranges::sort(classes, [](const auto& left, const auto& right) {
                return left.second != right.second
                    ? left.second > right.second : left.first < right.first;
            });
            std::string distribution;
            for (std::size_t index = 0; index < std::min<std::size_t>(classes.size(), 12); ++index)
            {
                if (!distribution.empty()) distribution += ", ";
                distribution += classes[index].first + "=" + std::to_string(classes[index].second);
            }
            if (distribution.empty()) distribution = "<none>";
            std::vector<std::pair<std::string, std::size_t>> registryRoots(
                registryRootCounts.begin(), registryRootCounts.end());
            std::ranges::sort(registryRoots, [](const auto& left, const auto& right) {
                return left.second != right.second
                    ? left.second > right.second : left.first < right.first;
            });
            std::string rootDistribution;
            for (std::size_t index = 0; index < std::min<std::size_t>(registryRoots.size(), 16); ++index)
            {
                if (!rootDistribution.empty()) rootDistribution += ", ";
                rootDistribution += registryRoots[index].first + "="
                    + std::to_string(registryRoots[index].second);
            }
            if (rootDistribution.empty()) rootDistribution = "<none>";
            PS::Log<LogLevel::Verbose>(STR(
                "[REGISTRY][PAK-DISCOVERY][NO-CANDIDATES] registry_records={} mounted_records={} configured_roots={} unreadable={} registry_roots='{}' mounted_classes='{}'.\n"),
                assets.Num(), mountedRecords, roots.size(), unreadableRecords,
                PS::ToWideSafe(rootDistribution.c_str()),
                PS::ToWideSafe(distribution.c_str()));
        }
        std::size_t loaded = 0;
        std::size_t alreadyLoaded = 0;
        std::size_t failed = 0;
        std::size_t failureDetails = 0;
        constexpr std::size_t FailureDetailLimit = 12;
        for (std::size_t trancheStart = 0; trancheStart < candidates.size();
            trancheStart += PersistenceLoadTranche)
        {
            const auto trancheEnd = std::min(candidates.size(),
                trancheStart + PersistenceLoadTranche);
            for (auto index = trancheStart; index < trancheEnd; ++index)
            {
                const auto& candidate = candidates[index];
                auto& asset = *candidate.Asset;
                const auto& assetClass = candidate.AssetClass;
                const auto& path = candidate.Path;
                const auto widePath = PS::ToWideSafe(path.c_str());
                auto* object = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                    nullptr, nullptr, widePath.c_str(), false);
                if (object)
                {
                    ++alreadyLoaded;
                    continue;
                }
                object = UAssetRegistryHelpers::GetAsset(asset);
                if (object) ++loaded;
                else
                {
                    ++failed;
                    if (failureDetails++ < FailureDetailLimit)
                        PS::Log<LogLevel::Warning>(STR(
                            "[REGISTRY][PAK-DISCOVERY][UNRESOLVED] class='{}' asset='{}'.\n"),
                            PS::ToWideSafe(assetClass.c_str()),
                            PS::ToWideSafe(path.c_str()));
                }
            }
        }

        if (failureDetails > FailureDetailLimit)
            PS::Log<LogLevel::Warning>(STR(
                "[REGISTRY][PAK-DISCOVERY][UNRESOLVED-SUMMARY] {} additional unresolved assets omitted from the log.\n"),
                failureDetails - FailureDetailLimit);

        const auto finished=std::chrono::steady_clock::now();
        const auto ms=[](auto from,auto to){return std::chrono::duration_cast<std::chrono::milliseconds>(to-from).count();};
        const auto discoveryTotalMs = ms(started, finished);
        if (discoveryTotalMs >= 1000)
            PS::ConsolidatedLog<LogLevel::Normal>(STR(
                "[RuneSchema] [summary] Timing (Discovery): manifests={}ms, query={}ms, scan={}ms, load={}ms (records={}, mounted={}, candidates={}, newly_loaded={}, already_loaded={}, prefetch_ctx={}, prefetched={}).\n"),
                ms(started,manifestsComplete),ms(manifestsComplete,queryComplete),ms(queryComplete,scanComplete),ms(scanComplete,finished),
                assets.Num(),mountedRecords,discovered,loaded,alreadyLoaded,manifestPrefetcher.Ready(),manifestPrefetcher.Queued());
        PS::Log<LogLevel::Normal>(STR(
            "[PERF][REGISTRY][DISCOVERY] manifests_ms={} query_ms={} scan_ms={} load_ms={} directories={} registry_records={}; all required candidates remain validated.\n"),
            ms(started,manifestsComplete),ms(manifestsComplete,queryComplete),ms(queryComplete,scanComplete),ms(scanComplete,finished),directories.size(),assets.Num());

        PS::Log<LogLevel::Normal>(STR(
            "[REGISTRY][PAK-DISCOVERY][SUMMARY] registry_records={} mounted_records={} roots={} unreadable={} persistence_assets={} tranches={} tranche_size={} newly_loaded={} already_loaded={} unresolved={} verified={}.\n"),
            assets.Num(), mountedRecords, roots.size(), unreadableRecords, discovered,
            (discovered + PersistenceLoadTranche - 1) / PersistenceLoadTranche,
            PersistenceLoadTranche, loaded, alreadyLoaded, failed,
            failed == 0 ? TEXT("true") : TEXT("false"));
    }

    void DragonWildsDataRegistrar::Shutdown()
    {
        if (m_attributionSaveTask.valid()) {
            try { m_attributionSaveTask.wait(); } catch (...) {}
        }
        m_networkSyncLanes.clear();
        (void)PS::CharacterLoadAudit::End(m_nativePolicyAttempt);
        m_nativePolicyContext=nullptr;m_nativePolicyFunction=nullptr;m_nativePolicyParameters=nullptr;
        m_remoteLoadController.Reset();
        m_remoteLoadDeadline=0;
        if(m_nativePlayerLoadFunction){
            if(m_nativePlayerLoadPreHookId)m_nativePlayerLoadFunction->UnregisterHook(m_nativePlayerLoadPreHookId);
            if(m_nativePlayerLoadPostHookId)m_nativePlayerLoadFunction->UnregisterHook(m_nativePlayerLoadPostHookId);
            m_nativePlayerLoadFunction=nullptr;m_nativePlayerLoadPreHookId=0;m_nativePlayerLoadPostHookId=0;
        }
        if(m_nativeLoadingCompleteFunction){
            if(m_nativeLoadingCompletePreHookId)m_nativeLoadingCompleteFunction->UnregisterHook(m_nativeLoadingCompletePreHookId);
            if(m_nativeLoadingCompletePostHookId)m_nativeLoadingCompleteFunction->UnregisterHook(m_nativeLoadingCompletePostHookId);
            m_nativeLoadingCompleteFunction=nullptr;m_nativeLoadingCompletePreHookId=0;m_nativeLoadingCompletePostHookId=0;
        }
        if(m_characterJsonPostHook!=Hook::ERROR_ID)Hook::UnregisterCallback(m_characterJsonPostHook);
        m_characterJsonPostHook=Hook::ERROR_ID;
        m_prepareCharacterRegistries={};
        m_prepareBuildingRegistry={};
        if (m_characterJsonHook != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_characterJsonHook);
        m_characterJsonHook = Hook::ERROR_ID;
        if (m_farmingLoadMapPostId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_farmingLoadMapPostId);
        m_farmingLoadMapPostId = Hook::ERROR_ID;
        PS::ProcessEventDispatch::Remove(m_farmingWorldReadyHook);
        PS::ProcessEventDispatch::Remove(m_combatLifecycleHook);
        m_registryCandidateFingerprint.clear();
        m_registryCandidatePasses = 0;
        for (auto* attack : m_ownedAdditionalWeaponAttackRoots)
            if (attack && attack->IsRootSet()) attack->ClearRootSet();
        m_ownedAdditionalWeaponAttackRoots.clear();
        m_additionalWeaponAttackClasses.clear();
        for (auto& collection : m_manifestMeleeCollections)
            for (auto* attack : collection.OwnedRoots)
                if (attack && attack->IsRootSet()) attack->ClearRootSet();
        m_manifestMeleeCollections.clear();
        m_manifestRangedCollections.clear();
        m_registeredRangedCollections.clear();
        m_rejectedManifestAssets.clear();
        m_additionalWeaponsReadyReported = false;
        m_additionalWeaponsIncompleteReported = false;
        m_rangedEquipmentReported = false;
        m_rangedEquipmentConflictReported = false;
        m_initialCombatFallbackAttempted = false;
        m_registryStatusReported.clear();
        m_registryWaitingReported.clear();
        m_publishedOwnerFingerprints.clear();
        m_registrySummaryReported = false;
        PS::NetworkIdentityState::Reset();
        PS::SaveCleanup::PublishRegistry({});
    }

    void DragonWildsDataRegistrar::InstallCharacterHooks()
    {
        // Register the filtered UE4SS ProcessEvent callback directly. Do not
        // refresh registries here: this hook consumes the immutable startup
        // snapshot and may run on every character/world load.
        Hook::FCallbackOptions preflightOptions{};
        preflightOptions.OwnerModName = TEXT("RuneSchema");
        preflightOptions.HookName = TEXT("CharacterJsonSavePreflight");
        auto postOptions=preflightOptions;postOptions.HookName=TEXT("CharacterNativePolicyRestore");
        m_characterJsonPostHook=Hook::RegisterProcessEventPostCallback(
            [this](Hook::TCallbackIterationData<void>&,UObject* source,UFunction* function,void* parameters){
                if (parameters && GetCurrentThreadId()==m_registrationThread) PS::PersistencePruner::RestoreCharacterLoad(source,function,parameters);
                if(!m_nativePolicyContext||source!=m_nativePolicyContext||function!=m_nativePolicyFunction
                    ||parameters!=m_nativePolicyParameters||GetCurrentThreadId()!=m_registrationThread)return;
                m_nativePolicyContext=nullptr;m_nativePolicyFunction=nullptr;m_nativePolicyParameters=nullptr;
                PS::NativePersistenceRecovery::EnsureSessionPolicy(source);
                if(const auto receipt=PS::CharacterLoadAudit::End(m_nativePolicyAttempt)){
                    const auto report=[&]<auto Level>(){PS::Log<Level>(STR("[CHARACTER-LOAD][HANDLER-RETURNED] load={} registry_pruned={} validation_bypasses={} player_state_bypasses={} attribution_ambiguous={}; world entry and persisted save are not yet verified.\n"),receipt->Token,receipt->RegistryPruned,receipt->ValidationBypasses,receipt->PlayerStateBypasses,receipt->Ambiguous);};
                    if(receipt->RegistryPruned||receipt->ValidationBypasses||receipt->PlayerStateBypasses||receipt->Ambiguous)report.template operator()<LogLevel::Normal>();
                    else report.template operator()<LogLevel::Verbose>();
                }
            },postOptions);
        m_characterJsonHook = Hook::RegisterProcessEventPreCallback(
            [this](Hook::TCallbackIterationData<void>&, UObject* source,
                UFunction* function, void* parameters) {
                if (!parameters || m_preflightingCharacterJson || !function) return;
                static const FName remoteRead(TEXT("Client_LoadFromDisk"),FNAME_Add);
                if (function->GetFName()==remoteRead && GetCurrentThreadId()==m_registrationThread &&
                    function->GetPathName()==TEXT("/Script/Dominion.DominionPlayerControllerBase:Client_LoadFromDisk")) {
                    // A chunked upload can bypass the server disk-result RPC.
                    // Only a request from the active network world arms the
                    // client store callback. Never arm on roster/preview loads.
                    m_remoteLoadController.Reset();m_remoteLoadDeadline=0;
                    try {
                        if(IsGameplayCharacterLoadContext(source) &&
                           PS::Network::Detect(source).Mode==PS::Network::Role::Client) {
                            m_remoteLoadController.Assign(source);
                            m_remoteLoadDeadline=GetTickCount64()+60000;
                        }
                    } catch (...) {}
                    return;
                }
                if (!IsCharacterJsonLoadFunction(function)
                    || !function->GetPathName().starts_with(
                        TEXT("/Script/Dominion.")))
                    return;
                // RSSaves can supply a new primary document in its native
                // pre-hook. Use the final native frame when that hook exists.
                if (function==m_nativeLoadingCompleteFunction && m_nativeLoadingCompletePreHookId) return;
                if (function==m_nativePlayerLoadFunction && m_nativePlayerLoadPreHookId) return;
                if (m_characterJsonPostHook==Hook::ERROR_ID) return;
                m_preflightingCharacterJson = true;
                try
                {
                    ScrubCharacterJsonBeforeLoad(source, function, parameters);
                }
                catch (const std::exception& error)
                {
                    PS::Log<LogLevel::Error>(STR(
                        "[PERSISTENCE-PRUNER][PREFLIGHT][UNCHANGED] Character JSON was not modified: {}.\n"),
                        PS::ToWideSafe(error.what()));
                }
                catch (...) {}
                m_preflightingCharacterJson = false;
            }, preflightOptions);
        if (m_characterJsonHook != Hook::ERROR_ID)
            PS::Log<LogLevel::Normal>(STR(
                "[PERSISTENCE-PRUNER][REFLECTED-BOUNDARY-READY] Character save preflight enabled through filtered game events.\n"));
        else
            PS::Log<LogLevel::Warning>(STR(
                "[PERSISTENCE-PRUNER][REFLECTED-BOUNDARY-UNAVAILABLE] Character save preflight could not be installed.\n"));

        // On WinGDK / native C++ invocations, OnPersistentStoreLoadPlayerResult and
        // PersistentStoreLocalPlayer:OnLoadingComplete can enter their UFunction thunks directly
        // without traversing UObject::ProcessEvent. Attach native pre/post UFunction hooks on both
        // boundaries so character cleanup, kept-record restore, and load attribution run reliably
        // on every storefront (including Game Pass WinGDK).
        AttachNativeLoadBoundary(
            TEXT("/Script/Dominion.PersistenceSubsystem:OnPersistentStoreLoadPlayerResult"),
            TEXT("OnPersistentStoreLoadPlayerResult"),
            m_nativePlayerLoadFunction, m_nativePlayerLoadPreHookId, m_nativePlayerLoadPostHookId);
        AttachNativeLoadBoundary(
            TEXT("/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete"),
            TEXT("PersistentStoreLocalPlayer:OnLoadingComplete"),
            m_nativeLoadingCompleteFunction, m_nativeLoadingCompletePreHookId, m_nativeLoadingCompletePostHookId);

    }

    void DragonWildsDataRegistrar::InstallHooks()
    {
        // A dedicated host receives borrowed player documents, including through
        // PersistentStoreLocalPlayer. The class name does not imply ownership.
        if (!PS::Storefront::IsDedicatedServer())
            InstallCharacterHooks();
        else
            PS::Log<LogLevel::Normal>(STR("[SAVE-ENTRY][SERVER] Native character loading. RuneSchema character backups, cleanup and entry bypass are off. World cleanup remains independent.\n"));

        // The verified melee attack collection is component state, not a
        // persistence registry. Apply its already-resolved ordered classes
        // after a player controller becomes world-ready, scoped to that world.
        // Ranged combat is item-owned. Only the complete quick/full attack
        // data pair discovered from each registered equipment collection is
        // admitted here; shot/action implementation classes are never used.
        // This optional lane gets one attempt in the first gameplay world and
        // never refreshes ItemData, recipes, quests, spells, or the pruning
        // snapshot. Startup CDO registration does not require this hook.
        const auto& combat = PS::PSConfig::Get()->GetSettings().combatFallback;
        if (combat.enabled && combat.initialWorldMutation
            && (combat.additionalWeapons
                || combat.manifestMelee || combat.rangedEquipment))
        {
            // Routed by name through the shared ProcessEvent dispatcher; IsCombatComponentReadyFunction
            // still checks the full path.
            PS::ProcessEventDispatch::Remove(m_combatLifecycleHook);
            m_combatLifecycleHook = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Post,
                {TEXT("ClientRestart"), TEXT("OnInventoryLoadedFromSave"), TEXT("OnPersonalInventoryLoadedFromSave")},
                "CombatComponentWorldReady",
                [this](Hook::TCallbackIterationData<void>&, UObject* source,
                    UFunction* function, void*) {
                    if (!source || m_initialCombatFallbackAttempted
                        || !IsCombatComponentReadyFunction(function))
                        return;
                    auto* world = source->GetWorld();
                    if (!world || world->HasAnyFlags(static_cast<EObjectFlags>(
                            RF_BeginDestroyed | RF_FinishDestroyed))
                        || world->GetPathName().contains(TEXT("L_FrontEnd")))
                        return;
                    // Close the lane before touching live component state so a
                    // nested or later lifecycle callback cannot re-enter it.
                    m_initialCombatFallbackAttempted = true;
                    PS::ProcessEventDispatch::Remove(m_combatLifecycleHook);
                    BootstrapCombatRegistries(world);
                });
            if (m_combatLifecycleHook)
                PS::Log<LogLevel::Normal>(STR(
                    "[LIFECYCLE][COMBAT-COMPONENT][READY] One-shot first-world melee and ranged fallback installed.\n"));
            else
                PS::Log<LogLevel::Warning>(STR(
                    "[LIFECYCLE][COMBAT-COMPONENT][UNAVAILABLE] Custom melee attack collections cannot attach to new player components.\n"));
        }
        else
            PS::Log<LogLevel::Normal>(STR(
                "[LIFECYCLE][COMBAT-COMPONENT][DISABLED] Live combat component mutation is disabled; startup registration and save preflight remain active.\n"));
    }

    void DragonWildsDataRegistrar::ScrubCharacterJsonBeforeLoad(
        UObject* context, UFunction* function, void* parameters)
    {
        if (PS::Storefront::IsDedicatedServer()) return;
        if(GetCurrentThreadId()==m_registrationThread)PS::NativePersistenceRecovery::EnsureSessionPolicy(context);
        if(GetCurrentThreadId()==m_registrationThread)PS::NativePersistenceRecovery::EnsureSkipIntroPolicy(context);
        // Some local-store objects have no World. Resolve only a pending
        // multiplayer disk read through its still-live requesting controller.
        if(GetCurrentThreadId()!=m_registrationThread)return;
        bool remote=false;
        if(m_remoteLoadDeadline && GetTickCount64()<=m_remoteLoadDeadline &&
           function==m_nativeLoadingCompleteFunction && context) {
            auto* controller=m_remoteLoadController.Get();
            if(controller && IsGameplayCharacterLoadContext(controller) &&
               (!context->GetWorld() || context->GetWorld()==controller->GetWorld()) &&
               PS::Network::Detect(controller).Mode==PS::Network::Role::Client) {
                remote=true;
            }
        }
        // Preview hydration can carry full gameplay JSON; payload shape alone is not an entry permission.
        if(!remote && !IsGameplayCharacterLoadContext(context)) {
            if(GetCurrentThreadId()==m_registrationThread&&PS::PSConfig::Get()->GetSettings().advancedLogging) {
                static unsigned reports=0;
                if(reports<16) {
                    ++reports;
                    auto* world=context?context->GetWorld():nullptr;
                    PS::Log<LogLevel::Verbose>(STR("[PERSISTENCE-PRUNER][CONTEXT-DEFERRED] function='{}' context='{}' world='{}'; preview/unverified context did not authorize character cleanup.\n"),
                        function->GetPathName(),context?context->GetClassPrivate()->GetPathName():TEXT("<unavailable>"),world?world->GetName():TEXT("<unavailable>"));
                }
            }
            return;
        }
        // This is targeted, idempotent preparation of already-declared quests,
        // not another RegisterAll()/asset scan. Run it before payload inspection
        // even if the load event precedes InitGameState's ready notification.
        if(m_prepareCharacterRegistries)try{m_prepareCharacterRegistries(context);}
        catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR(
            "[PERSISTENCE-PRUNER][PENDING-IDENTITIES] Quest preparation is incomplete: {}. Only declared pending identities are retained; general cleanup continues.\n"),PS::ToWideSafe(error.what()));}
        PS::SaveCleanup::IncludeVerifiedPrayers(LivePrayerIds());
        PS::SaveCleanup::IncludeVerifiedGods(LiveGodIds());
        PS::SaveCleanup::IncludeVerifiedSkills(LiveSkillIds());
        PS::SaveCleanup::IncludeVerifiedEquipmentEffects(LiveEquipmentEffectIds());
        RefreshLiveBuildingsForCleanup();
        if(m_prepareBuildingRegistry)m_prepareBuildingRegistry();
        if(m_nativePolicyContext)PS::CharacterLoadAudit::Ambiguous();
        const auto auditToken=m_characterJsonPostHook!=Hook::ERROR_ID&&!m_nativePolicyContext&&GetCurrentThreadId()==m_registrationThread?PS::CharacterLoadAudit::Begin():0;
        bool gameplayPayload=false;
        try{gameplayPayload=m_pruner.PruneBeforeCharacterLoad(context,function,parameters);}
        catch(...){if(auditToken)(void)PS::CharacterLoadAudit::End(auditToken);throw;}
        if(remote && gameplayPayload) {
            m_remoteLoadController.Reset();m_remoteLoadDeadline=0;
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [CHARACTER-LOAD][REMOTE] Local store argument checked before profile upload.\n"));
        }
        if(!gameplayPayload){if(auditToken)(void)PS::CharacterLoadAudit::End(auditToken);return;}
        if(!auditToken)return;
        m_nativePolicyAttempt=auditToken;
        m_nativePolicyContext=context;m_nativePolicyFunction=function;m_nativePolicyParameters=parameters;
    }

    std::size_t DragonWildsDataRegistrar::EnrollNativeFamily(const std::string& owner,const std::string& source,const std::string& laneName,
        const PS::NativeDataFamilies::Family& family,const std::vector<std::string>& paths)
    {
            const auto reportKey="cooked-family:"+source+":"+laneName;
            try{
                // Before UE4SS records the game thread, only the startup thread that ran Initialize() may enroll.
                if(!RC::Unreal::IsGameThreadInitialized()&&GetCurrentThreadId()!=m_registrationThread)throw std::runtime_error("Native family enrollment must run on the registrar startup thread");
                auto* dataType=ActorHelper::ResolveClass(PS::ToWideSafe(family.DataClass));
                auto* subsystemType=ActorHelper::ResolveClass(PS::ToWideSafe(family.Subsystem));
                if(!dataType||!subsystemType)throw std::runtime_error("Native data family classes are unavailable");
                const std::set<RC::StringType> fields{TEXT("DataPaths"),TEXT("AssetNameToDataMap"),TEXT("PersistenceIDToDataMap"),TEXT("InternalNameToDataMap"),TEXT("NetIdToData"),TEXT("DataToNetIdMap")};
                for(auto* field:TFieldRange<FProperty>(subsystemType,EFieldIterationFlags::Default))
                    if(!fields.contains(field->GetName()))throw std::runtime_error("Native family has additional reflected state; a dedicated lifecycle adapter is required");
                std::vector<UObject*> objects;std::vector<PS::NativeDataFamilies::Identity> identities;
                for(const auto& path:paths){
                    auto* object=ActorHelper::ResolveObject(PS::ToWideSafe(path));
                    // Cooked assets, or a NewSkills skill this registrar built (CreateDeclaredNewSkills).
                    if(!object||!object->IsA(dataType)||!(object->HasAnyFlags(RF_WasLoaded)||m_createdSkills.contains(object)||m_createdExtendedAssets.contains(object))||PS::AssetMetadata::IsIncomplete(object)
                        ||PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(object->GetPathName()))!=PS::CookedPakRegistryManifest::Detail::Fold(path))throw std::runtime_error("Unresolved, incomplete or wrong-class cooked asset: "+path);
                    auto* deleted=CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),TEXT("bSoftDeleted")));
                    auto* migration=CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),TEXT("MigrationDataAsset")));
                    const auto objectSize=object->GetClassPrivate()->GetPropertiesSize();
                    if(!ReflectedContract::Fits(deleted,objectSize)||!ReflectedContract::Fits(migration,objectSize)
                        ||deleted->GetPropertyValueInContainer(object)||migration->GetObjectPropertyValue(migration->ContainerPtrToValuePtr<void>(object)))throw std::runtime_error("Retired/migrating native assets remain under the game's migration policy");
                    const auto text=[&](const TCHAR* field){
                        auto* property=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),field));
                        if(!property||property->GetArrayDim()!=1)throw std::runtime_error("Native family identity field changed");
                        const auto* value=property->ContainerPtrToValuePtr<FString>(object);const auto& chars=value->GetCharArray();
                        if(chars.Num()<2||chars.Num()>1025||!chars.GetData()||chars.GetData()[chars.Num()-1]!=0)throw std::runtime_error("Native family identity is empty or malformed");
                        return FStringToUtf8(value);
                    };
                    identities.push_back({text(TEXT("PersistenceID")),text(TEXT("InternalName")),RC::to_string(object->GetName()),path,objects.size()});objects.push_back(object);
                }
                const auto ordered=PS::NativeDataFamilies::Order(std::move(identities));
                const auto subsystems=BootClassSnapshot::Objects(subsystemType);std::size_t enrolled=0;
                for(auto* subsystem:subsystems){
                    const auto invalid=static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed|RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization);
                    if(!subsystem||subsystem->HasAnyFlags(invalid))continue;
                    if(subsystem->GetClassPrivate()!=subsystemType)throw std::runtime_error("Derived native family subsystem needs its own verified lifecycle adapter");
                    auto* instance=subsystem->GetOuterPrivate();
                    // Validate all aliases against this instance before the first asset commits.
                    for(const auto& record:ordered)QuestRegistry::NativeRegistry::RegisterFamily(subsystem,instance,objects[record.SourceIndex],family,false);
                    const auto before=AuditNetworkRegistry(subsystem,ActiveStartupObjectPathCache,/*includeOrdered=*/false);if(!before.Valid)throw std::runtime_error("Existing native network identities do not round-trip: "+before.Detail);
                    const auto key="network:"+laneName+":"+family.Subsystem;
                    auto& sync=m_networkSyncLanes[key];
                    if(sync.Subsystem.Get()!=subsystem){
                        sync={};sync.Subsystem.Assign(subsystem);sync.PrefixCount=before.Count;sync.PrefixFingerprint=before.Fingerprint;
                    }
                    for(const auto& record:ordered)QuestRegistry::NativeRegistry::RegisterFamily(subsystem,instance,objects[record.SourceIndex],family);
                    const auto after=AuditNetworkRegistry(subsystem,ActiveStartupObjectPathCache,/*includeOrdered=*/false);if(!after.Valid)throw std::runtime_error("Native family network verification failed: "+after.Detail);
                    PS::NetworkIdentityState::Publish(key,after.Fingerprint);PS::NetworkIdentityState::PublishOwner(key,owner,after.Fingerprint);
                    enrolled+=ordered.size();
                }
                if(!enrolled)throw std::runtime_error("No ready owning GameInstance subsystem at startup; no late-world mutation attempted");
                if(m_registryStatusReported.insert(reportKey+":ready").second)PS::Log<LogLevel::Normal>(STR("[NATIVE-REGISTRY][ENROLLED] owner='{}' lane='{}' identities={}; cooked behavior retained; consumer lifecycle still requires mod testing.\n"),PS::ToWideSafe(owner),PS::ToWideSafe(laneName),enrolled);
                return enrolled;
            }catch(const std::exception& error){
                PS::RegistryEnrollment::RecordDeclaration(owner,source,laneName+": "+error.what());
                if(m_registryStatusReported.insert(reportKey+":rejected").second)PS::Log<LogLevel::Warning>(STR("[NATIVE-REGISTRY][REJECTED] owner='{}' lane='{}': {}; other families and save cleanup continue independently.\n"),PS::ToWideSafe(owner),PS::ToWideSafe(laneName),PS::ToWideSafe(error.what()));
            }
            return 0;
    }

    bool DragonWildsDataRegistrar::RegisterDeclaredNativeFamilies()
    {
        const bool skills=PS::PSConfig::Get()->IsLoaderEnabled("skills");
        const bool spells=PS::PSConfig::Get()->IsLoaderEnabled("spells");
        const bool prayers=PS::PSConfig::Get()->IsLoaderEnabled("prayers");
        const std::size_t createdBefore = m_createdSkills.size();
        bool mutated = false;
        // JSON skills are built first; then every mod skill gets its own ESkill value before the first one enrolls.
        if(skills){CreateDeclaredNewSkills();AssignSkillTypes();PlaceNewSkillsInMenu();}
        if(!m_extendedDeferredPerksBuilt){
            m_extendedDeferredPerksBuilt=true;
            for(auto& batch:ExtendedLoadersRuntime::BuildDeferredNewPerks(m_createdExtendedAssets))
                m_extendedFamilyBatches.emplace_back(std::move(batch.Owner),std::move(batch.Source),std::move(batch.Lane),std::move(batch.Paths));
        }
        if(!m_extendedCookedLanesEnrolled){
            m_extendedCookedLanesEnrolled=true;
            if(ExtendedLoadersRuntime::EnrollCookedExtendedLanes(m_registryStatusReported))mutated=true;
        }
        if(spells)CreateNewSpellUnlockPerks();
        if(prayers)CreateNewPrayerUnlockPerks();
        if (m_createdSkills.size() != createdBefore) mutated = true;
        const auto refused=[&](const std::string& path){return m_skillTypeRefused.contains(PS::CookedPakRegistryManifest::Detail::Fold(path));};
        for(const auto& manifest:PS::CookedPakRegistryManifest::ReadPublished())for(const auto& lane:manifest.AssetLanes){
            const auto* family=PS::NativeDataFamilies::Gated(lane.Name,skills);if(!family||family==&PS::NativeDataFamilies::SkillPerks)continue;
            auto paths=lane.Paths;
            if(family==&PS::NativeDataFamilies::Skills)std::erase_if(paths,refused);
            if(paths.empty())continue;
            const auto enrolled=EnrollNativeFamily(manifest.Owner,manifest.Source,lane.Name,*family,paths);
            if(enrolled) mutated = true;
            if(enrolled&&family==&PS::NativeDataFamilies::Skills&&m_registryStatusReported.insert("cooked-family:"+manifest.Source+":Skills:skills").second&&PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][ENROLLED] owner='{}' skills={} from NativeRegistries.Skills.\n"),PS::ToWideSafe(manifest.Owner),enrolled);
        }
        if(!m_extendedFamilyBatches.empty()){
            for(const auto& [owner,source,lane,paths]:m_extendedFamilyBatches){
                const auto* family=PS::NativeDataFamilies::Gated(lane,true);
                if(!family||family==&PS::NativeDataFamilies::SkillPerks||paths.empty())continue;
                if(EnrollNativeFamily(owner,source,lane,*family,paths))mutated=true;
            }
        }
        const auto enrollExtendedSkillPerks=[&](){
            bool enrolledPerks=false;
            for(const auto& [owner,source,lane,paths]:m_extendedFamilyBatches){
                const auto* family=PS::NativeDataFamilies::Gated(lane,true);
                if(family!=&PS::NativeDataFamilies::SkillPerks||paths.empty())continue;
                if(EnrollNativeFamily(owner,source,lane,*family,paths)){mutated=true;enrolledPerks=true;}
            }
            return enrolledPerks;
        };
        if(!skills){
            bool anyPerks=enrollExtendedSkillPerks();
            if((spells||prayers)&&!m_newPerkPaths.empty()){
                for(const auto& [owner,entry]:m_newPerkPaths)
                    if (EnrollNativeFamily(owner,entry.first,PS::NativeDataFamilies::SkillPerks.Lane,PS::NativeDataFamilies::SkillPerks,entry.second))
                        { mutated = true; anyPerks = true; }
            }
            if (anyPerks && PS::SkillPerkIndex::Refresh().Added) mutated = true;
            return mutated;
        }
        // Skills declared by the `skills` loader. Each enrolls on its own, so one bad asset does not hold back the rest.
        std::map<std::string,std::pair<std::size_t,std::size_t>> owners;
        for(const auto& skill:PS::SkillDefinitions::Registry::Get().Snapshot()){
            auto& counts=owners[skill.Owner];++counts.second;
            const auto reportKey="skills-loader:"+skill.Owner+":"+skill.Path;
            try{
                if(refused(skill.Path))throw std::runtime_error("it has no ESkill value of its own (see [SKILLS][SKILLTYPE])");
                PrepareDeclaredSkill(skill);
            }catch(const std::exception& error){
                PS::RegistryEnrollment::RecordDeclaration(skill.Owner,skill.Source,"Skills: "+std::string(error.what()));
                PS::RegistryEnrollment::Reject("skills:"+skill.Owner+":"+skill.Path,error.what(),PS::RegistryEnrollment::IdentityKind::Skill);
                if(m_registryStatusReported.insert(reportKey+":rejected").second)PS::Log<LogLevel::Warning>(STR("[SKILLS][REJECTED] owner='{}' skill='{}': {}; other skills continue.\n"),PS::ToWideSafe(skill.Owner),PS::ToWideSafe(skill.Path),PS::ToWideSafe(error.what()));
                continue;
            }
            const auto enrolled = EnrollNativeFamily(skill.Owner,skill.Source,"Skills",PS::NativeDataFamilies::Skills,{skill.Path});
            counts.first += enrolled;
            if (enrolled) mutated = true;
        }
        const bool skillDetail=PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills");
        for(const auto& [owner,counts]:owners)if(m_registryStatusReported.insert("skills-loader:"+owner+":summary").second&&skillDetail)
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][ENROLLED] owner='{}' skills={} of {} declared; characters get records for them when they are built.\n"),PS::ToWideSafe(owner),counts.first,counts.second);
        // Perks name their skill (PerkUnlockInfo.AssociatedSkill), so they enroll after every skill.
        for(const auto& manifest:PS::CookedPakRegistryManifest::ReadPublished())for(const auto& lane:manifest.AssetLanes){
            if(lane.Name!=PS::NativeDataFamilies::SkillPerks.Lane)continue;
            const auto enrolled=EnrollNativeFamily(manifest.Owner,manifest.Source,lane.Name,PS::NativeDataFamilies::SkillPerks,lane.Paths);
            if(enrolled){mutated = true; UtilitySpellRuntime::BacklinkCookedSkillPerkSpells(lane.Paths,m_createdSkills); PrayerRuntime::BacklinkCookedSkillPerkPrayers(lane.Paths);}
            if(m_registryStatusReported.insert("cooked-family:"+manifest.Source+":SkillPerks:summary").second&&skillDetail)
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERKS-ENROLLED] owner='{}' perks={} of {} declared; they unlock by skill level through PerkUnlockInfo.\n"),
                    PS::ToWideSafe(manifest.Owner),enrolled,lane.Paths.size());
        }
        // Perks of NewSkills skills, built by CreateDeclaredNewSkills, plus standalone `perks/` entries.
        (void)enrollExtendedSkillPerks();
        for(const auto& [owner,entry]:m_newPerkPaths){
            const auto enrolled=EnrollNativeFamily(owner,entry.first,PS::NativeDataFamilies::SkillPerks.Lane,PS::NativeDataFamilies::SkillPerks,entry.second);
            if(enrolled) mutated = true;
            if(m_registryStatusReported.insert("newskills:"+owner+":SkillPerks:summary").second&&skillDetail)
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERKS-ENROLLED] owner='{}' JSON perks={} of {} built; they unlock by skill level through PerkUnlockInfo.\n"),
                    PS::ToWideSafe(owner),enrolled,entry.second.size());
        }
        // The game lists perks per skill once, before mod perks enroll; add them so the Skills panel and perk unlocks see them.
        const auto index=PS::SkillPerkIndex::Refresh();
        if(index.Applied&&index.Added&&skillDetail)PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERK-INDEX] added {} perks ({} new skills) to the game's per-skill perk list of {} skills; the Skills panel and perk unlocks include them.\n"),index.Added,index.NewSkills,index.Existing);
        else if(!index.Applied&&skillDetail)PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERK-INDEX] not updated at startup ({}); retried when a character is possessed.\n"),PS::ToWideSafe(index.Problem));
        (void)PS::SpellBookSkillOrderFix::Sync();
        return mutated;
    }

    void DragonWildsDataRegistrar::CreateNewSkillPerk(const PS::SkillDefinitions::NewSkill& skill,const PS::SkillDefinitions::NewPerk& perk)
    {
        const auto find=[](const TCHAR* path){return UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,path,false);};
        auto* perkClass=find(TEXT("/Script/Dominion.SkillPerkData"));
        auto* packageClass=find(TEXT("/Script/CoreUObject.Package"));
        auto* textureClass=find(TEXT("/Script/Engine.Texture2D"));
        if(!perkClass||!packageClass)throw std::runtime_error("SkillPerkData or Package class not found");
        const auto wide=PS::ToWideSafe(perk.Path);
        if(auto* existing=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,wide.c_str(),false)){
            if(!m_createdSkills.contains(existing))throw std::runtime_error("its path is already used by another object");
            return;
        }
        const auto dot=wide.rfind(TEXT('.'));
        const auto packagePath=wide.substr(0,dot),objectName=wide.substr(dot+1);
        auto* package=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,packagePath.c_str(),false);
        if(package&&!package->IsA(packageClass))throw std::runtime_error("its package path is used by a non-package object");
        if(!package){
            FStaticConstructObjectParameters packageParams(packageClass,nullptr);
            packageParams.Name=FName(packagePath,FNAME_Add);
            packageParams.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Standalone|RF_Transactional);
            package=UObjectGlobals::StaticConstructObject<UObject*>(packageParams);
            if(!package)throw std::runtime_error("its package could not be created");
            package->SetRootSet();
        }
        FStaticConstructObjectParameters params(perkClass,package);
        params.Name=FName(objectName,FNAME_Add);
        params.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Standalone|RF_Transactional);
        auto* object=UObjectGlobals::StaticConstructObject<UObject*>(params);
        if(!object||object->GetClassPrivate()!=perkClass||object->GetOuterPrivate()!=package)throw std::runtime_error("the SkillPerkData could not be constructed");
        object->SetRootSet();
        m_createdSkills.insert(object);
        try{
            auto* type=object->GetClassPrivate();
            const auto field=[&](UClass* owner,const RC::StringType& name){
                auto* property=PropertyHelper::GetPropertyByName(owner,name.c_str());
                if(!property||property->GetArrayDim()!=1||!ReflectedContract::Fits(property,owner->GetPropertiesSize()))
                    throw std::runtime_error(RC::to_string(owner->GetName())+"."+RC::to_string(name)+" changed");
                return property;
            };
            const auto set=[&](UObject* target,const RC::StringType& name,const nlohmann::json& value){
                PropertyHelper::CopyJsonValueToContainer(target,field(target->GetClassPrivate(),name),value);
            };
            const auto text=[&](const RC::StringType& name,const std::string& value){
                auto* property=CastField<FTextProperty>(field(type,name));
                if(!property)throw std::runtime_error("SkillPerkData."+RC::to_string(name)+" is no longer text");
                DragonWilds::VendorCategoryText::Write(object,property,value);
            };
            set(object,STR("PersistenceID"),perk.PersistenceID);
            set(object,STR("InternalName"),perk.InternalName);
            text(STR("PerkName"),perk.Name);
            if(!perk.Description.empty())text(STR("PerkDescription"),perk.Description);
            // Unlocks at Level of the JSON skill, like a cooked perk's PerkUnlockInfo.
            set(object,STR("PerkUnlockInfo"),nlohmann::json{{"AssociatedSkill",skill.Declared.Path},{"RequiredSkillLevel",perk.Level}});
            {
                auto icon=perk.Icon;
                UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(PS::ToWideSafe(icon))};
                auto* loaded=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
                if(!loaded||(textureClass&&!loaded->IsA(textureClass))){
                    PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] perk '{}': Icon '{}' is not a loaded texture; the default perk icon is used.\n"),wide,PS::ToWideSafe(icon));
                    icon=PS::SkillDefinitions::DefaultPerkIcon;
                }
                set(object,STR("SkillPerkImage"),icon);
            }
            if(perk.Video){
                if(!DragonWilds::BinkVideoResolver::ApplyToSkillPerk(object,*perk.Video,skill.Declared.Owner))
                    PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] perk '{}': Video '{}' could not be attached to PerkUsageVideo.\n"),wide,PS::ToWideSafe(perk.Video->Path));
            }
            // One module per kind, owned by the perk (as the game's instanced modules are).
            std::vector<std::string> modules;
            const auto module=[&](const TCHAR* classPath,const RC::StringType& property,const nlohmann::json& value){
                auto* moduleClass=find(classPath);
                if(!moduleClass)throw std::runtime_error("perk module class "+RC::to_string(classPath)+" not found");
                FStaticConstructObjectParameters moduleParams(moduleClass,object);
                moduleParams.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Transactional);
                auto* instance=UObjectGlobals::StaticConstructObject<UObject*>(moduleParams);
                if(!instance||instance->GetOuterPrivate()!=object)throw std::runtime_error("perk module "+RC::to_string(classPath)+" could not be constructed");
                set(instance,property,value);
                modules.push_back(RC::to_string(instance->GetPathName()));
            };
            if(!perk.Effects.empty())module(TEXT("/Script/Dominion.SkillPerkModule_GameplayEffect"),STR("GameplayEffectsToApply"),perk.Effects);
            if(!perk.Spell.empty()){
                module(TEXT("/Script/Dominion.SkillPerkModule_Spell"),STR("SpellData"),perk.Spell);
                (void)UtilitySpellRuntime::LinkSpellOwningPerkByPath(perk.Spell,object,m_createdSkills);
            }
            if(!perk.Prayer.empty()){
                module(TEXT("/Script/Dominion.SkillPerkModule_Prayer"),STR("PrayerData"),perk.Prayer);
                (void)PrayerRuntime::LinkPrayerOwningPerkByPath(perk.Prayer,object,false);
            }
            if(!perk.Recipes.empty())module(TEXT("/Script/Dominion.SkillPerkModule_Recipes"),STR("RecipesToUnlock"),perk.Recipes);
            if(!modules.empty())set(object,STR("PerkModules"),modules);
            // Every effect class and the spell must have resolved: a missing one would leave an empty slot.
            auto* list=CastField<FArrayProperty>(field(type,STR("PerkModules")));
            if(!list||static_cast<FScriptArray*>(list->ContainerPtrToValuePtr<void>(object))->Num()!=static_cast<int32>(modules.size()))
                throw std::runtime_error("its modules could not be attached");
        }catch(...){
            m_createdSkills.erase(object);object->ClearRootSet();
            throw;
        }
        if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][NEW] perk '{}' built (level {}, effects {}, spell {}, recipes {}, triggers {}).\n"),
                wide,perk.Level,perk.Effects.size(),perk.Spell.empty()?0:1,perk.Recipes.size(),perk.Triggers.Triggers.size());
    }

    void DragonWildsDataRegistrar::CreateMinorBands(UObject* skillObject,const PS::SkillDefinitions::NewSkill& skill)
    {
        auto* effectClass=ActorHelper::ResolveClass(PS::ToWideSafe(skill.MinorEffect));
        auto* effectBase=ActorHelper::ResolveClass(TEXT("/Script/Dominion.DominionGameplayEffectData"));
        if(!effectClass||!effectBase||!effectClass->IsChildOf(effectBase))throw std::runtime_error("Effect '"+skill.MinorEffect+"' is not a loaded gameplay effect class");
        // Data.AmountToModify.Value: the per-band amount, as the game's own minor perks (SKILL_Cooking) set it.
        auto* data=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(effectClass,TEXT("Data")));
        auto* amount=data&&data->GetStruct()?CastField<FStructProperty>(data->GetStruct()->FindProperty(FName(STR("AmountToModify"),FNAME_Find))):nullptr;
        auto* value=amount&&amount->GetStruct()?CastField<FFloatProperty>(amount->GetStruct()->FindProperty(FName(STR("Value"),FNAME_Find))):nullptr;
        if(!value)throw std::runtime_error("the effect's Data.AmountToModify.Value changed");
        auto image=skill.MinorImage;
        if(image.empty())image=skill.Icons.contains("TagIcon")?skill.Icons.at("TagIcon"):skill.Icons.contains("Icon")?skill.Icons.at("Icon"):PS::SkillDefinitions::DefaultPerkIcon;
        auto configs=nlohmann::json::array();
        for(const auto& band:skill.MinorBands){
            FStaticConstructObjectParameters params(effectClass,skillObject);
            params.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Transactional);
            auto* instance=UObjectGlobals::StaticConstructObject<UObject*>(params);
            if(!instance||instance->GetOuterPrivate()!=skillObject)throw std::runtime_error("a band's effect could not be constructed");
            auto* amountPtr=amount->ContainerPtrToValuePtr<void>(data->ContainerPtrToValuePtr<void>(instance));
            PropertyHelper::CopyJsonValueToContainer(amountPtr,value,static_cast<float>(band.Amount));
            configs.push_back({{"LevelRangeEnd",band.To},{"GameplayEffectDataPerLevel",RC::to_string(instance->GetPathName())},
                {"DescriptionText",band.Text},{"MinorSkillPerkImage",image}});
        }
        auto* list=PropertyHelper::GetPropertyByName(skillObject->GetClassPrivate(),TEXT("MinorPerkConfigs"));
        if(!list)throw std::runtime_error("SkillData.MinorPerkConfigs changed");
        PropertyHelper::CopyJsonValueToContainer(skillObject,list,configs);
        if(static_cast<FScriptArray*>(list->ContainerPtrToValuePtr<void>(skillObject))->Num()!=static_cast<int32>(skill.MinorBands.size()))
            throw std::runtime_error("the bands could not be written");
        if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][NEW] skill '{}': {} minor-perk band(s) from {}.\n"),
                PS::ToWideSafe(skill.Declared.Path),skill.MinorBands.size(),PS::ToWideSafe(skill.MinorEffect));
    }

    void DragonWildsDataRegistrar::PlaceNewSkillsInMenu()
    {
        // Once per session: the registrar runs more than one pass, and a second insert would list a skill twice.
        if(m_menuPlaced)return;
        m_menuPlaced=true;
        std::vector<PS::SkillDefinitions::NewSkill> placed;
        for(auto& skill:PS::SkillDefinitions::NewSkillRegistry::Get().Snapshot())if(!skill.MenuAfter.empty())placed.push_back(std::move(skill));
        if(placed.empty())return;
        try{
            constexpr auto OrderPath=STR("/Game/UI/InGameMenus/TopNavScreens/Data/DA_SkillOrderData.DA_SkillOrderData");
            auto* asset=ActorHelper::ResolveObject(OrderPath);
            if(!asset){
                // Luminance (CL-267676+) retired SkillOrderData / DA_SkillOrderData in favor of USkillsUIAPI::SkillsData.
                if(!UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.SkillOrderData"),false)){
                    if(auto* uiApiClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.SkillsUIAPI"),false)){
                        auto* skillClass=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.DataClass));
                        auto* skillsProp=CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(uiApiClass,TEXT("SkillsData")));
                        auto* innerObj=skillsProp?CastField<FObjectPropertyBase>(skillsProp->GetInner()):nullptr;
                        if(skillClass&&skillsProp&&innerObj&&innerObj->GetElementSize()==sizeof(UObject*)){
                            for(auto* api:BootClassSnapshot::Objects(uiApiClass)){
                                if(!api||api->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed|RF_FinishDestroyed)))continue;
                                auto* arr=skillsProp->ContainerPtrToValuePtr<FScriptArray>(api);
                                if(!arr||arr->Num()<=0)continue;
                                std::vector<UObject*> listObjs;
                                auto* raw=static_cast<UObject**>(arr->GetData());
                                for(int32 i=0;raw&&i<arr->Num();++i)if(raw[i])listObjs.push_back(raw[i]);
                                std::size_t moved=0;
                                for(const auto& skill:placed){
                                    auto* object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,PS::ToWideSafe(skill.Declared.Path).c_str(),false);
                                    if(!object||!m_createdSkills.contains(object)||m_skillTypeRefused.contains(PS::CookedPakRegistryManifest::Detail::Fold(skill.Declared.Path)))continue;
                                    std::erase(listObjs,object);
                                    auto* target=ActorHelper::ResolveObject(PS::ToWideSafe(skill.MenuAfter));
                                    auto at=listObjs.end();
                                    if(target&&target->IsA(skillClass))if(const auto found=std::ranges::find(listObjs,target);found!=listObjs.end())at=std::next(found);
                                    listObjs.insert(at,object);++moved;
                                }
                                if(moved){
                                    const auto count=static_cast<int32>(listObjs.size());
                                    arr->Empty(count,sizeof(UObject*),alignof(UObject*));
                                    arr->Add(count,sizeof(UObject*),alignof(UObject*));
                                    std::memcpy(arr->GetData(),listObjs.data(),static_cast<std::size_t>(count)*sizeof(UObject*));
                                }
                            }
                        }
                    }
                    return;
                }
                throw std::runtime_error("DA_SkillOrderData did not load");
            }
            auto* list=CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(asset->GetClassPrivate(),TEXT("SkillOrder")));
            auto* inner=list?CastField<FEnumProperty>(list->GetInner()):nullptr;
            if(!inner||inner->GetElementSize()!=1||!inner->GetEnum())throw std::runtime_error("SkillOrderData.SkillOrder is no longer a list of ESkill");
            std::map<std::int64_t,std::string> names;
            for(const auto& entry:inner->GetEnum()->GetEnumNames())names.emplace(entry.Value,RC::to_string(entry.Key.ToString()));
            auto* array=list->ContainerPtrToValuePtr<FScriptArray>(asset);
            std::vector<int> order;
            for(int32 i=0;i<array->Num();++i)order.push_back(static_cast<const std::uint8_t*>(array->GetData())[i]);
            auto* skillClass=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.DataClass));
            auto* field=skillClass?CastField<FEnumProperty>(PropertyHelper::GetPropertyByName(skillClass,TEXT("SkillType"))):nullptr;
            if(!field||field->GetElementSize()!=1)throw std::runtime_error("SkillData.SkillType changed");
            const auto typeOf=[&](UObject* object){return static_cast<int>(*field->ContainerPtrToValuePtr<std::uint8_t>(object));};
            std::size_t moved=0;
            for(const auto& skill:placed){
                auto* object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,PS::ToWideSafe(skill.Declared.Path).c_str(),false);
                if(!object||!m_createdSkills.contains(object)||m_skillTypeRefused.contains(PS::CookedPakRegistryManifest::Detail::Fold(skill.Declared.Path)))continue;
                const int mine=typeOf(object);
                // Never listed twice: an earlier entry for this value is moved, not copied.
                std::erase(order,mine);
                auto* target=ActorHelper::ResolveObject(PS::ToWideSafe(skill.MenuAfter));
                auto at=order.end();
                if(target&&target->IsA(skillClass))if(const auto found=std::ranges::find(order,typeOf(target));found!=order.end())at=std::next(found);
                if(at==order.end()&&(!target||!target->IsA(skillClass)))
                    PS::Log<LogLevel::Warning>(STR("[SKILLS][MENU] skill '{}': MenuAfter '{}' is not a loaded skill; it goes at the end of the ordered skills.\n"),
                        PS::ToWideSafe(skill.Declared.Path),PS::ToWideSafe(skill.MenuAfter));
                order.insert(at,mine);++moved;
            }
            if(!moved)return;
            for(const int value:order)if(!names.contains(value))throw std::runtime_error("ESkill value "+std::to_string(value)+" has no name");
            // ESkill is a one-byte enum with no owned storage: resize the array and write the bytes. (Adding through
            // FScriptArrayHelper copies elements with the enum property's CopySingleValue, which left them all 0.)
            const auto count=static_cast<int32>(order.size());
            array->Empty(count,1,inner->GetMinAlignment());
            array->Add(count,1,inner->GetMinAlignment());
            for(int32 i=0;i<count;++i)static_cast<std::uint8_t*>(array->GetData())[i]=static_cast<std::uint8_t>(order[i]);
            asset->SetRootSet(); // The menu reads this asset later; keep the edited copy loaded.
            // Read the list back so the log shows what the menu will use.
            std::string written;
            for(int32 i=0;i<array->Num();++i){
                const int value=static_cast<const std::uint8_t*>(array->GetData())[i];
                const auto name=names.find(value);
                written+=(written.empty()?"":", ")+(name==names.end()?std::to_string(value):name->second.substr(name->second.rfind(':')+1));
            }
            if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][MENU] {} JSON skill(s) placed in the Skills menu order: {}.\n"),moved,PS::ToWideSafe(written));
        }catch(const std::exception& error){
            PS::Log<LogLevel::Warning>(STR("[SKILLS][MENU] Skills menu order was not changed: {}. JSON skills appear after the ordered skills.\n"),PS::ToWideSafe(error.what()));
        }
    }

    void DragonWildsDataRegistrar::CreateDeclaredNewSkills()
    {
        if(m_newSkillsCreated)return;
        m_newSkillsCreated=true;
        namespace S=PS::SkillDefinitions;
        const auto declared=S::NewSkillRegistry::Get().Snapshot();
        if(declared.empty())return;
        const auto fold=[](const std::string& text){return PS::CookedPakRegistryManifest::Detail::Fold(text);};
        auto* skillClass=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.DataClass));
        auto* packageClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/CoreUObject.Package"),false);
        auto* textureClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Engine.Texture2D"),false);
        if(!skillClass||!packageClass){
            PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] SkillData or Package class not found; no NewSkills skill was built.\n"));
            return;
        }
        std::vector<std::string> rows;std::size_t built=0;
        for(const auto& skill:declared){
            const auto& path=skill.Declared.Path;
            const auto wide=PS::ToWideSafe(path);
            try{
                if(auto* existing=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,wide.c_str(),false)){
                    if(!m_createdSkills.contains(existing))throw std::runtime_error("its path is already used by another object");
                    continue;
                }
                auto* source=ActorHelper::ResolveObject(PS::ToWideSafe(skill.Template));
                if(!source||!source->IsA(skillClass)||source->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))
                    throw std::runtime_error("Template '"+skill.Template+"' is not a loaded SkillData");
                const auto dot=wide.rfind(TEXT('.'));
                if(dot==RC::StringType::npos)throw std::runtime_error("malformed skill path");
                const auto packagePath=wide.substr(0,dot),objectName=wide.substr(dot+1);
                auto* package=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,packagePath.c_str(),false);
                if(package&&!package->IsA(packageClass))throw std::runtime_error("its package path is used by a non-package object");
                if(!package){
                    FStaticConstructObjectParameters packageParams(packageClass,nullptr);
                    packageParams.Name=FName(packagePath,FNAME_Add);
                    packageParams.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Standalone|RF_Transactional);
                    package=UObjectGlobals::StaticConstructObject<UObject*>(packageParams);
                    if(!package)throw std::runtime_error("its package could not be created");
                    package->SetRootSet();
                }
                // A copy of the template: every field the game reads starts with the template's value.
                FStaticConstructObjectParameters params(skillClass,package);
                params.Name=FName(objectName,FNAME_Add);
                params.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Standalone|RF_Transactional);
                params.Template=source;
                auto* object=UObjectGlobals::StaticConstructObject<UObject*>(params);
                if(!object||object->GetClassPrivate()!=skillClass||object->GetOuterPrivate()!=package)throw std::runtime_error("the SkillData could not be constructed");
                object->SetRootSet();
                m_createdSkills.insert(object);
                try{
                    auto* type=object->GetClassPrivate();
                    const auto field=[&](const RC::StringType& name){
                        auto* property=PropertyHelper::GetPropertyByName(type,name.c_str());
                        if(!property||property->GetArrayDim()!=1||!ReflectedContract::Fits(property,type->GetPropertiesSize()))throw std::runtime_error("SkillData."+RC::to_string(name)+" changed");
                        return property;
                    };
                    const auto set=[&](const RC::StringType& name,const nlohmann::json& value){PropertyHelper::CopyJsonValueToContainer(object,field(name),value);};
                    const auto text=[&](const RC::StringType& name,const std::string& value){
                        auto* property=CastField<FTextProperty>(field(name));
                        if(!property)throw std::runtime_error("SkillData."+RC::to_string(name)+" is no longer text");
                        DragonWilds::VendorCategoryText::Write(object,property,value);
                    };
                    // The template's own links (its perk bands, XP event, cape recipe, modifier attributes) do not carry over.
                    for(const RC::StringType name:{STR("MinorPerkConfigs"),STR("DamageXPEvent"),STR("TrimmedCapeRecipe"),STR("StaminaCostModifierAttribute"),STR("DamageModifierAttribute")})
                        if(auto* property=PropertyHelper::GetPropertyByName(type,name.c_str());property&&ReflectedContract::Fits(property,type->GetPropertiesSize()))
                            property->ClearValue(property->ContainerPtrToValuePtr<void>(object));
                    set(STR("PersistenceID"),*skill.Declared.PersistenceID);
                    set(STR("InternalName"),*skill.Declared.InternalName);
                    set(STR("MaxLevel"),*skill.Declared.MaxLevel);
                    text(STR("Name"),skill.Name);
                    // The template's texts describe the template (Magic: "Defeat enemies with magic..."): replace or clear them.
                    for(const RC::StringType name:{STR("FlavourText"),STR("LevelUpDescriptionText"),STR("StaminaCostDescriptionText")})
                        if(auto* property=PropertyHelper::GetPropertyByName(type,name.c_str());property&&ReflectedContract::Fits(property,type->GetPropertiesSize()))
                            property->ClearValue(property->ContainerPtrToValuePtr<void>(object));
                    if(!skill.Description.empty())text(STR("FlavourText"),skill.Description);
                    if(const auto& line=skill.HowToLevel.empty()?skill.Description:skill.HowToLevel;!line.empty())text(STR("LevelUpDescriptionText"),line);
                    // Each icon must load as a texture; one that does not keeps the template's.
                    for(const auto& [name,texture]:skill.Icons){
                        UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(PS::ToWideSafe(texture))};
                        auto* loaded=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
                        if(!loaded||(textureClass&&!loaded->IsA(textureClass))){
                            PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] owner='{}' skill='{}': {} '{}' is not a loaded texture; the template's icon is kept.\n"),
                                PS::ToWideSafe(skill.Declared.Owner),wide,PS::ToWideSafe(name),PS::ToWideSafe(texture));
                            continue;
                        }
                        set(PS::ToWideSafe(name),texture);
                    }
                    // Minor-perk bands are optional extras: a problem leaves the skill without them.
                    if(!skill.MinorEffect.empty())
                        try{CreateMinorBands(object,skill);}
                        catch(const std::exception& error){
                            PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] owner='{}' skill='{}': minor-perk bands were not built: {}.\n"),
                                PS::ToWideSafe(skill.Declared.Owner),wide,PS::ToWideSafe(error.what()));
                        }
                }catch(...){
                    m_createdSkills.erase(object);object->ClearRootSet();
                    throw;
                }
                rows.push_back(fold(path)+"|"+*skill.Declared.PersistenceID+"|"+*skill.Declared.InternalName+"|"+fold(skill.Template));
                ++built;
                if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
                    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][NEW] owner='{}' skill='{}' built from {} (PersistenceID {}).\n"),
                        PS::ToWideSafe(skill.Declared.Owner),wide,PS::ToWideSafe(skill.Template),PS::ToWideSafe(*skill.Declared.PersistenceID));
                // Its perks: each on its own, so one bad perk leaves the skill and the other perks.
                std::size_t perks=0;
                for(const auto& perk:skill.Perks){
                    try{
                        CreateNewSkillPerk(skill,perk);
                        auto& entry=m_newPerkPaths[skill.Declared.Owner];
                        if(entry.first.empty())entry.first=skill.Declared.Source;
                        entry.second.push_back(perk.Path);
                        rows.push_back(fold(perk.Path)+"|"+perk.PersistenceID+"|"+perk.InternalName+"|"+std::to_string(perk.Level));
                        ++perks;
                    }catch(const std::exception& error){
                        PS::RegistryEnrollment::RecordDeclaration(skill.Declared.Owner,skill.Declared.Source,"NewSkills perk "+perk.Id+": "+error.what());
                        PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] owner='{}' skill='{}' perk '{}' was not built: {}.\n"),
                            PS::ToWideSafe(skill.Declared.Owner),wide,PS::ToWideSafe(perk.Id),PS::ToWideSafe(error.what()));
                    }
                }
                if(!skill.Perks.empty()&&PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][NEW] owner='{}' skill='{}': {} of {} perk(s) built.\n"),
                    PS::ToWideSafe(skill.Declared.Owner),wide,perks,skill.Perks.size());
            }catch(const std::exception& error){
                PS::RegistryEnrollment::RecordDeclaration(skill.Declared.Owner,skill.Declared.Source,"NewSkills: "+std::string(error.what()));
                PS::Log<LogLevel::Warning>(STR("[SKILLS][NEW] owner='{}' skill='{}' was not built: {}; it is not enrolled.\n"),
                    PS::ToWideSafe(skill.Declared.Owner),wide,PS::ToWideSafe(error.what()));
            }
        }
        // Same files on host, clients and dedicated servers build the same skills; the fingerprint shows a difference.
        std::ranges::sort(rows);
        PS::NetworkIdentityState::Publish("skills:NewSkills",PS::NetworkIdentityPlan::Fingerprint(rows));
        if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][NEW] {} of {} JSON skill(s) built.\n"),built,declared.size());
    }

    void DragonWildsDataRegistrar::AssignSkillTypes()
    {
        if(m_skillTypesAssigned)return;
        m_skillTypesAssigned=true;
        namespace A=PS::SkillTypeAllocation;
        const auto fold=[](const std::string& text){return PS::CookedPakRegistryManifest::Detail::Fold(text);};
        try{
            auto* skillClass=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.DataClass));
            if(!skillClass)throw std::runtime_error("SkillData class not found");
            auto* field=CastField<FEnumProperty>(PropertyHelper::GetPropertyByName(skillClass,TEXT("SkillType")));
            if(!field||field->GetArrayDim()!=1||field->GetSize()!=1||!CastField<FByteProperty>(field->GetUnderlyingProperty())
                ||!ReflectedContract::Fits(field,skillClass->GetPropertiesSize()))throw std::runtime_error("SkillData.SkillType is no longer a one-byte enum");
            auto* identity=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(skillClass,TEXT("PersistenceID")));
            if(!identity||identity->GetArrayDim()!=1)throw std::runtime_error("SkillData.PersistenceID changed");
            const auto typeOf=[&](UObject* object){return static_cast<int>(*field->ContainerPtrToValuePtr<std::uint8_t>(object));};
            const auto idOf=[&](UObject* object){
                return FStringToUtf8(identity->ContainerPtrToValuePtr<FString>(object));
            };

            // The mod skills: skills-loader declarations (which may pin a value) and NativeRegistries.Skills lanes.
            std::vector<A::Request> requests;std::map<std::string,UObject*> objects;
            const auto request=[&](const std::string& owner,const std::string& path,std::optional<int> pinned){
                if(objects.contains(fold(path)))return;
                auto* object=ActorHelper::ResolveObject(PS::ToWideSafe(path));
                if(!object||!object->IsA(skillClass))return; // Enrollment reports the unresolved asset.
                objects[fold(path)]=object;
                requests.push_back({path,owner,idOf(object),typeOf(object),pinned});
            };
            for(const auto& skill:PS::SkillDefinitions::Registry::Get().Snapshot())request(skill.Owner,skill.Path,skill.SkillType);
            for(const auto& manifest:PS::CookedPakRegistryManifest::ReadPublished())for(const auto& lane:manifest.AssetLanes)
                if(PS::NativeDataFamilies::Gated(lane.Name,true)==&PS::NativeDataFamilies::Skills)for(const auto& path:lane.Paths)request(manifest.Owner,path,std::nullopt);
            if(requests.empty())return;

            // Values the game's registered skills already have, from SkillSubsystem's own persistence map.
            std::map<int,std::string> taken;
            auto* subsystemClass=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.Subsystem));
            auto* ids=subsystemClass?CastField<FMapProperty>(subsystemClass->GetPropertyByNameInChain(STR("PersistenceIDToDataMap"))):nullptr;
            auto* idValue=ids?CastField<FObjectPropertyBase>(ids->GetValueProp()):nullptr;
            if(!idValue)throw std::runtime_error("SkillSubsystem.PersistenceIDToDataMap changed");
            const auto subsystems=BootClassSnapshot::Objects(subsystemClass);
            std::size_t registered=0;
            for(auto* subsystem:subsystems){
                if(!subsystem||subsystem->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))continue;
                UECustom::FScriptMapHelper(ids,ids->ContainerPtrToValuePtr<void>(subsystem)).ForEachPair([&](void*,void* item){
                    auto* skill=idValue->GetObjectPropertyValue(item);
                    if(!skill||!skill->IsA(skillClass))return;
                    ++registered;
                    if(objects.contains(fold(RC::to_string(skill->GetPathName()))))return; // A mod skill from an earlier pass.
                    taken.emplace(typeOf(skill),"the game's "+RC::to_string(skill->GetName()));
                });
            }
            if(!registered)throw std::runtime_error("SkillSubsystem has no registered skills yet");
            taken.emplace(0,"Invalid (the game skips it)");

            // A mod copy that keeps an unregistered game skill's PersistenceID (and its value) is that skill come back:
            // it gets the value before other copies. Checked against the game's retired asset of the same name.
            {
                std::map<std::string,int> gameIds; // PersistenceID -> SkillType of game SkillData that is not registered
                const auto addGame=[&](UObject* skill){
                    if(!skill||!skill->IsA(skillClass)||skill->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))return;
                    const auto path=fold(RC::to_string(skill->GetPathName()));
                    if(objects.contains(path)||!path.starts_with("/game/")||path.starts_with("/game/mods/")||path.starts_with(fold(PS::SkillDefinitions::NewSkillRoot)))return;
                    if(const auto id=idOf(skill);!id.empty())gameIds.emplace(id,typeOf(skill));
                };
                for(auto* skill:BootClassSnapshot::Objects(skillClass))addGame(skill);
                for(auto& request:requests){
                    const auto name=PS::ToWideSafe(request.Path.substr(request.Path.rfind('.')+1));
                    if(!gameIds.contains(request.PersistenceID))
                        addGame(UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,
                            (STR("/Game/Gameplay/Character/Player/DeprecatedSkills/")+name+STR(".")+name).c_str(),false));
                    if(!gameIds.contains(request.PersistenceID))
                        addGame(ActorHelper::ResolveObject(STR("/Game/Gameplay/Character/Player/DeprecatedSkills/")+name+STR(".")+name));
                    const auto found=gameIds.find(request.PersistenceID);
                    request.Native=found!=gameIds.end()&&found->second==request.Cooked;
                }
            }

            const auto results=A::Allocate(taken,std::move(requests));
            std::vector<std::pair<int,std::string>> named; // value -> asset name, for the enum
            for(const auto& result:results){
                auto* object=objects.at(fold(result.Path));
                if(result.How==A::Decision::Refused){
                    m_skillTypeRefused.insert(fold(result.Path));
                    PS::Log<LogLevel::Warning>(STR("[SKILLS][SKILLTYPE] owner='{}' skill='{}' refused: {}.\n"),PS::ToWideSafe(result.Owner),PS::ToWideSafe(result.Path),PS::ToWideSafe(result.Problem));
                    continue;
                }
                if(result.Changed())*field->ContainerPtrToValuePtr<std::uint8_t>(object)=static_cast<std::uint8_t>(result.Value);
                if(typeOf(object)!=result.Value)throw std::runtime_error("SkillType of "+result.Path+" did not take the new value");
                named.emplace_back(result.Value,RC::to_string(object->GetName()));
                if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
                    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][SKILLTYPE] owner='{}' skill='{}' SkillType {} ({}{}).\n"),PS::ToWideSafe(result.Owner),
                        PS::ToWideSafe(result.Path),result.Value,PS::ToWideSafe(A::Describe(result.How)),
                        result.Changed()?PS::ToWideSafe(", cooked "+std::to_string(result.Cooked)):RC::StringType{});
            }

            // Host, clients and dedicated servers compute the same values from the same mods; the network identity
            // fingerprint carries them, so a peer with a different mod set is reported like any other identity mismatch.
            {
                std::vector<std::string> rows;
                for(const auto& result:results)rows.push_back(fold(result.Path)+"="+(result.How==A::Decision::Refused?std::string("refused"):std::to_string(result.Value)));
                std::ranges::sort(rows);
                PS::NetworkIdentityState::Publish("skills:SkillType",PS::NetworkIdentityPlan::Fingerprint(rows));
            }
            // Name the new values in the reflected enum and move ESkill_MAX past them, for Blueprint and menu text.
            auto* skillEnum=UECustom::UObjectGlobals::StaticFindObject<UEnum*>(nullptr,nullptr,STR("/Script/Dominion.ESkill"),false);
            if(!skillEnum)throw std::runtime_error("/Script/Dominion.ESkill not found");
            const auto lower=[](std::string text){for(auto& c:text)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return text;};
            std::set<std::string> names;std::set<std::int64_t> values;int maxIndex=-1;
            const auto entries=skillEnum->GetEnumNames();
            for(int32 i=0;i<entries.Num();++i){
                const auto name=RC::to_string(entries[i].Key.ToString());
                names.insert(lower(name));
                if(name.ends_with("_MAX"))maxIndex=i;else values.insert(entries[i].Value);
            }
            if(maxIndex!=entries.Num()-1)throw std::runtime_error("ESkill_MAX is not the enum's last entry");
            std::ranges::sort(named);
            std::size_t added=0;
            for(const auto& [value,asset]:named){
                if(values.contains(value))continue;
                const auto name=A::EnumeratorName(asset,value,names);
                FEnumNamePair pair;pair.Key=FName(PS::ToWideSafe(name).c_str(),FNAME_Add);pair.Value=value;
                if(skillEnum->InsertIntoNames(pair,skillEnum->NumEnums()-1,false)<0)throw std::runtime_error("could not add "+name+" to ESkill");
                names.insert(lower(name));values.insert(value);++added;
            }
            const auto highest=values.empty()?0:*values.rbegin();
            const auto last=skillEnum->NumEnums()-1;
            if(skillEnum->GetEnumNames()[last].Value<=highest)skillEnum->EditValueAt(last,highest+1);
            if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("skills"))
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][SKILLTYPE] {} mod skill(s) have their own ESkill value; {} name(s) added to ESkill, ESkill_MAX is {}.\n"),
                    named.size(),added,skillEnum->GetEnumNames()[last].Value);
        }catch(const std::exception& error){
            // Values stay as cooked: skills still enroll, but two sharing a value show each other's perks.
            PS::Log<LogLevel::Warning>(STR("[SKILLS][SKILLTYPE] ESkill values were not assigned: {}. Mod skills keep their cooked SkillType.\n"),PS::ToWideSafe(error.what()));
        }
    }

    void DragonWildsDataRegistrar::PrepareDeclaredSkill(const PS::SkillDefinitions::Skill& skill)
    {
        auto* type=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.DataClass));
        auto* object=ActorHelper::ResolveObject(PS::ToWideSafe(skill.Path));
        if(!type||!object||!object->IsA(type))throw std::runtime_error("the path does not resolve to a cooked SkillData");
        const auto text=[&](const TCHAR* field){
            auto* property=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),field));
            if(!property||property->GetArrayDim()!=1)throw std::runtime_error("SkillData identity field changed");
            return FStringToUtf8(property->ContainerPtrToValuePtr<FString>(object));
        };
        if(skill.PersistenceID&&text(TEXT("PersistenceID"))!=*skill.PersistenceID)throw std::runtime_error("cooked PersistenceID '"+text(TEXT("PersistenceID"))+"' does not match the declared '"+*skill.PersistenceID+"'");
        if(skill.InternalName&&text(TEXT("InternalName"))!=*skill.InternalName)throw std::runtime_error("cooked InternalName '"+text(TEXT("InternalName"))+"' does not match the declared '"+*skill.InternalName+"'");
        if(skill.MaxLevel){
            auto* maximum=CastField<FIntProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),TEXT("MaxLevel")));
            if(!maximum||maximum->GetArrayDim()!=1||!ReflectedContract::Fits(maximum,object->GetClassPrivate()->GetPropertiesSize()))throw std::runtime_error("SkillData.MaxLevel changed");
            maximum->SetPropertyValue(maximum->ContainerPtrToValuePtr<void>(object),*skill.MaxLevel);
        }
    }

    void DragonWildsDataRegistrar::CreateDeclaredNewSpells()
    {
        if(m_newSpellsCreated)return;
        m_newSpellsCreated=true;
        const auto declared=PS::SpellDefinitions::NewSpellRegistry::Get().Snapshot();
        if(declared.empty())return;
        const auto fold=[](const std::string& value){return PS::CookedPakRegistryManifest::Detail::Fold(value);};
        std::vector<std::string> rows;
        std::size_t built=0;
        for(const auto& spell:declared){
            const auto wide=PS::ToWideSafe(spell.Path);
            try{
                (void)UtilitySpellRuntime::BuildNewSpell(spell,m_createdSpells);
                rows.push_back(fold(spell.Path)+"|"+spell.PersistenceID+"|"+spell.InternalName+"|"+fold(spell.Template));
                ++built;
                if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("spells"))
                    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SPELLS][NEW] owner='{}' spell='{}' built from {} (PersistenceID {}).\n"),
                        PS::ToWideSafe(spell.Owner),wide,PS::ToWideSafe(spell.Template),PS::ToWideSafe(spell.PersistenceID));
            }catch(const std::exception& error){
                PS::RegistryEnrollment::RecordDeclaration(spell.Owner,spell.Source,"NewSpells: "+std::string(error.what()));
                PS::RegistryEnrollment::Reject("spells:"+spell.Owner+":"+spell.Path,error.what(),PS::RegistryEnrollment::IdentityKind::UtilitySpell);
                PS::Log<LogLevel::Warning>(STR("[SPELLS][NEW] owner='{}' spell='{}' was not built: {}; it is not enrolled.\n"),
                    PS::ToWideSafe(spell.Owner),wide,PS::ToWideSafe(error.what()));
            }
        }
        std::ranges::sort(rows);
        PS::NetworkIdentityState::Publish("spells:NewSpells",PS::NetworkIdentityPlan::Fingerprint(rows));
        if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("spells"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SPELLS][NEW] {} of {} JSON utility spell(s) built.\n"),built,declared.size());
    }

    void DragonWildsDataRegistrar::ApplyDeclaredUtilitySpellPatchesAndSettings()
    {
        if(m_spellPatchesApplied)return;
        m_spellPatchesApplied=true;
        const auto patches=PS::SpellDefinitions::UtilitySpellPatchRegistry::Get().Snapshot();
        std::size_t applied=0;
        for(const auto& patch:patches){
            try{
                UtilitySpellRuntime::ApplyUtilitySpellPatch(patch);
                ++applied;
            }catch(const std::exception& error){
                PS::Log<LogLevel::Warning>(STR("[SPELLS][PATCH] owner='{}' spell='{}' was not patched: {}.\n"),
                    PS::ToWideSafe(patch.Owner),PS::ToWideSafe(patch.Path),PS::ToWideSafe(error.what()));
            }
        }
        if(applied&&PS::PSConfig::Get()->IsLoaderLoggingEnabled("spells"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SPELLS][PATCH] applied {} of {} utility spell patch(es).\n"),applied,patches.size());
        UtilitySpellRuntime::ApplyUtilityMagicSettings(
            PS::SpellDefinitions::CombinationRegistry::Get().Snapshot(),
            PS::SpellDefinitions::DetectionFXRegistry::Get().Snapshot(),
            PS::SpellDefinitions::RequirementTextRegistry::Get().Snapshot());
    }

    void DragonWildsDataRegistrar::CreateNewSpellUnlockPerks()
    {
        if(m_spellUnlockPerksCreated)return;
        m_spellUnlockPerksCreated=true;
        const auto declared=PS::SpellDefinitions::NewSpellRegistry::Get().Snapshot();
        if(declared.empty())return;
        std::size_t built=0;
        for(const auto& spell:declared){
            if(spell.Unlock){
                try{
                    (void)UtilitySpellRuntime::BuildSpellUnlockPerk(spell,m_createdSkills);
                    auto& entry=m_newPerkPaths[spell.Owner];
                    if(entry.first.empty())entry.first=spell.Source;
                    entry.second.push_back(spell.Unlock->PerkPath);
                    ++built;
                }catch(const std::exception& error){
                    PS::RegistryEnrollment::RecordDeclaration(spell.Owner,spell.Source,"NewSpells unlock perk "+spell.Id+": "+error.what());
                    PS::Log<LogLevel::Warning>(STR("[SPELLS][UNLOCK] owner='{}' spell='{}' unlock perk was not built: {}.\n"),
                        PS::ToWideSafe(spell.Owner),PS::ToWideSafe(spell.Path),PS::ToWideSafe(error.what()));
                }
            }else if(!spell.OwningPerk.empty()){
                if(auto* perk=ActorHelper::ResolveObject(PS::ToWideSafe(spell.OwningPerk)))
                    (void)UtilitySpellRuntime::LinkSpellOwningPerkByPath(spell.Path,perk,m_createdSkills);
            }
        }
        if(built&&PS::PSConfig::Get()->IsLoaderLoggingEnabled("spells"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SPELLS][UNLOCK] {} auto-generated spell unlock perk(s) built.\n"),built);
    }

    void DragonWildsDataRegistrar::CreateDeclaredNewPrayersAndGods()
    {
        if(m_newPrayersCreated)return;
        m_newPrayersCreated=true;
        const auto fold=[](const std::string& value){return PS::CookedPakRegistryManifest::Detail::Fold(value);};
        const auto declaredGods=PS::PrayerDefinitions::NewGodRegistry::Get().Snapshot();
        if(!declaredGods.empty()){
            std::vector<std::string> rows;
            std::size_t built=0;
            for(const auto& god:declaredGods){
                const auto wide=PS::ToWideSafe(god.Path);
                try{
                    (void)PrayerRuntime::BuildNewGod(god,m_createdPrayers);
                    rows.push_back(fold(god.Path)+"|"+god.PersistenceID+"|"+god.InternalName+"|"+fold(god.Template));
                    ++built;
                    if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("prayers"))
                        PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PRAYERS][NEW-GOD] owner='{}' god='{}' built (PersistenceID {}).\n"),
                            PS::ToWideSafe(god.Owner),wide,PS::ToWideSafe(god.PersistenceID));
                }catch(const std::exception& error){
                    PS::RegistryEnrollment::RecordDeclaration(god.Owner,god.Source,"NewGods: "+std::string(error.what()));
                    PS::RegistryEnrollment::Reject("prayers:"+god.Owner+":"+god.Path,error.what(),PS::RegistryEnrollment::IdentityKind::God);
                    PS::Log<LogLevel::Warning>(STR("[PRAYERS][NEW-GOD] owner='{}' god='{}' was not built: {}; it is not enrolled.\n"),
                        PS::ToWideSafe(god.Owner),wide,PS::ToWideSafe(error.what()));
                }
            }
            std::ranges::sort(rows);
            PS::NetworkIdentityState::Publish("prayers:NewGods",PS::NetworkIdentityPlan::Fingerprint(rows));
            if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("prayers"))
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PRAYERS][NEW-GOD] {} of {} JSON god(s) built.\n"),built,declaredGods.size());
        }
        const auto declaredPrayers=PS::PrayerDefinitions::NewPrayerRegistry::Get().Snapshot();
        if(!declaredPrayers.empty()){
            std::vector<std::string> rows;
            std::size_t built=0;
            for(const auto& prayer:declaredPrayers){
                const auto wide=PS::ToWideSafe(prayer.Path);
                try{
                    (void)PrayerRuntime::BuildNewPrayer(prayer,m_createdPrayers);
                    rows.push_back(fold(prayer.Path)+"|"+prayer.PersistenceID+"|"+prayer.InternalName+"|"+fold(prayer.Template));
                    ++built;
                    if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("prayers"))
                        PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PRAYERS][NEW] owner='{}' prayer='{}' built (PersistenceID {}).\n"),
                            PS::ToWideSafe(prayer.Owner),wide,PS::ToWideSafe(prayer.PersistenceID));
                }catch(const std::exception& error){
                    PS::RegistryEnrollment::RecordDeclaration(prayer.Owner,prayer.Source,"NewPrayers: "+std::string(error.what()));
                    PS::RegistryEnrollment::Reject("prayers:"+prayer.Owner+":"+prayer.Path,error.what(),PS::RegistryEnrollment::IdentityKind::Prayer);
                    PS::Log<LogLevel::Warning>(STR("[PRAYERS][NEW] owner='{}' prayer='{}' was not built: {}; it is not enrolled.\n"),
                        PS::ToWideSafe(prayer.Owner),wide,PS::ToWideSafe(error.what()));
                }
            }
            std::ranges::sort(rows);
            PS::NetworkIdentityState::Publish("prayers:NewPrayers",PS::NetworkIdentityPlan::Fingerprint(rows));
            if(PS::PSConfig::Get()->IsLoaderLoggingEnabled("prayers"))
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PRAYERS][NEW] {} of {} JSON prayer(s) built.\n"),built,declaredPrayers.size());
        }
    }

    void DragonWildsDataRegistrar::ApplyDeclaredPrayerAndGodPatches()
    {
        if(m_prayerPatchesApplied)return;
        m_prayerPatchesApplied=true;
        const auto godPatches=PS::PrayerDefinitions::GodPatchRegistry::Get().Snapshot();
        std::size_t godsApplied=0;
        for(const auto& patch:godPatches){
            try{
                PrayerRuntime::ApplyGodPatch(patch);
                ++godsApplied;
            }catch(const std::exception& error){
                PS::Log<LogLevel::Warning>(STR("[PRAYERS][PATCH-GOD] owner='{}' god='{}' was not patched: {}.\n"),
                    PS::ToWideSafe(patch.Owner),PS::ToWideSafe(patch.Path),PS::ToWideSafe(error.what()));
            }
        }
        const auto prayerPatches=PS::PrayerDefinitions::PrayerPatchRegistry::Get().Snapshot();
        std::size_t prayersApplied=0;
        for(const auto& patch:prayerPatches){
            try{
                PrayerRuntime::ApplyPrayerPatch(patch);
                ++prayersApplied;
            }catch(const std::exception& error){
                PS::Log<LogLevel::Warning>(STR("[PRAYERS][PATCH] owner='{}' prayer='{}' was not patched: {}.\n"),
                    PS::ToWideSafe(patch.Owner),PS::ToWideSafe(patch.Path),PS::ToWideSafe(error.what()));
            }
        }
        if((godsApplied||prayersApplied)&&PS::PSConfig::Get()->IsLoaderLoggingEnabled("prayers"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PRAYERS][PATCH] applied {} god patch(es) and {} prayer patch(es).\n"),godsApplied,prayersApplied);
    }

    void DragonWildsDataRegistrar::CreateNewPrayerUnlockPerks()
    {
        if(m_prayerUnlockPerksCreated)return;
        m_prayerUnlockPerksCreated=true;
        const auto declared=PS::PrayerDefinitions::NewPrayerRegistry::Get().Snapshot();
        if(declared.empty())return;
        std::size_t built=0;
        for(const auto& prayer:declared){
            if(prayer.Unlock){
                try{
                    (void)PrayerRuntime::BuildPrayerUnlockPerk(prayer,m_createdSkills);
                    auto& entry=m_newPerkPaths[prayer.Owner];
                    if(entry.first.empty())entry.first=prayer.Source;
                    entry.second.push_back(prayer.Unlock->PerkPath);
                    ++built;
                }catch(const std::exception& error){
                    PS::RegistryEnrollment::RecordDeclaration(prayer.Owner,prayer.Source,"NewPrayers unlock perk "+prayer.Id+": "+error.what());
                    PS::Log<LogLevel::Warning>(STR("[PRAYERS][UNLOCK] owner='{}' prayer='{}' unlock perk was not built: {}.\n"),
                        PS::ToWideSafe(prayer.Owner),PS::ToWideSafe(prayer.Path),PS::ToWideSafe(error.what()));
                }
            }else if(!prayer.OwningPerk.empty()){
                if(auto* perk=ActorHelper::ResolveObject(PS::ToWideSafe(prayer.OwningPerk)))
                    (void)PrayerRuntime::LinkPrayerOwningPerkByPath(prayer.Path,perk,true);
            }
        }
        if(built&&PS::PSConfig::Get()->IsLoaderLoggingEnabled("prayers"))
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PRAYERS][UNLOCK] {} auto-generated prayer unlock perk(s) built.\n"),built);
    }

    void DragonWildsDataRegistrar::CreateDeclaredExtendedAssets()
    {
        if (m_extendedAssetsBuilt) return;
        m_extendedAssetsBuilt = true;
        auto built = ExtendedLoadersRuntime::BuildDeclaredDataAssets(m_createdExtendedAssets);
        for (auto& batch : built.NativeFamilyBatches)
            m_extendedFamilyBatches.emplace_back(std::move(batch.Owner), std::move(batch.Source), std::move(batch.Lane), std::move(batch.Paths));
        for (auto* o : built.NewCompostAssets) m_extendedCompostAssets.push_back(o);
        for (auto* o : built.NewWaterAssets) m_extendedWaterAssets.push_back(o);
        for (auto* o : built.NewDifficultyAssets) m_extendedDifficultyAssets.push_back(o);
        for (auto* o : built.NewAIAssets) m_extendedAIAssets.push_back(o);
        for (const auto& [loader, c] : built.Counts)
            m_extendedBuildCounts[loader] = {c.Created, c.Patched, c.Errors};
    }

    void DragonWildsDataRegistrar::SyncExtendedFarmingTreatments()
    {
        if (m_extendedCompostAssets.empty() && m_extendedWaterAssets.empty()) return;
        (void)ExtendedLoadersRuntime::SyncFarmingTreatments(m_extendedCompostAssets, m_extendedWaterAssets);
    }

    void DragonWildsDataRegistrar::InstallFarmingTreatmentWorldHooks()
    {
        if (m_extendedCompostAssets.empty() && m_extendedWaterAssets.empty()) return;
        if (m_farmingLoadMapPostId == Hook::ERROR_ID) {
            Hook::FCallbackOptions loadMapOpts{};
            loadMapOpts.OwnerModName = TEXT("RuneSchema");
            loadMapOpts.HookName = TEXT("FarmingTreatmentsLoadMapPost");
            m_farmingLoadMapPostId = Hook::RegisterLoadMapPostCallback(
                [this](Hook::TCallbackIterationData<bool>&, UEngine*, FWorldContext&, FURL, UPendingNetGame*, FString&) {
                    SyncExtendedFarmingTreatments();
                },
                loadMapOpts);
        }
        if (!m_farmingWorldReadyHook) {
            m_farmingWorldReadyHook = PS::ProcessEventDispatch::Add(
                PS::ProcessEventDispatch::Phase::Post,
                {TEXT("ClientRestart")},
                "FarmingTreatmentsWorldReady",
                [this](Hook::TCallbackIterationData<void>&, UObject*, UFunction*, void*) {
                    SyncExtendedFarmingTreatments();
                });
        }
    }

    void DragonWildsDataRegistrar::ApplyDeclaredExtendedPatches()
    {
        if (m_extendedPatchesApplied) return;
        m_extendedPatchesApplied = true;
        ExtendedLoadersRuntime::StartupArtifacts artifacts;
        artifacts.NewCompostAssets = m_extendedCompostAssets;
        artifacts.NewWaterAssets = m_extendedWaterAssets;
        artifacts.NewDifficultyAssets = m_extendedDifficultyAssets;
        artifacts.NewAIAssets = m_extendedAIAssets;
        for (const auto& [loader, c] : m_extendedBuildCounts)
            artifacts.Counts[loader] = {c[0], c[1], c[2]};
        ExtendedLoadersRuntime::ApplyDeclaredPatchesAndMerges(artifacts);
        InstallFarmingTreatmentWorldHooks();
    }

    void DragonWildsDataRegistrar::RegisterAll()
    {
        const auto& combat = PS::PSConfig::Get()->GetSettings().combatFallback;
        const bool collectPublishDetails = (m_registryCandidatePasses >= 1);
        if (!collectPublishDetails) BootstrapCombatRegistries();
        // Build JSON UtilitySpellData assets before taking the class snapshot so UtilitySpellDataSubsystem
        // discovers and enrolls them alongside vanilla and cooked mod utility spells.
        if (PS::PSConfig::Get()->IsLoaderEnabled("spells")) CreateDeclaredNewSpells();
        if (PS::PSConfig::Get()->IsLoaderEnabled("prayers")) CreateDeclaredNewPrayersAndGods();
        CreateDeclaredExtendedAssets();
        // Registration below neither loads nor creates subsystems or data
        // assets, so each class is scanned once per pass. The scope ends with
        // this pass: the confirmation pass observes the live objects again.
        BootClassSnapshot::Scope classSnapshot;

        PS::SaveCleanup::RegistrySnapshot snapshot;
        bool itemsReady = false;
        bool recipesReady = false;
        bool questsReady = false;
        bool spellsReady = false;
        bool combatSpellsReady = false;
        bool prayersReady = false;
        bool godsReady = false;
        bool equipmentEffectsReady = false;
        std::unordered_set<std::string> utilitySpellIds, combatSpellIds;
        std::size_t rangedEquipmentCollections = 0;
        std::size_t rangedQuickAttacks = 0;
        std::size_t rangedFullAttacks = 0;
        std::size_t rangedIncompleteCollections = 0;
        bool rangedEquipmentLayoutVerified = false;
        std::unordered_set<UObject*> rangedCollectionsSeen;
        std::vector<ManifestAttackCollection> rangedDiscoveredCollections;
        // Cache live UObject path strings and reflected ranged property lookups for this synchronous pass.
        std::unordered_map<UObject*, std::string> localObjectPathCache;
        if (!ActiveStartupObjectPathCache) localObjectPathCache.reserve(65536);
        auto& objectPathCache = ActiveStartupObjectPathCache ? *ActiveStartupObjectPathCache : localObjectPathCache;
        snapshot.Items.reserve(49152);
        if (collectPublishDetails) snapshot.ItemAssets.reserve(49152);
        snapshot.Recipes.reserve(32768);
        snapshot.Buildings.reserve(4096);
        snapshot.Journals.reserve(2048);
        std::unordered_map<UClass*, FObjectPropertyBase*> rangedFields;
        std::string pathScratch;
        // The settled live registries remain authoritative. PAK discovery is
        // a one-time loading aid, not a second ownership or pruning ledger.

        for (const auto& binding : m_bindings)
        {
            auto* dataClass = binding.DataClass;
            auto* subsystemClass = binding.SubsystemClass;
            const auto classPath = dataClass->GetPathName();
            const bool itemBinding = classPath == ItemDataClassPath;
            const bool combatSpellBinding = RC::StringType(binding.StatusTag) == TEXT("COMBAT-SPELL");
            RegistrationStats registrationStats{};
            const auto subsystems = BootClassSnapshot::Objects(subsystemClass);
            bool foundSubsystem = false;
            bool bindingVerified = true;
            bool foundIdentityMap = false;
            std::size_t liveSubsystems = 0;
            std::size_t bindingAdded = 0;
            std::size_t persistenceIds = 0;
            for (auto* subsystem : subsystems)
            {
                if (!subsystem || subsystem->HasAnyFlags(
                    static_cast<EObjectFlags>(
                        RF_ClassDefaultObject | RF_ArchetypeObject
                        | RF_BeginDestroyed | RF_FinishDestroyed)))
                    continue;
                foundSubsystem = true;
                ++liveSubsystems;

                // Startup is the only mutation boundary. Verify every live
                // GameInstance registry now; later world transitions consume
                // the sealed snapshot without revisiting subsystem objects.
                std::size_t added = 0;
                const auto registered = RegisterMissing(dataClass, subsystem,
                    binding.ExcludedClass, binding.StatusTag, &added,
                    itemBinding ? &registrationStats : nullptr, &objectPathCache);
                bindingAdded += added;
                bindingVerified = registered && bindingVerified;
                if (added)
                    PS::Log<LogLevel::Normal>(STR(
                        "[REGISTRY][{}][ADDED] count={} subsystem='{}' verified={}.\n"),
                        binding.StatusTag, added,
                        subsystem->GetClassPrivate()->GetName(), registered);

                auto* idMapProperty = CastField<FMapProperty>(
                    PropertyHelper::GetPropertyByName(
                        subsystem->GetClassPrivate(),
                        TEXT("PersistenceIDToDataMap")));
                if (!idMapProperty)
                {
                    bindingVerified = false;
                    continue;
                }
                foundIdentityMap = true;

                std::unordered_set<std::string>* target = nullptr;
                if (classPath == ItemDataClassPath)
                {
                    target = &snapshot.Items;
                    itemsReady = true;
                }
                else if (classPath == RecipeDataClassPath)
                {
                    target = &snapshot.Recipes;
                    recipesReady = true;
                }
                else if (classPath == QuestDataClassPath)
                {
                    target = &snapshot.Quests;
                    questsReady = true;
                }
                else if (classPath == UtilitySpellDataClassPath)
                {
                    target = &utilitySpellIds;
                    spellsReady = true;
                }
                else if (combatSpellBinding)
                {
                    target = &combatSpellIds;
                    combatSpellsReady = true;
                }
                else if (classPath == PrayerDataClassPath)
                {
                    target = &snapshot.Prayers;
                    prayersReady = true;
                }
                else if (classPath == GodDataClassPath)
                {
                    target = &snapshot.Gods;
                    godsReady = true;
                }
                else if (RC::StringType(binding.StatusTag) == TEXT("EQUIPMENT-EFFECT"))
                {
                    target = &snapshot.EquipmentEffects;
                    equipmentEffectsReady = true;
                }
                UECustom::FScriptMapHelper idMap(
                    idMapProperty,
                    idMapProperty->ContainerPtrToValuePtr<void>(subsystem));
                idMap.ForEachPair([&](void* keyPtr, void* valuePtr) {
                    auto* key = static_cast<FString*>(keyPtr);
                    std::string persistenceId;
                    if (key && key->GetCharArray().Num() > 1)
                    {
                        ++persistenceIds;
                        persistenceId = FStringToUtf8(key);
                        if (target)
                            target->insert(persistenceId);
                    }
                    if (!collectPublishDetails || !itemBinding || !valuePtr) return;
                    UObject* item = nullptr;
                    std::memcpy(&item, valuePtr, sizeof(item));
                    if (!item || !item->GetClassPrivate()) return;
                    if (!persistenceId.empty())
                        snapshot.ItemAssets.try_emplace(persistenceId, CachedObjectPath(item, &objectPathCache, pathScratch));
                    if (!combat.enabled || !combat.rangedEquipment) return;
                    auto* itemClass = item->GetClassPrivate();
                    auto [rangedEntry, rangedInserted] = rangedFields.try_emplace(itemClass, nullptr);
                    if (rangedInserted)
                        rangedEntry->second = CastField<FObjectPropertyBase>(
                            PropertyHelper::GetPropertyByName(itemClass,
                                TEXT("RangedAttackCollection")));
                    auto* rangedField = rangedEntry->second;
                    if (!rangedField) return;
                    rangedEquipmentLayoutVerified = true;
                    auto* collection = rangedField->GetObjectPropertyValue(
                        rangedField->ContainerPtrToValuePtr<void>(item));
                    if (!collection || !collection->GetClassPrivate()) return;
                    if (!rangedCollectionsSeen.insert(collection).second) return;
                    ++rangedEquipmentCollections;
                    auto* collectionData = collection;
                    if (collection->IsA<UClass>())
                        collectionData = static_cast<UClass*>(collection)
                            ->GetClassDefaultObject().Get();
                    if (!collectionData || !collectionData->GetClassPrivate())
                    {
                        ++rangedIncompleteCollections;
                        return;
                    }
                    const auto readAttack = [&](const TCHAR* propertyName) {
                        auto* field = CastField<FObjectPropertyBase>(
                            PropertyHelper::GetPropertyByName(
                                collectionData->GetClassPrivate(), propertyName));
                        return field ? field->GetObjectPropertyValue(
                            field->ContainerPtrToValuePtr<void>(collectionData)) : nullptr;
                    };
                    auto* quickObject = readAttack(TEXT("QuickAttackData"));
                    auto* fullObject = readAttack(TEXT("FullAttackData"));
                    auto* quickClass = quickObject && quickObject->IsA<UClass>()
                        ? static_cast<UClass*>(quickObject) : nullptr;
                    auto* fullClass = fullObject && fullObject->IsA<UClass>()
                        ? static_cast<UClass*>(fullObject) : nullptr;
                    const bool hasQuick = quickClass != nullptr;
                    const bool hasFull = fullClass != nullptr;
                    rangedQuickAttacks += hasQuick ? 1 : 0;
                    rangedFullAttacks += hasFull ? 1 : 0;
                    rangedIncompleteCollections += hasQuick && hasFull ? 0 : 1;
                    if (!hasQuick || !hasFull) return;
                    ManifestAttackCollection discovered;
                    discovered.Owner = CachedObjectPath(collection, &objectPathCache, pathScratch);
                    discovered.Source = CachedObjectPath(item, &objectPathCache, pathScratch);
                    discovered.Lane = "RangedEquipmentCollection";
                    discovered.Classes.push_back(quickClass);
                    if (fullClass != quickClass)
                        discovered.Classes.push_back(fullClass);
                    rangedDiscoveredCollections.push_back(std::move(discovered));
                });
            }
            const bool cleanBinding=foundSubsystem&&foundIdentityMap&&bindingVerified;
            if(classPath==ItemDataClassPath)itemsReady=itemsReady&&cleanBinding;
            if(classPath==RecipeDataClassPath)recipesReady=recipesReady&&cleanBinding;
            if(classPath==QuestDataClassPath)questsReady=questsReady&&cleanBinding;
            if(classPath==UtilitySpellDataClassPath)spellsReady=spellsReady&&cleanBinding;
            if(combatSpellBinding)combatSpellsReady = combatSpellsReady && cleanBinding;
            if(classPath==PrayerDataClassPath)prayersReady=prayersReady&&cleanBinding;
            if(classPath==GodDataClassPath)godsReady=godsReady&&cleanBinding;
            if(RC::StringType(binding.StatusTag)==TEXT("EQUIPMENT-EFFECT"))equipmentEffectsReady=equipmentEffectsReady&&cleanBinding;
            if (!foundSubsystem && binding.CleanupAuthority)
            {
                const auto statusKey = RC::to_string(
                    RC::StringType(binding.StatusTag));
                if (!m_registryWaitingReported.contains(statusKey))
                {
                    m_registryWaitingReported.insert(statusKey);
                    PS::Log<LogLevel::Warning>(STR(
                        "[REGISTRY][{}][WAITING] subsystem='{}' is not live; registration and pruning authority remain disabled.\n"),
                        binding.StatusTag, subsystemClass->GetName());
                }
            }
            else if (!foundSubsystem)
            {
                const auto statusKey = RC::to_string(
                    RC::StringType(binding.StatusTag));
                if (!m_registryWaitingReported.contains(statusKey))
                {
                    m_registryWaitingReported.insert(statusKey);
                    PS::Log<LogLevel::Normal>(STR(
                        "[REGISTRY][{}][WAITING] subsystem='{}' is not live yet; registration will retry.\n"),
                        binding.StatusTag, subsystemClass->GetName());
                }
            }
            else
            {
                const auto statusKey = RC::to_string(
                    RC::StringType(binding.StatusTag));
                if (!m_registryStatusReported.contains(statusKey))
                {
                    m_registryStatusReported.insert(statusKey);
                    PS::Log<LogLevel::Normal>(STR(
                        "[REGISTRY][{}][SUMMARY] live_subsystems={} persistence_ids={} added={} verified={}.\n"),
                        binding.StatusTag, liveSubsystems, persistenceIds,
                        bindingAdded, bindingVerified && foundIdentityMap);
                    if (itemBinding)
                        PS::Log<LogLevel::Normal>(STR(
                            "[REGISTRY][ITEM][PROVENANCE] cooked_or_pak_existing={} runeschema_existing={} cooked_or_pak_added={} runeschema_added={} rejected={} unresolved_runeschema={} verified={}.\n"),
                            registrationStats.ExistingCookedOrPak,
                            registrationStats.ExistingRuneSchema,
                            registrationStats.AddedCookedOrPak,
                            registrationStats.AddedRuneSchema,
                            registrationStats.Rejected,
                            registrationStats.UnresolvedRuneSchema,
                            registrationStats.Rejected == 0
                                && registrationStats.UnresolvedRuneSchema == 0);
                }
            }
        }

        if (PS::PSConfig::Get()->IsLoaderEnabled("spells")) ApplyDeclaredUtilitySpellPatchesAndSettings();
        if (PS::PSConfig::Get()->IsLoaderEnabled("prayers")) ApplyDeclaredPrayerAndGodPatches();
        ApplyDeclaredExtendedPatches();
        // Enroll dependent cooked families only after the established item/recipe/spell/prayer passes.
        if (RegisterDeclaredNativeFamilies())
            BootClassSnapshot::Invalidate();
        snapshot.ItemsComplete=itemsReady;snapshot.RecipesComplete=recipesReady;
        snapshot.QuestsComplete = questsReady && !snapshot.Quests.empty();
        snapshot.PrayersComplete = prayersReady && !snapshot.Prayers.empty();
        snapshot.GodsComplete = godsReady && !snapshot.Gods.empty();
        snapshot.EquipmentEffectsComplete = equipmentEffectsReady && !snapshot.EquipmentEffects.empty();
        snapshot.SetSpellRegistries(std::move(utilitySpellIds), std::move(combatSpellIds), spellsReady, combatSpellsReady);
        snapshot.QuestCompletedState=QuestRegistry::NativeRegistry::CompletedState();
        if (auto* journalClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, JournalSubsystemClassPath, false))
        {
            const auto journalSubsystems = BootClassSnapshot::Objects(journalClass);
            for (auto* journalSubsystem : journalSubsystems)
            {
                if (!journalSubsystem || journalSubsystem->HasAnyFlags(
                    static_cast<EObjectFlags>(
                        RF_ClassDefaultObject | RF_ArchetypeObject
                        | RF_BeginDestroyed | RF_FinishDestroyed)))
                    continue;
                if (auto* journalMapProperty = CastField<FMapProperty>(
                        PropertyHelper::GetPropertyByName(
                            journalSubsystem->GetClassPrivate(),
                            TEXT("PersistenceIDToDataMap"))))
                {
                    UECustom::FScriptMapHelper journalMap(
                        journalMapProperty,
                        journalMapProperty->ContainerPtrToValuePtr<void>(
                            journalSubsystem));
                    journalMap.ForEachPair([&](void* keyPtr, void* valuePtr) {
                        auto* key = static_cast<FString*>(keyPtr);
                        if (key && key->GetCharArray().Num() > 1)
                            snapshot.Journals.insert(FStringToUtf8(key));
                    });
                    snapshot.JournalsComplete = !snapshot.Journals.empty();
                }
            }
        }
        const bool collectModdedAttribution = (m_registryCandidatePasses == 1);
        std::vector<PS::SaveCleanupAttribution::CatalogEntry> liveModdedAttribution;
        // Saved skills are keyed by PersistenceID. Read the live SkillSubsystem after skill enrollment above.
        if(auto* skillClass=ActorHelper::ResolveClass(PS::ToWideSafe(PS::NativeDataFamilies::Skills.Subsystem))){
            const auto skillSubsystems=BootClassSnapshot::Objects(skillClass);
            for(auto* skillSubsystem:skillSubsystems){
                if(!skillSubsystem||skillSubsystem->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))continue;
                auto* skillMap=CastField<FMapProperty>(PropertyHelper::GetPropertyByName(skillSubsystem->GetClassPrivate(),TEXT("PersistenceIDToDataMap")));
                if(!skillMap||!CastField<FStrProperty>(skillMap->GetKeyProp()))continue;
                auto* skillValObj=CastField<FObjectPropertyBase>(skillMap->GetValueProp());
                UECustom::FScriptMapHelper view(skillMap,skillMap->ContainerPtrToValuePtr<void>(skillSubsystem));
                view.ForEachPair([&](void* keyPtr,void* valPtr){
                    auto* key=static_cast<FString*>(keyPtr);
                    if(!key||key->GetCharArray().Num()<=1)return;
                    const auto id=FStringToUtf8(key);
                    snapshot.Skills.insert(id);
                    if(collectModdedAttribution&&skillValObj&&valPtr&&skillValObj->GetElementSize()==sizeof(UObject*)){
                        if(auto* obj=*static_cast<UObject**>(valPtr);obj&&!obj->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed|RF_FinishDestroyed))){
                            const auto& assetPath=CachedObjectPath(obj,&objectPathCache,pathScratch);
                            auto mod=PS::SaveCleanupAttribution::InferModFromPathOrId(assetPath);
                            if(mod.empty())mod=PS::SaveCleanupAttribution::InferModFromPathOrId(id);
                            if(!mod.empty())liveModdedAttribution.push_back({id,mod,PS::SaveCleanupAttribution::HumanizeAssetLeaf(assetPath),"Skill",assetPath});
                        }
                    }
                });
                snapshot.SkillsComplete=!snapshot.Skills.empty();
            }
        }
        // Building piece PersistenceIDs for character unlock cleanup and kept-progress preservation.
        // Require the full native baseline (>= MinimumNativeBuildingsForCleanup) from
        // BuildingPieceSubsystem before certifying, and union in DA_BuildPieceCatalogue_Default.
        std::size_t subsystemBuildings = 0;
        if (auto* buildingClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, TEXT("/Script/Dominion.BuildingPieceSubsystem"), false)) {
            const auto buildingSubsystems = BootClassSnapshot::Objects(buildingClass);
            for (auto* buildingSubsystem : buildingSubsystems) {
                if (!buildingSubsystem || buildingSubsystem->HasAnyFlags(static_cast<EObjectFlags>(
                        RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                    continue;
                auto* buildingMap = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
                    buildingSubsystem->GetClassPrivate(), TEXT("PersistenceIDToDataMap")));
                if (!buildingMap) continue;
                auto* keyProp = buildingMap->GetKeyProp();
                auto* valObjProp = CastField<FObjectPropertyBase>(buildingMap->GetValueProp());
                UECustom::FScriptMapHelper view(buildingMap, buildingMap->ContainerPtrToValuePtr<void>(buildingSubsystem));
                const auto recordBuildingObj = [&](const std::string& pid, void* valPtr) {
                    if (snapshot.Buildings.insert(pid).second) ++subsystemBuildings;
                    if (collectModdedAttribution && valObjProp && valPtr && valObjProp->GetElementSize() == sizeof(UObject*)) {
                        if (auto* obj = *static_cast<UObject**>(valPtr); obj && !obj->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed | RF_FinishDestroyed))) {
                            const auto& assetPath = CachedObjectPath(obj, &objectPathCache, pathScratch);
                            auto mod = PS::SaveCleanupAttribution::InferModFromPathOrId(assetPath);
                            if (!mod.empty()) liveModdedAttribution.push_back({pid, mod, PS::SaveCleanupAttribution::HumanizeAssetLeaf(assetPath), "Building", assetPath});
                        }
                    }
                };
                if (CastField<FStrProperty>(keyProp)) {
                    view.ForEachPair([&](void* keyPtr, void* valPtr) {
                        auto* key = static_cast<FString*>(keyPtr);
                        if (key && key->GetCharArray().Num() > 1)
                            recordBuildingObj(FStringToUtf8(key), valPtr);
                    });
                } else if (auto* nameProp = CastField<FNameProperty>(keyProp)) {
                    view.ForEachPair([&](void* keyPtr, void* valPtr) {
                        const auto val = nameProp->GetPropertyValue(keyPtr);
                        if (val != FName(NAME_None))
                            recordBuildingObj(RC::to_string(val.ToString()), valPtr);
                    });
                }
            }
        }
        CollectBuildCataloguePersistenceIds(snapshot.Buildings);
        snapshot.BuildingsComplete = subsystemBuildings >= MinimumNativeBuildingsForCleanup
            && snapshot.Buildings.size() >= MinimumNativeBuildingsForCleanup;
        // Registered MountDataAsset primary asset IDs ("MountDataAsset:<AssetName>") for character mount cleanup & RSSaves kept-progress restoration.
        try {
            // Fail closed: without settings, or before the mounts loader finished, mod mounts and their generated
            // unlocker items may be missing from this view, so neither may be pruned.
            const bool mountsLoaderEnabled = PS::PSConfig::Get() && PS::PSConfig::Get()->IsLoaderEnabled("mounts");
            const bool mountsFinished = mountsLoaderEnabled && PS::MountDefinitions::DeclarationsFinalized.load();
            snapshot.Mounts = MountRuntime::QueryRegisteredMountPrimaryAssetIds();
            snapshot.MountsComplete = mountsFinished && snapshot.Mounts.size() >= 5;
            // If the user explicitly disabled [loaders] mounts and no mount declarations exist, do not block unrelated item cleanup.
            const bool anyDeclaredMounts = !PS::MountDefinitions::NewMountRegistry::Get().Snapshot().empty()
                || !PS::MountDefinitions::CookedMountRegistry::Get().Snapshot().empty();
            snapshot.MountUnlockersKnown = mountsLoaderEnabled
                ? (mountsFinished && PS::RegistryEnrollment::Healthy(PS::RegistryEnrollment::IdentityKind::Mount))
                : !anyDeclaredMounts;
            if (collectModdedAttribution) {
                for (const auto& nm : PS::MountDefinitions::NewMountRegistry::Get().Snapshot()) {
                    if (!nm.Owner.empty()) {
                        const std::string rName = nm.Config.Name ? *nm.Config.Name : PS::SaveCleanupAttribution::HumanizeAssetLeaf(nm.Path);
                        liveModdedAttribution.push_back({nm.PrimaryAssetId, nm.Owner, rName, "Mount", nm.Path});
                        if (nm.Config.UnlockerItem && nm.Config.UnlockerItem->BuildGenerated && !nm.Config.UnlockerItem->PersistenceID.empty()) {
                            liveModdedAttribution.push_back({nm.Config.UnlockerItem->PersistenceID, nm.Owner, nm.Config.UnlockerItem->Name, "Item", nm.Config.UnlockerItem->GeneratedPath});
                        }
                    }
                }
                for (const auto& cm : PS::MountDefinitions::CookedMountRegistry::Get().Snapshot()) {
                    if (!cm.Owner.empty()) {
                        const std::string rName = cm.Config.Name ? *cm.Config.Name : PS::SaveCleanupAttribution::HumanizeAssetLeaf(cm.Path);
                        liveModdedAttribution.push_back({cm.PrimaryAssetId, cm.Owner, rName, "Mount", cm.Path});
                        if (cm.Config.UnlockerItem && cm.Config.UnlockerItem->BuildGenerated && !cm.Config.UnlockerItem->PersistenceID.empty()) {
                            liveModdedAttribution.push_back({cm.Config.UnlockerItem->PersistenceID, cm.Owner, cm.Config.UnlockerItem->Name, "Item", cm.Config.UnlockerItem->GeneratedPath});
                        }
                    }
                }
            }
        } catch (...) {
            snapshot.MountsComplete = false;
            snapshot.MountUnlockersKnown = false;
        }
        if (snapshot.AnyCleanable())
        {
            // Never prune from the first apparently complete view. A second
            // identical capture must prove that late native and mod
            // registration has settled. Any change immediately withdraws the
            // prior snapshot, making character preflight a strict no-op.
            const auto fingerprint = RegistryFingerprint(snapshot);
            if (fingerprint != m_registryCandidateFingerprint)
            {
                m_registryCandidateFingerprint = fingerprint;
                m_registryCandidatePasses = 1;
                PS::SaveCleanup::PublishRegistry({});
                return;
            }
            const bool firstSettleForFingerprint = (m_registryCandidatePasses < 2);
            if (m_registryCandidatePasses < 2)
                ++m_registryCandidatePasses;
            if (firstSettleForFingerprint) {
                try {
                    for (const auto& [kindAndId, b] : snapshot.Bindings) {
                        const auto colon = kindAndId.find(':');
                        const std::string kind = (colon == std::string::npos) ? "Record" : kindAndId.substr(0, colon);
                        const std::string id = (colon == std::string::npos) ? kindAndId : kindAndId.substr(colon + 1);
                        if (id.empty()) continue;
                        std::string mod = PS::SaveCleanupAttribution::InferModFromPathOrId(b.Asset);
                        if (mod.empty() && PS::SaveCleanupAttribution::ValidModToken(b.Owner)
                            && !PS::SaveCleanupAttribution::IsStockMountOrNamespace(b.Owner)
                            && PS::SaveCleanupAttribution::LowerAscii(b.Owner) != "vanilla"
                            && PS::SaveCleanupAttribution::LowerAscii(b.Owner) != "native"
                            && PS::SaveCleanupAttribution::LowerAscii(b.Owner) != "cooked") {
                            mod = b.Owner;
                        }
                        if (!mod.empty()) {
                            liveModdedAttribution.push_back({id, mod, PS::SaveCleanupAttribution::HumanizeAssetLeaf(b.Asset), kind, b.Asset});
                        }
                    }
                    if (!liveModdedAttribution.empty() && !PS::Storefront::IsDedicatedServer()) {
                        if (m_attributionSaveTask.valid()) {
                            try { m_attributionSaveTask.wait(); } catch (...) {}
                        }
                        m_attributionSaveTask = std::async(std::launch::async,
                            [entries = std::move(liveModdedAttribution)]() mutable {
                                try { PS::SaveCleanupAttribution::SaveMergedCatalogEntries(entries); } catch (...) {}
                            });
                    }
                } catch (...) {}
            }
            const auto fallbackReadiness = snapshot.AnyCleanable() ? std::string{} : snapshot.ReadinessReport();
            PS::SaveCleanup::PublishRegistry(std::move(snapshot));
            m_registeredRangedCollections = std::move(rangedDiscoveredCollections);
            // Registration is process-scoped.  Install complete ranged pairs on
            // the component default before a gameplay pawn is constructed;
            // subsequent world callbacks only validate inherited state.
            BootstrapCombatRegistries();
            if (!m_rangedEquipmentReported && rangedEquipmentLayoutVerified)
            {
                m_rangedEquipmentReported = true;
                PS::Log<LogLevel::Normal>(STR(
                    "[COMBAT-REGISTRY][RANGED-EQUIPMENT][READY] unique_collections={} quick_attacks={} full_attacks={} incomplete_collections={}; authority=ItemData->HeldEquipmentData.RangedAttackCollection; only complete quick/full PlayerAttackData pairs may attach to the process-scoped component default.\n"),
                    rangedEquipmentCollections, rangedQuickAttacks,
                    rangedFullAttacks, rangedIncompleteCollections);
            }
            if (!m_registrySummaryReported)
            {
                m_registrySummaryReported = true;
                const auto published=PS::SaveCleanup::ReadRegistry();
                if(published&&published->AnyCleanable())PS::Log<LogLevel::Normal>(STR(
                    "[REGISTRY][PERSISTENCE-PRUNER][READY] base game and loaded paks: items={}, recipes={}, quests={}, journal={}, skills={}, spells={}, prayers={}, gods={}. Each section uses its own certification; unavailable sections do not block other cleanup.\n"),
                    published->Items.size(), published->Recipes.size(),
                    published->Quests.size(), published->Journals.size(), published->Skills.size(), published->Spells.size(), published->Prayers.size(), published->Gods.size());
                else PS::Log<LogLevel::Warning>(STR("[REGISTRY][PERSISTENCE-PRUNER][DEFERRED] Registry enrollment is not certified ({}); automatic character pruning remains disabled. Non-blocking: native loading continues; individually verified content remains eligible for its own runtime checks.\n"),
                    PS::ToWideSafe(fallbackReadiness));
            }
        }
        else
        {
            // Never leave a previous world's registry available to Safe Clean
            // when the current world could not prove complete item/recipe maps
            // and successful primary + network registration for loaded assets.
            m_registryCandidateFingerprint.clear();
            m_registryCandidatePasses = 0;
            PS::SaveCleanup::PublishRegistry({});
        }
    }

    void DragonWildsDataRegistrar::BootstrapCombatRegistries(UWorld* world)
    {
        const auto& combat = PS::PSConfig::Get()->GetSettings().combatFallback;
        if (!combat.enabled)
            return;
        static constexpr const TCHAR* MeleeComponentClassPath =
            TEXT("/Script/Dominion.PlayerMeleeAttackComponent");
        static constexpr const TCHAR* RangedComponentClassPath =
            TEXT("/Script/Dominion.PlayerRangedAttackComponent");

        const bool allowInitialWorldFallback = world
            && combat.initialWorldMutation && m_initialCombatFallbackAttempted;
        if (allowInitialWorldFallback)
            PS::Log<LogLevel::Normal>(STR(
                "[COMBAT-REGISTRY][INITIAL-WORLD-FALLBACK][ATTEMPT] Applying the settled startup registration to pre-existing combat components once.\n"));
        static constexpr std::array<const TCHAR*, 16> AdditionalWeaponAttackClassPaths{{
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_Attack1.BP_Player_Spear_Attack1_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_Attack2.BP_Player_Spear_Attack2_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_Attack2_ShortComboEnd.BP_Player_Spear_Attack2_ShortComboEnd_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_Attack3.BP_Player_Spear_Attack3_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_Attack4.BP_Player_Spear_Attack4_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_SpecialAction.BP_Player_Spear_SpecialAction_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_SprintAttack.BP_Player_Spear_SprintAttack_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Spear/BP_Player_Spear_VisceralAttack.BP_Player_Spear_VisceralAttack_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_Attack1.BP_Player_Hoplite_Attack1_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_Attack2.BP_Player_Hoplite_Attack2_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_Attack2_ShortComboEnd.BP_Player_Hoplite_Attack2_ShortComboEnd_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_Attack3.BP_Player_Hoplite_Attack3_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_Attack4.BP_Player_Hoplite_Attack4_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_SpecialAction.BP_Player_Hoplite_SpecialAction_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_SprintAttack.BP_Player_Hoplite_SprintAttack_C"),
            TEXT("/Game/Mods/AdditionalWeapons/Gameplay/Attacks/Hoplite/BP_Player_Hoplite_VisceralAttack.BP_Player_Hoplite_VisceralAttack_C"),
        }};
        const auto resolveAttackCollection = [&](const auto& paths,
            std::vector<UClass*>& classes, std::vector<UClass*>& retainedRoots,
            bool& incompleteReported, const TCHAR* owner) {
            if (!classes.empty()) return true;
            std::vector<UClass*> resolved;
            std::vector<UClass*> ownedRoots;
            resolved.reserve(paths.size());
            ownedRoots.reserve(paths.size());
            for (const auto* path : paths)
            {
                auto* attack = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                    nullptr, nullptr, path, false);
                if (!attack)
                    attack = UECustom::UKismetSystemLibrary::LoadClassAsset_Blocking(
                        UECustom::TSoftClassPtr<UObject>(
                            UECustom::FSoftObjectPath(RC::StringType(path))));
                if (!attack)
                {
                    for (auto* owned : ownedRoots)
                        if (owned && owned->IsRootSet()) owned->ClearRootSet();
                    // The first class missing means the optional PAK is not
                    // mounted. A partially present package is unsafe because
                    // attack replication uses collection indices.
                    if (!resolved.empty() && !incompleteReported)
                    {
                        PS::Log<LogLevel::Warning>(STR(
                            "[{}] Bootstrap deferred: only {}/{} ordered attack classes resolved; no component was modified.\n"),
                            owner, resolved.size(), paths.size());
                        incompleteReported = true;
                    }
                    return false;
                }
                // These class assets are retained across menu -> world
                // transitions. A native vector is invisible to Unreal GC;
                // without an owned root the cached pointer can become stale
                // after the first world's component releases its reference.
                if (!attack->IsRootSet())
                {
                    attack->SetRootSet();
                    ownedRoots.push_back(attack);
                }
                resolved.push_back(attack);
            }
            classes = std::move(resolved);
            retainedRoots = std::move(ownedRoots);
            return true;
        };

        const bool additionalWeaponsReady = combat.additionalWeapons
            && resolveAttackCollection(
                AdditionalWeaponAttackClassPaths, m_additionalWeaponAttackClasses,
                m_ownedAdditionalWeaponAttackRoots,
                m_additionalWeaponsIncompleteReported,
                TEXT("AdditionalWeapons"));
        const auto resolveManifestCollection = [&](ManifestAttackCollection& collection) {
            if (!collection.Classes.empty()) return true;
            std::vector<UClass*> resolved;
            std::vector<UClass*> roots;
            for (const auto& path : collection.Paths)
            {
                const auto widePath = PS::ToWideSafe(path.c_str());
                auto* attack = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                    nullptr, nullptr, widePath.c_str(), false);
                if (!attack)
                    attack = UECustom::UKismetSystemLibrary::LoadClassAsset_Blocking(
                        UECustom::TSoftClassPtr<UObject>(
                            UECustom::FSoftObjectPath(widePath)));
                if (!attack)
                {
                    for (auto* owned : roots)
                        if (owned && owned->IsRootSet()) owned->ClearRootSet();
                    if (!collection.IncompleteReported)
                    {
                        PS::Log<LogLevel::Error>(STR(
                            "[PAK-REGISTRY][REJECTED] owner='{}' lane='{}' resolved={}/{} missing='{}'; no component was modified.\n"),
                            PS::ToWideSafe(collection.Owner.c_str()),
                            PS::ToWideSafe(collection.Lane.c_str()), resolved.size(),
                            collection.Paths.size(), widePath);
                        collection.IncompleteReported = true;
                    }
                    return false;
                }
                if (!attack->IsRootSet())
                {
                    attack->SetRootSet();
                    roots.push_back(attack);
                }
                resolved.push_back(attack);
            }
            collection.Classes = std::move(resolved);
            collection.OwnedRoots = std::move(roots);
            return true;
        };
        bool anyMeleeManifestReady = false;
        if (combat.manifestMelee)
            for (auto& collection : m_manifestMeleeCollections)
                anyMeleeManifestReady = resolveManifestCollection(collection)
                    || anyMeleeManifestReady;
        if (combat.rangedEquipment)
            for (auto& collection : m_manifestRangedCollections)
        {
            if (collection.IncompleteReported) continue;
            PS::Log<LogLevel::Warning>(STR(
                "[PAK-REGISTRY][RANGED-EQUIPMENT][DEFERRED] owner='{}' lane='{}' entries={}; player ranged combat is item-owned, so no live component was modified. Register the HeldEquipmentData item and keep its RangedAttackCollection reference intact.\n"),
                PS::ToWideSafe(collection.Owner.c_str()),
                PS::ToWideSafe(collection.Lane.c_str()),
                collection.Paths.size());
            collection.IncompleteReported = true;
        }
        if (!additionalWeaponsReady && !anyMeleeManifestReady
            && m_registeredRangedCollections.empty())
            return;

        const auto attachLane = [&](const TCHAR* componentClassPath,
            const TCHAR* laneTag, const TCHAR* componentLabel,
            const TCHAR* builtInOwner, bool builtInReady,
            const std::vector<UClass*>& builtInClasses,
            bool& builtInReadyReported, bool& builtInConflictReported,
            std::vector<ManifestAttackCollection>& collections) {
            auto* componentClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, componentClassPath, false);
            if (!componentClass) return;

            const bool defaultTemplate = world == nullptr;
            const bool allowMutation = defaultTemplate
                || allowInitialWorldFallback;
            TArray<UObject*> components;
            if (defaultTemplate)
            {
                if (auto* componentDefault = componentClass->GetClassDefaultObject().Get())
                    components.Add(componentDefault);
            }
            else
            {
                UECustom::UObjectGlobals::GetObjectsOfClass(
                    componentClass, components, true);
            }
            std::size_t builtInChangedComponents = 0;
            std::size_t builtInAddedClasses = 0;
            for (auto* component : components)
            {
                if (!component || component->HasAnyFlags(static_cast<EObjectFlags>(
                        RF_BeginDestroyed | RF_FinishDestroyed)))
                    continue;
                if (!defaultTemplate
                    && (component->HasAnyFlags(static_cast<EObjectFlags>(
                            RF_ClassDefaultObject | RF_ArchetypeObject))
                        || component->GetWorld() != world))
                    continue;
                auto* property = CastField<FArrayProperty>(
                    PropertyHelper::GetPropertyByName(component->GetClassPrivate(),
                        TEXT("AttackDataCollection")));
                auto* classProperty = property
                    ? CastField<FClassProperty>(property->GetInner()) : nullptr;
                if (!property || !classProperty
                    || property->GetInner()->GetElementSize() != sizeof(UClass*))
                    continue;
                auto* expectedAttackClass = classProperty->GetMetaClass().Get();
                if (!expectedAttackClass) continue;
                auto* array = property->ContainerPtrToValuePtr<FScriptArray>(component);
                if (!array || array->Num() < 0) continue;
                UECustom::FScriptArrayHelper helper(array, property);
                struct AppendResult {
                    std::size_t Added = 0;
                    bool Conflict = false;
                    bool Missing = false;
                };
                const auto appendCollection = [&](const std::vector<UClass*>& classes) {
                    AppendResult result;
                    for (auto* declared : classes)
                    {
                        if (!declared
                            || !declared->IsChildOf(expectedAttackClass))
                        {
                            result.Conflict = true;
                            return result;
                        }
                    }
                    std::vector<std::size_t> positions;
                    std::size_t index = 0;
                    helper.ForEachElement([&](void* value) {
                        UClass* existing = nullptr;
                        std::memcpy(&existing, value, sizeof(existing));
                        if (std::ranges::find(classes, existing) != classes.end())
                            positions.push_back(index);
                        ++index;
                    });
                    if (!positions.empty())
                    {
                        if (positions.size() != classes.size()) result.Conflict = true;
                        else
                        {
                            std::size_t prior = 0;
                            bool first = true;
                            for (auto* declared : classes)
                            {
                                std::size_t found = 0;
                                bool present = false;
                                std::size_t scanIndex = 0;
                                helper.ForEachElement([&](void* value) {
                                    UClass* existing = nullptr;
                                    std::memcpy(&existing, value, sizeof(existing));
                                    if (!present && existing == declared)
                                    {
                                        found = scanIndex;
                                        present = true;
                                    }
                                    ++scanIndex;
                                });
                                if (!present || (!first && found <= prior))
                                {
                                    result.Conflict = true;
                                    break;
                                }
                                prior = found;
                                first = false;
                            }
                        }
                        return result;
                    }
                    if (!allowMutation)
                    {
                        result.Missing = true;
                        return result;
                    }
                    for (auto* attack : classes)
                    {
                        UECustom::FManagedValue value;
                        helper.InitializeValue(value);
                        std::memcpy(value.GetData(), &attack, sizeof(attack));
                        helper.Add(value);
                        ++result.Added;
                    }
                    return result;
                };

                const auto builtInResult = builtInReady
                    ? appendCollection(builtInClasses) : AppendResult{};
                if (builtInResult.Added)
                {
                    ++builtInChangedComponents;
                    builtInAddedClasses += builtInResult.Added;
                }
                if (builtInResult.Conflict && !builtInConflictReported)
                {
                    PS::Log<LogLevel::Error>(STR(
                        "[COMBAT-REGISTRY][{}][CONFLICT] {} is partially present or out of order; live collection was not modified.\n"),
                        laneTag, builtInOwner);
                    builtInConflictReported = true;
                }
                if (builtInResult.Missing && !builtInConflictReported)
                {
                    PS::Log<LogLevel::Warning>(STR(
                        "[COMBAT-REGISTRY][{}][MISSING] {} was not inherited by this world's {} component; runtime mutation is intentionally disabled.\n"),
                        laneTag, builtInOwner, componentLabel);
                    builtInConflictReported = true;
                }
                for (auto& collection : collections)
                {
                    if (collection.Classes.empty()) continue;
                    const auto* collectionTag = collection.Lane
                        == "RangedEquipmentCollection"
                        ? TEXT("COMBAT-REGISTRY") : TEXT("PAK-REGISTRY");
                    const auto result = appendCollection(collection.Classes);
                    if (result.Conflict)
                    {
                        if (!collection.ConflictReported)
                        {
                            PS::Log<LogLevel::Error>(STR(
                                "[{}][{}][CONFLICT] owner='{}': declared collection is partially present or out of order; live collection was not modified.\n"),
                                collectionTag, laneTag,
                                PS::ToWideSafe(collection.Owner.c_str()));
                            collection.ConflictReported = true;
                        }
                        continue;
                    }
                    if (result.Missing)
                    {
                        if (!collection.ConflictReported)
                        {
                            PS::Log<LogLevel::Warning>(STR(
                                "[{}][{}][MISSING] owner='{}': collection was not inherited by this world's {} component; runtime mutation is intentionally disabled.\n"),
                                collectionTag, laneTag,
                                PS::ToWideSafe(collection.Owner.c_str()),
                                componentLabel);
                            collection.ConflictReported = true;
                        }
                        continue;
                    }
                    if (result.Added || !collection.ReadyReported)
                    {
                        PS::Log<LogLevel::Normal>(STR(
                            "[{}][{}][{}] owner='{}' ordered_classes={} appended={}; component default is authoritative.\n"),
                            collectionTag, laneTag,
                            result.Added ? TEXT("ADDED") : TEXT("READY"),
                            PS::ToWideSafe(collection.Owner.c_str()),
                            collection.Classes.size(), result.Added);
                        collection.ReadyReported = true;
                    }
                }
            }

            if (builtInReady
                && (builtInAddedClasses || !builtInReadyReported))
            {
                PS::Log<LogLevel::Normal>(STR(
                    "[COMBAT-REGISTRY][{}][{}] {}: {} ordered attack classes; updated {} {} {} target(s), appended {} class reference(s).\n"),
                    laneTag, builtInAddedClasses ? TEXT("ADDED") : TEXT("READY"),
                    builtInOwner, builtInClasses.size(), builtInChangedComponents,
                    defaultTemplate ? TEXT("default") : TEXT("initial-world live"),
                    componentLabel, builtInAddedClasses);
                builtInReadyReported = true;
            }
        };

        if (combat.additionalWeapons || combat.manifestMelee)
            attachLane(MeleeComponentClassPath, TEXT("MELEE-ATTACK"), TEXT("melee"),
                TEXT("AdditionalWeapons"), additionalWeaponsReady,
                m_additionalWeaponAttackClasses, m_additionalWeaponsReadyReported,
                m_additionalWeaponsIncompleteReported, m_manifestMeleeCollections);
        static const std::vector<UClass*> NoBuiltInRangedClasses;
        if (combat.rangedEquipment)
            attachLane(RangedComponentClassPath, TEXT("RANGED-EQUIPMENT"),
                TEXT("ranged"), TEXT("Item-owned ranged equipment"), false,
                NoBuiltInRangedClasses, m_rangedEquipmentReported,
                m_rangedEquipmentConflictReported, m_registeredRangedCollections);
    }

    bool DragonWildsDataRegistrar::RegisterMissing(UClass* dataClass,
        UObject* subsystem, UClass* excludedClass, const TCHAR* statusTag,
        std::size_t* addedCount, RegistrationStats* stats,
        std::unordered_map<UObject*, std::string>* objectPathCache)
    {
        if (addedCount) *addedCount = 0;
        auto* idMapProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subsystem->GetClassPrivate(), TEXT("PersistenceIDToDataMap")));
        if (!idMapProperty)
        {
            PS::Log<LogLevel::Warning>(STR("PersistenceIDToDataMap was not found on {}.\n"), subsystem->GetClassPrivate()->GetName());
            return false;
        }

        bool complete = true;

        // Reuse reflected fields within this synchronous registration pass.
        std::unordered_map<UClass*, FStrProperty*> identityFields;
        const auto identityField = [&](UClass* type) -> FStrProperty* {
            if (!type) return nullptr;
            auto [entry, inserted] = identityFields.try_emplace(type, nullptr);
            if (inserted)
                entry->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(
                    type, TEXT("PersistenceID")));
            return entry->second;
        };
        std::unordered_map<UClass*, FStrProperty*> internalNameFields;
        const auto internalNameField = [&](UClass* type) -> FStrProperty* {
            if (!type) return nullptr;
            auto [entry, inserted] = internalNameFields.try_emplace(type, nullptr);
            if (inserted)
                entry->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(
                    type, TEXT("InternalName")));
            return entry->second;
        };
        const bool readOnlyFastPath = !m_registryCandidateFingerprint.empty();
        const std::size_t initialReserve = (statusTag && std::wstring_view(statusTag) == TEXT("ITEM"))
            ? 49152 : ((statusTag && std::wstring_view(statusTag) == TEXT("RECIPE")) ? 32768 : 512);
        std::unordered_map<std::wstring_view, UObject*> knownViews;
        std::unordered_map<RC::StringType, UObject*, TransparentWideHash, TransparentWideEqual> known;
        if (readOnlyFastPath) knownViews.reserve(initialReserve);
        else known.reserve(initialReserve);
        UECustom::FScriptMapHelper idMap(idMapProperty, idMapProperty->ContainerPtrToValuePtr<void>(subsystem));
        idMap.ForEachPair([&](void* keyPtr, void* valuePtr) {
            auto* key = static_cast<FString*>(keyPtr);
            UObject* value = nullptr;
            std::memcpy(&value, valuePtr, sizeof(value));
            const auto keyView = FStringView(key);
            if (!keyView.empty() && value)
            {
                auto* property = identityField(value->GetClassPrivate());
                const auto roundTripView = property
                    ? FStringView(property->ContainerPtrToValuePtr<FString>(value))
                    : std::wstring_view{};
                const bool inserted = property && !roundTripView.empty() && roundTripView == keyView
                    && (readOnlyFastPath ? knownViews.emplace(keyView, value).second
                                         : known.emplace(RC::StringType(keyView), value).second);
                if (!inserted)
                {
                    complete = false;
                    PS::Log<LogLevel::Error>(STR(
                        "Persistence registry entry '{}' does not round-trip to one live data asset; startup cleanup is disabled.\n"),
                        **key);
                }
            }
            else
            {
                complete = false;
            }
        });

        const bool computeStats = stats && !m_registryStatusReported.contains(
            RC::to_string(RC::StringType(statusTag ? statusTag : TEXT("ITEM"))));
        if (computeStats)
        {
            const auto countEntry = [&](std::wstring_view identity) {
                if (PS::RegistryProvenance::IsRuneSchemaItem(FStringViewToUtf8(identity)))
                    ++stats->ExistingRuneSchema;
                else
                    ++stats->ExistingCookedOrPak;
            };
            if (readOnlyFastPath) {
                for (const auto& [identity, unused] : knownViews) { (void)unused; countEntry(identity); }
            } else {
                for (const auto& [identity, unused] : known) { (void)unused; countEntry(identity); }
            }
        }

        const auto subsystemPath = RC::to_string(subsystem->GetClassPrivate()->GetPathName());
        const auto syncKey = std::string("network:") + RC::to_string(statusTag ? statusTag : TEXT("UNKNOWN"))
            + ":" + subsystemPath;
        auto& syncLane = m_networkSyncLanes[syncKey];
        const bool needBaselineFingerprint = !readOnlyFastPath || syncLane.Subsystem.Get() != subsystem;
        const auto baselineAudit = AuditNetworkRegistry(subsystem, objectPathCache, /*includeOrdered=*/false,
            /*computeFingerprint=*/needBaselineFingerprint);
        if (!baselineAudit.Valid)
        {
            PS::Log<LogLevel::Error>(STR(
                "[NETWORK-REGISTRY][{}][REJECTED] Existing network identities are inconsistent: {}; no registry mutation was attempted.\n"),
                statusTag ? statusTag : TEXT("UNKNOWN"),
                PS::ToWideSafe(baselineAudit.Detail.c_str()));
            return false;
        }
        if (syncLane.Subsystem.Get() != subsystem) {
            syncLane = {}; syncLane.Subsystem.Assign(subsystem);
            syncLane.PrefixCount = baselineAudit.Count;
            syncLane.PrefixFingerprint = baselineAudit.Fingerprint;
        }
        // Shared with the other subsystems of this binding within one RegisterAll pass.
        const auto discovered = BootClassSnapshot::Objects(dataClass);
        struct CandidateRecord {
            UObject* Object{};
            const FString* PersistenceIdPtr{};
            std::string Identity;
            std::string AssetPath;
        };
        std::vector<CandidateRecord> records;
        std::string pathScratch;
        bool anyWorkNeeded = m_registryCandidateFingerprint.empty();
        if (!anyWorkNeeded)
        {
            for (auto* candidate : discovered)
            {
                if (!candidate || candidate->HasAnyFlags(static_cast<EObjectFlags>(
                        RF_ClassDefaultObject | RF_ArchetypeObject))
                    || m_rejectedManifestAssets.contains(candidate)
                    || (excludedClass && candidate->IsA(excludedClass)))
                    continue;
                auto* idProperty = identityField(candidate->GetClassPrivate());
                if (!idProperty)
                {
                    PS::Log<LogLevel::Warning>(STR(
                        "'{}' has no PersistenceID property and cannot be registered.\n"),
                        candidate->GetName());
                    complete = false;
                    continue;
                }
                const auto* pidPtr = idProperty->ContainerPtrToValuePtr<FString>(candidate);
                const auto pidView = FStringView(pidPtr);
                if (pidView.empty())
                {
                    PS::Log<LogLevel::Warning>(STR(
                        "'{}' has an empty PersistenceID and cannot be registered.\n"),
                        candidate->GetName());
                    complete = false;
                    continue;
                }
                const auto existing = knownViews.find(pidView);
                if (existing == knownViews.end() || existing->second != candidate
                    || !baselineAudit.Objects.contains(candidate))
                {
                    anyWorkNeeded = true;
                    break;
                }
            }
            if (!anyWorkNeeded)
            {
                return complete && baselineAudit.Valid;
            }
            known.reserve(knownViews.size() + 64);
            for (const auto& [k, v] : knownViews) known.emplace(RC::StringType(k), v);
            knownViews.clear();
        }
        records.reserve(discovered.size());
        for (auto* candidate : discovered)
        {
            if (!candidate || candidate->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_ClassDefaultObject | RF_ArchetypeObject))
                || m_rejectedManifestAssets.contains(candidate)
                || (excludedClass && candidate->IsA(excludedClass)))
                continue;
            auto* idProperty = identityField(candidate->GetClassPrivate());
            if (!idProperty)
            {
                PS::Log<LogLevel::Warning>(STR(
                    "'{}' has no PersistenceID property and cannot be registered.\n"),
                    candidate->GetName());
                complete = false;
                continue;
            }
            const auto* pidPtr = idProperty->ContainerPtrToValuePtr<FString>(candidate);
            const auto pidView = FStringView(pidPtr);
            if (pidView.empty())
            {
                PS::Log<LogLevel::Warning>(STR(
                    "'{}' has an empty PersistenceID and cannot be registered.\n"),
                    candidate->GetName());
                complete = false;
                continue;
            }
            records.push_back({candidate, pidPtr, FStringViewToUtf8(pidView),
                CachedObjectPath(candidate, objectPathCache, pathScratch)});
        }
        std::vector<PS::NetworkIdentityPlan::Candidate> planInput;
        planInput.reserve(records.size());
        for (std::size_t index = 0; index < records.size(); ++index)
            planInput.push_back({records[index].Identity,
                records[index].AssetPath, index,
                baselineAudit.Objects.contains(records[index].Object)});
        std::vector<PS::NetworkIdentityPlan::Candidate> plan;
        try
        {
            plan = PS::NetworkIdentityPlan::Canonicalize(
                planInput, baselineAudit.Count);
        }
        catch (const std::exception& error)
        {
            PS::Log<LogLevel::Error>(STR(
                "[NETWORK-REGISTRY][{}][REJECTED] Canonical identity plan failed: {}; no registry mutation was attempted.\n"),
                statusTag ? statusTag : TEXT("UNKNOWN"),
                PS::ToWideSafe(error.what()));
            return false;
        }
        PS::RegistrationDiagnostics::Sources sourceCounts;
        std::map<std::string,std::string> cacheSourcePaths;
        const bool debugLogging = PS::PSConfig::Get()->IsDebugLoggingEnabled();
        bool internalMapResolved = false;
        FMapProperty* internalMapProperty = nullptr;
        std::optional<UECustom::FScriptMapHelper> internalMap;
        const auto getInternalMap = [&]() -> UECustom::FScriptMapHelper* {
            if (!internalMapResolved)
            {
                internalMapResolved = true;
                internalMapProperty = CastField<FMapProperty>(
                    PropertyHelper::GetPropertyByName(
                        subsystem->GetClassPrivate(), TEXT("InternalNameToDataMap")));
                if (internalMapProperty)
                    internalMap.emplace(internalMapProperty,
                        internalMapProperty->ContainerPtrToValuePtr<void>(subsystem));
                else
                    PS::Log<LogLevel::Warning>(STR("Map 'InternalNameToDataMap' was not found on {}.\n"),
                        subsystem->GetClassPrivate()->GetName());
            }
            return internalMap ? &*internalMap : nullptr;
        };
        bool networkMutated = false;

        for (const auto& planned : plan)
        {
            auto& record = records[planned.SourceIndex];
            auto* candidate = record.Object;
            try
            {
                auto* candidateClass = candidate->GetClassPrivate();
                const auto& persistenceId = *record.PersistenceIdPtr;
                const auto idView = FStringView(record.PersistenceIdPtr);
                const bool runeSchemaAuthored = stats
                    && PS::RegistryProvenance::IsRuneSchemaItem(record.Identity);
                const auto existing = known.find(idView);
                const bool inserted = existing == known.end();
                candidate->SetRootSet();
                if (existing == known.end())
                {
                    if (!InsertIntoMapHelper(idMap, persistenceId, candidate))
                        throw std::runtime_error(
                            "primary persistence registry rejected the asset");
                    auto* internalMapHelper = getInternalMap();
                    if (!internalMapHelper
                        || !InsertIntoMapHelper(*internalMapHelper, persistenceId, candidate))
                        throw std::runtime_error(
                            "internal-name registry rejected the persistence identity");

                    if (auto* nameProperty = internalNameField(candidateClass))
                    {
                        const auto* internalNamePtr = nameProperty->ContainerPtrToValuePtr<FString>(candidate);
                        const auto internalView = FStringView(internalNamePtr);
                        if (!internalView.empty() && internalView != idView)
                        {
                            if (!InsertIntoMapHelper(*internalMapHelper, *internalNamePtr, candidate))
                                throw std::runtime_error(
                                    "internal-name registry rejected the authored name");
                        }
                    }

                    known.emplace(RC::StringType(idView), candidate);
                }
                else if (existing->second != candidate)
                    throw std::runtime_error(
                        "duplicate PersistenceID resolves to multiple live assets");

                // Existing entries already round-tripped in the baseline audit.
                // Only append missing objects. The final audit re-checks every ID whenever mutated.
                if (!baselineAudit.Objects.contains(candidate)) {
                    networkMutated = true;
                    if (EnsureNetworkIdentity(candidate, subsystem,
                            baselineAudit.ReverseProperty, baselineAudit.ArrayProperty) < 0)
                        throw std::runtime_error("network registry rejected the asset");
                    syncLane.Managed.insert(candidate);
                }
                if (stats) EquipmentWearableBridge::TryRegister(subsystem, candidate);
                try{cacheSourcePaths.try_emplace(PS::HelpyCacheSources::Source(record.AssetPath),record.AssetPath);}catch(...){}
                if(debugLogging)sourceCounts.Add(record.AssetPath,inserted);
                if (inserted)
                {
                    if (addedCount) ++*addedCount;
                    if (stats)
                    {
                        if (runeSchemaAuthored) ++stats->AddedRuneSchema;
                        else ++stats->AddedCookedOrPak;
                    }
                }
            }
            catch (const std::exception& e)
            {
                complete = false;
                if (stats) ++stats->Rejected;
                PS::Log<LogLevel::Error>(STR("Failed registering '{}': {}\n"),
                    candidate ? candidate->GetName() : STR("<null>"), PS::ToWideSafe(e.what()));
            }
        }
        std::optional<NetworkRegistryAudit> mutatedAudit;
        if (networkMutated || baselineAudit.Fingerprint.empty())
            mutatedAudit.emplace(AuditNetworkRegistry(subsystem, objectPathCache, /*includeOrdered=*/false));
        const auto& finalAudit = mutatedAudit ? *mutatedAudit : baselineAudit;
        if (!finalAudit.Valid)
        {
            complete = false;
            PS::Log<LogLevel::Error>(STR(
                "[NETWORK-REGISTRY][{}][REJECTED] Final network identity audit failed: {}.\n"),
                statusTag ? statusTag : TEXT("UNKNOWN"),
                PS::ToWideSafe(finalAudit.Detail.c_str()));
        }
        else
        {
            for(const auto& [source,path]:cacheSourcePaths)PS::HelpyCacheSources::Registered(path);
            const auto auditKey = std::string("network:")
                + RC::to_string(statusTag ? statusTag : TEXT("UNKNOWN"));
            const auto laneKey = auditKey + ":" + subsystemPath;
            if(m_registryStatusReported.emplace(laneKey+":sources:"+finalAudit.Fingerprint).second
                &&debugLogging)
                for(const auto& [source,count]:sourceCounts.Rows())
                    PS::Log<LogLevel::Verbose>(STR("[REGISTRY][{}][SOURCE-SUMMARY] source='{}' added={} existing={}; individual asset messages suppressed.\n"),
                        statusTag,PS::ToWideSafe(source),count.Added,count.Existing);
            PS::NetworkIdentityState::Publish(laneKey, finalAudit.Fingerprint);
            auto& publishedFingerprint = m_publishedOwnerFingerprints[laneKey];
            if (publishedFingerprint != finalAudit.Fingerprint)
            {
                std::map<std::string,std::vector<std::string>> ownerRows;
                for(const auto& planned:plan) {
                    auto path=planned.AssetPath;
                    std::string owner="<unknown>";
                    std::string_view ownPrefix;
                    const auto foldedPath=PS::HelpyCacheSources::Lower(path);
                    for(const std::string_view prefix:{"/game/mods/","/game/runeschema/","/game/gameplay/mods/"})if(foldedPath.starts_with(prefix)){ownPrefix=prefix;break;}
                    if(!ownPrefix.empty()) {
                        const auto begin=ownPrefix.size();
                        const auto slash=path.find('/',begin);
                        owner=path.substr(begin,slash==std::string::npos?slash:slash-begin);
                    } else if(path.starts_with('/')) {
                        const auto slash=path.find('/',1);
                        owner=path.substr(1,slash==std::string::npos?slash:slash-1);
                    }
                    if(owner.empty() || owner.size()>96)owner="<unknown>";
                    PS::NetworkIdentityPlan::NormalizeItemPath(path, subsystemPath);
                    ownerRows[owner].push_back(planned.Identity+"="+path);
                }
                for(const auto& [owner,rows]:ownerRows)
                    PS::NetworkIdentityState::PublishOwner(laneKey,owner,
                        PS::NetworkIdentityPlan::Fingerprint(rows));
                publishedFingerprint = finalAudit.Fingerprint;
            }
            if (m_registryStatusReported.emplace(auditKey).second)
                PS::Log<LogLevel::Normal>(STR(
                    "[NETWORK-REGISTRY][{}][SEALED] preserved_prefix={} final_count={} added={} ordered_fingerprint={}; the authority defines shared IDs and client-only content remains local.\n"),
                    statusTag ? statusTag : TEXT("UNKNOWN"),
                    baselineAudit.Count, finalAudit.Count,
                    finalAudit.Count - baselineAudit.Count,
                    PS::ToWideSafe(finalAudit.Fingerprint.c_str()));
        }
        if (stats)
        {
            for (const auto& identity :
                PS::RegistryProvenance::RuneSchemaItems())
            {
                if (known.contains(RC::to_generic_string(identity))) continue;
                ++stats->UnresolvedRuneSchema;
                complete = false;
                PS::Log<LogLevel::Error>(STR(
                    "[REGISTRY][ITEM][UNRESOLVED-RUNESCHEMA] PersistenceID='{}' was announced by RuneSchema but did not resolve in the live ItemData registry.\n"),
                    RC::to_generic_string(identity));
            }
        }
        return complete;
    }

    // Exact, process-local comparison data, never persisted or transmitted.
    // Recheck the live roster, not just counts or a registration revision.
    std::string DragonWildsDataRegistrar::NetworkIdentityWitness() const {
        using namespace PS::NetworkIdentitySync;
        Require(m_initialized && GetCurrentThreadId()==m_registrationThread,"Identity check requires game thread");
        std::string out;
        const auto append=[&](const auto& value) {
            out.append(reinterpret_cast<const char*>(&value),sizeof(value));
        };
        const auto path=[&](UObject* node) {
            for (int depth=0; node; ++depth,node=node->GetOuterPrivate()) {
                Require(depth<128,"Invalid registry outer chain");
                append(node);
                append(node->GetFName());
            }
            append(node);
        };
        append(m_networkSyncLanes.size());
        for(const auto& [key,lane]:m_networkSyncLanes) {
            append(key.size()); out+=key;
            append(lane.PrefixCount);append(lane.PrefixFingerprint.size());out+=lane.PrefixFingerprint;
            auto* subsystem=lane.Subsystem.Get();
            Require(subsystem!=nullptr,"Registry unavailable");
            append(subsystem);
            auto* type=subsystem->GetClassPrivate();
            auto* array=CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(type,TEXT("NetIdToData")));
            auto* map=CastField<FMapProperty>(PropertyHelper::GetPropertyByName(type,TEXT("DataToNetIdMap")));
            auto* element=array?CastField<FObjectPropertyBase>(array->GetInner()):nullptr;
            auto* reverseKey=map?CastField<FObjectPropertyBase>(map->GetKeyProp()):nullptr;
            Require(element&&reverseKey&&element->GetElementSize()==sizeof(UObject*)&&
                    reverseKey->GetElementSize()==sizeof(UObject*)&&map->GetValueProp()->GetElementSize()==sizeof(std::uint16_t),
                    "Unknown registry layout");
            append(element->GetPropertyClass().Get());append(reverseKey->GetPropertyClass().Get());
            auto* data=array->ContainerPtrToValuePtr<FScriptArray>(subsystem);
            Require(data && data->Num()>=0 && static_cast<size_t>(data->Num())<=PS::NetworkIdentityPlan::Capacity,"Invalid registry count");
            append(data->Num());
            FScriptArrayHelper entries(array,data);
            std::unordered_map<UClass*,FStrProperty*> fields;
            for(int32 i=0;i<entries.Num();++i){
                UObject* object=nullptr;
                std::memcpy(&object,entries.GetRawPtr(i),sizeof(object));
                Require(object && !object->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed|RF_FinishDestroyed)),"Invalid registry object");
                path(object);
                auto* cls=object->GetClassPrivate();Require(cls!=nullptr,"Invalid registry class");
                append(cls);
                auto [field,added]=fields.try_emplace(cls);
                if(added) {
                    path(cls);
                    field->second=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls,TEXT("PersistenceID")));
                    Require(field->second!=nullptr,"Missing registry identity");
                }
                const auto* value=field->second->ContainerPtrToValuePtr<FString>(object);
                const auto& chars=value->GetCharArray();
                Require(chars.Num()>=0 && chars.Num()<=chars.Max() && chars.Num()<=65536,"Invalid registry identity");
                append(chars.Num());
                if(chars.Num()) {
                    Require(chars.GetData()!=nullptr,"Missing registry text");
                    out.append(reinterpret_cast<const char*>(chars.GetData()),chars.Num()*sizeof(TCHAR));
                }
            }
            UECustom::FScriptMapHelper reverse(map,map->ContainerPtrToValuePtr<void>(subsystem));
            int32 count=0;
            reverse.ForEachPair([&](void* keyPtr,void* valuePtr){
                std::uint16_t id;std::memcpy(&id,valuePtr,sizeof(id));
                Require(id<entries.Num() && std::memcmp(entries.GetRawPtr(id),keyPtr,sizeof(UObject*))==0,"Registry reverse IDs changed");
                append(id);++count;
            });
            Require(count==entries.Num(),"Incomplete reverse registry");
        }
        return out;
    }

    nlohmann::json DragonWildsDataRegistrar::NetworkIdentityManifest() const {
        using namespace PS::NetworkIdentitySync;
        Require(m_initialized && GetCurrentThreadId() == m_registrationThread, "Registry ID snapshot requires the initialized game thread");
        nlohmann::json result = {{"kind", "RuneSchemaNetworkIdentityPlan"}, {"version", 1},
            {"registryOwners", nlohmann::json::object()}, {"lanes", nlohmann::json::object()},
            {"fixedLanes", PS::NetworkIdentityState::Snapshot()}};
        std::unordered_map<UObject*, std::string> pathCache;
        for (const auto& [key, lane] : m_networkSyncLanes) {
            auto* subsystem = lane.Subsystem.Get(); const auto audit = AuditNetworkRegistry(subsystem, &pathCache);
            Require(audit.Valid && audit.Count >= lane.PrefixCount, "Registry changed before connection synchronization");
            const std::vector<std::string> prefix(audit.OrderedPaths.begin(), audit.OrderedPaths.begin() + lane.PrefixCount);
            Require(PS::NetworkIdentityPlan::Fingerprint(prefix) == lane.PrefixFingerprint, "Protected native IDs changed after startup");
            auto rows = nlohmann::json::array(), protectedRows = nlohmann::json::array();
            auto* element = CastField<FObjectPropertyBase>(audit.ArrayProperty->GetInner());
            auto* keyField = CastField<FObjectPropertyBase>(audit.ReverseProperty->GetKeyProp());
            auto* elementClass = element ? element->GetPropertyClass().Get() : nullptr;
            auto* keyClass = keyField ? keyField->GetPropertyClass().Get() : nullptr;
            Require(elementClass && keyClass, "Registry object class is unavailable");
            // Reflected fields are per class. Keep them only for this live audit.
            std::unordered_map<UClass*,std::pair<FStrProperty*,std::string>> fields;
            for (std::size_t i = 0; i < audit.Count; ++i) {
                auto* object = audit.OrderedObjects[i];
                Require(object->IsA(elementClass) && object->IsA(keyClass), "Registry object has the wrong native class");
                auto* type = object->GetClassPrivate();
                auto [field, inserted] = fields.try_emplace(type);
                if (inserted && type) {
                    field->second.first = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(type, TEXT("PersistenceID")));
                    field->second.second = RC::to_string(type->GetPathName());
                }
                auto* property = field->second.first;
                Require(property != nullptr, "Registry identity field is unavailable");
                const auto identityText = FStringToUtf8(property->ContainerPtrToValuePtr<FString>(object));
                if (i >= lane.PrefixCount && !lane.Managed.contains(object)
                    && !PS::NetworkIdentityState::HasNativeEnrollment(reinterpret_cast<uintptr_t>(subsystem),reinterpret_cast<uintptr_t>(object),identityText))
                    throw std::runtime_error("Registry entry outside RuneSchema enrollment: lane=" + key
                        + " index=" + std::to_string(i) + " protected=" + std::to_string(lane.PrefixCount)
                        + " asset=" + audit.OrderedPaths[i]);
                (i < lane.PrefixCount ? protectedRows : rows).push_back({{"path", audit.OrderedPaths[i]}, {"identity", identityText},
                    {"type", field->second.second}});
            }
            result["lanes"][key] = {{"prefixCount", lane.PrefixCount}, {"prefixFingerprint", PS::CacheBundleIO::Hash(protectedRows.dump())}, {"entries", std::move(rows)}};
            result["fixedLanes"].erase(key);
        }
        Validate(result); return result;
    }

    void DragonWildsDataRegistrar::ApplyNetworkIdentityOrder(const PS::NetworkIdentitySync::Permutations& orders) {
        using namespace PS::NetworkIdentitySync;
        Require(m_initialized && GetCurrentThreadId() == m_registrationThread, "Registry ID alignment requires the initialized game thread");
        Require(orders.size() == m_networkSyncLanes.size(), "Registry ID transaction is incomplete");
        struct Patch {
            UObject* Subsystem; FArrayProperty* ArrayProperty; std::size_t Prefix;
            std::vector<UObject*> Before, After; std::vector<void*> ReverseSlots;
            std::vector<std::uint16_t> AfterReverse;
            std::string Key, Fingerprint;
        };
        std::vector<Patch> patches;
        std::unordered_map<UObject*, std::string> pathCache;
        std::unordered_map<UClass*, FStrProperty*> idFields;
        for (const auto& [key, order] : orders) {
            const auto found = m_networkSyncLanes.find(key); Require(found != m_networkSyncLanes.end(), "Unknown registry lane");
            const auto& lane = found->second; auto* subsystem = lane.Subsystem.Get(); const auto audit = AuditNetworkRegistry(subsystem, &pathCache);
            Require(audit.Valid && audit.Count >= lane.PrefixCount && order.size() == audit.Count - lane.PrefixCount, "Registry changed during ID planning");
            const std::vector<std::string> prefix(audit.OrderedPaths.begin(), audit.OrderedPaths.begin() + lane.PrefixCount);
            Require(PS::NetworkIdentityPlan::Fingerprint(prefix) == lane.PrefixFingerprint, "Protected native IDs changed during ID planning");
            bool isIdentity = true;
            std::vector<uint8_t> seen(order.size(), 0);
            for (std::size_t i = 0; i < order.size(); ++i) {
                Require(order[i] < order.size() && !seen[order[i]], "Registry order is not a permutation");
                seen[order[i]] = 1;
                if (order[i] != i) isIdentity = false;
            }
            if (isIdentity) continue;
            auto* type = subsystem->GetClassPrivate();
            auto* array = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(type, TEXT("NetIdToData")));
            auto* map = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(type, TEXT("DataToNetIdMap")));
            Require(array && map && array->GetInner()->GetSize() == sizeof(UObject*)
                && map->GetKeyProp()->GetSize() == sizeof(UObject*) && map->GetValueProp()->GetSize() == sizeof(std::uint16_t), "Native registry layout changed");
            Patch patch{subsystem, array, lane.PrefixCount, audit.OrderedObjects, audit.OrderedObjects, {}, {}, key, {}};
            auto paths = audit.OrderedPaths;
            patch.AfterReverse.resize(audit.Count);
            UECustom::FScriptMapHelper reverse(map, map->ContainerPtrToValuePtr<void>(subsystem));
            for (std::size_t i = 0; i < order.size(); ++i) {
                auto* object = audit.OrderedObjects[lane.PrefixCount + order[i]];
                if(!lane.Managed.contains(object)) {
                    auto* objClass = object->GetClassPrivate();
                    auto [fieldIt, inserted] = idFields.try_emplace(objClass, nullptr);
                    if (inserted && objClass)
                        fieldIt->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(objClass, TEXT("PersistenceID")));
                    auto* property = fieldIt->second;
                    Require(property!=nullptr,"Registry identity field is unavailable during alignment");
                    const auto identityText = FStringToUtf8(property->ContainerPtrToValuePtr<FString>(object));
                    Require(PS::NetworkIdentityState::HasNativeEnrollment(reinterpret_cast<uintptr_t>(subsystem),reinterpret_cast<uintptr_t>(object),identityText),
                        "Only RuneSchema-appended IDs can be aligned");
                }
                patch.After[lane.PrefixCount + i] = object;
                paths[lane.PrefixCount + i] = audit.OrderedPaths[lane.PrefixCount + order[i]];
                patch.AfterReverse[lane.PrefixCount + order[i]] = static_cast<std::uint16_t>(lane.PrefixCount + i);
            }
            patch.Fingerprint = PS::NetworkIdentityPlan::Fingerprint(paths);
            patch.ReverseSlots.reserve(patch.Before.size());
            for (auto* object : patch.Before) { auto* slot = reverse.FindValue(&object); Require(slot != nullptr, "Reverse registry slot disappeared"); patch.ReverseSlots.push_back(slot); }
            patches.push_back(std::move(patch));
        }
        if (patches.empty()) return;
        const auto write = [&](bool restore) {
            for (auto& patch : patches) {
                FScriptArrayHelper array(patch.ArrayProperty, patch.ArrayProperty->ContainerPtrToValuePtr<FScriptArray>(patch.Subsystem));
                const auto& objects = restore ? patch.Before : patch.After;
                for (std::size_t i = patch.Prefix; i < objects.size(); ++i) std::memcpy(array.GetRawPtr(static_cast<int32>(i)), &objects[i], sizeof(UObject*));
                // Slots are captured before mutation; neither container is resized.
                for (std::size_t old = patch.Prefix; old < patch.Before.size(); ++old) {
                    const auto id = restore ? static_cast<std::uint16_t>(old) : patch.AfterReverse[old];
                    std::memcpy(patch.ReverseSlots[old], &id, sizeof(id));
                }
            }
        };
        Commit([&]{write(false);}, [&]{
            for (const auto& patch : patches) { const auto audit = AuditNetworkRegistry(patch.Subsystem, &pathCache); if (!audit.Valid || audit.OrderedObjects != patch.After || audit.Fingerprint != patch.Fingerprint) return false; }
            return true;
        }, [&]{write(true);});
        for (const auto& patch : patches) PS::NetworkIdentityState::Publish(patch.Key, patch.Fingerprint);
    }

    int32_t DragonWildsDataRegistrar::EnsureNetworkIdentity(
        UObject* dataAsset, UObject* subsystem,
        FMapProperty* reverseProperty, FArrayProperty* arrayProperty)
    {
        UECustom::FScriptMapHelper reverse(
            reverseProperty, reverseProperty->ContainerPtrToValuePtr<void>(subsystem));
        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        if (!array || array->Num() < 0) return -1;
        int32_t existingId = -1;
        if (auto* value = reverse.FindValue(&dataAsset))
        {
            uint16 netId = 0;
            std::memcpy(&netId, value, sizeof(netId));
            existingId = static_cast<int32_t>(netId);
        }
        if (existingId >= 0)
        {
            if (existingId >= array->Num()) return -1;
            FScriptArrayHelper inspect(arrayProperty, array);
            UObject* roundTrip = nullptr;
            std::memcpy(&roundTrip, inspect.GetRawPtr(existingId),
                sizeof(roundTrip));
            return roundTrip == dataAsset ? existingId : -1;
        }

        UECustom::FScriptArrayHelper arrayHelper(array, arrayProperty);
        if (static_cast<std::size_t>(array->Num()) >= PS::NetworkIdentityPlan::Capacity)
        {
            return -1;
        }

        const auto netId = static_cast<uint16>(array->Num());
        UECustom::FManagedValue value;
        arrayHelper.InitializeValue(value);
        std::memcpy(value.GetData(), &dataAsset, sizeof(dataAsset));
        arrayHelper.Add(value);

        UECustom::FManagedValue reversePair;
        reverse.InitializePair(reversePair);
        std::memcpy(reverse.GetKeyPtr(reversePair.GetData()), &dataAsset, sizeof(dataAsset));
        std::memcpy(reverse.GetValuePtr(reversePair.GetData()), &netId, sizeof(netId));
        reverse.Add(reversePair);

        bool reverseVerified = false;
        if (auto* value = reverse.FindValue(&dataAsset))
        {
            uint16 existingId = 0;
            std::memcpy(&existingId, value, sizeof(existingId));
            reverseVerified = existingId == netId;
        }
        FScriptArrayHelper inspect(arrayProperty, array);
        if (!reverseVerified || netId >= inspect.Num()) return -1;
        UObject* roundTrip = nullptr;
        std::memcpy(&roundTrip, inspect.GetRawPtr(netId), sizeof(roundTrip));
        return roundTrip == dataAsset ? static_cast<int32_t>(netId) : -1;
    }

    UObject* DragonWildsDataRegistrar::FindSubsystemInstance(UClass* subsystemClass)
    {
        for (auto* subsystem : BootClassSnapshot::Objects(subsystemClass))
        {
            if (subsystem && !subsystem->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
            {
                return subsystem;
            }
        }

        return nullptr;
    }

    bool DragonWildsDataRegistrar::InsertIntoMap(UObject* subsystem, const RC::StringType& mapName,
        const FString& key, UObject* value)
    {
        auto* mapProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(subsystem->GetClassPrivate(), mapName));
        if (!mapProperty)
        {
            PS::Log<LogLevel::Warning>(STR("Map '{}' was not found on {}.\n"), mapName, subsystem->GetClassPrivate()->GetName());
            return false;
        }

        auto* mapPtr = mapProperty->ContainerPtrToValuePtr<void>(subsystem);
        UECustom::FScriptMapHelper helper(mapProperty, mapPtr);

        UECustom::FManagedValue pair;
        helper.InitializePair(pair);
        *static_cast<FString*>(helper.GetKeyPtr(pair.GetData())) = key;
        *static_cast<UObject**>(helper.GetValuePtr(pair.GetData())) = value;

        helper.Add(pair);
        auto* stored = helper.FindValue(&key);
        UObject* existingValue = nullptr;
        if (stored) std::memcpy(&existingValue, stored, sizeof(existingValue));
        return existingValue == value;
    }
}
