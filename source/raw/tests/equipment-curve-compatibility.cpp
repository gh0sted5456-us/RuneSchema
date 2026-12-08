#include "Core/EquipmentCurveCompatibility.h"
#include <cassert>
using namespace PS::EquipmentCurveCompatibility;
using nlohmann::json;
int main(){
    assert(CurrentProperty(L"BaseHeldEquipmentPowerLevelRowHandle")==L"BaseHeldEquipmentPowerLevelCurveTableHandle");
    assert(CurrentProperty(L"BaseHeldEquipmentDamageNegationRowHandle")==L"BaseHeldEquipmentDamageNegationCurveTableHandle");
    assert(CurrentProperty(L"PowerLevel")==L"PowerLevel");
    for(const auto name:{"PlayerWeaponPowerLevels","PlayerDamageNegation"}) {
        const auto old=std::string("DT_")+name,now=std::string("CT_")+name;
        const auto prefix=std::string("/Game/Gameplay/Character/Player/Equipment/");
        assert(CurrentTable(old)==now);
        assert(CurrentTable(prefix+old+"."+old)==prefix+now+"."+now);
        assert(CurrentTable(prefix+old+".0")==prefix+now+".0");
        assert(CurrentTable("DataTable'"+old+"'")=="CurveTable'"+now+"'");
        assert(CurrentTable("DataTable'"+prefix+old+"."+old+"'")=="CurveTable'"+prefix+now+"."+now+"'");
        assert(CurrentTable("/Game/Mods/Custom/"+old+"."+old)=="/Game/Mods/Custom/"+old+"."+old);
        assert(CurrentTable(prefix+old+"_Custom."+old)==prefix+old+"_Custom."+old);
        const auto input=json{{"DataTable",{{"ObjectPath",prefix+old+".0"},{"ObjectName","DataTable'"+old+"'"}}},{"RowName","Weapons"}};
        const auto got=CurveRowHandle(input);
        assert(!got.contains("DataTable")&&got.at("RowName")=="Weapons"&&input.contains("DataTable"));
        assert(got.at("CurveTable").at("ObjectPath")==prefix+now+".0");
        assert(got.at("CurveTable").at("ObjectName")=="CurveTable'"+now+"'");
        assert(CurveRowHandle(got)==got);
    }
    assert(CurveRowHandle(json{{"RowName","Unarmed"}})==json({{"RowName","Unarmed"}}));
    assert(CurveRowHandle(json{{"CurveTable",nullptr},{"RowName","None"}}).at("CurveTable").is_null());
    bool conflict=false;try{CurveRowHandle(json{{"DataTable","A"},{"CurveTable","B"}});}catch(const std::runtime_error&){conflict=true;}assert(conflict);
}
