#include "Core/PersistencePruner.h"
#include "Core/CharacterLoadAudit.h"
#include "Core/LoadProtectionNotice.h"

#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "Core/AppearanceDefaults.h"
#include "Core/ConfigFiles.h"
#include "Core/SaveCleanup.h"
#include "Core/BorrowedCharacterLoad.h"
#include "Core/RSSavesKeptRecords.h"
#include "RSSavesVaultSettings.h"
#include "SaveCleanupAttribution.h"
#include "Runtime/PluginHost.h"
#include "Core/SaveRegistrySnapshot.h"
#include "Core/SavePruneBackup.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Utility/Logging.h"
#include "Utility/Config.h"
#include "Runtime/HostServices.h"
#include "Runtime/Storefront.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/Engine/UDataTable.hpp"
#include "Unreal/NameTypes.hpp"
#include "Unreal/UFunctionStructs.hpp"
#include "Unreal/UObject.hpp"

using namespace RC;
using namespace RC::Unreal;

namespace PS {
namespace {
bool ValidAppearanceReferenceWithCache(const std::string& tablePath,
    const std::string& rowName,
    std::unordered_map<std::string, UDataTable*>& tableCache)
{
    if (tablePath.empty() || rowName.empty()) return false;
    UDataTable* table = nullptr;
    if (const auto it = tableCache.find(tablePath); it != tableCache.end()) {
        table = it->second;
    } else {
        const auto path = RC::to_generic_string(tablePath);
        auto* object = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
            nullptr, nullptr, path.c_str(), false);
        if (!object) {
            UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(path)};
            object = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
        }
        if (object && object->IsA(UDataTable::StaticClass()))
            table = static_cast<UDataTable*>(object);
        tableCache.emplace(tablePath, table);
    }
    if (!table) return false;
    const FName row(RC::to_generic_string(rowName), FNAME_Find);
    return row != NAME_None && table->FindRowUnchecked(row);
}

void ReportValidatedSavedItems(const nlohmann::json& source,
    const SaveCleanup::RegistrySnapshot& registry)
{
    if (!PSConfig::Get()->IsDebugLoggingEnabled()) return;
    if (!source.contains("GameProgress")
        || !source.at("GameProgress").is_object()) return;
    const auto& game = source.at("GameProgress");
    std::set<std::pair<std::string, std::string>> reported;
    for (const auto* section : {"Inventory", "PersonalInventory", "Loadout"}) {
        if (!game.contains(section) || !game.at(section).is_object()) continue;
        for (const auto& entry : game.at(section).items()) {
            const auto& row = entry.value();
            if (!row.is_object() || (row.contains("ItemData")&&!row.at("ItemData").is_string())) continue;
            const auto id = row.value("ItemData", std::string{});
            if (id.empty() || !registry.Items.contains(id)
                || !reported.emplace(section, id).second) continue;
            Log<LogLevel::Verbose>(STR(
                "[PERSISTENCE-PRUNER][RESOLVED] Retaining {} persistence ID '{}' because it resolves in the applicable live registry. Origin is irrelevant (native, loaded pak, or RuneSchema loader).\n"),
                ToWideSafe(section), ToWideSafe(id.c_str()));
        }
    }
}

std::optional<nlohmann::json> ReadExternalBaseline()
{
    constexpr std::size_t MaximumDefaultBytes = 8 * 1024 * 1024;
    const auto path = HostServices::SettingsDirectory()
        / "defaults" / "default.json";
    try {
        auto document = nlohmann::json::parse(
            ConfigFiles::Read(path, MaximumDefaultBytes), nullptr, true, true);
        if (SaveCleanup::ClassifyCharacterDocument(document)
            == SaveCleanup::CharacterDocumentKind::Unsupported)
            throw std::runtime_error(
                "expected a native gameplay save or profile-only character document");
        Log<LogLevel::Normal>(STR(
            "[DEFAULT-RECOVERY][LOADED] Read the exact baseline file settings/defaults/default.json. No directory scan was performed.\n"));
        return document;
    } catch (const std::exception& error) {
        Log<LogLevel::Warning>(STR(
            "[DEFAULT-RECOVERY][FALLBACK] settings/defaults/default.json was unavailable or invalid: {}. Only the baked appearance profile remains available.\n"),
            ToWideSafe(error.what()));
        return std::nullopt;
    }
}
}

void PersistencePruner::PrepareForStartup() noexcept
{
    m_cleanupDeferredReported = false;
}

namespace {
thread_local SaveCleanup::BorrowedCharacterLoads<FString> loadBuffers;
std::string ReadCharacterText(const FString& text) {
    return RC::to_string(RC::StringType(*text));
}

struct PreparsedCharacterPayload {
    const FString* Target = nullptr;
    const std::string* Utf8 = nullptr;
    nlohmann::json* Parsed = nullptr;
};
thread_local PreparsedCharacterPayload* ActivePreparsedCharacter = nullptr;
}

void PersistencePruner::RestoreCharacterLoad(const void* context, const void* function, const void* parameters) noexcept {
    loadBuffers.Restore({context, function, parameters});
}

bool PersistencePruner::PruneBeforeCharacterLoad(
    UObject* context, UFunction* function, void* parameters)
{
    if (Storefront::IsDedicatedServer()) return false;
    if (!context || !function || !parameters) return false;

    // Optional cleanup must not inspect/copy a character payload while its
    // authority is unavailable. Leave the original native event untouched.
    const auto registry = SaveCleanup::ReadRegistry();
    const auto runtime=std::string(Storefront::MappingCachePlatform(Storefront::CurrentDetection()));
    std::filesystem::path backups;
    bool backupWork=false;
    try{backups=SavePruneBackup::Directory(runtime);backupWork=SaveBackups::Automatic(backups)||std::filesystem::exists(backups/"requests")||RSSavesVaultSettings::HasQueuedGamePassTransfers();}catch(const std::exception& error){Log<LogLevel::Warning>(STR("[RS-SAVE-005] Backup preferences unavailable: {}. Native load continues.\n"),ToWideSafe(error.what()));}
    if ((!registry || !registry->AnyCleanable())&&!backupWork) {
        if(!m_cleanupDeferredReported){m_cleanupDeferredReported=true;
            CodedLog<LogLevel::Warning>(Diagnostics::Id::PersistenceUncertified,STR(
                "[PERSISTENCE-PRUNER][DEFERRED] Awaiting certified registration; pending={} healthy={}. Non-blocking: native character loading continues; save unchanged.\n"),
                RegistryEnrollment::PendingCount(),RegistryEnrollment::Healthy());}
        return false;
    }
    m_cleanupDeferredReported=false;

    try {
        DragonWilds::ReflectedContract::Frame(function);
        FStrProperty* jsonProperty = nullptr;
        void* jsonAddress = nullptr;
        std::string currentUtf8;
        nlohmann::json currentParsed;
        for (auto* field : TFieldRange<FProperty>(
            function, EFieldIterationFlags::IncludeDeprecated)) {
            // A FString passed by const/reference is still an input. Only
            // genuine output-only fields are excluded, not reference inputs.
            if (!DragonWilds::ReflectedContract::Input(field,function)) continue;
            auto* stringField = CastField<FStrProperty>(field);
            if (!stringField || stringField->GetElementSize()!=sizeof(FString)) continue;
            auto* address = stringField->ContainerPtrToValuePtr<void>(parameters);
            const auto value = stringField->GetPropertyValue(address);
            const auto& chars=value.GetCharArray();
            if(chars.Num()<=1)continue;
            if(chars.Num()>32*1024*1024||!chars.GetData()||chars.GetData()[chars.Num()-1]!=0)
                throw std::runtime_error("character JSON string bounds invalid");
            auto utf8 = RC::to_string(RC::StringType(chars.GetData(),chars.Num()-1));
            if (utf8.find("\"GameProgress\"") == std::string::npos) continue;
            auto parsed = nlohmann::json::parse(utf8, nullptr, true, true);
            if (SaveCleanup::ClassifyCharacterDocument(parsed)
                != SaveCleanup::CharacterDocumentKind::Gameplay) continue;
            if (jsonProperty) throw std::runtime_error(
                "character load exposed more than one gameplay JSON parameter");
            jsonProperty = stringField;
            jsonAddress = address;
            currentUtf8 = std::move(utf8);
            currentParsed = std::move(parsed);
        }
        if (!jsonProperty) return false;
        // Work on the frame that native deserialization consumes. A temporary
        // copy must never produce a success receipt or retire kept records.
        auto& value = *jsonProperty->GetPropertyValuePtr(jsonAddress);
        const SaveCleanup::LoadFrame frame{context,function,parameters};
        const auto beforeChars=value.GetCharArray().Num();
        const auto started=GetTickCount64();
        bool payloadReplaced=false;
        if(CharacterLoadAudit::Token()&&!backups.empty())try{
            const auto guid=SaveBackups::Identity(currentParsed);
            if(!guid.empty()){
                if(SaveBackups::ApplyQueued(backups,currentUtf8,[&](const std::string& bytes){
                    FString restored(RC::to_generic_string(bytes).c_str());
                    if(RC::to_string(RC::StringType(*restored))!=bytes)throw std::runtime_error("Restored JSON did not survive native conversion");
                    loadBuffers.Publish(frame,value,restored,bytes,ReadCharacterText);
                    currentUtf8=bytes;
                    payloadReplaced=true;
                }))Log<LogLevel::Normal>(STR("[RS-SAVE-004] Selected character snapshot loaded once through the native save contract. Its prior payload is backed up; persistence waits for the game's next save.\n"));
                if(RSSavesVaultSettings::ApplyQueuedGamePassCharacter(RSSavesVaultSettings::J4SSavesRoot(),guid,currentUtf8,[&](const std::string& bytes){
                    FString restored(RC::to_generic_string(bytes).c_str());
                    if(RC::to_string(RC::StringType(*restored))!=bytes)throw std::runtime_error("Vault transfer JSON did not survive native conversion");
                    loadBuffers.Publish(frame,value,restored,bytes,ReadCharacterText);
                    currentUtf8=bytes;
                    payloadReplaced=true;
                }))Log<LogLevel::Normal>(STR("[RS-SAVE-004] Queued Recovery Vault transfer applied once to character; native saving will persist it to cloud/disk.\n"));
                if(SaveBackups::Automatic(backups)){
                    SaveBackups::Store(backups,currentUtf8,guid,"Automatic",{{"Mods",SaveBackups::ActiveMods()},{"LastPlayedUtc",SaveBackups::Now()}});
                    Log<LogLevel::Normal>(STR("[RS-SAVE-003] Selected character entry snapshot verified.\n"));
                }
            }
        }catch(const std::exception& error){Log<LogLevel::Warning>(STR("[RS-SAVE-005] Save recovery needs review: {}. Native loading and normal backup-first cleanup continue.\n"),ToWideSafe(error.what()));}
        bool prepared=false;
        PreparsedCharacterPayload preparsed{&value, &currentUtf8, payloadReplaced ? nullptr : &currentParsed};
        struct ScopedPreparsed {
            PreparsedCharacterPayload* Previous;
            explicit ScopedPreparsed(PreparsedCharacterPayload* cur)
                : Previous(ActivePreparsedCharacter) { ActivePreparsedCharacter = cur; }
            ~ScopedPreparsed() { ActivePreparsedCharacter = Previous; }
        } scopedPreparsed{&preparsed};
        const auto pruned=PruneCharacterJson(value,frame,&prepared);
        if(prepared)CharacterLoadAudit::Prepared();
        if(pruned) {
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [CHARACTER-LOAD][ARGUMENT] function={} field={} chars_in={} chars_out={} removals={} prepared={} elapsed_ms={}\n"),
                function->GetName(),jsonProperty->GetName(),beforeChars,value.GetCharArray().Num(),pruned,prepared,GetTickCount64()-started);
        }
        CharacterLoadAudit::Pruned(pruned);
        if(pruned)Log<LogLevel::Normal>(STR("[PERSISTENCE-PRUNER][PRUNED-PAYLOAD] load={} registry_confirmed_orphan_records={} native argument writeback verified; persisted save removal is not yet verified.\n"),CharacterLoadAudit::Token(),pruned);
        return true;
    } catch (const std::exception& error) {
        Log<LogLevel::Error>(STR(
            "[PERSISTENCE-PRUNER][UNCHANGED] Character JSON was not modified: {}.\n"),
            ToWideSafe(error.what()));
    }
    return false;
}

std::size_t PersistencePruner::PruneCharacterJson(FString& characterJson, SaveCleanup::LoadFrame frame, bool* prepared)
{
    if(prepared)*prepared=false;
    if (Storefront::IsDedicatedServer()) return 0;
    if (characterJson.GetCharArray().Num() <= 1) return 0;

    const auto registry = SaveCleanup::ReadRegistry();
    if (!registry || !registry->AnyCleanable()) {
        if (!m_cleanupDeferredReported) {
            m_cleanupDeferredReported = true;
            CodedLog<LogLevel::Warning>(Diagnostics::Id::PersistenceUncertified,STR(
                "[PERSISTENCE-PRUNER][DEFERRED] Cleanup skipped: complete applicable live registries are unavailable. Non-blocking: native character loading continues; no persistence ID or character field was changed.\n"));
        }
        return 0;
    }

    bool applied=false;
    std::size_t committedRemovals=0;
    try {
        const bool hasPreparsed = ActivePreparsedCharacter && ActivePreparsedCharacter->Target == &characterJson;
        std::string ownedUtf8;
        const std::string& utf8 = (hasPreparsed && ActivePreparsedCharacter->Utf8)
            ? *ActivePreparsedCharacter->Utf8
            : (ownedUtf8 = RC::to_string(RC::StringType(*characterJson)));
        nlohmann::json source;
        if (hasPreparsed && ActivePreparsedCharacter->Parsed) {
            source = std::move(*ActivePreparsedCharacter->Parsed);
        } else {
            if (utf8.find("\"GameProgress\"") == std::string::npos) return 0;
            source = nlohmann::json::parse(utf8, nullptr, true, true);
            if (SaveCleanup::ClassifyCharacterDocument(source)
                != SaveCleanup::CharacterDocumentKind::Gameplay) return 0;
        }
        const auto characterId = source.contains("meta_data")
            && source.at("meta_data").is_object()
            ? source.at("meta_data").value("char_guid", std::string{})
            : std::string{};
        if (characterId.empty()) return 0;
        const auto characterName = source.contains("meta_data")
            && source.at("meta_data").is_object()
            ? source.at("meta_data").value("char_name", std::string{})
            : std::string{};
        CharacterLoadAudit::BindCharacter(characterId, characterName);
        LoadProtectionNotice::Record(characterId,0,0,false,{},true);

        bool restoredUnlocksChanged = false;
        try {
            const auto rtName = std::string(Storefront::MappingCachePlatform(Storefront::CurrentDetection()));
            restoredUnlocksChanged = SaveBackups::ConsumeRestoredUnlocks(
                SavePruneBackup::Directory(rtName), characterId, source);
        } catch (...) {}

        ReportValidatedSavedItems(source, *registry);
        // Every incoming gameplay payload is checked. One failed attempt or
        // a different character must not consume cleanup for the whole process.
        // Plan is idempotent and uses only the certified registry snapshot;
        // this does not rescan assets or mutate registries on world transitions.

        // Clean unregistered/orphaned entries FIRST so freed Loadout and Inventory slots are
        // immediately available when RSSaves restores returning equipped and bag items.
        SaveCleanup::Preview cleaned{source};
        cleaned = SaveCleanup::PlanAvailable(cleaned.Save, *registry);
        if (!cleaned.Removed.empty()) {
            try {
                SaveCleanupAttribution::AnnotateRemovedRows(
                    cleaned.Removed, cleaned.Owners, SaveCleanupAttribution::LoadCatalog());
            } catch (...) {}
        }
        for(const auto& skipped:cleaned.Skipped)Log<LogLevel::Normal>(STR("[PERSISTENCE-PRUNER][SECTION-SKIPPED] {}: {}. Other verified sections continue; native loading is not blocked.\n"),
            ToWideSafe(skipped.at("Section").get<std::string>()),ToWideSafe(skipped.at("Reason").get<std::string>()));
        if(!cleaned.Skipped.empty()){
            std::string skippedNames;
            for(const auto& skipped:cleaned.Skipped){
                if(!skippedNames.empty())skippedNames+=", ";
                skippedNames+=skipped.value("Section",std::string{"Unknown"});
            }
            const std::string who=characterName.empty()?characterId:characterName;
            LoadProtectionNotice::Record(characterId,0,cleaned.Skipped.size(),false,{},false,
                "Player Protection skipped unfamiliar section(s) ["+skippedNames+"] on '"+who+"' (retained safely; see RuneSchema.log).");
        }

        // RSSaves archives what cleanup removes without automatically re-injecting it on load;
        // restoring removed items, skills, or unlocks is a manual choice in Helpy Save Management.
        const RSSavesKept::Call keptCall=[](const std::string& service,const std::string& request){return PluginHost::Call("RuneSchema.Core",service,request);};
        const auto kept=RSSavesKept::Begin(keptCall,characterId,cleaned.Save,*registry,/*holdItemsInVault=*/true,
            RestoreAttempts::Path(RSSavesVaultSettings::RSSavesRoot(),characterId),/*countMisses=*/true,/*autoRestoreProgressAndSkills=*/false);
        if(!kept.Available&&!kept.Problem.empty()&&kept.Problem.find("Plugin service unavailable")==std::string::npos)
            Log<LogLevel::Warning>(STR("[PERSISTENCE-PRUNER][RSSAVES][UNAVAILABLE] Kept records could not be read: {}. Cleanup continues without keeping.\n"),ToWideSafe(kept.Problem));
        if(kept.ChangedDocument()){
            std::size_t restoredItems=0, restoredLoadout=0, reequippedRefs=0;
            for(const auto& row:kept.Restored){
                if(row.contains("Retired"))continue;
                const auto sec=row.value("Section",std::string{});
                if(sec=="Loadout"){++restoredItems;++restoredLoadout;}
                else if(sec=="Inventory"||sec=="PersonalInventory"){
                    ++restoredItems;
                    if(row.contains("ReequippedSlots")&&row["ReequippedSlots"].is_array())
                        reequippedRefs+=row["ReequippedSlots"].size();
                }
            }
            if(restoredItems>0||restoredLoadout>0||reequippedRefs>0){
                const std::string who=characterName.empty()?characterId:characterName;
                Log<LogLevel::Normal>(STR("[PERSISTENCE-PRUNER][RSSAVES][RESTORED] character='{}' restored {} kept item(s) (worn_loadout_restored={}, inventory_loadout_reequipped={}).\n"),
                    ToWideSafe(who), restoredItems, restoredLoadout, reequippedRefs);
            }
        }
        const auto commitKept=[&](const std::vector<nlohmann::json>& removed){
            if(!kept.Available)return;
            const auto problem=RSSavesKept::Commit(keptCall,kept,removed);
            if(problem.empty())Log<LogLevel::Normal>(STR("[PERSISTENCE-PRUNER][RSSAVES] {}.\n"),ToWideSafe(RSSavesKept::Summary(kept,removed)));
            else Log<LogLevel::Warning>(STR("[PERSISTENCE-PRUNER][RSSAVES][NOT-KEPT] {}: {}. The whole original load payload is in the prune backup.\n"),ToWideSafe(RSSavesKept::Summary(kept,removed)),ToWideSafe(problem));
        };
        nlohmann::json restored = nlohmann::json::array();
        const auto recovery = PSConfig::Get()->GetSettings().defaultRecovery;
        std::optional<nlohmann::json> external;
        if (recovery.enabled && recovery.useExternalDefault)
            external = ReadExternalBaseline();

        if (recovery.enabled && recovery.appearance) {
          try {
            std::unordered_map<std::string, UDataTable*> appearanceTables;
            const auto validAppearance = [&](const std::string& tablePath, const std::string& rowName) {
                return ValidAppearanceReferenceWithCache(tablePath, rowName, appearanceTables);
            };
            const auto repair = [&](const nlohmann::json& document) {
                return SaveCleanup::RepairInvalidAppearance(cleaned.Save,
                    SaveCleanup::AppearanceProfile(document),
                    validAppearance);
            };
            SaveCleanup::Preview appearance{cleaned.Save};
            bool usedExternal = false;
            if (external) {
                try {
                    appearance = repair(*external);
                    usedExternal = true;
                } catch (const std::exception& error) {
                    Log<LogLevel::Warning>(STR(
                        "[DEFAULT-RECOVERY][APPEARANCE-FALLBACK] External appearance baseline was rejected: {}. Using the DLL's baked profile.\n"),
                        ToWideSafe(error.what()));
                }
            }
            if (!usedExternal) appearance = repair(AppearanceDefaults::BuiltIn());
            for (auto& row : appearance.Removed) {
                restored.push_back(row);
                cleaned.Removed.push_back(std::move(row));
            }
            cleaned.Save = std::move(appearance.Save);
          }catch(const std::exception& error){Log<LogLevel::Normal>(STR("[DEFAULT-RECOVERY][APPEARANCE-SKIPPED] {}. Verified orphan cleanup continues.\n"),ToWideSafe(error.what()));}
        }

        if (recovery.enabled && external
            && SaveCleanup::ClassifyCharacterDocument(*external)
                == SaveCleanup::CharacterDocumentKind::Gameplay
            && (recovery.items || recovery.quests || recovery.progress)) {
            try {
                const auto merged = SaveCleanup::MergeBaseline(cleaned.Save,
                    *external, *registry, {
                        .Items = recovery.items,
                        .Quests = recovery.quests,
                        .Progress = recovery.progress,
                    });
                cleaned.Save = merged.Save;
                for (const auto& row : merged.Restored)
                    restored.push_back(row);
            } catch (const std::exception& error) {
                Log<LogLevel::Warning>(STR(
                    "[DEFAULT-RECOVERY][MERGE-SKIPPED] External baseline sections were not merged: {}. Mandatory orphan pruning remains active.\n"),
                    ToWideSafe(error.what()));
            }
        }

        if (cleaned.Removed.empty() && restored.empty() && !kept.ChangedDocument() && !restoredUnlocksChanged) {
            commitKept({}); // retires kept items whose GUID the save already carries
            if(prepared)*prepared=true;
            Log<LogLevel::Verbose>(STR(
                "[PERSISTENCE-PRUNER][CHECKED] No confirmed orphan IDs; pending declarations={} are protected individually, not a cleanup barrier. No persistence data was changed.\n"),RegistryEnrollment::PendingCount());
            return 0;
        }

        const auto serialized = cleaned.Save.dump();
        FString replacement(RC::to_generic_string(serialized).c_str());
        const auto verified = RC::to_string(RC::StringType(*replacement));
        if (verified != serialized) throw std::runtime_error(
            "clean character JSON did not survive native writeback");
        std::size_t removed=0;for(const auto& row:cleaned.Removed)if(row.value("Kind",std::string{})!="Appearance")++removed;
        const auto runtime=Storefront::MappingCachePlatform(Storefront::CurrentDetection());
        const auto backup=SavePruneBackup::Write(SavePruneBackup::Directory(runtime),utf8,characterId,true);
        Log<LogLevel::Normal>(STR("[PERSISTENCE-BACKUP][VERIFIED] Whole original character load payload saved before pruning: '{}'.\n"),backup.wstring());
        loadBuffers.Publish(frame,characterJson,replacement,serialized,ReadCharacterText);
        applied=true;committedRemovals=removed;
        commitKept(cleaned.Removed);
        std::string compactAttribution;
        if (removed > 0) {
            try {
                const auto receiptEv = SaveCleanupAttribution::BuildCharacterEvent(
                    characterId, characterName, std::string(runtime),
                    cleaned.Removed, kept.Available, backup.filename().string());
                compactAttribution = SaveCleanupAttribution::FormatCompactSummary(receiptEv);
                SaveCleanupAttribution::RecordCleanupEvent(receiptEv);
            } catch (...) {}
        }
        LoadProtectionNotice::Record(characterId,removed,0,false,LoadProtectionNotice::UninstalledOwners(cleaned.Removed,cleaned.Owners,SaveBackups::ActiveMods(),HostServices::ModDirectory()/"mods"),true,compactAttribution);
        if(prepared)*prepared=true;

        std::map<std::string, std::size_t> counts;
        std::size_t orphanCount = 0;
        std::size_t appearanceCount = 0;
        constexpr std::size_t maxNormalDetailLines = 8;
        std::size_t detailLogged = 0;
        const std::string who = characterName.empty() ? characterId : (characterName + " (" + (characterId.size() > 8 ? characterId.substr(0, 8) : characterId) + ")");
        const char* stashState = kept.Available ? (RSSavesVaultSettings::HoldItemsInVault() ? "held-in-RecoveryVault" : "kept-by-RSSaves") : "snapshot-backup-only";
        for (const auto& row : cleaned.Removed) {
            const auto kind = row.value("Kind", std::string("Unknown"));
            if (kind == "Appearance") ++appearanceCount;
            else {
                ++orphanCount;
                ++counts[kind];
                const auto id = row.value("Id", std::string("<unknown>"));
                const auto mod = row.value("Mod", std::string("Unknown"));
                const auto name = row.value("Name", std::string{});
                const auto slot = row.value("Slot", std::string{});
                if (detailLogged < maxNormalDetailLines) {
                    ++detailLogged;
                    Log<LogLevel::Normal>(STR(
                        "[PERSISTENCE-PRUNER][DETAIL] character='{}' section='{}'{} id='{}' name='{}' mod='{}' status={} (not found in active live registry).\n"),
                        ToWideSafe(who), ToWideSafe(kind),
                        ToWideSafe(slot.empty() ? std::string{} : (" slot=" + slot)),
                        ToWideSafe(id), ToWideSafe(name.empty() ? "(unnamed)" : name),
                        ToWideSafe(mod), ToWideSafe(stashState));
                }
                Log<LogLevel::Verbose>(STR(
                    "[PERSISTENCE-PRUNER][ORPHAN-REMOVED] {} persistence ID '{}' (name='{}', mod='{}', slot='{}') did not resolve in its complete applicable live registry.\n"),
                    ToWideSafe(kind.c_str()), ToWideSafe(id.c_str()), ToWideSafe(name.c_str()), ToWideSafe(mod.c_str()), ToWideSafe(slot.c_str()));
            }
        }
        if (orphanCount > detailLogged) {
            Log<LogLevel::Normal>(STR("[PERSISTENCE-PRUNER][DETAIL] ... +{} more removed record(s) for '{}' (full breakdown in HELPY > Saves > Cleanup Log).\n"),
                orphanCount - detailLogged, ToWideSafe(who));
        }
        std::string summary;
        for (const auto& [kind, count] : counts) {
            if (!summary.empty()) summary += ", ";
            summary += kind + "=" + std::to_string(count);
        }
        PS::ConsoleNotice(STR(
            "[RuneSchema] [summary] Save cleanup | missing character IDs removed={} ({}) | {} | appearance repaired={} | baseline entries restored={} | valid data kept; scope=load-payload transform, not a persisted-save receipt.\n"),
            orphanCount, ToWideSafe(summary.c_str()),
            ToWideSafe(compactAttribution.empty() ? "mods=none" : compactAttribution.c_str()),
            appearanceCount, restored.size());
    } catch (const std::exception& error) {
        if(applied)Log<LogLevel::Error>(STR("[PERSISTENCE-PRUNER][APPLIED] Cleanup committed, but its diagnostic report failed: {}.\n"),ToWideSafe(error.what()));
        else Log<LogLevel::Error>(STR(
            "[PERSISTENCE-PRUNER][UNCHANGED] Character JSON was not modified: {}.\n"),
            ToWideSafe(error.what()));
    }
    return committedRemovals;
}
}
