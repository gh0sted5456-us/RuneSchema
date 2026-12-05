#pragma once
#include "NativeSaveFile.h"
#include "RSSavesRoot.h"
#include <array>

namespace saves::native {
struct PortableSettings {
    bool enabled = false;
    bool followFolderLink = false;
    bool companionSections = false;
};

inline PortableSettings ParsePortableSettings(std::string_view bytes) {
    if (bytes.size() > 4096) return {};
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    const auto trim=[](std::string_view value) {
        const auto first=value.find_first_not_of(" \t\r\n");
        return first==value.npos?std::string_view{}:value.substr(first,value.find_last_not_of(" \t\r\n")-first+1);
    };
    bytes=trim(bytes);
    if (bytes.empty()) return {};
    PortableSettings result;
    if (bytes.front()!='{' && bytes.front()!='[') {
        constexpr std::array keys{"PortableJson", "FollowSaveFolderLink", "CompanionSections"};
        std::array<unsigned,3> seen{};
        std::array<bool*,3> flags{&result.enabled,&result.followFolderLink,&result.companionSections};
        while (!bytes.empty()) {
            const auto end=bytes.find('\n');
            const auto line=trim(bytes.substr(0,end));
            bytes=end==bytes.npos?std::string_view{}:bytes.substr(end+1);
            if (line.empty() || line.front()=='#' || line.front()==';') continue;
            const auto equal=line.find('=');
            if (equal==line.npos) continue;
            const auto key=trim(line.substr(0,equal));
            auto value=trim(line.substr(equal+1));
            value=trim(value.substr(0,value.find_first_of("#;")));
            for (size_t i=0;i<keys.size();++i) if (key==keys[i]) {
                ++seen[i];
                *flags[i]=seen[i]==1 && (value=="true" || value=="1");
            }
        }
        return result;
    }
    sqlite3* raw = nullptr;
    const auto opened = sqlite3_open(":memory:", &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    if (opened != SQLITE_OK) return {};
    sqlite3_stmt* statement = nullptr;
    const auto prepared = sqlite3_prepare_v2(db.get(), R"SQL(
        SELECT key FROM json_each(?1) WHERE json_type(?1) = 'object'
          AND key IN ('PortableJson', 'FollowSaveFolderLink', 'CompanionSections')
          GROUP BY key HAVING count(*) = 1 AND
            (min(type) = 'true' OR (min(type) = 'integer' AND min(atom) = 1))
    )SQL", -1, &statement, nullptr);
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> query(statement, sqlite3_finalize);
    if (prepared != SQLITE_OK ||
        sqlite3_bind_text(statement, 1, bytes.data(), static_cast<int>(bytes.size()), SQLITE_STATIC) != SQLITE_OK) return {};
    int step;
    while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
        const std::string_view key(reinterpret_cast<const char*>(sqlite3_column_text(statement, 0)));
        if (key == "PortableJson") result.enabled = true;
        if (key == "FollowSaveFolderLink") result.followFolderLink = true;
        if (key == "CompanionSections") result.companionSections = true;
    }
    return step == SQLITE_DONE ? result : PortableSettings{};
}

inline PortableSettings ReadPortableSettings(const fs::path& settings) noexcept {
    try { return ParsePortableSettings(ReadSlot(OpenSlot(settings))); }
    catch (...) { return {}; }
}

inline PortableSettings ReadPortableSettingsFromMod(const fs::path& root) {
    const auto settings=root/L"settings.json";
    return ReadPortableSettings(GetFileAttributesW(settings.c_str())!=INVALID_FILE_ATTRIBUTES
        ?settings:root/L"portable-settings.txt");
}

inline void MigratePortableSettings(const fs::path& root) {
    const auto settings=root/L"settings.json",legacy=root/L"portable-settings.txt";
    if (GetFileAttributesW(settings.c_str())!=INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW(legacy.c_str())==INVALID_FILE_ATTRIBUTES) return;
    const auto bytes=ReadSlot(OpenSlot(legacy));
    Require(bytes.size()<=4096,"legacy settings are too large");
    const auto values=ParsePortableSettings(bytes);
    const auto literal=[](bool value){return value?"true":"false";};
    const auto document=std::string("{\n  \"PortableJson\": ")+literal(values.enabled)+
        ",\n  \"FollowSaveFolderLink\": "+literal(values.followFolderLink)+
        ",\n  \"CompanionSections\": "+literal(values.companionSections)+"\n}\n";
    Require(ReadSlot(OpenSlot(legacy))==bytes,"legacy settings changed during migration");
    // Create-only publication preserves both the old file and any settings the menu already wrote.
    try { Publish(settings,document,PublishMode::Create); }
    catch (...) { if (GetFileAttributesW(settings.c_str())==INVALID_FILE_ATTRIBUTES) throw; }
}

#ifdef RSSAVES_RUNESCHEMA_SETTINGS
// RSSaves: the options come from RuneSchema's settings.ini [rssaves] (RuneSchemaSettings.h).
PortableSettings ReadPortableSettings() noexcept;
#else
inline PortableSettings ReadPortableSettings() noexcept {
    try { return ReadPortableSettingsFromMod(PortableModRoot()); }
    catch (...) { return {}; }
}
#endif

inline void ExportPortable(const std::string& database, std::string_view bytes, const Document& current,
                           const PortableSettings& settings) {
    if (!settings.enabled) return;
    const auto folder = fs::u8path(database).parent_path();
    fs::create_directories(folder);
    const auto steam = PS::RSSavesRoot::LocalSaveCharactersDir(folder);
    MirrorPortable(folder, bytes, current, settings.followFolderLink, steam);
}
}
