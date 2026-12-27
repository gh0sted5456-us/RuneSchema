#pragma once
// What RuneSchema's pre-load cleanup removes is kept with the character by the bundled RSSaves
// plugin (services rssaves.kept.read / rssaves.kept.write), and comes back once it is registered:
//  - skill XP goes to RSSaves' j4ssaves.kept-skills record; restored on load (highest XP wins).
//  - whole item records go to rssaves.kept-items; restored to free slots (SaveCleanup::RestoreKeptItems).
//  - recipes, building unlocks, journals, spells, item pickups, and quests go to rssaves.kept-progress;
//    restored automatically when their mod returns (SaveCleanup::RestoreKeptProgress).
// Perks are not saved in characters; they follow skill levels, so kept skill XP keeps them too.
// Without RSSaves (not installed, turned off, or standing down for a standalone J4SSaves) cleanup
// removes as before and keeps nothing.
#include "Core/SaveCleanup.h"
#include <algorithm>
#include <functional>
#include <optional>
#include <string>

namespace PS::RSSavesKept {
using Json = nlohmann::json;
// service, request JSON -> response JSON. Throws when the service is unavailable.
using Call = std::function<std::string(const std::string&, const std::string&)>;

struct Session {
    bool Available = false;
    std::string Character;
    Json Items = Json::array();          // as read
    std::int64_t ItemsRevision = 0;
    Json Remaining = Json::array();      // still kept items after restoring
    Json Progress = Json::object();      // as read (recipes, buildings, journals, spells, pickups, quests)
    std::int64_t ProgressRevision = 0;
    Json RemainingProgress = Json::object();
    Json ObservedProgress = Json::object(); // unregistered building unlocks observed before Dragonwilds drops them
    Json RetiredSkills = Json::array();
    Json Restored = Json::array();       // put back (or retired) across all systems in this document
    std::string Problem;
    bool ChangedDocument() const {
        for (const auto& row : Restored) if (!row.contains("Retired")) return true;
        return false;
    }
};

// Reads the character's kept records. When holdItemsInVault is true, kept items remain archived for
// manual claim in Save Management; when autoRestoreProgressAndSkills is false, kept progress and
// skills also remain archived for manual restoration in Save Management instead of auto-reinjecting.
inline Session Begin(const Call& call, const std::string& character, Json& document,
                     const SaveCleanup::RegistrySnapshot& registry, bool holdItemsInVault = false,
                     const std::filesystem::path& attemptsPath = {}, bool countMisses = true,
                     bool autoRestoreProgressAndSkills = true) {
    Session session;
    session.Character = character;
    if (character.empty()) return session;
    try {
        const auto reply = Json::parse(call("rssaves.kept.read", Json{{"Character", character}}.dump()));
        session.Available = reply.value("Available", false);
        session.Problem = reply.value("Problem", std::string{});
        if (!session.Available) return session;
        if (reply.contains("Items") && reply["Items"].is_array()) session.Items = reply["Items"];
        session.ItemsRevision = reply.value("ItemsRevision", std::int64_t{0});
        if (reply.contains("Progress") && reply["Progress"].is_object()) session.Progress = reply["Progress"];
        session.ProgressRevision = reply.value("ProgressRevision", std::int64_t{0});

        // Proactively snapshot any unregistered building unlocks before Dragonwilds drops them on save.
        session.ObservedProgress = SaveCleanup::UnregisteredBuildingUnlocksFrom(document, registry);

        RestoreAttempts::Load attempts{RestoreAttempts::Read(attemptsPath),countMisses};
        auto* policy=attemptsPath.empty()?nullptr:&attempts;
        bool docChanged = false;
        Json working = document;
        if (holdItemsInVault) {
            session.Remaining = session.Items;
        } else {
            auto restoredItems = SaveCleanup::RestoreKeptItems(working, session.Items, registry, policy);
            session.Remaining = std::move(restoredItems.Remaining);
            for (auto& row : restoredItems.Restored) {
                if (!row.contains("Retired")) docChanged = true;
                session.Restored.push_back(std::move(row));
            }
            if (docChanged) working = std::move(restoredItems.Save);
        }

        if (!autoRestoreProgressAndSkills) {
            session.RemainingProgress = session.Progress;
        } else {
            auto restoredProgress = SaveCleanup::RestoreKeptProgress(working, session.Progress, registry, policy);
            session.RemainingProgress = std::move(restoredProgress.Remaining);
            bool progressChanged = false;
            for (auto& row : restoredProgress.Restored) {
                if (!row.contains("Retired")) progressChanged = true;
                session.Restored.push_back(std::move(row));
            }
            if (progressChanged) {
                working = std::move(restoredProgress.Save);
                docChanged = true;
            }

            if (reply.contains("Skills") && reply["Skills"].is_object() && !reply["Skills"].empty()) {
                auto restoredSkills = SaveCleanup::RestoreKeptSkills(working, reply["Skills"], registry, policy);
                session.RetiredSkills = std::move(restoredSkills.Retired);
                bool skillsChanged = false;
                for (auto& row : restoredSkills.Restored) {
                    if (!row.contains("Retired")) skillsChanged = true;
                    session.Restored.push_back(std::move(row));
                }
                if (skillsChanged) {
                    working = std::move(restoredSkills.Save);
                    docChanged = true;
                }
            }
        }

        if (docChanged) document = std::move(working);
        if (attempts.Changed && !RestoreAttempts::Write(attemptsPath,attempts.Values))
            session.Problem="Could not update restore attempts";
    } catch (const std::exception& error) {
        session.Available = false;
        session.Problem = error.what();
    }
    return session;
}

// The rssaves.kept.write request for this load: kept items, skills, and progress still waiting plus
// what cleanup just removed (and unregistered building unlocks observed). Empty when nothing changed.
inline std::optional<Json> Update(const Session& session, const std::vector<Json>& removed) {
    if (!session.Available) return std::nullopt;
    auto items = session.Remaining;
    // The same item can be removed twice (entry cleanup on disk, then again from RSSaves' own
    // complete copy at load). One record per item GUID; records without a GUID are compared whole.
    const auto guid = [](const Json& entry) {
        const auto& record = entry.at("Record");
        return record.contains("GUID") && record["GUID"].is_string() ? record["GUID"].get<std::string>() : std::string{};
    };
    for (auto& entry : SaveCleanup::KeptItemsFrom(removed)) {
        const auto id = guid(entry);
        const bool known = std::any_of(items.begin(), items.end(), [&](const Json& existing) {
            return existing.is_object() && existing.contains("Record") && existing["Record"].is_object() &&
                   (id.empty() ? existing == entry : guid(existing) == id);
        });
        if (!known) items.push_back(std::move(entry));
    }
    Json skills = Json::array();
    for (const auto& row : removed)
        if (row.value("Kind", std::string{}) == "Skill" && row.contains("Id") && row["Id"].is_string())
            skills.push_back({{"Id", row["Id"]}, {"Xp", row.contains("Xp") && row["Xp"].is_number() ? Json(static_cast<std::int64_t>(row["Xp"].get<double>())) : Json(0)}});

    Json progress = SaveCleanup::MergeKeptProgress(session.RemainingProgress, session.ObservedProgress);
    progress = SaveCleanup::MergeKeptProgress(std::move(progress), SaveCleanup::KeptProgressFrom(removed));

    Json request{{"Character", session.Character}};
    if (items != session.Items) { request["Items"] = std::move(items); request["ItemsRevision"] = session.ItemsRevision; }
    if (!skills.empty()) request["KeepSkills"] = std::move(skills);
    if (!session.RetiredSkills.empty()) request["RetireSkills"] = session.RetiredSkills;
    if (progress != session.Progress) { request["Progress"] = std::move(progress); request["ProgressRevision"] = session.ProgressRevision; }
    if (request.size() == 1) return std::nullopt;
    return request;
}

// Sends the update; returns a problem, or empty on success or when there was nothing to keep.
inline std::string Commit(const Call& call, const Session& session, const std::vector<Json>& removed) {
    const auto request = Update(session, removed);
    if (!request) return {};
    try {
        const auto reply = Json::parse(call("rssaves.kept.write", request->dump()));
        return reply.value("Ok", false) ? std::string{} : reply.value("Problem", std::string("RSSaves refused the kept records"));
    } catch (const std::exception& error) {
        return error.what();
    }
}

inline std::size_t ProgressEntryCount(const Json& progress) {
    std::size_t total = 0;
    if (!progress.is_object()) return 0;
    for (const auto& [k, v] : progress.items())
        if (v.is_array()) total += v.size();
    return total;
}

inline std::string Summary(const Session& session, const std::vector<Json>& removed) {
    std::size_t items = 0, skills = 0, restored = 0, retired = 0;
    for (const auto& entry : SaveCleanup::KeptItemsFrom(removed)) { (void)entry; ++items; }
    for (const auto& row : removed) if (row.value("Kind", std::string{}) == "Skill") ++skills;
    const std::size_t progressAdded = ProgressEntryCount(SaveCleanup::KeptProgressFrom(removed)) + ProgressEntryCount(session.ObservedProgress);
    for (const auto& row : session.Restored) (row.contains("Retired") ? retired : restored)++;
    return "kept items=" + std::to_string(items) + " kept skills=" + std::to_string(skills) +
           " kept progress=" + std::to_string(progressAdded) +
           " restored=" + std::to_string(restored) + " retired=" + std::to_string(retired) +
           " still kept=" + std::to_string(session.Remaining.size() + ProgressEntryCount(session.RemainingProgress));
}
}
