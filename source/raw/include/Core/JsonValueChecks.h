#pragma once
#include <cmath>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// Pure checks used by the reflected property writer before it touches memory.
namespace PS::JsonValueChecks {
// True when a JSON number is a whole value representable in an integer of
// `bytes` (1, 2, 4 or 8) with the given signedness. 3.0 fits; 2.5 never does.
inline bool IntegralFits(const nlohmann::json& value,int bytes,bool isSigned){
    if(bytes!=1&&bytes!=2&&bytes!=4&&bytes!=8)return false;
    const int bits=bytes*8;
    if(value.is_number_unsigned()){
        const auto number=value.get<std::uint64_t>();
        if(isSigned)return number<=(std::uint64_t{1}<<(bits-1))-1;
        return bits==64||number<=(std::uint64_t{1}<<bits)-1;
    }
    if(value.is_number_integer()){
        const auto number=value.get<std::int64_t>();
        if(number>=0)return IntegralFits(nlohmann::json(static_cast<std::uint64_t>(number)),bytes,isSigned);
        return isSigned&&(bits==64||number>=-(std::int64_t{1}<<(bits-1)));
    }
    if(!value.is_number_float())return false;
    const auto number=value.get<double>();
    if(!std::isfinite(number)||number!=std::trunc(number))return false;
    const double low=isSigned?-std::ldexp(1.0,bits-1):0.0,high=std::ldexp(1.0,isSigned?bits-1:bits);
    return number>=low&&number<high;
}
// Unreal FGuid stores 4x uint32 words in C++, but reflects A/B/C/D as signed
// 32-bit FIntProperty fields. Accept whole numbers fitting signed or unsigned
// 32-bit integers and preserve the exact 32-bit bit pattern as int32_t.
inline bool GuidWordToInt32(const nlohmann::json& value,std::int32_t& out){
    if(IntegralFits(value,4,true)){
        out=value.is_number_float()
            ?static_cast<std::int32_t>(value.get<double>())
            :static_cast<std::int32_t>(value.get<std::int64_t>());
        return true;
    }
    if(IntegralFits(value,4,false)){
        const auto bits=value.is_number_float()
            ?static_cast<std::uint32_t>(value.get<double>())
            :static_cast<std::uint32_t>(value.get<std::uint64_t>());
        out=static_cast<std::int32_t>(bits);
        return true;
    }
    return false;
}
// Object keys that name none of the reflected members, in document order.
inline std::vector<std::string> UnusedKeys(const nlohmann::json& object,const std::set<std::string>& reflected){
    std::vector<std::string> unused;
    if(!object.is_object())return unused;
    // $-prefixed keys are directives ($Patch, $Comment...), never members.
    for(const auto& [key,value]:object.items())if(!key.starts_with('$')&&!reflected.contains(key))unused.push_back(key);
    return unused;
}
// True the first time a warning key is seen, so a typo in an array of 100 structs logs once. Bounded at 512 keys.
inline bool FirstWarning(const std::string& key){
    static std::mutex lock;static std::set<std::string> seen;std::lock_guard guard(lock);
    if(seen.size()>=512)return false;return seen.insert(key).second;
}
inline std::string JoinKeys(const std::vector<std::string>& keys){
    std::string joined;for(const auto& key:keys)joined+=(joined.empty()?"'":", '")+key+"'";return joined;
}
}
