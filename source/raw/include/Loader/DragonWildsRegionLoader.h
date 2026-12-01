#pragma once

#include "Loader/DragonWildsModLoaderBase.h"
#include "nlohmann/json.hpp"
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace DragonWilds {
    // Declarative /regions/*.json(c) and cooked WorldBuilder region-config loader.
    // Populates PS::MapRegistry (shared by Helpy map, Lua helpers, and RuneSchema.RegionBridge)
    // and expands EQuestRegion enum entries. All live world MapRegion actors, BP_RegionBridgeVolume
    // overlap volumes, banners, and far-region native systems live in RuneSchema.RegionBridge.
    class DragonWildsRegionLoader : public DragonWildsModLoaderBase {
    public:
        DragonWildsRegionLoader();
        ~DragonWildsRegionLoader() override = default;

        // Ingest a pre-parsed /regions JSON document from a cooked WorldBuilder config table.
        // Loose /regions/*.json(c) files loaded afterwards override matching Owner/Id entries.
        void ApplyCookedRegionsDocument(const std::string& owner, const std::string& sourceKey, const nlohmann::json& data);

    protected:
        bool WantsPhase(const EEngineLifecyclePhase& phase) const override {
            return phase == EEngineLifecyclePhase::PostEngineInit;
        }
        bool CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        bool OnInitialize() override final;
        void OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        void OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        void OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath) override final;

    private:
        struct FileRegistrations {
            std::string Owner;
            std::vector<std::string> AreaIds;
            std::vector<std::string> MarkerIds;
        };

        std::mutex m_filesMutex;
        std::unordered_map<std::string, FileRegistrations> m_loadedFiles;
        std::size_t m_loadedRegions = 0;
        std::size_t m_errorCount = 0;

        static std::string FileKey(const std::filesystem::path& filePath);
        static void NotifyRegionBridgeResync() noexcept;
        void ApplyDocument(const std::string& owner, const std::filesystem::path& filePath, const nlohmann::json& data);
        void ClearFile(const std::filesystem::path& filePath);
    };
}
