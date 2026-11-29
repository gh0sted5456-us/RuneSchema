#include "Loader/LoaderPass.h"
#include "Loader/DialogueDefinition.h"
#include "Loader/LoaderBootCache.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
namespace Pass=DragonWilds::LoaderPass;
using Json=nlohmann::json;
static void Check(bool condition,const char* message){if(!condition){std::fprintf(stderr,"loader-pass: %s\n",message);std::exit(1);}}
template<class F> static bool Rejects(F fn){try{fn();}catch(const std::exception&){return true;}return false;}
struct Spawn {std::string Mod,File,Id;};
static std::vector<std::string> Ids(const std::vector<Spawn>& spawns){std::vector<std::string> r;for(const auto& s:spawns)r.push_back(s.Id);return r;}
int main() {
    { // Boot caches: raw-table target names are matched by object name before any path string is built.
        namespace Boot=DragonWilds::LoaderBootCache;
        Check(Boot::ObjectName("/Game/Data/DT_Items.DT_Items")=="DT_Items","an object path gives its object name");
        Check(Boot::ObjectName(L"/Game/Data/Pkg.Pkg:DT_Sub")==L"DT_Sub","a subobject path gives the subobject name");
        Check(Boot::ObjectName("DT_Items")=="DT_Items"&&Boot::ObjectName("")=="","a short name is unchanged");
        Check(Boot::ObjectName("/Game/Data/DT_Items")=="DT_Items","a package path gives its last segment");
        Check(Boot::ObjectName("relative.name")=="relative.name","only full paths are split");
    }
    { // Boot caches: one scan per key until invalidated; a throwing scan stores nothing.
        DragonWilds::LoaderBootCache::Snapshot<std::string,int> cache;
        int scans=0;
        const auto scan=[&]{return ++scans;};
        Check(cache.Get("a",scan)==1&&cache.Get("a",scan)==1&&scans==1,"a cached key is scanned once");
        Check(cache.Get("b",scan)==2&&cache.Size()==2&&cache.Scans()==2,"each key has its own result");
        Check(Rejects([&]{cache.Get("c",[]()->int{throw std::runtime_error("unreadable");});})&&!cache.Contains("c"),"a failed scan is not kept");
        Check(cache.Get("c",scan)==3,"a failed key is scanned again");
        cache.Erase("a");Check(!cache.Contains("a")&&cache.Contains("b"),"erase drops one key");
        const auto before=cache.Generation();cache.Invalidate();
        Check(cache.Size()==0&&cache.Generation()==before+1,"invalidate drops every key");
        Check(cache.Get("b",scan)==4,"an invalidated key is scanned again");
        // A result computed across an invalidation is returned but not kept.
        const auto racing=cache.Get("d",[&]{cache.Invalidate();return 7;});
        Check(racing==7&&!cache.Contains("d"),"a scan that outlived its generation is not cached");
    }
    { // Boot caches: exact recipe item paths join the prefetch plan; identities and bad rows do not.
        namespace Boot=DragonWilds::LoaderBootCache;
        const auto paths=[](const Json& body){std::vector<std::string> r;Boot::ForEachRecipeItemPath(body,[&](const std::string& p){r.push_back(p);});return r;};
        const Json flat={{"ItemsConsumed",Json::array({{{"ItemData","/Game/Items/Log.Log"},{"Count",2}},{{"ItemData","stable-item-id"}},{{"ItemData",5}},"bare",{{"Count",1}}})},
            {"ItemsCreated",Json::array({{{"ItemData","/Mod/Items/Plank.Plank"}}})},{"Unrelated",Json::array({{{"ItemData","/Game/X.X"}}})}};
        Check(paths(flat)==std::vector<std::string>{"/Game/Items/Log.Log","/Mod/Items/Plank.Plank"},"consumed and created item paths are listed in order");
        const Json nested={{"Properties",{{"ItemsCreated",Json::array({{{"ItemData","/Mod/Items/Nail.Nail"}}})}}},{"ItemsConsumed",Json::array({{{"ItemData","/Game/Ignored.Ignored"}}})}};
        Check(paths(nested)==std::vector<std::string>{"/Mod/Items/Nail.Nail"},"an object Properties block is where the loader reads fields");
        Check(paths(Json::array())==std::vector<std::string>{}&&paths(Json{{"ItemsConsumed","x"}})==std::vector<std::string>{}&&paths(Json{{"ItemsCreated",Json::array({{{"ItemData","/Game/NoObject"}}})}}).empty(),"malformed bodies and package-only paths list nothing");
    }
    { // Reload survivors: only the changed file's old entries are replaced, and only on success.
        const std::vector<Spawn> loaded{{"A","a.json","a1"},{"A","b.json","b1"},{"B","a.json","x1"},{"A","a.json","a2"},{"A","","merged"}};
        const auto fromA=[](const Spawn& s){return s.Mod=="A"&&s.File=="a.json";};
        auto ok=loaded;ok.push_back({"A","a.json","a1-new"});
        Check(Pass::ReplaceReloadedEntries(ok,loaded.size(),true,fromA)==2,"success removes exactly the reloaded file's old entries");
        Check(Ids(ok)==std::vector<std::string>{"b1","x1","merged","a1-new"},"other files, other mods and merged entries survive in order");
        auto failed=loaded;failed.push_back({"A","a.json","partial"});
        Check(Pass::ReplaceReloadedEntries(failed,loaded.size(),false,fromA)==1,"failure discards only the newly parsed entries");
        Check(Ids(failed)==Ids(loaded),"failure keeps every previously loaded spawn");
        auto empty=loaded;
        Check(Pass::ReplaceReloadedEntries(empty,loaded.size(),true,fromA)==2 && empty.size()==3,"a clean file with no entries removes only its own entries");
        auto clamp=loaded;Pass::ReplaceReloadedEntries(clamp,99,false,fromA);Check(clamp.size()==loaded.size(),"out-of-range boundary is clamped");
    }
    { // Lazy per-pass value: never built when unused, built at most once when used.
        Pass::Once<std::map<std::string,int>> unused;Check(!unused.Built() && unused.Builds()==0,"unused index is never built");
        Pass::Once<std::map<std::string,int>> index;int scans=0;
        const auto build=[&]{++scans;return std::map<std::string,int>{{"guid",1}};};
        for(int i=0;i<50;++i)Check(index.Get(build).at("guid")==1,"index lookup");
        Check(scans==1 && index.Builds()==1 && index.Built(),"index is built at most once per pass");
        Pass::Once<int> throwing;
        Check(Rejects([&]{throwing.Get([]()->int{throw std::runtime_error("unavailable");});}) && !throwing.Built(),"a failed build stores nothing");
        Check(throwing.Get([]{return 3;})==3,"a failed build may be retried");
    }
    { // Per-pass quest memo: one evaluation per quest key.
        Pass::Memo<std::string,bool> memo;std::map<std::string,int> calls;
        for(const auto* quest:{"M:a","M:b","M:a","M:a","M:b","M:c"})
            memo.Get(quest,[&]{++calls[quest];return std::string(quest)=="M:a";});
        Check(memo.Computes()==3 && calls["M:a"]==1 && calls["M:b"]==1 && calls["M:c"]==1,"each quest key is evaluated once per pass");
        Check(memo.Get("M:a",[]{return false;}) && !memo.Get("M:b",[]{return true;}),"memoised results are reused");
    }
    { // Quest limit counts only visible authored quests.
        std::map<std::string,int> documents;std::set<std::string> hidden;
        for(int i=0;i<127;++i)documents.emplace("M:q"+std::to_string(i),0);
        for(const auto* mod:{"A","B","C"}){documents.emplace(std::string(mod)+":__runeschema_dialogue_state",0);hidden.insert(std::string(mod)+":__runeschema_dialogue_state");}
        documents.emplace("D:__runeschema_dialogue_state",0); // Not yet marked hidden while it loads.
        Check(documents.size()==131 && Pass::VisibleQuestCount(documents,hidden)==127,"hidden dialogue-state records do not count");
        documents.emplace("M:q127",0);Check(Pass::VisibleQuestCount(documents,hidden)==128,"the 128th visible quest reaches the limit");
        Check(Pass::InternalQuestId("__runeschema_dialogue_state") && !Pass::InternalQuestId("runeschema_quest"),"internal quest ids are recognised");
    }
    { // Spawn QuestCompleted/QuestActive/EventActive share the dialogue reference rules.
        namespace Dialogue=DragonWilds::Dialogue;
        Check(Dialogue::Reference("Mod",Json("quest"))=="Mod:quest" && Dialogue::Reference("Mod",Json("Other:quest"))=="Other:quest","local and qualified ids resolve");
        for(const Json bad:{Json(""),Json("two words"),Json("Mod:two words"),Json("Mod:"),Json(":quest"),Json("Mod:a:b"),Json("tab\tid"),
                Json(std::string(129,'q')),Json("Mod:"+std::string(129,'q')),Json(std::string(258,'q')),Json(5)})
            Check(Rejects([&]{Dialogue::Reference("Mod",bad);}),"invalid quest/event reference is rejected at load");
        Check(!Rejects([&]{Dialogue::Reference("Mod",Json(std::string(128,'m')+":"+std::string(128,'q')));}),"257-character qualified reference is the bound");
    }
    return 0;
}
