#include "Utility/NativeFunctionHook.h"
#include "Runtime/DeferredHookCleanup.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/FText.hpp"
#include "Unreal/Engine/UDataTable.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/AGameModeBase.hpp"
#include "Unreal/Hooks.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UAssetRegistry.hpp"
#include "Unreal/UAssetRegistryHelpers.hpp"
#include "Unreal/World.hpp"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FManagedStruct.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Structs/Custom/FScriptSetHelper.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Structs/FSoftObjectPtr.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB3B.h"
#include "Runtime/Storefront.h"
#include "Loader/DragonWildsBuildingModLoader.h"
#include "Core/NetworkIdentitySync.h"
#include "Core/NetworkIdentityState.h"
#include "Core/CacheBundleIO.h"
#include "Core/PakDiscovery.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include "Loader/NativeAssetPrefetch.h"
#include "Runtime/SlowWork.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/RegistryEnrollment.h"
#include "SDK/Helper/ReflectedContract.h"

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
    namespace {
        constexpr const TCHAR* BuildingPieceClassPath =
            TEXT("/Script/Dominion.BuildingPieceData");
        constexpr const TCHAR* BuildingPieceSubsystemClassPath =
            TEXT("/Script/Dominion.BuildingPieceSubsystem");
        constexpr const TCHAR* ItemDataClassPath =
            TEXT("/Script/Dominion.ItemData");
        constexpr const TCHAR* ProgressComponentClassPath =
            TEXT("/Script/Dominion.ProgressComponent");
        constexpr const TCHAR* CataloguePath =
            TEXT("/Game/Gameplay/BaseBuilding_New/BuildingPieces/"
                 "DA_BuildPieceCatalogue_Default.DA_BuildPieceCatalogue_Default");
        constexpr const TCHAR* StabilityProfilePath =
            TEXT("/Game/Gameplay/BaseBuilding_New/"
                 "DT_StabilityProfile.DT_StabilityProfile");
        constexpr const TCHAR* LegacyBaseBuildingActorClassPath =
            TEXT("/Game/Gameplay/BaseBuilding/Actors/"
                 "BP_BaseBuilding_BaseActor.BP_BaseBuilding_BaseActor_C");
        constexpr const TCHAR* BasePieceActorClassPath =
            TEXT("/Game/Gameplay/BaseBuilding_New/BuildingPieces/"
                 "BP_BasePiece.BP_BasePiece_C");
        constexpr const TCHAR* NativeBaseBuildingActorClassPath =
            TEXT("/Script/Dominion.BaseBuildingActor");
        std::string BuildingFStringToUtf8(const FString* value) {
            if (!value) return {};
            const auto& chars = value->GetCharArray();
            const int32 num = chars.Num();
            if (num <= 1) return {};
            const auto* data = chars.GetData();
            if (!data) return {};
            const size_t len = static_cast<size_t>(num - 1);
            bool ascii = true;
            for (size_t i = 0; i < len; ++i) {
                if (static_cast<uint32_t>(data[i]) >= 0x80u) { ascii = false; break; }
            }
            if (ascii) {
                std::string out(len, '\0');
                for (size_t i = 0; i < len; ++i) out[i] = static_cast<char>(data[i]);
                return out;
            }
            return RC::to_string(RC::StringType(data, len));
        }
        std::string OwnedProfileName(std::string_view prefix,
            const RC::StringType& owner, const RC::StringType& key)
        {
            uint64_t hash = 14695981039346656037ull;
            const auto add = [&](const std::string& value) {
                for (const unsigned char byte : value)
                {
                    hash ^= byte;
                    hash *= 1099511628211ull;
                }
                hash ^= 0xff;
                hash *= 1099511628211ull;
            };
            add(RC::to_string(owner));
            add(RC::to_string(key));
            std::ostringstream result;
            result << prefix << '_' << std::hex << std::setfill('0') << std::setw(16) << hash;
            return result.str();
        }

        constexpr const TCHAR* UnlockHookPaths[] = {
            TEXT("/Script/Dominion.ProgressComponent:"
                 "Client_HandleNewBuildingPiecesLoadedFromPersistence"),
            TEXT("/Script/Dominion.ProgressComponent:Client_OnBuildingsUnlocked"),
        };
        constexpr const TCHAR* PlayerRestartPath =
            TEXT("/Script/Engine.PlayerController:ClientRestart");
        constexpr float BuildingRecoveryIntervalSeconds = 0.25f;
        constexpr float BuildingRecoveryTimeoutSeconds = 15.0f;
        bool IsFrontEndWorld(UWorld* world)
        {
            if (!world) return true;
            const auto name = world->GetName();
            return name.find(TEXT("FrontEnd")) != RC::StringType::npos
                || name.find(TEXT("MainMenu")) != RC::StringType::npos;
        }
        struct SoftObjectKey {
            FName Package;
            FName Asset;
            bool operator==(const SoftObjectKey& other) const = default;
        };
        struct SoftObjectKeyHash {
            std::size_t operator()(const SoftObjectKey& key) const noexcept {
                const auto a = static_cast<std::size_t>(key.Package.GetComparisonIndex());
                const auto b = static_cast<std::size_t>(key.Asset.GetComparisonIndex());
                return a ^ (b * 0x9e3779b97f4a7c15ULL + 0x9e3779b9ULL + (a << 6) + (a >> 2));
            }
        };
        std::string LowerAsciiCopy(std::string_view value)
        {
            std::string out(value);
            for (auto& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return out;
        }

        std::string ExtractModOwnerFromPakPath(const std::filesystem::path& pakPath)
        {
            // Paths inside .../RuneSchema/mods/<Owner>/... map to <owner> (lowercased).
            // Anything outside a RuneSchema/mods/<Owner> subtree returns empty so it feeds
            // the global base stamp (full invalidation when vanilla/Content/Paks change).
            std::vector<std::string> parts;
            for (const auto& part : pakPath) {
                parts.push_back(LowerAsciiCopy(part.generic_string()));
            }
            for (std::size_t i = 0; i + 2 < parts.size(); ++i) {
                if (parts[i] == "runeschema" && parts[i + 1] == "mods" && !parts[i + 2].empty()) {
                    return parts[i + 2];
                }
            }
            return {};
        }

        std::string ExtractUnrealMountRootLower(const RC::StringType& actorPath)
        {
            const auto utf8 = RC::to_string(actorPath);
            if (utf8.size() < 2 || utf8.front() != '/') return {};
            const auto slash = utf8.find('/', 1);
            if (slash == std::string::npos || slash <= 1) return {};
            return LowerAsciiCopy(std::string_view(utf8).substr(1, slash - 1));
        }

        void PruneStaleBuildingCacheFiles(const std::filesystem::path& currentPath,
                                          std::wstring_view v2Prefix,
                                          std::wstring_view legacyV1Prefix,
                                          std::size_t keepCount = 3) noexcept
        {
            try {
                const auto dir = currentPath.parent_path();
                if (dir.empty()) return;
                std::error_code ec;
                const auto currentName = currentPath.filename().wstring();
                struct Candidate {
                    std::filesystem::path Path;
                    std::filesystem::file_time_type Stamp{};
                };
                std::vector<Candidate> stale;
                const auto now = std::filesystem::file_time_type::clock::now();
                for (std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
                     !ec && it != end; it.increment(ec)) {
                    if (!it->is_regular_file(ec)) { ec.clear(); continue; }
                    const auto name = it->path().filename().wstring();
                    if (name == currentName) continue;
                    // Remove superseded legacy v1 cache files immediately.
                    if (name.starts_with(legacyV1Prefix) && name.ends_with(L".txt")) {
                        std::filesystem::remove(it->path(), ec);
                        ec.clear();
                        continue;
                    }
                    if (!name.starts_with(v2Prefix)) continue;
                    if (name.find(L".tmp.") != std::wstring::npos) {
                        const auto mtime = it->last_write_time(ec);
                        if (!ec && (now - mtime) > std::chrono::hours(1)) {
                            std::filesystem::remove(it->path(), ec);
                        }
                        ec.clear();
                        continue;
                    }
                    if (!name.ends_with(L".txt")) continue;
                    const auto mtime = it->last_write_time(ec);
                    if (ec) { ec.clear(); continue; }
                    stale.push_back({it->path(), mtime});
                }
                const std::size_t keepOthers = keepCount > 0 ? keepCount - 1 : 0;
                if (stale.size() <= keepOthers) return;
                std::sort(stale.begin(), stale.end(), [](const Candidate& a, const Candidate& b) {
                    return a.Stamp > b.Stamp;
                });
                for (std::size_t i = keepOthers; i < stale.size(); ++i) {
                    std::filesystem::remove(stale[i].Path, ec);
                    ec.clear();
                }
            } catch (...) {}
        }

        std::filesystem::path BuildingActorCachePath(const std::string& baseFingerprint)
        {
            if (baseFingerprint.empty()) return {};
            const auto tag = RC::to_generic_string(baseFingerprint.substr(0, std::min<std::size_t>(16, baseFingerprint.size())));
            if (PS::Storefront::IsDedicatedServer()) {
                wchar_t exeBuf[MAX_PATH * 2]{};
                const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
                if (exeLen == 0 || exeLen >= std::size(exeBuf)) return {};
                const auto cacheDir = std::filesystem::path(std::wstring(exeBuf, exeLen)).parent_path().parent_path().parent_path()
                    / L"Saved" / L"RuneSchema" / L"cache";
                return cacheDir / (L"server_building-actors-v2-" + tag + L".txt");
            }
            wchar_t buf[MAX_PATH * 2]{};
            const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
            if (n == 0 || n >= std::size(buf)) return {};
            return std::filesystem::path(buf) / L"RSDragonwilds" / L"RuneSchema" / L"cache" / (L"building-actors-v2-" + tag + L".txt");
        }

        struct BuildingCacheFingerprint {
            std::string BaseFingerprint;
            std::unordered_map<std::string, std::string> OwnerPakHashes;
        };

        BuildingCacheFingerprint ComputeBuildingActorCacheFingerprint()
        {
            BuildingCacheFingerprint result;
            try {
                const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
                std::uint32_t stamp = 0, imageSize = 0;
                if (!PS::NativeExecutableDiscovery::Detail::ReadMainImageStamp(base, stamp, imageSize)) return {};
                const auto roots = PS::PakDiscovery::ReadRoots();
                std::vector<std::filesystem::path> scanDirs;
                scanDirs.reserve(roots.size() + 2);
                for (const auto& root : roots) scanDirs.push_back(root.Path);
                // Also include the game/server Content/Paks tree (~mods, LogicMods, vanilla)
                // so any PAK added/updated outside RuneSchema/mods invalidates the cache.
                wchar_t exeBuf[MAX_PATH * 2]{};
                if (const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
                    exeLen > 0 && exeLen < std::size(exeBuf)) {
                    const auto contentPaks = std::filesystem::path(exeBuf).parent_path().parent_path().parent_path() / L"Content" / L"Paks";
                    scanDirs.push_back(contentPaks);
                }
                std::vector<std::string> baseEntries;
                std::unordered_map<std::string, std::vector<std::string>> ownerEntries;
                std::error_code ec;
                for (const auto& dir : scanDirs) {
                    if (!std::filesystem::is_directory(dir, ec)) { ec.clear(); continue; }
                    for (std::filesystem::recursive_directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
                        !ec && it != end; it.increment(ec)) {
                        if (!it->is_regular_file(ec)) continue;
                        auto ext = LowerAsciiCopy(it->path().extension().string());
                        if (ext != ".pak" && ext != ".utoc") continue;
                        const auto canonical = std::filesystem::weakly_canonical(it->path(), ec);
                        const auto size = std::filesystem::file_size(it->path(), ec);
                        const auto mtime = std::filesystem::last_write_time(it->path(), ec).time_since_epoch().count();
                        if (ec) { ec.clear(); continue; }
                        const auto entry = canonical.generic_string() + "|" + std::to_string(size) + "|" + std::to_string(mtime);
                        const auto owner = ExtractModOwnerFromPakPath(canonical);
                        if (owner.empty()) {
                            baseEntries.push_back(entry);
                        } else {
                            ownerEntries[owner].push_back(entry);
                        }
                    }
                    ec.clear();
                }
                if (baseEntries.empty() && ownerEntries.empty()) return {};
                std::sort(baseEntries.begin(), baseEntries.end());
                baseEntries.erase(std::unique(baseEntries.begin(), baseEntries.end()), baseEntries.end());
                std::string payload = "v2|" + std::to_string(stamp) + "|" + std::to_string(imageSize);
                for (const auto& e : baseEntries) {
                    payload.push_back('\n');
                    payload.append(e);
                }
                result.BaseFingerprint = PS::CacheBundleIO::Hash(payload);
                for (auto& [owner, list] : ownerEntries) {
                    std::sort(list.begin(), list.end());
                    list.erase(std::unique(list.begin(), list.end()), list.end());
                    std::string ownerPayload = "o|" + owner;
                    for (const auto& e : list) {
                        ownerPayload.push_back('\n');
                        ownerPayload.append(e);
                    }
                    result.OwnerPakHashes.emplace(owner, PS::CacheBundleIO::Hash(ownerPayload));
                }
                return result;
            } catch (...) {
                return {};
            }
        }

        struct CatalogueBatchState {
            UObject* Catalogue = nullptr;
            UObject* StabilityTable = nullptr;
            UObject* TransientPackage = nullptr;
            UClass* BaseActorClass = nullptr;
            UClass* BasePieceClass = nullptr;
            UClass* NativeBaseActorClass = nullptr;
            bool BaseActorClassesResolved = false;
            FSetProperty* SetProperty = nullptr;
            FArrayProperty* PagesProperty = nullptr;
            FStructProperty* PageProperty = nullptr;
            FArrayProperty* CollectionsProperty = nullptr;
            FStructProperty* CollectionProperty = nullptr;
            FProperty* LabelProperty = nullptr;
            FArrayProperty* PiecesProperty = nullptr;
            bool CataloguePropsLoaded = false;
            std::unordered_set<RC::StringType> KnownPersistenceIds;
            bool PersistenceIdsLoaded = false;
            bool PersistenceIdsMutated = false;
            std::unordered_map<UObject*, UECustom::FSoftObjectPath> SoftPathCache;
            std::unordered_map<int32, std::unordered_map<RC::StringType, int32>> PageCollectionIndices;
            std::unordered_map<uint64_t, std::unordered_set<SoftObjectKey, SoftObjectKeyHash>> CollectionPieces;
            bool SourcePlacementsLoaded = false;
            std::unordered_map<SoftObjectKey, std::vector<std::pair<int32, RC::StringType>>, SoftObjectKeyHash> SourcePlacements;
            std::unordered_map<RC::StringType, UClass*> ValidatedActorClasses;
            std::unordered_map<UClass*, std::vector<FProperty*>> CopyableProperties;
            std::unordered_map<UClass*, FStrProperty*> PersistenceIdProps;
            std::unordered_map<UClass*, FStrProperty*> InternalNameProps;
            std::unordered_map<UClass*, FSoftObjectProperty*> BuildableActorProps;
            std::unordered_map<UClass*, FSoftObjectProperty*> DerivedDataProps;
            std::unordered_map<UClass*, FProperty*> RepresentationCategoryProps;
            struct StabilityProps {
                FStructProperty* Handle = nullptr;
                FObjectPropertyBase* Table = nullptr;
                FNameProperty* Row = nullptr;
            };
            std::unordered_map<UClass*, StabilityProps> StabilityPropsByClass;
            struct RequirementProps {
                FArrayProperty* Array = nullptr;
                FStructProperty* Struct = nullptr;
                FNumericProperty* Amount = nullptr;
                FObjectPropertyBase* Item = nullptr;
            };
            std::unordered_map<UClass*, RequirementProps> RequirementPropsByClass;
            std::unordered_map<UClass*, std::unordered_map<RC::StringType, FProperty*>> PropertyLookupByClass;
            std::unordered_map<RC::StringType, std::vector<UObject*>> ComponentsByClassPath;
            std::unordered_map<RC::StringType, UObject*> ResolvedItems;
            bool ItemsByFNameLoaded = false;
            std::unordered_map<FName, UObject*> ItemsByFName;
            std::string DiskCacheFingerprint;
            std::unordered_map<std::string, std::string> DiskCacheOwnerHashes;
            std::filesystem::path DiskCachePath;
            std::unordered_set<RC::StringType> DiskCachedActors;
            std::unordered_map<RC::StringType, std::string> DiskCachedActorOwners;
            bool DiskCacheReady = false;
            bool DiskCacheDirty = false;
            std::size_t DiskCachedActorHits = 0;
        };
        thread_local CatalogueBatchState* ActiveCatalogueBatch = nullptr;

        struct ScopedCatalogueBatch {
            CatalogueBatchState State;
            CatalogueBatchState* Previous = nullptr;
            explicit ScopedCatalogueBatch(UObject* catalogue) : Previous(ActiveCatalogueBatch) {
                State.Catalogue = catalogue;
                State.SoftPathCache.reserve(4096);
                auto fp = ComputeBuildingActorCacheFingerprint();
                State.DiskCacheFingerprint = std::move(fp.BaseFingerprint);
                State.DiskCacheOwnerHashes = std::move(fp.OwnerPakHashes);
                State.DiskCachePath = BuildingActorCachePath(State.DiskCacheFingerprint);
                if (!State.DiskCacheFingerprint.empty() && !State.DiskCachePath.empty()) {
                    try {
                        std::ifstream in(State.DiskCachePath);
                        std::string header;
                        if (in && std::getline(in, header)) {
                            if (!header.empty() && header.back() == '\r') header.pop_back();
                            if (header == ("FP2:" + State.DiskCacheFingerprint)) {
                                std::unordered_map<std::string, std::string> storedOwnerHashes;
                                std::vector<std::pair<std::string, RC::StringType>> storedActors;
                                std::string line;
                                while (std::getline(in, line)) {
                                    if (!line.empty() && line.back() == '\r') line.pop_back();
                                    if (line.size() < 3) continue;
                                    const auto sep = line.find('|', 2);
                                    if (sep == std::string::npos) continue;
                                    if (line[0] == 'M' && line[1] == ':') {
                                        storedOwnerHashes.emplace(line.substr(2, sep - 2), line.substr(sep + 1));
                                    } else if (line[0] == 'A' && line[1] == ':') {
                                        auto owner = line.substr(2, sep - 2);
                                        auto actor = RC::to_generic_string(line.substr(sep + 1));
                                        if (!actor.empty()) storedActors.emplace_back(std::move(owner), std::move(actor));
                                    }
                                }
                                // Identify any mod owner whose paks changed, were added, or were removed.
                                std::unordered_set<std::string> unchangedOwners;
                                std::unordered_set<std::string> changedOwners;
                                for (const auto& [owner, hash] : State.DiskCacheOwnerHashes) {
                                    const auto it = storedOwnerHashes.find(owner);
                                    if (it != storedOwnerHashes.end() && it->second == hash) {
                                        unchangedOwners.insert(owner);
                                    } else {
                                        changedOwners.insert(owner);
                                    }
                                }
                                for (const auto& [owner, hash] : storedOwnerHashes) {
                                    (void)hash;
                                    if (!State.DiskCacheOwnerHashes.contains(owner)) {
                                        changedOwners.insert(owner);
                                    }
                                }
                                if (!changedOwners.empty()) {
                                    State.DiskCacheDirty = true;
                                }
                                for (auto& [owner, actor] : storedActors) {
                                    // Keep cached actor if its owning mod's paks are unchanged (or it had no mod-local pak)
                                    // AND its Unreal package mount root does not match any changed mod folder.
                                    const bool ownerValid = owner.empty()
                                        ? changedOwners.empty()
                                        : (!State.DiskCacheOwnerHashes.contains(owner)
                                            ? (!changedOwners.contains(owner))
                                            : unchangedOwners.contains(owner));
                                    if (!ownerValid) {
                                        State.DiskCacheDirty = true;
                                        continue;
                                    }
                                    if (!changedOwners.empty()) {
                                        const auto mountRoot = ExtractUnrealMountRootLower(actor);
                                        if (!mountRoot.empty() && changedOwners.contains(mountRoot)) {
                                            State.DiskCacheDirty = true;
                                            continue;
                                        }
                                    }
                                    State.DiskCachedActorOwners.emplace(actor, std::move(owner));
                                    State.DiskCachedActors.insert(std::move(actor));
                                }
                                if (!State.DiskCachedActors.empty()) {
                                    // Verify at least one vanilla building base actor class is live before
                                    // trusting the EXE+PAK-fingerprinted verified actor roster.
                                    State.BaseActorClass = ActorHelper::ResolveClass(LegacyBaseBuildingActorClassPath);
                                    State.BasePieceClass = ActorHelper::ResolveClass(BasePieceActorClassPath);
                                    State.NativeBaseActorClass = ActorHelper::ResolveClass(NativeBaseBuildingActorClassPath);
                                    State.BaseActorClassesResolved = true;
                                    State.DiskCacheReady = (State.BaseActorClass != nullptr
                                        || State.BasePieceClass != nullptr
                                        || State.NativeBaseActorClass != nullptr);
                                }
                            }
                        }
                    } catch (...) {
                        State.DiskCacheReady = false;
                    }
                }
                ActiveCatalogueBatch = &State;
            }
            ~ScopedCatalogueBatch() {
                if (State.PersistenceIdsMutated && State.Catalogue && State.SetProperty) {
                    try {
                        UECustom::FScriptSetHelper set(
                            State.SetProperty,
                            State.SetProperty->ContainerPtrToValuePtr<void>(State.Catalogue));
                        set.Rehash();
                    } catch (...) {}
                }
                if (State.DiskCacheDirty && !State.DiskCacheFingerprint.empty() && !State.DiskCachePath.empty()) {
                    try {
                        std::error_code ec;
                        std::filesystem::create_directories(State.DiskCachePath.parent_path(), ec);
                        std::vector<std::pair<std::string, std::string>> sortedOwners(
                            State.DiskCacheOwnerHashes.begin(), State.DiskCacheOwnerHashes.end());
                        std::sort(sortedOwners.begin(), sortedOwners.end());
                        std::vector<std::pair<std::string, std::string>> sortedActors;
                        sortedActors.reserve(State.DiskCachedActors.size());
                        for (const auto& p : State.DiskCachedActors) {
                            std::string owner;
                            if (const auto it = State.DiskCachedActorOwners.find(p); it != State.DiskCachedActorOwners.end()) {
                                owner = it->second;
                            }
                            sortedActors.emplace_back(std::move(owner), RC::to_string(p));
                        }
                        std::sort(sortedActors.begin(), sortedActors.end());
                        auto tmpPath = State.DiskCachePath;
                        tmpPath += L".tmp." + std::to_wstring(GetCurrentProcessId());
                        bool wrote = false;
                        {
                            std::ofstream out(tmpPath, std::ios::trunc);
                            if (out) {
                                out << "FP2:" << State.DiskCacheFingerprint << '\n';
                                for (const auto& [owner, hash] : sortedOwners) {
                                    out << "M:" << owner << '|' << hash << '\n';
                                }
                                for (const auto& [owner, actor] : sortedActors) {
                                    out << "A:" << owner << '|' << actor << '\n';
                                }
                                out.flush();
                                wrote = out.good();
                            }
                        }
                        if (!wrote || !MoveFileExW(tmpPath.c_str(), State.DiskCachePath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                            std::filesystem::remove(tmpPath, ec);
                        } else {
                            const bool isServer = PS::Storefront::IsDedicatedServer();
                            PruneStaleBuildingCacheFiles(
                                State.DiskCachePath,
                                isServer ? L"server_building-actors-v2-" : L"building-actors-v2-",
                                isServer ? L"server_building-actors-v1-" : L"building-actors-v1-",
                                3);
                        }
                    } catch (...) {}
                }
                ActiveCatalogueBatch = Previous;
            }
        };

        const UECustom::FSoftObjectPath& CachedSoftObjectPath(UObject* object, UECustom::FSoftObjectPath& scratch)
        {
            if (ActiveCatalogueBatch) {
                auto [it, inserted] = ActiveCatalogueBatch->SoftPathCache.try_emplace(object);
                if (inserted) it->second = UECustom::FSoftObjectPath(object->GetPathName());
                return it->second;
            }
            scratch = UECustom::FSoftObjectPath(object->GetPathName());
            return scratch;
        }

        bool SameSoftObject(const UECustom::FSoftObjectPtr& soft, UObject* object)
        {
            if (!object)
            {
                return false;
            }

            UECustom::FSoftObjectPath scratch;
            const auto& target = CachedSoftObjectPath(object, scratch);
            return soft.ObjectID.AssetPath.GetPackageName() == target.AssetPath.GetPackageName()
                && soft.ObjectID.AssetPath.GetAssetName() == target.AssetPath.GetAssetName();
        }

        void InitializeSoftObject(void* destination, UObject* object)
        {
            auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(destination);
            UECustom::FSoftObjectPath scratch;
            soft->ObjectID = CachedSoftObjectPath(object, scratch);
        }

        UObject* ResolveItem(const RC::StringType& reference)
        {
            if (ActiveCatalogueBatch)
            {
                if (const auto cached = ActiveCatalogueBatch->ResolvedItems.find(reference);
                    cached != ActiveCatalogueBatch->ResolvedItems.end())
                {
                    return cached->second;
                }
            }
            UObject* found = nullptr;
            if (reference.starts_with(TEXT("/")))
            {
                found = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                    nullptr, nullptr, reference.c_str(), false);
                if (!found)
                {
                    UECustom::TSoftObjectPtr<UObject> soft{
                        UECustom::FSoftObjectPath(reference) };
                    found = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
                }
            }
            else if (ActiveCatalogueBatch)
            {
                if (!ActiveCatalogueBatch->ItemsByFNameLoaded)
                {
                    ActiveCatalogueBatch->ItemsByFNameLoaded = true;
                    if (auto* itemClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                            nullptr, nullptr, ItemDataClassPath))
                    {
                        TArray<UObject*> items;
                        UECustom::UObjectGlobals::GetObjectsOfClass(itemClass, items, true);
                        ActiveCatalogueBatch->ItemsByFName.reserve(static_cast<std::size_t>(std::max(0, items.Num())));
                        for (auto* item : items)
                        {
                            if (item && !item->HasAnyFlags(static_cast<EObjectFlags>(
                                    RF_ClassDefaultObject | RF_ArchetypeObject)))
                            {
                                ActiveCatalogueBatch->ItemsByFName.try_emplace(item->GetFName(), item);
                            }
                        }
                    }
                }
                const FName referenceName(reference, FNAME_Find);
                if (referenceName != NAME_None)
                {
                    if (const auto it = ActiveCatalogueBatch->ItemsByFName.find(referenceName);
                        it != ActiveCatalogueBatch->ItemsByFName.end())
                    {
                        found = it->second;
                    }
                }
            }
            else
            {
                auto* itemClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                    nullptr, nullptr, ItemDataClassPath);
                if (itemClass)
                {
                    TArray<UObject*> items;
                    UECustom::UObjectGlobals::GetObjectsOfClass(itemClass, items, true);
                    const FName referenceName(reference, FNAME_Add);
                    for (auto* item : items)
                    {
                        if (item && item->GetFName() == referenceName
                            && !item->HasAnyFlags(static_cast<EObjectFlags>(
                                RF_ClassDefaultObject | RF_ArchetypeObject)))
                        {
                            found = item;
                            break;
                        }
                    }
                }
            }

            if (ActiveCatalogueBatch)
            {
                ActiveCatalogueBatch->ResolvedItems.emplace(reference, found);
            }
            return found;
        }

    }

    DragonWildsBuildingModLoader::DragonWildsBuildingModLoader()
        : DragonWildsModLoaderBase("buildings")
    {
        SetDisplayName(TEXT("Buildings Loader"));
    }

    void DragonWildsBuildingModLoader::OnLoad(const std::filesystem::path& loaderPath,
        const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit)
        {
            try {
                PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath,
                    [&](const nlohmann::json& data, const std::filesystem::path& source) {
                        ReadDefinitions(data, modName, PS::StructuredDiagnosticB2::Utf8Path(source));
                    });
            } catch (const std::exception& error) {
                RejectCleanup("building discovery failed for '" + RC::to_string(modName)
                    + "': " + error.what());
                throw;
            }
            return;
        }

        // GameInstanceInit application runs once in OnFinalizeLoad(GameInstanceInit)
        // so all building definitions are batched in a single ScopedCatalogueBatch
        // without repeating ApplyUnlocksToWorld() per mod.
    }

    void DragonWildsBuildingModLoader::OnAutoReload(const RC::StringType& modName,
        const std::filesystem::path& modFilePath)
    {
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            ReadDefinitions(data, modName, PS::StructuredDiagnosticB2::Utf8Path(modFilePath.filename()));
        });
        m_cookedImported=false;
        ImportCookedDefinitions();
        ApplyDefinitions();
    }

    std::vector<RC::StringType> DragonWildsBuildingModLoader::CookedReferencePaths() const
    {
        std::vector<RC::StringType> paths;
        paths.reserve(m_definitions.size());
        for (const auto& def : m_definitions)
        {
            if (def.Properties.is_object() && def.Properties.contains("$Clone")
                && def.Properties.at("$Clone").is_string())
            {
                const auto source = def.Properties.at("$Clone").get<std::string>();
                if (source.starts_with('/'))
                    paths.push_back(RC::to_generic_string(source));
            }
            else if (def.AssetPath.starts_with(TEXT("/")))
            {
                paths.push_back(def.AssetPath);
            }
        }
        try {
            for (const auto& declaration : PS::CookedPakRegistryManifest::Definitions("Buildings"))
                if (declaration.Path.starts_with('/'))
                    paths.push_back(RC::to_generic_string(declaration.Path));
        } catch (...) {}
        return paths;
    }

    void DragonWildsBuildingModLoader::ImportCookedDefinitions()
    {
        if(m_cookedImported)return;
        m_cookedImported=true;
        try{
        std::unordered_map<std::string,std::vector<size_t>> existingPaths;
        for(size_t index=0;index<m_definitions.size();++index)if(!m_definitions[index].Clone)
            existingPaths[PS::CookedPakRegistryManifest::Detail::Fold(RC::to_string(m_definitions[index].AssetPath))].push_back(index);
        std::unordered_map<UClass*, std::pair<FStrProperty*, FStrProperty*>> cookedIdentityProps;
        for(const auto& declaration:PS::CookedPakRegistryManifest::Definitions("Buildings"))try{
            const auto path=RC::to_generic_string(declaration.Path);
            auto* object=LoadObject(path);
            if(!object||!m_buildingPieceClass||!object->IsA(m_buildingPieceClass)
                ||object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed|RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization)))
                throw std::runtime_error("Cooked building is unresolved, incomplete or not BuildingPieceData: "+declaration.Path);
            auto* cls = object->GetClassPrivate();
            auto [propIt, propInserted] = cookedIdentityProps.try_emplace(cls, nullptr, nullptr);
            if (propInserted) {
                const auto resolveChecked = [&](const TCHAR* field) -> FStrProperty* {
                    auto* property = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, field));
                    if (!property || !ReflectedContract::Fits(property, cls->GetPropertiesSize())
                        || property->GetArrayDim() != 1 || property->GetElementSize() != sizeof(FString))
                        return nullptr;
                    return property;
                };
                propIt->second = {resolveChecked(TEXT("PersistenceID")), resolveChecked(TEXT("InternalName"))};
            }
            if (!propIt->second.first || !propIt->second.second)
                throw std::runtime_error("Cooked building identity field is unavailable");
            const auto id = BuildingFStringToUtf8(propIt->second.first->ContainerPtrToValuePtr<FString>(object));
            const auto name = BuildingFStringToUtf8(propIt->second.second->ContainerPtrToValuePtr<FString>(object));
            (void)PS::NativeDataFamilies::Order({{id,name,RC::to_string(object->GetName()),declaration.Path,0}});
            for(const auto& [field,actual]:{std::pair{"PersistenceID",id},std::pair{"InternalName",name}})
                if(declaration.Body.contains(field)&&declaration.Body.at(field)!=actual)
                    throw std::runtime_error("Cooked building identity assertion does not match: "+declaration.Path+" "+field);
            std::vector<Placement> targets;
            if(declaration.Body.contains("AddTo")){
                const auto& placement=declaration.Body.at("AddTo");
                for(const auto& entry:placement.is_array()?placement:nlohmann::json::array({placement}))
                    targets.push_back({entry.value("PageIndex",int32{0}),RC::to_generic_string(entry.at("Collection").get<std::string>())});
            }
            bool overridden=false;
            const auto found=existingPaths.find(PS::CookedPakRegistryManifest::Detail::Fold(declaration.Path));
            if(found!=existingPaths.end())for(const auto index:found->second){
                auto& definition=m_definitions[index];
                // Loose fields override cooked metadata; omitted fields keep the cooked defaults.
                if(!definition.UnlockAuthored)definition.Unlock=declaration.Body.value("Unlock",false);
                if(definition.InheritSourcePlacement&&!targets.empty()){
                    definition.Targets=targets;definition.InheritSourcePlacement=false;
                }
                definition.Declared=true;definition.DeclaredPersistenceID=id;
                definition.DeclaredInternalName=name;definition.DeclaredInternalNameAsserted=true;
                overridden=true;
            }
            if(!overridden){
                BuildingDefinition definition{};
                definition.SourceFile=declaration.Source;definition.Owner=RC::to_generic_string(declaration.Owner);
                definition.Key=path;definition.AssetPath=path;definition.Targets=std::move(targets);
                definition.InheritSourcePlacement=false;definition.Unlock=declaration.Body.value("Unlock",false);
                definition.Declared=true;definition.DeclaredPersistenceID=id;
                definition.DeclaredInternalName=name;definition.DeclaredInternalNameAsserted=true;
                existingPaths[PS::CookedPakRegistryManifest::Detail::Fold(declaration.Path)].push_back(m_definitions.size());
                m_definitions.push_back(std::move(definition));
            }
        }catch(const std::exception& error){
            RejectCleanup(error.what());
            PS::RegistryEnrollment::RecordDeclaration(declaration.Owner,declaration.Source,error.what());
            if(!PS::StructuredDiagnosticB3B::Report("RS-BLD-023","Error","Skipped","BuildingLoader",
                "Cooked building enrollment rejected",error.what(),declaration.Owner,declaration.Source,declaration.Path,"Validation"))
                PS::Log<LogLevel::Error>(STR("[BUILDING-ENROLLMENT][REJECTED] owner='{}' asset='{}': {}; world cleanup is deferred.\n"),
                    PS::ToWideSafe(declaration.Owner),PS::ToWideSafe(declaration.Path),PS::ToWideSafe(error.what()));
        }
        }catch(const std::exception& error){RejectCleanup(error.what());
            PS::Log<LogLevel::Error>(STR("Cooked building declarations rejected; world cleanup is deferred: {}.\n"),PS::ToWideSafe(error.what()));}
    }

    void DragonWildsBuildingModLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase)
    {
        if(phase==EEngineLifecyclePhase::GameInstanceInit)ApplyDefinitions();
    }

    bool DragonWildsBuildingModLoader::CanInitialize(
        const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsBuildingModLoader::OnInitialize()
    {
        m_buildingPieceClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, BuildingPieceClassPath);
        m_buildingPieceSubsystemClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, BuildingPieceSubsystemClassPath);
        m_progressComponentClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, ProgressComponentClassPath);

        if (!m_buildingPieceClass || !m_buildingPieceSubsystemClass
            || !m_progressComponentClass)
        {
            PS::Log<LogLevel::Error>(
                STR("Unable to initialize Building Loader: required Dominion types were not found.\n"));
            return false;
        }

        return true;
    }

    void DragonWildsBuildingModLoader::ActivateWorldRegistration()
    {
        // Do not install world-entry/world-teardown registry hooks for an
        // empty building configuration.  The loader is present in every
        // RuneSchema install, but touching the native registry is only needed
        // when at least one valid building definition was applied.
        if (m_applied.empty())
        {
            return;
        }

        RegisterHooks();
    }

    void DragonWildsBuildingModLoader::RejectCleanup(const std::string& reason)
    {
        if (m_cleanupDiscoveryFailure.empty()) m_cleanupDiscoveryFailure = reason;
    }

    std::vector<PS::WorldBuildingRegistryValidation::Expected>
    DragonWildsBuildingModLoader::CleanupExpectations(const std::unordered_set<std::string>* present,
        std::vector<std::string>* failed)
    {
        if (!PS::PSConfig::Get()->IsLoaderEnabled("buildings") || !HasInitialized())
            throw std::runtime_error("building loader is disabled or uninitialized; enabled building identities cannot be certified");
        // A rejected document or entry never became a definition, so nothing registers its pieces.
        if (!m_cleanupDiscoveryFailure.empty()
            && !PS::WorldBuildingRegistryValidation::SetAsideFailed(true, m_cleanupDiscoveryFailure, failed))
            throw std::runtime_error(m_cleanupDiscoveryFailure);
        std::vector<PS::WorldBuildingRegistryValidation::Expected> result;
        result.reserve(m_definitions.size());
        std::unordered_map<UClass*, FStrProperty*> persistenceIdFields;
        for (const auto& definition : m_definitions) {
            if(present&&definition.Declared&&!present->contains(definition.DeclaredPersistenceID))continue;
            const auto identity = Identity(definition.Owner, definition.Key);
            const auto label = "owner='" + RC::to_string(definition.Owner)
                + "' key='" + RC::to_string(definition.Key) + "'";
            if (PS::WorldBuildingRegistryValidation::SetAsideFailed(
                    m_failedDefinitions.contains(identity), label, failed)) continue;
            auto* object = GetValidBuilding(identity);
            // Frontend package changes can retire a direct export before the world refresh callback.
            if(!object&&!definition.Clone){
                auto* resolved=LoadObject(definition.AssetPath);
                if(resolved&&m_buildingPieceClass&&resolved->IsA(m_buildingPieceClass)){
                    resolved->SetRootSet();RememberBuilding(identity,resolved);object=resolved;
                }
            }
            // World preflight precedes menu application; a verified enabled object must be protected meanwhile.
            if (!object)
                throw std::runtime_error("enabled building identity is unresolved: " + label);
            auto* cls = object->GetClassPrivate();
            auto [propIt, inserted] = persistenceIdFields.try_emplace(cls, nullptr);
            if (inserted && cls)
                propIt->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceID")));
            auto* property = propIt->second;
            if (!property) throw std::runtime_error("enabled building PersistenceID field is unavailable: " + label);
            const auto id = BuildingFStringToUtf8(property->ContainerPtrToValuePtr<FString>(object));
            if (id.empty() || (definition.Declared && id != definition.DeclaredPersistenceID))
                throw std::runtime_error("enabled building cooked identity did not validate: " + label);
            if(present&&!present->contains(id))continue;
            result.push_back({ RC::to_string(definition.Owner), RC::to_string(definition.Key),
                id, reinterpret_cast<std::uintptr_t>(object) });
        }
        return result;
    }

    DragonWildsBuildingModLoader::~DragonWildsBuildingModLoader()
    {
        if (m_initGameStateCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_initGameStateCallbackId);
        if (m_unlockGameStateCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_unlockGameStateCallbackId);
        if (m_recoveryTickCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_recoveryTickCallbackId);
    }

    nlohmann::json DragonWildsBuildingModLoader::PlanToolImport(const nlohmann::json& data){
        if(!data.is_object()||data.value("schema",std::string{})!="rsdwtools.buildings.v1"||!data.contains("pieces")||!data["pieces"].is_array()||data["pieces"].empty()||data["pieces"].size()>4096)
            throw std::runtime_error("Choose an rsdwtools.buildings.v1 export with 1-4096 pieces");
        std::unordered_set<int64_t> ids;for(const auto& piece:data["pieces"]){
            if(!piece.is_object()||!piece.contains("piece_id")||!piece["piece_id"].is_number_integer()||!ids.insert(piece["piece_id"].get<int64_t>()).second)throw std::runtime_error("Prefab has missing or duplicate piece IDs; nothing saved");
        }
        nlohmann::json plan=nlohmann::json::array();ReadDefinitions(data,TEXT("runeschema"),{},&plan);
        if(plan.empty())throw std::runtime_error("Prefab could not be prepared; no placements were saved. Check RuneSchema's buildings log.");
        return plan;
    }
    void DragonWildsBuildingModLoader::ReadDefinitions(
        const nlohmann::json& data, const RC::StringType& modName, const std::string& sourceFile, nlohmann::json* plan)
    {
        if(data.is_object() && data.value("schema",std::string{})=="rsdwtools.buildings.v1") {
            if(!data.contains("pieces") || !data.at("pieces").is_array()) {
                if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-014","Error","Blocked","BuildingLoader","Missing building pieces array","The Base Builder import requires a pieces array.",RC::to_string(modName),sourceFile,{},"Validation","pieces"))
                    PS::Log<LogLevel::Error>(STR("{}: RSDW Base Builder import requires a pieces array.\n"),modName);
                return;
            }
            if(data.at("pieces").size()>4096) {
                if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-015","Error","Blocked","BuildingLoader","Building piece limit exceeded","The Base Builder import exceeds the 4096-piece safety limit.",RC::to_string(modName),sourceFile,{},"Validation","pieces"))
                    PS::Log<LogLevel::Error>(STR("{}: RSDW Base Builder import exceeds the 4096-piece safety limit.\n"),modName);
                return;
            }
            double destinationX=0,destinationY=0,destinationZ=0,layoutYaw=0;
            double sourceX=0,sourceY=0,sourceZ=0;
            bool allowDeconstruction=false,includeGhosted=false;
            std::string originMode="LocalOrigin",importMode="NativeBuildingPieces",assemblyId;
            std::unordered_set<int64_t> nativePieceIds;
            if(data.contains("RuneSchemaPlacement")) {
                const auto& placement=data.at("RuneSchemaPlacement");
                if(!placement.is_object()) {
                    PS::Log<LogLevel::Error>(STR("{}: RuneSchemaPlacement must be an object.\n"),modName);return;
                }
                const auto finite=[&](const nlohmann::json& object,const char* key,double fallback){
                    if(!object.contains(key))return fallback;
                    if(!object.at(key).is_number())throw std::runtime_error(std::string("RuneSchemaPlacement.")+key+" must be numeric");
                    const auto value=object.at(key).get<double>();
                    if(!std::isfinite(value))throw std::runtime_error(std::string("RuneSchemaPlacement.")+key+" must be finite");
                    return value;
                };
                try {
                    if(placement.contains("Location")) {
                        const auto& location=placement.at("Location");
                        if(!location.is_object())throw std::runtime_error("RuneSchemaPlacement.Location must be an object");
                        destinationX=finite(location,"X",0);destinationY=finite(location,"Y",0);destinationZ=finite(location,"Z",0);
                    }
                    if(placement.contains("Rotation")) {
                        const auto& rotation=placement.at("Rotation");
                        if(!rotation.is_object())throw std::runtime_error("RuneSchemaPlacement.Rotation must be an object");
                        layoutYaw=finite(rotation,"Yaw",0);
                    }
                    originMode=placement.value("OriginMode",originMode);
                    if(originMode!="LocalOrigin" && originMode!="BoundsCenter" && originMode!="AnchorPiece")
                        throw std::runtime_error("RuneSchemaPlacement.OriginMode must be LocalOrigin, BoundsCenter, or AnchorPiece");
                    importMode=placement.value("ImportMode",importMode);
                    if(importMode!="NativeBuildingPieces" && importMode!="StaticAssembly")
                        throw std::runtime_error("RuneSchemaPlacement.ImportMode must be NativeBuildingPieces or StaticAssembly");
                    assemblyId=placement.value("AssemblyId",std::string{});
                    if(!assemblyId.empty() && (assemblyId.size()>128 || assemblyId.find_first_not_of(
                        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")!=std::string::npos))
                        throw std::runtime_error("RuneSchemaPlacement.AssemblyId must use 1-128 letters, digits, '.', '_' or '-'");
                    if(placement.contains("NativePieceIds")) {
                        const auto& ids=placement.at("NativePieceIds");
                        if(!ids.is_array() || ids.size()>4096)
                            throw std::runtime_error("RuneSchemaPlacement.NativePieceIds must be an array of at most 4096 integers");
                        for(const auto& id:ids) {
                            if(!id.is_number_integer())throw std::runtime_error("RuneSchemaPlacement.NativePieceIds entries must be integers");
                            nativePieceIds.insert(id.get<int64_t>());
                        }
                    }
                    if(placement.contains("AllowDeconstruction")) {
                        if(!placement.at("AllowDeconstruction").is_boolean())throw std::runtime_error("RuneSchemaPlacement.AllowDeconstruction must be boolean");
                        allowDeconstruction=placement.at("AllowDeconstruction").get<bool>();
                    }
                    if(placement.contains("IncludeGhosted")) {
                        if(!placement.at("IncludeGhosted").is_boolean())throw std::runtime_error("RuneSchemaPlacement.IncludeGhosted must be boolean");
                        includeGhosted=placement.at("IncludeGhosted").get<bool>();
                    }
                } catch(const std::exception& error) {
                    PS::Log<LogLevel::Error>(STR("{}: RSDW Base Builder placement rejected: {}.\n"),modName,PS::ToWideSafe(error.what()));return;
                }
            }
            if(originMode=="BoundsCenter" && !data.at("pieces").empty()) {
                double minX=std::numeric_limits<double>::max(),minY=minX,minZ=minX;
                double maxX=std::numeric_limits<double>::lowest(),maxY=maxX,maxZ=maxX;
                bool found=false;
                for(const auto& piece:data.at("pieces"))if(piece.is_object()
                    && (!piece.contains("x")||piece.at("x").is_number())
                    && (!piece.contains("y")||piece.at("y").is_number())
                    && (!piece.contains("z")||piece.at("z").is_number())) {
                    const auto x=piece.value("x",0.0),y=piece.value("y",0.0),z=piece.value("z",0.0);found=true;
                    minX=std::min(minX,x);minY=std::min(minY,y);minZ=std::min(minZ,z);
                    maxX=std::max(maxX,x);maxY=std::max(maxY,y);maxZ=std::max(maxZ,z);
                }
                if(!found){PS::Log<LogLevel::Error>(STR("{}: BoundsCenter origin could not find any valid piece transforms.\n"),modName);return;}
                sourceX=(minX+maxX)/2;sourceY=(minY+maxY)/2;sourceZ=(minZ+maxZ)/2;
            } else if(originMode=="AnchorPiece") {
                if(!data.contains("anchor_piece_id") || !data.at("anchor_piece_id").is_number_integer()) {
                    PS::Log<LogLevel::Error>(STR("{}: AnchorPiece origin requires anchor_piece_id in the Base Builder export.\n"),modName);return;
                }
                const auto anchor=data.at("anchor_piece_id").get<int64_t>();bool found=false;
                for(const auto& piece:data.at("pieces"))if(piece.is_object() && piece.value("piece_id",int64_t{})==anchor) {
                    sourceX=piece.value("x",0.0);sourceY=piece.value("y",0.0);sourceZ=piece.value("z",0.0);found=true;break;
                }
                if(!found){PS::Log<LogLevel::Error>(STR("{}: Base Builder anchor_piece_id was not found in pieces.\n"),modName);return;}
            }
            const auto radians=layoutYaw*std::numbers::pi/180.0;
            const auto cosine=std::cos(radians),sine=std::sin(radians);
            nlohmann::json placements=nlohmann::json::array();
            nlohmann::json staticPieces=nlohmann::json::array();
            std::size_t rejected=0;
            for(const auto& piece:data.at("pieces")) try {
                if(!piece.is_object() || !piece.contains("piece_id") || !piece.at("piece_id").is_number_integer()
                    || !piece.contains("piece_data_name") || !piece.at("piece_data_name").is_string())
                    throw std::runtime_error("piece_id and piece_data_name are required");
                auto building=piece.at("piece_data_name").get<std::string>();
                constexpr std::string_view prefix="BuildingPieceData ";
                if(building.starts_with(prefix))building.erase(0,prefix.size());
                if(building.empty() || building[0]!='/')throw std::runtime_error("piece_data_name is not an Unreal asset path");
                const auto number=[&](const char* key,double fallback){
                    if(!piece.contains(key))return fallback;
                    if(!piece.at(key).is_number())throw std::runtime_error(std::string(key)+" must be numeric");
                    const auto value=piece.at(key).get<double>();
                    if(!std::isfinite(value))throw std::runtime_error(std::string(key)+" must be finite");
                    return value;
                };
                if(piece.value("is_ghosted",false) && !includeGhosted)continue;
                const auto localX=number("x",0)-sourceX,localY=number("y",0)-sourceY;
                const auto localZ=number("z",0)-sourceZ;
                const auto pieceId=piece.at("piece_id").get<int64_t>();
                const auto id=std::format("basebuilder-{}",pieceId);
                const bool native=importMode=="NativeBuildingPieces" || nativePieceIds.contains(pieceId);
                if(native) {
                    const auto worldX=destinationX+(localX*cosine-localY*sine);
                    const auto worldY=destinationY+(localX*sine+localY*cosine);
                    placements.push_back({{"Type","BuildingProp"},{"Id",id},{"Building",building},
                        {"Location",{{"X",worldX},{"Y",worldY},{"Z",destinationZ+localZ}}},
                        {"Rotation",{{"Pitch",number("pitch",0)},{"Yaw",number("yaw",0)+layoutYaw},{"Roll",number("roll",0)}}},
                        {"Scale",{{"X",number("scale_x",1)},{"Y",number("scale_y",1)},{"Z",number("scale_z",1)}}},
                        {"GroundToSurface",false},{"AllowDeconstruction",allowDeconstruction}});
                } else {
                    std::string classPath;
                    if(piece.contains("class_name") && piece.at("class_name").is_string()) {
                        classPath=piece.at("class_name").get<std::string>();
                        constexpr std::string_view classPrefix="BlueprintGeneratedClass ";
                        if(classPath.starts_with(classPrefix))classPath.erase(0,classPrefix.size());
                    }
                    staticPieces.push_back({{"PieceId",pieceId},{"Building",building},{"Class",classPath},
                        {"Location",{{"X",localX},{"Y",localY},{"Z",localZ}}},
                        {"Rotation",{{"Pitch",number("pitch",0)},{"Yaw",number("yaw",0)},{"Roll",number("roll",0)}}},
                        {"Scale",{{"X",number("scale_x",1)},{"Y",number("scale_y",1)},{"Z",number("scale_z",1)}}}});
                }
            } catch(const std::exception& error) {
                if(plan)throw;
                ++rejected;PS::Log<LogLevel::Error>(STR("{}: RSDW Base Builder piece rejected: {}.\n"),modName,PS::ToWideSafe(error.what()));
            }
            if(!staticPieces.empty()) {
                if(assemblyId.empty()) {
                    auto sourceName=data.value("name",std::string("basebuilder"));
                    assemblyId="basebuilder-assembly-";
                    for(const auto value:sourceName)assemblyId.push_back(std::isalnum(static_cast<unsigned char>(value))?value:'-');
                    if(assemblyId.size()>120)assemblyId.resize(120);
                }
                placements.push_back({{"Type","StaticAssembly"},{"Id",assemblyId},
                    {"Location",{{"X",destinationX},{"Y",destinationY},{"Z",destinationZ}}},
                    {"Rotation",{{"Pitch",0},{"Yaw",layoutYaw},{"Roll",0}}},
                    {"Scale",{{"X",1},{"Y",1},{"Z",1}}},{"GroundToSurface",false},
                    {"CollisionProfile","BlockAll"},{"Pieces",std::move(staticPieces)}});
            }
            if(plan){*plan=std::move(placements);return;}
            if(ImportPlacements && !placements.empty())ImportPlacements(placements,modName);
            else if(!placements.empty())PS::Log<LogLevel::Error>(STR("{}: RSDW Base Builder placement service is unavailable; definitions and other loaders continue.\n"),modName);
            const auto extras=(data.contains("items")&&data.at("items").is_array()?data.at("items").size():0)
                +(data.contains("actors")&&data.at("actors").is_array()?data.at("actors").size():0);
            if(extras)PS::Log<LogLevel::Warning>(STR("{}: RSDW Base Builder import skipped {} item/actor record(s); only validated building pieces are imported.\n"),modName,extras);
            PS::Log<LogLevel::Normal>(STR("{}: imported {} RSDW Base Builder placement(s); {} rejected.\n"),modName,placements.size(),rejected);
            return;
        }
        if (data.is_array())
        {
            for (const auto& entry : data) ReadDefinitions(entry, modName,sourceFile);
            return;
        }
        if (!data.is_object())
        {
            RejectCleanup("invalid building document for enabled mod '" + RC::to_string(modName) + "'");
            if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-001","Error","Skipped","BuildingLoader","Invalid building document root","A building document must contain an object or array of objects.",RC::to_string(modName),sourceFile))
                PS::Log<LogLevel::Error>(
                STR("{}: building file must contain a JSON object.\n"), modName);
            return;
        }

        if (data.contains("$Patch")) {
            ApplyPatch(data, modName,sourceFile);
            return;
        }
        for (const auto& [key, body] : data.items())
        {
            if (key.starts_with("$"))
            {
                continue;
            }

            if (!body.is_object())
            {
                RejectCleanup("invalid enabled building definition '" + RC::to_string(modName) + ":" + key + "'");
                if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-002","Error","Skipped","BuildingLoader","Invalid building definition","Each named building definition must be a JSON object.",RC::to_string(modName),sourceFile,key))
                    PS::Log<LogLevel::Error>(
                    STR("{}: Building '{}' must be a JSON object.\n"),
                    modName, RC::to_generic_string(key));
                continue;
            }

            const bool hasAsset = body.contains("Asset") && body.at("Asset").is_string();
            const bool hasClone = body.contains("$Clone") && body.at("$Clone").is_string();
            if (hasAsset == hasClone)
            {
                RejectCleanup("invalid enabled building asset declaration '" + RC::to_string(modName) + ":" + key + "'");
                if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-003","Error","Skipped","BuildingLoader","Invalid building asset reference","A building requires exactly one string Asset or $Clone reference.",RC::to_string(modName),sourceFile,key))
                    PS::Log<LogLevel::Error>(
                    STR("{}: Building '{}' requires exactly one string 'Asset' or '$Clone' path.\n"),
                    modName, RC::to_generic_string(key));
                continue;
            }

            BuildingDefinition definition{};
            definition.Owner = modName;
            definition.Key = RC::to_generic_string(key);
            definition.SourceFile = sourceFile;
            definition.Clone = hasClone;
            definition.AssetPath = RC::to_generic_string(
                body.at(hasClone ? "$Clone" : "Asset").get<std::string>());

            if (body.contains("Properties"))
            {
                if (!body.at("Properties").is_object())
                {
                    RejectCleanup("invalid building Properties for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-004","Error","Skipped","BuildingLoader","Invalid building properties","Properties must contain a JSON object.",RC::to_string(modName),sourceFile,key,"Validation","Properties"))
                        PS::Log<LogLevel::Error>(
                        STR("{}: Building '{}.Properties' must be a JSON object.\n"),
                        modName, definition.Key);
                    continue;
                }
                definition.Properties = body.at("Properties");
                bool safe = true;
                for (const auto* protectedField : {
                         "PersistenceID", "InternalName", "BuildingPieceDataIndex",
                         "Requirements" })
                {
                    if (definition.Properties.contains(protectedField))
                    {
                        RejectCleanup("protected building identity property in enabled mod '" + RC::to_string(modName) + "'");
                        if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-008","Error","Skipped","BuildingLoader","Protected building property","This property is managed by RuneSchema and cannot be authored directly.",RC::to_string(modName),sourceFile,key,"Validation",std::string("Properties.")+protectedField))
                            PS::Log<LogLevel::Error>(
                            STR("{}: Building '{}.Properties.{}' is RuneSchema-managed; use Requirements for cost and let RuneSchema assign identity/index fields.\n"),
                            modName, definition.Key,
                            RC::to_generic_string(protectedField));
                        safe = false;
                    }
                }
                if (definition.Properties.contains("BuildableActor")
                    && !definition.Properties.at("BuildableActor").is_string())
                {
                    RejectCleanup("invalid BuildableActor for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-009","Error","Skipped","BuildingLoader","Invalid BuildableActor reference","BuildableActor must be specified as a string class path.",RC::to_string(modName),sourceFile,key,"Validation","Properties.BuildableActor"))
                        PS::Log<LogLevel::Error>(
                        STR("{}: Building '{}.Properties.BuildableActor' must be a cooked Blueprint generated-class path ending in '_C'.\n"),
                        modName, definition.Key);
                    safe = false;
                }
                if (!safe) continue;
            }

            if (body.contains("Requirements"))
            {
                const auto& requirements = body.at("Requirements");
                if (!requirements.is_array())
                {
                    RejectCleanup("invalid building Requirements for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-007","Error","Skipped","BuildingLoader","Invalid building requirements","Requirements must be an array.",RC::to_string(modName),sourceFile,key,"Validation","Requirements"))
                        PS::Log<LogLevel::Error>(
                        STR("{}: Building '{}.Requirements' must be an array.\n"),
                        modName, definition.Key);
                    continue;
                }

                bool valid = true;
                for (const auto& requirement : requirements)
                {
                    if (!requirement.is_object()
                        || !requirement.contains("ItemData")
                        || !requirement.at("ItemData").is_string()
                        || !requirement.contains("Amount")
                        || !requirement.at("Amount").is_number_integer()
                        || requirement.at("Amount").get<int64_t>() <= 0)
                    {
                        valid = false;
                        break;
                    }
                }

                if (!valid)
                {
                    RejectCleanup("invalid building Requirements entries for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-010","Error","Skipped","BuildingLoader","Invalid requirement entry","Each requirement needs an ItemData string and a positive Amount.",RC::to_string(modName),sourceFile,key,"Validation","Requirements"))
                        PS::Log<LogLevel::Error>(
                        STR("{}: Building '{}.Requirements' entries require an ItemData string and positive Amount.\n"),
                        modName, definition.Key);
                    continue;
                }

                definition.Requirements = requirements;
            }

            if(body.contains("Overrides")) {
                const auto& overrides=body.at("Overrides");
                bool valid=overrides.is_object();
                for(const auto& [section,value]:overrides.items()) {
                    if(section!="Names"&&section!="Placement"&&section!="Stability"
                        &&section!="DerivedData"&&section!="Shelter"&&section!="Health"
                        &&section!="Snapping"&&section!="Processing")valid=false;
                    if(!value.is_object())valid=false;
                }
                if(overrides.contains("Names"))for(const auto& [name,value]:overrides.at("Names").items())
                    if((name!="Catalogue"&&name!="World"&&name!="Interact"&&name!="Menu")||!value.is_string()||value.get<std::string>().empty())valid=false;
                if(overrides.contains("Placement"))for(const auto& [name,value]:overrides.at("Placement").items()) {
                    if(name=="Profile")valid=valid&&value.is_string()&&!value.get<std::string>().empty();
                    else if(name=="RequiresFoundation"||name=="RequiresRoof"||name=="RequiresShelter")valid=valid&&value.is_boolean();
                    else if(name=="bAllowUserHeightModification"||name=="bAllowUserRotationModification"
                        ||name=="bCanOnlyBeSnapped"||name=="bForcePlugRotation"
                        ||name=="bCanSharePlugWithSamePieces"||name=="bCanOnlyBePlacedOnDefinedSurface"
                        ||name=="bCanOnlyBePlacedOnCertainPhysicalSurfaces"||name=="bOverrideRotationFromHitSurface"
                        ||name=="bCanOnlyBePlacedOnGround"||name=="bOverrideProjectionNormal"
                        ||name=="bShouldOffsetFromNonBuildingSurface"||name=="bAllowOverlappingWithBuildingPieces"
                        ||name=="bForceBuildingBlockerOverlapDuringPlacement"||name=="bOverrideSnappingMode")
                        valid=valid&&value.is_boolean();
                    else if(name=="MagnetizingMultiplier"||name=="OverlappingBoundsMultiplier")
                        valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>=0&&value.get<double>()<=100;
                    else if(name=="SurfaceRotationOffset"||name=="SurfacePlacementNormal"||name=="OverrideProjectionNormal"
                        ||name=="RegionBlockList")valid=valid&&value.is_object();
                    else if(name=="AcceptedPhysicalSurfaces"||name=="OverlapExceptionFilter") {
                        valid=valid&&value.is_array()&&value.size()<=128;
                        if(value.is_array())for(const auto& entry:value)valid=valid&&entry.is_string();
                    }
                    else if(name=="SnappingModeOverride")valid=valid&&value.is_string()&&!value.get<std::string>().empty();
                    else valid=false;
                }
                if(overrides.contains("Stability"))for(const auto& [name,value]:overrides.at("Stability").items()) {
                    if(name=="Profile")valid=valid&&value.is_string()&&!value.get<std::string>().empty();
                    else if(name=="MaxStability"||name=="MinStability"||name=="VerticalLoss"||name=="HorizontalLoss")
                        valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>=0&&value.get<double>()<=1000000;
                    else valid=false;
                }
                if(overrides.contains("DerivedData"))for(const auto& [name,value]:overrides.at("DerivedData").items()) {
                    if(name=="PlacementZOffset"||name=="PhysicalSurfaceExtentNeg"||name=="PhysicalSurfaceExtentPos")
                        valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>=-100000&&value.get<double>()<=100000;
                    else valid=false;
                }
                if(overrides.contains("Shelter"))for(const auto& [name,value]:overrides.at("Shelter").items()) {
                    if(name=="InteractionRequirements")valid=valid&&value.is_string()&&!value.get<std::string>().empty();
                    else if(name=="bShelterCheckedOnPlacement"||name=="bIncludeNonBuildingPartActors")valid=valid&&value.is_boolean();
                    else if(name=="RequiresRoofText"||name=="RequiresShelterText"||name=="RequiresNoRoofText"||name=="RequiresNoShelterText")valid=valid&&value.is_string();
                    else if(name=="RoofRays"||name=="ShelterRays")valid=valid&&value.is_array()&&value.size()<=128;
                    else if(name=="RoofTraceExclusionFilter"||name=="ShelterTraceExclusionFilter") {
                        valid=valid&&value.is_array()&&value.size()<=128;
                        if(value.is_array())for(const auto& entry:value)valid=valid&&entry.is_string();
                    }
                    else if(name=="SweepRayThickness"||name=="SweepRayDistance"||name=="ValidityPercentage")
                        valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>=0&&value.get<double>()<=100000;
                    else valid=false;
                }
                if(overrides.contains("Health"))for(const auto& [name,value]:overrides.at("Health").items()) {
                    if(name=="MaxHealth")valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>0&&value.get<double>()<=100000000;
                    else if(name=="bCanDie")valid=valid&&value.is_boolean();
                    else valid=false;
                }
                if(overrides.contains("Snapping"))for(const auto& [name,value]:overrides.at("Snapping").items()) {
                    if(name=="SnappingRadius"||name=="SnappingRadiusInBasicSnappingMode")
                        valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>=0&&value.get<double>()<=100000;
                    else if(name=="bUseSocketsForPlugGeneration")valid=valid&&value.is_boolean();
                    else valid=false;
                }
                if(overrides.contains("Processing"))for(const auto& [name,value]:overrides.at("Processing").items()) {
                    if(name=="Rate")valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>0&&value.get<double>()<=100;
                    else if(name=="AcceptedFuels") {
                        valid=valid&&value.is_object()&&value.contains("Mode")&&value.at("Mode").is_string();
                        if(!value.is_object())continue;
                        for(const auto& [field,unused]:value.items())if(field!="Mode"&&field!="Items")valid=false;
                        const auto mode=value.value("Mode",std::string{});
                        if(mode!="Replace"&&mode!="Append"&&mode!="Clear")valid=false;
                        if(mode=="Clear")valid=valid&&(!value.contains("Items")||(value.at("Items").is_array()&&value.at("Items").empty()));
                        else valid=valid&&value.contains("Items")&&value.at("Items").is_array()&&!value.at("Items").empty()&&value.at("Items").size()<=64;
                        if(value.contains("Items") && value.at("Items").is_array())for(const auto& item:value.at("Items"))
                            if(!item.is_string()||item.get<std::string>().empty()||item.get<std::string>().front()!='/')valid=false;
                    }
                    else if(name=="StartingFuelItem")valid=valid&&(value.is_null()||(value.is_string()&&!value.get<std::string>().empty()&&value.get<std::string>().front()=='/'));
                    else if(name=="StartingFuelCount")valid=valid&&value.is_number_integer()&&value.get<int64_t>()>=0&&value.get<int64_t>()<=100000;
                    else if(name=="MaxFuelSlots")valid=valid&&value.is_number_integer()&&value.get<int64_t>()>=0&&value.get<int64_t>()<=64;
                    else if(name=="MaxResourceSlots")valid=valid&&value.is_number_integer()&&value.get<int64_t>()>=1&&value.get<int64_t>()<=64;
                    else if(name=="InfluenceRange")valid=valid&&value.is_number()&&std::isfinite(value.get<double>())&&value.get<double>()>=0&&value.get<double>()<=100000;
                    else if(name=="IgnitesBurning"||name=="StopsWhenRecipeChanges"||name=="CanProcessBeStartedThroughUI"||name=="AutoStartProcess")valid=valid&&value.is_boolean();
                    else valid=false;
                }
                if(!valid) {
                    RejectCleanup("invalid building Overrides for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-011","Error","Skipped","BuildingLoader","Unsupported building override","An Overrides field or its value does not meet the supported contract.",RC::to_string(modName),sourceFile,key,"Validation","Overrides"))
                        PS::Log<LogLevel::Error>(STR("{}: Building '{}.Overrides' contains an unsupported field or value.\n"),modName,definition.Key);
                    continue;
                }
                definition.Overrides=overrides;
            }

            if (body.contains("Unlock"))
            {
                if (!body.at("Unlock").is_boolean())
                {
                    RejectCleanup("invalid building Unlock for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-012","Error","Skipped","BuildingLoader","Invalid building unlock","Unlock must be a JSON boolean.",RC::to_string(modName),sourceFile,key,"Validation","Unlock"))
                        PS::Log<LogLevel::Error>(
                        STR("{}: Building '{}.Unlock' must be true or false.\n"),
                        modName, definition.Key);
                    continue;
                }
                definition.Unlock = body.at("Unlock").get<bool>();
                definition.UnlockAuthored = true;
            }

            if (body.contains("AddTo"))
            {
                const auto& addTo = body.at("AddTo");
                const auto entries = addTo.is_array()
                    ? addTo : nlohmann::json::array({addTo});
                bool valid = !entries.empty();
                for (const auto& entry : entries)
                {
                    if (!entry.is_object() || !entry.contains("Collection")
                        || !entry.at("Collection").is_string()
                        || (entry.contains("PageIndex")
                            && !entry.at("PageIndex").is_number_integer()))
                    {
                        valid = false;
                        break;
                    }
                    Placement placement{};
                    placement.Collection = RC::to_generic_string(
                        entry.at("Collection").get<std::string>());
                    if (entry.contains("PageIndex"))
                        placement.PageIndex = entry.at("PageIndex").get<int32>();
                    definition.Targets.push_back(std::move(placement));
                }
                if (!valid)
                {
                    RejectCleanup("invalid building AddTo for enabled mod '" + RC::to_string(modName) + "'");
                    if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-013","Error","Skipped","BuildingLoader","Invalid building collection placement","AddTo requires Collection and an optional integer PageIndex.",RC::to_string(modName),sourceFile,key,"Validation","AddTo"))
                        PS::Log<LogLevel::Error>(
                        STR("{}: Building '{}.AddTo' requires an object (or array of objects) with a Collection string and optional integer PageIndex.\n"),
                        modName, definition.Key);
                    continue;
                }
                definition.InheritSourcePlacement = false;
            }

            auto existing = std::find_if(
                m_definitions.begin(), m_definitions.end(),
                [&](const BuildingDefinition& value) {
                    return value.Owner == definition.Owner
                        && value.Key == definition.Key;
                });

            if (existing == m_definitions.end())
            {
                m_definitions.push_back(std::move(definition));
            }
            else
            {
                *existing = std::move(definition);
            }

            m_applied.erase(Identity(modName, RC::to_generic_string(key)));
        }
    }

    void DragonWildsBuildingModLoader::ApplyPatch(
        const nlohmann::json& patch, const RC::StringType& modName,
        const std::string& sourceFile)
    {
        if (!patch.contains("$Patch") || !patch.at("$Patch").is_string()
            || !patch.contains("$Target") || !patch.at("$Target").is_object())
        {
            if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-006","Error","Blocked","BuildingLoader","Invalid building patch declaration","$Patch must identify a string target and $Target must contain an object.",RC::to_string(modName),sourceFile,"$Patch","Validation","$Target"))
                PS::Log<LogLevel::Error>(STR("{}: Building '$Patch' requires a string identity and object '$Target'.\n"), modName);
            return;
        }

        auto target = RC::to_generic_string(patch.at("$Patch").get<std::string>());
        const auto separator = target.find(TEXT(':'));
        const auto targetOwner = separator == RC::StringType::npos
            ? modName : target.substr(0, separator);
        const auto targetKey = separator == RC::StringType::npos
            ? target : target.substr(separator + 1);
        const auto displayTarget = targetOwner + TEXT(":") + targetKey;

        auto registered = std::find_if(m_definitions.begin(), m_definitions.end(),
            [&](const BuildingDefinition& definition) {
                return definition.Owner == targetOwner && definition.Key == targetKey;
            });
        if (registered == m_definitions.end())
        {
            if (!PS::StructuredDiagnosticB3B::Report("RS-BLD-005","Error","Blocked","BuildingLoader","Building patch target missing","The target building identity was not available when the patch was applied.",RC::to_string(modName),sourceFile,RC::to_string(displayTarget),"Resolution"))
                PS::Log<LogLevel::Error>(STR("{}: Building patch target '{}' was not found.\n"), modName, displayTarget);
            return;
        }

        auto candidate = *registered;
        auto* existing = &candidate;
        const auto& body = patch.at("$Target");
        for (const auto& [name, value] : body.items())
        {
            if (name == "Properties")
            {
                if (!value.is_object())
                {
                    PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.Properties' must be an object.\n"), modName, displayTarget);
                    return;
                }
                if (!existing->Properties.is_object()) existing->Properties = nlohmann::json::object();
                for (const auto& [property, propertyValue] : value.items())
                {
                    if (property == "PersistenceID" || property == "InternalName"
                        || property == "BuildingPieceDataIndex"
                        || property == "Requirements"
                        || (property == "BuildableActor" && !propertyValue.is_string()))
                    {
                        PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.Properties.{}' violates the managed clone contract.\n"),
                            modName, displayTarget, RC::to_generic_string(property));
                        return;
                    }
                    existing->Properties[property] = propertyValue;
                }
            }
            else if (name == "Requirements")
            {
                if (!value.is_array())
                {
                    PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.Requirements' must be an array.\n"), modName, displayTarget);
                    return;
                }
                existing->Requirements = value;
            }
            else if (name == "Unlock")
            {
                if (!value.is_boolean())
                {
                    PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.Unlock' must be boolean.\n"), modName, displayTarget);
                    return;
                }
                existing->Unlock = value.get<bool>();
                existing->UnlockAuthored = true;
            }
            else if (name == "AddTo")
            {
                const auto entries = value.is_array()
                    ? value : nlohmann::json::array({value});
                if (entries.empty())
                {
                    PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.AddTo' cannot be empty.\n"), modName, displayTarget);
                    return;
                }
                std::vector<Placement> placements;
                for (const auto& entry : entries)
                {
                    if (!entry.is_object() || !entry.contains("Collection")
                        || !entry.at("Collection").is_string()
                        || (entry.contains("PageIndex")
                            && !entry.at("PageIndex").is_number_integer()))
                    {
                        PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.AddTo' requires Collection strings and optional integer PageIndex values.\n"), modName, displayTarget);
                        return;
                    }
                    Placement placement{};
                    placement.Collection = RC::to_generic_string(
                        entry.at("Collection").get<std::string>());
                    if (entry.contains("PageIndex"))
                        placement.PageIndex = entry.at("PageIndex").get<int32>();
                    placements.push_back(std::move(placement));
                }
                existing->Targets = std::move(placements);
                existing->InheritSourcePlacement = false;
            }
            else if(name=="Overrides") {
                if(!value.is_object()) {
                    PS::Log<LogLevel::Error>(STR("{}: Building patch '{}.Overrides' must be an object.\n"),modName,displayTarget);
                    return;
                }
                existing->Overrides=value;
            }
            else
            {
                PS::Log<LogLevel::Error>(STR("{}: Building patch '{}' cannot change '{}'.\n"), modName, displayTarget, RC::to_generic_string(name));
                return;
            }
        }
        auto writes = body;
        if (writes.contains("Properties") && writes.at("Properties").is_object()) {
            // This loader replaces each named property, rather than recursively merging it.
            for (auto& [key, value] : writes["Properties"].items()) value = nullptr;
        }
        WarnPatchConflicts(m_patchConflicts, "buildings:" + RC::to_string(displayTarget), writes, RC::to_string(modName), false);
        m_applied.erase(Identity(existing->Owner, existing->Key));
        *registered = std::move(candidate);
    }

    void DragonWildsBuildingModLoader::ApplyDefinitions()
    {
        if (!m_catalogue)
        {
            m_catalogue = LoadObject(CataloguePath);
        }

        if (!m_catalogue)
        {
            PS::Log<LogLevel::Error>(
                STR("Buildings cannot be loaded because the default build catalogue is unavailable.\n"));
            return;
        }

        LoadResult result{};
        const auto applyStarted = std::chrono::steady_clock::now();
        std::int64_t loadUs = 0, validateUs = 0, propsUs = 0, stabilityUs = 0, catalogueUs = 0;
        std::size_t uniqueActors = 0;
        std::size_t cachedActors = 0;
        {
        PropertyHelper::ReferenceCacheScope propertyCache;
        ScopedCatalogueBatch catalogueBatch(m_catalogue);
        ScopedAsyncPrefetcher buildingPrefetcher;
        constexpr std::size_t BuildingPrefetchWindow = 128;
        std::vector<RC::StringType> piecePrefetchPaths;
        if (buildingPrefetcher.Ready()) {
            piecePrefetchPaths.reserve(m_definitions.size());
            for (const auto& def : m_definitions) {
                if (def.AssetPath.starts_with(TEXT("/")) && !m_applied.contains(Identity(def.Owner, def.Key)))
                    piecePrefetchPaths.push_back(def.AssetPath);
            }
        }
        std::size_t piecePrefetchCursor = 0;
        const auto pumpPiecePrefetch = [&](std::size_t currentIndex) {
            if (!buildingPrefetcher.Ready()) return;
            const std::size_t target = std::min(piecePrefetchPaths.size(), currentIndex + BuildingPrefetchWindow);
            while (piecePrefetchCursor < target) buildingPrefetcher.Queue(piecePrefetchPaths[piecePrefetchCursor++]);
        };
        pumpPiecePrefetch(0);

        // Cold-cache fast path: overlap loading of all uncached Blueprint BuildableActors
        // across UE5's async loader pool instead of blocking one actor at a time.
        std::vector<RC::StringType> coldActorPrefetchPaths;
        if (buildingPrefetcher.Ready() && !catalogueBatch.State.DiskCacheReady && !m_definitions.empty()) {
            std::unordered_set<RC::StringType> seenActorPaths;
            seenActorPaths.reserve(m_definitions.size());
            std::size_t scanIdx = 0;
            for (const auto& def : m_definitions) {
                pumpPiecePrefetch(++scanIdx);
                if (m_applied.contains(Identity(def.Owner, def.Key))) continue;
                RC::StringType actorPath;
                if (def.Properties.contains("BuildableActor") && def.Properties.at("BuildableActor").is_string()) {
                    actorPath = RC::to_generic_string(def.Properties.at("BuildableActor").get_ref<const std::string&>());
                } else if (def.AssetPath.starts_with(TEXT("/"))) {
                    if (auto* pieceObj = LoadObject(def.AssetPath)) {
                        auto* srcClass = pieceObj->GetClassPrivate();
                        if (srcClass) {
                            auto [it, inserted] = catalogueBatch.State.BuildableActorProps.try_emplace(srcClass, nullptr);
                            if (inserted) it->second = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(srcClass, TEXT("BuildableActor")));
                            if (auto* soft = it->second ? it->second->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(pieceObj) : nullptr;
                                soft && soft->ObjectID.AssetPath.GetPackageName() != NAME_None && soft->ObjectID.AssetPath.GetAssetName() != NAME_None) {
                                actorPath = soft->ObjectID.AssetPath.GetPackageName().ToString()
                                    + TEXT(".") + soft->ObjectID.AssetPath.GetAssetName().ToString();
                            }
                        }
                    }
                }
                if (actorPath.starts_with(TEXT("/")) && seenActorPaths.insert(actorPath).second) {
                    coldActorPrefetchPaths.push_back(std::move(actorPath));
                }
            }
        }
        std::size_t actorPrefetchCursor = 0;
        const auto pumpActorPrefetch = [&](std::size_t currentIndex) {
            if (!buildingPrefetcher.Ready() || coldActorPrefetchPaths.empty()) return;
            const std::size_t target = std::min(coldActorPrefetchPaths.size(), currentIndex + BuildingPrefetchWindow);
            while (actorPrefetchCursor < target) buildingPrefetcher.Queue(coldActorPrefetchPaths[actorPrefetchCursor++]);
        };
        pumpActorPrefetch(0);
        std::size_t defLoopIdx = 0;
        for (const auto& definition : m_definitions)
        {
            ++defLoopIdx;
            pumpPiecePrefetch(defLoopIdx);
            pumpActorPrefetch(defLoopIdx);
            const auto identity = Identity(definition.Owner, definition.Key);
            if (m_applied.contains(identity))
            {
                continue;
            }

            m_failedDefinitions.insert(identity); // Until every step below has passed.
            const auto tLoad0 = std::chrono::steady_clock::now();
            UObject* source = nullptr;
            auto* building = LoadBuilding(definition, result, &source);
            const auto tLoad1 = std::chrono::steady_clock::now();
            loadUs += std::chrono::duration_cast<std::chrono::microseconds>(tLoad1 - tLoad0).count();
            if (!building)
            {
                continue;
            }

            const auto fail = [&] {
                if (definition.Clone)
                {
                    RememberBuilding(identity,nullptr);
                    DiscardUncommittedClone(building);
                }
                result.Errors++;
            };
            const bool actorOk = ValidateBuildableActor(source, definition);
            const auto tVal1 = std::chrono::steady_clock::now();
            validateUs += std::chrono::duration_cast<std::chrono::microseconds>(tVal1 - tLoad1).count();
            if (!actorOk) { fail(); continue; }
            if (!ApplyProperties(building, definition, result)
                || !ApplyRequirements(building, definition)
                || !ApplyOverrides(building,definition,result))
            {
                propsUs += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - tVal1).count();
                fail();
                continue;
            }
            const auto tProps1 = std::chrono::steady_clock::now();
            propsUs += std::chrono::duration_cast<std::chrono::microseconds>(tProps1 - tVal1).count();

            // A source Lightweight piece embeds its vanilla mesh in cooked
            // DerivedData. A replacement actor must use the actor-backed path
            // unless the author explicitly supplies another representation.
            if (definition.Properties.contains("BuildableActor")
                && !definition.Properties.contains("RepresentationCategory"))
            {
                auto* representation = PropertyHelper::GetPropertyByName(
                    building->GetClassPrivate(), TEXT("RepresentationCategory"));
                try
                {
                    if (!representation) throw std::runtime_error(
                        "RepresentationCategory is unavailable");
                    PropertyHelper::CopyJsonValueToContainer(
                        building, representation, "ManagedActor");
                }
                catch (const std::exception& error)
                {
                    PS::Log<LogLevel::Error>(
                        STR("Building '{}': custom cooked actor could not select ManagedActor representation: {}.\n"),
                        definition.Key, PS::ToWideSafe(error.what()));
                    fail();
                    continue;
                }
            }

            const auto tStab0 = std::chrono::steady_clock::now();
            if (!EnsureStabilityProfile(building,!definition.Declared))
            {
                PS::Log<LogLevel::Error>(
                    STR("Building '{}': stability profile is unavailable.\n"),
                    definition.Key);
                fail();
                continue;
            }
            const auto tStab1 = std::chrono::steady_clock::now();
            stabilityUs += std::chrono::duration_cast<std::chrono::microseconds>(tStab1 - tStab0).count();

            if (!AddPersistenceIdentity(building))
            {
                fail();
                continue;
            }

            auto placements = definition.InheritSourcePlacement
                ? FindSourcePlacements(source) : definition.Targets;
            if (placements.empty() && !definition.Declared)
            {
                PS::Log<LogLevel::Error>(
                    STR("Building '{}': source has no default catalogue location; provide AddTo explicitly.\n"),
                    definition.Key);
                fail();
                continue;
            }
            bool placed = true;
            for (const auto& placement : placements)
                placed = AddToMenu(building, placement) && placed;
            catalogueUs += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - tStab1).count();
            if (!placed) { fail(); continue; }

            RememberBuilding(identity, building);

            if (definition.Unlock)
            {
                m_unlocks.insert(identity);
            }
            else
            {
                m_unlocks.erase(identity);
            }

            m_applied.insert(identity);
            m_failedDefinitions.erase(identity);
            result.Loaded++;
        }
        uniqueActors = catalogueBatch.State.ValidatedActorClasses.size();
        cachedActors = catalogueBatch.State.DiskCachedActorHits;
        }

        // Do not install world-entry/world-teardown registry hooks for an
        // empty building configuration.  The loader is present in every
        // RuneSchema install, but touching the native registry is only needed
        // when at least one valid building definition was applied.
        if (m_applied.empty())
        {
            PS::LoaderSummary("buildings", 0, 0, 0, 0, result.Errors);
            return;
        }

        const auto tUnlocks0 = std::chrono::steady_clock::now();
        RegisterHooks();
        TryEagerSubsystemEnrollment();
        ApplyUnlocksToWorld(nullptr, !PS::Storefront::IsDedicatedServer());
        const auto tDone = std::chrono::steady_clock::now();
        const auto totalMs = std::chrono::duration_cast<std::chrono::milliseconds>(tDone - applyStarted).count();
        if (totalMs >= 50)
        {
            const auto unlocksMs = std::chrono::duration_cast<std::chrono::milliseconds>(tDone - tUnlocks0).count();
            PS::ConsolidatedLog<LogLevel::Normal>(STR(
                "[RuneSchema] [summary] Timing (Buildings): load={}ms, validate={}ms, props={}ms, stability={}ms, catalogue={}ms, unlocks={}ms (loaded={}, unique_actors={}, cached_actors={}).\n"),
                loadUs / 1000, validateUs / 1000, propsUs / 1000, stabilityUs / 1000, catalogueUs / 1000, unlocksMs, result.Loaded, uniqueActors, cachedActors);
        }

        if (result.Loaded || result.Errors)
        {
            PS::LoaderSummary("buildings", result.Loaded,
                result.Loaded, 0, 0, result.Errors);
        }
    }

    UObject* DragonWildsBuildingModLoader::LoadBuilding(
        const BuildingDefinition& definition, LoadResult& result, UObject** sourceOut)
    {
        const auto identity = Identity(definition.Owner, definition.Key);
        if (auto* cached = GetValidBuilding(identity))
        {
            if (sourceOut) *sourceOut = LoadObject(definition.AssetPath);
            return cached;
        }

        auto* source = LoadObject(definition.AssetPath);
        if (sourceOut) *sourceOut = source;
        if (!source || !source->IsA(m_buildingPieceClass))
        {
            PS::Log<LogLevel::Error>(
                STR("{}: Building '{}' source '{}' resolved as '{}' instead of BuildingPieceData.\n"),
                definition.Owner, definition.Key, definition.AssetPath,
                source && source->GetClassPrivate()
                    ? source->GetClassPrivate()->GetPathName()
                    : TEXT("<unresolved>"));
            result.Errors++;
            return nullptr;
        }

        PS::Log<LogLevel::Verbose>(
            STR("{}: Building '{}' source resolved as '{}'.\n"),
            definition.Owner, definition.Key, source->GetClassPrivate()->GetPathName());

        auto* building = definition.Clone
            ? CloneBuilding(source, definition.Owner, definition.Key)
            : source;
        if (!building || !building->IsA(m_buildingPieceClass))
        {
            PS::Log<LogLevel::Error>(
                STR("{}: Building '{}' clone did not produce a BuildingPieceData object; resolved as '{}'.\n"),
                definition.Owner, definition.Key,
                building && building->GetClassPrivate()
                    ? building->GetClassPrivate()->GetPathName()
                    : TEXT("<unresolved>"));
            result.Errors++;
            return nullptr;
        }

        if(definition.Declared) {
            auto* cls = building->GetClassPrivate();
            FStrProperty* id = nullptr;
            FStrProperty* name = nullptr;
            if (ActiveCatalogueBatch && cls) {
                auto [itId, insId] = ActiveCatalogueBatch->PersistenceIdProps.try_emplace(cls, nullptr);
                if (insId) itId->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceID")));
                id = itId->second;
                auto [itName, insName] = ActiveCatalogueBatch->InternalNameProps.try_emplace(cls, nullptr);
                if (insName) itName->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("InternalName")));
                name = itName->second;
            } else if (cls) {
                id = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceID")));
                name = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("InternalName")));
            }
            const auto actualId = id ? BuildingFStringToUtf8(id->ContainerPtrToValuePtr<FString>(building)) : std::string{};
            const auto actualName = name ? BuildingFStringToUtf8(name->ContainerPtrToValuePtr<FString>(building)) : std::string{};
            if(actualId!=definition.DeclaredPersistenceID || actualName.empty()
                || (definition.DeclaredInternalNameAsserted && actualName!=definition.DeclaredInternalName)) {
                PS::Log<LogLevel::Error>(STR("{}: Building declaration '{}' does not match its cooked PersistenceID/InternalName.\n"),
                    definition.Owner,definition.AssetPath);
                result.Errors++;
                return nullptr;
            }
        }

        building->SetRootSet();
        RememberBuilding(identity,building);
        PS::Log<LogLevel::Verbose>(
            STR("[BUILDING-ASSET][RETAINED] owner='{}' key='{}' configured='{}' object='{}' class='{}' root={} mode={}.\n"),
            definition.Owner,definition.Key,definition.AssetPath,building->GetPathName(),
            building->GetClassPrivate()->GetPathName(),building->IsRootSet(),
            definition.Clone?TEXT("clone"):TEXT("direct"));
        return building;
    }

    UObject* DragonWildsBuildingModLoader::GetValidBuilding(const RC::StringType& identity)
    {
        const auto found=m_buildingHandles.find(identity);
        if(found!=m_buildingHandles.end())if(auto* object=found->second.Get())return object;

        // StaticDuplicateObject can assign/finalize an FUObject serial after a
        // transient clone is rooted. Recover only when the exact retained
        // pointer still occupies its original slot and remains rooted. The
        // slot check happens before the raw token is dereferenced.
        const auto retained=m_buildings.find(identity);
        const auto indexed=m_buildingIndices.find(identity);
        if(retained==m_buildings.end()||indexed==m_buildingIndices.end())return nullptr;
        auto* slot=indexed->second>=0?FUObjectArray::IndexToObject(indexed->second):nullptr;
        if(!slot||slot->GetUObject()!=retained->second)return nullptr;
        auto* object=retained->second;
        if(!object->IsRootSet()||!m_buildingPieceClass||!object->IsA(m_buildingPieceClass))return nullptr;
        auto& refreshed=m_buildingHandles[identity];
        refreshed.Assign(object);
        if(refreshed.Get()!=object)return nullptr;
        PS::Log<LogLevel::Verbose>(
            STR("[BUILDING-ASSET][HANDLE-REFRESH] object='{}' retained_slot={} root=true.\n"),
            object->GetPathName(),indexed->second);
        return object;
    }

    void DragonWildsBuildingModLoader::RememberBuilding(
        const RC::StringType& identity,UObject* object)
    {
        if(!object){
            m_buildings.erase(identity);
            m_buildingIndices.erase(identity);
            m_buildingHandles.erase(identity);
            return;
        }
        const auto index=object->GetInternalIndex();
        auto* slot=index>=0?FUObjectArray::IndexToObject(index):nullptr;
        if(!slot||slot->GetUObject()!=object)
            throw std::runtime_error("Building retention slot is unavailable");
        m_buildings[identity]=object;
        m_buildingIndices[identity]=index;
        m_buildingHandles[identity]=PS::WeakObjectHandle(object);
    }

    bool DragonWildsBuildingModLoader::RefreshBuildingReferencesForWorld()
    {
        bool valid=true;
        std::unordered_map<UClass*, std::pair<FStrProperty*, FStrProperty*>> worldIdentityProps;
        for(const auto& definition:m_definitions)
        {
            const auto identity=Identity(definition.Owner,definition.Key);
            if(!m_applied.contains(identity))continue;
            auto* previous=GetValidBuilding(identity);
            UObject* object=previous;
            if(definition.Clone)
            {
                if(!object)
                {
                    PS::Log<LogLevel::Error>(
                        STR("[BUILDING-ASSET][INVALID] owner='{}' key='{}' clone lifetime was lost; registration refused.\n"),
                        definition.Owner,definition.Key);
                    valid=false;
                    continue;
                }
            }
            else
            {
                // A direct cooked export is package-owned. Resolve its stable
                // asset path at every world boundary instead of trusting a raw
                // pointer retained across frontend/world package activity.
                object=LoadObject(definition.AssetPath);
                if(!object||!m_buildingPieceClass||!object->IsA(m_buildingPieceClass))
                {
                    PS::Log<LogLevel::Error>(
                        STR("[BUILDING-ASSET][INVALID] owner='{}' key='{}' configured='{}' could not be re-resolved as BuildingPieceData.\n"),
                        definition.Owner,definition.Key,definition.AssetPath);
                    RememberBuilding(identity,nullptr);
                    valid=false;
                    continue;
                }
                object->SetRootSet();
                RememberBuilding(identity,object);
            }

            // From this point on the object came from a current weak handle or
            // a fresh synchronous resolve; no stale raw pointer is dereferenced.
            auto* type=object->GetClassPrivate();
            FStrProperty* idProperty = nullptr;
            FStrProperty* nameProperty = nullptr;
            if (type) {
                auto [propIt, propIns] = worldIdentityProps.try_emplace(type, nullptr, nullptr);
                if (propIns) {
                    propIt->second.first = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(type, TEXT("PersistenceID")));
                    propIt->second.second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(type, TEXT("InternalName")));
                }
                idProperty = propIt->second.first;
                nameProperty = propIt->second.second;
            }
            if(!idProperty||!nameProperty)
            {
                PS::Log<LogLevel::Error>(
                    STR("[BUILDING-ASSET][INVALID] owner='{}' key='{}' object='{}' lacks PersistenceID/InternalName after world resolve.\n"),
                    definition.Owner,definition.Key,object->GetPathName());
                valid=false;
                continue;
            }
            const auto persistence=BuildingFStringToUtf8(idProperty->ContainerPtrToValuePtr<FString>(object));
            const auto internal=BuildingFStringToUtf8(nameProperty->ContainerPtrToValuePtr<FString>(object));
            if(persistence.empty()||internal.empty()
                || (definition.Declared&&persistence!=definition.DeclaredPersistenceID)
                || (definition.DeclaredInternalNameAsserted&&internal!=definition.DeclaredInternalName))
            {
                PS::Log<LogLevel::Error>(
                    STR("[BUILDING-ASSET][INVALID] owner='{}' key='{}' cooked identity changed: PersistenceID='{}' InternalName='{}'.\n"),
                    definition.Owner,definition.Key,PS::ToWideSafe(persistence.c_str()),PS::ToWideSafe(internal.c_str()));
                valid=false;
                continue;
            }
            PS::Log<LogLevel::Verbose>(
                STR("[BUILDING-ASSET][WORLD] owner='{}' key='{}' configured='{}' object='{}' class='{}' action={} root={} PersistenceID='{}' InternalName='{}'.\n"),
                definition.Owner,definition.Key,definition.AssetPath,object->GetPathName(),type->GetPathName(),
                previous==object?TEXT("reused"):TEXT("re-resolved"),object->IsRootSet(),
                PS::ToWideSafe(persistence.c_str()),PS::ToWideSafe(internal.c_str()));
        }
        return valid;
    }

    UObject* DragonWildsBuildingModLoader::CloneBuilding(
        UObject* source, const RC::StringType& owner, const RC::StringType& key)
    {
        if (!source || !source->GetClassPrivate()) return nullptr;
        UObject* transientPackage = (ActiveCatalogueBatch && ActiveCatalogueBatch->TransientPackage)
            ? ActiveCatalogueBatch->TransientPackage
            : UECustom::UObjectGlobals::StaticFindObject(
                nullptr, nullptr, TEXT("/Engine/Transient"), false);
        if (!transientPackage) return nullptr;
        if (ActiveCatalogueBatch) ActiveCatalogueBatch->TransientPackage = transientPackage;

        static uint32 sequence = 0;
        const auto name = std::format(STR("RuneSchemaBuilding_{}_{}"), key, ++sequence);
        auto* sourceClass = source->GetClassPrivate();
        FStaticConstructObjectParameters params(sourceClass, transientPackage);
        params.Name = FName(name, FNAME_Add);
        params.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
        auto* created = UObjectGlobals::StaticConstructObject<UObject*>(params);
        if (!created) return nullptr;

        constexpr std::uint64_t unsafeFlags =
            CPF_Transient | CPF_DuplicateTransient | CPF_NonPIEDuplicateTransient
            | CPF_InstancedReference | CPF_ContainsInstancedReference
            | CPF_Deprecated | CPF_EditorOnly;
        const auto copyClassProperties = [&](UClass* cls, UObject* dst, UObject* src) -> std::size_t {
            if (ActiveCatalogueBatch) {
                auto [it, inserted] = ActiveCatalogueBatch->CopyableProperties.try_emplace(cls);
                if (inserted) {
                    for (auto* property : TFieldRange<FProperty>(cls, EFieldIterationFlags::Default)) {
                        if (!property || property->HasAnyPropertyFlags(unsafeFlags)) continue;
                        it->second.push_back(property);
                    }
                }
                for (auto* property : it->second) property->CopyCompleteValue_InContainer(dst, src);
                return it->second.size();
            }
            std::size_t count = 0;
            for (auto* property : TFieldRange<FProperty>(cls, EFieldIterationFlags::Default)) {
                if (!property || property->HasAnyPropertyFlags(unsafeFlags)) continue;
                property->CopyCompleteValue_InContainer(dst, src);
                ++count;
            }
            return count;
        };
        const std::size_t copied = copyClassProperties(sourceClass, created, source);

        // BuildingPieceData points at a shared cooked DerivedData asset.  A
        // placement override must never rewrite that shared object because it
        // would also change the vanilla source and every other piece using it.
        // Give every RuneSchema clone a private transient copy instead.
        UObject* privateDerived = nullptr;
        FSoftObjectProperty* derivedPropertyField = nullptr;
        if (ActiveCatalogueBatch) {
            auto [it, inserted] = ActiveCatalogueBatch->DerivedDataProps.try_emplace(sourceClass, nullptr);
            if (inserted) {
                for (const auto* field : { TEXT("DerivedData"), TEXT("BuildingPieceDerivedData") }) {
                    if (auto* prop = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(sourceClass, field))) {
                        it->second = prop;
                        break;
                    }
                }
            }
            derivedPropertyField = it->second;
        } else {
            for (const auto* field : { TEXT("DerivedData"), TEXT("BuildingPieceDerivedData") }) {
                if (auto* prop = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(sourceClass, field))) {
                    derivedPropertyField = prop;
                    break;
                }
            }
        }
        if (derivedPropertyField)
        {
            auto* sourceSoft = derivedPropertyField->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(source);
            if (sourceSoft && sourceSoft->ObjectID.AssetPath.GetPackageName() != NAME_None)
            {
                auto* sourceDerived = LoadObject(sourceSoft->ObjectID.AssetPath.GetPackageName().ToString()
                    + TEXT(".") + sourceSoft->ObjectID.AssetPath.GetAssetName().ToString());
                if (sourceDerived && sourceDerived->GetClassPrivate())
                {
                    FStaticConstructObjectParameters derivedParams(sourceDerived->GetClassPrivate(), transientPackage);
                    derivedParams.Name = FName(name + TEXT("_DerivedData"), FNAME_Add);
                    derivedParams.SetFlags = static_cast<EObjectFlags>(RF_Public | RF_Standalone | RF_Transactional);
                    privateDerived = UObjectGlobals::StaticConstructObject<UObject*>(derivedParams);
                    if (privateDerived)
                    {
                        copyClassProperties(sourceDerived->GetClassPrivate(), privateDerived, sourceDerived);
                        for (const auto* derivedField : {
                                 TEXT("PlugVisualizationComponentTemplate"),
                                 TEXT("NativeComponents"),
                                 TEXT("EntityRepresentation") })
                        {
                            if (auto* prop = PropertyHelper::GetPropertyByName(
                                    sourceDerived->GetClassPrivate(), derivedField))
                            {
                                if (prop->HasAnyPropertyFlags(unsafeFlags))
                                {
                                    prop->CopyCompleteValue_InContainer(privateDerived, sourceDerived);
                                }
                            }
                        }
                        InitializeSoftObject(derivedPropertyField->ContainerPtrToValuePtr<void>(created), privateDerived);
                    }
                }
            }
        }

        const auto stableIdentity = std::format(STR("RuneSchema:{}:{}"), owner, key);
        const auto stableIdentityUtf8 = RC::to_string(stableIdentity);
        auto* createdClass = created->GetClassPrivate();
        FProperty* persistenceProp = nullptr;
        FProperty* internalProp = nullptr;
        if (ActiveCatalogueBatch && createdClass) {
            auto [itId, insId] = ActiveCatalogueBatch->PersistenceIdProps.try_emplace(createdClass, nullptr);
            if (insId) itId->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(createdClass, TEXT("PersistenceID")));
            persistenceProp = itId->second;
            auto [itName, insName] = ActiveCatalogueBatch->InternalNameProps.try_emplace(createdClass, nullptr);
            if (insName) itName->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(createdClass, TEXT("InternalName")));
            internalProp = itName->second;
        }
        if (!persistenceProp) persistenceProp = PropertyHelper::GetPropertyByName(createdClass, TEXT("PersistenceID"));
        if (!internalProp) internalProp = PropertyHelper::GetPropertyByName(createdClass, TEXT("InternalName"));
        if (persistenceProp) PropertyHelper::CopyJsonValueToContainer(created, persistenceProp, stableIdentityUtf8);
        if (internalProp) PropertyHelper::CopyJsonValueToContainer(created, internalProp, stableIdentityUtf8);
        if (!created->IsA(sourceClass) || !persistenceProp || !internalProp)
        {
            PS::Log<LogLevel::Error>(
                STR("{}: cloned building '{}' failed post-copy type/identity validation; resolved as '{}'.\n"),
                owner, key,
                created->GetClassPrivate()
                    ? created->GetClassPrivate()->GetPathName()
                    : TEXT("<unresolved>"));
            return nullptr;
        }
        created->SetRootSet();
        if(privateDerived) {
            privateDerived->SetRootSet();
            m_createdBuildings.push_back(privateDerived);
        }
        m_createdBuildings.push_back(created);
        PS::Log<LogLevel::Verbose>(
            STR("{}: cloned building '{}' as '{}' using {} reflected properties.\n"),
            owner, source->GetPathName(), created->GetPathName(), copied);
        return created;
    }

    namespace {
        int EffectiveRepresentationCategory(
            UObject* source,
            const nlohmann::json& properties,
            bool& hasExplicitRepresentation)
        {
            hasExplicitRepresentation = false;
            if (properties.is_object() && properties.contains("RepresentationCategory"))
            {
                hasExplicitRepresentation = true;
                const auto& value = properties.at("RepresentationCategory");
                if (value.is_number_integer()) return value.get<int>();
                if (value.is_string())
                {
                    auto text = value.get<std::string>();
                    if (const auto sep = text.rfind("::"); sep != std::string::npos)
                        text = text.substr(sep + 2);
                    if (text == "IndividuallyReplicatedAndPersistedActor") return 0;
                    if (text == "Lightweight") return 1;
                    if (text == "ManagedActor") return 2;
                    if (text == "InstancedMesh") return 3;
                }
                return -1;
            }
            if (properties.is_object() && properties.contains("BuildableActor"))
            {
                // Replacing BuildableActor without an explicit RepresentationCategory
                // switches the piece onto the actor-backed ManagedActor path.
                return 2;
            }
            if (!source || !source->GetClassPrivate()) return -1;
            auto* cls = source->GetClassPrivate();
            FProperty* prop = nullptr;
            if (ActiveCatalogueBatch)
            {
                auto [it, inserted] = ActiveCatalogueBatch->RepresentationCategoryProps.try_emplace(cls, nullptr);
                if (inserted) it->second = PropertyHelper::GetPropertyByName(cls, TEXT("RepresentationCategory"));
                prop = it->second;
            }
            else
            {
                prop = PropertyHelper::GetPropertyByName(cls, TEXT("RepresentationCategory"));
            }
            if (!prop) return -1;
            if (auto* enumProp = CastField<FEnumProperty>(prop))
            {
                if (auto* underlying = enumProp->GetUnderlyingProperty())
                    return static_cast<int>(underlying->GetSignedIntPropertyValue(
                        prop->ContainerPtrToValuePtr<void>(source)));
            }
            if (auto* numericProp = CastField<FNumericProperty>(prop))
            {
                return static_cast<int>(numericProp->GetSignedIntPropertyValue(
                    prop->ContainerPtrToValuePtr<void>(source)));
            }
            return -1;
        }
    }

    bool DragonWildsBuildingModLoader::ValidateLightweightPiece(
        UObject* source, const BuildingDefinition& definition)
    {
        if (!source || !source->GetClassPrivate()) return false;
        RC::StringType derivedPath;
        if (definition.Properties.is_object() && definition.Properties.contains("DerivedData")
            && definition.Properties.at("DerivedData").is_string())
        {
            derivedPath = RC::to_generic_string(definition.Properties.at("DerivedData").get<std::string>());
        }
        else
        {
            auto* srcClass = source->GetClassPrivate();
            FSoftObjectProperty* derivedProp = nullptr;
            if (ActiveCatalogueBatch)
            {
                auto [it, inserted] = ActiveCatalogueBatch->DerivedDataProps.try_emplace(srcClass, nullptr);
                if (inserted)
                {
                    for (const auto* field : { TEXT("DerivedData"), TEXT("BuildingPieceDerivedData") })
                    {
                        if (auto* prop = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(srcClass, field)))
                        {
                            it->second = prop;
                            break;
                        }
                    }
                }
                derivedProp = it->second;
            }
            else
            {
                for (const auto* field : { TEXT("DerivedData"), TEXT("BuildingPieceDerivedData") })
                {
                    if (auto* prop = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(srcClass, field)))
                    {
                        derivedProp = prop;
                        break;
                    }
                }
            }
            if (derivedProp)
            {
                auto* soft = derivedProp->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(source);
                if (soft && soft->ObjectID.AssetPath.GetPackageName() != NAME_None
                    && soft->ObjectID.AssetPath.GetAssetName() != NAME_None)
                {
                    derivedPath = soft->ObjectID.AssetPath.GetPackageName().ToString()
                        + TEXT(".") + soft->ObjectID.AssetPath.GetAssetName().ToString();
                }
            }
        }
        if (derivedPath.empty())
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}': Lightweight/Instanced building piece has no DerivedData asset.\n"),
                definition.Key);
            return false;
        }
        auto* derived = LoadObject(derivedPath);
        if (!derived || derived->HasAnyFlags(static_cast<EObjectFlags>(
                RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad)))
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}': Lightweight/Instanced DerivedData '{}' could not be resolved.\n"),
                definition.Key, derivedPath);
            return false;
        }
        PS::Log<LogLevel::Verbose>(
            STR("[BUILDING-LIGHTWEIGHT][VERIFIED] owner='{}' key='{}' derived='{}'.\n"),
            definition.Owner, definition.Key, derived->GetPathName());
        return true;
    }

    bool DragonWildsBuildingModLoader::ValidateBuildableActor(
        UObject* source, const BuildingDefinition& definition)
    {
        RC::StringType path;
        FName actorPackageName = NAME_None;
        if (definition.Properties.contains("BuildableActor"))
        {
            if (!definition.Clone)
            {
                PS::Log<LogLevel::Error>(
                    STR("Building '{}': BuildableActor replacement requires '$Clone'; mutating a shared native data asset is refused.\n"),
                    definition.Key);
                return false;
            }
            path = RC::to_generic_string(
                definition.Properties.at("BuildableActor").get<std::string>());
            if (const auto dot = path.find(TEXT('.')); dot != RC::StringType::npos && dot > 0)
            {
                actorPackageName = FName(path.substr(0, dot), FNAME_Find);
            }
        }
        else
        {
            bool explicitRep = false;
            const int repCategory = EffectiveRepresentationCategory(source, definition.Properties, explicitRep);
            if (repCategory == 1 || repCategory == 3)
            {
                // Lightweight (1) and InstancedMesh (3) pieces render and simulate
                // through DerivedData + GlobalBuildingManager/CellBuildingManager
                // without spawning a Blueprint actor; skip synchronous actor class loads.
                return ValidateLightweightPiece(source, definition);
            }
            FSoftObjectProperty* property = nullptr;
            if (source) {
                auto* srcClass = source->GetClassPrivate();
                if (ActiveCatalogueBatch && srcClass) {
                    auto [it, inserted] = ActiveCatalogueBatch->BuildableActorProps.try_emplace(srcClass, nullptr);
                    if (inserted) it->second = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(srcClass, TEXT("BuildableActor")));
                    property = it->second;
                } else if (srcClass) {
                    property = CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(srcClass, TEXT("BuildableActor")));
                }
            }
            auto* soft = property
                ? property->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(source) : nullptr;
            if (!soft || soft->ObjectID.AssetPath.GetPackageName() == NAME_None
                || soft->ObjectID.AssetPath.GetAssetName() == NAME_None)
            {
                PS::Log<LogLevel::Error>(STR("Building '{}': baked BuildableActor is empty.\n"), definition.Key);
                return false;
            }
            actorPackageName = soft->ObjectID.AssetPath.GetPackageName();
            path = actorPackageName.ToString()
                + TEXT(".") + soft->ObjectID.AssetPath.GetAssetName().ToString();
        }
        if (source && ActiveCatalogueBatch && ActiveCatalogueBatch->DiskCacheReady
            && ActiveCatalogueBatch->DiskCachedActors.contains(path)
            && !UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, path.c_str(), false))
        {
            ++ActiveCatalogueBatch->DiskCachedActorHits;
            return true;
        }
        if (source && ActiveCatalogueBatch) {
            if (const auto cached = ActiveCatalogueBatch->ValidatedActorClasses.find(path);
                cached != ActiveCatalogueBatch->ValidatedActorClasses.end()) {
                auto* defaults = cached->second ? cached->second->GetClassDefaultObject().Get() : nullptr;
                if (defaults && !defaults->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad
                    | RF_NeedPostLoad | RF_NeedInitialization))) {
                    return true;
                }
            }
        }
        auto* actorClass = ActorHelper::ResolveClass(path);
        UClass* legacyBaseClass = nullptr;
        UClass* basePieceClass = nullptr;
        UClass* nativeBaseClass = nullptr;
        if (ActiveCatalogueBatch && ActiveCatalogueBatch->BaseActorClassesResolved) {
            legacyBaseClass = ActiveCatalogueBatch->BaseActorClass;
            basePieceClass = ActiveCatalogueBatch->BasePieceClass;
            nativeBaseClass = ActiveCatalogueBatch->NativeBaseActorClass;
        } else {
            legacyBaseClass = ActorHelper::ResolveClass(LegacyBaseBuildingActorClassPath);
            basePieceClass = ActorHelper::ResolveClass(BasePieceActorClassPath);
            nativeBaseClass = ActorHelper::ResolveClass(NativeBaseBuildingActorClassPath);
            if (ActiveCatalogueBatch) {
                ActiveCatalogueBatch->BaseActorClass = legacyBaseClass;
                ActiveCatalogueBatch->BasePieceClass = basePieceClass;
                ActiveCatalogueBatch->NativeBaseActorClass = nativeBaseClass;
                ActiveCatalogueBatch->BaseActorClassesResolved = true;
            }
        }
        const bool anyBaseResolved = (legacyBaseClass != nullptr || basePieceClass != nullptr || nativeBaseClass != nullptr);
        const bool matchesHierarchy = actorClass && anyBaseResolved
            && ((legacyBaseClass && actorClass->IsChildOf(legacyBaseClass))
                || (basePieceClass && actorClass->IsChildOf(basePieceClass))
                || (nativeBaseClass && actorClass->IsChildOf(nativeBaseClass)));
        if (!source || !actorClass || !matchesHierarchy
            || ActorHelper::IsAbstract(actorClass))
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}': cooked BuildableActor '{}' must resolve to a concrete BP_BaseBuilding_BaseActor or BP_BasePiece child. Ensure the mod pak is mounted on server and every client.\n"),
                definition.Key, path);
            return false;
        }

        bool binding = false;
        for (const auto* name : {
                 TEXT("BuildingPieceData"), TEXT("BuildingData"),
                 TEXT("BuildingPiece"), TEXT("BuildingPieceDataIndex") })
        {
            auto* property = PropertyHelper::GetPropertyByName(actorClass, name);
            if (CastField<FObjectProperty>(property)
                || CastField<FSoftObjectProperty>(property)
                || (CastField<FNumericProperty>(property)
                    && CastField<FNumericProperty>(property)->IsInteger()))
            {
                binding = true;
                break;
            }
        }
        auto* defaults = actorClass->GetClassDefaultObject().Get();
        if (!binding || !defaults
            || defaults->HasAnyFlags(static_cast<EObjectFlags>(
                RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad
                | RF_NeedPostLoad | RF_NeedInitialization)))
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}': cooked BuildableActor '{}' has no usable BuildingPieceData binding/default object.\n"),
                definition.Key, path);
            return false;
        }
        if (ActiveCatalogueBatch) {
            ActiveCatalogueBatch->ValidatedActorClasses.emplace(path, actorClass);
            const auto ownerLower = LowerAsciiCopy(RC::to_string(definition.Owner));
            const bool inserted = ActiveCatalogueBatch->DiskCachedActors.insert(path).second;
            auto& storedOwner = ActiveCatalogueBatch->DiskCachedActorOwners[path];
            if (inserted || storedOwner != ownerLower) {
                storedOwner = ownerLower;
                ActiveCatalogueBatch->DiskCacheDirty = true;
            }
        }
        PS::Log<LogLevel::Verbose>(
            STR("[BUILDING-MATERIALIZATION][VERIFIED] owner='{}' key='{}' actor='{}' class='{}' concrete=true binding=true.\n"),
            definition.Owner, definition.Key, path, actorClass->GetPathName());
        return true;
    }

    bool DragonWildsBuildingModLoader::ApplyProperties(
        UObject* building, const BuildingDefinition& definition, LoadResult& result)
    {
        if (definition.Properties.is_null() || definition.Properties.empty()) return true;
        bool valid = true;
        auto* cls = building->GetClassPrivate();
        auto* propMap = (ActiveCatalogueBatch && cls)
            ? &ActiveCatalogueBatch->PropertyLookupByClass[cls] : nullptr;
        for (const auto& [name, value] : definition.Properties.items())
        {
            auto propertyName = RC::to_generic_string(name);
            FProperty* property = nullptr;
            if (propMap)
            {
                auto [it, inserted] = propMap->try_emplace(propertyName, nullptr);
                if (inserted) it->second = PropertyHelper::GetPropertyByName(cls, propertyName);
                property = it->second;
            }
            else
            {
                property = PropertyHelper::GetPropertyByName(cls, propertyName);
            }
            if (!property)
            {
                PS::Log<LogLevel::Error>(
                    STR("Building '{}': property '{}' was not found.\n"),
                    definition.Key, propertyName);
                result.Errors++;
                valid = false;
                continue;
            }

            try
            {
                PropertyHelper::CopyJsonValueToContainer(building, property, value);
            }
            catch (const std::exception& error)
            {
                PS::Log<LogLevel::Error>(
                    STR("Building '{}': failed to set '{}': {}\n"),
                    definition.Key, propertyName, PS::ToWideSafe(error.what()));
                result.Errors++;
                valid = false;
            }
        }
        return valid;
    }

    bool DragonWildsBuildingModLoader::ApplyOverrides(
        UObject* building,const BuildingDefinition& definition,LoadResult& result)
    {
        if(definition.Overrides.is_null()||definition.Overrides.empty())return true;
        const auto fail=[&](const std::string& message) {
            ++result.Errors;
            PS::Log<LogLevel::Error>(STR("Building '{}': override rejected: {}.\n"),
                definition.Key,PS::ToWideSafe(message.c_str()));
            return false;
        };
        const auto writeText=[&](UObject* object,const TCHAR* field,const std::string& value)->bool {
            auto* property=object?CastField<FTextProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),field)):nullptr;
            if(!property)return false;
            PropertyHelper::CopyJsonValueToContainer(object,property,nlohmann::json(value));
            return true;
        };
        const auto getActorSoftPath=[&]() -> RC::StringType {
            auto* cls=building?building->GetClassPrivate():nullptr;
            FSoftObjectProperty* property=nullptr;
            if(ActiveCatalogueBatch&&cls) {
                auto [it,ins]=ActiveCatalogueBatch->BuildableActorProps.try_emplace(cls,nullptr);
                if(ins)it->second=CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(cls,TEXT("BuildableActor")));
                property=it->second;
            } else if(cls) {
                property=CastField<FSoftObjectProperty>(PropertyHelper::GetPropertyByName(cls,TEXT("BuildableActor")));
            }
            auto* soft=property?property->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(building):nullptr;
            if(!soft||soft->ObjectID.AssetPath.GetPackageName()==NAME_None)return {};
            return soft->ObjectID.AssetPath.GetPackageName().ToString()
                +TEXT(".")+soft->ObjectID.AssetPath.GetAssetName().ToString();
        };
        const auto actorSoftPath=getActorSoftPath();

        const auto& names=definition.Overrides.contains("Names")
            ?definition.Overrides.at("Names"):nlohmann::json::object();
        const auto& placement=definition.Overrides.contains("Placement")
            ?definition.Overrides.at("Placement"):nlohmann::json::object();
        const bool roof=placement.contains("RequiresRoof"),shelter=placement.contains("RequiresShelter");
        auto shelterFields=definition.Overrides.contains("Shelter")
            ?definition.Overrides.at("Shelter"):nlohmann::json::object();
        const bool actorComponentRequested=!shelterFields.empty()||roof||shelter
            ||definition.Overrides.contains("Health")||definition.Overrides.contains("Snapping");
        const bool needsActor=names.contains("Interact")||names.contains("World")||actorComponentRequested;

        UClass* actorClass=nullptr;
        UObject* actorDefaults=nullptr;
        if(needsActor) {
            if(actorSoftPath.empty())return fail("BuildableActor class/default object is unavailable");
            if(ActiveCatalogueBatch) {
                if(const auto it=ActiveCatalogueBatch->ValidatedActorClasses.find(actorSoftPath);
                    it!=ActiveCatalogueBatch->ValidatedActorClasses.end())
                    actorClass=it->second;
            }
            if(!actorClass)actorClass=ActorHelper::ResolveClass(actorSoftPath);
            actorDefaults=actorClass?actorClass->GetClassDefaultObject().Get():nullptr;
            if(!actorClass||!actorDefaults)return fail("BuildableActor class/default object is unavailable");
        }
        const auto resolveDerived=[&]() -> UObject* {
            for(const auto* field:{TEXT("BuildingPieceDerivedData"),TEXT("DerivedData")}) {
                auto* property=PropertyHelper::GetPropertyByName(building->GetClassPrivate(),field);
                if(auto* softProperty=CastField<FSoftObjectProperty>(property)) {
                    auto* soft=softProperty->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(building);
                    if(soft&&soft->ObjectID.AssetPath.GetPackageName()!=NAME_None)
                        return LoadObject(soft->ObjectID.AssetPath.GetPackageName().ToString()
                            +TEXT(".")+soft->ObjectID.AssetPath.GetAssetName().ToString());
                }
                else if(auto* object=CastField<FObjectPropertyBase>(property))
                    if(auto* value=object->GetObjectPropertyValue(object->ContainerPtrToValuePtr<void>(building)))return value;
            }
            return nullptr;
        };
        const auto findComponent=[&](const TCHAR* path) -> UObject* {
            if(!actorClass&&!actorDefaults)return nullptr;
            const auto matchOuter=[&](UObject* candidate) -> bool {
                if(!candidate)return false;
                for(auto* outer=candidate->GetOuterPrivate();outer;outer=outer->GetOuterPrivate())
                    if(outer==actorClass||outer==actorDefaults)return true;
                return false;
            };
            if(ActiveCatalogueBatch) {
                auto [it,ins]=ActiveCatalogueBatch->ComponentsByClassPath.try_emplace(RC::StringType(path));
                if(ins) {
                    auto* componentClass=ActorHelper::ResolveClass(path);
                    TArray<UObject*> components;
                    if(componentClass)UECustom::UObjectGlobals::GetObjectsOfClass(componentClass,components,true);
                    it->second.reserve(static_cast<std::size_t>(std::max(0,components.Num())));
                    for(auto* c:components)if(c)it->second.push_back(c);
                }
                for(auto* candidate:it->second)if(matchOuter(candidate))return candidate;
                return nullptr;
            }
            auto* componentClass=ActorHelper::ResolveClass(path);
            TArray<UObject*> components;
            if(componentClass)UECustom::UObjectGlobals::GetObjectsOfClass(componentClass,components,true);
            for(auto* candidate:components)if(matchOuter(candidate))return candidate;
            return nullptr;
        };
        const auto applyFields=[&](void* container,auto* type,const nlohmann::json& values,
            const std::unordered_set<std::string>& ignored={}) -> bool {
            for(const auto& [name,value]:values.items()) {
                if(ignored.contains(name))continue;
                auto* property=type?PropertyHelper::GetPropertyByName(type,RC::to_generic_string(name)):nullptr;
                if(!property)return false;
                PropertyHelper::CopyJsonValueToContainer(container,property,value);
            }
            return true;
        };

        std::string catalogue,world,interact,menu,stationRow;
        if(definition.Clone&&!definition.Properties.contains("BuildableActor")
            &&(names.contains("World")||names.contains("Interact")))
            return fail("World/Interact name overrides on a $Clone require a private cooked BuildableActor; sharing the vanilla actor would rename the source piece");
        if(names.contains("Catalogue")) {
            catalogue=names.at("Catalogue").get<std::string>();
            if(!writeText(building,TEXT("DisplayName"),catalogue))return fail("BuildingPieceData.DisplayName is unavailable");
        }
        if(names.contains("Interact")) {
            interact=names.at("Interact").get<std::string>();
            if(!writeText(actorDefaults,TEXT("InteractionName"),interact))return fail("BuildableActor InteractionName is unavailable");
        }
        if(names.contains("World")) {
            world=names.at("World").get<std::string>();
            bool written=false;
            for(const auto* field:{TEXT("WorldDisplayName"),TEXT("BuildingDisplayName"),TEXT("DisplayName")})
                if(writeText(actorDefaults,field,world)){written=true;break;}
            if(!written) {
                if(!catalogue.empty()&&catalogue!=world)return fail("World and Catalogue names differ but the actor has no distinct world-name field");
                if(!writeText(building,TEXT("DisplayName"),world))return fail("World name has no supported target");
            }
        }

        std::string profile=placement.value("Profile",std::string{});
        if(placement.contains("RequiresFoundation")&&!placement.at("RequiresFoundation").get<bool>()&&profile.empty())profile="PropProfile";
        UObject* profileOwner=building;
        auto* placementHandle=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(
            building->GetClassPrivate(),TEXT("PlacementProfileRowHandle")));
        if(!placementHandle)if(auto* derived=resolveDerived()) {
            if(auto* candidate=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(
                derived->GetClassPrivate(),TEXT("PlacementProfileRowHandle")))) {
                profileOwner=derived;placementHandle=candidate;
            }
        }
        auto* placementHandleType=placementHandle?placementHandle->GetStruct().Get():nullptr;
        auto* placementRow=placementHandleType?CastField<FNameProperty>(PropertyHelper::GetPropertyByName(placementHandleType,TEXT("RowName"))):nullptr;
        auto* placementTableField=placementHandleType?CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(placementHandleType,TEXT("DataTable"))):nullptr;
        auto* placementHandleData=placementHandle?placementHandle->ContainerPtrToValuePtr<void>(profileOwner):nullptr;
        auto* placementTableObject=placementTableField&&placementHandleData
            ?placementTableField->GetObjectPropertyValue(placementTableField->ContainerPtrToValuePtr<void>(placementHandleData)):nullptr;
        auto* placementTable=placementTableObject&&placementTableObject->IsA<UDataTable>()
            ?static_cast<UDataTable*>(placementTableObject):nullptr;
        const std::unordered_set<std::string> placementControl{
            "Profile","RequiresFoundation","RequiresRoof","RequiresShelter"};
        bool hasPlacementFields=false;
        for(const auto& [name,unused]:placement.items())
            if(!placementControl.contains(name)){hasPlacementFields=true;break;}
        if(!profile.empty()||hasPlacementFields) {
            if(!placementRow||!placementTable||!placementTable->GetRowStruct())
                return fail("placement profile handle is unavailable");
            FName sourceRow=profile.empty()
                ?placementRow->GetPropertyValue(placementRow->ContainerPtrToValuePtr<void>(placementHandleData))
                :FName(RC::to_generic_string(profile),FNAME_Find);
            auto* sourceData=sourceRow!=NAME_None?placementTable->FindRowUnchecked(sourceRow):nullptr;
            if(!sourceData)return fail("placement profile row '"+(profile.empty()?RC::to_string(sourceRow.ToString()):profile)+"' is unavailable");
            if(hasPlacementFields) {
                try {
                    auto* rowType=placementTable->GetRowStruct().Get();
                    FManagedStruct owned(rowType);
                    rowType->CopyScriptStruct(owned.GetData(),sourceData);
                    if(!applyFields(owned.GetData(),rowType,placement,placementControl))
                        return fail("placement profile layout differs from the mapped UE 5.6.1 fields");
                    const auto generated=OwnedProfileName("RS_PLACE",definition.Owner,definition.Key);
                    const FName generatedName(RC::to_generic_string(generated),FNAME_Add);
                    const auto ownershipKey=RC::to_string(placementTable->GetPathName())+":"+generated;
                    if(placementTable->FindRowUnchecked(generatedName)
                        &&!m_ownedProfileRows.contains(ownershipKey))
                        return fail("generated placement-profile row is already owned by external content");
                    placementTable->AddRow(generatedName,*reinterpret_cast<FTableRowBase*>(owned.GetData()));
                    m_ownedProfileRows.insert(ownershipKey);
                    placementRow->SetPropertyValue(placementRow->ContainerPtrToValuePtr<void>(placementHandleData),generatedName);
                    profile=generated;
                } catch(const std::exception& error) {
                    return fail("placement profile could not be written: "+std::string(error.what()));
                }
            } else {
                placementRow->SetPropertyValue(
                    placementRow->ContainerPtrToValuePtr<void>(placementHandleData),sourceRow);
            }
        }

        if(placement.contains("RequiresFoundation")&&placement.at("RequiresFoundation").get<bool>()&&profile.empty())
            return fail("RequiresFoundation=true needs an explicit verified placement profile");
        const auto& derivedFields=definition.Overrides.contains("DerivedData")
            ?definition.Overrides.at("DerivedData"):nlohmann::json::object();
        if(!derivedFields.empty()) {
            auto* derived=resolveDerived();
            if(!derived)return fail("BuildingPieceDerivedData is unavailable");
            try {if(!applyFields(derived,derived->GetClassPrivate(),derivedFields))
                return fail("BuildingPieceDerivedData layout differs from the mapped UE 5.6.1 fields");}
            catch(const std::exception& error){return fail("derived placement data could not be written: "+std::string(error.what()));}
        }

        if(roof||shelter) {
            const bool requiresShelter=(roof&&placement.at("RequiresRoof").get<bool>())
                ||(shelter&&placement.at("RequiresShelter").get<bool>());
            shelterFields["InteractionRequirements"]=requiresShelter
                ?"EBuildingRequirements::InteractInShelterOnly"
                :"EBuildingRequirements::InteractAnywhere";
        }
        if(actorComponentRequested&&definition.Clone&&!definition.Properties.contains("BuildableActor"))
            return fail("actor-component overrides on a $Clone require a private cooked BuildableActor; sharing the vanilla actor would alter the source piece");
        if(!shelterFields.empty()) {
            auto* component=findComponent(TEXT("/Script/Dominion.BuildingShelterComponent"));
            if(!component)return fail("BuildableActor has no BuildingShelterComponent");
            try {if(!applyFields(component,component->GetClassPrivate(),shelterFields))
                return fail("BuildingShelterComponent layout differs from the mapped UE 5.6.1 fields");}
            catch(const std::exception& error){return fail("shelter fields could not be written: "+std::string(error.what()));}
        }
        if(definition.Overrides.contains("Health")) {
            auto* component=findComponent(TEXT("/Script/Dominion.HealthComponent"));
            if(!component)return fail("BuildableActor has no HealthComponent");
            try {if(!applyFields(component,component->GetClassPrivate(),definition.Overrides.at("Health")))
                return fail("HealthComponent layout differs from the mapped UE 5.6.1 fields");}
            catch(const std::exception& error){return fail("health fields could not be written: "+std::string(error.what()));}
        }
        if(definition.Overrides.contains("Snapping")) {
            auto* component=findComponent(TEXT("/Script/Dominion.BuildingSnapComponent"));
            if(!component)return fail("BuildableActor has no BuildingSnapComponent");
            try {if(!applyFields(component,component->GetClassPrivate(),definition.Overrides.at("Snapping")))
                return fail("BuildingSnapComponent layout differs from the mapped UE 5.6.1 fields");}
            catch(const std::exception& error){return fail("snapping fields could not be written: "+std::string(error.what()));}
        }

        const auto& stability=definition.Overrides.contains("Stability")
            ?definition.Overrides.at("Stability"):nlohmann::json::object();
        if(!stability.empty()) {
            if(!EnsureStabilityProfile(building))return fail("stability profile table is unavailable");
            auto* handle=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(
                building->GetClassPrivate(),TEXT("BuildingStabilityProfileRowHandle")));
            auto* type=handle?handle->GetStruct().Get():nullptr;
            auto* row=type?CastField<FNameProperty>(PropertyHelper::GetPropertyByName(type,TEXT("RowName"))):nullptr;
            auto* tableField=type?CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(type,TEXT("DataTable"))):nullptr;
            auto* data=handle?handle->ContainerPtrToValuePtr<void>(building):nullptr;
            auto* tableObject=tableField&&data?tableField->GetObjectPropertyValue(tableField->ContainerPtrToValuePtr<void>(data)):nullptr;
            auto* table=tableObject&&tableObject->IsA<UDataTable>()?static_cast<UDataTable*>(tableObject):nullptr;
            const auto requested=stability.value("Profile",std::string{});
            const FName sourceRow=requested.empty()
                ?(row?row->GetPropertyValue(row->ContainerPtrToValuePtr<void>(data)):NAME_None)
                :FName(RC::to_generic_string(requested),FNAME_Find);
            auto* source=table&&sourceRow!=NAME_None?table->FindRowUnchecked(sourceRow):nullptr;
            if(!row||!table||!table->GetRowStruct()||!source)
                return fail("stability profile row '"+(requested.empty()?RC::to_string(sourceRow.ToString()):requested)+"' is unavailable");
            const bool hasFields=stability.size()>(stability.contains("Profile")?1u:0u);
            if(hasFields) {
                try {
                    auto* rowType=table->GetRowStruct().Get();
                    FManagedStruct owned(rowType);
                    rowType->CopyScriptStruct(owned.GetData(),source);
                    if(!applyFields(owned.GetData(),rowType,stability,{"Profile"}))
                        return fail("stability profile layout differs from the mapped UE 5.6.1 fields");
                    const auto generated=OwnedProfileName("RS_STABLE",definition.Owner,definition.Key);
                    const FName generatedName(RC::to_generic_string(generated),FNAME_Add);
                    const auto ownershipKey=RC::to_string(table->GetPathName())+":"+generated;
                    if(table->FindRowUnchecked(generatedName)
                        &&!m_ownedProfileRows.contains(ownershipKey))
                        return fail("generated stability-profile row is already owned by external content");
                    table->AddRow(generatedName,*reinterpret_cast<FTableRowBase*>(owned.GetData()));
                    m_ownedProfileRows.insert(ownershipKey);
                    row->SetPropertyValue(row->ContainerPtrToValuePtr<void>(data),generatedName);
                } catch(const std::exception& error) {
                    return fail("stability profile could not be written: "+std::string(error.what()));
                }
            } else {
                row->SetPropertyValue(row->ContainerPtrToValuePtr<void>(data),sourceRow);
            }
        }

        const auto& processing=definition.Overrides.contains("Processing")
            ?definition.Overrides.at("Processing"):nlohmann::json::object();
        const bool needsStation=names.contains("Menu")||!processing.empty();
        size_t matches=0;
        if(needsStation) {
            menu=names.value("Menu",std::string{});
            for(const auto* tableName:{"DT_CraftingStationsDataTable","DT_ProcessingStationDataTable"})
                for(auto* table:GetDatatablesByName(tableName)) {
                    if(!table||!table->GetRowStruct())continue;
                    auto* rowType=table->GetRowStruct().Get();
                    auto* stationProperty=PropertyHelper::GetPropertyByName(rowType,TEXT("StationBuildingPieceData"));
                    if(!stationProperty)continue;
                    for(const auto& [rowName,rowData]:table->GetRowMap()) {
                        bool same=false;
                        if(auto* soft=CastField<FSoftObjectProperty>(stationProperty))
                            same=SameSoftObject(*soft->ContainerPtrToValuePtr<UECustom::FSoftObjectPtr>(rowData),building);
                        else if(auto* object=CastField<FObjectPropertyBase>(stationProperty))
                            same=object->GetObjectPropertyValue(object->ContainerPtrToValuePtr<void>(rowData))==building;
                        if(!same)continue;
                        ++matches;stationRow=RC::to_string(rowName.ToString());
                        const auto stationField=[&](const char* authored)->FProperty* {
                            const auto native=std::string_view(authored)=="Rate"?"ProcessingRate":
                                std::string_view(authored)=="IgnitesBurning"?"bIgnitesBurning":
                                std::string_view(authored)=="StopsWhenRecipeChanges"?"bStopsWhenRecipeChanges":
                                std::string_view(authored)=="CanProcessBeStartedThroughUI"?"bCanProcessBeStartedThroughUI":
                                std::string_view(authored)=="AutoStartProcess"?"bAutoStartProcess":authored;
                            return PropertyHelper::GetPropertyByName(rowType,RC::to_generic_string(native));
                        };
                        // Resolve every requested station field before applying
                        // any of this row's processing mutations.
                        for(const auto& [name,value]:processing.items())
                            if(name!="AcceptedFuels"&&!stationField(name.c_str()))
                                return fail("station row does not expose processing field '"+name+"'");
                        if(processing.contains("AcceptedFuels")
                            && !CastField<FArrayProperty>(stationField("AcceptedFuels")))
                            return fail("station row AcceptedFuels is unavailable or is not an array");
                        if(!menu.empty()) {
                            bool named=false;
                            for(const auto* field:{TEXT("DisplayName"),TEXT("StationDisplayName"),TEXT("Name")})
                                if(auto* text=CastField<FTextProperty>(PropertyHelper::GetPropertyByName(rowType,field))) {
                                    PropertyHelper::CopyJsonValueToContainer(rowData,text,nlohmann::json(menu));named=true;break;
                                }
                            if(!named) {
                                if(!catalogue.empty()&&catalogue!=menu)return fail("Menu and Catalogue names differ but the station row has no distinct menu-name field");
                                if(!writeText(building,TEXT("DisplayName"),menu))return fail("station menu name has no supported target");
                            }
                        }
                        if(processing.contains("Rate")) {
                            auto* rate=CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(rowType,TEXT("ProcessingRate")));
                            if(!rate||!rate->IsFloatingPoint())return fail("station row has no floating-point ProcessingRate");
                            rate->SetFloatingPointPropertyValue(rate->ContainerPtrToValuePtr<void>(rowData),processing.at("Rate").get<double>());
                        }
                        if(processing.contains("AcceptedFuels")) {
                            const auto& rule=processing.at("AcceptedFuels");
                            auto* fuels=CastField<FArrayProperty>(stationField("AcceptedFuels"));
                            nlohmann::json values=rule.value("Items",nlohmann::json::array());
                            if(rule.at("Mode").get<std::string>()=="Append")
                                values=PropertyHelper::BuildAppendValue(fuels,values);
                            PropertyHelper::CopyJsonValueToContainer(rowData,fuels,values);
                        }
                        for(const auto& [name,value]:processing.items()) {
                            if(name=="Rate"||name=="AcceptedFuels")continue;
                            PropertyHelper::CopyJsonValueToContainer(rowData,stationField(name.c_str()),value);
                        }
                    }
                }
            if(matches!=1)return fail(matches?"building is linked by multiple station rows":"no station row references this building");
        }
        PS::Log<LogLevel::Verbose>(STR("[BUILDING-OVERRIDE][OK] asset='{}' actor='{}' profile='{}' station='{}' names[catalogue='{}',world='{}',interact='{}',menu='{}'].\n"),
            building->GetPathName(),actorClass?actorClass->GetPathName():actorSoftPath,PS::ToWideSafe(profile.c_str()),PS::ToWideSafe(stationRow.c_str()),
            PS::ToWideSafe(catalogue.c_str()),PS::ToWideSafe(world.c_str()),PS::ToWideSafe(interact.c_str()),PS::ToWideSafe(menu.c_str()));
        return true;
    }

    void DragonWildsBuildingModLoader::DiscardUncommittedClone(UObject* building)
    {
        if (!building) return;
        const auto derivedName=building->GetName()+TEXT("_DerivedData");
        for(auto* object:m_createdBuildings)if(object&&object->GetName()==derivedName)
            object->ClearRootSet();
        std::erase_if(m_createdBuildings,[&](UObject* object){
            return object&&object->GetName()==derivedName;
        });
        building->ClearRootSet();
        std::erase(m_createdBuildings, building);
    }

    bool DragonWildsBuildingModLoader::ApplyRequirements(
        UObject* building, const BuildingDefinition& definition)
    {
        if (definition.Requirements.is_null())
        {
            return true;
        }

        auto* cls = building->GetClassPrivate();
        FArrayProperty* arrayProperty = nullptr;
        FStructProperty* structProperty = nullptr;
        FNumericProperty* amountProperty = nullptr;
        FObjectPropertyBase* itemProperty = nullptr;
        if (ActiveCatalogueBatch && cls)
        {
            auto [it, inserted] = ActiveCatalogueBatch->RequirementPropsByClass.try_emplace(cls);
            if (inserted)
            {
                it->second.Array = CastField<FArrayProperty>(
                    PropertyHelper::GetPropertyByName(cls, TEXT("Requirements")));
                it->second.Struct = it->second.Array
                    ? CastField<FStructProperty>(it->second.Array->GetInner()) : nullptr;
                auto* requirementStruct = it->second.Struct ? it->second.Struct->GetStruct().Get() : nullptr;
                it->second.Amount = requirementStruct ? CastField<FNumericProperty>(
                    PropertyHelper::GetPropertyByName(requirementStruct, TEXT("Amount"))) : nullptr;
                it->second.Item = requirementStruct ? CastField<FObjectPropertyBase>(
                    PropertyHelper::GetPropertyByName(requirementStruct, TEXT("ItemData"))) : nullptr;
            }
            arrayProperty = it->second.Array;
            structProperty = it->second.Struct;
            amountProperty = it->second.Amount;
            itemProperty = it->second.Item;
        }
        else
        {
            arrayProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(cls, TEXT("Requirements")));
            structProperty = arrayProperty
                ? CastField<FStructProperty>(arrayProperty->GetInner()) : nullptr;
            auto* requirementStruct = structProperty ? structProperty->GetStruct().Get() : nullptr;
            amountProperty = requirementStruct ? CastField<FNumericProperty>(
                PropertyHelper::GetPropertyByName(requirementStruct, TEXT("Amount"))) : nullptr;
            itemProperty = requirementStruct ? CastField<FObjectPropertyBase>(
                PropertyHelper::GetPropertyByName(requirementStruct, TEXT("ItemData"))) : nullptr;
        }
        if (!arrayProperty || !structProperty || !amountProperty || !itemProperty)
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}': Requirements layout is incompatible with RuneSchema.\n"),
                definition.Key);
            return false;
        }

        struct ResolvedRequirement
        {
            UObject* Item = nullptr;
            int64_t Amount = 0;
        };
        std::vector<ResolvedRequirement> resolved;
        resolved.reserve(definition.Requirements.size());

        for (const auto& requirement : definition.Requirements)
        {
            const auto reference = RC::to_generic_string(
                requirement.at("ItemData").get<std::string>());
            auto* item = ResolveItem(reference);
            if (!item)
            {
                PS::Log<LogLevel::Error>(
                    STR("Building '{}': requirement item '{}' could not be resolved.\n"),
                    definition.Key, reference);
                return false;
            }

            resolved.push_back({
                item,
                requirement.at("Amount").get<int64_t>()
            });
        }

        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(building);
        UECustom::FScriptArrayHelper helper(array, arrayProperty);
        helper.Empty();

        for (const auto& requirement : resolved)
        {
            UECustom::FManagedValue value;
            helper.InitializeValue(value);
            amountProperty->SetIntPropertyValue(
                amountProperty->ContainerPtrToValuePtr<void>(value.GetData()),
                requirement.Amount);
            auto* itemAddress = itemProperty->ContainerPtrToValuePtr<void>(value.GetData());
            std::memcpy(itemAddress, &requirement.Item, sizeof(requirement.Item));
            helper.Add(value);
        }

        return true;
    }

    bool DragonWildsBuildingModLoader::EnsureStabilityProfile(UObject* building,bool allowFallback)
    {
        auto* cls = building ? building->GetClassPrivate() : nullptr;
        FStructProperty* handleProperty = nullptr;
        FObjectPropertyBase* tableProperty = nullptr;
        FNameProperty* rowProperty = nullptr;
        if (ActiveCatalogueBatch && cls) {
            auto [it, inserted] = ActiveCatalogueBatch->StabilityPropsByClass.try_emplace(cls);
            if (inserted) {
                it->second.Handle = CastField<FStructProperty>(
                    PropertyHelper::GetPropertyByName(cls, TEXT("BuildingStabilityProfileRowHandle")));
                auto* handleStruct = it->second.Handle ? it->second.Handle->GetStruct().Get() : nullptr;
                it->second.Table = handleStruct ? CastField<FObjectPropertyBase>(
                    PropertyHelper::GetPropertyByName(handleStruct, TEXT("DataTable"))) : nullptr;
                it->second.Row = handleStruct ? CastField<FNameProperty>(
                    PropertyHelper::GetPropertyByName(handleStruct, TEXT("RowName"))) : nullptr;
            }
            handleProperty = it->second.Handle;
            tableProperty = it->second.Table;
            rowProperty = it->second.Row;
        } else if (cls) {
            handleProperty = CastField<FStructProperty>(
                PropertyHelper::GetPropertyByName(cls, TEXT("BuildingStabilityProfileRowHandle")));
            auto* handleStruct = handleProperty ? handleProperty->GetStruct().Get() : nullptr;
            tableProperty = handleStruct ? CastField<FObjectPropertyBase>(
                PropertyHelper::GetPropertyByName(handleStruct, TEXT("DataTable"))) : nullptr;
            rowProperty = handleStruct ? CastField<FNameProperty>(
                PropertyHelper::GetPropertyByName(handleStruct, TEXT("RowName"))) : nullptr;
        }
        if (!handleProperty || !tableProperty || !rowProperty)
        {
            return false;
        }

        auto* handle = handleProperty->ContainerPtrToValuePtr<void>(building);
        auto* tableAddress = tableProperty->ContainerPtrToValuePtr<void>(handle);
        UObject* currentTable = nullptr;
        std::memcpy(&currentTable, tableAddress, sizeof(currentTable));
        if(!currentTable&&!allowFallback)return false;
        if (!currentTable)
        {
            UObject* table = (ActiveCatalogueBatch && ActiveCatalogueBatch->StabilityTable)
                ? ActiveCatalogueBatch->StabilityTable : LoadObject(StabilityProfilePath);
            if (table && ActiveCatalogueBatch) ActiveCatalogueBatch->StabilityTable = table;
            if (!table || !table->IsA(UDataTable::StaticClass()))
            {
                return false;
            }

            std::memcpy(tableAddress, &table, sizeof(table));
            currentTable = nullptr;
            std::memcpy(&currentTable, tableAddress, sizeof(currentTable));
        }

        if (!currentTable || !currentTable->IsA(UDataTable::StaticClass()))
        {
            return false;
        }

        const auto rowName = rowProperty->GetPropertyValue(
            rowProperty->ContainerPtrToValuePtr<void>(handle));
        auto* table = static_cast<UDataTable*>(currentTable);
        if (rowName == NAME_None || !table->FindRowUnchecked(rowName))
        {
            PS::Log<LogLevel::Error>(
                STR("[BUILDING-STABILITY][MISSING] '{}' references row '{}' in '{}', but that row was not registered. Add the row to the vanilla DT_StabilityProfile table through /raw before /buildings loads.\n"),
                building->GetName(), rowName.ToString(), table->GetPathName());
            return false;
        }

        return true;
    }

    bool DragonWildsBuildingModLoader::AddPersistenceIdentity(UObject* building)
    {
        const bool useBatch = ActiveCatalogueBatch && ActiveCatalogueBatch->Catalogue == m_catalogue;
        auto* cls = building ? building->GetClassPrivate() : nullptr;
        FStrProperty* idProperty = nullptr;
        if (useBatch && cls) {
            auto [it, inserted] = ActiveCatalogueBatch->PersistenceIdProps.try_emplace(cls, nullptr);
            if (inserted) it->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceID")));
            idProperty = it->second;
        } else if (cls) {
            idProperty = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceID")));
        }
        FSetProperty* setProperty = (useBatch && ActiveCatalogueBatch->SetProperty)
            ? ActiveCatalogueBatch->SetProperty
            : (m_catalogue ? CastField<FSetProperty>(
                PropertyHelper::GetPropertyByName(
                    m_catalogue->GetClassPrivate(), TEXT("AllPiecesInCatalogue"))) : nullptr);
        if (!idProperty || !setProperty)
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}' has no usable persistence identity.\n"),
                building->GetName());
            return false;
        }

        const auto* persistenceIdPtr = idProperty->ContainerPtrToValuePtr<FString>(building);
        if (!persistenceIdPtr || persistenceIdPtr->GetCharArray().Num() <= 1 || !persistenceIdPtr->GetCharArray().GetData())
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}' has an empty PersistenceID.\n"),
                building->GetName());
            return false;
        }

        if (useBatch)
        {
            auto& batch = *ActiveCatalogueBatch;
            if (!batch.PersistenceIdsLoaded)
            {
                batch.PersistenceIdsLoaded = true;
                batch.SetProperty = setProperty;
                auto* rawSet = static_cast<FScriptSet*>(setProperty->ContainerPtrToValuePtr<void>(m_catalogue));
                if (rawSet && rawSet->Num() > 0)
                {
                    const auto* elemProp = setProperty->GetElementProp();
                    const auto layout = FScriptSet::GetScriptLayout(elemProp->GetSize(), elemProp->GetMinAlignment());
                    batch.KnownPersistenceIds.reserve(static_cast<std::size_t>(rawSet->Num()) + m_definitions.size());
                    for (int32 i = 0; i < rawSet->GetMaxIndex(); ++i)
                    {
                        if (!rawSet->IsValidIndex(i)) continue;
                        const auto* existing = static_cast<const FString*>(rawSet->GetData(i, layout));
                        if (existing && existing->GetCharArray().Num() > 1 && existing->GetCharArray().GetData())
                            batch.KnownPersistenceIds.emplace(existing->GetCharArray().GetData(), static_cast<size_t>(existing->GetCharArray().Num() - 1));
                    }
                }
            }
            const auto& chars = persistenceIdPtr->GetCharArray();
            RC::StringType idString(chars.GetData(), static_cast<size_t>(chars.Num() - 1));
            if (batch.KnownPersistenceIds.insert(std::move(idString)).second)
            {
                UECustom::FScriptSetHelper set(
                    setProperty, setProperty->ContainerPtrToValuePtr<void>(m_catalogue));
                set.AddUncheckedNoRehash(const_cast<FString*>(persistenceIdPtr));
                batch.PersistenceIdsMutated = true;
            }
            return true;
        }

        UECustom::FScriptSetHelper set(
            setProperty, setProperty->ContainerPtrToValuePtr<void>(m_catalogue));
        set.Add(const_cast<FString*>(persistenceIdPtr));
        return true;
    }

    bool DragonWildsBuildingModLoader::ProtectWorldRegistry(UObject* subsystem)
    {
        if (!subsystem) return false;
        if(auto* previous=m_networkPreviousContext.Get();previous&&previous->GetWorld()==subsystem->GetWorld())return false;
        auto* subsystemClass = subsystem->GetClassPrivate();
        auto* arrayProperty = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(
            subsystemClass, TEXT("NetIdToData")));
        auto* reverseProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            subsystemClass, TEXT("DataToNetIdMap")));
        auto* persistenceMapProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            subsystemClass, TEXT("PersistenceIDToDataMap")));
        auto* internalMapProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            subsystemClass, TEXT("InternalNameToDataMap")));
        auto* assetMapProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            subsystemClass, TEXT("AssetNameToDataMap")));
        auto* arrayInner = arrayProperty
            ? CastField<FObjectPropertyBase>(arrayProperty->GetInner()) : nullptr;
        if (!arrayProperty || !arrayInner || arrayInner->GetElementSize() != sizeof(UObject*)
            || !reverseProperty || !persistenceMapProperty || !internalMapProperty)
            return false;

        struct ActiveDefinition {
            UObject* Object = nullptr;
            std::string PersistenceId;
            std::string InternalName;
        };
        std::vector<ActiveDefinition> active;
        std::unordered_set<std::string> activeIds;
        std::unordered_set<UObject*> activeObjects;
        std::unordered_map<UClass*, FStrProperty*> persistenceIdFields;
        std::unordered_map<UClass*, FStrProperty*> internalNameFields;
        std::unordered_map<UClass*, FNumericProperty*> pieceIndexFields;
        const auto getPersistenceIdField = [&](UClass* cls) -> FStrProperty* {
            if (!cls) return nullptr;
            auto [it, inserted] = persistenceIdFields.try_emplace(cls, nullptr);
            if (inserted) it->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceID")));
            return it->second;
        };
        const auto getInternalNameField = [&](UClass* cls) -> FStrProperty* {
            if (!cls) return nullptr;
            auto [it, inserted] = internalNameFields.try_emplace(cls, nullptr);
            if (inserted) it->second = CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("InternalName")));
            return it->second;
        };
        const auto getPieceIndexField = [&](UClass* cls) -> FNumericProperty* {
            if (!cls) return nullptr;
            auto [it, inserted] = pieceIndexFields.try_emplace(cls, nullptr);
            if (inserted) it->second = CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(cls, TEXT("BuildingPieceDataIndex")));
            return it->second;
        };

        for (const auto& definition : m_definitions)
        {
            const auto identity = Identity(definition.Owner, definition.Key);
            if (!m_applied.contains(identity)) continue;
            auto* object = GetValidBuilding(identity);
            auto* idProperty = object ? getPersistenceIdField(object->GetClassPrivate()) : nullptr;
            auto* nameProperty = object ? getInternalNameField(object->GetClassPrivate()) : nullptr;
            if (!object || !idProperty || !nameProperty) return false;
            const auto id = BuildingFStringToUtf8(idProperty->ContainerPtrToValuePtr<FString>(object));
            if (id.empty() || !activeIds.insert(id).second
                || !activeObjects.insert(object).second)
            {
                PS::Log<LogLevel::Error>(STR(
                    "Buildings contain a duplicate or empty PersistenceID; deterministic registration aborted.\n"));
                return false;
            }
            active.push_back({object, id, BuildingFStringToUtf8(nameProperty->ContainerPtrToValuePtr<FString>(object))});
        }
        std::sort(active.begin(), active.end(),
            [](const auto& left, const auto& right) {
                return left.PersistenceId < right.PersistenceId;
            });

        if(!m_networkOrder.empty()){
            if(m_networkOrder.size()!=active.size())return false;
            std::map<std::string,std::size_t> ranks;
            for(std::size_t i=0;i<m_networkOrder.size();++i)if(!ranks.emplace(m_networkOrder[i],i).second)return false;
            for(const auto& row:active)if(!ranks.contains(row.PersistenceId))return false;
            std::sort(active.begin(),active.end(),[&](const auto& left,const auto& right){return ranks.at(left.PersistenceId)<ranks.at(right.PersistenceId);});
        }

        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        std::vector<UObject*> vanilla;
        vanilla.reserve(static_cast<std::size_t>(array->Num() > 0 ? array->Num() : 0));
        std::unordered_set<std::string> nativeIds;
        nativeIds.reserve(static_cast<std::size_t>(array->Num() > 0 ? array->Num() : 0));
        for (int32 index = 0; index < array->Num(); ++index)
        {
            UObject* object = nullptr;
            std::memcpy(&object,
                static_cast<uint8*>(array->GetData())
                    + index * arrayInner->GetElementSize(), sizeof(object));
            auto* idProperty = object ? getPersistenceIdField(object->GetClassPrivate()) : nullptr;
            if (!object || !idProperty) return false;
            const auto id = BuildingFStringToUtf8(idProperty->ContainerPtrToValuePtr<FString>(object));
            if (id.empty() || !nativeIds.insert(id).second)
            {
                PS::Log<LogLevel::Error>(STR(
                    "The native Building registry contains a duplicate or empty PersistenceID.\n"));
                return false;
            }
            if (!activeIds.contains(id) && !activeObjects.contains(object))
                vanilla.push_back(object);
        }

        std::vector<UObject*> desired = vanilla;
        desired.reserve(vanilla.size() + active.size());
        for (const auto& definition : active)
            desired.push_back(definition.Object);
        if (desired.size() > std::numeric_limits<uint16>::max())
        {
            PS::Log<LogLevel::Error>(STR(
                "Building registry exceeds the native network index limit.\n"));
            return false;
        }
        if (!CaptureNativeRegistry(subsystem)) return false;

        UECustom::FScriptArrayHelper arrayHelper(array, arrayProperty);
        arrayHelper.Empty();
        for (auto* object : desired)
        {
            UECustom::FManagedValue value;
            arrayHelper.InitializeValue(value);
            std::memcpy(value.GetData(), &object, sizeof(object));
            arrayHelper.Add(value);
        }

        UECustom::FScriptMapHelper reverse(
            reverseProperty, reverseProperty->ContainerPtrToValuePtr<void>(subsystem));
        reverse.Empty();

        for (int32 index = 0; index < static_cast<int32>(desired.size()); ++index)
        {
            auto* object = desired[index];
            const auto netIndex = static_cast<uint16>(index);
            UECustom::FManagedValue pair;
            reverse.InitializePair(pair);
            std::memcpy(reverse.GetKeyPtr(pair.GetData()), &object, sizeof(object));
            std::memcpy(reverse.GetValuePtr(pair.GetData()), &netIndex, sizeof(netIndex));
            reverse.Add(pair);

            auto* indexProperty = getPieceIndexField(object->GetClassPrivate());
            if (!indexProperty) return false;
            indexProperty->SetIntPropertyValue(
                indexProperty->ContainerPtrToValuePtr<void>(object),
                static_cast<int64>(index));
        }
        reverse.Rehash();

        if (!active.empty())
        {
            UECustom::FScriptMapHelper persistenceMap(
                persistenceMapProperty, persistenceMapProperty->ContainerPtrToValuePtr<void>(subsystem));
            UECustom::FScriptMapHelper internalMap(
                internalMapProperty, internalMapProperty->ContainerPtrToValuePtr<void>(subsystem));
            const auto insertString = [](UECustom::FScriptMapHelper& map,
                const FString& key, UObject* object) {
                UECustom::FManagedValue pair;
                map.InitializePair(pair);
                *static_cast<FString*>(map.GetKeyPtr(pair.GetData())) = key;
                std::memcpy(map.GetValuePtr(pair.GetData()), &object, sizeof(object));
                map.Add(pair);
            };
            for (const auto& definition : active)
            {
                const FString id(RC::to_generic_string(definition.PersistenceId).c_str());
                insertString(persistenceMap, id, definition.Object);
                insertString(internalMap, id, definition.Object);
                if (!definition.InternalName.empty())
                {
                    const FString name(
                        RC::to_generic_string(definition.InternalName).c_str());
                    insertString(internalMap, name, definition.Object);
                }
            }
            persistenceMap.Rehash();
            internalMap.Rehash();
            if (assetMapProperty)
            {
                UECustom::FScriptMapHelper assetMap(
                    assetMapProperty, assetMapProperty->ContainerPtrToValuePtr<void>(subsystem));
                for (const auto& definition : active)
                {
                    const auto assetName = definition.Object ? definition.Object->GetName() : RC::StringType{};
                    if (!assetName.empty())
                    {
                        FString key(assetName.c_str());
                        if (auto* existing = assetMap.FindValue(&key))
                            std::memcpy(existing, &definition.Object, sizeof(definition.Object));
                        else
                            insertString(assetMap, key, definition.Object);
                    }
                }
                assetMap.Rehash();
            }
        }

        std::size_t reverseCount = 0;
        reverse.ForEachPair([&](void*, void*) { ++reverseCount; });
        bool valid = array->Num() == static_cast<int32>(desired.size())
            && reverseCount == desired.size();
        for (int32 index = 0; valid && index < array->Num(); ++index)
        {
            UObject* forward = nullptr;
            std::memcpy(&forward,
                static_cast<uint8*>(array->GetData())
                    + index * arrayInner->GetElementSize(), sizeof(forward));
            int32 reverseIndex = -1;
            if (auto* stored = reverse.FindValue(&desired[index]))
            {
                uint16 found = 0;
                std::memcpy(&found, stored, sizeof(found));
                reverseIndex = found;
            }
            auto* indexProperty = getPieceIndexField(desired[index]->GetClassPrivate());
            const auto reported = indexProperty ? static_cast<int32>(
                indexProperty->GetSignedIntPropertyValue(
                    indexProperty->ContainerPtrToValuePtr<void>(desired[index]))) : -1;
            valid = forward == desired[index] && reverseIndex == index
                && reported == index;
        }
        if (!valid)
        {
            PS::Log<LogLevel::Error>(STR(
                "Deterministic Building registry validation failed.\n"));
            return false;
        }

        m_networkNativeCount=vanilla.size();
        m_networkIdentity={};m_networkWorld.Reset();
        PS::Log<LogLevel::Normal>(STR(
            "[REGISTRY][BUILDING][ADDED] count={} native={} deterministicPersistenceOrder=true verified=true.\n"),
            active.size(), vanilla.size());
        return true;
    }
    std::vector<DragonWildsBuildingModLoader::Placement>
    DragonWildsBuildingModLoader::FindSourcePlacements(UObject* source) const
    {
        std::vector<Placement> result;
        if (!source || !m_catalogue) return result;
        const bool useBatch = ActiveCatalogueBatch && ActiveCatalogueBatch->Catalogue == m_catalogue;
        FArrayProperty* pagesProperty = nullptr;
        FStructProperty* pageProperty = nullptr;
        FArrayProperty* collectionsProperty = nullptr;
        FStructProperty* collectionProperty = nullptr;
        FProperty* labelProperty = nullptr;
        FArrayProperty* piecesProperty = nullptr;
        if (useBatch && ActiveCatalogueBatch->CataloguePropsLoaded)
        {
            pagesProperty = ActiveCatalogueBatch->PagesProperty;
            pageProperty = ActiveCatalogueBatch->PageProperty;
            collectionsProperty = ActiveCatalogueBatch->CollectionsProperty;
            collectionProperty = ActiveCatalogueBatch->CollectionProperty;
            labelProperty = ActiveCatalogueBatch->LabelProperty;
            piecesProperty = ActiveCatalogueBatch->PiecesProperty;
        }
        else
        {
            pagesProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(
                    m_catalogue->GetClassPrivate(), TEXT("Pages")));
            pageProperty = pagesProperty
                ? CastField<FStructProperty>(pagesProperty->GetInner()) : nullptr;
            auto* pageType = pageProperty ? pageProperty->GetStruct().Get() : nullptr;
            collectionsProperty = pageType ? CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(pageType, TEXT("Collection"))) : nullptr;
            collectionProperty = collectionsProperty
                ? CastField<FStructProperty>(collectionsProperty->GetInner()) : nullptr;
            auto* collectionType = collectionProperty
                ? collectionProperty->GetStruct().Get() : nullptr;
            labelProperty = collectionType ? PropertyHelper::GetPropertyByName(
                collectionType, TEXT("Label")) : nullptr;
            piecesProperty = collectionType ? CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(collectionType, TEXT("Collection"))) : nullptr;
            if (useBatch && pagesProperty && pageProperty && collectionsProperty
                && collectionProperty && labelProperty && piecesProperty)
            {
                ActiveCatalogueBatch->PagesProperty = pagesProperty;
                ActiveCatalogueBatch->PageProperty = pageProperty;
                ActiveCatalogueBatch->CollectionsProperty = collectionsProperty;
                ActiveCatalogueBatch->CollectionProperty = collectionProperty;
                ActiveCatalogueBatch->LabelProperty = labelProperty;
                ActiveCatalogueBatch->PiecesProperty = piecesProperty;
                ActiveCatalogueBatch->CataloguePropsLoaded = true;
            }
        }
        if (!pagesProperty || !pageProperty || !collectionsProperty
            || !collectionProperty || !labelProperty || !piecesProperty
            || !CastField<FSoftObjectProperty>(piecesProperty->GetInner())
            || piecesProperty->GetInner()->GetElementSize()
                != sizeof(UECustom::FSoftObjectPtr))
        {
            PS::Log<LogLevel::Error>(
                STR("Build catalogue layout cannot be scanned for source placement.\n"));
            return result;
        }

        if (useBatch)
        {
            auto& batch = *ActiveCatalogueBatch;
            if (!batch.SourcePlacementsLoaded)
            {
                batch.SourcePlacementsLoaded = true;
                batch.SourcePlacements.reserve(2048);
                auto* pages = pagesProperty->ContainerPtrToValuePtr<FScriptArray>(m_catalogue);
                const auto pageSize = pageProperty->GetElementSize();
                const auto collectionSize = collectionProperty->GetElementSize();
                const auto pieceSize = piecesProperty->GetInner()->GetElementSize();
                for (int32 pageIndex = 0; pageIndex < pages->Num(); ++pageIndex)
                {
                    auto* page = static_cast<uint8*>(pages->GetData()) + pageIndex * pageSize;
                    auto* collections = collectionsProperty->ContainerPtrToValuePtr<FScriptArray>(page);
                    for (int32 collectionIndex = 0; collectionIndex < collections->Num(); ++collectionIndex)
                    {
                        auto* collection = static_cast<uint8*>(collections->GetData()) + collectionIndex * collectionSize;
                        auto* label = labelProperty->ContainerPtrToValuePtr<FText>(collection);
                        if (!label) continue;
                        const auto labelStr = PropertyHelper::GetTextAsString(*label);
                        auto* pieces = piecesProperty->ContainerPtrToValuePtr<FScriptArray>(collection);
                        for (int32 pieceIndex = 0; pieceIndex < pieces->Num(); ++pieceIndex)
                        {
                            auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(
                                static_cast<uint8*>(pieces->GetData()) + pieceIndex * pieceSize);
                            const SoftObjectKey key{soft->ObjectID.AssetPath.GetPackageName(), soft->ObjectID.AssetPath.GetAssetName()};
                            auto& vec = batch.SourcePlacements[key];
                            if (vec.empty() || vec.back().first != pageIndex || vec.back().second != labelStr)
                                vec.emplace_back(pageIndex, labelStr);
                        }
                    }
                }
            }
            UECustom::FSoftObjectPath scratch;
            const auto& target = CachedSoftObjectPath(source, scratch);
            const SoftObjectKey key{target.AssetPath.GetPackageName(), target.AssetPath.GetAssetName()};
            if (const auto found = batch.SourcePlacements.find(key); found != batch.SourcePlacements.end())
            {
                result.reserve(found->second.size());
                for (const auto& [pageIndex, labelStr] : found->second)
                    result.push_back(Placement{pageIndex, labelStr});
            }
            return result;
        }

        auto* pages = pagesProperty->ContainerPtrToValuePtr<FScriptArray>(m_catalogue);
        const auto pageSize = pageProperty->GetElementSize();
        const auto collectionSize = collectionProperty->GetElementSize();
        const auto pieceSize = piecesProperty->GetInner()->GetElementSize();
        for (int32 pageIndex = 0; pageIndex < pages->Num(); ++pageIndex)
        {
            auto* page = static_cast<uint8*>(pages->GetData()) + pageIndex * pageSize;
            auto* collections = collectionsProperty->ContainerPtrToValuePtr<FScriptArray>(page);
            for (int32 collectionIndex = 0;
                collectionIndex < collections->Num(); ++collectionIndex)
            {
                auto* collection = static_cast<uint8*>(collections->GetData())
                    + collectionIndex * collectionSize;
                auto* pieces = piecesProperty->ContainerPtrToValuePtr<FScriptArray>(collection);
                bool found = false;
                for (int32 pieceIndex = 0; pieceIndex < pieces->Num(); ++pieceIndex)
                {
                    auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(
                        static_cast<uint8*>(pieces->GetData()) + pieceIndex * pieceSize);
                    if (SameSoftObject(*soft, source)) { found = true; break; }
                }
                if (!found) continue;
                auto* label = labelProperty->ContainerPtrToValuePtr<FText>(collection);
                if (!label) continue;
                Placement placement{};
                placement.PageIndex = pageIndex;
                placement.Collection = PropertyHelper::GetTextAsString(*label);
                result.push_back(std::move(placement));
            }
        }
        return result;
    }

    bool DragonWildsBuildingModLoader::AddToMenu(
        UObject* building, const Placement& placement)
    {
        const bool useBatch = ActiveCatalogueBatch && ActiveCatalogueBatch->Catalogue == m_catalogue;
        FArrayProperty* pagesProperty = nullptr;
        FStructProperty* pageProperty = nullptr;
        FArrayProperty* collectionsProperty = nullptr;
        FStructProperty* collectionProperty = nullptr;
        FProperty* labelProperty = nullptr;
        FArrayProperty* piecesProperty = nullptr;
        if (useBatch && ActiveCatalogueBatch->CataloguePropsLoaded)
        {
            pagesProperty = ActiveCatalogueBatch->PagesProperty;
            pageProperty = ActiveCatalogueBatch->PageProperty;
            collectionsProperty = ActiveCatalogueBatch->CollectionsProperty;
            collectionProperty = ActiveCatalogueBatch->CollectionProperty;
            labelProperty = ActiveCatalogueBatch->LabelProperty;
            piecesProperty = ActiveCatalogueBatch->PiecesProperty;
        }
        else
        {
            pagesProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(
                    m_catalogue->GetClassPrivate(), TEXT("Pages")));
            pageProperty =
                pagesProperty ? CastField<FStructProperty>(pagesProperty->GetInner()) : nullptr;
        }
        if (!pagesProperty || !pageProperty || !pageProperty->GetStruct())
        {
            PS::Log<LogLevel::Error>(
                STR("Build catalogue Pages layout is incompatible with RuneSchema.\n"));
            return false;
        }

        auto* pages =
            pagesProperty->ContainerPtrToValuePtr<FScriptArray>(m_catalogue);
        if (!pages->IsValidIndex(placement.PageIndex))
        {
            PS::Log<LogLevel::Error>(
                STR("Building '{}': menu page {} does not exist.\n"),
                building->GetName(), placement.PageIndex);
            return false;
        }

        auto* pageData = static_cast<uint8*>(pages->GetData())
            + placement.PageIndex * pageProperty->GetElementSize();
        if (!collectionsProperty)
        {
            collectionsProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(
                    pageProperty->GetStruct().Get(), TEXT("Collection")));
            collectionProperty = collectionsProperty
                ? CastField<FStructProperty>(collectionsProperty->GetInner())
                : nullptr;
        }
        if (!collectionsProperty || !collectionProperty || !collectionProperty->GetStruct())
        {
            PS::Log<LogLevel::Error>(
                STR("Build catalogue Collection layout is incompatible with RuneSchema.\n"));
            return false;
        }

        if (!labelProperty || !piecesProperty)
        {
            labelProperty = PropertyHelper::GetPropertyByName(
                collectionProperty->GetStruct().Get(), TEXT("Label"));
            piecesProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(
                    collectionProperty->GetStruct().Get(), TEXT("Collection")));
            if (useBatch && labelProperty && piecesProperty)
            {
                ActiveCatalogueBatch->PagesProperty = pagesProperty;
                ActiveCatalogueBatch->PageProperty = pageProperty;
                ActiveCatalogueBatch->CollectionsProperty = collectionsProperty;
                ActiveCatalogueBatch->CollectionProperty = collectionProperty;
                ActiveCatalogueBatch->LabelProperty = labelProperty;
                ActiveCatalogueBatch->PiecesProperty = piecesProperty;
                ActiveCatalogueBatch->CataloguePropsLoaded = true;
            }
        }
        if (!labelProperty || !piecesProperty
            || !CastField<FSoftObjectProperty>(piecesProperty->GetInner())
            || piecesProperty->GetInner()->GetElementSize()
                != sizeof(UECustom::FSoftObjectPtr))
        {
            PS::Log<LogLevel::Error>(
                STR("Build catalogue item layout is incompatible with RuneSchema.\n"));
            return false;
        }

        auto* collections =
            collectionsProperty->ContainerPtrToValuePtr<FScriptArray>(pageData);
        const auto collectionSize = collectionProperty->GetElementSize();
        int32 collectionIndex = -1;

        if (useBatch)
        {
            auto& pageMap = ActiveCatalogueBatch->PageCollectionIndices[placement.PageIndex];
            if (pageMap.empty() && collections->Num() > 0)
            {
                pageMap.reserve(static_cast<std::size_t>(collections->Num()) + 8);
                for (int32 index = 0; index < collections->Num(); ++index)
                {
                    auto* coll = static_cast<uint8*>(collections->GetData()) + index * collectionSize;
                    auto* label = labelProperty->ContainerPtrToValuePtr<FText>(coll);
                    if (label) pageMap.try_emplace(PropertyHelper::GetTextAsString(*label), index);
                }
            }
            if (const auto found = pageMap.find(placement.Collection); found != pageMap.end())
                collectionIndex = found->second;
        }
        else
        {
            for (int32 index = 0; index < collections->Num(); ++index)
            {
                auto* collection =
                    static_cast<uint8*>(collections->GetData()) + index * collectionSize;
                auto* label = labelProperty->ContainerPtrToValuePtr<FText>(collection);
                if (label
                    && PropertyHelper::GetTextAsString(*label) == placement.Collection)
                {
                    collectionIndex = index;
                    break;
                }
            }
        }

        if (collectionIndex < 0)
        {
            UECustom::FScriptArrayHelper helper(collections, collectionsProperty);
            UECustom::FManagedValue value;
            helper.InitializeValue(value);
            PropertyHelper::CopyJsonValueToContainer(
                value.GetData(), labelProperty, RC::to_string(placement.Collection));
            collectionIndex = collections->Num();
            helper.Add(value);
            if (useBatch)
                ActiveCatalogueBatch->PageCollectionIndices[placement.PageIndex][placement.Collection] = collectionIndex;
        }

        auto* collection =
            static_cast<uint8*>(collections->GetData()) + collectionIndex * collectionSize;
        auto* pieces =
            piecesProperty->ContainerPtrToValuePtr<FScriptArray>(collection);
        const auto elementSize = piecesProperty->GetInner()->GetElementSize();

        if (useBatch)
        {
            const uint64_t collKey = (static_cast<uint64_t>(static_cast<uint32_t>(placement.PageIndex)) << 32)
                | static_cast<uint32_t>(collectionIndex);
            auto [it, inserted] = ActiveCatalogueBatch->CollectionPieces.try_emplace(collKey);
            if (inserted)
            {
                it->second.reserve(static_cast<std::size_t>(pieces->Num()) + 64);
                for (int32 index = 0; index < pieces->Num(); ++index)
                {
                    auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(
                        static_cast<uint8*>(pieces->GetData()) + index * elementSize);
                    it->second.insert({soft->ObjectID.AssetPath.GetPackageName(), soft->ObjectID.AssetPath.GetAssetName()});
                }
            }
            UECustom::FSoftObjectPath scratch;
            const auto& target = CachedSoftObjectPath(building, scratch);
            const SoftObjectKey key{target.AssetPath.GetPackageName(), target.AssetPath.GetAssetName()};
            if (!it->second.insert(key).second)
            {
                return true;
            }
        }
        else
        {
            for (int32 index = 0; index < pieces->Num(); ++index)
            {
                auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(
                    static_cast<uint8*>(pieces->GetData()) + index * elementSize);
                if (SameSoftObject(*soft, building))
                {
                    return true;
                }
            }
        }

        UECustom::FScriptArrayHelper helper(pieces, piecesProperty);
        UECustom::FManagedValue value;
        helper.InitializeValue(value);
        InitializeSoftObject(value.GetData(), building);
        helper.Add(value);
        return true;
    }

    void DragonWildsBuildingModLoader::RegisterHooks()
    {
        if (m_hooksRegistered)
        {
            return;
        }

        for (auto* path : UnlockHookPaths)
        {
            auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
                nullptr, nullptr, path);
            if (!function)
            {
                PS::Log<LogLevel::Warning>(
                    STR("Building unlock hook '{}' was not found.\n"), path);
                continue;
            }

            PS::RegisterNativePostHook(function,
                [](UnrealScriptFunctionCallableContext& context, void* customData) {
                    static_cast<DragonWildsBuildingModLoader*>(customData)
                        ->TryWorldRecovery(context.Context, "progress-callback");
                },
                this);
        }

        if (auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
                nullptr, nullptr, PlayerRestartPath))
        {
            PS::RegisterNativePostHook(function,
                [](UnrealScriptFunctionCallableContext& context, void* customData) {
                    static_cast<DragonWildsBuildingModLoader*>(customData)
                        ->TryWorldRecovery(context.Context, "player-restart");
                },
                this);
        }
        else
        {
            PS::Log<LogLevel::Warning>(STR(
                "Building late-world fallback hook '{}' was not found.\n"),
                PlayerRestartPath);
        }

        Hook::FCallbackOptions options{};
        options.OwnerModName = TEXT("RuneSchema");
        options.HookName = TEXT("BuildingLoaderInitGameState");
        m_initGameStateCallbackId = Hook::RegisterInitGameStatePreCallback(
            [this](Hook::TCallbackIterationData<void>&, AGameModeBase* gameMode) {
                ScheduleWorldRecovery(gameMode);
                try
                {
                    if (!EnsureWorldState(gameMode))
                        m_lastRecoveryFailure = "native building registry was not ready";
                }
                catch (const std::exception& error)
                {
                    m_lastRecoveryFailure = error.what();
                    PS::Log<LogLevel::Warning>(STR(
                        "[BUILDING-RECOVERY][DEFERRED] Pre-initialization registration raised '{}'; bounded recovery remains armed.\n"),
                        PS::ToWideSafe(error.what()));
                }
                catch (...)
                {
                    m_lastRecoveryFailure = "unknown pre-initialization exception";
                    PS::Log<LogLevel::Warning>(STR(
                        "[BUILDING-RECOVERY][DEFERRED] Pre-initialization registration raised an unknown exception; bounded recovery remains armed.\n"));
                }
            },
            options);

        if (m_initGameStateCallbackId == Hook::ERROR_ID)
        {
            PS::Log<LogLevel::Warning>(
                STR("Building world initialization callback could not be registered.\n"));
            return;
        }

        Hook::FCallbackOptions unlockOptions{};
        unlockOptions.OwnerModName = TEXT("RuneSchema");
        unlockOptions.HookName = TEXT("BuildingLoaderUnlockInitGameState");
        m_unlockGameStateCallbackId = Hook::RegisterInitGameStatePostCallback(
            [this](Hook::TCallbackIterationData<void>&, AGameModeBase* gameMode) {
                TryWorldRecovery(gameMode, "world-ready");
            },
            unlockOptions);
        if (m_unlockGameStateCallbackId == Hook::ERROR_ID)
        {
            PS::Log<LogLevel::Warning>(
                STR("Building post-initialization unlock callback could not be registered; native progress callbacks remain active.\n"));
        }

        m_hooksRegistered = true;
    }

    void DragonWildsBuildingModLoader::TryEagerSubsystemEnrollment()
    {
        if (m_applied.empty()) return;
        auto* subsystem = FindBuildingSubsystem(nullptr);
        auto* arrayProperty = subsystem ? CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(subsystem->GetClassPrivate(), TEXT("NetIdToData"))) : nullptr;
        auto* setProperty = m_catalogue ? CastField<FSetProperty>(
            PropertyHelper::GetPropertyByName(m_catalogue->GetClassPrivate(), TEXT("AllPiecesInCatalogue"))) : nullptr;
        if (!subsystem || !arrayProperty || !setProperty) return;

        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        auto* catalogueIds = setProperty->ContainerPtrToValuePtr<FScriptSet>(m_catalogue);
        if (!array || !catalogueIds || array->Num() < 700 || catalogueIds->Num() < 700) return;

        // UBuildingPieceSubsystem is a UGameInstanceSubsystem populated at boot.
        // Enroll immediately so cooked/cloned pieces receive positive placement
        // indices and map entries before the first world initializes.
        if (PrepareWorldState(nullptr))
        {
            PS::Log<LogLevel::Normal>(STR(
                "[BUILDING-REGISTRY][EAGER] Enrolled {} building(s) into UBuildingPieceSubsystem during GameInstanceInit.\n"),
                m_applied.size());
        }
    }

    bool DragonWildsBuildingModLoader::PrepareWorldState(UObject* worldContext)
    {
        // The frontend may unload/reload package-owned assets before this
        // callback. Re-resolve both catalogue and direct definitions before
        // touching any reflected field.
        m_catalogue=LoadObject(CataloguePath);
        if(!m_catalogue||!RefreshBuildingReferencesForWorld()||!RefreshBuildingCatalogueForWorld())
        {
            (void)PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3B::Report("RS-BLD-016","Error","Blocked","BuildingLoader",
                "Building world assets not ready","At least one retained building asset failed world-boundary validation.",
                {},{},"BuildingWorldBoundary","Resolution"),
                STR("Buildings cannot be registered because one or more retained assets failed world-boundary validation.\n"));
            return false;
        }

        auto* subsystem = FindBuildingSubsystem(worldContext);
        auto* arrayProperty = subsystem ? CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(
                subsystem->GetClassPrivate(), TEXT("NetIdToData"))) : nullptr;
        auto* setProperty = m_catalogue ? CastField<FSetProperty>(
            PropertyHelper::GetPropertyByName(
                m_catalogue->GetClassPrivate(), TEXT("AllPiecesInCatalogue"))) : nullptr;
        if (!subsystem || !arrayProperty || !setProperty)
        {
            (void)PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3B::Report("RS-BLD-017","Error","Blocked","BuildingLoader",
                "Native building registry unavailable","The building subsystem, native registry array, or catalogue set could not be resolved.",
                {},{},"BuildingNativeRegistry","Resolution"),
                STR("Buildings cannot be registered because the native registry is unavailable.\n"));
            return false;
        }

        // InitGameState can run again against the same persistent subsystem
        // after a frontend/world transition. Restore its native baseline before
        // taking a fresh snapshot; otherwise the previous protected state is
        // mistaken for an unsafe double reconstruction and registration aborts.
        if (m_nativeRegistrySnapshot.Subsystem == subsystem)
        {
            if (!RestoreNativeRegistry())
            {
                (void)PS::LogStructuredFallback<LogLevel::Error>(
                    PS::StructuredDiagnosticB3B::Report("RS-BLD-018","Error","Blocked","BuildingLoader",
                    "Building baseline restoration failed","The persistent native building registry baseline could not be restored for refresh.",
                    {},{},"BuildingRegistryBaseline","Finalization"),
                    STR("Building registry refresh could not restore its prior native baseline.\n"));
                return false;
            }
            PS::Log<LogLevel::Normal>(
                STR("[BUILDING-REGISTRY][REFRESH] Restored the persistent subsystem baseline before reconstruction.\n"));
        }
        else if (m_nativeRegistrySnapshot.Subsystem)
        {
            ClearWorldRegistryState();
        }

        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        auto* catalogueIds = setProperty->ContainerPtrToValuePtr<FScriptSet>(m_catalogue);
        if (array->Num() < 700 || catalogueIds->Num() < 700)
        {
            (void)PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3B::Report("RS-BLD-019","Error","Blocked","BuildingLoader",
                "Native building registry incomplete","The native registry array or catalogue set contained fewer than the required baseline entries.",
                {},{},"BuildingNativeRegistry","Validation"),
                STR("Buildings were not registered because the native registry is incomplete.\n"));
            return false;
        }

        bool protectedRegistry = false;
        try
        {
            protectedRegistry = ProtectWorldRegistry(subsystem);
        }
        catch (const std::exception& error)
        {
            PS::Log<LogLevel::Error>(
                STR("Deterministic Building registry registration raised an error: {}\n"),
                PS::ToWideSafe(error.what()));
        }
        if (!protectedRegistry)
        {
            if (m_nativeRegistrySnapshot.Subsystem)
            {
                if (!RestoreNativeRegistry())
                {
                    (void)PS::LogStructuredFallback<LogLevel::Error>(
                        PS::StructuredDiagnosticB3B::Report("RS-BLD-021","Error","Partial","BuildingLoader",
                        "Building registry rollback failed","After the registration attempt failed, restoration of the prior native registry baseline also failed; transient state was retained.",
                        {},{},"BuildingRegistryRollback","Finalization"),
                        STR("Custom Building registry rollback failed; transient state was retained.\n"));
                }
            }
            else
            {
                ClearWorldRegistryState();
            }

            (void)PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3B::Report("RS-BLD-020","Error","Blocked","BuildingLoader",
                "Building world registration aborted","Protection of the deterministic native building registry did not succeed; registration was aborted.",
                {},{},"BuildingRegistryProtection","Application"),
                STR("Deterministic Building registry registration failed; Building registration was aborted.\n"));
            return false;
        }

        // Registry reconstruction belongs to the pre-initialization lane.
        // Player progress components are selected and updated by the matching
        // post callback, after the new world has finished replacing any stale
        // frontend/previous-world components.
        return true;
    }

    bool DragonWildsBuildingModLoader::EnsureWorldState(UObject* worldContext)
    {
        if (!worldContext || !worldContext->GetWorld()) return false;

        if (auto* registered = m_registeredWorldContext.Get();
            m_worldRegistryReady
            && registered
            && registered->GetWorld() == worldContext->GetWorld())
            return true;

        m_worldRegistryReady = false;
        if (!PrepareWorldState(worldContext)) return false;
        m_registeredWorldContext.Assign(worldContext);
        m_worldRegistryReady = true;
        return true;
    }

    void DragonWildsBuildingModLoader::ScheduleWorldRecovery(UObject* worldContext)
    {
        if (!worldContext || !worldContext->GetWorld()) return;
        if (IsFrontEndWorld(worldContext->GetWorld()))
        {
            // The menu has no live player progress. Cancel any prior world's
            // retry instead of reporting an expected absence as a timeout.
            m_pendingWorldContext.Reset();
            m_recoveryElapsed = 0.0f;
            m_recoveryInterval = 0.0f;
            m_lastRecoveryFailure.clear();
            return;
        }

        auto* pending = m_pendingWorldContext.Get();
        if (pending && pending->GetWorld() == worldContext->GetWorld()) return;

        auto* registered = m_registeredWorldContext.Get();
        if (!registered || registered->GetWorld() != worldContext->GetWorld())
            m_worldRegistryReady = false;

        m_pendingWorldContext.Assign(worldContext);
        m_recoveryElapsed = 0.0f;
        m_recoveryInterval = 0.0f;
        m_lastRecoveryFailure.clear();

        if (m_recoveryTickCallbackId == Hook::ERROR_ID)
        {
            Hook::FCallbackOptions retryOptions{};
            retryOptions.OwnerModName = TEXT("RuneSchema");
            retryOptions.HookName = TEXT("BuildingLoaderBoundedRecovery");
            m_recoveryTickCallbackId = Hook::RegisterEngineTickPostCallback(
                [this](Hook::TCallbackIterationData<void>&, UEngine*,
                    float deltaSeconds, bool) {
                    PS::DeferredHookCleanup::Scope cleanupScope;
                    if (m_recoveryTickCallbackId == Hook::ERROR_ID) return;
                    if (m_pendingWorldContext.Get()) PS::SlowWork::Measure("buildings.recovery",[&]{RetryWorldRecovery(deltaSeconds);});
                    if (!m_pendingWorldContext.Get())
                    {
                        PS::DeferredHookCleanup::Retire(std::exchange(m_recoveryTickCallbackId, Hook::ERROR_ID));
                    }
                },
                retryOptions);
            if (m_recoveryTickCallbackId == Hook::ERROR_ID)
            {
                PS::Log<LogLevel::Warning>(STR(
                    "Building bounded recovery could not be scheduled; normal world and player callbacks remain active.\n"));
            }
        }
    }

    bool DragonWildsBuildingModLoader::TryWorldRecovery(
        UObject* worldContext, const char* source)
    {
        if (!worldContext || !worldContext->GetWorld()) return false;
        if (IsFrontEndWorld(worldContext->GetWorld())) return true;
        ScheduleWorldRecovery(worldContext);

        try
        {
            if (!EnsureWorldState(worldContext))
            {
                m_lastRecoveryFailure = "native building registry was not ready";
                return false;
            }

            if (m_unlocks.empty())
            {
                m_pendingWorldContext.Reset();
                m_recoveryElapsed = 0.0f;
                m_recoveryInterval = 0.0f;
                m_lastRecoveryFailure.clear();
                return true;
            }

            const bool reportDeferred = !source
                || std::strcmp(source, "bounded-retry") != 0;
            const auto unlock = ApplyUnlocksToWorld(worldContext, reportDeferred);
            if (!unlock.Applied)
            {
                if (!unlock.ProgressComponents && PS::Storefront::IsDedicatedServer()
                    && source && std::strcmp(source, "world-ready") == 0)
                {
                    // A headless world normally has no player ProgressComponent
                    // during InitGameState. The native progress and ClientRestart
                    // callbacks will re-arm recovery when a player actually joins.
                    m_pendingWorldContext.Reset();
                    m_recoveryElapsed = 0.0f;
                    m_recoveryInterval = 0.0f;
                    m_lastRecoveryFailure.clear();
                    PS::Log<LogLevel::Normal>(STR(
                        "[SERVER][BUILDING-UNLOCK][AWAITING-PLAYER] World registry is ready; unlock delivery will begin when a player ProgressComponent becomes available.\n"));
                    return true;
                }
                m_lastRecoveryFailure = unlock.ProgressComponents
                    ? "Live progress was found, but mod building unlocks could not be verified"
                    : "Waiting for a live player progress component";
                return false;
            }

            const bool recoveredLate = m_recoveryElapsed > 0.0f
                || (source && std::strcmp(source, "world-ready") != 0);
            m_pendingWorldContext.Reset();
            m_recoveryElapsed = 0.0f;
            m_recoveryInterval = 0.0f;
            m_lastRecoveryFailure.clear();
            if (recoveredLate)
            {
                PS::Log<LogLevel::Normal>(STR(
                    "[BUILDING-RECOVERY][VERIFIED] source='{}' registry=true unlocks=true; bounded recovery stopped.\n"),
                    PS::ToWideSafe(source ? source : "unknown"));
            }
            return true;
        }
        catch (const std::exception& error)
        {
            m_lastRecoveryFailure = error.what();
            if (!source || std::strcmp(source, "bounded-retry") != 0)
            {
                PS::Log<LogLevel::Warning>(STR(
                    "[BUILDING-RECOVERY][DEFERRED] source='{}' raised '{}'; bounded recovery remains armed.\n"),
                    PS::ToWideSafe(source ? source : "unknown"),
                    PS::ToWideSafe(error.what()));
            }
        }
        catch (...)
        {
            m_lastRecoveryFailure = "unknown world recovery exception";
            if (!source || std::strcmp(source, "bounded-retry") != 0)
            {
                PS::Log<LogLevel::Warning>(STR(
                    "[BUILDING-RECOVERY][DEFERRED] source='{}' raised an unknown exception; bounded recovery remains armed.\n"),
                    PS::ToWideSafe(source ? source : "unknown"));
            }
        }
        return false;
    }

    void DragonWildsBuildingModLoader::RetryWorldRecovery(float deltaSeconds)
    {
        auto* worldContext = m_pendingWorldContext.Get();
        if (!worldContext)
        {
            m_pendingWorldContext.Reset();
            return;
        }

        const auto elapsed = std::max(0.0f, deltaSeconds);
        m_recoveryElapsed += elapsed;
        m_recoveryInterval += elapsed;
        if (m_recoveryInterval < BuildingRecoveryIntervalSeconds) return;
        m_recoveryInterval = 0.0f;

        if (TryWorldRecovery(worldContext, "bounded-retry")) return;
        if (m_recoveryElapsed < BuildingRecoveryTimeoutSeconds) return;

        (void)PS::LogStructuredFallback<LogLevel::Warning>(
            PS::StructuredDiagnosticB3B::Report("RS-BLD-022","Warning","Blocked","BuildingLoader",
            "Building world recovery timed out",m_lastRecoveryFailure.empty()
                ? "World readiness could not be verified before bounded recovery stopped."
                : m_lastRecoveryFailure,
            {},{},"BuildingWorldRecovery","Finalization"),
            STR(
            "[BUILDING-RECOVERY][TIMEOUT] Timed retry ended after {} seconds: {}. Recovery can retry on the next native player or progress callback.\n"),
            BuildingRecoveryTimeoutSeconds,
            PS::ToWideSafe(m_lastRecoveryFailure.empty()
                ? "world readiness could not be verified"
                : m_lastRecoveryFailure.c_str()));
        m_pendingWorldContext.Reset();
        m_recoveryElapsed = 0.0f;
        m_recoveryInterval = 0.0f;
    }

    bool DragonWildsBuildingModLoader::RefreshBuildingCatalogueForWorld()
    {
        if(!m_catalogue)return false;
        ScopedCatalogueBatch catalogueBatch(m_catalogue);
        for(const auto& definition:m_definitions) {
            const auto identity=Identity(definition.Owner,definition.Key);
            if(!m_applied.contains(identity))continue;
            auto* building=GetValidBuilding(identity);
            if(!building) {
                PS::Log<LogLevel::Error>(STR("[BUILDING-CATALOGUE][FAILED] owner='{}' key='{}' has no valid object.\n"),
                    definition.Owner,RC::to_generic_string(definition.Key));
                return false;
            }
            if(!AddPersistenceIdentity(building))return false;
            auto placements=definition.InheritSourcePlacement
                ? FindSourcePlacements(building) : definition.Targets;
            if(placements.empty()&&!definition.Declared) {
                PS::Log<LogLevel::Error>(STR("[BUILDING-CATALOGUE][FAILED] owner='{}' key='{}' has no placement.\n"),
                    definition.Owner,RC::to_generic_string(definition.Key));
                return false;
            }
            for(const auto& placement:placements)if(!AddToMenu(building,placement))return false;
            PS::Log<LogLevel::Verbose>(STR("[BUILDING-CATALOGUE][VERIFIED] owner='{}' key='{}' placements={} object='{}'.\n"),
                definition.Owner,RC::to_generic_string(definition.Key),placements.size(),building->GetPathName());
        }
        return true;
    }

    bool DragonWildsBuildingModLoader::ApplyUnlocks(UObject* progressComponent)
    {
        if (!progressComponent || m_unlocks.empty())
        {
            return false;
        }

        std::vector<UObject*> buildings;
        for (const auto& key : m_unlocks)
        {
            if(auto* building=GetValidBuilding(key))buildings.push_back(building);
        }
        if (buildings.empty()) return false;

        auto* unlockedProperty = CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(
                progressComponent->GetClassPrivate(), TEXT("BuildingsUnlocked")));
        std::vector<UObject*> newlyUnlocked;
        if (unlockedProperty
            && CastField<FObjectProperty>(unlockedProperty->GetInner()))
        {
            auto* unlocked =
                unlockedProperty->ContainerPtrToValuePtr<FScriptArray>(progressComponent);
            const auto elementSize = unlockedProperty->GetInner()->GetElementSize();
            UECustom::FScriptArrayHelper helper(unlocked, unlockedProperty);

            std::unordered_set<UObject*> existingUnlocked;
            existingUnlocked.reserve(static_cast<std::size_t>(std::max(0, unlocked->Num())) + buildings.size());
            for (int32 index = 0; index < unlocked->Num(); ++index)
            {
                UObject* current = nullptr;
                std::memcpy(
                    &current,
                    static_cast<uint8*>(unlocked->GetData()) + index * elementSize,
                    sizeof(current));
                if (current) existingUnlocked.insert(current);
            }

            for (auto* building : buildings)
            {
                if (existingUnlocked.insert(building).second)
                {
                    UECustom::FManagedValue value;
                    helper.InitializeValue(value);
                    std::memcpy(value.GetData(), &building, sizeof(building));
                    helper.Add(value);
                    newlyUnlocked.push_back(building);
                }
            }
        }

        // Authored building unlocks are learn-once character progress, matching crafting recipes.
        // Remove any legacy exclusions from BuildingsUnlockedThatShouldNotPersist so the character
        // saves them permanently and never re-triggers unlock alerts on every load.
        auto* sessionOnlyProperty = CastField<FSetProperty>(
            PropertyHelper::GetPropertyByName(
                progressComponent->GetClassPrivate(),
                TEXT("BuildingsUnlockedThatShouldNotPersist")));
        if (sessionOnlyProperty)
        {
            UECustom::FScriptSetHelper helper(
                sessionOnlyProperty,
                sessionOnlyProperty->ContainerPtrToValuePtr<void>(progressComponent));
            if (helper.Num() > 0)
            {
                for (auto* building : buildings)
                {
                    helper.Remove(&building);
                    if (helper.Num() == 0) break;
                }
            }
        }

        size_t visible = 0;
        if (unlockedProperty)
        {
            auto* unlocked =
                unlockedProperty->ContainerPtrToValuePtr<FScriptArray>(progressComponent);
            const auto elementSize = unlockedProperty->GetInner()->GetElementSize();
            std::unordered_set<UObject*> verifiedUnlocked;
            verifiedUnlocked.reserve(static_cast<std::size_t>(std::max(0, unlocked->Num())));
            for (int32 index = 0; index < unlocked->Num(); ++index)
            {
                UObject* current = nullptr;
                std::memcpy(&current,
                    static_cast<uint8*>(unlocked->GetData()) + index * elementSize,
                    sizeof(current));
                if (current) verifiedUnlocked.insert(current);
            }
            for (auto* building : buildings)
                if (verifiedUnlocked.contains(building)) ++visible;
        }
        size_t sessionOnly = 0;
        if (sessionOnlyProperty)
        {
            UECustom::FScriptSetHelper helper(
                sessionOnlyProperty,
                sessionOnlyProperty->ContainerPtrToValuePtr<void>(progressComponent));
            if (helper.Num() > 0)
            {
                for (auto* building : buildings)
                    if (helper.Contains(&building)) ++sessionOnly;
            }
        }

        if (visible != buildings.size() || sessionOnly != 0)
        {
            PS::Log<LogLevel::Error>(STR(
                "[BUILDING-UNLOCK][FAILED] component='{}' requested={} visible={} session_only={}.\n"),
                progressComponent->GetPathName(), buildings.size(), visible, sessionOnly);
            return false;
        }

        if (!newlyUnlocked.empty())
        {
            try
            {
                NotifyBuildingUnlocks(progressComponent, newlyUnlocked);
            }
            catch (const std::exception& error)
            {
                PS::Log<LogLevel::Warning>(STR(
                    "Building unlock state was verified, but its UI notification raised '{}'.\n"),
                    PS::ToWideSafe(error.what()));
            }
            catch (...)
            {
                PS::Log<LogLevel::Warning>(STR(
                    "Building unlock state was verified, but its UI notification raised an unknown exception.\n"));
            }
        }

        if (!newlyUnlocked.empty())
        {
            PS::Log<LogLevel::Normal>(STR(
                "[BUILDING-UNLOCK][VERIFIED] world='{}' component='{}' requested={} newly_visible={}.\n"),
                progressComponent->GetWorld() ? TEXT("active") : TEXT("<none>"),
                progressComponent->GetPathName(), buildings.size(), newlyUnlocked.size());
        }
        else
        {
            PS::Log<LogLevel::Verbose>(STR(
                "[BUILDING-UNLOCK][UNCHANGED] component='{}' already contains all {} requested building(s).\n"),
                progressComponent->GetPathName(), buildings.size());
        }
        return true;
    }

    DragonWildsBuildingModLoader::WorldUnlockResult DragonWildsBuildingModLoader::ApplyUnlocksToWorld(
        UObject* worldContext, bool reportDeferred)
    {
        WorldUnlockResult result;
        if (!m_progressComponentClass || m_unlocks.empty()) return result;

        auto* targetWorld = worldContext ? worldContext->GetWorld() : nullptr;
        const auto apply = [&](UObject* candidate) {
            if (!candidate || !candidate->IsA(m_progressComponentClass)
                || candidate->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject
                    | RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad))
                || (targetWorld && candidate->GetWorld() != targetWorld)) return;
            ++result.ProgressComponents;
            if (ApplyUnlocks(candidate)) ++result.Applied;
        };

        // A native progress callback already identifies the live component.
        // Use it even when the current world census has not found it yet.
        apply(worldContext);

        TArray<UObject*> candidates;
        UECustom::UObjectGlobals::GetObjectsOfClass(m_progressComponentClass, candidates, true);
        for (auto* candidate : candidates)
            if (candidate != worldContext) apply(candidate);

        if (!result.Applied && reportDeferred)
        {
            PS::Log<LogLevel::Verbose>(STR(
                "[BUILDING-UNLOCK][DEFERRED] World '{}' has {} live progress component(s) and no verified unlocks.\n"),
                worldContext ? worldContext->GetPathName() : TEXT("<any>"), result.ProgressComponents);
        }
        return result;
    }

    void DragonWildsBuildingModLoader::NotifyBuildingUnlocks(
        UObject* progressComponent, const std::vector<UObject*>& buildings) const
    {
        if (!progressComponent || buildings.empty()) return;

        auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(
            nullptr, nullptr,
            TEXT("/Script/Dominion.ProgressComponent:BP_OnBuildingsUnlocked"));
        auto* arrayProperty = function ? CastField<FArrayProperty>(
            function->FindProperty(FName(TEXT("BuildingDataRefs"), FNAME_Find))) : nullptr;
        auto* loadedProperty = function ? CastField<FBoolProperty>(
            function->FindProperty(FName(TEXT("bFromLoadedState"), FNAME_Find))) : nullptr;
        if (!function || !arrayProperty || !loadedProperty
            || !CastField<FObjectProperty>(arrayProperty->GetInner()))
        {
            PS::Log<LogLevel::Warning>(STR(
                "Building unlock state was applied, but its native UI notification is unavailable.\n"));
            return;
        }

        std::vector<uint8_t> parameters(function->GetParmsSize());
        arrayProperty->InitializeValue_InContainer(parameters.data());
        try
        {
            auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(
                parameters.data());
            UECustom::FScriptArrayHelper helper(array, arrayProperty);
            for (auto* building : buildings)
            {
                UECustom::FManagedValue value;
                helper.InitializeValue(value);
                std::memcpy(value.GetData(), &building, sizeof(building));
                helper.Add(value);
            }
            loadedProperty->SetPropertyValueInContainer(parameters.data(), true);
            progressComponent->ProcessEvent(function, parameters.data());
            arrayProperty->DestroyValue_InContainer(parameters.data());
        }
        catch (...)
        {
            try { arrayProperty->DestroyValue_InContainer(parameters.data()); }
            catch (...) {}
            throw;
        }
    }

    UObject* DragonWildsBuildingModLoader::FindBuildingSubsystem(
        UObject* worldContext) const
    {
        TArray<UObject*> candidates;
        UECustom::UObjectGlobals::GetObjectsOfClass(
            m_buildingPieceSubsystemClass, candidates, true);

        UObject* fallback = nullptr;
        int32 usable = 0;
        for (auto* candidate : candidates)
        {
            if (candidate && !candidate->HasAnyFlags(
                static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
            {
                fallback = candidate;
                usable++;
                if (worldContext && candidate->GetWorld() == worldContext->GetWorld())
                {
                    return candidate;
                }
            }
        }

        return usable == 1 ? fallback : nullptr;
    }

    bool DragonWildsBuildingModLoader::CaptureNativeRegistry(UObject* subsystem)
    {
        if (m_nativeRegistrySnapshot.Subsystem)
        {
            if (m_nativeRegistrySnapshot.Subsystem == subsystem)
            {
                PS::Log<LogLevel::Error>(
                    STR("Building registry protection refused to snapshot an already reconstructed subsystem.\n"));
            }
            else
            {
                PS::Log<LogLevel::Error>(
                    STR("Building registry protection found stale world state from another subsystem.\n"));
            }
            return false;
        }

        auto* cls = subsystem ? subsystem->GetClassPrivate() : nullptr;
        auto* arrayProperty = cls ? CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(cls, TEXT("NetIdToData"))) : nullptr;
        auto* reverseProperty = cls ? CastField<FMapProperty>(
            PropertyHelper::GetPropertyByName(cls, TEXT("DataToNetIdMap"))) : nullptr;
        auto* persistenceProperty = cls ? CastField<FMapProperty>(
            PropertyHelper::GetPropertyByName(cls, TEXT("PersistenceIDToDataMap"))) : nullptr;
        auto* internalProperty = cls ? CastField<FMapProperty>(
            PropertyHelper::GetPropertyByName(cls, TEXT("InternalNameToDataMap"))) : nullptr;
        auto* assetProperty = cls ? CastField<FMapProperty>(
            PropertyHelper::GetPropertyByName(cls, TEXT("AssetNameToDataMap"))) : nullptr;
        if (!arrayProperty || !reverseProperty || !persistenceProperty || !internalProperty)
        {
            return false;
        }

        NativeRegistrySnapshot snapshot;
        snapshot.Subsystem = subsystem;
        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        const auto elementSize = arrayProperty->GetInner()->GetElementSize();
        for (int32 index = 0; index < array->Num(); ++index)
        {
            UObject* object = nullptr;
            std::memcpy(&object, static_cast<uint8*>(array->GetData()) + index * elementSize,
                sizeof(object));
            if (!object) return false;
            snapshot.NetIdToData.push_back(object);
            auto* indexProperty = CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(
                object->GetClassPrivate(), TEXT("BuildingPieceDataIndex")));
            if (!indexProperty) return false;
            snapshot.BuildingPieceDataIndices.emplace(object, static_cast<int32>(
                indexProperty->GetSignedIntPropertyValue(
                    indexProperty->ContainerPtrToValuePtr<void>(object))));
        }

        UECustom::FScriptMapHelper reverse(
            reverseProperty, reverseProperty->ContainerPtrToValuePtr<void>(subsystem));
        reverse.ForEachPair([&](void* key, void* value) {
            UObject* object = nullptr;
            uint16 index = 0;
            std::memcpy(&object, key, sizeof(object));
            std::memcpy(&index, value, sizeof(index));
            snapshot.DataToNetIdMap.emplace_back(object, index);
        });
        const auto captureStringMap = [&](FMapProperty* property,
                std::vector<RegistryStringMapEntry>& entries) {
            UECustom::FScriptMapHelper map(
                property, property->ContainerPtrToValuePtr<void>(subsystem));
            map.ForEachPair([&](void* key, void* value) {
                UObject* object = nullptr;
                std::memcpy(&object, value, sizeof(object));
                entries.push_back({ *static_cast<FString*>(key), object });
            });
        };
        captureStringMap(persistenceProperty, snapshot.PersistenceIDToDataMap);
        captureStringMap(internalProperty, snapshot.InternalNameToDataMap);
        if (assetProperty) captureStringMap(assetProperty, snapshot.AssetNameToDataMap);
        m_nativeRegistrySnapshot = std::move(snapshot);
        return true;
    }

    bool DragonWildsBuildingModLoader::RestoreNativeRegistry()
    {
        auto* subsystem = m_nativeRegistrySnapshot.Subsystem;
        if (!subsystem) return true;
        auto* cls = subsystem->GetClassPrivate();
        auto* arrayProperty = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(
            cls, TEXT("NetIdToData")));
        auto* reverseProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            cls, TEXT("DataToNetIdMap")));
        auto* persistenceProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            cls, TEXT("PersistenceIDToDataMap")));
        auto* internalProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            cls, TEXT("InternalNameToDataMap")));
        auto* assetProperty = CastField<FMapProperty>(PropertyHelper::GetPropertyByName(
            cls, TEXT("AssetNameToDataMap")));
        if (!arrayProperty || !reverseProperty || !persistenceProperty || !internalProperty)
            return false;

        auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        UECustom::FScriptArrayHelper arrayHelper(array, arrayProperty);
        arrayHelper.Empty();
        for (auto* object : m_nativeRegistrySnapshot.NetIdToData)
        {
            UECustom::FManagedValue value;
            arrayHelper.InitializeValue(value);
            std::memcpy(value.GetData(), &object, sizeof(object));
            arrayHelper.Add(value);
        }

        const auto clearMap = [&](FMapProperty* property) {
            UECustom::FScriptMapHelper map(
                property, property->ContainerPtrToValuePtr<void>(subsystem));
            map.Empty();
        };
        clearMap(reverseProperty);
        clearMap(persistenceProperty);
        clearMap(internalProperty);
        if (assetProperty) clearMap(assetProperty);

        UECustom::FScriptMapHelper reverse(
            reverseProperty, reverseProperty->ContainerPtrToValuePtr<void>(subsystem));
        for (const auto& [object, index] : m_nativeRegistrySnapshot.DataToNetIdMap)
        {
            UECustom::FManagedValue pair; reverse.InitializePair(pair);
            std::memcpy(reverse.GetKeyPtr(pair.GetData()), &object, sizeof(object));
            std::memcpy(reverse.GetValuePtr(pair.GetData()), &index, sizeof(index));
            reverse.Add(pair);
        }
        reverse.Rehash();
        const auto restoreStringMap = [&](FMapProperty* property,
                const std::vector<RegistryStringMapEntry>& entries) {
            UECustom::FScriptMapHelper map(
                property, property->ContainerPtrToValuePtr<void>(subsystem));
            for (const auto& entry : entries)
            {
                UECustom::FManagedValue pair; map.InitializePair(pair);
                *static_cast<FString*>(map.GetKeyPtr(pair.GetData())) = entry.Key;
                std::memcpy(map.GetValuePtr(pair.GetData()), &entry.Value, sizeof(entry.Value));
                map.Add(pair);
            }
            map.Rehash();
        };
        restoreStringMap(persistenceProperty, m_nativeRegistrySnapshot.PersistenceIDToDataMap);
        restoreStringMap(internalProperty, m_nativeRegistrySnapshot.InternalNameToDataMap);
        if (assetProperty) restoreStringMap(assetProperty, m_nativeRegistrySnapshot.AssetNameToDataMap);
        std::unordered_map<UClass*, FNumericProperty*> indexPropCache;
        for (const auto& [object, index] : m_nativeRegistrySnapshot.BuildingPieceDataIndices)
        {
            auto* cls = object->GetClassPrivate();
            auto [it, inserted] = indexPropCache.try_emplace(cls, nullptr);
            if (inserted)
                it->second = CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(
                    cls, TEXT("BuildingPieceDataIndex")));
            auto* property = it->second;
            property->SetIntPropertyValue(property->ContainerPtrToValuePtr<void>(object),
                static_cast<int64>(index));
        }

        size_t reverseCount = 0;
        size_t persistenceCount = 0;
        size_t internalCount = 0;
        reverse.ForEachPair([&](void*, void*) { ++reverseCount; });
        UECustom::FScriptMapHelper restoredPersistence(
            persistenceProperty, persistenceProperty->ContainerPtrToValuePtr<void>(subsystem));
        restoredPersistence.ForEachPair([&](void*, void*) { ++persistenceCount; });
        UECustom::FScriptMapHelper restoredInternal(
            internalProperty, internalProperty->ContainerPtrToValuePtr<void>(subsystem));
        restoredInternal.ForEachPair([&](void*, void*) { ++internalCount; });
        size_t assetCount = 0;
        if (assetProperty)
        {
            UECustom::FScriptMapHelper restoredAsset(
                assetProperty, assetProperty->ContainerPtrToValuePtr<void>(subsystem));
            restoredAsset.ForEachPair([&](void*, void*) { ++assetCount; });
        }
        bool valid = array->Num() == static_cast<int32>(m_nativeRegistrySnapshot.NetIdToData.size())
            && reverseCount == m_nativeRegistrySnapshot.DataToNetIdMap.size()
            && persistenceCount == m_nativeRegistrySnapshot.PersistenceIDToDataMap.size()
            && internalCount == m_nativeRegistrySnapshot.InternalNameToDataMap.size()
            && (!assetProperty || assetCount == m_nativeRegistrySnapshot.AssetNameToDataMap.size());
        for (int32 index = 0; valid && index < array->Num(); ++index)
        {
            UObject* object = nullptr;
            std::memcpy(&object,
                static_cast<uint8*>(array->GetData())
                    + index * arrayProperty->GetInner()->GetElementSize(),
                sizeof(object));
            valid = object == m_nativeRegistrySnapshot.NetIdToData[index];
        }

        if (!valid)
        {
            PS::Log<LogLevel::Error>(
                STR("Native Building registry restoration audit failed; "
                    "registry snapshot retained for safety.\n"));
            return false;
        }
        ClearWorldRegistryState();
        return true;
    }

    void DragonWildsBuildingModLoader::ClearWorldRegistryState()
    {
        m_nativeRegistrySnapshot = {};
        m_networkWorld.Reset();m_networkIdentity={};m_networkNativeCount=0;
    }

    nlohmann::json DragonWildsBuildingModLoader::NetworkIdentityManifest()
    {
        using PS::NetworkIdentitySync::Require;
        auto* subsystem=FindBuildingSubsystem();
        auto* property=subsystem?CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(subsystem->GetClassPrivate(),TEXT("NetIdToData"))):nullptr;
        auto* inner=property?CastField<FObjectPropertyBase>(property->GetInner()):nullptr;
        Require(inner&&inner->GetElementSize()==sizeof(UObject*),"Building registry is not ready for pre-join planning");
        std::map<std::string,nlohmann::json> active;
        std::unordered_set<UObject*> managed;
        std::unordered_map<UClass*,std::pair<FStrProperty*,std::string>> classProps;
        const auto row=[expected=inner->GetPropertyClass().Get(),&classProps](UObject* object){
            Require(expected && object && object->IsA(expected),"Building registry object has the wrong native class");
            auto* cls=object->GetClassPrivate();
            auto [it,inserted]=classProps.try_emplace(cls);
            if(inserted&&cls){
                it->second.first=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls,TEXT("PersistenceID")));
                it->second.second=RC::to_string(cls->GetPathName());
            }
            auto* id=it->second.first;
            Require(id!=nullptr,"Building persistence identity is unavailable");
            const auto identity=BuildingFStringToUtf8(id->ContainerPtrToValuePtr<FString>(object));
            Require(!identity.empty(),"Building persistence identity is empty");
            return nlohmann::json{{"path",RC::to_string(object->GetPathName())},{"identity",identity},{"type",it->second.second}};
        };
        for(const auto& definition:m_definitions){
            const auto identity=Identity(definition.Owner,definition.Key);if(!m_applied.contains(identity))continue;
            auto* object=GetValidBuilding(identity);const auto value=row(object);
            Require(managed.insert(object).second&&active.emplace(value.at("identity").get<std::string>(),value).second,"Duplicate managed building identity");
        }
        auto* array=property->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        Require(array->Num()>0&&array->Num()<=PS::NetworkIdentityPlan::Capacity,"Invalid native building registry size");
        auto native=nlohmann::json::array(),entries=nlohmann::json::array();
        std::set<std::string> nativeIds;
        for(int32 i=0;i<array->Num();++i){
            UObject* object=nullptr;std::memcpy(&object,static_cast<uint8*>(array->GetData())+i*sizeof(object),sizeof(object));
            if(managed.contains(object))continue;
            auto value=row(object);const auto identity=value.at("identity").get<std::string>();
            Require(nativeIds.insert(identity).second&&!active.contains(identity),"Native and mod building identities collide");native.push_back(std::move(value));
        }
        Require(!native.empty()&&native.size()+active.size()<=PS::NetworkIdentityPlan::Capacity,"Building registry capacity exceeded");
        if(m_networkOrder.empty()){for(const auto& [identity,value]:active)entries.push_back(value);}
        else{
            Require(m_networkOrder.size()==active.size(),"Building definitions changed after authority planning");
            std::set<std::string> used;
            for(const auto& identity:m_networkOrder){Require(active.contains(identity)&&used.insert(identity).second,"Building authority order is stale");entries.push_back(active.at(identity));}
        }
        return {{"prefixCount",native.size()},{"prefixFingerprint",PS::CacheBundleIO::Hash(native.dump())},{"entries",std::move(entries)}};
    }

    std::vector<std::string> DragonWildsBuildingModLoader::PlanNetworkOrder(const std::vector<std::size_t>& order)
    {
        const auto entries=NetworkIdentityManifest().at("entries");
        PS::NetworkIdentitySync::Require(order.size()==entries.size(),"Building order is incomplete");
        std::vector<std::string> result;result.reserve(order.size());std::set<std::size_t> used;
        for(const auto index:order){
            PS::NetworkIdentitySync::Require(index<entries.size()&&used.insert(index).second,"Building order is not a permutation");
            result.push_back(entries.at(index).at("identity").get<std::string>());
        }
        return result;
    }

    void DragonWildsBuildingModLoader::SetNetworkOrder(std::vector<std::string> order) noexcept
    {
        // Apply only when constructing the next world registry, never to a live world.
        m_networkPreviousContext=m_registeredWorldContext;
        m_networkOrder=std::move(order);m_networkIdentity={};m_networkWorld.Reset();
    }

    PS::BuildingNetworkGuard::Registry DragonWildsBuildingModLoader::NetworkIdentity(UObject* context)
    {
        auto* world=context?context->GetWorld():nullptr;
        if(!world||(!m_applied.empty()&&(!m_worldRegistryReady
            ||!m_registeredWorldContext.Get()||m_registeredWorldContext.Get()->GetWorld()!=world)))return {};
        const auto shared=PS::NetworkIdentityState::GetAuthorityBuildingCount();
        if(m_networkWorld.Get()==world&&m_networkIdentity.Valid()&&m_networkIdentity.SharedCount==
            (shared>=m_networkIdentity.NativeCount&&shared<=m_networkIdentity.Count?shared:0))return m_networkIdentity;
        auto* subsystem=FindBuildingSubsystem(context);
        auto* property=subsystem?CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(
            subsystem->GetClassPrivate(),TEXT("NetIdToData"))):nullptr;
        auto* inner=property?CastField<FObjectPropertyBase>(property->GetInner()):nullptr;
        if(!inner||inner->GetElementSize()!=sizeof(UObject*))return {};
        auto* array=property->ContainerPtrToValuePtr<FScriptArray>(subsystem);
        if(array->Num()<=0||array->Num()>PS::NetworkIdentityPlan::Capacity)return {};
        const auto native=m_applied.empty()?std::size_t(array->Num()):m_networkNativeCount;
        if(!native||native>std::size_t(array->Num()))return {};
        std::vector<std::string> rows;std::unordered_set<std::string> ids;
        rows.reserve(static_cast<std::size_t>(array->Num()));
        ids.reserve(static_cast<std::size_t>(array->Num()));
        struct BuildingNetProps{FStrProperty* Id=nullptr;FNumericProperty* Number=nullptr;std::string ClassPath;};
        std::unordered_map<UClass*,BuildingNetProps> propCache;
        for(int32 index=0;index<array->Num();++index){
            UObject* object=nullptr;std::memcpy(&object,static_cast<uint8*>(array->GetData())+index*sizeof(object),sizeof(object));
            if(!object)return {};
            auto* cls=object->GetClassPrivate();
            auto [it,inserted]=propCache.try_emplace(cls);
            if(inserted&&cls){
                it->second.Id=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(cls,TEXT("PersistenceID")));
                it->second.Number=CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(cls,TEXT("BuildingPieceDataIndex")));
                it->second.ClassPath=RC::to_string(cls->GetPathName());
            }
            auto* id=it->second.Id;
            auto* number=it->second.Number;
            if(!id||!number||number->GetSignedIntPropertyValue(number->ContainerPtrToValuePtr<void>(object))!=index)return {};
            const auto identity=BuildingFStringToUtf8(id->ContainerPtrToValuePtr<FString>(object));
            if(identity.empty()||!ids.insert(identity).second)return {};
            rows.push_back(nlohmann::json::array({identity,it->second.ClassPath}).dump());
        }
        m_networkIdentity={native,rows.size(),PS::NetworkIdentityPlan::Fingerprint(std::span(rows).first(native)),PS::NetworkIdentityPlan::Fingerprint(rows)};
        if(shared>=native&&shared<=rows.size()){
            m_networkIdentity.SharedCount=shared;m_networkIdentity.SharedFingerprint=PS::NetworkIdentityPlan::Fingerprint(std::span(rows).first(shared));
        }
        m_networkWorld.Assign(world);return m_networkIdentity;
    }

    UObject* DragonWildsBuildingModLoader::LoadObject(
        const RC::StringType& path) const
    {
        if (auto* object = UECustom::UObjectGlobals::StaticFindObject(
            nullptr, nullptr, path.c_str(), false))
        {
            return object;
        }

        UECustom::TSoftObjectPtr<UObject> soft{
            UECustom::FSoftObjectPath(path)
        };
        return UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
    }

    RC::StringType DragonWildsBuildingModLoader::Identity(
        const RC::StringType& owner, const RC::StringType& key)
    {
        return owner + TEXT("\n") + key;
    }
}
