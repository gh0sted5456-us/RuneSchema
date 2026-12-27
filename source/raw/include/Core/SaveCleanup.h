#pragma once
#include "Loader/QuestSaveOwnership.h"
#include "Loader/JournalSaveOwnership.h"
#include "Core/SaveRegistrySnapshot.h"
#include "RestoreAttempts.h"
#include "Core/SavedLoadout.h"
#include "../../../shared/SaveUnlockAnnotations.h"
#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <set>
#include <map>
#include <limits>
#include <unordered_map>

namespace PS::SaveCleanup {
using Json=nlohmann::json;
// The target must be the actual reflected argument. Keep its original storage
// through readback and restore it if conversion or verification fails.
template<class Text,class Read>
inline void CommitArgument(Text& argument,Text& replacement,const std::string& expected,Read read) {
    using std::swap;
    swap(argument,replacement);
    try {
        if(read(argument)!=expected) throw std::runtime_error("Character argument readback mismatch");
    } catch (...) {
        swap(argument,replacement);
        throw;
    }
}
struct Preview {
    Json Save;
    Json Removed=Json::array();
    Json Restored=Json::array();
    std::map<std::string,size_t> Owners;
    Json Skipped=Json::array();
};
struct BaselineMergeOptions {
    bool Items=false;
    bool Quests=false;
    bool Progress=false;
};
enum class CharacterDocumentKind {
    Gameplay,
    ProfileOnly,
    Unsupported,
};
inline CharacterDocumentKind ClassifyCharacterDocument(const Json& save) {
    if(!save.is_object())return CharacterDocumentKind::Unsupported;
    if(save.contains("GameProgress"))
        return save.at("GameProgress").is_object()
            ?CharacterDocumentKind::Gameplay:CharacterDocumentKind::Unsupported;
    // Dragonwilds writes a small, valid profile document while a character is
    // being created. It owns customization and metadata but has no inventory,
    // progress, journal, quest, or recipe state for SafeSave to prune.
    if(save.contains("Customization") && save.at("Customization").is_object()
        && save.contains("meta_data") && save.at("meta_data").is_object())
        return CharacterDocumentKind::ProfileOnly;
    return CharacterDocumentKind::Unsupported;
}
inline std::string OwnerKey(std::string value) {
    for(auto& character:value)character=static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return value;
}
inline std::set<std::string> AbsentOwners(const std::map<std::string,size_t>& owners,const std::set<std::string>& active) {
    std::set<std::string> keys,absent;
    for(const auto& owner:active)keys.insert(OwnerKey(owner));
    for(const auto& [owner,count]:owners)if(!keys.contains(OwnerKey(owner)))absent.insert(owner);
    return absent;
}
inline void RequireCharacter(const Json& save) {
    if(ClassifyCharacterDocument(save)!=CharacterDocumentKind::Gameplay)
        throw std::runtime_error("Only native character JSON saves are supported; world/SPUD saves require their own adapter");
}
inline Json JournalPayload(const Json& journal) {
    if(!journal.is_object())throw std::runtime_error("Unsupported journal save layout");
    auto result=journal;
    result.erase(DragonWilds::JournalSave::Manifest);
    return result;
}
inline void CheckPending(const Json& row) {
    for(const auto& variable:row.at("QuestInts")) {
        if(!variable.is_object() || !variable.contains("QuestVariableName") || !variable.at("QuestVariableName").is_string())continue;
        const auto& name=variable.at("QuestVariableName").get_ref<const std::string&>();
        const auto value=variable.value("QuestVariableValue",Json{});
        if((name=="RuneSchema.Phase" && (value==2 || value==3)) || (name.starts_with("RuneSchema.Flag:") && value==1))
            throw std::runtime_error("Selected mod has an unfinished item/reward exchange; resolve it before cleanup");
    }
}
inline bool IsOrphanQuest(const std::string& id,const RegistrySnapshot& registry){
    return registry.CanClean(RegistryEnrollment::IdentityKind::Quest)&&!id.empty()&&!registry.Quests.contains(id)
        &&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Quest,id);
}
inline bool CompletedQuest(const Json& row,const RegistrySnapshot& registry){
    const auto state=row.find("QuestState");
    if(state!=row.end()&&registry.QuestCompletedState&&state->is_number_integer()&&*state==*registry.QuestCompletedState)return true;
    if(row.contains("QuestInts")&&row["QuestInts"].is_array())for(const auto& value:row["QuestInts"])
        if(value.is_object()&&value.value("QuestVariableName",Json{})=="RuneSchema.Phase"&&value.value("QuestVariableValue",Json{})==4)return true;
    return false;
}
// Pure transformation: never reads/writes a file or queries a partially loaded registry.
// Installed and absent owners are explicit selections; neither is inferred from an asset prefix.
inline Preview Plan(const Json& source,const std::set<std::string>& requested,
    bool eraseProgress=false,const RegistrySnapshot* registry=nullptr,
    bool removePendingOwned=false,bool pruneRegistryProgress=false,
    bool unresolvedOnly=false) {
    RequireCharacter(source);
    for(const auto& owner:requested)DragonWilds::Quests::ValidateOwner(owner);
    const std::set<std::string> selected=eraseProgress?requested:std::set<std::string>{};
    Preview result{source};
    std::set<std::string> unfamiliar;
    const auto retainUnknown=[&](const std::string& section){
        if(unfamiliar.insert(section).second)result.Skipped.push_back({{"Section",section},{"Reason","Unfamiliar records retained; verified sibling records continue"}});
    };
    auto& game=result.Save.at("GameProgress");
    if(registry) {
        if(!registry->AnyCleanable())throw std::runtime_error("No applicable registry is certified; unknown-ID cleanup refused");
        std::set<std::string> removedSlots;
        const bool canCleanItems=registry->CanClean(RegistryEnrollment::IdentityKind::Item);
        const bool canCleanEffects=registry->CanClean(RegistryEnrollment::IdentityKind::EquipmentEffect);
        for(const auto* section:{"Inventory","PersonalInventory","Loadout"}) {
            if(!canCleanItems&&!canCleanEffects)continue;
            if(!game.contains(section))continue;
            auto& entries=game.at(section);
            if(!entries.is_object())throw std::runtime_error("Unsupported inventory/loadout save layout");
            for(auto it=entries.begin();it!=entries.end();) {
                if(it.key()=="MaxSlotIndex"){++it;continue;}
                auto& item=it.value();
                if(!item.is_object() || (item.contains("ItemData") && !item.at("ItemData").is_string())) {
                    if(!canCleanItems){++it;continue;}
                    if(unresolvedOnly) {retainUnknown(section);++it;continue;}
                    result.Removed.push_back({{"Kind",section},{"Id",it.key()},{"Slot",it.key()},{"Mod","Malformed native record"}});
                    it=entries.erase(it);continue;
                }
                bool remove=false;
                const auto id=item.value("ItemData",std::string{});
                if(canCleanItems) {
                    remove=!id.empty() && !registry->Items.contains(id)
                        && !RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Item,id);
                    if(std::string_view(section)=="Loadout" && SavedLoadout::InventoryReference(item)) {
                        const auto& index=item.at("PlayerInventoryItemIndex");
                        if(!index.is_number_integer() || index<0 || index>std::numeric_limits<int>::max()) {
                            if(unresolvedOnly) {retainUnknown(section);++it;continue;}
                            result.Removed.push_back({{"Kind",section},{"Id",it.key()},{"Slot",it.key()},{"Mod","Malformed equipped inventory index"}});
                            it=entries.erase(it);continue;
                        }
                        const auto invSlot=std::to_string(index.get<int>());
                        const bool missingInInventory=game.contains("Inventory")&&game["Inventory"].is_object()&&!game["Inventory"].contains(invSlot);
                        remove=remove || removedSlots.contains(invSlot) || missingInInventory;
                    }
                }
                if(remove) {
                    if(std::string_view(section)=="Inventory")removedSlots.insert(it.key());
                    result.Removed.push_back({{"Kind",section},{"Id",id.empty()?it.key():id},{"Slot",it.key()},{"Mod","Registry-unknown (owner unavailable)"},
                        {"Record",item}});
                    it=entries.erase(it);
                }else {
                    // Strip only unknown HeldEquipmentEffectData enchantments/infusions while keeping the valid item/armor intact.
                    if(canCleanEffects && !SavedLoadout::InventoryReference(item)) {
                        for(const auto* effectKey:{"MagicalHeldEquipmentEffect","PhysicalHeldEquipmentEffect"}) {
                            if(!item.contains(effectKey))continue;
                            std::string effectId;
                            if(item[effectKey].is_string())effectId=item[effectKey].get<std::string>();
                            else if(item[effectKey].is_object()) {
                                for(const auto* idKey:{"PersistenceID","PersistenceId","Id","EffectId"}) {
                                    if(item[effectKey].contains(idKey)&&item[effectKey][idKey].is_string()){effectId=item[effectKey][idKey].get<std::string>();break;}
                                }
                            }
                            if(!effectId.empty()&&!registry->EquipmentEffects.contains(effectId)
                                &&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::EquipmentEffect,effectId)) {
                                result.Removed.push_back({{"Kind",effectKey},{"Id",effectId},{"Slot",it.key()},{"Mod","Registry-unknown (owner unavailable)"}});
                                item.erase(effectKey);
                            }
                        }
                    }
                    ++it;
                }
            }
        }
        if((eraseProgress || pruneRegistryProgress) && game.contains("Progress")) {
            auto& progress=game.at("Progress");
            if(!progress.is_object())throw std::runtime_error("Unsupported item/recipe progress layout");
            // SpellsNew holds historical notification badges (including non-spell badges) and is retained.
            for(const auto* field:{"ItemsPickedUp","MilestoneMaterialsPickedUp","RecipesUnlocked","RecipesNew","BuildingsUnlocked","BuildingPiecesNew","BuildingsFavourited","SpellsUnlocked","PrayersUnlocked"}) {
                if(!progress.contains(field))continue;
                auto& entries=progress.at(field);
                if(!entries.is_array())throw std::runtime_error("Unsupported item/recipe unlock list");
                const std::string_view fsv(field);
                const bool isBuilding=fsv=="BuildingsUnlocked"||fsv=="BuildingPiecesNew"||fsv=="BuildingsFavourited";
                if(isBuilding) {
                    if(!registry->BuildingsComplete||registry->Buildings.empty())continue;
                    for(auto it=entries.begin();it!=entries.end();) {
                        if(!it->is_string()){if(unresolvedOnly){retainUnknown(field);++it;continue;}throw std::runtime_error("Malformed building unlock identity");}
                        const auto bid=it->get<std::string>();
                        if(!bid.empty()&&!registry->Buildings.contains(bid)) {
                            result.Removed.push_back({{"Kind",field},{"Id",*it},{"Mod","Registry-unknown (owner unavailable)"}});
                            it=entries.erase(it);
                        }else ++it;
                    }
                    continue;
                }
                const auto kind=fsv.starts_with("Recipes")?RegistryEnrollment::IdentityKind::Recipe
                    :fsv.starts_with("Spells")?RegistryEnrollment::IdentityKind::UtilitySpell
                    :fsv.starts_with("Prayers")?RegistryEnrollment::IdentityKind::Prayer
                    :RegistryEnrollment::IdentityKind::Item;
                const auto& known=kind==RegistryEnrollment::IdentityKind::Recipe?registry->Recipes
                    :kind==RegistryEnrollment::IdentityKind::UtilitySpell?registry->Spells
                    :kind==RegistryEnrollment::IdentityKind::Prayer?registry->Prayers
                    :registry->Items;
                if(!registry->CanClean(kind))continue;
                for(auto it=entries.begin();it!=entries.end();) {
                    if(!it->is_string()){if(unresolvedOnly){retainUnknown(field);++it;continue;}throw std::runtime_error("Malformed item/recipe unlock identity");}
                    if(!known.contains(it->get<std::string>())&&!RegistryEnrollment::IsPending(kind,it->get<std::string>())) {
                        result.Removed.push_back({{"Kind",field},{"Id",*it},{"Mod","Registry-unknown (owner unavailable)"}});it=entries.erase(it);
                    }else ++it;
                }
            }
        }
    }
    if(registry && game.contains("Prayer")) {
        auto& prayer=game.at("Prayer");
        if(!prayer.is_object())throw std::runtime_error("Unsupported Prayer save layout");
        if(registry->CanClean(RegistryEnrollment::IdentityKind::Prayer)) {
            if(prayer.contains("EquippedPrayer")) {
                if(!prayer.at("EquippedPrayer").is_string()){if(unresolvedOnly)retainUnknown("EquippedPrayer");else throw std::runtime_error("Malformed EquippedPrayer identity");}
                else {
                    const auto id=prayer.at("EquippedPrayer").get<std::string>();
                    if(!id.empty()&&!registry->Prayers.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Prayer,id)) {
                        result.Removed.push_back({{"Kind","EquippedPrayer"},{"Id",id},{"Mod","Registry-unknown (owner unavailable)"}});
                        prayer["EquippedPrayer"]="";
                    }
                }
            }
            if(prayer.contains("ActivePrayer")) {
                if(!prayer.at("ActivePrayer").is_string()){if(unresolvedOnly)retainUnknown("ActivePrayer");else throw std::runtime_error("Malformed ActivePrayer identity");}
                else {
                    const auto id=prayer.at("ActivePrayer").get<std::string>();
                    if(!id.empty()&&!registry->Prayers.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Prayer,id)) {
                        result.Removed.push_back({{"Kind","ActivePrayer"},{"Id",id},{"Mod","Registry-unknown (owner unavailable)"}});
                        prayer["ActivePrayer"]="";
                        if(prayer.contains("ActivePrayerRemainingTime"))prayer["ActivePrayerRemainingTime"]=0;
                    }
                }
            }
            if(prayer.contains("SelectedPrayers")) {
                auto& selectedPrayers=prayer.at("SelectedPrayers");
                if(!selectedPrayers.is_array()||selectedPrayers.size()>4096)throw std::runtime_error("Unsupported SelectedPrayers save layout");
                for(auto it=selectedPrayers.begin();it!=selectedPrayers.end();) {
                    if(!it->is_string()){if(unresolvedOnly){retainUnknown("SelectedPrayers");++it;continue;}throw std::runtime_error("Malformed SelectedPrayers identity");}
                    const auto id=it->get<std::string>();
                    if(!id.empty()&&!registry->Prayers.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Prayer,id)) {
                        result.Removed.push_back({{"Kind","SelectedPrayers"},{"Id",id},{"Mod","Registry-unknown (owner unavailable)"}});
                        it=selectedPrayers.erase(it);
                    }else ++it;
                }
            }
        }
        if(registry->CanClean(RegistryEnrollment::IdentityKind::God) && prayer.contains("AlignedGod")) {
            if(!prayer.at("AlignedGod").is_string()){if(unresolvedOnly)retainUnknown("AlignedGod");else throw std::runtime_error("Malformed AlignedGod identity");}
            else {
                const auto id=prayer.at("AlignedGod").get<std::string>();
                if(!id.empty()&&!registry->Gods.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::God,id)) {
                    result.Removed.push_back({{"Kind","AlignedGod"},{"Id",id},{"Mod","Registry-unknown (owner unavailable)"}});
                    prayer["AlignedGod"]="";
                }
            }
        }
    }
    // SelectedSpells is a positional 48-slot radial wheel array where empty slots are "".
    // Replace orphaned spell IDs with "" instead of erasing so remaining wheel slots keep their positions.
    if(registry && registry->CanClean(RegistryEnrollment::IdentityKind::UtilitySpell) && game.contains("Spellcasting")) {
        auto& spellcasting=game.at("Spellcasting");
        if(!spellcasting.is_object())throw std::runtime_error("Unsupported spellcasting save layout");
        if(spellcasting.contains("SelectedSpells")) {
            auto& slots=spellcasting.at("SelectedSpells");
            if(!slots.is_array())throw std::runtime_error("Unsupported SelectedSpells save layout");
            for(size_t i=0;i<slots.size();++i) {
                auto& slot=slots[i];
                if(!slot.is_string()){if(unresolvedOnly){retainUnknown("SelectedSpells");continue;}throw std::runtime_error("Malformed SelectedSpells identity");}
                const auto id=slot.get<std::string>();
                if(id.empty())continue;
                if(!registry->Spells.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::UtilitySpell,id)) {
                    result.Removed.push_back({{"Kind","SelectedSpells"},{"Id",id},{"Slot",std::to_string(i)},{"Mod","Registry-unknown (owner unavailable)"}});
                    slot="";
                }
            }
        }
    }
    if(registry && game.contains("Character")) {
        auto& character=game.at("Character");
        if(!character.is_object())throw std::runtime_error("Unsupported character save layout");
        if(registry->CanClean(RegistryEnrollment::IdentityKind::Mount) && character.contains("Mount")) {
            auto& mount=character.at("Mount");
            if(!mount.is_object())throw std::runtime_error("Unsupported character Mount save layout");
            if(mount.contains("MountsUnlockedList")) {
                auto& unlocked=mount.at("MountsUnlockedList");
                if(!unlocked.is_array() || unlocked.size()>4096)throw std::runtime_error("Unsupported MountsUnlockedList save layout");
                for(auto it=unlocked.begin();it!=unlocked.end();) {
                    if(!it->is_string()){if(unresolvedOnly){retainUnknown("MountsUnlockedList");++it;continue;}throw std::runtime_error("Malformed MountsUnlockedList identity");}
                    const auto id=it->get<std::string>();
                    if(!id.empty() && !registry->Mounts.contains(id)) {
                        result.Removed.push_back({{"Kind","MountsUnlockedList"},{"Id",id},{"Mod","Registry-unknown (owner unavailable)"}});
                        it=unlocked.erase(it);
                    }else ++it;
                }
            }
            if(mount.contains("MountEquipped")) {
                if(!mount.at("MountEquipped").is_string()){if(!unresolvedOnly)throw std::runtime_error("Malformed MountEquipped identity");}
                else {
                    const auto equipped=mount.at("MountEquipped").get<std::string>();
                    if(!equipped.empty() && equipped!="None" && !registry->Mounts.contains(equipped)) {
                        result.Removed.push_back({{"Kind","MountEquipped"},{"Id",equipped},{"Mod","Registry-unknown (owner unavailable)"}});
                        std::string fallback;
                        if(mount.contains("MountsUnlockedList") && mount["MountsUnlockedList"].is_array()) {
                            for(const auto& u:mount["MountsUnlockedList"]) {
                                if(u.is_string() && u.get<std::string>()=="MountDataAsset:DA_Mount_Terrorbird_00_00") {
                                    fallback="MountDataAsset:DA_Mount_Terrorbird_00_00";break;
                                }
                            }
                            if(fallback.empty()) {
                                for(const auto& u:mount["MountsUnlockedList"]) {
                                    if(u.is_string() && !u.get<std::string>().empty() && registry->Mounts.contains(u.get<std::string>())) {
                                        fallback=u.get<std::string>();break;
                                    }
                                }
                            }
                        }
                        mount["MountEquipped"]=fallback;
                    }
                }
            }
        }
        // Clean active food, drink, and potion buffs referencing removed modded consumables without touching base stats.
        if(registry->CanClean(RegistryEnrollment::IdentityKind::Item)) {
            const auto unknownItem=[&](const std::string& id){
                return !id.empty()&&!registry->Items.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Item,id);
            };
            if(character.contains("Sustenance") && character["Sustenance"].is_object()) {
                auto& sust=character["Sustenance"];
                if(sust.contains("FoodBuffPersistenceId") && sust["FoodBuffPersistenceId"].is_string()) {
                    const auto fid=sust["FoodBuffPersistenceId"].get<std::string>();
                    if(unknownItem(fid)) {
                        result.Removed.push_back({{"Kind","FoodBuff"},{"Id",fid},{"Mod","Registry-unknown (owner unavailable)"}});
                        sust.erase("FoodBuffPersistenceId");
                        sust.erase("FoodBuffTimeRemaining");
                        sust.erase("FoodBuffItemTags");
                    }
                }
            }
            if(character.contains("Hydration") && character["Hydration"].is_object()) {
                auto& hyd=character["Hydration"];
                if(hyd.contains("DrinkBuffPersistenceId") && hyd["DrinkBuffPersistenceId"].is_string()) {
                    const auto did=hyd["DrinkBuffPersistenceId"].get<std::string>();
                    if(unknownItem(did)) {
                        result.Removed.push_back({{"Kind","DrinkBuff"},{"Id",did},{"Mod","Registry-unknown (owner unavailable)"}});
                        hyd.erase("DrinkBuffPersistenceId");
                        hyd.erase("DrinkBuffTimeRemaining");
                    }
                }
            }
            const auto cleanConsumableContainer=[&](Json& obj,const char* kind,std::initializer_list<const char*> idKeys,std::initializer_list<const char*> siblingKeys) {
                if(!obj.is_object())return;
                for(const auto* key:idKeys) {
                    if(obj.contains(key)&&obj[key].is_string()) {
                        const auto cid=obj[key].get<std::string>();
                        if(unknownItem(cid)) {
                            result.Removed.push_back({{"Kind",kind},{"Id",cid},{"Mod","Registry-unknown (owner unavailable)"}});
                            obj.erase(key);
                            for(const auto* sib:siblingKeys)obj.erase(sib);
                        }
                    }
                }
                for(auto it=obj.begin();it!=obj.end();) {
                    if(it.value().is_array()) {
                        auto& arr=it.value();
                        for(auto ait=arr.begin();ait!=arr.end();) {
                            std::string cid;
                            if(ait->is_string())cid=ait->get<std::string>();
                            else if(ait->is_object()) {
                                for(const auto* key:idKeys) {
                                    if(ait->contains(key)&&(*ait)[key].is_string()){cid=(*ait)[key].get<std::string>();break;}
                                }
                            }
                            if(unknownItem(cid)) {
                                result.Removed.push_back({{"Kind",kind},{"Id",cid},{"Mod","Registry-unknown (owner unavailable)"}});
                                ait=arr.erase(ait);
                            }else ++ait;
                        }
                        ++it;
                    } else if(it.value().is_object()) {
                        std::string cid;
                        for(const auto* key:idKeys) {
                            if(it.value().contains(key)&&it.value()[key].is_string()){cid=it.value()[key].get<std::string>();break;}
                        }
                        if(unknownItem(cid)) {
                            result.Removed.push_back({{"Kind",kind},{"Id",cid},{"Mod","Registry-unknown (owner unavailable)"}});
                            it=obj.erase(it);
                        } else ++it;
                    } else ++it;
                }
            };
            if(character.contains("Food") && character["Food"].is_object())
                cleanConsumableContainer(character["Food"],"FoodBuff",{"FoodBuffPersistenceId","FoodPersistenceId","ItemData"},{"FoodBuffTimeRemaining","FoodBuffItemTags"});
            if(character.contains("Potions") && character["Potions"].is_object())
                cleanConsumableContainer(character["Potions"],"PotionBuff",{"PotionPersistenceID","CooldownPotionPersistenceID","CooldownPotionID","ItemData"},{"PotionTimeRemaining","PotionCooldownTimeRemaining"});
        }
        // Clean utility spell cooldowns referencing removed spells.
        if(registry->CanClean(RegistryEnrollment::IdentityKind::UtilitySpell) && character.contains("UtilityMagic") && character["UtilityMagic"].is_object()) {
            auto& um=character["UtilityMagic"];
            if(um.contains("Cooldowns") && um["Cooldowns"].is_array()) {
                auto& cooldowns=um["Cooldowns"];
                for(auto it=cooldowns.begin();it!=cooldowns.end();) {
                    std::string sid;
                    if(it->is_object()&&it->contains("Spell")&&(*it)["Spell"].is_string())sid=(*it)["Spell"].get<std::string>();
                    else if(it->is_string())sid=it->get<std::string>();
                    if(!sid.empty()&&!registry->Spells.contains(sid)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::UtilitySpell,sid)) {
                        result.Removed.push_back({{"Kind","SpellCooldown"},{"Id",sid},{"Mod","Registry-unknown (owner unavailable)"}});
                        it=cooldowns.erase(it);
                    }else ++it;
                }
            }
        }
    }
    if(game.contains("QuestProgress")) {
        auto& progress=game.at("QuestProgress");
        if(!progress.is_object() || !progress.contains("Quests") || !progress.at("Quests").is_array() || progress.at("Quests").size()>4096)
            throw std::runtime_error("Unsupported quest save layout");
        std::set<std::string> ids,removed,locations,completedIds,completedLocations,unfamiliarIds;
        bool unfamiliarIdentity=false,unfamiliarLocations=false;
        auto retained=Json::array();
            for(const auto& row:progress.at("Quests")) {
            if(!row.is_object() || !row.contains("QuestId") || !row.at("QuestId").is_string()) {
                if(unresolvedOnly){retainUnknown("QuestProgress");unfamiliarIdentity=true;unfamiliarLocations=true;}
                retained.push_back(row);continue;
            }
            const auto id=row.at("QuestId").get<std::string>();
            if(unresolvedOnly&&row.contains("QuestState")&&!row["QuestState"].is_number_integer()){
                retainUnknown("QuestProgress");unfamiliarIds.insert(id);unfamiliarLocations=true;retained.push_back(row);continue;
            }
            if(selected.empty()&&registry&&CompletedQuest(row,*registry)){
                completedIds.insert(id);retained.push_back(row);
                if(row.contains("QuestInts")&&row["QuestInts"].is_array())for(const auto& value:row["QuestInts"]){
                    if(!value.is_object()||!value.value("QuestVariableName",Json{}).is_string())continue;
                    const auto name=value["QuestVariableName"].get<std::string>();
                    if(name.starts_with("RuneSchema.Location:")&&value.value("QuestVariableValue",Json{})==DragonWilds::Quests::OwnershipVersion)completedLocations.insert(name.substr(20));
                }
                continue;
            }
            const bool duplicate=!ids.insert(id).second;
            const bool registryOrphan=registry&&IsOrphanQuest(id,*registry);
            // Startup has not prepared the live quest registry yet. Preserve
            // ownership/progress verbatim; native character hydration performs
            // verified owner handoff later, not this item/recipe-only pass.
            if(registry&&!registry->CanClean(RegistryEnrollment::IdentityKind::Quest)&&selected.empty()){
                retained.push_back(row);continue;
            }
            if(duplicate && !registryOrphan) {
                retained.push_back(row);continue;
            }
            // A complete registry miss establishes orphanhood independently
            // of obsolete/broken ownership markers left by an uninstalled mod.
            if(unresolvedOnly&&!registryOrphan&&selected.empty()){retained.push_back(row);continue;}
            std::string owner;
            if(registryOrphan){try{owner=DragonWilds::Quests::OwnedBy(row);}catch(...){}}
            else owner=DragonWilds::Quests::OwnedBy(row);
            if(!owner.empty())++result.Owners[owner];
            if(!registryOrphan && (owner.empty() || !selected.contains(owner))){retained.push_back(row);continue;}
            // An identity absent from the complete native registry cannot be
            // resumed, so stale phase markers must not preserve it. The
            // pending-exchange guard applies only to explicit owner removal.
            if(!registryOrphan && !removePendingOwned)CheckPending(row);
            removed.insert(id);
            result.Removed.push_back({{"Kind","Quest/dialogue"},{"Id",id},{"Mod",owner.empty()?"Registry-unknown (owner unavailable)":owner},{"Record",row}});
            if(row.contains("QuestInts")&&row.at("QuestInts").is_array())for(const auto& variable:row.at("QuestInts")) {
                if(!variable.is_object()||!variable.value("QuestVariableName",Json{}).is_string())continue;
                const auto name=variable.value("QuestVariableName",std::string{});
                if(name.starts_with("RuneSchema.Location:") && variable.value("QuestVariableValue",Json{})==DragonWilds::Quests::OwnershipVersion)
                    locations.insert(name.substr(20));
            }
        }
        progress["Quests"]=std::move(retained);
        for(const auto* trackedKey:{"QuestTracked","QuestTrackedMain","QuestTrackedTask"}) {
            if(!progress.contains(trackedKey))continue;
            if(!progress.at(trackedKey).is_string()) {if(!unresolvedOnly)throw std::runtime_error("Unsupported tracked quest identity");}
            else {
                const auto tracked=progress.at(trackedKey).get<std::string>();
                const bool unresolvedTracked=registry&&!unfamiliarIdentity&&IsOrphanQuest(tracked,*registry);
                if(!completedIds.contains(tracked)&&!unfamiliarIds.contains(tracked)&&(removed.contains(tracked) || unresolvedTracked)) {
                    if(unresolvedTracked && !removed.contains(tracked))
                        result.Removed.push_back({{"Kind","Quest tracked"},{"Id",tracked},{"Mod","Registry-unknown (owner unavailable)"}});
                    progress[trackedKey]="";
                }
            }
        }
        for(const auto& location:completedLocations)locations.erase(location);
        if(!unfamiliarLocations && progress.contains("QuestLocations") && !locations.empty() && (!unresolvedOnly||progress.at("QuestLocations").is_array())) {
            if(!progress.at("QuestLocations").is_array())throw std::runtime_error("Unsupported quest location save layout");
            auto kept=Json::array();
            for(const auto& row:progress.at("QuestLocations")) {
                if(!row.is_object() || !row.contains("QuestLocationId") || !row.at("QuestLocationId").is_string()){if(unresolvedOnly){kept.push_back(row);continue;}throw std::runtime_error("Unsupported quest location record");}
                const auto id=row.at("QuestLocationId").get<std::string>();
                if(locations.contains(id))result.Removed.push_back({{"Kind","Quest location"},{"Id",id},{"Record",row}});
                else kept.push_back(row);
            }
            progress["QuestLocations"]=std::move(kept);
        }
    }
    if(game.contains("Journal")) {
        auto payload=unresolvedOnly?game.at("Journal"):
            JournalPayload(game.at("Journal"));
        if(!payload.is_object())
            throw std::runtime_error("Unsupported journal save layout");
        if(registry && registry->CanClean(RegistryEnrollment::IdentityKind::Journal)) {
            for(const auto* field:{"UnlockedEntries","UnreadEntries"}) {
                if(!payload.contains(field))continue;
                auto& entries=payload.at(field);
                if(!entries.is_array() || entries.size()>65535)
                    throw std::runtime_error("Invalid journal saved entry list");
                for(auto it=entries.begin();it!=entries.end();) {
                    if(!it->is_string()){if(unresolvedOnly){retainUnknown(field);++it;continue;}throw std::runtime_error("Invalid journal saved entry identity");}
                    const auto id=it->get<std::string>();
                    if(!unresolvedOnly)DragonWilds::JournalSave::ValidateId(id);
                    if(!registry->Journals.contains(id)&&!RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Journal,id)) {
                        result.Removed.push_back({{"Kind",field},{"Id",id},{"Mod","Registry-unknown (owner unavailable)"}});
                        it=entries.erase(it);
                    } else ++it;
                }
            }
        }
        game["Journal"]=std::move(payload);
    }
    return result;
}

// Kept records (RSSaves). Items PlanAvailable removes because their ItemData is not registered are
// kept whole with the character; they come back once the item is registered again. Equipped
// entries that only point at a bag slot are not kept: the item itself is.
// A kept entry: {"Section":"Inventory"|"PersonalInventory"|"Loadout","Slot":"12","Record":{...}}.
inline Json KeptItemsFrom(const std::vector<Json>& removed){
    std::map<std::string,std::vector<std::string>> invToLoadoutSlots;
    for(const auto& row:removed){
        if(row.value("Kind",std::string{})!="Loadout"||!row.contains("Record"))continue;
        const auto& record=row.at("Record");
        if(!SavedLoadout::InventoryReference(record))continue;
        const auto& idx=record.at("PlayerInventoryItemIndex");
        if(!idx.is_number_integer()||idx.get<std::int64_t>()<0)continue;
        const auto loadoutSlot=row.value("Slot",std::string{});
        if(loadoutSlot.empty())continue;
        auto& slots=invToLoadoutSlots[std::to_string(idx.get<std::int64_t>())];
        if(std::find(slots.begin(),slots.end(),loadoutSlot)==slots.end())slots.push_back(loadoutSlot);
    }
    Json kept=Json::array();
    for(const auto& row:removed){
        const auto kind=row.value("Kind",std::string{});
        if((kind!="Inventory"&&kind!="PersonalInventory"&&kind!="Loadout")||!row.contains("Record"))continue;
        const auto& record=row.at("Record");
        if(!record.is_object()||!record.contains("ItemData")||!record.at("ItemData").is_string()||SavedLoadout::InventoryReference(record))continue;
        const auto slot=row.value("Slot",std::string{});
        Json entry={{"Section",kind},{"Slot",slot},{"Record",record}};
        if(kind=="Inventory"){
            if(const auto found=invToLoadoutSlots.find(slot);found!=invToLoadoutSlots.end()&&!found->second.empty())
                entry["LoadoutSlots"]=found->second;
        }
        kept.push_back(std::move(entry));
    }
    return kept;
}
inline bool CanRestoreId(RestoreAttempts::Load* attempts,const char* prefix,const std::string& id,bool registered,
                         std::optional<RegistryEnrollment::IdentityKind> kind={}){
    const auto pending=[&]{return kind&&RegistryEnrollment::IsPending(*kind,id);};
    return attempts?attempts->Available(prefix+id,registered,pending):registered||pending();
}

struct KeptItemsRestore{Json Save;Json Remaining=Json::array();Json Restored=Json::array();};
// Puts kept items back when their ItemData is registered: into their own slot when it is free, else
// (bag items, or equipment whose slot is taken) into a free bag slot at or below MaxSlotIndex, which
// the character already had. Without room an item stays kept. A GUID already in the save retires
// its record. Nothing changes while the item registry is not certified.
inline KeptItemsRestore RestoreKeptItems(const Json& source,const Json& kept,const RegistrySnapshot& registry,RestoreAttempts::Load* attempts=nullptr){
    KeptItemsRestore result{source};
    if(!kept.is_array())return result;
    if(!registry.CanClean(RegistryEnrollment::IdentityKind::Item)||!result.Save.contains("GameProgress")||!result.Save["GameProgress"].is_object()){
        result.Remaining=kept;return result;
    }
    auto& game=result.Save["GameProgress"];
    std::set<std::string> guids;
    for(const auto* section:{"Inventory","PersonalInventory","Loadout"})if(game.contains(section)&&game[section].is_object())
        for(const auto& [slot,item]:game[section].items())if(item.is_object()&&item.contains("GUID")&&item["GUID"].is_string())guids.insert(item["GUID"].get<std::string>());
    const auto slotNumber=[](const std::string& key)->std::optional<int>{
        if(key.empty()||key.size()>6||!std::all_of(key.begin(),key.end(),[](unsigned char c){return std::isdigit(c);}))return std::nullopt;
        return std::stoi(key);
    };
    const auto place=[&](const char* section,const std::string& preferred,bool gapsOnly)->std::optional<std::string>{
        if(!game.contains(section)||!game[section].is_object())return std::nullopt;
        auto& entries=game[section];
        const int maximum=entries.contains("MaxSlotIndex")&&entries["MaxSlotIndex"].is_number_integer()?entries["MaxSlotIndex"].get<int>():-1;
        if(!gapsOnly&&slotNumber(preferred)&&!entries.contains(preferred))return preferred;
        for(int slot=0;slot<=maximum;++slot)if(!entries.contains(std::to_string(slot)))return std::to_string(slot);
        return std::nullopt;
    };
    for(const auto& entry:kept){
        if(!entry.is_object()||!entry.contains("Record")||!entry["Record"].is_object())continue;
        const auto& record=entry["Record"];
        const auto id=record.value("ItemData",std::string{});
        const auto section=entry.value("Section",std::string{});
        if(id.empty()||(section!="Inventory"&&section!="PersonalInventory"&&section!="Loadout"))continue;
        if(!CanRestoreId(attempts,"Item:",id,registry.Items.contains(id),RegistryEnrollment::IdentityKind::Item)){result.Remaining.push_back(entry);continue;}
        const auto guid=record.contains("GUID")&&record["GUID"].is_string()?record["GUID"].get<std::string>():std::string{};
        if(!guid.empty()&&guids.contains(guid)){result.Restored.push_back({{"Section",section},{"Id",id},{"Slot",nullptr},{"Retired","GUID already in the save"}});continue;}
        const auto preferred=entry.value("Slot",std::string{});
        const auto validLoadoutSlot=[&](const std::string& key)->std::optional<int>{
            const auto num=slotNumber(key);
            if(!num||*num<0||*num>64)return std::nullopt;
            return num;
        };
        std::optional<std::string> slot;std::string target=section;
        if(section=="Loadout"){
            if(const auto num=validLoadoutSlot(preferred)){
                if(!game.contains("Loadout"))game["Loadout"]=Json{{"MaxSlotIndex",std::max(11,*num)}};
                if(game["Loadout"].is_object()&&!game["Loadout"].contains(preferred))slot=preferred;
            }
            if(!slot){
                if(auto bag=place("Inventory",{},true)){target="Inventory";slot=bag;}
                else {target="PersonalInventory";slot=place("PersonalInventory",{},true);}
            }
        } else slot=place(section.c_str(),preferred,false);
        if(!slot){result.Remaining.push_back(entry);continue;}
        auto& entries=game[target];
        entries[*slot]=record;
        const auto number=*slotNumber(*slot);
        if(!entries.contains("MaxSlotIndex")||!entries["MaxSlotIndex"].is_number_integer()||entries["MaxSlotIndex"].get<int>()<number)entries["MaxSlotIndex"]=number;
        if(!guid.empty())guids.insert(guid);
        Json restoredRow={{"Section",target},{"Id",id},{"Slot",*slot}};
        if(target=="Inventory"&&entry.contains("LoadoutSlots")&&entry["LoadoutSlots"].is_array()){
            Json reequipped=Json::array();
            for(const auto& ls:entry["LoadoutSlots"]){
                if(!ls.is_string())continue;
                const auto lsKey=ls.get<std::string>();
                const auto lsNum=validLoadoutSlot(lsKey);
                if(!lsNum)continue;
                if(!game.contains("Loadout"))game["Loadout"]=Json{{"MaxSlotIndex",std::max(11,*lsNum)}};
                if(!game["Loadout"].is_object()||game["Loadout"].contains(lsKey))continue;
                game["Loadout"][lsKey]=Json{{"PlayerInventoryItemIndex",number}};
                if(!game["Loadout"].contains("MaxSlotIndex")||!game["Loadout"]["MaxSlotIndex"].is_number_integer()||game["Loadout"]["MaxSlotIndex"].get<int>()<*lsNum)
                    game["Loadout"]["MaxSlotIndex"]=*lsNum;
                reequipped.push_back(lsKey);
            }
            if(!reequipped.empty())restoredRow["ReequippedSlots"]=std::move(reequipped);
        }
        result.Restored.push_back(std::move(restoredRow));
        if(game.contains("Progress")&&game["Progress"].is_object()){SaveUnlockAnnotations::EnsureInventoryItemsAnnotated(result.Save,false);}
    }
    return result;
}

// Kept progress records (RSSaves rssaves.kept-progress): secures recipes, building unlocks,
// journals, utility spells (including SelectedSpells wheel slots), item pickup milestones,
// and quests/quest locations when mods are removed, and restores them once registered again.
inline Json UnregisteredBuildingUnlocksFrom(const Json& source,const RegistrySnapshot& registry){
    Json out=Json::object();
    if(!registry.BuildingsComplete||!source.is_object()||!source.contains("GameProgress")||!source["GameProgress"].is_object())return out;
    const auto& game=source["GameProgress"];
    if(!game.contains("Progress")||!game["Progress"].is_object())return out;
    const auto& progress=game["Progress"];
    for(const auto* field:{"BuildingsUnlocked","BuildingPiecesNew","BuildingsFavourited"}){
        if(!progress.contains(field)||!progress[field].is_array())continue;
        Json list=Json::array();
        std::set<std::string> seen;
        for(const auto& entry:progress[field]){
            if(!entry.is_string())continue;
            const auto id=entry.get<std::string>();
            if(id.empty()||registry.Buildings.contains(id)||!seen.insert(id).second)continue;
            list.push_back(id);
        }
        if(!list.empty())out[field]=std::move(list);
    }
    return out;
}

inline Json KeptProgressFrom(const std::vector<Json>& removed){
    Json out=Json::object();
    const auto addId=[&](const char* key,const std::string& id){
        if(id.empty())return;
        if(!out.contains(key))out[key]=Json::array();
        auto& arr=out[key];
        for(const auto& cur:arr)if(cur.is_string()&&cur.get<std::string>()==id)return;
        arr.push_back(id);
    };
    for(const auto& row:removed){
        if(!row.is_object())continue;
        const auto kind=row.value("Kind",std::string{});
        const auto id=row.contains("Id")&&row["Id"].is_string()?row["Id"].get<std::string>():std::string{};
        if(kind=="RecipesUnlocked"||kind=="RecipesNew"||kind=="BuildingsUnlocked"||kind=="BuildingPiecesNew"||kind=="BuildingsFavourited"
            ||kind=="ItemsPickedUp"||kind=="MilestoneMaterialsPickedUp"||kind=="SpellsUnlocked"||kind=="SpellsNew"
            ||kind=="PrayersUnlocked"||kind=="EquippedPrayer"||kind=="SelectedPrayers"||kind=="AlignedGod"
            ||kind=="MountsUnlockedList"||kind=="MountEquipped"){
            addId(kind.c_str(),id);
        }else if(kind=="UnlockedEntries"){
            addId("JournalUnlocked",id);
        }else if(kind=="UnreadEntries"){
            addId("JournalUnread",id);
        }else if(kind=="SelectedSpells"){
            if(id.empty())continue;
            const auto slotStr=row.value("Slot",std::string{});
            int slotIndex=-1;
            try{if(!slotStr.empty())slotIndex=std::stoi(slotStr);}catch(...){slotIndex=-1;}
            if(slotIndex<0)continue;
            if(!out.contains("SelectedSpells"))out["SelectedSpells"]=Json::array();
            bool dup=false;
            for(const auto& cur:out["SelectedSpells"])
                if(cur.is_object()&&cur.value("Slot",-1)==slotIndex&&cur.value("Id",std::string{})==id){dup=true;break;}
            if(!dup)out["SelectedSpells"].push_back({{"Slot",slotIndex},{"Id",id}});
        }else if(kind=="Quest/dialogue"&&row.contains("Record")&&row["Record"].is_object()){
            if(id.empty())continue;
            if(!out.contains("Quests"))out["Quests"]=Json::array();
            bool dup=false;
            for(const auto& cur:out["Quests"])
                if(cur.is_object()&&cur.value("QuestId",std::string{})==id){dup=true;break;}
            if(!dup)out["Quests"].push_back(row["Record"]);
        }else if(kind=="Quest tracked"){
            addId("QuestTracked",id);
        }else if(kind=="Quest location"&&row.contains("Record")&&row["Record"].is_object()){
            if(id.empty())continue;
            if(!out.contains("QuestLocations"))out["QuestLocations"]=Json::array();
            bool dup=false;
            for(const auto& cur:out["QuestLocations"])
                if(cur.is_object()&&cur.value("QuestLocationId",std::string{})==id){dup=true;break;}
            if(!dup)out["QuestLocations"].push_back(row["Record"]);
        }
    }
    return out;
}

inline Json MergeKeptProgress(Json base,const Json& additions){
    if(!base.is_object())base=Json::object();
    if(!additions.is_object())return base;
    for(const auto* key:{"RecipesUnlocked","RecipesNew","BuildingsUnlocked","BuildingPiecesNew","BuildingsFavourited",
        "ItemsPickedUp","MilestoneMaterialsPickedUp","SpellsUnlocked","SpellsNew","PrayersUnlocked","EquippedPrayer","SelectedPrayers","AlignedGod",
        "JournalUnlocked","JournalUnread","QuestTracked",
        "MountsUnlockedList","MountEquipped"}){
        if(!additions.contains(key)||!additions[key].is_array())continue;
        if(!base.contains(key)||!base[key].is_array())base[key]=Json::array();
        std::set<std::string> seen;
        for(const auto& cur:base[key])if(cur.is_string())seen.insert(cur.get<std::string>());
        for(const auto& val:additions[key]){
            if(!val.is_string())continue;
            const auto s=val.get<std::string>();
            if(!s.empty()&&seen.insert(s).second)base[key].push_back(s);
        }
    }
    if(additions.contains("SelectedSpells")&&additions["SelectedSpells"].is_array()){
        if(!base.contains("SelectedSpells")||!base["SelectedSpells"].is_array())base["SelectedSpells"]=Json::array();
        for(const auto& entry:additions["SelectedSpells"]){
            if(!entry.is_object()||!entry.contains("Slot")||!entry["Slot"].is_number_integer()
                ||!entry.contains("Id")||!entry["Id"].is_string())continue;
            const int slot=entry["Slot"].get<int>();
            const auto id=entry["Id"].get<std::string>();
            if(slot<0||id.empty())continue;
            bool dup=false;
            for(const auto& cur:base["SelectedSpells"])
                if(cur.is_object()&&cur.value("Slot",-1)==slot&&cur.value("Id",std::string{})==id){dup=true;break;}
            if(!dup)base["SelectedSpells"].push_back({{"Slot",slot},{"Id",id}});
        }
    }
    if(additions.contains("Quests")&&additions["Quests"].is_array()){
        if(!base.contains("Quests")||!base["Quests"].is_array())base["Quests"]=Json::array();
        for(const auto& row:additions["Quests"]){
            if(!row.is_object()||!row.contains("QuestId")||!row["QuestId"].is_string())continue;
            const auto id=row["QuestId"].get<std::string>();
            if(id.empty())continue;
            bool found=false;
            for(auto& cur:base["Quests"]){
                if(cur.is_object()&&cur.value("QuestId",std::string{})==id){cur=row;found=true;break;}
            }
            if(!found)base["Quests"].push_back(row);
        }
    }
    if(additions.contains("QuestLocations")&&additions["QuestLocations"].is_array()){
        if(!base.contains("QuestLocations")||!base["QuestLocations"].is_array())base["QuestLocations"]=Json::array();
        for(const auto& row:additions["QuestLocations"]){
            if(!row.is_object()||!row.contains("QuestLocationId")||!row["QuestLocationId"].is_string())continue;
            const auto id=row["QuestLocationId"].get<std::string>();
            if(id.empty())continue;
            bool found=false;
            for(auto& cur:base["QuestLocations"]){
                if(cur.is_object()&&cur.value("QuestLocationId",std::string{})==id){cur=row;found=true;break;}
            }
            if(!found)base["QuestLocations"].push_back(row);
        }
    }
    for(auto it=base.begin();it!=base.end();){
        if(!it.value().is_array()||it.value().empty())it=base.erase(it);
        else ++it;
    }
    return base;
}

struct KeptProgressRestore{Json Save;Json Remaining=Json::object();Json Restored=Json::array();};
inline KeptProgressRestore RestoreKeptProgress(const Json& source,const Json& keptProgress,const RegistrySnapshot& registry,RestoreAttempts::Load* attempts=nullptr){
    KeptProgressRestore result{source};
    if(!keptProgress.is_object()||keptProgress.empty())return result;
    if(!result.Save.contains("GameProgress")||!result.Save["GameProgress"].is_object()){
        result.Remaining=keptProgress;return result;
    }
    auto& game=result.Save["GameProgress"];

    auto restoreIdArray=[&](const char* keptKey,const char* section,const char* targetKey,
        bool canRestore,const std::function<bool(const std::string&)>& isLive){
        if(!keptProgress.contains(keptKey)||!keptProgress[keptKey].is_array())return;
        if(!canRestore){
            if(!keptProgress[keptKey].empty())result.Remaining[keptKey]=keptProgress[keptKey];
            return;
        }
        if(!game.contains(section)||!game[section].is_object())game[section]=Json::object();
        if(!game[section].contains(targetKey)||!game[section][targetKey].is_array())
            game[section][targetKey]=Json::array();
        auto& target=game[section][targetKey];
        std::set<std::string> present;
        for(const auto& v:target)if(v.is_string())present.insert(v.get<std::string>());
        Json rem=Json::array();
        for(const auto& v:keptProgress[keptKey]){
            if(!v.is_string())continue;
            const auto id=v.get<std::string>();
            if(id.empty())continue;
            if(!isLive(id)){rem.push_back(id);continue;}
            if(present.contains(id)){
                result.Restored.push_back({{"Section",keptKey},{"Id",id},{"Retired","already present"}});
            }else{
                target.push_back(id);
                present.insert(id);
                result.Restored.push_back({{"Section",keptKey},{"Id",id}});
            }
        }
        if(!rem.empty())result.Remaining[keptKey]=std::move(rem);
    };

    const auto liveRecipe=[&](const std::string& id){return CanRestoreId(attempts,"Recipe:",id,registry.Recipes.contains(id),RegistryEnrollment::IdentityKind::Recipe);};
    const auto liveItem=[&](const std::string& id){return CanRestoreId(attempts,"Item:",id,registry.Items.contains(id),RegistryEnrollment::IdentityKind::Item);};
    const auto liveSpell=[&](const std::string& id){return CanRestoreId(attempts,"Spell:",id,registry.Spells.contains(id),RegistryEnrollment::IdentityKind::UtilitySpell);};
    const auto livePrayer=[&](const std::string& id){return CanRestoreId(attempts,"Prayer:",id,registry.Prayers.contains(id),RegistryEnrollment::IdentityKind::Prayer);};
    const auto liveGod=[&](const std::string& id){return CanRestoreId(attempts,"God:",id,registry.Gods.contains(id),RegistryEnrollment::IdentityKind::God);};
    const auto liveJournal=[&](const std::string& id){return CanRestoreId(attempts,"Journal:",id,registry.Journals.contains(id),RegistryEnrollment::IdentityKind::Journal);};
    const auto liveBuilding=[&](const std::string& id){return CanRestoreId(attempts,"Building:",id,registry.Buildings.contains(id));};
    const auto liveQuest=[&](const std::string& id){return CanRestoreId(attempts,"Quest:",id,registry.Quests.contains(id),RegistryEnrollment::IdentityKind::Quest);};

    restoreIdArray("RecipesUnlocked","Progress","RecipesUnlocked",registry.CanClean(RegistryEnrollment::IdentityKind::Recipe),liveRecipe);
    restoreIdArray("RecipesNew","Progress","RecipesNew",registry.CanClean(RegistryEnrollment::IdentityKind::Recipe),liveRecipe);
    restoreIdArray("ItemsPickedUp","Progress","ItemsPickedUp",registry.CanClean(RegistryEnrollment::IdentityKind::Item),liveItem);
    restoreIdArray("MilestoneMaterialsPickedUp","Progress","MilestoneMaterialsPickedUp",registry.CanClean(RegistryEnrollment::IdentityKind::Item),liveItem);
    restoreIdArray("SpellsUnlocked","Progress","SpellsUnlocked",registry.CanClean(RegistryEnrollment::IdentityKind::UtilitySpell),liveSpell);
    restoreIdArray("PrayersUnlocked","Progress","PrayersUnlocked",registry.CanClean(RegistryEnrollment::IdentityKind::Prayer),livePrayer);
    const bool canRestorePrayerSection=registry.CanClean(RegistryEnrollment::IdentityKind::Prayer)&&game.contains("Prayer")&&game["Prayer"].is_object();
    restoreIdArray("SelectedPrayers","Prayer","SelectedPrayers",canRestorePrayerSection,livePrayer);
    // Recover historical badge IDs without replacing unfamiliar save layouts or granting spells.
    const bool canRestoreBadges=!game.contains("Progress")||(game["Progress"].is_object()
        &&(!game["Progress"].contains("SpellsNew")||game["Progress"]["SpellsNew"].is_array()));
    restoreIdArray("SpellsNew","Progress","SpellsNew",canRestoreBadges,[&](const std::string& id){return DragonWilds::IsCanonicalPersistenceId(id)||liveSpell(id);});
    restoreIdArray("JournalUnlocked","Journal","UnlockedEntries",registry.CanClean(RegistryEnrollment::IdentityKind::Journal),liveJournal);
    restoreIdArray("JournalUnread","Journal","UnreadEntries",registry.CanClean(RegistryEnrollment::IdentityKind::Journal),liveJournal);
    restoreIdArray("BuildingsUnlocked","Progress","BuildingsUnlocked",registry.BuildingsComplete,liveBuilding);
    restoreIdArray("BuildingPiecesNew","Progress","BuildingPiecesNew",registry.BuildingsComplete,liveBuilding);
    restoreIdArray("BuildingsFavourited","Progress","BuildingsFavourited",registry.BuildingsComplete,liveBuilding);

    if(keptProgress.contains("SelectedSpells")&&keptProgress["SelectedSpells"].is_array()){
        if(!registry.CanClean(RegistryEnrollment::IdentityKind::UtilitySpell)){
            if(!keptProgress["SelectedSpells"].empty())result.Remaining["SelectedSpells"]=keptProgress["SelectedSpells"];
        }else if(game.contains("Spellcasting")&&game["Spellcasting"].is_object()
            &&game["Spellcasting"].contains("SelectedSpells")&&game["Spellcasting"]["SelectedSpells"].is_array()){
            auto& slots=game["Spellcasting"]["SelectedSpells"];
            std::set<std::string> alreadyBound;
            for(const auto& s:slots)if(s.is_string()&&!s.get<std::string>().empty())alreadyBound.insert(s.get<std::string>());
            Json rem=Json::array();
            for(const auto& entry:keptProgress["SelectedSpells"]){
                if(!entry.is_object()||!entry.contains("Slot")||!entry["Slot"].is_number_integer()
                    ||!entry.contains("Id")||!entry["Id"].is_string())continue;
                const int idx=entry["Slot"].get<int>();
                const auto id=entry["Id"].get<std::string>();
                if(idx<0||id.empty())continue;
                if(!liveSpell(id)){rem.push_back(entry);continue;}
                if(alreadyBound.contains(id)){
                    result.Restored.push_back({{"Section","SelectedSpells"},{"Id",id},{"Retired","already bound"}});
                    continue;
                }
                if(static_cast<std::size_t>(idx)<slots.size()&&slots[static_cast<std::size_t>(idx)].is_string()
                    &&slots[static_cast<std::size_t>(idx)].get<std::string>().empty()){
                    slots[static_cast<std::size_t>(idx)]=id;
                    alreadyBound.insert(id);
                    result.Restored.push_back({{"Section","SelectedSpells"},{"Id",id},{"Slot",std::to_string(idx)}});
                }else{
                    result.Restored.push_back({{"Section","SelectedSpells"},{"Id",id},{"Retired","slot occupied"}});
                }
            }
            if(!rem.empty())result.Remaining["SelectedSpells"]=std::move(rem);
        }else if(!keptProgress["SelectedSpells"].empty()){
            result.Remaining["SelectedSpells"]=keptProgress["SelectedSpells"];
        }
    }

    std::set<std::string> stillKeptLocations;
    if(keptProgress.contains("Quests")&&keptProgress["Quests"].is_array()){
        if(!registry.CanClean(RegistryEnrollment::IdentityKind::Quest)){
            if(!keptProgress["Quests"].empty())result.Remaining["Quests"]=keptProgress["Quests"];
        }else{
            if(!game.contains("QuestProgress")||!game["QuestProgress"].is_object())game["QuestProgress"]=Json::object();
            if(!game["QuestProgress"].contains("Quests")||!game["QuestProgress"]["Quests"].is_array())
                game["QuestProgress"]["Quests"]=Json::array();
            auto& target=game["QuestProgress"]["Quests"];
            std::set<std::string> present;
            for(const auto& row:target)if(row.is_object()&&row.contains("QuestId")&&row["QuestId"].is_string())
                present.insert(row["QuestId"].get<std::string>());
            Json rem=Json::array();
            for(const auto& row:keptProgress["Quests"]){
                if(!row.is_object()||!row.contains("QuestId")||!row["QuestId"].is_string())continue;
                const auto id=row["QuestId"].get<std::string>();
                if(id.empty())continue;
                if(!liveQuest(id)){
                    rem.push_back(row);
                    if(row.contains("QuestInts")&&row["QuestInts"].is_array())for(const auto& v:row["QuestInts"]){
                        if(!v.is_object()||!v.value("QuestVariableName",Json{}).is_string())continue;
                        const auto name=v["QuestVariableName"].get<std::string>();
                        if(name.starts_with("RuneSchema.Location:"))stillKeptLocations.insert(name.substr(20));
                    }
                    continue;
                }
                if(present.contains(id)){
                    result.Restored.push_back({{"Section","Quests"},{"Id",id},{"Retired","already present"}});
                }else{
                    target.push_back(row);
                    present.insert(id);
                    result.Restored.push_back({{"Section","Quests"},{"Id",id}});
                }
            }
            if(!rem.empty())result.Remaining["Quests"]=std::move(rem);
        }
    }
    if(keptProgress.contains("QuestLocations")&&keptProgress["QuestLocations"].is_array()){
        if(!registry.CanClean(RegistryEnrollment::IdentityKind::Quest)){
            if(!keptProgress["QuestLocations"].empty())result.Remaining["QuestLocations"]=keptProgress["QuestLocations"];
        }else{
            if(!game.contains("QuestProgress")||!game["QuestProgress"].is_object())game["QuestProgress"]=Json::object();
            if(!game["QuestProgress"].contains("QuestLocations")||!game["QuestProgress"]["QuestLocations"].is_array())
                game["QuestProgress"]["QuestLocations"]=Json::array();
            auto& target=game["QuestProgress"]["QuestLocations"];
            std::set<std::string> present;
            for(const auto& row:target)if(row.is_object()&&row.contains("QuestLocationId")&&row["QuestLocationId"].is_string())
                present.insert(row["QuestLocationId"].get<std::string>());
            Json rem=Json::array();
            for(const auto& row:keptProgress["QuestLocations"]){
                if(!row.is_object()||!row.contains("QuestLocationId")||!row["QuestLocationId"].is_string())continue;
                const auto id=row["QuestLocationId"].get<std::string>();
                if(id.empty())continue;
                if(stillKeptLocations.contains(id)){rem.push_back(row);continue;}
                if(present.contains(id)){
                    result.Restored.push_back({{"Section","QuestLocations"},{"Id",id},{"Retired","already present"}});
                }else{
                    target.push_back(row);
                    present.insert(id);
                    result.Restored.push_back({{"Section","QuestLocations"},{"Id",id}});
                }
            }
            if(!rem.empty())result.Remaining["QuestLocations"]=std::move(rem);
        }
    }
    if(keptProgress.contains("QuestTracked")&&keptProgress["QuestTracked"].is_array()){
        if(!registry.CanClean(RegistryEnrollment::IdentityKind::Quest)){
            if(!keptProgress["QuestTracked"].empty())result.Remaining["QuestTracked"]=keptProgress["QuestTracked"];
        }else{
            if(!game.contains("QuestProgress")||!game["QuestProgress"].is_object())game["QuestProgress"]=Json::object();
            Json rem=Json::array();
            for(const auto& v:keptProgress["QuestTracked"]){
                if(!v.is_string())continue;
                const auto id=v.get<std::string>();
                if(id.empty())continue;
                if(!liveQuest(id)){rem.push_back(id);continue;}
                const auto cur=game["QuestProgress"].value("QuestTracked",std::string{});
                if(cur.empty()){
                    game["QuestProgress"]["QuestTracked"]=id;
                    result.Restored.push_back({{"Section","QuestTracked"},{"Id",id}});
                }else{
                    result.Restored.push_back({{"Section","QuestTracked"},{"Id",id},{"Retired","another quest tracked"}});
                }
            }
            if(!rem.empty())result.Remaining["QuestTracked"]=std::move(rem);
        }
    }
    const bool canRestoreMounts=registry.MountsComplete&&registry.Mounts.size()>=5;
    if(keptProgress.contains("MountsUnlockedList")&&keptProgress["MountsUnlockedList"].is_array()){
        if(!canRestoreMounts){
            if(!keptProgress["MountsUnlockedList"].empty())result.Remaining["MountsUnlockedList"]=keptProgress["MountsUnlockedList"];
        }else{
            if(!game.contains("Character")||!game["Character"].is_object())game["Character"]=Json::object();
            if(!game["Character"].contains("Mount")||!game["Character"]["Mount"].is_object())game["Character"]["Mount"]=Json::object();
            auto& mount=game["Character"]["Mount"];
            if(!mount.contains("MountsUnlockedList")||!mount["MountsUnlockedList"].is_array())mount["MountsUnlockedList"]=Json::array();
            auto& target=mount["MountsUnlockedList"];
            std::set<std::string> present;
            for(const auto& v:target)if(v.is_string())present.insert(v.get<std::string>());
            Json rem=Json::array();
            for(const auto& v:keptProgress["MountsUnlockedList"]){
                if(!v.is_string())continue;
                const auto id=v.get<std::string>();
                if(id.empty())continue;
                if(!CanRestoreId(attempts,"Mount:",id,registry.Mounts.contains(id))){rem.push_back(id);continue;}
                if(present.contains(id)){
                    result.Restored.push_back({{"Section","MountsUnlockedList"},{"Id",id},{"Retired","already present"}});
                }else{
                    target.push_back(id);
                    present.insert(id);
                    result.Restored.push_back({{"Section","MountsUnlockedList"},{"Id",id}});
                }
            }
            if(!rem.empty())result.Remaining["MountsUnlockedList"]=std::move(rem);
        }
    }
    if(keptProgress.contains("MountEquipped")&&keptProgress["MountEquipped"].is_array()){
        if(!canRestoreMounts){
            if(!keptProgress["MountEquipped"].empty())result.Remaining["MountEquipped"]=keptProgress["MountEquipped"];
        }else{
            if(!game.contains("Character")||!game["Character"].is_object())game["Character"]=Json::object();
            if(!game["Character"].contains("Mount")||!game["Character"]["Mount"].is_object())game["Character"]["Mount"]=Json::object();
            auto& mount=game["Character"]["Mount"];
            Json rem=Json::array();
            for(const auto& v:keptProgress["MountEquipped"]){
                if(!v.is_string())continue;
                const auto id=v.get<std::string>();
                if(id.empty())continue;
                // Older cleanup incorrectly kept the native no-mount sentinel.
                if(id=="None"){result.Restored.push_back({{"Section","MountEquipped"},{"Id",id},{"Retired","no mount equipped"}});continue;}
                if(!CanRestoreId(attempts,"Mount:",id,registry.Mounts.contains(id))){rem.push_back(id);continue;}
                const auto cur=mount.value("MountEquipped",std::string{});
                if(cur.empty()||cur=="None"||cur=="MountDataAsset:DA_Mount_Terrorbird_00_00"){
                    mount["MountEquipped"]=id;
                    result.Restored.push_back({{"Section","MountEquipped"},{"Id",id}});
                }else{
                    result.Restored.push_back({{"Section","MountEquipped"},{"Id",id},{"Retired","another mount equipped"}});
                }
            }
            if(!rem.empty())result.Remaining["MountEquipped"]=std::move(rem);
        }
    }
    if(keptProgress.contains("EquippedPrayer")&&keptProgress["EquippedPrayer"].is_array()){
        if(!canRestorePrayerSection){
            if(!keptProgress["EquippedPrayer"].empty())result.Remaining["EquippedPrayer"]=keptProgress["EquippedPrayer"];
        }else{
            auto& prayer=game["Prayer"];
            Json rem=Json::array();
            for(const auto& v:keptProgress["EquippedPrayer"]){
                if(!v.is_string())continue;
                const auto id=v.get<std::string>();
                if(id.empty())continue;
                if(!livePrayer(id)){rem.push_back(id);continue;}
                const auto cur=prayer.value("EquippedPrayer",std::string{});
                if(cur.empty()){
                    prayer["EquippedPrayer"]=id;
                    result.Restored.push_back({{"Section","EquippedPrayer"},{"Id",id}});
                }else{
                    result.Restored.push_back({{"Section","EquippedPrayer"},{"Id",id},{"Retired","another prayer equipped"}});
                }
            }
            if(!rem.empty())result.Remaining["EquippedPrayer"]=std::move(rem);
        }
    }
    const bool canRestoreGodSection=registry.CanClean(RegistryEnrollment::IdentityKind::God)&&game.contains("Prayer")&&game["Prayer"].is_object();
    if(keptProgress.contains("AlignedGod")&&keptProgress["AlignedGod"].is_array()){
        if(!canRestoreGodSection){
            if(!keptProgress["AlignedGod"].empty())result.Remaining["AlignedGod"]=keptProgress["AlignedGod"];
        }else{
            auto& prayer=game["Prayer"];
            Json rem=Json::array();
            for(const auto& v:keptProgress["AlignedGod"]){
                if(!v.is_string())continue;
                const auto id=v.get<std::string>();
                if(id.empty())continue;
                if(!liveGod(id)){rem.push_back(id);continue;}
                const auto cur=prayer.value("AlignedGod",std::string{});
                if(cur.empty()){
                    prayer["AlignedGod"]=id;
                    result.Restored.push_back({{"Section","AlignedGod"},{"Id",id}});
                }else{
                    result.Restored.push_back({{"Section","AlignedGod"},{"Id",id},{"Retired","another god aligned"}});
                }
            }
            if(!rem.empty())result.Remaining["AlignedGod"]=std::move(rem);
        }
    }
    return result;
}

struct KeptSkillsRestore{Json Save;Json Retired=Json::array();Json Restored=Json::array();};
inline KeptSkillsRestore RestoreKeptSkills(const Json& source,const Json& keptSkills,const RegistrySnapshot& registry,RestoreAttempts::Load* attempts=nullptr){
    KeptSkillsRestore result{source};
    if(!keptSkills.is_object()||keptSkills.empty())return result;
    if(!registry.CanClean(RegistryEnrollment::IdentityKind::Skill)
        ||!result.Save.contains("GameProgress")||!result.Save["GameProgress"].is_object())return result;
    auto& game=result.Save["GameProgress"];
    if(!game.contains("Skills")||!game["Skills"].is_object()
        ||!game["Skills"].contains("Skills")||!game["Skills"]["Skills"].is_array())return result;
    auto& list=game["Skills"]["Skills"];
    for(const auto& [id,xpVal]:keptSkills.items()){
        if(id.empty()||!xpVal.is_number())continue;
        if(!CanRestoreId(attempts,"Skill:",id,registry.Skills.contains(id),RegistryEnrollment::IdentityKind::Skill))continue;
        const auto keptXp=std::max<std::int64_t>(static_cast<std::int64_t>(xpVal.get<double>()),0);
        bool found=false;
        for(auto& row:list){
            if(!row.is_object()||!row.contains("Id")||!row["Id"].is_string()||row["Id"].get<std::string>()!=id)continue;
            found=true;
            const auto curXp=row.contains("Xp")&&row["Xp"].is_number()?static_cast<std::int64_t>(row["Xp"].get<double>()):0;
            if(curXp<keptXp){
                row["Xp"]=keptXp;
                result.Restored.push_back({{"Section","Skills"},{"Id",id},{"Xp",keptXp}});
            }else{
                result.Retired.push_back(id);
                result.Restored.push_back({{"Section","Skills"},{"Id",id},{"Retired","save already carries XP"}});
            }
            break;
        }
        if(!found){
            list.push_back({{"Id",id},{"Xp",keptXp}});
            result.Restored.push_back({{"Section","Skills"},{"Id",id},{"Xp",keptXp}});
        }
    }
    return result;
}

// Automatic cleanup isolates dependent sections; a malformed section cannot roll back a different verified repair.
inline Preview PlanAvailable(const Json& source,const RegistrySnapshot& registry){
    RequireCharacter(source);Preview result{source};const auto& game=source.at("GameProgress");
    const auto run=[&](const std::string& section,const Json& fields,const std::string& leaf={}){
        Json part={{"GameProgress",fields}};
        try{const auto cleaned=Plan(part,{},false,&registry,false,true,true);
            if(leaf.empty()){for(const auto& [key,value]:cleaned.Save["GameProgress"].items())result.Save["GameProgress"][key]=value;}
            else result.Save["GameProgress"][section][leaf]=cleaned.Save["GameProgress"][section][leaf];
            for(const auto& row:cleaned.Removed)result.Removed.push_back(row);
            for(const auto& row:cleaned.Skipped)result.Skipped.push_back(row);
            for(const auto& [owner,count]:cleaned.Owners)result.Owners[owner]+=count;
        }catch(const std::exception& error){result.Skipped.push_back({{"Section",section},{"Reason",error.what()}});}
    };
    Json inventory=Json::object();for(const auto* key:{"Inventory","PersonalInventory","Loadout"})if(game.contains(key)){
        if(game[key].is_object())inventory[key]=game[key];
        else result.Skipped.push_back({{"Section",key},{"Reason","Unsupported section layout; retained"}});
    }
    if(!inventory.empty())run("Inventory / loadout",inventory);
    for(const auto* section:{"Progress","Journal"})if(game.contains(section)){
        if(!game[section].is_object()){result.Skipped.push_back({{"Section",section},{"Reason","Unsupported section layout; retained"}});continue;}
        const auto keys=std::string_view(section)=="Progress"?std::vector<std::string>{"ItemsPickedUp","MilestoneMaterialsPickedUp","RecipesUnlocked","RecipesNew","BuildingsUnlocked","BuildingPiecesNew","BuildingsFavourited","SpellsUnlocked","SpellsNew","PrayersUnlocked"}:std::vector<std::string>{"UnlockedEntries","UnreadEntries"};
        for(const auto& key:keys)if(game[section].contains(key))run(section,{{section,{{key,game[section][key]}}}},key);
    }
    if(game.contains("Spellcasting"))run("Spellcasting",{{"Spellcasting",game["Spellcasting"]}});
    if(game.contains("Prayer"))run("Prayer",{{"Prayer",game["Prayer"]}});
    if(game.contains("Character")){
        if(!game["Character"].is_object())result.Skipped.push_back({{"Section","Character"},{"Reason","Unsupported section layout; retained"}});
        else {
            for(const auto* sub:{"Mount","Sustenance","Hydration","Food","Potions","UtilityMagic"})
                if(game["Character"].contains(sub))run("Character",{{"Character",{{sub,game["Character"][sub]}}}},sub);
        }
    }
    if(game.contains("QuestProgress"))run("QuestProgress",{{"QuestProgress",game["QuestProgress"]}});
    // The game refuses a whole character when a saved skill Id has no registered SkillData (for example a removed
    // skill mod). Drop only those entries, and only from a certified skill registry; the row keeps the XP for the log.
    if(game.contains("Skills")){
        const auto& section=game["Skills"];
        if(!section.is_object()||!section.contains("Skills")||!section["Skills"].is_array())result.Skipped.push_back({{"Section","Skills"},{"Reason","Unsupported section layout; retained"}});
        else if(registry.CanClean(RegistryEnrollment::IdentityKind::Skill)){
            Json kept=Json::array();
            for(const auto& entry:section["Skills"]){
                const auto id=entry.is_object()&&entry.contains("Id")&&entry["Id"].is_string()?entry["Id"].get<std::string>():std::string{};
                if(id.empty()||registry.Skills.contains(id)||RegistryEnrollment::IsPending(RegistryEnrollment::IdentityKind::Skill,id)){kept.push_back(entry);continue;}
                const Json xp=entry.contains("Xp")&&entry["Xp"].is_number()?Json(static_cast<std::int64_t>(entry["Xp"].get<double>())):Json(nullptr);
                result.Removed.push_back({{"Kind","Skill"},{"Id",id},{"Xp",xp},{"Mod","Registry-unknown (owner unavailable)"}});
            }
            if(kept.size()!=section["Skills"].size())result.Save["GameProgress"]["Skills"]["Skills"]=std::move(kept);
        }
    }
    for(auto [kind,name]:{std::pair{RegistryEnrollment::IdentityKind::Item,"Items"},std::pair{RegistryEnrollment::IdentityKind::Recipe,"Recipes"},std::pair{RegistryEnrollment::IdentityKind::Quest,"Quests"},std::pair{RegistryEnrollment::IdentityKind::Journal,"Journal"},std::pair{RegistryEnrollment::IdentityKind::Skill,"Skills"},std::pair{RegistryEnrollment::IdentityKind::UtilitySpell,"Spells"},std::pair{RegistryEnrollment::IdentityKind::Mount,"Mounts"},std::pair{RegistryEnrollment::IdentityKind::Prayer,"Prayers"},std::pair{RegistryEnrollment::IdentityKind::God,"Gods"}})
        if(!registry.CanClean(kind)){
            const bool unlockers=kind==RegistryEnrollment::IdentityKind::Item&&!registry.MountUnlockersKnown;
            result.Skipped.push_back({{"Section",name},{"Reason",unlockers
                ?"Mount unlocker items cannot be identified while the mounts loader is off, failed or unfinished; no item is removed and other sections continue"
                :"Applicable registry is incomplete; other sections continue"}});
        }
    return result;
}

template<class Validator>
inline Preview RepairInvalidAppearance(const Json& source,const Json& defaults,
    Validator&& valid) {
    RequireCharacter(source);
    if(ClassifyCharacterDocument(defaults)!=CharacterDocumentKind::ProfileOnly)
        throw std::runtime_error("Default character appearance document is invalid");
    Preview result{source};
    auto customization=[](Json& document)->Json* {
        if(!document.contains("Customization") || !document.at("Customization").is_object())return nullptr;
        auto& root=document.at("Customization");
        if(!root.contains("CustomizationData") || !root.at("CustomizationData").is_object())return nullptr;
        return &root.at("CustomizationData");
    };
    auto copy=defaults;
    auto* fallback=customization(copy);
    if(!fallback || fallback->empty() || fallback->size()>32)
        throw std::runtime_error("Character appearance layout is unsupported");
    if(!result.Save.contains("Customization")
        || !result.Save.at("Customization").is_object())
        result.Save["Customization"]=Json::object();
    auto& customizationRoot=result.Save["Customization"];
    if(!customizationRoot.contains("CustomizationData")
        || !customizationRoot.at("CustomizationData").is_object())
        customizationRoot["CustomizationData"]=Json::object();
    auto* current=&customizationRoot["CustomizationData"];
    const auto read=[](const Json& value,std::string& table,std::string& row) {
        if(!value.is_object())return false;
        const auto tableIt=value.find("dataTable"),rowIt=value.find("rowName");
        if(tableIt==value.end() || rowIt==value.end()
            || !tableIt->is_string() || !rowIt->is_string())return false;
        table=tableIt->get<std::string>();row=rowIt->get<std::string>();
        return !table.empty() && !row.empty();
    };
    for(const auto& [field,defaultValue]:fallback->items()) {
        std::string defaultTable,defaultRow;
        if(!read(defaultValue,defaultTable,defaultRow) || !valid(defaultTable,defaultRow))
            throw std::runtime_error("Default character appearance reference is unavailable: "+field);
        const auto found=current->find(field);
        // A missing BodyType is not evidence that gender was customized.
        // Leave it to Dominion.  An existing but invalid custom BodyType is
        // repaired from the baked male/A profile like any other bad handle.
        if(found==current->end() && field=="BodyType")continue;
        std::string table,row;
        if(found!=current->end() && read(*found,table,row) && valid(table,row))continue;
        (*current)[field]=defaultValue;
        result.Removed.push_back({{"Kind","Appearance"},{"Field",field},
            {"Id",table+"#"+row},{"Replacement",defaultTable+"#"+defaultRow}});
    }
    return result;
}

inline Json AppearanceProfile(const Json& document) {
    if(!document.is_object() || !document.contains("Customization")
        || !document.at("Customization").is_object())
        throw std::runtime_error("Default character document has no appearance profile");
    return Json{{"meta_data",Json::object()},
        {"Customization",document.at("Customization")}};
}

// Additive baseline recovery is intentionally narrower than a generic JSON
// merge. Existing live values always win, and persistence-bearing entries are
// accepted only when they resolve in the same complete registries used by
// mandatory orphan pruning.
inline Preview MergeBaseline(const Json& source,const Json& baseline,
    const RegistrySnapshot& registry,const BaselineMergeOptions& options) {
    RequireCharacter(source);
    RequireCharacter(baseline);
    if(!registry.Ready())
        throw std::runtime_error("Live persistence registries are incomplete; baseline merge refused");
    Preview result{source};
    auto& live=result.Save.at("GameProgress");
    const auto& base=baseline.at("GameProgress");
    const auto record=[&](const char* kind,const std::string& id) {
        result.Restored.push_back({{"Kind",kind},{"Id",id}});
    };
    const auto validItem=[&](const Json& row) {
        if(!row.is_object() || !row.contains("ItemData")
            || !row.at("ItemData").is_string())return false;
        const auto id=row.at("ItemData").get<std::string>();
        return !id.empty() && registry.Items.contains(id);
    };
    if(options.Items) {
        for(const auto* section:{"Inventory","PersonalInventory"}) {
            if(!base.contains(section))continue;
            if(!base.at(section).is_object())
                throw std::runtime_error(std::string("Default ")+section+" layout is unsupported");
            if(!live.contains(section))live[section]=Json::object();
            if(!live.at(section).is_object())
                throw std::runtime_error(std::string("Live ")+section+" layout is unsupported");
            for(const auto& [slot,row]:base.at(section).items()) {
                if(live.at(section).contains(slot) || !validItem(row))continue;
                live[section][slot]=row;
                record(section,row.at("ItemData").get<std::string>());
            }
        }
        if(base.contains("Loadout")) {
            if(!base.at("Loadout").is_object())
                throw std::runtime_error("Default Loadout layout is unsupported");
            if(!live.contains("Loadout"))live["Loadout"]=Json::object();
            if(!live.at("Loadout").is_object())
                throw std::runtime_error("Live Loadout layout is unsupported");
            for(const auto& [slot,row]:base.at("Loadout").items()) {
                if(live.at("Loadout").contains(slot) || !row.is_object())continue;
                if(row.contains("PlayerInventoryItemIndex")){
                    const auto& index=row.at("PlayerInventoryItemIndex");
                    if(!index.is_number_integer()||index<0||index>std::numeric_limits<int>::max())continue;
                }
                bool safe=validItem(row);
                std::string id=safe?row.at("ItemData").get<std::string>():std::string{};
                if(!safe && SavedLoadout::InventoryReference(row)
                    && row.at("PlayerInventoryItemIndex").is_number_integer()
                    && live.contains("Inventory") && live.at("Inventory").is_object()) {
                    const auto inventorySlot=std::to_string(
                        row.at("PlayerInventoryItemIndex").get<int>());
                    const auto found=live.at("Inventory").find(inventorySlot);
                    safe=found!=live.at("Inventory").end() && validItem(*found);
                    if(safe)id=found->at("ItemData").get<std::string>();
                }
                if(!safe)continue;
                live["Loadout"][slot]=row;
                record("Loadout",id);
            }
        }
    }
    if(options.Progress && base.contains("Progress")) {
        if(!base.at("Progress").is_object())
            throw std::runtime_error("Default Progress layout is unsupported");
        if(!live.contains("Progress"))live["Progress"]=Json::object();
        if(!live.at("Progress").is_object())
            throw std::runtime_error("Live Progress layout is unsupported");
        for(const auto* field:{"ItemsPickedUp","MilestoneMaterialsPickedUp",
            "RecipesUnlocked","RecipesNew"}) {
            if(!base.at("Progress").contains(field))continue;
            const auto& additions=base.at("Progress").at(field);
            if(!additions.is_array())
                throw std::runtime_error(std::string("Default ")+field+" list is unsupported");
            if(!live.at("Progress").contains(field))live["Progress"][field]=Json::array();
            auto& target=live["Progress"][field];
            if(!target.is_array())
                throw std::runtime_error(std::string("Live ")+field+" list is unsupported");
            const auto& known=std::string_view(field).starts_with("Recipes")
                ?registry.Recipes:registry.Items;
            std::set<std::string> present;
            for(const auto& value:target)if(value.is_string())present.insert(value.get<std::string>());
            for(const auto& value:additions) {
                if(!value.is_string())continue;
                const auto id=value.get<std::string>();
                if(!known.contains(id) || !present.insert(id).second)continue;
                target.push_back(id);record(field,id);
            }
        }
    }
    if(options.Quests && base.contains("QuestProgress")) {
        if(!base.at("QuestProgress").is_object())
            throw std::runtime_error("Default QuestProgress layout is unsupported");
        if(!live.contains("QuestProgress"))live["QuestProgress"]=Json::object();
        auto& target=live["QuestProgress"];
        const auto& additions=base.at("QuestProgress");
        if(!target.is_object())throw std::runtime_error("Live QuestProgress layout is unsupported");
        if(!target.contains("Quests"))target["Quests"]=Json::array();
        if(!target.at("Quests").is_array())throw std::runtime_error("Live quest list is unsupported");
        std::set<std::string> present;
        for(const auto& row:target.at("Quests"))
            if(row.is_object() && row.contains("QuestId") && row.at("QuestId").is_string())
                present.insert(row.at("QuestId").get<std::string>());
        if(additions.contains("Quests")) {
            if(!additions.at("Quests").is_array())throw std::runtime_error("Default quest list is unsupported");
            for(const auto& row:additions.at("Quests")) {
                if(!row.is_object() || !row.contains("QuestId") || !row.at("QuestId").is_string()
                    || !row.contains("QuestInts") || !row.at("QuestInts").is_array())continue;
                const auto id=row.at("QuestId").get<std::string>();
                if(!registry.QuestsComplete || !registry.Quests.contains(id)
                    || !present.insert(id).second)continue;
                target["Quests"].push_back(row);record("Quest/dialogue",id);
            }
        }
        const auto tracked=additions.value("QuestTracked",std::string{});
        if((!target.contains("QuestTracked") || target.value("QuestTracked",std::string{}).empty())
            && !tracked.empty() && registry.QuestsComplete && registry.Quests.contains(tracked)) {
            target["QuestTracked"]=tracked;record("Quest tracked",tracked);
        }
        if(additions.contains("QuestLocations")) {
            if(!additions.at("QuestLocations").is_array())
                throw std::runtime_error("Default quest location list is unsupported");
            if(!target.contains("QuestLocations"))target["QuestLocations"]=Json::array();
            if(!target.at("QuestLocations").is_array())
                throw std::runtime_error("Live quest location list is unsupported");
            std::set<std::string> locations;
            for(const auto& row:target.at("QuestLocations"))
                if(row.is_object() && row.contains("QuestLocationId")
                    && row.at("QuestLocationId").is_string())
                    locations.insert(row.at("QuestLocationId").get<std::string>());
            for(const auto& row:additions.at("QuestLocations")) {
                if(!row.is_object() || !row.contains("QuestLocationId")
                    || !row.at("QuestLocationId").is_string())continue;
                const auto id=row.at("QuestLocationId").get<std::string>();
                if(id.empty() || !locations.insert(id).second)continue;
                target["QuestLocations"].push_back(row);record("Quest location",id);
            }
        }
    }
    return result;
}

// Automatic cleanup is deliberately narrower than the diagnostic registry
// repair above. It accepts only historical RuneSchema identities whose owner
// has been confirmed absent or explicitly disabled. Unknown third-party and
// vanilla records are never inferred to be removable.
inline Preview PlanOwned(const Json& source,
    const std::unordered_map<std::string,std::string>& retiredItems,
    const std::unordered_map<std::string,std::string>& retiredRecipes,
    const std::unordered_map<std::string,std::string>& retiredQuests={},
    const DragonWilds::JournalSave::Owners& retiredJournal={}) {
    RequireCharacter(source);
    Preview result{source};
    auto& game=result.Save.at("GameProgress");
    std::set<std::string> removedInventorySlots;
    const auto record=[&](const char* kind,const std::string& id,
        const std::string& slot,const std::string& owner) {
        Json row={{"Kind",kind},{"Id",id},{"Mod",owner}};
        if(!slot.empty())row["Slot"]=slot;
        result.Removed.push_back(std::move(row));
        ++result.Owners[owner];
    };
    if(game.contains("QuestProgress") && !retiredQuests.empty()) {
        auto& progress=game.at("QuestProgress");
        if(!progress.is_object() || !progress.contains("Quests") || !progress.at("Quests").is_array())
            throw std::runtime_error("Unsupported quest save layout");
        std::set<std::string> removed,locations;
        auto retained=Json::array();
        for(const auto& row:progress.at("Quests")) {
            if(!row.is_object() || !row.contains("QuestId") || !row.at("QuestId").is_string()) {retained.push_back(row);continue;}
            const auto id=row.at("QuestId").get<std::string>();
            const auto found=retiredQuests.find(id);
            if(found==retiredQuests.end() || DragonWilds::Quests::OwnedBy(row)!=found->second) {retained.push_back(row);continue;}
            removed.insert(id);record("Quest/dialogue",id,{},found->second);
            for(const auto& variable:row.at("QuestInts")) {
                const auto name=variable.value("QuestVariableName",std::string{});
                if(name.starts_with("RuneSchema.Location:") && variable.value("QuestVariableValue",Json{})==DragonWilds::Quests::OwnershipVersion)
                    locations.insert(name.substr(20));
            }
        }
        progress["Quests"]=std::move(retained);
        if(progress.contains("QuestTracked") && progress.at("QuestTracked").is_string()
            && removed.contains(progress.at("QuestTracked").get<std::string>()))progress["QuestTracked"]="";
        if(progress.contains("QuestLocations") && !locations.empty()) {
            if(!progress.at("QuestLocations").is_array())throw std::runtime_error("Unsupported quest location save layout");
            auto kept=Json::array();
            for(const auto& row:progress.at("QuestLocations")) {
                if(!row.is_object() || !row.contains("QuestLocationId") || !row.at("QuestLocationId").is_string())throw std::runtime_error("Unsupported quest location record");
                if(locations.contains(row.at("QuestLocationId").get<std::string>()))
                    result.Removed.push_back({{"Kind","Quest location"},{"Id",row.at("QuestLocationId")}});
                else kept.push_back(row);
            }
            progress["QuestLocations"]=std::move(kept);
        }
    }
    if(game.contains("Journal") && !retiredJournal.empty()) {
        auto payload=JournalPayload(game.at("Journal"));
        const auto cleaned=DragonWilds::JournalSave::RemoveOwnedIds(payload,retiredJournal);
        auto native=cleaned.Journal;
        if(game.at("Journal").contains(DragonWilds::JournalSave::Manifest))
            native[DragonWilds::JournalSave::Manifest]=DragonWilds::JournalSave::EncodeNative(DragonWilds::JournalSave::ReadOwnership(cleaned.Journal));
        for(const auto& id:cleaned.Removed)record("Journal/lore",id,{},retiredJournal.at(id));
        game["Journal"]=std::move(native);
    }
    for(const auto* section:{"Inventory","PersonalInventory"}) {
        if(!game.contains(section))continue;
        auto& entries=game.at(section);
        if(!entries.is_object())continue;
        for(auto it=entries.begin();it!=entries.end();) {
            const auto& item=it.value();
            if(!item.is_object() || !item.contains("ItemData")
                || !item.at("ItemData").is_string()) {++it;continue;}
            const auto id=item.at("ItemData").get<std::string>();
            const auto owned=retiredItems.find(id);
            if(owned==retiredItems.end()) {++it;continue;}
            if(std::string_view(section)=="Inventory")removedInventorySlots.insert(it.key());
            record(section,id,it.key(),owned->second);
            it=entries.erase(it);
        }
    }
    if(game.contains("Loadout") && game.at("Loadout").is_object()) {
        auto& entries=game.at("Loadout");
        for(auto it=entries.begin();it!=entries.end();) {
            const auto& item=it.value();
            std::string id,owner;
            bool remove=false;
            if(item.is_object() && item.contains("ItemData")
                && item.at("ItemData").is_string()) {
                id=item.at("ItemData").get<std::string>();
                const auto owned=retiredItems.find(id);
                if(owned!=retiredItems.end()) {remove=true;owner=owned->second;}
            }
            if(!remove && SavedLoadout::InventoryReference(item)
                && item.at("PlayerInventoryItemIndex").is_number_integer()
                && item.at("PlayerInventoryItemIndex")>=0
                && item.at("PlayerInventoryItemIndex")<=std::numeric_limits<int>::max()) {
                const auto slot=std::to_string(
                    item.at("PlayerInventoryItemIndex").get<int>());
                if(removedInventorySlots.contains(slot)) {
                    remove=true;id=slot;
                    // The referenced inventory record was already removed and
                    // carries the same confirmed ownership. Recover it from
                    // the removal report without guessing from the loadout.
                    for(auto row=result.Removed.rbegin();row!=result.Removed.rend();++row)
                        if(row->value("Kind",std::string{})=="Inventory"
                            && row->value("Slot",std::string{})==slot) {
                            owner=row->value("Mod",std::string{});break;
                        }
                }
            }
            if(!remove) {++it;continue;}
            record("Loadout",id,it.key(),owner);
            it=entries.erase(it);
        }
    }
    if(game.contains("Progress") && game.at("Progress").is_object()) {
        auto& progress=game.at("Progress");
        for(const auto* field:{"ItemsPickedUp","MilestoneMaterialsPickedUp",
            "RecipesUnlocked","RecipesNew"}) {
            if(!progress.contains(field) || !progress.at(field).is_array())continue;
            auto& entries=progress.at(field);
            const auto& owned=std::string_view(field).starts_with("Recipes")
                ?retiredRecipes:retiredItems;
            for(auto it=entries.begin();it!=entries.end();) {
                if(!it->is_string()) {++it;continue;}
                const auto id=it->get<std::string>();
                const auto found=owned.find(id);
                if(found==owned.end()) {++it;continue;}
                record(field,id,{},found->second);
                it=entries.erase(it);
            }
        }
    }
    return result;
}
}
