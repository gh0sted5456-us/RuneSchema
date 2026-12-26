#include "Loader/DragonWildsRegistryLoader.h"
#include "Core/HelpyCacheSources.h"
#include "Core/NativeAssetLoadTiming.h"
#include "Core/PakDiscovery.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include "Core/ConfigFiles.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/CookedRegistryShards.h"
#include "Core/MountedModRegistryOwners.h"
#include "Core/RegistryEnrollment.h"
#include "Core/ModDataRelay.h"
#include "Core/ConsumedOwnerPresentation.h"
#include "Core/CharacterAppearance.h"
#include "Core/StandaloneNetworkRegistry.h"
#include "Core/UE4SSPackages.h"
#include "Core/CookedRegistryCache.h"
#include "Loader/NativeAssetPrefetch.h"
#include "UE4SSProgram.hpp"
#include "Runtime/MultiplayerPolicy.h"
#include "Core/LocalModProfiles.h"
#include "SDK/Helper/ReflectedContract.h"
#include "Runtime/HostServices.h"
#include "Runtime/RegistryBridge.h"
#include "Utility/Config.h"
#include "Utility/BuildInfo.h"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB3C.h"
#include "Utility/StructuredDiagnosticOutcomeEvidence.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "Unreal/UAssetRegistryHelpers.hpp"
#include "Unreal/UAssetRegistry.hpp"
#include "Unreal/FAssetData.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"

using namespace RC;
using namespace RC::Unreal;

namespace {
using json=nlohmann::json;
constexpr std::size_t MaxEntriesPerDocument=256;
constexpr std::size_t MaxPresentationsPerEntry=64;
constexpr std::size_t MaxPresentationKeysPerConsumer=256;
constexpr std::size_t MaxCookedRegistryBytes=PS::CookedRegistryShards::MaxDocumentBytes;

bool Identifier(const std::string& value) {
    return !value.empty() && value.size()<=96
        && std::all_of(value.begin(),value.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-'||c=='.';});
}

bool AssetPath(const std::string& value) {
    if(value.empty() || value.size()>1024 || value[0]!='/' || value.find("..")!=std::string::npos
        || value.find_first_of("\r\n\t")!=std::string::npos)return false;
    const auto mountEnd=value.find('/',1);if(mountEnd==std::string::npos||mountEnd==1)return false;
    const auto mount=value.substr(1,mountEnd-1);if(mount=="Script"||mount=="Engine")return false;
    return std::all_of(mount.begin(),mount.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-'||c=='.';});
}

void Fields(const json& value,std::initializer_list<const char*> allowed,const char* label) {
    if(!value.is_object())throw std::runtime_error(std::string(label)+" must be an object");
    for(const auto& [key,_]:value.items())if(std::none_of(allowed.begin(),allowed.end(),[&](const char* item){return key==item;}))
        throw std::runtime_error(std::string(label)+" contains unsupported field '"+key+"'");
}

json AuthorDocument(const json& source) {
    if(source.is_object()&&source.contains("RegistryJson")&&source["RegistryJson"].is_string())return json::parse(source["RegistryJson"].get<std::string>());
    if(source.is_object()&&source.contains("Entries")) {
        auto document=source;
        if(!document.contains("SchemaVersion"))document["SchemaVersion"]=1;
        return document;
    }
    if(source.is_object()&&source.contains("kind")&&source.value("kind",std::string{})=="RuneSchemaRegistryBridgeManifest"&&source.contains("entries")) {
        json entries=json::array();for(const auto& row:source["entries"]) {
            json entry={{"Id",row.value("id",std::string{})},{"Kind",row.value("kind",std::string{})}};
            if(row.value("kind",std::string{})=="DataRelay"){entry["Relay"]=row.at("relay");entries.push_back(std::move(entry));continue;}
            if(row.value("kind",std::string{})=="LocalProfile"){entry["Profile"]=row.at("profile");entries.push_back(std::move(entry));continue;}
            if(row.value("kind",std::string{})=="CharacterAppearance"){entry["Appearance"]=row.at("appearance");entries.push_back(std::move(entry));continue;}
            if(row.value("kind",std::string{})=="MultiplayerActor"){entry["ActorClass"]=row.at("actorClass");entries.push_back(std::move(entry));continue;}
            if(row.contains("spell"))entry["Spell"]=row["spell"];
            if(row.contains("presentation")){entry["Presentation"]=json::array();for(const auto& p:row["presentation"]){json out={{"Phase",p.value("module",std::string{})},{"Class",p.value("path",std::string{})},{"Classification",p.value("classification",std::string{})}};if(p.contains("socket"))out["Socket"]=p["socket"];if(p.contains("parameters"))out["Parameters"]=p["parameters"];entry["Presentation"].push_back(std::move(out));}}
            if(row.contains("authority")){const auto& a=row["authority"];entry["Authority"]={{"Action",a.value("action",std::string{})},{"GraphClass",a.value("graphClass",std::string{})},{"Function",a.value("function",std::string("Trigger"))},{"Bindings",a.value("bindings",json::object())}};if(a.contains("dataAsset"))entry["Authority"]["DataAsset"]=a["dataAsset"];if(a.contains("ownerPresentation")){const auto& owner=a["ownerPresentation"];entry["Authority"]["OwnerPresentation"]={{"Connection",owner.at("connection")},{"Key",owner.at("key")}};}}
            if(row.contains("consumer")) {
                const auto& c=row["consumer"];
                entry["Consumer"]={{"Connection",c.value("connection",std::string{})},
                    {"Class",c.value("class",std::string{})},
                    {"Function",c.value("function",std::string("OnRuneSchemaPresentation"))},
                    {"AllowedKeys",c.value("allowedKeys",json::array())}};
                if(c.contains("audience"))entry["Consumer"]["Audience"]=c["audience"];
            }
            if(row.contains("metadata"))entry["Metadata"]=row["metadata"];entries.push_back(std::move(entry));
        }return {{"SchemaVersion",1},{"Entries",std::move(entries)}};
    }
    if(source.is_object()&&source.contains("Properties")&&source["Properties"].is_object())return AuthorDocument(source["Properties"]);
    if(source.is_object()&&source.contains("Id")&&source.contains("Kind"))
        return {{"SchemaVersion",1},{"Entries",json::array({source})}};
    if(source.is_object()&&!source.empty()) {
        json entries=json::array();
        for(const auto& [id,value]:source.items()) {
            if(id=="$Comment")continue;
            if(!value.is_object() || !value.contains("Kind")) {
                entries=json::array();
                break;
            }
            auto entry=value;
            if(entry.contains("Id") && entry["Id"]!=id)
                throw std::runtime_error("compact registry key conflicts with its Id field");
            entry["Id"]=id;
            entries.push_back(std::move(entry));
        }
        if(!entries.empty())return {{"SchemaVersion",1},{"Entries",std::move(entries)}};
    }
    if(source.is_array()) {
        bool fmodel=false;for(const auto& exportRow:source)if(exportRow.is_object()&&(exportRow.contains("Type")||exportRow.contains("Properties"))){fmodel=true;if(exportRow.contains("Properties"))try{return AuthorDocument(exportRow["Properties"]);}catch(...) {}}
        if(fmodel)throw std::runtime_error("FModel export detected, but no RuneSchema registry contract was found. Author a simple Entries document or cook a registry asset with RegistryJson; do not paste an arbitrary asset dump");
        return {{"SchemaVersion",1},{"Entries",source}};
    }
    throw std::runtime_error("unsupported registry root; use a compact Id-to-entry map, one entry, an Entries array, or a cooked RegistryJson contract");
}
// A declaration left out of an otherwise valid registry document or catalogue: the rest still registers.
// Save cleanup stays off for this session, so a partial load never prunes anything from a character.
void ReportDropped(const std::string& owner,const std::string& source,const std::vector<std::pair<std::string,std::string>>& dropped){
    constexpr std::size_t Detailed=20;
    std::size_t shown=0;
    for(const auto& [part,reason]:dropped){
        PS::RegistryEnrollment::Reject(owner+":"+source+":"+part,reason);
        if(++shown>Detailed)continue;
        (void)PS::StructuredDiagnosticB3C::Report("RS-RGST-016","Warning","Skipped","RegistryLoader",
            "Registry declaration left out",reason,owner,source,part,"Validation");
        PS::Log<RC::LogLevel::Warning>(STR("Registry file '{}' in mod '{}': left out '{}' ({}). Everything else in the file still registers.\n"),
            PS::ToWideSafe(source.c_str()),PS::ToWideSafe(owner.c_str()),PS::ToWideSafe(part.c_str()),PS::ToWideSafe(reason.c_str()));
    }
    if(shown>Detailed)PS::Log<RC::LogLevel::Warning>(STR("Registry file '{}' in mod '{}': {} more declarations were left out.\n"),
        PS::ToWideSafe(source.c_str()),PS::ToWideSafe(owner.c_str()),shown-Detailed);
}
}

namespace DragonWilds {
DragonWildsRegistryLoader::DragonWildsRegistryLoader(PS::Network::RegistryBridge& bridge)
    :DragonWildsModLoaderBase("registry"),m_bridge(bridge) {
    SetDisplayName(TEXT("Registry Loader"));
}
DragonWildsRegistryLoader::~DragonWildsRegistryLoader() {
    StopBackgroundPakCensus();
}

bool DragonWildsRegistryLoader::CanInitialize(const EEngineLifecyclePhase& phase) {
    return phase==EEngineLifecyclePhase::PostEngineInit;
}

bool DragonWildsRegistryLoader::OnInitialize() {
    m_modEntries=json::array();m_audit=json::array();m_keys.clear();
    PS::CookedPakRegistryManifest::Reset();
    PS::HelpyCacheSources::Reset();
    PS::RegistryEnrollment::Reset();
    return true;
}

nlohmann::json DragonWildsRegistryLoader::NormalizeEntry(const json& entry,const std::string& owner) {
    Fields(entry,{"Id","Kind","Spell","Presentation","Authority","Consumer","Metadata","Relay","Profile","Appearance","ActorClass"},"registry entry");
    const auto id=entry.value("Id",std::string{});
    const auto kind=entry.value("Kind",std::string{});
    if(!Identifier(id))throw std::runtime_error("registry Id must use letters, numbers, dot, dash or underscore");
    if(kind!="SpellPresentation" && kind!="UtilitySpellPresentation" && kind!="SkillPresentation"
        && kind!="GameplayEffectPresentation" && kind!="EquipmentPresentation"
        && kind!="PersistentEffect" && kind!="WeatherPresentation"
        && kind!="WorldPresentation" && kind!="AudioPresentation" && kind!="CosmeticWrapper"
        && kind!="GameplayAuthority"&&kind!="DataRelay"&&kind!="LocalProfile"&&kind!="CharacterAppearance"&&kind!="MultiplayerActor")
        throw std::runtime_error("registry Kind is unsupported");
    const auto key=owner+":"+id;
    if(m_keys.contains(key))throw std::runtime_error("duplicate registry key '"+key+"'");
    json result={{"key",key},{"owner",owner},{"id",id},{"kind",kind},{"presentation",json::array()}};
    if(kind=="MultiplayerActor"){
        if(!entry.contains("ActorClass")||entry.size()!=3)throw std::runtime_error("MultiplayerActor requires only Id, Kind and ActorClass");
        const auto path=entry.at("ActorClass").get<std::string>();
        if(!PS::MultiplayerPolicy::ActorClass(path))throw std::runtime_error("MultiplayerActor requires an exact Blueprint or native actor class path");
        result["actorClass"]=path;m_keys.insert(key);return result;
    }else if(entry.contains("ActorClass"))throw std::runtime_error("ActorClass declarations require Kind MultiplayerActor");
    if(kind=="CharacterAppearance"){
        if(!entry.contains("Appearance")||entry.size()!=3)throw std::runtime_error("CharacterAppearance requires only Id, Kind and Appearance");
        (void)PS::CharacterAppearance::Declaration(owner,id,entry["Appearance"]);result["appearance"]=entry["Appearance"];
        m_keys.insert(key);return result;
    }else if(entry.contains("Appearance"))throw std::runtime_error("Appearance declarations require Kind CharacterAppearance");
    if(kind=="LocalProfile"){
        if(!entry.contains("Profile")||entry.size()!=3)throw std::runtime_error("LocalProfile requires only Id, Kind and Profile");
        (void)PS::LocalModProfiles::Class(entry["Profile"]);result["profile"]=entry["Profile"];
        m_keys.insert(key);return result;
    }else if(entry.contains("Profile"))throw std::runtime_error("Profile declarations require Kind LocalProfile");
    if(entry.contains("Spell")) {
        if(!entry["Spell"].is_string() || !AssetPath(entry["Spell"].get<std::string>()))
            throw std::runtime_error("registry Spell must be a supported cooked asset path");
        result["spell"]=entry["Spell"];
    }
    if(kind=="DataRelay"){
        if(!entry.contains("Relay")||entry.size()!=3)throw std::runtime_error("DataRelay requires only Id, Kind and Relay");
        (void)PS::ModDataRelay::Declaration(owner,entry["Relay"]);result["relay"]=entry["Relay"];
    }else if(entry.contains("Relay"))throw std::runtime_error("Relay declarations require Kind DataRelay");
    if(!entry.contains("Presentation") && !entry.contains("Authority") && !entry.contains("Consumer")&&!entry.contains("Relay"))
        throw std::runtime_error("registry entry requires Presentation, Authority, Consumer or Relay");
    if(entry.contains("Presentation") && (!entry["Presentation"].is_array()
        || entry["Presentation"].size()>MaxPresentationsPerEntry))
        throw std::runtime_error("registry Presentation must contain at most 64 entries");
    for(const auto& row:entry.value("Presentation",json::array())) {
        Fields(row,{"Phase","Class","Classification","Socket","Parameters"},"registry presentation");
        const auto phase=row.value("Phase",std::string{});
        const auto path=row.value("Class",std::string{});
        const auto classification=row.value("Classification",std::string{});
        if(!Identifier(phase))throw std::runtime_error("registry presentation Phase is invalid");
        if(!AssetPath(path))throw std::runtime_error("registry presentation Class is not a supported cooked path");
        if(classification!="PureVFX" && classification!="CosmeticWrapper"
            && classification!="NativeReplicated" && classification!="Unsupported")
            throw std::runtime_error("registry presentation Classification is unsupported");
        json normalized={{"module",phase},{"path",path},{"classification",classification}};
        if(row.contains("Socket")) {
            if(!row["Socket"].is_string() || row["Socket"].get<std::string>().size()>128)
                throw std::runtime_error("registry presentation Socket is invalid");
            normalized["socket"]=row["Socket"];
        }
        if(row.contains("Parameters")) {
            if(!row["Parameters"].is_object() || row["Parameters"].dump().size()>4096)
                throw std::runtime_error("registry presentation Parameters must be a bounded object");
            normalized["parameters"]=row["Parameters"];
        }
        result["presentation"].push_back(std::move(normalized));
    }
    if(entry.contains("Authority")) {
        const auto& authority=entry["Authority"];
        Fields(authority,{"Action","GraphClass","DataAsset","Function","Bindings","OwnerPresentation"},"registry authority");
        const auto action=authority.value("Action",std::string{});
        if(action!="SpawnFollower" && action!="ExecuteGraph" && action!="ConsumedItemAuthority")
            throw std::runtime_error("registry Authority Action is unsupported");
        const auto graph=authority.value("GraphClass",std::string{});
        if(!AssetPath(graph) || !graph.ends_with("_C"))
            throw std::runtime_error("registry Authority GraphClass must be a cooked Blueprint class path");
        const auto function=authority.value("Function",std::string{"Trigger"});
        if(!Identifier(function))throw std::runtime_error("registry Authority Function is invalid");
        json bindings=json::object();
        if(authority.contains("Bindings")) {
            if(!authority["Bindings"].is_object() || authority["Bindings"].size()>32)
                throw std::runtime_error("registry Authority Bindings must be an object with at most 32 fields");
            for(const auto& [property,value]:authority["Bindings"].items()) {
                if(property.empty() || property.size()>128 || !value.is_string() || !AssetPath(value.get<std::string>()))
                    throw std::runtime_error("registry Authority binding must map a bounded property name to a cooked asset path");
                bindings[property]=value;
            }
        }
        std::string asset;
        if(authority.contains("DataAsset")) {
            if(!authority["DataAsset"].is_string() || !AssetPath(authority["DataAsset"].get<std::string>()))
                throw std::runtime_error("registry Authority DataAsset is invalid");
            asset=authority["DataAsset"].get<std::string>();
        }
        if(action=="SpawnFollower") {
            if(asset.empty())throw std::runtime_error("SpawnFollower authority requires DataAsset");
            if(bindings.contains("Follower Data Asset") && bindings["Follower Data Asset"]!=asset)
                throw std::runtime_error("SpawnFollower DataAsset conflicts with its named binding");
            bindings["Follower Data Asset"]=asset;
        } else if(action=="ConsumedItemAuthority") {
            if(asset.empty())throw std::runtime_error("ConsumedItemAuthority requires the cooked consumed ItemData as DataAsset");
            if(function!="OnConsumeSuccess")throw std::runtime_error("ConsumedItemAuthority must use the native consume-success callback");
            if(!bindings.empty())throw std::runtime_error("ConsumedItemAuthority does not accept client-selectable bindings");
        } else if(bindings.empty()) {
            throw std::runtime_error("ExecuteGraph authority requires at least one named asset binding");
        }
        result["authority"]={{"action",action},{"graphClass",graph},{"function",function},{"bindings",bindings}};
        if(!asset.empty())result["authority"]["dataAsset"]=asset;
        if(authority.contains("OwnerPresentation")){
            PS::ConsumedOwnerPresentation::ValidateDeclaration(authority,entry.value("Consumer",json{}));
            const auto& owner=authority["OwnerPresentation"];
            result["authority"]["ownerPresentation"]={{"connection",owner["Connection"]},{"key",owner["Key"]}};
        }
    }
    if(entry.contains("Consumer")) {
        const auto& consumer=entry["Consumer"];
        Fields(consumer,{"Connection","Class","Function","AllowedKeys","Audience"},"registry consumer");
        const auto audience=consumer.value("Audience",std::string{"World"});
        if(audience!="World"&&audience!="Owner")throw std::runtime_error("registry Consumer Audience must be World or Owner");
        PS::ConsumedOwnerPresentation::ValidateDeclaration(entry.value("Authority",json::object()),consumer);
        const auto connection=consumer.value("Connection",std::string{});
        const auto classPath=consumer.value("Class",std::string{});
        const auto function=consumer.value("Function",std::string{"OnRuneSchemaPresentation"});
        if(!Identifier(connection))throw std::runtime_error("registry Consumer Connection is invalid");
        if(!AssetPath(classPath)||!classPath.ends_with("_C"))
            throw std::runtime_error("registry Consumer Class must be a cooked Blueprint class path");
        if(!Identifier(function))throw std::runtime_error("registry Consumer Function is invalid");
        if(!consumer.contains("AllowedKeys")||!consumer["AllowedKeys"].is_array()
            || consumer["AllowedKeys"].empty()||consumer["AllowedKeys"].size()>MaxPresentationKeysPerConsumer)
            throw std::runtime_error("registry Consumer AllowedKeys requires 1 to 256 identifiers");
        json allowed=json::array();std::unordered_set<std::string> unique;
        for(const auto& value:consumer["AllowedKeys"]) {
            if(!value.is_string()||!Identifier(value.get<std::string>()))
                throw std::runtime_error("registry Consumer AllowedKeys contains an invalid identifier");
            if(unique.insert(value.get<std::string>()).second)allowed.push_back(value);
        }
        result["consumer"]={{"connection",connection},{"class",classPath},{"function",function},{"allowedKeys",std::move(allowed)}};
        if(audience=="Owner")result["consumer"]["audience"]=audience;
    }
    if(entry.contains("Metadata")) {
        if(!entry["Metadata"].is_object() || entry["Metadata"].dump().size()>4096)
            throw std::runtime_error("registry Metadata must be a bounded object");
        result["metadata"]=entry["Metadata"];
    }
    m_keys.insert(key);return result;
}

void DragonWildsRegistryLoader::LoadDocument(const json& input,const std::string& owner,const std::string& source) {
    const auto document=AuthorDocument(input);
    Fields(document,{"SchemaVersion","Entries","NativeRegistries","LoaderDefinitions"},"registry document");
    if(!document.contains("Entries") || !document["Entries"].is_array()
        || document["Entries"].size()>MaxEntriesPerDocument)
        throw std::runtime_error("registry document requires an array of at most 256 Entries");
    // Enabled loose schema mods use the same bounded declarations as a cooked
    // RSREG asset. Publication is not proof of native identity registration.
    PS::CookedPakRegistryManifest::Manifest nativeManifest;
    if(PS::CookedPakRegistryManifest::Publish(document,owner,source,&nativeManifest)) {
        ReportDropped(owner,source,nativeManifest.Dropped);
        PS::HelpyCacheSources::DeclareManifest(nativeManifest);
        std::size_t assetCount=0,definitionCount=0;
        for(const auto& lane:nativeManifest.AssetLanes)assetCount+=lane.Paths.size();
        for(const auto& [lane,definitions]:nativeManifest.LoaderDefinitions.items())definitionCount+=definitions.size();
        PS::Log<RC::LogLevel::Verbose>(STR("[NATIVE-REGISTRY][DECLARED] owner='{}' asset_paths={} loader_definitions={} melee_classes={} ranged_classes={} world_components={} fingerprint={:016x} source='{}'.\n"),
            PS::ToWideSafe(owner.c_str()),assetCount,definitionCount,nativeManifest.MeleeAttackClasses.size(),nativeManifest.RangedAttackClasses.size(),nativeManifest.WorldComponents.size(),nativeManifest.Fingerprint,PS::ToWideSafe(source.c_str()));
    }
    std::string rejection;
    std::size_t ordinal=0;for(const auto& entry:document["Entries"]) {++ordinal;
        const auto id=entry.is_object()?entry.value("Id",std::string("<missing Id>")):std::string("<non-object>");
        try {auto normalized=NormalizeEntry(entry,owner);
            m_audit.push_back({{"Key",normalized["key"]},{"Owner",owner},{"Source",source},{"Status","Accepted"},{"PresentationCount",normalized["presentation"].size()}});
            m_modEntries.push_back(std::move(normalized));
        }catch(const std::exception& error){rejection=error.what();m_audit.push_back({{"Key",owner+":"+id},{"Owner",owner},{"Source",source},{"Status","Rejected"},{"Reason",error.what()}});if(!PS::StructuredDiagnosticB3C::Report("RS-RGST-001","Error","Skipped","RegistryLoader","Registry entry rejected",error.what(),owner,source,id,"Validation"))PS::Log<RC::LogLevel::Error>(STR("Registry '{}:{}' in '{}' (entry #{}) rejected: {}.\n"),PS::ToWideSafe(owner.c_str()),PS::ToWideSafe(id.c_str()),PS::ToWideSafe(source.c_str()),ordinal,PS::ToWideSafe(error.what()));}
    }
    PS::RegistryEnrollment::RecordDeclaration(owner,source,rejection);
}

bool DragonWildsRegistryLoader::WantsPhase(const EEngineLifecyclePhase& phase) const {
    return phase==EEngineLifecyclePhase::PostEngineInit;
}

void DragonWildsRegistryLoader::OnLoad(const std::filesystem::path& path,const RC::StringType& mod,
    const EEngineLifecyclePhase& phase) {
    if(phase!=EEngineLifecyclePhase::PostEngineInit)return;
    const auto owner=RC::to_string(mod);
    if(!Identifier(owner) || owner=="FModel" || owner=="RuneSchema") {
        PS::StructuredDiagnosticB3C::Report("RS-RGST-003","Error","Blocked","RegistryLoader",
            "Invalid registry owner","Registry owner is invalid or reserved.",owner,{}, {},"Validation");
        throw std::runtime_error("registry owner is invalid or reserved");
    }
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path,
        [&](const json& document,const std::filesystem::path& relative) {
            const auto source=relative.generic_string();
            try {LoadDocument(document,owner,source);}
            catch(const std::exception& error) {
                PS::RegistryEnrollment::RecordDeclaration(owner,source,error.what());
                if(document.is_object()&&(document.contains("NativeRegistries")||document.contains("LoaderDefinitions")))
                    PS::RegistryEnrollment::Reject(owner+":"+source,error.what());
                m_audit.push_back({{"Owner",owner},{"Source",source},{"Status","Rejected"},{"Reason",error.what()}});
                if (!PS::StructuredDiagnosticB3C::Report("RS-RGST-002","Error","Skipped","RegistryLoader",
                    "Registry document rejected",error.what(),owner,source,{},"Validation"))
                    PS::Log<RC::LogLevel::Error>(STR("Registry file '{}' in mod '{}' rejected: {}.\n"),
                        PS::ToWideSafe(source.c_str()),mod,PS::ToWideSafe(error.what()));
            }
        });
}

namespace {
bool AsciiStartsWithInsensitive(std::string_view text,std::string_view prefix){
    if(text.size()<prefix.size())return false;
    for(std::size_t i=0;i<prefix.size();++i)if(std::tolower(static_cast<unsigned char>(text[i]))!=prefix[i])return false;
    return true;
}
bool AsciiEndsWithInsensitive(std::string_view text,std::string_view suffix){
    if(text.size()<suffix.size())return false;
    const auto offset=text.size()-suffix.size();
    for(std::size_t i=0;i<suffix.size();++i)if(std::tolower(static_cast<unsigned char>(text[offset+i]))!=suffix[i])return false;
    return true;
}
bool AsciiContainsInsensitive(std::string_view text,std::string_view needle){
    if(needle.empty()||text.size()<needle.size())return false;
    for(std::size_t i=0;i+needle.size()<=text.size();++i){
        bool match=true;
        for(std::size_t j=0;j<needle.size();++j)if(std::tolower(static_cast<unsigned char>(text[i+j]))!=needle[j]){match=false;break;}
        if(match)return true;
    }
    return false;
}
bool IsRegistryCandidateEntry(std::string_view directory,std::string_view leaf){
    if(!AsciiEndsWithInsensitive(leaf,".uasset"))return false;
    if(AsciiStartsWithInsensitive(leaf,"da_runeschemaregistry")||AsciiStartsWithInsensitive(leaf,"da_registry_")||AsciiStartsWithInsensitive(leaf,"rsreg_"))return true;
    return AsciiContainsInsensitive(directory,"/registry/");
}

struct BackgroundPakCensus {
    std::vector<PS::PakDiscovery::Root> Roots;
    std::vector<std::string> Owners;
    std::future<PS::PakDiscovery::Result> Future;
};
std::mutex BackgroundPakCensusMutex;
std::optional<BackgroundPakCensus> ActiveBackgroundPakCensus;

bool SamePakRoots(const std::vector<PS::PakDiscovery::Root>& a,const std::vector<PS::PakDiscovery::Root>& b){
    if(a.size()!=b.size())return false;
    for(std::size_t i=0;i<a.size();++i)
        if(a[i].Path!=b[i].Path||a[i].Owner!=b[i].Owner)return false;
    return true;
}

std::set<std::string> BuildRegistryFileTargets(const std::vector<std::string>& owners){
    std::set<std::string> registryFiles;
    for(const auto& owner:owners)
        for(const auto* prefix:{"DA_RuneSchemaRegistry_","DA_Registry_"})
            registryFiles.insert(PS::CookedRegistryShards::Fold(std::string(prefix)+owner+".uasset"));
    return registryFiles;
}
}

void DragonWildsRegistryLoader::StartBackgroundPakCensus() {
    auto roots=PS::PakDiscovery::ReadRoots();
    auto owners=PS::MountedModRegistryOwners::Snapshot();
    if(roots.empty())return;
    auto registryFiles=BuildRegistryFileTargets(owners);
    std::optional<BackgroundPakCensus> previous;
    {
        std::lock_guard lock(BackgroundPakCensusMutex);
        previous=std::move(ActiveBackgroundPakCensus);
        ActiveBackgroundPakCensus.reset();
    }
    if(previous&&previous->Future.valid()){
        try{previous->Future.wait();}catch(...){}
    }
    BackgroundPakCensus next;
    next.Roots=roots;
    next.Owners=owners;
    next.Future=std::async(std::launch::async,
        [roots=std::move(roots),registryFiles=std::move(registryFiles)](){
            return PS::PakDiscovery::ReadMountedPackages(roots,"RSDragonwilds",&registryFiles,&IsRegistryCandidateEntry);
        });
    std::lock_guard lock(BackgroundPakCensusMutex);
    ActiveBackgroundPakCensus=std::move(next);
}

void DragonWildsRegistryLoader::StopBackgroundPakCensus() {
    std::optional<BackgroundPakCensus> pending;
    {
        std::lock_guard lock(BackgroundPakCensusMutex);
        pending=std::move(ActiveBackgroundPakCensus);
        ActiveBackgroundPakCensus.reset();
    }
    if(pending&&pending->Future.valid()){
        try{pending->Future.wait();}catch(...){}
    }
}

void DragonWildsRegistryLoader::LoadCookedRegistries() {
    const auto started=std::chrono::steady_clock::now();
    PS::NativeAssetLoadTiming::Batch loads;
    const auto ms=[](auto from,auto to){return std::chrono::duration_cast<std::chrono::milliseconds>(to-from).count();};
    const auto owners=PS::MountedModRegistryOwners::Snapshot();
    const auto currentRoots=PS::PakDiscovery::ReadRoots();
    const auto cacheFingerprint=PS::CookedRegistryCache::ComputeFingerprint(currentRoots,owners);
    const auto cachePath=PS::CookedRegistryCache::CachePath(cacheFingerprint);
    if(!cacheFingerprint.empty()&&!cachePath.empty()){
        PS::CookedRegistryCache::Payload cached;
        if(PS::CookedRegistryCache::Read(cachePath,cacheFingerprint,cached)){
            bool keyCollision=false;
            for(const auto& k:cached.Keys)if(m_keys.contains(k)){keyCollision=true;break;}
            if(!keyCollision){
                try{
                    for(const auto& m:cached.Manifests)PS::HelpyCacheSources::DeclareManifest(m);
                    if(!cached.Manifests.empty())PS::CookedPakRegistryManifest::PublishPrevalidatedBatch(std::move(cached.Manifests));
                    for(const auto& e:cached.ModEntries)m_modEntries.push_back(e);
                    for(const auto& a:cached.Audit)m_audit.push_back(a);
                    for(const auto& k:cached.Keys)m_keys.insert(k);
                    for(const auto& [declOwner,declSource]:cached.Declarations)
                        PS::RegistryEnrollment::RecordDeclaration(declOwner,declSource);
                    StopBackgroundPakCensus();
                    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR(
                        "[RuneSchema] [summary] Timing (Registry): cache_hit=true, manifests={}, entries={}, elapsed={}ms.\n"),
                        cached.Manifests.size(),cached.ModEntries.size(),ms(started,std::chrono::steady_clock::now()));
                    return;
                }catch(...){}
            }
        }
    }
    const std::size_t beforeEntriesCount=m_modEntries.size();
    const std::size_t beforeAuditCount=m_audit.size();
    const std::size_t beforeManifestsCount=PS::CookedPakRegistryManifest::ReadPublished().size();
    const auto beforeKeysSnapshot=m_keys;
    std::vector<std::pair<std::string,std::string>> recordedDeclarations;
    bool anyDroppedOrRejected=false;
    ScopedAsyncPrefetcher registryPrefetcher;
    std::set<std::string> handled,handledPackages,failedOwners,unindexedOwners;
    const auto markHandled=[&](const std::string& path){
        const auto folded=PS::CookedRegistryShards::Fold(path);
        handled.insert(folded);
        const auto dot=folded.find('.');
        handledPackages.insert(dot==std::string::npos?folded:folded.substr(0,dot));
    };
    std::vector<std::pair<std::string,std::string>> pendingShards;
    const std::set<std::string> enabledOwners(owners.begin(),owners.end());
    std::unordered_map<std::string,std::string> foldedOwners;
    foldedOwners.reserve(owners.size());
    for(const auto& value:owners)foldedOwners.emplace(PS::CookedRegistryShards::Fold(value),value);
    const auto readAsset=[&](UObject* object,const std::string& path,const std::string& expectedOwner)->PS::CookedRegistryShards::Asset {
        if(!object)throw std::runtime_error("cooked registry asset could not be loaded");
        auto read=[&](const TCHAR* field)->std::string{
            auto* property=CastField<FStrProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),field));if(!property)return {};
            if(!ReflectedContract::Fits(property,object->GetClassPrivate()->GetPropertiesSize())||property->GetArrayDim()!=1||property->GetElementSize()!=sizeof(FString))
                throw std::runtime_error("cooked registry string property layout is unavailable");
            const auto* fstr=property->ContainerPtrToValuePtr<FString>(object);if(!fstr)return {};const auto& chars=fstr->GetCharArray();
            if(chars.Num()==0)return {};
            if(chars.Num()<0||chars.Num()>static_cast<int32_t>(MaxCookedRegistryBytes+1))
                throw std::runtime_error("cooked registry string length is outside its bound (UTF-16 elements="
                    +std::to_string(chars.Num())+", maximum including terminator="+std::to_string(MaxCookedRegistryBytes+1)+")");
            if(!chars.GetData()||chars.GetData()[chars.Num()-1]!=0)
                throw std::runtime_error("cooked registry string has missing storage or terminator");
            const size_t len=static_cast<size_t>(chars.Num()-1);const auto* rawData=chars.GetData();bool ascii=true;for(size_t i=0;i<len;++i)if(static_cast<uint32_t>(rawData[i])>=0x80u){ascii=false;break;}std::string text;if(ascii){text.resize(len);for(size_t i=0;i<len;++i)text[i]=static_cast<char>(rawData[i]);}else{text=RC::to_string(RC::StringType(rawData,len));}
            if(text.size()>MaxCookedRegistryBytes)throw std::runtime_error("cooked registry UTF-8 string exceeds 512 KiB (bytes="
                +std::to_string(text.size())+", maximum="+std::to_string(MaxCookedRegistryBytes)+")");
            return text;
        };
        auto document=read(TEXT("RuneSchemaRegistryJson"));if(document.empty())document=read(TEXT("RegistryJson"));if(document.empty())throw std::runtime_error("asset requires a RuneSchemaRegistryJson or RegistryJson string property");
        auto owner=read(TEXT("RegistryOwner"));if(owner.empty()) {
            if(!expectedOwner.empty())throw std::runtime_error("cooked registry asset requires an explicit RegistryOwner");
            if(path.size()>2&&path[0]=='/') {const auto slash=path.find('/',1);owner=path.substr(1,slash==std::string::npos?slash:slash-1);}
            if(owner=="Game")throw std::runtime_error("assets under /Game require an explicit RegistryOwner string");
        }
        if(!Identifier(owner)||owner=="RuneSchema"||owner=="FModel")throw std::runtime_error("cooked RegistryOwner is invalid or reserved");
        if(!expectedOwner.empty()&&owner!=expectedOwner)throw std::runtime_error("cooked registry owner does not match its enabled mod folder");
        return {owner,PS::CookedRegistryShards::ParseJson(document),document.size()};
    };
    const auto reject=[&](const std::string& path,const std::exception& error,const std::string& owner) {
        PS::RegistryEnrollment::RecordDeclaration(owner,"pak:"+path,error.what());
        PS::RegistryEnrollment::Reject("pak:"+path,error.what());
        m_audit.push_back({{"Owner","<cooked>"},{"Source","pak:"+path},{"Status","Rejected"},{"Reason",error.what()}});
        (void)PS::StructuredDiagnosticB3C::Report("RS-RGST-004","Error","Skipped","RegistryLoader",
            "Cooked registry asset rejected",error.what(),owner,"pak:"+path,path,"Validation");
        PS::Log<RC::LogLevel::Error>(STR("Cooked registry asset '{}' rejected: {}.\n"),PS::ToWideSafe(path.c_str()),PS::ToWideSafe(error.what()));
    };
    const auto consume=[&](UObject* object,const std::string& path,const std::string& expectedOwner) {
        const auto folded=PS::CookedRegistryShards::Fold(path);
        if(!handled.insert(folded).second)return;
        const auto dot=folded.find('.');
        handledPackages.insert(dot==std::string::npos?folded:folded.substr(0,dot));
        const auto root=readAsset(object,path,expectedOwner);
        if(root.Document.is_object()&&root.Document.contains("RegistryShards")){
            // Disabled content contributes neither its root nor its children,
            // even when another enabled PAK leaves metadata for it mounted.
            if(!enabledOwners.contains(root.Owner))return;
            const auto shardStart=std::chrono::steady_clock::now();
            if(registryPrefetcher.Ready()&&root.Document.at("RegistryShards").is_array()){
                for(const auto& entry:root.Document.at("RegistryShards"))
                    if(entry.is_string())registryPrefetcher.Queue(PS::ToWideSafe(entry.get_ref<const std::string&>().c_str()));
            }
            const auto group=PS::CookedRegistryShards::Resolve(path,root,[&](const std::string& child){
                return readAsset(ActorHelper::ResolveObject(PS::ToWideSafe(child.c_str())),child,root.Owner);
            });
            const auto shardResolved=std::chrono::steady_clock::now();
            auto nextEntries=m_modEntries,nextAudit=m_audit;auto previousKeys=m_keys;
            try{
                // Unlike legacy independent presentation entries, a sharded
                // root is one transaction, including its root presentations.
                for(const auto& entry:group.RootEntries){auto normalized=NormalizeEntry(entry,group.Owner);
                    nextEntries.push_back(normalized);
                    nextAudit.push_back({{"Key",normalized.at("key")},{"Owner",group.Owner},{"Source","pak:"+path},{"Status","Accepted"}});
                }
                nextAudit.push_back({{"Owner",group.Owner},{"Source","pak:"+path},{"Status","AcceptedShardGroup"},
                    {"Documents",group.Paths.size()},{"References",group.References},{"Bytes",group.Bytes}});
                PS::CookedPakRegistryManifest::PublishBatch(group.Manifests);
                m_modEntries.swap(nextEntries);m_audit.swap(nextAudit);
            }catch(...){m_keys.swap(previousKeys);throw;}
            const auto shardPublished=std::chrono::steady_clock::now();
            for(const auto& manifest:group.Manifests)PS::HelpyCacheSources::DeclareManifest(manifest);
            if(!group.Dropped.empty())anyDroppedOrRejected=true;
            ReportDropped(group.Owner,"pak:"+path,group.Dropped);
            for(const auto& manifest:group.Manifests){
                if(!manifest.Dropped.empty())anyDroppedOrRejected=true;
                ReportDropped(group.Owner,manifest.Source,manifest.Dropped);
            }
            // A page left out was still seen; it is not "unindexed".
            for(const auto& [member,reason]:group.Dropped)markHandled(member);
            const auto cacheDeclared=std::chrono::steady_clock::now();
            PS::RegistryEnrollment::RecordDeclaration(group.Owner,"pak:"+path);
            recordedDeclarations.emplace_back(group.Owner,"pak:"+path);
            for(const auto& member:group.Paths)markHandled(member);
            PS::Log<RC::LogLevel::Normal>(STR("[PAK-REGISTRY][SHARDS][READY] owner='{}' documents={} references={} bytes={} root='{}' resolve_ms={} publish_ms={} cache_ms={}.\n"),
                PS::ToWideSafe(group.Owner.c_str()),group.Paths.size(),group.References,group.Bytes,PS::ToWideSafe(path.c_str()),
                ms(shardStart,shardResolved),ms(shardResolved,shardPublished),ms(shardPublished,cacheDeclared));
        }else{
            if(PS::CookedRegistryShards::ReservedShardPath(path)||(root.Document.is_object()&&root.Document.contains("RegistryShard")))
                throw std::runtime_error("RegistryShard assets can only be enrolled through an enabled root index");
            const std::size_t auditBeforeDoc=m_audit.size();
            LoadDocument(root.Document,root.Owner,"pak:"+path);
            for(std::size_t ai=auditBeforeDoc;ai<m_audit.size();++ai)
                if(m_audit[ai].value("Status",std::string{})=="Rejected")anyDroppedOrRejected=true;
            recordedDeclarations.emplace_back(root.Owner,"pak:"+path);
        }
        PS::Log<RC::LogLevel::Normal>(STR("Registry: discovered cooked registry asset '{}' owned by '{}'.\n"),PS::ToWideSafe(path.c_str()),PS::ToWideSafe(root.Owner.c_str()));
    };
    const auto registryFiles=BuildRegistryFileTargets(owners);
    // Scan mounted container indexes once for both conventional roots and any /Registry/ or legacy candidates.
    // Reuse the background census started after GetPakFolders when roots and owners match; otherwise scan inline.
    std::optional<BackgroundPakCensus> pendingCensus;
    {
        std::lock_guard lock(BackgroundPakCensusMutex);
        pendingCensus=std::move(ActiveBackgroundPakCensus);
        ActiveBackgroundPakCensus.reset();
    }
    PS::PakDiscovery::Result packages;
    bool usedPrewarmedCensus=false;
    if(pendingCensus&&pendingCensus->Future.valid()
        &&SamePakRoots(pendingCensus->Roots,currentRoots)){
        try{
            packages=pendingCensus->Future.get();
            usedPrewarmedCensus=true;
        }catch(...){usedPrewarmedCensus=false;}
    }else if(pendingCensus&&pendingCensus->Future.valid()){
        try{pendingCensus->Future.wait();}catch(...){}
    }
    if(!usedPrewarmedCensus){
        packages=PS::PakDiscovery::ReadMountedPackages(currentRoots,"RSDragonwilds",&registryFiles,&IsRegistryCandidateEntry);
    }
    const auto censusComplete=std::chrono::steady_clock::now();
    std::size_t conventional=0, misses=0;
    std::chrono::steady_clock::duration missingTime{};
    std::chrono::steady_clock::duration consumedTime{};
    // Conventional roots run first, independent of Asset Registry enumeration.
    if(registryPrefetcher.Ready()){
        for(const auto& owner:owners){
            for(const auto* prefix:{"DA_RuneSchemaRegistry_","DA_Registry_"}){
                const auto name=std::string(prefix)+owner;
                const auto pkg="/Game/Mods/"+owner+"/Registry/"+name;
                if(packages.Complete&&!packages.Packages.contains(PS::CookedRegistryShards::Fold(pkg)))continue;
                registryPrefetcher.Queue(PS::ToWideSafe((pkg+"."+name).c_str()));
            }
        }
    }
    for(const auto& owner:owners) {
      for(const auto* prefix:{"DA_RuneSchemaRegistry_","DA_Registry_"}){
        const auto name=std::string(prefix)+owner;
        const auto path="/Game/Mods/"+owner+"/Registry/"+name+"."+name;
        if(handled.contains(PS::CookedRegistryShards::Fold(path)))continue;
        try {const auto nativePath=PS::ToWideSafe(path.c_str());
            auto* object=UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,nativePath.c_str());
            if(!object&&packages.Complete&&!packages.Packages.contains(PS::CookedRegistryShards::Fold(path.substr(0,path.find('.')))))continue;
            const auto lookup=std::chrono::steady_clock::now();
            if(!object)object=ActorHelper::ResolveObject(nativePath);
            const auto resolved=std::chrono::steady_clock::now();
            if(!object){++misses;missingTime+=resolved-lookup;continue;}
            consume(object,path,owner);++conventional;
            consumedTime+=std::chrono::steady_clock::now()-resolved;}
        catch(const std::exception& error){failedOwners.insert(owner);reject(path,error,owner);}
      }
    }
    std::size_t candidates=0;
    const auto rootsComplete=std::chrono::steady_clock::now();
    bool needsAssetRegistryScan=!packages.Complete;
    if(!needsAssetRegistryScan){
        for(const auto& pkg:packages.Packages){
            if(handledPackages.contains(pkg))continue;
            const auto slash=pkg.find_last_of('/');
            const auto leaf=slash==std::string::npos?std::string_view(pkg):std::string_view(pkg).substr(slash+1);
            const bool legacyPkg=leaf.starts_with("da_runeschemaregistry")||leaf.starts_with("rsreg_");
            if(!legacyPkg){
                const auto folderOwner=PS::CookedRegistryShards::RegistryFolderOwner(pkg+".uasset");
                if(folderOwner.empty()||!foldedOwners.contains(folderOwner))continue;
            }
            needsAssetRegistryScan=true;
            break;
        }
    }
    TArray<FAssetData> assets;bool metadataReady=false;
    if(needsAssetRegistryScan){
        try{auto interface=UAssetRegistryHelpers::GetAssetRegistry();auto* registry=static_cast<UAssetRegistry*>(interface.ObjectPointer);
            metadataReady=registry&&registry->GetAllAssets(assets,true)&&assets.Num()>=0&&assets.Num()<=262144;
        }catch(...){metadataReady=false;}
        if(!metadataReady) {
            (void)PS::LogStructuredFallback<RC::LogLevel::Warning>(
                PS::StructuredDiagnosticB3C::Report("RS-RGST-005","Warning","Partial","RegistryLoader",
                "Cooked registry discovery limited","Asset Registry metadata was unavailable; conventional enabled-mod registry declarations will still be checked.",
                {},{},"CookedRegistryAssetRegistry","Discovery"),
                STR("Cooked registry Asset Registry metadata is unavailable; conventional enabled-mod declarations will still be checked.\n"));
        }
    }
    const auto queryComplete=std::chrono::steady_clock::now();
    std::unordered_map<FName,std::string> directoryOwners;
    if(metadataReady)directoryOwners.reserve(4096);
    if(metadataReady)for(auto& asset:assets) {
            const auto nameWide=asset.AssetName().ToString();
            const bool legacy=nameWide.starts_with(TEXT("DA_RuneSchemaRegistry"))||nameWide.starts_with(TEXT("RSREG_"));
            const std::string* folderOwnerPtr=nullptr;
            std::string fallbackOwner;
            const auto directory=asset.PackagePath();
            if(directory!=NAME_None){
                auto found=directoryOwners.find(directory);
                if(found==directoryOwners.end()){
                    auto path=RC::to_string(directory.ToString());if(!path.ends_with('/'))path+='/';
                    found=directoryOwners.emplace(directory,PS::CookedRegistryShards::RegistryFolderOwner(path)).first;
                }
                folderOwnerPtr=&found->second;
            }else{
                fallbackOwner=PS::CookedRegistryShards::RegistryFolderOwner(RC::to_string(asset.PackageName().ToString())+"."+RC::to_string(nameWide));
                folderOwnerPtr=&fallbackOwner;
            }
            const auto& folderOwner=*folderOwnerPtr;
            if(!legacy&&folderOwner.empty())continue;
            const auto name=RC::to_string(nameWide);
            const auto package=RC::to_string(asset.PackageName().ToString()),path=package+"."+name;
            const auto enabled=folderOwner.empty()?foldedOwners.end():foldedOwners.find(PS::CookedRegistryShards::Fold(folderOwner));
            if(!folderOwner.empty()&&enabled==foldedOwners.end())continue;
            if(!legacy&&enabled==foldedOwners.end())continue;
            if(handled.contains(PS::CookedRegistryShards::Fold(path)))continue;
            if(++candidates>4096){reject(path,std::runtime_error("Cooked registry discovery exceeds 4096 candidate assets"),folderOwner);break;}
            if(PS::CookedRegistryShards::ReservedShardPath(path)){
                if(enabled!=foldedOwners.end())pendingShards.emplace_back(path,enabled->second);
                continue;
            }
            try {auto* object=ActorHelper::ResolveObject(PS::ToWideSafe(path.c_str()));
                if(!object)continue;
                if(!legacy&&!name.starts_with("DA_Registry_")&&!CastField<FStrProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),TEXT("RuneSchemaRegistryJson")))
                    &&!CastField<FStrProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),TEXT("RegistryJson"))))continue;
                consume(object,path,enabled==foldedOwners.end()?std::string{}:enabled->second);}
            catch(const std::exception& error){const auto begin=std::string("/Game/Mods/").size();const auto end=path.find('/',begin);const auto owner=path.starts_with("/Game/Mods/")&&end!=path.npos?path.substr(begin,end-begin):std::string{};reject(path,error,owner);}
    }
    // Metadata can list children before an aliased root; diagnose only after
    // every root has had an opportunity to enroll its complete transaction.
    for(const auto& [path,owner]:pendingShards)if(!handled.contains(PS::CookedRegistryShards::Fold(path))
        &&!failedOwners.contains(owner)&&unindexedOwners.insert(owner).second)
        reject(path,std::runtime_error("Unindexed registry shards were not enrolled; a complete enabled root is required"),owner);
    if(conventional)PS::Log<RC::LogLevel::Normal>(STR("Registry: directly loaded {} conventional cooked declaration{} missing from Asset Registry metadata.\n"),conventional,conventional==1?TEXT(""):TEXT("s"));
    if(!cacheFingerprint.empty()&&!cachePath.empty()&&!anyDroppedOrRejected
        &&failedOwners.empty()&&unindexedOwners.empty()){
        const auto allPublished=PS::CookedPakRegistryManifest::ReadPublished();
        if(allPublished.size()>beforeManifestsCount||m_modEntries.size()>beforeEntriesCount){
            PS::CookedRegistryCache::Payload toSave;
            for(std::size_t i=beforeManifestsCount;i<allPublished.size();++i){
                if(!allPublished[i].Dropped.empty()){anyDroppedOrRejected=true;break;}
                toSave.Manifests.push_back(allPublished[i]);
            }
            if(!anyDroppedOrRejected){
                for(std::size_t i=beforeEntriesCount;i<m_modEntries.size();++i)
                    toSave.ModEntries.push_back(m_modEntries[i]);
                for(std::size_t i=beforeAuditCount;i<m_audit.size();++i)
                    toSave.Audit.push_back(m_audit[i]);
                for(const auto& k:m_keys)
                    if(!beforeKeysSnapshot.contains(k))toSave.Keys.push_back(k);
                toSave.Declarations=std::move(recordedDeclarations);
                (void)PS::CookedRegistryCache::Write(cachePath,cacheFingerprint,toSave);
            }
        }
    }
    const auto finished=std::chrono::steady_clock::now();
    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [PERF][REGISTRY][PROBES] complete={} misses={} misses_ms={} consume_ms={}\n"),
        packages.Complete,misses,std::chrono::duration_cast<std::chrono::milliseconds>(missingTime).count(),
        std::chrono::duration_cast<std::chrono::milliseconds>(consumedTime).count());
    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [PERF][REGISTRY][DECLARATION-LOAD-COST] calls={} wrapper_ms={} native_ms={}; native includes engine loading and ProcessEvent callbacks.\n"),loads.Cost.Calls,loads.Cost.WrapperMs(),loads.Cost.NativeMs());
    PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [PERF][REGISTRY][DECLARATIONS] query_ms={} roots_ms={} metadata_ms={} directories={} candidates={} census_ms={} conventional_ms={} filename_targets={} census_packages={} asset_registry_scanned={}; conventional and legacy discovery retained.\n"),
        ms(rootsComplete,queryComplete),ms(started,rootsComplete),ms(queryComplete,finished),directoryOwners.size(),candidates,ms(started,censusComplete),ms(censusComplete,rootsComplete),registryFiles.size(),packages.Packages.size(),needsAssetRegistryScan);
    if(ms(started,finished)>=500)PS::ConsolidatedLog<RC::LogLevel::Normal>(STR("[RuneSchema] [summary] Timing (Registry): census={}ms (prewarmed={}), roots={}ms, ar_query={}ms, ar_scan={}ms, ar_needed={}.\n"),ms(started,censusComplete),usedPrewarmedCensus,ms(censusComplete,rootsComplete),ms(rootsComplete,queryComplete),ms(queryComplete,finished),needsAssetRegistryScan);
}

void DragonWildsRegistryLoader::LoadStandaloneNetworks() {
    namespace fs = std::filesystem;
    using Program = RC::UE4SSProgram;
    for (const auto& root : Program::get_program().get_mods_directories()) {
        std::error_code error;
        fs::directory_iterator current(root, fs::directory_options::skip_permission_denied, error), end;
        while (!error && current != end) {
            const auto folder = current->path();
            current.increment(error);
            const auto registry = folder / "registry";
            const auto network = registry / "network.jsonc";
            const auto appearance = registry / "appearance.jsonc";
            std::error_code statusError;
            const bool hasNetwork = fs::is_regular_file(network, statusError);
            const bool hasAppearance = fs::is_regular_file(appearance, statusError);
            if (!hasNetwork && !hasAppearance) continue;
            const auto name = folder.filename().native();
            const auto owner = RC::to_string(name);
            const auto folded = PS::ModFolderLayout::FoldAscii(owner);
            if (!Identifier(owner) || folded == "fmodel" || folded == "runeschema") continue;
            const auto* mod = Program::find_mod_by_name<RC::CppMod>(name,
                Program::IsInstalled::Yes, Program::IsStarted::Yes);
            if (!mod || !fs::equivalent(mod->get_path(), folder, statusError) || statusError) continue;
            for (const auto* file : {&network, &appearance}) {
                const bool appearanceOnly = file == &appearance;
                if (!(appearanceOnly ? hasAppearance : hasNetwork)) continue;
                const auto source = "ue4ss/Mods/" + owner + "/registry/" + file->filename().string();
                try {
                    if (PS::UE4SSPackages::Linked(folder) || PS::UE4SSPackages::Linked(registry)
                        || PS::UE4SSPackages::Linked(*file))
                        throw std::runtime_error("Standalone network declaration must stay in its local mod folder");
                    const auto input = PS::CookedRegistryShards::ParseJson(
                        PS::ConfigFiles::Read(*file, MaxCookedRegistryBytes), true);
                    auto document = PS::StandaloneNetworkRegistry::Select(input, owner, appearanceOnly, m_keys, m_modEntries);
                    if (!document["Entries"].empty()) LoadDocument(document, owner, source);
                } catch (const std::exception& error) {
                    (void)PS::StructuredDiagnosticB3C::Report("RS-RGST-002","Error","Skipped","RegistryLoader",
                        "Standalone network declaration rejected",error.what(),owner,source,{},"Validation");
                }
            }
        }
    }
}

void DragonWildsRegistryLoader::WriteMerged() {
    json entries=m_modEntries;
    std::sort(entries.begin(),entries.end(),[](const json& left,const json& right) {
        return left.value("key",std::string{})<right.value("key",std::string{});
    });
    std::size_t pure=0,native=0,wrappers=0,unsupported=0;
    for(const auto& entry:entries)for(const auto& row:entry.value("presentation",json::array())) {
        const auto value=row.value("classification",std::string{});
        if(value=="PureVFX")++pure;else if(value=="NativeReplicated")++native;
        else if(value=="CosmeticWrapper")++wrappers;else ++unsupported;
    }
    const json merged={{"kind","RuneSchemaRegistryBridgeManifest"},{"schemaVersion",1},{"protocolVersion",1},
        {"counts",{{"entries",entries.size()},{"modEntries",m_modEntries.size()},
            {"classifications",{{"PureVFX",pure},{"CosmeticWrapper",wrappers},{"NativeReplicated",native},{"Unsupported",unsupported}}}}},
        {"entries",std::move(entries)}};
    m_bridge.SetRegistrySnapshot(merged.dump());
    if(PS::PSConfig::Get()->GetSettings().advancedRuntime)
        PS::ConfigFiles::Write(PS::HostServices::ExportsDirectory()/"RegistryManifestAudit.json",
            json{{"Build",PS::BuildInfo::Version},{"Accepted",m_modEntries.size()},{"Entries",m_audit}}.dump(2)+"\n");
    PS::LoaderSummary("registry",m_modEntries.size(),0,m_modEntries.size(),0,0);
}

void DragonWildsRegistryLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if(phase==EEngineLifecyclePhase::PostEngineInit){
        try{LoadCookedRegistries();}
        catch(const std::exception& error){
            PS::RegistryEnrollment::Reject("cooked registry discovery",error.what());
            const bool retained=!m_modEntries.empty()||PS::CookedPakRegistryManifest::HasPublishedDeclarations();
            (void)PS::StructuredDiagnosticB3C::Report("RS-RGST-006","Error",PS::StructuredDiagnosticOutcomeEvidence::InterruptedAfter(retained),"RegistryLoader",
                "Cooked registry discovery failed",error.what(),{}, {},"CookedRegistryDiscovery","Discovery");
            PS::Log<RC::LogLevel::Error>(STR("Cooked registry discovery failed; JSON registries remain active: {}.\n"),PS::ToWideSafe(error.what()));
        }
        try { LoadStandaloneNetworks(); }
        catch (const std::exception& error) {
            (void)PS::StructuredDiagnosticB3C::Report("RS-RGST-002","Error","Skipped","RegistryLoader",
                "Standalone network discovery interrupted",error.what(),{},{},"StandaloneNetworkDiscovery","Discovery");
        }
        WriteMerged();
    }
}

void DragonWildsRegistryLoader::OnAutoReload(const RC::StringType& mod,const std::filesystem::path&) {
    (void)PS::LogStructuredFallback<RC::LogLevel::Warning>(
        PS::StructuredDiagnosticB3C::Report("RS-RGST-007","Warning","Deferred","RegistryLoader",
        "Registry changes require a restart","Live registry changes will not be applied until the game is restarted.",
        RC::to_string(mod),{},"RegistryReload","Reload"),
        TEXT("Registry changes in {} require a restart.\n"),mod);
}
}
