#include "Core/AutoReloadScope.h"
#include <vector>
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <iostream>
using namespace PS::AutoReloadScope;
int main()try{
    const auto check=[](bool ok){if(!ok)throw std::runtime_error("Auto-reload scope regression");};
    const std::filesystem::path mods="mods";
    const auto key=[&](const char* file,std::string_view loader){return Key(file,loader,mods);};
    check(key("mods/A/players/one.json","players")==key("mods/A/players/two.json","players"));
    check(key("mods/A/nameplates/one.json","nameplates")==key("mods/A/nameplates/two.json","nameplates"));
    check(key("mods/A/items/one.json","items")!=key("mods/A/items/two.json","items"));
    check(key("mods/A/players/one.json","players")!=key("mods/B/players/one.json","players"));
    // Nested files belong to their section: the section folder is reread, not the subfolder.
    check(key("mods/A/players/one.json","players")==key("mods/A/players/nested/two.json","players"));
    check(key("mods/A/players/nested/deeper/two.json","players")==std::filesystem::path("mods/A/players"));
    check(key("mods/A/nameplates/sub/x.json","nameplates")==std::filesystem::path("mods/A/nameplates"));
    check(SectionFolder("mods/A/nameplates/sub/x.json",mods).parent_path()==std::filesystem::path("mods/A"));
    check(key("mods/A/players/one.json","players")!=key("mods/A/nameplates/one.json","nameplates"));
    check(SectionFolder("mods/A/x.json",mods).empty()&&SectionFolder("other/A/players/x.json",mods).empty());
    std::vector<std::filesystem::path> queued;
    for(int i=0;i<100;++i){const auto scope=key(("mods/A/players/"+std::to_string(i)+".json").c_str(),"players");if(std::find(queued.begin(),queued.end(),scope)==queued.end())queued.push_back(scope);}
    check(queued.size()==1);
    // Debounce with synthetic timestamps: coalesce by path, ready only once the last event is 250 ms old.
    using Clock=std::chrono::steady_clock;using std::chrono::milliseconds;
    struct Event{std::filesystem::path File;Clock::time_point LastEvent;};
    const auto same=[](const Event& a,const Event& b){return a.File==b.File;};
    const Clock::time_point t0{};std::vector<Event> queue;
    Enqueue(queue,Event{"a.json",t0},same);
    Enqueue(queue,Event{"b.json",t0+milliseconds(100)},same);
    Enqueue(queue,Event{"a.json",t0+milliseconds(200)},same);
    check(queue.size()==2&&queue[0].File=="a.json"&&queue[0].LastEvent==t0+milliseconds(200));
    check(TakeReady(queue,t0+milliseconds(249)).empty()&&queue.size()==2);
    auto ready=TakeReady(queue,t0+milliseconds(350));
    check(ready.size()==1&&ready[0].File=="b.json"&&queue.size()==1&&queue[0].File=="a.json");
    check(TakeReady(queue,t0+milliseconds(449)).empty());
    ready=TakeReady(queue,t0+milliseconds(450));
    check(ready.size()==1&&ready[0].File=="a.json"&&queue.empty());
    std::cout<<"Whole-section reloads coalesce nested and sibling events into one scope; events settle for 250 ms before reloading.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
