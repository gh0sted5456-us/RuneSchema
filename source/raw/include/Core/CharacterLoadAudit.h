#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
namespace PS::CharacterLoadAudit {
enum class Gate { Validation,PlayerState };
struct Receipt {std::uint64_t Token=0;std::size_t RegistryPruned=0,ValidationBypasses=0,PlayerStateBypasses=0;bool Ambiguous=false,GameplayPrepared=false;std::string Character;std::string CharacterName;};
inline std::atomic<std::uint64_t> Next{0};
inline thread_local Receipt Current;
inline std::uint64_t Begin()noexcept{
    if(Current.Token)return 0; // never attribute a nested/unobserved load to a new character
    auto token=Next.fetch_add(1,std::memory_order_relaxed)+1;
    if(!token)token=Next.fetch_add(1,std::memory_order_relaxed)+1;
    Current={token};return token;
}
inline std::uint64_t Token()noexcept{return Current.Ambiguous?0:Current.Token;}
inline void BindCharacter(const std::string& id,const std::string& name={}){
    if(Token()){
        if(!Current.Character.empty()&&Current.Character!=id)Current.Ambiguous=true;
        else {Current.Character=id;if(!name.empty())Current.CharacterName=name;}
    }
}
inline std::string DisplayLabel(){
    if(Current.Character.empty())return "(unattributed)";
    const auto shortId=Current.Character.size()>8?Current.Character.substr(0,8):Current.Character;
    if(!Current.CharacterName.empty())return Current.CharacterName+" ("+shortId+")";
    return Current.Character;
}
inline void Prepared()noexcept{if(Token())Current.GameplayPrepared=true;}
inline bool PreparedForFallback()noexcept{return Token()&&Current.GameplayPrepared;}
inline void Ambiguous()noexcept{if(Current.Token)Current.Ambiguous=true;}
inline void Pruned(std::size_t count)noexcept{if(Token())Current.RegistryPruned+=count;}
inline bool Bypassed(Gate gate)noexcept{
    if(!Token())return false;
    auto& count=gate==Gate::Validation?Current.ValidationBypasses:Current.PlayerStateBypasses;
    return ++count==1;
}
inline std::optional<Receipt> End(std::uint64_t token)noexcept{
    if(!token||Current.Token!=token)return {};
    auto result=std::move(Current);Current={};return result;
}
}
