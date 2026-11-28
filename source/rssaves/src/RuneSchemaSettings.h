#pragma once
// RSSaves' options live in RuneSchema's settings.ini, section [rssaves], which RuneSchema's
// Settings Menu page and Helpy's Saves tab edit. J4SSaves kept the same four options in its own
// settings.json; RSSaves copies those into [rssaves] once.
#include "PortableExport.h"
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

namespace saves::runeschema {
namespace fs = std::filesystem;

struct Options {
    bool portableJson = false;
    bool followSaveFolderLink = false;
    bool companionSections = false;
    bool skipNewCharacterIntro = true;
};

inline std::string_view Trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    return first == value.npos ? std::string_view{} : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

// Calls visit(section, key, value) for every key = value line. Comments start with ; or #.
template <class Visit> void ForEachValue(std::string_view ini, Visit&& visit) {
    if (ini.starts_with("\xef\xbb\xbf")) ini.remove_prefix(3);
    std::string_view section;
    while (!ini.empty()) {
        const auto end = ini.find('\n');
        const auto line = Trim(ini.substr(0, end));
        ini = end == ini.npos ? std::string_view{} : ini.substr(end + 1);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[') {
            const auto close = line.find(']');
            section = close == line.npos ? std::string_view{} : Trim(line.substr(1, close - 1));
            continue;
        }
        const auto equal = line.find('=');
        if (equal == line.npos) continue;
        auto value = Trim(line.substr(equal + 1));
        value = Trim(value.substr(0, value.find_first_of(";#")));
        visit(section, Trim(line.substr(0, equal)), value);
    }
}

inline bool HasSection(std::string_view ini) {
    if (ini.starts_with("\xef\xbb\xbf")) ini.remove_prefix(3);
    while (!ini.empty()) {
        const auto end = ini.find('\n');
        const auto line = Trim(ini.substr(0, end));
        ini = end == ini.npos ? std::string_view{} : ini.substr(end + 1);
        if (line == "[rssaves]") return true;
    }
    return false;
}

// Missing or unreadable values keep their defaults. Only true and false are accepted.
inline Options Parse(std::string_view ini) {
    Options result;
    ForEachValue(ini, [&](std::string_view section, std::string_view key, std::string_view value) {
        if (section != "rssaves" || (value != "true" && value != "false")) return;
        const bool on = value == "true";
        if (key == "portableJson") result.portableJson = on;
        else if (key == "followSaveFolderLink") result.followSaveFolderLink = on;
        else if (key == "companionSections") result.companionSections = on;
        else if (key == "skipNewCharacterIntro") result.skipNewCharacterIntro = on;
    });
    return result;
}

inline native::PortableSettings ToPortable(const Options& options) {
    return {options.portableJson, options.followSaveFolderLink, options.companionSections};
}

// J4SSaves' settings.json, read as J4SSaves read it: the export keys through ParsePortableSettings,
// SkipNewCharacterIntro as its Lua did (anything but an explicit false is on).
inline Options FromJ4SSaves(std::string_view json) {
    const auto portable = native::ParsePortableSettings(json);
    Options result{portable.enabled, portable.followFolderLink, portable.companionSections, true};
    const auto key = json.find("\"SkipNewCharacterIntro\"");
    if (key != json.npos) {
        auto rest = json.substr(key + 23);
        const auto colon = rest.find_first_not_of(" \t\r\n");
        if (colon != rest.npos && rest[colon] == ':') {
            rest = Trim(rest.substr(colon + 1));
            if (rest.starts_with("false")) result.skipNewCharacterIntro = false;
        }
    }
    return result;
}

inline std::string Section(const Options& options, std::string_view newline) {
    const auto line = [&](const char* key, bool value) {
        return std::string(key) + " = " + (value ? "true" : "false") + std::string(newline);
    };
    return "[rssaves]" + std::string(newline) +
           "; RSSaves character saves. Copied once from J4SSaves' settings.json." + std::string(newline) +
           line("portableJson", options.portableJson) + line("followSaveFolderLink", options.followSaveFolderLink) +
           line("companionSections", options.companionSections) +
           line("skipNewCharacterIntro", options.skipNewCharacterIntro);
}

inline std::optional<std::string> ReadText(const fs::path& path, std::size_t limit) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::string text{std::istreambuf_iterator<char>(input), {}};
    if (text.size() > limit) throw std::runtime_error("settings file is too large");
    return text;
}

enum class Migration { NoSettingsFile, AlreadyPresent, NoJ4SSavesSettings, Copied };

// Appends [rssaves] with J4SSaves' values when settings.ini has no [rssaves] yet. The original
// settings.ini is kept as settings.ini.before-rssaves, and the result is read back before it counts.
inline Migration MigrateJ4SSaves(const fs::path& settingsIni, const fs::path& j4ssavesJson) {
    const auto before = ReadText(settingsIni, 256 * 1024);
    if (!before) return Migration::NoSettingsFile;
    if (HasSection(*before)) return Migration::AlreadyPresent;
    const auto source = ReadText(j4ssavesJson, 4096);
    if (!source) return Migration::NoJ4SSavesSettings;
    const std::string newline = before->find("\r\n") != before->npos ? "\r\n" : "\n";
    auto after = *before;
    if (!after.empty() && after.back() != '\n') after += newline;
    after += newline + Section(FromJ4SSaves(*source), newline);
    auto backup = settingsIni;
    backup += L".before-rssaves";
    if (GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES) native::Publish(backup, *before, native::PublishMode::Create);
    native::Require(ReadText(settingsIni, 256 * 1024) == before, "settings.ini changed during the RSSaves migration");
    native::Publish(settingsIni, after, native::PublishMode::Replace);
    native::Require(ReadText(settingsIni, 256 * 1024) == after, "settings.ini did not read back after the RSSaves migration");
    return Migration::Copied;
}

// <Mods>/RuneSchema/dlls/plugins/RSSaves -> <Mods>/RuneSchema/settings/settings.ini
inline fs::path SettingsFile() {
    return native::PortableModRoot().parent_path().parent_path().parent_path() / L"settings" / L"settings.ini";
}

// Read on every use, so a change in Helpy or Settings Menu applies on the next load or save.
inline Options Current() noexcept {
    try {
        const auto text = ReadText(SettingsFile(), 256 * 1024);
        return text ? Parse(*text) : Options{};
    } catch (...) { return {}; }
}
}
