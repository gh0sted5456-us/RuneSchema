// RSSaves' options in RuneSchema settings.ini [rssaves], and the one-time J4SSaves copy.
#include "RuneSchemaSettings.h"
#include <iostream>

using namespace saves::runeschema;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void Check(bool ok, const char* name) {
    if (!ok) { ++failures; std::cerr << "FAIL " << name << '\n'; }
}
void Write(const fs::path& path, std::string_view text) {
    std::ofstream output(path, std::ios::binary);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
}
std::string Read(const fs::path& path) { return ReadText(path, 1 << 20).value_or("<missing>"); }
}

int main(int argc, char** argv) try {
    if (argc != 2) { std::cerr << "expected a private test directory\n"; return 2; }
    const fs::path root = argv[1];
    fs::remove_all(root);
    fs::create_directories(root);

    // Defaults without a section, and only exact true/false in [rssaves] count.
    const auto none = Parse("[RuneSchema]\nportableJson = true\n");
    Check(!none.portableJson && !none.followSaveFolderLink && !none.companionSections && none.skipNewCharacterIntro,
          "defaults without [rssaves]");
    const auto set = Parse("\xef\xbb\xbf[RuneSchema]\r\nhelpyHotkey = \"F2\"\r\n[rssaves]\r\n; note\r\nportableJson = true ; inline\r\n"
                           "followSaveFolderLink = yes\r\ncompanionSections = true\r\nskipNewCharacterIntro = false\r\n[other]\r\nportableJson = false\r\n");
    Check(set.portableJson && !set.followSaveFolderLink && set.companionSections && !set.skipNewCharacterIntro,
          "values read from [rssaves] only");
    const auto portable = ToPortable(set);
    Check(portable.enabled && !portable.followFolderLink && portable.companionSections, "portable settings mapping");
    Check(HasSection("[a]\n  [rssaves]  \nx = 1\n") && !HasSection("[RSSaves2]\n; [rssaves]\n"), "section detection");

    // J4SSaves' settings.json, read the way J4SSaves read it.
    const auto j4s = FromJ4SSaves("{\n  \"PortableJson\": true,\n  \"FollowSaveFolderLink\": true,\n  \"CompanionSections\": false,\n  \"SkipNewCharacterIntro\": false\n}\n");
    Check(j4s.portableJson && j4s.followSaveFolderLink && !j4s.companionSections && !j4s.skipNewCharacterIntro, "J4SSaves values");
    Check(FromJ4SSaves("{}").skipNewCharacterIntro && !FromJ4SSaves("{}").portableJson, "J4SSaves defaults");

    // Migration: copies once, keeps the original as .before-rssaves, keeps CRLF, never repeats.
    const auto ini = root / "settings.ini", json = root / "settings.json";
    const std::string original = "; RuneSchema settings\r\n[RuneSchema]\r\nhelpyHotkey = \"F2\"\r\n";
    Check(MigrateJ4SSaves(ini, json) == Migration::NoSettingsFile, "no settings.ini");
    Write(ini, original);
    Check(MigrateJ4SSaves(ini, json) == Migration::NoJ4SSavesSettings && Read(ini) == original, "no J4SSaves settings");
    Write(json, "{\"PortableJson\": true, \"SkipNewCharacterIntro\": false}");
    Check(MigrateJ4SSaves(ini, json) == Migration::Copied, "copied");
    const auto migrated = Read(ini);
    Check(migrated.starts_with(original) && migrated.find("\r\n[rssaves]\r\n") != migrated.npos &&
          migrated.find("\n[rssaves]\n") == migrated.npos, "appended with the file's line endings");
    const auto options = Parse(migrated);
    Check(options.portableJson && !options.companionSections && !options.skipNewCharacterIntro, "migrated values parse");
    auto backup = ini;
    backup += L".before-rssaves";
    Check(Read(backup) == original, "backup kept");
    Check(Read(json) == "{\"PortableJson\": true, \"SkipNewCharacterIntro\": false}", "J4SSaves file untouched");
    Write(json, "{\"PortableJson\": false}");
    Check(MigrateJ4SSaves(ini, json) == Migration::AlreadyPresent && Read(ini) == migrated, "copies only once");
    // A section written by Helpy or Settings Menu is never overwritten.
    Write(ini, "[rssaves]\nportableJson = false\n");
    fs::remove(backup);
    Check(MigrateJ4SSaves(ini, json) == Migration::AlreadyPresent && !fs::exists(backup), "existing section kept");
    // A file without a final newline still gets a well-formed section.
    Write(ini, "[RuneSchema]\nhelpyHotkey = \"F2\"");
    Write(json, "{\"CompanionSections\": true}");
    Check(MigrateJ4SSaves(ini, json) == Migration::Copied && Parse(Read(ini)).companionSections, "no trailing newline");

    if (failures) return 1;
    std::cout << "PASS RuneSchema settings [rssaves] and J4SSaves migration\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
