#pragma once
// Native ImGui two-pane placard drag-and-drop Vault workspace inside Helpy (matching GE / Live Inventory placard style).
// Left panel: Active live player inventory OR any Steam/Epic, Xbox/Game Pass, or Portable Mirror character save.
// Right panel (identical placard grid, no empty placeholder boxes):
//   - "Vault" tab: PC-wide bank with expandable 60-slot paginated boxes (%LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves\recovery-vault.json).
//   - "Recovery" tab: RSSaves kept items, Save Bypass rescued gear, GE-style Hold toggle, kept skills/unlocks/buildings.
// Bottom pane: Item Details with origin character & mod provenance + Confirm Transfer bar.

#include "RecoveryVaultFile.h"
#include "Core/CacheBundleStore.h"
#include "Core/HelpyGameProcess.h"
#include "Core/HelpyItemDestroy.h"
#include "Core/HelpyPresentationCache.h"
#include "Core/ProcessExitFuture.h"
#include "Core/RuneSchemaDataRoot.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/HelpyMenu.h"
#include "Generator/HelpyTextInput.h"
#include "Generator/ItemGridPicker.h"
#include "Generator/ItemIconCache.h"
#include "Generator/LazyCatalog.h"
#include "Generator/ToolRequest.h"
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace PS::RecoveryVaultPanel {
namespace fs = std::filesystem;
namespace RVF = PS::RecoveryVaultFile;
using Json = nlohmann::json;

struct LivePlayer {
    std::string Name;
    std::string RawGuid;   // Exact GUID string from runtime catalog["Players"] (required by InspectPlayerInventory & DestroyItem)
    std::string Guid;      // Normalized 32-char lowercase hex (for RSSaves / Vault provenance matching)
    std::string Path;
    int ObjectIndex = -1;
    int ObjectSerial = 0;
    bool Local = false;
};

struct LeftItem {
    std::string Key;          // Unique key within current left list ("Section:Slot")
    bool Live = false;
    bool Personal = false;    // For live Inventory vs Personal Storage
    bool Equipped = false;
    std::string Group;        // Inventory / Quick slots / Ammo / Runes / Quest items / Personal storage / Equipped
    std::string Section;      // Inventory / PersonalInventory / Loadout
    std::string Slot;
    std::string ItemData;     // PersistenceID
    std::string DisplayName;
    std::string ModName;
    std::string AssetPath;    // For live items
    std::string IconPath;
    std::string ItemGuid;
    int Count = 1;
    double Durability = 1.0;
    Json RawLiveRow;          // Full row from InspectPlayerInventory (for DrawPlacard & VaultTakeItem)
    RVF::SaveItemRow RawSaveRow;
};

struct SelectedDetails {
    bool Valid = false;
    bool FromVault = false;
    std::string SelectedKey;  // LeftItem::Key or VaultEntry::VaultId
    int VaultBox = -1;
    int VaultSlot = -1;
    std::string DisplayName;
    std::string ModName;
    std::string ItemData;
    std::string AssetPath;
    std::string ItemGuid;
    int Count = 1;
    double Durability = 1.0;
    std::string OriginCharacterName;
    std::string OriginCharacterGuid;
    std::string OriginSection;
    std::string OriginSlot;
    std::string DepositedUtc;
    std::string Readiness;
    bool CanStageSelected = false;
    bool SelectedIsStaged = false;
};

struct LiveTransferState {
    bool Active = false;
    bool SubmittingWithdraw = false;
    std::vector<LeftItem> PendingDeposits;
    int DefaultDepositBox = 0;
    std::vector<std::pair<RVF::VaultEntry, std::string>> PendingWithdraws; // entry + resolved assetPath
    std::size_t DepositCursor = 0;
    uint64_t PendingReqId = 0;
    std::chrono::steady_clock::time_point Started{};
    std::chrono::steady_clock::time_point StepWaitStarted{};
    std::string PlayerPath;
    std::string PlayerName;
    std::string PlayerRawGuid;
    std::string PlayerGuid;
    uint64_t Generation = 0;
    std::size_t ConfirmedDeposits = 0;
    std::size_t ConfirmedWithdraws = 0;
    std::string FirstError;
};

inline bool Initialized = false;
inline bool Online = false;
inline bool GameStopped = true;
inline bool HoldInVault = false;
inline bool LivePersonalTab = false;
inline std::string LiveGroupTab = "All"; // All / Inventory / Quick slots / Personal / Equipped
inline bool NeedLiveInventoryRead = false;
inline int LiveInvOffset = 0;
inline Json LiveInvSnapshot = Json::object();
inline int ActiveVaultBox = 0;
inline uint64_t LiveInvReqId = 0;
inline uint64_t LiveInvGeneration = 0;
inline uint64_t KnownCatalogGeneration = 0;
inline uint64_t RequestSeq = 0x6200000000000000ull;
inline std::chrono::steady_clock::time_point LiveInvStarted{};
inline std::chrono::steady_clock::time_point NextVaultWatchCheck{};
inline fs::file_time_type LastVaultFileMtime{};
inline bool HasVaultFileMtime = false;

inline std::vector<LivePlayer> Players;
inline std::map<std::string, Json> CatalogByPid;   // PersistenceID -> full catalog row
inline std::map<std::string, Json> CatalogByPath;  // Asset Path -> full catalog row
inline std::map<std::string, RVF::CatalogRecord> PersistenceCatalog; // Persistent recovery-catalog.json fallback
inline std::vector<RVF::CatalogRecord> PendingCatalogUpdates;
inline ProcessExitFuture<std::vector<Json>> OfflineCatalogWork;
inline bool OfflineCatalogScanned = false;
inline std::vector<RVF::SaveSource> SaveSources;
inline std::string SelectedLeftSourceId; // "live:<path>" or SaveSource::Id
inline std::vector<LeftItem> LeftItems;
inline RVF::UnifiedVault Vault;

inline std::set<std::string> StagedDepositKeys; // LeftItem::Key
inline std::set<std::string> StagedWithdrawIds; // VaultEntry::VaultId
inline SelectedDetails Details;
inline LiveTransferState LiveTransfer;
inline bool PendingDeleteOpen = false;
inline RVF::VaultEntry PendingDeleteEntry;
inline std::string Status = "Open or refresh to load your character and Vault.";
inline char LeftSearch[129]{};
inline char RightSearch[129]{};

inline std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool IsCharacterLoadedLive(const std::string& normalizedGuid) {
    if (normalizedGuid.empty()) return false;
    for (const auto& p : Players) {
        if (!p.Guid.empty() && p.Guid == normalizedGuid) return true;
    }
    return false;
}

inline const LivePlayer* FindLivePlayer(const std::string& sourceId) {
    if (!sourceId.starts_with("live:")) return nullptr;
    const auto path = sourceId.substr(5);
    for (const auto& p : Players) if (p.Path == path) return &p;
    return nullptr;
}

inline const RVF::SaveSource* FindSaveSource(const std::string& sourceId) {
    for (const auto& s : SaveSources) if (s.Id == sourceId) return &s;
    return nullptr;
}

inline void IndexCatalogRow(const Json& row) {
    if (!row.is_object()) return;
    const auto pid = ItemPresentation::Text(row, "PersistenceID");
    const auto path = ItemPresentation::Text(row, "Path");
    if (!pid.empty()) {
        CatalogByPid[pid] = row;
        const auto name = ItemPresentation::Name(row);
        const auto modName = RVF::ExtractModNameFromRow(row, path);
        const auto icon = ItemGridPicker::IconForRow(row);
        const auto category = ItemPresentation::Text(row, "Category");
        const auto it = PersistenceCatalog.find(pid);
        const bool needsRecord = (it == PersistenceCatalog.end())
            || (!name.empty() && name != pid && it->second.Name != name)
            || (!modName.empty() && it->second.ModName != modName)
            || (!path.empty() && it->second.AssetPath != path)
            || (!icon.empty() && it->second.IconPath != icon);
        if (needsRecord && PendingCatalogUpdates.size() < 4096) {
            RVF::CatalogRecord rec;
            rec.PersistenceId = pid;
            rec.Name = (name == pid) ? std::string{} : name;
            rec.ModName = modName;
            rec.AssetPath = path;
            rec.IconPath = icon;
            rec.Category = category;
            PendingCatalogUpdates.push_back(std::move(rec));
        }
    }
    if (!path.empty()) CatalogByPath[path] = row;
}

inline void FlushPersistenceCatalog(const fs::path& root) {
    if (PendingCatalogUpdates.empty()) return;
    try {
        (void)RVF::MergePersistenceCatalog(root, PendingCatalogUpdates, &PersistenceCatalog);
    } catch (...) {}
    PendingCatalogUpdates.clear();
}

inline void SyncCatalogIndex() {
    const auto gen = SpawnToolRequests::CurrentGeneration();
    if (SpawnToolRequests::IsAvailable() && !LazyCatalog::For(0).Started && !LazyCatalog::For(0).Pending) {
        LazyCatalog::FirstOpen(gen);
    }
    LazyCatalog::ForEachKnownItem(gen, [](const Json& rows) {
        if (!rows.is_array()) return;
        for (const auto& row : rows) IndexCatalogRow(row);
    });
    FlushPersistenceCatalog(PS::RSSavesVaultSettings::RSSavesRoot());
}

inline const Json* LookupCatalogRow(const std::string& pid, const std::string& assetPath);
inline const RVF::CatalogRecord* LookupSavedRecord(const std::string& pid);

inline void EnrichLeftItemsFromCatalog() {
    for (auto& item : LeftItems) {
        if (item.Live) continue;
        if (const auto* cat = LookupCatalogRow(item.ItemData, item.AssetPath)) {
            const auto name = ItemPresentation::Name(*cat);
            if (!name.empty() && (item.DisplayName.empty() || item.DisplayName == item.ItemData))
                item.DisplayName = name;
            if (item.AssetPath.empty()) item.AssetPath = ItemPresentation::Text(*cat, "Path");
            if (item.IconPath.empty()) item.IconPath = ItemGridPicker::IconForRow(*cat);
            if (item.ModName.empty()) item.ModName = RVF::ExtractModNameFromRow(*cat, item.AssetPath);
        } else if (const auto* saved = LookupSavedRecord(item.ItemData)) {
            if (!saved->Name.empty() && (item.DisplayName.empty() || item.DisplayName == item.ItemData))
                item.DisplayName = saved->Name;
            if (item.AssetPath.empty()) item.AssetPath = saved->AssetPath;
            if (item.IconPath.empty()) item.IconPath = saved->IconPath;
            if (item.ModName.empty()) item.ModName = saved->ModName;
        }
        if (item.DisplayName.empty()) item.DisplayName = item.ItemData;
    }
}

// Loads offline metadata (DisplayName, ModName, AssetPath, Icon) for ALL cached modded + vanilla items
// from Helpy's content-library (Win64 + WinGDK), content-bundles, and Grand Exchange items.index.json
// on a background thread so offline Vault never shows raw PersistenceIDs or blocks the UI thread.
inline void StartOfflineCatalogScan(bool force = false) {
    if (OfflineCatalogWork.valid()) return;
    if (!force && OfflineCatalogScanned) return;
    OfflineCatalogScanned = true;

    std::vector<fs::path> cacheDirs;
    auto addCacheDir = [&](const fs::path& dir) {
        if (dir.empty()) return;
        const auto norm = dir.lexically_normal();
        std::error_code ec;
        if (!fs::is_directory(norm, ec) || ec) return;
        for (const auto& existing : cacheDirs) if (existing == norm) return;
        cacheDirs.push_back(norm);
    };
    try { addCacheDir(HostServices::CacheDirectory()); } catch (...) {}
    try { addCacheDir(RuneSchemaData::PlatformDirectory("steam") / "cache"); } catch (...) {}
    try { addCacheDir(RuneSchemaData::PlatformDirectory("gamepass") / "cache"); } catch (...) {}
    const fs::path geIndex = [&]() -> fs::path {
        try { return RuneSchemaData::Directory() / "core" / "grandexchange" / "items.index.json"; }
        catch (...) { return {}; }
    }();
    const std::string locale = CacheBundleStore::Locale();

    OfflineCatalogWork = std::async(std::launch::async, [cacheDirs = std::move(cacheDirs), geIndex, locale]() -> std::vector<Json> {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::vector<Json> out;
        std::unordered_set<std::string> seenPids;

        auto pushRow = [&](Json row) {
            if (!row.is_object()) return;
            const auto pid = row.value("PersistenceID", std::string{});
            if (pid.empty()) return;
            if (!seenPids.insert(pid).second) return;
            out.push_back(std::move(row));
        };

        // 1. Helpy presentation cache (content-library: ALL installed/imported modded & vanilla cache bundles)
        for (const auto& cacheDir : cacheDirs) {
            try {
                const auto records = HelpyPresentationCache::ParsedRecords(cacheDir / "item-icons", locale, "items");
                for (auto& rec : records) {
                    if (!rec.Data.is_object()) continue;
                    Json row = rec.Data;
                    if ((!row.contains("Path") || !row["Path"].is_string() || row["Path"].get<std::string>().empty()) && !rec.Path.empty())
                        row["Path"] = rec.Path;
                    if ((!row.contains("SourceName") || !row["SourceName"].is_string() || row["SourceName"].get<std::string>().empty()) && !rec.Owner.empty()) {
                        if (rec.Owner.starts_with("mods/")) {
                            row["SourceName"] = rec.Owner.substr(5);
                            row["SourceKind"] = "modded";
                        } else if (rec.Owner == "core") {
                            row["SourceName"] = "Dragonwilds";
                        }
                    }
                    pushRow(std::move(row));
                }
            } catch (...) {}

            // 2. Legacy / learned content-bundles JSON files
            try {
                const auto bundlesDir = cacheDir / "content-bundles";
                std::error_code ec;
                if (fs::is_directory(bundlesDir, ec) && !ec) {
                    std::size_t scanned = 0;
                    for (fs::recursive_directory_iterator it(bundlesDir, ec), end; !ec && it != end; it.increment(ec)) {
                        if (++scanned > 256) break;
                        if (!it->is_regular_file(ec) || ec || it->path().extension() != L".json") { ec.clear(); continue; }
                        if (it->path().filename() == L"index.json") continue;
                        const auto sz = it->file_size(ec);
                        if (ec || sz == 0 || sz > 16 * 1024 * 1024) { ec.clear(); continue; }
                        try {
                            std::ifstream in(it->path(), std::ios::binary);
                            const auto doc = Json::parse(in, nullptr, false);
                            if (!doc.is_array()) continue;
                            for (const auto& entry : doc) {
                                if (!entry.is_object() || entry.value("Kind", std::string{}) != "items") continue;
                                if (!entry.contains("Data") || !entry["Data"].is_object()) continue;
                                Json row = entry["Data"];
                                if (!row.contains("Path") && entry.contains("Path")) row["Path"] = entry["Path"];
                                if (!row.contains("SourceName") && entry.contains("Owner") && entry["Owner"].is_string()) {
                                    const auto owner = entry["Owner"].get<std::string>();
                                    if (owner.starts_with("mods/")) {
                                        row["SourceName"] = owner.substr(5);
                                        row["SourceKind"] = "modded";
                                    }
                                }
                                pushRow(std::move(row));
                            }
                        } catch (...) {}
                    }
                }
            } catch (...) {}
        }

        // 3. Grand Exchange items.index.json (rich fallback for base game + modded items with PersistenceID & icon path)
        try {
            std::error_code ec;
            if (!geIndex.empty() && fs::is_regular_file(geIndex, ec) && !ec && fs::file_size(geIndex, ec) <= 32 * 1024 * 1024) {
                std::ifstream in(geIndex, std::ios::binary);
                const auto doc = Json::parse(in, nullptr, false);
                if (doc.is_object() && doc.contains("items") && doc["items"].is_array()) {
                    for (const auto& it : doc["items"]) {
                        if (!it.is_object()) continue;
                        const auto pid = it.value("id", std::string{});
                        if (pid.empty()) continue;
                        Json row = {
                            {"PersistenceID", pid},
                            {"Name", it.value("name", std::string{})},
                            {"Path", it.value("path", std::string{})},
                            {"Icon", it.value("icon", std::string{})}
                        };
                        const auto mod = it.value("mod", std::string{});
                        if (!mod.empty()) {
                            row["SourceName"] = mod;
                            row["SourceKind"] = "modded";
                        } else {
                            row["SourceName"] = "Dragonwilds";
                            row["SourceKind"] = "vanilla";
                        }
                        pushRow(std::move(row));
                    }
                }
            }
        } catch (...) {}

        return out;
    });
}

inline void PollOfflineCatalog() {
    if (!OfflineCatalogWork.valid() || OfflineCatalogWork.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
        return;
    try {
        auto rows = OfflineCatalogWork.get();
        for (const auto& row : rows) {
            const auto pid = ItemPresentation::Text(row, "PersistenceID");
            const auto path = ItemPresentation::Text(row, "Path");
            if (!pid.empty() && !CatalogByPid.contains(pid)) {
                IndexCatalogRow(row);
            } else if (!path.empty() && !CatalogByPath.contains(path)) {
                CatalogByPath[path] = row;
            }
        }
        FlushPersistenceCatalog(PS::RSSavesVaultSettings::RSSavesRoot());
        EnrichLeftItemsFromCatalog();
    } catch (...) {}
}

inline const Json* LookupCatalogRow(const std::string& pid, const std::string& assetPath) {
    if (!pid.empty()) {
        if (const auto it = CatalogByPid.find(pid); it != CatalogByPid.end()) return &it->second;
    }
    if (!assetPath.empty()) {
        if (const auto it = CatalogByPath.find(assetPath); it != CatalogByPath.end()) return &it->second;
    }
    return nullptr;
}

inline const RVF::CatalogRecord* LookupSavedRecord(const std::string& pid) {
    if (pid.empty()) return nullptr;
    const auto it = PersistenceCatalog.find(pid);
    return it == PersistenceCatalog.end() ? nullptr : &it->second;
}

inline std::string ResolveAssetPath(const RVF::VaultEntry& entry) {
    if (!entry.AssetPath.empty()) return entry.AssetPath;
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto p = ItemPresentation::Text(*row, "Path");
        if (!p.empty()) return p;
    }
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->AssetPath.empty()) return saved->AssetPath;
    }
    return {};
}

inline bool IsLiveModLoadedForEntry(const RVF::VaultEntry& entry) {
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        return !ItemPresentation::Text(*row, "Path").empty();
    }
    return !entry.AssetPath.empty() && CatalogByPath.contains(entry.AssetPath);
}

inline std::string ResolveDisplayName(const RVF::VaultEntry& entry) {
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto n = ItemPresentation::Name(*row);
        if (!n.empty()) return n;
    }
    if (!entry.DisplayName.empty() && entry.DisplayName != entry.ItemData) return entry.DisplayName;
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->Name.empty()) return saved->Name;
    }
    return entry.ItemData;
}

inline std::string ResolveModName(const RVF::VaultEntry& entry) {
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto m = RVF::ExtractModNameFromRow(*row, entry.AssetPath);
        if (!m.empty()) return m;
    }
    if (!entry.ModName.empty()) return entry.ModName;
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->ModName.empty()) return saved->ModName;
    }
    return RVF::InferModNameFromPath(ResolveAssetPath(entry));
}

inline Json BuildPlacardRow(const std::string& pid, const std::string& assetPath,
    const std::string& displayName, const std::string& iconPath, int count, const Json* liveRow = nullptr) {
    Json row;
    if (liveRow && liveRow->is_object() && !liveRow->empty()) {
        row = *liveRow;
    } else if (const auto* cat = LookupCatalogRow(pid, assetPath)) {
        row = *cat;
    } else {
        row = Json::object();
        if (const auto* saved = LookupSavedRecord(pid)) {
            if (!saved->Name.empty()) row["Name"] = saved->Name;
            if (!saved->AssetPath.empty()) row["Path"] = saved->AssetPath;
            if (!saved->IconPath.empty()) row["Icon"] = saved->IconPath;
            if (!saved->ModName.empty()) {
                row["SourceName"] = saved->ModName;
                if (saved->ModName != "Dragonwilds") row["SourceKind"] = "modded";
            }
            if (!saved->Category.empty()) row["Category"] = saved->Category;
        }
    }
    if (!pid.empty() && (!row.contains("PersistenceID") || row["PersistenceID"].get<std::string>().empty()))
        row["PersistenceID"] = pid;
    if (!assetPath.empty() && (!row.contains("Path") || row["Path"].get<std::string>().empty()))
        row["Path"] = assetPath;
    if (!displayName.empty() && (!row.contains("Name") || row["Name"].get<std::string>().empty()))
        row["Name"] = displayName;
    if (!iconPath.empty() && (!row.contains("Icon") || row["Icon"].get<std::string>().empty()))
        row["Icon"] = iconPath;
    row["Count"] = std::clamp(count, 1, 10000);

    const auto icon = ItemGridPicker::IconForRow(row);
    if (!icon.empty() && !ItemIconCache::Get(icon) && !ItemIconCache::Failed(icon)) {
        ItemIconCache::Queue(icon, false);
    }
    return row;
}

inline void DrawBadgePill(ImDrawList* draw, const ImVec2& pos, const char* text, ImU32 bgCol, ImU32 txtCol) {
    const auto& theme = HelpyImGuiTheme::Current;
    const ImVec2 sz = ImGui::CalcTextSize(text);
    const ImVec2 pad(theme.X(5.0f), theme.Y(2.0f));
    draw->AddRectFilled(pos, {pos.x + sz.x + pad.x * 2.0f, pos.y + sz.y + pad.y * 2.0f}, bgCol, theme.X(4.0f));
    draw->AddText({pos.x + pad.x, pos.y + pad.y}, txtCol, text);
}

inline void DrawCountOverlay(ImDrawList* draw, const ImVec2& cardMin, float cardWidth, int count) {
    const auto& theme = HelpyImGuiTheme::Current;
    const std::string label = "\xC3\x97" + std::to_string(std::clamp(count, 1, 10000)); // ×N matching PlayerInventoryPanel
    const ImVec2 extent = ImGui::CalcTextSize(label.c_str());
    const ImVec2 pos(cardMin.x + cardWidth - extent.x - theme.X(8.0f), cardMin.y + theme.Y(6.0f));
    draw->AddRectFilled({pos.x - theme.X(3.0f), pos.y - theme.Y(1.0f)},
        {pos.x + extent.x + theme.X(3.0f), pos.y + extent.y + theme.Y(1.0f)},
        ImGui::GetColorU32(ImVec4(theme.panel.x, theme.panel.y, theme.panel.z, 0.80f)), theme.X(3.0f));
    draw->AddText(pos, ImGui::GetColorU32(theme.text), label.c_str());
}

inline void RebuildLeftItemsFromLiveSnapshot() {
    LeftItems.clear();
    if (!LiveInvSnapshot.is_object()) return;
    auto addRows = [&](const char* field, bool equipped) {
        if (!LiveInvSnapshot.contains(field) || !LiveInvSnapshot[field].is_array()) return;
        for (const auto& row : LiveInvSnapshot[field]) {
            if (!row.is_object() || !row.value("Available", true)) continue;
            IndexCatalogRow(row);
            LeftItem item;
            item.Live = true;
            item.Personal = LivePersonalTab;
            item.Equipped = equipped || row.value("Equipped", false);
            item.Section = item.Equipped ? "Loadout" : (LivePersonalTab ? "PersonalInventory" : "Inventory");
            item.Slot = std::to_string(row.value("Slot", 0));
            item.Key = item.Section + ":" + item.Slot;
            item.Group = item.Equipped
                ? "Equipped"
                : (LivePersonalTab
                    ? "Personal storage"
                    : row.value("Group", row.value("Slot", 8) < 8 ? std::string("Quick slots") : std::string("Inventory")));
            item.ItemData = row.value("PersistenceID", std::string{});
            item.AssetPath = row.value("Path", std::string{});
            item.DisplayName = ItemPresentation::Name(row);
            if (item.DisplayName.empty()) item.DisplayName = item.ItemData.empty() ? item.AssetPath : item.ItemData;
            item.ModName = RVF::ExtractModNameFromRow(row, item.AssetPath);
            item.IconPath = ItemGridPicker::IconForRow(row);
            item.Count = std::clamp(row.value("Count", 1), 1, 10000);
            item.Durability = 1.0;
            try { item.ItemGuid = HelpyItemDestroy::InstanceText(row.value("Instance", Json())); } catch (...) {}
            item.RawLiveRow = row;
            LeftItems.push_back(std::move(item));
        }
    };
    addRows("Items", false);
    if (!LivePersonalTab) addRows("Loadout", true);
    FlushPersistenceCatalog(PS::RSSavesVaultSettings::RSSavesRoot());
}

inline void LoadOfflineLeftItems() {
    LeftItems.clear();
    const auto* src = FindSaveSource(SelectedLeftSourceId);
    if (!src) return;
    try {
        const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
        for (const auto& row : RVF::ReadCharacterSaveItems(root, *src)) {
            LeftItem item;
            item.Key = row.Section + ":" + row.Slot;
            item.Live = false;
            item.Section = row.Section;
            item.Group = row.Section;
            item.Slot = row.Slot;
            item.ItemData = row.ItemData;
            if (const auto* cat = LookupCatalogRow(row.ItemData, {})) {
                item.DisplayName = ItemPresentation::Name(*cat);
                item.AssetPath = ItemPresentation::Text(*cat, "Path");
                item.IconPath = ItemGridPicker::IconForRow(*cat);
                item.ModName = RVF::ExtractModNameFromRow(*cat, item.AssetPath);
            } else if (const auto* saved = LookupSavedRecord(row.ItemData)) {
                item.DisplayName = saved->Name;
                item.AssetPath = saved->AssetPath;
                item.IconPath = saved->IconPath;
                item.ModName = saved->ModName;
            }
            if (item.DisplayName.empty()) item.DisplayName = row.ItemData;
            item.ItemGuid = row.ItemGuid;
            item.Count = row.Count;
            item.Durability = row.Durability;
            item.RawSaveRow = row;
            LeftItems.push_back(std::move(item));
        }
    } catch (const std::exception& e) {
        Status = std::string("Could not read save file: ") + e.what();
    }
}

inline void StartLiveInventoryRead() {
    LeftItems.clear();
    LiveInvSnapshot = Json::object();
    LiveInvOffset = 0;
    LiveInvReqId = 0;
    LiveInvGeneration = SpawnToolRequests::CurrentGeneration();
    NeedLiveInventoryRead = true;
    Status = "Reading active character's live inventory...";
}

inline void RefreshAll() {
    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
    GameStopped = HelpyGameProcess::GameStopped();
    HoldInVault = PS::RSSavesVaultSettings::HoldItemsInVault(root);
    PersistenceCatalog = RVF::LoadPersistenceCatalog(root);
    StagedDepositKeys.clear();
    StagedWithdrawIds.clear();
    Details = {};

    try {
        Vault = RVF::LoadUnifiedVault(root);
        SaveSources = RVF::DiscoverSaveSources(root);
        std::error_code ec;
        const auto vPath = RVF::VaultFilePath(root);
        if (fs::is_regular_file(vPath, ec)) {
            LastVaultFileMtime = fs::last_write_time(vPath, ec);
            HasVaultFileMtime = !ec;
        } else {
            HasVaultFileMtime = false;
        }
    } catch (const std::exception& e) {
        Status = std::string("Vault scan failed: ") + e.what();
        return;
    }

    if (Vault.Shared.BoxCount < 1) Vault.Shared.BoxCount = 1;
    ActiveVaultBox = std::clamp(ActiveVaultBox, 0, Vault.Shared.BoxCount - 1);

    Online = false;
    Players.clear();
    KnownCatalogGeneration = SpawnToolRequests::CurrentGeneration();
    if (SpawnToolRequests::IsAvailable()) {
        uint64_t rev = 0;
        Json catalog;
        if (SpawnToolRequests::ReadQuickIfChanged(rev, 0, catalog) && catalog.is_object()) {
            if (catalog.contains("Players") && catalog["Players"].is_array()) {
                Online = true;
                for (const auto& p : catalog["Players"]) {
                    if (!p.is_object()) continue;
                    LivePlayer lp;
                    lp.Name = p.value("Name", std::string{});
                    lp.RawGuid = p.value("Guid", std::string{});
                    lp.Guid = RecoveryVault::NormalizeGuid(lp.RawGuid);
                    lp.Path = p.value("Path", std::string{});
                    lp.ObjectIndex = p.value("ObjectIndex", -1);
                    lp.ObjectSerial = p.value("ObjectSerial", 0);
                    lp.Local = p.value("Local", false);
                    if (!lp.Path.empty()) Players.push_back(std::move(lp));
                }
            }
            if (catalog.contains("Items") && catalog["Items"].is_array()) {
                for (const auto& row : catalog["Items"]) IndexCatalogRow(row);
            }
        }
        SyncCatalogIndex();
    }
    StartOfflineCatalogScan(false);

    const bool validSelection = FindLivePlayer(SelectedLeftSourceId) != nullptr || FindSaveSource(SelectedLeftSourceId) != nullptr;
    if (!validSelection) {
        SelectedLeftSourceId.clear();
        for (const auto& p : Players) if (p.Local) { SelectedLeftSourceId = "live:" + p.Path; break; }
        if (SelectedLeftSourceId.empty() && !Players.empty()) SelectedLeftSourceId = "live:" + Players.front().Path;
        if (SelectedLeftSourceId.empty() && !SaveSources.empty()) SelectedLeftSourceId = SaveSources.front().Id;
    }

    if (FindLivePlayer(SelectedLeftSourceId)) {
        StartLiveInventoryRead();
    } else {
        LoadOfflineLeftItems();
        Status = "Loaded " + std::to_string(LeftItems.size()) + " character item(s), "
            + std::to_string(Vault.Shared.Items.size()) + " Vault item(s) across "
            + std::to_string(Vault.Shared.BoxCount) + " box(es), and "
            + std::to_string(Vault.RecoveryItems.size()) + " Recovery item(s).";
    }
}

inline void PollLiveInventory() {
    if (SpawnToolRequests::IsAvailable() && KnownCatalogGeneration != SpawnToolRequests::CurrentGeneration() && !LiveTransfer.Active) {
        RefreshAll();
        return;
    }
    const auto* lp = FindLivePlayer(SelectedLeftSourceId);
    if (!lp) { NeedLiveInventoryRead = false; LiveInvReqId = 0; return; }

    if (NeedLiveInventoryRead && !LiveInvReqId) {
        if (SpawnToolRequests::IsWaiting()) return;
        if (LiveInvOffset == 0) LiveInvGeneration = SpawnToolRequests::CurrentGeneration();
        const uint64_t id = ++RequestSeq;
        const Json req = {
            {"Action", "InspectPlayerInventory"},
            {"_RequestId", id},
            {"_Source", "HelpyStandalone"},
            {"Player", lp->Path},
            {"PlayerGuid", lp->RawGuid},
            {"Generation", LiveInvGeneration},
            {"ObjectIndex", lp->ObjectIndex},
            {"ObjectSerial", lp->ObjectSerial},
            {"Personal", LivePersonalTab},
            {"Offset", LiveInvOffset}
        };
        if (SpawnToolRequests::TrySubmit(req)) {
            LiveInvReqId = id;
            NeedLiveInventoryRead = false;
            LiveInvStarted = std::chrono::steady_clock::now();
        }
        return;
    }
    if (!LiveInvReqId) return;
    Json receipt;
    if (SpawnToolRequests::TakeCompleted(LiveInvReqId, receipt)) {
        LiveInvReqId = 0;
        const auto value = receipt.find("InventorySnapshot");
        if (value != receipt.end() && value->is_object()
            && value->value("Offset", 0) == LiveInvOffset
            && value->value("Generation", uint64_t{}) == LiveInvGeneration
            && value->value("Player", std::string{}) == lp->Path
            && value->value("Personal", false) == LivePersonalTab) {
            if (LiveInvOffset == 0) {
                LiveInvSnapshot = *value;
            } else {
                auto accumulated = LiveInvSnapshot.value("Items", Json::array());
                for (const auto& row : value->value("Items", Json::array())) accumulated.push_back(row);
                const auto loadout = LiveInvSnapshot.value("Loadout", Json::array());
                LiveInvSnapshot = *value;
                LiveInvSnapshot["Items"] = std::move(accumulated);
                LiveInvSnapshot["Loadout"] = loadout;
            }
            RebuildLeftItemsFromLiveSnapshot();
            const int next = value->value("NextOffset", LiveInvOffset);
            if (value->value("HasMore", false) && next > LiveInvOffset && next <= 1024) {
                LiveInvOffset = next;
                NeedLiveInventoryRead = true;
                Status = "Reading remaining inventory pages (" + std::to_string(LeftItems.size()) + " item(s) loaded)...";
            } else {
                Status = "Live inventory ready (" + std::to_string(LeftItems.size()) + " item(s)). Drag placards between panes, then click Confirm Transfer.";
            }
        } else {
            Status = receipt.value("Status", std::string("Could not read live inventory."));
        }
    } else if (std::chrono::steady_clock::now() - LiveInvStarted > std::chrono::seconds(15)) {
        LiveInvReqId = 0;
        Status = "Timed out reading live inventory. Click Refresh.";
    }
}

inline void AdvanceLiveTransfer() {
    if (!LiveTransfer.Active) return;
    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();

    // 1. Wait for current in-flight request if one is pending
    if (LiveTransfer.PendingReqId != 0) {
        Json receipt;
        if (SpawnToolRequests::TakeCompleted(LiveTransfer.PendingReqId, receipt)) {
            LiveTransfer.PendingReqId = 0;
            LiveTransfer.StepWaitStarted = std::chrono::steady_clock::now();
            if (!LiveTransfer.SubmittingWithdraw) {
                // Finished one live Deposit (VaultTakeItem via native RemoveFromSlot + SavePlayerState)
                const auto& item = LiveTransfer.PendingDeposits[LiveTransfer.DepositCursor];
                const auto vrIt = receipt.find("VaultTakeResult");
                if (vrIt != receipt.end() && vrIt->is_object() && vrIt->value("State", std::string{}) == "Confirmed") {
                    const auto confirmedPid = vrIt->value("ItemData", std::string{});
                    const auto confirmedPath = vrIt->value("Path", std::string{});
                    const auto confirmedInst = vrIt->value("Instance", std::string{});
                    const double confirmedDur = std::clamp(vrIt->value("Durability", item.Durability), 0.0, 1.0);
                    const int confirmedCount = std::clamp(vrIt->value("Count", item.Count), 1, 10000);
                    RVF::VaultEntry entry;
                    entry.Storage = RVF::StorageKind::SharedVaultFile;
                    entry.AssetPath = !confirmedPath.empty() ? confirmedPath : item.AssetPath;
                    entry.ItemData = !confirmedPid.empty() ? confirmedPid
                        : (!item.ItemData.empty() ? item.ItemData : entry.AssetPath);
                    entry.DisplayName = item.DisplayName;
                    entry.ModName = item.ModName;
                    entry.IconPath = item.IconPath;
                    entry.Count = confirmedCount;
                    entry.Durability = confirmedDur;
                    entry.ItemGuid = !confirmedInst.empty() ? confirmedInst : item.ItemGuid;
                    entry.OriginCharacterName = LiveTransfer.PlayerName;
                    entry.OriginCharacterGuid = LiveTransfer.PlayerGuid;
                    entry.OriginSection = item.Section;
                    entry.OriginSlot = item.Slot;
                    entry.Record = {
                        {"ItemData", entry.ItemData},
                        {"GUID", entry.ItemGuid.empty() ? RVF::NewRandomHexGuid() : entry.ItemGuid},
                        {"Count", entry.Count}
                    };
                    if (!entry.ItemData.empty()) {
                        RVF::CatalogRecord catRec;
                        catRec.PersistenceId = entry.ItemData;
                        catRec.Name = (entry.DisplayName == entry.ItemData) ? std::string{} : entry.DisplayName;
                        catRec.ModName = entry.ModName;
                        catRec.AssetPath = entry.AssetPath;
                        catRec.IconPath = entry.IconPath;
                        PendingCatalogUpdates.push_back(std::move(catRec));
                        FlushPersistenceCatalog(root);
                    }
                    try {
                        (void)RVF::DepositToSharedVault(root, std::move(entry), LiveTransfer.DefaultDepositBox, -1, true);
                        ++LiveTransfer.ConfirmedDeposits;
                    } catch (const std::exception& e) {
                        if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = e.what();
                    }
                } else {
                    if (LiveTransfer.FirstError.empty()) {
                        LiveTransfer.FirstError = receipt.value("Status", std::string("Item removal was not confirmed."));
                    }
                }
                ++LiveTransfer.DepositCursor;
            } else {
                // Finished batch Withdraw (GiveItems)
                std::vector<RVF::VaultEntry> retired;
                if (receipt.contains("GrantResults") && receipt["GrantResults"].is_array()) {
                    const auto& results = receipt["GrantResults"];
                    for (std::size_t i = 0; i < LiveTransfer.PendingWithdraws.size() && i < results.size(); ++i) {
                        if (results[i].value("State", std::string{}) == "Confirmed") {
                            retired.push_back(LiveTransfer.PendingWithdraws[i].first);
                            ++LiveTransfer.ConfirmedWithdraws;
                        } else if (LiveTransfer.FirstError.empty()) {
                            LiveTransfer.FirstError = results[i].value("Message", results[i].value("State", std::string("Rejected")));
                        }
                    }
                } else if (LiveTransfer.FirstError.empty()) {
                    LiveTransfer.FirstError = receipt.value("Status", std::string("Delivery unconfirmed"));
                }
                if (!retired.empty()) {
                    try { RVF::RetireUnifiedEntries(root, retired); }
                    catch (const std::exception& e) {
                        if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = e.what();
                    }
                }
                LiveTransfer.PendingWithdraws.clear();
            }
        } else if (std::chrono::steady_clock::now() - LiveTransfer.Started > std::chrono::seconds(20)) {
            LiveTransfer.PendingReqId = 0;
            LiveTransfer.Active = false;
            Status = "Transfer timed out waiting for game confirmation. Refresh before retrying.";
            return;
        } else {
            return;
        }
    }

    // 2. Submit next Deposit (VaultTakeItem -> deposit into recovery-vault.json)
    while (LiveTransfer.DepositCursor < LiveTransfer.PendingDeposits.size()) {
        if (SpawnToolRequests::IsWaiting()) {
            if (std::chrono::steady_clock::now() - LiveTransfer.StepWaitStarted > std::chrono::seconds(10)) {
                if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = "Game runtime stayed busy";
                break;
            }
            return;
        }
        const auto& item = LiveTransfer.PendingDeposits[LiveTransfer.DepositCursor];
        try {
            const int slotNum = item.RawLiveRow.value("Slot", std::stoi(item.Slot));
            const uint64_t reqId = ++RequestSeq;
            const Json req = {
                {"Action", "VaultTakeItem"},
                {"_Source", "HelpyRecoveryVault"},
                {"_RequestId", reqId},
                {"Player", LiveTransfer.PlayerPath},
                {"PlayerGuid", LiveTransfer.PlayerRawGuid},
                {"Generation", LiveTransfer.Generation},
                {"Personal", item.Personal},
                {"Slot", slotNum},
                {"Count", std::clamp(item.Count, 1, 10000)},
                {"Item", item.AssetPath},
                {"Instance", item.ItemGuid}
            };
            if (SpawnToolRequests::TrySubmit(req)) {
                LiveTransfer.SubmittingWithdraw = false;
                LiveTransfer.PendingReqId = reqId;
                LiveTransfer.Started = std::chrono::steady_clock::now();
                Status = "Depositing '" + item.DisplayName + "' (" + std::to_string(LiveTransfer.DepositCursor + 1)
                    + "/" + std::to_string(LiveTransfer.PendingDeposits.size()) + ") into Vault...";
                return;
            }
            // Runtime transiently busy — wait for next frame instead of skipping
            if (std::chrono::steady_clock::now() - LiveTransfer.StepWaitStarted <= std::chrono::seconds(5))
                return;
            if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = "Game runtime busy";
        } catch (const std::exception& e) {
            if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = e.what();
        }
        ++LiveTransfer.DepositCursor;
        LiveTransfer.StepWaitStarted = std::chrono::steady_clock::now();
    }

    // 3. Submit batch Withdraw (GiveItems -> retire from Vault)
    if (!LiveTransfer.PendingWithdraws.empty()) {
        if (SpawnToolRequests::IsWaiting()) {
            if (std::chrono::steady_clock::now() - LiveTransfer.StepWaitStarted <= std::chrono::seconds(10))
                return;
        }
        Json grantItems = Json::array();
        for (const auto& [entry, asset] : LiveTransfer.PendingWithdraws)
            grantItems.push_back({{"Item", asset}, {"Count", std::clamp(entry.Count, 1, 10000)}});
        const uint64_t reqId = ++RequestSeq;
        const Json req = {
            {"Action", "GiveItems"},
            {"_Source", "HelpyRecoveryVault"},
            {"_RequestId", reqId},
            {"Player", LiveTransfer.PlayerPath},
            {"Items", std::move(grantItems)}
        };
        if (SpawnToolRequests::TrySubmit(req)) {
            LiveTransfer.SubmittingWithdraw = true;
            LiveTransfer.PendingReqId = reqId;
            LiveTransfer.Started = std::chrono::steady_clock::now();
            Status = "Delivering " + std::to_string(LiveTransfer.PendingWithdraws.size())
                + " Vault item(s) to " + LiveTransfer.PlayerName + "...";
            return;
        }
        if (std::chrono::steady_clock::now() - LiveTransfer.StepWaitStarted <= std::chrono::seconds(5))
            return;
        if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = "Could not submit GiveItems request";
        LiveTransfer.PendingWithdraws.clear();
    }

    // 4. Transfer finished!
    const auto dep = LiveTransfer.ConfirmedDeposits;
    const auto wit = LiveTransfer.ConfirmedWithdraws;
    const auto err = LiveTransfer.FirstError;
    LiveTransfer = {};
    RefreshAll();
    Status = "Transfer finished: " + std::to_string(dep) + " deposited to Vault, "
        + std::to_string(wit) + " delivered to inventory."
        + (err.empty() ? "" : (" Note: " + err));
}

inline void ConfirmTransfer() {
    if (LiveTransfer.Active) return;
    if (StagedDepositKeys.empty() && StagedWithdrawIds.empty()) return;

    std::vector<LeftItem> deposits;
    for (const auto& item : LeftItems)
        if (StagedDepositKeys.contains(item.Key)) deposits.push_back(item);
    std::vector<RVF::VaultEntry> withdraws;
    for (const auto& entry : Vault.Items)
        if (StagedWithdrawIds.contains(entry.VaultId)) withdraws.push_back(entry);

    if (const auto* lp = FindLivePlayer(SelectedLeftSourceId)) {
        std::vector<LeftItem> validDeposits;
        for (const auto& d : deposits) {
            if (d.Equipped) { Status = "Unequip '" + d.DisplayName + "' before depositing it into the Vault."; return; }
            validDeposits.push_back(d);
        }
        std::vector<std::pair<RVF::VaultEntry, std::string>> validWithdraws;
        for (const auto& w : withdraws) {
            const std::string asset = ResolveAssetPath(w);
            if (asset.empty()) {
                Status = "Cannot deliver '" + ResolveDisplayName(w)
                    + "' live: its mod is not currently loaded (Asset path unresolved).";
                return;
            }
            validWithdraws.emplace_back(w, asset);
        }
        if (validWithdraws.size() > 64) {
            Status = "Stage at most 64 items per live withdrawal batch.";
            return;
        }
        LiveTransfer = {};
        LiveTransfer.Active = true;
        LiveTransfer.PendingDeposits = std::move(validDeposits);
        LiveTransfer.DefaultDepositBox = ActiveVaultBox;
        LiveTransfer.PendingWithdraws = std::move(validWithdraws);
        LiveTransfer.PlayerPath = lp->Path;
        LiveTransfer.PlayerName = lp->Name;
        LiveTransfer.PlayerRawGuid = lp->RawGuid;
        LiveTransfer.PlayerGuid = lp->Guid;
        LiveTransfer.Generation = LiveInvGeneration;
        LiveTransfer.StepWaitStarted = std::chrono::steady_clock::now();
        StagedDepositKeys.clear();
        StagedWithdrawIds.clear();
        AdvanceLiveTransfer();
        return;
    }

    if (const auto* src = FindSaveSource(SelectedLeftSourceId)) {
        try {
            std::vector<RVF::SaveItemRow> saveDeposits;
            for (const auto& d : deposits) {
                auto row = d.RawSaveRow;
                row.DisplayName = d.DisplayName;
                row.ModName = d.ModName;
                row.AssetPath = d.AssetPath;
                row.IconPath = d.IconPath;
                saveDeposits.push_back(std::move(row));
            }
            const std::string targetGuid = src->CharacterGuid;
            const auto allowOfflineWrite = [targetGuid]() -> bool {
                return HelpyGameProcess::GameStopped() || !IsCharacterLoadedLive(targetGuid);
            };
            const auto res = RVF::ExecuteOfflineTransfer(
                PS::RSSavesVaultSettings::RSSavesRoot(), *src, saveDeposits, withdraws,
                allowOfflineWrite, ActiveVaultBox);
            RefreshAll();
            Status = res.Message;
        } catch (const std::exception& e) {
            Status = std::string("Transfer blocked: ") + e.what();
        }
    }
}

inline void SelectLeftDetails(const LeftItem& item, const std::string& charName, const std::string& charGuid) {
    Details = {};
    Details.Valid = true;
    Details.FromVault = false;
    Details.SelectedKey = item.Key;
    Details.DisplayName = item.DisplayName;
    Details.ModName = item.ModName;
    Details.ItemData = item.ItemData;
    Details.AssetPath = item.AssetPath;
    Details.ItemGuid = item.ItemGuid;
    Details.Count = item.Count;
    Details.Durability = item.Durability;
    Details.OriginCharacterName = charName;
    Details.OriginCharacterGuid = charGuid;
    Details.OriginSection = item.Section;
    Details.OriginSlot = item.Slot;
    Details.Readiness = item.Live ? "In active inventory" : "In saved character file";
    Details.CanStageSelected = !item.Live || !item.Equipped;
    Details.SelectedIsStaged = StagedDepositKeys.contains(item.Key);
}

inline void SelectVaultDetails(const RVF::VaultEntry& entry) {
    Details = {};
    Details.Valid = true;
    Details.FromVault = true;
    Details.SelectedKey = entry.VaultId;
    Details.VaultBox = entry.Storage == RVF::StorageKind::SharedVaultFile ? entry.Box : -1;
    Details.VaultSlot = entry.Storage == RVF::StorageKind::SharedVaultFile ? entry.Slot : -1;
    Details.DisplayName = ResolveDisplayName(entry);
    Details.ModName = ResolveModName(entry);
    Details.ItemData = entry.ItemData;
    Details.AssetPath = ResolveAssetPath(entry);
    Details.ItemGuid = entry.ItemGuid;
    Details.Count = entry.Count;
    Details.Durability = entry.Durability;
    Details.OriginCharacterName = entry.OriginCharacterName.empty() ? "Unknown character" : entry.OriginCharacterName;
    Details.OriginCharacterGuid = entry.OriginCharacterGuid;
    Details.OriginSection = entry.OriginSection;
    Details.OriginSlot = entry.OriginSlot;
    Details.DepositedUtc = entry.DepositedUtc;
    const bool liveModReady = IsLiveModLoadedForEntry(entry);
    Details.Readiness = !Online ? "Offline (ready for offline save transfer)"
        : (liveModReady ? "Ready for live delivery" : "Mod not currently loaded");
    Details.CanStageSelected = true;
    Details.SelectedIsStaged = StagedWithdrawIds.contains(entry.VaultId);
}

inline int ActiveSection = 0; // 0=Vault & Recovery, 1=Worlds & Backups, 2=Character & Saves, 3=Live Players
inline std::function<void()> RenderWorldsBackups;
inline std::function<void()> RenderCharacterSaves;
inline std::function<void()> RenderLivePlayers;
inline void OpenSection(int section) { ActiveSection = std::clamp(section, 0, 3); }

inline void RenderVaultAndRecovery() {
    if (!Initialized) { Initialized = true; RefreshAll(); }
    PollLiveInventory();
    AdvanceLiveTransfer();
    PollOfflineCatalog();

    const auto& theme = HelpyImGuiTheme::Current;
    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
    const bool busy = LiveTransfer.Active || LiveInvReqId != 0;

    // Periodically pick up newly indexed LazyCatalog rows, GameStopped state & external recovery-vault.json updates (e.g. Helpy Cart -> Vault)
    const auto now = std::chrono::steady_clock::now();
    if (now >= NextVaultWatchCheck) {
        NextVaultWatchCheck = now + std::chrono::seconds(2);
        GameStopped = HelpyGameProcess::GameStoppedCached(PluginRuntimeServices::GameProcessId.load());
        if (SpawnToolRequests::IsAvailable()) SyncCatalogIndex();
        if (!busy && StagedDepositKeys.empty() && StagedWithdrawIds.empty()) {
            std::error_code ec;
            const auto vPath = RVF::VaultFilePath(root);
            if (fs::is_regular_file(vPath, ec)) {
                const auto mt = fs::last_write_time(vPath, ec);
                if (!ec && (!HasVaultFileMtime || mt != LastVaultFileMtime)) {
                    LastVaultFileMtime = mt;
                    HasVaultFileMtime = true;
                    try {
                        Vault = RVF::LoadUnifiedVault(root);
                        if (Vault.Shared.BoxCount < 1) Vault.Shared.BoxCount = 1;
                        ActiveVaultBox = std::clamp(ActiveVaultBox, 0, Vault.Shared.BoxCount - 1);
                    } catch (...) {}
                }
            }
        }
    }

    const auto* livePlayer = FindLivePlayer(SelectedLeftSourceId);
    const auto* saveSource = FindSaveSource(SelectedLeftSourceId);
    const std::string leftCharName = livePlayer ? livePlayer->Name : (saveSource ? saveSource->CharacterName : "None");
    const std::string leftCharGuid = livePlayer ? livePlayer->Guid : (saveSource ? saveSource->CharacterGuid : "");
    const bool saveCharIsLive = saveSource && !GameStopped && IsCharacterLoadedLive(saveSource->CharacterGuid);
    const bool leftReadOnly = saveSource && (!saveSource->Writable || saveCharIsLive);

    // Deferred UI actions executed cleanly after iteration
    std::string pendingMoveVaultId;
    int pendingMoveBox = -1, pendingMoveSlot = -1;
    std::string pendingRecoveryToVaultId;
    const ImGuiPayload* activeDrag = ImGui::GetDragDropPayload();
    const bool draggingDeposit = activeDrag && activeDrag->IsDataType("RV_DEPOSIT");
    const bool draggingVaultItem = activeDrag && activeDrag->IsDataType("RV_VAULT_ITEM");

    // Top control strip
    ImGui::BeginDisabled(busy);
    if (HelpyImGuiTheme::SoftButton("Refresh")) {
        OfflineCatalogScanned = false;
        ItemIconCache::RetryFailed();
        RefreshAll();
    }
    ImGui::SameLine();
    if (HelpyImGuiTheme::SoftButton("Open Vault folder")) {
        std::error_code ec; fs::create_directories(root, ec);
        ShellExecuteW(nullptr, L"open", root.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::EndDisabled();

    ImGui::TextWrapped("Drag placards between your character (left) and your PC-wide Vault or Recovery tab (right), then click Confirm Transfer.");
    if (!Status.empty()) ImGui::TextWrapped("%s%s", busy ? "Working · " : "", Status.c_str());

    const float footerHeight = theme.Y(152.0f);
    const float panesHeight = std::max(theme.Y(260.0f), ImGui::GetContentRegionAvail().y - footerHeight);

    // Two symmetric side-by-side placard panes
    if (ImGui::BeginTable("##rv-split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchSame, {0, panesHeight})) {
        ImGui::TableSetupColumn("Character", ImGuiTableColumnFlags_WidthStretch, 0.50f);
        ImGui::TableSetupColumn("Vault", ImGuiTableColumnFlags_WidthStretch, 0.50f);
        ImGui::TableNextRow();

        // ==================== LEFT PANEL: PLACARD INVENTORY (LIVE OR SAVED CHARACTER) ====================
        ImGui::TableSetColumnIndex(0);
        if (HelpyImGuiTheme::BeginPanel("##rv-left-pane", {0, panesHeight}, true, 0, true)) {
            const ImVec2 leftPaneMin = ImGui::GetWindowPos();
            const ImVec2 leftPaneSize = ImGui::GetWindowSize();
            const ImRect leftDropRect(leftPaneMin, {leftPaneMin.x + leftPaneSize.x, leftPaneMin.y + leftPaneSize.y});
            if (draggingVaultItem && !busy && !leftReadOnly) {
                ImGui::GetWindowDrawList()->AddRect(leftDropRect.Min, leftDropRect.Max,
                    ImGui::GetColorU32(theme.accentHover), theme.X(theme.childRounding), 0, theme.X(2.5f));
            }
            if (!busy && !leftReadOnly && ImGui::BeginDragDropTargetCustom(leftDropRect, ImGui::GetID("##rv-drop-left-outer"))) {
                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                    if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                        StagedWithdrawIds.insert(std::string(static_cast<const char*>(payload->Data)));
                    }
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::TextUnformatted("Character / Save");
            ImGui::BeginDisabled(busy);
            std::string comboLabel = livePlayer ? ("[Live] " + livePlayer->Name)
                : (saveSource ? saveSource->Label : "Choose character or save...");
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##rv-left-source", comboLabel.c_str())) {
                for (const auto& p : Players) {
                    const std::string id = "live:" + p.Path;
                    const std::string lbl = "[Live] " + p.Name + (p.Local ? " (Active)" : "");
                    ImGui::PushID(id.c_str());
                    if (ImGui::Selectable(lbl.c_str(), SelectedLeftSourceId == id)) {
                        SelectedLeftSourceId = id;
                        StagedDepositKeys.clear();
                        StagedWithdrawIds.clear();
                        StartLiveInventoryRead();
                    }
                    ImGui::PopID();
                }
                for (const auto& s : SaveSources) {
                    ImGui::PushID(s.Id.c_str());
                    if (ImGui::Selectable(s.Label.c_str(), SelectedLeftSourceId == s.Id)) {
                        SelectedLeftSourceId = s.Id;
                        StagedDepositKeys.clear();
                        StagedWithdrawIds.clear();
                        NeedLiveInventoryRead = false;
                        LiveInvReqId = 0;
                        LoadOfflineLeftItems();
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }

            if (livePlayer) {
                if (ImGui::BeginTabBar("##rv-live-groups", ImGuiTabBarFlags_FittingPolicyScroll)) {
                    for (const auto* tab : {"All", "Inventory", "Quick slots", "Personal", "Equipped"}) {
                        if (ImGui::BeginTabItem(tab)) {
                            if (LiveGroupTab != tab) {
                                LiveGroupTab = tab;
                                const bool wantPersonal = (LiveGroupTab == "Personal");
                                if (LivePersonalTab != wantPersonal) {
                                    LivePersonalTab = wantPersonal;
                                    StagedDepositKeys.clear();
                                    StartLiveInventoryRead();
                                }
                            }
                            ImGui::EndTabItem();
                        }
                    }
                    ImGui::EndTabBar();
                }
            } else if (saveSource && !saveSource->Writable) {
                ImGui::TextDisabled("Read-only mirror: drag placards right to copy into the Vault.");
            } else if (saveCharIsLive) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme.warning);
                ImGui::TextWrapped("This character is currently loaded live. Switch to [Live] %s above to transfer items.", saveSource->CharacterName.c_str());
                ImGui::PopStyleColor();
            } else if (saveSource && saveSource->Kind == RVF::SaveSourceKind::GamePassJournal) {
                ImGui::TextDisabled(saveSource->QueuedPending
                    ? "Xbox / Game Pass transfer queued! Additional transfers stack cleanly; load in Game Pass once to apply."
                    : "Xbox / Game Pass saved character: confirmed transfers queue safely and apply once on next Game Pass load.");
            } else if (saveSource && !GameStopped) {
                ImGui::TextDisabled("Offline character save (not loaded live): safe to transfer with Vault.");
            }
            ImGui::EndDisabled();

            ImGui::SetNextItemWidth(-1);
            HelpyTextInput::InputTextWithHint("##rv-left-filter", "Search character items...", LeftSearch, sizeof(LeftSearch));
            const std::string qLeft = LowerAscii(LeftSearch);

            std::vector<const LeftItem*> visibleLeft;
            visibleLeft.reserve(LeftItems.size());
            for (const auto& item : LeftItems) {
                if (livePlayer) {
                    if (LiveGroupTab == "All") {
                        if (item.Equipped) continue;
                    } else if (LiveGroupTab == "Personal") {
                        if (!item.Personal) continue;
                    } else if (LiveGroupTab == "Equipped") {
                        if (!item.Equipped) continue;
                    } else if (item.Group != LiveGroupTab) {
                        continue;
                    }
                }
                if (!qLeft.empty() && LowerAscii(item.DisplayName + " " + item.ModName + " " + item.ItemData + " " + item.Section + " " + item.Group).find(qLeft) == std::string::npos)
                    continue;
                visibleLeft.push_back(&item);
            }

            if (ImGui::BeginChild("##rv-left-placards", {0, 0}, false)) {
                const ImVec2 dropMin = ImGui::GetWindowPos();
                const ImVec2 dropSize = ImGui::GetWindowSize();
                const float gap = ImGui::GetStyle().ItemSpacing.x;
                const float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
                const int cols = ItemBayLayout::Columns(availW, theme.X(theme.gridMinCardWidth), gap, theme.itemGridColumns);
                const float cardW = std::max(1.0f, (availW - gap * (cols - 1)) / cols);
                const float cardH = theme.Y(theme.gridCardHeight);

                auto* draw = ImGui::GetWindowDrawList();
                ImGuiListClipper clip;
                clip.Begin(static_cast<int>((visibleLeft.size() + cols - 1) / cols), cardH + ImGui::GetStyle().ItemSpacing.y);
                while (clip.Step()) {
                    for (int line = clip.DisplayStart; line < clip.DisplayEnd; ++line) {
                        for (int col = 0; col < cols; ++col) {
                            const std::size_t idx = static_cast<std::size_t>(line) * cols + col;
                            if (idx >= visibleLeft.size()) break;
                            const auto& item = *visibleLeft[idx];
                            if (col) ImGui::SameLine();

                            ImGui::PushID(("L:" + item.Key).c_str());
                            const bool staged = StagedDepositKeys.contains(item.Key);
                            const bool selected = Details.Valid && !Details.FromVault && Details.SelectedKey == item.Key;
                            const Json placardRow = BuildPlacardRow(item.ItemData, item.AssetPath, item.DisplayName,
                                item.IconPath, item.Count, item.Live ? &item.RawLiveRow : nullptr);

                            const ImVec2 a = ImGui::GetCursorScreenPos();
                            const ImVec2 b(a.x + cardW, a.y + cardH);
                            if (ImGui::InvisibleButton("##left-placard", {cardW, cardH}, ImGuiButtonFlags_EnableNav)) {
                                SelectLeftDetails(item, leftCharName, leftCharGuid);
                            }
                            const bool hovered = ImGui::IsItemHovered();
                            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !busy && (!item.Live || !item.Equipped)) {
                                if (staged) StagedDepositKeys.erase(item.Key);
                                else StagedDepositKeys.insert(item.Key);
                                SelectLeftDetails(item, leftCharName, leftCharGuid);
                            }

                            ItemGridPicker::DrawPlacard(placardRow, a, b, selected || staged, hovered);
                            DrawCountOverlay(draw, a, cardW, item.Count);
                            if (staged) {
                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "-> Vault",
                                    ImGui::GetColorU32(theme.warning), ImGui::GetColorU32(theme.onAccent));
                            } else if (item.Equipped) {
                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Eq",
                                    ImGui::GetColorU32(theme.panel), ImGui::GetColorU32(theme.textDisabled));
                            }

                            // IMPORTANT: BeginDragDropSource MUST run immediately after InvisibleButton (BEFORE context menu / tooltip!)
                            if (!busy && (!item.Live || !item.Equipped)
                                && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                                ImGui::SetDragDropPayload("RV_DEPOSIT", item.Key.c_str(), item.Key.size() + 1);
                                ItemGridPicker::HeldItem(placardRow, "Deposit -> Vault");
                                ImGui::EndDragDropSource();
                            }

                            if (!busy && ImGui::BeginPopupContextItem("##rv-left-ctx")) {
                                ImGui::TextUnformatted(item.DisplayName.c_str());
                                ImGui::Separator();
                                const bool canDeposit = !item.Live || !item.Equipped;
                                if (ImGui::MenuItem(staged ? "Undo Deposit" : "Stage -> Vault", nullptr, false, canDeposit)) {
                                    if (staged) StagedDepositKeys.erase(item.Key);
                                    else StagedDepositKeys.insert(item.Key);
                                    SelectLeftDetails(item, leftCharName, leftCharGuid);
                                }
                                ImGui::EndPopup();
                            }

                            if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                                ImGui::BeginTooltip();
                                ImGui::Text("%s  (\xC3\x97%d)", item.DisplayName.c_str(), item.Count);
                                if (!item.ModName.empty()) ImGui::TextDisabled("Mod: %s", item.ModName.c_str());
                                ImGui::TextDisabled("%s · Slot #%s", item.Section.c_str(), item.Slot.c_str());
                                if (item.Live && item.Equipped)
                                    ImGui::TextColored(theme.warning, "Unequip before depositing into Vault");
                                else
                                    ImGui::TextDisabled("Drag right to deposit · Double-click to stage -> Vault");
                                ImGui::EndTooltip();
                            }
                            ImGui::PopID();
                        }
                    }
                }
                if (visibleLeft.empty()) {
                    ImGui::TextDisabled(LiveInvReqId || NeedLiveInventoryRead
                        ? "Reading live inventory..."
                        : (livePlayer ? "No items in this tab." : "No character items found."));
                }

                // Drop target on entire left placard viewport for Right -> Left withdrawals
                if (!busy && !leftReadOnly && ImGui::BeginDragDropTargetCustom(ImRect(dropMin, {dropMin.x + dropSize.x, dropMin.y + dropSize.y}), ImGui::GetID("##rv-drop-left"))) {
                    if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                        if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                            StagedWithdrawIds.insert(std::string(static_cast<const char*>(payload->Data)));
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
            }
            ImGui::EndChild();
        }
        HelpyImGuiTheme::EndPanel();

        // ==================== RIGHT PANEL: IDENTICAL PLACARD GRID (VAULT BOXES + RECOVERY TAB) ====================
        ImGui::TableSetColumnIndex(1);
        if (HelpyImGuiTheme::BeginPanel("##rv-right-pane", {0, panesHeight}, true, 0, true)) {
            const ImVec2 rightPaneMin = ImGui::GetWindowPos();
            const ImVec2 rightPaneSize = ImGui::GetWindowSize();
            const ImRect rightDropRect(rightPaneMin, {rightPaneMin.x + rightPaneSize.x, rightPaneMin.y + rightPaneSize.y});
            if (draggingDeposit && !busy) {
                ImGui::GetWindowDrawList()->AddRect(rightDropRect.Min, rightDropRect.Max,
                    ImGui::GetColorU32(theme.warning), theme.X(theme.childRounding), 0, theme.X(2.5f));
            }
            if (!busy && ImGui::BeginDragDropTargetCustom(rightDropRect, ImGui::GetID("##rv-drop-right-outer"))) {
                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_DEPOSIT")) {
                    if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                        StagedDepositKeys.insert(std::string(static_cast<const char*>(payload->Data)));
                    }
                }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::BeginTabBar("##rv-right-tabs")) {
                // ---------- TAB 1: NORMAL VAULT (PAGINATED 60-SLOT BOXES — NO PLACEHOLDER BOXES) ----------
                const std::string vaultTabLabel = "Vault (" + std::to_string(Vault.Shared.Items.size()) + ")###rv-tab-vault";
                if (ImGui::BeginTabItem(vaultTabLabel.c_str())) {
                    const int boxCount = std::max(1, Vault.Shared.BoxCount);
                    ActiveVaultBox = std::clamp(ActiveVaultBox, 0, boxCount - 1);

                    // Collect items belonging to ActiveVaultBox, sorted by Slot
                    std::vector<const RVF::VaultEntry*> boxItems;
                    for (const auto& entry : Vault.Shared.Items) {
                        if (entry.Box == ActiveVaultBox) boxItems.push_back(&entry);
                    }
                    std::sort(boxItems.begin(), boxItems.end(), [](const RVF::VaultEntry* a, const RVF::VaultEntry* b) {
                        return a->Slot < b->Slot;
                    });
                    const int usedInBox = static_cast<int>(boxItems.size());

                    // Pagination controls + "+ New 60-Slot Box"
                    ImGui::BeginDisabled(busy || ActiveVaultBox <= 0);
                    if (HelpyImGuiTheme::SoftButton("< Prev##rv-prev-box")) --ActiveVaultBox;
                    ImGui::EndDisabled();
                    if (!busy && ActiveVaultBox > 0 && ImGui::BeginDragDropTarget()) {
                        if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                            if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                                const auto freeSlot = RVF::FindFirstFreeSlot(Vault.Shared, ActiveVaultBox - 1, -1);
                                if (freeSlot.first == ActiveVaultBox - 1) {
                                    pendingMoveVaultId = static_cast<const char*>(payload->Data);
                                    pendingMoveBox = freeSlot.first;
                                    pendingMoveSlot = freeSlot.second;
                                } else {
                                    Status = "Box " + std::to_string(ActiveVaultBox) + " is full.";
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }

                    ImGui::SameLine();
                    const std::string boxName = (ActiveVaultBox < static_cast<int>(Vault.Shared.BoxNames.size())
                        && !Vault.Shared.BoxNames[ActiveVaultBox].empty())
                        ? Vault.Shared.BoxNames[ActiveVaultBox]
                        : ("Box " + std::to_string(ActiveVaultBox + 1));
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("%s  (%d / %d)  [%d / %d]", boxName.c_str(), usedInBox, RVF::SlotsPerBox, ActiveVaultBox + 1, boxCount);

                    ImGui::SameLine();
                    ImGui::BeginDisabled(busy || ActiveVaultBox + 1 >= boxCount);
                    if (HelpyImGuiTheme::SoftButton("Next >##rv-next-box")) ++ActiveVaultBox;
                    ImGui::EndDisabled();
                    if (!busy && ActiveVaultBox + 1 < boxCount && ImGui::BeginDragDropTarget()) {
                        if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                            if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                                const auto freeSlot = RVF::FindFirstFreeSlot(Vault.Shared, ActiveVaultBox + 1, -1);
                                if (freeSlot.first == ActiveVaultBox + 1) {
                                    pendingMoveVaultId = static_cast<const char*>(payload->Data);
                                    pendingMoveBox = freeSlot.first;
                                    pendingMoveSlot = freeSlot.second;
                                } else {
                                    Status = "Box " + std::to_string(ActiveVaultBox + 2) + " is full.";
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }

                    ImGui::SameLine();
                    ImGui::BeginDisabled(busy || boxCount >= RVF::MaxBoxes);
                    if (HelpyImGuiTheme::SoftButton("+ New 60-Slot Box##rv-new-box")) {
                        try {
                            const int newBox = RVF::AddVaultBox(root);
                            ActiveVaultBox = newBox;
                            RefreshAll();
                            Status = "Created Box " + std::to_string(newBox + 1) + " (60 slots).";
                        } catch (const std::exception& e) {
                            Status = e.what();
                        }
                    }
                    ImGui::EndDisabled();

                    ImGui::SetNextItemWidth(-1);
                    HelpyTextInput::InputTextWithHint("##rv-right-filter", "Search Vault items or origin character...", RightSearch, sizeof(RightSearch));
                    const std::string qRight = LowerAscii(RightSearch);

                    if (!qRight.empty()) {
                        std::map<int, int> matchesByBox;
                        for (const auto& entry : Vault.Shared.Items) {
                            const std::string name = ResolveDisplayName(entry);
                            const std::string modName = ResolveModName(entry);
                            if (LowerAscii(name + " " + modName + " " + entry.ItemData + " " + entry.OriginCharacterName + " " + entry.OriginSection).find(qRight) != std::string::npos)
                                ++matchesByBox[entry.Box];
                        }
                        if (!matchesByBox.empty()) {
                            ImGui::TextDisabled("Matches:");
                            for (const auto& [b, cnt] : matchesByBox) {
                                ImGui::SameLine();
                                const std::string jump = "Box " + std::to_string(b + 1) + " (" + std::to_string(cnt) + ")##rv-jmp-" + std::to_string(b);
                                if (ImGui::SmallButton(jump.c_str())) ActiveVaultBox = b;
                            }
                        }
                    }

                    // Filter visible stored items in this box + gather staged incoming deposits as preview placards
                    std::vector<const RVF::VaultEntry*> visibleBoxItems;
                    for (const auto* entry : boxItems) {
                        const std::string name = ResolveDisplayName(*entry);
                        const std::string modName = ResolveModName(*entry);
                        if (!qRight.empty() && LowerAscii(name + " " + modName + " " + entry->ItemData + " " + entry->OriginCharacterName + " " + entry->OriginSection).find(qRight) == std::string::npos)
                            continue;
                        visibleBoxItems.push_back(entry);
                    }
                    std::vector<const LeftItem*> stagedIncoming;
                    for (const auto& item : LeftItems) {
                        if (StagedDepositKeys.contains(item.Key)) stagedIncoming.push_back(&item);
                    }

                    // Identical placard grid to Left Panel (no empty placeholder boxes!)
                    if (ImGui::BeginChild("##rv-box-grid", {0, 0}, false)) {
                        const ImVec2 dropMin = ImGui::GetWindowPos();
                        const ImVec2 dropSize = ImGui::GetWindowSize();
                        const float gap = ImGui::GetStyle().ItemSpacing.x;
                        const float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
                        const int cols = ItemBayLayout::Columns(availW, theme.X(theme.gridMinCardWidth), gap, theme.itemGridColumns);
                        const float cardW = std::max(1.0f, (availW - gap * (cols - 1)) / cols);
                        const float cardH = theme.Y(theme.gridCardHeight);
                        auto* draw = ImGui::GetWindowDrawList();

                        const std::size_t totalCards = visibleBoxItems.size() + stagedIncoming.size();
                        if (totalCards == 0) {
                            ImGui::Spacing();
                            ImGui::TextDisabled("%s is empty (0 / %d). Drag item placards here from the left to deposit them, or use Send to Vault in Helpy Cart.",
                                boxName.c_str(), RVF::SlotsPerBox);
                        } else {
                            ImGuiListClipper clip;
                            clip.Begin(static_cast<int>((totalCards + cols - 1) / cols), cardH + ImGui::GetStyle().ItemSpacing.y);
                            while (clip.Step()) {
                                for (int line = clip.DisplayStart; line < clip.DisplayEnd; ++line) {
                                    for (int col = 0; col < cols; ++col) {
                                        const std::size_t idx = static_cast<std::size_t>(line) * cols + col;
                                        if (idx >= totalCards) break;
                                        if (col) ImGui::SameLine();

                                        const ImVec2 a = ImGui::GetCursorScreenPos();
                                        const ImVec2 b(a.x + cardW, a.y + cardH);

                                        if (idx < visibleBoxItems.size()) {
                                            const RVF::VaultEntry* entry = visibleBoxItems[idx];
                                            ImGui::PushID(("V:" + entry->VaultId).c_str());

                                            const std::string name = ResolveDisplayName(*entry);
                                            const std::string modName = ResolveModName(*entry);
                                            const std::string asset = ResolveAssetPath(*entry);
                                            const bool readyLive = IsLiveModLoadedForEntry(*entry);
                                            const bool staged = StagedWithdrawIds.contains(entry->VaultId);
                                            const bool selected = Details.Valid && Details.FromVault && Details.SelectedKey == entry->VaultId;
                                            const Json placardRow = BuildPlacardRow(entry->ItemData, asset, name, entry->IconPath, entry->Count);

                                            if (ImGui::InvisibleButton("##vault-placard", {cardW, cardH}, ImGuiButtonFlags_EnableNav)) {
                                                SelectVaultDetails(*entry);
                                            }
                                            const bool hovered = ImGui::IsItemHovered();
                                            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
                                                && !busy && !leftReadOnly && (!livePlayer || readyLive)) {
                                                if (staged) StagedWithdrawIds.erase(entry->VaultId);
                                                else StagedWithdrawIds.insert(entry->VaultId);
                                                SelectVaultDetails(*entry);
                                            }

                                            ItemGridPicker::DrawPlacard(placardRow, a, b, selected || staged, hovered);
                                            DrawCountOverlay(draw, a, cardW, entry->Count);
                                            if (staged) {
                                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "<- Claim",
                                                    ImGui::GetColorU32(theme.accent), ImGui::GetColorU32(theme.onAccent));
                                            } else if (Online && !readyLive) {
                                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Mod missing",
                                                    ImGui::GetColorU32(theme.panel), ImGui::GetColorU32(theme.warning));
                                            }

                                            // IMPORTANT: Drag source + swap target MUST run immediately after InvisibleButton!
                                            if (!busy && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                                                ImGui::SetDragDropPayload("RV_VAULT_ITEM", entry->VaultId.c_str(), entry->VaultId.size() + 1);
                                                ItemGridPicker::HeldItem(placardRow, "Vault Item");
                                                ImGui::EndDragDropSource();
                                            }
                                            if (!busy && ImGui::BeginDragDropTarget()) {
                                                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                                                    if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                                                        pendingMoveVaultId = static_cast<const char*>(payload->Data);
                                                        pendingMoveBox = entry->Box;
                                                        pendingMoveSlot = entry->Slot;
                                                    }
                                                }
                                                ImGui::EndDragDropTarget();
                                            }

                                            if (!busy && ImGui::BeginPopupContextItem("##rv-slot-ctx")) {
                                                ImGui::TextUnformatted(name.c_str());
                                                ImGui::Separator();
                                                const bool canWithdraw = !leftReadOnly && (!livePlayer || readyLive);
                                                if (ImGui::MenuItem(staged ? "Undo Withdraw" : ("Stage Withdraw -> " + leftCharName).c_str(), nullptr, false, canWithdraw)) {
                                                    if (staged) StagedWithdrawIds.erase(entry->VaultId);
                                                    else StagedWithdrawIds.insert(entry->VaultId);
                                                    SelectVaultDetails(*entry);
                                                }
                                                if (boxCount > 1 && ImGui::BeginMenu("Move to Box")) {
                                                    for (int bIdx = 0; bIdx < boxCount; ++bIdx) {
                                                        if (bIdx == ActiveVaultBox) continue;
                                                        const std::string bLabel = "Box " + std::to_string(bIdx + 1);
                                                        if (ImGui::MenuItem(bLabel.c_str())) {
                                                            const auto freeSlot = RVF::FindFirstFreeSlot(Vault.Shared, bIdx, -1);
                                                            if (freeSlot.first == bIdx) {
                                                                pendingMoveVaultId = entry->VaultId;
                                                                pendingMoveBox = bIdx;
                                                                pendingMoveSlot = freeSlot.second;
                                                            } else {
                                                                Status = bLabel + " is full.";
                                                            }
                                                        }
                                                    }
                                                    ImGui::EndMenu();
                                                }
                                                ImGui::Separator();
                                                ImGui::PushStyleColor(ImGuiCol_Text, theme.error);
                                                if (ImGui::MenuItem("Delete...")) {
                                                    PendingDeleteEntry = *entry;
                                                    PendingDeleteOpen = true;
                                                }
                                                ImGui::PopStyleColor();
                                                ImGui::EndPopup();
                                            }

                                            if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                                                ImGui::BeginTooltip();
                                                ImGui::Text("%s  (\xC3\x97%d)", name.c_str(), entry->Count);
                                                if (!modName.empty()) ImGui::TextDisabled("Mod: %s", modName.c_str());
                                                ImGui::TextDisabled("%s · Slot #%d", boxName.c_str(), entry->Slot + 1);
                                                ImGui::Text("Origin: %s (%s)", entry->OriginCharacterName.c_str(), entry->OriginSection.c_str());
                                                if (Online && !readyLive) ImGui::TextColored(theme.warning, "Mod not currently loaded");
                                                ImGui::TextDisabled("Drag left to withdraw · Double-click to stage · Right-click for options");
                                                ImGui::EndTooltip();
                                            }
                                            ImGui::PopID();
                                        } else {
                                            // Staged incoming deposit preview placard (click/double-click to unstage)
                                            const LeftItem* incoming = stagedIncoming[idx - visibleBoxItems.size()];
                                            ImGui::PushID(("INC:" + incoming->Key).c_str());
                                            const Json placardRow = BuildPlacardRow(incoming->ItemData, incoming->AssetPath,
                                                incoming->DisplayName, incoming->IconPath, incoming->Count,
                                                incoming->Live ? &incoming->RawLiveRow : nullptr);
                                            if (ImGui::InvisibleButton("##vault-incoming", {cardW, cardH}, ImGuiButtonFlags_EnableNav)) {
                                                SelectLeftDetails(*incoming, leftCharName, leftCharGuid);
                                            }
                                            const bool hovered = ImGui::IsItemHovered();
                                            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !busy) {
                                                StagedDepositKeys.erase(incoming->Key);
                                            }
                                            ItemGridPicker::DrawPlacard(placardRow, a, b, true, hovered);
                                            draw->AddRect(a, b, ImGui::GetColorU32(theme.warning), theme.X(theme.childRounding), 0, theme.X(2.0f));
                                            DrawCountOverlay(draw, a, cardW, incoming->Count);
                                            DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Pending",
                                                ImGui::GetColorU32(theme.warning), ImGui::GetColorU32(theme.onAccent));
                                            if (hovered) {
                                                ImGui::BeginTooltip();
                                                ImGui::Text("%s  (\xC3\x97%d)", incoming->DisplayName.c_str(), incoming->Count);
                                                ImGui::TextColored(theme.warning, "Staged to deposit into %s — click Confirm Transfer", boxName.c_str());
                                                ImGui::TextDisabled("Double-click to undo staging");
                                                ImGui::EndTooltip();
                                            }
                                            ImGui::PopID();
                                        }
                                    }
                                }
                            }
                        }

                        // Drop target on entire Right Panel placard viewport for Left -> Right deposits
                        if (!busy && ImGui::BeginDragDropTargetCustom(ImRect(dropMin, {dropMin.x + dropSize.x, dropMin.y + dropSize.y}), ImGui::GetID("##rv-drop-vault"))) {
                            if (const auto* payload = ImGui::AcceptDragDropPayload("RV_DEPOSIT")) {
                                if (payload->DataSize > 1 && static_cast<const char*>(payload->Data)[payload->DataSize - 1] == '\0') {
                                    StagedDepositKeys.insert(std::string(static_cast<const char*>(payload->Data)));
                                }
                            }
                            ImGui::EndDragDropTarget();
                        }
                    }
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }

                // ---------- TAB 2: RECOVERY (IDENTICAL PLACARDS FOR KEPT MOD ITEMS + KEPT PROGRESS) ----------
                const std::string recTabLabel = "Recovery (" + std::to_string(Vault.RecoveryItems.size()) + ")###rv-tab-recovery";
                if (ImGui::BeginTabItem(recTabLabel.c_str())) {
                    ImGui::BeginDisabled(busy);
                    bool hold = HoldInVault;
                    if (HelpyImGuiTheme::Toggle("Hold returned mod items in Recovery tab (GE-style)", &hold)) {
                        try {
                            PS::RSSavesVaultSettings::SetHoldItemsInVault(hold, root);
                            HoldInVault = hold;
                            Status = hold
                                ? "GE-style mode ON: returned mod items wait in the Recovery tab until you claim or move them to a Vault box."
                                : "Auto-restore mode ON: returned items auto-fill free bag slots; overflow waits in Recovery.";
                        } catch (const std::exception& e) { Status = e.what(); }
                    }
                    ImGui::EndDisabled();

                    ImGui::SetNextItemWidth(-1);
                    HelpyTextInput::InputTextWithHint("##rv-rec-filter", "Search recovered items or character...", RightSearch, sizeof(RightSearch));
                    const std::string qRec = LowerAscii(RightSearch);

                    if (ImGui::BeginChild("##rv-recovery-list", {0, 0}, false)) {
                        ImGui::TextDisabled("Recovered Mod Items & Rescued Loadout Gear (%zu)", Vault.RecoveryItems.size());

                        std::vector<const RVF::VaultEntry*> visibleRec;
                        for (const auto& entry : Vault.RecoveryItems) {
                            const std::string name = ResolveDisplayName(entry);
                            const std::string modName = ResolveModName(entry);
                            if (!qRec.empty() && LowerAscii(name + " " + modName + " " + entry.ItemData + " " + entry.OriginCharacterName + " " + entry.OriginSection).find(qRec) == std::string::npos)
                                continue;
                            visibleRec.push_back(&entry);
                        }

                        if (visibleRec.empty()) {
                            ImGui::TextDisabled("  No recovered or overflow mod items are waiting.");
                        } else {
                            const float gap = ImGui::GetStyle().ItemSpacing.x;
                            const float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
                            const int cols = ItemBayLayout::Columns(availW, theme.X(theme.gridMinCardWidth), gap, theme.itemGridColumns);
                            const float cardW = std::max(1.0f, (availW - gap * (cols - 1)) / cols);
                            const float cardH = theme.Y(theme.gridCardHeight);
                            auto* draw = ImGui::GetWindowDrawList();

                            for (std::size_t i = 0; i < visibleRec.size(); ++i) {
                                const auto& entry = *visibleRec[i];
                                if (i % cols != 0) ImGui::SameLine();
                                ImGui::BeginGroup();
                                ImGui::PushID(("REC:" + entry.VaultId).c_str());

                                const std::string name = ResolveDisplayName(entry);
                                const std::string modName = ResolveModName(entry);
                                const std::string asset = ResolveAssetPath(entry);
                                const bool readyLive = IsLiveModLoadedForEntry(entry);
                                const bool staged = StagedWithdrawIds.contains(entry.VaultId);
                                const bool selected = Details.Valid && Details.FromVault && Details.SelectedKey == entry.VaultId;
                                const Json placardRow = BuildPlacardRow(entry.ItemData, asset, name, entry.IconPath, entry.Count);

                                const ImVec2 a = ImGui::GetCursorScreenPos();
                                const ImVec2 b(a.x + cardW, a.y + cardH);
                                if (ImGui::InvisibleButton("##rec-placard", {cardW, cardH}, ImGuiButtonFlags_EnableNav)) {
                                    SelectVaultDetails(entry);
                                }
                                const bool hovered = ImGui::IsItemHovered();
                                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
                                    && !busy && !leftReadOnly && (!livePlayer || readyLive)) {
                                    if (staged) StagedWithdrawIds.erase(entry.VaultId);
                                    else StagedWithdrawIds.insert(entry.VaultId);
                                    SelectVaultDetails(entry);
                                }

                                ItemGridPicker::DrawPlacard(placardRow, a, b, selected || staged, hovered);
                                DrawCountOverlay(draw, a, cardW, entry.Count);
                                if (staged) {
                                    DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "<- Claim",
                                        ImGui::GetColorU32(theme.accent), ImGui::GetColorU32(theme.onAccent));
                                } else if (Online && !readyLive) {
                                    DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Missing mod",
                                        ImGui::GetColorU32(theme.panel), ImGui::GetColorU32(theme.warning));
                                }

                                // Drag source MUST run immediately after InvisibleButton (BEFORE context menu / tooltip / buttons!)
                                if (!busy && !leftReadOnly
                                    && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                                    ImGui::SetDragDropPayload("RV_VAULT_ITEM", entry.VaultId.c_str(), entry.VaultId.size() + 1);
                                    ItemGridPicker::HeldItem(placardRow, "Recovered Item");
                                    ImGui::EndDragDropSource();
                                }

                                if (!busy && ImGui::BeginPopupContextItem("##rv-rec-ctx")) {
                                    ImGui::TextUnformatted(name.c_str());
                                    if (!modName.empty()) ImGui::TextDisabled("Mod: %s", modName.c_str());
                                    ImGui::Separator();
                                    const bool canWithdraw = !leftReadOnly && (!livePlayer || readyLive);
                                    if (ImGui::MenuItem(staged ? "Undo Claim" : ("Stage Claim -> " + leftCharName).c_str(), nullptr, false, canWithdraw)) {
                                        if (staged) StagedWithdrawIds.erase(entry.VaultId);
                                        else StagedWithdrawIds.insert(entry.VaultId);
                                        SelectVaultDetails(entry);
                                    }
                                    const std::string moveLbl = "Move to Vault Box " + std::to_string(ActiveVaultBox + 1);
                                    if (ImGui::MenuItem(moveLbl.c_str())) {
                                        pendingRecoveryToVaultId = entry.VaultId;
                                    }
                                    ImGui::Separator();
                                    ImGui::PushStyleColor(ImGuiCol_Text, theme.error);
                                    if (ImGui::MenuItem("Delete...")) {
                                        PendingDeleteEntry = entry;
                                        PendingDeleteOpen = true;
                                    }
                                    ImGui::PopStyleColor();
                                    ImGui::EndPopup();
                                }

                                if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                                    ImGui::BeginTooltip();
                                    ImGui::Text("%s  (\xC3\x97%d)", name.c_str(), entry.Count);
                                    if (!modName.empty()) ImGui::TextDisabled("Mod: %s", modName.c_str());
                                    ImGui::Text("Origin: %s (%s)", entry.OriginCharacterName.c_str(), entry.OriginSection.c_str());
                                    if (Online && !readyLive) ImGui::TextColored(theme.warning, "Re-enable its mod to claim live, or move to Vault");
                                    else ImGui::TextDisabled("Drag left to claim · Double-click to stage · Right-click to delete");
                                    ImGui::EndTooltip();
                                }

                                ImGui::BeginDisabled(busy);
                                const std::string toBoxLbl = "-> Box " + std::to_string(ActiveVaultBox + 1) + "##to-box";
                                if (ImGui::Button(toBoxLbl.c_str(), {cardW, 0})) {
                                    pendingRecoveryToVaultId = entry.VaultId;
                                }
                                ImGui::EndDisabled();

                                ImGui::PopID();
                                ImGui::EndGroup();
                            }
                        }

                        // Kept Skills, Unlocks, Recipes, Journals, Spells, Quests, and World Buildings
                        ImGui::Spacing();
                        ImGui::Separator();
                        std::size_t keptSkillCount = 0, keptProgressCount = 0, keptWorldCount = 0;
                        for (const auto& c : Vault.RSSavesSnapshot.Characters) { keptSkillCount += c.Skills.size(); keptProgressCount += c.ProgressTotal(); }
                        for (const auto& w : Vault.RSSavesSnapshot.WorldBuildings) keptWorldCount += w.PieceCount;
                        ImGui::Text("Auto-Restored Kept Progress (%zu skills, %zu unlocks, %zu world buildings)",
                            keptSkillCount, keptProgressCount, keptWorldCount);
                        ImGui::TextDisabled("Automatically restored by RSSaves on load when their mod returns:");
                        if (keptSkillCount == 0 && keptProgressCount == 0 && keptWorldCount == 0) {
                            ImGui::TextDisabled("  No kept skills, unlocks, or world buildings are waiting.");
                        } else {
                            for (const auto& c : Vault.RSSavesSnapshot.Characters) {
                                if (c.Skills.empty() && c.ProgressTotal() == 0) continue;
                                std::string line = "  " + c.DisplayName + ": ";
                                if (!c.Skills.empty()) line += std::to_string(c.Skills.size()) + " kept skill(s)  ";
                                if (c.Progress.is_object()) {
                                    for (const auto& [k, v] : c.Progress.items())
                                        if (v.is_array() && !v.empty()) line += k + "=" + std::to_string(v.size()) + "  ";
                                }
                                ImGui::TextWrapped("%s", line.c_str());
                            }
                            for (const auto& w : Vault.RSSavesSnapshot.WorldBuildings) {
                                ImGui::Text("  World '%s': %zu kept building piece(s)", w.Slot.c_str(), w.PieceCount);
                            }
                        }
                    }
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
        HelpyImGuiTheme::EndPanel();

        ImGui::EndTable();
    }

    // Apply deferred immediate Vault actions cleanly outside loops
    if (!pendingMoveVaultId.empty() && pendingMoveBox >= 0 && pendingMoveSlot >= 0) {
        try {
            if (RVF::MoveVaultItemSlot(root, pendingMoveVaultId, pendingMoveBox, pendingMoveSlot)) {
                RefreshAll();
                Status = "Moved item to Box " + std::to_string(pendingMoveBox + 1)
                    + ", Slot #" + std::to_string(pendingMoveSlot + 1) + ".";
            }
        } catch (const std::exception& e) {
            Status = std::string("Move failed: ") + e.what();
        }
    }
    if (!pendingRecoveryToVaultId.empty()) {
        for (const auto& rec : Vault.RecoveryItems) {
            if (rec.VaultId == pendingRecoveryToVaultId) {
                try {
                    const auto placed = RVF::MoveRecoveryToVaultBox(root, rec, ActiveVaultBox, -1);
                    ActiveVaultBox = placed.Box;
                    RefreshAll();
                    Status = "Moved '" + ResolveDisplayName(rec) + "' from Recovery to Vault Box "
                        + std::to_string(placed.Box + 1) + " (Slot #" + std::to_string(placed.Slot + 1) + ").";
                } catch (const std::exception& e) {
                    Status = std::string("Could not move item to Vault: ") + e.what();
                }
                break;
            }
        }
    }

    // ==================== BOTTOM: ITEM DETAILS PANE + CONFIRM TRANSFER BAR ====================
    if (HelpyImGuiTheme::BeginPanel("##rv-details-footer", {0, 0}, true, 0, true)) {
        const std::size_t depCount = StagedDepositKeys.size();
        const std::size_t witCount = StagedWithdrawIds.size();
        const bool hasStaged = depCount > 0 || witCount > 0;

        ImGui::BeginDisabled(busy || !hasStaged);
        const std::string confirmLabel = hasStaged
            ? ("Confirm Transfer (" + std::to_string(depCount) + " -> Vault, " + std::to_string(witCount) + " -> " + leftCharName + ")")
            : "Confirm Transfer (drag or double-click placards to stage)";
        if (HelpyImGuiTheme::SoftButton(confirmLabel.c_str())) ConfirmTransfer();
        ImGui::SameLine();
        if (HelpyImGuiTheme::SoftButton("Clear Staged")) {
            StagedDepositKeys.clear();
            StagedWithdrawIds.clear();
        }
        ImGui::EndDisabled();

        if (Details.Valid && !Details.SelectedKey.empty()) {
            const bool isStagedNow = Details.FromVault
                ? StagedWithdrawIds.contains(Details.SelectedKey)
                : StagedDepositKeys.contains(Details.SelectedKey);
            bool canStage = !busy;
            if (Details.FromVault) {
                canStage = canStage && !leftReadOnly;
                if (canStage && livePlayer) {
                    const RVF::VaultEntry* match = nullptr;
                    for (const auto& e : Vault.Items) if (e.VaultId == Details.SelectedKey) { match = &e; break; }
                    canStage = match && IsLiveModLoadedForEntry(*match);
                }
            } else {
                canStage = canStage && Details.CanStageSelected;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!canStage);
            const std::string stageBtn = Details.FromVault
                ? (isStagedNow ? "Undo Withdraw" : ("Stage -> " + leftCharName))
                : (isStagedNow ? "Undo Deposit" : "Stage -> Vault");
            if (HelpyImGuiTheme::SoftButton(stageBtn.c_str())) {
                if (Details.FromVault) {
                    if (isStagedNow) StagedWithdrawIds.erase(Details.SelectedKey);
                    else StagedWithdrawIds.insert(Details.SelectedKey);
                } else {
                    if (isStagedNow) StagedDepositKeys.erase(Details.SelectedKey);
                    else StagedDepositKeys.insert(Details.SelectedKey);
                }
            }
            ImGui::EndDisabled();
        }

        ImGui::Separator();
        if (Details.Valid) {
            const int durPct = static_cast<int>(Details.Durability * 100.0 + 0.5);
            ImGui::Text("Item: %s   (\xC3\x97%d, %d%% durability)%s   [%s]",
                Details.DisplayName.c_str(), Details.Count, durPct,
                Details.ModName.empty() ? "" : ("   |   Mod: " + Details.ModName).c_str(),
                Details.Readiness.c_str());
            if (Details.VaultBox >= 0 && Details.VaultSlot >= 0) {
                ImGui::Text("Vault Location: Box %d, Slot #%d   |   Origin Character: %s%s   |   Source: %s%s",
                    Details.VaultBox + 1, Details.VaultSlot + 1,
                    Details.OriginCharacterName.c_str(),
                    Details.OriginCharacterGuid.empty() ? "" : (" (" + Details.OriginCharacterGuid.substr(0, 8) + "...)").c_str(),
                    Details.OriginSection.c_str(),
                    Details.OriginSlot.empty() ? "" : (" slot " + Details.OriginSlot).c_str());
            } else {
                ImGui::Text("Origin Character: %s%s   |   Source: %s%s",
                    Details.OriginCharacterName.c_str(),
                    Details.OriginCharacterGuid.empty() ? "" : (" (" + Details.OriginCharacterGuid.substr(0, 8) + "...)").c_str(),
                    Details.OriginSection.c_str(),
                    Details.OriginSlot.empty() ? "" : (" slot " + Details.OriginSlot).c_str());
            }
            ImGui::TextDisabled("PersistenceID: %s%s%s",
                Details.ItemData.c_str(),
                Details.ItemGuid.empty() ? "" : ("   |   GUID: " + Details.ItemGuid).c_str(),
                Details.DepositedUtc.empty() ? "" : ("   |   Deposited: " + Details.DepositedUtc).c_str());
        } else {
            ImGui::TextDisabled("Click any placard on either side to inspect its mod, origin character, Vault box/slot, durability, and ID.");
        }
    }
    HelpyImGuiTheme::EndPanel();

    // Right-click permanent delete confirmation modal (shared by Vault and Recovery placards)
    if (PendingDeleteOpen) {
        PendingDeleteOpen = false;
        ImGui::OpenPopup("Delete item permanently?##rv-confirm-delete");
    }
    if (HelpyImGuiTheme::BeginCenteredModal("Delete item permanently?##rv-confirm-delete", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const std::string delName = ResolveDisplayName(PendingDeleteEntry);
        const std::string delMod = ResolveModName(PendingDeleteEntry);
        ImGui::TextWrapped("Permanently delete '%s' (\xC3\x97%d) from %s?",
            delName.c_str(), PendingDeleteEntry.Count,
            PendingDeleteEntry.Storage == RVF::StorageKind::SharedVaultFile ? "your Vault" : "Recovery");
        if (!delMod.empty()) ImGui::TextDisabled("Mod: %s", delMod.c_str());
        ImGui::TextDisabled("PersistenceID: %s", PendingDeleteEntry.ItemData.c_str());
        ImGui::TextDisabled("This removes the stored record and cannot be undone.");
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, theme.error);
        ImGui::PushStyleColor(ImGuiCol_Text, theme.onAccent);
        if (HelpyImGuiTheme::SoftButton("Delete permanently")) {
            try {
                StagedWithdrawIds.erase(PendingDeleteEntry.VaultId);
                RVF::RetireUnifiedEntries(root, {PendingDeleteEntry});
                PendingDeleteEntry = {};
                RefreshAll();
                Status = "Deleted '" + delName + "' permanently.";
            } catch (const std::exception& e) {
                Status = std::string("Delete failed: ") + e.what();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
        if (HelpyImGuiTheme::SoftButton("Cancel")) {
            PendingDeleteEntry = {};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

inline void Render() {
    const auto& theme = HelpyImGuiTheme::Current;
    static constexpr std::array<const char*, 4> labels{
        "Vault & Recovery",
        "Worlds & Backups",
        "Character & Saves",
        "Live Players"
    };
    static constexpr std::array<const char*, 4> titles{
        "Vault & Recovery",
        "Worlds & Backups",
        "Character & Save Editor",
        "Live Players & Gear"
    };
    HelpyMenu::Categories("vault-sections", labels, ActiveSection);
    auto surface = theme.panel;
    surface.w = std::max(0.94f, surface.w);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, surface);
    ImGui::PushID(ActiveSection);
    const int sec = std::clamp(ActiveSection, 0, 3);
    const ImGuiWindowFlags panelFlags = (sec == 0 || sec == 1)
        ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : 0;
    if (HelpyImGuiTheme::BeginPanel("##vault-section-details", {0, 0}, true, panelFlags, true)) {
        ImGui::SeparatorText(titles[static_cast<std::size_t>(sec)]);
        switch (sec) {
        case 0: RenderVaultAndRecovery(); break;
        case 1:
            if (RenderWorldsBackups) RenderWorldsBackups();
            else ImGui::TextDisabled("Worlds & Backups is not available in this context.");
            break;
        case 2:
            if (RenderCharacterSaves) RenderCharacterSaves();
            else ImGui::TextDisabled("Character & Save Editor is not available in this context.");
            break;
        case 3:
            if (RenderLivePlayers) RenderLivePlayers();
            else ImGui::TextDisabled("Live Players is not available in this context.");
            break;
        }
    }
    PS::HelpyImGuiTheme::EndPanel();
    ImGui::PopID();
    ImGui::PopStyleColor();
}

} // namespace PS::RecoveryVaultPanel
