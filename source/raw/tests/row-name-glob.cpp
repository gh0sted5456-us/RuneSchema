#include "Core/RowNameGlob.h"
#include <cassert>
using namespace PS::RowNameGlob;
int main(){
    assert(IsPattern("Axe_*")&&IsPattern("*")&&!IsPattern("Axe_01")&&!IsPattern("Axe_0?"));
    assert(MatchesAll("*")&&MatchesAll("**")&&!MatchesAll("Axe_*")&&!MatchesAll(""));
    assert(Matches("*","")&&Matches("*","Anything"));
    assert(Matches("Axe_*","Axe_Bronze")&&Matches("axe_*","AXE_Iron")&&Matches("Axe_*","Axe_"));
    assert(!Matches("Axe_*","Pickaxe_Bronze")&&!Matches("Axe_*","Ax"));
    assert(Matches("*_Bronze","Pickaxe_Bronze")&&!Matches("*_Bronze","Pickaxe_Bronze2"));
    assert(Matches("Axe_?","Axe_1")&&!Matches("Axe_?","Axe_")&&!Matches("Axe_?","Axe_12"));
    assert(Matches("*axe*","Pickaxe_Iron")&&Matches("a*b*c","aXbYbZc")&&!Matches("a*b*c","aXbYbZ"));
    assert(Matches("*a*a*a","aaaa")&&!Matches("*a*a*b","aaaa"));
    assert(Matches("Item_??_*","Item_01_Sword")&&!Matches("Item_??_*","Item_1_Sword"));
}
