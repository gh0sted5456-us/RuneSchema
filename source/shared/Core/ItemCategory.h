#pragma once
#include <array>
#include <initializer_list>
#include <sstream>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace PS::ItemCategory {
inline constexpr std::array<const char*,11> Categories={"All","Weapons","Armor","Consumables","Ammo","Runes","Resources","Tools","Building","Quest","Misc"};
inline std::string Lower(std::string value){for(auto& c:value)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');return value;}
inline bool Tag(const std::string& tags,std::string_view parent){
    for(size_t at=tags.find(parent);at!=tags.npos;at=tags.find(parent,at+1)){
        const auto end=at+parent.size();
        if((at==0||tags[at-1]==' ')&&(end==tags.size()||tags[end]==' '||tags[end]=='.'))return true;
    }return false;
}
inline bool Word(const std::string& words,std::string_view token){
    for(size_t at=words.find(token);at!=words.npos;at=words.find(token,at+1)){
        const auto end=at+token.size();
        if((at==0||words[at-1]==' ')&&(end==words.size()||words[end]==' '))return true;
    }return false;
}
inline std::string Classify(std::string_view path,std::string_view name,std::string_view internal,std::string_view tags,std::string_view classes){
    const auto t=Lower(std::string(tags));
    const auto tagged=[&](std::initializer_list<std::string_view> parents){for(const auto parent:parents)if(Tag(t,parent))return true;return false;};
    // Native gameplay tags outrank names and mod directories. BuildingResource is a material, not a placeable.
    if(tagged({"item.questitem","itemfilter.type.questitem"}))return "Quest";
    if(tagged({"itemfilter.type.equipment.ammo.rune","item.equipment.ammo.rune"}))return "Runes";
    if(tagged({"item.equipment.ammo","itemfilter.type.equipment.ammo"}))return "Ammo";
    if(tagged({"item.equipment.tool","itemfilter.type.equipment.tool"}))return "Tools";
    if(tagged({"item.equipment.weapon","itemfilter.type.equipment.weapon"}))return "Weapons";
    if(tagged({"item.equipment.armour","item.equipment.armor","item.equipment.shield","item.equipment.cape",
        "itemfilter.type.equipment.armour","itemfilter.type.equipment.armor","itemfilter.type.equipment.shield","itemfilter.type.equipment.cape"}))return "Armor";
    if(tagged({"item.food","item.consumable","itemfilter.type.consumable"}))return "Consumables";
    if(tagged({"item.buildingresource","item.resource","itemfilter.material"}))return "Resources";
    if(tagged({"item.building","item.buildable","item.placeable"}))return "Building";
    if(!classes.empty()){
        const auto c=Lower(std::string(classes));
        if(c.find("magicammodata")!=c.npos)return "Runes";
        if(c.find("wearableequipmentdata")!=c.npos||c.find("armourdata")!=c.npos||c.find("armordata")!=c.npos)return "Armor";
        if(c.find("tooldata")!=c.npos)return "Tools";
        if(c.find("weapondata")!=c.npos||c.find("weaponequipmentdata")!=c.npos)return "Weapons";
        if(c.find("ammodata")!=c.npos)return "Ammo";
        if(c.find("resourcedata")!=c.npos)return "Resources";
        if(c.find("consumable")!=c.npos)return "Consumables";
        if(c.find("buildingpiecedata")!=c.npos)return "Building";
    }
    // Unloaded references have no tags: use whole words from the asset leaf, never a mod's parent folder.
    const auto leaf=path.substr(path.find_last_of("/.")==path.npos?0:path.find_last_of("/.")+1);
    std::string words;words.reserve(leaf.size()+name.size()+internal.size()+2);
    words.append(leaf);words.push_back(' ');words.append(name);words.push_back(' ');words.append(internal);
    for(auto& ch:words){if(ch>='A'&&ch<='Z')ch=static_cast<char>(ch-'A'+'a');else if(!((ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')))ch=' ';}
    const auto any=[&](std::initializer_list<std::string_view> tokens){for(const auto token:tokens)if(Word(words,token))return true;return false;};
    if(any({"quest","questitem"}))return "Quest";
    if(any({"pickaxe","hatchet","fishingrod","hammer","shovel","sickle","tool","tools"}))return "Tools";
    if(any({"armor","armour","helmet","helm","chestplate","cuirass","gauntlet","glove","gloves","boots","greaves","shield","cape"}))return "Armor";
    if(any({"weapon","weapons","sword","greatsword","scimitar","rapier","dagger","mace","maul","spear","halberd","bow","shortbow","longbow","crossbow","staff","wand","pistol","musket","battleaxe","greataxe","flail","sling"}))return "Weapons";
    if(any({"rune","runes"}))return "Runes";
    if(any({"ammo","ammunition","arrow","arrows","bolt","bolts","bullet","bullets","shot"}))return "Ammo";
    if(any({"consumable","food","potion","drink","elixir","brew","ration","cooked","meal"}))return "Consumables";
    if(any({"resource","resources","material","materials","ore","ingot","bar","plank","log","logs","timber","hide","leather","fibre","fiber","cloth","stone","crystal","essence","shard","coal"}))return "Resources";
    if(any({"building","buildable","furniture","structure","construction","placeable"}))return "Building";
    return {};
}
inline std::string_view TextView(const nlohmann::json& row,const char* key){const auto it=row.is_object()?row.find(key):row.end();return it!=row.end()&&it->is_string()?std::string_view(it->get_ref<const std::string&>()):std::string_view{};}
inline std::string Text(const nlohmann::json& row,const char* key){return std::string(TextView(row,key));}
inline std::string Resolve(const nlohmann::json& row){
    const auto manual=TextView(row,"HelpyCategory");if(!manual.empty()&&manual!="All")for(const auto* known:Categories)if(manual==known)return std::string(manual);
    const auto cls=TextView(row,"Class"),typ=TextView(row,"Type");
    std::string combinedClass;if(!cls.empty()||!typ.empty()){combinedClass.reserve(cls.size()+typ.size()+1);combinedClass.append(cls);combinedClass.push_back(' ');combinedClass.append(typ);}
    const auto category=Classify(TextView(row,"Path"),TextView(row,"Name"),TextView(row,"InternalName"),TextView(row,"Tags"),combinedClass);
    if(!category.empty())return category;
    const auto previous=TextView(row,"Category");for(const auto* known:Categories)if(previous==known&&previous!="All")return std::string(previous);
    return "Misc";
}
inline bool Repair(nlohmann::json& row){
    if(!row.is_object())return false;const auto category=Resolve(row);if(Text(row,"Category")==category)return false;row["Category"]=category;return true;
}
}
