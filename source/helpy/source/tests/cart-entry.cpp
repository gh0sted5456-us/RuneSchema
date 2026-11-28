// Typed cart entries: object paths and PersistenceIDs.
#include "Core/ItemCartEntry.h"
#include <cassert>
#include <cstdio>
using namespace PS::ItemCartEntry;
int main(){
    auto path=Parse("  /Game/Gameplay/Items/ITEM_Axe.ITEM_Axe ");assert(path&&path->Path&&path->Text=="/Game/Gameplay/Items/ITEM_Axe.ITEM_Axe");
    path=Parse("/Game/Gameplay/Items/ITEM_Axe");assert(path&&path->Text=="/Game/Gameplay/Items/ITEM_Axe.ITEM_Axe");
    path=Parse("BlueprintGeneratedClass'/Mod/Items/ITEM_Staff.ITEM_Staff'");assert(path&&path->Path&&path->Text=="/Mod/Items/ITEM_Staff.ITEM_Staff");
    path=Parse("\"/Mod/Items/ITEM_Staff.ITEM_Staff\"");assert(path&&path->Text=="/Mod/Items/ITEM_Staff.ITEM_Staff");
    for(const auto* bad:{"","   ","/","/Game","/Game/","/Game/../x.x","/Game//x.x","/Game/x.","/Game/a b.a b","C:/x/y.y","/Game\\x.x"})assert(!Parse(bad));
    auto id=Parse("BronzeAxe_01");assert(id&&!id->Path&&id->Text=="BronzeAxe_01");
    assert(!Parse("two words"));assert(!Parse(std::string(129,'a')));
    const nlohmann::json row{{"Path","/Game/Gameplay/Items/ITEM_Axe.ITEM_Axe"},{"PersistenceID","BronzeAxe_01"},{"InternalName","ITEM_Axe"}};
    assert(Matches(row,*Parse("/game/gameplay/items/item_axe")));
    assert(Matches(row,*Parse("bronzeaxe_01"))&&Matches(row,*Parse("ITEM_Axe")));
    assert(!Matches(row,*Parse("SilverAxe"))&&!Matches(row,*Parse("/Game/Other/ITEM_Axe.ITEM_Axe"))&&!Matches(nlohmann::json::array(),*Parse("x")));
    const auto typed=PathOnlyRow(*Parse("/Mod/Items/ITEM_Staff"));
    assert(typed["Path"]=="/Mod/Items/ITEM_Staff.ITEM_Staff"&&typed["Name"]=="ITEM_Staff"&&typed["Typed"]==true);
    std::puts("cart-entry ok");return 0;
}
