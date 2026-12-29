#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <nlohmann/json.hpp>
#include "Core/NativeDataFamilies.h"

namespace PS::CookedPakRegistryManifest {
    struct Lane {
        std::string Name;
        std::vector<std::string> Paths;
    };

    struct Manifest {
        struct ConsoleCommand {std::string Owner,Id,Class;};
        struct LocalService {std::string Owner,Id,Class;bool Templates=false;std::vector<std::string> ComputeProviders;};
        std::string Owner;
        std::string Source;
        std::vector<Lane> AssetLanes;
        std::set<std::string> SchemaPaths; // Folded object-path comparison keys; declared paths retain their original spelling.
        nlohmann::json LoaderDefinitions=nlohmann::json::object();
        std::vector<std::string> WearableMeshData;
        std::vector<std::string> MeleeAttackClasses;
        std::vector<std::string> RangedAttackClasses;
        std::vector<std::string> WorldComponents; // Mod-owned nonreplicated GameState components.
        std::vector<ConsoleCommand> ConsoleCommands;
        std::vector<LocalService> LocalServices;
        std::vector<std::string> CacheAssets; // Exact original artwork declarations; never native gameplay registration.
        // Sections or single paths that failed validation and were left out. The rest of the document
        // still registers, so one bad declaration never hides a mod's other items. Same input, same result.
        std::vector<std::pair<std::string,std::string>> Dropped; // {section or "section path", reason}
        std::uint64_t Fingerprint = 0;
    };

    namespace Detail {
        inline std::mutex Mutex;
        inline std::vector<std::shared_ptr<const Manifest>> Manifests;
        inline const Manifest& Value(const Manifest& value){return value;}
        inline const Manifest& Value(const std::shared_ptr<const Manifest>& value){return *value;}

        inline bool ValidAssetPath(const std::string& value)
        {
            if (value.empty() || value.size() > 1024 || value.front() != '/'
                || value.find("..") != std::string::npos
                || value.find_first_of("\r\n\t") != std::string::npos)
                return false;
            const auto mountEnd = value.find('/', 1);
            if (mountEnd == std::string::npos || mountEnd == 1) return false;
            const auto mount = value.substr(1, mountEnd - 1);
            if (mount == "Script" || mount == "Engine") return false;
            return std::all_of(mount.begin(), mount.end(), [](unsigned char c) {
                return std::isalnum(c) || c == '_' || c == '-' || c == '.';
            });
        }

        inline void Hash(std::uint64_t& value, std::string_view text)
        {
            constexpr std::uint64_t Prime = 1099511628211ull;
            for (const auto byte : text)
            {
                value ^= static_cast<unsigned char>(byte);
                value *= Prime;
            }
            value ^= 0xff;
            value *= Prime;
        }

        inline std::string Fold(std::string value){for(auto& c:value)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;}
        inline bool OwnedObjectPath(const std::string& path,const std::string& owner){
            if(owner.empty()||owner.size()>96||!std::all_of(owner.begin(),owner.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.';})
                ||!ValidAssetPath(path)||path.find_first_of("\\: ")!=path.npos
                ||std::any_of(path.begin(),path.end(),[](unsigned char c){return c<33||c>126;}))return false;
            const auto dot=path.find('.',path.find_last_of('/')+1);
            const auto folded=Fold(path),name=Fold(owner);
            if(name=="game"||name=="engine"||name=="script"||name=="runeschema"||name=="fmodel")return false;
            return dot!=path.npos&&dot<path.size()-1&&path.find('.',dot+1)==path.npos
                &&(folded.starts_with("/"+name+"/")||folded.starts_with("/game/mods/"+name+"/"));
        }

        inline bool LocalServicePath(const std::string& path,const std::string& owner){
            if(OwnedObjectPath(path,owner))return true;
            return Fold(path).starts_with("/game/"+Fold(owner)+"/")&&OwnedObjectPath(path.substr(0,6)+"Mods/"+path.substr(6),owner);
        }
        inline bool ServiceToken(const std::string& value){return !value.empty()&&value.size()<=96&&value!="."&&value!=".."&&std::all_of(value.begin(),value.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.';});}

        using Drops=std::vector<std::pair<std::string,std::string>>;
        // With drops, a malformed, invalid or duplicate row is skipped and recorded; the array shape and
        // the document limit still fail the whole lane.
        inline std::vector<std::string> ReadPaths(const nlohmann::json& root,
            const char* field, std::size_t& total,std::set<std::string>* schemaPaths=nullptr,Drops* drops=nullptr)
        {
            if (!root.contains(field)) return {};
            const auto& value = root.at(field);
            if (!value.is_array() || value.size() > 4096)
                throw std::runtime_error(std::string("NativeRegistries.") + field
                    + " must be an array with at most 4096 cooked asset paths");
            std::vector<std::string> result;
            std::set<std::string> unique;
            result.reserve(value.size());
            for (const auto& row : value)
            {
                std::string path;
                const auto skip=[&](const std::string& reason){
                    if(!drops)throw std::runtime_error(reason);
                    drops->emplace_back(std::string(field)+" "+(path.empty()?row.dump().substr(0,160):path.substr(0,256)),reason);
                };
                if(row.is_string())path=row.get<std::string>();
                else if(row.is_object()&&row.size()==2&&row.contains("Path")&&row["Path"].is_string()
                    &&row.contains("Source")&&row["Source"]=="Schema"&&schemaPaths){
                    path=row["Path"].get<std::string>();
                }else{skip(std::string("NativeRegistries.")+field+" requires an object path or {Path, Source: Schema} reference");continue;}
                if (!ValidAssetPath(path)){
                    skip(std::string("NativeRegistries.") + field + " contains an invalid cooked asset path");continue;}
                if (!unique.insert(Fold(path)).second){
                    skip(std::string("NativeRegistries.") + field + " contains a duplicate cooked asset path");continue;}
                if(row.is_object())schemaPaths->insert(Fold(path));
                result.push_back(std::move(path));
                if (++total > 16384)
                    throw std::runtime_error(
                        "NativeRegistries exceeds the 16384-path document limit");
            }
            return result;
        }
    }

    inline std::optional<Manifest> Parse(const nlohmann::json& document, const std::string& owner,
        const std::string& source)
    {
        if (!document.is_object() || (!document.contains("NativeRegistries")&&!document.contains("LoaderDefinitions")))
            return std::nullopt;
        static const auto emptyNative = nlohmann::json::object();
        const auto nativeField = document.find("NativeRegistries");
        const auto& native = nativeField == document.end() ? emptyNative : *nativeField;
        if (!native.is_object())
            throw std::runtime_error("NativeRegistries must be an object");
        static constexpr std::array<const char*, 28> Allowed{{
            "Items", "Recipes", "Quests", "CombatSpells", "UtilitySpells", "Prayers", "Gods",
            "Journals", "Lore",
            "EquipmentEffects", "WearableMeshData", "MeleeAttackClasses",
            "RangedAttackClasses", "WorldComponents", "ConsoleCommands", "LocalServices", "CacheAssets", "Skills", "SkillPerks", "Enums", "Buildings",
            "AIDataAssets", "DifficultySettings", "Emotes", "Followers", "Runecrafting", "StatusEffects", "WeatherProfiles"}};
        Manifest result;
        result.Owner = owner;
        result.Source = source;
        std::size_t total = 0;
        // A failing section is left out on its own; the document limit still rejects everything.
        const auto isolate=[&](const std::string& lane,auto&& work){
            const auto before=total;
            try{work();}
            catch(const std::exception& error){
                if(std::string_view(error.what()).find("document limit")!=std::string_view::npos)throw;
                total=before;result.Dropped.emplace_back(lane,error.what());
            }
        };
        for (const auto& [key, unused] : native.items())
        {
            (void)unused;
            if (std::ranges::find(Allowed, key) == Allowed.end()&&!PS::NativeDataFamilies::Find(key))
                result.Dropped.emplace_back(key,"NativeRegistries contains unsupported lane '"+key+"'");
        }
        for (const auto* lane : {"Items", "Recipes", "Quests", "CombatSpells",
            "UtilitySpells", "Prayers", "Gods", "EquipmentEffects", "Journals", "Lore"})
            isolate(lane,[&]{
                // One bad item path drops that path only; the mod's other items still register.
                auto paths = Detail::ReadPaths(native, lane, total,&result.SchemaPaths,&result.Dropped);
                if (!paths.empty()) result.AssetLanes.push_back({lane, std::move(paths)});
            });
        for(const auto* lane:{"Skills","SkillPerks","Enums"})isolate(lane,[&]{
            auto paths=Detail::ReadPaths(native,lane,total);std::set<std::string> unique;
            for(const auto& path:paths){
                if(!Detail::OwnedObjectPath(path,owner))throw std::runtime_error(std::string("NativeRegistries.")+lane+" requires full mod-owned cooked object paths");
                if(!unique.insert(Detail::Fold(path)).second)throw std::runtime_error("Duplicate mod-owned object path (case-insensitive)");
            }
            std::ranges::sort(paths);
            if(!paths.empty())result.AssetLanes.push_back({lane,std::move(paths)});
        });
        isolate("Buildings",[&]{
        auto buildings=Detail::ReadPaths(native,"Buildings",total);
        std::set<std::string> buildingPaths;
        for(const auto& path:buildings){
            const auto dot=path.find('.',path.find_last_of('/')+1);
            if(dot==path.npos||dot==path.size()-1||path.find('.',dot+1)!=path.npos||path.find_first_of("\\: ")!=path.npos
                ||std::any_of(path.begin(),path.end(),[](unsigned char c){return c<33||c>126;})
                ||!buildingPaths.insert(Detail::Fold(path)).second)
                throw std::runtime_error("Buildings requires unique full cooked object paths, not class or schema references");
        }
        if(!buildings.empty())result.AssetLanes.push_back({"Buildings",std::move(buildings)});
        });
        for(const auto& family:PS::NativeDataFamilies::Families)isolate(family.Lane,[&]{
            auto paths=Detail::ReadPaths(native,family.Lane,total);std::set<std::string> unique;
            for(const auto& path:paths){
                const auto dot=path.find('.',path.find_last_of('/')+1);
                if(dot==path.npos||dot==path.size()-1||path.find('.',dot+1)!=path.npos||path.find_first_of("\\: ")!=path.npos
                    ||std::any_of(path.begin(),path.end(),[](unsigned char c){return c<33||c>126;}))throw std::runtime_error(std::string("NativeRegistries.")+family.Lane+" requires exact cooked object paths");
                if(!unique.insert(Detail::Fold(path)).second)throw std::runtime_error("Duplicate cooked object path (case-insensitive)");
            }
            std::ranges::sort(paths);if(!paths.empty())result.AssetLanes.push_back({family.Lane,std::move(paths)});
        });
        for(const auto* lane:{"AIDataAssets","DifficultySettings","Emotes","Followers","Runecrafting","StatusEffects","WeatherProfiles"})isolate(lane,[&]{
            auto paths=Detail::ReadPaths(native,lane,total);std::set<std::string> unique;
            for(const auto& path:paths){
                const auto dot=path.find('.',path.find_last_of('/')+1);
                if(dot==path.npos||dot==path.size()-1||path.find('.',dot+1)!=path.npos||path.find_first_of("\\: ")!=path.npos
                    ||std::any_of(path.begin(),path.end(),[](unsigned char c){return c<33||c>126;}))throw std::runtime_error(std::string("NativeRegistries.")+lane+" requires exact cooked object paths");
                if(!unique.insert(Detail::Fold(path)).second)throw std::runtime_error("Duplicate cooked object path (case-insensitive)");
            }
            std::ranges::sort(paths);if(!paths.empty())result.AssetLanes.push_back({lane,std::move(paths)});
        });
        isolate("WearableMeshData",[&]{result.WearableMeshData = Detail::ReadPaths(
            native, "WearableMeshData", total,&result.SchemaPaths);});
        isolate("MeleeAttackClasses",[&]{result.MeleeAttackClasses = Detail::ReadPaths(
            native, "MeleeAttackClasses", total);});
        isolate("RangedAttackClasses",[&]{result.RangedAttackClasses = Detail::ReadPaths(
            native, "RangedAttackClasses", total);});
        isolate("WorldComponents",[&]{auto paths = Detail::ReadPaths(native,"WorldComponents",total);
        for(const auto& path:paths)
            if(!Detail::OwnedObjectPath(path,owner)||!path.ends_with("_C"))
                throw std::runtime_error("NativeRegistries.WorldComponents requires mod-owned cooked component class paths ending in _C");
        result.WorldComponents=std::move(paths);});
        if(native.contains("LocalServices"))isolate("LocalServices",[&]{std::vector<Manifest::LocalService> services;
            const auto& declarations=native.at("LocalServices");std::set<std::string> ids,classes;
            if(!declarations.is_array()||declarations.size()>256)throw std::runtime_error("LocalServices requires at most 256 declarations");
            for(const auto& row:declarations){
                if(!row.is_object()||row.size()<3||!row.contains("Version")||!row.at("Version").is_number_integer()||row.at("Version")!=1
                    ||!row.contains("Id")||!row.at("Id").is_string()||!row.contains("Class")||!row.at("Class").is_string())throw std::runtime_error("LocalServices requires Version 1, Id and Class");
                for(const auto& [key,value]:row.items())if(key!="Version"&&key!="Id"&&key!="Class"&&key!="Templates"&&key!="ComputeProviders")throw std::runtime_error("Unknown LocalServices field");
                Manifest::LocalService service{owner,row.at("Id").get<std::string>(),row.at("Class").get<std::string>()};
                if(!Detail::ServiceToken(service.Id)||!ids.insert(Detail::Fold(service.Id)).second||!Detail::LocalServicePath(service.Class,owner)||!service.Class.ends_with("_C")||!classes.insert(Detail::Fold(service.Class)).second)throw std::runtime_error("LocalServices requires unique IDs and mod-owned component classes");
                if(row.contains("Templates")){if(!row.at("Templates").is_boolean())throw std::runtime_error("LocalServices Templates must be boolean");service.Templates=row.at("Templates").get<bool>();}
                if(row.contains("ComputeProviders")){
                    const auto& providers=row.at("ComputeProviders");std::set<std::string> unique;
                    if(!providers.is_array()||providers.size()>32)throw std::runtime_error("LocalServices ComputeProviders requires at most 32 provider IDs");
                    for(const auto& value:providers){if(!value.is_string())throw std::runtime_error("ComputeProviders requires strings");const auto text=value.get<std::string>();const auto slash=text.find('/');
                        if(slash==text.npos||!Detail::ServiceToken(text.substr(0,slash))||!Detail::ServiceToken(text.substr(slash+1))||!text.starts_with(owner+".")||!unique.insert(text).second)throw std::runtime_error("ComputeProviders must identify unique owner-prefixed PluginId/ProviderId pairs");
                        service.ComputeProviders.push_back(text);
                    }
                }
                if(!service.Templates&&service.ComputeProviders.empty())throw std::runtime_error("LocalServices must request templates or native compute");
                services.push_back(std::move(service));if(++total>16384)throw std::runtime_error("Cooked registry exceeds the 16384-reference document limit");
            }
            result.LocalServices=std::move(services);
        });
        if(native.contains("ConsoleCommands"))isolate("ConsoleCommands",[&]{std::vector<Manifest::ConsoleCommand> commands;
            const auto& declarations=native.at("ConsoleCommands");std::set<std::string> ids;
            if(!declarations.is_array()||declarations.size()>256)throw std::runtime_error("ConsoleCommands requires at most 256 declarations");
            for(const auto& entry:declarations){
                if(!entry.is_object()||entry.size()!=3||!entry.contains("Version")||!entry.at("Version").is_number_integer()||entry.at("Version")!=1
                    ||!entry.contains("Id")||!entry.at("Id").is_string()||!entry.contains("Class")||!entry.at("Class").is_string())
                    throw std::runtime_error("ConsoleCommands requires only Version: 1, Id and Class");
                const auto id=entry.at("Id").get<std::string>(),path=entry.at("Class").get<std::string>();
                if(id.empty()||id.size()>96||id=="."||id==".."||!std::all_of(id.begin(),id.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.';})
                    ||!ids.insert(Detail::Fold(id)).second||!Detail::OwnedObjectPath(path,owner)||!path.ends_with("_C"))
                    throw std::runtime_error("ConsoleCommands requires unique token IDs and mod-owned component class paths ending in _C");
                commands.push_back({owner,id,path});
                if(++total>16384)throw std::runtime_error("Cooked registry exceeds the 16384-reference document limit");
            }
            result.ConsoleCommands=std::move(commands);
        });
        isolate("CacheAssets",[&]{auto artwork = Detail::ReadPaths(native,"CacheAssets",total);
        for(const auto& path:artwork){
            const auto dot=path.find('.',path.find_last_of('/')+1);
            if(dot==path.npos||dot==path.size()-1||path.find_first_of("\\:")!=path.npos
                ||std::any_of(path.begin(),path.end(),[](unsigned char c){return c<32||c==127;}))
                throw std::runtime_error("NativeRegistries.CacheAssets requires full original artwork object paths");
        }
        result.CacheAssets=std::move(artwork);});
        if(document.contains("LoaderDefinitions"))isolate("LoaderDefinitions",[&]{
            const auto& definitions=document.at("LoaderDefinitions");
            if(!definitions.is_object())throw std::runtime_error("LoaderDefinitions must be an object");
            auto accepted=nlohmann::json::object();
            for(const auto& [lane,entries]:definitions.items())isolate("LoaderDefinitions."+lane,[&]{
                if(lane!="Recipes"&&lane!="Journals"&&lane!="Lore"&&lane!="Buildings"&&lane!="DataTables")throw std::runtime_error("Unsupported cooked loader lane: "+lane);
                if(!entries.is_object()||entries.size()>4096)throw std::runtime_error("Cooked loader lane must be an object with at most 4096 entries");
                std::set<std::string> unique;
                for(const auto& [path,body]:entries.items()){
                    const auto [folded, inserted] = unique.insert(Detail::Fold(path));
                    if(!inserted)throw std::runtime_error("Duplicate cooked loader object path (case-insensitive)");
                    if(result.SchemaPaths.contains(*folded))
                        throw std::runtime_error("LoaderDefinitions edits existing cooked assets; use the owning loose loader for schema-created assets, and NativeRegistries to announce their runtime paths");
                    if(!Detail::ValidAssetPath(path)||path.rfind('.')==std::string::npos||path.rfind('.')<=path.rfind('/')||path.back()=='.'||!body.is_object())
                        throw std::runtime_error("Cooked loader definitions require full object-path keys and object bodies");
                    if(lane=="DataTables"){
                        if(!Detail::OwnedObjectPath(path,owner)||body.size()!=1||!body.contains("Target")||!body.at("Target").is_string())
                            throw std::runtime_error("Cooked DataTables requires a mod-owned source table and only a Target string");
                        const auto target=body.at("Target").get<std::string>();const auto dot=target.find('.',target.find_last_of('/')+1);
                        if(!target.starts_with("/Game/")||!Detail::ValidAssetPath(target)||dot==target.npos||dot==target.size()-1||target.find('.',dot+1)!=target.npos
                            ||target.find_first_of("\\: ")!=target.npos||Detail::Fold(target)==Detail::Fold(path)
                            ||std::any_of(target.begin(),target.end(),[](unsigned char c){return c<33||c>126;}))
                            throw std::runtime_error("Cooked DataTables Target must be an exact vanilla /Game object path");
                    }
                    for(const auto* directive:{"$Patch","$Clone","$Target","VendorID","RuneSchemaVendors","VanillaVendors"})if(body.contains(directive))
                        throw std::runtime_error("Cooked declarations reference existing assets; use loose definitions for patches, clones or vendor offers");
                    if(body.contains("Unlock")&&!body.at("Unlock").is_boolean())throw std::runtime_error("Cooked Unlock must be boolean");
                    if(lane=="Buildings"){
                        const auto dot=path.find('.',path.find_last_of('/')+1);
                        if(path.find('.',dot+1)!=path.npos||path.find_first_of("\\: ")!=path.npos
                            ||std::any_of(path.begin(),path.end(),[](unsigned char c){return c<33||c>126;}))
                            throw std::runtime_error("Cooked building definitions require exact object paths");
                        for(const auto& [field,value]:body.items()){
                            if(field!="Unlock"&&field!="AddTo"&&field!="PersistenceID"&&field!="InternalName")
                                throw std::runtime_error("Cooked buildings permit only identity assertions, AddTo and Unlock; gameplay stays cooked");
                            if(field=="PersistenceID"||field=="InternalName")
                                if(!value.is_string()||value.get_ref<const std::string&>().empty()||value.get_ref<const std::string&>().size()>1024
                                    ||value.get_ref<const std::string&>().find_first_of("\r\n\t")!=std::string::npos||value.get_ref<const std::string&>().find('\0')!=std::string::npos)
                                    throw std::runtime_error("Cooked building identity assertions must be nonempty bounded strings");
                        }
                        if(body.contains("AddTo")){
                            const auto& placement=body.at("AddTo");
                            const auto entries=placement.is_array()?placement:nlohmann::json::array({placement});
                            if(entries.empty()||entries.size()>64)throw std::runtime_error("Cooked building AddTo requires 1 to 64 placements");
                            for(const auto& entry:entries){
                                if(!entry.is_object()||!entry.contains("Collection")||!entry.at("Collection").is_string()
                                    ||entry.at("Collection").get_ref<const std::string&>().empty()||entry.at("Collection").get_ref<const std::string&>().size()>256)
                                    throw std::runtime_error("Cooked building AddTo requires a bounded Collection string");
                                if(entry.at("Collection").get_ref<const std::string&>().find_first_of("\r\n\t")!=std::string::npos
                                    ||entry.at("Collection").get_ref<const std::string&>().find('\0')!=std::string::npos)
                                    throw std::runtime_error("Cooked building Collection contains a control character");
                                for(const auto& [field,value]:entry.items())if(field!="Collection"&&field!="PageIndex")
                                    throw std::runtime_error("Cooked building placement accepts only Collection and PageIndex");
                                if(entry.contains("PageIndex")&&(!entry.at("PageIndex").is_number_integer()
                                    ||entry.at("PageIndex").get<int64_t>()<0||entry.at("PageIndex").get<int64_t>()>2147483647))
                                    throw std::runtime_error("Cooked building PageIndex must be a nonnegative int32");
                            }
                        }
                    }
                    if(++total>16384)throw std::runtime_error("Cooked registry exceeds the 16384-reference document limit");
                }
                accepted[lane]=entries;
            });
            result.LoaderDefinitions=std::move(accepted);
        });
        if (!total)
            throw std::runtime_error(result.Dropped.empty()?"Cooked registry must declare at least one asset or loader definition"
                :"Nothing in this registry document was usable; first problem: "+result.Dropped.front().second);

        std::uint64_t hash = 14695981039346656037ull;
        Detail::Hash(hash, owner);
        for (const auto& lane : result.AssetLanes)
        {
            Detail::Hash(hash, lane.Name);
            for (const auto& path : lane.Paths) Detail::Hash(hash, path);
        }
        Detail::Hash(hash, "WearableMeshData");
        for (const auto& path : result.WearableMeshData) Detail::Hash(hash, path);
        Detail::Hash(hash, "MeleeAttackClasses");
        for (const auto& path : result.MeleeAttackClasses) Detail::Hash(hash, path);
        Detail::Hash(hash, "RangedAttackClasses");
        for (const auto& path : result.RangedAttackClasses) Detail::Hash(hash, path);
        Detail::Hash(hash,"CacheAssets");for(const auto& path:result.CacheAssets)Detail::Hash(hash,path);
        if(!result.WorldComponents.empty()){Detail::Hash(hash,"WorldComponents");for(const auto& path:result.WorldComponents)Detail::Hash(hash,path);}
        if(!result.ConsoleCommands.empty()){Detail::Hash(hash,"ConsoleCommands");for(const auto& command:result.ConsoleCommands){Detail::Hash(hash,command.Id);Detail::Hash(hash,command.Class);}}
        if(!result.LocalServices.empty()){Detail::Hash(hash,"LocalServices");for(const auto& service:result.LocalServices){Detail::Hash(hash,service.Id);Detail::Hash(hash,service.Class);Detail::Hash(hash,service.Templates?"Templates":"");for(const auto& provider:service.ComputeProviders)Detail::Hash(hash,provider);}}
        Detail::Hash(hash,result.LoaderDefinitions.dump());
        if(!result.SchemaPaths.empty()){Detail::Hash(hash,"SchemaReferences");for(const auto& path:result.SchemaPaths)Detail::Hash(hash,path);}
        if(!result.Dropped.empty()){Detail::Hash(hash,"Dropped");for(const auto& [lane,reason]:result.Dropped)Detail::Hash(hash,lane);}
        result.Fingerprint = hash;
        return result;
    }

    inline void Upsert(std::vector<Manifest>& manifests,const Manifest& result) {
        auto existing = std::ranges::find_if(manifests,
            [&](const Manifest& value) {return value.Owner==result.Owner&&value.Source==result.Source;});
        if(existing==manifests.end())manifests.push_back(result);else *existing=result;
    }
    inline bool HasPublishedDeclarations(){std::scoped_lock lock(Detail::Mutex);return !Detail::Manifests.empty();}
    // Hold the published immutable documents for one pass without copying every
    // recipe body. A later publication cannot invalidate an in-flight reader.
    inline auto ReadPublished() {
        std::scoped_lock lock(Detail::Mutex);
        auto owners=Detail::Manifests;
        return std::views::transform(std::move(owners), [](const auto& p) -> const Manifest& {return *p;});
    }
    inline std::vector<Manifest> Snapshot()
    {
        std::scoped_lock lock(Detail::Mutex);
        std::vector<Manifest> result;result.reserve(Detail::Manifests.size());
        for(const auto& manifest:Detail::Manifests)result.push_back(*manifest);
        return result;
    }

    inline std::vector<std::pair<std::string,std::string>> WorldComponentClasses(){
        std::scoped_lock lock(Detail::Mutex);
        std::vector<std::pair<std::string,std::string>> result;
        for(const auto& manifest:Detail::Manifests)for(const auto& path:manifest->WorldComponents)
            result.emplace_back(manifest->Owner,path);
        return result;
    }

    inline std::vector<Manifest::ConsoleCommand> ConsoleCommandDefinitions(){
        std::scoped_lock lock(Detail::Mutex);std::vector<Manifest::ConsoleCommand> result;
        for(const auto& manifest:Detail::Manifests)result.insert(result.end(),manifest->ConsoleCommands.begin(),manifest->ConsoleCommands.end());
        return result;
    }

    inline std::vector<Manifest::LocalService> LocalServiceDefinitions(){
        std::scoped_lock lock(Detail::Mutex);std::vector<Manifest::LocalService> result;
        for(const auto& manifest:Detail::Manifests)result.insert(result.end(),manifest->LocalServices.begin(),manifest->LocalServices.end());return result;
    }

    struct Definition {std::string Owner,Source,Path;nlohmann::json Body;bool Explicit=false;};
    template<class Manifests> inline std::vector<Definition> MergeDefinitions(const Manifests& manifests,const std::string& lane,bool validateOnly=false) {
        if(lane!="Recipes"&&lane!="Journals"&&lane!="Lore"&&lane!="Buildings"&&lane!="DataTables")throw std::runtime_error("Unsupported cooked definition lane");
        struct View {const Manifest* Origin;const std::string* Path;const nlohmann::json* Body;bool Explicit;};
        std::map<std::string,View> merged;
        const auto bodyFor=[&](const View& value){
            auto body=value.Body?*value.Body:nlohmann::json::object();
            if(lane!="DataTables"&&!body.contains("Unlock"))body["Unlock"]=false;
            return body;
        };
        const auto add=[&](const Manifest& manifest,const std::string& path,const nlohmann::json* body,bool explicitBody){
            const View value{&manifest,&path,body,explicitBody};
            auto [entry,inserted]=merged.emplace(Detail::Fold(path),value);
            if(inserted)return;
            if(lane=="Buildings"&&Detail::Fold(entry->second.Origin->Owner)!=Detail::Fold(manifest.Owner))
                throw std::runtime_error("Conflicting cooked building owner: "+path);
            if(value.Explicit&&!entry->second.Explicit){entry->second=value;return;}
            if(!value.Explicit)return;
            if(*entry->second.Body!=*value.Body&&bodyFor(entry->second)!=bodyFor(value))
                throw std::runtime_error("Conflicting cooked "+lane+" declaration: "+path);
        };
        for(const auto& source:manifests){const auto& manifest=Detail::Value(source);
            for(const auto& assets:manifest.AssetLanes)if(assets.Name==lane)for(const auto& path:assets.Paths){
                // A loose /recipes or /journal loader owns construction and
                // policy for its runtime asset. Do not synthesize a second,
                // cooked-style definition before that asset exists.
                if(manifest.SchemaPaths.contains(Detail::Fold(path)))continue;
                add(manifest,path,nullptr,false);
            }
            if(manifest.LoaderDefinitions.contains(lane))for(const auto& [path,body]:manifest.LoaderDefinitions.at(lane).items())
                add(manifest,path,&body,true);
        }
        // One native journal asset must not receive competing policies from
        // the journal and lore services during the same initialization.
        if(lane=="Journals"||lane=="Lore"){
            const std::string other=lane=="Journals"?"Lore":"Journals";
            for(const auto& source:manifests){const auto& manifest=Detail::Value(source);
                for(const auto& assets:manifest.AssetLanes)if(assets.Name==other)for(const auto& path:assets.Paths)
                    if(merged.contains(Detail::Fold(path)))throw std::runtime_error("Cooked journal path declared in both Journals and Lore: "+path);
                if(manifest.LoaderDefinitions.contains(other))for(const auto& [path,body]:manifest.LoaderDefinitions.at(other).items())
                    if(merged.contains(Detail::Fold(path)))throw std::runtime_error("Cooked journal path declared in both Journals and Lore: "+path);
            }
        }
        std::vector<Definition> result;
        if(!validateOnly){result.reserve(merged.size());for(const auto& [path,value]:merged)
            result.push_back({value.Origin->Owner,value.Origin->Source,*value.Path,bodyFor(value),value.Explicit});}
        return result;
    }
    inline std::vector<Definition> Definitions(const std::string& lane) {std::scoped_lock lock(Detail::Mutex);return MergeDefinitions(Detail::Manifests,lane);}

    // Declaration publication only: every native class/reference still has to
    // pass the normal registrar/loader checks before it can authorize cleanup.
    inline void PublishBatch(const std::vector<Manifest>& batch) {
        std::scoped_lock lock(Detail::Mutex);
        auto next=Detail::Manifests;
        for(const auto& manifest:batch){
            auto found=std::ranges::find_if(next,[&](const auto& value){return value->Owner==manifest.Owner&&value->Source==manifest.Source;});
            auto updated=std::make_shared<const Manifest>(manifest);
            if(found==next.end())next.push_back(std::move(updated));else *found=std::move(updated);
        }
        std::map<std::string,std::pair<std::string,std::string>> ownership;
        for(const auto& manifest:next)for(const auto& lane:manifest->AssetLanes)if(lane.Name=="Skills"||lane.Name=="SkillPerks"||lane.Name=="Enums")
            for(const auto& path:lane.Paths){const auto claim=std::pair{Detail::Fold(manifest->Owner),lane.Name};
                const auto [found,inserted]=ownership.emplace(Detail::Fold(path),claim);
                if(!inserted&&found->second!=claim)throw std::runtime_error("Conflicting owner or native lane for cooked object: "+path);
            }
        // Previously published lanes already passed validation. Removing a
        // declaration cannot introduce a conflict. Check every incoming lane
        // against all retained declarations, including the journal/lore pair.
        const auto touches=[&](std::string_view name) {
            return std::ranges::any_of(batch,[&](const Manifest& m) {
                return m.LoaderDefinitions.contains(std::string(name)) ||
                    std::ranges::any_of(m.AssetLanes,[&](const Lane& a){return a.Name==name;});
            });
        };
        const bool journals=touches("Journals")||touches("Lore");
        for(const auto* lane:{"Recipes","Journals","Lore","Buildings"})
            if((std::string_view(lane)=="Journals"||std::string_view(lane)=="Lore") ? journals : touches(lane))
                (void)MergeDefinitions(next,lane,true);
        // Existing immutable manifests are shared. Only incoming data is copied;
        // every allocation and conflict check finishes before the no-throw commit.
        static_assert(noexcept(Detail::Manifests.swap(next)));
        Detail::Manifests.swap(next);
    }
    inline bool Publish(const nlohmann::json& document, const std::string& owner,
        const std::string& source, Manifest* published = nullptr)
    {
        const auto result=Parse(document,owner,source);
        if(!result)return false;
        // Loose and single cooked documents use the same all-or-nothing
        // conflict validation as sharded declarations.
        PublishBatch({*result});
        if(published)*published=*result;
        return true;
    }

    // Pre-validated cache fast path: when no loose declarations were published yet,
    // all manifests in the fingerprinted cache already passed PublishBatch validation.
    // If any prior declarations exist, fall through to full PublishBatch conflict checking.
    inline void PublishPrevalidatedBatch(std::vector<Manifest>&& batch) {
        {
            std::scoped_lock lock(Detail::Mutex);
            if (Detail::Manifests.empty()) {
                std::vector<std::shared_ptr<const Manifest>> next;
                next.reserve(batch.size());
                for (auto& manifest : batch)
                    next.push_back(std::make_shared<const Manifest>(std::move(manifest)));
                Detail::Manifests.swap(next);
                return;
            }
        }
        PublishBatch(batch);
    }

    inline void Reset()
    {
        std::scoped_lock lock(Detail::Mutex);
        Detail::Manifests.clear();
    }
}
