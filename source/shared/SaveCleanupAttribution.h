#pragma once
// Diagnostic-only item, skill, recipe, quest, spell, journal, and world-building ownership
// attribution + persistent cleanup receipt history so Save & World Cleanup clearly explain
// which specific items/buildings/records were affected or removed and which mod owned them.
// Authority note: NEVER consulted to decide whether a record is valid, retained, or pruned.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace PS::SaveCleanupAttribution {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr std::size_t MaxCatalogEntries = 65536;
inline constexpr std::size_t MaxHistoryEvents = 100;
inline constexpr std::size_t MaxItemsPerEvent = 512;
inline constexpr std::size_t MaxFileBytes = 16 * 1024 * 1024;
inline constexpr const char* UnknownModLabel = "Unknown mod (unindexed ID)";

struct CatalogEntry {
    std::string Id;
    std::string Mod;
    std::string Name;
    std::string Kind;
    std::string Source;
};

struct Catalog {
    std::unordered_map<std::string, CatalogEntry> Entries;
    bool Empty() const noexcept { return Entries.empty(); }
};

struct AffectedItem {
    std::string Kind;
    std::string Id;
    std::string Name;
    std::string Mod;
    std::string Slot;
    std::int64_t Count = 1;
    std::int64_t Xp = -1;
    bool KeptForRestore = false;
};

struct CleanupReceiptEvent {
    std::string TimestampUtc;
    std::string Scope;      // "Character" or "World"
    std::string TargetId;   // Character GUID or World slot
    std::string TargetName; // Character name or World name
    std::string Runtime;    // steam / gamepass / epic / server
    std::string BackupRef;
    std::size_t TotalRemoved = 0;
    bool KeptByRSSaves = false;
    std::map<std::string, std::size_t> ModCounts;
    std::vector<AffectedItem> Items;
};

inline std::mutex& FileMutex() {
    static std::mutex m;
    return m;
}

inline std::string NowUtcIso() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &tt);
#else
    gmtime_r(&tt, &utc);
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
        utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
    return buf;
}

inline fs::path ResolveRSSavesRootDir() {
#ifdef _WIN32
    if (const wchar_t* overrideRoot = _wgetenv(L"RUNESCHEMA_RSSAVES_ROOT"); overrideRoot && *overrideRoot) {
        fs::path p(overrideRoot);
        if (p.is_absolute()) return p;
    }
    if (const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA"); localAppData && *localAppData) {
        fs::path p(localAppData);
        if (p.is_absolute()) return p / L"RSDragonwilds" / L"RuneSchema" / L"RSSaves";
    }
#endif
    return {};
}

inline fs::path DefaultCleanupDir(bool create = false) {
    const auto base = ResolveRSSavesRootDir();
    if (base.empty()) return {};
    const auto dir = base / L"cleanup";
    if (create) {
        std::error_code ec;
        fs::create_directories(dir, ec);
    }
    return dir;
}

inline fs::path DefaultCatalogPath(bool createDir = false) {
    const auto dir = DefaultCleanupDir(createDir);
    return dir.empty() ? fs::path{} : (dir / L"attribution-catalog.json");
}

inline fs::path DefaultHistoryPath(bool createDir = false) {
    const auto dir = DefaultCleanupDir(createDir);
    return dir.empty() ? fs::path{} : (dir / L"cleanup-history.json");
}

inline std::string LowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

inline bool ValidModToken(std::string_view token) {
    if (token.empty() || token.size() > 128) return false;
    for (unsigned char c : token) {
        if (c < 32 || c == 127 || c == '[' || c == ']' || c == '/' || c == '\\' || c == ':')
            return false;
    }
    return true;
}

inline bool IsStockMountOrNamespace(std::string_view token) {
    const auto low = LowerAscii(token);
    static constexpr std::array<std::string_view, 44> stock{{
        "game", "script", "engine", "dominion", "minimapplugin", "niagara", "paper2d", "umg",
        "temp", "audiomodulation", "chaos", "controlrig", "enhancedinput", "gltfexporter",
        "landmass", "metasound", "moviescene", "spud", "water", "runeschema",
        "runeschemanetworking", "runeschemaquestitems", "runeschemaregionbridge", "runeschemamountbridge",
        "skill", "skills", "item", "items", "location", "quest", "quests", "recipe", "recipes",
        "spell", "spells", "difficulty", "building", "buildings", "journal", "lore", "equipment",
        "mount", "mounts", "mountdataasset"
    }};
    return std::find(stock.begin(), stock.end(), low) != stock.end();
}

inline std::string HumanizeAssetLeaf(std::string_view rawPathOrId) {
    if (rawPathOrId.empty()) return {};
    std::string_view leaf = rawPathOrId;
    if (const auto slash = leaf.rfind('/'); slash != std::string_view::npos)
        leaf = leaf.substr(slash + 1);
    if (const auto dot = leaf.find('.'); dot != std::string_view::npos && dot > 0)
        leaf = leaf.substr(0, dot);
    std::string s(leaf);
    for (const char* prefix : {"DA_Item_", "DA_Consumable_", "DA_Weapon_", "DA_Armor_", "DA_Ammo_",
                               "DA_Build_", "DA_Building_", "DA_Recipe_", "DA_Spell_", "DA_Mount_", "DA_", "BP_",
                               "ITEM_MountUnlock_", "ITEM_", "REC_", "BLD_"}) {
        const std::string_view pv(prefix);
        if (s.size() > pv.size() && LowerAscii(std::string_view(s).substr(0, pv.size())) == LowerAscii(pv)) {
            s.erase(0, pv.size());
            break;
        }
    }
    for (char& ch : s) {
        if (ch == '_') ch = ' ';
    }
    return s;
}

// Extracts owning mod name from cooked asset paths (/Game/Mods/<Mod>/..., /Game/RuneSchema/<Mod>/...,
// /<CustomMount>/...) or namespaced identifiers (<Mod>.<Id>, <Mod>:<Id>). Returns empty if stock/ambiguous.
inline std::string InferModFromPathOrId(std::string_view raw) {
    if (raw.empty()) return {};
    if (raw.starts_with('/')) {
        std::vector<std::string_view> parts;
        std::size_t pos = 1;
        while (pos < raw.size() && parts.size() < 6) {
            const auto next = raw.find('/', pos);
            const auto seg = (next == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, next - pos);
            if (!seg.empty()) {
                const auto dot = seg.find('.');
                parts.push_back(dot == std::string_view::npos ? seg : seg.substr(0, dot));
            }
            if (next == std::string_view::npos) break;
            pos = next + 1;
        }
        if (parts.size() >= 3 && LowerAscii(parts[0]) == "game"
            && (LowerAscii(parts[1]) == "mods" || LowerAscii(parts[1]) == "runeschema")) {
            if (ValidModToken(parts[2]) && !IsStockMountOrNamespace(parts[2]))
                return std::string(parts[2]);
        }
        if (!parts.empty() && ValidModToken(parts[0]) && !IsStockMountOrNamespace(parts[0])) {
            return std::string(parts[0]);
        }
        return {};
    }
    for (char sep : {':', '.'}) {
        const auto pos = raw.find(sep);
        if (pos != std::string_view::npos && pos >= 2 && pos + 1 < raw.size()) {
            const auto prefix = raw.substr(0, pos);
            if (ValidModToken(prefix) && !IsStockMountOrNamespace(prefix)) {
                // Require at least one letter so numeric indices don't match
                const bool hasAlpha = std::any_of(prefix.begin(), prefix.end(),
                    [](unsigned char c) { return std::isalpha(c) != 0; });
                if (hasAlpha) return std::string(prefix);
            }
        }
    }
    return {};
}

inline std::string ReadTextFileBounded(const fs::path& path, std::size_t maxBytes = MaxFileBytes) {
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(path, ec) || ec) return {};
    const auto sz = fs::file_size(path, ec);
    if (ec || sz == 0 || sz > maxBytes) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

inline bool WriteTextFileAtomic(const fs::path& path, const std::string& content) {
    if (path.empty()) return false;
    try {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        const fs::path tmp(path.wstring() + L".incoming");
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.flush();
            if (!out) return false;
        }
        fs::rename(tmp, path, ec);
        if (ec) {
            std::error_code ignored;
            fs::remove(tmp, ignored);
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

inline Catalog LoadCatalog(const fs::path& catalogPath = DefaultCatalogPath(false)) {
    Catalog cat;
    std::lock_guard lock(FileMutex());
    const auto raw = ReadTextFileBounded(catalogPath);
    if (raw.empty()) return cat;
    const auto doc = Json::parse(raw, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("Entries") || !doc["Entries"].is_object())
        return cat;
    cat.Entries.reserve(std::min<std::size_t>(doc["Entries"].size(), MaxCatalogEntries));
    for (const auto& [id, val] : doc["Entries"].items()) {
        if (id.empty() || !val.is_object() || cat.Entries.size() >= MaxCatalogEntries) continue;
        CatalogEntry entry;
        entry.Id = id;
        entry.Mod = val.value("Mod", std::string{});
        entry.Name = val.value("Name", std::string{});
        entry.Kind = val.value("Kind", std::string{});
        entry.Source = val.value("Source", std::string{});
        if (!entry.Mod.empty()) cat.Entries.emplace(id, std::move(entry));
    }
    return cat;
}

inline bool SaveMergedCatalogEntries(const std::vector<CatalogEntry>& incoming,
                                     const fs::path& catalogPath = DefaultCatalogPath(true)) {
    if (incoming.empty() || catalogPath.empty()) return false;
    std::lock_guard lock(FileMutex());
    Json doc = Json{{"Format", "RuneSchemaCleanupAttributionCatalog"}, {"Version", 1}, {"Entries", Json::object()}};
    if (const auto existingRaw = ReadTextFileBounded(catalogPath); !existingRaw.empty()) {
        auto parsed = Json::parse(existingRaw, nullptr, false);
        if (!parsed.is_discarded() && parsed.is_object() && parsed.contains("Entries") && parsed["Entries"].is_object()) {
            doc = std::move(parsed);
        }
    }
    auto& entries = doc["Entries"];
    bool changed = false;
    for (const auto& item : incoming) {
        if (item.Id.empty() || item.Id.size() > 256 || !ValidModToken(item.Mod)
            || IsStockMountOrNamespace(item.Mod)) {
            continue;
        }
        if (!entries.contains(item.Id) && entries.size() >= MaxCatalogEntries) continue;
        Json next = {{"Mod", item.Mod}};
        if (!item.Name.empty()) next["Name"] = item.Name.substr(0, 256);
        else if (entries.contains(item.Id) && entries[item.Id].contains("Name"))
            next["Name"] = entries[item.Id]["Name"];
        if (!item.Kind.empty()) next["Kind"] = item.Kind.substr(0, 64);
        else if (entries.contains(item.Id) && entries[item.Id].contains("Kind"))
            next["Kind"] = entries[item.Id]["Kind"];
        if (!item.Source.empty()) next["Source"] = item.Source.substr(0, 512);
        else if (entries.contains(item.Id) && entries[item.Id].contains("Source"))
            next["Source"] = entries[item.Id]["Source"];
        if (!entries.contains(item.Id) || entries[item.Id] != next) {
            entries[item.Id] = std::move(next);
            changed = true;
        }
    }
    if (!changed) return true;
    doc["UpdatedUtc"] = NowUtcIso();
    return WriteTextFileAtomic(catalogPath, doc.dump(2));
}

inline std::string PickReadableName(const Json& obj) {
    if (!obj.is_object()) return {};
    for (const char* key : {"DisplayName", "Name", "Title", "Label", "InternalName"}) {
        const auto it = obj.find(key);
        if (it == obj.end()) continue;
        if (it->is_string() && !it->get_ref<const std::string&>().empty()) {
            return it->get<std::string>();
        }
        if (it->is_object()) {
            for (const char* sub : {"SourceString", "Text", "Default"}) {
                if (it->contains(sub) && (*it)[sub].is_string() && !(*it)[sub].get_ref<const std::string&>().empty())
                    return (*it)[sub].get<std::string>();
            }
        }
    }
    if (obj.contains("Properties") && obj["Properties"].is_object()) {
        const auto nested = PickReadableName(obj["Properties"]);
        if (!nested.empty()) return nested;
    }
    return {};
}

inline std::string ClassifyLoaderFolder(const std::string& relLower) {
    if (relLower.find("buildings/") != std::string::npos) return "Building";
    if (relLower.find("recipes/") != std::string::npos) return "Recipe";
    if (relLower.find("skills/") != std::string::npos) return "Skill";
    if (relLower.find("quests/") != std::string::npos) return "Quest";
    if (relLower.find("spells/") != std::string::npos) return "Spell";
    if (relLower.find("journal/") != std::string::npos || relLower.find("lore/") != std::string::npos) return "Journal";
    if (relLower.find("mounts/") != std::string::npos) return "Mount";
    if (relLower.find("equipment/") != std::string::npos || relLower.find("assets/") != std::string::npos) return "Item";
    return "Record";
}

inline void CollectFromJsonValue(const Json& val, const std::string& modName,
                                 const std::string& relSource, const std::string& folderKind,
                                 std::vector<CatalogEntry>& out, std::size_t& visited) {
    if (++visited > 500000 || out.size() >= MaxCatalogEntries) return;
    if (val.is_object()) {
        const std::string readable = PickReadableName(val);
        const auto addEntry = [&](const std::string& id, const std::string& kind) {
            if (id.empty() || id.size() > 256) return;
            out.push_back(CatalogEntry{
                id, modName,
                readable.empty() ? HumanizeAssetLeaf(id) : readable,
                kind, relSource
            });
        };
        if (val.contains("PersistenceID") && val["PersistenceID"].is_string()) {
            addEntry(val["PersistenceID"].get<std::string>(), folderKind);
        }
        if (folderKind == "Skill") {
            for (const char* k : {"SkillId", "Id"}) {
                if (val.contains(k) && val[k].is_string()) addEntry(val[k].get<std::string>(), "Skill");
            }
        } else if (folderKind == "Quest") {
            for (const char* k : {"QuestId", "Id"}) {
                if (val.contains(k) && val[k].is_string()) addEntry(val[k].get<std::string>(), "Quest");
            }
        } else if (folderKind == "Journal") {
            for (const char* k : {"EntryId", "JournalId", "Id"}) {
                if (val.contains(k) && val[k].is_string()) addEntry(val[k].get<std::string>(), "Journal");
            }
        } else if (folderKind == "Spell") {
            for (const char* k : {"SpellId", "Id"}) {
                if (val.contains(k) && val[k].is_string()) addEntry(val[k].get<std::string>(), "Spell");
            }
        } else if (folderKind == "Mount") {
            if (val.contains("NewMounts") && val["NewMounts"].is_object()) {
                for (const auto& [mk, mv] : val["NewMounts"].items()) {
                    if (mk.starts_with('$') || !mv.is_object()) continue;
                    const std::string assetName = (mk.size() >= 9 && LowerAscii(std::string_view(mk).substr(0, 9)) == "da_mount_")
                        ? ("DA_Mount_" + mk.substr(9))
                        : ("DA_Mount_" + mk);
                    const std::string childName = PickReadableName(mv);
                    out.push_back(CatalogEntry{
                        "MountDataAsset:" + assetName, modName,
                        childName.empty() ? HumanizeAssetLeaf(assetName) : childName, "Mount", relSource
                    });
                }
            }
            if (val.contains("Mounts") && val["Mounts"].is_object()) {
                for (const auto& [mp, mv] : val["Mounts"].items()) {
                    if (mp.starts_with('$') || !mv.is_object()) continue;
                    const auto dot = mp.rfind('.');
                    const std::string assetName = (dot == std::string::npos) ? mp : mp.substr(dot + 1);
                    const std::string childName = PickReadableName(mv);
                    out.push_back(CatalogEntry{
                        "MountDataAsset:" + assetName, modName,
                        childName.empty() ? HumanizeAssetLeaf(assetName) : childName, "Mount", relSource
                    });
                }
            }
        }
        for (const auto& [k, child] : val.items()) {
            if (child.is_object() && out.size() < MaxCatalogEntries) {
                // Map-keyed definitions (e.g. skills/quests/items keyed by ID)
                if (folderKind == "Skill" && !k.starts_with('$') && k != "Properties") {
                    const std::string childName = PickReadableName(child);
                    out.push_back(CatalogEntry{k, modName, childName.empty() ? k : childName, "Skill", relSource});
                }
            }
            CollectFromJsonValue(child, modName, relSource, folderKind, out, visited);
        }
    } else if (val.is_array()) {
        for (const auto& el : val) {
            CollectFromJsonValue(el, modName, relSource, folderKind, out, visited);
        }
    }
}

// Scans all mod folders under modsRoot (both enabled and disabled) and merges their
// PersistenceIDs, skills, quests, recipes, spells, journals, and buildings into the persistent catalog.
inline void ScanModsDirectory(const fs::path& modsRoot,
                              const fs::path& catalogPath = DefaultCatalogPath(true)) noexcept {
    try {
        std::error_code ec;
        if (modsRoot.empty() || !fs::is_directory(modsRoot, ec) || ec) return;
        std::vector<CatalogEntry> collected;
        std::size_t filesScanned = 0, visited = 0;
        for (const auto& modDir : fs::directory_iterator(modsRoot, ec)) {
            if (ec || !modDir.is_directory(ec)) continue;
            const std::string modName = modDir.path().filename().string();
            if (!ValidModToken(modName) || IsStockMountOrNamespace(modName)) continue;
            for (fs::recursive_directory_iterator it(modDir.path(), fs::directory_options::skip_permission_denied, ec), end;
                 it != end && !ec; it.increment(ec)) {
                if (it.depth() > 6) { it.disable_recursion_pending(); continue; }
                if (!it->is_regular_file(ec)) continue;
                const auto ext = LowerAscii(it->path().extension().string());
                if (ext != ".json" && ext != ".jsonc") continue;
                if (++filesScanned > 4096) break;
                const auto raw = ReadTextFileBounded(it->path(), 2 * 1024 * 1024);
                if (raw.empty()) continue;
                const auto parsed = Json::parse(raw, nullptr, false, /*ignore_comments=*/true);
                if (parsed.is_discarded()) continue;
                const std::string rel = it->path().lexically_relative(modsRoot).generic_string();
                const std::string kind = ClassifyLoaderFolder(LowerAscii(rel));
                CollectFromJsonValue(parsed, modName, rel, kind, collected, visited);
            }
            if (filesScanned > 4096 || collected.size() >= MaxCatalogEntries) break;
        }
        if (!collected.empty()) {
            SaveMergedCatalogEntries(collected, catalogPath);
        }
    } catch (...) {}
}

inline bool IsUnresolvedModLabel(std::string_view mod) {
    return mod.empty() || mod.starts_with("Registry-unknown") || mod == UnknownModLabel
        || mod.starts_with("Malformed ");
}

struct ResolvedAttribution {
    std::string Mod;
    std::string Name;
    bool Resolved = false;
};

inline ResolvedAttribution ResolveId(std::string_view id, const Catalog& catalog,
                                     std::string_view assetHint = {}, std::string_view explicitOwner = {}) {
    ResolvedAttribution res;
    if (ValidModToken(explicitOwner) && !IsUnresolvedModLabel(explicitOwner) && !IsStockMountOrNamespace(explicitOwner)) {
        res.Mod = std::string(explicitOwner);
        res.Resolved = true;
    }
    const auto it = catalog.Entries.find(std::string(id));
    if (it != catalog.Entries.end()) {
        if (!res.Resolved && ValidModToken(it->second.Mod)) {
            res.Mod = it->second.Mod;
            res.Resolved = true;
        }
        res.Name = it->second.Name;
    }
    if (!res.Resolved && !assetHint.empty()) {
        if (auto inferred = InferModFromPathOrId(assetHint); !inferred.empty()) {
            res.Mod = std::move(inferred);
            res.Resolved = true;
        }
    }
    if (!res.Resolved && !id.empty()) {
        if (auto inferred = InferModFromPathOrId(id); !inferred.empty()) {
            res.Mod = std::move(inferred);
            res.Resolved = true;
        }
    }
    if (res.Name.empty() && !assetHint.empty()) {
        res.Name = HumanizeAssetLeaf(assetHint);
    }
    return res;
}

// Enriches SaveCleanup::Preview::Removed rows in-place with resolved Mod + Name + Count,
// and increments ownersOut for newly attributed mods so uninstalled-mod notices identify them.
inline void AnnotateRemovedRows(Json& removedRows, std::map<std::string, std::size_t>& ownersOut,
                                const Catalog& catalog) {
    if (!removedRows.is_array()) return;
    for (auto& row : removedRows) {
        if (!row.is_object()) continue;
        const std::string kind = row.value("Kind", std::string{});
        if (kind == "Appearance") continue;
        const std::string id = row.contains("Id") && row["Id"].is_string() ? row["Id"].get<std::string>() : std::string{};
        const std::string existingMod = row.value("Mod", std::string{});
        const bool wasUnresolved = IsUnresolvedModLabel(existingMod);

        std::string assetHint;
        int count = 1;
        if (row.contains("Record") && row["Record"].is_object()) {
            const auto& rec = row["Record"];
            if (rec.contains("AssetPath") && rec["AssetPath"].is_string())
                assetHint = rec["AssetPath"].get<std::string>();
            if (rec.contains("Count") && rec["Count"].is_number())
                count = std::clamp(static_cast<int>(rec["Count"].get<double>()), 1, 1000000);
        }
        if (count > 1 && !row.contains("Count")) row["Count"] = count;

        const auto resolved = ResolveId(id, catalog, assetHint, wasUnresolved ? std::string_view{} : std::string_view(existingMod));
        if (resolved.Resolved) {
            row["Mod"] = resolved.Mod;
            if (wasUnresolved) {
                ++ownersOut[resolved.Mod];
            }
        }
        if (!resolved.Name.empty() && !row.contains("Name")) {
            row["Name"] = resolved.Name;
        }
    }
}

inline CleanupReceiptEvent BuildCharacterEvent(const std::string& charGuid,
                                               const std::string& charName,
                                               const std::string& runtime,
                                               const Json& removedRows,
                                               bool keptByRSSaves,
                                               const std::string& backupRef = {}) {
    CleanupReceiptEvent ev;
    ev.TimestampUtc = NowUtcIso();
    ev.Scope = "Character";
    ev.TargetId = charGuid;
    ev.TargetName = charName.empty() ? charGuid : charName;
    ev.Runtime = runtime;
    ev.BackupRef = backupRef;
    ev.KeptByRSSaves = keptByRSSaves;
    if (!removedRows.is_array()) return ev;
    for (const auto& row : removedRows) {
        if (!row.is_object()) continue;
        const std::string kind = row.value("Kind", std::string("Record"));
        if (kind == "Appearance") continue;
        ++ev.TotalRemoved;
        const std::string rawMod = row.value("Mod", std::string{});
        const std::string modLabel = IsUnresolvedModLabel(rawMod) ? std::string(UnknownModLabel) : rawMod;
        ++ev.ModCounts[modLabel];
        if (ev.Items.size() >= MaxItemsPerEvent) continue;
        AffectedItem item;
        item.Kind = kind;
        item.Id = row.contains("Id") && row["Id"].is_string() ? row["Id"].get<std::string>() : std::string{};
        item.Name = row.value("Name", std::string{});
        item.Mod = modLabel;
        item.Slot = row.value("Slot", std::string{});
        if (row.contains("Count") && row["Count"].is_number())
            item.Count = static_cast<std::int64_t>(row["Count"].get<double>());
        else if (row.contains("Record") && row["Record"].is_object() && row["Record"].contains("Count") && row["Record"]["Count"].is_number())
            item.Count = static_cast<std::int64_t>(row["Record"]["Count"].get<double>());
        if (row.contains("Xp") && row["Xp"].is_number())
            item.Xp = static_cast<std::int64_t>(row["Xp"].get<double>());
        item.KeptForRestore = keptByRSSaves;
        ev.Items.push_back(std::move(item));
    }
    return ev;
}

inline CleanupReceiptEvent BuildWorldBuildingEvent(const std::string& slot,
                                                   const std::string& worldName,
                                                   const std::string& runtime,
                                                   const std::vector<std::string>& removedPersistenceIds,
                                                   const Catalog& catalog,
                                                   bool keptByRSSaves,
                                                   const std::string& backupRef = {}) {
    CleanupReceiptEvent ev;
    ev.TimestampUtc = NowUtcIso();
    ev.Scope = "World";
    ev.TargetId = slot;
    ev.TargetName = worldName.empty() ? slot : worldName;
    ev.Runtime = runtime;
    ev.BackupRef = backupRef;
    ev.TotalRemoved = removedPersistenceIds.size();
    ev.KeptByRSSaves = keptByRSSaves;

    // Aggregate identical building PersistenceIDs into piece counts so 80 wall pieces read cleanly as "Oak Wall x80"
    std::map<std::string, std::size_t> byPid;
    std::vector<std::string> order;
    for (const auto& pid : removedPersistenceIds) {
        if (byPid[pid]++ == 0) order.push_back(pid);
    }
    for (const auto& pid : order) {
        const auto count = byPid[pid];
        const auto resolved = ResolveId(pid, catalog);
        const std::string modLabel = resolved.Resolved ? resolved.Mod : std::string(UnknownModLabel);
        ev.ModCounts[modLabel] += count;
        if (ev.Items.size() >= MaxItemsPerEvent) continue;
        AffectedItem item;
        item.Kind = "Building";
        item.Id = pid;
        item.Name = resolved.Name;
        item.Mod = modLabel;
        item.Count = static_cast<std::int64_t>(count);
        item.KeptForRestore = keptByRSSaves;
        ev.Items.push_back(std::move(item));
    }
    return ev;
}

inline std::string PrimaryModForNotice(const std::map<std::string, std::size_t>& modCounts) {
    std::string singleKnown;
    for (const auto& [mod, cnt] : modCounts) {
        if (cnt == 0 || mod == UnknownModLabel || IsUnresolvedModLabel(mod)) return {};
        if (!singleKnown.empty() && singleKnown != mod) return {};
        singleKnown = mod;
    }
    return singleKnown;
}

inline std::string FormatSlotLabel(const std::string& kind, const std::string& slot) {
    if (slot.empty()) return {};
    if (kind == "Loadout") {
        static constexpr const char* kSlotNames[12] = {
            "Head", "Body", "Legs", "Cape", "Trinket", "Trinket2",
            "Ammo", "MagicAmmo1", "HeldRight", "HeldLeft", "CrossbowBolts", "FishingBait"
        };
        try {
            const auto idx = std::stoll(slot);
            if (idx >= 0 && idx < 12) return std::string(kSlotNames[idx]) + " (#" + slot + ")";
        } catch (...) {}
    }
    return "#" + slot;
}

inline std::string FormatCompactSummary(const CleanupReceiptEvent& ev, std::size_t maxItems = 6) {
    if (ev.TotalRemoved == 0) return {};
    std::string modsText;
    for (const auto& [mod, cnt] : ev.ModCounts) {
        if (!modsText.empty()) modsText += ", ";
        modsText += mod + " (" + std::to_string(cnt) + ")";
    }
    std::string itemsText;
    std::size_t shown = 0;
    for (const auto& item : ev.Items) {
        if (shown >= maxItems) break;
        if (!itemsText.empty()) itemsText += ", ";
        const std::string label = !item.Name.empty() ? (item.Name + " [" + item.Id + "]") : item.Id;
        const std::string slotLabel = FormatSlotLabel(item.Kind, item.Slot);
        itemsText += item.Kind + (slotLabel.empty() ? std::string{} : (" " + slotLabel)) + ": " + label;
        if (item.Count > 1) itemsText += " x" + std::to_string(item.Count);
        if (item.Xp >= 0) itemsText += " (" + std::to_string(item.Xp) + " XP)";
        itemsText += " <" + item.Mod + ">";
        ++shown;
    }
    if (ev.Items.size() > shown) {
        itemsText += ", +" + std::to_string(ev.Items.size() - shown) + " more";
    }
    std::string out;
    if (!ev.TargetName.empty()) out += ev.TargetName + " | ";
    out += "mods=[" + modsText + "] | affected=[" + itemsText + "]";
    out += ev.KeptByRSSaves ? " | kept by RSSaves" : " | snapshot backup only";
    if (out.size() > 500) {
        out.resize(497);
        out += "...";
    }
    return out;
}

inline Json EventToJson(const CleanupReceiptEvent& ev) {
    Json mods = Json::array();
    for (const auto& [mod, cnt] : ev.ModCounts) {
        mods.push_back({{"Mod", mod}, {"Count", cnt}});
    }
    Json items = Json::array();
    for (const auto& it : ev.Items) {
        Json row = {
            {"Kind", it.Kind},
            {"Id", it.Id},
            {"Mod", it.Mod},
            {"Count", it.Count},
            {"KeptForRestore", it.KeptForRestore}
        };
        if (!it.Name.empty()) row["Name"] = it.Name;
        if (!it.Slot.empty()) row["Slot"] = it.Slot;
        if (it.Xp >= 0) row["Xp"] = it.Xp;
        items.push_back(std::move(row));
    }
    return Json{
        {"TimestampUtc", ev.TimestampUtc.empty() ? NowUtcIso() : ev.TimestampUtc},
        {"Scope", ev.Scope},
        {"TargetId", ev.TargetId},
        {"TargetName", ev.TargetName},
        {"Runtime", ev.Runtime},
        {"BackupRef", ev.BackupRef},
        {"TotalRemoved", ev.TotalRemoved},
        {"KeptByRSSaves", ev.KeptByRSSaves},
        {"Mods", std::move(mods)},
        {"Items", std::move(items)}
    };
}

inline CleanupReceiptEvent EventFromJson(const Json& j) {
    CleanupReceiptEvent ev;
    if (!j.is_object()) return ev;
    ev.TimestampUtc = j.value("TimestampUtc", std::string{});
    ev.Scope = j.value("Scope", std::string("Character"));
    ev.TargetId = j.value("TargetId", std::string{});
    ev.TargetName = j.value("TargetName", ev.TargetId);
    ev.Runtime = j.value("Runtime", std::string{});
    ev.BackupRef = j.value("BackupRef", std::string{});
    ev.TotalRemoved = j.value("TotalRemoved", std::size_t{0});
    ev.KeptByRSSaves = j.value("KeptByRSSaves", false);
    if (j.contains("Mods") && j["Mods"].is_array()) {
        for (const auto& m : j["Mods"]) {
            if (m.is_object() && m.contains("Mod") && m["Mod"].is_string()) {
                ev.ModCounts[m["Mod"].get<std::string>()] += m.value("Count", std::size_t{0});
            }
        }
    }
    if (j.contains("Items") && j["Items"].is_array()) {
        for (const auto& r : j["Items"]) {
            if (!r.is_object()) continue;
            AffectedItem it;
            it.Kind = r.value("Kind", std::string("Record"));
            it.Id = r.value("Id", std::string{});
            it.Name = r.value("Name", std::string{});
            it.Mod = r.value("Mod", std::string(UnknownModLabel));
            it.Slot = r.value("Slot", std::string{});
            it.Count = r.value("Count", std::int64_t{1});
            it.Xp = r.value("Xp", std::int64_t{-1});
            it.KeptForRestore = r.value("KeptByRSSaves", r.value("KeptForRestore", false));
            ev.Items.push_back(std::move(it));
        }
    }
    return ev;
}

inline bool RecordCleanupEvent(const CleanupReceiptEvent& ev,
                               const fs::path& historyPath = DefaultHistoryPath(true)) noexcept {
    if (ev.TotalRemoved == 0 || historyPath.empty()) return false;
    try {
        std::lock_guard lock(FileMutex());
        Json doc = Json{{"Format", "RuneSchemaCleanupHistory"}, {"Version", 1}, {"Events", Json::array()}};
        if (const auto raw = ReadTextFileBounded(historyPath); !raw.empty()) {
            auto parsed = Json::parse(raw, nullptr, false);
            if (!parsed.is_discarded() && parsed.is_object() && parsed.contains("Events") && parsed["Events"].is_array()) {
                doc = std::move(parsed);
            }
        }
        auto& events = doc["Events"];
        const Json nextJson = EventToJson(ev);
        // Deduplicate immediate back-to-back entry+load cleanup of the exact same target & items
        if (!events.empty() && events.front().is_object()) {
            const auto& prev = events.front();
            if (prev.value("Scope", std::string{}) == ev.Scope
                && prev.value("TargetId", std::string{}) == ev.TargetId
                && prev.value("TotalRemoved", std::size_t{0}) == ev.TotalRemoved
                && prev.value("Items", Json::array()) == nextJson["Items"]) {
                const auto prevTs = prev.value("TimestampUtc", std::string{});
                if (prevTs.size() >= 16 && nextJson["TimestampUtc"].get<std::string>().substr(0, 16) == prevTs.substr(0, 16)) {
                    return true;
                }
            }
        }
        Json updated = Json::array();
        updated.push_back(nextJson);
        for (const auto& old : events) {
            if (updated.size() >= MaxHistoryEvents) break;
            updated.push_back(old);
        }
        doc["Events"] = std::move(updated);
        return WriteTextFileAtomic(historyPath, doc.dump(2));
    } catch (...) {
        return false;
    }
}

inline std::vector<CleanupReceiptEvent> LoadCleanupHistory(
    const fs::path& historyPath = DefaultHistoryPath(false)) noexcept {
    std::vector<CleanupReceiptEvent> out;
    try {
        std::lock_guard lock(FileMutex());
        const auto raw = ReadTextFileBounded(historyPath);
        if (raw.empty()) return out;
        const auto doc = Json::parse(raw, nullptr, false);
        if (doc.is_discarded() || !doc.is_object() || !doc.contains("Events") || !doc["Events"].is_array())
            return out;
        out.reserve(std::min<std::size_t>(doc["Events"].size(), MaxHistoryEvents));
        for (const auto& item : doc["Events"]) {
            auto ev = EventFromJson(item);
            if (ev.TotalRemoved > 0) out.push_back(std::move(ev));
        }
    } catch (...) {}
    return out;
}

inline bool SaveCleanupHistory(const std::vector<CleanupReceiptEvent>& events,
                               const fs::path& historyPath = DefaultHistoryPath(true)) noexcept {
    if (historyPath.empty()) return false;
    try {
        std::lock_guard lock(FileMutex());
        Json doc = Json{{"Format", "RuneSchemaCleanupHistory"}, {"Version", 1}, {"Events", Json::array()}};
        auto& arr = doc["Events"];
        for (const auto& ev : events) {
            if (arr.size() >= MaxHistoryEvents) break;
            if (ev.TotalRemoved == 0 && ev.Items.empty()) continue;
            arr.push_back(EventToJson(ev));
        }
        return WriteTextFileAtomic(historyPath, doc.dump(2));
    } catch (...) {
        return false;
    }
}

inline bool RemoveCleanupHistoryEvent(std::size_t eventIndex,
                                      const fs::path& historyPath = DefaultHistoryPath(true)) noexcept {
    auto events = LoadCleanupHistory(historyPath);
    if (eventIndex >= events.size()) return false;
    events.erase(events.begin() + static_cast<std::ptrdiff_t>(eventIndex));
    return SaveCleanupHistory(events, historyPath);
}

inline bool RemoveCleanupHistoryItem(std::size_t eventIndex, std::string_view itemId, std::string_view kind = {},
                                     const fs::path& historyPath = DefaultHistoryPath(true)) noexcept {
    auto events = LoadCleanupHistory(historyPath);
    if (eventIndex >= events.size()) return false;
    auto& ev = events[eventIndex];
    bool removedAny = false;
    std::vector<AffectedItem> kept;
    kept.reserve(ev.Items.size());
    for (auto& it : ev.Items) {
        const bool matchId = (it.Id == itemId);
        const bool matchKind = kind.empty() || it.Kind == kind;
        if (matchId && matchKind) { removedAny = true; continue; }
        kept.push_back(std::move(it));
    }
    if (!removedAny) return false;
    ev.Items = std::move(kept);
    ev.TotalRemoved = ev.Items.size();
    ev.ModCounts.clear();
    for (const auto& it : ev.Items) ev.ModCounts[it.Mod.empty() ? std::string(UnknownModLabel) : it.Mod] += 1;
    if (ev.Items.empty()) events.erase(events.begin() + static_cast<std::ptrdiff_t>(eventIndex));
    return SaveCleanupHistory(events, historyPath);
}

inline std::size_t RemoveCleanupHistoryItemEverywhere(std::string_view targetId, std::string_view itemId,
                                                      const fs::path& historyPath = DefaultHistoryPath(true)) noexcept {
    if (itemId.empty()) return 0;
    auto events = LoadCleanupHistory(historyPath);
    const std::string targetLow = LowerAscii(targetId);
    std::size_t removedCount = 0;
    std::vector<CleanupReceiptEvent> remainingEvents;
    remainingEvents.reserve(events.size());
    for (auto& ev : events) {
        if (!targetLow.empty() && LowerAscii(ev.TargetId) != targetLow) {
            remainingEvents.push_back(std::move(ev));
            continue;
        }
        std::vector<AffectedItem> kept;
        kept.reserve(ev.Items.size());
        bool evChanged = false;
        for (auto& it : ev.Items) {
            if (it.Id == itemId) { ++removedCount; evChanged = true; continue; }
            kept.push_back(std::move(it));
        }
        if (evChanged) {
            ev.Items = std::move(kept);
            ev.TotalRemoved = ev.Items.size();
            ev.ModCounts.clear();
            for (const auto& it : ev.Items) ev.ModCounts[it.Mod.empty() ? std::string(UnknownModLabel) : it.Mod] += 1;
        }
        if (!ev.Items.empty()) remainingEvents.push_back(std::move(ev));
    }
    if (removedCount > 0) SaveCleanupHistory(remainingEvents, historyPath);
    return removedCount;
}

} // namespace PS::SaveCleanupAttribution
