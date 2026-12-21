#include "Loader/DragonWildsRegionLoader.h"
#include "Core/RegionLegacyLuaMigration.h"
#include "Helpers/String.hpp"
#include "RegionDefinitions.h"
#include "Runtime/GameplayTagAutoEnroll.h"
#include "Runtime/HostServices.h"
#include "Runtime/MapRegistry.h"
#include "Runtime/PluginHost.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include <cctype>
#include <format>

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
    namespace {
        void EnsureQuestRegionEnumValue(const std::string& questRegion) {
            if (questRegion.empty() || questRegion.find(':') != std::string::npos) return;
            auto* questEnum = UECustom::UObjectGlobals::StaticFindObject<UEnum*>(
                nullptr, nullptr, TEXT("/Script/Dominion.EQuestRegion"), false);
            if (!questEnum) return;

            const auto toLower = [](std::string s) {
                for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                return s;
            };
            const auto needleBare = toLower(questRegion);
            const auto needleQualified = toLower("EQuestRegion::" + questRegion);

            for (const auto& pair : questEnum->GetEnumNames()) {
                const auto existing = toLower(RC::to_string(pair.Key.ToString()));
                if (existing == needleBare || existing == needleQualified) return;
            }

            const int32 indexToInsertAt = questEnum->NumEnums() - 1;
            if (indexToInsertAt <= 0 || indexToInsertAt >= 255) {
                PS::Log<LogLevel::Warning>(STR("[regions] Cannot expand EQuestRegion with '{}': enum has {} entries (byte limit 255).\n"),
                    RC::to_generic_string(questRegion), questEnum->NumEnums());
                return;
            }

            const auto qualifiedWide = std::format(STR("EQuestRegion::{}"), RC::to_generic_string(questRegion));
            FEnumNamePair pair{};
            pair.Key = FName(qualifiedWide, FNAME_Add);
            pair.Value = indexToInsertAt;
            const auto inserted = questEnum->InsertIntoNames(pair, indexToInsertAt, true);
            if (inserted >= 0) {
                PS::RoutineLog("regions", STR("Expanded /Script/Dominion.EQuestRegion with '{}' (value={}).\n"),
                    RC::to_generic_string(questRegion), indexToInsertAt);
            }
        }
    }

    DragonWildsRegionLoader::DragonWildsRegionLoader() : DragonWildsModLoaderBase("regions") {
        SetDisplayName(TEXT("Regions Loader"));
    }

    bool DragonWildsRegionLoader::CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) {
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsRegionLoader::OnInitialize() {
        PS::Log<LogLevel::Verbose>(STR("[regions] Region Loader initialized (registry only; live bridge owned by RuneSchema.RegionBridge).\n"));
        return true;
    }

    std::string DragonWildsRegionLoader::FileKey(const std::filesystem::path& filePath) {
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(filePath, ec);
        return (ec ? filePath : canonical).lexically_normal().generic_string();
    }

    void DragonWildsRegionLoader::NotifyRegionBridgeResync() noexcept {
        try {
            (void)PS::PluginHost::Call("RuneSchema.Core", "regions.bridge", R"({"Op":"Resync"})");
        } catch (...) {
            // Optional plugin: ignore when RuneSchema.RegionBridge is not loaded.
        }
    }

    void DragonWildsRegionLoader::ClearFile(const std::filesystem::path& filePath) {
        FileRegistrations previous;
        {
            std::lock_guard lock(m_filesMutex);
            const auto it = m_loadedFiles.find(FileKey(filePath));
            if (it == m_loadedFiles.end()) return;
            previous = std::move(it->second);
            m_loadedFiles.erase(it);
        }
        const auto removed = PS::MapRegistry::RemoveBatch(previous.Owner, previous.AreaIds, previous.MarkerIds);
        if (removed > 0) {
            PS::Log<LogLevel::Normal>(STR("[regions] Removed {} region/marker registration(s) from '{}'.\n"),
                removed, RC::to_generic_string(filePath.filename().string()));
        }
    }

    void DragonWildsRegionLoader::ApplyDocument(const std::string& owner, const std::filesystem::path& filePath, const nlohmann::json& data) {
        // Parse & validate the entire file before mutating the live registry so a malformed reload
        // keeps previously valid regions intact.
        auto parsed = PS::RegionDefinitions::ParseDocument(data, owner);
        {
            std::error_code modEc;
            std::filesystem::path modRoot = PS::HostServices::ModDirectory() / "mods" / std::filesystem::u8path(owner);
            if (!std::filesystem::is_directory(modRoot, modEc)) {
                auto candidate = filePath.parent_path();
                if (candidate.filename() == "regions") candidate = candidate.parent_path();
                if (std::filesystem::is_directory(candidate, modEc)) modRoot = std::move(candidate);
            }
            if (!modRoot.empty()) {
                PS::RegionLegacyLuaMigration::EnrichAreasFromLegacyLua(modRoot, owner, parsed.Areas);
            }
        }

        FileRegistrations previous;
        const auto key = FileKey(filePath);
        {
            std::lock_guard lock(m_filesMutex);
            if (const auto it = m_loadedFiles.find(key); it != m_loadedFiles.end()) {
                previous = it->second;
            }
        }

        if (!previous.AreaIds.empty() || !previous.MarkerIds.empty()) {
            PS::MapRegistry::RemoveBatch(previous.Owner, previous.AreaIds, previous.MarkerIds);
        }

        FileRegistrations current;
        current.Owner = owner;
        current.AreaIds.reserve(parsed.Areas.size());
        current.MarkerIds.reserve(parsed.Markers.size());

        try {
            for (auto& area : parsed.Areas) {
                auto id = area.Id;
                auto title = area.Title;
                if (!area.QuestRegion.empty()) {
                    EnsureQuestRegionEnumValue(area.QuestRegion);
                }
                PS::MapRegistry::RegisterParsedArea(std::move(area));
                current.AreaIds.push_back(std::move(id));
                ++m_loadedRegions;
                PS::RoutineLog("regions", STR("Registered region '{}/{}' ({}).\n"),
                    RC::to_generic_string(owner), RC::to_generic_string(current.AreaIds.back()), RC::to_generic_string(title));
            }
            if (!parsed.Markers.empty()) {
                for (const auto& marker : parsed.Markers) current.MarkerIds.push_back(marker.Id);
                PS::MapRegistry::RegisterParsedMarkers(std::move(parsed.Markers), owner);
                PS::Log<LogLevel::Verbose>(STR("[regions] Registered {} marker(s) for mod '{}'.\n"),
                    current.MarkerIds.size(), RC::to_generic_string(owner));
            }
        } catch (...) {
            PS::MapRegistry::RemoveBatch(owner, current.AreaIds, current.MarkerIds);
            throw;
        }

        {
            std::lock_guard lock(m_filesMutex);
            // Transfer ownership of overridden area/marker IDs away from earlier files (e.g. cooked
            // configs overridden by loose /regions) so a later reload/clear of an earlier source never
            // deletes a newer override.
            for (auto& [otherKey, otherReg] : m_loadedFiles) {
                if (otherKey == key || otherReg.Owner != owner) continue;
                std::erase_if(otherReg.AreaIds, [&](const std::string& id) {
                    return std::find(current.AreaIds.begin(), current.AreaIds.end(), id) != current.AreaIds.end();
                });
                std::erase_if(otherReg.MarkerIds, [&](const std::string& id) {
                    return std::find(current.MarkerIds.begin(), current.MarkerIds.end(), id) != current.MarkerIds.end();
                });
            }
            m_loadedFiles[key] = std::move(current);
        }
    }

    void DragonWildsRegionLoader::ApplyCookedRegionsDocument(const std::string& owner, const std::string& sourceKey, const nlohmann::json& data) {
        if (!data.is_object() || data.empty()) return;
        try {
            ApplyDocument(owner, std::filesystem::path(sourceKey), data);
        } catch (...) {
            ++m_errorCount;
            throw;
        }
    }

    void DragonWildsRegionLoader::OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) {
        if (engineLifecyclePhase != EEngineLifecyclePhase::PostEngineInit) return;
        const auto owner = RC::to_string(modName);
        PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
            try {
                ApplyDocument(owner, loaderPath / relative, data);
            } catch (...) {
                ++m_errorCount;
                throw;
            }
        });
    }

    void DragonWildsRegionLoader::OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) {
        if (engineLifecyclePhase != EEngineLifecyclePhase::PostEngineInit) return;
        if (m_loadedRegions > 0) {
            std::map<std::string, std::string> regionTags;
            {
                std::lock_guard lock(PS::MapRegistry::Lock);
                for (const auto& [key, area] : PS::MapRegistry::Areas) {
                    if (!area.RegionTag.empty()) {
                        regionTags.try_emplace(area.RegionTag, "RuneSchema custom region " + key);
                    }
                }
            }
            if (!regionTags.empty()) {
                PS::GameplayTagAutoEnroll::EnsureRegistered(regionTags, [](const std::string& msg) {
                    PS::RoutineLog("regions", STR("[regions.gameplay-tags] {}\n"), PS::ToWideSafe(msg));
                });
            }
        }
        if (m_loadedRegions || m_errorCount) {
            PS::LoaderSummary("regions", m_loadedRegions, m_loadedRegions, 0, 0, m_errorCount);
        }
        if (m_loadedRegions > 0) {
            NotifyRegionBridgeResync();
        }
    }

    void DragonWildsRegionLoader::OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath) {
        if (!PS::JsonHelpers::IsJsonDefinition(modFilePath) || PS::JsonHelpers::IsIgnoredDefinitionName(modFilePath)) return;
        std::error_code ec;
        if (!std::filesystem::exists(modFilePath, ec) || ec) {
            ClearFile(modFilePath);
            NotifyRegionBridgeResync();
            return;
        }
        const auto owner = RC::to_string(modName);
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            ApplyDocument(owner, modFilePath, data);
        });
        NotifyRegionBridgeResync();
    }
}
