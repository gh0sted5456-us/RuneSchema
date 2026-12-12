// Steam and Game Pass must stay paired: each lane arms character loading (which makes refused characters
// recoverable) independently of its save-file hooks, and both report the same capabilities at start-up. On
// 2026-12-05 a Windows update broke the Game Pass save hooks, the lane took character loading down with them, and
// Game Pass players were kept out of their world while Steam kept working.
#include "../src/LaneStatus.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

static void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
static std::string Read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Check(static_cast<bool>(file), "source file unavailable");
    return std::string(std::istreambuf_iterator<char>(file), {});
}
static std::string Body(const std::string& text, const std::string& start) {
    const auto begin = text.find(start);
    Check(begin != std::string::npos, "function not found");
    const auto end = text.find("\n}", begin);
    return text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
}

int main(int argc, char** argv) {
    Check(argc == 2, "usage: rssaves-lane-parity <rssaves/src>");
    const std::string src = argv[1];
    const auto gamePass = Read(src + "/GamePassCloudPreview.cpp"), steam = Read(src + "/SteamCloudPreview.cpp"),
               bridge = Read(src + "/Bridge.cpp");

    // Game Pass: a failed Xbox hook leaves character loading on and is retried; it never stops the lane.
    const auto start = Body(gamePass, "j4s::LaneStatus StartGamePassCloudPreview(");
    Check(start.find("if (RegisterLoad()) loadActive = true;") != std::string::npos, "Game Pass arms character loading on its own");
    Check(start.find("status.saveProtection = ArmSaveHooks(/*retry=*/false);") != std::string::npos, "Game Pass arms save hooks separately");
    const auto beforeCatch = start.substr(0, start.find("catch ("));
    Check(beforeCatch.find("StopGamePassCloudPreview()") == std::string::npos, "a failed Game Pass save hook does not stop character loading");
    Check(gamePass.find("if (!LoadEnabled() || !frame) return;") != std::string::npos, "the Game Pass load hook needs only character loading");
    Check(gamePass.find("if (!active) ArmSaveHooks(/*retry=*/true);") != std::string::npos, "Game Pass retries its save hooks at each load");

    // Steam: missing file imports are reported and leave character loading on.
    const auto steamStart = Body(steam, "j4s::LaneStatus StartSteamNativeLoad(");
    Check(steamStart.find("status.characterLoad=primaryLoading;") != std::string::npos, "Steam reports character loading");
    Check(steamStart.find("status.saveProtection=missing.empty();") != std::string::npos, "Steam reports its file hooks");
    Check(steam.find("note(j4s::steam::InstallImport(image, \"MoveFileW\"") != std::string::npos, "Steam checks each file hook");

    // Both lanes hook the same game load function, and the plugin logs the shared status.
    const char* load = "/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete";
    Check(gamePass.find(load) != std::string::npos && steam.find(load) != std::string::npos, "both lanes load through OnLoadingComplete");
    Check(bridge.find("j4s::DescribeLane(descriptor.Version, lane, status, !PS::ServerPaths::Runtime().empty())") != std::string::npos, "the start-up line reports lane capabilities");
    Check(bridge.find("RSSavesCharacterLoadActiveV1") != std::string::npos, "RuneSchema can ask whether character loading is on");

    // The status text names what is off and what that means for refused characters.
    j4s::LaneStatus full{true, true, true, {}};
    Check(full.Complete() && j4s::DescribeLane("1.4.0", "Steam", full).find("OFF") == std::string::npos, "a complete lane reports no OFF");
    j4s::LaneStatus saveOnly{true, false, false, "the Xbox save API could not be hooked"};
    const auto saveText = j4s::DescribeLane("1.4.0", "Game Pass", saveOnly);
    const auto serverText=j4s::DescribeLane("1.4.0","Steam",full,true);
    Check(serverText.find("RuneSchema/server/RSSaves")!=std::string::npos&&serverText.find("LOCALAPPDATA")==std::string::npos,"server status reports profile-local data");
    Check(!saveOnly.Complete() && saveText.find("character loading on") != std::string::npos &&
          saveText.find("save protection OFF") != std::string::npos && saveText.find("Refused characters") == std::string::npos &&
          saveText.find("Xbox save API") != std::string::npos, "lost save hooks keep refused-character recovery");
    j4s::LaneStatus noLoad{false, true, true, "OnLoadingComplete changed"};
    Check(j4s::DescribeLane("1.4.0", "Steam", noLoad).find("Refused characters cannot be recovered") != std::string::npos,
          "lost character loading says refused characters stay out");
    std::cout << "Steam and Game Pass arm character loading apart from their save hooks and report the same capabilities.\n";
}
