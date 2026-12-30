#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include "Unreal/NameTypes.hpp"
#include "Unreal/Engine/UDataTable.hpp"
#include "Unreal/Hooks.hpp"
#include "SDK/Classes/UCompositeDataTable.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/Custom/UDataTableStore.h"
#include "SDK/Structs/Custom/FManagedStruct.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB3.h"
#include "Utility/Config.h"
#include "Core/ConfigFiles.h"
#include "Runtime/DeferredHookCleanup.h"
#include "Runtime/HostServices.h"
#include "Utility/JsonHelpers.h"
#include "Loader/DragonWildsRawTableLoader.h"
#include "Loader/LoaderBootCache.h"
#include "Loader/CharacterCustomizationPlan.h"
#include "Core/JsonPatchDirective.h"
#include "Loader/WildcardFilter/WildcardFilters.h"
#include "Core/RowNameGlob.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include <fstream>
#include <cctype>
#include <memory>
#include <set>

using namespace RC;
using namespace RC::Unreal;

namespace fs = std::filesystem;

namespace {
    nlohmann::json ParseStrict(const fs::path& path) {
        if (fs::file_size(path) > 2 * 1024 * 1024) throw std::runtime_error("definition exceeds the 2 MiB limit");
        std::ifstream input(path, std::ios::binary); if (!input) throw std::runtime_error("definition could not be opened");
        std::vector<std::set<std::string>> objectKeys;
        const auto callback=[&](int, nlohmann::json::parse_event_t event, nlohmann::json& parsed) {
            if(event==nlohmann::json::parse_event_t::object_start)objectKeys.emplace_back();
            else if(event==nlohmann::json::parse_event_t::key) {if(objectKeys.empty()||!objectKeys.back().insert(parsed.get<std::string>()).second)throw std::runtime_error("duplicate JSON key: "+parsed.get<std::string>());}
            else if(event==nlohmann::json::parse_event_t::object_end&&!objectKeys.empty())objectKeys.pop_back();
            return true;
        };
        return nlohmann::json::parse(input,callback,true,true);
    }

}

namespace DragonWilds {
    DragonWildsRawTableLoader::DragonWildsRawTableLoader() : DragonWildsModLoaderBase("raw")
    {
        SetDisplayName(TEXT("Raw Tables Loader"));
    }


    void DragonWildsRawTableLoader::Apply(const RC::StringType& tableName, RC::Unreal::UDataTable* datatable)
    {
        if(!m_rawTargetsReady||!datatable)return;
        auto it = m_tableDataMap.find(tableName);
        if (it != m_tableDataMap.end())
        {
            for(auto* destination:RawDestinations(datatable)){
            auto& applied=m_rawApplications[{tableName,destination->GetPathName()}];
            if(applied.Table.Get()!=destination){applied.Table=PS::WeakObjectHandle(destination);applied.Cursor={};}
            LoadResult result{};
            const auto before=applied.Cursor.Applied;
            applied.Cursor.Consume(it->second.size(),[&](size_t index){
                const auto& definition=it->second[index];ApplyDefinition(&definition,definition.Data,destination,result);
            });
            if(before==applied.Cursor.Applied)continue;

            PS::RoutineLog("raw", STR("{}: {} rows updated, {} rows added, {} rows deleted, {} error{}.\n"),
                datatable->GetName(), result.SuccessfulModifications, result.SuccessfulAdditions,
                result.SuccessfulDeletions, result.ErrorCount, result.ErrorCount > 1 || result.ErrorCount == 0 ? STR("s") : STR(""));
            if (result.Patched) PS::RoutineLog("patches", STR("{} $Patch: {} updated.\n"), datatable->GetName(), result.Patched);
            SyncComposites(destination,result.Touched);
            }
        }
    }

    std::vector<UDataTable*> DragonWildsRawTableLoader::RawDestinations(UDataTable* table){
        if(!table->IsA(UECustom::UCompositeDataTable::StaticClass()))return {table};
        auto parents=static_cast<UECustom::UCompositeDataTable*>(table)->GetParentTables();
        std::vector<std::string> names;for(auto& parent:parents)names.push_back(parent.Get()?RC::to_string(parent->GetName()):std::string{});
        std::vector<size_t> common;
        try{common=PS::RawTableTarget::CommonParents(names);}
        catch(const std::exception& error){
            std::string list;for(const auto& name:names)if(!name.empty())list+=(list.empty()?"":", ")+name;
            throw std::runtime_error(std::string(error.what())+"; target one of its parent tables instead ("+list+"), and RuneSchema copies those rows into the composite");
        }
        std::vector<UDataTable*> result;std::set<UDataTable*> seen;
        for(const auto index:common)if(seen.insert(parents[index].Get()).second)result.push_back(parents[index].Get());
        return result;
    }

    void DragonWildsRawTableLoader::SyncComposites(UDataTable* parent,const std::vector<FName>& rows){
        // A composite copies its parents' rows once, when it loads. A parent edited after that (the
        // table loaded before RuneSchema's raw rules were ready, or a live reload) would otherwise
        // never reach it, so copy the touched rows across using the composite's own precedence.
        auto* compositeClass=UECustom::UCompositeDataTable::StaticClass();
        if(rows.empty()||!parent||!compositeClass||parent->IsA(compositeClass))return;
        const auto now=std::chrono::steady_clock::now();
        if(!m_compositesKnown||now-m_compositesScanned>std::chrono::seconds(30)){
            std::vector<UObject*> found;
            UObjectGlobals::FindAllOf(STR("CompositeDataTable"),found);
            m_composites.clear();
            for(auto* object:found)if(object)m_composites.emplace_back(object);
            m_compositesKnown=true;m_compositesScanned=now;
        }
        std::vector<UObject*> objects;
        for(const auto& handle:m_composites)if(auto* live=handle.Get())objects.push_back(live);
        for(auto* object:objects)try{
            // Composites still loading rebuild from their parents themselves.
            if(!object||!object->IsA(compositeClass)||object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization|RF_BeginDestroyed|RF_FinishDestroyed)))continue;
            auto* composite=static_cast<UECustom::UCompositeDataTable*>(object);
            std::vector<UDataTable*> parents;bool listed=false;
            for(auto& entry:composite->GetParentTables()){parents.push_back(entry.Get());listed=listed||entry.Get()==parent;}
            if(!listed)continue;
            auto* rowStruct=composite->GetRowStruct().Get();
            if(!rowStruct||rowStruct!=parent->GetRowStruct().Get()){
                PS::Log<LogLevel::Warning>(STR("[RAW][COMPOSITE] {} uses a different row struct from its parent {}; its rows were not refreshed.\n"),composite->GetName(),parent->GetName());
                continue;
            }
            int copied=0,removed=0;
            for(const auto& name:rows){
                std::vector<bool> has;
                for(auto* table:parents)has.push_back(table&&table->GetRowStruct().Get()==rowStruct&&table->FindRowUnchecked(name));
                const auto source=PS::RawTableTarget::EffectiveParent(has);
                auto* current=composite->FindRowUnchecked(name);
                if(!source){if(current){composite->RemoveRow(name);++removed;}continue;}
                auto* sourceRow=parents[*source]->FindRowUnchecked(name);
                if(current==sourceRow)continue;
                if(current)rowStruct->CopyScriptStruct(current,sourceRow);
                else composite->AddRow(name,*reinterpret_cast<FTableRowBase*>(sourceRow));
                ++copied;
            }
            if(copied||removed)PS::RoutineLog("raw",STR("{}: refreshed {} row{} from {} ({} removed).\n"),
                composite->GetName(),copied,copied==1?STR(""):STR("s"),parent->GetName(),removed);
        }catch(const std::exception& error){
            PS::Log<LogLevel::Error>(STR("[RAW][COMPOSITE] Refreshing a composite of {} failed: {}; other composites continue.\n"),parent->GetName(),PS::ToWideSafe(error.what()));
        }
    }

    void DragonWildsRawTableLoader::Apply(UECustom::UCompositeDataTable* compositeDatatable)
    {
        Apply(compositeDatatable->GetName(),compositeDatatable);
    }

    void DragonWildsRawTableLoader::Apply(const nlohmann::json& data, RC::Unreal::UDataTable* datatable, LoadResult& outResult)
    {
        ApplyDefinition(nullptr,data,datatable,outResult);
    }

    void DragonWildsRawTableLoader::ApplyDefinition(const RawDefinition* definition,
        const nlohmann::json& data, RC::Unreal::UDataTable* datatable, LoadResult& outResult)
    {
        // Runs inside the DataTable serialize hook: a malformed $PatchOnly rejects
        // this document only, instead of throwing out of the hook.
        for (auto& [dataKey, dataRow] : data.items())
            if (dataRow.is_object() && dataRow.contains("$PatchOnly") && !dataRow.at("$PatchOnly").is_boolean())
            {
                outResult.ErrorCount++;
                PS::Log<LogLevel::Error>(STR("{}Raw row '{}' in {}: $PatchOnly must be true or false; this document was skipped.\n"),
                    Origin(definition), RC::to_generic_string(dataKey), datatable->GetName());
                return;
            }
        for (auto& [dataKey, dataRow] : data.items())
        {
            if (dataKey == "Rows")
            {
                outResult.ErrorCount++;
                PS::Log<LogLevel::Error>(STR("When copying entries from FModel, make sure to not include the 'Rows' field and instead add your row entries directly.\n"));
                continue;
            }

            if (PS::RowNameGlob::IsPattern(dataKey))
            {
                HandleFilters(dataKey, datatable, dataRow, outResult, definition);
                continue;
            }

            auto rowKeyName = FName(RC::to_generic_string(dataKey), FNAME_Add);
            if (dataRow.is_null())
            {
                DeleteRow(datatable, rowKeyName, outResult);
                continue;
            }

            auto row = datatable->FindRowUnchecked(rowKeyName);
            const bool patchOnly = dataRow.is_object() && dataRow.value("$PatchOnly", false);
            if (!row)
            {
                if (patchOnly)
                {
                    outResult.ErrorCount++;
                    const PS::StructuredDiagnosticB2::Provenance provenance{
                        definition?definition->ModId:std::string{},
                        definition?definition->Source:std::string{},
                        RC::to_string(datatable->GetPathName())+":"+dataKey,
                        definition?definition->OperationId:std::string{}};
                    const bool structured=PS::StructuredDiagnosticB3::Report("RS-RAW-001","Error","Failed",
                        "RawTableLoader","Raw patch target row not found",
                        "The requested existing DataTable row does not exist; no new row was created.",
                        provenance,"Application");
                    if(!structured)PS::Log<LogLevel::Error>(STR("Raw $Patch target '{}:{}' was not found; no row was created.\n"),
                        datatable->GetName(), rowKeyName.ToString());
                    continue;
                }
                AddRow(datatable, rowKeyName, dataRow, outResult, definition);
                continue;
            }
            auto effective = dataRow;
            if (patchOnly) effective.erase("$PatchOnly");
            const auto priorErrors = outResult.ErrorCount;
            EditRow(datatable, rowKeyName, row, effective, outResult, definition);
            if (patchOnly && outResult.ErrorCount == priorErrors) ++outResult.Patched;
        }
    }

    void DragonWildsRawTableLoader::OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if (engineLifecyclePhase != EEngineLifecyclePhase::PostEngineInit)
        {
            return;
        }

        PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath,
            [&](const nlohmann::json& data, const fs::path& relative) {
            LoadDocument(data, modName, relative.generic_string());
        });
    }

    DragonWildsRawTableLoader::~DragonWildsRawTableLoader()
    {
        if(m_traceJobCallbackId!=Hook::ERROR_ID)
            Hook::UnregisterCallback(m_traceJobCallbackId);
        for(auto& job:m_traceJobs)FlushTraceJob(job,true);
        m_traceExports.reset(); // Drain owned snapshots before the loader is destroyed.
    }

    void DragonWildsRawTableLoader::LoadDocument(const nlohmann::json& data,
        const RC::StringType& modName, const std::string& source)
    {
        if (data.is_array()) { for (const auto& entry : data) LoadDocument(entry, modName, source); return; }
        if (data.is_object() && data.value("schema", "") == RegistryPatch::Schema)
        {
            try { m_registryDocuments.push_back(RegistryPatch::ParseDocument(data, RC::to_string(modName), source)); }
            catch(const std::exception& error){PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][REJECTED][MOD:{}] {}.\n"),modName,PS::ToWideSafe(error.what()));}
            return;
        }
        if (data.is_object() && data.value("schema", "") == CharacterCustomization::Schema)
        {
            try {
                RegistryPatch::Document document;
                document.Owner=RegistryPatch::NormalizeId(RC::to_string(modName));
                document.Source=source;
                document.Profile="dragonwilds.characterCustomization.v1";
                document.Priority=data.value("priority",0);
                document.Patches=CharacterCustomization::Expand(data,RC::to_string(modName),source);
                m_registryDocuments.push_back(std::move(document));
            }
            catch(const std::exception& error) {
                PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][REJECTED][MOD:{}][FILE:{}] {}; remaining definitions continue.\n"),
                    modName,RC::to_generic_string(source),PS::ToWideSafe(error.what()));
            }
            return;
        }
            try
            {
                static constexpr std::array<std::string_view, 0> noProtected{};
                if (const auto patch = JsonPatchDirective::Parse(data, noProtected, "raw"))
                {
                    const auto colon = patch->Reference.find(':');
                    if (colon == std::string::npos || colon == 0 || colon + 1 == patch->Reference.size())
                        throw std::runtime_error("raw $Patch identity must be DataTable:RowName");
                    PendingPatch pending;
                    pending.Table=patch->Reference.substr(0,colon);
                    pending.Row=patch->Reference.substr(colon+1);
                    pending.Changes=patch->Changes;
                    pending.ModName=modName;
                    pending.Source=source;
                    pending.OperationId=PS::StructuredDiagnosticB2::NewOperationId("raw");
                    m_pendingPatches.push_back(std::move(pending));
                    return;
                }
            }
            catch (const std::exception& error)
            {
                PS::Log<LogLevel::Error>(STR("Raw patch from {}: {}. Skipping.\n"),
                    modName, PS::ToWideSafe(error.what()));
                return;
            }
            for (auto& [Key, Value] : data.items())
            {
                if (Key.starts_with("$"))
                {
                    continue;
                }

                AddToTableDataMap(Key,Value,RC::to_string(modName),source,
                    PS::StructuredDiagnosticB2::NewOperationId("raw"));
            }
    }

    void DragonWildsRawTableLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase)
    {
        if (phase != EEngineLifecyclePhase::PostEngineInit) return;
        for (auto& patch : m_pendingPatches)
        {
            WarnPatchConflicts(m_patchConflicts, "raw:" + patch.Table + ":" + patch.Row,
                patch.Changes, RC::to_string(patch.ModName), false);
            patch.Changes["$PatchOnly"] = true;
            AddToTableDataMap(patch.Table,
                nlohmann::json{{patch.Row, std::move(patch.Changes)}},
                RC::to_string(patch.ModName),patch.Source,patch.OperationId);
            PS::Log<LogLevel::Verbose>(STR("{} queued raw patch '{}:{}'.\n"),
                patch.ModName, RC::to_generic_string(patch.Table),
                RC::to_generic_string(patch.Row));
        }
        m_pendingPatches.clear();
        m_cookedTables.clear();
        try{for(const auto& definition:PS::CookedPakRegistryManifest::Definitions("DataTables"))
            m_cookedTables.push_back({definition.Owner,definition.Path,definition.Body.at("Target").get<std::string>()});
        }catch(const std::exception& error){m_cookedTables.clear();PS::Log<LogLevel::Warning>(STR("[RS-RAW-004] [COOKED-TABLE][REJECTED] {}; loose JSON table edits continue.\n"),PS::ToWideSafe(error.what()));}
        AddTargetNames();
        ApplyCookedTableExtensions();
        m_rawTargetsReady=true;
        LoadAndApplyRawTargets();
        bool registryPlanBuilt=false;
        std::size_t rawErrors=0;
        try {
            m_registryPlan=RegistryPatch::BuildPlan(m_registryDocuments);
            registryPlanBuilt=true;
            IndexRegistryPlan();
            AddTargetNames();
            if(!m_registryPlan.empty())PS::Log<LogLevel::Normal>(STR("[REGISTRY-PATCH][READY] {} operation{} planned with ownership, dependency, and capability validation.\n"),
                m_registryPlan.size(),m_registryPlan.size()==1?STR(""):STR("s"));
            LoadAndApplyRegistryTargets();
        } catch(const std::exception& error) {
            ++rawErrors;
            m_registryPlan.clear();
            IndexRegistryPlan();
            // A failure after BuildPlan must not be misreported as a plan rejection:
            // target application may already have performed some changes.
            bool structured=false;
            if(!registryPlanBuilt){
                const PS::StructuredDiagnosticB2::Provenance context{{},{},{},
                    PS::StructuredDiagnosticB2::NewOperationId("registry-plan")};
                structured=PS::StructuredDiagnosticB3::Report("RS-RAW-003","Error","Blocked",
                    "RawTableLoader","Registry patch plan rejected",
                    std::string("Registry planning was rejected before mutation: ")+error.what(),
                    context,"Planning");
            }
            if(!structured)PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][DISABLED] Registry operation stopped: {}. Legacy /raw records continue.\n"),PS::ToWideSafe(error.what()));
        }
        const std::size_t rawLoaded=m_tableDataMap.size()+m_cookedTables.size()+m_registryPlan.size();
        if(rawLoaded||rawErrors)PS::LoaderSummary("raw",rawLoaded,0,rawLoaded,0,rawErrors);
    }

    void DragonWildsRawTableLoader::OnAutoReload(const RC::StringType& modName, const std::filesystem::path& modFilePath)
    {
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            ReloadDocument(data,modName,
                PS::StructuredDiagnosticB2::SourceWithinSection(modFilePath,"raw"));
        });
    }

    void DragonWildsRawTableLoader::ReloadDocument(const nlohmann::json& data,
        const RC::StringType& modName,const std::string& source)
    {
        if (data.is_array()) { for (const auto& entry : data) ReloadDocument(entry, modName, source); return; }
        static constexpr std::array<std::string_view, 0> noProtected{};
        if (const auto patch = JsonPatchDirective::Parse(data, noProtected, "raw"))
        {
            const auto colon = patch->Reference.find(':');
            if (colon == std::string::npos || colon == 0 || colon + 1 == patch->Reference.size())
                throw std::runtime_error("raw $Patch identity must be DataTable:RowName");
            auto changes = patch->Changes;
            WarnPatchConflicts(m_patchConflicts, "raw:" + patch->Reference,
                changes, RC::to_string(modName), false);
            changes["$PatchOnly"] = true;
            ReloadDocument(nlohmann::json{{patch->Reference.substr(0, colon),
                {{patch->Reference.substr(colon + 1), changes}}}}, modName, source);
            return;
        }
            for (auto& [key, value] : data.items())
            {
                if (key.starts_with("$"))
                {
                    continue;
                }

                UDataTable* datatable=nullptr;
                if(key.starts_with('/') && key.find('.')!=std::string::npos)
                {
                    auto* object=UECustom::UObjectGlobals::StaticFindObject(
                        nullptr,nullptr,RC::to_generic_string(key).c_str(),false);
                    if(!object)
                    {
                        UECustom::TSoftObjectPtr<UObject> soft{
                            UECustom::FSoftObjectPath(RC::to_generic_string(key))};
                        object=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
                    }
                    if(object&&object->IsA(UDataTable::StaticClass())&&RC::to_string(object->GetPathName())==key)
                        datatable=static_cast<UDataTable*>(object);
                }
                else datatable = TryGetDatatableByName(key);
                if (!datatable)
                {
                    const PS::StructuredDiagnosticB2::Provenance context{
                        RC::to_string(modName),source,key,
                        PS::StructuredDiagnosticB2::NewOperationId("raw-reload")};
                    const bool structured=PS::StructuredDiagnosticB3::Report("RS-RAW-002","Error","Failed",
                        "RawTableLoader","Raw reload target DataTable unavailable",
                        "The requested DataTable was not found during live reload; its changes were not applied.",
                        context,"Reload");
                    if(!structured)PS::Log<LogLevel::Error>(STR("Failed to auto-reload {}, data table {} doesn't exist.\n"),
                        modName, RC::to_generic_string(key));
                    continue; // Other tables in this file still reload.
                }

                auto name = datatable->GetNamePrivate().ToString();
                LoadResult result;
                RawDefinition definition;
                definition.ModId=RC::to_string(modName);
                definition.Source=source;
                definition.OperationId=PS::StructuredDiagnosticB2::NewOperationId("raw-reload");
                ApplyDefinition(&definition,value,datatable,result);
                SyncComposites(datatable,result.Touched);

                PS::RoutineLog("raw", STR("{}: {} rows updated, {} rows added, {} rows deleted, {} error{}.\n"),
                    name, result.SuccessfulModifications, result.SuccessfulAdditions,
                    result.SuccessfulDeletions, result.ErrorCount, result.ErrorCount > 1 || result.ErrorCount == 0 ? STR("s") : STR(""));
            if (result.Patched) PS::RoutineLog("patches", STR("{} $Patch: {} updated.\n"), datatable->GetName(), result.Patched);
            }
    }

    bool DragonWildsRawTableLoader::WantsPhase(const EEngineLifecyclePhase& engineLifecyclePhase) const
    {
        return engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit;
    }

    bool DragonWildsRawTableLoader::CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit)
        {
            return true;
        }

        return false;
    }

    bool DragonWildsRawTableLoader::OnInitialize()
    {
        LoadTraceJobs();
        RegisterTraceJobs();
        return true;
    }

    void DragonWildsRawTableLoader::LoadTraceJobs()
    {
        const auto& settings=PS::PSConfig::Get()->GetSettings();
        if(!settings.advancedRuntime || !settings.diagnosticJobs.enabled)return;
        const auto add=[this](std::string id,std::vector<std::string> classes,
            std::vector<std::string> functions,std::size_t maximum,bool consoleEvents) {
            if(id.empty()||classes.empty()||maximum==0||maximum>4096)
                throw std::runtime_error("trace job has invalid id, class search, or MaxEvents");
            if(id.size()>96||!std::ranges::all_of(id,[](unsigned char value) {
                return std::isalnum(value)||value=='-'||value=='_'||value=='.';
            })) throw std::runtime_error("trace job id must use 1..96 letters, digits, dot, dash, or underscore");
            if(std::ranges::any_of(m_traceJobs,[&](const auto& job){return job.Id==id;}))
                throw std::runtime_error("duplicate trace job id: "+id);
            TraceJob job;
            job.Id=std::move(id);job.ClassContains=std::move(classes);
            job.FunctionContains=std::move(functions);job.MaxEvents=maximum;
            job.ConsoleEvents=consoleEvents;
            m_traceJobs.push_back(std::move(job));
        };
        const auto root=PS::HostServices::SettingsDirectory()/"jobs";
        if(std::filesystem::exists(root))for(const auto& entry:std::filesystem::recursive_directory_iterator(root))try {
            if(!entry.is_regular_file() || (entry.path().extension()!=".json"&&entry.path().extension()!=".jsonc"))continue;
            const auto data=ParseStrict(entry.path());
            if(data.value("schema",std::string{})!="RuneSchema.TraceJob.v1" || !data.value("enabled",true))continue;
            if(!data.is_object())throw std::runtime_error("trace job must be an object");
            static const std::set<std::string> allowed{"schema","id","enabled","maxEvents",
                "classContains","functionContains","consoleEvents"};
            for(const auto& [key,value]:data.items())if(!allowed.contains(key))
                throw std::runtime_error("unknown trace job field: "+key);
            const auto strings=[&](const char* key){
                std::vector<std::string> result;
                if(data.contains(key)&&!data.at(key).is_array())throw std::runtime_error(std::string(key)+" must be an array");
                if(data.contains(key))for(const auto& value:data.at(key)) {
                    if(!value.is_string()||value.get<std::string>().empty())throw std::runtime_error(std::string(key)+" must contain non-empty strings");
                    result.push_back(value.get<std::string>());
                }
                return result;
            };
            add(data.at("id").get<std::string>(),strings("classContains"),
                strings("functionContains"),data.value("maxEvents",256u),
                data.value("consoleEvents",false));
        }catch(const std::exception& error) {
            PS::Log<LogLevel::Error>(STR("[TRACE-JOB][REJECTED][FILE:{}] {}.\n"),
                entry.path().wstring(),PS::ToWideSafe(error.what()));
        }
        if(!m_traceJobs.empty())PS::Log<LogLevel::Normal>(STR("[TRACE-JOB][READY] {} JSON job{} armed; events export under runtime/live/jobs/exports.\n"),
            m_traceJobs.size(),m_traceJobs.size()==1?STR(""):STR("s"));
    }

    void DragonWildsRawTableLoader::RegisterTraceJobs()
    {
        if(m_traceJobCallbackId!=Hook::ERROR_ID||m_traceJobs.empty())return;
        const auto directory=PS::HostServices::ExportsDirectory();
        m_traceExports=std::make_unique<PS::DeferredTraceExport>(
            [directory](const std::string& id,const nlohmann::json& snapshot){PS::ConfigFiles::Write(directory/("TraceJob-"+id+".json"),snapshot.dump(2));},
            [](const std::string& id,const std::string& error){PS::Log<LogLevel::Error>(STR("[TRACE-JOB][{}][EXPORT-FAILED] {}; repeated failures are suppressed. Check export storage; no game data was modified.\n"),PS::ToWideSafe(id),PS::ToWideSafe(error));});
        m_traceJobsRemaining.store(m_traceJobs.size(),std::memory_order_relaxed);
        Hook::FCallbackOptions options{};
        options.OwnerModName=TEXT("RuneSchema");
        options.HookName=TEXT("JsonTraceJobRunner");
        m_traceJobCallbackId=Hook::RegisterProcessEventPostCallback(
            [this](Hook::TCallbackIterationData<void>&,UObject* source,UFunction* function,void*) {
                PS::DeferredHookCleanup::Scope cleanupScope;
                if(m_traceJobCallbackId==Hook::ERROR_ID)return;
                if(!m_traceJobsRemaining.load(std::memory_order_relaxed)){
                    PS::DeferredHookCleanup::Retire(std::exchange(m_traceJobCallbackId,Hook::ERROR_ID));
                    return;
                }
                try { TraceJobEvent(source,function); }
                catch(const std::exception& error) {
                    std::lock_guard lock(m_traceJobMutex);
                    if(!m_traceJobFailureReported) {
                        m_traceJobFailureReported=true;
                        PS::Log<LogLevel::Error>(STR("[TRACE-JOB][RUNNER-FAILED] {}; further callback failures are suppressed.\n"),
                            PS::ToWideSafe(error.what()));
                    }
                }
            },options);
        if(m_traceJobCallbackId==Hook::ERROR_ID)
            PS::Log<LogLevel::Warning>(TEXT("[TRACE-JOB] ProcessEvent callback registration was unavailable.\n"));
        else
            PS::Log<LogLevel::Normal>(TEXT("[TRACE-JOB] JSON ProcessEvent runner armed.\n"));
    }

    void DragonWildsRawTableLoader::FlushTraceJob(TraceJob& job,bool complete) noexcept
    {
        if(!job.Dirty)return;
        try {
            const nlohmann::json result={{"schema","RuneSchema.TraceJobResult.v1"},{"id",job.Id},
                {"complete",complete||job.Events.size()>=job.MaxEvents},{"eventCount",job.Events.size()},
                {"maxEvents",job.MaxEvents},{"events",job.Events}};
            if(!m_traceExports)throw std::runtime_error("Trace export worker unavailable");
            m_traceExports->Submit(job.Id,result);
            job.Dirty=false;
        } catch(const std::exception& error) {
            PS::Log<LogLevel::Error>(STR("[TRACE-JOB][{}][EXPORT-FAILED] {}.\n"),
                PS::ToWideSafe(job.Id.c_str()),PS::ToWideSafe(error.what()));
        }
    }

    void DragonWildsRawTableLoader::TraceJobEvent(UObject* source,UFunction* function)
    {
        if(!m_traceJobsRemaining.load(std::memory_order_relaxed)||!source||!function||!source->GetClassPrivate())return;
        const auto classPath=RC::to_string(source->GetClassPrivate()->GetPathName());
        const auto functionPath=RC::to_string(function->GetPathName());
        std::lock_guard lock(m_traceJobMutex);
        for(auto& job:m_traceJobs) {
            if(job.Seen.size()>=job.MaxEvents)continue;
            const auto matches=[](const std::string& haystack,const std::vector<std::string>& needles) {
                return needles.empty()||std::ranges::any_of(needles,[&](const auto& needle){return haystack.find(needle)!=std::string::npos;});
            };
            if(!matches(classPath,job.ClassContains)||!matches(functionPath,job.FunctionContains))continue;
            const auto signature=classPath+"|"+functionPath;
            if(job.Seen.size()>=job.MaxEvents||!job.Seen.insert(signature).second)continue;
            job.Events.push_back({{"object",RC::to_string(source->GetPathName())},
                {"class",classPath},{"function",functionPath}});
            job.Dirty=true;
            if(job.Seen.size()>=job.MaxEvents)m_traceJobsRemaining.fetch_sub(1,std::memory_order_relaxed);
            if(job.ConsoleEvents)PS::Log<LogLevel::Normal>(STR("[TRACE-JOB][{}][EVENT] object='{}' class='{}' function='{}'.\n"),
                PS::ToWideSafe(job.Id.c_str()),source->GetPathName(),source->GetClassPrivate()->GetPathName(),function->GetPathName());
            if(job.Events.size()==1||job.Events.size()%64==0||job.Events.size()>=job.MaxEvents)
                FlushTraceJob(job,job.Events.size()>=job.MaxEvents);
        }
    }

    void DragonWildsRawTableLoader::OnDatatableSerialized(RC::Unreal::UDataTable* datatable)
    {
        if (!datatable) return;
        const bool composite = datatable->GetClassPrivate() == UECustom::UCompositeDataTable::StaticClass();
        if(composite&&m_compositesKnown&&m_composites.size()<4096)m_composites.emplace_back(datatable);
        // No rule applies before finalization, and afterwards only to listed
        // target names; every other table returns before any string is built.
        if(!m_targetNamesReady||!m_targetNames.contains(datatable->GetNamePrivate()))return;
        ApplyCookedTableExtensions(datatable);

        if (composite)
        {
            auto compositeDatatable = static_cast<UECustom::UCompositeDataTable*>(datatable);
            Apply(compositeDatatable);
        }
        else
        {
            Apply(datatable->GetName(), datatable);
        }
        const RC::StringType path=datatable->GetPathName();
        if(m_tableDataMap.contains(path))
            Apply(path,datatable);
        ApplyRegistryPatches(datatable);
    }

    void DragonWildsRawTableLoader::AddTargetNames()
    {
        using View=std::basic_string_view<RC::StringType::value_type>;
        const auto add=[this](View target) {
            const auto name=LoaderBootCache::ObjectName(target);
            if(!name.empty())m_targetNames.insert(FName(RC::StringType(name).c_str(),FNAME_Add));
        };
        for(const auto& [target,unused]:m_tableDataMap)add(target);
        for(const auto& definition:m_cookedTables)add(RC::to_generic_string(definition.Target));
        for(const auto& patch:m_registryPlan)if(patch.TargetSpec.Kind==RegistryPatch::TargetKind::DataTable)
            add(RC::to_generic_string(!patch.TargetSpec.ObjectPath.empty()?patch.TargetSpec.ObjectPath:patch.TargetSpec.ShortName));
        m_targetNamesReady=true;
    }

    void DragonWildsRawTableLoader::IndexRegistryPlan()
    {
        m_registryPatchesByPath.clear();m_registryPatchesByName.clear();
        for(std::size_t index=0;index<m_registryPlan.size();++index){
            const auto& target=m_registryPlan[index].TargetSpec;
            if(target.Kind!=RegistryPatch::TargetKind::DataTable)continue;
            // Mirrors ApplyRegistryPatches: an object path, when given, is the only match.
            if(!target.ObjectPath.empty())m_registryPatchesByPath[target.ObjectPath].push_back(index);
            else m_registryPatchesByName[target.ShortName].push_back(index);
        }
    }

    void DragonWildsRawTableLoader::ApplyCookedTableExtensions(UDataTable* only)
    {
        if(m_importingCookedTables||m_cookedTables.empty()||!PS::PSConfig::Get()->IsLoaderEnabled("raw"))return;
        m_importingCookedTables=true;struct Reset {bool& Value;~Reset(){Value=false;}} reset{m_importingCookedTables};
        const auto resolve=[](const std::string& path)->UDataTable*{
            auto* object=UECustom::UObjectGlobals::StaticFindObject(nullptr,nullptr,RC::to_generic_string(path).c_str(),false);
            if(!object){UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(RC::to_generic_string(path))};object=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);}
            if(!object||!object->IsA(UDataTable::StaticClass())||RC::to_string(object->GetPathName())!=path
                ||object->IsA(UECustom::UCompositeDataTable::StaticClass()))throw std::runtime_error("Cooked table extensions require exact plain DataTables; target an editable leaf instead of a composite");
            return static_cast<UDataTable*>(object);
        };
        const auto serializedPath=only?RC::to_string(only->GetPathName()):std::string{};
        for(const auto& definition:m_cookedTables){
            if(only&&serializedPath!=definition.Target)continue;
            try{
                auto* source=resolve(definition.Source);auto* target=only?only:resolve(definition.Target);
                if(!target||target->IsA(UECustom::UCompositeDataTable::StaticClass()))throw std::runtime_error("Cooked table target must be an editable plain DataTable");
                auto& prior=m_cookedTableImports[{definition.Source,definition.Target}];
                if(prior.Source.Get()==source&&prior.Target.Get()==target)continue;
                auto* rowType=source->GetRowStruct().Get();
                if(!rowType||rowType!=target->GetRowStruct().Get()||rowType->GetPropertiesSize()<=0||rowType->GetPropertiesSize()>1024*1024)
                    throw std::runtime_error("Source and target must share the exact bounded native row struct");
                const auto count=source->GetRowMap().Num();if(count<0||count>4096)throw std::runtime_error("Cooked source table exceeds its 4096-row limit");
                if(count&&rowType->GetPropertiesSize()>(16*1024*1024)/count)throw std::runtime_error("Cooked row staging exceeds its 16 MiB inline-data budget");
                std::vector<FProperty*> properties;
                for(auto* property:TFieldRange<FProperty>(rowType,EFieldIterationFlags::Default)){
                    if(!ReflectedContract::Fits(property,rowType->GetPropertiesSize()))throw std::runtime_error("Cooked table row property is outside its struct");
                    properties.push_back(property);
                }
                struct Row {FName Name;std::unique_ptr<FManagedStruct> Data;};std::vector<Row> prepared;std::size_t conflicts=0;
                for(const auto& [name,bytes]:source->GetRowMap()){
                    if(!bytes)throw std::runtime_error("Cooked source table has a null row");
                    if(target->FindRowUnchecked(name)){++conflicts;continue;}
                    auto copy=std::make_unique<FManagedStruct>(rowType);
                    for(auto* property:properties)property->CopyCompleteValue_InContainer(copy->GetData(),bytes);
                    prepared.push_back({name,std::move(copy)});
                }
                std::vector<FName> added;added.reserve(prepared.size());
                try{
                    for(const auto& row:prepared){
                        if(target->FindRowUnchecked(row.Name))throw std::runtime_error("Cooked table changed before row import");
                        target->AddRow(row.Name,*reinterpret_cast<FTableRowBase*>(row.Data->GetData()));added.push_back(row.Name);
                        auto* actual=target->FindRowUnchecked(row.Name);if(!actual)throw std::runtime_error("Cooked row was not registered");
                        for(auto* property:properties)if(!property->Identical_InContainer(actual,row.Data->GetData(),0))throw std::runtime_error("Cooked row copy verification failed");
                    }
                }catch(...){for(const auto& name:added)target->RemoveRow(name);throw;}
                prior.Source.Assign(source);prior.Target.Assign(target);
                PS::Log<LogLevel::Normal>(STR("[COOKED-TABLE][ADDED] owner='{}' source='{}' target='{}' rows={} existing_preserved={}; JSON edits follow.\n"),
                    PS::ToWideSafe(definition.Owner),PS::ToWideSafe(definition.Source),PS::ToWideSafe(definition.Target),added.size(),conflicts);
            }catch(const std::exception& error){PS::Log<LogLevel::Warning>(STR("[RS-RAW-004] [COOKED-TABLE][REJECTED] owner='{}' source='{}' target='{}': {}; other table extensions continue.\n"),
                PS::ToWideSafe(definition.Owner),PS::ToWideSafe(definition.Source),PS::ToWideSafe(definition.Target),PS::ToWideSafe(error.what()));}
        }
    }

    void DragonWildsRawTableLoader::LoadAndApplyRawTargets()
    {
        std::vector<std::string> paths;
        for(const auto& [target,_]:m_tableDataMap)
        {
            const auto path=RC::to_string(target);
            if(path.starts_with('/') && path.find('.')!=std::string::npos)
                paths.push_back(path);
            else for(auto* table:GetDatatablesByName(path))Apply(target,table);
        }
        std::ranges::sort(paths);
        paths.erase(std::unique(paths.begin(),paths.end()),paths.end());
        for(const auto& path:paths)try
        {
            auto* object=UECustom::UObjectGlobals::StaticFindObject(
                nullptr,nullptr,RC::to_generic_string(path).c_str(),false);
            if(!object)
            {
                UECustom::TSoftObjectPtr<UObject> soft{
                    UECustom::FSoftObjectPath(RC::to_generic_string(path))};
                object=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
            }
            if(!object||!object->IsA(UDataTable::StaticClass())||RC::to_string(object->GetPathName())!=path)
                throw std::runtime_error("target did not resolve to UDataTable");
            // The per-object cursor also covers synchronous Serialize callbacks.
            auto* table=static_cast<UDataTable*>(object);
            Apply(RC::to_generic_string(path),table);
        }
        catch(const std::exception& error)
        {
            // The same unresolved target may have several distinct requesting mods.
            // Preserve each known origin rather than attributing it to one arbitrarily.
            std::set<std::pair<std::string,std::string>> origins;
            const auto found=m_tableDataMap.find(RC::to_generic_string(path));
            if(found!=m_tableDataMap.end())
                for(const auto& item:found->second)origins.emplace(item.ModId,item.Source);
            if(origins.empty())origins.emplace(std::string{},std::string{});
            bool anyStructured=false;
            for(const auto& [owner,file]:origins){
                const PS::StructuredDiagnosticB2::Provenance provenance{
                    owner,file,path,PS::StructuredDiagnosticB2::NewOperationId("raw-target")};
                anyStructured=PS::StructuredDiagnosticB3::Report("RS-RAW-002","Error","Failed",
                    "RawTableLoader","Raw patch target is not an available DataTable",
                    std::string("The specified DataTable target could not be prepared: ")+error.what(),
                    provenance,"Resolution")||anyStructured;
            }
            if(!anyStructured)PS::Log<LogLevel::Error>(STR("Raw DataTable target '{}' was not applied: {}. Other tables continue.\n"),
                RC::to_generic_string(path),PS::ToWideSafe(error.what()));
        }
    }

    bool DragonWildsRawTableLoader::ProfileAllows(const RegistryPatch::Patch& patch) const
    {
        using enum RegistryPatch::Operation;
        if(patch.Profile=="dragonwilds.characterCustomization.v1") {
            const auto& path=patch.TargetSpec.ObjectPath;
            const auto table=patch.TargetSpec.Kind==RegistryPatch::TargetKind::DataTable&&patch.Op==AddRow&&
                (path==CharacterCustomization::HairZones||path==CharacterCustomization::HairPresets);
            const auto menu=patch.TargetSpec.Kind==RegistryPatch::TargetKind::ClassDefaultObject&&patch.Op==AppendUnique&&
                path==CharacterCustomization::CharacterOptions&&patch.Property=="CharacterOptions[HairPreset].OptionData";
            return table||menu;
        }
        if(patch.Profile=="dragonwilds.dataTableOwnedRows.v1")
            return patch.TargetSpec.Kind==RegistryPatch::TargetKind::DataTable&&patch.Op!=PatchExistingRow&&patch.Op<=MergeOwnedRow;
        if(patch.Profile=="dragonwilds.dataTablePatch.v1")
            return patch.TargetSpec.Kind==RegistryPatch::TargetKind::DataTable&&patch.Op==PatchExistingRow&&
                !patch.TargetSpec.ExpectedRowStruct.empty()&&patch.Preconditions.is_object()&&patch.Preconditions.contains("requiredProperties");
        return false;
    }

    void DragonWildsRawTableLoader::LoadAndApplyRegistryTargets()
    {
        std::vector<std::string> paths;
        for(const auto& patch:m_registryPlan)if(patch.TargetSpec.Kind==RegistryPatch::TargetKind::DataTable&&!patch.TargetSpec.ObjectPath.empty()&&
            std::ranges::find(paths,patch.TargetSpec.ObjectPath)==paths.end())paths.push_back(patch.TargetSpec.ObjectPath);
        for(const auto& path:paths)try {
            auto* object=UECustom::UObjectGlobals::StaticFindObject(nullptr,nullptr,RC::to_generic_string(path).c_str(),false);
            if(!object){UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(RC::to_generic_string(path))};object=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);}
            if(!object||!object->IsA(UDataTable::StaticClass()))throw std::runtime_error("target did not resolve to UDataTable: "+path);
            ApplyRegistryPatches(static_cast<UDataTable*>(object));
        }catch(const std::exception& error){PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][TARGET] {} could not be prepared: {}.\n"),RC::to_generic_string(path),PS::ToWideSafe(error.what()));}
        ApplyObjectRegistryPatches();
    }

    void DragonWildsRawTableLoader::ApplyObjectRegistryPatches()
    {
        for(const auto& patch:m_registryPlan)try {
            if(m_appliedRegistryPatches.contains(patch.CanonicalId)||patch.TargetSpec.Kind==RegistryPatch::TargetKind::DataTable)continue;
            if(!ProfileAllows(patch))throw std::runtime_error("capability profile rejected the object target or operation");
            if(std::ranges::any_of(patch.DependsOn,[&](const auto& dependency){
                const auto found=std::ranges::find_if(m_registryPlan,[&](const auto& candidate){return candidate.Owner==patch.Owner&&candidate.Id==dependency;});
                return found==m_registryPlan.end()||!m_appliedRegistryPatches.contains(found->CanonicalId);
            }))
                throw std::runtime_error("a required operation was not committed");
            auto* asset=UECustom::UObjectGlobals::StaticFindObject(nullptr,nullptr,RC::to_generic_string(patch.TargetSpec.ObjectPath).c_str(),false);
            if(!asset){UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(RC::to_generic_string(patch.TargetSpec.ObjectPath))};asset=UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);}
            if(!asset)throw std::runtime_error("object target could not be loaded");
            UObject* target=asset;
            if(patch.TargetSpec.Kind==RegistryPatch::TargetKind::ClassDefaultObject) {
                if(!asset->IsA(UClass::StaticClass()))throw std::runtime_error("classDefaultObject target did not resolve to UClass");
                target=static_cast<UClass*>(asset)->GetClassDefaultObject().Get();if(!target)throw std::runtime_error("class default object is unavailable");
            }

            // v1 exposes one narrowly allowlisted reflected collection. Resolve
            // the map by its declared name, with a structural fallback for game
            // builds that renamed the outer field but retained the native shape.
            FMapProperty* options=PropertyHelper::GetPropertyByName<FMapProperty>(target->GetClassPrivate(),TEXT("CharacterOptions"));
            if(!options)for(FProperty* field=target->GetClassPrivate()->GetPropertyLink();field;field=field->GetPropertyLinkNext()) {
                auto* candidate=PropertyHelper::CastProperty<FMapProperty>(field);if(!candidate)continue;
                auto* valueStruct=PropertyHelper::CastProperty<FStructProperty>(candidate->GetValueProp());
                if(valueStruct&&PropertyHelper::GetPropertyByName<FArrayProperty>(valueStruct->GetStruct().Get(),TEXT("OptionData"))){options=candidate;break;}
            }
            if(!options)throw std::runtime_error("character-option map layout was not found");
            auto* keyProperty=options->GetKeyProp();auto* valueProperty=PropertyHelper::CastProperty<FStructProperty>(options->GetValueProp());
            if(!keyProperty||!valueProperty)throw std::runtime_error("character-option map key/value layout changed");
            const auto keySize=keyProperty->GetSize();const auto keyAlign=keyProperty->GetMinAlignment();
            if(keySize<=0||keyAlign<=0||(keyAlign&(keyAlign-1)))throw std::runtime_error("character-option map key layout is invalid");
            void* key=FMemory::Malloc(keySize,keyAlign);if(!key)throw std::bad_alloc();keyProperty->InitializeValue(key);
            struct KeyGuard{FProperty* Property;void* Data;~KeyGuard(){if(Data){Property->DestroyValue(Data);FMemory::Free(Data);}}} keyGuard{keyProperty,key};
            PropertyHelper::CopyJsonValueToContainer(key,keyProperty,"HairPreset");
            void* category=nullptr;UECustom::FScriptMapHelper map(options,options->ContainerPtrToValuePtr<void>(target));
            map.ForEachPair([&](void* candidateKey,void* value){if(!category&&keyProperty->Identical(candidateKey,key))category=value;});
            if(!category)throw std::runtime_error("HairPreset character-option category is missing");
            auto* arrayProperty=PropertyHelper::GetPropertyByName<FArrayProperty>(valueProperty->GetStruct().Get(),TEXT("OptionData"));
            if(!arrayProperty)throw std::runtime_error("HairPreset OptionData array is missing");
            auto* elementStruct=PropertyHelper::CastProperty<FStructProperty>(arrayProperty->GetInner());if(!elementStruct)throw std::runtime_error("HairPreset OptionData element is not a struct");
            auto* handleProperty=PropertyHelper::GetPropertyByName<FStructProperty>(elementStruct->GetStruct().Get(),TEXT("DataHandle"));
            auto* rowNameProperty=handleProperty?PropertyHelper::GetPropertyByName<FNameProperty>(handleProperty->GetStruct().Get(),TEXT("RowName")):nullptr;
            if(!handleProperty||!rowNameProperty)throw std::runtime_error("HairPreset option identity layout changed");
            const auto wanted=patch.Identity.value("value","");if(wanted.empty())throw std::runtime_error("appendUnique identity is missing");
            UECustom::FScriptArrayHelper array(arrayProperty->ContainerPtrToValuePtr<void>(category),arrayProperty);void* templateValue=nullptr;bool exists=false;
            array.ForEachElement([&](void* element){if(!templateValue)templateValue=element;auto* handle=handleProperty->ContainerPtrToValuePtr<void>(element);auto* name=rowNameProperty->ContainerPtrToValuePtr<FName>(handle);if(name&&RC::to_string(name->ToString())==wanted)exists=true;});
            if(exists){m_appliedRegistryPatches.insert(patch.CanonicalId);continue;}
            if(!templateValue)throw std::runtime_error("HairPreset category has no structural template element");
            UECustom::FManagedValue prepared;array.InitializeValue(prepared);
            arrayProperty->GetInner()->CopySingleValue(prepared.GetData(),templateValue);
            auto values=ResolveRegistryValue(patch.Value,patch);
            if(values.value("BodyTypeCompatability","")=="both")values["BodyTypeCompatability"]="Both";
            else if(values.value("BodyTypeCompatability","")=="male")values["BodyTypeCompatability"]="Male";
            else if(values.value("BodyTypeCompatability","")=="female")values["BodyTypeCompatability"]="Female";
            if(values.contains("FaceTypeCompatibility")&&values["FaceTypeCompatibility"]=="all")values["FaceTypeCompatibility"]=-1;
            if(values.contains("EyeTypeCompatibility")&&values["EyeTypeCompatibility"]=="all")values["EyeTypeCompatibility"]=-1;
            for(const auto& [field,value]:values.items()){auto* property=PropertyHelper::GetPropertyByName(elementStruct->GetStruct().Get(),RC::to_generic_string(field));if(!property)throw std::runtime_error("HairPreset option property is missing: "+field);PropertyHelper::CopyJsonValueToContainer(prepared.GetData(),property,value);}
            array.Add(prepared);m_appliedRegistryPatches.insert(patch.CanonicalId);
            PS::Log<LogLevel::Normal>(STR("[REGISTRY-PATCH][COMMITTED][{}] Added unique HairPreset option '{}'.\n"),RC::to_generic_string(patch.Transaction),RC::to_generic_string(wanted));
        }catch(const std::exception& error){PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][OBJECT][{}] Object operation was not committed: {}.\n"),RC::to_generic_string(patch.CanonicalId),PS::ToWideSafe(error.what()));}
    }

    nlohmann::json DragonWildsRawTableLoader::ResolveRegistryValue(const nlohmann::json& value, const RegistryPatch::Patch& patch) const
    {
        if(value.is_array()){auto result=nlohmann::json::array();for(const auto& item:value)result.push_back(ResolveRegistryValue(item,patch));return result;}
        if(!value.is_object())return value;
        if(value.contains("$ref")) {
            const auto reference=value.at("$ref").get<std::string>();const auto prefix=std::string("patch:");const auto separator=reference.find('#');
            if(!reference.starts_with(prefix)||separator==std::string::npos)throw std::runtime_error("invalid cross-patch reference");
            const auto id=reference.substr(prefix.size(),separator-prefix.size());const auto field=reference.substr(separator+1);
            const auto found=std::ranges::find_if(m_registryPlan,[&](const auto& candidate){return candidate.Owner==patch.Owner&&candidate.Id==id;});
            if(found==m_registryPlan.end()||field!="rowName")throw std::runtime_error("unresolved cross-patch reference");
            const auto name=found->Row.value("name","");return name=="auto"?RegistryPatch::StableRowName("RS_ROW",found->CanonicalId):name;
        }
        if(value.contains("$type")) {
            const auto type=value.at("$type").get<std::string>();
            if(type=="softObject"||type=="softClass")return value.at("path");
            if(type=="enum"||type=="name")return value.at("value");
            if(type=="text")return value.value("source","");
            if(type=="dataTableRowHandle")return nlohmann::json{{"DataTable",value.at("table")},{"RowName",ResolveRegistryValue(value.at("row"),patch)}};
            throw std::runtime_error("unsupported tagged registry value");
        }
        auto result=nlohmann::json::object();for(const auto& [key,item]:value.items())result[key]=ResolveRegistryValue(item,patch);return result;
    }

    void DragonWildsRawTableLoader::ApplyRegistryPatches(UDataTable* datatable)
    {
        if(!datatable||m_registryPlan.empty())return;const auto tablePath=RC::to_string(datatable->GetPathName());const auto tableName=RC::to_string(datatable->GetName());
        // Only the patches indexed under this table's path or name can match.
        std::vector<std::size_t> indices;
        if(const auto found=m_registryPatchesByPath.find(tablePath);found!=m_registryPatchesByPath.end())indices.insert(indices.end(),found->second.begin(),found->second.end());
        if(const auto found=m_registryPatchesByName.find(tableName);found!=m_registryPatchesByName.end())indices.insert(indices.end(),found->second.begin(),found->second.end());
        if(indices.empty())return;
        std::ranges::sort(indices);
        // One registry lookup per short name for this table, however many patches share it.
        std::unordered_map<std::string,std::vector<UDataTable*>> tablesByName;
        std::map<std::string,std::vector<const RegistryPatch::Patch*>> transactions;
        for(const auto index:indices) {
            const auto& patch=m_registryPlan[index];
            if(m_appliedRegistryPatches.contains(patch.CanonicalId)||patch.TargetSpec.Kind!=RegistryPatch::TargetKind::DataTable)continue;
            bool matches=!patch.TargetSpec.ObjectPath.empty()?patch.TargetSpec.ObjectPath==tablePath:patch.TargetSpec.ShortName==tableName;
            if(!matches)continue;
            if(!patch.TargetSpec.ShortName.empty()) {
                auto named=tablesByName.find(patch.TargetSpec.ShortName);
                if(named==tablesByName.end())named=tablesByName.emplace(patch.TargetSpec.ShortName,GetDatatablesByName(patch.TargetSpec.ShortName)).first;
                auto candidates=named->second;std::erase_if(candidates,[&](auto* item){const auto path=RC::to_string(item->GetPathName());
                    if(!patch.TargetSpec.ExpectedRowStruct.empty()&&RC::to_string(item->GetRowStruct()->GetPathName())!=patch.TargetSpec.ExpectedRowStruct)return true;
                    return !patch.TargetSpec.SearchRoots.empty()&&std::ranges::none_of(patch.TargetSpec.SearchRoots,[&](const auto& root){return path.starts_with(root);});});
                if(candidates.size()!=1){PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][AMBIGUOUS] '{}': {} matching DataTables; use objectPath.\n"),RC::to_generic_string(patch.TargetSpec.ShortName),candidates.size());continue;}
            }
            transactions[patch.Owner+":"+patch.Transaction].push_back(&patch);
        }
        for(const auto& [transaction,patches]:transactions)try {
            struct Prepared{const RegistryPatch::Patch* Patch{};FName Name;std::unique_ptr<FManagedStruct> Data;bool Existing=false;};std::vector<Prepared> prepared;
            auto* rowStruct=datatable->GetRowStruct().Get();if(!rowStruct)throw std::runtime_error("target DataTable has no row struct");
            for(const auto* patch:patches) {
                if(!ProfileAllows(*patch))throw std::runtime_error("capability profile rejected the target or operation");
                if(!patch->TargetSpec.ExpectedRowStruct.empty()&&RC::to_string(rowStruct->GetPathName())!=patch->TargetSpec.ExpectedRowStruct)throw std::runtime_error("target row struct differs from expectedRowStruct");
                if(patch->Preconditions.is_object()&&patch->Preconditions.contains("requiredProperties"))for(const auto& [name,type]:patch->Preconditions.at("requiredProperties").items()) {
                    auto* property=PropertyHelper::GetPropertyByName(rowStruct,RC::to_generic_string(name));if(!property)throw std::runtime_error("required reflected property is missing: "+name);
                    const auto actual=PropertyHelper::GetPropertyTypeAsUTF8String(property);if(type.is_string()&&actual.find(type.get<std::string>())==std::string::npos)throw std::runtime_error("required reflected property changed type: "+name);
                }
                if(!patch->Row.is_object()||!patch->Row.contains("values")||!patch->Row.at("values").is_object())throw std::runtime_error("row requires values");
                auto name=patch->Row.value("name","");if(name=="auto")name=RegistryPatch::StableRowName("RS_ROW",patch->CanonicalId);if(name.empty())throw std::runtime_error("row name is empty");
                const FName rowName(RC::to_generic_string(name),FNAME_Add);auto* existing=datatable->FindRowUnchecked(rowName);const auto ownerKey=tablePath+":"+name;const auto owned=m_ownedRows.find(ownerKey);
                using enum RegistryPatch::Operation;
                if(existing&&(patch->Op==AddRow||patch->Op==CopyRow)) {if(owned!=m_ownedRows.end()&&owned->second==std::pair{patch->Owner,patch->Digest}){m_appliedRegistryPatches.insert(patch->CanonicalId);continue;}throw std::runtime_error("row already exists with different or external ownership: "+name);}
                if(existing&&(patch->Op==UpsertOwnedRow||patch->Op==MergeOwnedRow)&&(owned==m_ownedRows.end()||owned->second.first!=patch->Owner))throw std::runtime_error("owned-row update refused external row: "+name);
                if(!existing&&patch->Op==PatchExistingRow)throw std::runtime_error("patchExistingRow target is missing: "+name);
                auto data=std::make_unique<FManagedStruct>(rowStruct);void* sourceRow=existing;
                if(patch->Row.contains("template")) {const auto templateName=patch->Row.at("template").value("rowName","");sourceRow=datatable->FindRowUnchecked(FName(RC::to_generic_string(templateName),FNAME_Find));if(!sourceRow)throw std::runtime_error("template row is missing: "+templateName);}
                if(sourceRow)rowStruct->CopyScriptStruct(data->GetData(),sourceRow);
                auto values=ResolveRegistryValue(patch->Row.at("values"),*patch);
                if(values.contains("ZoneStyleIndex")&&values.at("ZoneStyleIndex").is_string()&&values.at("ZoneStyleIndex")=="auto") {
                    auto* number=CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(rowStruct,TEXT("ZoneStyleIndex")));if(!number||!number->IsInteger())throw std::runtime_error("ZoneStyleIndex is not an integer property");
                    std::set<int64> used;for(const auto& [unused,row]:datatable->GetRowMap())used.insert(number->GetSignedIntPropertyValue(number->ContainerPtrToValuePtr<void>(row)));
                    int64 next=0;while(used.contains(next))++next;values["ZoneStyleIndex"]=next;
                }
                for(const auto& [field,value]:values.items()) {auto* property=PropertyHelper::GetPropertyByName(rowStruct,RC::to_generic_string(field));if(!property)throw std::runtime_error("row property is missing: "+field);PropertyHelper::CopyJsonValueToContainer(data->GetData(),property,value);}
                prepared.push_back({patch,rowName,std::move(data),existing!=nullptr});
            }
            for(auto& item:prepared){datatable->AddRow(item.Name,*reinterpret_cast<FTableRowBase*>(item.Data->GetData()));const auto name=RC::to_string(item.Name.ToString());m_ownedRows[tablePath+":"+name]={item.Patch->Owner,item.Patch->Digest};m_appliedRegistryPatches.insert(item.Patch->CanonicalId);}
            if(!prepared.empty())PS::Log<LogLevel::Normal>(STR("[REGISTRY-PATCH][COMMITTED][{}] {} owned row operation{} applied to {}.\n"),RC::to_generic_string(transaction),prepared.size(),prepared.size()==1?STR(""):STR("s"),datatable->GetName());
        } catch(const std::exception& error){PS::Log<LogLevel::Error>(STR("[REGISTRY-PATCH][REJECTED][{}] No rows from this table transaction were committed: {}.\n"),RC::to_generic_string(transaction),PS::ToWideSafe(error.what()));}
    }

    RC::StringType DragonWildsRawTableLoader::Origin(const RawDefinition* definition)
    {
        if (!definition || (definition->ModId.empty() && definition->Source.empty())) return {};
        return STR("[MOD:") + RC::to_generic_string(definition->ModId) + STR("][FILE:") + RC::to_generic_string(definition->Source) + STR("] ");
    }

    void DragonWildsRawTableLoader::HandleFilters(const std::string& pattern, RC::Unreal::UDataTable* datatable, const nlohmann::json& data, LoadResult& outResult,
        const RawDefinition* definition)
    {
        // "*" keeps meaning every row; any other key is a case-insensitive row-name glob.
        const bool allRows = PS::RowNameGlob::MatchesAll(pattern);
        const auto selected = [&](const FName& key) { return allRows || PS::RowNameGlob::Matches(pattern, RC::to_string(key.ToString())); };
        try
        {
            if (data.is_null())
            {
                if (allRows)
                {
                    outResult.SuccessfulDeletions += datatable->GetRowMap().Num();
                    for (auto& [key, row] : datatable->GetRowMap()) outResult.Touched.push_back(key);
                    datatable->EmptyTable();
                }
                else
                {
                    std::vector<FName> doomed;
                    for (auto& [key, row] : datatable->GetRowMap()) if (selected(key)) doomed.push_back(key);
                    for (const auto& key : doomed) { datatable->RemoveRow(key); outResult.SuccessfulDeletions++; outResult.Touched.push_back(key); }
                }
            }
            else
            {
                if (!data.is_object()) throw std::runtime_error("wildcard value must be an object or null");
                PS::WildcardFilters wildcardFilters;
                if (data.contains("$Filters"))
                {
                    wildcardFilters.Parse(data.at("$Filters"), datatable->GetRowStruct().Get());
                }

                for (auto& [key, row] : datatable->GetRowMap())
                {
                    if (!selected(key)) continue;
                    // One bad row must not abort the rest of the sweep.
                    try
                    {
                        if ((wildcardFilters.IsEmpty() || wildcardFilters.Match(row))
                            && ModifyRowProperties(datatable, key, row, data, outResult, definition))
                        {
                            outResult.SuccessfulModifications++;
                            outResult.Touched.push_back(key);
                        }
                    }
                    catch (const std::exception& e)
                    {
                        outResult.ErrorCount++;
                        PS::Log<LogLevel::Error>(STR("{}Wildcard '{}' failed to edit Row '{}' in {}: {}; other rows continue.\n"),
                            Origin(definition), RC::to_generic_string(pattern), key.ToString(), datatable->GetNamePrivate().ToString(), PS::ToWideSafe(e.what()));
                    }
                }
            }
        }
        catch (const std::exception& e)
        {
            outResult.ErrorCount++;
            PS::Log<LogLevel::Error>(STR("{}Failed to do wildcard modification '{}' in {}: {}\n"),
                Origin(definition), RC::to_generic_string(pattern), datatable->GetNamePrivate().ToString(), PS::ToWideSafe(e.what()));
        }
    }

    void DragonWildsRawTableLoader::AddRow(RC::Unreal::UDataTable* datatable, const FName& rowName, const nlohmann::json& data, LoadResult& outResult,
        const RawDefinition* definition)
    {
        auto rowStruct = datatable->GetRowStruct().Get();
        FManagedStruct newRowData(rowStruct);

        try
        {
            if (ModifyRowProperties(datatable, rowName, newRowData.GetData(), data, outResult, definition))
            {
                datatable->AddRow(rowName, *reinterpret_cast<RC::Unreal::FTableRowBase*>(newRowData.GetData()));
                outResult.SuccessfulAdditions++;
                outResult.Touched.push_back(rowName);
            }
        }
        catch (const std::exception& e)
        {
            auto tableName = datatable->GetNamePrivate().ToString();
            outResult.ErrorCount++;
            PS::Log<LogLevel::Error>(STR("{}Failed to add Row '{}' in {}: {}\n"),
                Origin(definition), rowName.ToString(), tableName, PS::ToWideSafe(e.what()));
        }
    }

    void DragonWildsRawTableLoader::EditRow(RC::Unreal::UDataTable* datatable, const FName& rowName, uint8* row, const nlohmann::json& data, LoadResult& outResult,
        const RawDefinition* definition)
    {
        try
        {
            if (ModifyRowProperties(datatable, rowName, row, data, outResult, definition))
            {
                outResult.SuccessfulModifications++;
                outResult.Touched.push_back(rowName);
            }
        }
        catch (const std::exception& e)
        {
            auto tableName = datatable->GetNamePrivate().ToString();
            outResult.ErrorCount++;
            PS::Log<LogLevel::Error>(STR("{}Failed to edit Row '{}' in {}: {}\n"),
                Origin(definition), rowName.ToString(), tableName, PS::ToWideSafe(e.what()));
        }
    }

    void DragonWildsRawTableLoader::DeleteRow(RC::Unreal::UDataTable* datatable, const RC::Unreal::FName& rowName, LoadResult& outResult)
    {
        // Deleting an absent row is a no-op and is not counted as a deletion.
        if (!datatable->FindRowUnchecked(rowName)) return;
        datatable->RemoveRow(rowName);
        outResult.SuccessfulDeletions++;
        outResult.Touched.push_back(rowName);
    }

    bool DragonWildsRawTableLoader::ModifyRowProperties(RC::Unreal::UDataTable* datatable, const FName& rowName, void* rowPtr, const nlohmann::json& data,
                                                        LoadResult& outResult, const RawDefinition* definition)
    {
        if (!data.is_object())
        {
            throw std::runtime_error(std::format("Value for {} must be an object", RC::to_string(rowName.ToString())));
        }

        auto rowStruct = datatable->GetRowStruct().Get();
        bool wasRowModified = false;

        for (auto& [key, value] : data.items())
        {
            // Known row directives are not properties; an unknown "$Typo" is still reported below.
            if (key == "$Filters" || key == "$Append" || key == "$Comment" || key == "$PatchOnly")
            {
                continue;
            }

            auto keyWide = RC::to_generic_string(key);
            auto property = PropertyHelper::GetPropertyByName(rowStruct, keyWide);
            if (property)
            {
                PropertyHelper::CopyJsonValueToContainer(rowPtr, property, value);
                wasRowModified = true;
            }
            else
            {
                // Older hair-preset packs used Name as an author-facing label.
                // The current FHairPreset row schema no longer stores it; the
                // actual selectable label lives in CharacterOptions instead.
                // Keep this compatibility exception narrow so real schema
                // drift in every other field remains visible.
                const auto tablePath = RC::to_string(datatable->GetPathName());
                if (key == "Name"
                    && tablePath == CharacterCustomization::HairPresets)
                    continue;
                outResult.ErrorCount++;
                PS::Log<LogLevel::Warning>(STR("{}Property '{}' not found in Row '{}' in {}.\n"),
                    Origin(definition), keyWide, rowName.ToString(), datatable->GetNamePrivate().ToString());
            }
        }

        if (!data.contains("$Append"))
        {
            return wasRowModified;
        }

        auto& appendData = data.at("$Append");
        if (!appendData.is_object())
        {
            throw std::runtime_error("$Append must be an object");
        }

        for (auto& [arrayKey, items] : appendData.items())
        {
            if (!items.is_array())
            {
                throw std::runtime_error(std::format("$Append.{} must be an array", arrayKey));
            }

            auto arrayKeyWide = RC::to_generic_string(arrayKey);
            auto arrayProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(rowStruct, arrayKeyWide));

            if (!arrayProperty)
            {
                outResult.ErrorCount++;
                PS::Log<LogLevel::Warning>(STR("{}Append target '{}' not found or is not an array in Row '{}' in {}.\n"),
                    Origin(definition), arrayKeyWide, rowName.ToString(), datatable->GetNamePrivate().ToString());
                continue;
            }

            auto* array = arrayProperty->ContainerPtrToValuePtr<FScriptArray>(rowPtr);
            if (!array)
            {
                outResult.ErrorCount++;
                PS::Log<LogLevel::Warning>(STR("{}Append target '{}' has no array data in Row '{}' in {}.\n"),
                    Origin(definition), arrayKeyWide, rowName.ToString(), datatable->GetNamePrivate().ToString());
                continue;
            }

            UECustom::FScriptArrayHelper helper(array, arrayProperty);
            for (auto& item : items)
            {
                UECustom::FManagedValue value;
                helper.InitializeValue(value);

                PropertyHelper::CopyJsonValueToContainer(value.GetData(), arrayProperty->GetInner(), item);
                helper.Add(value);
                wasRowModified = true;
            }
        }

        return wasRowModified;
    }

    void DragonWildsRawTableLoader::AddToTableDataMap(const std::string& datatableName,
        const nlohmann::json& data,const std::string& modId,const std::string& source,
        const std::string& operationId)
    {
        m_tableDataMap[RC::to_generic_string(datatableName)].push_back({data,modId,source,operationId});
    }
}
