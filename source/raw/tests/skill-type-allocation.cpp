#include "Core/SkillTypeAllocation.h"
#include "Core/SkillDefinitions.h"
#include <stdexcept>
static void Check(bool ok, const char* what) { if (!ok) throw std::runtime_error(std::string("SkillType allocation regression: ") + what); }
template<class F> static void Reject(F fn, const char* what) { bool rejected = false; try { fn(); } catch (const std::exception&) { rejected = true; } Check(rejected, what); }

int main() {
    namespace A = PS::SkillTypeAllocation;
    // The game's twelve registered skills (Fishing and Agility included) and Invalid.
    const std::map<int, std::string> game{{0, "Invalid"}, {1, "Agility"}, {2, "Artisan"}, {3, "Attack"}, {4, "Construction"}, {5, "Cooking"},
        {8, "Magic"}, {9, "Mining"}, {10, "Ranged"}, {11, "Runecrafting"}, {13, "Woodcutting"}, {14, "Farming"}, {16, "Fishing"}};
    const auto find = [](const std::vector<A::Result>& results, const std::string& path) {
        for (const auto& result : results) if (result.Path == path) return result;
        throw std::runtime_error("missing result " + path);
    };

    // RetiredSkills keeps its native 6/7/12, Necromancy keeps 15, a copied skill that reuses 15 gets 17.
    const std::string defence = "/Game/Mods/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence";
    const std::string necro = "/Game/Mods/Necromancy/Skills/SKILL_Necromancy.SKILL_Necromancy";
    const std::string piloting = "/Game/Mods/Piloting/Skills/SKILL_Piloting.SKILL_Piloting";
    std::vector<A::Request> requests{
        {piloting, "Piloting", "pil", 15, std::nullopt},
        {defence, "RetiredSkills", "def", 6, std::nullopt},
        {"/Game/Mods/RetiredSkills/Skills/SKILL_Herblore.SKILL_Herblore", "RetiredSkills", "her", 7, std::nullopt},
        {"/Game/Mods/RetiredSkills/Skills/SKILL_Thieving.SKILL_Thieving", "RetiredSkills", "thi", 12, std::nullopt},
        {necro, "Necromancy", "nec", 15, std::nullopt}};
    auto results = A::Allocate(game, requests);
    Check(find(results, defence).Value == 6 && find(results, defence).How == A::Decision::Kept && !find(results, defence).Changed(), "native value kept");
    Check(find(results, necro).Value == 15 && find(results, necro).How == A::Decision::Kept, "first owner keeps a free cooked value");
    Check(find(results, piloting).Value == 17 && find(results, piloting).How == A::Decision::Assigned && find(results, piloting).Changed(), "clash gets 17");

    // Stable for the same mod set, whatever order the files arrive in.
    auto reversed = requests; std::ranges::reverse(reversed);
    const auto again = A::Allocate(game, reversed);
    for (const auto& result : results) Check(find(again, result.Path).Value == result.Value, "order independent");

    // A cooked value equal to a registered game skill (Mining copy) and Invalid both move past ESkill_MAX.
    results = A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 9, std::nullopt}, {"/Game/Mods/B/S.S", "B", "b", 0, std::nullopt}});
    Check(find(results, "/Game/Mods/A/S.S").Value == 17 && find(results, "/Game/Mods/B/S.S").Value == 18, "game value and Invalid reassigned");

    // Pins: used when free (also ahead of a cooked keep), refused when taken by the game or another pin.
    results = A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 40, std::nullopt}, {"/Game/Mods/B/S.S", "B", "b", 1, 40}});
    Check(find(results, "/Game/Mods/B/S.S").Value == 40 && find(results, "/Game/Mods/B/S.S").How == A::Decision::Pinned, "pin wins");
    Check(find(results, "/Game/Mods/A/S.S").Value == 17, "cooked loses to pin");
    results = A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 1, 9}, {"/Game/Mods/B/S.S", "B", "b", 1, 30}, {"/Game/Mods/C/S.S", "C", "c", 1, 30}});
    Check(find(results, "/Game/Mods/A/S.S").How == A::Decision::Refused && !find(results, "/Game/Mods/A/S.S").Problem.empty(), "pin on game value refused");
    Check(find(results, "/Game/Mods/B/S.S").Value == 30 && find(results, "/Game/Mods/C/S.S").How == A::Decision::Refused, "second pin refused");
    Check(A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 1, 0}})[0].How == A::Decision::Refused, "pin 0 refused");

    // Capacity: 239 new skills fit (17..255), the 240th is refused.
    std::vector<A::Request> many;
    for (int i = 0; i < 240; ++i) many.push_back({"/Game/Mods/M/S" + std::to_string(i) + ".S" + std::to_string(i), "M", std::to_string(1000 + i), 3, std::nullopt});
    results = A::Allocate(game, many);
    std::set<int> values; int refused = 0;
    for (const auto& result : results) { if (result.How == A::Decision::Refused) ++refused; else Check(values.insert(result.Value).second && result.Value >= 17 && result.Value <= 255, "unique in range"); }
    Check(values.size() == 239 && refused == 1, "capacity 239");
    Reject([&] { A::Allocate(game, {{"/Game/Mods/A/S.S", "A", "a", 1, std::nullopt}, {"/game/mods/a/s.s", "A", "b", 1, std::nullopt}}); }, "duplicate path");

    // Enumerator names.
    Check(A::EnumeratorName("SKILL_Piloting", 17, {}) == "ESkill::Piloting", "plain name");
    Check(A::EnumeratorName("SKILL_Defence", 20, {"eskill::defence"}) == "ESkill::Defence_20", "clash suffix");
    Check(A::EnumeratorName("SKILL_Max", 21, {}) == "ESkill::Max", "Max allowed");
    Check(A::EnumeratorName("SKILL_ESkill_MAX", 22, {}) == "ESkill::ESkill_MAX_22", "MAX name avoided");
    Check(A::EnumeratorName("SKILL_9Lives!", 23, {}) == "ESkill::Skill_9Lives_", "sanitised");

    // The skills file: "SkillType" pins 1..255.
    namespace S = PS::SkillDefinitions;
    const auto doc = [](nlohmann::json body) { return nlohmann::json{{"Skills", {{"/Game/Mods/Piloting/Skills/SKILL_Piloting.SKILL_Piloting", body}}}}; };
    Check(S::Parse(doc({{"SkillType", 40}}), "Piloting", "t")[0].SkillType == 40, "pin parsed");
    Check(!S::Parse(doc(nlohmann::json::object()), "Piloting", "t")[0].SkillType, "no pin");
    for (const auto& bad : {nlohmann::json(0), nlohmann::json(256), nlohmann::json("17"), nlohmann::json(1.5)})
        Reject([&] { S::Parse(doc({{"SkillType", bad}}), "Piloting", "t"); }, "bad pin");
}
