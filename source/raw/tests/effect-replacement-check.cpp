// RS-BP-012: a game effect slot replaced by a class that loses what the game reads from it.
#include "Core/EffectReplacementCheck.h"
#include <cassert>
#include <cstdio>
using namespace PS::EffectReplacementCheck;
int main(){
    // Heavy T1 Class Bonus, and the empty wrapper RetiredSkills 0.8.1 put in its slot.
    const Facts vanilla{true,"Block Stamina Cost","",-0.33,"Infinite"};
    const Facts wrapper{true,"","",0.0,"Infinite"};
    const auto found=Differences(vanilla,wrapper);
    assert(found.size()==2&&found[0].find("Block Stamina Cost")!=std::string::npos&&found[1].find("-0.33")!=std::string::npos);
    // The 0.8.2 clone: same text, amount and duration, only a child group added.
    assert(Differences(vanilla,{true,"Block Stamina Cost","",-0.33,"Infinite"}).empty());
    // A tooltip name alone is enough text; a missing amount on the original isn't a difference.
    assert(Differences(vanilla,{true,"","Block Stamina Cost",-0.33,"Infinite"}).empty());
    assert(Differences({true,"Shield","",std::nullopt,"Infinite"},{true,"Shield","",0.0,"Infinite"}).empty());
    // Heavy T2 lasts 5 s after a block; an infinite replacement never ends.
    const auto duration=Differences({true,"Damage Reduction","",0.1,"HasDuration"},{true,"Damage Reduction","",0.1,"Infinite"});
    assert(duration.size()==1&&duration[0].find("HasDuration")!=std::string::npos);
    // Classes that aren't effects are never compared.
    assert(Differences({false},wrapper).empty()&&Differences(vanilla,{false}).empty());
    // One owner per slot.
    auto& owners=SlotOwners::Get();owners.Clear();
    assert(owners.Claim("/Game/BP_Player.Armor.Heavy_TierOneGE","RetiredSkills").empty());
    assert(owners.Claim("/Game/BP_Player.Armor.Heavy_TierOneGE","RetiredSkills").empty());
    assert(owners.Claim("/Game/BP_Player.Armor.Heavy_TierOneGE","OtherMod")=="RetiredSkills");
    assert(owners.Claim("/Game/BP_Player.Armor.Heavy_TierTwoGE","OtherMod").empty());
    // A live reload compares against the game's class, not the mod's earlier replacement.
    int vanillaClass=0,modClass=0;assert(owners.Original("slot",&vanillaClass)==&vanillaClass&&owners.Original("slot",&modClass)==&vanillaClass);
    owners.Clear();std::puts("effect-replacement-check ok");return 0;
}
