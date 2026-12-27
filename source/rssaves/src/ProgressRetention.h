#pragma once
// Monotonic progress retention & unlock annotation on every RSSaves character save (Steam & Game Pass).
//
// Ensures that whenever Dragonwilds writes a character save:
//  1. Every item held in Inventory, PersonalInventory, or Loadout is annotated in
//     GameProgress.Progress.ItemsPickedUp so restored/claimed items are not re-announced.
//  2. Unlocked progress from RSSaves's authoritative previous native_characters copy
//     (BuildingsUnlocked, BuildingsFavourited, RecipesUnlocked, ItemsPickedUp,
//      MilestoneMaterialsPickedUp, SpellsUnlocked, KilledOnceAIs, Journal.UnlockedEntries,
//      RevealedFog.RevealedRegionsBitmap, RevealedLandmarks, MapCustomization,
//      Character.Mount.MountsUnlockedList) is monotonically retained if the vanilla game
//     silently dropped it during the session — while skipping IDs currently stashed in
//     rssaves.kept-progress for an uninstalled mod and suppressing duplicate "NEW!" popups
//     for already-acknowledged entries.
#include "Store.h"
#include "MapSaveData.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace saves::native {

struct ProgressRetentionResult {
    std::string document;              // Empty when nothing changed (zero-churn).
    std::vector<std::string> retained; // Human-readable summary entries for the log.
};

namespace detail {
using OrderedJson = nlohmann::ordered_json;

inline OrderedJson* ChildObj(OrderedJson& obj, const char* key) {
    if (!obj.is_object()) return nullptr;
    const auto it = obj.find(key);
    return it == obj.end() ? nullptr : &it.value();
}
inline const OrderedJson* ChildObj(const OrderedJson& obj, const char* key) {
    if (!obj.is_object()) return nullptr;
    const auto it = obj.find(key);
    return it == obj.end() ? nullptr : &it.value();
}
inline std::string FoldGuid(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw)
        out.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
    return out;
}
inline std::string ReadCharGuid(const OrderedJson& doc) {
    const auto* meta = ChildObj(doc, "meta_data");
    if (!meta || !meta->is_object()) return {};
    const auto* g = ChildObj(*meta, "char_guid");
    return g && g->is_string() ? FoldGuid(g->get<std::string>()) : std::string{};
}
inline std::set<std::string> ReadKeptSet(const OrderedJson& kept, const char* key) {
    std::set<std::string> out;
    const auto* arr = ChildObj(kept, key);
    if (!arr || !arr->is_array()) return out;
    for (const auto& v : *arr)
        if (v.is_string() && !v.get<std::string>().empty()) out.insert(v.get<std::string>());
    return out;
}
inline std::set<std::string> StringSetFromArray(const OrderedJson* arr) {
    std::set<std::string> out;
    if (!arr || !arr->is_array()) return out;
    for (const auto& v : *arr)
        if (v.is_string() && !v.get<std::string>().empty()) out.insert(v.get<std::string>());
    return out;
}
inline std::size_t UnionStringArray(OrderedJson& targetParent, const OrderedJson& oldParent,
                                    const char* key, const std::set<std::string>& skipIds,
                                    const char* newKey = nullptr) {
    const auto* oldArr = ChildObj(oldParent, key);
    if (!oldArr || !oldArr->is_array() || oldArr->empty()) return 0;
    auto* targetArr = ChildObj(targetParent, key);
    if (!targetArr) {
        targetParent[key] = OrderedJson::array();
        targetArr = ChildObj(targetParent, key);
    }
    if (!targetArr || !targetArr->is_array()) return 0;
    auto present = StringSetFromArray(targetArr);
    const auto oldNew = newKey ? StringSetFromArray(ChildObj(oldParent, newKey)) : std::set<std::string>{};
    std::set<std::string> restoredAcked;
    std::size_t added = 0;
    for (const auto& v : *oldArr) {
        if (!v.is_string()) continue;
        const auto id = v.get<std::string>();
        if (id.empty() || skipIds.contains(id) || !present.insert(id).second) continue;
        targetArr->push_back(id);
        ++added;
        if (newKey && !oldNew.contains(id)) restoredAcked.insert(id);
    }
    if (added > 0 && newKey && !restoredAcked.empty()) {
        if (auto* targetNew = ChildObj(targetParent, newKey); targetNew && targetNew->is_array()) {
            OrderedJson filtered = OrderedJson::array();
            for (const auto& v : *targetNew) {
                if (v.is_string() && restoredAcked.contains(v.get<std::string>())) continue;
                filtered.push_back(v);
            }
            if (filtered.size() != targetNew->size()) *targetNew = std::move(filtered);
        }
    }
    return added;
}
inline std::size_t MergeAdditiveObject(OrderedJson& target, const OrderedJson& oldObj) {
    if (!target.is_object() || !oldObj.is_object()) return 0;
    std::size_t added = 0;
    for (auto it = oldObj.begin(); it != oldObj.end(); ++it) {
        if (it.key() == "WaypointLocation") {
            added += PS::MapSaveData::MergeWaypoint(target, oldObj);
            continue;
        }
        auto* existing = ChildObj(target, it.key().c_str());
        if (!existing) {
            target[it.key()] = it.value();
            ++added;
        } else if (existing->is_array() && it.value().is_array()) {
            for (const auto& el : it.value()) {
                bool found = false;
                for (const auto& cur : *existing) {
                    if (cur == el) { found = true; break; }
                }
                if (!found) {
                    existing->push_back(el);
                    ++added;
                }
            }
        } else if (existing->is_object() && it.value().is_object()) {
            added += MergeAdditiveObject(*existing, it.value());
        }
    }
    return added;
}
inline std::size_t AnnotateHeldItemsIntoProgress(OrderedJson& game) {
    auto* progress = ChildObj(game, "Progress");
    if (!progress || !progress->is_object()) return 0;
    std::vector<std::string> held;
    std::set<std::string> seen;
    for (const char* sec : {"Inventory", "PersonalInventory", "Loadout"}) {
        const auto* container = ChildObj(game, sec);
        if (!container || !container->is_object()) continue;
        for (const auto& [slot, rec] : container->items()) {
            if (slot == "MaxSlotIndex" || !rec.is_object()) continue;
            if (rec.size() == 1 && ChildObj(rec, "PlayerInventoryItemIndex")) continue;
            if (const auto* itemData = ChildObj(rec, "ItemData"); itemData && itemData->is_string()) {
                const auto id = itemData->get<std::string>();
                if (!id.empty() && seen.insert(id).second) held.push_back(id);
            }
        }
    }
    if (held.empty()) return 0;
    auto* picked = ChildObj(*progress, "ItemsPickedUp");
    if (!picked) {
        (*progress)["ItemsPickedUp"] = OrderedJson::array();
        picked = ChildObj(*progress, "ItemsPickedUp");
    }
    if (!picked || !picked->is_array()) return 0;
    auto present = StringSetFromArray(picked);
    std::size_t added = 0;
    for (const auto& id : held) {
        if (present.insert(id).second) {
            picked->push_back(id);
            ++added;
        }
    }
    return added;
}
} // namespace detail

inline ProgressRetentionResult RetainProgressOnSave(std::string_view outgoing,
                                                    std::string_view previous = {},
                                                    std::string_view keptProgressJson = {}) {
    ProgressRetentionResult out;
    if (outgoing.empty() || outgoing.find("\"GameProgress\"") == std::string_view::npos) return out;
    auto now = detail::OrderedJson::parse(outgoing.begin(), outgoing.end(), nullptr, false);
    if (now.is_discarded() || !now.is_object()) return out;
    auto* game = detail::ChildObj(now, "GameProgress");
    if (!game || !game->is_object()) return out;

    const auto note = [&](const char* label, std::size_t count) {
        if (count > 0) out.retained.push_back(std::string(label) + " +" + std::to_string(count));
    };

    // 1. Always annotate currently held Inventory / PersonalInventory / Loadout items in ItemsPickedUp.
    note("ItemsPickedUp(held)", detail::AnnotateHeldItemsIntoProgress(*game));

    // 2. Monotonically retain unlock & exploration progress from RSSaves's previous authoritative copy.
    if (!previous.empty() && previous.find("\"GameProgress\"") != std::string_view::npos) {
        const auto old = detail::OrderedJson::parse(previous.begin(), previous.end(), nullptr, false);
        const auto nowGuid = detail::ReadCharGuid(now);
        const auto oldGuid = old.is_object() ? detail::ReadCharGuid(old) : std::string{};
        const auto* oldGame = (!old.is_discarded() && old.is_object() && !nowGuid.empty() && nowGuid == oldGuid)
            ? detail::ChildObj(old, "GameProgress") : nullptr;
        if (oldGame && oldGame->is_object()) {
            detail::OrderedJson kept = detail::OrderedJson::object();
            if (!keptProgressJson.empty()) {
                auto parsedKept = detail::OrderedJson::parse(keptProgressJson.begin(), keptProgressJson.end(), nullptr, false);
                if (!parsedKept.is_discarded() && parsedKept.is_object()) kept = std::move(parsedKept);
            }
            const std::set<std::string> noSkip;

            // Progress unlock arrays
            if (const auto* oldProg = detail::ChildObj(*oldGame, "Progress"); oldProg && oldProg->is_object()) {
                if (!detail::ChildObj(*game, "Progress")) (*game)["Progress"] = detail::OrderedJson::object();
                if (auto* prog = detail::ChildObj(*game, "Progress"); prog && prog->is_object()) {
                    note("BuildingsUnlocked", detail::UnionStringArray(*prog, *oldProg, "BuildingsUnlocked", detail::ReadKeptSet(kept, "BuildingsUnlocked"), "BuildingPiecesNew"));
                    note("BuildingsFavourited", detail::UnionStringArray(*prog, *oldProg, "BuildingsFavourited", detail::ReadKeptSet(kept, "BuildingsFavourited")));
                    note("RecipesUnlocked", detail::UnionStringArray(*prog, *oldProg, "RecipesUnlocked", detail::ReadKeptSet(kept, "RecipesUnlocked"), "RecipesNew"));
                    note("ItemsPickedUp", detail::UnionStringArray(*prog, *oldProg, "ItemsPickedUp", detail::ReadKeptSet(kept, "ItemsPickedUp")));
                    note("MilestoneMaterialsPickedUp", detail::UnionStringArray(*prog, *oldProg, "MilestoneMaterialsPickedUp", detail::ReadKeptSet(kept, "MilestoneMaterialsPickedUp")));
                    note("SpellsUnlocked", detail::UnionStringArray(*prog, *oldProg, "SpellsUnlocked", detail::ReadKeptSet(kept, "SpellsUnlocked"), "SpellsNew"));
                    note("PrayersUnlocked", detail::UnionStringArray(*prog, *oldProg, "PrayersUnlocked", detail::ReadKeptSet(kept, "PrayersUnlocked")));
                    note("KilledOnceAIs", detail::UnionStringArray(*prog, *oldProg, "KilledOnceAIs", noSkip));

                    // Version-agnostic future Progress string-array retention: any new unlock/progress
                    // string array introduced by a future game update is retained automatically
                    // (excluding transient *New / *Unread notification arrays).
                    static const std::set<std::string> kKnownProgressKeys = {
                        "BuildingsUnlocked", "BuildingPiecesNew", "BuildingsFavourited",
                        "RecipesUnlocked", "RecipesNew",
                        "ItemsPickedUp", "MilestoneMaterialsPickedUp",
                        "SpellsUnlocked", "SpellsNew", "PrayersUnlocked", "KilledOnceAIs"
                    };
                    for (auto it = oldProg->begin(); it != oldProg->end(); ++it) {
                        const auto& k = it.key();
                        if (kKnownProgressKeys.contains(k) || !it.value().is_array() || it.value().empty()) continue;
                        if (k.size() >= 3 && k.compare(k.size() - 3, 3, "New") == 0) continue;
                        if (k.size() >= 6 && k.compare(k.size() - 6, 6, "Unread") == 0) continue;
                        bool allStrings = true;
                        for (const auto& el : it.value()) { if (!el.is_string()) { allStrings = false; break; } }
                        if (!allStrings) continue;
                        const std::size_t added = detail::UnionStringArray(*prog, *oldProg, k.c_str(), detail::ReadKeptSet(kept, k.c_str()));
                        if (added > 0) out.retained.push_back(k + " +" + std::to_string(added));
                    }
                }
            }

            // Journal unlocked entries (preserving read state)
            if (const auto* oldJournal = detail::ChildObj(*oldGame, "Journal"); oldJournal && oldJournal->is_object()) {
                if (!detail::ChildObj(*game, "Journal")) (*game)["Journal"] = detail::OrderedJson::object();
                if (auto* journal = detail::ChildObj(*game, "Journal"); journal && journal->is_object()) {
                    note("JournalUnlocked", detail::UnionStringArray(*journal, *oldJournal, "UnlockedEntries", detail::ReadKeptSet(kept, "JournalUnlocked"), "UnreadEntries"));
                }
            }

            // RevealedFog bitmap (bitwise OR)
            if (const auto* oldFog = detail::ChildObj(*oldGame, "RevealedFog"); oldFog && oldFog->is_object()) {
                if (const auto* oldBits = detail::ChildObj(*oldFog, "RevealedRegionsBitmap"); oldBits && oldBits->is_number_integer()) {
                    if (!detail::ChildObj(*game, "RevealedFog")) (*game)["RevealedFog"] = detail::OrderedJson{{"RevealedRegionsBitmap", 0}};
                    if (auto* fog = detail::ChildObj(*game, "RevealedFog"); fog && fog->is_object()) {
                        auto* bits = detail::ChildObj(*fog, "RevealedRegionsBitmap");
                        if (!bits || !bits->is_number_integer()) {
                            (*fog)["RevealedRegionsBitmap"] = oldBits->get<std::int64_t>();
                            note("RevealedFog", 1);
                        } else {
                            const auto cur = bits->get<std::int64_t>();
                            const auto joined = cur | oldBits->get<std::int64_t>();
                            if (joined != cur) {
                                *bits = joined;
                                note("RevealedFog", 1);
                            }
                        }
                    }
                }
            }

            // RevealedLandmarks & MapCustomization
            for (const char* mapSec : {"RevealedLandmarks", "MapCustomization"}) {
                const auto* oldSec = detail::ChildObj(*oldGame, mapSec);
                if (!oldSec) continue;
                auto* curSec = detail::ChildObj(*game, mapSec);
                if (!curSec) {
                    if (std::string_view(mapSec)=="MapCustomization" && oldSec->is_object()) {
                        (*game)[mapSec]=detail::OrderedJson::object();
                        note(mapSec,detail::MergeAdditiveObject((*game)[mapSec],*oldSec));
                    } else {
                        (*game)[mapSec] = *oldSec;
                        note(mapSec, 1);
                    }
                } else if (curSec->is_object() && oldSec->is_object()) {
                    note(mapSec, detail::MergeAdditiveObject(*curSec, *oldSec));
                } else if (curSec->is_array() && oldSec->is_array()) {
                    std::size_t added = 0;
                    for (const auto& el : *oldSec) {
                        bool found = false;
                        for (const auto& cur : *curSec) { if (cur == el) { found = true; break; } }
                        if (!found) { curSec->push_back(el); ++added; }
                    }
                    note(mapSec, added);
                }
            }

            // Character.Mount.MountsUnlockedList (respect both MountsUnlockedList and legacy MountsUnlocked kept keys)
            if (const auto* oldChar = detail::ChildObj(*oldGame, "Character"); oldChar && oldChar->is_object()) {
                if (const auto* oldMount = detail::ChildObj(*oldChar, "Mount"); oldMount && oldMount->is_object()) {
                    if (auto* curChar = detail::ChildObj(*game, "Character"); curChar && curChar->is_object()) {
                        if (!detail::ChildObj(*curChar, "Mount")) (*curChar)["Mount"] = detail::OrderedJson::object();
                        if (auto* curMount = detail::ChildObj(*curChar, "Mount"); curMount && curMount->is_object()) {
                            auto skipMounts = detail::ReadKeptSet(kept, "MountsUnlockedList");
                            for (const auto& legacy : detail::ReadKeptSet(kept, "MountsUnlocked")) skipMounts.insert(legacy);
                            note("MountsUnlocked", detail::UnionStringArray(*curMount, *oldMount, "MountsUnlockedList", skipMounts));
                        }
                    }
                }
            }

            // Prayer.SelectedPrayers (favorites), respecting kept-progress so uninstalled prayers are never re-injected.
            if (const auto* oldPrayer = detail::ChildObj(*oldGame, "Prayer"); oldPrayer && oldPrayer->is_object()) {
                if (auto* curPrayer = detail::ChildObj(*game, "Prayer"); curPrayer && curPrayer->is_object()) {
                    note("SelectedPrayers", detail::UnionStringArray(*curPrayer, *oldPrayer, "SelectedPrayers", detail::ReadKeptSet(kept, "SelectedPrayers")));
                }
            }

            // Version-agnostic future GameProgress section retention: if a future game update adds
            // a new top-level GameProgress section and a subsequent save drops it completely, retain it.
            static const std::set<std::string> kManagedSections = {
                "Inventory", "PersonalInventory", "Loadout", "Progress", "Journal",
                "RevealedFog", "RevealedLandmarks", "MapCustomization", "Character",
                "Skills", "QuestProgress", "Spellcasting", "Prayer", "Version"
            };
            for (auto it = oldGame->begin(); it != oldGame->end(); ++it) {
                const auto& k = it.key();
                if (kManagedSections.contains(k) || detail::ChildObj(*game, k.c_str())) continue;
                (*game)[k] = it.value();
                out.retained.push_back(k + " +1");
            }
        }
    }

    if (!out.retained.empty()) out.document = now.dump();
    return out;
}

inline std::string ApplyProgressRetentionForSave(const std::string& journalDb,
                                                 const std::string& sectionsDb,
                                                 std::string_view character,
                                                 std::string_view outgoing,
                                                 const std::function<void(const std::string&)>& log,
                                                 std::string_view label = {}) {
    if (character.empty() || outgoing.empty()) return {};
    try {
        saves::Section previous;
        std::string_view previousPayload;
        if (!journalDb.empty() && saves::ReadNative(journalDb.c_str(), character, previous) == saves::Status::Ok)
            previousPayload = previous.payload;

        saves::Section keptProgress;
        std::string_view keptPayload;
        if (!sectionsDb.empty() && saves::Read(sectionsDb.c_str(), character, "rssaves.kept-progress", keptProgress) == saves::Status::Ok)
            keptPayload = keptProgress.payload;

        auto result = RetainProgressOnSave(outgoing, previousPayload, keptPayload);
        if (!result.document.empty() && log) {
            std::string summary;
            for (const auto& item : result.retained)
                summary += (summary.empty() ? "" : ", ") + item;
            const std::string prefix = label.empty()
                ? std::string("Progress retention")
                : (std::string("Progress retention (") + std::string(label) + ")");
            log(prefix + ": preserved " + summary + " in RSSaves authoritative save");
        }
        return result.document;
    } catch (const std::exception& e) {
        if (log) log(std::string("Progress retention skipped: ") + e.what());
        return {};
    }
}

} // namespace saves::native
