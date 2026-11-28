#pragma once
#include "Core/ItemSource.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Mod series: several mods that belong together (all the dye packs, say) show as one source in
// Helpy's item browser. A mod joins a series by
//   1. the user's own grouping in Helpy (Mods > Set nickname & series...), which always wins,
//   2. its ID.txt "Series=Dyes" line (or "series" in mod.json), or
//   3. Helpy's built-in list for families that shipped before Series= existed.
// The user value "-" keeps a mod out of every series. Presentation only: no mod files, IDs or
// saves change, and a series with one installed member is shown as that mod.
namespace PS::ModSeries {
inline constexpr std::string_view Prefix="series/";
inline constexpr const char* Separate="-";
struct Group {std::string Key,Label;std::vector<std::string> Providers;};
using Groups=std::map<std::string,Group>; // Series key -> group, two or more members only.

inline bool IsToken(std::string_view provider){return provider.starts_with(Prefix)&&provider.size()>Prefix.size();}
inline std::string Token(const std::string& key){return std::string(Prefix)+key;}

// The series label for one mod. user: the Helpy grouping ("" = none set, "-" = keep separate);
// declared: ID.txt/mod.json Series. Returns "" when the mod stands alone.
inline std::string Label(const std::string& modName,const std::string& user,const std::string& declared){
    if(user==Separate)return {};
    if(!user.empty())return user;
    if(!declared.empty())return declared;
    return ItemSource::BuiltinSeries(modName);
}

// Groups "mods/<name>" providers. seriesOf returns Label() for a mod name.
inline Groups Build(const std::set<std::string>& providers,const std::function<std::string(const std::string&)>& seriesOf){
    Groups all;
    for(const auto& provider:providers){
        if(!provider.starts_with("mods/"))continue;
        const auto label=seriesOf(provider.substr(5));const auto key=ItemSource::SeriesKey(label);if(key.empty())continue;
        auto& group=all[key];if(group.Key.empty()){group.Key=key;group.Label=label;}
        if(group.Providers.size()<ItemSource::MaxSeriesProviders)group.Providers.push_back(provider);
    }
    for(auto it=all.begin();it!=all.end();)it=it->second.Providers.size()<2?all.erase(it):std::next(it);
    return all;
}
// The provider filter the catalogue understands: members joined by '|' for a series token.
// An unknown series (its mods are not installed now) gives no provider filter, so the Mods group shows.
inline std::string Expand(const std::string& provider,const Groups& groups){
    if(!IsToken(provider))return provider;
    const auto found=groups.find(provider.substr(Prefix.size()));if(found==groups.end())return {};
    std::string out;for(const auto& member:found->second.Providers){if(!out.empty())out+='|';out+=member;}return out;
}
inline const Group* Find(const std::string& provider,const Groups& groups){
    if(!IsToken(provider))return nullptr;const auto found=groups.find(provider.substr(Prefix.size()));return found==groups.end()?nullptr:&found->second;
}
// The series a provider belongs to, or nullptr.
inline const Group* Of(const std::string& provider,const Groups& groups){
    for(const auto& [key,group]:groups)for(const auto& member:group.Providers)if(member==provider)return &group;return nullptr;
}
}
