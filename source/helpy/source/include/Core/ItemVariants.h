#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
// Dye and trim variants share one base item: "Abyssal Whip (Dyed Black, Gold Trim)" belongs with "Abyssal Whip".
// Shared by Helpy and the RuneSchema core (keep both copies identical).
namespace PS::ItemVariants {
namespace Detail {
inline bool Letters(std::string_view s){
    if(s.empty()||s.size()>48)return false;
    for(const unsigned char c:s)if(!(std::isalpha(c)||c==' '||c=='-'||c=='\''))return false;
    return s.front()!=' '&&s.back()!=' ';
}
// One part of the suffix: "Dyed <colour>" or "<metal> Trim".
inline bool Part(std::string_view part){
    constexpr std::string_view dyed="Dyed ",trim=" Trim";
    if(part.starts_with(dyed))return Letters(part.substr(dyed.size()));
    if(part.size()>trim.size()&&part.ends_with(trim))return Letters(part.substr(0,part.size()-trim.size()));
    return false;
}
}
// The base name when name ends in a dye/trim suffix, otherwise empty.
inline std::string Base(std::string_view name){
    while(!name.empty()&&name.back()==' ')name.remove_suffix(1);
    if(name.size()<4||name.back()!=')')return {};
    const auto open=name.rfind('(');if(open==std::string_view::npos||open==0)return {};
    auto inner=name.substr(open+1,name.size()-open-2);
    size_t parts=0;
    while(!inner.empty()){
        const auto comma=inner.find(", ");const auto part=inner.substr(0,comma);
        if(!Detail::Part(part)||++parts>2)return {};
        inner=comma==std::string_view::npos?std::string_view{}:inner.substr(comma+2);
    }
    auto base=name.substr(0,open);while(!base.empty()&&base.back()==' ')base.remove_suffix(1);
    return parts&&!base.empty()?std::string(base):std::string{};
}
inline std::string Lower(std::string value){for(auto& c:value)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return value;}
// Group key for a catalogue row: its base name, folded.
inline std::string Key(const nlohmann::json& row){
    if(!row.is_object())return {};
    const auto found=row.find("Name");if(found==row.end()||!found->is_string())return {};
    const auto& name=found->get_ref<const std::string&>();auto base=Base(name);
    return Lower(base.empty()?name:std::move(base));
}
inline bool IsVariant(const nlohmann::json& row){
    if(!row.is_object())return false;const auto found=row.find("Name");
    return found!=row.end()&&found->is_string()&&!Base(found->get_ref<const std::string&>()).empty();
}
}
