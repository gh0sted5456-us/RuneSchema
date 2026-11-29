#pragma once
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string_view>
#include <utility>
#include <vector>
namespace PS::AutoReloadScope {
// The section folder <modsRoot>/<mod>/<section> holding a file at any depth below it; empty when the file is not in one.
inline std::filesystem::path SectionFolder(const std::filesystem::path& file,const std::filesystem::path& modsRoot){
    const auto relative=file.lexically_normal().lexically_relative(modsRoot.lexically_normal());
    auto it=relative.begin();std::filesystem::path section=modsRoot;
    for(int depth=0;depth<2;++depth,++it){if(it==relative.end()||*it==".."||*it==".")return{};section/=*it;}
    return it==relative.end()?std::filesystem::path{}:section;
}
// These loaders reread the whole section folder, even for a single file event, so nested files share its scope.
inline std::filesystem::path Key(const std::filesystem::path& file,std::string_view loader,const std::filesystem::path& modsRoot){
    if(loader!="players"&&loader!="nameplates")return file;
    auto section=SectionFolder(file,modsRoot);
    return section.empty()?file.parent_path():section;
}
// Watcher events wait until the file has been quiet this long, so half-written or mid-rename files are not read.
inline constexpr std::chrono::milliseconds QuietPeriod{250};
// Coalesces by key: a new event for a queued key replaces that entry and restarts its quiet period.
// Entry carries a LastEvent time point; same(a,b) says whether two entries share a reload scope.
template<class Entry,class Same> void Enqueue(std::vector<Entry>& queue,Entry entry,Same same){
    const auto existing=std::find_if(queue.begin(),queue.end(),[&](const Entry& queued){return same(queued,entry);});
    if(existing!=queue.end())*existing=std::move(entry);else queue.push_back(std::move(entry));
}
// Moves out, in queue order, every entry whose last event is at least the quiet period old; the rest stay queued.
template<class Entry,class TimePoint> std::vector<Entry> TakeReady(std::vector<Entry>& queue,TimePoint now,
    std::chrono::milliseconds quiet=QuietPeriod){
    std::vector<Entry> ready;std::vector<Entry> waiting;
    for(auto& entry:queue)(now-entry.LastEvent>=quiet?ready:waiting).push_back(std::move(entry));
    queue=std::move(waiting);
    return ready;
}
}
