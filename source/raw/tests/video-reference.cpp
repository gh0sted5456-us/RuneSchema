#include "Core/VideoReference.h"
#include "Core/SkillDefinitions.h"
#include "Loader/EventDefinition.h"
#include "Loader/QuestDefinition.h"
#include "Loader/QuestDefinitionIdentity.h"
#include "Loader/QuestInspectorModel.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#undef assert
#define assert(expr) do { if (!(expr)) throw std::runtime_error("Assertion failed: " #expr); } while (false)

namespace {
template <typename Fn>
void ExpectThrows(Fn&& fn, const char* label) {
    try {
        fn();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(std::string("Expected exception for: ") + label);
}
} // namespace

int main() {
    using nlohmann::json;
    using namespace PS::VideoReference;

    // 1. Path validation: cooked UBinkMediaPlayer object paths & mod-relative .bk2 paths.
    assert(IsCookedAssetPath("/MyMod/Videos/BM_Spell.BM_Spell"));
    assert(IsCookedAssetPath("/Game/UI/Videos/BM_Mining.BM_Mining"));
    assert(!IsCookedAssetPath("/MyMod/Videos/BM_Spell"));
    assert(!IsCookedAssetPath("/MyMod/../Videos/BM_Spell.BM_Spell"));
    assert(!IsCookedAssetPath("/MyMod//Videos/BM_Spell.BM_Spell"));
    assert(!IsCookedAssetPath("MyMod/Videos/BM_Spell.BM_Spell"));
    assert(!IsCookedAssetPath("/MyMod/Videos/BM Spell.BM_Spell"));

    assert(IsModBk2Path("videos/spell.bk2"));
    assert(IsModBk2Path("clip.BK2"));
    assert(!IsModBk2Path("videos/spell.mp4"));
    assert(!IsModBk2Path("videos/spell.gif"));
    assert(!IsModBk2Path("../escape.bk2"));
    assert(!IsModBk2Path("videos/../escape.bk2"));
    assert(!IsModBk2Path("/abs/path.bk2"));
    assert(!IsModBk2Path("C:/abs/path.bk2"));
    assert(!IsModBk2Path(".bk2"));

    // 2. Traversal-safe mod-root resolution.
    const auto tempRoot = std::filesystem::temp_directory_path() / "rs-video-ref-test";
    std::filesystem::remove_all(tempRoot);
    std::filesystem::create_directories(tempRoot / "videos");
    {
        std::ofstream out(tempRoot / "videos" / "intro.bk2", std::ios::binary);
        out << "KB2i";
    }
    const auto resolved = ResolveModBk2Path(tempRoot, "videos/intro.bk2");
    assert(resolved.has_value());
    assert(resolved->filename() == "intro.bk2");
    assert(!ResolveModBk2Path(tempRoot, "../outside.bk2").has_value());
    assert(!ResolveModBk2Path(tempRoot, "videos/intro.mp4").has_value());
    std::filesystem::remove_all(tempRoot);

    // 3. Parse shorthand string & full object with defaults and triggers.
    {
        const auto s = Parse(json("videos/perk.bk2"), true, SoundMode::None, {}, "", "perk");
        assert(s.Path == "videos/perk.bk2" && s.Looping && s.Sound == SoundMode::None && s.On.empty() && s.Text.empty());
    }
    {
        const auto s = Parse(
            json{{"Path", "/MyMod/Videos/BM_Intro.BM_Intro"}, {"Text", "Welcome!"}, {"On", "Complete"}, {"Looping", true}, {"Sound", "None"}},
            false, SoundMode::Simple, {"Accept", "Complete", "Both"}, "Accept", "quest");
        assert(s.Path == "/MyMod/Videos/BM_Intro.BM_Intro" && s.Text == "Welcome!" && s.On == "Complete" && s.Looping && s.Sound == SoundMode::None);
        const auto serialized = ToJson(s);
        assert(serialized.at("Path") == s.Path && serialized.at("Text") == "Welcome!" && serialized.at("On") == "Complete" && serialized.at("Sound") == "None");
    }
    ExpectThrows([&] { Parse(json{{"Path", "videos/a.bk2"}, {"On", "Accept"}}, true, SoundMode::None, {}, "", "perk"); }, "On disallowed on skills");
    ExpectThrows([&] { Parse(json{{"Path", "videos/a.bk2"}, {"On", "Invalid"}}, false, SoundMode::Simple, {"Accept"}, "Accept", "quest"); }, "Invalid On trigger");
    ExpectThrows([&] { Parse(json{{"Path", "videos/a.bk2"}, {"Sound", "Loud"}}, false, SoundMode::Simple, {}, "", "perk"); }, "Invalid Sound");
    ExpectThrows([&] { Parse(json{{"Path", "videos/a.mp4"}}, false, SoundMode::Simple, {}, "", "quest"); }, "Non-bk2 path");

    // 4. Skills: cooked Perks & JSON NewSkills.Perks accept Video.
    {
        const json doc = {
            {"Perks", {
                {"/MyMod/Perks/PERK_Blast.PERK_Blast", {
                    {"Video", "videos/blast.bk2"}
                }}
            }},
            {"NewSkills", {
                {"Arcana", {
                    {"Name", "Arcana"},
                    {"Perks", json::array({
                        {
                            {"Id", "Spark"},
                            {"Level", 1},
                            {"Name", "Spark"},
                            {"Video", {
                                {"Path", "/MyMod/Videos/BM_Spark.BM_Spark"},
                                {"Looping", false},
                                {"Sound", "Simple"}
                            }}
                        }
                    })}
                }}
            }}
        };
        const auto perks = PS::SkillDefinitions::ParsePerks(doc, "MyMod", "skills/10.json");
        assert(perks.size() == 1 && perks[0].Video.has_value());
        assert(perks[0].Video->Path == "videos/blast.bk2" && perks[0].Video->Looping && perks[0].Video->Sound == SoundMode::None);

        const auto newSkills = PS::SkillDefinitions::ParseNewSkills(doc, "MyMod", "skills/10.json");
        assert(newSkills.size() == 1 && newSkills[0].Perks.size() == 1 && newSkills[0].Perks[0].Video.has_value());
        assert(newSkills[0].Perks[0].Video->Path == "/MyMod/Videos/BM_Spark.BM_Spark");
        assert(!newSkills[0].Perks[0].Video->Looping && newSkills[0].Perks[0].Video->Sound == SoundMode::Simple);
    }

    // 5. Quests: Video/Videos + objective Video, exclusivity, progress identity invariance, Board/Inspector output.
    {
        const json baseQuest = {
            {"Id", "forge_trial"},
            {"PersistenceID", "AAAAAAAAAAAAAAAAAAAAAA"},
            {"Title", "Forge Trial"},
            {"Description", "Light the ancient forge."},
            {"Stages", json::array({
                {
                    {"Id", "gather"},
                    {"Objectives", json::array({
                        {
                            {"Id", "logs"},
                            {"Type", "Collect"},
                            {"Text", "Bring logs."},
                            {"Item", "/Game/Gameplay/Items/ITEM_Log.ITEM_Log"},
                            {"Count", 3}
                        }
                    })}
                }
            })},
            {"Reward", {{"Item", "/Game/Gameplay/Items/ITEM_Reward.ITEM_Reward"}, {"Count", 1}}}
        };
        json videoQuest = baseQuest;
        videoQuest["Videos"] = json::array({
            {{"Path", "videos/intro.bk2"}, {"On", "Accept"}, {"Text", "Begin the trial."}},
            {{"Path", "/MyMod/Videos/BM_Done.BM_Done"}, {"On", "Complete"}}
        });
        videoQuest["Stages"][0]["Objectives"][0]["Video"] = {{"Path", "videos/logs.bk2"}, {"On", "Complete"}, {"Text", "Logs gathered!"}};

        const auto parsed = DragonWilds::Quests::Parse("MyMod", videoQuest);
        assert(parsed.Videos.size() == 2);
        assert(parsed.Videos[0].Path == "videos/intro.bk2" && parsed.Videos[0].On == "Accept");
        assert(parsed.Videos[1].Path == "/MyMod/Videos/BM_Done.BM_Done" && parsed.Videos[1].On == "Complete");
        assert(parsed.Stages.size() == 1 && parsed.Stages[0].second.size() == 1);
        assert(parsed.Stages[0].second[0].ObjectiveVideo.has_value());
        assert(parsed.Stages[0].second[0].ObjectiveVideo->On == "Complete");

        // Progress fingerprint MUST be invariant to adding/changing quest & objective videos!
        const auto hBase = DragonWilds::Quests::DefinitionIdentity::Hash(DragonWilds::Quests::DefinitionIdentity::Progress(baseQuest));
        const auto hVideo = DragonWilds::Quests::DefinitionIdentity::Hash(DragonWilds::Quests::DefinitionIdentity::Progress(videoQuest));
        assert(hBase == hVideo);

        // Legacy v0 receipt migration proves adding Videos without resetting progress!
        json onlyQuestVideo = baseQuest;
        onlyQuestVideo["Videos"] = videoQuest["Videos"];
        const auto legacyDefHash = DragonWilds::Quests::DefinitionIdentity::Hash(baseQuest);
        const auto match = DragonWilds::Quests::DefinitionIdentity::Compare(onlyQuestVideo, [&](const std::string& key) -> int32_t {
            if (key == "RuneSchema.LogicVersion") return 0;
            if (key == "RuneSchema.DefLo") return std::bit_cast<int32_t>(static_cast<uint32_t>(legacyDefHash));
            if (key == "RuneSchema.DefHi") return std::bit_cast<int32_t>(static_cast<uint32_t>(legacyDefHash >> 32));
            return 0;
        });
        assert(match == DragonWilds::Quests::DefinitionIdentity::Match::Presentation);

        // Board metadata & Inspector model expose videos.
        const auto board = DragonWilds::Quests::BoardMetadata(parsed);
        assert(board.contains("Videos") && board.at("Videos").size() == 2);
        const auto inspector = DragonWilds::Quests::InspectorModel(parsed);
        assert(inspector.contains("Videos") && inspector.at("Videos").size() == 2);
        assert(inspector.at("Timeline").at(0).at("Objectives").at(0).contains("Video"));

        // Reject Video + Videos together.
        json both = videoQuest;
        both["Video"] = "videos/extra.bk2";
        ExpectThrows([&] { (void)DragonWilds::Quests::Parse("MyMod", both); }, "Quest Video + Videos exclusive");
    }

    // 6. Events: Video/Videos triggers & exclusivity.
    {
        const json evJson = {
            {"Id", "raid_boss"},
            {"Videos", json::array({
                {{"Path", "videos/start.bk2"}, {"On", "Started"}},
                {{"Path", "videos/wave.bk2"}, {"On", "WaveStarted"}},
                {{"Path", "videos/boss.bk2"}, {"On", "BossStarted"}, {"Text", "The Warlord!"}},
                {{"Path", "/MyMod/Videos/BM_Win.BM_Win"}, {"On", "Completed"}},
                {{"Path", "videos/fail.bk2"}, {"On", "Failed"}}
            })},
            {"Waves", json::array({
                json::array({
                    {{"SpawnID", "raider"}, {"Location", json::array({100, 200, "$"})}}
                })
            })}
        };
        const auto ev = DragonWilds::Events::Parse("MyMod", evJson);
        assert(ev.Videos.size() == 5);
        assert(ev.Videos[2].On == "BossStarted" && ev.Videos[2].Text == "The Warlord!");

        json both = evJson;
        both["Video"] = "videos/dup.bk2";
        ExpectThrows([&] { (void)DragonWilds::Events::Parse("MyMod", both); }, "Event Video + Videos exclusive");
    }

    std::cout << "PASS: VideoReference + Skills/Quests/Events video contracts verified.\n";
    return 0;
}
