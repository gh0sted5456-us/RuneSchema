#pragma once
#include "Core/SaveSync/SaveSyncManifest.h"

// Compare and merge. Every decision is three-way against the base: the manifest both devices
// agreed on at the end of their last sync. Timestamps never decide anything (clocks differ).
namespace PS::SaveSync {
enum class Action {
    Same,         // Identical on both sides.
    Pull,         // Only the other device changed it (or added it): take theirs.
    Push,         // Only this device changed it (or added it): send ours.
    DeleteLocal,  // The other device deleted it and ours is unchanged: back ours up and remove it.
    DeleteRemote, // We deleted it and theirs is unchanged.
    Merge,        // Both changed a JSON file: try a field-level merge.
    Conflict,     // Both changed it and it cannot be merged: keep ours, store theirs aside, ask the user.
};
inline const char* Name(Action a) {
    switch (a) { case Action::Same: return "same"; case Action::Pull: return "pull"; case Action::Push: return "push"; case Action::DeleteLocal: return "delete-local";
    case Action::DeleteRemote: return "delete-remote"; case Action::Merge: return "merge"; default: return "conflict"; }
}
struct Step { std::string Path; Action What = Action::Same; std::optional<Entry> Base, Local, Remote; };
using Plan = std::vector<Step>;

// base: empty optional = these two devices never synced this collection.
inline Plan Compare(const std::optional<Manifest>& base, const Manifest& local, const Manifest& remote, bool jsonMerge) {
    std::set<std::string> paths;
    for (const auto* m : {&local, &remote}) for (const auto& [p, _] : *m) paths.insert(p);
    if (base) for (const auto& [p, _] : *base) paths.insert(p);
    Plan plan;
    const auto find = [](const Manifest& m, const std::string& p) -> std::optional<Entry> { const auto f = m.find(p); return f == m.end() ? std::nullopt : std::optional<Entry>(f->second); };
    for (const auto& path : paths) {
        Step s{path, Action::Same, base ? find(*base, path) : std::nullopt, find(local, path), find(remote, path)};
        const bool known = base.has_value();
        const auto& b = s.Base; const auto& l = s.Local; const auto& r = s.Remote;
        if (l == r) s.What = Action::Same;
        else if (!known || !b) {
            // New on one side, or new on both: never overwrite without a common ancestor.
            if (l && !r) s.What = Action::Push; else if (r && !l) s.What = Action::Pull; else s.What = jsonMerge ? Action::Merge : Action::Conflict;
        }
        else if (l == b) s.What = r ? Action::Pull : Action::DeleteLocal;
        else if (r == b) s.What = l ? Action::Push : Action::DeleteRemote;
        else if (!l || !r) s.What = Action::Conflict; // Edited on one side, deleted on the other: keep the edit, ask.
        else s.What = jsonMerge ? Action::Merge : Action::Conflict;
        plan.push_back(std::move(s));
    }
    return plan;
}

// Field-level three-way JSON merge. Objects merge key by key; arrays and scalars are atomic.
// conflicts receives the JSON pointer of every field both sides changed differently.
inline Json Merge3(const Json& base, const Json& local, const Json& remote, std::vector<std::string>& conflicts, const std::string& at = "") {
    if (local == remote) return local;
    if (local == base) return remote;
    if (remote == base) return local;
    if (local.is_object() && remote.is_object()) {
        const Json empty = Json::object(); const Json& b = base.is_object() ? base : empty;
        Json out = Json::object(); std::set<std::string> keys;
        for (const auto* o : {&b, &local, &remote}) for (const auto& [k, _] : o->items()) keys.insert(k);
        for (const auto& k : keys) {
            const bool inB = b.contains(k), inL = local.contains(k), inR = remote.contains(k);
            auto escaped = k; for (size_t i = 0; (i = escaped.find_first_of("~/", i)) != escaped.npos; i += 2) escaped.replace(i, 1, escaped[i] == '~' ? "~0" : "~1");
            const auto path = at + "/" + escaped;
            if (inL && inR) { out[k] = Merge3(inB ? b.at(k) : Json(), local.at(k), remote.at(k), conflicts, path); continue; }
            if (!inL && !inR) continue;                         // Deleted on both.
            const auto& kept = inL ? local.at(k) : remote.at(k);
            if (!inB) { out[k] = kept; continue; }               // Added on one side.
            if (kept == b.at(k)) continue;                        // Deleted on one side, untouched on the other.
            conflicts.push_back(path); out[k] = kept;             // Deleted on one side, edited on the other: keep the edit.
        }
        return out;
    }
    // Vault item arrays (recovery-vault.json "/Items") carry unique string "VaultId" keys: merge 3-way by VaultId.
    if (at == "/Items" && local.is_array() && remote.is_array()) {
        auto isVaultItemArray = [](const Json& arr) {
            for (const auto& el : arr) if (!el.is_object() || !el.contains("VaultId") || !el["VaultId"].is_string()) return false;
            return true;
        };
        if (isVaultItemArray(local) && isVaultItemArray(remote) && (!base.is_array() || isVaultItemArray(base))) {
            std::map<std::string, Json> mapB, mapL, mapR;
            std::vector<std::string> order;
            auto indexArr = [&](const Json& arr, std::map<std::string, Json>& dst) {
                if (!arr.is_array()) return;
                for (const auto& el : arr) {
                    const auto id = el.at("VaultId").get<std::string>();
                    if (!id.empty()) {
                        if (!dst.contains(id) && std::find(order.begin(), order.end(), id) == order.end()) order.push_back(id);
                        dst[id] = el;
                    }
                }
            };
            indexArr(local, mapL);
            indexArr(remote, mapR);
            indexArr(base, mapB);
            Json mergedArr = Json::array();
            std::set<std::pair<int, int>> usedSlots;
            for (const auto& id : order) {
                const bool inB = mapB.contains(id), inL = mapL.contains(id), inR = mapR.contains(id);
                Json chosen;
                if (inL && inR) chosen = Merge3(inB ? mapB[id] : Json(), mapL[id], mapR[id], conflicts, at + "/" + id);
                else if (!inL && !inR) continue;
                else {
                    const Json& kept = inL ? mapL[id] : mapR[id];
                    if (inB && kept == mapB[id]) continue; // Claimed/deleted on the other PC
                    chosen = kept;
                }
                int box = std::max(0, chosen.value("Box", 0));
                int slot = std::clamp(chosen.value("Slot", 0), 0, 59);
                if (usedSlots.contains({box, slot})) {
                    for (int b = box; b < 64; ++b) {
                        bool placed = false;
                        for (int s = 0; s < 60; ++s) {
                            if (!usedSlots.contains({b, s})) { box = b; slot = s; placed = true; break; }
                        }
                        if (placed) break;
                    }
                    chosen["Box"] = box;
                    chosen["Slot"] = slot;
                }
                usedSlots.insert({box, slot});
                mergedArr.push_back(std::move(chosen));
            }
            return mergedArr;
        }
    }
    conflicts.push_back(at.empty() ? "/" : at);
    return local;
}
struct MergeResult { bool Clean = false; std::string Text; std::vector<std::string> Conflicts; };
// Merges three JSON documents (base may be empty when there is no common ancestor).
inline MergeResult MergeText(const std::string& base, const std::string& local, const std::string& remote) {
    MergeResult result;
    try {
        const auto b = base.empty() ? Json::object() : Json::parse(base), l = Json::parse(local), r = Json::parse(remote);
        const auto merged = Merge3(b, l, r, result.Conflicts);
        result.Clean = result.Conflicts.empty();
        if (result.Clean) result.Text = merged.dump(4);
    } catch (const Json::exception&) { result.Conflicts = {"(not valid JSON)"}; }
    return result;
}
}
