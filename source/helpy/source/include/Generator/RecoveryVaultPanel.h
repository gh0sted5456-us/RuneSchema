#pragma once
#include "Core/HelpyRestrictions.h"
// Native ImGui two-pane placard drag-and-drop Vault workspace inside Helpy (matching GE / Live Inventory placard style).
// Left panel: Active live player inventory OR any Steam/Epic, Xbox/Game Pass, or Portable Mirror character save.
// Right panel (identical placard grid, no empty placeholder boxes):
//   - "Vault" tab: PC-wide bank with expandable 60-slot paginated boxes (%LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves\recovery-vault.json).
//   - "Recovery" tab: RSSaves kept items, Save Bypass rescued gear, GE-style Hold toggle, kept skills/unlocks/buildings.
// Bottom pane: Item Details with origin character & mod provenance + Confirm Transfer bar.

#include "RecoveryVaultFile.h"
#include "CrossPlatformSaveConverter.h"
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
#include "Runtime/RuneSchemaPluginApi.h"
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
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
    std::string Description;
    std::string ModName;
    std::string AssetPath;    // For live items
    std::string IconPath;
    std::string Category;
    std::string GameTags;
    std::string ItemGuid;
    int Count = 1;
    double Durability = 1.0;
    Json RawLiveRow;          // Full row from InspectPlayerInventory (for DrawPlacard & VaultTakeItem)
    RVF::SaveItemRow RawSaveRow;
};

struct SelectedDetails {
    bool Valid = false;
    bool FromVault = false;
    bool IsSharedVault = false;
    std::string SelectedKey;  // LeftItem::Key or VaultEntry::VaultId
    int VaultBox = -1;
    int VaultSlot = -1;
    std::string DisplayName;
    std::string Description;
    std::string ModName;
    std::string Category;
    std::string GameTags;
    std::vector<std::string> CustomTags;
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
    bool SubmittingTrashTake = false;
    std::vector<LeftItem> PendingDeposits;
    std::vector<LeftItem> PendingTrashLeft;
    int DefaultDepositBox = 0;
    std::vector<std::pair<RVF::VaultEntry, std::string>> PendingWithdraws; // entry + resolved assetPath
    std::vector<RVF::VaultEntry> PendingTrashVault;
    std::size_t DepositCursor = 0;
    std::size_t TrashCursor = 0;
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
    std::size_t ConfirmedTrashed = 0;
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
inline bool AddItemsModalOpen = false;
inline char AddItemsSearch[257]{};
inline std::string AddItemsLastLiveQuery;
inline int AddItemsQuantity = 1;
inline int CtxQuantityInput = 1;
inline std::string InspectorQtyVaultId;
inline int InspectorQtyInput = 1;
inline uint64_t LiveInvReqId = 0;
inline uint64_t LiveInvGeneration = 0;
inline uint64_t KnownCatalogGeneration = 0;
inline uint64_t RequestSeq = 0x6200000000000000ull;
inline std::chrono::steady_clock::time_point LiveInvStarted{};
inline std::chrono::steady_clock::time_point NextVaultWatchCheck{};
inline fs::file_time_type LastVaultFileMtime{};
inline bool HasVaultFileMtime = false;

inline std::vector<LivePlayer> Players;
inline std::unordered_map<std::string, std::shared_ptr<const Json>> CatalogByPid;   // PersistenceID -> shared catalog row
inline std::unordered_map<std::string, std::shared_ptr<const Json>> CatalogByPath;  // Asset Path -> shared catalog row
inline std::map<std::string, RVF::CatalogRecord> PersistenceCatalog; // Persistent recovery-catalog.json fallback
inline std::vector<RVF::CatalogRecord> PendingCatalogUpdates;
inline ProcessExitFuture<std::vector<Json>> OfflineCatalogWork;
inline ProcessExitFuture<bool> CatalogFlushWork;
inline ProcessExitFuture<void> IconRetentionWork;
inline bool OfflineCatalogScanned = false;
inline uint64_t LastSyncedCatalogGen = 0;
inline std::size_t LastSyncedLazyRows = 0;
inline uint64_t VaultDataRevision = 1;
inline std::vector<RVF::SaveSource> SaveSources;
inline std::string SelectedLeftSourceId; // "live:<path>" or SaveSource::Id
inline std::vector<LeftItem> LeftItems;
inline RVF::UnifiedVault Vault;

struct CachedCard {
    std::string DisplayName;
    std::string Description;
    std::string ModName;
    std::string Category;
    std::string GameTags;
    std::string AssetPath;
    std::string IconPath;
    bool ReadyLive = false;
    std::string LowerHaystack;
    std::vector<std::string> LowerCustomTags;
    Json PlacardRow = Json::object();
};

struct VaultPresentationCache {
    uint64_t BuiltRevision = 0;
    std::set<std::string> AllVaultMods;
    std::map<std::string, int> AllVaultTagCounts;
    std::vector<CachedCard> SharedCards;
    std::vector<CachedCard> RecoveryCards;
    std::vector<CachedCard> LeftCards;
};
inline VaultPresentationCache ViewCache;

inline std::set<std::string> StagedDepositKeys;   // LeftItem::Key
inline std::set<std::string> StagedWithdrawIds;   // VaultEntry::VaultId
inline std::set<std::string> StagedTrashLeftKeys; // LeftItem::Key queued for Trash
inline std::set<std::string> StagedTrashVaultIds; // VaultEntry::VaultId queued for Trash
inline bool MultiSelectMode = false;
inline std::set<std::string> SelectedLeftKeys;
inline std::string LastClickedLeftKey;
inline std::set<std::string> SelectedVaultIds;
inline std::string LastClickedVaultId;
inline SelectedDetails Details;
inline LiveTransferState LiveTransfer;
inline bool PendingDeleteOpen = false;
inline RVF::VaultEntry PendingDeleteEntry;
inline std::string PendingKeptDeleteConfirm;
inline std::string Status = "Open or refresh to load your character and Vault.";
inline char LeftSearch[129]{};
inline char RightSearch[129]{};
inline std::string LeftCategoryFilter = "All";
inline std::string VaultCategoryFilter = "All";
inline std::string VaultSourceFilter = "All";
inline std::string VaultTagFilter = "All";
inline char NewTagInput[65]{};
inline char RenameBoxInput[65]{};
inline std::unordered_map<std::string, std::string> RetainedVaultIcons;
inline std::unordered_set<std::string> AttemptedVaultIcons;
inline std::vector<std::string> PendingVaultIconRetentions;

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

inline void UpdateVaultMtimeCache(const fs::path& root) {
    std::error_code ec;
    const auto vPath = RVF::VaultFilePath(root);
    if (fs::is_regular_file(vPath, ec) && !ec) {
        LastVaultFileMtime = fs::last_write_time(vPath, ec);
        HasVaultFileMtime = !ec;
    } else {
        HasVaultFileMtime = false;
    }
}

inline void ReloadSharedVaultOnly(const fs::path& root) {
    Vault.Shared = RVF::ReadSharedVault(root);
    if (Vault.Shared.BoxCount < 1) Vault.Shared.BoxCount = 1;
    ActiveVaultBox = std::clamp(ActiveVaultBox, 0, Vault.Shared.BoxCount - 1);
    Vault.Items.clear();
    Vault.Items.reserve(Vault.Shared.Items.size() + Vault.RecoveryItems.size());
    Vault.Items.insert(Vault.Items.end(), Vault.Shared.Items.begin(), Vault.Shared.Items.end());
    Vault.Items.insert(Vault.Items.end(), Vault.RecoveryItems.begin(), Vault.RecoveryItems.end());
    UpdateVaultMtimeCache(root);
    ++VaultDataRevision;
}

inline std::string RetainVaultIconIfLoaded(const fs::path& root, const std::string& iconPath) {
    if (root.empty() || iconPath.empty()) return {};
    if (const auto hit = RetainedVaultIcons.find(iconPath); hit != RetainedVaultIcons.end()) return hit->second;
    const auto existing = RVF::ResolveVaultIconPath(root, iconPath, {});
    if (!existing.empty()) {
        auto fname = RSSavesWorldStore::WideToUtf8(existing.filename().wstring());
        RetainedVaultIcons[iconPath] = fname;
        return fname;
    }
    int w = 0, h = 0;
    std::vector<unsigned char> px;
    if (!ItemIconCache::ExportPixels(iconPath, w, h, px)) return {};
    try {
        const auto saved = RVF::RetainVaultIcon(root, iconPath, w, h, px);
        if (!saved.empty()) {
            if (RetainedVaultIcons.size() > 8192) RetainedVaultIcons.clear();
            RetainedVaultIcons[iconPath] = saved;
        }
        return saved;
    } catch (...) {
        return {};
    }
}

inline void QueueBackgroundIconRetention(const std::string& iconPath) {
    if (iconPath.empty() || AttemptedVaultIcons.contains(iconPath)) return;
    if (AttemptedVaultIcons.size() > 16384) AttemptedVaultIcons.clear();
    AttemptedVaultIcons.insert(iconPath);
    if (PendingVaultIconRetentions.size() < 512) PendingVaultIconRetentions.push_back(iconPath);
}

inline void IndexCatalogRow(const Json& row) {
    if (!row.is_object()) return;
    const auto pid = ItemPresentation::Text(row, "PersistenceID");
    const auto path = ItemPresentation::Text(row, "Path");
    if (pid.empty() && path.empty()) return;
    auto sharedRow = std::make_shared<const Json>(row);
    bool changed = false;
    if (!pid.empty()) {
        if (CatalogByPid.size() >= 24576 && !CatalogByPid.contains(pid)) CatalogByPid.clear();
        const bool newPid = !CatalogByPid.contains(pid);
        CatalogByPid[pid] = sharedRow;
        if (newPid) changed = true;
        const auto name = ItemPresentation::Name(row);
        const auto desc = ItemPresentation::Description(row);
        const auto modName = RVF::ExtractModNameFromRow(row, path);
        const auto icon = ItemGridPicker::IconForRow(row);
        const auto category = ItemCategory::Resolve(row);
        const auto gameTags = ItemPresentation::Text(row, "Tags");
        const auto it = PersistenceCatalog.find(pid);
        const bool needsRecord = (it == PersistenceCatalog.end())
            || (!name.empty() && name != pid && it->second.Name != name)
            || (!desc.empty() && it->second.Description != desc)
            || (!modName.empty() && it->second.ModName != modName)
            || (!path.empty() && it->second.AssetPath != path)
            || (!icon.empty() && it->second.IconPath != icon)
            || (!category.empty() && it->second.Category != category)
            || (!gameTags.empty() && it->second.GameTags != gameTags);
        if (needsRecord) {
            RVF::CatalogRecord rec;
            rec.PersistenceId = pid;
            rec.Name = (name == pid) ? std::string{} : name;
            rec.Description = desc;
            rec.ModName = modName;
            rec.AssetPath = path;
            rec.IconPath = icon;
            rec.Category = category;
            rec.GameTags = gameTags;
            PersistenceCatalog[pid] = rec;
            changed = true;
            if (PendingCatalogUpdates.size() < 4096) {
                PendingCatalogUpdates.push_back(std::move(rec));
            }
        }
    }
    if (!path.empty()) {
        if (CatalogByPath.size() >= 24576 && !CatalogByPath.contains(path)) CatalogByPath.clear();
        if (!CatalogByPath.contains(path)) changed = true;
        CatalogByPath[path] = std::move(sharedRow);
    }
    if (changed) ++VaultDataRevision;
}

inline void FlushPersistenceCatalog(const fs::path& root) {
    if (PendingCatalogUpdates.empty() || root.empty()) return;
    if (CatalogFlushWork.valid() && CatalogFlushWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return; // Coalesce until in-flight flush completes
    if (CatalogFlushWork.valid()) try { (void)CatalogFlushWork.get(); } catch (...) {}
    auto batch = std::move(PendingCatalogUpdates);
    PendingCatalogUpdates.clear();
    CatalogFlushWork = std::async(std::launch::async, [root, batch = std::move(batch)]() -> bool {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        try {
            std::map<std::string, RVF::CatalogRecord> merged;
            const auto changed = RVF::MergePersistenceCatalog(root, batch, &merged);
            if (changed > 0) {
                return RVF::EnrichVaultLedgerFromCatalog(root, merged) > 0;
            }
        } catch (...) {}
        return false;
    });
}

inline void PollAsyncVaultWorkers(const fs::path& root) {
    if (CatalogFlushWork.valid() && CatalogFlushWork.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        bool vaultTouched = false;
        try { vaultTouched = CatalogFlushWork.get(); } catch (...) {}
        if (vaultTouched) UpdateVaultMtimeCache(root);
        if (!PendingCatalogUpdates.empty()) FlushPersistenceCatalog(root);
    }
    if (IconRetentionWork.valid() && IconRetentionWork.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try { IconRetentionWork.get(); } catch (...) {}
    }
    if (!PendingVaultIconRetentions.empty() && !IconRetentionWork.valid() && !root.empty()) {
        auto icons = std::move(PendingVaultIconRetentions);
        PendingVaultIconRetentions.clear();
        std::vector<fs::path> cacheDirs;
        try {
            const auto primary = HelpySourceCache::Directory(false);
            if (!primary.empty()) cacheDirs.push_back(primary);
        } catch (...) {}
        for (const char* plat : {"steam", "gamepass"}) {
            try { cacheDirs.push_back(RuneSchemaData::PlatformDirectory(plat) / "cache" / "item-icons"); } catch (...) {}
        }
        IconRetentionWork = std::async(std::launch::async, [root, icons = std::move(icons), cacheDirs = std::move(cacheDirs)]() {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            for (const auto& iconPath : icons) {
                try {
                    if (!RVF::ResolveVaultIconPath(root, iconPath, {}).empty()) continue;
                    int w = 0, h = 0;
                    std::vector<unsigned char> px;
                    bool decoded = false;
                    const auto direct = ItemIconCache::detail::DiskFile(iconPath);
                    std::error_code ec;
                    if (!direct.empty() && fs::is_regular_file(direct, ec) && !ec) {
                        HelpyIconPack::Safe(direct);
                        decoded = ItemIconCache::detail::ReadThumbnail(direct, w, h, px);
                    }
                    for (const auto& cd : cacheDirs) {
                        if (decoded) break;
                        const auto pres = HelpyPresentationCache::IconFile(cd, iconPath);
                        if (!pres.empty()) decoded = ItemIconCache::detail::ReadThumbnail(pres, w, h, px);
                    }
                    if (!decoded && !cacheDirs.empty()) {
                        std::vector<fs::path> fb(cacheDirs.begin() + 1, cacheDirs.end());
                        const auto sc = ItemIconCache::detail::FallbackSidecarIconFile(cacheDirs.front(), fb, iconPath);
                        if (!sc.empty()) {
                            HelpyIconPack::Safe(sc);
                            decoded = ItemIconCache::detail::ReadThumbnail(sc, w, h, px);
                        }
                    }
                    if (decoded) (void)RVF::RetainVaultIcon(root, iconPath, w, h, px);
                } catch (...) {}
            }
        });
    }
}

inline void SyncCatalogIndex() {
    const auto gen = SpawnToolRequests::CurrentGeneration();
    const auto& cat0 = LazyCatalog::For(0);
    if (SpawnToolRequests::IsAvailable() && !cat0.Started && !cat0.Pending) {
        LazyCatalog::FirstOpen(gen);
    }
    const std::size_t lazyCount = cat0.Rows.size();
    if (gen == LastSyncedCatalogGen && lazyCount == LastSyncedLazyRows) {
        if (!PendingCatalogUpdates.empty()) FlushPersistenceCatalog(PS::RSSavesVaultSettings::RSSavesRoot());
        return;
    }
    LastSyncedCatalogGen = gen;
    LastSyncedLazyRows = lazyCount;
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
            if (item.Description.empty()) item.Description = ItemPresentation::Description(*cat);
            if (item.AssetPath.empty()) item.AssetPath = ItemPresentation::Text(*cat, "Path");
            if (item.IconPath.empty()) item.IconPath = ItemGridPicker::IconForRow(*cat);
            if (item.ModName.empty()) item.ModName = RVF::ExtractModNameFromRow(*cat, item.AssetPath);
            if (item.Category.empty()) item.Category = ItemCategory::Resolve(*cat);
            if (item.GameTags.empty()) item.GameTags = ItemPresentation::Text(*cat, "Tags");
        } else if (const auto* saved = LookupSavedRecord(item.ItemData)) {
            if (!saved->Name.empty() && (item.DisplayName.empty() || item.DisplayName == item.ItemData))
                item.DisplayName = saved->Name;
            if (item.Description.empty()) item.Description = saved->Description;
            if (item.AssetPath.empty()) item.AssetPath = saved->AssetPath;
            if (item.IconPath.empty()) item.IconPath = saved->IconPath;
            if (item.ModName.empty()) item.ModName = saved->ModName;
            if (item.Category.empty()) item.Category = saved->Category;
            if (item.GameTags.empty()) item.GameTags = saved->GameTags;
        }
        if (item.DisplayName.empty()) item.DisplayName = item.ItemData;
        if (item.Category.empty()) {
            item.Category = ItemCategory::Classify(item.AssetPath, item.DisplayName, {}, item.GameTags, {});
            if (item.Category.empty()) item.Category = "Misc";
        }
    }
    ++VaultDataRevision;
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
        for (auto& row : rows) {
            const auto pid = ItemPresentation::Text(row, "PersistenceID");
            const auto path = ItemPresentation::Text(row, "Path");
            if (!pid.empty() && !CatalogByPid.contains(pid)) {
                IndexCatalogRow(row);
            } else if (!path.empty() && !CatalogByPath.contains(path)) {
                if (CatalogByPath.size() >= 24576) CatalogByPath.clear();
                CatalogByPath[path] = std::make_shared<const Json>(std::move(row));
            }
        }
        FlushPersistenceCatalog(PS::RSSavesVaultSettings::RSSavesRoot());
        EnrichLeftItemsFromCatalog();
    } catch (...) {}
}

inline const Json* LookupCatalogRow(const std::string& pid, const std::string& assetPath) {
    if (!pid.empty()) {
        if (const auto it = CatalogByPid.find(pid); it != CatalogByPid.end() && it->second) return it->second.get();
    }
    if (!assetPath.empty()) {
        if (const auto it = CatalogByPath.find(assetPath); it != CatalogByPath.end() && it->second) return it->second.get();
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

inline std::string ResolveDescription(const RVF::VaultEntry& entry) {
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto d = ItemPresentation::Description(*row);
        if (!d.empty()) return d;
    }
    if (!entry.Description.empty()) return entry.Description;
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->Description.empty()) return saved->Description;
    }
    return {};
}

inline std::string ResolveGameTags(const RVF::VaultEntry& entry) {
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto t = ItemPresentation::Text(*row, "Tags");
        if (!t.empty()) return t;
    }
    if (!entry.GameTags.empty()) return entry.GameTags;
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->GameTags.empty()) return saved->GameTags;
    }
    return {};
}

inline std::string ResolveCategory(const RVF::VaultEntry& entry) {
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto c = ItemCategory::Resolve(*row);
        if (!c.empty()) return c;
    }
    if (!entry.Category.empty() && entry.Category != "All") return entry.Category;
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->Category.empty() && saved->Category != "All") return saved->Category;
    }
    const auto inferred = ItemCategory::Classify(ResolveAssetPath(entry), ResolveDisplayName(entry), {}, ResolveGameTags(entry), {});
    return inferred.empty() ? std::string("Misc") : inferred;
}

inline std::string ResolveIconPath(const RVF::VaultEntry& entry) {
    if (!entry.IconPath.empty()) return entry.IconPath;
    if (const auto* row = LookupCatalogRow(entry.ItemData, entry.AssetPath)) {
        const auto ic = ItemGridPicker::IconForRow(*row);
        if (!ic.empty()) return ic;
    }
    if (const auto* saved = LookupSavedRecord(entry.ItemData)) {
        if (!saved->IconPath.empty()) return saved->IconPath;
    }
    return {};
}

inline bool HasActiveVaultFilters(const std::string& qRight) {
    return !qRight.empty() || VaultCategoryFilter != "All" || VaultSourceFilter != "All" || VaultTagFilter != "All";
}

inline Json BuildPlacardRow(const std::string& pid, const std::string& assetPath,
    const std::string& displayName, const std::string& iconPath, int count, const Json* liveRow = nullptr,
    const std::string& description = {}, const std::string& category = {},
    const std::string& gameTags = {}) {
    Json row;
    if (liveRow && liveRow->is_object() && !liveRow->empty()) {
        row = *liveRow;
    } else if (const auto* cat = LookupCatalogRow(pid, assetPath)) {
        row = *cat;
    } else {
        row = Json::object();
        if (const auto* saved = LookupSavedRecord(pid)) {
            if (!saved->Name.empty()) row["Name"] = saved->Name;
            if (!saved->Description.empty()) row["Description"] = saved->Description;
            if (!saved->AssetPath.empty()) row["Path"] = saved->AssetPath;
            if (!saved->IconPath.empty()) row["Icon"] = saved->IconPath;
            if (!saved->ModName.empty()) {
                row["SourceName"] = saved->ModName;
                if (saved->ModName != "Dragonwilds") row["SourceKind"] = "modded";
            }
            if (!saved->Category.empty()) row["Category"] = saved->Category;
            if (!saved->GameTags.empty()) row["Tags"] = saved->GameTags;
        }
    }
    if (!pid.empty() && (!row.contains("PersistenceID") || row["PersistenceID"].get<std::string>().empty()))
        row["PersistenceID"] = pid;
    if (!assetPath.empty() && (!row.contains("Path") || row["Path"].get<std::string>().empty()))
        row["Path"] = assetPath;
    if (!displayName.empty() && (!row.contains("Name") || row["Name"].get<std::string>().empty()))
        row["Name"] = displayName;
    if (!description.empty() && (!row.contains("Description") || row["Description"].get<std::string>().empty()))
        row["Description"] = description;
    if (!iconPath.empty() && (!row.contains("Icon") || row["Icon"].get<std::string>().empty()))
        row["Icon"] = iconPath;
    if (!category.empty() && (!row.contains("Category") || row["Category"].get<std::string>().empty()))
        row["Category"] = category;
    if (!gameTags.empty() && (!row.contains("Tags") || row["Tags"].get<std::string>().empty()))
        row["Tags"] = gameTags;
    row["Count"] = std::clamp(count, 1, 10000);
    return row;
}

inline void QueuePlacardIcon(const std::string& icon) {
    if (!icon.empty() && !ItemIconCache::Get(icon) && !ItemIconCache::Failed(icon)) {
        ItemIconCache::Queue(icon, false);
    }
}

inline CachedCard BuildVaultCachedCard(const RVF::VaultEntry& entry) {
    CachedCard c;
    c.DisplayName = ResolveDisplayName(entry);
    c.Description = ResolveDescription(entry);
    c.ModName = ResolveModName(entry);
    c.Category = ResolveCategory(entry);
    c.GameTags = ResolveGameTags(entry);
    c.AssetPath = ResolveAssetPath(entry);
    c.IconPath = ResolveIconPath(entry);
    c.ReadyLive = IsLiveModLoadedForEntry(entry);
    c.PlacardRow = BuildPlacardRow(entry.ItemData, c.AssetPath, c.DisplayName, c.IconPath, entry.Count,
        nullptr, c.Description, c.Category, c.GameTags);
    const auto resolvedIcon = ItemGridPicker::IconForRow(c.PlacardRow);
    if (!resolvedIcon.empty()) c.IconPath = resolvedIcon;
    QueueBackgroundIconRetention(c.IconPath);

    std::string hay;
    hay.reserve(c.DisplayName.size() + c.Description.size() + c.ModName.size() + c.Category.size()
        + c.GameTags.size() + entry.ItemData.size() + entry.OriginCharacterName.size() + entry.OriginSection.size() + 32);
    hay = c.DisplayName + " " + c.Description + " " + c.ModName + " " + c.Category + " " + c.GameTags
        + " " + entry.ItemData + " " + entry.OriginCharacterName + " " + entry.OriginSection;
    c.LowerCustomTags.reserve(entry.CustomTags.size());
    for (const auto& t : entry.CustomTags) {
        hay.push_back(' ');
        hay.append(t);
        c.LowerCustomTags.push_back(LowerAscii(t));
    }
    c.LowerHaystack = LowerAscii(std::move(hay));
    return c;
}

inline void EnsureVaultViewCache() {
    if (ViewCache.BuiltRevision == VaultDataRevision
        && ViewCache.SharedCards.size() == Vault.Shared.Items.size()
        && ViewCache.RecoveryCards.size() == Vault.RecoveryItems.size()
        && ViewCache.LeftCards.size() == LeftItems.size()) {
        return;
    }
    ViewCache.BuiltRevision = VaultDataRevision;
    ViewCache.AllVaultMods.clear();
    ViewCache.AllVaultTagCounts.clear();
    ViewCache.SharedCards.clear();
    ViewCache.SharedCards.reserve(Vault.Shared.Items.size());
    for (const auto& entry : Vault.Shared.Items) {
        auto card = BuildVaultCachedCard(entry);
        if (!card.ModName.empty() && card.ModName != "Dragonwilds") ViewCache.AllVaultMods.insert(card.ModName);
        for (const auto& t : entry.CustomTags) ++ViewCache.AllVaultTagCounts[t];
        ViewCache.SharedCards.push_back(std::move(card));
    }
    ViewCache.RecoveryCards.clear();
    ViewCache.RecoveryCards.reserve(Vault.RecoveryItems.size());
    for (const auto& entry : Vault.RecoveryItems) {
        auto card = BuildVaultCachedCard(entry);
        if (!card.ModName.empty() && card.ModName != "Dragonwilds") ViewCache.AllVaultMods.insert(card.ModName);
        for (const auto& t : entry.CustomTags) ++ViewCache.AllVaultTagCounts[t];
        ViewCache.RecoveryCards.push_back(std::move(card));
    }
    ViewCache.LeftCards.clear();
    ViewCache.LeftCards.reserve(LeftItems.size());
    for (const auto& item : LeftItems) {
        CachedCard c;
        c.DisplayName = item.DisplayName;
        c.Description = item.Description;
        c.ModName = item.ModName;
        c.Category = item.Category;
        c.GameTags = item.GameTags;
        c.AssetPath = item.AssetPath;
        c.IconPath = item.IconPath;
        c.PlacardRow = BuildPlacardRow(item.ItemData, item.AssetPath, item.DisplayName, item.IconPath,
            item.Count, item.Live ? &item.RawLiveRow : nullptr, item.Description, item.Category, item.GameTags);
        const auto resolvedIcon = ItemGridPicker::IconForRow(c.PlacardRow);
        if (!resolvedIcon.empty()) c.IconPath = resolvedIcon;
        c.LowerHaystack = LowerAscii(item.DisplayName + " " + item.Description + " " + item.ModName + " "
            + item.Category + " " + item.GameTags + " " + item.ItemData + " " + item.Section + " " + item.Group);
        ViewCache.LeftCards.push_back(std::move(c));
    }
}

inline bool MatchesCachedVaultFilters(const CachedCard& card, const std::string& qRight, const std::string& wantedTagLow) {
    if (VaultCategoryFilter != "All" && card.Category != VaultCategoryFilter) return false;
    if (VaultSourceFilter == "Base Game") {
        if (!card.ModName.empty() && card.ModName != "Dragonwilds") return false;
    } else if (VaultSourceFilter == "All Modded") {
        if (card.ModName.empty() || card.ModName == "Dragonwilds") return false;
    } else if (VaultSourceFilter != "All") {
        if (card.ModName != VaultSourceFilter) return false;
    }
    if (!wantedTagLow.empty()) {
        if (std::find(card.LowerCustomTags.begin(), card.LowerCustomTags.end(), wantedTagLow) == card.LowerCustomTags.end())
            return false;
    }
    if (!qRight.empty() && card.LowerHaystack.find(qRight) == std::string::npos) return false;
    return true;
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

enum class Transfer { Deposit, Withdraw, Trash };

inline ImVec4 TransferColor(Transfer move) {
    const auto& theme = HelpyImGuiTheme::Current;
    if (move == Transfer::Trash) return theme.error;
    return move == Transfer::Deposit ? theme.info : theme.success;
}

inline void TransferBorder(ImDrawList* draw, ImVec2 a, ImVec2 b, Transfer move) {
    const auto& theme = HelpyImGuiTheme::Current;
    const float inset = theme.X(1.0f);
    draw->AddRect({a.x+inset,a.y+inset}, {b.x-inset,b.y-inset}, ImGui::GetColorU32(TransferColor(move)),
                  theme.X(theme.childRounding), 0, theme.X(2));
}

// Use the same cached art and identifiers as the grids. A hover is never a staged action.
inline void TransferPreview(Transfer move, bool busy, const std::set<std::string>& hovering,
                            bool fromCharacter, const std::string& destination) {
    const bool trash = move == Transfer::Trash;
    auto& left = trash ? StagedTrashLeftKeys : StagedDepositKeys;
    auto& right = trash ? StagedTrashVaultIds : StagedWithdrawIds;
    const bool showLeft = move != Transfer::Withdraw;
    const bool showRight = move != Transfer::Deposit;
    if (hovering.empty() && (!showLeft || left.empty()) && (!showRight || right.empty())) return;
    const auto& theme = HelpyImGuiTheme::Current;
    const auto color = TransferColor(move);
    const float height = theme.Y(48);
    const float width = std::min(theme.X(182), std::max(theme.X(124), ImGui::GetContentRegionAvail().x));
    ImGui::PushID(static_cast<int>(move));
    if (ImGui::BeginChild("##rv-transfer", {0, height + ImGui::GetStyle().ScrollbarSize + theme.Y(3)},
                          false, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        bool first = true;
        auto chip = [&](bool character, const std::string& id, const CachedCard& card, int count) {
            auto& staged = character ? left : right;
            const bool preview = character == fromCharacter && hovering.contains(id);
            if (!preview && !staged.contains(id)) return;
            if (!first) ImGui::SameLine();
            first = false;
            ImGui::PushID(character ? 1 : 0);
            ImGui::PushID(id.c_str());
            const auto a = ImGui::GetCursorScreenPos();
            const ImVec2 b(a.x+width,a.y+height);
            const bool clicked = ImGui::InvisibleButton("##undo", {width,height});
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::Navigation["Pending"+id]={a.x,a.y,b.x,b.y};
#endif
            if (ImGui::IsItemVisible()) {
                auto* draw = ImGui::GetWindowDrawList();
                const bool hot = ImGui::IsItemHovered();
                draw->AddRectFilled(a,b,ImGui::GetColorU32(ImVec4(color.x,color.y,color.z,hot ? .22f : .10f)),theme.X(theme.childRounding));
                QueuePlacardIcon(card.IconPath);
                const float side = std::min(height-theme.Y(6),width*.32f);
                const ImVec2 artMin(a.x+theme.X(4),a.y+(height-side)*.5f);
                const ImVec2 artMax(artMin.x+side,artMin.y+side);
                if (card.IconPath.empty() || !ItemIconCache::Draw(card.IconPath,artMin,artMax,true))
                    ItemGridPicker::DrawPlaceholder(artMin,artMax,theme);
                const float x = a.x+side+theme.X(9);
                const std::string action = preview ? (trash ? "Drop to trash" : "Drop here") : destination;
                const std::string name = std::to_string(count) + "x " + card.DisplayName;
                const float y = a.y+(height-ImGui::GetTextLineHeight()*2)*.5f;
                draw->PushClipRect({x,a.y},{b.x-theme.X(5),b.y},true);
                draw->AddText({x,y},ImGui::GetColorU32(color),action.c_str());
                draw->AddText({x,y+ImGui::GetTextLineHeight()},ImGui::GetColorU32(theme.text),name.c_str());
                draw->PopClipRect();
                TransferBorder(draw,a,b,move);
                if (hot && !preview) {
                    ImGui::SetTooltip("%s\n%s%s",name.c_str(),destination.c_str(),busy ? "" : "   ·   Click to undo");
                }
            }
            if (clicked && !busy && !preview) staged.erase(id);
            ImGui::PopID();
            ImGui::PopID();
        };
        if (showLeft) {
            for (std::size_t i=0;i<LeftItems.size();++i)
                chip(true,LeftItems[i].Key,ViewCache.LeftCards[i],LeftItems[i].Count);
        }
        if (showRight) {
            const auto entries = [&](const auto& items, const auto& cards) {
                for (std::size_t i=0;i<items.size();++i)
                    chip(false,items[i].VaultId,cards[i],items[i].Count);
            };
            entries(Vault.Shared.Items,ViewCache.SharedCards);
            entries(Vault.RecoveryItems,ViewCache.RecoveryCards);
        }
    }
    ImGui::EndChild();
    ImGui::PopID();
}

enum class VaultState { Any, Pending, Available, Unverified, Trash };
inline VaultState StateFilter = VaultState::Any;
inline bool LeftPendingOnly = false;

inline bool MatchesState(const CachedCard& card, const std::string& id) {
    switch (StateFilter) {
        case VaultState::Pending: return StagedWithdrawIds.contains(id) || StagedTrashVaultIds.contains(id);
        case VaultState::Available: return card.ReadyLive;
        case VaultState::Unverified: return !card.ReadyLive;
        case VaultState::Trash: return StagedTrashVaultIds.contains(id);
        default: return true;
    }
}

inline void VaultFilters() {
    const auto& theme = HelpyImGuiTheme::Current;
    const bool filtered = HasActiveVaultFilters(RightSearch) || StateFilter != VaultState::Any;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float clearW = filtered ? ImGui::CalcTextSize("Clear").x + ImGui::GetStyle().FramePadding.x*2 + gap : 0.f;
    ImGui::SetNextItemWidth(std::max(theme.X(60), ImGui::GetContentRegionAvail().x-clearW));
    HelpyTextInput::InputTextWithHint("##rv-right-filter","Search items, tags or character...",RightSearch,sizeof(RightSearch));
    if (filtered) {
        ImGui::SameLine();
        if (HelpyImGuiTheme::SoftButton("Clear##rv-clear-filters")) {
            RightSearch[0] = '\0';
            VaultCategoryFilter = VaultSourceFilter = VaultTagFilter = "All";
            StateFilter = VaultState::Any;
        }
    }
    const bool wrap = ImGui::GetContentRegionAvail().x < theme.X(420);
    const int cols = wrap ? 2 : 4;
    const float comboW = std::max(1.f,(ImGui::GetContentRegionAvail().x-gap*(cols-1))/cols);
    ImGui::SetNextItemWidth(comboW);
    constexpr const char* labels[]{"All states","Pending","In catalog","Unverified","Trash"};
    if (ImGui::BeginCombo("##rv-state",labels[static_cast<int>(StateFilter)])) {
        for (int i=0;i<5;++i)
            if (ImGui::Selectable(labels[i],i==static_cast<int>(StateFilter))) StateFilter=static_cast<VaultState>(i);
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Unverified items have no matching catalog path yet. The catalog may still be loading.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboW);
    const std::string catPreview = VaultCategoryFilter == "All" ? "Category" : VaultCategoryFilter;
    if (ImGui::BeginCombo("##rv-vcat", catPreview.c_str())) {
        for (const char* cat : ItemCategory::Categories) {
            if (ImGui::Selectable(cat, VaultCategoryFilter == cat)) VaultCategoryFilter = cat;
        }
        ImGui::EndCombo();
    }

    if (!wrap) ImGui::SameLine();
    ImGui::SetNextItemWidth(comboW);
    const std::string srcPreview = VaultSourceFilter == "All" ? "Source" : VaultSourceFilter;
    if (ImGui::BeginCombo("##rv-vsrc", srcPreview.c_str())) {
        if (ImGui::Selectable("All", VaultSourceFilter == "All")) VaultSourceFilter = "All";
        if (ImGui::Selectable("Base Game", VaultSourceFilter == "Base Game")) VaultSourceFilter = "Base Game";
        if (ImGui::Selectable("All Modded", VaultSourceFilter == "All Modded")) VaultSourceFilter = "All Modded";
        if (!ViewCache.AllVaultMods.empty()) {
            ImGui::Separator();
            for (const auto& m : ViewCache.AllVaultMods) {
                if (ImGui::Selectable(m.c_str(), VaultSourceFilter == m)) VaultSourceFilter = m;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboW);
    const std::string tagPreview = VaultTagFilter == "All" ? "Tags" : ("#" + VaultTagFilter);
    if (ImGui::BeginCombo("##rv-vtag", tagPreview.c_str())) {
        if (ImGui::Selectable("All Tags", VaultTagFilter == "All")) VaultTagFilter = "All";
        if (!ViewCache.AllVaultTagCounts.empty()) {
            ImGui::Separator();
            for (const auto& [t, cnt] : ViewCache.AllVaultTagCounts) {
                const std::string lbl = "#" + t + " (" + std::to_string(cnt) + ")##vtag-" + t;
                if (ImGui::Selectable(lbl.c_str(), VaultTagFilter == t)) VaultTagFilter = t;
            }
        } else {
            ImGui::TextDisabled("No custom tags yet — select an item below to add tags");
        }
        ImGui::EndCombo();
    }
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
            item.Description = ItemPresentation::Description(row);
            item.ModName = RVF::ExtractModNameFromRow(row, item.AssetPath);
            item.IconPath = ItemGridPicker::IconForRow(row);
            item.Category = ItemCategory::Resolve(row);
            item.GameTags = ItemPresentation::Text(row, "Tags");
            if (const auto* cat = LookupCatalogRow(item.ItemData, item.AssetPath)) {
                if (item.Description.empty()) item.Description = ItemPresentation::Description(*cat);
                if (item.GameTags.empty()) item.GameTags = ItemPresentation::Text(*cat, "Tags");
                if (item.Category.empty() || item.Category == "Misc") item.Category = ItemCategory::Resolve(*cat);
            }
            item.Count = std::clamp(row.value("Count", 1), 1, 10000);
            item.Durability = 1.0;
            try { item.ItemGuid = HelpyItemDestroy::InstanceText(row.value("Instance", Json())); } catch (...) {}
            item.RawLiveRow = row;
            LeftItems.push_back(std::move(item));
        }
    };
    addRows("Items", false);
    if (!LivePersonalTab) addRows("Loadout", true);
    ++VaultDataRevision;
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
                item.Description = ItemPresentation::Description(*cat);
                item.AssetPath = ItemPresentation::Text(*cat, "Path");
                item.IconPath = ItemGridPicker::IconForRow(*cat);
                item.ModName = RVF::ExtractModNameFromRow(*cat, item.AssetPath);
                item.Category = ItemCategory::Resolve(*cat);
                item.GameTags = ItemPresentation::Text(*cat, "Tags");
            } else if (const auto* saved = LookupSavedRecord(row.ItemData)) {
                item.DisplayName = saved->Name;
                item.Description = saved->Description;
                item.AssetPath = saved->AssetPath;
                item.IconPath = saved->IconPath;
                item.ModName = saved->ModName;
                item.Category = saved->Category;
                item.GameTags = saved->GameTags;
            }
            if (item.DisplayName.empty()) item.DisplayName = row.ItemData;
            if (item.Category.empty()) {
                item.Category = ItemCategory::Classify(item.AssetPath, item.DisplayName, {}, item.GameTags, {});
                if (item.Category.empty()) item.Category = "Misc";
            }
            item.ItemGuid = row.ItemGuid;
            item.Count = row.Count;
            item.Durability = row.Durability;
            item.RawSaveRow = row;
            LeftItems.push_back(std::move(item));
        }
        ++VaultDataRevision;
    } catch (const std::exception& e) {
        Status = std::string("Could not read save file: ") + e.what();
    }
}

inline void StartLiveInventoryRead() {
    LeftItems.clear();
    ++VaultDataRevision;
    LiveInvSnapshot = Json::object();
    LiveInvOffset = 0;
    LiveInvReqId = 0;
    LiveInvGeneration = SpawnToolRequests::CurrentGeneration();
    NeedLiveInventoryRead = true;
    Status = "Reading active character's live inventory...";
}

inline void RefreshAll() {
    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
    ItemIconCache::VaultIconsDirectory = RVF::VaultIconsDir(root);
    GameStopped = HelpyGameProcess::GameStopped();
    HoldInVault = PS::RSSavesVaultSettings::HoldItemsInVault(root);
    PersistenceCatalog = RVF::LoadPersistenceCatalog(root);
    StagedDepositKeys.clear();
    StagedWithdrawIds.clear();
    StagedTrashLeftKeys.clear();
    StagedTrashVaultIds.clear();
    SelectedLeftKeys.clear();
    SelectedVaultIds.clear();
    LastClickedLeftKey.clear();
    LastClickedVaultId.clear();
    Details = {};

    try {
        Vault = RVF::LoadUnifiedVault(root);
        SaveSources = RVF::DiscoverSaveSources(root);
        UpdateVaultMtimeCache(root);
        ++VaultDataRevision;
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
                Status = "Live inventory ready (" + std::to_string(LeftItems.size()) + " item(s)).";
            }
        } else {
            Status = receipt.value("Status", std::string("Could not read live inventory."));
        }
    } else if (std::chrono::steady_clock::now() - LiveInvStarted > std::chrono::seconds(15)) {
        LiveInvReqId = 0;
        Status = "Timed out reading live inventory. Click Refresh.";
    }
}

inline std::string PackDragIds(const std::vector<std::string>& ids) {
    std::string out;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (ids[i].empty()) continue;
        if (!out.empty()) out.push_back('\n');
        out += ids[i];
    }
    return out;
}

inline std::vector<std::string> UnpackDragIds(const ImGuiPayload* payload) {
    std::vector<std::string> out;
    if (!payload || !payload->Data || payload->DataSize <= 1) return out;
    const auto* raw = static_cast<const char*>(payload->Data);
    if (raw[payload->DataSize - 1] != '\0') return out;
    std::string_view sv(raw, static_cast<std::size_t>(payload->DataSize - 1));
    std::size_t pos = 0;
    while (pos <= sv.size()) {
        const std::size_t nl = sv.find('\n', pos);
        const auto token = nl == std::string_view::npos ? sv.substr(pos) : sv.substr(pos, nl - pos);
        if (!token.empty()) out.emplace_back(token);
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return out;
}

inline void ClearStagedAndSelections() {
    StagedDepositKeys.clear();
    StagedWithdrawIds.clear();
    StagedTrashLeftKeys.clear();
    StagedTrashVaultIds.clear();
    SelectedLeftKeys.clear();
    SelectedVaultIds.clear();
    LastClickedLeftKey.clear();
    LastClickedVaultId.clear();
}

inline void EnrichImportedEntry(const fs::path& root, RVF::VaultEntry& e) {
    if (const auto* cat = LookupCatalogRow(e.ItemData, {})) {
        e.DisplayName = ItemPresentation::Name(*cat);
        e.Description = ItemPresentation::Description(*cat);
        e.AssetPath = ItemPresentation::Text(*cat, "Path");
        e.IconPath = ItemGridPicker::IconForRow(*cat);
        e.ModName = RVF::ExtractModNameFromRow(*cat, e.AssetPath);
        e.Category = ItemCategory::Resolve(*cat);
        e.GameTags = ItemPresentation::Text(*cat, "Tags");
    } else if (const auto* saved = LookupSavedRecord(e.ItemData)) {
        e.DisplayName = saved->Name;
        e.Description = saved->Description;
        e.AssetPath = saved->AssetPath;
        e.IconPath = saved->IconPath;
        e.ModName = saved->ModName;
        e.Category = saved->Category;
        e.GameTags = saved->GameTags;
    }
    if (e.DisplayName.empty()) e.DisplayName = e.ItemData;
    if (e.Category.empty()) {
        e.Category = ItemCategory::Classify(e.AssetPath, e.DisplayName, {}, e.GameTags, {});
        if (e.Category.empty()) e.Category = "Misc";
    }
    if (!e.IconPath.empty()) {
        e.LedgerIconFile = RetainVaultIconIfLoaded(root, e.IconPath);
    }
}

inline void BrowseAndImportSaveFileToVault(const fs::path& root) {
    wchar_t fileBuf[32768]{};
    std::wstring initialDir;
    std::error_code ec;
    const auto saveCharsDir = PS::RSSavesRoot::LocalSaveCharactersDir(root);
    if (fs::is_directory(saveCharsDir, ec)) initialDir = saveCharsDir.wstring();
    OPENFILENAMEW dlg{};
    dlg.lStructSize = sizeof(dlg);
    dlg.hwndOwner = GetActiveWindow();
    dlg.lpstrFile = fileBuf;
    dlg.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    dlg.lpstrFilter = L"Character Save Files (*.json)\0*.json\0All Files (*.*)\0*.*\0\0";
    if (!initialDir.empty()) dlg.lpstrInitialDir = initialDir.c_str();
    dlg.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    if (!GetOpenFileNameW(&dlg)) return;
    try {
        if(auto reason=PS::HonestPlay::Blocked(PS::HonestPlay::Vault|PS::HonestPlay::Delivery)){Status=reason;return;}
        const auto res = RVF::ImportSaveFileToVault(root, fs::path(fileBuf), ActiveVaultBox,
            [&](RVF::VaultEntry& e) { EnrichImportedEntry(root, e); });
        if (res.Imported > 0) {
            ActiveVaultBox = res.FirstBox;
            ReloadSharedVaultOnly(root);
            EnsureVaultViewCache();
        }
        Status = res.Message;
    } catch (const std::exception& e) {
        Status = std::string("Save import failed: ") + e.what();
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
            if (LiveTransfer.SubmittingTrashTake) {
                // Finished one live Trash removal (VaultTakeItem without depositing to Vault)
                const auto vrIt = receipt.find("VaultTakeResult");
                if (vrIt != receipt.end() && vrIt->is_object() && vrIt->value("State", std::string{}) == "Confirmed") {
                    ++LiveTransfer.ConfirmedTrashed;
                } else if (LiveTransfer.FirstError.empty()) {
                    LiveTransfer.FirstError = receipt.value("Status", std::string("Trash removal was not confirmed."));
                }
                ++LiveTransfer.TrashCursor;
            } else if (!LiveTransfer.SubmittingWithdraw) {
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
                    entry.Description = item.Description;
                    entry.ModName = item.ModName;
                    entry.IconPath = item.IconPath;
                    entry.Category = item.Category;
                    entry.GameTags = item.GameTags;
                    if (!entry.IconPath.empty()) {
                        entry.LedgerIconFile = RetainVaultIconIfLoaded(root, entry.IconPath);
                    }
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
                        catRec.Description = entry.Description;
                        catRec.ModName = entry.ModName;
                        catRec.AssetPath = entry.AssetPath;
                        catRec.IconPath = entry.IconPath;
                        catRec.LedgerIconFile = entry.LedgerIconFile;
                        catRec.Category = entry.Category;
                        catRec.GameTags = entry.GameTags;
                        PersistenceCatalog[entry.ItemData] = catRec;
                        PendingCatalogUpdates.push_back(std::move(catRec));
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

    // Always settle the previous native receipt before honoring a newly applied lock.
    if(auto reason=PS::HonestPlay::Blocked(PS::HonestPlay::Vault |
            (LiveTransfer.PendingWithdraws.empty()?0u:PS::HonestPlay::Delivery))){
        LiveTransfer={};RefreshAll();Status=reason;return;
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
                LiveTransfer.SubmittingTrashTake = false;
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

    // 2b. Submit next live Trash removal (VaultTakeItem without depositing to Vault)
    while (LiveTransfer.TrashCursor < LiveTransfer.PendingTrashLeft.size()) {
        if (SpawnToolRequests::IsWaiting()) {
            if (std::chrono::steady_clock::now() - LiveTransfer.StepWaitStarted > std::chrono::seconds(10)) {
                if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = "Game runtime stayed busy";
                break;
            }
            return;
        }
        const auto& item = LiveTransfer.PendingTrashLeft[LiveTransfer.TrashCursor];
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
                LiveTransfer.SubmittingTrashTake = true;
                LiveTransfer.PendingReqId = reqId;
                LiveTransfer.Started = std::chrono::steady_clock::now();
                Status = "Trashing '" + item.DisplayName + "' (" + std::to_string(LiveTransfer.TrashCursor + 1)
                    + "/" + std::to_string(LiveTransfer.PendingTrashLeft.size()) + ")...";
                return;
            }
            if (std::chrono::steady_clock::now() - LiveTransfer.StepWaitStarted <= std::chrono::seconds(5))
                return;
            if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = "Game runtime busy";
        } catch (const std::exception& e) {
            if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = e.what();
        }
        ++LiveTransfer.TrashCursor;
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
            LiveTransfer.SubmittingTrashTake = false;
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

    if (!LiveTransfer.PendingTrashVault.empty()) {
        try {
            RVF::RetireUnifiedEntries(root, LiveTransfer.PendingTrashVault);
            LiveTransfer.ConfirmedTrashed += LiveTransfer.PendingTrashVault.size();
        } catch (const std::exception& e) {
            if (LiveTransfer.FirstError.empty()) LiveTransfer.FirstError = e.what();
        }
        LiveTransfer.PendingTrashVault.clear();
    }

    // 4. Transfer finished!
    FlushPersistenceCatalog(root);
    const auto dep = LiveTransfer.ConfirmedDeposits;
    const auto wit = LiveTransfer.ConfirmedWithdraws;
    const auto trs = LiveTransfer.ConfirmedTrashed;
    const auto err = LiveTransfer.FirstError;
    LiveTransfer = {};
    RefreshAll();
    Status = "Confirmed: " + std::to_string(dep) + " deposited to Vault, "
        + std::to_string(wit) + " delivered to inventory"
        + (trs > 0 ? (", " + std::to_string(trs) + " trashed.") : ".")
        + (err.empty() ? "" : (" Note: " + err));
}

inline void ConfirmTransfer() {
    if(auto reason=PS::HonestPlay::Blocked(PS::HonestPlay::Vault |
            (StagedWithdrawIds.empty()?0u:PS::HonestPlay::Delivery))){Status=reason;return;}
    if (LiveTransfer.Active) return;
    if (StagedDepositKeys.empty() && StagedWithdrawIds.empty()
        && StagedTrashLeftKeys.empty() && StagedTrashVaultIds.empty()) return;

    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
    std::vector<LeftItem> deposits;
    std::vector<LeftItem> trashLeft;
    for (const auto& item : LeftItems) {
        if (StagedDepositKeys.contains(item.Key)) deposits.push_back(item);
        else if (StagedTrashLeftKeys.contains(item.Key)) trashLeft.push_back(item);
    }
    std::vector<RVF::VaultEntry> withdraws;
    std::vector<RVF::VaultEntry> trashVault;
    for (const auto& entry : Vault.Items) {
        if (StagedWithdrawIds.contains(entry.VaultId)) withdraws.push_back(entry);
        else if (StagedTrashVaultIds.contains(entry.VaultId)) trashVault.push_back(entry);
    }

    // Fast path when ONLY Vault/Recovery items are staged for Trash (works anytime, online or offline!)
    if (deposits.empty() && withdraws.empty() && trashLeft.empty() && !trashVault.empty()) {
        try {
            RVF::RetireUnifiedEntries(root, trashVault);
            const std::size_t n = trashVault.size();
            ClearStagedAndSelections();
            Vault = RVF::LoadUnifiedVault(root);
            if (Vault.Shared.BoxCount < 1) Vault.Shared.BoxCount = 1;
            ActiveVaultBox = std::clamp(ActiveVaultBox, 0, Vault.Shared.BoxCount - 1);
            UpdateVaultMtimeCache(root);
            ++VaultDataRevision;
            Details = {};
            Status = "Trashed " + std::to_string(n) + " Vault item(s).";
        } catch (const std::exception& e) {
            Status = std::string("Trash failed: ") + e.what();
        }
        return;
    }

    if (const auto* lp = FindLivePlayer(SelectedLeftSourceId)) {
        std::vector<LeftItem> validDeposits;
        for (const auto& d : deposits) {
            if (d.Equipped) { Status = "Unequip '" + d.DisplayName + "' before depositing it into the Vault."; return; }
            validDeposits.push_back(d);
        }
        std::vector<LeftItem> validTrashLeft;
        for (const auto& t : trashLeft) {
            if (t.Equipped) { Status = "Unequip '" + t.DisplayName + "' before trashing it."; return; }
            validTrashLeft.push_back(t);
        }
        std::vector<std::pair<RVF::VaultEntry, std::string>> validWithdraws;
        for (const auto& w : withdraws) {
            const std::string asset = ResolveAssetPath(w);
            if (asset.empty()) {
                Status = "Cannot deliver '" + ResolveDisplayName(w)
                    + "' live. No matching asset path was found.";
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
        LiveTransfer.PendingTrashLeft = std::move(validTrashLeft);
        LiveTransfer.DefaultDepositBox = ActiveVaultBox;
        LiveTransfer.PendingWithdraws = std::move(validWithdraws);
        LiveTransfer.PendingTrashVault = std::move(trashVault);
        LiveTransfer.PlayerPath = lp->Path;
        LiveTransfer.PlayerName = lp->Name;
        LiveTransfer.PlayerRawGuid = lp->RawGuid;
        LiveTransfer.PlayerGuid = lp->Guid;
        LiveTransfer.Generation = LiveInvGeneration;
        LiveTransfer.StepWaitStarted = std::chrono::steady_clock::now();
        ClearStagedAndSelections();
        AdvanceLiveTransfer();
        return;
    }

    if (const auto* src = FindSaveSource(SelectedLeftSourceId)) {
        try {
            std::vector<RVF::SaveItemRow> saveDeposits;
            for (const auto& d : deposits) {
                auto row = d.RawSaveRow;
                row.DisplayName = d.DisplayName;
                row.Description = d.Description;
                row.ModName = d.ModName;
                row.AssetPath = d.AssetPath;
                row.IconPath = d.IconPath;
                row.LedgerIconFile = RetainVaultIconIfLoaded(root, d.IconPath);
                row.Category = d.Category;
                row.GameTags = d.GameTags;
                saveDeposits.push_back(std::move(row));
            }
            std::vector<RVF::SaveItemRow> saveTrash;
            for (const auto& t : trashLeft) saveTrash.push_back(t.RawSaveRow);
            const std::string targetGuid = src->CharacterGuid;
            const auto allowOfflineWrite = [targetGuid]() -> bool {
                return HelpyGameProcess::GameStopped() || !IsCharacterLoadedLive(targetGuid);
            };
            std::string msg;
            if (!saveDeposits.empty() || !withdraws.empty() || !saveTrash.empty()) {
                const auto res = RVF::ExecuteOfflineTransfer(
                    root, *src, saveDeposits, withdraws,
                    allowOfflineWrite, ActiveVaultBox, {}, saveTrash);
                msg = res.Message;
            }
            if (!trashVault.empty()) {
                RVF::RetireUnifiedEntries(root, trashVault);
                if (msg.empty()) msg = "Trashed " + std::to_string(trashVault.size()) + " Vault item(s).";
                else msg += " Also trashed " + std::to_string(trashVault.size()) + " Vault item(s).";
            }
            RefreshAll();
            Status = msg;
        } catch (const std::exception& e) {
            Status = std::string("Transfer blocked: ") + e.what();
        }
    }
}

inline void SelectLeftDetails(const LeftItem& item, const std::string& charName, const std::string& charGuid) {
    Details = {};
    Details.Valid = true;
    Details.FromVault = false;
    Details.IsSharedVault = false;
    Details.SelectedKey = item.Key;
    Details.DisplayName = item.DisplayName;
    Details.Description = item.Description;
    Details.ModName = item.ModName;
    Details.Category = item.Category;
    Details.GameTags = item.GameTags;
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
    Details.IsSharedVault = (entry.Storage == RVF::StorageKind::SharedVaultFile);
    Details.SelectedKey = entry.VaultId;
    Details.VaultBox = Details.IsSharedVault ? entry.Box : -1;
    Details.VaultSlot = Details.IsSharedVault ? entry.Slot : -1;
    Details.DisplayName = ResolveDisplayName(entry);
    Details.Description = ResolveDescription(entry);
    Details.ModName = ResolveModName(entry);
    Details.Category = ResolveCategory(entry);
    Details.GameTags = ResolveGameTags(entry);
    Details.CustomTags = entry.CustomTags;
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
        : (liveModReady ? "Ready for live delivery" : "Unverified in the item catalog");
    Details.CanStageSelected = true;
    Details.SelectedIsStaged = StagedWithdrawIds.contains(entry.VaultId);
}

inline int ActiveSection = 0; // Legacy 4-category index (0=Vault, 1=Save Management, 2=Live Players, 3=Vault Sync)
inline int VaultHubSection = 0; // Consolidated Item Vault hub: 0=Item Vault & Recovery, 1=Live Players, 2=Vault Sync
inline int SaveManagementTab = 0; // Consolidated Saves & Cleanup hub: 0=Cleanup Log, 1=Characters, 2=Worlds & Backups, 3=Save Converter
inline std::function<void()> RenderCleanupLog;
inline std::function<void()> RenderWorldsBackups;
inline std::function<void()> RenderCharacterSaves;
inline std::function<void()> RenderLivePlayers;
inline void OpenSaveManagement(int subTab = 0) {
    ActiveSection = 1;
    SaveManagementTab = std::clamp(subTab, 0, 3);
}
// Preserves legacy 0..6 section indices while routing to the consolidated Item Vault and Saves & Cleanup hubs.
inline void OpenSection(int section) {
    switch (section) {
    case 0: ActiveSection = 0; VaultHubSection = 0; break; // Item Vault & Recovery
    case 1: ActiveSection = 1; SaveManagementTab = 2; break; // Worlds & Backups
    case 2: ActiveSection = 1; SaveManagementTab = 1; break; // Characters
    case 3: ActiveSection = 2; VaultHubSection = 1; break; // Live Players
    case 4: ActiveSection = 3; VaultHubSection = 2; break; // Vault Sync
    case 5: ActiveSection = 1; SaveManagementTab = 3; break; // Save Converter
    case 6: ActiveSection = 1; SaveManagementTab = 0; break; // Cleanup Log
    default: ActiveSection = std::clamp(section, 0, 3); break;
    }
}

inline void RenderVaultAndRecovery() {
    if (!Initialized) { Initialized = true; RefreshAll(); }
    const auto& theme = HelpyImGuiTheme::Current;
    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
    PollLiveInventory();
    AdvanceLiveTransfer();
    PollOfflineCatalog();
    PollAsyncVaultWorkers(root);

    const bool busy = LiveTransfer.Active || LiveInvReqId != 0;
    const auto vaultLock=PS::HonestPlay::Blocked(PS::HonestPlay::Vault);
    const auto addLock=PS::HonestPlay::Blocked(PS::HonestPlay::Vault|PS::HonestPlay::Delivery);
    if(addLock)ImGui::TextWrapped("%s",addLock);

    // Periodically pick up newly indexed LazyCatalog rows, GameStopped state & external recovery-vault.json updates (e.g. Helpy Cart -> Vault)
    const auto now = std::chrono::steady_clock::now();
    if (now >= NextVaultWatchCheck) {
        NextVaultWatchCheck = now + std::chrono::seconds(2);
        GameStopped = HelpyGameProcess::GameStoppedCached(PluginRuntimeServices::GameProcessId.load());
        if (SpawnToolRequests::IsAvailable()) SyncCatalogIndex();
        if (!busy && StagedDepositKeys.empty() && StagedWithdrawIds.empty()
            && StagedTrashLeftKeys.empty() && StagedTrashVaultIds.empty()) {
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
                        ++VaultDataRevision;
                    } catch (...) {}
                }
            }
        }
    }

    EnsureVaultViewCache();

    const auto* livePlayer = FindLivePlayer(SelectedLeftSourceId);
    const auto* saveSource = FindSaveSource(SelectedLeftSourceId);
    const std::string leftCharName = livePlayer ? livePlayer->Name : (saveSource ? saveSource->CharacterName : "None");
    const std::string leftCharGuid = livePlayer ? livePlayer->Guid : (saveSource ? saveSource->CharacterGuid : "");
    const bool saveCharIsLive = saveSource && !GameStopped && IsCharacterLoadedLive(saveSource->CharacterGuid);
    const bool leftReadOnly = saveSource && (!saveSource->Writable || saveCharIsLive);

    // Deferred UI actions executed cleanly after iteration
    std::string pendingMoveVaultId;
    int pendingMoveBox = -1, pendingMoveSlot = -1;
    std::vector<std::string> pendingBatchMoveVaultIds;
    int pendingBatchMoveBox = -1;
    std::vector<std::string> pendingRecoveryToVaultIds;
    std::vector<std::string> pendingAddTagVaultIds;
    std::string pendingAddTagValue;
    std::vector<std::string> pendingRemoveTagVaultIds;
    std::string pendingRemoveTagValue;
    int pendingRenameBoxIdx = -1;
    std::string pendingRenameBoxValue;
    std::vector<std::string> pendingSetQtyVaultIds;
    int pendingSetQtyValue = 0;
    const ImGuiPayload* activeDrag = ImGui::GetDragDropPayload();
    const bool draggingDeposit = activeDrag && activeDrag->IsDataType("RV_DEPOSIT");
    const bool draggingVaultItem = activeDrag && activeDrag->IsDataType("RV_VAULT_ITEM");

    const auto& allVaultMods = ViewCache.AllVaultMods;
    const auto& allVaultTagCounts = ViewCache.AllVaultTagCounts;
    std::set<std::string> dragIdsNow;
    if (!busy && (draggingDeposit || draggingVaultItem)) {
        for (const auto& id : UnpackDragIds(activeDrag)) dragIdsNow.insert(id);
    }
    const std::set<std::string> none;
    struct DragCard { ImVec2 a,b,clipMin,clipMax; };
    std::vector<DragCard> draggedCards;
    auto markCard = [&](ImDrawList* draw, ImVec2 a, ImVec2 b, bool dragging, bool staged, bool trash, Transfer action) {
        if (dragging) draggedCards.push_back({a,b,draw->GetClipRectMin(),draw->GetClipRectMax()});
        else if (trash || staged) TransferBorder(draw,a,b,trash ? Transfer::Trash : action);
    };
    auto hoveringPane = [&] {
        return ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    };
    const bool canReceive = !leftReadOnly && (livePlayer || saveSource);
    const bool canTrashCharacter = livePlayer || (saveSource && saveSource->Writable && !saveCharIsLive);
    if (VaultTagFilter != "All" && !allVaultTagCounts.contains(VaultTagFilter)) VaultTagFilter = "All";
    if (VaultSourceFilter != "All" && VaultSourceFilter != "Base Game" && VaultSourceFilter != "All Modded"
        && !allVaultMods.contains(VaultSourceFilter)) VaultSourceFilter = "All";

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
    ImGui::SameLine();
    ImGui::BeginDisabled(addLock!=nullptr);
    if (HelpyImGuiTheme::SoftButton("Import Save to Vault...##rv-import-save-btn")) {
        SaveSources = RVF::DiscoverSaveSources(root);
        ImGui::OpenPopup("##rv-import-save-popup");
    }
    if (ImGui::IsItemHovered()) {
        HelpyImGuiTheme::Tooltip("Copy all inventory items from any Steam, Game Pass, or backup character save directly into your Vault");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    HelpyImGuiTheme::Toggle("Select multiple##rv-multi-toggle", &MultiSelectMode);
    if (SelectedLeftKeys.size() > 1 || SelectedVaultIds.size() > 1) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%zu char, %zu vault selected)", SelectedLeftKeys.size(), SelectedVaultIds.size());
    }
    ImGui::EndDisabled();

    if (!addLock && ImGui::BeginPopup("##rv-import-save-popup")) {
        ImGui::TextUnformatted("Import Character Save Inventory into Vault");
        ImGui::TextDisabled("Copies all items into Box %d+ without modifying the source save file.", ActiveVaultBox + 1);
        ImGui::Separator();
        if (HelpyImGuiTheme::SoftButton("Browse Save File (.json)...##rv-browse-save-import")) {
            ImGui::CloseCurrentPopup();
            BrowseAndImportSaveFileToVault(root);
        }
        if (!SaveSources.empty()) {
            ImGui::Separator();
            ImGui::TextDisabled("Discovered Steam, Xbox / Game Pass & Mirror Saves:");
            for (const auto& s : SaveSources) {
                ImGui::PushID(("IMP:" + s.Id).c_str());
                const std::string itemLbl = "Import " + s.Label;
                if (ImGui::Selectable(itemLbl.c_str(), false)) {
                    try {
                        const auto res = RVF::ImportSaveSourceToVault(root, s, ActiveVaultBox,
                            [&](RVF::VaultEntry& e) { EnrichImportedEntry(root, e); });
                        if (res.Imported > 0) {
                            ActiveVaultBox = res.FirstBox;
                            ReloadSharedVaultOnly(root);
                            EnsureVaultViewCache();
                        }
                        Status = res.Message;
                    } catch (const std::exception& e) {
                        Status = std::string("Save import failed: ") + e.what();
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }

    ImGui::TextWrapped("Drag to preview. Click a pending item to undo. Confirm applies all staged changes.");
    if (!Status.empty()) ImGui::TextWrapped("%s%s", busy ? "Working · " : "", Status.c_str());

    // Keep the top row reachable when previews and wrapped filters occupy the same pane.
    // Details can scroll independently beneath the transfer controls.
    const float availableHeight = ImGui::GetContentRegionAvail().y;
    const float paneMin = theme.Y(354);
    const float footerHeight = std::clamp(availableHeight-paneMin,theme.Y(100),theme.Y(228));
    const float panesHeight = std::max(paneMin,availableHeight-footerHeight);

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
            const bool overCharacter = draggingVaultItem && canReceive && !busy && hoveringPane();
            if (overCharacter) TransferBorder(ImGui::GetForegroundDrawList(),leftDropRect.Min,leftDropRect.Max,Transfer::Withdraw);
            if (!busy && canReceive && ImGui::BeginDragDropTargetCustom(leftDropRect, ImGui::GetID("##rv-drop-left-outer"))) {
                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                    for (const auto& vid : UnpackDragIds(payload)) {
                        StagedTrashVaultIds.erase(vid);
                        StagedWithdrawIds.insert(vid);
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
                        ClearStagedAndSelections();
                        StartLiveInventoryRead();
                    }
                    ImGui::PopID();
                }
                for (const auto& s : SaveSources) {
                    ImGui::PushID(s.Id.c_str());
                    if (ImGui::Selectable(s.Label.c_str(), SelectedLeftSourceId == s.Id)) {
                        SelectedLeftSourceId = s.Id;
                        ClearStagedAndSelections();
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
            EnsureVaultViewCache();
            TransferPreview(Transfer::Withdraw,busy,overCharacter ? dragIdsNow : none,false,"To character");

            const float leftCatW = std::min(theme.X(118.0f),ImGui::GetContentRegionAvail().x*.30f);
            ImGui::SetNextItemWidth(std::max(theme.X(32.0f), ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Pending").x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x - ImGui::GetStyle().ItemSpacing.x - leftCatW - ImGui::GetStyle().ItemSpacing.x));
            HelpyTextInput::InputTextWithHint("##rv-left-filter", "Search character items...", LeftSearch, sizeof(LeftSearch));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(leftCatW);
            if (ImGui::BeginCombo("##rv-left-cat", LeftCategoryFilter.c_str())) {
                for (const char* cat : ItemCategory::Categories) {
                    if (ImGui::Selectable(cat, LeftCategoryFilter == cat)) LeftCategoryFilter = cat;
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::Checkbox("Pending##rv-left-pending",&LeftPendingOnly);
            const std::string qLeft = LowerAscii(LeftSearch);

            std::vector<std::size_t> visibleLeftIdx;
            visibleLeftIdx.reserve(LeftItems.size());
            for (std::size_t i = 0; i < LeftItems.size(); ++i) {
                const auto& item = LeftItems[i];
                if (LeftPendingOnly && !StagedDepositKeys.contains(item.Key) && !StagedTrashLeftKeys.contains(item.Key)) continue;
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
                if (LeftCategoryFilter != "All" && item.Category != LeftCategoryFilter) continue;
                if (!qLeft.empty() && ViewCache.LeftCards[i].LowerHaystack.find(qLeft) == std::string::npos)
                    continue;
                visibleLeftIdx.push_back(i);
            }

            if ((saveSource && !LeftItems.empty()) || MultiSelectMode || SelectedLeftKeys.size() > 1) {
                ImGui::BeginDisabled(busy);
                bool needSameLine = false;
                if (saveSource && !LeftItems.empty()) {
                    if (!addLock && ImGui::SmallButton("Import Copy of Save -> Vault##rv-imp-cur-save")) {
                        try {
                            const auto res = RVF::ImportSaveSourceToVault(root, *saveSource, ActiveVaultBox,
                                [&](RVF::VaultEntry& e) { EnrichImportedEntry(root, e); });
                            if (res.Imported > 0) {
                                ActiveVaultBox = res.FirstBox;
                                ReloadSharedVaultOnly(root);
                                EnsureVaultViewCache();
                            }
                            Status = res.Message;
                        } catch (const std::exception& e) {
                            Status = std::string("Save import failed: ") + e.what();
                        }
                    }
                    if (ImGui::IsItemHovered()) {
                        HelpyImGuiTheme::Tooltip("Copy this save's entire inventory into your Vault without removing items from the save file");
                    }
                    needSameLine = true;
                }
                if (!visibleLeftIdx.empty() && (MultiSelectMode || SelectedLeftKeys.size() > 1)) {
                    if (needSameLine) ImGui::SameLine();
                    if (ImGui::SmallButton("Select visible##rv-left-sel-all")) {
                        for (std::size_t idx : visibleLeftIdx) SelectedLeftKeys.insert(LeftItems[idx].Key);
                    }
                    needSameLine = true;
                }
                if (!SelectedLeftKeys.empty() && (MultiSelectMode || SelectedLeftKeys.size() > 1)) {
                    if (needSameLine) ImGui::SameLine();
                    const std::string clrLbl = "Clear (" + std::to_string(SelectedLeftKeys.size()) + ")##rv-left-clr";
                    if (ImGui::SmallButton(clrLbl.c_str())) {
                        SelectedLeftKeys.clear();
                        LastClickedLeftKey.clear();
                    }
                }
                ImGui::EndDisabled();
            }

            if (ImGui::BeginChild("##rv-left-placards", {0, 0}, false)) {
                if (visibleLeftIdx.empty() && !LeftItems.empty())
                    ImGui::TextWrapped("No matching character items. Try another tab or clear the filters.");
                const ImVec2 dropMin = ImGui::GetWindowPos();
                const ImVec2 dropSize = ImGui::GetWindowSize();
                const float gap = ImGui::GetStyle().ItemSpacing.x;
                const float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
                const int cols = ItemBayLayout::Columns(availW, theme.X(theme.gridMinCardWidth), gap, theme.itemGridColumns);
                const float cardW = std::max(1.0f, (availW - gap * (cols - 1)) / cols);
                const float cardH = theme.Y(theme.gridCardHeight);
                const bool showLeftChecks = MultiSelectMode || SelectedLeftKeys.size() > 1;
                const float leftFooterInset = showLeftChecks ? (ImGui::GetFrameHeight() + theme.X(12.0f)) : 0.0f;

                auto* draw = ImGui::GetWindowDrawList();
                ImGuiListClipper clip;
                clip.Begin(static_cast<int>((visibleLeftIdx.size() + cols - 1) / cols), cardH + ImGui::GetStyle().ItemSpacing.y);
                while (clip.Step()) {
                    for (int line = clip.DisplayStart; line < clip.DisplayEnd; ++line) {
                        for (int col = 0; col < cols; ++col) {
                            const std::size_t idx = static_cast<std::size_t>(line) * cols + col;
                            if (idx >= visibleLeftIdx.size()) break;
                            const std::size_t itemIdx = visibleLeftIdx[idx];
                            const auto& item = LeftItems[itemIdx];
                            const auto& card = ViewCache.LeftCards[itemIdx];
                            if (col) ImGui::SameLine();

                            ImGui::PushID(("L:" + item.Key).c_str());
                            const bool staged = StagedDepositKeys.contains(item.Key);
                            const bool stagedTrash = StagedTrashLeftKeys.contains(item.Key);
                            const bool inMulti = SelectedLeftKeys.contains(item.Key);
                            const bool selected = inMulti || (Details.Valid && !Details.FromVault && Details.SelectedKey == item.Key);
                            QueuePlacardIcon(card.IconPath);
                            const Json& placardRow = card.PlacardRow;

                            const ImVec2 a = ImGui::GetCursorScreenPos();
                            const ImVec2 b(a.x + cardW, a.y + cardH);
                            const bool clicked = ImGui::InvisibleButton("##left-placard", {cardW, cardH}, ImGuiButtonFlags_EnableNav);
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::Navigation["Card"+item.Key]={a.x,a.y,b.x,b.y};
#endif
                            const bool hovered = ImGui::IsItemHovered();

                            ItemGridPicker::DrawPlacard(placardRow, a, b, selected && !staged && !stagedTrash, hovered, leftFooterInset);
                            markCard(draw,a,b,draggingDeposit && dragIdsNow.contains(item.Key),staged,stagedTrash,Transfer::Deposit);
                            const bool checkHovered = showLeftChecks && ItemGridPicker::SelectionCheck(
                                {a.x + theme.X(6), b.y - theme.Y(42) + std::max(0.0f, (theme.Y(42) - ImGui::GetFrameHeight()) * 0.5f)},
                                inMulti);

                            if (clicked) {
                                const bool shift = ImGui::GetIO().KeyShift;
                                const bool additive = ImGui::GetIO().KeyCtrl || MultiSelectMode || checkHovered;
                                if (shift && !LastClickedLeftKey.empty()) {
                                    std::size_t aPos = idx, bPos = idx;
                                    for (std::size_t k = 0; k < visibleLeftIdx.size(); ++k) {
                                        if (LeftItems[visibleLeftIdx[k]].Key == LastClickedLeftKey) { aPos = k; break; }
                                    }
                                    if (aPos > bPos) std::swap(aPos, bPos);
                                    for (std::size_t k = aPos; k <= bPos; ++k) SelectedLeftKeys.insert(LeftItems[visibleLeftIdx[k]].Key);
                                } else if (additive) {
                                    if (inMulti) SelectedLeftKeys.erase(item.Key);
                                    else SelectedLeftKeys.insert(item.Key);
                                    LastClickedLeftKey = item.Key;
                                } else {
                                    SelectedLeftKeys.clear();
                                    SelectedLeftKeys.insert(item.Key);
                                    LastClickedLeftKey = item.Key;
                                }
                                SelectLeftDetails(item, leftCharName, leftCharGuid);
                            }

                            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !busy && (!item.Live || !item.Equipped)) {
                                StagedTrashLeftKeys.erase(item.Key);
                                if (staged) StagedDepositKeys.erase(item.Key);
                                else StagedDepositKeys.insert(item.Key);
                                SelectLeftDetails(item, leftCharName, leftCharGuid);
                            }

                            DrawCountOverlay(draw, a, cardW, item.Count);
                            if (stagedTrash) {
                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Trash",
                                    ImGui::GetColorU32(theme.error), ImGui::GetColorU32(theme.onAccent));
                            } else if (staged) {
                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "-> Vault",
                                    ImGui::GetColorU32(TransferColor(Transfer::Deposit)), ImGui::GetColorU32(theme.onAccent));
                            } else if (item.Equipped) {
                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Eq",
                                    ImGui::GetColorU32(theme.panel), ImGui::GetColorU32(theme.textDisabled));
                            }

                            // IMPORTANT: BeginDragDropSource MUST run immediately after InvisibleButton (BEFORE context menu / tooltip!)
                            if (!busy && (!item.Live || !item.Equipped)
                                && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                                std::vector<std::string> dragKeys;
                                if (SelectedLeftKeys.size() > 1 && SelectedLeftKeys.contains(item.Key)) {
                                    for (const auto& li : LeftItems) {
                                        if (SelectedLeftKeys.contains(li.Key) && (!li.Live || !li.Equipped))
                                            dragKeys.push_back(li.Key);
                                    }
                                }
                                if (dragKeys.empty()) dragKeys.push_back(item.Key);
                                const std::string packed = PackDragIds(dragKeys);
                                ImGui::SetDragDropPayload("RV_DEPOSIT", packed.c_str(), packed.size() + 1);
                                if (dragKeys.size() > 1) {
                                    const std::string tip = std::to_string(dragKeys.size()) + " items selected";
                                    ItemGridPicker::HeldItem(placardRow, tip.c_str());
                                } else {
                                    ItemGridPicker::HeldItem(placardRow, "Drag -> Vault or Trash");
                                }
                                ImGui::EndDragDropSource();
                            }

                            if (!busy && ImGui::BeginPopupContextItem("##rv-left-ctx")) {
                                if (!SelectedLeftKeys.contains(item.Key)) {
                                    SelectedLeftKeys.clear();
                                    SelectedLeftKeys.insert(item.Key);
                                    LastClickedLeftKey = item.Key;
                                }
                                SelectLeftDetails(item, leftCharName, leftCharGuid);
                                std::vector<const LeftItem*> targetItems;
                                std::vector<const LeftItem*> eligibleItems;
                                for (const auto& li : LeftItems) {
                                    if (SelectedLeftKeys.contains(li.Key)) {
                                        targetItems.push_back(&li);
                                        if (!li.Live || !li.Equipped) eligibleItems.push_back(&li);
                                    }
                                }
                                const bool multiCtx = targetItems.size() > 1;
                                if (multiCtx) {
                                    ImGui::Text("%zu Character Items Selected", targetItems.size());
                                } else {
                                    ImGui::TextUnformatted(item.DisplayName.c_str());
                                }
                                ImGui::Separator();

                                bool allStagedDep = !eligibleItems.empty();
                                for (const auto* li : eligibleItems) if (!StagedDepositKeys.contains(li->Key)) { allStagedDep = false; break; }
                                const std::string depMenuLbl = multiCtx
                                    ? (allStagedDep ? "Undo Deposit (" + std::to_string(eligibleItems.size()) + ")"
                                                    : "Stage " + std::to_string(eligibleItems.size()) + " Selected -> Vault")
                                    : (staged ? "Undo Deposit" : "Stage -> Vault");
                                if (ImGui::MenuItem(depMenuLbl.c_str(), nullptr, false, !eligibleItems.empty())) {
                                    for (const auto* li : eligibleItems) {
                                        StagedTrashLeftKeys.erase(li->Key);
                                        if (allStagedDep) StagedDepositKeys.erase(li->Key);
                                        else StagedDepositKeys.insert(li->Key);
                                    }
                                }

                                if (saveSource && !targetItems.empty()) {
                                    const std::string copyLbl = multiCtx
                                        ? ("Import Copy (" + std::to_string(targetItems.size()) + ") -> Vault")
                                        : "Import Copy -> Vault";
                                    if (ImGui::MenuItem(copyLbl.c_str(),nullptr,false,!addLock)) {
                                        try {
                                            std::vector<RVF::VaultEntry> copies;
                                            copies.reserve(targetItems.size());
                                            for (const auto* li : targetItems) {
                                                RVF::VaultEntry e;
                                                e.Storage = RVF::StorageKind::SharedVaultFile;
                                                e.VaultId = RVF::NewVaultId();
                                                e.ItemData = li->ItemData;
                                                e.DisplayName = li->DisplayName;
                                                e.Description = li->Description;
                                                e.ModName = li->ModName;
                                                e.AssetPath = li->AssetPath;
                                                e.IconPath = li->IconPath;
                                                e.LedgerIconFile = RetainVaultIconIfLoaded(root, li->IconPath);
                                                e.Category = li->Category;
                                                e.GameTags = li->GameTags;
                                                e.Count = li->Count;
                                                e.Durability = li->Durability;
                                                e.ItemGuid = RVF::NewRandomHexGuid();
                                                e.OriginCharacterName = leftCharName;
                                                e.OriginCharacterGuid = leftCharGuid;
                                                e.OriginSection = saveSource->KindLabel + " Copy (" + li->Section + ")";
                                                e.OriginSlot = li->Slot;
                                                e.Record = li->RawSaveRow.Record;
                                                if (e.Record.is_object()) e.Record["GUID"] = e.ItemGuid;
                                                copies.push_back(std::move(e));
                                            }
                                            const auto batch = RVF::DepositBatchToVault(root, std::move(copies), ActiveVaultBox, true);
                                            if (batch.Deposited > 0) {
                                                ActiveVaultBox = batch.FirstBox;
                                                ReloadSharedVaultOnly(root);
                                                EnsureVaultViewCache();
                                                Status = "Imported " + std::to_string(batch.Deposited) + " item copy(s) into Vault Box "
                                                    + std::to_string(batch.FirstBox + 1) + ".";
                                            }
                                        } catch (const std::exception& e) {
                                            Status = std::string("Import copy failed: ") + e.what();
                                        }
                                    }
                                }

                                ImGui::Separator();
                                if (ImGui::MenuItem("Select All Visible", nullptr, false, !visibleLeftIdx.empty())) {
                                    for (std::size_t vIdx : visibleLeftIdx) SelectedLeftKeys.insert(LeftItems[vIdx].Key);
                                }
                                if (SelectedLeftKeys.size() > 1 && ImGui::MenuItem("Clear Selection")) {
                                    SelectedLeftKeys.clear();
                                    LastClickedLeftKey.clear();
                                }

                                const bool canTrashLeft = !eligibleItems.empty() && (livePlayer != nullptr || (saveSource && saveSource->Writable && !saveCharIsLive));
                                bool allStagedTrash = !eligibleItems.empty();
                                for (const auto* li : eligibleItems) if (!StagedTrashLeftKeys.contains(li->Key)) { allStagedTrash = false; break; }
                                ImGui::Separator();
                                ImGui::PushStyleColor(ImGuiCol_Text, theme.error);
                                const std::string trashLbl = multiCtx
                                    ? (allStagedTrash ? "Undo Trash (" + std::to_string(eligibleItems.size()) + ")"
                                                      : "Move " + std::to_string(eligibleItems.size()) + " Selected to Trash")
                                    : (stagedTrash ? "Undo Trash" : "Move to Trash");
                                if (ImGui::MenuItem(trashLbl.c_str(), nullptr, false, canTrashLeft)) {
                                    for (const auto* li : eligibleItems) {
                                        StagedDepositKeys.erase(li->Key);
                                        if (allStagedTrash) StagedTrashLeftKeys.erase(li->Key);
                                        else StagedTrashLeftKeys.insert(li->Key);
                                    }
                                }
                                ImGui::PopStyleColor();
                                ImGui::EndPopup();
                            }

                            if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                                ImGui::BeginTooltip();
                                ImGui::PushTextWrapPos(theme.X(340.0f));
                                ImGui::Text("%s  (\xC3\x97%d)", item.DisplayName.c_str(), item.Count);
                                if (!item.Category.empty() || !item.ModName.empty()) {
                                    ImGui::TextDisabled("%s%s%s",
                                        item.Category.c_str(),
                                        (!item.Category.empty() && !item.ModName.empty()) ? " · " : "",
                                        item.ModName.empty() ? "" : ("Mod: " + item.ModName).c_str());
                                }
                                if (!item.Description.empty()) {
                                    ImGui::Spacing();
                                    ImGui::TextWrapped("%s", item.Description.c_str());
                                }
                                ImGui::TextDisabled("%s · Slot #%s", item.Section.c_str(), item.Slot.c_str());
                                if (item.Live && item.Equipped)
                                    ImGui::TextColored(theme.warning, "Unequip before depositing or trashing");
                                else
                                    ImGui::TextDisabled("Ctrl/Shift-click to multi-select · Drag to Vault or Trash · Right-click for actions");
                                ImGui::PopTextWrapPos();
                                ImGui::EndTooltip();
                            }
                            ImGui::PopID();
                        }
                    }
                }
                if (visibleLeftIdx.empty()) {
                    ImGui::TextDisabled(LiveInvReqId || NeedLiveInventoryRead
                        ? "Reading live inventory..."
                        : (livePlayer ? "No items in this tab." : "No character items found."));
                }

                // Drop target on entire left placard viewport for Right -> Left withdrawals
                if (!busy && canReceive && ImGui::BeginDragDropTargetCustom(ImRect(dropMin, {dropMin.x + dropSize.x, dropMin.y + dropSize.y}), ImGui::GetID("##rv-drop-left"))) {
                    if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                        for (const auto& vid : UnpackDragIds(payload)) {
                            StagedTrashVaultIds.erase(vid);
                            StagedWithdrawIds.insert(vid);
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
            const bool overVault = draggingDeposit && !busy && hoveringPane();
            if (overVault) TransferBorder(ImGui::GetForegroundDrawList(),rightDropRect.Min,rightDropRect.Max,Transfer::Deposit);
            if (!busy && ImGui::BeginDragDropTargetCustom(rightDropRect, ImGui::GetID("##rv-drop-right-outer"))) {
                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_DEPOSIT", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                    for (const auto& lkey : UnpackDragIds(payload)) {
                        StagedTrashLeftKeys.erase(lkey);
                        StagedDepositKeys.insert(lkey);
                    }
                }
                ImGui::EndDragDropTarget();
            }
            TransferPreview(Transfer::Deposit,busy,overVault ? dragIdsNow : none,true,
                "To Vault " + std::to_string(ActiveVaultBox+1));
            if (ImGui::BeginTabBar("##rv-right-tabs")) {
                // ---------- TAB 1: NORMAL VAULT (PAGINATED 60-SLOT BOXES — NO PLACEHOLDER BOXES) ----------
                const std::string vaultTabLabel = "Vault (" + std::to_string(Vault.Shared.Items.size()) + ")###rv-tab-vault";
                if (ImGui::BeginTabItem(vaultTabLabel.c_str())) {
                    const int boxCount = std::max(1, Vault.Shared.BoxCount);
                    ActiveVaultBox = std::clamp(ActiveVaultBox, 0, boxCount - 1);

                    const int usedInBox = static_cast<int>(std::count_if(Vault.Shared.Items.begin(),Vault.Shared.Items.end(),
                        [](const auto& entry){ return entry.Box == ActiveVaultBox; }));

                    // Pagination controls + "+ New 60-Slot Box"
                    ImGui::BeginDisabled(busy || ActiveVaultBox <= 0);
                    if (HelpyImGuiTheme::SoftButton("< Prev##rv-prev-box")) --ActiveVaultBox;
                    ImGui::EndDisabled();
                    if (!busy && ActiveVaultBox > 0 && ImGui::BeginDragDropTarget()) {
                        if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                            auto ids = UnpackDragIds(payload);
                            if (!ids.empty()) {
                                pendingBatchMoveVaultIds = std::move(ids);
                                pendingBatchMoveBox = ActiveVaultBox - 1;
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
                            auto ids = UnpackDragIds(payload);
                            if (!ids.empty()) {
                                pendingBatchMoveVaultIds = std::move(ids);
                                pendingBatchMoveBox = ActiveVaultBox + 1;
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }

                    ImGui::SameLine();
                    if (ImGui::GetContentRegionAvail().x < theme.X(230.0f)) ImGui::NewLine();
                    ImGui::BeginDisabled(busy || boxCount >= RVF::MaxBoxes);
                    if (HelpyImGuiTheme::SoftButton("+ New Box##rv-new-box")) {
                        try {
                            const int newBox = RVF::AddVaultBox(root);
                            ActiveVaultBox = newBox;
                            ReloadSharedVaultOnly(root);
                            EnsureVaultViewCache();
                            Status = "Created Box " + std::to_string(newBox + 1) + " (60 slots).";
                        } catch (const std::exception& e) {
                            Status = e.what();
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(busy);
                    if (HelpyImGuiTheme::SoftButton("Rename##rv-rename-box-btn")) {
                        std::snprintf(RenameBoxInput, sizeof(RenameBoxInput), "%s", boxName.c_str());
                        ImGui::OpenPopup("##rv-rename-box-popup");
                    }
                    ImGui::EndDisabled();
                    if (ImGui::BeginPopup("##rv-rename-box-popup")) {
                        ImGui::TextDisabled("Rename %s", boxName.c_str());
                        ImGui::SetNextItemWidth(theme.X(180.0f));
                        const bool enter = HelpyTextInput::InputTextWithHint("##rv-rename-box-in", "Box name...", RenameBoxInput, sizeof(RenameBoxInput), ImGuiInputTextFlags_EnterReturnsTrue);
                        ImGui::SameLine();
                        if (enter || HelpyImGuiTheme::SoftButton("Save##rv-rename-save")) {
                            pendingRenameBoxIdx = ActiveVaultBox;
                            pendingRenameBoxValue = RenameBoxInput;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::SameLine();
                    ImGui::BeginDisabled(busy||addLock);
                    if (HelpyImGuiTheme::SoftButton("+ Add Items##rv-add-items-btn")) {
                        AddItemsModalOpen = true;
                    }
                    ImGui::EndDisabled();

                    VaultFilters();
                    const std::string qRight = LowerAscii(RightSearch);
                    const std::string wantedTagLow = VaultTagFilter == "All" ? std::string{} : LowerAscii(VaultTagFilter);
                    if (HasActiveVaultFilters(qRight) || StateFilter != VaultState::Any) {
                        std::map<int, int> matchesByBox;
                        for (std::size_t i = 0; i < Vault.Shared.Items.size(); ++i) {
                            if (MatchesState(ViewCache.SharedCards[i],Vault.Shared.Items[i].VaultId) && MatchesCachedVaultFilters(ViewCache.SharedCards[i], qRight, wantedTagLow))
                                ++matchesByBox[Vault.Shared.Items[i].Box];
                        }
                        if (!matchesByBox.empty()) {
                            ImGui::TextDisabled("Matches:");
                            for (const auto& [b, cnt] : matchesByBox) {
                                ImGui::SameLine();
                                const std::string bLbl = (b < static_cast<int>(Vault.Shared.BoxNames.size()) && !Vault.Shared.BoxNames[b].empty())
                                    ? Vault.Shared.BoxNames[b] : ("Box " + std::to_string(b + 1));
                                const std::string jump = bLbl + " (" + std::to_string(cnt) + ")##rv-jmp-" + std::to_string(b);
                                if (ImGui::SmallButton(jump.c_str())) ActiveVaultBox = b;
                            }
                        }
                    }

                    // Resolve box contents after navigation and jumps so visible cards match the new box.
                    std::vector<std::size_t> visibleBoxIndices;
                    for (std::size_t itemIdx=0;itemIdx<Vault.Shared.Items.size();++itemIdx) {
                        const auto& entry = Vault.Shared.Items[itemIdx];
                        if (entry.Box != ActiveVaultBox || !MatchesState(ViewCache.SharedCards[itemIdx],entry.VaultId)) continue;
                        if (!MatchesCachedVaultFilters(ViewCache.SharedCards[itemIdx], qRight, wantedTagLow)) continue;
                        visibleBoxIndices.push_back(itemIdx);
                    }
                    std::sort(visibleBoxIndices.begin(),visibleBoxIndices.end(),[](auto a,auto b) {
                        return Vault.Shared.Items[a].Slot < Vault.Shared.Items[b].Slot;
                    });

                    if ((MultiSelectMode || SelectedVaultIds.size() > 1) && (!visibleBoxIndices.empty() || !SelectedVaultIds.empty())) {
                        ImGui::BeginDisabled(busy);
                        bool needSameLine = false;
                        if (!visibleBoxIndices.empty()) {
                            if (ImGui::SmallButton("Select box##rv-vault-sel-box")) {
                                for (std::size_t idx : visibleBoxIndices) SelectedVaultIds.insert(Vault.Shared.Items[idx].VaultId);
                            }
                            needSameLine = true;
                        }
                        if (!SelectedVaultIds.empty()) {
                            if (needSameLine) ImGui::SameLine();
                            const std::string clrLbl = "Clear (" + std::to_string(SelectedVaultIds.size()) + ")##rv-vault-clr";
                            if (ImGui::SmallButton(clrLbl.c_str())) {
                                SelectedVaultIds.clear();
                                LastClickedVaultId.clear();
                            }
                        }
                        ImGui::EndDisabled();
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
                        const bool showVaultChecks = MultiSelectMode || SelectedVaultIds.size() > 1;
                        const float vaultFooterInset = showVaultChecks ? (ImGui::GetFrameHeight() + theme.X(12.0f)) : 0.0f;
                        auto* draw = ImGui::GetWindowDrawList();

                        const std::size_t totalCards = visibleBoxIndices.size();
                        if (totalCards == 0) {
                            ImGui::Spacing();
                            ImGui::TextWrapped("%s", HasActiveVaultFilters(qRight) || StateFilter != VaultState::Any
                                ? "No matches in this box. Try another box or clear the filters."
                                : "Empty box. Drag character items here to stage a deposit.");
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

                                        {
                                            const std::size_t entryIdx = visibleBoxIndices[idx];
                                            const RVF::VaultEntry* entry = &Vault.Shared.Items[entryIdx];
                                            const auto& card = ViewCache.SharedCards[entryIdx];
                                            ImGui::PushID(("V:" + entry->VaultId).c_str());

                                            const std::string& name = card.DisplayName;
                                            const std::string& desc = card.Description;
                                            const std::string& modName = card.ModName;
                                            const std::string& cat = card.Category;
                                            const bool readyLive = card.ReadyLive;
                                            const bool staged = StagedWithdrawIds.contains(entry->VaultId);
                                            const bool stagedTrash = StagedTrashVaultIds.contains(entry->VaultId);
                                            const bool inMulti = SelectedVaultIds.contains(entry->VaultId);
                                            const bool selected = inMulti || (Details.Valid && Details.FromVault && Details.SelectedKey == entry->VaultId);
                                            QueuePlacardIcon(card.IconPath);
                                            const Json& placardRow = card.PlacardRow;

                                            const bool clicked = ImGui::InvisibleButton("##vault-placard", {cardW, cardH}, ImGuiButtonFlags_EnableNav);
#if defined(HELPY_PREVIEW)
                    HelpyPreviewHooks::Navigation["Card"+entry->VaultId]={a.x,a.y,b.x,b.y};
#endif
                                            const bool hovered = ImGui::IsItemHovered();

                                            ItemGridPicker::DrawPlacard(placardRow, a, b, selected && !staged && !stagedTrash, hovered, vaultFooterInset);
                                            markCard(draw,a,b,draggingVaultItem && dragIdsNow.contains(entry->VaultId),staged,stagedTrash,Transfer::Withdraw);
                                            const bool checkHovered = showVaultChecks && ItemGridPicker::SelectionCheck(
                                                {a.x + theme.X(6), b.y - theme.Y(42) + std::max(0.0f, (theme.Y(42) - ImGui::GetFrameHeight()) * 0.5f)},
                                                inMulti);

                                            if (clicked) {
                                                const bool shift = ImGui::GetIO().KeyShift;
                                                const bool additive = ImGui::GetIO().KeyCtrl || MultiSelectMode || checkHovered;
                                                if (shift && !LastClickedVaultId.empty()) {
                                                    std::size_t aPos = idx, bPos = idx;
                                                    for (std::size_t k = 0; k < visibleBoxIndices.size(); ++k) {
                                                        if (Vault.Shared.Items[visibleBoxIndices[k]].VaultId == LastClickedVaultId) { aPos = k; break; }
                                                    }
                                                    if (aPos > bPos) std::swap(aPos, bPos);
                                                    for (std::size_t k = aPos; k <= bPos; ++k) SelectedVaultIds.insert(Vault.Shared.Items[visibleBoxIndices[k]].VaultId);
                                                } else if (additive) {
                                                    if (inMulti) SelectedVaultIds.erase(entry->VaultId);
                                                    else SelectedVaultIds.insert(entry->VaultId);
                                                    LastClickedVaultId = entry->VaultId;
                                                } else {
                                                    SelectedVaultIds.clear();
                                                    SelectedVaultIds.insert(entry->VaultId);
                                                    LastClickedVaultId = entry->VaultId;
                                                }
                                                SelectVaultDetails(*entry);
                                            }

                                            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
                                                && !busy && !leftReadOnly && (!livePlayer || readyLive)) {
                                                StagedTrashVaultIds.erase(entry->VaultId);
                                                if (staged) StagedWithdrawIds.erase(entry->VaultId);
                                                else StagedWithdrawIds.insert(entry->VaultId);
                                                SelectVaultDetails(*entry);
                                            }

                                            DrawCountOverlay(draw, a, cardW, entry->Count);
                                            if (stagedTrash) {
                                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Trash",
                                                    ImGui::GetColorU32(theme.error), ImGui::GetColorU32(theme.onAccent));
                                            } else if (staged) {
                                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "<- Claim",
                                                    ImGui::GetColorU32(TransferColor(Transfer::Withdraw)), ImGui::GetColorU32(theme.onAccent));
                                            } else if (Online && !readyLive && !CatalogByPath.empty() && cardW > theme.X(114)) {
                                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Unverified",
                                                    ImGui::GetColorU32(theme.panel), ImGui::GetColorU32(theme.warning));
                                            } else if (!entry->CustomTags.empty()) {
                                                std::string tagLbl = "#" + entry->CustomTags.front();
                                                if (tagLbl.size() > 11) tagLbl = tagLbl.substr(0, 10) + "..";
                                                if (entry->CustomTags.size() > 1) tagLbl += " +" + std::to_string(entry->CustomTags.size() - 1);
                                                DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, tagLbl.c_str(),
                                                    ImGui::GetColorU32(ImVec4(theme.accent.x, theme.accent.y, theme.accent.z, 0.28f)),
                                                    ImGui::GetColorU32(theme.text));
                                            }

                                            // IMPORTANT: Drag source + swap target MUST run immediately after InvisibleButton!
                                            if (!busy && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                                                std::vector<std::string> dragIds;
                                                if (SelectedVaultIds.size() > 1 && SelectedVaultIds.contains(entry->VaultId)) {
                                                    for (const auto& ve : Vault.Items) {
                                                        if (SelectedVaultIds.contains(ve.VaultId)) dragIds.push_back(ve.VaultId);
                                                    }
                                                }
                                                if (dragIds.empty()) dragIds.push_back(entry->VaultId);
                                                const std::string packed = PackDragIds(dragIds);
                                                ImGui::SetDragDropPayload("RV_VAULT_ITEM", packed.c_str(), packed.size() + 1);
                                                if (dragIds.size() > 1) {
                                                    const std::string tip = std::to_string(dragIds.size()) + " Vault items selected";
                                                    ItemGridPicker::HeldItem(placardRow, tip.c_str());
                                                } else {
                                                    ItemGridPicker::HeldItem(placardRow, "Vault Item");
                                                }
                                                ImGui::EndDragDropSource();
                                            }
                                            if (!busy && ImGui::BeginDragDropTarget()) {
                                                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM")) {
                                                    const auto ids = UnpackDragIds(payload);
                                                    if (ids.size() == 1) {
                                                        pendingMoveVaultId = ids.front();
                                                        pendingMoveBox = entry->Box;
                                                        pendingMoveSlot = entry->Slot;
                                                    }
                                                }
                                                ImGui::EndDragDropTarget();
                                            }

                                            if (!busy && ImGui::BeginPopupContextItem("##rv-slot-ctx")) {
                                                if (!SelectedVaultIds.contains(entry->VaultId)) {
                                                    SelectedVaultIds.clear();
                                                    SelectedVaultIds.insert(entry->VaultId);
                                                    LastClickedVaultId = entry->VaultId;
                                                }
                                                SelectVaultDetails(*entry);
                                                std::vector<const RVF::VaultEntry*> targetEntries;
                                                std::vector<const RVF::VaultEntry*> withdrawableEntries;
                                                for (const auto& ve : Vault.Shared.Items) {
                                                    if (SelectedVaultIds.contains(ve.VaultId)) {
                                                        targetEntries.push_back(&ve);
                                                        if (!leftReadOnly && (!livePlayer || IsLiveModLoadedForEntry(ve)))
                                                            withdrawableEntries.push_back(&ve);
                                                    }
                                                }
                                                const bool multiCtx = targetEntries.size() > 1;
                                                if (multiCtx) ImGui::Text("%zu Vault Items Selected", targetEntries.size());
                                                else ImGui::TextUnformatted(name.c_str());
                                                ImGui::Separator();

                                                bool allStagedWit = !withdrawableEntries.empty();
                                                for (const auto* ve : withdrawableEntries) if (!StagedWithdrawIds.contains(ve->VaultId)) { allStagedWit = false; break; }
                                                const std::string witLbl = multiCtx
                                                    ? (allStagedWit ? "Undo Withdraw (" + std::to_string(withdrawableEntries.size()) + ")"
                                                                    : ("Stage " + std::to_string(withdrawableEntries.size()) + " Selected -> " + leftCharName))
                                                    : (staged ? "Undo Withdraw" : ("Stage Withdraw -> " + leftCharName));
                                                if (ImGui::MenuItem(witLbl.c_str(), nullptr, false, !withdrawableEntries.empty())) {
                                                    for (const auto* ve : withdrawableEntries) {
                                                        StagedTrashVaultIds.erase(ve->VaultId);
                                                        if (allStagedWit) StagedWithdrawIds.erase(ve->VaultId);
                                                        else StagedWithdrawIds.insert(ve->VaultId);
                                                    }
                                                }

                                                if (ImGui::BeginMenu("Quantity")) {
                                                    if (ImGui::IsWindowAppearing()) CtxQuantityInput = std::clamp(entry->Count, 1, 10000);
                                                    const int presets[] = {1, 10, 50, 100, 500, 1000, 10000};
                                                    for (int p : presets) {
                                                        const std::string pLbl = (p == 10000) ? "Max (10000)##ctx-q-max" : ("Set \xC3\x97" + std::to_string(p) + "##ctx-q-" + std::to_string(p));
                                                        if (ImGui::MenuItem(pLbl.c_str(), nullptr, !multiCtx && entry->Count == p)) {
                                                            for (const auto* ve : targetEntries) pendingSetQtyVaultIds.push_back(ve->VaultId);
                                                            pendingSetQtyValue = p;
                                                        }
                                                    }
                                                    ImGui::Separator();
                                                    ImGui::SetNextItemWidth(theme.X(100.0f));
                                                    ImGui::InputInt("##ctx-qty-in", &CtxQuantityInput, 1, 10);
                                                    const bool enterQty = ImGui::IsItemDeactivatedAfterEdit();
                                                    CtxQuantityInput = std::clamp(CtxQuantityInput, 1, 10000);
                                                    ImGui::SameLine();
                                                    if (enterQty || ImGui::SmallButton("Set##ctx-qty-set")) {
                                                        for (const auto* ve : targetEntries) pendingSetQtyVaultIds.push_back(ve->VaultId);
                                                        pendingSetQtyValue = CtxQuantityInput;
                                                        ImGui::CloseCurrentPopup();
                                                    }
                                                    ImGui::EndMenu();
                                                }
                                                if (ImGui::BeginMenu("Tags")) {
                                                    if (!allVaultTagCounts.empty()) {
                                                        for (const auto& [tag, cnt] : allVaultTagCounts) {
                                                            const bool has = std::any_of(entry->CustomTags.begin(), entry->CustomTags.end(),
                                                                [&](const std::string& t) { return LowerAscii(t) == LowerAscii(tag); });
                                                            const std::string tLbl = "#" + tag + "##ctx-t-" + tag;
                                                            if (ImGui::MenuItem(tLbl.c_str(), nullptr, has)) {
                                                                if (has) {
                                                                    for (const auto* ve : targetEntries) pendingRemoveTagVaultIds.push_back(ve->VaultId);
                                                                    pendingRemoveTagValue = tag;
                                                                } else {
                                                                    for (const auto* ve : targetEntries) pendingAddTagVaultIds.push_back(ve->VaultId);
                                                                    pendingAddTagValue = tag;
                                                                }
                                                            }
                                                        }
                                                        ImGui::Separator();
                                                    }
                                                    ImGui::SetNextItemWidth(theme.X(140.0f));
                                                    if (HelpyTextInput::InputTextWithHint("##ctx-new-tag", "New tag + Enter...", NewTagInput, sizeof(NewTagInput), ImGuiInputTextFlags_EnterReturnsTrue)) {
                                                        if (NewTagInput[0] != '\0') {
                                                            for (const auto* ve : targetEntries) pendingAddTagVaultIds.push_back(ve->VaultId);
                                                            pendingAddTagValue = NewTagInput;
                                                            NewTagInput[0] = '\0';
                                                            ImGui::CloseCurrentPopup();
                                                        }
                                                    }
                                                    ImGui::EndMenu();
                                                }
                                                if (ImGui::BeginMenu("Move to Box")) {
                                                    for (int bIdx = 0; bIdx < boxCount; ++bIdx) {
                                                        if (bIdx == ActiveVaultBox) continue;
                                                        const std::string bLabel = (bIdx < static_cast<int>(Vault.Shared.BoxNames.size()) && !Vault.Shared.BoxNames[bIdx].empty())
                                                            ? Vault.Shared.BoxNames[bIdx] : ("Box " + std::to_string(bIdx + 1));
                                                        if (ImGui::MenuItem(bLabel.c_str())) {
                                                            for (const auto* ve : targetEntries) pendingBatchMoveVaultIds.push_back(ve->VaultId);
                                                            pendingBatchMoveBox = bIdx;
                                                        }
                                                    }
                                                    if (boxCount < RVF::MaxBoxes) {
                                                        if (boxCount > 1) ImGui::Separator();
                                                        if (ImGui::MenuItem("+ New Box")) {
                                                            for (const auto* ve : targetEntries) pendingBatchMoveVaultIds.push_back(ve->VaultId);
                                                            pendingBatchMoveBox = boxCount;
                                                        }
                                                    }
                                                    ImGui::EndMenu();
                                                }
                                                ImGui::Separator();
                                                if (ImGui::MenuItem("Select All in Box", nullptr, false, !visibleBoxIndices.empty())) {
                                                    for (std::size_t vIdx : visibleBoxIndices) SelectedVaultIds.insert(Vault.Shared.Items[vIdx].VaultId);
                                                }
                                                if (SelectedVaultIds.size() > 1 && ImGui::MenuItem("Clear Selection")) {
                                                    SelectedVaultIds.clear();
                                                    LastClickedVaultId.clear();
                                                }

                                                bool allTrash = !targetEntries.empty();
                                                for (const auto* ve : targetEntries) if (!StagedTrashVaultIds.contains(ve->VaultId)) { allTrash = false; break; }
                                                ImGui::Separator();
                                                ImGui::PushStyleColor(ImGuiCol_Text, theme.error);
                                                const std::string trLbl = multiCtx
                                                    ? (allTrash ? "Undo Trash (" + std::to_string(targetEntries.size()) + ")"
                                                                : ("Move " + std::to_string(targetEntries.size()) + " Selected to Trash"))
                                                    : (stagedTrash ? "Undo Trash" : "Move to Trash");
                                                if (ImGui::MenuItem(trLbl.c_str())) {
                                                    for (const auto* ve : targetEntries) {
                                                        StagedWithdrawIds.erase(ve->VaultId);
                                                        if (allTrash) StagedTrashVaultIds.erase(ve->VaultId);
                                                        else StagedTrashVaultIds.insert(ve->VaultId);
                                                    }
                                                }
                                                if (!multiCtx && ImGui::MenuItem("Delete Immediately...")) {
                                                    PendingDeleteEntry = *entry;
                                                    PendingDeleteOpen = true;
                                                }
                                                ImGui::PopStyleColor();
                                                ImGui::EndPopup();
                                            }

                                            if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                                                ImGui::BeginTooltip();
                                                ImGui::PushTextWrapPos(theme.X(340.0f));
                                                ImGui::Text("%s  (\xC3\x97%d)", name.c_str(), entry->Count);
                                                ImGui::TextDisabled("%s%s%s",
                                                    cat.c_str(),
                                                    (!cat.empty() && !modName.empty()) ? " · " : "",
                                                    modName.empty() ? "" : ("Mod: " + modName).c_str());
                                                if (!desc.empty()) {
                                                    ImGui::Spacing();
                                                    ImGui::TextWrapped("%s", desc.c_str());
                                                }
                                                if (!entry->CustomTags.empty()) {
                                                    std::string tagLine = "Tags: ";
                                                    for (std::size_t ti = 0; ti < entry->CustomTags.size(); ++ti) {
                                                        if (ti) tagLine += "  ";
                                                        tagLine += "#" + entry->CustomTags[ti];
                                                    }
                                                    ImGui::TextColored(theme.accentHover, "%s", tagLine.c_str());
                                                }
                                                ImGui::TextDisabled("%s · Slot #%d", boxName.c_str(), entry->Slot + 1);
                                                ImGui::Text("Origin: %s (%s)", entry->OriginCharacterName.c_str(), entry->OriginSection.c_str());
                                                if (Online && !readyLive) ImGui::TextColored(theme.warning, "Unverified in the item catalog");
                                                ImGui::TextDisabled("Ctrl/Shift-click to multi-select · Drag to Character or Trash · Right-click for actions");
                                                ImGui::PopTextWrapPos();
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
                            if (const auto* payload = ImGui::AcceptDragDropPayload("RV_DEPOSIT", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                                for (const auto& lkey : UnpackDragIds(payload)) {
                                    StagedTrashLeftKeys.erase(lkey);
                                    StagedDepositKeys.insert(lkey);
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
                    ImGui::TextDisabled("Manual recovery mode: removed mod items, skills, unlocks, and world buildings stay archived here until you manually Restore or Delete them.");

                    VaultFilters();
                    const std::string qRec = LowerAscii(RightSearch);
                    const std::string wantedTagLow = VaultTagFilter=="All" ? std::string{} : LowerAscii(VaultTagFilter);

                    if (ImGui::BeginChild("##rv-recovery-list", {0, 0}, false)) {
                        ImGui::TextDisabled("Recovered Mod Items & Rescued Loadout Gear (%zu)", Vault.RecoveryItems.size());

                        std::vector<std::size_t> visibleRecIdx;
                        visibleRecIdx.reserve(Vault.RecoveryItems.size());
                        for (std::size_t i = 0; i < Vault.RecoveryItems.size(); ++i) {
                            if (!MatchesState(ViewCache.RecoveryCards[i],Vault.RecoveryItems[i].VaultId)
                                || !MatchesCachedVaultFilters(ViewCache.RecoveryCards[i],qRec,wantedTagLow)) continue;
                            visibleRecIdx.push_back(i);
                        }

                        if (visibleRecIdx.empty()) {
                            ImGui::TextDisabled("%s", Vault.RecoveryItems.empty() ? "No items awaiting recovery." : "No matches. Try clearing the filters.");
                        } else {
                            const float gap = ImGui::GetStyle().ItemSpacing.x;
                            const float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
                            const int cols = ItemBayLayout::Columns(availW, theme.X(theme.gridMinCardWidth), gap, theme.itemGridColumns);
                            const float cardW = std::max(1.0f, (availW - gap * (cols - 1)) / cols);
                            const float cardH = theme.Y(theme.gridCardHeight);
                            const float recRowH = cardH + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
                            auto* draw = ImGui::GetWindowDrawList();

                            ImGuiListClipper clip;
                            clip.Begin(static_cast<int>((visibleRecIdx.size() + cols - 1) / cols), recRowH);
                            while (clip.Step()) {
                                for (int line = clip.DisplayStart; line < clip.DisplayEnd; ++line) {
                                    for (int col = 0; col < cols; ++col) {
                                        const std::size_t idx = static_cast<std::size_t>(line) * cols + col;
                                        if (idx >= visibleRecIdx.size()) break;
                                        const std::size_t recIdx = visibleRecIdx[idx];
                                        const auto& entry = Vault.RecoveryItems[recIdx];
                                        const auto& card = ViewCache.RecoveryCards[recIdx];
                                        if (col) ImGui::SameLine();
                                        ImGui::BeginGroup();
                                        ImGui::PushID(("REC:" + entry.VaultId).c_str());

                                        const std::string& name = card.DisplayName;
                                        const std::string& desc = card.Description;
                                        const std::string& modName = card.ModName;
                                        const std::string& cat = card.Category;
                                        const bool readyLive = card.ReadyLive;
                                        const bool staged = StagedWithdrawIds.contains(entry.VaultId);
                                        const bool stagedTrash = StagedTrashVaultIds.contains(entry.VaultId);
                                        const bool inMulti = SelectedVaultIds.contains(entry.VaultId);
                                        const bool selected = inMulti || (Details.Valid && Details.FromVault && Details.SelectedKey == entry.VaultId);
                                        const bool showRecChecks = MultiSelectMode || SelectedVaultIds.size() > 1;
                                        const float recFooterInset = showRecChecks ? (ImGui::GetFrameHeight() + theme.X(12.0f)) : 0.0f;
                                        QueuePlacardIcon(card.IconPath);
                                        const Json& placardRow = card.PlacardRow;

                                const ImVec2 a = ImGui::GetCursorScreenPos();
                                const ImVec2 b(a.x + cardW, a.y + cardH);
                                const bool clicked = ImGui::InvisibleButton("##rec-placard", {cardW, cardH}, ImGuiButtonFlags_EnableNav);
                                const bool hovered = ImGui::IsItemHovered();

                                ItemGridPicker::DrawPlacard(placardRow, a, b, selected && !staged && !stagedTrash, hovered, recFooterInset);
                                markCard(draw,a,b,draggingVaultItem && dragIdsNow.contains(entry.VaultId),staged,stagedTrash,Transfer::Withdraw);
                                const bool checkHovered = showRecChecks && ItemGridPicker::SelectionCheck(
                                    {a.x + theme.X(6), b.y - theme.Y(42) + std::max(0.0f, (theme.Y(42) - ImGui::GetFrameHeight()) * 0.5f)},
                                    inMulti);

                                if (clicked) {
                                    const bool shift = ImGui::GetIO().KeyShift;
                                    const bool additive = ImGui::GetIO().KeyCtrl || MultiSelectMode || checkHovered;
                                    if (shift && !LastClickedVaultId.empty()) {
                                        std::size_t aPos = idx, bPos = idx;
                                        for (std::size_t k = 0; k < visibleRecIdx.size(); ++k) {
                                            if (Vault.RecoveryItems[visibleRecIdx[k]].VaultId == LastClickedVaultId) { aPos = k; break; }
                                        }
                                        if (aPos > bPos) std::swap(aPos, bPos);
                                        for (std::size_t k = aPos; k <= bPos; ++k) SelectedVaultIds.insert(Vault.RecoveryItems[visibleRecIdx[k]].VaultId);
                                    } else if (additive) {
                                        if (inMulti) SelectedVaultIds.erase(entry.VaultId);
                                        else SelectedVaultIds.insert(entry.VaultId);
                                        LastClickedVaultId = entry.VaultId;
                                    } else {
                                        SelectedVaultIds.clear();
                                        SelectedVaultIds.insert(entry.VaultId);
                                        LastClickedVaultId = entry.VaultId;
                                    }
                                    SelectVaultDetails(entry);
                                }
                                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
                                    && !busy && !leftReadOnly && (!livePlayer || readyLive)) {
                                    StagedTrashVaultIds.erase(entry.VaultId);
                                    if (staged) StagedWithdrawIds.erase(entry.VaultId);
                                    else StagedWithdrawIds.insert(entry.VaultId);
                                    SelectVaultDetails(entry);
                                }

                                DrawCountOverlay(draw, a, cardW, entry.Count);
                                if (stagedTrash) {
                                    DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Trash",
                                        ImGui::GetColorU32(theme.error), ImGui::GetColorU32(theme.onAccent));
                                } else if (staged) {
                                    DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "<- Claim",
                                        ImGui::GetColorU32(TransferColor(Transfer::Withdraw)), ImGui::GetColorU32(theme.onAccent));
                                } else if (Online && !readyLive && !CatalogByPath.empty() && cardW > theme.X(114)) {
                                    DrawBadgePill(draw, {a.x + theme.X(6), a.y + theme.Y(6)}, "Unverified",
                                        ImGui::GetColorU32(theme.panel), ImGui::GetColorU32(theme.warning));
                                }

                                // Drag source MUST run immediately after InvisibleButton (BEFORE context menu / tooltip / buttons!)
                                if (!busy
                                    && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                                    std::vector<std::string> dragIds;
                                    if (SelectedVaultIds.size() > 1 && SelectedVaultIds.contains(entry.VaultId)) {
                                        for (const auto& re : Vault.RecoveryItems) {
                                            if (SelectedVaultIds.contains(re.VaultId)) dragIds.push_back(re.VaultId);
                                        }
                                    }
                                    if (dragIds.empty()) dragIds.push_back(entry.VaultId);
                                    const std::string packed = PackDragIds(dragIds);
                                    ImGui::SetDragDropPayload("RV_VAULT_ITEM", packed.c_str(), packed.size() + 1);
                                    if (dragIds.size() > 1) {
                                        const std::string tip = std::to_string(dragIds.size()) + " Recovered items selected";
                                        ItemGridPicker::HeldItem(placardRow, tip.c_str());
                                    } else {
                                        ItemGridPicker::HeldItem(placardRow, "Recovered Item");
                                    }
                                    ImGui::EndDragDropSource();
                                }

                                if (!busy && ImGui::BeginPopupContextItem("##rv-rec-ctx")) {
                                    if (!SelectedVaultIds.contains(entry.VaultId)) {
                                        SelectedVaultIds.clear();
                                        SelectedVaultIds.insert(entry.VaultId);
                                        LastClickedVaultId = entry.VaultId;
                                    }
                                    SelectVaultDetails(entry);
                                    std::vector<const RVF::VaultEntry*> targetRecs;
                                    for (const auto& re : Vault.RecoveryItems) {
                                        if (SelectedVaultIds.contains(re.VaultId)) targetRecs.push_back(&re);
                                    }
                                    const bool multiRec = targetRecs.size() > 1;
                                    if (multiRec) ImGui::Text("%zu Recovery Items Selected", targetRecs.size());
                                    else ImGui::TextUnformatted(name.c_str());
                                    if (!multiRec && !modName.empty()) ImGui::TextDisabled("Mod: %s", modName.c_str());
                                    ImGui::Separator();
                                    const bool canWithdraw = !leftReadOnly && (!livePlayer || readyLive);
                                    if (ImGui::MenuItem(staged ? "Undo Claim" : ("Stage Claim -> " + leftCharName).c_str(), nullptr, false, canWithdraw)) {
                                        for (const auto* re : targetRecs) {
                                            if (!livePlayer || IsLiveModLoadedForEntry(*re)) {
                                                StagedTrashVaultIds.erase(re->VaultId);
                                                if (staged) StagedWithdrawIds.erase(re->VaultId);
                                                else StagedWithdrawIds.insert(re->VaultId);
                                            }
                                        }
                                    }
                                    const std::string moveLbl = multiRec
                                        ? ("Move " + std::to_string(targetRecs.size()) + " Selected to Vault Box " + std::to_string(ActiveVaultBox + 1))
                                        : ("Move to Vault Box " + std::to_string(ActiveVaultBox + 1));
                                    if (ImGui::MenuItem(moveLbl.c_str())) {
                                        for (const auto* re : targetRecs) pendingRecoveryToVaultIds.push_back(re->VaultId);
                                    }
                                    ImGui::Separator();
                                    ImGui::PushStyleColor(ImGuiCol_Text, theme.error);
                                    const std::string recTrashLbl = multiRec
                                        ? ("Move " + std::to_string(targetRecs.size()) + " Selected to Trash")
                                        : (stagedTrash ? "Undo Trash" : "Move to Trash");
                                    if (ImGui::MenuItem(recTrashLbl.c_str())) {
                                        for (const auto* re : targetRecs) {
                                            StagedWithdrawIds.erase(re->VaultId);
                                            if (stagedTrash && !multiRec) StagedTrashVaultIds.erase(re->VaultId);
                                            else StagedTrashVaultIds.insert(re->VaultId);
                                        }
                                    }
                                    if (!multiRec && ImGui::MenuItem("Delete Immediately...")) {
                                        PendingDeleteEntry = entry;
                                        PendingDeleteOpen = true;
                                    }
                                    ImGui::PopStyleColor();
                                    ImGui::EndPopup();
                                }

                                if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                                    ImGui::BeginTooltip();
                                    ImGui::PushTextWrapPos(theme.X(340.0f));
                                    ImGui::Text("%s  (\xC3\x97%d)", name.c_str(), entry.Count);
                                    ImGui::TextDisabled("%s%s%s",
                                        cat.c_str(),
                                        (!cat.empty() && !modName.empty()) ? " · " : "",
                                        modName.empty() ? "" : ("Mod: " + modName).c_str());
                                    if (!desc.empty()) {
                                        ImGui::Spacing();
                                        ImGui::TextWrapped("%s", desc.c_str());
                                    }
                                    ImGui::Text("Origin: %s (%s)", entry.OriginCharacterName.c_str(), entry.OriginSection.c_str());
                                    if (Online && !readyLive) ImGui::TextColored(theme.warning, "Re-enable its mod to claim live, or move to Vault");
                                    else ImGui::TextDisabled("Drag left to claim · Drag to Trash · Right-click for actions");
                                    ImGui::PopTextWrapPos();
                                    ImGui::EndTooltip();
                                }

                                ImGui::BeginDisabled(busy);
                                const std::string toBoxLbl = "-> Box " + std::to_string(ActiveVaultBox + 1) + "##to-box";
                                if (ImGui::Button(toBoxLbl.c_str(), {cardW, 0})) {
                                    pendingRecoveryToVaultIds.push_back(entry.VaultId);
                                }
                                ImGui::EndDisabled();

                                        ImGui::PopID();
                                        ImGui::EndGroup();
                                    }
                                }
                            }
                        }

                        // Kept Skills, Unlocks, Recipes, Journals, Spells, Quests, and World Buildings
                        ImGui::Spacing();
                        ImGui::Separator();
                        std::size_t keptSkillCount = 0, keptProgressCount = 0, keptWorldCount = 0;
                        for (const auto& c : Vault.RSSavesSnapshot.Characters) { keptSkillCount += c.Skills.size(); keptProgressCount += c.ProgressTotal(); }
                        for (const auto& w : Vault.RSSavesSnapshot.WorldBuildings) keptWorldCount += w.PieceCount;
                        ImGui::Text("RSSaves Kept Records (%zu skills, %zu unlocks, %zu world buildings)",
                            keptSkillCount, keptProgressCount, keptWorldCount);
                        ImGui::TextDisabled("Archived by RSSaves when a mod is removed (never auto-reinjected). Choose Restore to put back into your save, or Delete permanently:");

                        struct PendingKeptAction {
                            enum class Kind {
                                None,
                                DeleteProgressEntry, DeleteProgressSection, DeleteProgressAll, DeleteSkill, DeleteWorldBuildings,
                                RestoreProgressEntry, RestoreProgressSection, RestoreProgressAll, RestoreSkill, RestoreAllSkills, RestoreWorldBuildings
                            } ActionKind = Kind::None;
                            std::string Guid;
                            std::string CharacterName;
                            std::string Section;
                            std::string Key;
                        };
                        PendingKeptAction pendingKeptAction;

                        if (keptSkillCount == 0 && keptProgressCount == 0 && keptWorldCount == 0) {
                            ImGui::TextDisabled("  No kept skills, unlocks, or world buildings are waiting.");
                        } else {
                            for (const auto& c : Vault.RSSavesSnapshot.Characters) {
                                if (c.Skills.empty() && c.ProgressTotal() == 0) continue;
                                ImGui::PushID(c.Guid.c_str());
                                const std::string charHeader = c.DisplayName + "  (" + std::to_string(c.Skills.size())
                                    + " skill(s), " + std::to_string(c.ProgressTotal()) + " unlock(s))###kept-char";
                                const bool charOpen = ImGui::TreeNodeEx(charHeader.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
                                if (charOpen) {
                                    // Restore / Clear all kept progress for this character
                                    if (c.ProgressTotal() > 0) {
                                        ImGui::BeginDisabled(busy || !GameStopped);
                                        if (ImGui::SmallButton("Restore All Unlocks##all")) {
                                            pendingKeptAction = {PendingKeptAction::Kind::RestoreProgressAll, c.Guid, c.DisplayName, {}, {}};
                                        }
                                        ImGui::EndDisabled();
                                        if (!GameStopped && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                                            HelpyImGuiTheme::Tooltip("Close Dragonwilds before restoring kept unlocks directly into your save.");
                                        ImGui::SameLine();
                                        const std::string clearAllConfirmKey = "all|" + c.Guid;
                                        const bool armed = (PendingKeptDeleteConfirm == clearAllConfirmKey);
                                        ImGui::PushStyleColor(ImGuiCol_Button, armed ? ImVec4(0.68f, 0.18f, 0.18f, 1.0f) : ImVec4(0.32f, 0.16f, 0.16f, 1.0f));
                                        if (ImGui::SmallButton(armed ? "Confirm Clear All Unlocks##all" : "Clear All Unlocks##all")) {
                                            if (armed) {
                                                pendingKeptAction = {PendingKeptAction::Kind::DeleteProgressAll, c.Guid, c.DisplayName, {}, {}};
                                                PendingKeptDeleteConfirm.clear();
                                            } else {
                                                PendingKeptDeleteConfirm = clearAllConfirmKey;
                                            }
                                        }
                                        ImGui::PopStyleColor();
                                        if (armed) {
                                            ImGui::SameLine();
                                            if (ImGui::SmallButton("Cancel##all")) PendingKeptDeleteConfirm.clear();
                                        }
                                    }

                                    // Kept Skills
                                    if (!c.Skills.empty()) {
                                        const std::string skillHdr = "Kept Skills (" + std::to_string(c.Skills.size()) + ")###kept-skills";
                                        if (ImGui::TreeNodeEx(skillHdr.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                                            ImGui::BeginDisabled(busy || !GameStopped);
                                            if (ImGui::SmallButton("Restore All Skills##skall")) {
                                                pendingKeptAction = {PendingKeptAction::Kind::RestoreAllSkills, c.Guid, c.DisplayName, "Skills", {}};
                                            }
                                            ImGui::EndDisabled();
                                            for (const auto& [skillId, xp] : c.Skills) {
                                                ImGui::PushID(skillId.c_str());
                                                const std::string confirmKey = "skill|" + c.Guid + "|" + skillId;
                                                const bool armed = (PendingKeptDeleteConfirm == confirmKey);
                                                ImGui::Text("%s  (XP: %lld)", skillId.c_str(), static_cast<long long>(xp));
                                                ImGui::SameLine();
                                                if (ImGui::SmallButton("Copy##sk")) ImGui::SetClipboardText(skillId.c_str());
                                                ImGui::SameLine();
                                                ImGui::BeginDisabled(busy || !GameStopped);
                                                if (ImGui::SmallButton("Restore##sk")) {
                                                    pendingKeptAction = {PendingKeptAction::Kind::RestoreSkill, c.Guid, c.DisplayName, "Skills", skillId};
                                                }
                                                ImGui::EndDisabled();
                                                ImGui::SameLine();
                                                ImGui::PushStyleColor(ImGuiCol_Button, armed ? ImVec4(0.68f, 0.18f, 0.18f, 1.0f) : ImVec4(0.32f, 0.16f, 0.16f, 1.0f));
                                                if (ImGui::SmallButton(armed ? "Confirm##sk" : "Delete##sk")) {
                                                    if (armed) {
                                                        pendingKeptAction = {PendingKeptAction::Kind::DeleteSkill, c.Guid, c.DisplayName, "Skills", skillId};
                                                        PendingKeptDeleteConfirm.clear();
                                                    } else {
                                                        PendingKeptDeleteConfirm = confirmKey;
                                                    }
                                                }
                                                ImGui::PopStyleColor();
                                                if (armed) {
                                                    ImGui::SameLine();
                                                    if (ImGui::SmallButton("Cancel##sk")) PendingKeptDeleteConfirm.clear();
                                                }
                                                ImGui::PopID();
                                            }
                                            ImGui::TreePop();
                                        }
                                    }

                                    // Kept Progress grouped by section (SpellsUnlocked, SelectedSpells, RecipesUnlocked, BuildingsUnlocked, etc.)
                                    if (c.Progress.is_object()) {
                                        for (const auto& [sectionName, arr] : c.Progress.items()) {
                                            if (!arr.is_array() || arr.empty()) continue;
                                            ImGui::PushID(sectionName.c_str());
                                            const std::string secHdr = sectionName + " (" + std::to_string(arr.size()) + ")###kept-sec";
                                            const bool secOpen = ImGui::TreeNodeEx(secHdr.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                                            if (secOpen) {
                                                ImGui::BeginDisabled(busy || !GameStopped);
                                                if (ImGui::SmallButton("Restore Section##sec")) {
                                                    pendingKeptAction = {PendingKeptAction::Kind::RestoreProgressSection, c.Guid, c.DisplayName, sectionName, {}};
                                                }
                                                ImGui::EndDisabled();
                                                ImGui::SameLine();
                                                const std::string secConfirmKey = "sec|" + c.Guid + "|" + sectionName;
                                                const bool secArmed = (PendingKeptDeleteConfirm == secConfirmKey);
                                                ImGui::PushStyleColor(ImGuiCol_Button, secArmed ? ImVec4(0.68f, 0.18f, 0.18f, 1.0f) : ImVec4(0.32f, 0.16f, 0.16f, 1.0f));
                                                if (ImGui::SmallButton(secArmed ? "Confirm Clear Section##sec" : "Clear Section##sec")) {
                                                    if (secArmed) {
                                                        pendingKeptAction = {PendingKeptAction::Kind::DeleteProgressSection, c.Guid, c.DisplayName, sectionName, {}};
                                                        PendingKeptDeleteConfirm.clear();
                                                    } else {
                                                        PendingKeptDeleteConfirm = secConfirmKey;
                                                    }
                                                }
                                                ImGui::PopStyleColor();
                                                if (secArmed) {
                                                    ImGui::SameLine();
                                                    if (ImGui::SmallButton("Cancel##sec")) PendingKeptDeleteConfirm.clear();
                                                }

                                                int rowIdx = 0;
                                                for (const auto& el : arr) {
                                                    ImGui::PushID(rowIdx++);
                                                    const std::string rawKey = el.is_string() ? el.get<std::string>() : el.dump();
                                                    std::string displayLabel = rawKey;
                                                    std::string lookupId = el.is_string() ? el.get<std::string>() : std::string{};
                                                    if (el.is_object()) {
                                                        for (const char* k : {"SpellData", "SpellID", "PersistenceID", "QuestData", "JournalData", "ItemData"}) {
                                                            if (el.contains(k) && el[k].is_string()) { lookupId = el[k].get<std::string>(); break; }
                                                        }
                                                    }
                                                    std::string resolvedName, resolvedMod;
                                                    if (!lookupId.empty()) {
                                                        if (const auto it = PersistenceCatalog.find(lookupId); it != PersistenceCatalog.end()) {
                                                            resolvedName = it->second.Name;
                                                            resolvedMod = it->second.ModName;
                                                        }
                                                    }
                                                    if (!resolvedName.empty()) {
                                                        ImGui::Text("%s", resolvedName.c_str());
                                                        ImGui::SameLine();
                                                        ImGui::TextDisabled("(%s%s%s)",
                                                            lookupId.c_str(),
                                                            resolvedMod.empty() ? "" : " · ",
                                                            resolvedMod.c_str());
                                                    } else {
                                                        ImGui::Text("%s", displayLabel.c_str());
                                                        ImGui::SameLine();
                                                        ImGui::TextColored(theme.warning, "<Unknown mod (unindexed ID)>");
                                                    }
                                                    ImGui::SameLine();
                                                    if (ImGui::SmallButton("Copy##row")) ImGui::SetClipboardText(lookupId.empty() ? rawKey.c_str() : lookupId.c_str());
                                                    ImGui::SameLine();
                                                    ImGui::BeginDisabled(busy || !GameStopped);
                                                    if (ImGui::SmallButton("Restore##row")) {
                                                        pendingKeptAction = {PendingKeptAction::Kind::RestoreProgressEntry, c.Guid, c.DisplayName, sectionName, rawKey};
                                                    }
                                                    ImGui::EndDisabled();
                                                    ImGui::SameLine();
                                                    const std::string rowConfirmKey = "row|" + c.Guid + "|" + sectionName + "|" + rawKey;
                                                    const bool rowArmed = (PendingKeptDeleteConfirm == rowConfirmKey);
                                                    ImGui::PushStyleColor(ImGuiCol_Button, rowArmed ? ImVec4(0.68f, 0.18f, 0.18f, 1.0f) : ImVec4(0.32f, 0.16f, 0.16f, 1.0f));
                                                    if (ImGui::SmallButton(rowArmed ? "Confirm##row" : "Delete##row")) {
                                                        if (rowArmed) {
                                                            pendingKeptAction = {PendingKeptAction::Kind::DeleteProgressEntry, c.Guid, c.DisplayName, sectionName, rawKey};
                                                            PendingKeptDeleteConfirm.clear();
                                                        } else {
                                                            PendingKeptDeleteConfirm = rowConfirmKey;
                                                        }
                                                    }
                                                    ImGui::PopStyleColor();
                                                    if (rowArmed) {
                                                        ImGui::SameLine();
                                                        if (ImGui::SmallButton("Cancel##row")) PendingKeptDeleteConfirm.clear();
                                                    }
                                                    ImGui::PopID();
                                                }
                                                ImGui::TreePop();
                                            }
                                            ImGui::PopID();
                                        }
                                    }
                                    ImGui::TreePop();
                                }
                                ImGui::PopID();
                            }

                            if (!Vault.RSSavesSnapshot.WorldBuildings.empty()) {
                                if (ImGui::TreeNodeEx("Kept World Buildings###kept-worlds", ImGuiTreeNodeFlags_DefaultOpen)) {
                                    for (const auto& w : Vault.RSSavesSnapshot.WorldBuildings) {
                                        ImGui::PushID(w.Slot.c_str());
                                        ImGui::Text("World '%s': %zu kept building piece(s)", w.Slot.c_str(), w.PieceCount);
                                        ImGui::SameLine();
                                        ImGui::BeginDisabled(busy || !GameStopped);
                                        if (ImGui::SmallButton("Restore Buildings##wb")) {
                                            pendingKeptAction = {PendingKeptAction::Kind::RestoreWorldBuildings, {}, {}, w.Slot, {}};
                                        }
                                        ImGui::EndDisabled();
                                        ImGui::SameLine();
                                        const std::string wConfirmKey = "world|" + w.Slot;
                                        const bool wArmed = (PendingKeptDeleteConfirm == wConfirmKey);
                                        ImGui::PushStyleColor(ImGuiCol_Button, wArmed ? ImVec4(0.68f, 0.18f, 0.18f, 1.0f) : ImVec4(0.32f, 0.16f, 0.16f, 1.0f));
                                        if (ImGui::SmallButton(wArmed ? "Confirm##wb" : "Delete##wb")) {
                                            if (wArmed) {
                                                pendingKeptAction = {PendingKeptAction::Kind::DeleteWorldBuildings, {}, {}, w.Slot, {}};
                                                PendingKeptDeleteConfirm.clear();
                                            } else {
                                                PendingKeptDeleteConfirm = wConfirmKey;
                                            }
                                        }
                                        ImGui::PopStyleColor();
                                        if (wArmed) {
                                            ImGui::SameLine();
                                            if (ImGui::SmallButton("Cancel##wb")) PendingKeptDeleteConfirm.clear();
                                        }
                                        ImGui::PopID();
                                    }
                                    ImGui::TreePop();
                                }
                            }
                        }

                        if (pendingKeptAction.ActionKind != PendingKeptAction::Kind::None) {
                            try {
                                std::size_t deletedCount = 0;
                                switch (pendingKeptAction.ActionKind) {
                                    case PendingKeptAction::Kind::DeleteProgressEntry:
                                        deletedCount = PS::RecoveryVault::DeleteKeptProgressEntry(root, pendingKeptAction.Guid, pendingKeptAction.Section, pendingKeptAction.Key);
                                        Status = "Permanently deleted " + std::to_string(deletedCount) + " kept " + pendingKeptAction.Section + " entry from RSSaves (" + pendingKeptAction.CharacterName + ").";
                                        break;
                                    case PendingKeptAction::Kind::DeleteProgressSection:
                                        deletedCount = PS::RecoveryVault::DeleteKeptProgressEntry(root, pendingKeptAction.Guid, pendingKeptAction.Section);
                                        Status = "Permanently cleared " + std::to_string(deletedCount) + " kept " + pendingKeptAction.Section + " entries from RSSaves (" + pendingKeptAction.CharacterName + ").";
                                        break;
                                    case PendingKeptAction::Kind::DeleteProgressAll:
                                        deletedCount = PS::RecoveryVault::DeleteKeptProgressEntry(root, pendingKeptAction.Guid, {});
                                        Status = "Permanently cleared " + std::to_string(deletedCount) + " kept unlock(s) from RSSaves (" + pendingKeptAction.CharacterName + ").";
                                        break;
                                    case PendingKeptAction::Kind::DeleteSkill:
                                        deletedCount = PS::RecoveryVault::DeleteKeptSkill(root, pendingKeptAction.Guid, pendingKeptAction.Key);
                                        Status = "Permanently deleted kept skill '" + pendingKeptAction.Key + "' from RSSaves (" + pendingKeptAction.CharacterName + ").";
                                        break;
                                    case PendingKeptAction::Kind::DeleteWorldBuildings:
                                        if (PS::RecoveryVault::DeleteKeptWorldBuildings(root, pendingKeptAction.Section)) {
                                            Status = "Permanently deleted kept world buildings for '" + pendingKeptAction.Section + "' (backup saved in vault-backups/deleted-kept-buildings).";
                                        }
                                        break;
                                    case PendingKeptAction::Kind::RestoreProgressEntry:
                                        Status = PS::RecoveryVault::RestoreKeptProgressToSave(root, pendingKeptAction.Guid, pendingKeptAction.Section, pendingKeptAction.Key).Summary;
                                        break;
                                    case PendingKeptAction::Kind::RestoreProgressSection:
                                        Status = PS::RecoveryVault::RestoreKeptProgressToSave(root, pendingKeptAction.Guid, pendingKeptAction.Section).Summary;
                                        break;
                                    case PendingKeptAction::Kind::RestoreProgressAll:
                                        Status = PS::RecoveryVault::RestoreKeptProgressToSave(root, pendingKeptAction.Guid).Summary;
                                        break;
                                    case PendingKeptAction::Kind::RestoreSkill:
                                        Status = PS::RecoveryVault::RestoreKeptSkillToSave(root, pendingKeptAction.Guid, pendingKeptAction.Key).Summary;
                                        break;
                                    case PendingKeptAction::Kind::RestoreAllSkills:
                                        Status = PS::RecoveryVault::RestoreKeptSkillToSave(root, pendingKeptAction.Guid).Summary;
                                        break;
                                    case PendingKeptAction::Kind::RestoreWorldBuildings:
                                        Status = PS::RecoveryVault::RestoreKeptWorldBuildingsToSave(root, pendingKeptAction.Section).Summary;
                                        break;
                                    default:
                                        break;
                                }
                                Vault = RVF::LoadUnifiedVault(root);
                                UpdateVaultMtimeCache(root);
                                ++VaultDataRevision;
                            } catch (const std::exception& e) {
                                Status = std::string("Kept record action failed: ") + e.what();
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
                ReloadSharedVaultOnly(root);
                if (Details.Valid && Details.FromVault && Details.SelectedKey == pendingMoveVaultId) {
                    for (const auto& e : Vault.Shared.Items) if (e.VaultId == pendingMoveVaultId) { SelectVaultDetails(e); break; }
                }
                Status = "Moved item to Box " + std::to_string(pendingMoveBox + 1)
                    + ", Slot #" + std::to_string(pendingMoveSlot + 1) + ".";
            }
        } catch (const std::exception& e) {
            Status = std::string("Move failed: ") + e.what();
        }
    }
    if (!pendingBatchMoveVaultIds.empty() && pendingBatchMoveBox >= 0) {
        try {
            const auto moved = RVF::MoveVaultItemsToBox(root, pendingBatchMoveVaultIds, pendingBatchMoveBox, true);
            if (moved > 0) {
                ActiveVaultBox = pendingBatchMoveBox;
                ReloadSharedVaultOnly(root);
                EnsureVaultViewCache();
                Status = "Moved " + std::to_string(moved) + " item(s) to Box " + std::to_string(pendingBatchMoveBox + 1) + ".";
            }
        } catch (const std::exception& e) {
            Status = std::string("Move failed: ") + e.what();
        }
    }
    if (!pendingRecoveryToVaultIds.empty()) {
        std::size_t movedRec = 0;
        int lastBox = ActiveVaultBox;
        for (const auto& wantedId : pendingRecoveryToVaultIds) {
            for (const auto& rec : Vault.RecoveryItems) {
                if (rec.VaultId == wantedId) {
                    try {
                        RVF::VaultEntry enriched = rec;
                        enriched.DisplayName = ResolveDisplayName(rec);
                        enriched.Description = ResolveDescription(rec);
                        enriched.ModName = ResolveModName(rec);
                        enriched.AssetPath = ResolveAssetPath(rec);
                        enriched.IconPath = ResolveIconPath(rec);
                        enriched.LedgerIconFile = RetainVaultIconIfLoaded(root, enriched.IconPath);
                        enriched.Category = ResolveCategory(rec);
                        enriched.GameTags = ResolveGameTags(rec);
                        const auto placed = RVF::MoveRecoveryToVaultBox(root, enriched, ActiveVaultBox, -1);
                        lastBox = placed.Box;
                        ++movedRec;
                    } catch (const std::exception& e) {
                        Status = std::string("Could not move item to Vault: ") + e.what();
                    }
                    break;
                }
            }
        }
        if (movedRec > 0) {
            ActiveVaultBox = lastBox;
            Vault = RVF::LoadUnifiedVault(root);
            UpdateVaultMtimeCache(root);
            ++VaultDataRevision;
            Status = "Moved " + std::to_string(movedRec) + " Recovery item(s) into Vault Box " + std::to_string(lastBox + 1) + ".";
        }
    }
    if (!pendingAddTagVaultIds.empty() && !pendingAddTagValue.empty()) {
        try {
            const auto clean = RVF::NormalizeCustomTag(pendingAddTagValue);
            std::size_t updated = 0;
            for (const auto& vid : pendingAddTagVaultIds) {
                if (!clean.empty() && RVF::AddVaultItemTag(root, vid, clean)) ++updated;
            }
            if (updated > 0) {
                ReloadSharedVaultOnly(root);
                if (Details.Valid && Details.FromVault) {
                    for (const auto& e : Vault.Shared.Items) if (e.VaultId == Details.SelectedKey) { SelectVaultDetails(e); break; }
                }
                Status = "Added tag '#" + clean + "' to " + std::to_string(updated) + " item(s).";
            }
        } catch (const std::exception& e) {
            Status = std::string("Could not add tag: ") + e.what();
        }
    }
    if (!pendingRemoveTagVaultIds.empty() && !pendingRemoveTagValue.empty()) {
        try {
            std::size_t updated = 0;
            for (const auto& vid : pendingRemoveTagVaultIds) {
                if (RVF::RemoveVaultItemTag(root, vid, pendingRemoveTagValue)) ++updated;
            }
            if (updated > 0) {
                ReloadSharedVaultOnly(root);
                if (Details.Valid && Details.FromVault) {
                    for (const auto& e : Vault.Shared.Items) if (e.VaultId == Details.SelectedKey) { SelectVaultDetails(e); break; }
                }
                Status = "Removed tag '#" + pendingRemoveTagValue + "' from " + std::to_string(updated) + " item(s).";
            }
        } catch (const std::exception& e) {
            Status = std::string("Could not remove tag: ") + e.what();
        }
    }
    if (pendingRenameBoxIdx >= 0) {
        try {
            if (RVF::RenameVaultBox(root, pendingRenameBoxIdx, pendingRenameBoxValue)) {
                ReloadSharedVaultOnly(root);
                const std::string newLbl = (pendingRenameBoxIdx < static_cast<int>(Vault.Shared.BoxNames.size()))
                    ? Vault.Shared.BoxNames[static_cast<std::size_t>(pendingRenameBoxIdx)] : "Box";
                Status = "Renamed Box " + std::to_string(pendingRenameBoxIdx + 1) + " to '" + newLbl + "'.";
            }
        } catch (const std::exception& e) {
            Status = std::string("Rename failed: ") + e.what();
        }
    }
    if (!pendingSetQtyVaultIds.empty() && pendingSetQtyValue >= 1) {
        try {
            const int clamped = std::clamp(pendingSetQtyValue, 1, 10000);
            std::size_t updated = 0;
            for (const auto& vid : pendingSetQtyVaultIds) {
                if (RVF::SetVaultItemCount(root, vid, clamped)) ++updated;
            }
            if (updated > 0) {
                ReloadSharedVaultOnly(root);
                if (Details.Valid && Details.FromVault) {
                    for (const auto& e : Vault.Shared.Items) if (e.VaultId == Details.SelectedKey) { SelectVaultDetails(e); InspectorQtyVaultId = e.VaultId; InspectorQtyInput = e.Count; break; }
                }
                Status = "Updated quantity to \xC3\x97" + std::to_string(clamped) + " for " + std::to_string(updated) + " item(s).";
            }
        } catch (const std::exception& e) {
            Status = std::string("Could not update quantity: ") + e.what();
        }
    }

    // ==================== BOTTOM: CENTERED CANCEL / CONFIRM + DRAG-AND-DROP TRASH ZONE + INSPECTOR ====================
    if (HelpyImGuiTheme::BeginPanel("##rv-details-footer", {0, 0}, true, 0, true)) {
        const std::size_t depCount = StagedDepositKeys.size();
        const std::size_t witCount = StagedWithdrawIds.size();
        const std::size_t trashCount = StagedTrashLeftKeys.size() + StagedTrashVaultIds.size();
        const bool hasStaged = depCount > 0 || witCount > 0 || trashCount > 0;
        const bool hasMultiSel = SelectedLeftKeys.size() > 1 || SelectedVaultIds.size() > 1;

        // ---- Row 1: Centered Cancel & Confirm Buttons ----
        std::string confirmSummary;
        if (depCount > 0) confirmSummary += std::to_string(depCount) + " -> Vault";
        if (witCount > 0) {
            if (!confirmSummary.empty()) confirmSummary += ", ";
            confirmSummary += std::to_string(witCount) + " -> " + leftCharName;
        }
        if (trashCount > 0) {
            if (!confirmSummary.empty()) confirmSummary += ", ";
            confirmSummary += std::to_string(trashCount) + " Trash";
        }
        const std::string confirmLabel = hasStaged ? ("Confirm (" + confirmSummary + ")##rv-btn-confirm") : "Confirm##rv-btn-confirm";

        const float btnGap = theme.X(12.0f);
        const float cancelW = theme.X(148.0f);
        const float confirmW = std::max(theme.X(224.0f), ImGui::CalcTextSize(confirmLabel.c_str(), ImGui::FindRenderedTextEnd(confirmLabel.c_str())).x + theme.X(32.0f));
        const float totalActionW = cancelW + btnGap + confirmW;
        const float availFooterW = ImGui::GetContentRegionAvail().x;
        const float startX = ImGui::GetCursorPosX() + std::max(0.0f, (availFooterW - totalActionW) * 0.5f);

        ImGui::SetCursorPosX(startX);
        ImGui::BeginDisabled(busy || (!hasStaged && !hasMultiSel));
        if (HelpyImGuiTheme::SoftButton("Cancel##rv-btn-cancel", {cancelW, 0})) {
            ClearStagedAndSelections();
            Status = "Cleared staged actions and selection.";
        }
        ImGui::EndDisabled();

        ImGui::SameLine(0.0f, btnGap);
        ImGui::BeginDisabled(busy || !hasStaged || vaultLock || (!StagedWithdrawIds.empty() && addLock));
        if (hasStaged) {
            const ImVec4 cCol = (trashCount > 0 && depCount == 0 && witCount == 0)
                ? ImVec4(theme.error.x, theme.error.y, theme.error.z, 0.42f)
                : ImVec4(theme.accent.x, theme.accent.y, theme.accent.z, 0.36f);
            ImGui::PushStyleColor(ImGuiCol_Button, cCol);
        }
        if (HelpyImGuiTheme::SoftButton(confirmLabel.c_str(), {confirmW, 0})) {
            ConfirmTransfer();
        }
        if (hasStaged) ImGui::PopStyleColor();
        ImGui::EndDisabled();

        // ---- Row 2: Centered Drag-and-Drop Trash Zone Directly Underneath ----
        {
            const float trashW = totalActionW;
            const float trashH = theme.Y(32.0f);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (availFooterW - trashW) * 0.5f));
            const ImVec2 tMin = ImGui::GetCursorScreenPos();
            const ImVec2 tMax(tMin.x + trashW, tMin.y + trashH);
            const bool trashClicked = ImGui::InvisibleButton("##rv-trash-dropzone", {trashW, trashH});
#if defined(HELPY_PREVIEW)
            HelpyPreviewHooks::Navigation["VaultTrash"]={tMin.x,tMin.y,tMax.x,tMax.y};
#endif
            const bool trashHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            const bool dragActive = !busy && ((draggingDeposit && canTrashCharacter) || draggingVaultItem);

            for (const auto& card : draggedCards) {
                auto* overlay = ImGui::GetForegroundDrawList();
                overlay->PushClipRect(card.clipMin,card.clipMax,true);
                const auto move = dragActive && trashHovered ? Transfer::Trash :
                    (draggingDeposit ? Transfer::Deposit : Transfer::Withdraw);
                TransferBorder(overlay,card.a,card.b,move);
                overlay->PopClipRect();
            }
            auto* fDraw = ImGui::GetWindowDrawList();
            const ImVec4 fillVec = (dragActive && trashHovered)
                ? ImVec4(theme.error.x, theme.error.y, theme.error.z, 0.30f)
                : (trashCount > 0
                    ? ImVec4(theme.error.x, theme.error.y, theme.error.z, 0.16f)
                    : ImVec4(theme.panel.x, theme.panel.y, theme.panel.z, 0.55f));
            const ImVec4 borderVec = (dragActive || trashCount > 0 || trashHovered)
                ? theme.error
                : theme.border;
            fDraw->AddRectFilled(tMin, tMax, ImGui::GetColorU32(fillVec), theme.X(theme.childRounding));
            fDraw->AddRect(tMin, tMax, ImGui::GetColorU32(borderVec), theme.X(theme.childRounding), 0,
                (dragActive || trashCount > 0) ? theme.X(2.0f) : 1.0f);

            const std::string trashText = trashCount > 0
                ? ("Trash (" + std::to_string(trashCount) + " staged — click Confirm above, or click here to undo)")
                : "Trash  —  Drag & drop inventory or Vault items here";
            const ImVec2 tSz = ImGui::CalcTextSize(trashText.c_str());
            fDraw->AddText(
                {tMin.x + std::max(theme.X(8.0f), (trashW - tSz.x) * 0.5f), tMin.y + (trashH - tSz.y) * 0.5f},
                ImGui::GetColorU32((dragActive || trashCount > 0 || trashHovered) ? theme.error : theme.textDisabled),
                trashText.c_str());

            if (trashClicked && !busy && trashCount > 0) {
                StagedTrashLeftKeys.clear();
                StagedTrashVaultIds.clear();
                Status = "Cleared items staged for Trash.";
            }
            if (!busy && ImGui::BeginDragDropTarget()) {
                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_DEPOSIT", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                    const bool canTrashLeft = canTrashCharacter;
                    if (canTrashLeft) {
                        std::size_t added = 0;
                        for (const auto& lkey : UnpackDragIds(payload)) {
                            StagedDepositKeys.erase(lkey);
                            if (StagedTrashLeftKeys.insert(lkey).second) ++added;
                        }
                        if (added > 0) Status = "Staged " + std::to_string(StagedTrashLeftKeys.size() + StagedTrashVaultIds.size()) + " item(s) for Trash — click Confirm to delete.";
                    } else {
                        Status = "Cannot delete items from a read-only save mirror.";
                    }
                }
                if (const auto* payload = ImGui::AcceptDragDropPayload("RV_VAULT_ITEM", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                    std::size_t added = 0;
                    for (const auto& vid : UnpackDragIds(payload)) {
                        StagedWithdrawIds.erase(vid);
                        if (StagedTrashVaultIds.insert(vid).second) ++added;
                    }
                    if (added > 0) Status = "Staged " + std::to_string(StagedTrashLeftKeys.size() + StagedTrashVaultIds.size()) + " item(s) for Trash — click Confirm to delete.";
                }
                ImGui::EndDragDropTarget();
            }
            if (trashCount || (dragActive && trashHovered)) {
                EnsureVaultViewCache();
                TransferPreview(Transfer::Trash,busy,dragActive && trashHovered ? dragIdsNow : none,draggingDeposit,"Trash");
            }
        }

        ImGui::Separator();

        const RVF::VaultEntry* selectedVaultMatch = nullptr;
        if (Details.Valid && Details.FromVault && !Details.SelectedKey.empty()) {
            for (const auto& e : Vault.Items) if (e.VaultId == Details.SelectedKey) { selectedVaultMatch = &e; break; }
        }

        if (Details.Valid) {
            const int durPct = static_cast<int>(Details.Durability * 100.0 + 0.5);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Item: %s   (\xC3\x97%d, %d%% durability)%s%s   [%s]",
                Details.DisplayName.c_str(), Details.Count, durPct,
                Details.Category.empty() ? "" : ("   |   " + Details.Category).c_str(),
                Details.ModName.empty() ? "" : ("   |   Mod: " + Details.ModName).c_str(),
                Details.Readiness.c_str());

            if (!Details.SelectedKey.empty()) {
                const bool isStagedNow = Details.FromVault
                    ? StagedWithdrawIds.contains(Details.SelectedKey)
                    : StagedDepositKeys.contains(Details.SelectedKey);
                bool canStage = !busy;
                if (Details.FromVault) {
                    canStage = canStage && !leftReadOnly;
                    if (canStage && livePlayer) {
                        canStage = selectedVaultMatch && IsLiveModLoadedForEntry(*selectedVaultMatch);
                    }
                } else {
                    canStage = canStage && Details.CanStageSelected;
                }
                ImGui::BeginDisabled(!canStage);
                const std::string stageBtn = Details.FromVault
                    ? (isStagedNow ? "Undo Withdraw" : ("Stage -> " + leftCharName))
                    : (isStagedNow ? "Undo Deposit" : "Stage -> Vault");
                if (ImGui::SmallButton(stageBtn.c_str())) {
                    if (Details.FromVault) {
                        StagedTrashVaultIds.erase(Details.SelectedKey);
                        if (isStagedNow) StagedWithdrawIds.erase(Details.SelectedKey);
                        else StagedWithdrawIds.insert(Details.SelectedKey);
                    } else {
                        StagedTrashLeftKeys.erase(Details.SelectedKey);
                        if (isStagedNow) StagedDepositKeys.erase(Details.SelectedKey);
                        else StagedDepositKeys.insert(Details.SelectedKey);
                    }
                }
                ImGui::EndDisabled();

                if (selectedVaultMatch && Details.IsSharedVault) {
                    if (InspectorQtyVaultId != selectedVaultMatch->VaultId) {
                        InspectorQtyVaultId = selectedVaultMatch->VaultId;
                        InspectorQtyInput = std::clamp(selectedVaultMatch->Count, 1, 10000);
                    }
                    ImGui::SameLine();
                    ImGui::BeginDisabled(busy);
                    ImGui::TextDisabled("Qty:");
                    ImGui::SameLine(0.0f, theme.X(4.0f));
                    int applyQty = 0;
                    if (ImGui::SmallButton("-##rv-det-qminus") && InspectorQtyInput > 1) {
                        InspectorQtyInput = std::clamp(InspectorQtyInput - 1, 1, 10000);
                        applyQty = InspectorQtyInput;
                    }
                    ImGui::SameLine(0.0f, theme.X(2.0f));
                    ImGui::SetNextItemWidth(theme.X(68.0f));
                    ImGui::InputInt("##rv-det-qty", &InspectorQtyInput, 0, 0);
                    const bool enterQty = ImGui::IsItemDeactivatedAfterEdit();
                    InspectorQtyInput = std::clamp(InspectorQtyInput, 1, 10000);
                    if (enterQty) applyQty = InspectorQtyInput;
                    ImGui::SameLine(0.0f, theme.X(2.0f));
                    if (ImGui::SmallButton("+##rv-det-qplus") && InspectorQtyInput < 10000) {
                        InspectorQtyInput = std::clamp(InspectorQtyInput + 1, 1, 10000);
                        applyQty = InspectorQtyInput;
                    }
                    ImGui::SameLine(0.0f, theme.X(4.0f));
                    if (ImGui::SmallButton("Set##rv-det-qset")) applyQty = InspectorQtyInput;
                    ImGui::EndDisabled();
                    if (applyQty >= 1 && applyQty != selectedVaultMatch->Count) {
                        try {
                            const std::string qVid = selectedVaultMatch->VaultId;
                            if (RVF::SetVaultItemCount(root, qVid, applyQty)) {
                                ReloadSharedVaultOnly(root);
                                selectedVaultMatch = nullptr;
                                for (const auto& e : Vault.Items) {
                                    if (e.VaultId == qVid) { selectedVaultMatch = &e; SelectVaultDetails(e); InspectorQtyInput = e.Count; break; }
                                }
                                Status = "Updated quantity to \xC3\x97" + std::to_string(applyQty) + ".";
                            }
                        } catch (const std::exception& e) { Status = e.what(); }
                    }
                }
                if (selectedVaultMatch && Details.IsSharedVault && Vault.Shared.BoxCount > 1) {
                    ImGui::SameLine();
                    ImGui::BeginDisabled(busy);
                    if (ImGui::SmallButton("Move Box...##rv-det-move")) ImGui::OpenPopup("##rv-det-move-popup");
                    ImGui::EndDisabled();
                    if (ImGui::BeginPopup("##rv-det-move-popup")) {
                        for (int bIdx = 0; bIdx < Vault.Shared.BoxCount; ++bIdx) {
                            if (bIdx == selectedVaultMatch->Box) continue;
                            const std::string bLbl = (bIdx < static_cast<int>(Vault.Shared.BoxNames.size()) && !Vault.Shared.BoxNames[bIdx].empty())
                                ? Vault.Shared.BoxNames[bIdx] : ("Box " + std::to_string(bIdx + 1));
                            if (ImGui::MenuItem(bLbl.c_str())) {
                                const auto freeSlot = RVF::FindFirstFreeSlot(Vault.Shared, bIdx, -1);
                                if (freeSlot.first == bIdx) {
                                    try {
                                        const std::string movedId = selectedVaultMatch->VaultId;
                                        if (RVF::MoveVaultItemSlot(root, movedId, bIdx, freeSlot.second)) {
                                            ActiveVaultBox = bIdx;
                                            ReloadSharedVaultOnly(root);
                                            selectedVaultMatch = nullptr;
                                            for (const auto& e : Vault.Items) {
                                                if (e.VaultId == movedId) { selectedVaultMatch = &e; SelectVaultDetails(e); break; }
                                            }
                                            Status = "Moved item to " + bLbl + ", Slot #" + std::to_string(freeSlot.second + 1) + ".";
                                        }
                                    } catch (const std::exception& e) { Status = e.what(); }
                                } else {
                                    Status = bLbl + " is full.";
                                }
                            }
                        }
                        ImGui::EndPopup();
                    }
                }
            }

            if (!Details.Description.empty()) {
                ImGui::TextWrapped("%s", Details.Description.c_str());
            }

            if (Details.IsSharedVault && selectedVaultMatch) {
                const std::string selVaultId = selectedVaultMatch->VaultId;
                const std::vector<std::string> selTags = selectedVaultMatch->CustomTags;
                bool tagMutated = false;
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("Tags:");
                for (std::size_t ti = 0; ti < selTags.size(); ++ti) {
                    const auto& tag = selTags[ti];
                    ImGui::SameLine();
                    ImGui::PushID(static_cast<int>(ti));
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(theme.accent.x, theme.accent.y, theme.accent.z, 0.24f));
                    const std::string chip = "#" + tag + " \xC3\x97##rm-tag";
                    if (!tagMutated && ImGui::SmallButton(chip.c_str())) {
                        try {
                            if (RVF::RemoveVaultItemTag(root, selVaultId, tag)) {
                                ReloadSharedVaultOnly(root);
                                for (const auto& e : Vault.Shared.Items) if (e.VaultId == selVaultId) { SelectVaultDetails(e); break; }
                                Status = "Removed tag '#" + tag + "'.";
                                tagMutated = true;
                            }
                        } catch (const std::exception& e) { Status = e.what(); }
                    }
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) HelpyImGuiTheme::Tooltip("Click to remove tag");
                    ImGui::PopID();
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(theme.X(145.0f));
                const bool enterTag = HelpyTextInput::InputTextWithHint("##rv-add-tag-in", "Add custom tag...", NewTagInput, sizeof(NewTagInput), ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::SameLine();
                if (!tagMutated && (enterTag || ImGui::SmallButton("+ Tag##rv-add-tag-btn")) && NewTagInput[0] != '\0') {
                    const auto clean = RVF::NormalizeCustomTag(NewTagInput);
                    NewTagInput[0] = '\0';
                    if (!clean.empty()) {
                        try {
                            if (RVF::AddVaultItemTag(root, selVaultId, clean)) {
                                ReloadSharedVaultOnly(root);
                                for (const auto& e : Vault.Shared.Items) if (e.VaultId == selVaultId) { SelectVaultDetails(e); break; }
                                Status = "Added tag '#" + clean + "'.";
                                tagMutated = true;
                            }
                        } catch (const std::exception& e) { Status = e.what(); }
                    }
                }
                if (!allVaultTagCounts.empty()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Existing...##rv-pick-tag-btn")) ImGui::OpenPopup("##rv-pick-tag-popup");
                    if (ImGui::BeginPopup("##rv-pick-tag-popup")) {
                        for (const auto& [tag, cnt] : allVaultTagCounts) {
                            const bool has = std::any_of(selTags.begin(), selTags.end(),
                                [&](const std::string& t) { return LowerAscii(t) == LowerAscii(tag); });
                            const std::string lbl = "#" + tag + " (" + std::to_string(cnt) + ")##pick-" + tag;
                            if (!tagMutated && ImGui::MenuItem(lbl.c_str(), nullptr, has)) {
                                try {
                                    const bool ok = has
                                        ? RVF::RemoveVaultItemTag(root, selVaultId, tag)
                                        : RVF::AddVaultItemTag(root, selVaultId, tag);
                                    if (ok) {
                                        ReloadSharedVaultOnly(root);
                                        for (const auto& e : Vault.Shared.Items) if (e.VaultId == selVaultId) { SelectVaultDetails(e); break; }
                                        Status = (has ? "Removed tag '#" : "Added tag '#") + tag + "'.";
                                        tagMutated = true;
                                    }
                                } catch (const std::exception& e) { Status = e.what(); }
                            }
                        }
                        ImGui::EndPopup();
                    }
                }
            }

            if (Details.VaultBox >= 0 && Details.VaultSlot >= 0) {
                ImGui::TextDisabled("Vault: Box %d Slot #%d   |   Origin: %s (%s)   |   ID: %s%s",
                    Details.VaultBox + 1, Details.VaultSlot + 1,
                    Details.OriginCharacterName.c_str(), Details.OriginSection.c_str(),
                    Details.ItemData.c_str(),
                    Details.DepositedUtc.empty() ? "" : ("   |   " + Details.DepositedUtc).c_str());
            } else {
                ImGui::TextDisabled("Origin: %s (%s%s)   |   ID: %s",
                    Details.OriginCharacterName.c_str(), Details.OriginSection.c_str(),
                    Details.OriginSlot.empty() ? "" : (" #" + Details.OriginSlot).c_str(),
                    Details.ItemData.c_str());
            }
        } else {
            ImGui::TextDisabled("Click any placard to inspect its description, custom tags, category, mod, origin character, and actions (Stage, Move, Delete).");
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
                const bool wasShared = PendingDeleteEntry.Storage == RVF::StorageKind::SharedVaultFile;
                const std::string deletedId = PendingDeleteEntry.VaultId;
                StagedWithdrawIds.erase(deletedId);
                RVF::RetireUnifiedEntries(root, {PendingDeleteEntry});
                PendingDeleteEntry = {};
                if (Details.Valid && Details.FromVault && Details.SelectedKey == deletedId) Details = {};
                if (wasShared) {
                    ReloadSharedVaultOnly(root);
                } else {
                    Vault = RVF::LoadUnifiedVault(root);
                    UpdateVaultMtimeCache(root);
                    ++VaultDataRevision;
                }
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

    if (AddItemsModalOpen) {
        AddItemsModalOpen = false;
        AddItemsLastLiveQuery.clear();
        ImGui::OpenPopup("Add Items to Vault##rv-add-items-modal");
    }
    ImGui::SetNextWindowSize({theme.X(620.0f), theme.Y(500.0f)}, ImGuiCond_Appearing);
    if (HelpyImGuiTheme::BeginCenteredModal("Add Items to Vault##rv-add-items-modal", nullptr, ImGuiWindowFlags_None)) {
        const std::string targetBoxName = (ActiveVaultBox >= 0 && ActiveVaultBox < static_cast<int>(Vault.Shared.BoxNames.size()) && !Vault.Shared.BoxNames[ActiveVaultBox].empty())
            ? Vault.Shared.BoxNames[ActiveVaultBox] : ("Box " + std::to_string(ActiveVaultBox + 1));
        ImGui::TextDisabled("Target: %s (Slot auto-assigned; creates new box if full)", targetBoxName.c_str());

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - theme.X(84.0f));
        const bool enterSearch = HelpyTextInput::InputTextWithHint("##rv-add-search", "Search items (e.g. Fire Rune, Iron)...", AddItemsSearch, sizeof(AddItemsSearch), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        const bool clickSearch = HelpyImGuiTheme::SoftButton("Search##rv-add-search-btn", {theme.X(76.0f), 0});
        const std::string rawQuery(AddItemsSearch);
        if ((enterSearch || clickSearch) && !rawQuery.empty() && rawQuery != AddItemsLastLiveQuery) {
            AddItemsLastLiveQuery = rawQuery;
            LazyCatalog::Search(0, rawQuery);
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Quantity:");
        ImGui::SameLine();
        if (ImGui::SmallButton("-##rv-add-qminus") && AddItemsQuantity > 1) --AddItemsQuantity;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(theme.X(90.0f));
        ImGui::InputInt("##rv-add-qty", &AddItemsQuantity, 1, 10);
        AddItemsQuantity = std::clamp(AddItemsQuantity, 1, 10000);
        ImGui::SameLine();
        if (ImGui::SmallButton("+##rv-add-qplus") && AddItemsQuantity < 10000) ++AddItemsQuantity;
        for (int p : {1, 10, 50, 100, 1000}) {
            ImGui::SameLine();
            const std::string lbl = std::to_string(p) + "##rv-add-qp-" + std::to_string(p);
            if (ImGui::SmallButton(lbl.c_str())) AddItemsQuantity = p;
        }

        // Tokenize search query
        std::vector<std::string> tokens;
        {
            std::string cur;
            for (char ch : LowerAscii(rawQuery)) {
                if (std::isspace(static_cast<unsigned char>(ch))) {
                    if (!cur.empty()) { tokens.push_back(std::move(cur)); cur.clear(); }
                } else cur.push_back(ch);
            }
            if (!cur.empty()) tokens.push_back(std::move(cur));
        }

        struct CandidateItem {
            std::string Pid, Path, Name, ModName, Category, Icon, Description;
            Json Row;
        };
        std::vector<CandidateItem> matches;
        std::unordered_set<std::string> seenKeys;
        const auto considerRow = [&](const Json& row) {
            if (!row.is_object() || matches.size() >= 150) return;
            const std::string path = row.value("Path", std::string{});
            const std::string pid = row.value("PersistenceID", std::string{});
            const std::string key = LowerAscii(!path.empty() ? path : pid);
            if (key.empty() || !seenKeys.insert(key).second) return;
            std::string name = row.value("DisplayName", std::string{});
            if (name.empty()) name = row.value("Name", std::string{});
            if (name.empty()) name = !pid.empty() ? pid : path;
            const std::string mod = row.value("SourceLabel", row.value("ModName", std::string{}));
            const std::string cat = row.value("Category", std::string{});
            const std::string hay = LowerAscii(name + " " + pid + " " + path + " " + mod + " " + cat + " " + row.value("InternalName", std::string{}));
            for (const auto& tok : tokens) {
                if (hay.find(tok) == std::string::npos) return;
            }
            matches.push_back({!pid.empty() ? pid : path, path, name, mod, cat, row.value("Icon", std::string{}), row.value("Description", std::string{}), row});
        };

        const uint64_t gen = SpawnToolRequests::CurrentGeneration();
        LazyCatalog::ForEachKnownItem(gen, [&](const Json& rows) {
            if (!rows.is_array()) return;
            for (const auto& r : rows) considerRow(r);
        });
        for (const auto& [p, rowPtr] : CatalogByPath) {
            if (rowPtr) considerRow(*rowPtr);
        }
        for (const auto& [pid, rec] : PersistenceCatalog) {
            if (matches.size() >= 150) break;
            const std::string key = LowerAscii(!rec.AssetPath.empty() ? rec.AssetPath : pid);
            if (key.empty() || !seenKeys.insert(key).second) continue;
            const std::string name = !rec.Name.empty() ? rec.Name : pid;
            const std::string hay = LowerAscii(name + " " + pid + " " + rec.AssetPath + " " + rec.ModName + " " + rec.Category);
            bool ok = true;
            for (const auto& tok : tokens) if (hay.find(tok) == std::string::npos) { ok = false; break; }
            if (ok) matches.push_back({pid, rec.AssetPath, name, rec.ModName, rec.Category, rec.IconPath, rec.Description, Json::object()});
        }
        std::sort(matches.begin(), matches.end(), [](const CandidateItem& a, const CandidateItem& b) {
            return LowerAscii(a.Name) < LowerAscii(b.Name);
        });

        const auto depositCandidate = [&](const CandidateItem& item) {
            if(auto reason=PS::HonestPlay::Blocked(PS::HonestPlay::Vault|PS::HonestPlay::Delivery)){Status=reason;return;}
            try {
                const int qty = std::clamp(AddItemsQuantity, 1, 10000);
                RVF::VaultEntry ve;
                ve.ItemData = item.Pid;
                ve.DisplayName = item.Name;
                ve.Description = item.Description;
                ve.ModName = item.ModName;
                ve.AssetPath = item.Path;
                ve.IconPath = item.Icon;
                ve.Category = item.Category;
                ve.Count = qty;
                ve.Durability = 1.0;
                ve.ItemGuid = RVF::NewRandomHexGuid();
                ve.OriginCharacterName = "Vault Add";
                ve.OriginSection = "Vault Add";
                ve.Record = Json{{"ItemData", item.Pid}, {"GUID", ve.ItemGuid}, {"Count", qty}};
                if (!item.Icon.empty()) {
                    std::vector<unsigned char> rgba; int iw = 0, ih = 0;
                    if (ItemIconCache::ExportPixels(item.Icon, iw, ih, rgba)) {
                        ve.LedgerIconFile = RVF::RetainVaultIcon(root, item.Pid, iw, ih, rgba);
                    }
                }
                RVF::DepositToSharedVault(root, std::move(ve), ActiveVaultBox, true);
                ReloadSharedVaultOnly(root);
                Status = "Added " + item.Name + " (\xC3\x97" + std::to_string(qty) + ") to " + targetBoxName + ".";
            } catch (const std::exception& e) {
                Status = std::string("Add item failed: ") + e.what();
            }
        };

        const float listH = std::max(theme.Y(180.0f), ImGui::GetContentRegionAvail().y - theme.Y(38.0f));
        if (ImGui::BeginChild("##rv-add-list", {0, listH}, true)) {
            if (matches.empty()) {
                ImGui::TextDisabled(tokens.empty() ? "Type an item name and press Enter to search..." : "No matching items found. Press Enter to query the live game catalog.");
            }
            for (std::size_t i = 0; i < matches.size(); ++i) {
                const auto& m = matches[i];
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton("+ Add")) {
                    depositCandidate(m);
                }
                ImGui::SameLine();
                const std::string line = m.Name + (m.ModName.empty() ? "" : ("  [" + m.ModName + "]")) + (m.Category.empty() ? "" : ("  (" + m.Category + ")"));
                if (ImGui::Selectable(line.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(0)) {
                    depositCandidate(m);
                }
                if (ImGui::IsItemHovered() && !m.Path.empty()) {
                    ImGui::SetTooltip("%s\nPID: %s", m.Path.c_str(), m.Pid.c_str());
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        if (!Status.empty()) {
            ImGui::TextDisabled("%s", Status.c_str());
        }
        if (HelpyImGuiTheme::SoftButton("Close##rv-add-close")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

inline Json VaultSyncSnapshot = Json::object();
inline std::chrono::steady_clock::time_point NextVaultSyncPoll{};
inline char VaultSyncIpInput[128]{};
inline char VaultSyncRenameInput[65]{};
inline bool VaultSyncRenameSeeded = false;
inline std::string VaultSyncUiNotice;

inline bool CallVaultSyncService(const Json& req, Json& reply) {
#if defined(HELPY_PREVIEW)
    (void)req; (void)reply;
    return false;
#else
    const auto* host = PluginRuntimeServices::Host;
    if (!host || !host->CallService) return false;
    const std::string payload = req.dump();
    std::vector<char> buf(65536, '\0');
    uint32_t size = 0;
    auto code = host->CallService("RuneSchema.Helpy", "helpy.save-sync", payload.c_str(), buf.data(), static_cast<uint32_t>(buf.size()), &size);
    if (code == RS_PLUGIN_BUFFER_TOO_SMALL && size > buf.size() && size <= RUNESCHEMA_PLUGIN_MAX_MESSAGE) {
        buf.resize(size, '\0');
        code = host->CallService("RuneSchema.Helpy", "helpy.save-sync", payload.c_str(), buf.data(), static_cast<uint32_t>(buf.size()), &size);
    }
    if (code != RS_PLUGIN_OK || size == 0 || size > buf.size()) return false;
    try {
        reply = Json::parse(buf.data(), buf.data() + (buf[size - 1] == '\0' ? size - 1 : size));
        return reply.is_object();
    } catch (...) {
        return false;
    }
#endif
}

inline void RefreshVaultSyncStatus(bool force = false) {
    const auto now = std::chrono::steady_clock::now();
    if (!force && now < NextVaultSyncPoll) return;
    const bool fastPoll = VaultSyncSnapshot.value("Busy", false) || (VaultSyncSnapshot.contains("Confirm") && VaultSyncSnapshot["Confirm"].is_object());
    NextVaultSyncPoll = now + std::chrono::milliseconds(fastPoll ? 350 : 1200);
    Json reply;
    if (CallVaultSyncService({{"Op", "status"}}, reply) && reply.value("Ok", false)) {
        VaultSyncSnapshot = std::move(reply);
        if (!VaultSyncRenameSeeded) {
            const auto curName = VaultSyncSnapshot.value("Name", std::string{});
            if (!curName.empty()) {
                std::snprintf(VaultSyncRenameInput, sizeof(VaultSyncRenameInput), "%s", curName.c_str());
                VaultSyncRenameSeeded = true;
            }
        }
    }
}

inline void RenderVaultSync() {
    const auto& theme = HelpyImGuiTheme::Current;
    RefreshVaultSyncStatus(false);

    if (VaultSyncSnapshot.empty()) {
        ImGui::TextWrapped("Vault Sync service is unavailable in this session. Verify that the Vault plugin (RuneSchema.RecoveryVault) finished loading.");
        return;
    }

    const bool syncOn = VaultSyncSnapshot.value("On", false);
    const bool syncBusy = VaultSyncSnapshot.value("Busy", false);
    const std::string selfName = VaultSyncSnapshot.value("Name", std::string("This PC"));
    const std::string syncStatus = VaultSyncSnapshot.value("Status", std::string{});
    const std::string btStatus = VaultSyncSnapshot.value("BluetoothStatus", std::string{});
    const std::string backupsDir = VaultSyncSnapshot.value("BackupsDir", std::string{});

    // Top control strip: On/Off toggle, LAN IP display, Rename, Backups folder
    bool toggleVal = syncOn;
    if (HelpyImGuiTheme::Toggle("Enable Vault Sync (Local LAN Discovery + Phone Pocket Relay)", &toggleVal)) {
        Json rep;
        if (CallVaultSyncService({{"Op", "toggle"}, {"On", toggleVal}}, rep)) {
            RefreshVaultSyncStatus(true);
        }
    }
    ImGui::SameLine();
    if (HelpyImGuiTheme::SoftButton("Refresh##vs-refresh")) RefreshVaultSyncStatus(true);
    ImGui::SameLine();
    if (HelpyImGuiTheme::SoftButton("Open Save Converter")) {
        OpenSection(5);
    }
    if (!backupsDir.empty()) {
        ImGui::SameLine();
        if (HelpyImGuiTheme::SoftButton("Open Sync Backups")) {
            std::error_code ec;
            fs::create_directories(fs::u8path(backupsDir), ec);
            ShellExecuteW(nullptr, L"open", fs::u8path(backupsDir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }

    std::string ipListText;
    if (VaultSyncSnapshot.contains("LanAddresses") && VaultSyncSnapshot["LanAddresses"].is_array()) {
        for (const auto& ip : VaultSyncSnapshot["LanAddresses"]) {
            if (!ip.is_string()) continue;
            if (!ipListText.empty()) ipListText += ", ";
            ipListText += ip.get<std::string>();
        }
    }
    ImGui::Text("This Computer: %s   |   LAN IP: %s", selfName.c_str(), ipListText.empty() ? "Detecting..." : ipListText.c_str());
    if (!syncStatus.empty()) ImGui::TextWrapped("%s%s", syncBusy ? "Working · " : "", syncStatus.c_str());
    if (syncOn && !btStatus.empty()) ImGui::TextDisabled("%s", btStatus.c_str());
    if (!VaultSyncUiNotice.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme.accentHover);
        ImGui::TextWrapped("%s", VaultSyncUiNotice.c_str());
        ImGui::PopStyleColor();
    }

    const bool firewallAllowed = VaultSyncSnapshot.value("FirewallAllowed", true);
    if (syncOn && !firewallAllowed) {
        ImGui::Spacing();
        if (HelpyImGuiTheme::BeginPanel("##vs-firewall-banner", {0, theme.Y(86)}, true)) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme.warning);
            ImGui::TextWrapped("Windows Firewall is currently blocking incoming Wi-Fi / LAN connections to Helpy (common when Windows marks your Wi-Fi or Ethernet as a Public network).");
            ImGui::PopStyleColor();
            if (HelpyImGuiTheme::SoftButton("Allow Local Wi-Fi & LAN in Windows Firewall (Admin)")) {
                Json rep;
                if (CallVaultSyncService({{"Op", "allow_firewall"}}, rep)) {
                    VaultSyncUiNotice = rep.value("Message", std::string{});
                    RefreshVaultSyncStatus(true);
                }
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Opens LocalSubnet / RFC-1918 LAN ports TCP 47830, 47832 & UDP 47831 only (never internet).");
        }
        HelpyImGuiTheme::EndPanel();
    }

    // Active 6-digit Pairing Confirmation Banner
    if (VaultSyncSnapshot.contains("Confirm") && VaultSyncSnapshot["Confirm"].is_object()) {
        const auto& c = VaultSyncSnapshot["Confirm"];
        const std::string code = c.value("Code", std::string{});
        const std::string peer = c.value("Peer", std::string("Computer"));
        const bool incoming = c.value("Incoming", false);
        const std::string prettyCode = code.size() >= 6 ? (code.substr(0, 3) + " " + code.substr(3)) : code;
        ImGui::Spacing();
        if (HelpyImGuiTheme::BeginPanel("##vs-pair-confirm", {0, theme.Y(92)}, true)) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme.accentHover);
            ImGui::TextWrapped("%s  Verify that both screens display pairing code:   %s",
                incoming ? ("'" + peer + "' wants to pair with this computer.").c_str() : ("Pairing with '" + peer + "'.").c_str(),
                prettyCode.c_str());
            ImGui::PopStyleColor();
            if (HelpyImGuiTheme::SoftButton("Codes Match — Pair Computer")) {
                Json rep; CallVaultSyncService({{"Op", "confirm"}, {"Accept", true}}, rep);
                RefreshVaultSyncStatus(true);
            }
            ImGui::SameLine();
            if (HelpyImGuiTheme::SoftButton("Cancel Pairing")) {
                Json rep; CallVaultSyncService({{"Op", "confirm"}, {"Accept", false}}, rep);
                RefreshVaultSyncStatus(true);
            }
        }
        HelpyImGuiTheme::EndPanel();
    }

    ImGui::Spacing();
    const float colHeight = std::max(theme.Y(220.f), ImGui::GetContentRegionAvail().y - theme.Y(6.f));
    if (ImGui::BeginTable("##vs-columns", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchSame, {0, colHeight})) {
        ImGui::TableSetupColumn("LAN", ImGuiTableColumnFlags_WidthStretch, 0.52f);
        ImGui::TableSetupColumn("Phone", ImGuiTableColumnFlags_WidthStretch, 0.48f);
        ImGui::TableNextRow();

        // ==================== COLUMN 1: LOCAL LAN COMPUTERS ====================
        ImGui::TableSetColumnIndex(0);
        if (HelpyImGuiTheme::BeginPanel("##vs-lan-pane", {0, colHeight}, true)) {
            ImGui::SeparatorText("Paired Computers");
            const auto devices = VaultSyncSnapshot.value("Devices", Json::array());
            if (!devices.is_array() || devices.empty()) {
                ImGui::TextDisabled("No paired computers yet. Turn Vault Sync on on both PCs and click Scan Local LAN below.");
            } else {
                for (const auto& d : devices) {
                    if (!d.is_object()) continue;
                    const std::string id = d.value("Id", std::string{});
                    const std::string name = d.value("Name", id);
                    const std::string addr = d.value("Address", std::string{});
                    const uint64_t lastSync = d.value("LastSync", uint64_t{});
                    ImGui::PushID(id.c_str());
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("%s%s", name.c_str(), addr.empty() ? "" : ("  (" + addr + ")").c_str());
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", lastSync ? "paired" : "never synced");
                    ImGui::BeginDisabled(syncBusy);
                    if (HelpyImGuiTheme::SoftButton("Sync Vault & Saves")) {
                        Json rep;
                        if (CallVaultSyncService({{"Op", "sync"}, {"Device", id}}, rep)) {
                            VaultSyncUiNotice.clear();
                            RefreshVaultSyncStatus(true);
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (HelpyImGuiTheme::SoftButton("Forget")) {
                        Json rep; CallVaultSyncService({{"Op", "forget"}, {"Device", id}}, rep);
                        RefreshVaultSyncStatus(true);
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            }

            ImGui::Spacing();
            ImGui::SeparatorText("Find Computers on Local LAN");
            ImGui::TextDisabled("Sweeps Wi-Fi & Ethernet subnets (bypasses virtual switch routing).");
            ImGui::BeginDisabled(syncBusy);
            if (HelpyImGuiTheme::SoftButton(syncBusy ? "Scanning LAN..." : "Scan Local LAN")) {
                Json rep; CallVaultSyncService({{"Op", "search"}}, rep);
                RefreshVaultSyncStatus(true);
            }
            ImGui::EndDisabled();

            const auto nearby = VaultSyncSnapshot.value("Nearby", Json::array());
            if (nearby.is_array() && !nearby.empty()) {
                for (const auto& f : nearby) {
                    if (!f.is_object()) continue;
                    const std::string devId = f.value("Device", std::string{});
                    const std::string fName = f.value("Name", devId);
                    const std::string fAddr = f.value("Address", std::string{});
                    const bool paired = f.value("Paired", false);
                    ImGui::PushID(("near:" + devId).c_str());
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("%s  (%s)", fName.c_str(), fAddr.c_str());
                    ImGui::SameLine();
                    ImGui::BeginDisabled(syncBusy);
                    if (paired) {
                        if (ImGui::SmallButton("Sync Now")) {
                            Json rep; CallVaultSyncService({{"Op", "sync"}, {"Device", devId}}, rep);
                            RefreshVaultSyncStatus(true);
                        }
                    } else {
                        if (ImGui::SmallButton("Pair Computer")) {
                            Json rep; CallVaultSyncService({{"Op", "pair"}, {"Address", fAddr}}, rep);
                            RefreshVaultSyncStatus(true);
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
            }

            ImGui::Spacing();
            ImGui::TextDisabled("Direct LAN IP / Hostname");
            const float pairBtnW = ImGui::CalcTextSize("Connect & Pair").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(std::max(theme.X(110.f), ImGui::GetContentRegionAvail().x - pairBtnW - ImGui::GetStyle().ItemSpacing.x));
            const bool enterIp = HelpyTextInput::InputTextWithHint("##vs-ip", "192.168.1.50", VaultSyncIpInput, sizeof(VaultSyncIpInput), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            ImGui::BeginDisabled(syncBusy || VaultSyncIpInput[0] == '\0');
            if ((enterIp || HelpyImGuiTheme::SoftButton("Connect & Pair")) && VaultSyncIpInput[0] != '\0') {
                Json rep; CallVaultSyncService({{"Op", "pair"}, {"Address", std::string(VaultSyncIpInput)}}, rep);
                RefreshVaultSyncStatus(true);
            }
            ImGui::EndDisabled();

            ImGui::Spacing();
            ImGui::TextDisabled("Computer Name Shown on LAN");
            const float renBtnW = ImGui::CalcTextSize("Save Name").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(std::max(theme.X(110.f), ImGui::GetContentRegionAvail().x - renBtnW - ImGui::GetStyle().ItemSpacing.x));
            const bool enterRen = HelpyTextInput::InputTextWithHint("##vs-rename", "Desktop PC...", VaultSyncRenameInput, sizeof(VaultSyncRenameInput), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if ((enterRen || HelpyImGuiTheme::SoftButton("Save Name")) && VaultSyncRenameInput[0] != '\0') {
                Json rep;
                if (CallVaultSyncService({{"Op", "rename"}, {"Name", std::string(VaultSyncRenameInput)}}, rep) && rep.value("Ok", false)) {
                    VaultSyncUiNotice = "Computer name updated to '" + std::string(VaultSyncRenameInput) + "'.";
                    RefreshVaultSyncStatus(true);
                } else if (rep.contains("Message")) {
                    VaultSyncUiNotice = rep.value("Message", std::string{});
                }
            }
        }
        HelpyImGuiTheme::EndPanel();

        // ==================== COLUMN 2: ZERO-DATA PHONE POCKET APP & BUNDLES ====================
        ImGui::TableSetColumnIndex(1);
        if (HelpyImGuiTheme::BeginPanel("##vs-phone-pane", {0, colHeight}, true)) {
            ImGui::SeparatorText("Phone Pocket Companion (Zero Data Collected)");
            ImGui::TextWrapped("Carry your Vault, Worlds, and Characters on your phone between multiple computers. Zero accounts, zero cloud, zero telemetry — stored strictly in your phone browser's local IndexedDB.");
            const std::string relayUrl = VaultSyncSnapshot.value("PhoneRelayUrl", std::string{});
            const std::string relayPin = VaultSyncSnapshot.value("PhoneRelayPin", std::string{});
            const int relayPort = VaultSyncSnapshot.value("PhoneRelayPort", 0);

            if (!syncOn || relayUrl.empty()) {
                ImGui::Spacing();
                ImGui::TextColored(theme.warning, "Turn Vault Sync ON above to start the local Phone Pocket Relay.");
            } else {
                ImGui::Spacing();
                ImGui::Text("Phone Link:  %s", ("http://" + (ipListText.empty() ? std::string("127.0.0.1") : VaultSyncSnapshot["LanAddresses"][0].get<std::string>()) + ":" + std::to_string(relayPort)).c_str());
                if (VaultSyncSnapshot.contains("LanAddresses") && VaultSyncSnapshot["LanAddresses"].is_array() && VaultSyncSnapshot["LanAddresses"].size() > 1) {
                    for (std::size_t idx = 1; idx < VaultSyncSnapshot["LanAddresses"].size(); ++idx) {
                        if (!VaultSyncSnapshot["LanAddresses"][idx].is_string()) continue;
                        const std::string altHost = VaultSyncSnapshot["LanAddresses"][idx].get<std::string>();
                        const std::string altUrl = "http://" + altHost + ":" + std::to_string(relayPort) + "/#pin=" + relayPin;
                        ImGui::TextDisabled("Alternate Adapter Link: http://%s:%d", altHost.c_str(), relayPort);
                        ImGui::SameLine();
                        ImGui::PushID(static_cast<int>(idx));
                        if (ImGui::SmallButton("Copy")) {
                            ImGui::SetClipboardText(altUrl.c_str());
                            VaultSyncUiNotice = "Copied alternate adapter phone link (" + altHost + ").";
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::TextColored(theme.accentHover, "6-Digit PIN:  %s", relayPin.c_str());
                if (HelpyImGuiTheme::SoftButton("Copy Phone Link (with PIN)")) {
                    ImGui::SetClipboardText(relayUrl.c_str());
                    VaultSyncUiNotice = "Copied phone link to clipboard. Open it on your phone's Wi-Fi browser!";
                }
                ImGui::SameLine();
                if (HelpyImGuiTheme::SoftButton("New PIN")) {
                    Json rep; CallVaultSyncService({{"Op", "new_pin"}}, rep);
                    RefreshVaultSyncStatus(true);
                }
                ImGui::SameLine();
                if (HelpyImGuiTheme::SoftButton("Open Preview")) {
                    ShellExecuteA(nullptr, "open", relayUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                ImGui::TextDisabled("Tip: Tap 'Add to Home Screen' on iOS/Android to keep the app offline.");
            }

            ImGui::Spacing();
            ImGui::SeparatorText("Portable Save Bundle (.rsvaultsync.json)");
            ImGui::TextDisabled("Export or import all Vault items, Worlds, and Characters as a single file.");
            if (HelpyImGuiTheme::SoftButton("Export Bundle...")) {
                wchar_t file[32768] = L"RuneSchema-VaultSync.rsvaultsync.json";
                OPENFILENAMEW ofn{sizeof(ofn)};
                ofn.hwndOwner = GetActiveWindow();
                ofn.lpstrFile = file;
                ofn.nMaxFile = 32768;
                ofn.lpstrFilter = L"RuneSchema Vault Sync Bundle (*.json)\0*.json\0All Files (*.*)\0*.*\0\0";
                ofn.lpstrDefExt = L"json";
                ofn.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_OVERWRITEPROMPT;
                if (GetSaveFileNameW(&ofn)) {
                    Json rep;
                    if (CallVaultSyncService({{"Op", "export_bundle"}, {"File", RSSavesWorldStore::WideToUtf8(file)}}, rep) && rep.value("Ok", false)) {
                        VaultSyncUiNotice = "Exported Vault Sync bundle.";
                        RefreshVaultSyncStatus(true);
                    } else {
                        VaultSyncUiNotice = rep.value("Message", std::string("Could not export bundle."));
                    }
                }
            }
            ImGui::SameLine();
            if (HelpyImGuiTheme::SoftButton("Import Bundle...")) {
                wchar_t file[32768]{};
                OPENFILENAMEW ofn{sizeof(ofn)};
                ofn.hwndOwner = GetActiveWindow();
                ofn.lpstrFile = file;
                ofn.nMaxFile = 32768;
                ofn.lpstrFilter = L"RuneSchema Vault Sync Bundle (*.json)\0*.json\0All Files (*.*)\0*.*\0\0";
                ofn.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    Json rep;
                    if (CallVaultSyncService({{"Op", "import_bundle"}, {"File", RSSavesWorldStore::WideToUtf8(file)}}, rep) && rep.value("Ok", false)) {
                        VaultSyncUiNotice = "Imported bundle (" + std::to_string(rep.value("Updated", 0)) + " updated, "
                            + std::to_string(rep.value("Merged", 0)) + " merged).";
                        RefreshAll();
                        RefreshVaultSyncStatus(true);
                    } else {
                        VaultSyncUiNotice = rep.value("Message", std::string("Could not import bundle."));
                    }
                }
            }

            ImGui::Spacing();
            ImGui::SeparatorText("Synced Save Collections");
            if (VaultSyncSnapshot.contains("Collections") && VaultSyncSnapshot["Collections"].is_array()) {
                for (const auto& c : VaultSyncSnapshot["Collections"]) {
                    if (!c.is_object()) continue;
                    ImGui::BulletText("%s%s", c.value("Title", std::string{}).c_str(),
                        c.value("JsonMerge", false) ? "  (smart 3-way merge)" : "");
                }
            }

            if (VaultSyncSnapshot.contains("Last") && VaultSyncSnapshot["Last"].is_object()) {
                const auto& last = VaultSyncSnapshot["Last"];
                ImGui::Spacing();
                ImGui::SeparatorText("Last Sync Receipt");
                ImGui::Text("Peer: %s (%s) — %zu received, %zu sent, %zu merged",
                    last.value("PeerName", last.value("Peer", std::string{})).c_str(),
                    last.value("Via", std::string{}).c_str(),
                    last.value("Pulled", size_t{}),
                    last.value("Pushed", size_t{}),
                    last.value("Merged", size_t{}));
                if (last.contains("Files") && last["Files"].is_array()) {
                    for (const auto& f : last["Files"]) {
                        if (!f.is_object() || f.value("Action", std::string{}) != "conflict" || f.value("Done", false)) continue;
                        const std::string col = f.value("Collection", std::string{});
                        const std::string pth = f.value("Path", std::string{});
                        ImGui::PushID((col + "|" + pth).c_str());
                        ImGui::TextColored(theme.warning, "Conflict: %s / %s", col.c_str(), pth.c_str());
                        if (ImGui::SmallButton("Keep This PC's Copy")) {
                            Json rep; CallVaultSyncService({{"Op", "resolve"}, {"Collection", col}, {"Path", pth}, {"Action", "push"}}, rep);
                            RefreshVaultSyncStatus(true);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Use Other PC's Copy")) {
                            Json rep; CallVaultSyncService({{"Op", "resolve"}, {"Collection", col}, {"Path", pth}, {"Action", "pull"}}, rep);
                            RefreshVaultSyncStatus(true);
                        }
                        ImGui::PopID();
                    }
                }
            }
        }
        HelpyImGuiTheme::EndPanel();

        ImGui::EndTable();
    }
}

inline bool ConverterInitialized = false;
inline std::vector<PS::CrossPlatformSaveConverter::CharacterEntry> ConverterCharacters;
inline std::vector<PS::CrossPlatformSaveConverter::WorldEntry> ConverterWorlds;
inline std::string SelectedConverterCharId;
inline std::string SelectedConverterWorldId;
inline std::string TargetGpWorldSlot;
inline char CustomSteamWorldSlot[181]{};
inline bool CloneWorldFreshGuid = false;
inline std::string ConverterNotice;
inline bool ConverterNeedsConfirm = false;
inline int ConverterConfirmAction = 0; // 1=CharToSteam, 2=CharToGP, 3=WorldToSteam

inline void RefreshSaveConverter() {
    ConverterInitialized = true;
    ConverterNeedsConfirm = false;
    ConverterConfirmAction = 0;
    try {
        const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
        ConverterCharacters = PS::CrossPlatformSaveConverter::DiscoverCharacters(root);
        ConverterWorlds = PS::CrossPlatformSaveConverter::DiscoverWorlds(root);
        if (!ConverterCharacters.empty() && std::none_of(ConverterCharacters.begin(), ConverterCharacters.end(),
                [](const auto& c) { return c.Id == SelectedConverterCharId; })) {
            SelectedConverterCharId = ConverterCharacters.front().Id;
        }
        if (!ConverterWorlds.empty() && std::none_of(ConverterWorlds.begin(), ConverterWorlds.end(),
                [](const auto& w) { return w.Id == SelectedConverterWorldId; })) {
            SelectedConverterWorldId = ConverterWorlds.front().Id;
            std::snprintf(CustomSteamWorldSlot, sizeof(CustomSteamWorldSlot), "%s", ConverterWorlds.front().Slot.c_str());
        }
        if (TargetGpWorldSlot.empty()) {
            for (const auto& w : ConverterWorlds) {
                if (w.SourcePlatform == PS::CrossPlatformSaveConverter::Platform::GamePass) {
                    TargetGpWorldSlot = w.Slot;
                    break;
                }
            }
        }
    } catch (const std::exception& e) {
        ConverterNotice = std::string("Save Converter scan error: ") + e.what();
    }
}

inline void RenderSaveConverter() {
    namespace Conv = PS::CrossPlatformSaveConverter;
    const auto& theme = HelpyImGuiTheme::Current;
    if (!ConverterInitialized) RefreshSaveConverter();
    const bool stopped = HelpyGameProcess::GameStopped();

    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("Convert Characters and Worlds directly between PC Game Pass (Xbox WGS / .xav) and Steam / Epic (.json / .sav) with automatic backups and unlock preservation.");
    if (HelpyImGuiTheme::SoftButton("Refresh Detected Saves")) {
        RefreshSaveConverter();
        ConverterNotice = "Refreshed Steam / Epic and Xbox / Game Pass saves.";
    }
    ImGui::SameLine();
    if (!stopped) {
        ImGui::TextColored(theme.warning, "Dragonwilds is currently running — close the game before writing or queuing converted saves.");
    } else {
        ImGui::TextColored(theme.success, "Game is closed — ready to convert saves safely.");
    }

    if (!ConverterNotice.empty()) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ConverterNeedsConfirm ? theme.warning : theme.accentHover);
        ImGui::TextWrapped("%s", ConverterNotice.c_str());
        ImGui::PopStyleColor();
        if (ConverterNeedsConfirm && stopped) {
            if (HelpyImGuiTheme::SoftButton("Confirm Replace & Back Up Original")) {
                try {
                    const auto root = PS::RSSavesVaultSettings::RSSavesRoot();
                    Conv::ConvertResult res;
                    if (ConverterConfirmAction == 1 || ConverterConfirmAction == 2) {
                        for (const auto& c : ConverterCharacters) {
                            if (c.Id == SelectedConverterCharId) {
                                const auto raw = Conv::ReadCharacterJson(c);
                                res = (ConverterConfirmAction == 1)
                                    ? Conv::ConvertCharacterToSteam(raw, true, HelpyGameProcess::GameStopped, root)
                                    : Conv::ConvertCharacterToGamePass(raw, true, HelpyGameProcess::GameStopped, root);
                                break;
                            }
                        }
                    } else if (ConverterConfirmAction == 3) {
                        for (const auto& w : ConverterWorlds) {
                            if (w.Id == SelectedConverterWorldId) {
                                res = Conv::ConvertWorldToSteam(w, CustomSteamWorldSlot, CloneWorldFreshGuid, true, HelpyGameProcess::GameStopped, root);
                                break;
                            }
                        }
                    }
                    ConverterNeedsConfirm = false;
                    ConverterConfirmAction = 0;
                    RefreshSaveConverter();
                    RefreshAll();
                    ConverterNotice = res.Message;
                } catch (const std::exception& e) {
                    ConverterNeedsConfirm = false;
                    ConverterNotice = e.what();
                }
            }
            ImGui::SameLine();
            if (HelpyImGuiTheme::SoftButton("Cancel")) {
                ConverterNeedsConfirm = false;
                ConverterConfirmAction = 0;
                ConverterNotice.clear();
            }
        }
    }

    ImGui::Spacing();
    const float colH = std::max(theme.Y(220.f), ImGui::GetContentRegionAvail().y - theme.Y(6.f));
    if (ImGui::BeginTable("##save-converter-cols", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchSame, {0, colH})) {
        ImGui::TableSetupColumn("Chars", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("Worlds", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableNextRow();

        // ==================== COLUMN 1: CHARACTERS ====================
        ImGui::TableSetColumnIndex(0);
        if (HelpyImGuiTheme::BeginPanel("##conv-chars-pane", {0, colH}, true)) {
            ImGui::SeparatorText("Character Saves (Game Pass <-> Steam / Epic)");
            if (ConverterCharacters.empty()) {
                ImGui::TextDisabled("No Steam/Epic or Game Pass character saves found on this PC yet.");
            } else {
                const float listH = std::max(theme.Y(140.f), colH - theme.Y(165.f));
                if (HelpyImGuiTheme::BeginPanel("##conv-chars-list", {0, listH}, true)) {
                    for (const auto& c : ConverterCharacters) {
                        const bool isGp = (c.SourcePlatform == Conv::Platform::GamePass);
                        const bool sel = (c.Id == SelectedConverterCharId);
                        ImGui::PushID(c.Id.c_str());
                        const std::string badge = isGp ? "[Game Pass] " : "[Steam/Epic] ";
                        const std::string label = badge + c.CharacterName
                            + "   ·   " + std::to_string(c.ItemCount) + " items, Save #" + std::to_string(c.SaveCount)
                            + (c.QueuedPending ? "  [Queued]" : "");
                        if (ImGui::Selectable(label.c_str(), sel)) {
                            SelectedConverterCharId = c.Id;
                            ConverterNeedsConfirm = false;
                        }
                        if (ImGui::IsItemHovered()) {
                            HelpyImGuiTheme::Tooltip("GUID: %s\nSource: %s", c.CharacterGuid.c_str(), c.StorageNote.c_str());
                        }
                        ImGui::PopID();
                    }
                }
                HelpyImGuiTheme::EndPanel();

                const Conv::CharacterEntry* pickedChar = nullptr;
                for (const auto& c : ConverterCharacters) if (c.Id == SelectedConverterCharId) { pickedChar = &c; break; }
                if (pickedChar) {
                    ImGui::Spacing();
                    ImGui::Text("Selected: %s  (%s)", pickedChar->CharacterName.c_str(),
                        pickedChar->SourcePlatform == Conv::Platform::GamePass ? "Xbox / Game Pass" : "Steam / Epic");
                    ImGui::TextDisabled("GUID: %s", pickedChar->CharacterGuid.c_str());
                    ImGui::BeginDisabled(!stopped);
                    if (HelpyImGuiTheme::SoftButton("Convert -> Steam / Epic")) {
                        try {
                            const auto raw = Conv::ReadCharacterJson(*pickedChar);
                            const auto res = Conv::ConvertCharacterToSteam(raw, false, HelpyGameProcess::GameStopped);
                            ConverterNeedsConfirm = res.NeedsConfirm;
                            ConverterConfirmAction = res.NeedsConfirm ? 1 : 0;
                            if (res.Ok) { RefreshSaveConverter(); RefreshAll(); }
                            ConverterNotice = res.Message;
                        } catch (const std::exception& e) {
                            ConverterNeedsConfirm = false;
                            ConverterNotice = e.what();
                        }
                    }
                    ImGui::SameLine();
                    if (HelpyImGuiTheme::SoftButton("Convert -> Game Pass")) {
                        try {
                            const auto raw = Conv::ReadCharacterJson(*pickedChar);
                            const auto res = Conv::ConvertCharacterToGamePass(raw, false, HelpyGameProcess::GameStopped);
                            ConverterNeedsConfirm = res.NeedsConfirm;
                            ConverterConfirmAction = res.NeedsConfirm ? 2 : 0;
                            if (res.Ok) { RefreshSaveConverter(); RefreshAll(); }
                            ConverterNotice = res.Message;
                        } catch (const std::exception& e) {
                            ConverterNeedsConfirm = false;
                            ConverterNotice = e.what();
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::TextDisabled("Existing characters update in place (backed up first); new Game Pass characters create a new Xbox slot.");
                }
            }
        }
        HelpyImGuiTheme::EndPanel();

        // ==================== COLUMN 2: WORLDS ====================
        ImGui::TableSetColumnIndex(1);
        if (HelpyImGuiTheme::BeginPanel("##conv-worlds-pane", {0, colH}, true)) {
            ImGui::SeparatorText("World Saves (.xav <-> .sav)");
            if (ConverterWorlds.empty()) {
                ImGui::TextDisabled("No Steam/Epic or Game Pass world saves found on this PC yet.");
            } else {
                const float listH = std::max(theme.Y(130.f), colH - theme.Y(205.f));
                if (HelpyImGuiTheme::BeginPanel("##conv-worlds-list", {0, listH}, true)) {
                    for (const auto& w : ConverterWorlds) {
                        const bool isGp = (w.SourcePlatform == Conv::Platform::GamePass);
                        const bool sel = (w.Id == SelectedConverterWorldId);
                        ImGui::PushID(w.Id.c_str());
                        const std::string badge = isGp ? "[Game Pass] " : "[Steam/Epic] ";
                        const std::string label = badge + w.WorldName + " (" + w.Slot + ")   ·   "
                            + std::to_string(w.BuildingCount) + " buildings"
                            + (w.ImportQueued ? "  [Import Queued]" : "");
                        if (ImGui::Selectable(label.c_str(), sel)) {
                            SelectedConverterWorldId = w.Id;
                            std::snprintf(CustomSteamWorldSlot, sizeof(CustomSteamWorldSlot), "%s", w.Slot.c_str());
                            ConverterNeedsConfirm = false;
                        }
                        if (ImGui::IsItemHovered()) {
                            HelpyImGuiTheme::Tooltip("Source: %s\nLast Saved: %s",
                                w.StorageNote.c_str(), w.LastSaveTimestamp.empty() ? "Unknown" : w.LastSaveTimestamp.c_str());
                        }
                        ImGui::PopID();
                    }
                }
                HelpyImGuiTheme::EndPanel();

                const Conv::WorldEntry* pickedWorld = nullptr;
                for (const auto& w : ConverterWorlds) if (w.Id == SelectedConverterWorldId) { pickedWorld = &w; break; }
                if (pickedWorld) {
                    ImGui::Spacing();
                    ImGui::Text("Selected: %s  (%s)", pickedWorld->WorldName.c_str(),
                        pickedWorld->SourcePlatform == Conv::Platform::GamePass ? "Xbox / Game Pass (.xav)" : "Steam / Epic (.sav)");
                    ImGui::SetNextItemWidth(theme.X(200.f));
                    HelpyTextInput::InputTextWithHint("Target Steam Slot", "WorldSlotName", CustomSteamWorldSlot, sizeof(CustomSteamWorldSlot));
                    ImGui::SameLine();
                    ImGui::Checkbox("Fresh GUID if renamed", &CloneWorldFreshGuid);

                    ImGui::BeginDisabled(!stopped);
                    if (HelpyImGuiTheme::SoftButton("Convert World -> Steam / Epic (.sav)")) {
                        try {
                            const auto res = Conv::ConvertWorldToSteam(*pickedWorld, CustomSteamWorldSlot, CloneWorldFreshGuid, false, HelpyGameProcess::GameStopped);
                            ConverterNeedsConfirm = res.NeedsConfirm;
                            ConverterConfirmAction = res.NeedsConfirm ? 3 : 0;
                            if (res.Ok) RefreshSaveConverter();
                            ConverterNotice = res.Message;
                        } catch (const std::exception& e) {
                            ConverterNeedsConfirm = false;
                            ConverterNotice = e.what();
                        }
                    }
                    ImGui::EndDisabled();

                    ImGui::Spacing();
                    // Game Pass target world slot selector (Xbox WGS requires importing into an existing Game Pass world slot)
                    std::vector<const Conv::WorldEntry*> gpWorldSlots;
                    for (const auto& w : ConverterWorlds) {
                        if (w.SourcePlatform == Conv::Platform::GamePass) gpWorldSlots.push_back(&w);
                    }
                    if (!gpWorldSlots.empty()) {
                        ImGui::SetNextItemWidth(theme.X(220.f));
                        if (ImGui::BeginCombo("Target Game Pass Slot", TargetGpWorldSlot.empty() ? "Select Game Pass world..." : TargetGpWorldSlot.c_str())) {
                            for (const auto* gpw : gpWorldSlots) {
                                const std::string lbl = gpw->WorldName + " (" + gpw->Slot + ")";
                                if (ImGui::Selectable(lbl.c_str(), TargetGpWorldSlot == gpw->Slot))
                                    TargetGpWorldSlot = gpw->Slot;
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::BeginDisabled(!stopped || TargetGpWorldSlot.empty());
                        if (HelpyImGuiTheme::SoftButton("Queue World -> Game Pass Slot")) {
                            try {
                                const auto res = Conv::ConvertWorldToGamePass(*pickedWorld, TargetGpWorldSlot, HelpyGameProcess::GameStopped);
                                RefreshSaveConverter();
                                ConverterNotice = res.Message;
                            } catch (const std::exception& e) {
                                ConverterNotice = e.what();
                            }
                        }
                        ImGui::EndDisabled();
                    } else {
                        ImGui::TextDisabled("Create at least one disposable world in Game Pass first to queue a Steam -> Game Pass world import.");
                    }
                }
            }
        }
        HelpyImGuiTheme::EndPanel();

        ImGui::EndTable();
    }
}

inline void RenderVaultHub() {
    const auto& theme = HelpyImGuiTheme::Current;
    static constexpr std::array<const char*, 3> labels{
        "Item Vault & Recovery",
        "Live Players",
        "Vault Sync"
    };
    static constexpr std::array<const char*, 3> titles{
        "Item Vault & Recovery",
        "Live Players & Gear",
        "Vault Sync — Local LAN & Phone Pocket Relay"
    };
    const bool compactHub = ImGui::GetContentRegionAvail().x < theme.X(1000);
    if (compactHub) HelpyMenu::Tabs("item-vault-sections-small",labels,VaultHubSection,false);
    else HelpyMenu::Categories("item-vault-sections", labels, VaultHubSection);
    auto surface = theme.panel;
    surface.w = std::max(0.94f, surface.w);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, surface);
    const int sec = std::clamp(VaultHubSection, 0, 2);
    ImGui::PushID(sec);
    const bool noOuterScroll = sec == 2 || (sec == 0 && ImGui::GetContentRegionAvail().y >= theme.Y(510));
    const ImGuiWindowFlags panelFlags = noOuterScroll
        ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : 0;
    if (HelpyImGuiTheme::BeginPanel("##item-vault-details", {0, 0}, true, panelFlags, true)) {
        if (!compactHub || sec!=0) ImGui::SeparatorText(titles[static_cast<std::size_t>(sec)]);
        switch (sec) {
        case 0: RenderVaultAndRecovery(); break;
        case 1:
            if (RenderLivePlayers) RenderLivePlayers();
            else ImGui::TextDisabled("Live Players is not available in this context.");
            break;
        case 2:
            RenderVaultSync();
            break;
        }
    }
    PS::HelpyImGuiTheme::EndPanel();
    ImGui::PopID();
    ImGui::PopStyleColor();
}

inline void RenderSavesHub() {
    const auto& theme = HelpyImGuiTheme::Current;
    static constexpr std::array<const char*, 4> saveTabs{
        "Cleanup Log",
        "Characters",
        "Worlds & Backups",
        "Save Converter"
    };
    HelpyMenu::Tabs("saves-cleanup-tabs", saveTabs, SaveManagementTab, false);
    auto surface = theme.panel;
    surface.w = std::max(0.94f, surface.w);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, surface);
    const int tab = std::clamp(SaveManagementTab, 0, 3);
    ImGui::PushID(100 + tab);
    const bool noOuterScroll = (tab != 1);
    const ImGuiWindowFlags panelFlags = noOuterScroll
        ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : 0;
    if (HelpyImGuiTheme::BeginPanel("##saves-cleanup-details", {0, 0}, true, panelFlags, true)) {
        switch (tab) {
        case 0:
            if (RenderCleanupLog) RenderCleanupLog();
            else ImGui::TextDisabled("Cleanup Log is not available in this context.");
            break;
        case 1:
            if (RenderCharacterSaves) RenderCharacterSaves();
            else ImGui::TextDisabled("Character editor is not available in this context.");
            break;
        case 2:
            if (RenderWorldsBackups) RenderWorldsBackups();
            else ImGui::TextDisabled("Worlds & Backups is not available in this context.");
            break;
        case 3:
            RenderSaveConverter();
            break;
        }
    }
    PS::HelpyImGuiTheme::EndPanel();
    ImGui::PopID();
    ImGui::PopStyleColor();
}

inline void Render() {
    if (ActiveSection == 1) RenderSavesHub();
    else RenderVaultHub();
}

inline void TrimMemory(bool hidden) noexcept {
    if (LiveTransfer.Active || OfflineCatalogWork.valid() || IconRetentionWork.valid()) return;
    std::unordered_map<std::string, std::shared_ptr<const Json>>().swap(CatalogByPid);
    std::unordered_map<std::string, std::shared_ptr<const Json>>().swap(CatalogByPath);
    ViewCache = VaultPresentationCache{};
    std::unordered_map<std::string, std::string>().swap(RetainedVaultIcons);
    std::unordered_set<std::string>().swap(AttemptedVaultIcons);
    std::vector<std::string>().swap(PendingVaultIconRetentions);
    OfflineCatalogScanned = false;
    LastSyncedCatalogGen = 0;
    LastSyncedLazyRows = 0;
    if (hidden) {
        std::map<std::string, RVF::CatalogRecord>().swap(PersistenceCatalog);
        std::vector<LeftItem>().swap(LeftItems);
        LiveInvSnapshot = Json::object();
        Vault = RVF::UnifiedVault{};
        Initialized = false;
    }
    ++VaultDataRevision;
}

} // namespace PS::RecoveryVaultPanel
