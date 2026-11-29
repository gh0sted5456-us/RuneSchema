#pragma once
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// A /blueprints rule that puts a mod's class into a game slot holding a gameplay effect class (for example an
// armour Class Bonus tier) must keep what the game reads from that slot's class default: tooltip text, amount
// and duration type. RetiredSkills 0.8.0-0.8.1 replaced the Heavy tiers with empty wrappers, so every heavy
// tooltip showed rows of 0. This compares the original and the replacement and reports what differs; the
// loader logs RS-BP-012 and still applies the rule. See docs/experimental/EFFECT-CLASS-OVERRIDES.md.
namespace PS::EffectReplacementCheck {
struct Facts {
    bool Effect=false;                   // the class default has a Data struct with AmountToModify or DurationType
    std::string Name,TooltipName;        // Name, Data.OverrideTooltipStatName
    std::optional<double> Amount;        // Data.AmountToModify.Value
    std::string Duration;                // Data.DurationType, by enum name
};
inline std::string Number(double value){char text[32]{};std::snprintf(text,sizeof(text),"%g",value);return text;}
inline std::vector<std::string> Differences(const Facts& original,const Facts& replacement){
    std::vector<std::string> out;
    if(!original.Effect||!replacement.Effect)return out;
    const auto& shown=original.TooltipName.empty()?original.Name:original.TooltipName;
    if(!shown.empty()&&replacement.Name.empty()&&replacement.TooltipName.empty())
        out.push_back("its Name and Data.OverrideTooltipStatName are empty; the original shows \""+shown+"\"");
    if(original.Amount&&std::isfinite(*original.Amount)&&*original.Amount!=0&&(!replacement.Amount||*replacement.Amount==0))
        out.push_back("Data.AmountToModify.Value is 0; the original is "+Number(*original.Amount));
    if(!original.Duration.empty()&&!replacement.Duration.empty()&&original.Duration!=replacement.Duration)
        out.push_back("Data.DurationType is "+replacement.Duration+"; the original is "+original.Duration);
    return out;
}
// One owner per slot: a second mod replacing the same slot silently undoes the first mod's change.
class SlotOwners {
    std::mutex m_lock;std::map<std::string,std::string> m_owners;std::map<std::string,const void*> m_originals;
public:
    static SlotOwners& Get(){static SlotOwners value;return value;}
    // Records the mod for this slot; returns the earlier, different mod if there was one.
    std::string Claim(const std::string& slot,const std::string& mod){
        std::lock_guard lock(m_lock);auto [found,added]=m_owners.try_emplace(slot,mod);
        if(added||found->second==mod)return {};
        auto previous=found->second;found->second=mod;return previous;
    }
    // The slot's value before any mod wrote it: the first value seen, never one a mod (or a live reload) put there.
    const void* Original(const std::string& slot,const void* current){std::lock_guard lock(m_lock);return m_originals.try_emplace(slot,current).first->second;}
    void Clear(){std::lock_guard lock(m_lock);m_owners.clear();m_originals.clear();}
};
}
