#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <filesystem>
#include <functional>
#include <future>
#include <set>
#include <unordered_map>
#include <utility>
#include <tuple>
#include <vector>
#include "Unreal/NameTypes.hpp"
#include "Unreal/Hooks.hpp"
#include "Runtime/ProcessEventDispatch.h"
#include "Core/PersistencePruner.h"
#include "Core/NetworkIdentitySync.h"
#include "Core/NativeDataFamilies.h"
#include "Core/SkillDefinitions.h"
#include "Core/SpellDefinitions.h"
#include "Core/PrayerDefinitions.h"
#include "SDK/WeakObjectHandle.h"

namespace RC::Unreal {
    class UObject;
    class UClass;
    class UFunction;
    class UWorld;
    class FString;
    class FMapProperty;
    class FArrayProperty;
}

namespace DragonWilds {
    class DragonWildsDataRegistrar {
    public:
        void Initialize();
        void ReattachNativeLoadingCompleteHook();
        bool IsInitialized() const { return m_initialized; }
        void CleanLocalCharacterSaves(std::wstring_view selectedName={},std::string_view expectedGuid={});
        nlohmann::json NetworkIdentityManifest() const;
        std::string NetworkIdentityWitness() const;
        void ApplyNetworkIdentityOrder(const PS::NetworkIdentitySync::Permutations& order);
        void SetCharacterRegistryPreparation(std::function<void(RC::Unreal::UObject*)> prepare)
        { m_prepareCharacterRegistries=std::move(prepare); }
        // Adds the building loader's verified IDs to the cleanup registry; runs before every character cleanup.
        void SetBuildingRegistryPreparation(std::function<void()> prepare)
        { m_prepareBuildingRegistry=std::move(prepare); }
        void Shutdown();
        ~DragonWildsDataRegistrar() { Shutdown(); }

    private:
        struct RegistrationStats {
            std::size_t ExistingCookedOrPak = 0;
            std::size_t ExistingRuneSchema = 0;
            std::size_t AddedCookedOrPak = 0;
            std::size_t AddedRuneSchema = 0;
            std::size_t Rejected = 0;
            std::size_t UnresolvedRuneSchema = 0;
        };

        struct RegistryBinding {
            RC::Unreal::UClass* DataClass{};
            RC::Unreal::UClass* SubsystemClass{};
            RC::Unreal::UClass* ExcludedClass{};
            bool CleanupAuthority = false;
            const RC::Unreal::TCHAR* StatusTag{};
        };
        struct ManifestAttackCollection {
            std::string Owner;
            std::string Source;
            std::string Lane;
            std::vector<std::string> Paths;
            std::vector<RC::Unreal::UClass*> Classes;
            std::vector<RC::Unreal::UClass*> OwnedRoots;
            bool ReadyReported = false;
            bool IncompleteReported = false;
            bool ConflictReported = false;
        };
        std::vector<RegistryBinding> m_bindings;
        RC::Unreal::Hook::GlobalCallbackId m_characterJsonHook = RC::Unreal::Hook::ERROR_ID;
        RC::Unreal::Hook::GlobalCallbackId m_characterJsonPostHook = RC::Unreal::Hook::ERROR_ID;
        PS::WeakObjectHandle m_remoteLoadController;
        uint64_t m_remoteLoadDeadline=0;
        RC::Unreal::UFunction* m_nativePlayerLoadFunction = nullptr;
        int32_t m_nativePlayerLoadPreHookId = 0;
        int32_t m_nativePlayerLoadPostHookId = 0;
        RC::Unreal::UFunction* m_nativeLoadingCompleteFunction = nullptr;
        int32_t m_nativeLoadingCompletePreHookId = 0;
        int32_t m_nativeLoadingCompletePostHookId = 0;
        RC::Unreal::UObject* m_nativePolicyContext=nullptr;
        RC::Unreal::UFunction* m_nativePolicyFunction=nullptr;
        void* m_nativePolicyParameters=nullptr;
        std::uint32_t m_registrationThread=0;
        struct NetworkSyncLane {
            PS::WeakObjectHandle Subsystem;
            std::size_t PrefixCount = 0;
            std::string PrefixFingerprint;
            std::unordered_set<RC::Unreal::UObject*> Managed;
        };
        std::map<std::string, NetworkSyncLane> m_networkSyncLanes;
        std::uint64_t m_nativePolicyAttempt=0;
        PS::ProcessEventDispatch::Route m_combatLifecycleHook;
        bool m_initialized = false;
        bool m_preflightingCharacterJson = false;
        bool m_registrySummaryReported = false;
        bool m_additionalWeaponsReadyReported = false;
        bool m_additionalWeaponsIncompleteReported = false;
        bool m_rangedEquipmentReported = false;
        bool m_rangedEquipmentConflictReported = false;
        bool m_initialCombatFallbackAttempted = false;
        std::set<std::string> m_registryStatusReported;
        std::set<std::string> m_registryWaitingReported;
        std::unordered_map<std::string, std::string> m_publishedOwnerFingerprints;
        PS::PersistencePruner m_pruner;
        std::function<void(RC::Unreal::UObject*)> m_prepareCharacterRegistries;
        std::function<void()> m_prepareBuildingRegistry;
        std::string m_registryCandidateFingerprint;
        unsigned m_registryCandidatePasses = 0;
        std::vector<RC::Unreal::UClass*> m_additionalWeaponAttackClasses;
        std::vector<RC::Unreal::UClass*> m_ownedAdditionalWeaponAttackRoots;
        std::vector<ManifestAttackCollection> m_manifestMeleeCollections;
        std::vector<ManifestAttackCollection> m_manifestRangedCollections;
        std::vector<ManifestAttackCollection> m_registeredRangedCollections;
        std::set<RC::Unreal::UObject*> m_rejectedManifestAssets;
        std::future<void> m_attributionSaveTask;

        bool ResolveBindings();
        void PreloadMountedPersistenceAssets();
        bool RegisterDeclaredNativeFamilies();
        // Enrolls one family's assets; returns how many identities were enrolled, or 0 after a logged rejection.
        std::size_t EnrollNativeFamily(const std::string& owner,const std::string& source,const std::string& laneName,
            const PS::NativeDataFamilies::Family& family,const std::vector<std::string>& paths);
        // Checks a skills-loader declaration against its cooked asset and applies its MaxLevel override.
        void PrepareDeclaredSkill(const PS::SkillDefinitions::Skill& skill);
        // Once, before any mod skill enrolls: gives each one an ESkill value no other registered skill uses, writes it
        // into the loaded SkillData and names new values in /Script/Dominion.ESkill (Core/SkillTypeAllocation.h).
        void AssignSkillTypes();
        bool m_skillTypesAssigned = false;
        std::set<std::string> m_skillTypeRefused; // Folded paths of skills refused for a conflicting pinned SkillType.
        // Once, before the UtilitySpellDataSubsystem pass: builds each NewSpells UtilitySpellData
        // as a copy of its template at /Game/RuneSchema/<Mod>/Spells/USD_<Id> (rooted).
        void CreateDeclaredNewSpells();
        // Once, after UtilitySpellDataSubsystem enrollment: applies UtilitySpells overrides and
        // UtilityMagicSettings entries (Combinations, DetectionFX, RequirementText).
        void ApplyDeclaredUtilitySpellPatchesAndSettings();
        // Once, after CreateDeclaredNewSkills: builds auto-generated SkillPerkData unlock perks
        // for NewSpells with an Unlock block and retries explicit OwningPerk links.
        void CreateNewSpellUnlockPerks();
        bool m_newSpellsCreated = false;
        bool m_spellPatchesApplied = false;
        bool m_spellUnlockPerksCreated = false;
        std::set<RC::Unreal::UObject*> m_createdSpells;
        // Once, before the PrayerDataSubsystem / GodDataSubsystem pass: builds each NewGods GodDataAsset
        // and NewPrayers PrayerDataAsset at /Game/RuneSchema/<Mod>/Prayers/{GOD,PRAYER}_<Id> (rooted).
        void CreateDeclaredNewPrayersAndGods();
        // Once, after PrayerDataSubsystem / GodDataSubsystem enrollment: applies Gods and Prayers overrides.
        void ApplyDeclaredPrayerAndGodPatches();
        // Once, after CreateDeclaredNewSkills: builds auto-generated SkillPerkData unlock perks
        // (SkillPerkModule_Prayer) for NewPrayers with an Unlock block and retries explicit OwningPerk links.
        void CreateNewPrayerUnlockPerks();
        bool m_newPrayersCreated = false;
        bool m_prayerPatchesApplied = false;
        bool m_prayerUnlockPerksCreated = false;
        std::set<RC::Unreal::UObject*> m_createdPrayers;
        bool m_extendedAssetsBuilt = false;
        bool m_extendedPatchesApplied = false;
        bool m_extendedDeferredPerksBuilt = false;
        bool m_extendedCookedLanesEnrolled = false;
        std::set<RC::Unreal::UObject*> m_createdExtendedAssets;
        std::vector<std::tuple<std::string, std::string, std::string, std::vector<std::string>>> m_extendedFamilyBatches;
        std::vector<RC::Unreal::UObject*> m_extendedCompostAssets;
        std::vector<RC::Unreal::UObject*> m_extendedWaterAssets;
        std::vector<RC::Unreal::UObject*> m_extendedDifficultyAssets;
        std::vector<RC::Unreal::UObject*> m_extendedAIAssets;
        std::map<std::string, std::array<std::size_t, 3>> m_extendedBuildCounts;
        RC::Unreal::Hook::GlobalCallbackId m_farmingLoadMapPostId = RC::Unreal::Hook::ERROR_ID;
        PS::ProcessEventDispatch::Route m_farmingWorldReadyHook;
        void CreateDeclaredExtendedAssets();
        void ApplyDeclaredExtendedPatches();
        void InstallFarmingTreatmentWorldHooks();
        void SyncExtendedFarmingTreatments();
        // Once, before AssignSkillTypes: builds each NewSkills skill as a copy of its template SkillData at
        // /Game/RuneSchema/<Mod>/Skills/SKILL_<Id> (rooted), so it enrolls like a cooked mod skill.
        void CreateDeclaredNewSkills();
        bool m_newSkillsCreated = false;
        std::set<RC::Unreal::UObject*> m_createdSkills; // Skills and perks built here; enrolled without RF_WasLoaded.
        // NewSkills perks built here, per owner: the declaring file and the perk paths, enrolled after every skill.
        std::map<std::string, std::pair<std::string, std::vector<std::string>>> m_newPerkPaths;
        // Builds one perk of a built NewSkills skill; throws on a problem (the skill stays).
        void CreateNewSkillPerk(const PS::SkillDefinitions::NewSkill& skill, const PS::SkillDefinitions::NewPerk& perk);
        // Fills a built JSON skill's MinorPerkConfigs (the Skills panel's per-level rows); throws on a problem.
        void CreateMinorBands(RC::Unreal::UObject* skillObject, const PS::SkillDefinitions::NewSkill& skill);
        // After AssignSkillTypes: inserts each JSON skill with MenuAfter into the Skills menu order (DA_SkillOrderData).
        void PlaceNewSkillsInMenu();
        bool m_menuPlaced = false;
        void ScrubCharacterJsonBeforeLoad(RC::Unreal::UObject* context,
            RC::Unreal::UFunction* function, void* parameters);
        void InstallHooks();
        void InstallCharacterHooks();
        void AttachNativeLoadBoundary(const RC::Unreal::TCHAR* fullPath, const RC::Unreal::TCHAR* label,
            RC::Unreal::UFunction*& outFn, int32_t& outPreId, int32_t& outPostId);
        void RegisterAll();
        void BootstrapCombatRegistries(RC::Unreal::UWorld* world = nullptr);
        bool RegisterMissing(RC::Unreal::UClass* dataClass,
            RC::Unreal::UObject* subsystem,
            RC::Unreal::UClass* excludedClass = nullptr,
            const RC::Unreal::TCHAR* statusTag = nullptr,
            std::size_t* addedCount = nullptr,
            RegistrationStats* stats = nullptr,
            std::unordered_map<RC::Unreal::UObject*, std::string>* objectPathCache = nullptr);
        int32_t EnsureNetworkIdentity(
            RC::Unreal::UObject* dataAsset, RC::Unreal::UObject* subsystem,
            RC::Unreal::FMapProperty* reverseProperty, RC::Unreal::FArrayProperty* arrayProperty);
        RC::Unreal::UObject* FindSubsystemInstance(RC::Unreal::UClass* subsystemClass);
        bool InsertIntoMap(RC::Unreal::UObject* subsystem, const RC::StringType& mapName,
            const RC::Unreal::FString& key, RC::Unreal::UObject* value);

    };
}
