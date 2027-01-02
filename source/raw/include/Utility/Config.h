#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include "nlohmann/json.hpp"
#include "../../../shared/HelpyPlayerAuthorization.h"

namespace PS {
    class FileWatchWrapper;
    struct LoadOrderSettings {
        bool enabled = true;
        bool autoCreate = true;
        bool reconcileFolders = true;
        bool preserveComments = true;
        bool strictValues = true;
        bool deterministicFallback = true;
    };

    // Detailed logging for one loader: its routine per-file, per-entry and per-hook lines. Off unless turned on, so
    // ordinary logs keep only summaries, warnings and errors. Separate from [additionalLogging].
    struct LoaderLoggingSettings {
        bool abilities = false;
        bool ai = false;
        bool assets = false;
        bool blueprints = false;
        bool buildings = false;
        bool containers = false;
        bool courses = false;
        bool dialogue = false;
        bool difficulty = false;
        bool effects = false;
        bool emotes = false;
        bool enums = false;
        bool equipment = false;
        bool events = false;
        bool farming = false;
        bool followers = false;
        bool hooks = false;
        bool journal = false;
        bool loot = false;
        bool lore = false;
        bool mounts = false;
        bool nameplates = false;
        bool niagara = false;
        bool notifications = false;
        bool npc = false;
        bool perks = false;
        bool players = false;
        bool prayers = false;
        bool quests = false;
        bool registry = false;
        bool raw = false;
        bool recipes = false;
        bool regions = false;
        bool runecrafting = false;
        bool skills = false;
        bool spawns = false;
        bool spells = false;
        bool statuseffects = false;
        bool strings = false;
        bool trees = false;
        bool vendors = false;
        bool weaponeffects = false;
        bool weather = false;
    };

    struct LoaderActivationSettings {
        bool abilities = true;
        bool ai = true;
        bool assets = true;
        bool blueprints = true;
        bool buildings = true;
        bool containers = true;
        bool courses = true;
        bool dialogue = true;
        bool difficulty = true;
        bool effects = true;
        bool emotes = true;
        bool enums = true;
        bool equipment = true;
        bool events = true;
        bool farming = true;
        bool followers = true;
        bool hooks = true;
        bool journal = true;
        bool loot = true;
        bool lore = true;
        bool mounts = true;
        bool nameplates = true;
        bool niagara = true;
        bool notifications = true;
        bool npc = true;
        bool perks = true;
        bool players = true;
        bool prayers = true;
        bool quests = true;
        bool registry = true;
        bool raw = true;
        bool recipes = true;
        bool regions = true;
        bool runecrafting = true;
        bool skills = true;
        bool spawns = true;
        bool spells = true;
        bool statuseffects = true;
        bool strings = true;
        bool trees = true;
        bool vendors = true;
        bool weaponeffects = true;
        bool weather = true;
    };

    struct CombatFallbackSettings {
        // Optional weapon/combat registration helpers only. Persistence data
        // registries and save cleanup never consult these switches.
        bool enabled = false;
        bool additionalWeapons = true;
        bool manifestMelee = true;
        bool rangedEquipment = true;
        bool initialWorldMutation = false;
    };

    struct NetworkSettings {
        int clientNetSpeed = 1000000; // before connecting, for stock Internet and LAN settings
        int dedicatedNetSpeed = 1000000; // bytes/s per connection, zero retains native negotiation
    };

    struct GarbageCollectionSettings {
        // Ensure universally safe UE5 GC efficiency flags in Engine.ini
        // (parallel GC, clustering, incremental begin destroy) without
        // overwriting existing user values or altering the purge interval.
        bool enabled = true;
    };

    struct PlayerControlSettings {
        double buildingPieceGraceSeconds = 2.5;
    };

    struct SpawnBehaviorSettings {
        bool enableNativeRoaming = true;
        double defaultRoamRadius = 800.0;
        double defaultRoamMaxZTolerance = 200.0;
    };

    struct NpcDiagnosticSettings {
        bool statusExport = false;
        bool interactionTraceExport = false;
    };

    struct DiagnosticJobSettings {
        // Master switch for JSON trace/search jobs. advancedRuntime is the
        // global kill switch for every advanced diagnostic facility.
        bool enabled = false;
    };

    struct AdvancedDiagnosticSettings {
        bool performance = false;
        // Observational export only. Save recovery never reads this ledger.
        bool persistenceLedger = false;
        // Advisory only; recipe discovery and loading never consult this switch.
        bool largeRecipeWorkloadWarning = true;
        int largeRecipeWarningThreshold = 50000;
    };

    struct BridgeDiagnosticSettings {
        // Detailed lifecycle events are bounded and memory-only. Production
        // still retains counters and warning/error events while this is false.
        bool verbose = false;
    };

    struct BPModLoaderSettings {
        // Experimental RuneSchema-owned Lua ModActor lifecycle. Never patch
        // BPModLoaderMod when this is selected.
        bool luaActorLoader = false;
        // Explicit compatibility opt-in. The default native route leaves
        // mod-manager-owned BPModLoaderMod/Scripts/main.lua untouched.
        bool patchScript = false;
    };

    struct PluginSettings {
        // "normal" logs compatibility notices normally, "quiet" emits them
        // only with advanced logging, and "off" suppresses them.
        std::string compatibilityNotices = "quiet";
    };

    struct PersistenceSettings {
        // Clean only the selected save at world entry; blanket cleanup is opt-in.
        bool blanketCleanup = false;
        // False keeps the launch-time policy; true reads it at the next world entry.
        bool cleanupOnWorldEntry = false;
        // Automatic /players appearance assignments stay read-only while
        // false. Character option/table loaders remain active.
        bool characterCustomization = false;
        // Prefer bypass by default; false uses failure-only fallback on clients.
        // Dedicated servers keep this as their only loading toggle.
        // Never stack it over the standalone CorruptCharacterBypass mod.
        bool allowCorruptCharacterEntry = false;
        // Legacy compatibility field; companion recovery is retired. Pruning always backs up first.
        bool recovery = false;
        // Native quest progress is inherently save-backed. When false,
        // RuneSchema quest definitions remain loaded but player quest actions
        // are disabled so they cannot mutate the save.
        bool quests = true;
    };

    struct WorldSaveCleanupSettings {
        // Legacy compatibility field; Helpy's optional world-recovery setting owns backups.
        bool backupBeforePrune = true;
    };

    struct QuickLaunchSettings {
        // mode is authoritative; enabled/softLoading remain legacy aliases.
        std::string mode = "lessRestrictive";
        bool enabled = false;
        std::string characterName;
        std::string worldName;
        bool softLoading = true;
    };

    struct AdditionalLoggingSettings {
        // Privacy-sensitive context is opt-in; no address lookup or speed test.
        bool enabled = false;
        bool filePaths = false;
        bool region = false;
        bool networkRates = false;
        bool savePaths = false;
        bool averageLatency = false;
    };

    // Owned by the bundled RSSaves plugin (J4SSaves), which reads [rssaves] from settings.ini on
    // each character load or save. Core only defines and edits them. Without the section,
    // RSSaves copies a J4SSaves settings.json once at startup.
    struct RSSavesSettings {
        bool portableJson = false;
        bool followSaveFolderLink = false;
        bool companionSections = false;
        bool skipNewCharacterIntro = true;
    };

    struct DefaultRecoverySettings {
        // Recovery is an opt-in merge. It never replaces a healthy live save.
        bool enabled = false;
        // Read exactly settings/defaults/default.json once during startup
        // recovery. Missing or invalid files fall back to the baked appearance
        // profile and never enable progress restoration implicitly.
        bool useExternalDefault = false;
        bool appearance = true;
        bool quests = false;
        bool items = false;
        bool progress = false;
    };

    struct HelpyAuthoritySettings {
        // Client Helpy requests are always server-executed and independently
        // validated. Permanent authoring/export operations are never accepted.
        bool allowClientItemGrants = false;
        bool allowClientTeleport = false;
        bool allowPinAccess = false;
        bool linkSettingsMenuPin = true;
        std::string accessPin{}; // Private server setting; never replicate or log.
        bool allowClientTemporarySpawns = false;
        bool autoAuthorizeConnectingPlayers = false;
        std::vector<HelpyAuthorizedPlayer> authorizedPlayers{};
        int maximumItemCount = 0; // No host quantity limit when zero.
        int maximumSpawnCount = 100;
        int maximumNpcDurationSeconds = 300;
        // Without PIN access, empty lists deny remote mutations. GUIDs are preferred;
        // exact names are an explicit compatibility fallback.
        std::vector<std::string> permittedPlayerGuids{};
        std::vector<std::string> permittedPlayerNames{};
        bool operator==(const HelpyAuthoritySettings&) const = default;
    };

    struct PSConfigSettings {
        bool enableAutoReload = false;
        std::string helpyHotkey = "F2";
        // One native UE4SS reflection dump per changed executable; restart required.
        bool autoUpdateMappings = true;
        // Client main-menu DLC promotion only; restart after changing.
        // Logging detail and advanced authoring/diagnostic facilities are
        // independent. Core loaders and network bridges are never gated here.
        bool advancedLogging = false;
        // Keep previous RuneSchema sessions in logs/ using UTC date-time names.
        bool archiveLogs = false;
        bool logsInUE4SS = false;
        bool authoringTools = true;
        // Retained JSON name for compatibility. This now means heavyweight
        // diagnostics/full catalog work, never ordinary mod authoring.
        bool advancedRuntime = false;
        bool colorCodeLoaderAnnotations = true;
        bool enableExperimentalDropScaling = false;
        // Diagnostic: comma-separated words. At startup, every game UFunction whose name (or Blueprint class name)
        // contains one is hooked read-only and its first calls are logged with parameters. Empty turns it off.
        std::string skillFunctionWatch = "";
        LoadOrderSettings loadOrder{};
        LoaderActivationSettings loaders{};
        LoaderLoggingSettings loaderLogging{};
        CombatFallbackSettings combatFallback{};
        SpawnBehaviorSettings spawnBehavior{};
        NpcDiagnosticSettings npcDiagnostics{};
        DiagnosticJobSettings diagnosticJobs{};
        AdvancedDiagnosticSettings diagnostics{};
        BridgeDiagnosticSettings bridgeDiagnostics{};
        BPModLoaderSettings bpModLoader{};
        PluginSettings plugins{};
        PersistenceSettings persistence{};
        QuickLaunchSettings quickLaunch{};
        AdditionalLoggingSettings additionalLogging{};
        RSSavesSettings rssaves{};
        WorldSaveCleanupSettings worldSaveCleanup{};
        DefaultRecoverySettings defaultRecovery{};
        HelpyAuthoritySettings helpyAuthority{};
        PlayerControlSettings playerControl{};
        NetworkSettings network{};
        GarbageCollectionSettings garbageCollection{};
    };

    class PSConfig {
    public:
        static PSConfig* Get();
    public:
        bool IsAutoReloadEnabled();

        bool IsDebugLoggingEnabled();

        bool IsExperimentalDropScalingEnabled();

        const LoadOrderSettings& GetLoadOrderSettings();

        bool IsLoaderEnabled(const std::string& loaderName) const;

        // [loaderLogging]: whether this loader's detailed lines are wanted (off by default).
        bool IsLoaderLoggingEnabled(const std::string& loaderName) const;

        bool IsRoutineNotificationEnabled(std::string_view channel) const;

        PSConfigSettings& GetMutableSettings();

        const PSConfigSettings& GetSettings() const;
        std::string_view ItemDeliveryMode() const;
        std::string ServerSavedDirectory() const;

        // Live authority is read and applied only on the game thread.
        const HelpyAuthoritySettings& LiveHelpyAuthority() const { return m_liveHelpyAuthority; }
        uint64_t RefreshHelpyAuthority();
        bool NeedsHelpyAuthoritySync(uint64_t seenVersion) const noexcept {
            return m_helpyAuthorityRefresh.load(std::memory_order_acquire) || m_helpyAuthorityVersion != seenVersion;
        }
        void SetHelpyAuthorityWake(std::function<void()> wake);
        void StartHelpyAuthorityWatch();
        void StopHelpyAuthorityWatch();
        void InvalidateHelpyAuthority() noexcept;
        bool SaveHelpyPlayerAccess(const HelpyAuthoritySettings& before, const HelpyAuthoritySettings& proposed);

        bool Save();
        const std::string& GetStatus() const { return m_status; }

        void Load();
    private:
        PSConfig();
        ~PSConfig();
        static std::filesystem::path GetSettingsPath();
        void ApplyHelpyAuthority(HelpyAuthoritySettings latest);

    private:
        PSConfigSettings m_settings;
        HelpyAuthoritySettings m_liveHelpyAuthority;
        uint64_t m_helpyAuthorityVersion = 0;
        std::atomic_bool m_helpyAuthorityRefresh{true};
        bool m_helpyAuthorityReadFailed = false;
        std::string m_status;
        bool m_preserveOriginal = false;
        std::filesystem::path m_configFile;
        nlohmann::json m_configDocument = nlohmann::json::object();
        std::unique_ptr<FileWatchWrapper> m_helpyAuthorityWatch;
        mutable std::mutex m_helpyAuthorityWakeMutex;
        std::function<void()> m_helpyAuthorityWake;
    };
}
