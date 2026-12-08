#pragma once
#include <string>
#include <string_view>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace PS::EquipmentCurveCompatibility {
inline std::wstring_view CurrentProperty(std::wstring_view name) {
    if(name==L"BaseHeldEquipmentPowerLevelRowHandle")return L"BaseHeldEquipmentPowerLevelCurveTableHandle";
    if(name==L"BaseHeldEquipmentDamageNegationRowHandle")return L"BaseHeldEquipmentDamageNegationCurveTableHandle";
    return name;
}
inline std::string CurrentTable(std::string value) {
    for(const auto oldName:{std::string_view("DT_PlayerWeaponPowerLevels"),std::string_view("DT_PlayerDamageNegation")}) {
        const auto current="CT_"+std::string(oldName.substr(3));
        if(value==oldName)return current;
        if(value=="DataTable'"+std::string(oldName)+"'")return "CurveTable'"+current+"'";
        const auto oldPath="/Game/Gameplay/Character/Player/Equipment/"+std::string(oldName);
        const bool exportText=value.starts_with("DataTable'");
        const auto begin=exportText?10u:0u;
        if(value.compare(begin,oldPath.size(),oldPath)!=0)continue;
        const auto end=begin+oldPath.size();
        if(value.size()!=end&&value[end]!='.'&&value[end]!='\'')continue;
        value.replace(begin,oldPath.size(),"/Game/Gameplay/Character/Player/Equipment/"+current);
        const auto dot=begin+std::string("/Game/Gameplay/Character/Player/Equipment/").size()+current.size();
        if(value.compare(dot,1,".")==0&&value.compare(dot+1,oldName.size(),oldName)==0
            &&(value.size()==dot+1+oldName.size()||value[dot+1+oldName.size()]=='\''))
            value.replace(dot+1,oldName.size(),current);
        if(exportText)value.replace(0,9,"CurveTable");
        return value;
    }
    return value;
}
// Convert only when live reflection says CurveTableRowHandle; older game schemas keep DataTableRowHandle.
inline nlohmann::json CurveRowHandle(nlohmann::json value) {
    if(!value.is_object())return value;
    if(value.contains("DataTable")) {
        if(value.contains("CurveTable"))throw std::runtime_error("Row handle supplies both DataTable and CurveTable");
        value["CurveTable"]=std::move(value.at("DataTable"));value.erase("DataTable");
    }
    if(auto it=value.find("CurveTable");it!=value.end()) {
        if(it->is_string())*it=CurrentTable(it->get<std::string>());
        else if(it->is_object())for(const auto key:{"ObjectPath","ObjectName","AssetPathName"})
            if(auto field=it->find(key);field!=it->end()&&field->is_string())*field=CurrentTable(field->get<std::string>());
    }
    return value;
}
}
