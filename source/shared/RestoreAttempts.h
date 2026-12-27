#pragma once
#include "SaveCleanupAttribution.h"
#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace PS::RestoreAttempts {
namespace fs=std::filesystem;
using Counts=std::map<std::string,int>;
inline constexpr int Limit=2;
inline constexpr int Hold=-1;

inline std::string Key(std::string_view kind,const std::string& id){
    if(id.empty())return {};
    if(kind=="Inventory"||kind=="PersonalInventory"||kind=="Loadout"||kind=="ItemsPickedUp"||kind=="MilestoneMaterialsPickedUp")return "Item:"+id;
    if(kind=="RecipesUnlocked"||kind=="RecipesNew")return "Recipe:"+id;
    if(kind=="BuildingsUnlocked"||kind=="BuildingPiecesNew"||kind=="BuildingsFavourited")return "Building:"+id;
    if(kind=="UnlockedEntries"||kind=="UnreadEntries")return "Journal:"+id;
    if(kind=="SpellsUnlocked"||kind=="SpellsNew"||kind=="SelectedSpells")return "Spell:"+id;
    if(kind=="PrayersUnlocked"||kind=="SelectedPrayers"||kind=="EquippedPrayer"||kind=="ActivePrayer")return "Prayer:"+id;
    if(kind=="AlignedGod")return "God:"+id;
    if(kind=="MountsUnlockedList"||kind=="MountEquipped")return "Mount:"+id;
    if(kind=="Quest/dialogue"||kind=="Quest tracked")return "Quest:"+id;
    if(kind=="Skill")return "Skill:"+id;
    return {};
}

inline fs::path Path(const fs::path& root,std::string_view guid){
    if(root.empty())return {};
    auto key=SaveCleanupAttribution::LowerAscii(guid);
    std::erase(key,'-');
    if(key.size()!=32||key.find_first_not_of("0123456789abcdef")!=key.npos)return {};
    return root/"cleanup"/("restore-"+key+".json");
}

inline Counts Read(const fs::path& path){
    const auto bytes=SaveCleanupAttribution::ReadTextFileBounded(path);
    if(bytes.empty())return {};
    auto doc=nlohmann::json::parse(bytes,nullptr,false);
    Counts values;
    if(doc.is_object())for(const auto& [key,value]:doc.items())
        if(value==Hold||value==1||value==Limit)values[key]=value.get<int>();
    return values;
}
inline bool Write(const fs::path& path,const Counts& values){
    return !path.empty()&&SaveCleanupAttribution::WriteTextFileAtomic(path,nlohmann::json(values).dump());
}

// Startup inspection can honor a pause, but only the actual load counts misses.
struct Load {
    Counts Values;
    bool CountMisses=false;
    std::set<std::string> Seen;
    bool Changed=false;

    template<class Pending>
    bool Available(const std::string& key,bool registered,Pending pending){
        const auto it=Values.find(key);
        if(it!=Values.end()&&it->second==Hold)return false;
        if(registered){
            if(it!=Values.end()){Values.erase(it);Changed=true;}
            return true;
        }
        if(it!=Values.end()&&it->second>=Limit)return false;
        if(pending())return true;
        if(CountMisses&&Seen.insert(key).second){++Values[key];Changed=true;}
        return false;
    }
};
}
