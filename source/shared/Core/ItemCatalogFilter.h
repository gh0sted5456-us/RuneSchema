#pragma once
#include "Core/ItemSource.h"
#include "Core/ItemCategory.h"
#include "Core/ItemName.h"
#include "Core/ItemFamily.h"
#include "Core/LoadoutEligibility.h"
#include "Core/ItemSearchExpression.h"
#include <sstream>
#include <vector>
namespace PS::ItemCatalogFilter {
// Every index includes the path first. Add the same aliases before the mounted
// prefilter, the loaded-object check and the cached trigram mask are evaluated.
inline std::string FoldSearch(std::string text,std::size_t pathLength){
    text=HelpyCacheSources::Lower(std::move(text));
    const auto label=ItemName::WoodLogLabel(std::string_view(text).substr(0,pathLength));
    if(!label.empty()){
        auto alias=HelpyCacheSources::Lower(std::string(label));
        text+=' ';text+=alias;
        alias.erase(alias.find(' '),1);
        text+=' ';text+=alias;
    }
    return text;
}
inline std::string Searchable(const nlohmann::json& row,const std::string& category){
    const auto p=ItemCategory::TextView(row,"Path"),n=ItemCategory::TextView(row,"Name"),in=ItemCategory::TextView(row,"InternalName"),
        pid=ItemCategory::TextView(row,"PersistenceID"),t=ItemCategory::TextView(row,"Tags"),cl=ItemCategory::TextView(row,"Class");
    std::string out;out.reserve(p.size()+n.size()+in.size()+pid.size()+t.size()+category.size()+cl.size()+6);
    auto add=[&](std::string_view s){if(!out.empty())out.push_back(' ');out.append(s);};
    add(p);add(n);add(in);add(pid);add(t);add(category);add(cl);
    const auto display=ItemCategory::TextView(row,"DisplayName");
    if(!display.empty()&&display!=n)add(display);
    return FoldSearch(std::move(out),p.size());
}
struct Query {
    ItemSource::Kind Source=ItemSource::Kind::All;std::string Category,Family,Slot,Provider;
    ItemSource::ProviderMatcher ProviderMatch;
    // Words: terms every match contains (all terms of a plain AND query). Index prefilters
    // narrow by these and may clear them; a boolean query still applies Text in full.
    std::vector<std::string> Words;ItemSearchExpression::Expression Text;
    explicit Query(std::string text){
        if(text.size()>512)throw std::runtime_error("Catalog query and filter controls exceed 512 characters.");
        constexpr std::string_view slotPrefix="__helpyslot:";
        if(text.starts_with(slotPrefix)){const auto split=text.find(' ');Slot=text.substr(slotPrefix.size(),split==text.npos?text.npos:split-slotPrefix.size());if(!LoadoutEligibility::Valid(Slot))throw std::runtime_error("Invalid native loadout slot filter");text=split==text.npos?std::string{}:text.substr(split+1);}
        Source=ItemSource::TakeFilter(text);
        Provider=ItemSource::TakeProvider(text);
        ProviderMatch=ItemSource::ProviderMatcher(Provider);
        constexpr std::string_view prefix="__helpycat:";
        if(text.starts_with(prefix)){const auto split=text.find(' ');Category=HelpyCacheSources::Lower(text.substr(prefix.size(),split==text.npos?text.npos:split-prefix.size()));text=split==text.npos?std::string{}:text.substr(split+1);}
        Family=ItemFamily::TakeFilter(text);if(text.size()>256)throw std::runtime_error("Catalog search text exceeds 256 characters.");
        Text=ItemSearchExpression::Expression::Parse(text,[](std::string word){return HelpyCacheSources::Lower(word);});
        Words=Text.Required();
    }
    // A boolean query can have no required terms ("-rusty") and still filter.
    bool HasText()const{return !Text.Empty();}
    bool Boolean()const{return !Text.Plain();}
    bool operator()(const nlohmann::json& row)const{
        if(!row.is_object())return false;
        if(!Slot.empty()&&!LoadoutEligibility::Matches(row,Slot))return false;
        const auto category=Category.empty()&&Words.empty()&&!Boolean()?std::string{}:ItemCategory::Resolve(row);
        if(((Source!=ItemSource::Kind::All||!ProviderMatch.Empty)&&!ProviderMatch.Matches(Source,ItemSource::Row(row)))||(!Category.empty()&&HelpyCacheSources::Lower(category)!=Category)||!ItemFamily::MatchesRow(Family,row))return false;
        if(Boolean())return Text.Matches(Searchable(row,category));
        if(Words.empty())return true;
        const auto searchable=Searchable(row,category);
        for(const auto& word:Words)if(searchable.find(word)==searchable.npos)return false;return true;
    }
};
}
