// Skill XP that RuneSchema's pre-load cleanup removed is kept in j4ssaves.kept-skills (KeepSkills),
// and RSSaves' own load pass restores it once the skill is registered again.
#include "NativeSaveJson.h"
#include "SkillRetention.h"
#include "Store.h"
#include <chrono>
#include <filesystem>
#include <iostream>
using namespace saves::native;
namespace {
constexpr auto a = "0123456789abcdef0123456789abcdef";
std::string Save(int n, const std::string& skills) {
    return std::string("{\"Version\":86,\"meta_data\":{\"char_guid\":\"") + a + "\"},\"SaveCount\":" + std::to_string(n) +
           ",\"GameProgress\":{\"Skills\":{\"Skills\":[" + skills + "]}}}";
}
std::string Kept(const std::string& mods) {
    saves::Section section;
    return saves::Read(mods.c_str(), a, keptSkillsOwner, section) == saves::Status::Ok ? section.payload : std::string{};
}
}
int main(int argc, char** argv) { try {
    Require(argc >= 2, "expected disposable directory");
    const auto root = std::filesystem::path(argv[1]) /
        ("run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    const auto mods = (root / "mods.sqlite3").string();

    Require(KeepSkills(mods.c_str(), a, {}).empty() && Kept(mods).empty(), "nothing to keep writes nothing");
    Require(KeepSkills(mods.c_str(), a, {{"mod.herblore", 50}, {"mod.thieving", 7}}).empty(), "kept skills stored");
    Require(Kept(mods) == R"({"format":1,"skills":{"mod.herblore":50,"mod.thieving":7}})", "J4SSaves' kept-skills format");
    // The higher XP wins, as in J4SSaves' own pass; a lower or negative value changes nothing.
    Require(KeepSkills(mods.c_str(), a, {{"mod.herblore", 40}, {"mod.thieving", -3}}).empty() &&
            Kept(mods) == R"({"format":1,"skills":{"mod.herblore":50,"mod.thieving":7}})", "lower XP ignored");
    Require(KeepSkills(mods.c_str(), a, {{"mod.herblore", 60}}).empty() &&
            Kept(mods) == R"({"format":1,"skills":{"mod.herblore":60,"mod.thieving":7}})", "higher XP raises");
    // The skill mod is back: RSSaves' load pass supplies the kept XP.
    const std::unordered_set<std::string> registered{"base.attack", "mod.herblore"};
    const auto pass = RetainSkills(mods.c_str(), Save(3, R"({"Id":"base.attack","Xp":10})"), {}, registered);
    Require(pass.changed && pass.restored.size() == 1 && pass.restored[0].id == "mod.herblore" && pass.restored[0].xp == 60,
            "kept XP restored at load");
    Require(pass.document.find(R"("Id":"mod.herblore","Xp":60)") != std::string::npos, "restored entry in the document");
    std::cout << "PASS skills kept by RuneSchema's cleanup return through RSSaves\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
} }
