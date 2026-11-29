#pragma once
// Pure per-pass and per-reload helpers shared by the spawn and quest loaders.
// No Unreal dependency, so the selection and memoisation rules are unit-tested.
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace DragonWilds::LoaderPass {
// A value built lazily at most once for the lifetime of one pass object.
template<class T> class Once {
    std::optional<T> value;std::size_t builds=0;
public:
    template<class Build> T& Get(Build&& build) {
        if(!value){value.emplace(std::forward<Build>(build)());++builds;}
        return *value;
    }
    bool Built() const {return value.has_value();}
    std::size_t Builds() const {return builds;}
};
// Results memoised per key for one pass; a throwing compute stores nothing.
template<class Key,class Value> class Memo {
    std::map<Key,Value> values;std::size_t computes=0;
public:
    template<class Compute> const Value& Get(const Key& key,Compute&& compute) {
        if(const auto found=values.find(key);found!=values.end())return found->second;
        auto result=std::forward<Compute>(compute)();++computes;
        return values.emplace(key,std::move(result)).first->second;
    }
    std::size_t Computes() const {return computes;}
};
// One reload of a single source file. Entries [0,firstNew) predate the reload;
// [firstNew,end) were just parsed from that file. On success the old entries
// from the reloaded file are dropped and the new ones kept; on failure the new
// ones are discarded and every old entry survives. Order is preserved.
template<class Entry,class FromReloadedFile>
std::size_t ReplaceReloadedEntries(std::vector<Entry>& entries,std::size_t firstNew,bool succeeded,FromReloadedFile fromReloadedFile) {
    firstNew=std::min(firstNew,entries.size());
    if(!succeeded) {
        const auto discarded=entries.size()-firstNew;
        entries.erase(entries.begin()+static_cast<std::ptrdiff_t>(firstNew),entries.end());
        return discarded;
    }
    std::size_t removed=0;std::vector<Entry> kept;kept.reserve(entries.size());
    for(std::size_t i=0;i<entries.size();++i) {
        if(i<firstNew && fromReloadedFile(entries[i])){++removed;continue;}
        kept.push_back(std::move(entries[i]));
    }
    entries=std::move(kept);
    return removed;
}
// Quests that count toward the authored-quest limit: hidden internal records
// (dialogue state and any ':__runeschema_' key) are excluded.
template<class Documents,class Hidden>
std::size_t VisibleQuestCount(const Documents& documents,const Hidden& hidden) {
    std::size_t count=0;
    for(const auto& [key,document]:documents)
        if(!hidden.contains(key) && key.find(":__runeschema_")==std::string::npos)++count;
    return count;
}
inline bool InternalQuestId(const std::string& id) {return id.starts_with("__runeschema_");}
}
