#include "NativeLoad.h"
#include "NativeSaveJson.h"
#include "SkillRetention.h"
#include "Store.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace saves::native;
namespace {
constexpr auto a = "0123456789abcdef0123456789abcdef";
std::string Save(int n, const std::string& skills) {
    return std::string("{\n\t\"Version\": 86,\n\t\"meta_data\":\n\t{\n\t\t\"char_guid\": \"") + a +
        "\"\n\t},\n\t\"SaveCount\": " + std::to_string(n) +
        ",\n\t\"GameProgress\":\n\t{\n\t\t\"Skills\":\n\t\t{\n\t\t\t\"Skills\": [" + skills +
        "]\n\t\t},\n\t\t\"Recipes\": [\"mod.recipe\"]\n\t},\n\t\"Customization\": {\"Body\": \"7\"}\n}";
}
std::string Skill(const char* id, long long xp) {
    return std::string(R"({"Id":")") + id + R"(","Xp":)" + std::to_string(xp) + "}";
}
std::int64_t XpOf(const std::string& document, const std::string& id) {
    sqlite3* raw = nullptr;
    sqlite3_open(":memory:", &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    sqlite3_stmt* s = nullptr;
    Require(sqlite3_prepare_v2(db.get(), "SELECT json_extract(value,'$.Xp') FROM json_each(?1,'$.GameProgress.Skills.Skills') "
        "WHERE json_extract(value,'$.Id')=?2", -1, &s, nullptr) == SQLITE_OK, "query");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> q(s, sqlite3_finalize);
    sqlite3_bind_text(s, 1, document.data(), static_cast<int>(document.size()), SQLITE_STATIC);
    sqlite3_bind_text(s, 2, id.data(), static_cast<int>(id.size()), SQLITE_STATIC);
    return sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : -1;
}
std::string Kept(const std::string& mods) {
    saves::Section section;
    const auto status = saves::Read(mods.c_str(), a, keptSkillsOwner, section);
    return status == saves::Status::Ok ? section.payload : std::string{};
}
}
int main(int argc, char** argv) { try {
    Require(argc >= 2, "expected disposable directory");
    const auto root = std::filesystem::path(argv[1]) /
        ("run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    const auto mods = (root/"mods.sqlite3").string();
    const auto journal = (root/"primary.sqlite3").string();
    const std::unordered_set<std::string> base{"base.attack", "base.mining"};
    const std::unordered_set<std::string> modded{"base.attack", "base.mining", "mod.herblore"};

    // All skills registered: nothing changes and nothing is stored.
    const auto plain = Save(1, Skill("base.attack", 10) + "," + Skill("base.mining", 20));
    auto pass = RetainSkills(mods.c_str(), plain, {}, base);
    Require(!pass.changed && pass.document == plain && pass.kept.empty() && Kept(mods).empty(),
            "a fully registered character was changed");

    // Unknown registry: unchanged, even with an unregistered entry.
    const auto withMod = Save(2, Skill("base.attack", 10) + "," + Skill("mod.herblore", 50) + "," + Skill("base.mining", 20));
    pass = RetainSkills(mods.c_str(), withMod, {}, {});
    Require(!pass.changed && pass.document == withMod, "an unknown registry dropped skills");

    // The skill mod is gone: the entry leaves the load, its XP is kept.
    pass = RetainSkills(mods.c_str(), withMod, {}, base);
    Require(pass.changed && pass.kept.size() == 1 && pass.kept[0].id == "mod.herblore" && pass.kept[0].xp == 50 &&
            pass.problem.empty(), "unregistered skill was not kept");
    Require(XpOf(pass.document, "mod.herblore") == -1 && XpOf(pass.document, "base.attack") == 10 &&
            XpOf(pass.document, "base.mining") == 20 && pass.document.find("mod.recipe") != std::string::npos,
            "the load lost registered skills or native fields");
    Require(Inspect(pass.document).generation == 2 && Inspect(pass.document).guid == a, "identity changed");
    Require(Kept(mods).find(R"("mod.herblore":50)") != std::string::npos, "kept XP was not stored");

    // The game saved without it; later loads change nothing and keep the record.
    const auto saved = Save(3, Skill("base.attack", 15) + "," + Skill("base.mining", 20));
    pass = RetainSkills(mods.c_str(), saved, {}, base);
    Require(!pass.changed && Kept(mods).find(R"("mod.herblore":50)") != std::string::npos, "kept record was lost");

    // Another mod removed the entry first: J4SSaves' earlier copy still supplies the XP, never lowering it.
    const auto earlier = Save(1, Skill("base.attack", 10) + "," + Skill("mod.thieving", 30) + "," + Skill("mod.herblore", 40));
    pass = RetainSkills(mods.c_str(), saved, earlier, base);
    Require(!pass.changed && pass.kept.size() == 1 && pass.kept[0].id == "mod.thieving",
            "XP removed by another mod was not kept");
    Require(Kept(mods).find(R"("mod.thieving":30)") != std::string::npos &&
            Kept(mods).find(R"("mod.herblore":50)") != std::string::npos, "kept XP was lowered or lost");

    // The kept record travels in the character save's J4SSaves envelope.
    auto primary = LoadPrimary(journal.c_str(), mods.c_str(), saved, true);
    Require(primary.document.find("j4ssaves.kept-skills") != std::string::npos, "kept record is not embedded");

    // Manual-only mode (restoreKept = false): keeps unregistered skills on removal, does NOT auto-reinject when registered again.
    const auto manualPass = RetainSkills(mods.c_str(), primary.document, {}, modded, /*restoreKept=*/false);
    Require(!manualPass.changed && manualPass.restored.empty() && XpOf(manualPass.document, "mod.herblore") == -1,
            "manual-only mode unexpectedly auto-reinjected kept skill");

    // The skill is registered again: its XP returns when restoreKept is true. The record stays until a save carries it.
    pass = RetainSkills(mods.c_str(), primary.document, {}, modded, /*restoreKept=*/true);
    Require(pass.changed && pass.restored.size() == 1 && XpOf(pass.document, "mod.herblore") == 50 &&
            XpOf(pass.document, "base.attack") == 15, "kept XP was not restored");
    Require(Inspect(pass.document).section == Inspect(primary.document).section, "restore changed the mod sections");
    Require(Kept(mods).find("mod.herblore") != std::string::npos, "record retired before a save carried it");

    // The game created a fresh record (Xp 0) for a returning skill: kept XP wins.
    pass = RetainSkills(mods.c_str(), Save(4, Skill("base.attack", 15) + "," + Skill("mod.herblore", 0)), {}, modded);
    Require(pass.changed && XpOf(pass.document, "mod.herblore") == 50, "a fresh record replaced kept XP");

    // A save carries at least the kept XP: the record retires; the unrelated kept skill stays.
    pass = RetainSkills(mods.c_str(), Save(5, Skill("base.attack", 15) + "," + Skill("mod.herblore", 70)), {}, modded);
    Require(!pass.changed && pass.retired.size() == 1 && Kept(mods).find("mod.herblore") == std::string::npos &&
            Kept(mods).find(R"("mod.thieving":30)") != std::string::npos, "carried record did not retire");

    // Roster-only and unreadable documents are left alone.
    std::string roster = R"({"Version":86,"IsNewCharacter":true,"Customization":{},"meta_data":{"char_guid":")" +
        std::string(a) + R"("},"SaveCount":0})";
    Require(!RetainSkills(mods.c_str(), roster, {}, base).changed, "a roster entry was changed");
    Require(!RetainSkills(mods.c_str(), "broken", {}, base).changed, "an unreadable document was changed");

    // Fractional XP on an unregistered skill is also removed cleanly and preserved as integer XP.
    const auto withFloatXp = Save(6, Skill("base.attack", 15) + R"(,{"Id":"mod.floatcraft","Xp":420.75})");
    pass = RetainSkills(mods.c_str(), withFloatXp, {}, base);
    Require(pass.changed && pass.kept.size() == 1 && pass.kept[0].id == "mod.floatcraft" && pass.kept[0].xp == 420 &&
            XpOf(pass.document, "mod.floatcraft") == -1, "fractional XP skill was not removed/kept");

    // Optional: a read-only copy of a real character save with only the 12 base skills registered.
    if (argc >= 3) {
        std::ifstream file(argv[2], std::ios::binary);
        std::stringstream text; text << file.rdbuf();
        const auto real = text.str();
        std::unordered_set<std::string> twelve;
        for (int i = 3; i < argc; ++i) twelve.insert(argv[i]);
        const auto realMods = (root/"real-mods.sqlite3").string();
        const auto realPass = RetainSkills(realMods.c_str(), real, {}, twelve);
        std::cout << "real save: kept " << realPass.kept.size() << ", restored " << realPass.restored.size()
                  << ", changed " << realPass.changed << ", size " << real.size() << " -> " << realPass.document.size() << "\n";
        for (const auto& e : realPass.kept) std::cout << "  kept " << e.id << " Xp " << e.xp << "\n";
        Require(realPass.problem.empty(), realPass.problem.c_str());
        std::ofstream((root/"real-out.json"), std::ios::binary) << realPass.document;
        std::cout << "  wrote " << (root/"real-out.json").string() << "\n";
    }
    std::cout << "PASS unregistered skill entries leave the load, keep XP, survive other mods' removal, travel embedded and return when registered\n";
    return 0;
} catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; } }
