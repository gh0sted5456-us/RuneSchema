#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

// Typed cart entry: a player types an item's object path or its PersistenceID and adds it to the cart.
// A path is "/Game/.../Asset.Asset" ("/Game/.../Asset" is completed to "Asset.Asset"); anything else is a
// PersistenceID. Nothing here grants an item: the cart's delivery still checks every item with the game.
namespace PS::ItemCartEntry {
struct Entry {bool Path=false;std::string Text;};
inline std::string Fold(std::string_view text){std::string value(text);for(auto& c:value)c=char(std::tolower(static_cast<unsigned char>(c)));return value;}
inline std::optional<Entry> Parse(std::string_view text){
    while(!text.empty()&&std::isspace(static_cast<unsigned char>(text.front())))text.remove_prefix(1);
    while(!text.empty()&&std::isspace(static_cast<unsigned char>(text.back())))text.remove_suffix(1);
    // A pasted reference such as BlueprintGeneratedClass'/Game/X.X_C' or "/Game/X.X" keeps only the path.
    if(const auto quote=text.find_first_of("'\"");quote!=std::string_view::npos){
        const auto close=text.find_first_of("'\"",quote+1);
        if(close!=std::string_view::npos&&close>quote+1)text=text.substr(quote+1,close-quote-1);
    }
    if(text.empty())return std::nullopt;
    if(text.front()=='/'){
        if(text.size()>=1024||text.find("..")!=std::string_view::npos||text.find("//")!=std::string_view::npos)return std::nullopt;
        if(!std::all_of(text.begin(),text.end(),[](unsigned char c){return c>32&&c<127&&c!='\\'&&c!=':';}))return std::nullopt;
        std::string path(text);if(path.back()=='/')return std::nullopt;
        const auto leaf=path.substr(path.rfind('/')+1);
        if(leaf.empty())return std::nullopt;
        if(leaf.find('.')==std::string::npos)path+="."+leaf;   // /Game/Items/ITEM_Axe -> /Game/Items/ITEM_Axe.ITEM_Axe
        const auto dot=path.rfind('.');if(dot==path.size()-1||path.substr(dot+1).find('/')!=std::string::npos)return std::nullopt;
        if(std::count(path.begin(),path.end(),'/')<2)return std::nullopt;   // needs a mount and an asset: /Mount/Asset
        return Entry{true,path};
    }
    if(text.size()>128||!std::all_of(text.begin(),text.end(),[](unsigned char c){return c>32&&c<127&&c!='/'&&c!='\\'&&c!=':';}))return std::nullopt;
    return Entry{false,std::string(text)};
}
// Whether a catalogue row is the typed item. Paths and PersistenceIDs are compared without regard to case.
inline bool Matches(const nlohmann::json& row,const Entry& entry){
    if(!row.is_object())return false;
    const auto text=[&](const char* key){const auto found=row.find(key);return found!=row.end()&&found->is_string()?Fold(found->get_ref<const std::string&>()):std::string{};};
    const auto wanted=Fold(entry.Text);
    if(entry.Path)return text("Path")==wanted;
    return text("PersistenceID")==wanted||text("InternalName")==wanted;
}
// A path no catalogue row knows still goes in the cart, named after its asset; the game checks it before delivery.
inline nlohmann::json PathOnlyRow(const Entry& entry){
    const auto leaf=entry.Text.substr(entry.Text.rfind('/')+1);
    return {{"Path",entry.Text},{"Name",leaf.substr(0,leaf.find('.'))},{"Typed",true}};
}
}
