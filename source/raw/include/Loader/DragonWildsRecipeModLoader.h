#pragma once
namespace RC::Unreal { class UFunction; }

#include <string>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <vector>
#include "Loader/DragonWildsModLoaderBase.h"
#include "nlohmann/json.hpp"
#include "Loader/NpcCatalog.h"
#include "Core/DefinitionNameIndex.h"
#include "Core/RecipeItemRouting.h"
#include "Core/RecipeBatchWork.h"
#include "SDK/WeakObjectHandle.h"
#include "Core/RecipeCatalog.h"
#include "Core/RecipeDefinitionIndex.h"

namespace RC::Unreal {
    class UClass;
    class UObject;
    class UScriptStruct;
    class UDataTable;
}

namespace DragonWilds {
    class DragonWildsRecipeModLoader : public DragonWildsModLoaderBase {
        struct Placement {
            std::string Table;
            std::string DataTable;
            RC::StringType Row;
            RC::StringType Category;
            RC::StringType Array;
            RC::StringType Replaces;
        };

        struct RecipeDef {
            RC::StringType Key;
            RC::StringType ModName;
            nlohmann::json Body;
            std::vector<Placement> Placements;
        };

        struct LoadResult {
            int Created = 0;
            int Edited = 0;
            int ErrorCount = 0;
        };
    public:
        DragonWildsRecipeModLoader();

        ~DragonWildsRecipeModLoader();
        // Allocate identities before assets link recipe-unlocker references.
        void PrepareReferences();
        void ImportCookedDefinitions();
        std::vector<RC::StringType> CookedReferencePaths() const;
        // Game-thread metadata only; definitions that failed registration stay
        // visible as unavailable, never silently advertised as ready assets.
        std::vector<PS::RecipeCatalog::Entry> HelpyCatalogEntries() const;
        // Resolve an authored local key, globally unique key, ModID:Key, or
        // cooked object path after PrepareReferences has allocated objects.
        RC::Unreal::UObject* ResolveReference(const RC::StringType& requestingMod,
            const std::string& reference) const;
        const std::vector<NpcCatalog::StoreOffer>& StoreOffers() const { return m_storeOffers; }
        // Internal bridge for /vendors. Creates owned recipes only; never
        // edits a cooked recipe or an authored /recipes definition.
        RC::Unreal::UObject* EnsureVendorRecipe(const std::string& owner,
            const std::string& identity, const nlohmann::json& properties);
        nlohmann::json PrepareStoreForPlayer(const std::string& owner,
            const nlohmann::json& items, RC::Unreal::UObject* controller);
    protected:
        virtual void OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        virtual void OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath) override final;
        void OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) override final;

        virtual bool CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        bool WantsPhase(const EEngineLifecyclePhase& engineLifecyclePhase) const override final;
        virtual bool OnInitialize() override final;

        virtual void OnDatatableSerialized(RC::Unreal::UDataTable* datatable) override final;
    private:
        std::vector<RecipeDef> m_recipeDefs;
        std::vector<NpcCatalog::StoreOffer> m_storeOffers;
        bool m_autoReloading = false;
        bool m_cookedImported=false,m_hasCookedDefinitions=false;
        bool m_discoveryAttempted=false;
        std::set<std::string> m_discoveryOwnedRows;
        void ApplyDiscovery();
        bool m_largeRecipeWorkloadWarned = false;
        struct PendingPatch { RC::StringType ModName; std::string Reference; nlohmann::json Changes; };
        std::vector<PendingPatch> m_pendingPatches;
        std::unordered_map<RC::StringType, RC::Unreal::UObject*> m_recipes;
        PS::DefinitionNameIndex<RC::StringType> m_recipeNameCounts;
        std::unordered_map<RC::Unreal::FName,PS::WeakObjectHandle> m_nativeRecipesByName;
        bool m_nativeRecipeIndexReady=false;
        void RefreshNativeRecipeIndex();
        // Packages backing authored RecipeData objects. Timed processing
        // queues retain recipe references beyond the immediate interaction,
        // so these recipes must never live in /Engine/Transient.
        std::vector<RC::Unreal::UObject*> m_runtimeRecipePackages;
        std::unordered_set<RC::StringType> m_unlock;
        std::unordered_set<RC::StringType> m_propsApplied;
        // A partially written recipe must never enter a crafting or timed
        // processing table. Unreal may later dereference its empty ItemData.
        std::unordered_set<RC::StringType> m_invalidRecipes;
        std::unordered_set<std::string> m_reportedPlacementFailures;
        RC::Unreal::UClass* m_recipeClass = nullptr;
        RC::Unreal::UClass* m_itemDataClass = nullptr;
        RC::Unreal::UClass* m_progressComponentClass = nullptr;
        PS::RecipeItemRouting::Index m_itemRoutes;
        using ReferenceBatch=PS::RecipeBatchWork::References<RC::StringType,PS::WeakObjectHandle>;
        ReferenceBatch* m_referenceBatch=nullptr; // Stack-owned, PrepareReferences only.
        struct SoftRecipeKey {
            RC::Unreal::FName Package,Asset;
            bool operator==(const SoftRecipeKey&)const=default;
        };
        struct SoftRecipeHash {
            size_t operator()(const SoftRecipeKey& value)const {
                return std::hash<RC::Unreal::FName>{}(value.Package)^(std::hash<RC::Unreal::FName>{}(value.Asset)<<1);
            }
        };
        using CategoryIndex=PS::RecipeBatchWork::AppendIndex<const void*,SoftRecipeKey,SoftRecipeHash>;
        using ProcessingBatch=PS::RecipeBatchWork::ProcessingAppends<void*,RC::Unreal::UObject*>;
        struct PlacementCosts {
            std::uint64_t CraftingNs=0,ProcessingNs=0;
            std::size_t CraftingCalls=0,ProcessingCalls=0;
        };
        struct RowCategoryCache {
            const void* Data = nullptr;
            int32_t Num = -1;
            std::unordered_map<std::string, int32_t> Labels;
        };
        struct CategoryRowLayout {
            void* LabeledProp = nullptr;
            void* CategoryProp = nullptr;
            void* LabelProp = nullptr;
            void* CollectionProp = nullptr;
            int32_t CategorySize = 0;
            int32_t CollectionElemSize = 0;
        };
        struct PlacementContext {
            const DragonWildsRecipeModLoader* Owner=nullptr;
            PlacementContext* Before=nullptr;
            std::uint64_t Revision=0;
            bool Interrupted=false;
            bool Failed=false;
            CategoryIndex Category;
            ProcessingBatch Processing;
            PlacementCosts Costs;
            std::unordered_map<const void*, RowCategoryCache> RowCategories;
            std::unordered_map<const void*, CategoryRowLayout> RowLayouts;
            std::unordered_map<const void*, std::unordered_map<RC::StringType, uint8_t*>> ResolvedRows;
            std::unordered_map<const void*, SoftRecipeKey> RecipeSoftKeys;
        };
        inline static thread_local PlacementContext* s_placementContext=nullptr;
        std::atomic<std::uint64_t> m_placementRevision{0};
        std::atomic<bool> m_preparingPlacementTables{false};
        PlacementContext* CurrentPlacementContext() const noexcept {
            for(auto* current=s_placementContext;current;current=current->Before)if(current->Owner==this){
                const auto revision=m_placementRevision.load(std::memory_order_acquire);
                if(current->Revision!=revision){
                    current->Revision=revision;current->Category.Invalidate();current->RowCategories.clear();current->ResolvedRows.clear();
                    current->Interrupted=current->Processing.Invalidate()||current->Interrupted;
                }
                return current;
            }
            return nullptr;
        }
        std::vector<std::pair<RC::Unreal::UFunction*, int32_t>> m_functionHooks;
        bool m_hooksActive = false;
        std::unordered_map<RC::StringType, std::string> m_vendorRecipeOwners;
        struct RecipeLease { int32_t Index; RC::StringType Path; };
        std::unordered_map<RC::StringType, RecipeLease> m_vendorRecipeLeases;
        std::vector<RC::Unreal::UObject*> m_ownedRuntimeRecipes;
        std::unordered_set<RC::Unreal::UObject*> m_ownedRuntimeRecipeSet;
        // Owner/key lookups and DataTable targets over m_recipeDefs, which is
        // only appended to or edited in place with the same identity.
        mutable PS::RecipeDefinitionIndex::Definitions<RC::StringType> m_definitionIndex;
        PS::RecipeDefinitionIndex::PlacementTargets m_placementTargets;
        const PS::RecipeDefinitionIndex::Definitions<RC::StringType>& DefinitionIndex() const;
        // Stack-owned during one synchronous pass: repeated ItemData references
        // resolve once instead of once per recipe.
        PS::RecipeDefinitionIndex::PassCache<std::string>* m_itemReferenceCache=nullptr;
        RC::Unreal::UClass* m_packageClass=nullptr;
        std::vector<RC::Unreal::UObject*> m_runtimePackages;
        uint64_t m_recipeRevision=0;
        RC::Unreal::UObject* LiveRecipe(const RC::StringType& key) const;
        RC::Unreal::UObject* EnsureRuntimePackage(const RC::StringType& packagePath);
        void RefreshItemRoutes();
        nlohmann::json RouteRecipeItemReferences(std::string_view propertyName,
            const nlohmann::json& authored);

        void QueueData(const nlohmann::json& data, const RC::StringType& modName,
            const std::string& source={});
        void ApplyPendingPatches();
        void ApplyAll();
        void GenerateQuestCancellations();
        std::set<std::string> m_generatedQuestCancellations;
        void PlaceForTable(RC::Unreal::UDataTable* datatable);
        RC::Unreal::UDataTable* ResolvePlacementTable(const Placement& placement);
        static std::string PlacementTableLabel(const Placement& placement);

        RC::Unreal::UObject* ResolveOrCreate(const RecipeDef& def, bool& outCreated);

        void ApplyProperties(RC::Unreal::UObject* recipe, const nlohmann::json& body, LoadResult& result);
        std::vector<Placement> ParsePlacements(const nlohmann::json& body);
        bool Place(RC::Unreal::UObject* recipe, const Placement& placement,
            RC::Unreal::UDataTable* datatable, bool* verified = nullptr);
        bool PlaceInCategory(RC::Unreal::UObject* recipe, RC::Unreal::UScriptStruct* rowStruct, RC::Unreal::uint8* row, const RC::StringType& categoryLabel);
        bool PlaceInArray(RC::Unreal::UObject* recipe, RC::Unreal::UScriptStruct* rowStruct, RC::Unreal::uint8* row, const RC::StringType& arrayName, const RC::StringType& replaces);

        void RegisterHooks();
        void ApplyUnlocks(RC::Unreal::UObject* progressComponent);
        void ApplyUnlocksToAllProgressComponents();
        RC::Unreal::UObject* FindProgressComponent();
    };
}
