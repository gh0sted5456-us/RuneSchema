#pragma once
#include <algorithm>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <vector>
#include <map>
#include <optional>
#include "Core/RegistryEnrollment.h"
namespace PS::SaveCleanup {
struct RegistrySnapshot {
    struct Binding {std::string Asset,Class,Owner;bool operator==(const Binding&)const=default;};
    std::map<std::string,Binding> Bindings; // Exact live kind:ID -> asset/class/provider; recovery only, never pruning authority.
    std::unordered_map<std::string,std::string> ItemAssets; // Live item PersistenceID -> UObject path (Recovery Vault claim lookup).
    std::unordered_set<std::string> Items,Recipes,Quests,Journals,Skills,Spells,Buildings,Mounts,Prayers,Gods,EquipmentEffects;
    bool QuestsComplete=false,JournalsComplete=false,SkillsComplete=false,SpellsComplete=false,BuildingsComplete=false,MountsComplete=false,PrayersComplete=false,GodsComplete=false,EquipmentEffectsComplete=false;
    bool ItemsComplete=true,RecipesComplete=true;
    // Generated mount unlocker items carry ids hashed from the mounts declarations, so they are only recognisable
    // when the mounts loader ran, stayed healthy and finished this session. Otherwise no item is pruned.
    bool MountUnlockersKnown=true;
    std::optional<int64_t> QuestCompletedState;
    // Saved spell markers include combat abilities as well as utility spells.
    void SetSpellRegistries(std::unordered_set<std::string> utility,
        std::unordered_set<std::string> combat,bool utilityReady,bool combatReady){
        const bool complete=utilityReady&&combatReady&&utility.size()>=10&&!combat.empty();
        SpellsComplete=false;
        Spells=std::move(utility);Spells.insert(combat.begin(),combat.end());
        SpellsComplete=complete;
    }
    bool Ready()const{return RegistryEnrollment::Healthy()&&ItemsComplete&&RecipesComplete&&Items.size()>=500 && Recipes.size()>=300;}
    bool CanClean(RegistryEnrollment::IdentityKind kind)const{
        // The game refuses the whole player state over one PrayersUnlocked id its live prayer map lacks, so retaining an
        // unknown prayer because some declaration failed protects nothing. A completely read live map is the authority.
        if(kind!=RegistryEnrollment::IdentityKind::Prayer&&!RegistryEnrollment::Healthy(kind))return false;
        switch(kind){case RegistryEnrollment::IdentityKind::Item:return ItemsComplete&&MountUnlockersKnown&&Items.size()>=500;
        case RegistryEnrollment::IdentityKind::Recipe:return RecipesComplete&&Recipes.size()>=300;
        case RegistryEnrollment::IdentityKind::Quest:return QuestsComplete&&QuestCompletedState.has_value();
        case RegistryEnrollment::IdentityKind::Journal:return JournalsComplete;
        // The game registers 12 skills; fewer means SkillSubsystem was not read completely.
        case RegistryEnrollment::IdentityKind::Skill:return SkillsComplete&&Skills.size()>=12;
        // The base game registers 30+ utility spells; fewer than 10 means UtilitySpellDataSubsystem was incomplete.
        case RegistryEnrollment::IdentityKind::UtilitySpell:return SpellsComplete&&Spells.size()>=10;
        // The base game registers 5+ MountDataAssets; require loader health and completeness before pruning.
        case RegistryEnrollment::IdentityKind::Mount:return MountsComplete&&Mounts.size()>=5;
        // The base game registers 11+ PrayerDataAssets; require PrayerDataSubsystem completeness before pruning.
        case RegistryEnrollment::IdentityKind::Prayer:return PrayersComplete&&Prayers.size()>=11;
        // Require GodDataSubsystem completeness before pruning AlignedGod.
        case RegistryEnrollment::IdentityKind::God:return GodsComplete&&!Gods.empty();
        // Require HeldEquipmentEffectDataSubsystem completeness before pruning item effects.
        case RegistryEnrollment::IdentityKind::EquipmentEffect:return EquipmentEffectsComplete&&!EquipmentEffects.empty();}return false;
    }
    std::string ReadinessReport() const {
        std::string report;
        const auto add = [&](const char* label, const std::string& reason) {
            if (!report.empty()) report += ", ";
            report += label;
            report += "(" + reason + ")";
        };
        if (!CanClean(RegistryEnrollment::IdentityKind::Item)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::Item)) add("items", "loader_unhealthy");
            else if (!ItemsComplete) add("items", "incomplete");
            else if (!MountUnlockersKnown) add("items", "mounts_unlocker_registry_unready");
            else add("items", "count=" + std::to_string(Items.size()) + "<500");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::Recipe)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::Recipe)) add("recipes", "loader_unhealthy");
            else if (!RecipesComplete) add("recipes", "incomplete");
            else add("recipes", "count=" + std::to_string(Recipes.size()) + "<300");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::Quest)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::Quest)) add("quests", "loader_unhealthy");
            else if (!QuestsComplete) add("quests", "incomplete");
            else add("quests", "completed_state_missing");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::Journal)) {
            add("journal", RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::Journal) ? "incomplete" : "loader_unhealthy");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::Skill)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::Skill)) add("skills", "loader_unhealthy");
            else if (!SkillsComplete) add("skills", "incomplete");
            else add("skills", "count=" + std::to_string(Skills.size()) + "<12");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::UtilitySpell)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::UtilitySpell)) add("spells", "loader_unhealthy");
            else if (!SpellsComplete) add("spells", "incomplete");
            else add("spells", "count=" + std::to_string(Spells.size()) + "<10");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::Mount)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::Mount)) add("mounts", "loader_unhealthy");
            else if (!MountsComplete) add("mounts", "incomplete");
            else add("mounts", "count=" + std::to_string(Mounts.size()) + "<5");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::Prayer)) {
            if (!PrayersComplete) add("prayers", "incomplete");
            else add("prayers", "count=" + std::to_string(Prayers.size()) + "<11");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::God)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::God)) add("gods", "loader_unhealthy");
            else if (!GodsComplete) add("gods", "incomplete");
            else add("gods", "empty");
        }
        if (!CanClean(RegistryEnrollment::IdentityKind::EquipmentEffect)) {
            if (!RegistryEnrollment::Healthy(RegistryEnrollment::IdentityKind::EquipmentEffect)) add("equipment_effects", "loader_unhealthy");
            else if (!EquipmentEffectsComplete) add("equipment_effects", "incomplete");
            else add("equipment_effects", "empty");
        }
        return report.empty() ? std::string("all_ready") : report;
    }
    bool AnyCleanable()const{return CanClean(RegistryEnrollment::IdentityKind::Item)||CanClean(RegistryEnrollment::IdentityKind::Recipe)||CanClean(RegistryEnrollment::IdentityKind::Quest)||CanClean(RegistryEnrollment::IdentityKind::Journal)||CanClean(RegistryEnrollment::IdentityKind::Skill)||CanClean(RegistryEnrollment::IdentityKind::UtilitySpell)||CanClean(RegistryEnrollment::IdentityKind::Mount)||CanClean(RegistryEnrollment::IdentityKind::Prayer)||CanClean(RegistryEnrollment::IdentityKind::God)||CanClean(RegistryEnrollment::IdentityKind::EquipmentEffect);}
};
inline std::mutex RegistryMutex;
inline std::shared_ptr<const RegistrySnapshot> CurrentRegistry;
inline void PublishRegistry(RegistrySnapshot snapshot) {
    auto next=snapshot.AnyCleanable()?std::make_shared<const RegistrySnapshot>(std::move(snapshot)):nullptr;
    std::lock_guard lock(RegistryMutex);CurrentRegistry=std::move(next);
}
inline std::shared_ptr<const RegistrySnapshot> ReadRegistry() {
    std::lock_guard lock(RegistryMutex);return CurrentRegistry;
}
using VerifiedKind=RegistryEnrollment::IdentityKind;
// Only call after exact native identity-map readback. This is additive:
// it cannot certify an incomplete registry or turn an old cache into authority.
inline bool IncludeVerifiedIdentity(VerifiedKind kind,const std::string& id) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry||id.empty()||id.size()>1024)return false;
    try{
        const std::unordered_set<std::string>* existing=nullptr;
        switch(kind){
            case VerifiedKind::Item: existing=&CurrentRegistry->Items; break;
            case VerifiedKind::Recipe: existing=&CurrentRegistry->Recipes; break;
            case VerifiedKind::Quest: existing=&CurrentRegistry->Quests; break;
            case VerifiedKind::Journal: existing=&CurrentRegistry->Journals; break;
            case VerifiedKind::Skill: existing=&CurrentRegistry->Skills; break;
            case VerifiedKind::UtilitySpell: existing=&CurrentRegistry->Spells; break;
            case VerifiedKind::Mount: existing=&CurrentRegistry->Mounts; break;
            case VerifiedKind::Prayer: existing=&CurrentRegistry->Prayers; break;
            case VerifiedKind::God: existing=&CurrentRegistry->Gods; break;
            case VerifiedKind::EquipmentEffect: existing=&CurrentRegistry->EquipmentEffects; break;
            default: return false;
        }
        if(existing->contains(id))return true;
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        std::unordered_set<std::string>* target=nullptr;
        switch(kind){
            case VerifiedKind::Item: target=&next->Items; break;
            case VerifiedKind::Recipe: target=&next->Recipes; break;
            case VerifiedKind::Quest: target=&next->Quests; break;
            case VerifiedKind::Journal: target=&next->Journals; break;
            case VerifiedKind::Skill: target=&next->Skills; break;
            case VerifiedKind::UtilitySpell: target=&next->Spells; break;
            case VerifiedKind::Mount: target=&next->Mounts; break;
            case VerifiedKind::Prayer: target=&next->Prayers; break;
            case VerifiedKind::God: target=&next->Gods; break;
            case VerifiedKind::EquipmentEffect: target=&next->EquipmentEffects; break;
            default: return false;
        }
        if(!target->insert(id).second)return true;
        CurrentRegistry=std::move(next);return true;
    }catch(...){CurrentRegistry.reset();return false;} // Fail closed for deletion, never fail a committed native registration.
}
// Additive building-piece identity registration used for kept building-unlock preservation/restoration.
inline bool IncludeVerifiedBuildings(const std::vector<std::string>& ids) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry)return false;
    try{
        std::vector<std::string> missing;
        missing.reserve(ids.size());
        for(const auto& id:ids){
            if(id.empty()||id.size()>1024)continue;
            if(!CurrentRegistry->Buildings.contains(id))missing.push_back(id);
        }
        if(missing.empty())return true;
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        next->Buildings.reserve(next->Buildings.size()+missing.size());
        for(auto& id:missing)next->Buildings.insert(std::move(id));
        CurrentRegistry=std::move(next);return true;
    }catch(...){return false;}
}
// Declared buildings that cannot be verified look the same as removed ones. Keep every building unlock and favorite then.
inline void WithdrawBuildingCleanup() noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry||!CurrentRegistry->BuildingsComplete)return;
    try{
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        next->BuildingsComplete=false;
        CurrentRegistry=std::move(next);
    }catch(...){CurrentRegistry.reset();} // Fail closed for deletion.
}
// An installed Lua mod can register a prayer or god after the startup snapshot was sealed.
// Add live PersistenceIDs just before character cleanup; an unreadable live map withdraws that section's cleanup.
inline bool IncludeVerifiedPrayers(const std::vector<std::string>& ids) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry)return false;
    try{
        const auto known=[&](const std::string& id){return id.empty()||id.size()>1024||CurrentRegistry->Prayers.contains(id);};
        if(ids.empty()?!CurrentRegistry->PrayersComplete:std::all_of(ids.begin(),ids.end(),known))return !ids.empty();
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        if(ids.empty())next->PrayersComplete=false;
        for(const auto& id:ids)if(!known(id))next->Prayers.insert(id);
        CurrentRegistry=std::move(next);return !ids.empty();
    }catch(...){CurrentRegistry.reset();return false;} // Fail closed for deletion.
}
inline bool IncludeVerifiedGods(const std::vector<std::string>& ids) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry)return false;
    try{
        const auto known=[&](const std::string& id){return id.empty()||id.size()>1024||CurrentRegistry->Gods.contains(id);};
        if(ids.empty()?!CurrentRegistry->GodsComplete:std::all_of(ids.begin(),ids.end(),known))return !ids.empty();
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        if(ids.empty())next->GodsComplete=false;
        for(const auto& id:ids)if(!known(id))next->Gods.insert(id);
        CurrentRegistry=std::move(next);return !ids.empty();
    }catch(...){CurrentRegistry.reset();return false;} // Fail closed for deletion.
}
inline bool IncludeVerifiedSkills(const std::vector<std::string>& ids) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry)return false;
    try{
        const auto known=[&](const std::string& id){return id.empty()||id.size()>1024||CurrentRegistry->Skills.contains(id);};
        if(ids.empty()?!CurrentRegistry->SkillsComplete:std::all_of(ids.begin(),ids.end(),known))return !ids.empty();
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        if(ids.empty())next->SkillsComplete=false;
        for(const auto& id:ids)if(!known(id))next->Skills.insert(id);
        CurrentRegistry=std::move(next);return !ids.empty();
    }catch(...){CurrentRegistry.reset();return false;} // Fail closed for deletion.
}
inline bool IncludeVerifiedEquipmentEffects(const std::vector<std::string>& ids) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry)return false;
    try{
        const auto known=[&](const std::string& id){return id.empty()||id.size()>1024||CurrentRegistry->EquipmentEffects.contains(id);};
        if(ids.empty()?!CurrentRegistry->EquipmentEffectsComplete:std::all_of(ids.begin(),ids.end(),known))return !ids.empty();
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        if(ids.empty())next->EquipmentEffectsComplete=false;
        for(const auto& id:ids)if(!known(id))next->EquipmentEffects.insert(id);
        CurrentRegistry=std::move(next);return !ids.empty();
    }catch(...){CurrentRegistry.reset();return false;} // Fail closed for deletion.
}
inline bool IncludeVerifiedBuilding(const std::string& id) noexcept {
    std::lock_guard lock(RegistryMutex);
    if(!CurrentRegistry||id.empty()||id.size()>1024)return false;
    try{
        if(CurrentRegistry->Buildings.contains(id))return true;
        auto next=std::make_shared<RegistrySnapshot>(*CurrentRegistry);
        next->Buildings.insert(id);
        CurrentRegistry=std::move(next);return true;
    }catch(...){return false;}
}
}
