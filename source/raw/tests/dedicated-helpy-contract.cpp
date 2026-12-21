#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
static std::string Read(const std::filesystem::path& path){std::ifstream file(path);if(!file)throw std::runtime_error("Missing server Helpy contract source");return {std::istreambuf_iterator<char>(file),{}};}
static void Check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
int main(int argc,char** argv){
    Check(argc==2,"Expected source root");const std::filesystem::path root=argv[1];
    const auto tools=Read(root/"raw/src/Loader/SpawnTools.inl"),catalog=Read(root/"raw/src/Loader/QuickMenuCatalog.inl");
    const auto items=Read(root/"raw/src/Generator/AssetSearch.cpp"),host=Read(root/"raw/src/Runtime/PluginHost.cpp");
    const auto life=Read(root/"raw/src/Loader/DragonWildsSpawnLoader.cpp"),travel=Read(root/"raw/src/Loader/MapTravel.inl");
    const auto lookup=Read(root/"raw/src/SDK/Classes/Custom/UObjectGlobals.cpp");
    Check(lookup.contains("if(!FUObjectHashTables::IsAvailable() && !PS::Storefront::IsDedicatedServer()"),"Public class-hash iteration must precede client AOB fallback; no client iterator ABI guesses on servers");
    Check(tools.find("if(action==\"CatalogWindow\")")<tools.find("auto* controllerClass="),"Catalogue queries must not require a connected or local player");
    Check(tools.contains("HelpyQueryService::PumpOne(false,runCatalogWindow)"),"Accepted catalogue reads must dispatch without a ready spawn world");
    const auto budget=tools.find("if(work.MayStart())");
    const auto reads=tools.find("if(PS::HelpyQueryService::HasPending())",budget);
    const auto waiting=tools.find("else if(PS::SpawnToolRequests::Waiting.load()){}",reads);
    const auto background=tools.find("else if(PS::HelpyActivity::BackgroundAllowed(PS::AssetSearch::HasPendingLearnedItems()))",waiting);
    const auto passive=tools.find("PS::SlowWork::Measure(\"helpy.catalog.passive\"",background);
    const auto pump=tools.find("PumpItemCatalog(PS::HelpyActivity::BackgroundAllowed())",passive);
    Check(budget<reads && reads<waiting && waiting<background && background<passive && passive<pump &&
          pump<tools.find("auto request=PS::SpawnToolRequests::Take(&authorize)",pump) && pump!=tools.npos &&
          items.contains("if(!passiveRefresh||!ItemRefreshPending||!BrowsePolicy.PassiveRefresh)return;"),
          "Read requests may run during mutations. Passive refresh still requires visibility, idle mutation queue and frame budget.");
    Check(items.contains("ItemPages,ItemPreviewPages")&&items.contains("ItemRefreshPending&&!ItemRefreshPumping"),"A stale-scope presentation cache must survive bounded background refresh without evicting strict-scope read state");
    Check(!tools.contains("if(m_readyWorld&&IsWorldStillLoaded(m_readyWorld))if(auto queryRequest="),"World-gated metadata query starvation returned");
    Check(tools.contains("UWorld* catalogWorld=m_readyWorld&&IsWorldStillLoaded(m_readyWorld)?m_readyWorld:nullptr"),"Empty dedicated worlds must still have a live catalogue context");
    Check(items.contains("CookedAssets::MetadataSnapshot()")&&items.contains("F2Catalog::MountedCandidate")&&!items.contains("IsDedicatedServer"),"Mounted item/armor discovery must not depend on client rendering");
    const auto mounted=catalog.substr(catalog.find("ToolMountedDefinitionHints()"),catalog.find("struct ToolCatalogIndex")-catalog.find("ToolMountedDefinitionHints()"));
    Check(mounted.find("CookedAssets::TryEnsure()")<mounted.find("generation=current;"),"Starting registries must not seal an empty AI/NPC/resource list");
    Check(tools.contains("Only the authoritative server may run spawn tools")&&tools.contains("ToolMapTravelBegin(std::move(authorize),world,selected,pawn") &&
          tools.contains("PS::HonestPlay::Require(needed,&name)") && tools.contains("if(authorize)authorize();") &&
          travel.contains("if(job.Authorize)job.Authorize();") && travel.find("if(job.Authorize)")<travel.find("job.Gate.Commit("),"Travel and world mutations must retain server authority");
    Check(!travel.contains("GetFirstLocalPlayer")&&travel.contains("TeleportationSubsystem:TeleportWithParams"),"Dedicated travel must use the selected player and native service, not a local viewport");
    const auto policy=Read(root/"raw/include/Runtime/PluginCatalog.h");
    Check(host.contains("Storefront::IsDedicatedServer() && !PluginCatalog::DedicatedEligible(manifest)") &&
        policy.contains(R"(manifest.Id=="RuneSchema.Helpy")") && policy.contains("if (!manifest.ServerCompatible) return false"),
        "Server desktop Helpy must still start while ordinary client plugins stay excluded");
    for(const auto* id:{"RSSaves","RuneSchema.RegionBridge"}){
        const auto manifest=Read(root/"plugins"/id/"plugin.json");
        Check(manifest.contains(R"("ServerCompatible": true)") && policy.contains(std::string("manifest.Id==\"") + id + "\""),"Dedicated runtime service missing");
    }
    const auto validation=life.substr(life.find("bool DragonWildsSpawnLoader::IsWorldStillLoaded"),2000);
    Check(validation.find("m_validatedWorld.Get()==world")<validation.find("GetObjectsOfClass")&&validation.contains("m_validatedWorld.Assign(candidate)"),"Known worlds must use serial-valid handles before a whole-object scan");
}
