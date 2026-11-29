#include "Loader/LoaderPass.h"
#include "Loader/DialogueDefinition.h"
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
