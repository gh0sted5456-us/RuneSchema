#pragma once
#include <atomic>
#include <cstdint>
#include <string_view>

namespace PS::HonestPlay {
enum Capability : std::uint32_t { Vault=1, Delivery=2, Teleport=4, Cheats=8, AutoLaunch=16, Hotkey=32, All=63 };
struct Rule { Capability Bit; const char* Key; const char* Denial; };
inline constexpr Rule Rules[]{
    {Vault,"vault","Vault is disabled by Settings Menu (Honest Playthrough)."},
    {Delivery,"item_delivery","Item delivery is disabled by Settings Menu (Honest Playthrough)."},
    {Teleport,"teleport","Teleportation is disabled by Settings Menu (Honest Playthrough)."},
    {Cheats,"cheats","Cheats are disabled by Settings Menu (Honest Playthrough)."}
};
// The source can only ADD a restriction. Never let a Vault label authorize an item grant.
constexpr std::uint32_t Required(std::string_view action, bool fromVault=false, bool give=true) {
    if(action=="VaultTakeItem")return Vault;
    if(action=="GiveItems"||action=="GiveItem")return fromVault ? Vault|Delivery : Delivery;
    if(action=="CreateClone"&&give)return Delivery;
    if(action=="MapTeleport")return Teleport;
    if(action=="SetSkillLevel"||action=="Spawn"||action=="SpawnBuilding"||action=="ImportBuildings"||
       action=="ChangePlayerGear"||action=="GodMode"||action=="Heal"||action=="SetTime"||action=="SetWeather")return Cheats;
    return 0;
}
// Advisory only. Runtime permissions always come from the in-process authority.
inline std::atomic<std::uint32_t> DisplayMask{0};
inline const char* Blocked(std::uint32_t needed) {
    const auto denied=needed & DisplayMask.load();
    for(const auto& rule:Rules)if(denied&rule.Bit)return rule.Denial;
    return nullptr;
}
}
