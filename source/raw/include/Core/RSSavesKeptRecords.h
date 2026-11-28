#pragma once
// What RuneSchema's pre-load cleanup removes is kept with the character by the bundled RSSaves
// plugin (services rssaves.kept.read / rssaves.kept.write), and comes back once it is registered:
//  - skill XP goes to RSSaves' j4ssaves.kept-skills record; RSSaves restores it at character load.
//  - whole item records go to rssaves.kept-items; this restores them (SaveCleanup::RestoreKeptItems).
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
    Json Items = Json::array();      // as read
    std::int64_t ItemsRevision = 0;
    Json Remaining = Json::array();  // still kept after restoring
    Json Restored = Json::array();   // put back (or retired) in this document
    std::string Problem;
    bool ChangedDocument() const {
        for (const auto& row : Restored) if (!row.contains("Retired")) return true;
        return false;
    }
};

// Reads the character's kept records and puts registered items back into document.
inline Session Begin(const Call& call, const std::string& character, Json& document,
                     const SaveCleanup::RegistrySnapshot& registry) {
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
        auto restored = SaveCleanup::RestoreKeptItems(document, session.Items, registry);
        session.Remaining = std::move(restored.Remaining);
        session.Restored = std::move(restored.Restored);
        if (session.ChangedDocument()) document = std::move(restored.Save);
    } catch (const std::exception& error) {
        session.Available = false;
        session.Problem = error.what();
    }
    return session;
}

// The rssaves.kept.write request for this load: the kept items still waiting plus the ones cleanup
// just removed, and removed skill XP. Empty when nothing changed.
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
            skills.push_back({{"Id", row["Id"]}, {"Xp", row.contains("Xp") && row["Xp"].is_number_integer() ? row["Xp"] : Json(0)}});
    Json request{{"Character", session.Character}};
    if (items != session.Items) { request["Items"] = std::move(items); request["ItemsRevision"] = session.ItemsRevision; }
    if (!skills.empty()) request["KeepSkills"] = std::move(skills);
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

inline std::string Summary(const Session& session, const std::vector<Json>& removed) {
    std::size_t items = 0, skills = 0, restored = 0, retired = 0;
    for (const auto& entry : SaveCleanup::KeptItemsFrom(removed)) { (void)entry; ++items; }
    for (const auto& row : removed) if (row.value("Kind", std::string{}) == "Skill") ++skills;
    for (const auto& row : session.Restored) (row.contains("Retired") ? retired : restored)++;
    return "kept items=" + std::to_string(items) + " kept skills=" + std::to_string(skills) +
           " restored items=" + std::to_string(restored) + " retired=" + std::to_string(retired) +
           " still kept=" + std::to_string(session.Remaining.size());
}
}
