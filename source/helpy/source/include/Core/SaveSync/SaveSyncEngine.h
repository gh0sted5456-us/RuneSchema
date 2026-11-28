#pragma once
#include "Core/SaveSync/SaveSyncChannel.h"
#include <atomic>
#include <shared_mutex>

// The sync itself. The device that starts a sync ("client") plans every step; the other device
// ("host") only answers bounded, verified requests, and refuses any write whose file changed
// since the client looked at it. Either side refuses all writes while its CanWrite guard says
// no (Helpy: while the game is running).
namespace PS::SaveSync {
inline constexpr size_t Chunk = 2u << 20; // Raw bytes per get/put message.

inline std::string Base64(std::string_view in) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out; out.reserve((in.size() + 2) / 3 * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        const uint32_t n = uint32_t(static_cast<unsigned char>(in[i])) << 16 | (i + 1 < in.size() ? uint32_t(static_cast<unsigned char>(in[i + 1])) << 8 : 0) | (i + 2 < in.size() ? static_cast<unsigned char>(in[i + 2]) : 0);
        out += table[n >> 18 & 63]; out += table[n >> 12 & 63]; out += i + 1 < in.size() ? table[n >> 6 & 63] : '='; out += i + 2 < in.size() ? table[n & 63] : '=';
    }
    return out;
}
inline std::string Unbase64(std::string_view in) {
    if (in.size() % 4) throw std::runtime_error("Invalid base64");
    const auto value = [](char c) -> int { if (c >= 'A' && c <= 'Z') return c - 'A'; if (c >= 'a' && c <= 'z') return c - 'a' + 26; if (c >= '0' && c <= '9') return c - '0' + 52; if (c == '+') return 62; if (c == '/') return 63; throw std::runtime_error("Invalid base64"); };
    std::string out; out.reserve(in.size() / 4 * 3);
    for (size_t i = 0; i < in.size(); i += 4) {
        const int pad = (in[i + 3] == '=') + (in[i + 2] == '=');
        if (pad && i + 4 != in.size()) throw std::runtime_error("Invalid base64");
        const uint32_t n = value(in[i]) << 18 | value(in[i + 1]) << 12 | (in[i + 2] == '=' ? 0 : value(in[i + 2]) << 6) | (in[i + 3] == '=' ? 0 : value(in[i + 3]));
        out += char(n >> 16); if (pad < 2) out += char(n >> 8 & 255); if (pad < 1) out += char(n & 255);
    }
    return out;
}

// Collections apps registered on this device. Thread-safe.
class Collections {
public:
    void Register(Collection c) { Validate(c); std::unique_lock lock(m_mutex); if (!m_items.contains(c.Id) && m_items.size() >= 64) throw std::runtime_error("Too many save sync collections"); m_items[c.Id] = std::move(c); }
    void Unregister(const std::string& id) { std::unique_lock lock(m_mutex); m_items.erase(id); }
    std::optional<Collection> Find(const std::string& id) const { std::shared_lock lock(m_mutex); const auto f = m_items.find(id); return f == m_items.end() ? std::nullopt : std::optional<Collection>(f->second); }
    std::vector<Collection> All() const { std::shared_lock lock(m_mutex); std::vector<Collection> out; for (const auto& [_, c] : m_items) out.push_back(c); return out; }
private:
    mutable std::shared_mutex m_mutex;
    std::map<std::string, Collection> m_items;
};

struct Options {
    std::function<bool(const Collection&)> CanWrite = [](const Collection&) { return true; };
    // User decisions for paths that conflicted earlier: Push = keep this device's copy, Pull = take theirs.
    std::map<std::string, std::map<std::string, Action>> Resolve; // collection -> path -> action
};
struct FileResult { std::string Collection, Path; Action What = Action::Same; bool Done = false; std::string Note; std::vector<std::string> Fields; };
struct Report {
    std::string Peer, PeerName, Via, Stamp;
    std::vector<std::string> Collections;
    std::vector<FileResult> Files;
    size_t Pulled = 0, Pushed = 0, Merged = 0, Deleted = 0, Conflicts = 0;
    std::vector<std::string> Problems;
    Json ToJson() const {
        Json files = Json::array();
        for (const auto& f : Files) if (f.What != Action::Same) files.push_back({{"Collection", f.Collection}, {"Path", f.Path}, {"Action", Name(f.What)}, {"Done", f.Done}, {"Note", f.Note}, {"Fields", f.Fields}});
        return {{"Peer", Peer}, {"PeerName", PeerName}, {"Via", Via}, {"Stamp", Stamp}, {"Collections", Collections}, {"Pulled", Pulled}, {"Pushed", Pushed}, {"Merged", Merged}, {"Deleted", Deleted}, {"Conflicts", Conflicts}, {"Files", files}, {"Problems", Problems}};
    }
};

namespace Detail {
inline std::string Sha(std::string_view bytes) { return Crypto::Hex(Crypto::Sha256(bytes)); }
inline std::optional<std::string> CurrentSha(const Collection& c, const std::string& path) {
    const auto file = c.Root / fs::u8path(path);
    if (!fs::exists(file)) return std::nullopt;
    if (Linked(file)) throw std::runtime_error("A save file is a link; refusing it");
    return Sha(ReadFile(file));
}
inline std::map<std::string, std::string> Contents(const Collection& c, const Manifest& m) {
    std::map<std::string, std::string> out; if (!c.JsonMerge) return out;
    for (const auto& [path, e] : m) { const auto bytes = ReadFile(c.Root / fs::u8path(path)); if (Detail::Sha(bytes) == e.Sha256) out[path] = bytes; }
    return out;
}
// Replace or remove one file after checking it is still what the plan saw.
inline void Apply(const Store& store, const std::string& stamp, const Collection& c, const std::string& path, const std::optional<std::string>& expect, const std::optional<std::string>& bytes) {
    if (!SafeRelative(path)) throw std::runtime_error("Invalid save path");
    if (CurrentSha(c, path) != expect) throw std::runtime_error("changed on this device during the sync; sync again");
    store.Backup(stamp, c, path);
    const auto file = c.Root / fs::u8path(path);
    if (bytes) WriteAtomic(file, *bytes);
    else if (!DeleteFileW(file.c_str())) throw std::runtime_error("could not remove the file");
}
}

// Answers one encrypted session until the client says bye. Run per accepted connection.
inline void Serve(Channel& channel, Store& store, const Collections& collections, const Options& options = {}) {
    const auto stamp = NowStamp();
    std::map<std::string, std::string> uploads; // "collection|path" -> bytes received so far
    for (;;) {
        Json request;
        try { request = channel.Receive(); } catch (...) { return; }
        const auto op = request.value("Op", std::string{});
        try {
            if (op == "bye") { channel.Send({{"Op", "bye"}}); store.Touch(channel.Peer()); return; }
            if (op == "list") {
                Json list = Json::array();
                for (const auto& c : collections.All()) list.push_back({{"Id", c.Id}, {"Owner", c.Owner}, {"Title", c.Title}, {"JsonMerge", c.JsonMerge}});
                channel.Send({{"Op", "list"}, {"Collections", list}}); continue;
            }
            const auto id = request.at("Collection").get<std::string>();
            const auto c = collections.Find(id); if (!c) throw std::runtime_error("This device does not sync " + id);
            if (op == "manifest") { channel.Send({{"Op", "manifest"}, {"Manifest", ToJson(Scan(*c))}}); continue; }
            if (op == "commit") {
                const auto agreed = FromJson(request.at("Manifest"));
                const auto now = Scan(*c);
                for (const auto& [path, e] : agreed) { const auto f = now.find(path); if (f == now.end() || !(f->second == e)) throw std::runtime_error("files changed during the sync; sync again"); }
                store.SetBase(channel.Peer(), id, agreed, Detail::Contents(*c, agreed));
                channel.Send({{"Op", "committed"}}); continue;
            }
            const auto path = request.at("Path").get<std::string>(); if (!SafeRelative(path)) throw std::runtime_error("Invalid save path");
            if (op == "get") {
                const auto bytes = ReadFile(c->Root / fs::u8path(path));
                const auto offset = request.value("Offset", size_t{}); if (offset > bytes.size()) throw std::runtime_error("Invalid offset");
                const auto part = std::string_view(bytes).substr(offset, Chunk);
                channel.Send({{"Op", "data"}, {"Size", bytes.size()}, {"Sha256", Detail::Sha(bytes)}, {"Offset", offset}, {"Data", Base64(part)}, {"Final", offset + part.size() == bytes.size()}});
                continue;
            }
            const auto expect = request.at("Expect").is_null() ? std::optional<std::string>{} : std::optional<std::string>(request.at("Expect").get<std::string>());
            if (op == "put") {
                auto& buffer = uploads[id + "|" + path];
                if (request.value("Offset", size_t{}) != buffer.size()) { uploads.erase(id + "|" + path); throw std::runtime_error("Upload out of order"); }
                buffer += Unbase64(request.at("Data").get<std::string>());
                if (buffer.size() > MaxFileBytes) { uploads.erase(id + "|" + path); throw std::runtime_error("A save file exceeds the sync size limit"); }
                if (!request.value("Final", false)) { channel.Send({{"Op", "more"}}); continue; }
                const auto bytes = std::move(buffer); uploads.erase(id + "|" + path);
                if (Detail::Sha(bytes) != request.at("Sha256").get<std::string>()) throw std::runtime_error("A save file arrived damaged");
                if (!options.CanWrite(*c)) throw std::runtime_error("Close the game on this device first");
                Detail::Apply(store, stamp, *c, path, expect, bytes);
                channel.Send({{"Op", "stored"}}); continue;
            }
            if (op == "delete") {
                if (!options.CanWrite(*c)) throw std::runtime_error("Close the game on this device first");
                Detail::Apply(store, stamp, *c, path, expect, std::nullopt);
                channel.Send({{"Op", "stored"}}); continue;
            }
            throw std::runtime_error("Unknown request " + op);
        } catch (const std::exception& error) {
            channel.Send({{"Op", "error"}, {"Message", std::string(error.what()).substr(0, 300)}});
        }
    }
}

namespace Detail {
inline std::string Get(Channel& channel, const std::string& id, const std::string& path, const std::string& expectSha) {
    std::string bytes;
    for (;;) {
        const auto reply = channel.Call({{"Op", "get"}, {"Collection", id}, {"Path", path}, {"Offset", bytes.size()}});
        if (reply.at("Offset").get<size_t>() != bytes.size()) throw std::runtime_error("Download out of order");
        bytes += Unbase64(reply.at("Data").get<std::string>());
        if (bytes.size() > MaxFileBytes) throw std::runtime_error("A save file exceeds the sync size limit");
        if (reply.value("Final", false)) break;
    }
    if (Sha(bytes) != expectSha) throw std::runtime_error("changed on the other device during the sync; sync again");
    return bytes;
}
inline void Put(Channel& channel, const std::string& id, const std::string& path, const std::optional<std::string>& expect, const std::string& bytes) {
    const Json want = expect ? Json(*expect) : Json(nullptr);
    size_t offset = 0;
    do {
        const auto part = std::string_view(bytes).substr(offset, Chunk); const bool final = offset + part.size() == bytes.size();
        channel.Call({{"Op", "put"}, {"Collection", id}, {"Path", path}, {"Expect", want}, {"Sha256", Sha(bytes)}, {"Offset", offset}, {"Data", Base64(part)}, {"Final", final}});
        offset += part.size();
    } while (offset < bytes.size());
}
}

// Syncs every collection both devices have (or only `only`), as the client.
inline Report Sync(Channel& channel, Store& store, const Collections& collections, const Options& options = {}, const std::vector<std::string>& only = {}) {
    Report report; report.Peer = channel.Peer(); report.Via = channel.Raw().Describe(); report.Stamp = NowStamp();
    if (const auto d = store.Find(report.Peer)) report.PeerName = d->Name;
    const auto list = channel.Call({{"Op", "list"}});
    for (const auto& remote : list.at("Collections")) {
        const auto id = remote.at("Id").get<std::string>();
        const auto local = collections.Find(id);
        if (!local || (!only.empty() && std::find(only.begin(), only.end(), id) == only.end())) continue;
        const auto& c = *local; report.Collections.push_back(id);
        try {
            const auto mine = Scan(c);
            const auto theirs = FromJson(channel.Call({{"Op", "manifest"}, {"Collection", id}}).at("Manifest"));
            const auto base = store.Base(report.Peer, id);
            auto plan = Compare(base, mine, theirs, c.JsonMerge);
            const auto resolutions = options.Resolve.find(id);
            const bool writable = options.CanWrite(c);
            std::set<std::string> unresolved;
            for (auto& step : plan) {
                if (step.What == Action::Same) continue;
                if (resolutions != options.Resolve.end()) if (const auto r = resolutions->second.find(step.Path); r != resolutions->second.end() && (step.What == Action::Conflict || step.What == Action::Merge))
                    step.What = r->second == Action::Push ? (step.Local ? Action::Push : Action::DeleteRemote) : (step.Remote ? Action::Pull : Action::DeleteLocal);
                FileResult result{id, step.Path, step.What};
                const auto localSha = step.Local ? std::optional<std::string>(step.Local->Sha256) : std::nullopt;
                const auto remoteSha = step.Remote ? std::optional<std::string>(step.Remote->Sha256) : std::nullopt;
                try {
                    switch (step.What) {
                    case Action::Pull: {
                        if (!writable) throw std::runtime_error("Close the game on this device first");
                        const auto bytes = Detail::Get(channel, id, step.Path, *remoteSha);
                        Detail::Apply(store, report.Stamp, c, step.Path, localSha, bytes); ++report.Pulled; break; }
                    case Action::Push: {
                        const auto bytes = ReadFile(c.Root / fs::u8path(step.Path));
                        if (Detail::Sha(bytes) != *localSha) throw std::runtime_error("changed on this device during the sync; sync again");
                        Detail::Put(channel, id, step.Path, remoteSha, bytes); ++report.Pushed; break; }
                    case Action::DeleteLocal:
                        if (!writable) throw std::runtime_error("Close the game on this device first");
                        Detail::Apply(store, report.Stamp, c, step.Path, localSha, std::nullopt); ++report.Deleted; break;
                    case Action::DeleteRemote:
                        channel.Call({{"Op", "delete"}, {"Collection", id}, {"Path", step.Path}, {"Expect", remoteSha ? Json(*remoteSha) : Json(nullptr)}}); ++report.Deleted; break;
                    case Action::Merge: {
                        const auto theirsBytes = Detail::Get(channel, id, step.Path, *remoteSha);
                        const auto mineBytes = ReadFile(c.Root / fs::u8path(step.Path));
                        const auto merged = MergeText(store.BaseContent(report.Peer, id, step.Path), mineBytes, theirsBytes);
                        if (!merged.Clean) {
                            result.What = Action::Conflict; result.Fields = merged.Conflicts;
                            result.Note = "kept this device's copy; theirs saved to " + store.Conflict(report.Stamp, c, step.Path, report.Peer, theirsBytes).string();
                            ++report.Conflicts; unresolved.insert(step.Path); break;
                        }
                        if (!writable) throw std::runtime_error("Close the game on this device first");
                        Detail::Put(channel, id, step.Path, remoteSha, merged.Text);
                        Detail::Apply(store, report.Stamp, c, step.Path, localSha, merged.Text); ++report.Merged; break; }
                    case Action::Conflict: {
                        if (remoteSha) result.Note = "kept this device's copy; theirs saved to " + store.Conflict(report.Stamp, c, step.Path, report.Peer, Detail::Get(channel, id, step.Path, *remoteSha)).string();
                        else result.Note = "deleted on the other device but changed here; kept this device's copy";
                        ++report.Conflicts; unresolved.insert(step.Path); break; }
                    default: break;
                    }
                    result.Done = step.What != Action::Conflict && result.What != Action::Conflict;
                } catch (const std::exception& error) { result.Note = error.what(); unresolved.insert(step.Path); }
                report.Files.push_back(std::move(result));
            }
            // Agree on what now matches; unresolved paths keep their old base so they stay visible.
            const auto nowMine = Scan(c);
            const auto nowTheirs = FromJson(channel.Call({{"Op", "manifest"}, {"Collection", id}}).at("Manifest"));
            // present: identical on both devices now (what the host records). agreed adds, for this
            // device only, the old base of each unresolved path, so the next sync still sees it.
            Manifest present;
            for (const auto& [path, e] : nowMine) if (!unresolved.contains(path)) if (const auto f = nowTheirs.find(path); f != nowTheirs.end() && f->second == e) present[path] = e;
            Manifest agreed = present;
            if (base) for (const auto& path : unresolved) if (const auto f = base->find(path); f != base->end()) agreed[path] = f->second;
            channel.Call({{"Op", "commit"}, {"Collection", id}, {"Manifest", ToJson(present)}});
            auto contents = Detail::Contents(c, present);
            if (base && c.JsonMerge) for (const auto& path : unresolved) if (!present.contains(path) && agreed.contains(path)) contents[path] = store.BaseContent(report.Peer, id, path);
            store.SetBase(report.Peer, id, agreed, contents);
        } catch (const std::exception& error) { report.Problems.push_back(id + ": " + error.what()); }
    }
    try { channel.Call({{"Op", "bye"}}); } catch (...) {}
    store.Touch(report.Peer);
    return report;
}
}
