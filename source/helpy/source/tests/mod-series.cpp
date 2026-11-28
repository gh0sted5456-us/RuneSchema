#include "Core/ModSeries.h"
#include "Core/ItemCatalogFilter.h"
#include <cassert>
#include <stdexcept>
int main(){
    using namespace PS;using K=ItemSource::Kind;
    // Resolution order: user grouping, then declared, then built-in; "-" keeps a mod separate.
    assert(ModSeries::Label("dye_goldtrim","","")=="Dyes");
    assert(ModSeries::Label("mydyes","","Dyes")=="Dyes");
    assert(ModSeries::Label("dye_goldtrim","My Colours","Dyes")=="My Colours");
    assert(ModSeries::Label("dye_goldtrim","-","Dyes").empty());
    assert(ModSeries::Label("capes","","").empty());

    // Groups need two installed members; a lone member stays a plain mod.
    const std::set<std::string> providers{"mods/dye_goldtrim","mods/dye_silvertrim","mods/colorfuldyes","mods/capes","mods/shadowmancer","plugins/umbralsands"};
    std::map<std::string,std::string> user{{"capes","Wardrobe"}};
    const auto groups=ModSeries::Build(providers,[&](const std::string& name){const auto found=user.find(name);return ModSeries::Label(name,found==user.end()?"":found->second,"");});
    assert(groups.size()==1&&groups.contains("dyes")&&groups.at("dyes").Label=="Dyes"&&groups.at("dyes").Providers.size()==3);
    assert(!groups.contains("shadowmancer")&&!groups.contains("wardrobe"));
    assert(ModSeries::Of("mods/dye_silvertrim",groups)&&!ModSeries::Of("mods/capes",groups));
    const auto token=ModSeries::Token("dyes");assert(ModSeries::IsToken(token)&&!ModSeries::IsToken("series/")&&!ModSeries::IsToken("mods/dye"));
    const auto expanded=ModSeries::Expand(token,groups);
    assert(expanded=="mods/colorfuldyes|mods/dye_goldtrim|mods/dye_silvertrim");
    assert(ModSeries::Expand("series/unknown",groups).empty()&&ModSeries::Expand("mods/capes",groups)=="mods/capes");

    // A series filter travels as one compact token and matches any member.
    auto query=ItemSource::Query(K::Modded,"All","helm",expanded);
    assert(query=="__helpysource:modded __helpyowners:colorfuldyes,dye_goldtrim,dye_silvertrim helm");
    assert(ItemSource::TakeFilter(query)==K::Modded&&ItemSource::TakeProvider(query)==expanded&&query=="helm");
    assert(ItemSource::Matches(K::Modded,{K::Modded,"Dye_GoldTrim"},expanded));
    assert(ItemSource::Matches(K::All,{K::Modded,"ColorfulDyes"},expanded));
    assert(!ItemSource::Matches(K::All,{K::Modded,"Capes"},expanded));
    assert(!ItemSource::Matches(K::All,{K::Vanilla,"Dragonwilds"},expanded));
    // Single providers keep the original hex form so older cores still understand them.
    auto single=ItemSource::Query(K::Modded,"All","","mods/capes");assert(single.find("__helpyowner:")!=single.npos);
    assert(ItemSource::TakeFilter(single)==K::Modded&&ItemSource::TakeProvider(single)=="mods/capes");
    // The catalogue filter applies the series too.
    const ItemCatalogFilter::Query filter(ItemSource::Query(K::All,"All","",expanded));
    assert(filter({{"Path","/Game/Mods/Dye_GoldTrim/Items/Helm.Helm"},{"Name","Helm"}}));
    assert(!filter({{"Path","/Game/Mods/Capes/Items/Cape.Cape"},{"Name","Cape"}}));
    // Bounds and malformed input.
    for(const auto* bad:{"mods/a|plugins/b","mods/A|mods/b","mods/a|mods/b c","mods/a|"}){
        bool threw=false;try{(void)ItemSource::ProviderToken(bad);}catch(const std::runtime_error&){threw=true;}assert(threw);
    }
    std::string many;for(int i=0;i<33;++i){if(i)many+='|';many+="mods/m"+std::to_string(i);}
    bool tooMany=false;try{(void)ItemSource::ProviderToken(many);}catch(const std::runtime_error&){tooMany=true;}assert(tooMany);
    for(const auto* bad:{"__helpyowners: x","__helpyowners:a,,b x","__helpyowners:a x"}){std::string text=bad;bool threw=false;try{(void)ItemSource::TakeProvider(text);}catch(const std::runtime_error&){threw=true;}assert(threw);}
    // Built-in families keep their labels.
    assert(ItemSource::DisplayName({K::Modded,"Dye_GoldTrim"})=="Dyes"&&ItemSource::BuiltinSeries("RSDWSpears")=="Spears & Scythes");
    return 0;
}
