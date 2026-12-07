#pragma once
#if defined(RUNESCHEMA_CORE_RUST)
#include "runeschema_core.h"
#endif
// PC-wide Vault save file (%LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves\recovery-vault.json, format v2 with 60-slot paginated boxes)
// and safe backup-first character-save <-> vault item transfer engine.
// Unifies:
//  - Normal Vault tab: Shared PC-wide Vault with expandable 60-slot boxes (recovery-vault.json),
//  - Recovery tab: RSSaves kept items (rssaves.kept-items in RSSaves.sqlite3) + Save Bypass rescued loadout items.
// Every item records origin character name, GUID, mod name, source location, and timestamp.

#include "RSSavesWorldStore.h"
#include "RSSavesVaultSettings.h"
#include "GamePassXavCodec.h"
#include "SaveUnlockAnnotations.h"
#include "../helpy/source/plugins/recoveryvault/RecoveryVaultStore.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace PS::RecoveryVaultFile {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr int SlotsPerBox = 60;
inline constexpr int MaxBoxes = 50; // Up to 3,000 Vault slots

enum class StorageKind {
    SharedVaultFile,   // %LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves\recovery-vault.json (Normal Vault tab)
    RSSavesKeptItems,  // RSSaves.sqlite3 -> rssaves.kept-items (Recovery tab)
    UnplacedLoadout    // unplaced-loadout-<guid>.json (Recovery tab)
};

struct VaultEntry {
    StorageKind Storage = StorageKind::SharedVaultFile;
    std::string VaultId;              // Unique ID in recovery-vault.json (or synthetic key for RSSaves entries)
    int Box = 0;                      // 0-based 60-slot Vault box index (SharedVaultFile only)
    int Slot = -1;                    // 0..59 slot inside Box (SharedVaultFile only; -1 = unassigned)
    std::string ItemData;             // PersistenceID
    std::string DisplayName;          // Friendly name (if known)
    std::string Description;          // Item description retained in Vault ledger for offline readability
    std::string ModName;              // Owning mod or base-game source (if known)
    std::string AssetPath;            // Optional UObject asset path (e.g., /Game/.../DA_Foo.DA_Foo)
    std::string IconPath;             // Optional UI icon path for placard rendering offline
    std::string LedgerIconFile;       // Retained .rsicon filename under <RSSavesRoot>/vault-icons/
    std::string Category;             // Resolved game category (Weapons, Armor, Consumables, Resources, etc.)
    std::string GameTags;             // Native gameplay tags (e.g., Item.Equipment.Weapon...) for offline game filters
    std::vector<std::string> CustomTags; // User-defined custom Vault tags
    int Count = 1;
    double Durability = 1.0;
    std::string ItemGuid;             // Native item instance GUID (if present in Record)
    std::string OriginCharacterName;  // Character this item came from (or "Helpy Delivery")
    std::string OriginCharacterGuid;  // 32-char lowercase hex GUID
    std::string OriginSection;        // Inventory / PersonalInventory / Loadout / Helpy Cart / Kept by RSSaves / etc.
    std::string OriginSlot;
    std::string DepositedUtc;
    Json Record = Json::object();     // Full native save item Record JSON
    // For RSSaves-backed entries:
    std::size_t SourceIndex = 0;
    std::int64_t SourceRevision = 0;
};

struct SharedVaultData {
    int BoxCount = 1;
    std::vector<std::string> BoxNames{"Box 1"};
    std::vector<VaultEntry> Items;
};

enum class SaveSourceKind {
    SteamEpicFile,    // Direct offline edit on %LOCALAPPDATA%\RSDragonwilds\Saved\SaveCharacters\*.json
    GamePassJournal,  // Read from WinGdkNative.sqlite3 (or queued transfer); writes to vault-gamepass-queue/<guid>.json
    ReadOnlySnapshot  // Portable mirror / backup snapshot (read-only deposit source)
};

struct SaveSource {
    SaveSourceKind Kind = SaveSourceKind::SteamEpicFile;
    std::string Id;
    std::string Label;
    std::string CharacterName;
    std::string CharacterGuid;
    fs::path FilePath;
    bool Writable = false;       // True for SteamEpicFile and GamePassJournal
    bool QueuedPending = false;  // True when a GamePassJournal transfer is queued for next Game Pass load
    std::string KindLabel;       // "Steam / Epic", "Xbox / Game Pass", "Portable Mirror"
};

struct SaveItemRow {
    std::string Section;     // Inventory / PersonalInventory / Loadout
    std::string Slot;
    std::string ItemData;
    std::string ItemGuid;
    int Count = 1;
    double Durability = 1.0;
    bool IsInventoryRef = false; // Loadout pointer to an Inventory slot
    Json Record = Json::object();
    std::string DisplayName;
    std::string Description;
    std::string ModName;
    std::string AssetPath;
    std::string IconPath;
    std::string LedgerIconFile;
    std::string Category;
    std::string GameTags;
};

inline fs::path VaultFilePath(const fs::path& j4sRoot) {
    return j4sRoot / L"recovery-vault.json";
}

inline fs::path VaultIconsDir(const fs::path& j4sRoot) {
    return j4sRoot / L"vault-icons";
}

inline std::string SafeVaultIconFilename(std::string_view iconPath) {
    if (iconPath.empty()) return {};
    return RSSavesWorldStore::Sha256Hex(iconPath).substr(0, 24) + ".rsicon";
}

inline bool IsValidVaultIconFilename(std::string_view filename) {
    if (filename.size() != 31 || !filename.ends_with(".rsicon")) return false;
    for (std::size_t i = 0; i < 24; ++i) {
        const unsigned char c = static_cast<unsigned char>(filename[i]);
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

inline std::string RetainVaultIcon(const fs::path& j4sRoot, std::string_view iconPath,
    int width, int height, const std::vector<unsigned char>& rgbaPixels) {
    if (j4sRoot.empty() || iconPath.empty() || width < 1 || height < 1 || width > 256 || height > 256)
        return {};
    const std::size_t expected = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    if (rgbaPixels.size() != expected) return {};
    const auto filename = SafeVaultIconFilename(iconPath);
    if (!IsValidVaultIconFilename(filename)) return {};
    const auto dir = VaultIconsDir(j4sRoot);
    const auto iconFile = dir / RSSavesWorldStore::Utf8ToWide(filename);
    std::error_code ec;
    if (fs::is_regular_file(iconFile, ec) && !ec && fs::file_size(iconFile, ec) == 16u + expected && !ec)
        return filename;
    std::string raw(16u + expected, '\0');
    std::memcpy(raw.data(), "RSI3", 4);
    const std::uint32_t w = static_cast<std::uint32_t>(width);
    const std::uint32_t h = static_cast<std::uint32_t>(height);
    const std::uint32_t b = static_cast<std::uint32_t>(expected);
    std::memcpy(raw.data() + 4, &w, 4);
    std::memcpy(raw.data() + 8, &h, 4);
    std::memcpy(raw.data() + 12, &b, 4);
    std::memcpy(raw.data() + 16, rgbaPixels.data(), expected);
    RSSavesWorldStore::WriteAtomicVerified(iconFile, raw);
    const auto sidecar = fs::path(iconFile.wstring() + L".json");
    const Json meta = {{"Icon", std::string(iconPath)}};
    try { RSSavesWorldStore::WriteAtomicVerified(sidecar, meta.dump()); } catch (...) {}
    return filename;
}

inline fs::path ResolveVaultIconPath(const fs::path& j4sRoot, std::string_view iconPath,
    std::string_view ledgerIconFile = {}) {
    if (j4sRoot.empty()) return {};
    const auto dir = VaultIconsDir(j4sRoot);
    std::error_code ec;
    if (IsValidVaultIconFilename(ledgerIconFile)) {
        const auto p = dir / RSSavesWorldStore::Utf8ToWide(ledgerIconFile);
        if (fs::is_regular_file(p, ec) && !ec) return p;
    }
    if (!iconPath.empty()) {
        const auto p = dir / RSSavesWorldStore::Utf8ToWide(SafeVaultIconFilename(iconPath));
        if (fs::is_regular_file(p, ec) && !ec) return p;
    }
    return {};
}

inline std::string NormalizeCustomTag(std::string_view raw) {
    std::string out;
    out.reserve(std::min<std::size_t>(raw.size(), 40));
    bool prevSpace = true;
    for (unsigned char c : raw) {
        if (c < 32 || c == 127) continue;
        if (std::isspace(c)) {
            if (!prevSpace && !out.empty() && out.size() < 40) {
                out.push_back(' ');
                prevSpace = true;
            }
            continue;
        }
        if (out.empty() && c == '#') continue; // strip optional leading '#'
        if (out.size() >= 40) break;
        out.push_back(static_cast<char>(c));
        prevSpace = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

inline std::vector<std::string> NormalizeCustomTags(const std::vector<std::string>& input) {
    std::vector<std::string> out;
    std::set<std::string> seenLower;
    for (const auto& raw : input) {
        auto clean = NormalizeCustomTag(raw);
        if (clean.empty()) continue;
        std::string low = clean;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (seenLower.insert(std::move(low)).second) {
            out.push_back(std::move(clean));
            if (out.size() >= 24) break;
        }
    }
    return out;
}

inline std::string NewRandomHexGuid() {
    std::random_device rd;
    std::array<std::uint32_t, 4> words{rd(), rd(), rd(), rd()};
    char buf[33]{};
    std::snprintf(buf, sizeof(buf), "%08X%08X%08X%08X", words[0], words[1], words[2], words[3]);
    return buf;
}

inline std::string NewVaultId() {
    return "v-" + RSSavesWorldStore::UtcStampCompact() + "-" + NewRandomHexGuid().substr(0, 8);
}

inline std::pair<int, int> FindFirstFreeSlotInSet(const std::set<std::pair<int, int>>& occupied,
    int rawBoxCount, int preferredBox = -1, int preferredSlot = -1) {
    const int boxCount = std::clamp(rawBoxCount, 1, MaxBoxes);
    if (preferredBox >= 0 && preferredBox < boxCount && preferredSlot >= 0 && preferredSlot < SlotsPerBox
        && !occupied.contains({preferredBox, preferredSlot})) {
        return {preferredBox, preferredSlot};
    }
    if (preferredBox >= 0 && preferredBox < boxCount) {
        for (int s = 0; s < SlotsPerBox; ++s) {
            if (!occupied.contains({preferredBox, s})) return {preferredBox, s};
        }
    }
    for (int b = 0; b < boxCount; ++b) {
        for (int s = 0; s < SlotsPerBox; ++s) {
            if (!occupied.contains({b, s})) return {b, s};
        }
    }
    return {-1, -1};
}

inline std::pair<int, int> FindFirstFreeSlot(const SharedVaultData& data, int preferredBox = -1, int preferredSlot = -1) {
    std::set<std::pair<int, int>> occupied;
    for (const auto& e : data.Items) {
        if (e.Box >= 0 && e.Slot >= 0 && e.Slot < SlotsPerBox)
            occupied.insert({e.Box, e.Slot});
    }
    return FindFirstFreeSlotInSet(occupied, data.BoxCount, preferredBox, preferredSlot);
}

inline void NormalizeSharedVault(SharedVaultData& data) {
    data.BoxCount = std::clamp(data.BoxCount, 1, MaxBoxes);
    std::set<std::pair<int, int>> occupied;
    // First pass: keep valid non-colliding (Box, Slot) assignments
    std::vector<std::size_t> needsSlot;
    for (std::size_t i = 0; i < data.Items.size(); ++i) {
        auto& e = data.Items[i];
        if (e.Box >= 0 && e.Box < MaxBoxes && e.Slot >= 0 && e.Slot < SlotsPerBox
            && !occupied.contains({e.Box, e.Slot})) {
            occupied.insert({e.Box, e.Slot});
            if (e.Box + 1 > data.BoxCount) data.BoxCount = e.Box + 1;
        } else {
            e.Box = 0;
            e.Slot = -1;
            needsSlot.push_back(i);
        }
    }
    // Second pass: assign free slots sequentially for v1/unassigned items, growing BoxCount if needed
    for (const std::size_t idx : needsSlot) {
        bool placed = false;
        for (int b = 0; b < MaxBoxes && !placed; ++b) {
            for (int s = 0; s < SlotsPerBox; ++s) {
                if (!occupied.contains({b, s})) {
                    data.Items[idx].Box = b;
                    data.Items[idx].Slot = s;
                    occupied.insert({b, s});
                    if (b + 1 > data.BoxCount) data.BoxCount = b + 1;
                    placed = true;
                    break;
                }
            }
        }
    }
    data.BoxCount = std::clamp(data.BoxCount, 1, MaxBoxes);
    if (static_cast<int>(data.BoxNames.size()) > data.BoxCount)
        data.BoxNames.resize(static_cast<std::size_t>(data.BoxCount));
    for (int i = 0; i < data.BoxCount; ++i) {
        if (i >= static_cast<int>(data.BoxNames.size())) {
            data.BoxNames.push_back("Box " + std::to_string(i + 1));
        } else if (data.BoxNames[i].empty()) {
            data.BoxNames[i] = "Box " + std::to_string(i + 1);
        }
    }
}

inline SharedVaultData ReadSharedVault(const fs::path& j4sRoot) {
    SharedVaultData out;
    const auto path = VaultFilePath(j4sRoot);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return out;
    const auto text = RSSavesWorldStore::ReadBinary(path, 32 * 1024 * 1024);
    const auto doc = Json::parse(text, nullptr, false);
    if (!doc.is_object()) return out;
    const int fmt = doc.value("format", 0);
    if (fmt != 1 && fmt != 2) return out;
    out.BoxCount = std::clamp(doc.value("boxCount", 1), 1, MaxBoxes);
    out.BoxNames.clear();
    if (doc.contains("boxNames") && doc["boxNames"].is_array()) {
        for (const auto& n : doc["boxNames"]) {
            if (n.is_string()) out.BoxNames.push_back(n.get<std::string>());
        }
    }
    if (doc.contains("items") && doc["items"].is_array()) {
        for (const auto& row : doc["items"]) {
            if (!row.is_object()) continue;
            VaultEntry e;
            e.Storage = StorageKind::SharedVaultFile;
            e.VaultId = row.value("vaultId", std::string{});
            e.Box = row.value("box", 0);
            e.Slot = row.value("slot", -1);
            e.ItemData = row.value("itemData", std::string{});
            e.DisplayName = row.value("displayName", std::string{});
            e.Description = row.value("description", std::string{});
            e.ModName = row.value("modName", std::string{});
            e.AssetPath = row.value("assetPath", std::string{});
            e.IconPath = row.value("iconPath", std::string{});
            e.LedgerIconFile = row.value("ledgerIconFile", std::string{});
            e.Category = row.value("category", std::string{});
            e.GameTags = row.value("gameTags", std::string{});
            if (row.contains("tags") && row["tags"].is_array()) {
                std::vector<std::string> rawTags;
                for (const auto& t : row["tags"]) if (t.is_string()) rawTags.push_back(t.get<std::string>());
                e.CustomTags = NormalizeCustomTags(rawTags);
            }
            e.Count = std::clamp(row.value("count", 1), 1, 10000);
            e.Durability = std::clamp(row.value("durability", 1.0), 0.0, 1.0);
            e.ItemGuid = row.value("itemGuid", std::string{});
            e.OriginCharacterName = row.value("originCharacterName", std::string("Unknown character"));
            e.OriginCharacterGuid = RecoveryVault::NormalizeGuid(row.value("originCharacterGuid", std::string{}));
            e.OriginSection = row.value("originSection", std::string("Inventory"));
            e.OriginSlot = row.value("originSlot", std::string{});
            e.DepositedUtc = row.value("depositedUtc", std::string{});
            if (row.contains("record") && row["record"].is_object()) e.Record = row["record"];
            if (e.ItemData.empty() && e.Record.contains("ItemData") && e.Record["ItemData"].is_string())
                e.ItemData = e.Record["ItemData"].get<std::string>();
            if (e.VaultId.empty()) e.VaultId = NewVaultId();
            if (!e.ItemData.empty()) out.Items.push_back(std::move(e));
        }
    }
    NormalizeSharedVault(out);
    return out;
}

inline void WriteSharedVault(const fs::path& j4sRoot, SharedVaultData data) {
    NormalizeSharedVault(data);
    Json arr = Json::array();
    for (const auto& e : data.Items) {
        if (e.ItemData.empty()) continue;
        Json rec = e.Record.is_object() && !e.Record.empty() ? e.Record : Json{
            {"ItemData", e.ItemData},
            {"GUID", e.ItemGuid.empty() ? NewRandomHexGuid() : e.ItemGuid},
            {"Count", std::clamp(e.Count, 1, 10000)}
        };
        Json customTagsJson = Json::array();
        for (const auto& t : NormalizeCustomTags(e.CustomTags)) customTagsJson.push_back(t);
        arr.push_back({
            {"vaultId", e.VaultId.empty() ? NewVaultId() : e.VaultId},
            {"box", std::clamp(e.Box, 0, MaxBoxes - 1)},
            {"slot", std::clamp(e.Slot, 0, SlotsPerBox - 1)},
            {"itemData", e.ItemData},
            {"displayName", e.DisplayName},
            {"description", e.Description},
            {"modName", e.ModName},
            {"assetPath", e.AssetPath},
            {"iconPath", e.IconPath},
            {"ledgerIconFile", e.LedgerIconFile},
            {"category", e.Category},
            {"gameTags", e.GameTags},
            {"tags", std::move(customTagsJson)},
            {"count", std::clamp(e.Count, 1, 10000)},
            {"durability", std::clamp(e.Durability, 0.0, 1.0)},
            {"itemGuid", e.ItemGuid},
            {"originCharacterName", e.OriginCharacterName.empty() ? std::string("Unknown character") : e.OriginCharacterName},
            {"originCharacterGuid", e.OriginCharacterGuid},
            {"originSection", e.OriginSection},
            {"originSlot", e.OriginSlot},
            {"depositedUtc", e.DepositedUtc.empty() ? RSSavesWorldStore::UtcStampIso() : e.DepositedUtc},
            {"record", std::move(rec)}
        });
    }
    Json names = Json::array();
    for (const auto& n : data.BoxNames) names.push_back(n);
    const Json doc = {
        {"format", 2},
        {"updatedUtc", RSSavesWorldStore::UtcStampIso()},
        {"slotsPerBox", SlotsPerBox},
        {"boxCount", data.BoxCount},
        {"boxNames", std::move(names)},
        {"items", std::move(arr)}
    };
    RSSavesWorldStore::WriteAtomicVerified(VaultFilePath(j4sRoot), doc.dump(2));
}

inline std::vector<VaultEntry> ReadSharedVaultEntries(const fs::path& j4sRoot) {
    return ReadSharedVault(j4sRoot).Items;
}

inline int AddVaultBox(const fs::path& j4sRoot, const std::string& customName = {}) {
    auto data = ReadSharedVault(j4sRoot);
    if (data.BoxCount >= MaxBoxes)
        throw std::runtime_error("Vault already has the maximum of " + std::to_string(MaxBoxes) + " boxes.");
    ++data.BoxCount;
    data.BoxNames.push_back(customName.empty() ? ("Box " + std::to_string(data.BoxCount)) : customName);
    WriteSharedVault(j4sRoot, data);
    return data.BoxCount - 1;
}

inline bool RenameVaultBox(const fs::path& j4sRoot, int boxIndex, std::string_view rawName) {
    auto data = ReadSharedVault(j4sRoot);
    if (boxIndex < 0 || boxIndex >= data.BoxCount) return false;
    auto clean = NormalizeCustomTag(rawName);
    if (clean.empty()) clean = "Box " + std::to_string(boxIndex + 1);
    if (static_cast<int>(data.BoxNames.size()) <= boxIndex)
        data.BoxNames.resize(static_cast<std::size_t>(data.BoxCount));
    if (data.BoxNames[static_cast<std::size_t>(boxIndex)] == clean) return true;
    data.BoxNames[static_cast<std::size_t>(boxIndex)] = std::move(clean);
    WriteSharedVault(j4sRoot, std::move(data));
    return true;
}

inline bool SetVaultItemTags(const fs::path& j4sRoot, const std::string& vaultId, const std::vector<std::string>& tags) {
    if (vaultId.empty()) return false;
    auto data = ReadSharedVault(j4sRoot);
    auto it = std::find_if(data.Items.begin(), data.Items.end(),
        [&](const VaultEntry& e) { return e.VaultId == vaultId; });
    if (it == data.Items.end()) return false;
    auto normalized = NormalizeCustomTags(tags);
    if (it->CustomTags == normalized) return true;
    it->CustomTags = std::move(normalized);
    WriteSharedVault(j4sRoot, std::move(data));
    return true;
}

inline bool AddVaultItemTag(const fs::path& j4sRoot, const std::string& vaultId, std::string_view tag) {
    const auto clean = NormalizeCustomTag(tag);
    if (vaultId.empty() || clean.empty()) return false;
    auto data = ReadSharedVault(j4sRoot);
    auto it = std::find_if(data.Items.begin(), data.Items.end(),
        [&](const VaultEntry& e) { return e.VaultId == vaultId; });
    if (it == data.Items.end()) return false;
    auto tags = it->CustomTags;
    tags.push_back(clean);
    auto normalized = NormalizeCustomTags(tags);
    if (it->CustomTags == normalized) return true;
    it->CustomTags = std::move(normalized);
    WriteSharedVault(j4sRoot, std::move(data));
    return true;
}

inline bool RemoveVaultItemTag(const fs::path& j4sRoot, const std::string& vaultId, std::string_view tag) {
    if (vaultId.empty() || tag.empty()) return false;
    auto data = ReadSharedVault(j4sRoot);
    auto it = std::find_if(data.Items.begin(), data.Items.end(),
        [&](const VaultEntry& e) { return e.VaultId == vaultId; });
    if (it == data.Items.end()) return false;
    auto lower = [](std::string_view s) {
        std::string r(s);
        for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return r;
    };
    const auto needle = lower(NormalizeCustomTag(tag));
    const auto before = it->CustomTags.size();
    std::erase_if(it->CustomTags, [&](const std::string& existing) { return lower(existing) == needle; });
    if (it->CustomTags.size() == before) return false;
    WriteSharedVault(j4sRoot, std::move(data));
    return true;
}

inline bool SetVaultItemCount(const fs::path& j4sRoot, const std::string& vaultId, int newCount) {
    if (vaultId.empty()) return false;
#if defined(RUNESCHEMA_CORE_RUST)
    const auto rootU8 = j4sRoot.u8string();
    const std::string rootStr(reinterpret_cast<const char*>(rootU8.data()), rootU8.size());
    char* err = nullptr;
    const bool ok = rs_core_vault_set_item_count(rootStr.c_str(), vaultId.c_str(), newCount, &err);
    if (err) {
        std::string msg(err);
        rs_core_free_string(err);
        throw std::runtime_error(msg);
    }
    return ok;
#else
    const int clamped = std::clamp(newCount, 1, 10000);
    auto data = ReadSharedVault(j4sRoot);
    auto it = std::find_if(data.Items.begin(), data.Items.end(),
        [&](const VaultEntry& e) { return e.VaultId == vaultId; });
    if (it == data.Items.end()) return false;
    it->Count = clamped;
    if (it->Record.is_object()) {
        it->Record["Count"] = clamped;
        if (it->Record.contains("StackSize")) it->Record["StackSize"] = clamped;
        if (it->Record.contains("Quantity")) it->Record["Quantity"] = clamped;
        if (it->Record.contains("Amount")) it->Record["Amount"] = clamped;
    }
    WriteSharedVault(j4sRoot, std::move(data));
    return true;
#endif
}

inline bool MoveVaultItemSlot(const fs::path& j4sRoot, const std::string& vaultId, int targetBox, int targetSlot) {
    auto data = ReadSharedVault(j4sRoot);
    if (targetBox < 0 || targetBox >= data.BoxCount || targetSlot < 0 || targetSlot >= SlotsPerBox)
        return false;
    auto it = std::find_if(data.Items.begin(), data.Items.end(),
        [&](const VaultEntry& e) { return e.VaultId == vaultId; });
    if (it == data.Items.end()) return false;
    if (it->Box == targetBox && it->Slot == targetSlot) return true;
    auto other = std::find_if(data.Items.begin(), data.Items.end(),
        [&](const VaultEntry& e) { return e.Box == targetBox && e.Slot == targetSlot; });
    const int oldBox = it->Box;
    const int oldSlot = it->Slot;
    it->Box = targetBox;
    it->Slot = targetSlot;
    if (other != data.Items.end() && other != it) {
        other->Box = oldBox;
        other->Slot = oldSlot;
    }
    WriteSharedVault(j4sRoot, std::move(data));
    return true;
}

inline std::size_t MoveVaultItemsToBox(const fs::path& j4sRoot, const std::vector<std::string>& vaultIds, int targetBox, bool autoCreateBox = true) {
    if (vaultIds.empty() || targetBox < 0) return 0;
    auto data = ReadSharedVault(j4sRoot);
    while (targetBox >= data.BoxCount) {
        if (!autoCreateBox || data.BoxCount >= MaxBoxes) return 0;
        ++data.BoxCount;
        data.BoxNames.push_back("Box " + std::to_string(data.BoxCount));
    }
    const std::set<std::string> movingSet(vaultIds.begin(), vaultIds.end());
    std::set<std::pair<int, int>> occupied;
    for (const auto& e : data.Items) {
        if (!movingSet.contains(e.VaultId) && e.Box >= 0 && e.Slot >= 0 && e.Slot < SlotsPerBox) {
            occupied.insert({e.Box, e.Slot});
        }
    }
    std::size_t moved = 0;
    for (const auto& id : vaultIds) {
        auto it = std::find_if(data.Items.begin(), data.Items.end(), [&](const VaultEntry& e) { return e.VaultId == id; });
        if (it == data.Items.end()) continue;
        auto [box, slot] = FindFirstFreeSlotInSet(occupied, data.BoxCount, targetBox, -1);
        if (box < 0) {
            if (autoCreateBox && data.BoxCount < MaxBoxes) {
                box = data.BoxCount;
                slot = 0;
                ++data.BoxCount;
                data.BoxNames.push_back("Box " + std::to_string(data.BoxCount));
            } else {
                break;
            }
        }
        it->Box = box;
        it->Slot = slot;
        occupied.insert({box, slot});
        ++moved;
    }
    if (moved > 0) WriteSharedVault(j4sRoot, std::move(data));
    return moved;
}

inline VaultEntry DepositToSharedVault(const fs::path& j4sRoot, VaultEntry entry,
    int preferredBox = -1, int preferredSlot = -1, bool autoCreateBox = true) {
    if (entry.ItemData.empty()) throw std::runtime_error("Cannot deposit an item without ItemData identity");
    entry.Storage = StorageKind::SharedVaultFile;
    if (entry.VaultId.empty()) entry.VaultId = NewVaultId();
    if (entry.DepositedUtc.empty()) entry.DepositedUtc = RSSavesWorldStore::UtcStampIso();
    entry.Count = std::clamp(entry.Count, 1, 10000);
    entry.Durability = std::clamp(entry.Durability, 0.0, 1.0);
    if (!entry.Record.is_object() || entry.Record.empty()) {
        entry.Record = {
            {"ItemData", entry.ItemData},
            {"GUID", entry.ItemGuid.empty() ? NewRandomHexGuid() : entry.ItemGuid},
            {"Count", entry.Count}
        };
    }
    auto data = ReadSharedVault(j4sRoot);
    auto [box, slot] = FindFirstFreeSlot(data, preferredBox, preferredSlot);
    if (box < 0) {
        if (autoCreateBox && data.BoxCount < MaxBoxes) {
            box = data.BoxCount;
            slot = 0;
            ++data.BoxCount;
            data.BoxNames.push_back("Box " + std::to_string(data.BoxCount));
        } else {
            throw std::runtime_error("All Vault boxes are full. Click '+ New 60-Slot Box' to expand your Vault.");
        }
    }
    entry.Box = box;
    entry.Slot = slot;
    data.Items.push_back(entry);
    WriteSharedVault(j4sRoot, std::move(data));
    return entry;
}

struct BatchDepositResult {
    std::size_t Deposited = 0;
    int FirstBox = 0;
    int LastBox = 0;
    bool CreatedNewBox = false;
};

inline BatchDepositResult DepositBatchToVault(const fs::path& j4sRoot, std::vector<VaultEntry> entries,
    int preferredBox = 0, bool autoCreateBox = true) {
    BatchDepositResult res;
    if (entries.empty()) return res;
    auto data = ReadSharedVault(j4sRoot);
    std::set<std::pair<int, int>> occupied;
    for (const auto& e : data.Items) {
        if (e.Box >= 0 && e.Slot >= 0 && e.Slot < SlotsPerBox) occupied.insert({e.Box, e.Slot});
    }
    const int initialBoxes = data.BoxCount;
    bool firstSet = false;
    for (auto& entry : entries) {
        if (entry.ItemData.empty()) continue;
        entry.Storage = StorageKind::SharedVaultFile;
        if (entry.VaultId.empty()) entry.VaultId = NewVaultId();
        if (entry.DepositedUtc.empty()) entry.DepositedUtc = RSSavesWorldStore::UtcStampIso();
        entry.Count = std::clamp(entry.Count, 1, 10000);
        entry.Durability = std::clamp(entry.Durability, 0.0, 1.0);
        if (!entry.Record.is_object() || entry.Record.empty()) {
            entry.Record = {
                {"ItemData", entry.ItemData},
                {"GUID", entry.ItemGuid.empty() ? NewRandomHexGuid() : entry.ItemGuid},
                {"Count", entry.Count}
            };
        }
        auto [box, slot] = FindFirstFreeSlotInSet(occupied, data.BoxCount, preferredBox, -1);
        if (box < 0) {
            if (autoCreateBox && data.BoxCount < MaxBoxes) {
                box = data.BoxCount;
                slot = 0;
                ++data.BoxCount;
                data.BoxNames.push_back("Box " + std::to_string(data.BoxCount));
            } else {
                throw std::runtime_error("Vault is full (" + std::to_string(MaxBoxes) + " boxes). Clear space before delivering more items.");
            }
        }
        entry.Box = box;
        entry.Slot = slot;
        occupied.insert({box, slot});
        if (!firstSet) { res.FirstBox = box; firstSet = true; }
        res.LastBox = box;
        data.Items.push_back(std::move(entry));
        ++res.Deposited;
    }
    res.CreatedNewBox = data.BoxCount > initialBoxes;
    if (res.Deposited > 0) WriteSharedVault(j4sRoot, std::move(data));
    return res;
}

inline void RemoveFromSharedVault(const fs::path& j4sRoot, const std::set<std::string>& vaultIds) {
    if (vaultIds.empty()) return;
    auto data = ReadSharedVault(j4sRoot);
    const auto before = data.Items.size();
    std::erase_if(data.Items, [&](const VaultEntry& e) { return vaultIds.contains(e.VaultId); });
    if (data.Items.size() != before) WriteSharedVault(j4sRoot, std::move(data));
}

// Unified read of ALL items currently in the PC-wide Vault:
// 1. Shared (Normal Vault tab — paginated 60-slot boxes in recovery-vault.json)
// 2. RecoveryItems (Recovery tab — rssaves.kept-items + unplaced-loadout-*.json)
// 3. Items (combined Shared.Items + RecoveryItems)
struct UnifiedVault {
    SharedVaultData Shared;
    std::vector<VaultEntry> RecoveryItems;
    std::vector<VaultEntry> Items;
    RecoveryVault::VaultSnapshot RSSavesSnapshot;
};

inline UnifiedVault LoadUnifiedVault(const fs::path& j4sRoot) {
    UnifiedVault out;
    out.Shared = ReadSharedVault(j4sRoot);
    out.Items = out.Shared.Items;
    out.RSSavesSnapshot = RecoveryVault::ScanVault(j4sRoot);
    for (const auto& ch : out.RSSavesSnapshot.Characters) {
        for (const auto& item : ch.Items) {
            VaultEntry e;
            e.Storage = item.Source == RecoveryVault::ItemSource::KeptItems
                ? StorageKind::RSSavesKeptItems : StorageKind::UnplacedLoadout;
            e.VaultId = (item.Source == RecoveryVault::ItemSource::KeptItems ? "rs-kept:" : "rs-bypass:")
                + ch.Guid + ":" + std::to_string(item.Index);
            e.Box = -1;
            e.Slot = -1;
            e.ItemData = item.ItemData;
            e.DisplayName = item.ItemData;
            e.Count = item.Count;
            e.Durability = item.Durability;
            e.ItemGuid = item.Guid;
            e.OriginCharacterName = ch.DisplayName;
            e.OriginCharacterGuid = ch.Guid;
            e.OriginSection = item.Source == RecoveryVault::ItemSource::KeptItems
                ? ("Kept by RSSaves (" + item.Section + ")")
                : "Save Bypass Rescued Loadout";
            e.OriginSlot = item.Slot;
            e.SourceIndex = item.Index;
            e.SourceRevision = ch.ItemsRevision;
            if (item.RawEntry.is_object() && item.RawEntry.contains("Record") && item.RawEntry["Record"].is_object())
                e.Record = item.RawEntry["Record"];
            else
                e.Record = {{"ItemData", item.ItemData}, {"GUID", item.Guid.empty() ? NewRandomHexGuid() : item.Guid}, {"Count", item.Count}};
            out.RecoveryItems.push_back(e);
            out.Items.push_back(std::move(e));
        }
    }
    return out;
}

inline void RetireUnifiedEntries(const fs::path& j4sRoot, const std::vector<VaultEntry>& retired) {
    std::set<std::string> sharedIds;
    std::map<std::pair<std::string, std::int64_t>, std::vector<RecoveryVault::VaultItemKey>> rssavesByChar;
    for (const auto& e : retired) {
        if (e.Storage == StorageKind::SharedVaultFile) {
            sharedIds.insert(e.VaultId);
        } else {
            const auto src = e.Storage == StorageKind::RSSavesKeptItems
                ? RecoveryVault::ItemSource::KeptItems : RecoveryVault::ItemSource::UnplacedLoadout;
            rssavesByChar[{e.OriginCharacterGuid, e.SourceRevision}].push_back({src, e.SourceIndex, e.ItemGuid, e.ItemData});
        }
    }
    if (!sharedIds.empty()) RemoveFromSharedVault(j4sRoot, sharedIds);
    for (const auto& [charAndRev, keys] : rssavesByChar) {
        RecoveryVault::RetireVaultItems(j4sRoot, charAndRev.first, charAndRev.second, keys);
    }
}

// Moves a recovered item from the Recovery tab (RSSaves kept items / Save Bypass loadout)
// into a normal 60-slot Vault box. Deposits first, then retires only after atomic commit succeeds.
inline VaultEntry MoveRecoveryToVaultBox(const fs::path& j4sRoot, const VaultEntry& recoveryEntry,
    int preferredBox = 0, int preferredSlot = -1) {
    if (recoveryEntry.Storage == StorageKind::SharedVaultFile)
        throw std::runtime_error("Item is already in a Vault box");
    VaultEntry copy = recoveryEntry;
    copy.Storage = StorageKind::SharedVaultFile;
    copy.VaultId = NewVaultId();
    copy.DepositedUtc = RSSavesWorldStore::UtcStampIso();
    copy.Box = 0;
    copy.Slot = -1;
    const auto placed = DepositToSharedVault(j4sRoot, std::move(copy), preferredBox, preferredSlot, true);
    RetireUnifiedEntries(j4sRoot, {recoveryEntry});
    return placed;
}

inline std::string ReadGamePassJournalDocument(const fs::path& j4sRoot, std::string_view rawGuid) {
    const auto guid = RecoveryVault::NormalizeGuid(rawGuid);
    if (guid.empty()) throw std::runtime_error("Invalid Game Pass character GUID");
    // If an offline transfer is already queued for this Xbox character, read it so additional transfers stack cleanly.
    const auto queued = RSSavesVaultSettings::GamePassQueuePath(guid, j4sRoot);
    std::error_code ec;
    if (!queued.empty() && fs::is_regular_file(queued, ec))
        return RSSavesWorldStore::ReadBinary(queued, 16 * 1024 * 1024);
    const auto dbPath = j4sRoot / L"WinGdkNative.sqlite3";
    if (fs::is_regular_file(dbPath, ec)) {
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(dbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK && rawDb) {
            std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
            sqlite3_busy_timeout(rawDb, 200);
            sqlite3_stmt* rawStmt = nullptr;
            if (sqlite3_prepare_v2(rawDb, "SELECT payload FROM native_characters WHERE character=?1", -1, &rawStmt, nullptr) == SQLITE_OK && rawStmt) {
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(rawStmt, sqlite3_finalize);
                sqlite3_bind_text(rawStmt, 1, guid.data(), static_cast<int>(guid.size()), SQLITE_STATIC);
                if (sqlite3_step(rawStmt) == SQLITE_ROW) {
                    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(rawStmt, 0));
                    const int pLen = sqlite3_column_bytes(rawStmt, 0);
                    if (pPtr && pLen > 0) return std::string(pPtr, static_cast<std::size_t>(pLen));
                }
            }
        } else if (rawDb) {
            sqlite3_close(rawDb);
        }
    }
    // Fallback to raw Xbox SystemAppData\wgs containers when character has not yet been journaled by RSSaves
    for (const auto& c : GamePassXavCodec::ListWgsContainers()) {
        if (!c.IsCharacterJson) continue;
        try {
            const auto raw = GamePassXavCodec::ReadWgsBlobShared(c.BlobPath, 16 * 1024 * 1024);
            const auto doc = Json::parse(raw.begin(), raw.end(), nullptr, false);
            if (!doc.is_object() || !doc.contains("meta_data") || !doc["meta_data"].is_object()) continue;
            if (RecoveryVault::NormalizeGuid(doc["meta_data"].value("char_guid", std::string{})) == guid)
                return raw;
        } catch (...) {}
    }
    throw std::runtime_error("Game Pass character not found in WinGdkNative.sqlite3 or SystemAppData\\wgs");
}

// Lists selectable local character saves (Steam/Epic), Xbox/Game Pass saved characters (WinGdkNative.sqlite3),
// and read-only portable mirrors (J4SSaves/saves/*.json) for the Left Panel.
inline std::vector<SaveSource> DiscoverSaveSources(const fs::path& j4sRoot) {
    std::vector<SaveSource> out;
    auto scanDir = [&](const fs::path& dir, SaveSourceKind kind, bool writable, const std::string& kindLabel, const std::string& prefix) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return;
        std::size_t count = 0;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (++count > 128) break;
            if (!entry.is_regular_file() || entry.path().extension() != L".json") continue;
            if (entry.file_size(ec) > 8 * 1024 * 1024) continue;
            try {
                const auto text = RSSavesWorldStore::ReadBinary(entry.path(), 8 * 1024 * 1024);
                const auto doc = Json::parse(text, nullptr, false);
                if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()) continue;
                std::string charName, charGuid;
                if (doc.contains("meta_data") && doc["meta_data"].is_object()) {
                    charGuid = RecoveryVault::NormalizeGuid(doc["meta_data"].value("char_guid", std::string{}));
                    if (doc["meta_data"].contains("char_name") && doc["meta_data"]["char_name"].is_string())
                        charName = doc["meta_data"]["char_name"].get<std::string>();
                }
                const auto stem = RSSavesWorldStore::WideToUtf8(entry.path().stem().wstring());
                if (charName.empty()) charName = stem;
                SaveSource src;
                src.Kind = kind;
                src.Id = prefix + ":" + stem;
                src.CharacterName = charName;
                src.CharacterGuid = charGuid;
                src.FilePath = entry.path();
                src.Writable = writable;
                src.KindLabel = kindLabel;
                src.Label = "[" + kindLabel + "] " + charName + (writable ? "" : " (Read-only)");
                out.push_back(std::move(src));
            } catch (...) {}
        }
    };
    scanDir(PS::RSSavesRoot::LocalSaveCharactersDir(j4sRoot),
        SaveSourceKind::SteamEpicFile, true, "Steam / Epic", "save");

    // Discover Xbox / Game Pass saved characters from WinGdkNative.sqlite3
    const auto gpDbPath = j4sRoot / L"WinGdkNative.sqlite3";
    std::error_code ec;
    if (fs::is_regular_file(gpDbPath, ec)) {
        const auto utf8Path = RSSavesWorldStore::WideToUtf8(gpDbPath.wstring());
        sqlite3* rawDb = nullptr;
        if (sqlite3_open_v2(utf8Path.c_str(), &rawDb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK && rawDb) {
            std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(rawDb, sqlite3_close);
            sqlite3_busy_timeout(rawDb, 200);
            sqlite3_stmt* rawStmt = nullptr;
            if (sqlite3_prepare_v2(rawDb, "SELECT character, payload FROM native_characters", -1, &rawStmt, nullptr) == SQLITE_OK && rawStmt) {
                std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(rawStmt, sqlite3_finalize);
                while (sqlite3_step(rawStmt) == SQLITE_ROW) {
                    const auto* cPtr = reinterpret_cast<const char*>(sqlite3_column_text(rawStmt, 0));
                    const auto* pPtr = reinterpret_cast<const char*>(sqlite3_column_blob(rawStmt, 1));
                    const int pLen = sqlite3_column_bytes(rawStmt, 1);
                    if (!cPtr || !pPtr || pLen <= 0) continue;
                    const auto guid = RecoveryVault::NormalizeGuid(cPtr);
                    if (guid.empty()) continue;
                    const auto doc = Json::parse(pPtr, pPtr + pLen, nullptr, false);
                    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()) continue;
                    std::string charName;
                    if (doc.contains("meta_data") && doc["meta_data"].is_object()
                        && doc["meta_data"].contains("char_name") && doc["meta_data"]["char_name"].is_string())
                        charName = doc["meta_data"]["char_name"].get<std::string>();
                    if (charName.empty()) charName = guid.substr(0, 8) + "...";
                    const auto qPath = RSSavesVaultSettings::GamePassQueuePath(guid, j4sRoot);
                    const bool queued = !qPath.empty() && fs::is_regular_file(qPath, ec);
                    SaveSource src;
                    src.Kind = SaveSourceKind::GamePassJournal;
                    src.Id = "gamepass:" + guid;
                    src.CharacterName = charName;
                    src.CharacterGuid = guid;
                    src.FilePath = gpDbPath;
                    src.Writable = true;
                    src.QueuedPending = queued;
                    src.KindLabel = "Xbox / Game Pass";
                    src.Label = "[Xbox / Game Pass] " + charName + (queued ? " [Transfer Queued]" : "");
                    out.push_back(std::move(src));
                }
            }
        } else if (rawDb) {
            sqlite3_close(rawDb);
        }
    }
    // Also discover Xbox / Game Pass characters directly from SystemAppData\wgs if not yet in WinGdkNative.sqlite3
    {
        std::set<std::string> seenGpGuids;
        for (const auto& existing : out) {
            if (existing.Kind == SaveSourceKind::GamePassJournal && !existing.CharacterGuid.empty())
                seenGpGuids.insert(existing.CharacterGuid);
        }
        for (const auto& c : GamePassXavCodec::ListWgsContainers()) {
            if (!c.IsCharacterJson) continue;
            try {
                const auto raw = GamePassXavCodec::ReadWgsBlobShared(c.BlobPath, 8 * 1024 * 1024);
                const auto doc = Json::parse(raw.begin(), raw.end(), nullptr, false);
                if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object()
                    || !doc.contains("meta_data") || !doc["meta_data"].is_object()) continue;
                const auto guid = RecoveryVault::NormalizeGuid(doc["meta_data"].value("char_guid", std::string{}));
                if (guid.empty() || !seenGpGuids.insert(guid).second) continue;
                std::string charName = doc["meta_data"].value("char_name", std::string{});
                if (charName.empty()) charName = guid.substr(0, 8) + "...";
                const auto qPath = RSSavesVaultSettings::GamePassQueuePath(guid, j4sRoot);
                const bool queued = !qPath.empty() && fs::is_regular_file(qPath, ec);
                SaveSource src;
                src.Kind = SaveSourceKind::GamePassJournal;
                src.Id = "gamepass:" + guid;
                src.CharacterName = charName;
                src.CharacterGuid = guid;
                src.FilePath = c.BlobPath;
                src.Writable = true;
                src.QueuedPending = queued;
                src.KindLabel = "Xbox / Game Pass";
                src.Label = "[Xbox / Game Pass] " + charName + (queued ? " [Transfer Queued]" : "");
                out.push_back(std::move(src));
            } catch (...) {}
        }
    }

    scanDir(j4sRoot / L"saves", SaveSourceKind::ReadOnlySnapshot, false, "Portable Mirror", "portable");
    scanDir(j4sRoot / L"portable", SaveSourceKind::ReadOnlySnapshot, false, "Portable Mirror", "portable2");
    scanDir(j4sRoot / L"characters", SaveSourceKind::ReadOnlySnapshot, false, "Synced Save", "savesync");
    std::sort(out.begin(), out.end(), [](const SaveSource& a, const SaveSource& b) {
        if (a.Writable != b.Writable) return a.Writable > b.Writable;
        if (a.Kind != b.Kind) return static_cast<int>(a.Kind) < static_cast<int>(b.Kind);
        if (a.CharacterName != b.CharacterName) return a.CharacterName < b.CharacterName;
        return a.Id < b.Id;
    });
    // Disambiguate characters sharing the same display label (e.g. multiple Xbox / Game Pass saves with the same name).
    std::map<std::string, int> labelCounts;
    for (const auto& s : out) ++labelCounts[s.Label];
    for (auto& s : out) {
        if (labelCounts[s.Label] > 1) {
            std::string suffix = !s.CharacterGuid.empty()
                ? s.CharacterGuid.substr(0, std::min<std::size_t>(6, s.CharacterGuid.size()))
                : s.Id;
            for (char& c : suffix) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            s.Label += " [" + suffix + "]";
        }
    }
    return out;
}

inline std::vector<SaveItemRow> ReadCharacterSaveItemsFromJson(std::string_view text) {
    std::vector<SaveItemRow> out;
    const auto doc = Json::parse(text.begin(), text.end());
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object())
        throw std::runtime_error("Selected file is not a valid character save");
    const auto& game = doc["GameProgress"];
    for (const auto* section : {"Inventory", "PersonalInventory", "Loadout"}) {
        if (!game.contains(section) || !game[section].is_object()) continue;
        for (const auto& [slot, rec] : game[section].items()) {
            if (slot == "MaxSlotIndex" || !rec.is_object()) continue;
            SaveItemRow row;
            row.Section = section;
            row.Slot = slot;
            row.Record = rec;
            row.IsInventoryRef = std::string_view(section) == "Loadout"
                && rec.contains("PlayerInventoryItemIndex") && !rec.contains("ItemData");
            if (row.IsInventoryRef) continue;
            row.ItemData = rec.value("ItemData", std::string{});
            if (row.ItemData.empty()) continue;
            row.ItemGuid = rec.contains("GUID") && rec["GUID"].is_string() ? rec["GUID"].get<std::string>() : std::string{};
            row.Count = RecoveryVault::ExtractCount(rec);
            row.Durability = RecoveryVault::ExtractDurability(rec);
            out.push_back(std::move(row));
        }
    }
    std::sort(out.begin(), out.end(), [](const SaveItemRow& a, const SaveItemRow& b) {
        if (a.Section != b.Section) return a.Section < b.Section;
        try { return std::stoi(a.Slot) < std::stoi(b.Slot); } catch (...) { return a.Slot < b.Slot; }
    });
    return out;
}

inline std::vector<SaveItemRow> ReadCharacterSaveItems(const fs::path& savePath) {
    return ReadCharacterSaveItemsFromJson(RSSavesWorldStore::ReadBinary(savePath, 16 * 1024 * 1024));
}

inline std::vector<SaveItemRow> ReadCharacterSaveItems(const fs::path& j4sRoot, const SaveSource& source) {
    if (source.Kind == SaveSourceKind::GamePassJournal)
        return ReadCharacterSaveItemsFromJson(ReadGamePassJournalDocument(j4sRoot, source.CharacterGuid));
    return ReadCharacterSaveItems(source.FilePath);
}

struct SaveInventoryImportResult {
    std::size_t Imported = 0;
    int FirstBox = 0;
    int LastBox = 0;
    bool CreatedNewBox = false;
    std::string CharacterName;
    std::string Message;
};

// Non-destructively imports all inventory items (Inventory, PersonalInventory, and standalone Loadout items)
// from any raw character save JSON payload directly into the PC-wide Shared Vault.
inline SaveInventoryImportResult ImportSaveJsonToVault(
    const fs::path& j4sRoot,
    std::string_view rawSaveJson,
    std::string_view fallbackCharacterName,
    std::string_view sourceOriginLabel = "Imported Save",
    int preferredBox = 0,
    const std::function<void(VaultEntry&)>& enrichEntry = {}) {
    const auto doc = Json::parse(rawSaveJson.begin(), rawSaveJson.end());
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object())
        throw std::runtime_error("Selected file is not a valid Dragonwilds character save (.json)");

    std::string charName, charGuid;
    if (doc.contains("meta_data") && doc["meta_data"].is_object()) {
        charGuid = RecoveryVault::NormalizeGuid(doc["meta_data"].value("char_guid", std::string{}));
        if (doc["meta_data"].contains("char_name") && doc["meta_data"]["char_name"].is_string())
            charName = doc["meta_data"]["char_name"].get<std::string>();
    }
    if (charName.empty()) charName = fallbackCharacterName.empty() ? std::string("Imported Character") : std::string(fallbackCharacterName);

    const auto rows = ReadCharacterSaveItemsFromJson(rawSaveJson);
    SaveInventoryImportResult out;
    out.CharacterName = charName;
    if (rows.empty()) {
        out.Message = "'" + charName + "' had no inventory items to import.";
        return out;
    }

    std::vector<VaultEntry> entries;
    entries.reserve(rows.size());
    const std::string originPrefix = sourceOriginLabel.empty() ? std::string("Imported Save") : std::string(sourceOriginLabel);
    for (const auto& row : rows) {
        VaultEntry e;
        e.Storage = StorageKind::SharedVaultFile;
        e.VaultId = NewVaultId();
        e.ItemData = row.ItemData;
        e.DisplayName = !row.DisplayName.empty() ? row.DisplayName : row.ItemData;
        e.Count = row.Count;
        e.Durability = row.Durability;
        // Mint a fresh instance GUID on imported copies so withdrawing back to the original character never collides.
        e.ItemGuid = NewRandomHexGuid();
        e.OriginCharacterName = charName;
        e.OriginCharacterGuid = charGuid;
        e.OriginSection = originPrefix + " (" + row.Section + ")";
        e.OriginSlot = row.Slot;
        e.DepositedUtc = RSSavesWorldStore::UtcStampIso();
        e.Record = row.Record;
        if (e.Record.is_object()) e.Record["GUID"] = e.ItemGuid;
        if (enrichEntry) enrichEntry(e);
        entries.push_back(std::move(e));
    }

    const auto batch = DepositBatchToVault(j4sRoot, std::move(entries), preferredBox, true);
    out.Imported = batch.Deposited;
    out.FirstBox = batch.FirstBox;
    out.LastBox = batch.LastBox;
    out.CreatedNewBox = batch.CreatedNewBox;
    out.Message = "Imported " + std::to_string(out.Imported) + " item(s) from '" + charName + "' into Vault Box "
        + std::to_string(out.FirstBox + 1)
        + (out.LastBox != out.FirstBox ? (".." + std::to_string(out.LastBox + 1)) : "") + ".";
    return out;
}

inline SaveInventoryImportResult ImportSaveFileToVault(
    const fs::path& j4sRoot,
    const fs::path& saveFilePath,
    int preferredBox = 0,
    const std::function<void(VaultEntry&)>& enrichEntry = {}) {
    const auto raw = RSSavesWorldStore::ReadBinary(saveFilePath, 16 * 1024 * 1024);
    const auto stem = RSSavesWorldStore::WideToUtf8(saveFilePath.stem().wstring());
    return ImportSaveJsonToVault(j4sRoot, raw, stem, "Imported Save File", preferredBox, enrichEntry);
}

inline SaveInventoryImportResult ImportSaveSourceToVault(
    const fs::path& j4sRoot,
    const SaveSource& source,
    int preferredBox = 0,
    const std::function<void(VaultEntry&)>& enrichEntry = {}) {
    const std::string raw = source.Kind == SaveSourceKind::GamePassJournal
        ? ReadGamePassJournalDocument(j4sRoot, source.CharacterGuid)
        : RSSavesWorldStore::ReadBinary(source.FilePath, 16 * 1024 * 1024);
    return ImportSaveJsonToVault(j4sRoot, raw, source.CharacterName, source.KindLabel + " Import", preferredBox, enrichEntry);
}

inline void BackupBytesBeforeTransfer(const fs::path& j4sRoot, const std::string& label, std::string_view raw) {
    const auto backupDir = j4sRoot / L"vault-backups";
    fs::create_directories(backupDir);
    const auto safeLabel = RSSavesWorldStore::SanitizeSlot(label);
    const auto name = safeLabel + "-" + RSSavesWorldStore::UtcStampCompact() + ".json";
    RSSavesWorldStore::WriteAtomicVerified(backupDir / RSSavesWorldStore::Utf8ToWide(name), raw);
}

inline void BackupSaveBeforeTransfer(const fs::path& j4sRoot, const fs::path& savePath) {
    const auto stem = RSSavesWorldStore::WideToUtf8(savePath.stem().wstring());
    const auto raw = RSSavesWorldStore::ReadBinary(savePath, 16 * 1024 * 1024);
    BackupBytesBeforeTransfer(j4sRoot, stem, raw);
}

// Executes a batch of offline transfers between a Character Save (Steam/Epic OR Xbox/Game Pass) and the PC-wide Vault.
// - Steam/Epic writable save: updates the .json file directly after backing up.
// - Xbox/Game Pass saved character: queues a one-shot transfer at vault-gamepass-queue/<guid>.json after backing up
//   (applied cleanly on next Game Pass load while preserving live save_generation & J4SSaves envelope).
// - Read-only snapshot/mirror: deposits copies into the Vault without altering the snapshot.
struct OfflineTransferResult {
    std::size_t Deposited = 0;
    std::size_t Withdrawn = 0;
    std::size_t Trashed = 0;
    bool QueuedForGamePass = false;
    std::string Message;
};

inline OfflineTransferResult ExecuteOfflineTransfer(const fs::path& j4sRoot, const SaveSource& source,
    const std::vector<SaveItemRow>& deposits, const std::vector<VaultEntry>& withdrawals,
    const std::function<bool()>& gameStopped,
    int preferredDepositBox = 0,
    const std::map<std::string, std::pair<int, int>>& preferredDepositSlots = {},
    const std::vector<SaveItemRow>& trashedSaveItems = {}) {
    OfflineTransferResult res;
    if (deposits.empty() && withdrawals.empty() && trashedSaveItems.empty()) return res;

    if (!trashedSaveItems.empty() && !source.Writable)
        throw std::runtime_error("Cannot delete items from a read-only snapshot.");
    const bool mutatingSave = source.Writable && (!deposits.empty() || !withdrawals.empty() || !trashedSaveItems.empty());
    if (!withdrawals.empty() && !source.Writable)
        throw std::runtime_error("Cannot withdraw into a read-only snapshot. Pick a Steam/Epic save, Xbox/Game Pass character, or active player.");
    if (mutatingSave && (!gameStopped || !gameStopped()))
        throw std::runtime_error("Close Dragonwilds before transferring items with a saved character.");

    const std::string rawSave = source.Kind == SaveSourceKind::GamePassJournal
        ? ReadGamePassJournalDocument(j4sRoot, source.CharacterGuid)
        : RSSavesWorldStore::ReadBinary(source.FilePath, 16 * 1024 * 1024);
    auto doc = Json::parse(rawSave);
    if (!doc.is_object() || !doc.contains("GameProgress") || !doc["GameProgress"].is_object())
        throw std::runtime_error("Target character save is invalid");
    auto& game = doc["GameProgress"];

    // 1. Process deposits (Left -> Right)
    std::vector<VaultEntry> depositedEntries;
    std::set<std::string> removedInventorySlots;
    for (const auto& row : deposits) {
        if (!game.contains(row.Section) || !game[row.Section].is_object() || !game[row.Section].contains(row.Slot))
            continue;
        const auto rec = game[row.Section][row.Slot];
        VaultEntry entry;
        entry.Storage = StorageKind::SharedVaultFile;
        entry.VaultId = NewVaultId();
        entry.ItemData = row.ItemData;
        entry.DisplayName = !row.DisplayName.empty() ? row.DisplayName : row.ItemData;
        entry.Description = row.Description;
        entry.ModName = row.ModName;
        entry.AssetPath = row.AssetPath;
        entry.IconPath = row.IconPath;
        entry.LedgerIconFile = row.LedgerIconFile;
        entry.Category = row.Category;
        entry.GameTags = row.GameTags;
        entry.Count = row.Count;
        entry.Durability = row.Durability;
        entry.ItemGuid = row.ItemGuid;
        entry.OriginCharacterName = source.CharacterName;
        entry.OriginCharacterGuid = source.CharacterGuid;
        entry.OriginSection = source.Kind == SaveSourceKind::GamePassJournal
            ? ("Xbox / Game Pass (" + row.Section + ")")
            : (source.Writable ? row.Section : (source.KindLabel + " (" + row.Section + ")"));
        entry.OriginSlot = row.Slot;
        entry.DepositedUtc = RSSavesWorldStore::UtcStampIso();
        entry.Record = rec;
        const auto key = row.Section + ":" + row.Slot;
        if (const auto slotIt = preferredDepositSlots.find(key); slotIt != preferredDepositSlots.end()) {
            entry.Box = slotIt->second.first;
            entry.Slot = slotIt->second.second;
        }
        depositedEntries.push_back(std::move(entry));
        if (source.Writable) {
            game[row.Section].erase(row.Slot);
            if (row.Section == "Inventory") removedInventorySlots.insert(row.Slot);
        }
    }
    if (source.Writable && !trashedSaveItems.empty()) {
        for (const auto& row : trashedSaveItems) {
            if (!game.contains(row.Section) || !game[row.Section].is_object() || !game[row.Section].contains(row.Slot))
                continue;
            game[row.Section].erase(row.Slot);
            if (row.Section == "Inventory") removedInventorySlots.insert(row.Slot);
            ++res.Trashed;
        }
    }
    if (source.Writable && !removedInventorySlots.empty() && game.contains("Loadout") && game["Loadout"].is_object()) {
        auto& loadout = game["Loadout"];
        for (auto it = loadout.begin(); it != loadout.end();) {
            if (it.key() != "MaxSlotIndex" && it.value().is_object()
                && it.value().contains("PlayerInventoryItemIndex") && it.value()["PlayerInventoryItemIndex"].is_number_integer()
                && removedInventorySlots.contains(std::to_string(it.value()["PlayerInventoryItemIndex"].get<int>()))) {
                it = loadout.erase(it);
            } else {
                ++it;
            }
        }
    }

    // 2. Process withdrawals (Right -> Left, writable save / Game Pass journal only)
    std::vector<VaultEntry> withdrawnEntries;
    if (!withdrawals.empty()) {
        std::set<std::string> existingGuids;
        for (const auto* sec : {"Inventory", "PersonalInventory", "Loadout"}) {
            if (!game.contains(sec) || !game[sec].is_object()) continue;
            for (const auto& [k, v] : game[sec].items())
                if (v.is_object() && v.contains("GUID") && v["GUID"].is_string())
                    existingGuids.insert(v["GUID"].get<std::string>());
        }
        auto placeInContainer = [&](const char* sec, Json rec) -> bool {
            if (!game.contains(sec) || !game[sec].is_object()) game[sec] = {{"MaxSlotIndex", 31}};
            auto& bag = game[sec];
            int maxSlot = bag.contains("MaxSlotIndex") && bag["MaxSlotIndex"].is_number_integer()
                ? bag["MaxSlotIndex"].get<int>() : 31;
            if (maxSlot < 15) maxSlot = 31;
            int chosen = -1;
            for (int i = 0; i <= maxSlot; ++i) {
                if (!bag.contains(std::to_string(i))) { chosen = i; break; }
            }
            if (chosen < 0) return false;
            std::string guid = rec.contains("GUID") && rec["GUID"].is_string() ? rec["GUID"].get<std::string>() : std::string{};
            if (guid.empty() || existingGuids.contains(guid)) {
                guid = NewRandomHexGuid();
                rec["GUID"] = guid;
            }
            existingGuids.insert(guid);
            bag[std::to_string(chosen)] = std::move(rec);
            if (!bag.contains("MaxSlotIndex") || bag["MaxSlotIndex"].get<int>() < chosen) bag["MaxSlotIndex"] = chosen;
            return true;
        };

        auto placeInLoadout = [&](const std::string& originSection, const std::string& originSlot, Json& rec) -> bool {
            if (originSection != "Loadout" && originSection != "Loadout (Rescued)") return false;
            if (originSlot.empty() || originSlot.size() > 6 || !std::all_of(originSlot.begin(), originSlot.end(), [](unsigned char c) { return std::isdigit(c); }))
                return false;
            int slotNum = -1;
            try { slotNum = std::stoi(originSlot); } catch (...) { return false; }
            if (slotNum < 0 || slotNum > 64) return false;
            if (!game.contains("Loadout")) game["Loadout"] = Json{{"MaxSlotIndex", std::max(11, slotNum)}};
            if (!game["Loadout"].is_object()) return false;
            auto& loadout = game["Loadout"];
            if (loadout.contains(originSlot)) return false;
            std::string guid = rec.contains("GUID") && rec["GUID"].is_string() ? rec["GUID"].get<std::string>() : std::string{};
            if (guid.empty() || existingGuids.contains(guid)) {
                guid = NewRandomHexGuid();
                rec["GUID"] = guid;
            }
            existingGuids.insert(guid);
            loadout[originSlot] = std::move(rec);
            if (!loadout.contains("MaxSlotIndex") || !loadout["MaxSlotIndex"].is_number_integer() || loadout["MaxSlotIndex"].get<int>() < slotNum)
                loadout["MaxSlotIndex"] = slotNum;
            return true;
        };

        for (const auto& entry : withdrawals) {
            Json rec = entry.Record.is_object() && !entry.Record.empty() ? entry.Record : Json{
                {"ItemData", entry.ItemData},
                {"GUID", entry.ItemGuid.empty() ? NewRandomHexGuid() : entry.ItemGuid},
                {"Count", entry.Count}
            };
            if (placeInLoadout(entry.OriginSection, entry.OriginSlot, rec) || placeInContainer("Inventory", rec) || placeInContainer("PersonalInventory", rec)) {
                withdrawnEntries.push_back(entry);
            }
        }
        if (withdrawnEntries.empty() && !withdrawals.empty())
            throw std::runtime_error("Target character Inventory and Personal Storage are full.");
        if (!withdrawnEntries.empty()) {
            SaveUnlockAnnotations::EnsureInventoryItemsAnnotated(doc, false);
        }
    }

    // 3. Commit atomically (Vault deposits into 60-slot boxes -> backup -> target write/queue -> retire withdrawals)
    if (!depositedEntries.empty()) {
        auto vaultData = ReadSharedVault(j4sRoot);
        std::set<std::pair<int, int>> occupied;
        for (const auto& existing : vaultData.Items) {
            if (existing.Box >= 0 && existing.Slot >= 0 && existing.Slot < SlotsPerBox)
                occupied.insert({existing.Box, existing.Slot});
        }
        for (auto& e : depositedEntries) {
            const int wantBox = e.Slot >= 0 ? e.Box : preferredDepositBox;
            const int wantSlot = e.Slot >= 0 ? e.Slot : -1;
            auto [box, slot] = FindFirstFreeSlotInSet(occupied, vaultData.BoxCount, wantBox, wantSlot);
            if (box < 0) {
                if (vaultData.BoxCount < MaxBoxes) {
                    box = vaultData.BoxCount;
                    slot = 0;
                    ++vaultData.BoxCount;
                    vaultData.BoxNames.push_back("Box " + std::to_string(vaultData.BoxCount));
                } else {
                    throw std::runtime_error("All Vault boxes are full.");
                }
            }
            e.Box = box;
            e.Slot = slot;
            occupied.insert({box, slot});
            vaultData.Items.push_back(e);
        }
        WriteSharedVault(j4sRoot, std::move(vaultData));
        res.Deposited = depositedEntries.size();
    }
    if (mutatingSave && (!depositedEntries.empty() || !withdrawnEntries.empty() || res.Trashed > 0)) {
        if (source.Kind == SaveSourceKind::GamePassJournal) {
            BackupBytesBeforeTransfer(j4sRoot, "gamepass-" + source.CharacterGuid, rawSave);
            const auto qPath = RSSavesVaultSettings::GamePassQueuePath(source.CharacterGuid, j4sRoot);
            RSSavesWorldStore::WriteAtomicVerified(qPath, doc.dump(2));
            res.QueuedForGamePass = true;
        } else {
            BackupSaveBeforeTransfer(j4sRoot, source.FilePath);
            RSSavesWorldStore::WriteAtomicVerified(source.FilePath, doc.dump(2));
        }
    }
    if (!withdrawnEntries.empty()) {
        RetireUnifiedEntries(j4sRoot, withdrawnEntries);
        res.Withdrawn = withdrawnEntries.size();
    }

    const std::string trashNote = res.Trashed > 0 ? (", " + std::to_string(res.Trashed) + " trashed") : "";
    if (res.QueuedForGamePass) {
        res.Message = "Queued Xbox / Game Pass transfer (" + std::to_string(res.Deposited) + " deposited, "
            + std::to_string(res.Withdrawn) + " withdrawn" + trashNote + "). Load '" + source.CharacterName
            + "' in Game Pass once to apply and save to Xbox cloud.";
    } else {
        res.Message = "Transfer confirmed: " + std::to_string(res.Deposited) + " deposited to Vault, "
            + std::to_string(res.Withdrawn) + " withdrawn to " + source.CharacterName + trashNote + ".";
    }
    return res;
}

// Persistent PersistenceID -> item ledger (%LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves\recovery-catalog.json).
// Retains real display name, description, mod name, asset path, category, native game tags, and retained vault-icons/.rsicon
// so vaulted & recovered items remain fully readable with icons even when the game is not connected or a mod is uninstalled.
struct CatalogRecord {
    std::string PersistenceId;
    std::string Name;
    std::string Description;
    std::string ModName;
    std::string AssetPath;
    std::string IconPath;
    std::string LedgerIconFile;
    std::string Category;
    std::string GameTags;
    std::string LastSeenUtc;
};

inline fs::path CatalogFilePath(const fs::path& rssavesRoot) {
    return rssavesRoot / L"recovery-catalog.json";
}

inline std::string InferModNameFromPath(std::string_view assetPath) {
    if (assetPath.empty() || assetPath.front() != '/') return {};
    const auto second = assetPath.find('/', 1);
    if (second == std::string_view::npos) return {};
    const auto root = assetPath.substr(1, second - 1);
    std::string lowerRoot(root);
    for (char& c : lowerRoot) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lowerRoot == "game") {
        // Check /Game/Mods/<ModName>/...
        const auto rest = assetPath.substr(second + 1);
        const auto third = rest.find('/');
        if (third != std::string_view::npos) {
            std::string seg(rest.substr(0, third));
            for (char& c : seg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (seg == "mods") {
                const auto afterMods = rest.substr(third + 1);
                const auto fourth = afterMods.find('/');
                if (fourth != std::string_view::npos && fourth > 0)
                    return std::string(afterMods.substr(0, fourth));
            }
        }
        return "Dragonwilds";
    }
    if (lowerRoot == "engine" || lowerRoot == "script") return "Dragonwilds";
    return std::string(root);
}

inline std::string ExtractModNameFromRow(const Json& row, std::string_view fallbackPath = {}) {
    if (row.is_object()) {
        for (const char* key : {"ModName", "SourceName", "CachedSourceName"}) {
            if (row.contains(key) && row[key].is_string()) {
                const auto& v = row[key].get_ref<const std::string&>();
                if (!v.empty()) return v;
            }
        }
        if (row.contains("CacheOwner") && row["CacheOwner"].is_string()) {
            const auto& owner = row["CacheOwner"].get_ref<const std::string&>();
            if (owner == "core") return "Dragonwilds";
            if (owner.starts_with("mods/") && owner.size() > 5) return owner.substr(5);
            if (owner.starts_with("plugins/") && owner.size() > 8) return owner.substr(8);
        }
        if (row.contains("Path") && row["Path"].is_string()) {
            const auto inferred = InferModNameFromPath(row["Path"].get_ref<const std::string&>());
            if (!inferred.empty()) return inferred;
        }
    }
    return InferModNameFromPath(fallbackPath);
}

inline std::map<std::string, CatalogRecord> LoadPersistenceCatalog(const fs::path& rssavesRoot) {
    std::map<std::string, CatalogRecord> out;
    if (rssavesRoot.empty()) return out;
    const auto path = CatalogFilePath(rssavesRoot);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return out;
    try {
        const auto doc = Json::parse(RSSavesWorldStore::ReadBinary(path, 32 * 1024 * 1024), nullptr, false);
        if (!doc.is_object() || doc.value("format", 0) != 1
            || !doc.contains("items") || !doc["items"].is_object())
            return out;
        for (const auto& [pid, row] : doc["items"].items()) {
            if (pid.empty() || !row.is_object()) continue;
            CatalogRecord rec;
            rec.PersistenceId = pid;
            rec.Name = row.value("name", std::string{});
            rec.Description = row.value("description", std::string{});
            rec.ModName = row.value("modName", std::string{});
            rec.AssetPath = row.value("assetPath", std::string{});
            rec.IconPath = row.value("iconPath", std::string{});
            rec.LedgerIconFile = row.value("ledgerIconFile", std::string{});
            rec.Category = row.value("category", std::string{});
            rec.GameTags = row.value("gameTags", std::string{});
            rec.LastSeenUtc = row.value("lastSeenUtc", std::string{});
            out.emplace(pid, std::move(rec));
        }
    } catch (...) {}
    return out;
}

inline std::size_t MergePersistenceCatalog(const fs::path& rssavesRoot,
    const std::vector<CatalogRecord>& updates,
    std::map<std::string, CatalogRecord>* inMemoryOut = nullptr) {
    if (rssavesRoot.empty() || updates.empty()) return 0;
    static std::mutex catalogIoMutex;
    std::lock_guard catalogLock(catalogIoMutex);
    auto catalog = LoadPersistenceCatalog(rssavesRoot);
    const std::string nowUtc = RSSavesWorldStore::UtcStampIso();
    std::size_t changed = 0;
    for (const auto& incoming : updates) {
        if (incoming.PersistenceId.empty()) continue;
        auto& cur = catalog[incoming.PersistenceId];
        bool rowChanged = false;
        if (cur.PersistenceId.empty()) {
            cur.PersistenceId = incoming.PersistenceId;
            rowChanged = true;
        }
        auto take = [&](std::string& dst, const std::string& src, bool preferOverPid = false) {
            if (src.empty()) return;
            if (preferOverPid && src == incoming.PersistenceId) return;
            if (dst.empty() || (preferOverPid && dst == incoming.PersistenceId) || dst != src) {
                dst = src;
                rowChanged = true;
            }
        };
        take(cur.Name, incoming.Name, true);
        take(cur.Description, incoming.Description, false);
        if (!incoming.ModName.empty() && (cur.ModName.empty() || (cur.ModName == "Dragonwilds" && incoming.ModName != "Dragonwilds") || cur.ModName != incoming.ModName)) {
            cur.ModName = incoming.ModName;
            rowChanged = true;
        }
        take(cur.AssetPath, incoming.AssetPath, false);
        take(cur.IconPath, incoming.IconPath, false);
        take(cur.LedgerIconFile, incoming.LedgerIconFile, false);
        take(cur.Category, incoming.Category, false);
        take(cur.GameTags, incoming.GameTags, false);
        if (rowChanged) {
            cur.LastSeenUtc = incoming.LastSeenUtc.empty() ? nowUtc : incoming.LastSeenUtc;
            ++changed;
        }
    }
    if (changed > 0) {
        Json items = Json::object();
        for (const auto& [pid, rec] : catalog) {
            items[pid] = {
                {"name", rec.Name},
                {"description", rec.Description},
                {"modName", rec.ModName},
                {"assetPath", rec.AssetPath},
                {"iconPath", rec.IconPath},
                {"ledgerIconFile", rec.LedgerIconFile},
                {"category", rec.Category},
                {"gameTags", rec.GameTags},
                {"lastSeenUtc", rec.LastSeenUtc}
            };
        }
        const Json doc = {
            {"format", 1},
            {"updatedUtc", nowUtc},
            {"items", std::move(items)}
        };
        RSSavesWorldStore::WriteAtomicVerified(CatalogFilePath(rssavesRoot), doc.dump(2));
    }
    if (inMemoryOut) *inMemoryOut = std::move(catalog);
    return changed;
}

// Backfills missing ledger metadata (display name, description, mod name, asset path, icon, category, game tags)
// onto already-vaulted entries in recovery-vault.json so offline Vault entries stay rich and self-contained.
inline std::size_t EnrichVaultLedgerFromCatalog(const fs::path& j4sRoot,
    const std::map<std::string, CatalogRecord>& catalog) {
    if (j4sRoot.empty() || catalog.empty()) return 0;
    std::error_code ec;
    if (!fs::is_regular_file(VaultFilePath(j4sRoot), ec)) return 0;
    auto data = ReadSharedVault(j4sRoot);
    std::size_t updated = 0;
    for (auto& e : data.Items) {
        const auto it = catalog.find(e.ItemData);
        if (it == catalog.end()) continue;
        const auto& rec = it->second;
        bool rowChanged = false;
        auto fill = [&](std::string& dst, const std::string& src, bool replacePid = false) {
            if (src.empty()) return;
            if (replacePid && src == e.ItemData) return;
            if (dst.empty() || (replacePid && dst == e.ItemData)) {
                dst = src;
                rowChanged = true;
            }
        };
        fill(e.DisplayName, rec.Name, true);
        fill(e.Description, rec.Description, false);
        if (!rec.ModName.empty() && (e.ModName.empty() || (e.ModName == "Dragonwilds" && rec.ModName != "Dragonwilds"))) {
            e.ModName = rec.ModName;
            rowChanged = true;
        }
        fill(e.AssetPath, rec.AssetPath, false);
        fill(e.IconPath, rec.IconPath, false);
        fill(e.LedgerIconFile, rec.LedgerIconFile, false);
        fill(e.Category, rec.Category, false);
        fill(e.GameTags, rec.GameTags, false);
        if (e.LedgerIconFile.empty() && !e.IconPath.empty()) {
            const auto found = ResolveVaultIconPath(j4sRoot, e.IconPath, {});
            if (!found.empty()) {
                e.LedgerIconFile = RSSavesWorldStore::WideToUtf8(found.filename().wstring());
                rowChanged = true;
            }
        }
        if (rowChanged) ++updated;
    }
    if (updated > 0) WriteSharedVault(j4sRoot, std::move(data));
    return updated;
}

} // namespace PS::RecoveryVaultFile
