#pragma once

#include <vector>
#include <atomic>
#include <functional>
#include <string>
#include <utility>
#include "Loader/DragonWildsModLoaderBase.h"
#include "Core/CharacterEntryRecovery.h"
#include "Core/WorldCleanupPolicy.h"
#include "Misc/DragonWildsDataRegistrar.h"
#include "SDK/Classes/Custom/UDataTableStore.h"
#include "safetyhook.hpp"
#include "Utility/UnrealReadinessGate.h"
#include "Runtime/RegistryBridge.h"
#include "Runtime/LogicPakBridge.h"
#include "Runtime/WorldComponentEnrollment.h"

namespace RC::Unreal {
    class AGameModeBase;
    class UDataTable;
}

namespace UECustom {
    class UCompositeDataTable;
}

namespace PS {
    class FileWatchWrapper;
}

namespace DragonWilds {
    class DragonWildsSpawnLoader;
    class DragonWildsStringModLoader;
    class DragonWildsBuildingModLoader;
    class DragonWildsRegionLoader;
    class DragonWildsRawTableLoader;

	class DragonWildsMainLoader {
	public:
        DragonWildsMainLoader();

        ~DragonWildsMainLoader();

		void PreInitialize(bool sisterContentEnabled);

		void Initialize();
        void EnsureNativeLoadHooksAfterPlugins() { m_dataRegistrar.ReattachNativeLoadingCompleteHook(); }
        void SetModsReadyHandler(std::function<void()> handler){m_modsReady=std::move(handler);}
        std::vector<std::filesystem::path> EnabledModRoots() const {
            std::vector<std::filesystem::path> result;
            if(m_orderResolved)for(const auto& name:m_orderedMods)result.push_back(GetModsPath()/name);
            return result;
        }
        void AbortStartup(const std::string& stage, const std::string& reason);
        // Stops hooks, callbacks and loaders; idempotent, called before plugins unload.
        // Unregisters hooks and callbacks (idempotent); loaders stay alive for plugins that shut down next.
        void StopCallbacks() { StopAll(); }
        void Shutdown();
        void SetFatalStartupHandler(std::function<void(std::string)> handler)
        { m_fatalStartupHandler = std::move(handler); }
	private:
        std::vector<std::unique_ptr<DragonWildsModLoaderBase>> m_loaders;

        DragonWildsStringModLoader* m_stringLoader = nullptr;
        DragonWildsBuildingModLoader* m_buildingLoader = nullptr;
        DragonWildsSpawnLoader* m_spawnLoader = nullptr;
        DragonWildsRegionLoader* m_regionLoader = nullptr;
        DragonWildsRawTableLoader* m_rawTableLoader = nullptr;

        std::unique_ptr<PS::FileWatchWrapper> m_fileWatcher;

        UECustom::UDataTableRegistry m_datatableRegistry;

        DragonWildsDataRegistrar m_dataRegistrar;
        CharacterEntryRecovery m_characterEntryRecovery;
        PS::Network::RegistryBridge m_registryBridge;
        PS::LogicPakBridge m_logicPakBridge;
        PS::WorldComponentEnrollment m_worldComponents;

        void AutoReload(const std::filesystem::path& filePath);

        void IterateModsFolder(const std::function<void(const std::filesystem::path&, const RC::StringType&)>& callback);

        void SetupPostEngineInitLoaders();

        void SetupGameInstanceInitLoaders();
        void SetupGameInstanceInitLoaderStages();

        void SetupGameInstanceInitLoadersOnce();

        void SetupWorldBuildingCleanup();
        void SetupSelectedWorldBuildingCleanup();
        void PrepareWorldSaveCleanup(std::wstring_view slot,bool clientLoadingListen,bool beforeWorldRead);

        void HookDatatableSerialize();

        void HookGameInstanceInit();

        void CreateLoaders();

        void SetupAutoReload();

        void SetupAlternativePakPathReader();

        void SetupLogicPakBridge();

        bool InitCore();
        void FailStartup(const std::string& reason);
        void StopAll();

        void RegisterLoader(std::unique_ptr<DragonWildsModLoaderBase> newLoader);

        void InitializeMods(EEngineLifecyclePhase engineLifecyclePhase);
        void LoadMods(EEngineLifecyclePhase engineLifecyclePhase);
        void LoadWorldBuilderCookedConfigs();
    private:
        static std::filesystem::path GetModsPath();

        static void GetPakFolders(const RC::Unreal::TCHAR* CmdLine, RC::Unreal::TArray<RC::Unreal::FString>* OutPakFolders);

        static void OnDataTableSerialized(RC::Unreal::UDataTable* This, RC::Unreal::FArchive* Archive);

        std::function<void()> m_modsReady;
        static void OnGameInstanceInit(RC::Unreal::UObject* This);

        PS::UnrealReadinessGate<RC::Unreal::UDataTable*> m_readiness;
        bool m_orderResolved = false;
        std::atomic<bool> m_gameInstanceLoadersStarted{false};
        std::atomic<bool> m_dedicatedServerWorldReady{false};
        std::atomic<bool> m_coreStartupComplete{false};
        std::atomic<bool> m_coreStartupFailed{false};
        std::function<void(std::string)> m_fatalStartupHandler;
        RC::Unreal::Hook::GlobalCallbackId m_coreStartupCallbackId = RC::Unreal::Hook::ERROR_ID;
        RC::Unreal::Hook::GlobalCallbackId m_dedicatedServerReadyCallbackId = RC::Unreal::Hook::ERROR_ID;
        RC::Unreal::UFunction* m_selectedWorldLoadFunction = nullptr;
        int32_t m_selectedWorldLoadHookId = 0;
        int32_t m_selectedWorldLoadPostHookId = 0;
        RC::Unreal::Hook::GlobalCallbackId m_cleanupLoadMapPreId = RC::Unreal::Hook::ERROR_ID;
        RC::Unreal::Hook::GlobalCallbackId m_cleanupLoadMapPostId = RC::Unreal::Hook::ERROR_ID;
        std::uint32_t m_cleanupThread = 0;
        bool m_sessionBlanketCleanup = false;
        bool m_cleanupPrepared = false;
        bool m_shutdownComplete = false;
        std::vector<RC::StringType> m_orderedMods;

        static inline std::vector<std::function<void(RC::Unreal::UDataTable*)>> DatatableSerializeCallbacks;
        static inline std::vector<std::function<void(RC::Unreal::UObject*)>> GameInstanceInitCallbacks;

        static inline SafetyHookInline DatatableSerialize_Hook;
        static inline SafetyHookInline GameInstanceInit_Hook;
        static inline SafetyHookInline GetPakFolders_Hook;
	};
}
