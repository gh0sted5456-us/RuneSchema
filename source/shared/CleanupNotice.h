#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <set>

namespace PS::CleanupNotice {
inline bool ModName(const std::string& name) {
    return !name.empty()&&name.size()<=128&&std::none_of(name.begin(),name.end(),[](unsigned char c){return c<32||c==127||c=='['||c==']';});
}
inline std::string Message(std::uint64_t removed,const std::string& mod={}) {
    if(!removed)return {};
    return "Removed "+std::to_string(removed)+" records"+(ModName(mod)?" from uninstalled mod: "+mod:std::string{})+".";
}
inline bool SummaryText(const std::string& s) {
    return s.size()<=512&&std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});
}
inline bool Valid(const nlohmann::json& value) {
    if(!value.is_object()||(value.size()!=2&&value.size()!=3))return false;
    if(!value.contains("Removed")||!value["Removed"].is_number_unsigned()
        ||value["Removed"].get<std::uint64_t>()==0||value["Removed"].get<std::uint64_t>()>1'000'000'000)return false;
    if(!value.contains("Mod")||!value["Mod"].is_string()
        ||(!value["Mod"].get_ref<const std::string&>().empty()&&!ModName(value["Mod"].get_ref<const std::string&>())))return false;
    if(value.size()==3){
        if(!value.contains("Summary")||!value["Summary"].is_string()||!SummaryText(value["Summary"].get_ref<const std::string&>()))return false;
    }
    return true;
}
inline std::string Message(const nlohmann::json& value) {
    return Valid(value)?Message(value["Removed"].get<std::uint64_t>(),value["Mod"].get<std::string>()):std::string{};
}
class WorldReceipt {
    std::wstring Slot;
    const void* Previous=nullptr;
    const void* World=nullptr;
    std::set<const void*> Sent;
public:
    std::uint64_t Removed=0;
    std::string Mod;
    std::string Summary;
    void Begin(std::wstring slot){Slot=std::move(slot);Removed=0;Mod.clear();Summary.clear();World=nullptr;Sent.clear();}
    void Record(const std::wstring& slot,std::size_t count,const std::string& mod={},const std::string& summary={}){
        if(Slot.empty()||slot!=Slot)return;
        const bool first=(Removed==0);
        Removed+=count;
        if(first)Mod=ModName(mod)?mod:std::string{};
        else if(Mod!=mod)Mod.clear();
        if(!summary.empty()&&SummaryText(summary)&&Summary.empty())Summary=summary;
    }
    void Entering(const void* previous){Previous=previous;World=nullptr;Sent.clear();}
    void Entered(const void* world){World=world!=Previous?world:nullptr;}
    bool Pending(const void* player,const void* world)const{return Removed&&World&&World==world&&player&&!Sent.contains(player)&&Sent.size()<256;}
    void Acknowledge(const void* player){Sent.insert(player);}
    bool Bound()const{return World!=nullptr;}
};
}
