#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../plugins/RegionDiscoverySlots.h"
#include <cassert>
#include <cstdint>
#include <iostream>

int main() {
    using namespace RuneSchema::RegionBridge::Discovery;
    Used used{}, reserved{};
    for (int id = 0; id <= 33; ++id) used[id] = true;
    for (int id = 34; id <= 42; ++id) reserved[id] = true;
    std::uint64_t bits = 1;
    for (int id = 63; id >= 43; --id) assert(Claim(used, 0, reserved) == id);
    assert(!Claim(used, 0, reserved));
    for (int id = 34; id <= 42; ++id) {
        assert(Claim(used, id, reserved) == id);
        bits |= std::uint64_t{1} << id;
        assert(!Claim(used, id));
    }
    assert(bits == 8778913153025ULL);
    assert(!Claim(used, 0));
    assert(!Claim(used, 31));
    assert(!Claim(used, 64));
    assert(!Claim(used, 255));
    assert(!Claim(used, -1));
    used[34] = false;
    assert(Claim(used, 0) == 34);
    used.fill(false);
    assert(Claim(used, 0) == 31);
    assert(Claim(used, 63) == 63);
    assert(WorldPath("/Game/Maps/World/UEDPIE_2_L_World.L_World")=="/Game/Maps/World/L_World.L_World");
    assert(WorldPath("/Mod/UEDPIE_x_L_World")=="/Mod/UEDPIE_x_L_World");
    Used stock{};
    for (int i=0;i<=33;++i) stock[i]=true;
    const Requests pinned{{"mod/explicit",63}};
    const Requests automatic{{"island:unassigned",0}};
    auto baseline=Plan(stock,pinned);
    auto combined=Plan(stock,pinned,automatic);
    assert(combined.at("mod/explicit")==baseline.at("mod/explicit"));
    assert(combined.at("mod/explicit").id==63 && combined.at("island:unassigned").id==62);
    assert(Plan(stock,pinned,{{"island:unassigned",63}}).at("island:unassigned").id==62);
    assert(Plan(stock,pinned,{{"island:unassigned",0}})==combined); // reload
    Requests islands;
    for(int i=42;i>=34;--i) islands.emplace("mod/"+std::to_string(i),i);
    auto prev=Plan(stock,islands);
    for(const auto& [key,id] : islands) assert(prev.at(key).id==id);
    // Walk every successive mainland expansion through exhaustion. Up to
    // nine free slots, every displaced region must remain discoverable.
    for(int last=34;last<=63;++last){
        stock[last]=true;
        auto plan=Plan(stock,islands);
        auto withCooked=Plan(stock,islands,automatic);
        Used seen=stock;
        int allocated=0;
        for (const auto& [key,id] : islands) {
            const auto chosen=plan.at(key);
            assert(withCooked.at(key)==chosen);
            if(id>last) assert(chosen.id==id);
            if(chosen.id){
                assert(Valid(chosen.id) && !seen[chosen.id]);
                seen[chosen.id]=true;
                ++allocated;
                if(id<=last) assert(chosen.result==Result::Displaced);
                if(id<last && prev.at(key).id>last) assert(prev.at(key).id==chosen.id);
            } else assert(chosen.result==Result::Full);
        }
        assert(allocated==(last<=54 ? 9 : 63-last));
        prev=plan;
    }
    stock[48]=false;
    assert(Plan(stock,islands).at("mod/34").id==48); // available again
    auto conflict=Plan({},{{"b",40},{"a",40},{"c",64},{"d",-1}});
    assert(conflict.at("a").id==40 && conflict.at("b").result==Result::Duplicate);
    assert(conflict.at("c").result==Result::Invalid && conflict.at("d").result==Result::Invalid);
    for(int pin=34;pin<=63;++pin) {
        Used occupied{};
        for(int i=0;i<=33;++i) occupied[i]=true;
        Requests cooked;
        for(int i=0;i<30;++i)cooked.emplace("level:"+std::to_string(i),0);
        auto all=Plan(occupied,{{"declared",pin}},cooked);
        assert(all.at("declared").id==pin);
        for(const auto& [key,slot] : all) if(slot.id) {
            assert(!occupied[slot.id]);
            occupied[slot.id]=true;
        }
        for(int i=0;i<64;++i) assert(occupied[i]);
    }
    std::cout << "PASS native occupancy, pinned saves, ID collisions, width, exhaustion and reuse\n";
}
