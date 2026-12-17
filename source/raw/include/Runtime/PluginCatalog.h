#include "RuntimePaths.h"
#include "Core/CacheBundleIO.h"
#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace PS::PluginCatalog {
namespace fs = std::filesystem;
struct Plugin {
    std::string Id,Name,Version,BuiltForRuneSchema,ConsoleMessage,Host="game",ModOwner;
    int ApiVersion=0;
    bool Enabled=true,Required=false,MountPaks=true,ServerCompatible=false;
    bool PreferSharedRegistry=false;
    fs::path Root,DllRoot,PaksRoot,ScriptsRoot,EntryPoint;
    // Host=helpy only: an optional in-game native half loaded by RuneSchema core
    // (GameEntryPoint/GameCapabilities) and an opt-in RuneSchema content root.
    fs::path GameEntryPoint,ContentRoot;
    std::vector<std::string> Capabilities,Connections,GameCapabilities;
    std::vector<std::pair<std::string,std::string>> Dependencies;
};
// Built-in runtime services opt in explicitly. UI-only and other bundled
// plugins retain their existing restrictions, even if a manifest is edited.
inline bool DedicatedEligible(const Plugin& manifest) {
    if (manifest.Host!="game" || !manifest.Enabled) return false;
    if (manifest.Id=="RuneSchema.Helpy" || manifest.Id=="RSNetworking") return true;
    if (!manifest.ServerCompatible) return false;
    if (!manifest.ModOwner.empty() || !manifest.GameEntryPoint.empty()) return true;
    return manifest.Id=="RSSaves" || manifest.Id=="RuneSchema.RegionBridge";
}
struct OrderEntry { std::string Id;bool Enabled=true;size_t Position=0; };
// Set for the whole process when the plugin-update lock could not be taken at startup:
// Helpy/plugins children (the externally updated folders) are then never scanned.
inline std::atomic<bool>& UpdatablePluginsBlocked(){static std::atomic<bool> value{false};return value;}
inline std::vector<fs::path> PakDirectories(const Plugin& plugin) {
    std::vector<fs::path> result;if(!plugin.MountPaks)return result;std::error_code error;
    if(!fs::exists(plugin.PaksRoot,error))return result;
    if(!fs::is_directory(plugin.PaksRoot,error)||fs::is_symlink(fs::symlink_status(plugin.PaksRoot,error)))
        throw std::runtime_error("Plugin paks path is not a safe directory: "+plugin.Id);
    for(const auto& package:fs::directory_iterator(plugin.PaksRoot,fs::directory_options::skip_permission_denied,error)) {
        if(error)throw std::runtime_error("Unable to enumerate plugin paks: "+plugin.Id);
        if(plugin.PreferSharedRegistry){auto name=package.path().filename().wstring();std::transform(name.begin(),name.end(),name.begin(),::towlower);if(name==L"registrybridge")continue;}
        if(package.is_symlink(error))throw std::runtime_error("Symlinks are not allowed under plugin paks: "+plugin.Id);
        if(!package.is_directory(error)) {
            if(!package.is_regular_file(error))continue;
            auto extension=package.path().extension().wstring();
            std::transform(extension.begin(),extension.end(),extension.begin(),::towlower);
            if(extension==L".pak"||extension==L".ucas"||extension==L".utoc")
                throw std::runtime_error("Container files must be inside paks/<PackageName>/: "+plugin.Id);
            continue; // Mod-manager markers and unrelated files are not plugin content.
        }
        struct Parts {fs::path Stem;uint8_t Mask=0;};std::map<std::wstring,Parts> triplets;
        std::string observed;std::size_t observedCount=0;
        for(const auto& file:fs::directory_iterator(package.path(),fs::directory_options::skip_permission_denied,error)) {
            if(error)throw std::runtime_error("Unable to enumerate plugin package: "+plugin.Id);
            if(file.is_symlink(error)||!file.is_regular_file(error))throw std::runtime_error("Package directories may contain only regular container files: "+plugin.Id);
            auto extension=file.path().extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),::towlower);
            uint8_t bit=0;if(extension==L".pak")bit=1;else if(extension==L".ucas")bit=2;else if(extension==L".utoc")bit=4;else continue;
            auto stem=file.path().stem();auto key=stem.wstring();std::transform(key.begin(),key.end(),key.begin(),::towlower);
            auto& parts=triplets[key];parts.Stem=stem;
            if(parts.Mask&bit)throw std::runtime_error("Duplicate container part ignoring filename case in "+package.path().string()+": "+file.path().filename().string());
            parts.Mask|=bit;
            if(observedCount++<12){if(!observed.empty())observed+=", ";observed+=file.path().filename().string();}
        }
        if(triplets.empty())continue; // Ignore directories containing only mod-manager metadata.
        for(const auto& [key,parts]:triplets)if(parts.Mask!=7){
            std::string missing;
            for(const auto& [bit,extension]:std::vector<std::pair<uint8_t,const char*>>{{1,".pak"},{2,".ucas"},{4,".utoc"}})
                if(!(parts.Mask&bit)){if(!missing.empty())missing+=", ";missing+=parts.Stem.string()+extension;}
            throw std::runtime_error("Incomplete pak/ucas/utoc triplet in "+package.path().string()+"; missing "+missing+"; found "+observed);
        }
        result.push_back(package.path());
    }
    std::sort(result.begin(),result.end());return result;
}
inline bool Token(const std::string& value) {
    return !value.empty() && value.size()<=96 && std::all_of(value.begin(),value.end(),[](unsigned char c){
        return std::isalnum(c)||c=='.'||c=='_'||c=='-';
    });
}
inline std::vector<OrderEntry> ReadOrder(const fs::path& root,std::vector<std::string>* diagnostics) {
    const auto path=root/"plugins.txt";std::vector<OrderEntry> result;if(!fs::is_regular_file(path))return result;
    std::ifstream stream(path);
    if(!stream){if(diagnostics)diagnostics->push_back("Cannot open plugins.txt: "+path.string());return result;}
    std::string line;size_t position=0,lineNumber=0;std::unordered_set<std::string> seen;
    const auto invalid=[&]{if(diagnostics)diagnostics->push_back("Ignoring invalid plugins.txt entry on line "+std::to_string(lineNumber)+": "+path.string());};
    while(std::getline(stream,line)) {
        if(++lineNumber==1&&line.starts_with("\xEF\xBB\xBF"))line.erase(0,3);
        const auto first=line.find_first_not_of(" \t\r\n");if(first==std::string::npos||line[first]=='#'||line[first]==';')continue;
        const auto colon=line.find(':',first);if(colon==std::string::npos){invalid();continue;}
        auto id=line.substr(first,colon-first),value=line.substr(colon+1);
        const auto idLast=id.find_last_not_of(" \t\r\n");id.resize(idLast==std::string::npos?0:idLast+1);
        const auto valueFirst=value.find_first_not_of(" \t\r\n"),valueLast=value.find_last_not_of(" \t\r\n");
        value=valueFirst==std::string::npos?std::string{}:value.substr(valueFirst,valueLast-valueFirst+1);
        if(id=="RuneSchema.Networking")id="RSNetworking";
        if(id=="RuneSchema.SaveSync")continue; // Merged into RuneSchema.RecoveryVault (Vault).
        if(!Token(id)||(value!="0"&&value!="1")){invalid();continue;}
        if(!seen.emplace(id).second) {
            for(auto& existing:result)if(existing.Id==id){existing.Enabled=value=="1";break;}
            continue;
        }
        result.push_back({std::move(id),value=="1",position++});
    }
    return result;
}
inline std::vector<Plugin> Discover(const fs::path& root,std::vector<std::string>* diagnostics=nullptr,bool runtime=false) {
    std::vector<Plugin> result;if(!fs::is_directory(root))return result;
    std::vector<fs::path> folders;
    const auto append=[&](const fs::path& base){if(!fs::is_directory(base)||fs::is_symlink(fs::symlink_status(base)))return;for(const auto& folder:fs::directory_iterator(base))if(folder.is_directory()&&!folder.is_symlink())folders.push_back(folder.path());};
    if(runtime){append(root/"dlls/plugins");if(fs::is_directory(root/"Helpy")&&!fs::is_symlink(fs::symlink_status(root/"Helpy")))folders.push_back(root/"Helpy");
        if(!UpdatablePluginsBlocked().load())append(root/"Helpy/plugins");
        else if(diagnostics)diagnostics->push_back("Helpy/plugins: skipped for this session; the plugin update lock was unavailable at startup");
        append(root/"plugins");}else append(root);
    std::unordered_set<std::string> ids;
    for(const auto& folder:folders) {
        const auto manifest=folder/"plugin.json";if(!fs::is_regular_file(manifest)||fs::is_symlink(fs::symlink_status(manifest)))continue;
        try {
        std::ifstream stream(manifest);nlohmann::json data;stream>>data;
        for(const auto* field:{"Id","Version"})
            if(!data.contains(field))throw std::runtime_error(std::string("Plugin manifest missing ")+field+": "+manifest.string());
        Plugin plugin;plugin.Id=data.at("Id").get<std::string>();plugin.Name=data.value("Name",plugin.Id);
        if(plugin.Id=="RuneSchema.SaveSync")continue; // Retired standalone plugin; Vault Sync now ships inside RuneSchema.RecoveryVault.
        plugin.Version=data.at("Version").get<std::string>();plugin.ApiVersion=data.value("ApiVersion",1);
        plugin.BuiltForRuneSchema=data.value("BuiltForRuneSchema",std::string{});
        plugin.ConsoleMessage=data.value("ConsoleMessage",std::string{});
        plugin.Host=data.value("Host",std::string("game"));if(plugin.Host!="game"&&plugin.Host!="helpy")throw std::runtime_error("Plugin host must be game or helpy: "+plugin.Id);
        plugin.Enabled=data.value("Enabled",true);plugin.Required=data.value("Required",false);
        plugin.ServerCompatible=data.value("ServerCompatible",false);
        plugin.MountPaks=data.value("MountPaks",true);plugin.Root=folder;
        if(runtime&&ids.contains(plugin.Id)){if(diagnostics)diagnostics->push_back(plugin.Id+": duplicate location ignored; canonical plugin already selected");continue;}
        if(!Token(plugin.Id)||!Token(plugin.Version)||(!plugin.BuiltForRuneSchema.empty()&&!Token(plugin.BuiltForRuneSchema))
            ||plugin.Name.empty()
            ||plugin.ConsoleMessage.find_first_of("\r\n")!=std::string::npos||!ids.emplace(plugin.Id).second)
            throw std::runtime_error("Invalid or duplicate plugin identity/wording: "+plugin.Id);
        if(data.contains("Capabilities")) {
            if(!data.at("Capabilities").is_array())throw std::runtime_error("Invalid plugin capabilities: "+plugin.Id);
            for(const auto& capability:data.at("Capabilities")){auto value=capability.get<std::string>();if(!Token(value))throw std::runtime_error("Invalid plugin capability: "+plugin.Id);plugin.Capabilities.push_back(std::move(value));}
        }
        if(data.contains("Connections")) {
            if(!data.at("Connections").is_array())throw std::runtime_error("Invalid plugin connections: "+plugin.Id);
            for(const auto& connection:data.at("Connections")){auto value=connection.get<std::string>();if(!Token(value))throw std::runtime_error("Invalid plugin connection: "+plugin.Id);plugin.Connections.push_back(std::move(value));}
        }
        if(data.contains("Dependencies")) {
            if(!data.at("Dependencies").is_object())throw std::runtime_error("Invalid plugin dependencies: "+plugin.Id);
            for(const auto& [id,version]:data.at("Dependencies").items()) {
                if(!Token(id)||!version.is_string())throw std::runtime_error("Invalid plugin dependency: "+plugin.Id);
                plugin.Dependencies.emplace_back(id,version.get<std::string>());
            }
        }
        if(data.contains("PackagedRoot"))throw std::runtime_error("PackagedRoot is obsolete; use the fixed paks/<PackageName> layout: "+plugin.Id);
        plugin.DllRoot=runtime&&plugin.Root==root/"Helpy"?plugin.Root:plugin.Root/"dll";plugin.PaksRoot=plugin.Root/"paks";plugin.ScriptsRoot=plugin.Root/"scripts";
        if(data.contains("EntryPoint")) {
            const auto entry=fs::path(data.at("EntryPoint").get<std::string>());
            if(entry.is_absolute()||entry.empty()||entry.has_parent_path()||entry.extension()!=L".dll")throw std::runtime_error("Plugin EntryPoint must be a DLL filename under dll/: "+plugin.Id);
            // A missing DLL does not hide the manifest or its PAKs.
            plugin.EntryPoint=plugin.DllRoot/entry;
        }
        if(data.contains("GameEntryPoint")) {
            if(plugin.Host!="helpy")throw std::runtime_error("GameEntryPoint is only for Host helpy plugins; Host game uses EntryPoint: "+plugin.Id);
            const auto entry=fs::path(data.at("GameEntryPoint").get<std::string>());
            if(entry.is_absolute()||entry.empty()||entry.has_parent_path()||entry.extension()!=L".dll")throw std::runtime_error("Plugin GameEntryPoint must be a DLL filename under dll/: "+plugin.Id);
            plugin.GameEntryPoint=plugin.DllRoot/entry;
            if(!plugin.EntryPoint.empty()&&plugin.GameEntryPoint.filename()==plugin.EntryPoint.filename())throw std::runtime_error("GameEntryPoint must differ from the Helpy EntryPoint: "+plugin.Id);
        }
        if(data.contains("GameCapabilities")) {
            if(plugin.GameEntryPoint.empty()||!data.at("GameCapabilities").is_array())throw std::runtime_error("GameCapabilities require a GameEntryPoint and an array: "+plugin.Id);
            for(const auto& capability:data.at("GameCapabilities")){auto value=capability.get<std::string>();if(!Token(value))throw std::runtime_error("Invalid plugin game capability: "+plugin.Id);plugin.GameCapabilities.push_back(std::move(value));}
        }
        if(data.contains("Content")) {
            if(!data.at("Content").is_boolean())throw std::runtime_error("Plugin Content must be true or false: "+plugin.Id);
            if(data.at("Content").get<bool>()) {
                if(plugin.Host!="helpy")throw std::runtime_error("Plugin Content is only for Host helpy plugins: "+plugin.Id);
                plugin.ContentRoot=plugin.Root/"runeschema";
            }
        }
        result.push_back(std::move(plugin));
        } catch(const std::exception& error) {
            if(diagnostics)diagnostics->push_back(folder.filename().string()+": rejected: "+error.what());
        } catch(...) {
            if(diagnostics)diagnostics->push_back(folder.filename().string()+": rejected by an unknown manifest error");
        }
    }
    // 0.7.9 renamed RuneSchema.Networking to RSNetworking. If an old
    // installation leaves the legacy folder behind, prefer the new plugin and
    // ignore the retired copy instead of registering duplicate capabilities.
    const bool hasRsNetworking=std::any_of(result.begin(),result.end(),[](const auto& plugin){return plugin.Id=="RSNetworking";});
    if(hasRsNetworking)std::erase_if(result,[](const auto& plugin){return plugin.Id=="RuneSchema.Networking";});
    const auto requested=ReadOrder(runtime?RuntimePaths::PluginOrder(root):root,diagnostics);std::unordered_map<std::string,OrderEntry> requestedById;
    for(const auto& entry:requested)requestedById.emplace(entry.Id,entry);
    for(auto& plugin:result)if(const auto found=requestedById.find(plugin.Id);found!=requestedById.end()) {
        if(plugin.Required&&!found->second.Enabled&&diagnostics)
            diagnostics->push_back(plugin.Id+": legacy Required flag ignored; explicit plugins.txt disable wins and RuneSchema core remains independent");
        plugin.Enabled=plugin.Enabled&&found->second.Enabled;
    }
    const auto shared=std::find_if(result.begin(),result.end(),[](const auto& plugin){return plugin.Id=="RuneSchema.RegistryBridge"&&plugin.Enabled&&plugin.MountPaks;});
    if(shared!=result.end())try{
        if(!PakDirectories(*shared).empty())for(auto& plugin:result)if(plugin.Id=="RSNetworking")plugin.PreferSharedRegistry=true;
    }catch(const std::exception&){} // An invalid canonical provider must not suppress the legacy fallback.
    std::sort(result.begin(),result.end(),[&](const auto& a,const auto& b){
        const auto left=requestedById.find(a.Id),right=requestedById.find(b.Id);
        if(left!=requestedById.end()&&right!=requestedById.end())return left->second.Position<right->second.Position;
        if(left!=requestedById.end())return true;if(right!=requestedById.end())return false;return a.Id<b.Id;
    });
    std::unordered_map<std::string,size_t> byId;for(size_t i=0;i<result.size();++i)byId.emplace(result[i].Id,i);
    std::vector<bool> valid(result.size());for(size_t i=0;i<result.size();++i)valid[i]=result[i].Enabled;
    for(size_t i=0;i<result.size();++i)if(valid[i])for(const auto& [dependency,declaredVersion]:result[i].Dependencies){
        const auto found=byId.find(dependency);
        if((found==byId.end()||!valid[found->second])&&diagnostics)
            diagnostics->push_back(result[i].Id+": dependency "+dependency+" is unavailable; loading without it");
    }
    std::vector<size_t> indegree(result.size());for(size_t i=0;i<result.size();++i)if(valid[i])for(const auto& dependency:result[i].Dependencies){const auto found=byId.find(dependency.first);if(found!=byId.end()&&valid[found->second])++indegree[i];}
    std::vector<Plugin> ordered;ordered.reserve(result.size());std::vector<bool> emitted(result.size());
    bool progress=true;while(progress){progress=false;for(size_t i=0;i<result.size();++i)if(valid[i]&&!emitted[i]&&indegree[i]==0){emitted[i]=true;progress=true;ordered.push_back(result[i]);for(size_t consumer=0;consumer<result.size();++consumer)if(valid[consumer]&&!emitted[consumer])for(const auto& dependency:result[consumer].Dependencies)if(dependency.first==result[i].Id&&indegree[consumer])--indegree[consumer];}}
    for(size_t i=0;i<result.size();++i)if(valid[i]&&!emitted[i]) {
        if(diagnostics)diagnostics->push_back(result[i].Id+": dependency cycle detected; using preferred plugins.txt order");
        ordered.push_back(result[i]);
    }
    return ordered;
}
// Only the loader's resolved enabled roots may enter this lane; never scan /ue4ss.
inline std::vector<Plugin> DiscoverOwned(const fs::path& runtime,const std::vector<fs::path>& enabled,std::vector<std::string>* diagnostics=nullptr){
    std::vector<Plugin> result;const auto mods=fs::absolute(runtime/"mods").lexically_normal();
    for(const auto& root:enabled)try{
        const auto exact=fs::absolute(root).lexically_normal();const auto owner=exact.filename().string();
        if(exact.parent_path()!=mods||!Token(owner)||owner=="."||owner=="..")throw std::runtime_error("Owner is not an enabled direct mod folder");
        CacheBundleIO::Safe(exact);CacheBundleIO::Safe(exact/"plugins");
        if(!fs::exists(exact/"plugins"))continue;
        for(auto plugin:Discover(exact/"plugins",diagnostics)){
            if(plugin.Host!="game"||plugin.EntryPoint.empty()||!plugin.Id.starts_with(owner+"."))throw std::runtime_error("Mod-owned plugins require Host game, a DLL EntryPoint and Owner-prefixed Id");
            CacheBundleIO::Safe(plugin.EntryPoint);
            plugin.ModOwner=owner;plugin.MountPaks=false;result.push_back(std::move(plugin));
        }
    }catch(const std::exception& error){if(diagnostics)diagnostics->push_back(root.filename().string()+": mod plugin rejected: "+error.what());}
    return result;
}
inline std::vector<Plugin> DiscoverRuntime(const fs::path& root,std::vector<std::string>* diagnostics=nullptr){return Discover(root,diagnostics,true);}
// A Host=helpy plugin that declares "Content": true may carry an ordinary
// RuneSchema content tree in <plugin>/runeschema (raw, registry, assets, ...).
// It loads after ordinary and sister mods under the plugin Id. PAKs stay in the
// plugin's own paks/<PackageName>/ folder, which core already mounts.
// Helpy.exe may forward a frontend plugin's call to the game only for a service
// that the same plugin's in-game half registered. Core and Helpy never route here.
inline bool OwnedServiceAllowed(const std::string& caller,const std::string& service,const std::string& owner){
    return Token(caller)&&Token(service)&&caller!="RuneSchema.Core"&&caller!="RuneSchema.Helpy"&&owner==caller;
}
struct ContentRootEntry { std::string Id; fs::path Path; };
inline std::vector<ContentRootEntry> ContentRoots(const std::vector<Plugin>& plugins,const fs::path& modsRoot,std::vector<std::string>* diagnostics=nullptr){
    std::vector<ContentRootEntry> result;std::unordered_set<std::string> seen;
    const auto fold=[](std::string value){std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return value;};
    for(const auto& plugin:plugins){
        if(plugin.ContentRoot.empty()||!plugin.Enabled||plugin.Host!="helpy")continue;
        const auto reject=[&](const std::string& why){if(diagnostics)diagnostics->push_back(plugin.Id+": plugin content skipped: "+why);};
        try{
            std::error_code error;const auto status=fs::symlink_status(plugin.ContentRoot,error);
            if(error||!fs::is_directory(status)){reject("runeschema/ folder is missing");continue;}
            if(fs::is_symlink(status)){reject("runeschema/ must not be a link");continue;}
            if(!seen.insert(fold(plugin.Id)).second){reject("duplicate plugin content identity");continue;}
            if(!modsRoot.empty()&&fs::is_directory(modsRoot/plugin.Id,error)){reject("an ordinary RuneSchema mod with this name takes precedence");continue;}
            bool linked=false,paks=false;
            for(auto entry=fs::recursive_directory_iterator(plugin.ContentRoot,fs::directory_options::none,error);!error&&entry!=fs::recursive_directory_iterator();entry.increment(error)){
                if(entry->is_symlink()){linked=true;break;}
                if(entry.depth()==0&&entry->is_directory()&&fold(entry->path().filename().string())=="paks")paks=true;
            }
            if(error){reject("runeschema/ could not be enumerated");continue;}
            if(linked){reject("links are not allowed under runeschema/");continue;}
            if(paks){reject("put PAK containers in the plugin's paks/<PackageName>/ folder, not runeschema/paks");continue;}
            result.push_back({plugin.Id,plugin.ContentRoot});
        }catch(const std::exception& failure){reject(failure.what());}
    }
    return result;
}
}
