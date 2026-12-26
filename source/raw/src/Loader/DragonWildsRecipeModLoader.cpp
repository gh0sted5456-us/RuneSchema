#include "Utility/NativeFunctionHook.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/RegistryEnrollment.h"
#include "Core/NativeAssetLoadTiming.h"
#include "SDK/WeakObjectHandle.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <chrono>
#include <string_view>
#include <vector>
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/Engine/UDataTable.hpp"
#include "Unreal/FText.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/UObjectArray.hpp"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptSetHelper.h"
#include "SDK/Structs/FSoftObjectPtr.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB3.h"
#include "Loader/DragonWildsRecipeModLoader.h"
#include "Loader/LoaderBootCache.h"
#include "Loader/NativeAssetPrefetch.h"
#include "Loader/DragonWildsAssetModLoader.h"
#include "Loader/QuestBoardCancellation.h"
#include "Core/QuestPresentationCatalog.h"
#include "Loader/AssetProvenance.h"
#include "Loader/VendorCategoryText.h"
#include "Loader/VendorCategoryLabel.h"
#include "Loader/RecipeUnlockPolicy.h"
#include "Loader/NativeRecipeDiscovery.h"
#include "Loader/ItemIdentity.h"
#include "Loader/DialogueSaveIdentity.h"
#include "Core/SaveRegistrySnapshot.h"
#include "Core/JsonPatchDirective.h"
#include "Runtime/HostServices.h"

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
    static constexpr const TCHAR* RecipeDataClassPath = TEXT("/Script/Dominion.RecipeData");
    static constexpr const TCHAR* ItemDataClassPath = TEXT("/Script/Dominion.ItemData");
    static constexpr const TCHAR* ProgressComponentClassPath = TEXT("/Script/Dominion.ProgressComponent");
    static constexpr const TCHAR* PlayerControllerClassPath = TEXT("/Script/Dominion.DominionPlayerController");
    static constexpr const TCHAR* ServerCraftRecipePath = TEXT("/Script/Dominion.InventoryController:Server_CraftRecipe");

    static constexpr const TCHAR* ClientUnlockHookPaths[] = {
        TEXT("/Script/Dominion.ProgressComponent:Client_HandleNewRecipesLoadedFromPersistence"),
        TEXT("/Script/Dominion.ProgressComponent:Client_OnRecipesUnlocked"),
    };

    static bool WantsUnlock(const nlohmann::json& body)
    {
        return PS::RecipeUnlockPolicy::Automatic(body);
    }

    static RC::StringType RecipeIdentity(
        const RC::StringType& owner,const RC::StringType& key)
    {
        return owner+TEXT(":")+key;
    }

    static std::string RecipePersistenceId(
        const RC::StringType& owner,const RC::StringType& key,
        const nlohmann::json& body)
    {
        std::optional<std::string> direct,nested;
        if(body.contains("PersistenceID")) {
            if(!body.at("PersistenceID").is_string())
                throw std::runtime_error("Recipe PersistenceID must be a string");
            direct=body.at("PersistenceID").get<std::string>();
        }
        if(body.contains("Properties")&&body.at("Properties").is_object()
            &&body.at("Properties").contains("PersistenceID")) {
            const auto& value=body.at("Properties").at("PersistenceID");
            if(!value.is_string())throw std::runtime_error("Recipe Properties.PersistenceID must be a string");
            nested=value.get<std::string>();
        }
        if(direct&&nested&&*direct!=*nested)
            throw std::runtime_error("Recipe PersistenceID conflicts with Properties.PersistenceID");
        const auto result=direct?*direct:(nested?*nested:
            DialogueSave::PersistenceIdForSeed("Recipe/"+RC::to_string(owner)+"/"+RC::to_string(key)));
        if(!IsCanonicalPersistenceId(result))
            throw std::runtime_error("Recipe PersistenceID must be a canonical 22-character identity");
        return result;
    }

    struct RuntimeCloneOutputStatus
    {
        bool Found = false;
        bool Safe = true;
        std::string Reason;
    };

    static void VerifyRecipeItemAmounts(UObject* recipe,
        std::string_view propertyName,const nlohmann::json& authored)
    {
        if(propertyName!="ItemsConsumed" && propertyName!="ItemsCreated")return;
        // Patch directives intentionally describe only part of the finished
        // collection. Full-array writes can and should round-trip exactly.
        if(!authored.is_array())return;
        if(authored.size()>256)
            throw std::runtime_error(std::string(propertyName)
                +" cannot contain more than 256 item amounts");

        auto* array=CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(
            recipe->GetClassPrivate(),RC::to_generic_string(propertyName)));
        auto* element=array?CastField<FStructProperty>(array->GetInner()):nullptr;
        auto* count=element&&element->GetStruct()?CastField<FNumericProperty>(
            PropertyHelper::GetPropertyByName(element->GetStruct().Get(),TEXT("Count"))):nullptr;
        auto* item=element&&element->GetStruct()?CastField<FObjectPropertyBase>(
            PropertyHelper::GetPropertyByName(element->GetStruct().Get(),TEXT("ItemData"))):nullptr;
        if(!array||!element||!count||!count->IsInteger()||!item)
            throw std::runtime_error(std::string(propertyName)
                +" does not expose the native ItemDataContainer contract");

        std::size_t index=0;
        UECustom::FScriptArrayHelper values(
            array->ContainerPtrToValuePtr<FScriptArray>(recipe),array);
        values.ForEachElement([&](void* value) {
            if(index>=authored.size())
                throw std::runtime_error(std::string(propertyName)
                    +" retained more entries than were authored");
            const auto& expected=authored.at(index);
            if(!expected.is_object()||!expected.contains("ItemData")
                ||!expected.contains("Count")||!expected.at("Count").is_number_integer())
                throw std::runtime_error(std::string(propertyName)
                    +" entries require ItemData and an integer Count");
            const auto expectedCount=expected.at("Count").get<std::int64_t>();
            if(expectedCount<1 || expectedCount>1'000'000)
                throw std::runtime_error(std::string(propertyName)
                    +" Count must be between 1 and 1000000");
            const auto actualCount=count->GetSignedIntPropertyValue(
                count->ContainerPtrToValuePtr<void>(value));
            if(actualCount!=expectedCount)
                throw std::runtime_error(std::string(propertyName)
                    +" Count did not survive the reflected write");
            if(!item->GetObjectPropertyValue(item->ContainerPtrToValuePtr<void>(value)))
                throw std::runtime_error(std::string(propertyName)
                    +" ItemData did not survive the reflected write");
            ++index;
        });
        if(index!=authored.size())
            throw std::runtime_error(std::string(propertyName)
                +" retained fewer entries than were authored");
    }

    static bool IsRootRetained(UObject* object)
    {
        if(!object||object->GetInternalIndex()<0)return false;
        auto* slot=FUObjectArray::IndexToObject(object->GetInternalIndex());
        return slot&&slot->GetUObject()==object&&slot->IsValid(false)&&slot->IsRootSet();
    }

    static PS::RecipeBatchWork::ArrayStorage ProcessingStorage(void* key)
    {
        const auto* array=static_cast<const FScriptArray*>(key);
        if(!array||array->Num()<0||(array->Num()&&!array->GetData()))
            throw std::runtime_error("Processing recipe batch array storage is invalid");
        return {array->GetData(),static_cast<std::size_t>(array->Num())};
    }

    static UObject* ProcessingEntry(void* key,std::size_t index)
    {
        const auto storage=ProcessingStorage(key);
        if(index>=storage.Count)throw std::runtime_error("Processing recipe batch slot is outside its array");
        UObject* object=nullptr;
        FMemory::Memcpy(&object,static_cast<const uint8*>(storage.Data)+index*sizeof(object),sizeof(object));
        return object;
    }

    template<class PrepareRoutes>
    static RuntimeCloneOutputStatus InspectRuntimeCloneOutputs(UObject* recipe,
        PS::RecipeItemRouting::Index& itemRoutes,PrepareRoutes&& prepareRoutes)
    {
        RuntimeCloneOutputStatus status{};
        if(!recipe||!recipe->GetClassPrivate())return status;
        auto* outputs=CastField<FArrayProperty>(
            PropertyHelper::GetPropertyByName(recipe->GetClassPrivate(),TEXT("ItemsCreated")));
        auto* output=outputs?CastField<FStructProperty>(outputs->GetInner()):nullptr;
        auto* itemField=output&&output->GetStruct()?CastField<FObjectPropertyBase>(
            PropertyHelper::GetPropertyByName(output->GetStruct().Get(),TEXT("ItemData"))):nullptr;
        if(!outputs||!output||!itemField)return status;
        UECustom::FScriptArrayHelper items(outputs->ContainerPtrToValuePtr<FScriptArray>(recipe),outputs);
        items.ForEachElement([&](void* value) {
            if(!status.Safe)return;
            auto* item=itemField->GetObjectPropertyValue(itemField->ContainerPtrToValuePtr<void>(value));
            const auto provenance=PS::AssetProvenance::Lookup(item);
            if(!provenance.is_object()||provenance.value("Kind",std::string{})!="RuneSchemaAssetClone")return;
            status.Found=true;
            if(!provenance.value("Registered",false)) {
                status.Safe=false;
                status.Reason="runtime-clone output has not completed ItemSubsystem registration";
                return;
            }
            const auto identity=provenance.value("PersistenceID",std::string{});
            if(identity.empty()) {
                status.Safe=false;
                status.Reason="runtime-clone output has no stable PersistenceID";
                return;
            }
            auto* idField=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(item->GetClassPrivate(),TEXT("PersistenceID")));
            if(!idField||RC::to_string(*idField->GetPropertyValue(idField->ContainerPtrToValuePtr<void>(item)))!=identity) {
                status.Safe=false;status.Reason="runtime-clone output PersistenceID no longer matches its live asset";return;
            }
            try{prepareRoutes();}catch(const std::exception& error){
                status.Safe=false;status.Reason=std::string("runtime-clone ItemData route unavailable: ")+error.what();return;
            }
            if(itemRoutes.Ambiguous(identity)) {
                status.Safe=false;
                status.Reason="runtime-clone output PersistenceID is ambiguous";
                return;
            }
            if(!itemRoutes.Matches(identity,RC::to_string(item->GetPathName()))) {
                status.Safe=false;
                status.Reason="runtime-clone output does not round-trip through the live PersistenceID registry";
                return;
            }
            if(!IsRootRetained(item)) {
                status.Safe=false;
                status.Reason="runtime-clone output is not retained for the processing queue lifetime";
            }
        });
        return status;
    }

    static std::string RecipePackageSegment(std::string value)
    {
        const auto identity=value;
        for(auto& character:value)
            if(!std::isalnum(static_cast<unsigned char>(character))&&character!='_')character='_';
        while(!value.empty()&&value.front()=='_')value.erase(value.begin());
        if(value.empty())value="RSRecipe";
        if(std::isdigit(static_cast<unsigned char>(value.front())))value.insert(value.begin(),'R');
        if(value.size()>72)value.resize(72);
        std::uint64_t hash=1469598103934665603ull;
        for(const auto character:identity) {
            hash^=static_cast<unsigned char>(character);
            hash*=1099511628211ull;
        }
        static constexpr char digits[]="0123456789abcdef";
        std::string suffix(16,'0');
        for(int index=15;index>=0;--index) {
            suffix[static_cast<size_t>(index)]=digits[hash&0xfu];
            hash>>=4u;
        }
        return value+"_"+suffix;
    }

    static std::string RecipePathSegment(std::string_view value,
        std::string_view fallback)
    {
        std::string result;
        result.reserve(value.size());
        bool underscore=false;
        for(const auto character:value)
        {
            const auto byte=static_cast<unsigned char>(character);
            const auto normalized=(std::isalnum(byte) || character=='_')
                ? character : '_';
            if(normalized=='_' && underscore)continue;
            result.push_back(normalized);
            underscore=normalized=='_';
        }
        while(!result.empty() && result.front()=='_')result.erase(result.begin());
        while(!result.empty() && result.back()=='_')result.pop_back();
        if(result.empty())result.assign(fallback);
        if(result.size()>72)result.resize(72);
        return result;
    }

    static std::string StableRecipeSuffix(std::string_view value)
    {
        std::uint64_t hash=14695981039346656037ull;
        for(const unsigned char character:value)
            hash=(hash^character)*1099511628211ull;
        constexpr char digits[]="0123456789abcdef";
        std::string result(16,'0');
        for(int index=15;index>=0;--index)
        {
            result[static_cast<std::size_t>(index)]=digits[hash&0xf];
            hash>>=4;
        }
        return result;
    }

    static RC::StringType RuntimeRecipePath(
        const RC::StringType& modName,const RC::StringType& key)
    {
        const auto mod=RecipePathSegment(RC::to_string(modName),"UnnamedMod");
        const auto raw=RC::to_string(key);
        const auto object="RSRecipe_"+RecipePathSegment(raw,"Recipe")
            +"_"+StableRecipeSuffix(raw);
        return RC::to_generic_string("/Game/RuneSchema/"+mod
            +"/Recipes/"+object+"."+object);
    }

    static void AddRecipeUnlocks(UObject* progressComponent, const std::vector<UObject*>& recipes)
    {
        if (!progressComponent || recipes.empty())
        {
            return;
        }

        // Authored Unlock:true is learn-once character progress. Only temporary
        // store offers belong in RecipesUnlockedThatShouldNotPersist. Remove
        // legacy exclusions for these exact registered recipes so existing
        // characters migrate without clearing or re-announcing their progress.
        struct TargetSet { FSetProperty* Property; FObjectPropertyBase* Element; };
        std::array<TargetSet,2> targets{};
        const std::array<const TCHAR*,2> names{
            TEXT("RecipesUnlocked"), TEXT("RecipesUnlockedThatShouldNotPersist")};
        for(std::size_t index=0;index<names.size();++index) {
            auto* property=CastField<FSetProperty>(PropertyHelper::GetPropertyByName(
                progressComponent->GetClassPrivate(),names[index]));
            auto* element=property?CastField<FObjectPropertyBase>(property->GetElementProp()):nullptr;
            if(!property || property->GetArrayDim()!=1 || !element
                || element->GetElementSize()!=sizeof(UObject*) || !element->GetPropertyClass().Get())
                throw std::runtime_error("Automatic recipe availability set layout changed");
            targets[index]={property,element};
        }

        const auto snapshot=[&](const TargetSet& target){
            auto* set=static_cast<FScriptSet*>(target.Property->ContainerPtrToValuePtr<void>(progressComponent));
            if(!set||set->Num()<0||set->GetMaxIndex()<0||set->GetMaxIndex()>1000000||set->Num()>set->GetMaxIndex())throw std::runtime_error("Recipe progress set bounds changed");
            const auto layout=FScriptSet::GetScriptLayout(target.Element->GetSize(),target.Element->GetMinAlignment());
            std::unordered_set<UObject*> members;members.reserve(static_cast<size_t>(set->Num()));
            for(int32_t i=0;i<set->GetMaxIndex();++i)if(set->IsValidIndex(i)){
                UObject* recipe=nullptr;std::memcpy(&recipe,set->GetData(i,layout),sizeof(recipe));members.insert(recipe);
            }return members;
        };
        const auto visible=snapshot(targets[0]),excluded=snapshot(targets[1]);
        std::vector<UObject*> valid;
        valid.reserve(recipes.size());
        for(auto* recipe:recipes) {
            if(!recipe || !recipe->GetClassPrivate())continue;
            if(visible.contains(recipe)&&!excluded.contains(recipe))continue;
            auto* idProperty = CastField<FStrProperty>(
                PropertyHelper::GetPropertyByName(
                    recipe->GetClassPrivate(), TEXT("PersistenceID")));
            if (!idProperty) continue;
            const auto id = idProperty->GetPropertyValue(
                idProperty->ContainerPtrToValuePtr<void>(recipe));
            if (id.GetCharArray().Num() <= 1) continue;
            const auto identity = RC::to_string(RC::StringType(*id));
            if (!IsCanonicalPersistenceId(identity)) continue;
            for(const auto& target:targets)if(!recipe->IsA(target.Element->GetPropertyClass().Get()))
                throw std::runtime_error("Automatic recipe availability object type changed");
            valid.push_back(recipe);
        }
        UECustom::FScriptSetHelper learned(targets[0].Property,targets[0].Property->ContainerPtrToValuePtr<void>(progressComponent));
        UECustom::FScriptSetHelper transient(targets[1].Property,targets[1].Property->ContainerPtrToValuePtr<void>(progressComponent));
        bool learnedMutated=false;
        std::unordered_set<UObject*> pendingAdded;
        pendingAdded.reserve(valid.size());
        for(auto* recipe:valid){
            const auto plan=PS::RecipeUnlockPolicy::LearnOnce(visible.contains(recipe),excluded.contains(recipe));
            if(plan.AddVisible&&pendingAdded.insert(recipe).second){learned.AddUncheckedNoRehash(&recipe);learnedMutated=true;}
            if(plan.RemoveExclusion)transient.Remove(&recipe);
        }
        if(learnedMutated)learned.Rehash();
        const auto afterVisible=snapshot(targets[0]);
        const auto afterExcluded=transient.Num()>0?snapshot(targets[1]):std::unordered_set<UObject*>{};
        for(auto* recipe:valid){
            if(!afterVisible.contains(recipe)||afterExcluded.contains(recipe))throw std::runtime_error("Learned recipe persistence was not retained");
        }
    }

    static UObject* GetProgressComponentForInventoryController(UObject* inventoryController)
    {
        if (!inventoryController)
        {
            return nullptr;
        }

        static auto* playerControllerClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, PlayerControllerClassPath);
        if (!playerControllerClass)
        {
            return nullptr;
        }

        TArray<UObject*> controllers;
        UECustom::UObjectGlobals::GetObjectsOfClass(playerControllerClass, controllers, true);
        for (auto* controller : controllers)
        {
            if (!controller || controller->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
            {
                continue;
            }

            auto* inventoryProp = CastField<FObjectProperty>(PropertyHelper::GetPropertyByName(controller->GetClassPrivate(), TEXT("InventoryController")));
            auto* progressProp = CastField<FObjectProperty>(PropertyHelper::GetPropertyByName(controller->GetClassPrivate(), TEXT("ProgressComponent")));
            if (!inventoryProp || !progressProp)
            {
                continue;
            }

            UObject* controllerInventory = nullptr;
            FMemory::Memcpy(&controllerInventory, inventoryProp->ContainerPtrToValuePtr<void>(controller), sizeof(controllerInventory));
            if (controllerInventory != inventoryController)
            {
                continue;
            }

            UObject* progress = nullptr;
            FMemory::Memcpy(&progress, progressProp->ContainerPtrToValuePtr<void>(controller), sizeof(progress));
            return progress;
        }

        return nullptr;
    }

    DragonWildsRecipeModLoader::DragonWildsRecipeModLoader() : DragonWildsModLoaderBase("recipes")
    {
        SetDisplayName(TEXT("Recipes Loader"));
    }

    DragonWildsRecipeModLoader::~DragonWildsRecipeModLoader()
    {
        for (const auto& [function, id] : m_functionHooks) if (function && id) function->UnregisterHook(id);
        for (const auto& [key, owner] : m_vendorRecipeOwners) {
            if (auto* recipe=LiveRecipe(key))recipe->ClearRootSet();
        }
        for(auto* package:m_runtimeRecipePackages)if(IsRootRetained(package))package->ClearRootSet();
        for(auto* recipe:m_ownedRuntimeRecipes)if(recipe)recipe->ClearRootSet();
        for(auto* package:m_runtimePackages)if(package)package->ClearRootSet();
    }

    UObject* DragonWildsRecipeModLoader::LiveRecipe(const RC::StringType& key) const
    {
        auto found=m_recipes.find(key);
        if(found==m_recipes.end())return nullptr;
        if(!m_vendorRecipeOwners.contains(key))return found->second;
        auto lease=m_vendorRecipeLeases.find(key);
        if(lease==m_vendorRecipeLeases.end() || lease->second.Index<0)return nullptr;
        auto* slot=FUObjectArray::IndexToObject(lease->second.Index);
        if(!slot || slot->GetUObject()!=found->second || !slot->IsRootSet() || !slot->IsValid(false))return nullptr;
        auto* recipe=slot->GetUObject();
        return recipe && recipe->GetPathName()==lease->second.Path && recipe->IsA(m_recipeClass)?recipe:nullptr;
    }

    const PS::RecipeDefinitionIndex::Definitions<RC::StringType>& DragonWildsRecipeModLoader::DefinitionIndex() const
    {
        m_definitionIndex.Sync(m_recipeDefs.size(),
            [&](std::size_t index)->const RC::StringType&{return m_recipeDefs[index].ModName;},
            [&](std::size_t index)->const RC::StringType&{return m_recipeDefs[index].Key;});
        return m_definitionIndex;
    }

    UObject* DragonWildsRecipeModLoader::EnsureRuntimePackage(
        const RC::StringType& packagePath)
    {
        // A native class: resolved once rather than for every created recipe.
        if(!m_packageClass)m_packageClass=UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr,nullptr,TEXT("/Script/CoreUObject.Package"),false);
        auto* packageClass=m_packageClass;
        if(!packageClass)throw std::runtime_error("Unreal package class is unavailable for runtime recipes");

        if(auto* existing=UECustom::UObjectGlobals::StaticFindObject<UObject*>(
            nullptr,nullptr,packagePath.c_str(),false))
        {
            if(!existing->IsA(packageClass))
                throw std::runtime_error("Runtime recipe package path is occupied by a non-package object");
            return existing;
        }

        FStaticConstructObjectParameters params(packageClass,nullptr);
        params.Name=FName(packagePath,FNAME_Add);
        params.SetFlags=static_cast<EObjectFlags>(
            RF_Public|RF_Standalone|RF_Transactional);
        auto* package=UObjectGlobals::StaticConstructObject<UObject*>(params);
        if(!package)throw std::runtime_error("Failed to create runtime recipe package");
        package->SetRootSet();
        m_runtimePackages.push_back(package);
        return package;
    }

    void DragonWildsRecipeModLoader::RefreshItemRoutes()
    {
        m_itemRoutes.Ensure([&](PS::RecipeItemRouting::Index::Builder& routes) {
        if(!m_itemDataClass)
            throw std::runtime_error("ItemData class is unavailable for recipe PersistenceID routing");

        auto* field=CastField<FStrProperty>(
            PropertyHelper::GetPropertyByName(m_itemDataClass,TEXT("PersistenceID")));
        if(!field || field->GetArrayDim()!=1)
            throw std::runtime_error("ItemData PersistenceID contract is unavailable");

        TArray<UObject*> items;
        UECustom::UObjectGlobals::GetObjectsOfClass(m_itemDataClass,items,true);
        if(items.Num()<0)throw std::runtime_error("Loaded ItemData roster has an invalid size");

        for(auto* item:items)
        {
            if(!item || item->HasAnyFlags(static_cast<EObjectFlags>(
                RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))
                continue;
        const auto readFStringUtf8 = [](const FString* value) -> std::string {
            if (!value) return {};
            const auto& chars = value->GetCharArray();
            const int32 num = chars.Num();
            if (num <= 1 || !chars.GetData()) return {};
            const size_t len = static_cast<size_t>(num - 1);
            bool ascii = true;
            for (size_t i = 0; i < len; ++i) {
                if (static_cast<uint32_t>(chars.GetData()[i]) >= 0x80u) { ascii = false; break; }
            }
            if (ascii) {
                std::string out(len, '\0');
                for (size_t i = 0; i < len; ++i) out[i] = static_cast<char>(chars.GetData()[i]);
                return out;
            }
            return RC::to_string(RC::StringType(chars.GetData(), len));
        };
            const auto id=readFStringUtf8(field->ContainerPtrToValuePtr<FString>(item));
            if(id.empty())continue;
            routes.Add(id,RC::to_string(item->GetPathName()));
        }
        });
    }

    nlohmann::json DragonWildsRecipeModLoader::RouteRecipeItemReferences(
        std::string_view propertyName,const nlohmann::json& authored)
    {
        return PS::RecipeItemRouting::Route(propertyName,authored,m_itemRoutes,
            [this]{RefreshItemRoutes();},[this](const std::string& reference,const std::string& identity) {
            const auto resolve=[&]()->std::string{
            const auto path=RC::to_generic_string(reference);
            auto* item=UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                nullptr,nullptr,path.c_str(),false);
            if(!item) {
                UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(path)};
                item=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
            }
            if(!item || !item->IsA(m_itemDataClass)
                ||item->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed)))
                throw std::runtime_error("Recipe ItemData path did not resolve to ItemData: "+reference);
            if(!identity.empty()) {
                auto* field=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(item->GetClassPrivate(),TEXT("PersistenceID")));
                if(!field){ throw std::runtime_error("Recipe ItemData PersistenceID no longer matches its live asset: "+identity); }
                const auto* fstr=field->ContainerPtrToValuePtr<FString>(item);
                const auto& fchars=fstr->GetCharArray();
                const auto liveId=(fchars.Num()>1&&fchars.GetData())?RC::to_string(RC::StringType(fchars.GetData(),static_cast<size_t>(fchars.Num()-1))):std::string{};
                if(liveId!=identity)
                    throw std::runtime_error("Recipe ItemData PersistenceID no longer matches its live asset: "+identity);
            }
            return RC::to_string(item->GetPathName());
            };
            // Within one pass a shared ingredient resolves once; failures still throw every time.
            if(!m_itemReferenceCache)return resolve();
            return m_itemReferenceCache->Get(reference+'\x1f'+identity,resolve);
        });
    }

    UObject* DragonWildsRecipeModLoader::EnsureVendorRecipe(const std::string& owner,
        const std::string& identity, const nlohmann::json& properties)
    {
        if (!m_recipeClass || !m_progressComponentClass)
            throw std::runtime_error("Vendor offers require the initialized /recipes loader");
        const auto key=RC::to_generic_string("RSVendor_"+identity);
        if(auto owned=m_vendorRecipeOwners.find(key);owned!=m_vendorRecipeOwners.end() && owned->second!=owner)
            throw std::runtime_error("Vendor recipe ownership collision; existing recipe preserved");
        UObject* recipe=nullptr;
        if (auto cached=m_recipes.find(key);cached!=m_recipes.end()) {
            auto tracked=m_vendorRecipeOwners.find(key);
            if (tracked==m_vendorRecipeOwners.end() || tracked->second!=owner)
                throw std::runtime_error("Vendor recipe identity collision; existing recipe preserved");
            recipe=LiveRecipe(key);
            if(!recipe) {
                m_recipes.erase(cached);
                m_vendorRecipeLeases.erase(key);
                m_propsApplied.erase(key);
            }
        }
        if(!recipe) {
            if(std::any_of(m_recipeDefs.begin(),m_recipeDefs.end(),[&](const auto& def){return def.Key==key;}))
                throw std::runtime_error("Vendor recipe conflicts with an authored recipe definition");
            const auto objectName=RC::to_generic_string(VendorOffers::RecipeObjectName(identity));
            const auto packagePath=RC::StringType(TEXT("/Game/RuneSchema/Generated/Recipes/"))+objectName;
            const auto path=packagePath+RC::StringType(TEXT("."))+objectName;
            auto* package=EnsureRuntimePackage(packagePath);
            if (UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,path.c_str()))
                throw std::runtime_error("Vendor runtime recipe name collision; existing object preserved");
            FStaticConstructObjectParameters params(m_recipeClass,package);
            params.Name=FName(objectName,FNAME_Add);
            params.SetFlags=static_cast<EObjectFlags>(RF_Public|RF_Standalone|RF_Transactional);
            recipe=UObjectGlobals::StaticConstructObject<UObject*>(params);
            if(!recipe)throw std::runtime_error("Failed to construct vendor RecipeData");
            ++m_recipeRevision;
            recipe->SetRootSet();
            m_ownedRuntimeRecipes.push_back(recipe);m_ownedRuntimeRecipeSet.insert(recipe);
            // Retain ownership even if a field write fails. A bounded vendor
            // retry repairs this same object instead of leaking new recipes.
            m_recipes.emplace(key,recipe);
            m_vendorRecipeOwners.emplace(key,owner);
            m_vendorRecipeLeases.insert_or_assign(key,RecipeLease{recipe->GetInternalIndex(),recipe->GetPathName()});
        }
        {
            m_propsApplied.erase(key);
            m_unlock.erase(key);
            auto values=properties;
            values["InternalName"]=RC::to_string(key);
            values["PersistenceID"]=identity;
            for(const auto& [name,value]:values.items()) {
                auto* property=PropertyHelper::GetPropertyByName(m_recipeClass,RC::to_generic_string(name));
                if(!property)throw std::runtime_error("Vendor RecipeData field unavailable: "+name);
                const auto routed=RouteRecipeItemReferences(name,value);
                PropertyHelper::CopyJsonValueToContainer(recipe,property,routed);
            }
        }
        m_propsApplied.insert(key);
        // Vendor offers are available only to the player opening this store.
        // PrepareStoreForPlayer updates that player's two native unlock sets;
        // a per-offer global replay here scales with every recipe and progress
        // component and briefly makes other vendors' stock visible.
        RegisterHooks();
        return recipe;
    }

    nlohmann::json DragonWildsRecipeModLoader::PrepareStoreForPlayer(
        const std::string& owner, const nlohmann::json& items, UObject* controller)
    {
        if(!controller || !items.is_array() || items.size()>128)
            throw std::runtime_error("Invalid store availability request");
        auto* progressField=CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(controller->GetClassPrivate(),TEXT("ProgressComponent")));
        auto* progress=progressField?progressField->GetObjectPropertyValue(progressField->ContainerPtrToValuePtr<void>(controller)):nullptr;
        if(!progress || !m_progressComponentClass || !progress->IsA(m_progressComponentClass)
            || progress->GetWorld()!=controller->GetWorld())
            throw std::runtime_error("Current shop player has no valid world-owned ProgressComponent");
        std::vector<UObject*> recipes;
        nlohmann::json skipped=nlohmann::json::array();
        size_t index=0;
        for(const auto& item:items) {
            const auto slot=item.value("_RecipeSlot",std::to_string(index++));
            const auto expectedIdentity=VendorOffers::Identity(owner,slot);
            const auto key=RC::to_generic_string("RSVendor_"+expectedIdentity);
            const auto found=m_recipes.find(key);
            const auto owned=m_vendorRecipeOwners.find(key);
            if(found==m_recipes.end() || owned==m_vendorRecipeOwners.end() || owned->second!=owner+":"+slot
                || !m_propsApplied.contains(key) || !LiveRecipe(key)) {
                skipped.push_back(RC::to_string(key));
                continue;
            }
            auto* idProperty=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(
                found->second->GetClassPrivate(),TEXT("PersistenceID")));
            const auto id=idProperty?idProperty->GetPropertyValue(
                idProperty->ContainerPtrToValuePtr<void>(found->second)):FString{};
            // Vendor recipes are owned, session-only objects created after the
            // settled persistence snapshot. Requiring that snapshot here makes
            // normal shops empty even though the runtime recipe is valid.
            // Ownership, lease, and exact deterministic identity are the
            // authority for this transient path.
            if(id.GetCharArray().Num()<=1
                || RC::to_string(RC::StringType(*id))!=expectedIdentity) {
                skipped.push_back(RC::to_string(key));
                continue;
            }
            recipes.push_back(found->second);
        }
        nlohmann::json report={{"ExpectedOffers",recipes.size()},{"ProgressComponent",RC::to_string(progress->GetPathName())},{"Sets",nlohmann::json::object()}};
        report["RequestedOffers"]=items.size();report["SkippedOffers"]=std::move(skipped);
        report["Recipes"]=nlohmann::json::array();
        for(auto* recipe:recipes)report["Recipes"].push_back({{"Path",RC::to_string(recipe->GetPathName())},{"ObjectIndex",recipe->GetInternalIndex()}});
        report["RuntimeRecipeCreations"]=m_recipeRevision;
        std::vector<std::pair<const TCHAR*,FSetProperty*>> sets;
        // The non-persistent set is an exclusion marker, not a replacement
        // for the visible unlock set.  Store recipes must always be present in
        // RecipesUnlocked or the native menu cannot display them.
        std::vector<const TCHAR*> targetSets{TEXT("RecipesUnlocked")};
        targetSets.push_back(TEXT("RecipesUnlockedThatShouldNotPersist"));
        for(const auto* name:targetSets) {
            auto* property=CastField<FSetProperty>(PropertyHelper::GetPropertyByName(progress->GetClassPrivate(),name));
            auto* element=property?CastField<FObjectPropertyBase>(property->GetElementProp()):nullptr;
            if(!property || property->GetArrayDim()!=1 || !element || element->GetElementSize()!=sizeof(UObject*)
                || !element->GetPropertyClass().Get() || !m_recipeClass->IsChildOf(element->GetPropertyClass().Get()))
                throw std::runtime_error("Unsupported recipe availability set layout");
            sets.emplace_back(name,property);
        }
        for(const auto& [name,property]:sets) {
            UECustom::FScriptSetHelper helper(property,property->ContainerPtrToValuePtr<void>(progress));
            size_t before=0,after=0,removed=0;
            for(auto* recipe:recipes)if(helper.Contains(&recipe))++before;
            // The native menu consults the player's unlock set as well as the
            // station row. Remove offers belonging to previously opened
            // RuneSchema vendors so stock cannot bleed between stores or
            // category tabs. Authored and vanilla recipes are untouched.
            for(const auto& [vendorKey,_]:m_vendorRecipeOwners)
                if(auto* vendorRecipe=LiveRecipe(vendorKey);
                    vendorRecipe && helper.Remove(&vendorRecipe))++removed;
            for(auto* recipe:recipes)helper.Add(&recipe);
            for(auto* recipe:recipes)if(helper.Contains(&recipe))++after;
            report["Sets"][RC::to_string(name)]={{"Before",before},{"RemovedPreviousVendorOffers",removed},{"After",after}};
            if(after!=recipes.size())throw std::runtime_error("Store recipe availability verification failed");
        }
        return report;
    }

    void DragonWildsRecipeModLoader::ImportCookedDefinitions()
    {
        if(m_cookedImported)return;m_cookedImported=true;
        try{
            const auto definitions=PS::CookedPakRegistryManifest::Definitions("Recipes");
            m_hasCookedDefinitions=!definitions.empty();
            if(m_hasCookedDefinitions&&!m_recipeClass)throw std::runtime_error("Recipe loader is unavailable for cooked declarations");
            std::unordered_set<RC::StringType> existingPaths;
            existingPaths.reserve(m_recipeDefs.size()+definitions.size());
            for(const auto& value:m_recipeDefs)existingPaths.insert(value.Key);
            for(const auto& definition:definitions){
                const auto path=RC::to_generic_string(definition.Path);
                // Explicit loose definitions retain precedence, including an
                // override supplied by a different enabled mod.
                if(existingPaths.contains(path))continue;
                // These are existing cooked object paths, never vendor offers,
                // clones or patches. Reuse normal parsing/application without
                // the per-definition linear lookup used by loose-file edits.
                WantsUnlock(definition.Body);
                const auto owner=RC::to_generic_string(definition.Owner);
                m_recipeDefs.push_back({path,owner,definition.Body,ParsePlacements(definition.Body)});
                m_placementTargets.MarkDirty();
                const auto identity=RecipeIdentity(owner,path);
                m_propsApplied.erase(identity);
                m_invalidRecipes.erase(identity);
                existingPaths.insert(path);
            }
            if(m_hasCookedDefinitions)m_nativeRecipeIndexReady=false;
        }catch(const std::exception& error){PS::RegistryEnrollment::Reject("cooked recipes",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
            PS::Log<LogLevel::Error>(STR("Cooked recipe declarations rejected; character cleanup is deferred: {}.\n"),PS::ToWideSafe(error.what()));}
    }

    void DragonWildsRecipeModLoader::OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit)
        {
            PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath,
                [&](const nlohmann::json& data, const std::filesystem::path& relative) {
                    QueueData(data,modName,PS::StructuredDiagnosticB2::Utf8Path(relative));
                });
        }
        else if (engineLifecyclePhase == EEngineLifecyclePhase::GameInstanceInit)
        {
            // Runtime ItemData clones are applied by the assets loader while
            // the per-mod pass is still running. Finalization waits until every
            // mod has had that chance before resolving recipe PersistenceIDs.
        }
    }

    void DragonWildsRecipeModLoader::OnFinalizeLoad(
        const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if(engineLifecyclePhase!=EEngineLifecyclePhase::GameInstanceInit)return;
        try{
            m_itemRoutes.Reset();
            ApplyPendingPatches();
            GenerateQuestCancellations();
            ApplyAll();
        }catch(const std::exception& error){if(m_hasCookedDefinitions)PS::RegistryEnrollment::Reject("cooked recipes",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);throw;}
    }

    void DragonWildsRecipeModLoader::OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath)
    {
        struct ReloadGuard { bool& Flag; ~ReloadGuard() { Flag=false; } } guard{m_autoReloading};
        m_autoReloading=true;
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            // Progression components cache their table at creation. Changing
            // queries after player entry would be only a partial override.
            for(const auto& [key,body]:data.items()){
                const auto existing=DefinitionIndex().First(modName,RC::to_generic_string(key));
                const bool patchDiscovery=body.is_object()&&body.contains("$Target")&&body.at("$Target").is_object()&&body.at("$Target").contains("Discovery");
                if(patchDiscovery||(body.is_object()&&body.contains("Discovery"))||(existing&&m_recipeDefs[*existing].Body.contains("Discovery")))
                    throw std::runtime_error("Recipe Discovery changes require a full restart; no live override was applied");
            }
            QueueData(data,modName,
                PS::StructuredDiagnosticB2::SourceWithinSection(modFilePath,"recipes"));
        });

        ApplyAll();

        ApplyUnlocksToAllProgressComponents();
    }

    bool DragonWildsRecipeModLoader::WantsPhase(const EEngineLifecyclePhase& engineLifecyclePhase) const
    {
        // GameInstanceInit work waits for finalization, after every mod's assets pass.
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsRecipeModLoader::CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsRecipeModLoader::OnInitialize()
    {
        try
        {
            m_recipeClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, RecipeDataClassPath);
            if (!m_recipeClass)
            {
                throw std::runtime_error("Class RecipeData was not found");
            }

            m_itemDataClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, ItemDataClassPath);
            if (!m_itemDataClass)
            {
                throw std::runtime_error("Class ItemData was not found");
            }

            m_progressComponentClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, ProgressComponentClassPath);
            if (!m_progressComponentClass)
            {
                throw std::runtime_error("Class ProgressComponent was not found");
            }
        }
        catch (const std::exception& e)
        {
            PS::Log<LogLevel::Error>(STR("Unable to initialize {}, {}\n"), GetDisplayName(), PS::ToWideSafe(e.what()));
            return false;
        }

        return true;
    }

    void DragonWildsRecipeModLoader::OnDatatableSerialized(RC::Unreal::UDataTable* datatable)
    {
        if (datatable)
        {
            // Serialization can replace values in place without changing an
            // array's address/count. Never reuse pre-serialization membership.
            m_placementRevision.fetch_add(1,std::memory_order_release);
            // ApplyAll resolves all destinations before it opens a batch; it
            // will replay every authored placement itself after these loads.
            if(m_preparingPlacementTables.load(std::memory_order_acquire))return;
            PlaceForTable(datatable);
        }
    }

    void DragonWildsRecipeModLoader::QueueData(const nlohmann::json& data,
        const RC::StringType& modName,const std::string& source)
    {
        const auto operation=PS::StructuredDiagnosticB2::NewOperationId("recipe");
        m_nativeRecipeIndexReady=false;
        m_itemRoutes.Reset();
        if (!data.is_object())
        {
            const PS::StructuredDiagnosticB2::Provenance provenance{
                RC::to_string(modName),source,{},operation};
            const bool structured=PS::StructuredDiagnosticB3::Report("RS-REC-001","Error","Skipped",
                "RecipeLoader","Recipe definition root is invalid",
                "The recipe definition must be a JSON object; this document was skipped.",
                provenance,"Validation");
            if(!structured)PS::Log<LogLevel::Error>(STR("Recipe file for {} must be a JSON object.\n"), modName);
            return;
        }

        for (auto& [recipeKey, body] : data.items())
        {
            if (recipeKey.starts_with("$"))
            {
                continue;
            }
            if (recipeKey.starts_with("RSVendor_") || recipeKey.starts_with("RSMerchant_")) {
                const PS::StructuredDiagnosticB2::Provenance provenance{
                    RC::to_string(modName),source,recipeKey,operation};
                const bool structured=PS::StructuredDiagnosticB3::Report("RS-REC-002","Error","Skipped",
                    "RecipeLoader","Recipe identity is reserved",
                    "Generated vendor recipe identifiers cannot be authored directly in /recipes.",
                    provenance,"Validation");
                (void)structured;
                throw std::runtime_error("RSVendor_ recipe identities are reserved for generated /vendors offers");
            }

            auto keyWide = RC::to_generic_string(recipeKey);
            if (keyWide.empty() || !body.is_object())
            {
                const PS::StructuredDiagnosticB2::Provenance provenance{
                    RC::to_string(modName),source,recipeKey,operation};
                const bool structured=PS::StructuredDiagnosticB3::Report("RS-REC-002","Error","Skipped",
                    "RecipeLoader","Recipe entry has an invalid identity or body",
                    "A recipe entry requires a non-empty key and a JSON object body; the entry was skipped.",
                    provenance,"Validation");
                if(!structured)PS::Log<LogLevel::Error>(STR("Recipe '{}' must be a non-empty key with an object body. Skipping.\n"), keyWide);
                continue;
            }

            try
            {
                if (body.contains("VendorID") || body.contains("RuneSchemaVendors") || body.contains("VanillaVendors")) {
                    if(body.contains("Discovery"))throw std::runtime_error("Store offers cannot define recipe Discovery rules");
                    if(m_autoReloading)throw std::runtime_error("Store recipes require a restart; live reload was not applied");
                    auto offer=NpcCatalog::ParseStoreOffer(RC::to_string(modName),recipeKey,body);
                    for(const auto& existing:m_storeOffers)
                        if(existing.Mod==offer.Mod && existing.Id==offer.Id)
                            throw std::runtime_error("Duplicate store recipe: "+recipeKey);
                    auto placements=NpcCatalog::VanillaTargets(body);
                    if(!placements.empty()) {
                        for(auto& placement:placements)placement["Category"]=VendorOffers::Category(body);
                        nlohmann::json native={{"Properties",VendorOffers::Properties(body)},{"Unlock",true},{"AddTo",placements}};
                        const auto identity=RC::to_generic_string("RSMerchant_"+VendorOffers::Identity(offer.Mod,offer.Id));
                        m_recipeDefs.push_back({identity,RC::to_generic_string(offer.Mod),native,ParsePlacements(native)});
                        m_placementTargets.MarkDirty();
                    }
                    m_storeOffers.push_back(std::move(offer));
                    continue;
                }
                static constexpr std::array<std::string_view, 1> protectedIdentity{"InternalName"};
                if (const auto patch = JsonPatchDirective::Parse(body, protectedIdentity, "recipe"))
                {
                    m_pendingPatches.push_back({modName, patch->Reference, patch->Changes});
                    continue;
                }
            }
            catch (const std::exception& error)
            {
                if(body.contains("Discovery"))PS::RegistryEnrollment::Reject("recipe Discovery",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
                PS::Log<LogLevel::Error>(STR("Recipe patch '{}': {}. Skipping.\n"),
                    keyWide, PS::ToWideSafe(error.what()));
                continue;
            }

            try { WantsUnlock(body); }
            catch (const std::exception& error) {
                if(body.contains("Discovery"))PS::RegistryEnrollment::Reject("recipe Discovery",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
                PS::Log<LogLevel::Error>(STR("Recipe '{}': {}. Skipping.\n"), keyWide, PS::ToWideSafe(error.what()));
                continue;
            }
            RecipeDef def{ keyWide, modName, body, ParsePlacements(body) };

            // Indexed lookup of the same first match std::find_if returned.
            if (const auto existing = DefinitionIndex().First(modName, keyWide))
            {
                m_recipeDefs[*existing] = std::move(def);
            }
            else
            {
                m_recipeDefs.push_back(std::move(def));
            }
            m_placementTargets.MarkDirty();

            const auto identity=RecipeIdentity(modName,keyWide);
            m_propsApplied.erase(identity);
            m_invalidRecipes.erase(identity);
        }
    }

    void DragonWildsRecipeModLoader::ApplyPendingPatches()
    {
        size_t updated = 0, errors = 0;
        for (const auto& patch : m_pendingPatches)
        {
            auto key = patch.Reference;
            auto owner=RC::to_string(patch.ModName);
            if (const auto colon = key.find(':'); colon != std::string::npos) {
                owner=key.substr(0,colon);key=key.substr(colon+1);
            }
            const auto wideKey = RC::to_generic_string(key);
            const auto position = DefinitionIndex().First(RC::to_generic_string(owner), wideKey);
            const auto found = position ? m_recipeDefs.begin() + static_cast<std::ptrdiff_t>(*position) : m_recipeDefs.end();
            if (found == m_recipeDefs.end())
            {
                PS::Log<LogLevel::Error>(STR("{}: recipe $Patch target '{}' was not loaded; no recipe was created.\n"),
                    patch.ModName, RC::to_generic_string(patch.Reference));
                ++errors;
                continue;
            }
            JsonPatchDirective::Directive directive{patch.Reference, patch.Changes};
            auto patchedBody = found->Body;
            const auto stats = JsonPatchDirective::Apply(patchedBody, directive, true);
            try { WantsUnlock(patchedBody); }
            catch (const std::exception& error) {
                if(patchedBody.contains("Discovery"))PS::RegistryEnrollment::Reject("recipe Discovery",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
                PS::Log<LogLevel::Error>(STR("Recipe patch rejected: {}\n"), PS::ToWideSafe(error.what()));
                ++errors; continue;
            }
            found->Body = std::move(patchedBody);
            WarnPatchConflicts(m_patchConflicts, "recipes:" + key, patch.Changes, RC::to_string(patch.ModName));
            found->Placements = ParsePlacements(found->Body);
            m_placementTargets.MarkDirty();
            m_propsApplied.erase(RecipeIdentity(found->ModName,found->Key));
            ++updated;
            PS::Log<LogLevel::Verbose>( STR("{} patched recipe '{}' ({} fields, {} merged array rows, {} appended array rows).\n"),
                patch.ModName, found->Key, stats.FieldsOverwritten,
                stats.ArrayEntriesMerged, stats.ArrayEntriesAppended);
        }
        if (updated || errors) PS::RoutineLog("patches", STR("Recipes $Patch: {} updated, {} errors.\n"), updated, errors);
        m_pendingPatches.clear();
    }

    void DragonWildsRecipeModLoader::PrepareReferences()
    {
        if (!m_recipeClass || !m_progressComponentClass) return;
        const auto started=std::chrono::steady_clock::now();
        PS::NativeAssetLoadTiming::Batch loads;
        ApplyPendingPatches();
        ReferenceBatch batch;
        struct BatchScope {ReferenceBatch*& Active;ReferenceBatch* Before;~BatchScope(){Active=Before;}} scope{m_referenceBatch,m_referenceBatch};
        m_referenceBatch=&batch;
        RefreshNativeRecipeIndex();
        ScopedAsyncPrefetcher recipePrefetcher;
        constexpr std::size_t RecipePrefetchWindow = 192;
        std::size_t prefetchCursor = 0;
        const auto advanceRecipePrefetch = [&](std::size_t currentIndex) {
            if (!recipePrefetcher.Ready()) return;
            const std::size_t target = std::min(m_recipeDefs.size(), currentIndex + RecipePrefetchWindow);
            while (prefetchCursor < target) {
                const auto& nextKey = m_recipeDefs[prefetchCursor++].Key;
                if (nextKey.starts_with(TEXT("/"))) recipePrefetcher.Queue(nextKey);
            }
        };
        advanceRecipePrefetch(0);
        for (std::size_t defIndex = 0; defIndex < m_recipeDefs.size(); ++defIndex) {
            advanceRecipePrefetch(defIndex + 1);
            const auto& def = m_recipeDefs[defIndex];
            try { bool created = false;auto* resolved=ResolveOrCreate(def, created);
                if(!resolved&&m_hasCookedDefinitions)PS::RegistryEnrollment::Reject("cooked recipes","reference preparation did not resolve an enabled recipe",PS::RegistryEnrollment::IdentityKind::Recipe);}
            catch (const std::exception& error) {
                if(m_hasCookedDefinitions)PS::RegistryEnrollment::Reject("cooked recipes",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
                PS::Log<LogLevel::Error>(STR("Recipe reference '{}' unavailable: {}\n"), def.Key, PS::ToWideSafe(error.what()));
            }
        }
        const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
        if(elapsed>=1000){PS::Log<LogLevel::Normal>(STR("[PERF][RECIPES] Reference preparation for {} recipes took {} ms.\n"),m_recipeDefs.size(),elapsed);PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [summary] Timing (RecipesPrepare): recipes={}, live_hits={}, loads={}, prefetch_ctx={}, prefetched={}, elapsed={}ms.\n"),m_recipeDefs.size(),batch.LiveHits,batch.Loads,recipePrefetcher.Ready(),recipePrefetcher.Queued(),elapsed);}
        if(m_recipeDefs.size()>=1000)PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][RECIPES][REFERENCES] recipes={} snapshot_hits={} live_hits={} native_load_requests={} elapsed_ms={}; every required recipe still resolves and validates.\n"),m_recipeDefs.size(),batch.Hits,batch.LiveHits,batch.Loads,elapsed);
        PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][RECIPES][LOAD-COST] calls={} wrapper_ms={} native_ms={}; native includes engine loading and ProcessEvent callbacks.\n"),loads.Cost.Calls,loads.Cost.WrapperMs(),loads.Cost.NativeMs());
    }

    std::vector<RC::StringType> DragonWildsRecipeModLoader::CookedReferencePaths() const
    {
        std::vector<RC::StringType> paths;
        for(const auto& def:m_recipeDefs)if(def.Key.starts_with(TEXT("/")))paths.push_back(def.Key);
        // Finalization also loads exact ingredient/output items and placement
        // tables. Listed after every recipe so the bounded prefetch serves
        // recipes first; the consumers still load and validate each one.
        for(const auto& def:m_recipeDefs)LoaderBootCache::ForEachRecipeItemPath(def.Body,
            [&](const std::string& path){paths.push_back(RC::to_generic_string(path));});
        for(const auto& def:m_recipeDefs)for(const auto& placement:def.Placements)
            if(placement.DataTable.starts_with('/'))paths.push_back(RC::to_generic_string(placement.DataTable));
        return paths;
    }

    std::vector<PS::RecipeCatalog::Entry> DragonWildsRecipeModLoader::HelpyCatalogEntries() const
    {
        std::vector<PS::RecipeCatalog::Entry> entries;entries.reserve(m_recipeDefs.size());
        for(const auto& def:m_recipeDefs){
            const auto identity=RecipeIdentity(def.ModName,def.Key);auto* recipe=LiveRecipe(identity);
            const bool ready=recipe&&m_propsApplied.contains(identity)&&!m_invalidRecipes.contains(identity);
            const auto path=recipe?RC::to_string(recipe->GetPathName()):def.Key.starts_with(TEXT("/"))?RC::to_string(def.Key):std::string{};
            entries.push_back({path,RC::to_string(def.Key),RC::to_string(def.ModName),RC::to_string(def.ModName)+":"+RC::to_string(def.Key),"RuneSchema definition",ready});
        }
        return entries;
    }

    void DragonWildsRecipeModLoader::RefreshNativeRecipeIndex()
    {
        m_recipeNameCounts.Clear();m_nativeRecipesByName.clear();
        bool hasShortName=false;
        for(const auto& def:m_recipeDefs)
            if(!def.Key.starts_with(TEXT("/"))){m_recipeNameCounts.Add(def.Key);hasShortName=true;}
        if(hasShortName){
            TArray<UObject*> recipes;UECustom::UObjectGlobals::GetObjectsOfClass(m_recipeClass,recipes,true);
            for(auto* recipe:recipes)if(recipe && !recipe->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_BeginDestroyed|RF_FinishDestroyed)))
            {
                m_nativeRecipesByName.try_emplace(recipe->GetFName(),PS::WeakObjectHandle(recipe));
                if(m_referenceBatch)m_referenceBatch->Remember(recipe->GetPathName(),PS::WeakObjectHandle(recipe));
            }
        }
        m_nativeRecipeIndexReady=true;
    }

    UObject* DragonWildsRecipeModLoader::ResolveReference(
        const RC::StringType& requestingMod,const std::string& reference) const
    {
        if(reference.empty())return nullptr;
        const auto wide=RC::to_generic_string(reference);
        if(wide.starts_with(TEXT("/"))) {
            auto* object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                nullptr,nullptr,wide.c_str(),false);
            if(!object) {
                UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(wide)};
                object=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
            }
            return object && m_recipeClass && object->IsA(m_recipeClass)?object:nullptr;
        }
        auto owner=requestingMod;
        auto key=wide;
        const auto separator=wide.find(TEXT(':'));
        const bool qualified=separator!=RC::StringType::npos;
        if(separator!=RC::StringType::npos) {
            owner=wide.substr(0,separator);key=wide.substr(separator+1);
        }
        // Same rules as a scan of every definition: an owned match must be
        // unique; an unqualified key falls back to a key unique across owners.
        const auto& index=DefinitionIndex();
        auto match=index.Owned(owner,key);
        if(match.Ambiguous)return nullptr;
        if(!match.Index && !qualified)match=index.AnyOwner(key);
        if(!match.Index)return nullptr;
        const auto& def=m_recipeDefs[*match.Index];
        return LiveRecipe(RecipeIdentity(def.ModName,def.Key));
    }

    void DragonWildsRecipeModLoader::ApplyDiscovery()
    {
        if(m_discoveryAttempted)return;
        m_discoveryAttempted=true;
        std::vector<NativeRecipeDiscovery::Request> requests;
        try{
            for(const auto& def:m_recipeDefs){
                const auto rule=PS::RecipeDiscovery::Parse(def.Body);
                if(!rule)continue;
                const auto identity=RecipeIdentity(def.ModName,def.Key);
                if(m_invalidRecipes.contains(identity))throw std::runtime_error("A recipe with Discovery failed property validation");
                auto* recipe=LiveRecipe(identity);
                if(!recipe)throw std::runtime_error("A recipe with Discovery could not be resolved");
                requests.push_back({recipe,*rule});
            }
            if(requests.empty())return;
            const auto result=NativeRecipeDiscovery::Apply(requests,m_progressComponentClass,m_discoveryOwnedRows);
            PS::Log<LogLevel::Normal>(STR("[RECIPES][DISCOVERY][READY] {} native progression rules installed; {} old recipe links replaced. Learned progress was not changed.\n"),result.Added,result.Detached);
        }catch(const std::exception& error){
            PS::RegistryEnrollment::Reject("recipe Discovery",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
            // Do not grant/place a partially configured new recipe. Existing
            // cooked progression remains unchanged if transaction preparation failed.
            for(const auto& def:m_recipeDefs)if(def.Body.contains("Discovery")&&def.Body.at("Discovery").is_object()){
                const auto identity=RecipeIdentity(def.ModName,def.Key);
                m_invalidRecipes.insert(identity);m_unlock.erase(identity);
            }
            PS::Log<LogLevel::Error>(STR("[RECIPES][DISCOVERY][REJECTED] No new discovery policy was accepted: {}. Restart after correction; automatic character cleanup is deferred.\n"),PS::ToWideSafe(error.what()));
        }
    }

    void DragonWildsRecipeModLoader::GenerateQuestCancellations()
    {
        auto* assets=DragonWildsAssetModLoader::AuthoringInstance;
        if(!assets)return;
        std::map<std::string,QuestCancellations::Plan> plans;
        for(const auto& def:m_recipeDefs)try {
            const auto placements=QuestCancellations::BoardPlacements(def.Body);
            if(placements.empty())continue;
            const auto& properties=def.Body.contains("Properties")?def.Body.at("Properties"):def.Body;
            if(!properties.contains("ItemsCreated") || !properties.at("ItemsCreated").is_array())continue;
            const auto outputs=RouteRecipeItemReferences("ItemsCreated",properties.at("ItemsCreated"));
            for(const auto& output:outputs) {
                if(!output.is_object() || !output.contains("ItemData") || !output.at("ItemData").is_string())continue;
                auto* source=ActorHelper::ResolveObject(RC::to_generic_string(output.at("ItemData").get<std::string>()));
                if(!source)continue;
                const auto path=RC::to_string(source->GetPathName());
                const auto parent=QuestScrolls::Find(path);
                if(!parent || parent->Action!="Accept" || m_generatedQuestCancellations.contains(parent->QuestKey))continue;
                std::string title=parent->QuestKey;
                const auto catalog=PS::QuestPresentationCatalog::Read({{"Key",parent->QuestKey},{"Limit",1}});
                if(!catalog.at("Quests").empty())title=catalog.at("Quests").at(0).at("Title").get<std::string>();
                if(const auto plan=QuestCancellations::Build(*parent,path,title,placements))plans.try_emplace(parent->QuestKey,*plan);
            }
        }catch(const std::exception& error) {
            PS::Log<LogLevel::Error>(STR("Quest cancellation for recipe '{}' could not be generated: {}\n"),def.Key,PS::ToWideSafe(error.what()));
        }
        for(const auto& [quest,plan]:plans)try {
            assets->EnsureQuestCancellationScroll(plan.Path,plan.Asset);
            QueueData(nlohmann::json{{plan.RecipeKey,plan.Recipe}},RC::to_generic_string(QuestCancellations::Owner));
            m_generatedQuestCancellations.insert(quest);
        }catch(const std::exception& error) {
            PS::Log<LogLevel::Error>(STR("Quest cancellation '{}' unavailable: {}\n"),RC::to_generic_string(quest),PS::ToWideSafe(error.what()));
        }
        if(!plans.empty())PS::Log<LogLevel::Normal>(STR("[QUEST-CANCELLATIONS] {} quest cancellation scroll(s) registered in '{}'.\n"),m_generatedQuestCancellations.size(),RC::to_generic_string(QuestCancellations::Category));
    }

    void DragonWildsRecipeModLoader::ApplyAll()
    {
        if (m_recipeDefs.empty())
        {
            return;
        }

        const auto& recipeDiagnostics = PS::PSConfig::Get()->GetSettings().diagnostics;
        const auto warningThreshold = std::clamp(
            recipeDiagnostics.largeRecipeWarningThreshold, 1, 10000000);
        if (recipeDiagnostics.largeRecipeWorkloadWarning
            && !m_largeRecipeWorkloadWarned
            && m_recipeDefs.size() > static_cast<std::size_t>(warningThreshold))
        {
            m_largeRecipeWorkloadWarned = true;
            PS::Log<LogLevel::Warning>(STR(
                "[RECIPES][LARGE-WORKLOAD] {} RuneSchema recipe definitions were discovered (warning threshold: {}). Loading will continue normally without limits.\n"),
                m_recipeDefs.size(), warningThreshold);
        }

        // Exact object paths resolve directly. Legacy PersistenceIDs lazily
        // build one complete index per batch, including an empty/failed result.

        const auto workStarted=std::chrono::steady_clock::now();
        m_recipes.reserve(m_recipeDefs.size());
        m_propsApplied.reserve(m_recipeDefs.size());
        m_unlock.reserve(m_recipeDefs.size());
        // One synchronous pass: shared ingredients and other repeated object
        // references resolve once. Neither cache outlives this function.
        PS::RecipeDefinitionIndex::PassCache<std::string> itemReferences;
        struct ItemReferenceScope {PS::RecipeDefinitionIndex::PassCache<std::string>*& Active;PS::RecipeDefinitionIndex::PassCache<std::string>* Before;~ItemReferenceScope(){Active=Before;}} itemReferenceScope{m_itemReferenceCache,m_itemReferenceCache};
        m_itemReferenceCache=&itemReferences;
        PropertyHelper::ReferenceCacheScope objectReferences;
        LoadResult result{};
        constexpr size_t detailLimit = 12;
        size_t detailLines = 0;
        size_t omittedDetails = 0;

        std::vector<RC::StringType> identities;
        identities.reserve(m_recipeDefs.size());
        for (const auto& def : m_recipeDefs) identities.push_back(RecipeIdentity(def.ModName, def.Key));

        for (size_t defIndex = 0; defIndex < m_recipeDefs.size(); ++defIndex)
        {
            auto& def = m_recipeDefs[defIndex];
            const auto& identity = identities[defIndex];
            // Controls future automatic grants only; never revoke learned/save progress.
            if (WantsUnlock(def.Body)) m_unlock.insert(identity);
            else m_unlock.erase(identity);
            if (m_propsApplied.find(identity) != m_propsApplied.end())
            {
                continue;
            }

            bool created = false;
            auto* recipe = ResolveOrCreate(def, created);
            if (!recipe)
            {
                m_propsApplied.insert(identity);
                result.ErrorCount++;
                continue;
            }

            const auto errorsBefore=result.ErrorCount;
            ApplyProperties(recipe, def.Body, result);
            m_propsApplied.insert(identity);
            if(result.ErrorCount!=errorsBefore) {
                m_invalidRecipes.insert(identity);
                m_unlock.erase(identity);
                PS::Log<LogLevel::Error>(STR(
                    "Recipe '{}' was not placed or unlocked because one or more properties failed validation.\n"),
                    def.Key);
                continue;
            }
            m_invalidRecipes.erase(identity);

            if(m_ownedRuntimeRecipeSet.contains(recipe)) {
                const auto persistence=RecipePersistenceId(def.ModName,def.Key,def.Body);
                auto* id=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(
                    recipe->GetClassPrivate(),TEXT("PersistenceID")));
                auto* name=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(
                    recipe->GetClassPrivate(),TEXT("InternalName")));
                const auto readOwn=[](FStrProperty* p, UObject* o)->std::string{ if(!p)return {}; const auto* f=p->ContainerPtrToValuePtr<FString>(o); const auto& c=f->GetCharArray(); return (c.Num()>1&&c.GetData())?RC::to_string(RC::StringType(c.GetData(),static_cast<size_t>(c.Num()-1))):std::string{}; };
                const auto actualId=readOwn(id,recipe);
                const auto actualName=readOwn(name,recipe);
                if(actualId!=persistence||actualName.empty()) {
                    m_invalidRecipes.insert(identity);m_unlock.erase(identity);
                    ++result.ErrorCount;
                    PS::Log<LogLevel::Error>(STR("Recipe '{}' ownership identity did not verify; placement and unlock were refused.\n"),def.Key);
                    continue;
                }
            }

            if (created)
            {
                result.Created++;
                if (detailLines < detailLimit) {
                    PS::Log<LogLevel::Verbose>(STR("Created Recipe '{}'.\n"), def.Key);
                    ++detailLines;
                } else ++omittedDetails;
            }
            else
            {
                result.Edited++;
                if (detailLines < detailLimit) {
                    PS::Log<LogLevel::Verbose>(STR("Modified Recipe '{}'.\n"), def.Key);
                    ++detailLines;
                } else ++omittedDetails;
            }
        }

        const auto propertiesFinished=std::chrono::steady_clock::now();
        ApplyDiscovery();
        const auto discoveryFinished=std::chrono::steady_clock::now();
        RegisterHooks();

        const auto tableKey=[](const Placement& placement){return (placement.DataTable.empty()?"name:":"path:")+PlacementTableLabel(placement);};
        std::unordered_map<std::string,size_t> tableIndices;
        std::vector<PS::WeakObjectHandle> tableHandles;
        std::vector<std::vector<size_t>> placementTableIdx(m_recipeDefs.size());
        {
            struct TablePreparationScope {std::atomic<bool>& Flag;bool Before;~TablePreparationScope(){Flag.store(Before,std::memory_order_release);}} tableScope{m_preparingPlacementTables,m_preparingPlacementTables.exchange(true,std::memory_order_acq_rel)};
            for(size_t defIndex=0;defIndex<m_recipeDefs.size();++defIndex){
                const auto& def=m_recipeDefs[defIndex];
                const auto& identity=identities[defIndex];
                if(m_invalidRecipes.contains(identity)||!m_recipes.contains(identity))continue;
                auto& idxList=placementTableIdx[defIndex];
                idxList.reserve(def.Placements.size());
                for(const auto& placement:def.Placements){
                    const auto key=tableKey(placement);
                    auto it=tableIndices.find(key);
                    if(it==tableIndices.end()){
                        const size_t slot=tableHandles.size();
                        try{tableHandles.emplace_back(ResolvePlacementTable(placement));}
                        catch(const std::exception& error){tableHandles.emplace_back();PS::Log<LogLevel::Error>(STR("Recipe destination '{}' is unavailable: {}.\n"),RC::to_generic_string(key),PS::ToWideSafe(error.what()));}
                        it=tableIndices.emplace(key,slot).first;
                    }
                    idxList.push_back(it->second);
                }
            }
        }
        const auto tablesFinished=std::chrono::steady_clock::now();
        PlacementContext batch;batch.Owner=this;batch.Before=s_placementContext;
        batch.Revision=m_placementRevision.load(std::memory_order_acquire);
        struct PlacementScope {PlacementContext*& Active;PlacementContext* Before;~PlacementScope(){Active=Before;}} placementScope{s_placementContext,s_placementContext};
        s_placementContext=&batch;
        int placed = 0;
        for (size_t defIndex = 0; defIndex < m_recipeDefs.size(); ++defIndex)
        {
            auto& def = m_recipeDefs[defIndex];
            const auto& identity = identities[defIndex];
            if(m_invalidRecipes.contains(identity))continue;
            auto it = m_recipes.find(identity);
            if (it == m_recipes.end() || !it->second)
            {
                continue;
            }
            const auto& idxList = placementTableIdx[defIndex];
            for (size_t pIndex = 0; pIndex < def.Placements.size(); ++pIndex)
            {
                auto& placement = def.Placements[pIndex];
                auto* datatable = (pIndex < idxList.size()) ? static_cast<UDataTable*>(tableHandles[idxList[pIndex]].Get()) : nullptr;
                if(datatable&&datatable->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed|RF_FinishDestroyed|RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization)))datatable=nullptr;
                if (!datatable)
                {
                    if(!placement.Array.empty())batch.Failed=true;
                    ++result.ErrorCount;
                    continue;
                }
                bool verified = false;
                if (Place(it->second, placement, datatable, &verified))
                {
                    ++placed;
                    if (detailLines < detailLimit) {
                        PS::Log<LogLevel::Verbose>(STR("Placed Recipe '{}' into {}.{}.\n"),
                            it->second->GetName(), RC::to_generic_string(PlacementTableLabel(placement)), placement.Row);
                        ++detailLines;
                    } else ++omittedDetails;
                }
                if (!verified) ++result.ErrorCount;
            }
        }

        try {
            CurrentPlacementContext(); // Drop serialized row addresses before touching a ledger.
            const auto validateRevision=[&]{
                if(batch.Failed)throw std::runtime_error("A processing placement failed; no partial batch was certified");
                if(m_placementRevision.load(std::memory_order_acquire)!=batch.Revision||batch.Interrupted)
                    throw std::runtime_error("DataTable serialization interrupted the processing batch; no stale row memory was certified");
            };
            validateRevision();
            batch.Processing.VerifyAll([&](void* key){validateRevision();return ProcessingStorage(key);},[&](void* key,std::size_t index){validateRevision();return ProcessingEntry(key,index);});
        }catch(const std::exception& error){
            ++result.ErrorCount;
            // Never certify a partial processing batch for grants or cleanup.
            // Existing learned/save progress is not revoked.
            for(size_t defIndex=0;defIndex<m_recipeDefs.size();++defIndex)if(std::any_of(m_recipeDefs[defIndex].Placements.begin(),m_recipeDefs[defIndex].Placements.end(),[](const auto& value){return !value.Array.empty();})){
                const auto& identity=identities[defIndex];m_invalidRecipes.insert(identity);m_unlock.erase(identity);
            }
            PS::RegistryEnrollment::Reject("processing recipe placements",error.what(),PS::RegistryEnrollment::IdentityKind::Recipe);
            PS::Log<LogLevel::Error>(STR("[RECIPES][PROCESSING-BATCH][REJECTED] Full ordered native array readback failed: {}. Automatic cleanup is deferred.\n"),PS::ToWideSafe(error.what()));
        }
        const auto placementsFinished=std::chrono::steady_clock::now();
        const auto totalMs=std::chrono::duration_cast<std::chrono::milliseconds>(placementsFinished-workStarted).count();
        if(m_recipeDefs.size()>=100||totalMs>=250)PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][RECIPES][REGISTRATION] recipes={} total_ms={} item_reference_lookups={} item_reference_hits={} object_reference_lookups={} object_reference_hits={}.\n"),
            m_recipeDefs.size(),totalMs,itemReferences.Hits+itemReferences.Misses,itemReferences.Hits,objectReferences.Lookups(),objectReferences.Hits());
        if(m_recipeDefs.size()>=100||totalMs>=250)PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][RECIPES][PHASES] properties_ms={} discovery_ms={} placements_ms={} category_collection_reads={} category_index_builds={} table_resolution_ms={}.\n"),
            std::chrono::duration_cast<std::chrono::milliseconds>(propertiesFinished-workStarted).count(),
            std::chrono::duration_cast<std::chrono::milliseconds>(discoveryFinished-propertiesFinished).count(),
            std::chrono::duration_cast<std::chrono::milliseconds>(placementsFinished-discoveryFinished).count(),
            batch.Category.Scanned,batch.Category.Rebuilds,
            std::chrono::duration_cast<std::chrono::milliseconds>(tablesFinished-discoveryFinished).count());
        if(m_recipeDefs.size()>=100||totalMs>=250)PS::Log<LogLevel::Normal>(STR("[PERF][RECIPES][PLACEMENTS] crafting_calls={} crafting_ms={} processing_calls={} processing_ms={} processing_appends={} processing_snapshot_reads={} processing_verification_reads={} target_tables={}.\n"),
            batch.Costs.CraftingCalls,batch.Costs.CraftingNs/1000000,
            batch.Costs.ProcessingCalls,batch.Costs.ProcessingNs/1000000,
            batch.Processing.Appends,batch.Processing.SnapshotReads,batch.Processing.VerificationReads,tableHandles.size());
        if (result.Created || result.Edited || placed || result.ErrorCount)
            PS::LoaderSummary("recipes", result.Created + result.Edited,
                result.Created, result.Edited, placed, result.ErrorCount);
        if(m_hasCookedDefinitions&&result.ErrorCount)
            PS::RegistryEnrollment::Reject("cooked recipes","recipe finalization had unresolved entries",PS::RegistryEnrollment::IdentityKind::Recipe);
        if (omittedDetails)
            PS::Log<LogLevel::Verbose>(STR("Recipes: {} additional successful operation detail(s) omitted.\n"), omittedDetails);
    }

    std::string DragonWildsRecipeModLoader::PlacementTableLabel(const Placement& placement)
    {
        return placement.DataTable.empty() ? placement.Table : placement.DataTable;
    }

    UDataTable* DragonWildsRecipeModLoader::ResolvePlacementTable(const Placement& placement)
    {
        if (placement.DataTable.empty())
        {
            return TryGetDatatableByName(placement.Table);
        }

        const auto path = RC::to_generic_string(placement.DataTable);
        auto* object = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, path.c_str(), false);
        if (!object)
        {
            auto soft = UECustom::TSoftObjectPtr<UObject>(UECustom::FSoftObjectPath(path));
            object = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
        }

        static auto* dataTableClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, TEXT("/Script/Engine.DataTable"), false);
        if (!object || !dataTableClass || !object->IsA(dataTableClass))
        {
            PS::Log<LogLevel::Error>(STR("Recipe placement DataTable '{}' did not resolve to a DataTable. Skipping target.\n"), path);
            return nullptr;
        }
        return static_cast<UDataTable*>(object);
    }

    void DragonWildsRecipeModLoader::PlaceForTable(RC::Unreal::UDataTable* datatable)
    {
        // Called for every DataTable the game serializes, during loading and
        // level streaming. Most are not recipe destinations: reject them with
        // one lookup instead of walking every recipe's placements.
        if (m_placementTargets.Dirty())
            m_placementTargets.Rebuild([&](auto add) {
                for (const auto& def : m_recipeDefs)
                    for (const auto& placement : def.Placements) add(placement.Table, placement.DataTable);
            });
        if (m_placementTargets.Empty()) return;
        auto tableName = RC::to_string(datatable->GetName());
        std::string tablePath;
        if (m_placementTargets.HasPathTargets()) tablePath = RC::to_string(datatable->GetPathName());
        if (!m_placementTargets.TargetsName(tableName) && !m_placementTargets.TargetsPath(tablePath)) return;
        const auto matches = [&](const Placement& placement) {
            return placement.DataTable.empty() ? placement.Table == tableName : placement.DataTable == tablePath;
        };

        int placed = 0;
        for (auto& def : m_recipeDefs)
        {
            if (!std::ranges::any_of(def.Placements, matches)) continue;
            const auto identity=RecipeIdentity(def.ModName,def.Key);
            if(m_invalidRecipes.contains(identity))continue;
            auto it = m_recipes.find(identity);
            if (it == m_recipes.end() || !it->second)
            {
                continue;
            }

            for (auto& placement : def.Placements)
            {
                bool verified = false;
                if (matches(placement) && Place(it->second, placement, datatable, &verified))
                {
                    placed++;
                }
            }
        }

        if (placed > 0)
        {
            PS::Log<LogLevel::Normal>(STR("{}: {} recipe(s) placed.\n"), datatable->GetName(), placed);
        }
    }

    UObject* DragonWildsRecipeModLoader::ResolveOrCreate(const RecipeDef& def, bool& outCreated)
    {
        outCreated = false;

        const auto identity=RecipeIdentity(def.ModName,def.Key);
        auto cached = m_recipes.find(identity);
        if (cached != m_recipes.end())
        {
            return cached->second;
        }

        if (def.Key.starts_with(TEXT("/")))
        {
            const auto load=[&] {
                auto soft = UECustom::TSoftObjectPtr<UObject>(UECustom::FSoftObjectPath(def.Key));
                return UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
            };
            const auto valid=[&](UObject* recipe) {
                return recipe&&recipe->IsA(m_recipeClass)&&!recipe->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed
                    |RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization));
            };
            UObject* recipe=nullptr;
            if(m_referenceBatch)recipe=m_referenceBatch->Resolve(def.Key,[&]{return UECustom::UObjectGlobals::StaticFindObject(nullptr,nullptr,def.Key.c_str(),false);},load,valid,[](UObject* object){return PS::WeakObjectHandle(object);});
            else {
                recipe=UECustom::UObjectGlobals::StaticFindObject(nullptr,nullptr,def.Key.c_str(),false);
                if(!recipe||!valid(recipe))recipe=load();
            }
            if (!recipe||!valid(recipe))
            {
                PS::Log<LogLevel::Error>(STR("Recipe '{}' was not found or did not resolve to a ready RecipeData.\n"), def.Key);
                return nullptr;
            }

            recipe->SetRootSet();
            m_recipes.emplace(identity, recipe);

            if (WantsUnlock(def.Body))
            {
                m_unlock.insert(identity);
            }
            return recipe;
        }

        if(!m_nativeRecipeIndexReady)RefreshNativeRecipeIndex();
        const auto duplicateKey=m_recipeNameCounts.Ambiguous(def.Key);
        const FName recipeName(def.Key,FNAME_Add);
        const auto native=m_nativeRecipesByName.find(recipeName);
        if(!duplicateKey && native!=m_nativeRecipesByName.end())
        {
            auto* candidate=native->second.Get();
            if (candidate && candidate->GetFName() == recipeName
                && !candidate->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject)))
            {
                candidate->SetRootSet();
                m_recipes.emplace(identity, candidate);

                if (WantsUnlock(def.Body))
                {
                    m_unlock.insert(identity);
                }
                return candidate;
            }
        }

        const auto runtimePath=RuntimeRecipePath(def.ModName,def.Key);
        const auto dot=runtimePath.rfind(TEXT('.'));
        if(dot==RC::StringType::npos)
            throw std::runtime_error("Failed to form runtime recipe path");
        const auto packagePath=runtimePath.substr(0,dot);
        const auto objectName=runtimePath.substr(dot+1);
        auto* package=EnsureRuntimePackage(packagePath);
        if(auto* existing=UECustom::UObjectGlobals::StaticFindObject<UObject*>(
            nullptr,nullptr,runtimePath.c_str(),false))
        {
            if(!existing->IsA(m_recipeClass))
                throw std::runtime_error("Runtime recipe path is occupied by an incompatible object");
            existing->SetRootSet();
            m_recipes.emplace(identity,existing);
            return existing;
        }

        FStaticConstructObjectParameters params(m_recipeClass,package);
        params.Name=FName(objectName,FNAME_Add);
        params.SetFlags=static_cast<EObjectFlags>(
            RF_Public|RF_Standalone|RF_Transactional);

        auto* recipe=UObjectGlobals::StaticConstructObject<UObject*>(params);
        if(!recipe)
        {
            PS::Log<LogLevel::Error>(STR("Failed to construct Recipe '{}'.\n"), def.Key);
            return nullptr;
        }

        recipe->SetRootSet();
        m_ownedRuntimeRecipes.push_back(recipe);m_ownedRuntimeRecipeSet.insert(recipe);

        if (auto* property = PropertyHelper::GetPropertyByName(m_recipeClass, TEXT("InternalName")))
            PropertyHelper::CopyJsonValueToContainer(reinterpret_cast<uint8*>(recipe), property,
                nlohmann::json(RC::to_string(def.Key)));
        if (auto* property = PropertyHelper::GetPropertyByName(m_recipeClass, TEXT("PersistenceID")))
            PropertyHelper::CopyJsonValueToContainer(reinterpret_cast<uint8*>(recipe), property,
                nlohmann::json(RecipePersistenceId(def.ModName,def.Key,def.Body)));

        if (WantsUnlock(def.Body))
        {
            m_unlock.insert(identity);
        }

        m_recipes.emplace(identity, recipe);
        outCreated = true;
        return recipe;
    }

    void DragonWildsRecipeModLoader::ApplyProperties(UObject* recipe, const nlohmann::json& body, LoadResult& result)
    {
        const nlohmann::json* properties = &body;
        if (body.contains("Properties") && body.at("Properties").is_object())
        {
            properties = &body.at("Properties");
        }

        auto* recipeClass = recipe->GetClassPrivate();
        for (auto& [propertyName, propertyValue] : properties->items())
        {
            if (propertyName == "AddTo" || propertyName == "Properties" || propertyName == "Unlock" || propertyName == "Discovery")
            {
                continue;
            }

            auto propertyNameWide = RC::to_generic_string(propertyName);
            auto* property = PropertyHelper::GetPropertyByName(recipeClass, propertyNameWide);
            if (!property)
            {
                PS::Log<LogLevel::Warning>(STR("Property '{}' not found on Recipe '{}'.\n"),
                    propertyNameWide, recipe->GetName());
                result.ErrorCount++;
                continue;
            }

            try
            {
                const auto routed=RouteRecipeItemReferences(
                    propertyName,propertyValue);
                PropertyHelper::CopyJsonValueToContainer(
                    reinterpret_cast<uint8*>(recipe), property, routed);
                VerifyRecipeItemAmounts(recipe,propertyName,routed);
            }
            catch (const std::exception& e)
            {
                PS::Log<LogLevel::Error>(STR("Failed writing '{}' on Recipe '{}': {}\n"),
                    propertyNameWide, recipe->GetName(), PS::ToWideSafe(e.what()));
                result.ErrorCount++;
            }
        }
    }

    std::vector<DragonWildsRecipeModLoader::Placement> DragonWildsRecipeModLoader::ParsePlacements(const nlohmann::json& body)
    {
        std::vector<Placement> placements;

        if (!body.contains("AddTo") || !body.at("AddTo").is_array())
        {
            return placements;
        }

        auto readString = [](const nlohmann::json& object, const char* key) -> RC::StringType {
            if (object.contains(key) && object.at(key).is_string())
            {
                return RC::to_generic_string(object.at(key).get<std::string>());
            }
            return {};
        };

        for (auto& target : body.at("AddTo"))
        {
            if (!target.is_object())
            {
                continue;
            }

            Placement placement{};
            placement.Table = target.contains("Table") && target.at("Table").is_string()
                ? target.at("Table").get<std::string>() : std::string{};
            placement.DataTable = target.contains("DataTable") && target.at("DataTable").is_string()
                ? target.at("DataTable").get<std::string>() : std::string{};
            placement.Row = readString(target, "Row");
            placement.Category = readString(target, "Category");
            placement.Array = readString(target, "Array");
            placement.Replaces = readString(target, "Replaces");

            const bool hasOneTableTarget = placement.Table.empty() != placement.DataTable.empty();
            const bool validDataTablePath = placement.DataTable.empty()
                || (placement.DataTable.starts_with('/') && placement.DataTable.find('.') != std::string::npos);
            const bool hasOneLayout = placement.Category.empty() != placement.Array.empty();
            if (hasOneTableTarget && validDataTablePath && !placement.Row.empty()
                && hasOneLayout)
            {
                placements.push_back(std::move(placement));
            }
        }

        return placements;
    }

    bool DragonWildsRecipeModLoader::Place(UObject* recipe,
        const Placement& placement, RC::Unreal::UDataTable* datatable,
        bool* verified)
    {
        auto* batch=CurrentPlacementContext();const bool timed=batch!=nullptr;
        std::uint64_t untimed=0;
        auto& elapsed=batch?(placement.Array.empty()?batch->Costs.CraftingNs:batch->Costs.ProcessingNs):untimed;
        if(timed)++(placement.Array.empty()?batch->Costs.CraftingCalls:batch->Costs.ProcessingCalls);
        struct PlacementTimer {
            std::uint64_t& Elapsed;bool Enabled;std::chrono::steady_clock::time_point Started;
            ~PlacementTimer(){if(Enabled)Elapsed+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-Started).count();}
        } timer{elapsed,timed,timed?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{}};
        if (verified) *verified = false;
        const auto reportFailure = [&](const std::string& reason) {
            if(batch&&!placement.Array.empty())batch->Failed=true;
            const auto key = RC::to_string(recipe->GetPathName()) + "\n"
                + PlacementTableLabel(placement) + "\n" + RC::to_string(placement.Row)
                + "\n" + RC::to_string(placement.Category) + "\n"
                + RC::to_string(placement.Array) + "\n" + reason;
            if (m_reportedPlacementFailures.insert(key).second)
                PS::Log<LogLevel::Error>(STR("Failed placing Recipe '{}' into {}.{}: {}.\n"),
                    recipe->GetName(), RC::to_generic_string(PlacementTableLabel(placement)),
                    placement.Row, PS::ToWideSafe(reason.c_str()));
        };
        // Processing stations retain the RecipeData reference while work is
        // queued. Authored recipes use a deterministic rooted package, and a
        // runtime-clone output is admitted only after the item registry owns a
        // stable PersistenceID for it. Any unsafe placement is isolated here.
        if(!placement.Array.empty()) {
            const auto clone=InspectRuntimeCloneOutputs(recipe,m_itemRoutes,[this]{RefreshItemRoutes();});
            if(clone.Found&&(!clone.Safe||recipe->GetPathName().starts_with(TEXT("/Engine/Transient")))) {
                reportFailure(clone.Safe
                    ? "processing recipe still has a transient identity"
                    : clone.Reason);
                return false;
            }
        }
        auto rowStruct = datatable->GetRowStruct();
        uint8* row = nullptr;
        if (batch) {
            auto& tableRows = batch->ResolvedRows[datatable];
            auto [it, inserted] = tableRows.try_emplace(placement.Row, nullptr);
            if (inserted) it->second = datatable->FindRowUnchecked(FName(placement.Row, FNAME_Add));
            row = it->second;
        } else {
            row = datatable->FindRowUnchecked(FName(placement.Row, FNAME_Add));
        }
        if (!rowStruct || !row)
        {
            reportFailure("target has no live row");
            return false;
        }

        try
        {
            if (!placement.Category.empty())
            {
                const auto changed = PlaceInCategory(
                    recipe, rowStruct.Get(), row, placement.Category);
                if (verified) *verified = true;
                return changed;
            }
            const auto changed = PlaceInArray(
                recipe, rowStruct.Get(), row, placement.Array,
                placement.Replaces);
            if (verified) *verified = true;
            return changed;
        }
        catch (const std::exception& e)
        {
            reportFailure(e.what());
            return false;
        }
    }

    bool DragonWildsRecipeModLoader::PlaceInCategory(UObject* recipe, UScriptStruct* rowStruct, uint8* row, const RC::StringType& categoryLabel)
    {
        auto* batch=CurrentPlacementContext();
        FArrayProperty* labeledProp = nullptr;
        FStructProperty* categoryProp = nullptr;
        FTextProperty* labelProp = nullptr;
        FArrayProperty* collectionProp = nullptr;
        int32 categorySize = 0;
        int32 collectionElementSize = 0;
        if (batch) {
            if (const auto foundLayout = batch->RowLayouts.find(rowStruct); foundLayout != batch->RowLayouts.end()) {
                labeledProp = static_cast<FArrayProperty*>(foundLayout->second.LabeledProp);
                categoryProp = static_cast<FStructProperty*>(foundLayout->second.CategoryProp);
                labelProp = static_cast<FTextProperty*>(foundLayout->second.LabelProp);
                collectionProp = static_cast<FArrayProperty*>(foundLayout->second.CollectionProp);
                categorySize = foundLayout->second.CategorySize;
                collectionElementSize = foundLayout->second.CollectionElemSize;
            }
        }
        if (!labeledProp) {
            labeledProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(rowStruct, TEXT("LabeledRecipes")));
            if (!labeledProp)
                throw std::runtime_error("target row does not expose LabeledRecipes; use Array for a processing-station recipe array");
            categoryProp = CastField<FStructProperty>(labeledProp->GetInner());
            if (!categoryProp || !categoryProp->GetStruct())
                throw std::runtime_error("LabeledRecipes does not contain the native category structure");
            labelProp = CastField<FTextProperty>(PropertyHelper::GetPropertyByName(categoryProp->GetStruct().Get(), TEXT("Label")));
            collectionProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(categoryProp->GetStruct().Get(), TEXT("Collection")));
            if (!labelProp || !collectionProp || !CastField<FSoftObjectProperty>(collectionProp->GetInner()))
                throw std::runtime_error("LabeledRecipes does not expose the native Label/Collection soft-recipe layout");
            collectionElementSize = collectionProp->GetInner()->GetElementSize();
            if (collectionElementSize != static_cast<int32>(sizeof(UECustom::FSoftObjectPtr)))
                throw std::runtime_error("LabeledRecipes element size does not match FSoftObjectPtr; placement refused");
            categorySize = categoryProp->GetElementSize();
            if (labeledProp->GetArrayDim() != 1 || categoryProp->GetArrayDim() != 1 || categorySize <= 0)
                throw std::runtime_error("Vendor category: invalid LabeledRecipes array layout");
            for (auto* field : {static_cast<FProperty*>(labelProp), static_cast<FProperty*>(collectionProp)})
                if (field->GetArrayDim() != 1 || field->GetOffset_Internal() < 0
                    || field->GetElementSize() <= 0 || field->GetOffset_Internal() > categorySize
                    || field->GetElementSize() > categorySize - field->GetOffset_Internal())
                    throw std::runtime_error("Vendor category: label/collection is outside its reflected struct");
            if (batch) {
                batch->RowLayouts.emplace(rowStruct, CategoryRowLayout{
                    labeledProp, categoryProp, labelProp, collectionProp, categorySize, collectionElementSize});
            }
        }

        auto* labeledArray = labeledProp->ContainerPtrToValuePtr<FScriptArray>(row);
        if (labeledArray->Num() < 0 || (labeledArray->Num() && !labeledArray->GetData()))
            throw std::runtime_error("Vendor category: invalid LabeledRecipes array layout");

        const auto categoryLabelUtf8 = RC::to_string(categoryLabel);
        int32 categoryIndex = -1;
        bool labelAlreadyVerified = false;
        if (batch && labeledArray->GetData())
        {
            auto& rowCache = batch->RowCategories[row];
            if (rowCache.Data != labeledArray->GetData() || rowCache.Num != labeledArray->Num())
            {
                rowCache.Data = labeledArray->GetData();
                rowCache.Num = labeledArray->Num();
                rowCache.Labels.clear();
                rowCache.Labels.reserve(static_cast<std::size_t>(labeledArray->Num()));
                auto* data = static_cast<uint8*>(labeledArray->GetData());
                for (int32 i = 0; i < labeledArray->Num(); ++i)
                {
                    rowCache.Labels.try_emplace(
                        VendorCategoryText::Read(data + i * categorySize, labelProp), i);
                }
            }
            if (const auto found = rowCache.Labels.find(categoryLabelUtf8);
                found != rowCache.Labels.end())
            {
                categoryIndex = found->second;
                labelAlreadyVerified = true;
            }
        }
        else if (labeledArray->GetData())
        {
            auto* data = static_cast<uint8*>(labeledArray->GetData());
            for (int32 i = 0; i < labeledArray->Num(); ++i)
            {
                const auto label = VendorCategoryText::Read(data + i * categorySize, labelProp);
                if (label == categoryLabelUtf8)
                {
                    categoryIndex = i;
                    break;
                }
            }
        }

        if (categoryIndex < 0)
        {
            UECustom::FScriptArrayHelper helper(labeledArray, labeledProp);
            UECustom::FManagedValue value;
            helper.InitializeValue(value);
            VendorCategoryText::Write(value.GetData(), labelProp, categoryLabelUtf8);
            categoryIndex = labeledArray->Num();
            helper.Add(value);
            if (batch)
            {
                batch->Category.Invalidate();
                auto& rowCache = batch->RowCategories[row];
                rowCache.Data = labeledArray->GetData();
                rowCache.Num = labeledArray->Num();
                rowCache.Labels.try_emplace(categoryLabelUtf8, categoryIndex);
            }
        }

        auto* categoryData = static_cast<uint8*>(labeledArray->GetData()) + categoryIndex * categorySize;
        if (!labelAlreadyVerified)
            VendorCategoryLabel::RequireExact(categoryLabelUtf8,
                VendorCategoryText::Read(categoryData, labelProp));
        auto* collectionArray = collectionProp->ContainerPtrToValuePtr<FScriptArray>(categoryData);

        SoftRecipeKey recipeKey{};
        if (batch) {
            auto [it, inserted] = batch->RecipeSoftKeys.try_emplace(recipe);
            if (inserted) {
                const auto id = UECustom::FSoftObjectPath(recipe->GetPathName());
                it->second = SoftRecipeKey{id.AssetPath.GetPackageName(), id.AssetPath.GetAssetName()};
            }
            recipeKey = it->second;
        } else {
            const auto id = UECustom::FSoftObjectPath(recipe->GetPathName());
            recipeKey = SoftRecipeKey{id.AssetPath.GetPackageName(), id.AssetPath.GetAssetName()};
        }
        if(collectionArray->Num()<0||(collectionArray->Num()&&!collectionArray->GetData()))
            throw std::runtime_error("Vendor category: invalid recipe collection storage");
        if(batch) {
            if(batch->Category.Contains(collectionArray,collectionArray->GetData(),collectionArray->Num(),recipeKey,[&](std::size_t index){
                const auto* soft=reinterpret_cast<const UECustom::FSoftObjectPtr*>(static_cast<const uint8*>(collectionArray->GetData())+index*collectionElementSize);
                return SoftRecipeKey{soft->ObjectID.AssetPath.GetPackageName(),soft->ObjectID.AssetPath.GetAssetName()};
            }))return false;
        }
        else if (collectionArray->GetData())
        {
            auto* data = static_cast<uint8*>(collectionArray->GetData());
            for (int32 i = 0; i < collectionArray->Num(); ++i)
            {
                auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(data + i * collectionElementSize);
                // A soft-object reference is identified by its asset path.  Do not touch
                // the cached weak pointer here: during GameInstance initialization UE may
                // still be constructing the cloned recipe, and resolving/caching that weak
                // handle can enter UE4SS with an object slot that is not live yet.
                if (soft->ObjectID.AssetPath.GetPackageName() == recipeKey.Package
                    && soft->ObjectID.AssetPath.GetAssetName() == recipeKey.Asset)
                {
                    return false;
                }
            }
        }

        UECustom::FScriptArrayHelper helper(collectionArray, collectionProp);
        UECustom::FManagedValue value;
        helper.InitializeValue(value);

        auto* soft = reinterpret_cast<UECustom::FSoftObjectPtr*>(value.GetData());
        soft->ObjectID = UECustom::FSoftObjectPath{};
        soft->ObjectID.AssetPath = UECustom::FTopLevelAssetPath(recipeKey.Package, recipeKey.Asset);
        const auto countBefore=collectionArray->Num();
        helper.Add(value);
        if(collectionArray->Num()!=countBefore+1||!collectionArray->GetData())
            throw std::runtime_error("Vendor category: recipe append size did not verify");
        const auto* appended=reinterpret_cast<const UECustom::FSoftObjectPtr*>(static_cast<const uint8*>(collectionArray->GetData())+countBefore*collectionElementSize);
        if(appended->ObjectID.AssetPath.GetPackageName()!=recipeKey.Package||appended->ObjectID.AssetPath.GetAssetName()!=recipeKey.Asset)
            throw std::runtime_error("Vendor category: appended recipe path did not verify");
        if(batch)batch->Category.CommitAppend(collectionArray,collectionArray->GetData(),collectionArray->Num(),recipeKey);
        return true;
    }

    bool DragonWildsRecipeModLoader::PlaceInArray(UObject* recipe, UScriptStruct* rowStruct, uint8* row, const RC::StringType& arrayName, const RC::StringType& replaces)
    {
        auto* batch=CurrentPlacementContext();auto* processing=batch?&batch->Processing:nullptr;
        auto* arrayProp = CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(rowStruct, arrayName));
        auto* inner = arrayProp ? CastField<FObjectProperty>(arrayProp->GetInner()) : nullptr;
        auto* acceptedClass = inner ? inner->GetPropertyClass().Get() : nullptr;
        if (!arrayProp || arrayProp->GetArrayDim() != 1 || !inner || !acceptedClass
            || !recipe || !recipe->IsA(acceptedClass))
            throw std::runtime_error("Array does not expose a compatible RecipeData object collection");
        if (inner->GetElementSize() != static_cast<int32>(sizeof(UObject*)))
            throw std::runtime_error("RecipeData array element size is incompatible");

        auto* array = arrayProp->ContainerPtrToValuePtr<FScriptArray>(row);
        auto elementSize = arrayProp->GetInner()->GetElementSize();
        if (!array || array->Num() < 0 || (array->Num() && !array->GetData()))
            throw std::runtime_error("RecipeData array storage is invalid");

        if(processing&&replaces.empty()){
            if(processing->Contains(array,ProcessingStorage(array),recipe,[&](std::size_t index){return ProcessingEntry(array,index);}))return false;
            const auto countBefore=array->Num();
            UECustom::FScriptArrayHelper helper(array,arrayProp);
            UECustom::FManagedValue value;helper.InitializeValue(value);
            FMemory::Memcpy(value.GetData(),&recipe,sizeof(recipe));helper.Add(value);
            if(array->Num()!=countBefore+1||!array->GetData())
                throw std::runtime_error("processing station array size did not increase exactly once");
            if(ProcessingEntry(array,countBefore)!=recipe)
                throw std::runtime_error("processing station did not retain the RecipeData reference exactly once");
            CurrentPlacementContext(); // Notice serialization before advancing a ledger.
            processing->CommitAppend(array,ProcessingStorage(array),recipe);
            return true;
        }
        if(processing){
            // Replacements keep the original conservative implementation.
            // Verify and retire any preceding append ledger first, then seed
            // a fresh snapshot if later appends target this array again.
            processing->VerifyOne(array,ProcessingStorage(array),[&](std::size_t index){return ProcessingEntry(array,index);});
            processing->Forget(array);
        }

        int32 replacementIndex = -1;
        if (array->GetData())
        {
            auto* data = static_cast<uint8*>(array->GetData());
            for (int32 i = 0; i < array->Num(); ++i)
            {
                UObject* existing = nullptr;
                FMemory::Memcpy(&existing, data + i * elementSize, sizeof(existing));

                if (existing == recipe)
                {
                    return false;
                }

                if (replacementIndex < 0 && !replaces.empty() && existing
                    && existing->GetFName() == FName(replaces,FNAME_Add))
                    replacementIndex = i;
            }
        }

        if (!replaces.empty())
        {
            if (replacementIndex < 0)
                throw std::runtime_error(
                    "Replaces target was not found in processing station array");
            auto* data = static_cast<uint8*>(array->GetData());
            UObject* recipePtr = recipe;
            FMemory::Memcpy(data + replacementIndex * elementSize,
                &recipePtr, sizeof(recipePtr));
            int32 retained = 0;
            for (int32 i = 0; i < array->Num(); ++i)
            {
                UObject* stored = nullptr;
                FMemory::Memcpy(&stored, data + i * elementSize,
                    sizeof(stored));
                if (stored == recipe) ++retained;
            }
            if (retained != 1)
                throw std::runtime_error(
                    "processing station replacement did not retain the RecipeData reference exactly once");
            return true;
        }

        const auto countBefore = array->Num();
        UECustom::FScriptArrayHelper helper(array, arrayProp);
        UECustom::FManagedValue value;
        helper.InitializeValue(value);
        UObject* recipePtr = recipe;
        FMemory::Memcpy(value.GetData(), &recipePtr, sizeof(recipePtr));
        helper.Add(value);
        if (array->Num() != countBefore + 1 || !array->GetData())
            throw std::runtime_error(
                "processing station array size did not increase exactly once");
        int32 retained = 0;
        auto* verifiedData = static_cast<uint8*>(array->GetData());
        for (int32 i = 0; i < array->Num(); ++i)
        {
            UObject* stored = nullptr;
            FMemory::Memcpy(&stored, verifiedData + i * elementSize,
                sizeof(stored));
            if (stored == recipe) ++retained;
        }
        if (retained != 1)
            throw std::runtime_error(
                "processing station did not retain the RecipeData reference exactly once");
        return true;
    }

    void DragonWildsRecipeModLoader::RegisterHooks()
    {
        if (m_hooksActive || m_recipes.empty())
        {
            return;
        }

        for (auto* hookPath : ClientUnlockHookPaths)
        {
            auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, hookPath);
            if (!function)
            {
                PS::Log<LogLevel::Warning>(STR("Client unlock hook '{}' was not found.\n"), hookPath);
                continue;
            }

            const auto id = PS::RegisterNativePostHook(function, [this](UnrealScriptFunctionCallableContext& context, void*) {
                ApplyUnlocks(context.Context);
            });
            m_functionHooks.emplace_back(function, id);
        }

        if (auto* serverCraftFunction = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, ServerCraftRecipePath))
        {
            auto* recipeProperty = CastField<FObjectProperty>(serverCraftFunction->FindProperty(FName(TEXT("Recipe"), FNAME_Find)));
            if (!recipeProperty)
            {
                PS::Log<LogLevel::Warning>(STR("Server craft hook '{}' has no 'Recipe' parameter; modded recipes can't be crafted on dedicated servers.\n"), ServerCraftRecipePath);
            }
            else
            {
                const auto id = PS::RegisterNativePreHook(serverCraftFunction, [this, recipeProperty](UnrealScriptFunctionCallableContext& context, void*) {
                    if (!context.TheStack.Locals())
                    {
                        return;
                    }

                    UObject* recipe = nullptr;
                    FMemory::Memcpy(&recipe, recipeProperty->ContainerPtrToValuePtr<void>(context.TheStack.Locals()), sizeof(recipe));
                    if (!recipe)
                    {
                        return;
                    }

                    bool tracked = std::any_of(m_unlock.begin(), m_unlock.end(), [&](const RC::StringType& key) {
                        auto it = m_recipes.find(key);
                        return it != m_recipes.end() && it->second == recipe;
                    });
                    if (!tracked)
                    {
                        return;
                    }

                    if (auto* progressComponent = GetProgressComponentForInventoryController(context.Context))
                    {
                        std::vector<UObject*> one{ recipe };
                        AddRecipeUnlocks(progressComponent, one);
                    }
                });
                m_functionHooks.emplace_back(serverCraftFunction, id);
            }
        }
        else
        {
            PS::Log<LogLevel::Warning>(STR("Server craft hook '{}' was not found.\n"), ServerCraftRecipePath);
        }

        m_hooksActive = true;
    }

    void DragonWildsRecipeModLoader::ApplyUnlocks(UObject* progressComponent)
    {
        if (!progressComponent)
        {
            return;
        }

        std::vector<UObject*> recipes;
        for (auto& key : m_unlock)
        {
            if(auto* recipe=LiveRecipe(key))recipes.push_back(recipe);
        }

        AddRecipeUnlocks(progressComponent, recipes);

        // Native character progress restores learned IDs on later sessions;
        // AddRecipeUnlocks skips them and never resets discovery/read state.
    }

    void DragonWildsRecipeModLoader::ApplyUnlocksToAllProgressComponents()
    {
        if (!m_progressComponentClass) return;

        TArray<UObject*> components;
        UECustom::UObjectGlobals::GetObjectsOfClass(
            m_progressComponentClass, components, true);

        size_t applied = 0;
        for (auto* component : components)
        {
            if (!component || component->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_ClassDefaultObject | RF_ArchetypeObject
                    | RF_BeginDestroyed | RF_FinishDestroyed)))
                continue;
            ApplyUnlocks(component);
            ++applied;
        }

        if (applied > 1)
            PS::Log<LogLevel::Verbose>(STR(
                "Recipes: applied unlocks to {} live ProgressComponent instance(s) to cover world transition overlap.\n"),
                applied);
    }

    UObject* DragonWildsRecipeModLoader::FindProgressComponent()
    {
        if (!m_progressComponentClass)
        {
            return nullptr;
        }

        TArray<UObject*> components;
        UECustom::UObjectGlobals::GetObjectsOfClass(m_progressComponentClass, components, true);

        for (auto* component : components)
        {
            if (component && !component->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
            {
                return component;
            }
        }

        return nullptr;
    }
}
