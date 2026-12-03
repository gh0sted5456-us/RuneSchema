#include "Core/JsonValueChecks.h"
#include <cassert>
#include <limits>
using namespace PS::JsonValueChecks;
using nlohmann::json;
int main(){
    assert(IntegralFits(json(3),4,true)&&IntegralFits(json(3.0),4,true)&&IntegralFits(json(-0.0),1,false));
    assert(!IntegralFits(json(2.5),4,true)&&!IntegralFits(json(-2.5),8,true));
    assert(IntegralFits(json(255),1,false)&&!IntegralFits(json(256),1,false)&&!IntegralFits(json(300),1,false));
    assert(!IntegralFits(json(-1),1,false)&&!IntegralFits(json(-1.0),4,false));
    assert(IntegralFits(json(127),1,true)&&!IntegralFits(json(128),1,true)&&IntegralFits(json(-128),1,true)&&!IntegralFits(json(-129),1,true));
    assert(IntegralFits(json(65535),2,false)&&!IntegralFits(json(65536),2,false)&&IntegralFits(json(-32768),2,true)&&!IntegralFits(json(32768.0),2,true));
    assert(IntegralFits(json(2147483647),4,true)&&!IntegralFits(json(2147483648LL),4,true)&&IntegralFits(json(4294967295ULL),4,false)&&!IntegralFits(json(4294967296ULL),4,false));
    assert(IntegralFits(json(std::numeric_limits<std::int64_t>::min()),8,true)&&IntegralFits(json(std::numeric_limits<std::int64_t>::max()),8,true));
    assert(!IntegralFits(json(std::numeric_limits<std::uint64_t>::max()),8,true)&&IntegralFits(json(std::numeric_limits<std::uint64_t>::max()),8,false));
    assert(!IntegralFits(json(9223372036854775808.0),8,true)&&IntegralFits(json(-9223372036854775808.0),8,true));
    assert(!IntegralFits(json(18446744073709551616.0),8,false)&&!IntegralFits(json(1e300),8,true));
    assert(!IntegralFits(json(std::numeric_limits<double>::infinity()),8,true)&&!IntegralFits(json(std::numeric_limits<double>::quiet_NaN()),8,true));
    assert(!IntegralFits(json("3"),4,true)&&!IntegralFits(json(true),1,false)&&!IntegralFits(json(nullptr),4,true));
    assert(!IntegralFits(json(1),3,true)&&!IntegralFits(json(1),0,false));
    const auto unused=UnusedKeys(json{{"Damage",1},{"Damgae",2},{"Speed",3},{"$Note","x"}},{"Damage","Speed"});
    // $-prefixed keys are directives, not typos.
    assert(unused==std::vector<std::string>{"Damgae"});
    assert(UnusedKeys(json{{"Damage",1}},{"Damage"}).empty()&&UnusedKeys(json::array({1}),{}).empty()&&UnusedKeys(json(5),{}).empty());
    assert(UnusedKeys(json::object(),{"Damage"}).empty());
    assert(JoinKeys({"A","B"})=="'A', 'B'"&&JoinKeys({}).empty());
    // A repeated warning (the same typo in every array element) is logged once.
    assert(FirstWarning("Struct.Field:'Damgae'")&&!FirstWarning("Struct.Field:'Damgae'")&&FirstWarning("Struct.Other:'Damgae'"));
    // FGuid words accept both signed int32 and unsigned uint32 whole numbers, preserving exact 32-bit patterns.
    std::int32_t word=0;
    assert(GuidWordToInt32(json(2985354000u),word)&&static_cast<std::uint32_t>(word)==2985354000u);
    assert(GuidWordToInt32(json(0xFFFFFFFFu),word)&&word==-1);
    assert(GuidWordToInt32(json(std::numeric_limits<std::int32_t>::min()),word)&&word==std::numeric_limits<std::int32_t>::min());
    assert(GuidWordToInt32(json(2985354000.0),word)&&static_cast<std::uint32_t>(word)==2985354000u);
    assert(!GuidWordToInt32(json(2.5),word)&&!GuidWordToInt32(json(4294967296ULL),word)&&!GuidWordToInt32(json(-2147483649LL),word)&&!GuidWordToInt32(json("123"),word));
}
