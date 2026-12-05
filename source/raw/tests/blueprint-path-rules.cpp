#include "Core/BlueprintPathRules.h"
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {
void Expect(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        std::exit(1);
    }
}
} // namespace

int main() {
    using PS::BlueprintPathRules::IsMountedBlueprintPath;
    using PS::BlueprintPathRules::NormalizeBlueprintClassPath;

    // Valid mounted roots
    Expect(IsMountedBlueprintPath("/Game/UI/InGameMenus/TopNavScreens/WBP_SpellBookScreen"), "base /Game/ path");
    Expect(IsMountedBlueprintPath("/ScornedWilderness/Gameplay/Character/AI/BP_AI_AbyssalDemon"), "DLC /ScornedWilderness/ path");
    Expect(IsMountedBlueprintPath("/DowdunReach/Gameplay/Items/BP_Item_Example"), "DLC /DowdunReach/ path");
    Expect(IsMountedBlueprintPath("/UmbralSands/Gameplay/NPC/BP_NPC_Example"), "DLC /UmbralSands/ path");
    Expect(IsMountedBlueprintPath("/MyCustomPlugin/Blueprints/BP_CustomActor"), "plugin mount path");

    // Normalization
    Expect(NormalizeBlueprintClassPath("/Game/Path/BP_Foo") == "/Game/Path/BP_Foo.BP_Foo_C", "bare /Game/ path");
    Expect(NormalizeBlueprintClassPath("/ScornedWilderness/Path/BP_Bar") == "/ScornedWilderness/Path/BP_Bar.BP_Bar_C", "bare DLC path");
    Expect(NormalizeBlueprintClassPath("/Game/Path/BP_Foo.BP_Foo") == "/Game/Path/BP_Foo.BP_Foo_C", "object name without _C");
    Expect(NormalizeBlueprintClassPath("/Game/Path/BP_Foo.BP_Foo_C") == "/Game/Path/BP_Foo.BP_Foo_C", "already normalized _C");
    Expect(
        NormalizeBlueprintClassPath("/Game/Gameplay/Character/Player/Attacks/Magic/BP_MagicAttackCollection_Staff.Default__BP_MagicAttackCollection_Staff_C")
            == "/Game/Gameplay/Character/Player/Attacks/Magic/BP_MagicAttackCollection_Staff.BP_MagicAttackCollection_Staff_C",
        "Default__*_C CDO normalization");
    Expect(
        NormalizeBlueprintClassPath("/DowdunReach/UI/WBP_Custom.Default__WBP_Custom")
            == "/DowdunReach/UI/WBP_Custom.WBP_Custom_C",
        "Default__* without _C normalization");

    // Rejections
    Expect(!IsMountedBlueprintPath("BP_PlayerCharacter_C"), "short class name is not a mounted path");
    Expect(!IsMountedBlueprintPath("/Script/Dominion.DominionPlayerCharacter"), "/Script/ native class rejected");
    Expect(!IsMountedBlueprintPath("/Game/../Escape/BP_Bad"), "path traversal rejected");
    Expect(!IsMountedBlueprintPath("/Game/"), "empty asset name rejected");
    Expect(!IsMountedBlueprintPath("//Game/Path/BP_Bad"), "double leading slash rejected");
    Expect(NormalizeBlueprintClassPath("/Game/Path/BP_Foo.BP_Foo_C:SubObject").empty(), "subobject colon rejected");

    return 0;
}
