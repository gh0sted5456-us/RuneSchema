#pragma once
// In-process Character & Save Editor engine for standalone Helpy.
// Ensures Vault -> Character & Saves works immediately offline (or while Dragonwilds runs without
// live Unreal authoring enabled), eliminating false "Authoring bridge unavailable" errors and
// integrating CrossPlatformSaveConverter for Steam/Epic <-> Game Pass transfers.

#include "Core/CharacterSaveEditor.h"
#include "Core/HelpyAuthoringProtocol.h"
#include "Core/HelpyGameProcess.h"
#include "Core/RuneSchemaDataRoot.h"
#include "CrossPlatformSaveConverter.h"
#include "RecoveryVaultFile.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::OfflineSaveEditor {
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace detail {

struct EditorState {
    std::mutex Mutex;
    uint64_t Generation = 1;
    uint64_t Revision = 1;
    uint64_t LastRequestId = 0;
    std::string LastOperation;
    std::string Status = "Offline Character & Save Editor ready.";
    Json LastResult = Json::object();

    fs::path OpenedPath;
    std::string OriginalText;
    PS::CharacterSaveEditor::Session Session;
    Json CachedChoices = Json::object();
};

inline EditorState& State() {
    static EditorState s;
    return s;
}

inline std::string ReadUtf8Save(const fs::path& path) {
    if (!path.has_extension()) {
        return PS::GamePassXavCodec::ReadWgsBlobShared(path, 16 * 1024 * 1024);
    }
    return PS::RSSavesWorldStore::ReadBinary(path, 16 * 1024 * 1024);
}

inline Json ParseSaveFile(const fs::path& path) {
    const auto raw = ReadUtf8Save(path);
    return Json::parse(raw.begin(), raw.end());
}

inline fs::path WriteVerifiedCopy(const fs::path& folder, std::string_view stemPrefix, const Json& doc) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::string base = PS::RSSavesWorldStore::SanitizeSlot(stemPrefix) + "-" + PS::RSSavesWorldStore::UtcStampCompact();
    fs::path dst = folder / PS::RSSavesWorldStore::Utf8ToWide(base + ".json");
    for (int i = 2; fs::exists(dst, ec) && i < 100; ++i)
        dst = folder / PS::RSSavesWorldStore::Utf8ToWide(base + "-" + std::to_string(i) + ".json");
    const std::string text = doc.dump(1, '\t');
    PS::RSSavesWorldStore::WriteAtomicVerified(dst, text);
    return dst;
}

inline const char* LoadoutSlotName(int slotIdx) noexcept {
    switch (slotIdx) {
    case 0: return "Head";
    case 1: return "Body";
    case 2: return "Legs";
    case 3: return "Cape";
    case 4: return "Trinket";
    case 5: return "Trinket2";
    case 6: return "HeldRight";
    case 7: return "HeldLeft";
    case 8: return "Ammo";
    case 9: return "CrossbowBolts";
    case 10: return "MagicAmmo1";
    case 11: return "FishingBait";
    default: return "Unknown slot";
    }
}

inline Json StandardXpThresholds99() {
    Json arr = Json::array();
    // Standard RuneScape-style cumulative XP curve for offline skill display & staging (levels 1..99)
    arr.push_back(0);
    double points = 0.0;
    for (int lvl = 1; lvl < 99; ++lvl) {
        points += std::floor(static_cast<double>(lvl) + 300.0 * std::pow(2.0, static_cast<double>(lvl) / 7.0));
        arr.push_back(static_cast<int64_t>(std::floor(points / 4.0)));
    }
    return arr;
}

inline std::string PrettySkillName(std::string_view rawId) {
    std::string s(rawId);
    const auto dot = s.find_last_of(".:/");
    if (dot != std::string::npos) s = s.substr(dot + 1);
    if (s.starts_with("DA_Skill_")) s = s.substr(9);
    else if (s.starts_with("Skill_")) s = s.substr(6);
    if (s.empty()) return std::string(rawId);
    return s;
}

inline Json BuildSkillsPayload(const Json& draft) {
    const Json thresholds = StandardXpThresholds99();
    Json items = Json::array();
    if (draft.contains("GameProgress") && draft["GameProgress"].is_object()
        && draft["GameProgress"].contains("Skills") && draft["GameProgress"]["Skills"].is_object()
        && draft["GameProgress"]["Skills"].contains("Skills") && draft["GameProgress"]["Skills"]["Skills"].is_array()) {
        for (const auto& sk : draft["GameProgress"]["Skills"]["Skills"]) {
            if (!sk.is_object()) continue;
            const std::string id = sk.value("Id", std::string{});
            const int64_t xp = sk.value("Xp", int64_t{0});
            if (id.empty()) continue;
            int level = 1;
            for (std::size_t i = 0; i < thresholds.size(); ++i) {
                if (xp >= thresholds[i].get<int64_t>()) level = static_cast<int>(i) + 1;
                else break;
            }
            items.push_back({
                {"Id", id},
                {"Name", PrettySkillName(id)},
                {"XP", xp},
                {"Level", level},
                {"MaxLevel", 99},
                {"Resolved", true}
            });
        }
    }
    return {{"Items", std::move(items)}, {"Thresholds", thresholds}};
}

inline Json BuildAppearanceChoices(const Json& currentDraft) {
    std::map<std::string, std::set<std::string>> rowsByField;
    for (const auto& f : PS::CharacterWorkbench::Fields) {
        rowsByField[f.Key] = {};
    }
    rowsByField["FacialHairPreset"].insert("M_A_PresetNone");
    rowsByField["FacialHairPreset"].insert("F_A_PresetNone");

    const auto harvestDoc = [&](const Json& doc) {
        try {
            const auto& app = PS::CharacterWorkbench::Appearance(doc);
            for (const auto& f : PS::CharacterWorkbench::Fields) {
                if (app.contains(f.Key) && app[f.Key].is_object() && app[f.Key].contains("rowName") && app[f.Key]["rowName"].is_string()) {
                    const auto r = app[f.Key]["rowName"].get<std::string>();
                    if (PS::CharacterWorkbench::Identifier(r)) rowsByField[f.Key].insert(r);
                }
            }
        } catch (...) {}
    };
    harvestDoc(currentDraft);
    for (const auto& entry : PS::CrossPlatformSaveConverter::DiscoverCharacters()) {
        try {
            const auto raw = PS::CrossPlatformSaveConverter::ReadCharacterJson(entry);
            harvestDoc(Json::parse(raw.begin(), raw.end(), nullptr, false));
        } catch (...) {}
    }

    Json fields = Json::array();
    for (const auto& f : PS::CharacterWorkbench::Fields) {
        Json rArr = Json::array();
        for (const auto& r : rowsByField[f.Key]) rArr.push_back(r);
        fields.push_back({{"Key", f.Key}, {"Label", f.Label}, {"Rows", std::move(rArr)}});
    }
    return {{"Fields", std::move(fields)}, {"Swatches", Json::object()}};
}

inline void ResolveInventoryRowsOffline(Json& rows) {
    if (!rows.is_array()) return;
    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
    const auto catalog = PS::RecoveryVaultFile::LoadPersistenceCatalog(root);
    for (auto& row : rows) {
        if (!row.is_object()) continue;
        const std::string pid = row.value("PersistenceID", std::string{});
        if (pid.empty()) continue;
        const auto it = catalog.find(pid);
        if (it == catalog.end()) continue;
        const auto& rec = it->second;
        if (!rec.Name.empty()) row["DisplayName"] = rec.Name;
        if (!rec.AssetPath.empty()) row["AssetPath"] = rec.AssetPath;
        if (!rec.IconPath.empty()) row["Icon"] = rec.IconPath;
        if (!rec.ModName.empty()) {
            row["SourceName"] = rec.ModName;
            row["Origin"] = rec.ModName;
        }
        if (!rec.Category.empty()) row["Category"] = rec.Category;
        row["MaxStackSize"] = 9999;
    }
}

inline fs::path SectionBackupFolder(const std::string& guid) {
    return PS::RuneSchemaData::CharacterCopiesDirectory() / PS::RSSavesWorldStore::Utf8ToWide(guid) / L"sections";
}

inline Json ListSectionBackups(const std::string& guid) {
    Json rows = Json::array();
    const auto folder = SectionBackupFolder(guid);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return rows;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(folder, ec)) {
        if (e.is_regular_file(ec) && e.path().extension() == L".json") files.push_back(e.path());
    }
    std::sort(files.begin(), files.end(), std::greater<>());
    for (const auto& f : files) {
        if (rows.size() >= 64) break;
        try {
            const auto backup = ParseSaveFile(f);
            const auto sections = PS::J4SSections::ReadBackup(backup, guid);
            Json owners = Json::array();
            for (const auto& [owner, entry] : sections.items()) {
                owners.push_back({
                    {"Owner", owner},
                    {"Schema", entry[0]},
                    {"Revision", entry[1]},
                    {"Bytes", entry[2].get_ref<const std::string&>().size() / 2}
                });
            }
            rows.push_back({
                {"File", PS::RSSavesWorldStore::WideToUtf8(f.filename().wstring())},
                {"CreatedAt", backup.value("createdAt", std::string{})},
                {"Sections", std::move(owners)}
            });
        } catch (...) {
            rows.push_back({{"File", PS::RSSavesWorldStore::WideToUtf8(f.filename().wstring())}, {"Damaged", true}});
        }
    }
    return rows;
}

inline Json ExecuteSaveEditorOp(EditorState& st, const std::string& op, const Json& args) {
    if (op == "SaveEditorList") {
        Json files = Json::array();
        Json warnings = Json::array();
        const auto discovered = PS::CrossPlatformSaveConverter::DiscoverCharacters();
        for (const auto& c : discovered) {
            const bool gp = (c.SourcePlatform == PS::CrossPlatformSaveConverter::Platform::GamePass);
            std::string guidUpper = c.CharacterGuid;
            for (char& ch : guidUpper) if (ch >= 'a' && ch <= 'f') ch = static_cast<char>(ch - 'a' + 'A');
            files.push_back({
                {"Name", c.CharacterName},
                {"FileName", PS::RSSavesWorldStore::WideToUtf8(c.SourceFile.filename().wstring())},
                {"Path", PS::RSSavesWorldStore::WideToUtf8(c.SourceFile.wstring())},
                {"Storage", c.StorageNote},
                {"Provider", gp ? "GamePass" : "SteamEpic"},
                {"CharacterGuid", guidUpper}
            });
        }
        // Also include profile copies (snapshots / exports)
        try {
            const auto profileRoot = PS::RuneSchemaData::CharacterCopiesDirectory();
            std::error_code ec;
            if (fs::is_directory(profileRoot, ec)) {
                for (const auto& charDir : fs::directory_iterator(profileRoot, ec)) {
                    if (!charDir.is_directory(ec)) continue;
                    const auto guidFolder = PS::CharacterSaveEditor::Guid(PS::RSSavesWorldStore::WideToUtf8(charDir.path().filename().wstring()));
                    if (guidFolder.empty()) continue;
                    for (const wchar_t* sub : {L"snapshots", L"exports"}) {
                        const auto subDir = charDir.path() / sub;
                        if (!fs::is_directory(subDir, ec)) continue;
                        std::vector<std::pair<fs::file_time_type, fs::path>> copies;
                        for (const auto& cp : fs::directory_iterator(subDir, ec)) {
                            if (cp.is_regular_file(ec) && cp.path().extension() == L".json")
                                copies.emplace_back(cp.last_write_time(ec), cp.path());
                        }
                        std::sort(copies.begin(), copies.end(), std::greater<>());
                        std::size_t shown = 0;
                        for (const auto& [t, p] : copies) {
                            if (++shown > 3 || files.size() >= 512) break;
                            std::string name = PS::RSSavesWorldStore::WideToUtf8(p.stem().wstring());
                            try {
                                const auto doc = ParseSaveFile(p);
                                if (doc.contains("meta_data") && doc["meta_data"].is_object()) {
                                    const auto nm = doc["meta_data"].value("char_name", std::string{});
                                    if (!nm.empty()) name = nm + " (copy)";
                                }
                            } catch (...) {}
                            files.push_back({
                                {"Name", name},
                                {"FileName", PS::RSSavesWorldStore::WideToUtf8(p.filename().wstring())},
                                {"Path", PS::RSSavesWorldStore::WideToUtf8(p.wstring())},
                                {"Storage", "RuneSchema profile copy"},
                                {"Provider", "Profile"},
                                {"CharacterGuid", guidFolder}
                            });
                        }
                    }
                }
            }
        } catch (...) {}

        return {
            {"Files", std::move(files)},
            {"Mods", Json::array()},
            {"Warnings", std::move(warnings)},
            {"Runtime", "Helpy Offline Save Engine"},
            {"AttachAvailable", false},
            {"Status", "Steam/Epic and Xbox/Game Pass character saves ready for offline inspection, copy-editing, and cross-platform conversion."}
        };
    }

    if (op == "SaveEditorOpen") {
        st.Session.Reset();
        st.CachedChoices = Json::object();
        const bool copyOnly = args.value("CopyOnly", false);
        if (!args.value("Offline", false) && !copyOnly)
            throw std::runtime_error("Open an isolated copy or confirm this character is offline");
        const std::string pathText = args.at("Path").get<std::string>();
        fs::path path = fs::u8path(pathText);
        std::error_code ec;
        if (!fs::is_regular_file(path, ec))
            throw std::runtime_error("Selected character save file does not exist");
        const bool xbox = path.extension() != L".json";
        const std::string rawText = ReadUtf8Save(path);
        const Json source = Json::parse(rawText.begin(), rawText.end());
        PS::CharacterSaveEditor::RequireCharacter(source);
        const std::string guid = PS::CharacterSaveEditor::Identity(source);
        if (guid.empty()) throw std::runtime_error("Character GUID is missing from save");
        if (args.contains("CharacterGuid")) {
            const auto expected = PS::CharacterSaveEditor::Guid(args.at("CharacterGuid"));
            if (!expected.empty() && guid != expected)
                throw std::runtime_error("Selected save does not match requested character GUID");
        }
        const std::string originalPath = PS::RSSavesWorldStore::WideToUtf8(path.wstring());
        if (xbox || copyOnly) {
            const auto snapDir = PS::RuneSchemaData::CharacterCopiesDirectory() / PS::RSSavesWorldStore::Utf8ToWide(guid) / L"snapshots";
            path = WriteVerifiedCopy(snapDir, xbox ? "xbox-character" : "character", source);
        }
        st.OpenedPath = path;
        const std::string reopenRawText = ReadUtf8Save(path);
        const Json reopened = Json::parse(reopenRawText.begin(), reopenRawText.end());
        st.Session.Open(reopened);
        std::string().swap(st.OriginalText);
        auto res = st.Session.Browse();
        res["Path"] = PS::RSSavesWorldStore::WideToUtf8(path.wstring());
        res["OriginalPath"] = originalPath;
        res["CopyOnly"] = xbox || copyOnly;
        res["Format"] = "Native character JSON";
        res["Status"] = "Saved snapshot opened offline. Edits stage safely in memory until exported.";
        return res;
    }

    if (op == "SaveEditorClose") {
        st.Session.Reset();
        st.OpenedPath.clear();
        std::string().swap(st.OriginalText);
        st.CachedChoices = Json::object();
        return {{"Status", "Draft discarded. Original save unchanged."}};
    }

    if (!st.Session.Ready()) throw std::runtime_error("Open a character copy first");
    const Json& currentSource = st.Session.Original();

    if (op == "SaveEditorAppearance" || op == "SaveEditorAppearanceSet" || op == "SaveEditorRename") {
        if (st.CachedChoices.empty()) st.CachedChoices = BuildAppearanceChoices(st.Session.Draft());
        if (op == "SaveEditorAppearanceSet") {
            const std::string field = args.at("Field").get<std::string>();
            const std::string selected = args.at("Row").get<std::string>();
            std::map<std::string, std::set<std::string>> verified;
            for (const auto& ch : st.CachedChoices.at("Fields")) {
                for (const auto& r : ch.at("Rows")) verified[ch.at("Key").get<std::string>()].insert(r.get<std::string>());
            }
            verified[field].insert(selected);
            st.Session.SetAppearanceBatch({{field, selected}}, args.at("Revision").get<uint64_t>(), verified);
        }
        if (op == "SaveEditorRename") {
            st.Session.Rename(args.at("Name").get<std::string>(), args.at("Revision").get<uint64_t>());
        }
        auto res = st.Session.Appearance();
        res["Choices"] = st.CachedChoices;
        res["Status"] = "Appearance / character name changes staged in draft. Review & export to save a copy.";
        return res;
    }

    if (op == "SaveEditorSkills" || op == "SaveEditorSkillSet") {
        auto res = BuildSkillsPayload(st.Session.Draft());
        if (op == "SaveEditorSkillSet") {
            const std::string id = args.at("Id").get<std::string>();
            const int level = args.at("Level").get<int>();
            st.Session.SetSkillLevel(id, level, args.at("Revision").get<uint64_t>(), res.at("Thresholds"), 99);
            res = BuildSkillsPayload(st.Session.Draft());
        }
        res["Revision"] = st.Session.Revision();
        return res;
    }

    if (op == "SaveEditorStack") {
        const std::string pointer = args.at("Pointer").get<std::string>();
        st.Session.SetCount(pointer, args.at("Count").get<int64_t>(), args.at("Revision").get<uint64_t>(), 9999);
    }
    if (op == "SaveEditorRemoveItems") {
        st.Session.RemoveItems(args.at("Pointers"), args.at("Revision").get<uint64_t>(), args.value("Confirm", false));
    }
    if (op == "SaveEditorAddItem") {
        throw std::runtime_error("Adding brand-new Unreal ItemData records requires the game running (or use Vault & Recovery to transfer items offline between characters and Vault boxes).");
    }
    if (op == "SaveEditorInventory" || op == "SaveEditorStack" || op == "SaveEditorRemoveItems") {
        auto res = st.Session.Inventory(args.value("Offset", size_t{}));
        ResolveInventoryRowsOffline(res["Items"]);
        for (auto& row : res["Items"]) {
            const int slot = std::stoi(row.at("Slot").get<std::string>());
            row["Group"] = row.at("Container") == "PersonalInventory"
                ? "Personal storage"
                : (slot < 8 ? "Quick slots" : PS::CharacterWorkbench::InventoryGroup(row));
        }
        auto loadout = st.Session.Loadout();
        ResolveInventoryRowsOffline(loadout);
        for (auto& row : loadout) {
            row["Location"] = LoadoutSlotName(row.value("LoadoutSlot", -1));
        }
        res["Loadout"] = std::move(loadout);
        res["Coverage"] = "Offline saved inventory resolved via Helpy's Vault Persistence Ledger.";
        return res;
    }

    if (op == "SaveEditorBrowse") {
        return st.Session.Browse(args.value("Pointer", std::string{}), args.value("Offset", size_t{}));
    }
    if (op == "SaveEditorSet") {
        const std::string pointer = args.value("Pointer", std::string{});
        st.Session.Set(pointer, args.at("Value"), args.at("Revision").get<uint64_t>());
        const auto parent = pointer.substr(0, pointer.find_last_of('/'));
        auto res = st.Session.Browse(parent);
        res["Status"] = "Field edit staged in draft. Review & export to keep it.";
        return res;
    }
    if (op == "SaveEditorPreview") {
        return st.Session.Preview(currentSource);
    }
    if (op == "SaveEditorExport") {
        const auto doc = st.Session.Consume(currentSource, args.at("Token").get<std::string>(), args.value("Confirm", false));
        const auto guid = st.Session.CharacterGuid();
        const auto outDir = PS::RuneSchemaData::CharacterCopiesDirectory() / PS::RSSavesWorldStore::Utf8ToWide(guid) / L"exports";
        const auto written = WriteVerifiedCopy(outDir, "edited", doc);
        // Re-anchor session to exported copy so user can immediately transfer it to Steam or Game Pass!
        st.OpenedPath = written;
        std::string().swap(st.OriginalText);
        st.Session.Open(doc);
        return {
            {"File", PS::RSSavesWorldStore::WideToUtf8(written.wstring())},
            {"Status", "Exported verified character copy (" + PS::RSSavesWorldStore::WideToUtf8(written.filename().wstring()) + "). You can now convert/send it to Steam or Game Pass on the Save data tab."}
        };
    }

    if (op == "SaveEditorSections" || op == "SaveEditorSectionBackup" || op == "SaveEditorSectionRestore" || op == "SaveEditorSectionClean") {
        const auto guid = st.Session.CharacterGuid();
        std::string statusMsg;
        Json changed = Json::array();
        const auto parseOwners = [&]() {
            std::vector<std::string> out;
            for (const auto& o : args.at("Owners")) {
                const auto s = o.get<std::string>();
                if (!PS::J4SSections::ValidOwner(s)) throw std::runtime_error("Invalid section owner");
                out.push_back(s);
            }
            return out;
        };
        if (op == "SaveEditorSectionBackup") {
            const auto owners = parseOwners();
            const auto& draft = st.Session.Draft();
            const std::string cname = draft.contains("meta_data") && draft["meta_data"].is_object()
                ? draft["meta_data"].value("char_name", std::string{}) : std::string{};
            const std::string stamp = PS::RSSavesWorldStore::UtcStampIso();
            const auto backup = PS::J4SSections::Backup(draft, guid, cname, owners, stamp);
            const auto folder = SectionBackupFolder(guid);
            const auto written = WriteVerifiedCopy(folder, PS::J4SSections::BackupName(stamp, owners.size()), backup);
            statusMsg = "Backed up " + std::to_string(owners.size()) + " section(s) to " + PS::RSSavesWorldStore::WideToUtf8(written.filename().wstring()) + ".";
        } else if (op == "SaveEditorSectionRestore") {
            const auto fileName = args.at("File").get<std::string>();
            if (fileName.empty() || fileName.find_first_of("/\\:") != std::string::npos || !fileName.ends_with(".json"))
                throw std::runtime_error("Choose a listed section backup");
            const auto backupDoc = ParseSaveFile(SectionBackupFolder(guid) / PS::RSSavesWorldStore::Utf8ToWide(fileName));
            const auto sections = PS::J4SSections::ReadBackup(backupDoc, guid);
            const auto owners = parseOwners();
            Json changes = Json::object();
            for (const auto& owner : owners) {
                if (!sections.contains(owner)) throw std::runtime_error("Backup does not contain " + owner);
                auto entry = sections.at(owner);
                int64_t floor = entry[1].get<int64_t>();
                if (const auto cur = PS::J4SSections::Entry(st.Session.Draft(), owner))
                    floor = (std::max)(floor, (*cur)[1].get<int64_t>());
                entry[1] = floor + 1;
                changes[owner] = entry;
                changed.push_back(owner);
            }
            st.Session.SetSections(changes, args.at("Revision").get<uint64_t>());
            statusMsg = "Restored " + std::to_string(owners.size()) + " section(s) into the draft. Export to keep it.";
        } else if (op == "SaveEditorSectionClean") {
            const auto owners = parseOwners();
            Json changes = Json::object();
            for (const auto& owner : owners) {
                changes[owner] = nullptr;
                changed.push_back(owner);
            }
            st.Session.SetSections(changes, args.at("Revision").get<uint64_t>());
            statusMsg = "Removed " + std::to_string(owners.size()) + " section(s) from the draft. Export to keep it.";
        }

        const auto& current = st.Session.Draft();
        Json rows = Json::array();
        for (const auto& row : PS::J4SSections::List(current)) {
            rows.push_back({
                {"Owner", row.Owner},
                {"Schema", row.Schema},
                {"Revision", row.Revision},
                {"Bytes", row.Bytes},
                {"Valid", row.Valid},
                {"InSave", true},
                {"StoredRevision", int64_t{0}}
            });
        }
        const auto env = current.contains(PS::J4SSections::Envelope) && current[std::string(PS::J4SSections::Envelope)].is_object()
            ? current[std::string(PS::J4SSections::Envelope)] : Json::object();
        return {
            {"Sections", std::move(rows)},
            {"Backups", ListSectionBackups(guid)},
            {"Store", "offline"},
            {"StoreAvailable", false},
            {"Mods", env.value("mods", Json::object())},
            {"CharacterGuid", guid},
            {"Revision", st.Session.Revision()},
            {"Changed", std::move(changed)},
            {"Status", statusMsg}
        };
    }

    if (op == "SaveEditorTransfer") {
        if (st.Session.Draft() != st.Session.Original())
            throw std::runtime_error("Click 'Review & export' above to export your staged edits before converting/sending this character.");
        const std::string target = args.at("Target").get<std::string>();
        const bool replace = args.value("Replace", false);
        const std::string rawJson = st.Session.Original().dump(1, '\t');
        const auto res = (target == "Steam")
            ? PS::CrossPlatformSaveConverter::ConvertCharacterToSteam(rawJson, replace, HelpyGameProcess::GameStopped)
            : PS::CrossPlatformSaveConverter::ConvertCharacterToGamePass(rawJson, replace, HelpyGameProcess::GameStopped);
        if (res.NeedsConfirm) {
            return {
                {"NeedsConfirm", true},
                {"Target", target},
                {"Existing", res.ExistingName},
                {"Status", res.Message}
            };
        }
        return {
            {"File", PS::RSSavesWorldStore::WideToUtf8(res.OutputFile.wstring())},
            {"Status", res.Message}
        };
    }

    throw std::runtime_error("Operation '" + op + "' requires a live Dragonwilds game session.");
}

} // namespace detail

inline bool IsSaveEditorOperation(std::string_view op) noexcept {
    return op.starts_with("SaveEditor");
}

inline Json Snapshot() {
    auto& st = detail::State();
    std::lock_guard lock(st.Mutex);
    return {
        {"Enabled", true},
        {"Ready", true},
        {"Active", true},
        {"OfflineFallback", true},
        {"Busy", false},
        {"Generation", st.Generation},
        {"Revision", st.Revision},
        {"RequestId", st.LastRequestId},
        {"Operation", st.LastOperation},
        {"Status", st.Status},
        {"Result", st.LastResult},
        {"History", Json::array()}
    };
}

inline Json Submit(const Json& validatedRequest) {
    auto& st = detail::State();
    std::lock_guard lock(st.Mutex);
    const uint64_t reqId = validatedRequest.at("RequestId").get<uint64_t>();
    const std::string op = validatedRequest.at("Operation").get<std::string>();
    const Json& args = validatedRequest.at("Arguments");
    try {
        st.LastResult = detail::ExecuteSaveEditorOp(st, op, args);
        st.Status = st.LastResult.value("Status", std::string("Completed offline."));
    } catch (const std::exception& e) {
        st.LastResult = {{"Error", e.what()}, {"Status", e.what()}};
        st.Status = e.what();
    }
    st.LastRequestId = reqId;
    st.LastOperation = op;
    ++st.Revision;
    return {{"Accepted", true}};
}

inline void TrimMemory(bool hidden) noexcept {
    auto& st = detail::State();
    std::lock_guard lock(st.Mutex);
    std::string().swap(st.OriginalText);
    if (hidden) {
        st.CachedChoices = Json::object();
        if (!st.Session.Ready()) {
            st.LastResult = Json::object();
        } else if (st.Session.Draft() == st.Session.Original()) {
            st.Session.Reset();
            st.OpenedPath.clear();
            st.LastResult = Json::object();
        }
    }
}

} // namespace PS::OfflineSaveEditor
