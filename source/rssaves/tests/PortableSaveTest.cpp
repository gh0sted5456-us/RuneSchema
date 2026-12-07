#include "PortableExport.h"
#include <iostream>

using namespace saves::native;

int wmain(int argc, wchar_t** argv) try {
    Require(argc == 2 || argc == 3 || argc == 4, "expected test build directory, --read-settings mod folder, or junction paths");
    if (argc == 3) {
        Require(std::wstring_view(argv[1])==L"--read-settings","unknown settings inspection option");
        const auto values=ReadPortableSettingsFromMod(argv[2]);
        std::cout << std::boolalpha << "{\"PortableJson\":" << values.enabled
                  << ",\"FollowSaveFolderLink\":" << values.followFolderLink
                  << ",\"CompanionSections\":" << values.companionSections << "}\n";
        return 0;
    }
    const std::string first = R"({"Version":86,"SaveCount":1,"meta_data":{"char_guid":"91b07326715d4489ad62d4ef030360b1"},"GameProgress":{"Inventory":{"Example":2}}})";
    const auto initial = Inspect(first);
    const std::string roster = R"({"Version":86,"SaveCount":1,"meta_data":{"char_guid":"91b07326715d4489ad62d4ef030360b1"},"IsNewCharacter":true,"Customization":{}})";
    const auto baseline = Inspect(roster, /*allowNewCharacter=*/true);
    Require(baseline.guid == initial.guid && baseline.generation == 1 && baseline.section.empty() &&
            baseline.rosterOnly && !initial.rosterOnly,
            "Steam did not recognize the character creation baseline");
    const auto rejected = [](std::string_view document, bool allowNewCharacter) {
        try { Inspect(document, allowNewCharacter); }
        catch (const std::runtime_error&) { return true; }
        return false;
    };
    Require(rejected(roster, false), "roster save was accepted as a gameplay document");
    auto unmarked = roster;
    unmarked.replace(unmarked.find("true"), 4, "false");
    Require(rejected(unmarked, true), "incomplete gameplay save was accepted as a roster save");
    auto invalidProgress = roster;
    invalidProgress.insert(invalidProgress.size() - 1, R"(,"GameProgress":null)");
    Require(rejected(invalidProgress, true), "explicitly invalid progress was accepted as absent");
    auto futureRoster = roster;
    futureRoster.replace(futureRoster.find("86"), 2, "87");
    Require(Inspect(futureRoster, true).version == 87, "future game roster version was rejected");
    auto wrongVersion = roster;
    wrongVersion.replace(wrongVersion.find("86"), 2, "0");
    Require(rejected(wrongVersion, true), "invalid roster version 0 was accepted");
    if (argc == 4) {
        const fs::path root = argv[2], target = argv[3];
        const auto path = target / (initial.guid + ".json");
        bool refused = false;
        try { MirrorPortable(root, first, initial); }
        catch (const std::runtime_error&) { refused = true; }
        Require(refused && !fs::exists(path), "an unapproved folder junction was followed");
        refused = false;
        try { MirrorPortable(root, first, initial, true, target); }
        catch (const std::runtime_error&) { refused = true; }
        Require(refused && !fs::exists(path), "the protected native directory was used");
        MirrorPortable(root, first, initial, true);
        Require(ReadSlot(OpenSlot(path)) == first, "linked folder export differs");
        std::cout << "Verified explicit junction access and native folder protection.\n";
        return 0;
    }
    const auto root = fs::path(argv[1]) / (L"portable-test-" + std::to_wstring(GetCurrentProcessId()));
    Require(fs::create_directory(root), "expected fresh test directory");
    const auto settings = root / L"portable-settings.txt";
    Require(!ReadPortableSettings(settings).enabled, "missing settings enabled an export");
    Publish(settings, R"({"PortableJson":true,"FollowSaveFolderLink":true})", PublishMode::Create);
    const auto selected = ReadPortableSettings(settings);
    Require(selected.enabled && selected.followFolderLink, "Mod Menu toggles did not enable export or folder links");
    Publish(settings, R"({"PortableJson":true,"PortableJson":false})", PublishMode::Replace);
    Require(!ReadPortableSettings(settings).enabled, "ambiguous settings enabled an export");
    Publish(settings, R"({"PortableJson":false,"CompanionSections":true})", PublishMode::Replace);
    const auto companionOnly = ReadPortableSettings(settings);
    Require(!companionOnly.enabled && companionOnly.companionSections, "companion mode enabled JSON exports");
    const auto numericToggles=ParsePortableSettings(R"({"PortableJson":1,"FollowSaveFolderLink":0,"CompanionSections":1})");
    Require(numericToggles.enabled && !numericToggles.followFolderLink && numericToggles.companionSections,
            "numeric menu toggles were ignored");
    Require(!ParsePortableSettings(R"({"PortableJson":2})").enabled,
            "an invalid numeric toggle enabled exports");
    const auto oldMenu=ParsePortableSettings("# Set in Mod Menu\r\n PortableJson = true # export\r\nFollowSaveFolderLink = 1\nCompanionSections = 0\n");
    Require(oldMenu.enabled && oldMenu.followFolderLink && !oldMenu.companionSections,
            "legacy menu key/value settings were ignored");
    Require(!ParsePortableSettings("PortableJson=true\nPortableJson=0\n").enabled,
            "duplicate legacy values enabled an export");
    Require(!ParsePortableSettings("{\nPortableJson=true\n}").enabled,
            "malformed JSON was treated as legacy settings");
    const auto preferences=root/L"preferences";
    Require(fs::create_directory(preferences),"fresh preferences fixture required");
    const auto legacy=preferences/L"portable-settings.txt",menu=preferences/L"settings.json";
    MigratePortableSettings(preferences);
    Require(!fs::exists(menu),"startup created a user config without legacy preferences");
    const std::string legacyText="# Kept exactly\nPortableJson = true\nFollowSaveFolderLink = 1\nCompanionSections = false\n";
    Publish(legacy,legacyText,PublishMode::Create);
    Require(ReadPortableSettingsFromMod(preferences).enabled,"legacy preference fallback failed");
    MigratePortableSettings(preferences);
    const auto migrated=ReadPortableSettingsFromMod(preferences);
    Require(migrated.enabled && migrated.followFolderLink && !migrated.companionSections &&
            ReadSlot(OpenSlot(legacy))==legacyText,"migration lost preferences or changed the old file");
    Publish(menu,R"({"PortableJson":false,"FollowSaveFolderLink":false,"CompanionSections":true})",PublishMode::Replace);
    const auto edited=ReadPortableSettingsFromMod(preferences);
    Require(!edited.enabled && !edited.followFolderLink && edited.companionSections,
            "a Settings Menu write was not used immediately");
    MigratePortableSettings(preferences);
    Require(ReadPortableSettingsFromMod(preferences).companionSections,
            "startup migration overwrote a Settings Menu choice");
    Publish(menu,"{}",PublishMode::Replace);
    Require(!ReadPortableSettingsFromMod(preferences).enabled,
            "deleting a menu value resurrected a legacy preference");
    Require(fs::remove(menu),"menu fixture cleanup failed");
    Publish(legacy,R"({"PortableJson":true,"CompanionSections":true})",PublishMode::Replace);
    MigratePortableSettings(preferences);
    Require(ReadPortableSettingsFromMod(preferences).enabled && ReadPortableSettingsFromMod(preferences).companionSections,
            "legacy JSON preferences did not migrate");
    Require(fs::remove(menu) && fs::remove(legacy) && fs::remove(preferences),"preferences cleanup failed");

    Require(fs::remove(settings), "test settings cleanup failed");
    auto next = first;
    next.replace(next.find("SaveCount\":1"), 12, "SaveCount\":2");
    const auto updated = Inspect(next);
    const auto path = root / "saves" / (initial.guid + ".json");
    MirrorPortable(root, first, initial);
    Require(ReadSlot(OpenSlot(path)) == first, "first mirror did not preserve every byte");
    const auto database = (root / L"J4SSaves.sqlite3").u8string();
    ExportPortable(std::string(database.begin(), database.end()), next, updated, companionOnly);
    Require(ReadSlot(OpenSlot(path)) == first, "companion mode changed the shared copy");
    MirrorPortable(root, next, updated);
    MirrorPortable(root, first, initial);
    auto conflict = next;
    conflict += '\n';
    bool refused = false;
    try { MirrorPortable(root, conflict, updated); }
    catch (const std::runtime_error&) { refused = true; }
    Require(refused && ReadSlot(OpenSlot(path)) == next, "a stale or conflicting mirror replaced the current copy");
    Require(fs::remove(path) && fs::remove(path.parent_path()) && fs::remove(root), "test cleanup failed");
    std::cout << "Portable JSON is byte exact and preserves newer or conflicting copies.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
