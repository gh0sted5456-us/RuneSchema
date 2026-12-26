#pragma once
#include "Loader/AssetAuthoringMetadata.h"

#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Loader/DragonWildsModLoaderBase.h"
#include "nlohmann/json.hpp"
#include "Unreal/Hooks.hpp"
#include "Runtime/ProcessEventDispatch.h"

namespace RC::Unreal { class UWorld; }

namespace DragonWilds {
    class DragonWildsRecipeModLoader;
    class DragonWildsAssetModLoader : public DragonWildsModLoaderBase {
        struct PendingAsset {
            RC::StringType Target;
            RC::StringType ObjectPath;
            RC::StringType ModName;
            std::string Source;
            std::string OperationId;
            nlohmann::json Properties;
            bool IsPatch = false;
            PS::AssetMetadata::Declaration Metadata;
            bool InstalledDefinition = true;
        };

        struct LoadResult {
            int PropertiesWritten = 0;
            int ErrorCount = 0;
        };
        enum class PatchTargetMode { Object, ClassDefaultObject };
        struct PendingObjectPatch {
            RC::StringType ObjectPath;
            RC::StringType ExpectedClass;
            RC::StringType ModName;
            std::string Source;
            std::string PatchId;
            PatchTargetMode Mode = PatchTargetMode::Object;
            nlohmann::json Operations;
        };
    public:
        // Game-thread authoring facade; no UI thread touches Unreal objects.
        inline static DragonWildsAssetModLoader* AuthoringInstance=nullptr;
        nlohmann::json InspectToolClone(const std::string& sourcePath,bool requireCloneEligibility=true);
        nlohmann::json ExportToolRecipe(const nlohmann::json& request);
        nlohmann::json RecipeWorkspaceSnapshot(const nlohmann::json& request);
        nlohmann::json CreateToolClone(const nlohmann::json& request, RC::Unreal::UWorld* world);
        DragonWildsAssetModLoader();
        void SetRecipeService(DragonWildsRecipeModLoader* service) { m_recipeService=service; }
        std::vector<RC::StringType> CookedReferencePaths();
        RC::Unreal::UObject* EnsureQuestCancellationScroll(const std::string& path,const nlohmann::json& properties);

        ~DragonWildsAssetModLoader();
    protected:
        virtual void OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        virtual void OnAutoReload(const std::filesystem::path::string_type& modName, const std::filesystem::path& modFilePath) override final;
        void OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        bool WantsPhase(const EEngineLifecyclePhase& engineLifecyclePhase) const override final;

        virtual bool CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        virtual bool OnInitialize() override final;
    private:
        std::mutex m_mutex;
        std::set<std::filesystem::path> m_toolAssetFiles;
        std::set<std::string> m_temporaryToolClones;
        std::size_t m_toolCloneCount=0;
        std::vector<PendingAsset> m_pendingAssets;
        std::vector<PendingAsset> m_pendingPatches;
        std::vector<PendingObjectPatch> m_pendingObjectPatches;
        std::vector<PendingObjectPatch> m_retainedObjectPatches;
        PS::ProcessEventDispatch::Route m_characterMenuPatchHook;
        bool m_replayingCharacterMenuPatches = false;
        std::vector<RC::Unreal::UObject*> m_createdAssets;
        std::unordered_set<RC::Unreal::UObject*> m_createdAssetSet; // same objects, for membership checks
        std::unordered_map<RC::StringType, RC::Unreal::UObject*> m_createdAssetsByTarget;
        RC::Unreal::UClass* m_dataAssetClass = nullptr;
        RC::Unreal::UClass* m_itemDataClass = nullptr;
        RC::Unreal::UClass* m_recipeDataClass = nullptr;
        RC::Unreal::UClass* m_curveBaseClass = nullptr;
        DragonWildsRecipeModLoader* m_recipeService = nullptr;

        void QueueData(const nlohmann::json& data, const RC::StringType& modName,
            const std::string& source = "assets");
        bool QueueObjectPatch(const nlohmann::json& data, const RC::StringType& modName,
            const std::string& source);
        void ApplyObjectPatches(bool characterMenuReplay = false);
        void RegisterCharacterMenuPatchReplay();
        void Apply(RC::Unreal::UObject* object, const PendingAsset& pendingAsset, LoadResult& outResult);
        bool ApplyModuleImports(RC::Unreal::UObject* object, const PendingAsset& pendingAsset, LoadResult& outResult);
        void ApplyDominionSpheres(RC::Unreal::UObject* owner,
            const nlohmann::json& definitions, LoadResult& outResult);
        void AppendProperties(RC::Unreal::UObject* object, RC::Unreal::UClass* objectClass, const nlohmann::json& appendData, LoadResult& outResult);
        void TryApplyPending();
        void ApplyPendingPatches();
        void ReportUnresolvedAssets();

        RC::Unreal::UObject* Resolve(const PendingAsset& pendingAsset,
            const std::unordered_map<RC::Unreal::FName, RC::Unreal::UObject*>* shortNameIndex = nullptr);
        RC::Unreal::UObject* CreateFromClone(const PendingAsset& pendingAsset, RC::Unreal::UObject* subsystem);
        RC::Unreal::UObject* FindItemSubsystem() const;
        bool RegisterCreatedItem(RC::Unreal::UObject* item,
            const PendingAsset& pendingAsset, RC::Unreal::UObject* subsystem);
        RC::StringType NormalizeObjectPath(const RC::StringType& target) const;

        bool IsSupportedTarget(RC::Unreal::UObject* object) const;
        bool IsReadyForPatch(RC::Unreal::UObject* object) const;
    };
}
