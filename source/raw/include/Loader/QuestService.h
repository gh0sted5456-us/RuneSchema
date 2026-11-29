#pragma once
#include "Loader/QuestNativeAsset.h"
#include "Loader/QuestNativeRegistry.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "Loader/Spawn/RuntimeSupport.h"
#include "Loader/QuestNativeAdapter.h"
#include "Loader/QuestLocationActor.h"
#include "Loader/DialogueSaveIdentity.h"
#include "Loader/QuestStageRuntime.h"
#include "Loader/EventDefinition.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include <map>
#include <memory>
#include "Utility/Logging.h"
#include "Core/QuestPresentationCatalog.h"
#include "Loader/QuestInspectorModel.h"
#include "Loader/LoaderPass.h"

namespace DragonWilds::Quests {
class Service {
    Catalog catalog;
    std::map<std::string,Json> definitions;
    std::map<std::string,std::unique_ptr<NativeAsset>> assets;
    std::map<std::string,std::unique_ptr<LocationActor>> locations;
    std::map<std::string,std::unique_ptr<NativeAsset>> eventAreaAssets;
    std::map<std::string,std::unique_ptr<LocationActor>> eventAreas;
    std::set<std::string> failedLocations;
    bool hasLocations=false;
    bool reconcilingLocations=false;
    std::map<std::string,std::string> reportedMarkerStates;
    Json networkManifest=Json::array();
    RC::Unreal::UObject* preparedInstance=nullptr;
    RC::Unreal::UObject* preparedSubsystem=nullptr;
    bool preparing=false;
    bool declarationConflict=false;
    std::set<std::string> hidden;
public:
    void PublishPresentation()const{
        Json rows=Json::array();for(const auto& [key,document]:definitions)
            if(!hidden.contains(key)&&key.find(":__runeschema_")==key.npos)rows.push_back(BoardMetadata(catalog.Find("_",key)));
        PS::QuestPresentationCatalog::Publish(std::move(rows));
    }
    bool QuestOwnsEventArea(RC::Unreal::UObject* controller,const std::string& eventKey) const {
        if(!controller || eventKey.empty())return false;
        for(const auto& [key,document]:definitions)try {
            const auto& definition=catalog.Find("_",key);
            const QuestNative::Adapter native(controller,Asset(key));
            auto state=RC::to_string(native.StateName());const auto colon=state.rfind("::");if(colon!=state.npos)state=state.substr(colon+2);
            if(state!="Given")continue;
            if(definition.Marker && definition.Kill && definition.Kill->EventKey==eventKey)return true;
            if(definition.Stages.empty())continue;
            const int run=native.GetInt(RC::Unreal::FName(TEXT("RuneSchema.Run"),RC::Unreal::FNAME_Add));
            if(run<=0 || !StageReceiptActive(native,document))continue;
            const auto progress=StageProgress(native,definition,run);const auto stage=progress.ActiveStage();
            if(stage>=definition.Stages.size())continue;
            for(size_t i=0;i<definition.Stages[stage].second.size();++i) {
                const auto& objective=definition.Stages[stage].second[i];
                if(!objective.Hidden && objective.Marker && objective.Kill && objective.Kill->EventKey==eventKey
                    && progress.Count(stage,i)<objective.Required.Count)return true;
            }
        }catch(...) {}
        return false;
    }
    bool SetEventArea(RC::Unreal::UObject* controller,const Events::Definition& event,bool show) {
        const auto found=eventAreas.find(event.Key);
        if(!show) {
            if(found!=eventAreas.end()){found->second->Remove();eventAreas.erase(found);}return false;
        }
        if(!event.EventArea || event.EventArea->Visibility==Events::AreaVisibility::Never)return false;
        ActorHelper::FunctionCall local(controller,TEXT("/Script/Engine.Controller:IsLocalController"));local.Invoke();
        if(!local.Result<bool>())return false;
        if(event.EventArea->Visibility==Events::AreaVisibility::Auto && QuestOwnsEventArea(controller,event.Key))return false;
        if(found!=eventAreas.end() && found->second->Get())return true;
        Quests::Definition marker{};
        marker.Key="RuneSchema.EventArea:"+event.Key;
        marker.PersistenceId=DialogueSave::PersistenceIdForSeed("EventArea/"+event.Key);
        marker.Title=event.Key;marker.Description="RuneSchema event area";marker.ObjectiveId="area";marker.ObjectiveText="Event area";
        marker.Required={"",1};marker.Reward={"",1};
        auto asset=std::make_unique<NativeAsset>(marker,true);
        auto area=std::make_unique<LocationActor>();
        const Quests::Location location{"RuneSchema_EventArea_"+marker.PersistenceId,event.EventArea->Position,event.EventArea->RadiusMeters};
        area->Create(controller->GetWorld(),asset->Get(),location);
        eventAreaAssets[event.Key]=std::move(asset);eventAreas[event.Key]=std::move(area);return true;
    }
    void EnsureDialogueState(const std::string& mod) {
        const auto key=DialogueSave::Key(mod);
        if(hidden.contains(key))return;
        const Json document={{"Id","__runeschema_dialogue_state"},{"PersistenceID",DialogueSave::PersistenceId(mod)},
            {"Title","RuneSchema dialogue progress"},{"Description","Internal player save record"},
            {"Objective",{{"Id","state"},{"Text","Internal"},{"Item","/Game/Gameplay/Items/Resources/Currency/ITEM_Currency_SoulFragment.ITEM_Currency_SoulFragment"},{"Count",1}}},
            {"Reward",{{"Item","/Game/Gameplay/Items/Resources/Currency/ITEM_Currency_SoulFragment.ITEM_Currency_SoulFragment"},{"Count",1}}}};
        Load(mod,document);hidden.insert(key);PublishPresentation();
    }
    bool HasAsset(const std::string& key) const{return assets.contains(key);}
    template<class Visit>void ForEachVisible(Visit visit)const {
        for(const auto& [key,document]:definitions)if(!hidden.contains(key))visit(key,catalog.Find("_",key),document);
    }
    template<class Visit>void ForEachDialogueMod(Visit visit)const {
        for(const auto& key:hidden)visit(key.substr(0,key.find(':')),key);
    }
    bool HasLocations() const {return hasLocations;}
    template<class Report> void ClearLocations(Report report) {
        for(auto& [key,location]:locations)try {location->Remove();}catch(const std::exception& e){report(key,e.what());}
        for(auto& [key,location]:eventAreas)try {location->Remove();}catch(const std::exception& e){report(key,e.what());}
        eventAreas.clear();eventAreaAssets.clear();
        locations.clear();failedLocations.clear();reportedMarkerStates.clear();
    }
    template<class Report> void ReconcileLocations(RC::Unreal::UObject* controller,Report report) {
        if(!controller || !controller->GetWorld() || reconcilingLocations)return;
        ActorHelper::FunctionCall local(controller,TEXT("/Script/Engine.Controller:IsLocalController"));local.Invoke();
        if(!local.Result<bool>())return;
        ActorHelper::FunctionCall authority(controller,TEXT("/Script/Engine.Actor:HasAuthority"));authority.Invoke();
        const bool canMutate=authority.Result<bool>();
        reconcilingLocations=true;
        struct Guard {bool& Active;~Guard(){Active=false;}} guard{reconcilingLocations};
        for(const auto& [key,document]:definitions) {
            const auto& definition=catalog.Find("_",key);
            if(!definition.Marker && definition.Stages.empty())continue;
            try {
                const QuestNative::Adapter native(controller,Asset(key));
                auto state=RC::to_string(native.StateName());const auto colon=state.rfind("::");
                if(colon!=state.npos)state=state.substr(colon+2);
                if((definition.Marker || !definition.Stages.empty()) && reportedMarkerStates[key]!=state) {
                    reportedMarkerStates[key]=state;
                    PS::Log<RC::LogLevel::Verbose>(STR("Quest marker state changed: quest='{}', state='{}', authority={}, world='{}'.\n"),RC::to_generic_string(key),RC::to_generic_string(state),canMutate,controller->GetWorld()->GetPathName());
                }
                const auto reconcile=[&](const std::string& markerKey,const Location& marker,bool active) {
                auto found=locations.find(markerKey);
                if(found!=locations.end() && !found->second->Get()){locations.erase(found);found=locations.end();}
                if(!active) {
                    if(found!=locations.end()){found->second->Remove();locations.erase(found);}
                } else if(found==locations.end() && !failedLocations.contains(markerKey)) {
                    auto owned=std::make_unique<LocationActor>();
                    try {owned->Create(controller->GetWorld(),Asset(key),marker);}
                    catch(...) {
                        // Suppress only an attempted actor creation. Readiness
                        // failures before this point must not poison the session.
                        failedLocations.insert(markerKey);
                        throw;
                    }
                    PS::Log<RC::LogLevel::Verbose>(STR("Quest marker registered: '{}' at {}, {}, {}; radius={}m.\n"),RC::to_generic_string(markerKey),marker.Position[0],marker.Position[1],marker.Position[2],marker.RadiusMeters.value_or(0));
                    locations.emplace(markerKey,std::move(owned));
                }
                };
                if(definition.Marker) {
                    bool active=state=="Given";
                    if(active && (definition.Kill || definition.Acquire)) {
                        const auto count=native.GetInt(RC::Unreal::FName(RC::to_generic_string(definition.ObjectiveId).c_str(),RC::Unreal::FNAME_Add));
                        if(count<0 || count>definition.Required.Count)throw std::runtime_error("Invalid objective count for quest marker");
                        active=count<definition.Required.Count;
                    }
                    reconcile(key,*definition.Marker,active);
                }
                if(!definition.Stages.empty()) {
                    const int run=native.GetInt(RC::Unreal::FName(TEXT("RuneSchema.Run"),RC::Unreal::FNAME_Add));
                    size_t active=definition.Stages.size();
                    std::optional<Stages::Progress> progress;
                    if(state=="Given" && run>0 && StageReceiptActive(native,document)) {
                        // A connected client can receive and safely read the
                        // replicated stage receipt before IsQuestInitialized
                        // recognizes its locally constructed quest asset. AOR
                        // presentation is read-only there; authority paths keep
                        // the strict initialization requirement.
                        progress.emplace(StageProgress(native,definition,run,canMutate));active=progress->ActiveStage();
                        if(canMutate)SetStageText(native,definition,active);
                    }
                    for(size_t s=0;s<definition.Stages.size();++s)for(size_t o=0;o<definition.Stages[s].second.size();++o) {
                        const auto& objective=definition.Stages[s].second[o];
                        if(objective.Marker)reconcile(objective.Key,*objective.Marker,!objective.Hidden && s==active && progress && progress->Count(s,o)<objective.Required.Count);
                    }
                }
            }catch(const std::exception& e){report(key,e.what());}
        }
    }
    void Load(const std::string& mod,const Json& data,const std::string& source="<internal quest>") {
        auto pending=catalog;auto documents=definitions;
        const auto add=[&](const Json& entry) {
            // Hidden internal records (per-mod dialogue state) never count toward the authored-quest limit.
            const bool internal=entry.is_object() && entry.contains("Id") && entry.at("Id").is_string()
                && LoaderPass::InternalQuestId(entry.at("Id").get<std::string>());
            if(!internal && LoaderPass::VisibleQuestCount(documents,hidden)>=128)throw std::runtime_error("Quest definition limit reached");
            try {pending.Add(mod,entry,source);}
            catch(const std::exception& error){
                if(std::string_view(error.what()).starts_with("Quest declaration conflict:"))declarationConflict=true;
                throw;
            }
            documents.emplace(Parse(mod,entry).Key,entry);
        };
        if(data.is_array())for(const auto& entry:data)add(entry);else add(data);
        catalog=std::move(pending);definitions=std::move(documents);
        for(const auto& [key,document]:definitions)PS::RegistryEnrollment::Await("quest:"+key,PS::RegistryEnrollment::IdentityKind::Quest,catalog.Find("_",key).PersistenceId);
        PublishPresentation();
        for(const auto& [key,document]:definitions){const auto& q=catalog.Find("_",key);if(q.Marker)hasLocations=true;for(const auto& [id,entries]:q.Stages)for(const auto& entry:entries)if(entry.Marker)hasLocations=true;}
    }
    bool Empty() const {return definitions.empty();}
    bool HasKills() const {for(const auto& [key,document]:definitions){const auto& q=catalog.Find("_",key);if(q.Kill)return true;for(const auto& [id,entries]:q.Stages)for(const auto& e:entries)if(e.Kill)return true;}return false;}
    template<class Visit> void ForEachKill(Visit visit) const {for(const auto& [key,document]:definitions){const auto& def=catalog.Find("_",key);if(def.Kill || !def.Stages.empty())visit(key,def,document);}}
    const Json& Document(const std::string& key) const {return definitions.at(key);}
    const Definition& Find(const std::string& mod,const Json& key) const {
        const auto& result=catalog.Find(mod,key);
        if(hidden.contains(result.Key))throw std::runtime_error("Internal save records are not playable quests");
        return result;
    }
    RC::Unreal::UObject* Asset(const std::string& key) const {
        const auto found=assets.find(key);
        if(found==assets.end())throw std::runtime_error("Quest asset is not prepared for this session");
        return found->second->Get();
    }
    void Prepare(RC::Unreal::UObject* context) {
        using namespace RC::Unreal;
        for(const auto& [key,document]:definitions)PS::RegistryEnrollment::Await("quest:"+key,PS::RegistryEnrollment::IdentityKind::Quest,catalog.Find("_",key).PersistenceId);
        if(declarationConflict)throw std::runtime_error("Quest declaration conflicts must be resolved before registry preparation or ownership migration; see the annotated mod/source error.");
        if(Empty())return;
        std::set<std::string> visiting,visited;
        const auto validateChain=[&](auto&& self,const std::string& key)->void {
            if(visited.contains(key))return;
            if(!visiting.insert(key).second)throw std::runtime_error("Quest prerequisite cycle: "+key);
            for(const auto& parent:Find("_",key).Prerequisites)self(self,parent);
            visiting.erase(key);visited.insert(key);
        };
        for(const auto& [key,document]:definitions)if(!hidden.contains(key))validateChain(validateChain,key);
        if(!context || !context->GetWorld())throw std::runtime_error("Quest world unavailable");
        auto* instance=SpawnRuntime::CallWorldContextGetter(TEXT("/Script/Engine.GameplayStatics:GetGameInstance"),TEXT("/Script/Engine.Default__GameplayStatics"),context);
        auto* type=ActorHelper::ResolveClass(TEXT("/Script/Dominion.QuestDataSubsystem"));
        if(!instance || !type)throw std::runtime_error("Quest game-instance subsystem unavailable");
        TArray<UObject*> candidates;UECustom::UObjectGlobals::GetObjectsOfClass(type,candidates,true);
        UObject* subsystem=nullptr;
        for(auto* candidate:candidates)if(candidate && candidate->GetOuterPrivate()==instance
            && !candidate->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_BeginDestroyed|RF_FinishDestroyed))) {
            if(subsystem)throw std::runtime_error("Quest subsystem is ambiguous for this game instance");
            subsystem=candidate;
        }
        if(!subsystem)throw std::runtime_error("Quest subsystem has not initialized");
        // InitGameState has both pre and post notifications, and front-end to
        // gameplay travel can reuse the same GameInstance/subsystem pointers
        // after their identity maps were cleared. Pointer identity alone is
        // therefore not proof that a saved quest PersistenceID still resolves.
        if(preparedInstance==instance && preparedSubsystem==subsystem && !networkManifest.empty()) {
            bool resolves=true;
            for(const auto& [key,document]:definitions) {
                const auto found=assets.find(key);
                if(found==assets.end() || !QuestRegistry::NativeRegistry::ResolvesPersistenceIdentity(
                        subsystem,found->second->Get())) {resolves=false;break;}
            }
            if(resolves){for(const auto& [key,document]:definitions)PS::RegistryEnrollment::Complete("quest:"+key);return;}
            PS::Log<RC::LogLevel::Warning>(STR(
                "[QUEST-REGISTRY][REENTRY] Live quest identity maps were reset; re-registering {} RuneSchema quest(s) before character load.\n"),
                definitions.size());
        }
        if(preparing)throw std::runtime_error("Quest registry preparation is already in progress");
        preparing=true;
        struct PreparingGuard {bool& Active;~PreparingGuard(){Active=false;}} preparingGuard{preparing};
        networkManifest=Json::array();preparedInstance=nullptr;preparedSubsystem=nullptr;
        Json manifest=Json::array();
        for(const auto& [key,document]:definitions) {
            if(!assets.contains(key))assets.emplace(key,std::make_unique<NativeAsset>(catalog.Find("_",key),hidden.contains(key)));
            const auto& definition=catalog.Find("_",key);
            assets.at(key)->EnsureIdentity(definition);
            uint16_t netId{};
            try {netId=QuestRegistry::NativeRegistry::Register(subsystem,instance,Asset(key));}
            catch(const std::exception& error) {
                throw std::runtime_error("Quest '"+key+"' registry preparation failed: "+error.what());
            }
            manifest.push_back({{"Key",key},{"NetId",netId},{"Definition",document}});
            assets.at(key)->MarkRegistered();
        }
        networkManifest=std::move(manifest);preparedInstance=instance;preparedSubsystem=subsystem;
        for(const auto& [key,document]:definitions)PS::RegistryEnrollment::Complete("quest:"+key);
    }
    const Json& NetworkManifest() const {return networkManifest;}
};
}
