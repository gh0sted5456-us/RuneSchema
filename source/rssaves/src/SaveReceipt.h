#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Correlates a Game Pass character save that RSSaves staged into an Xbox save update with the game's own
// disk result for that character. A staged save is confirmed when:
//   1. Xbox accepted the staged blob write (Submitted),
//   2. Xbox reported that same update committed successfully (Committed) and the game closed it (Closed),
//   3. it is the last write of that character that Xbox committed: no other write of the character, and no
//      write of an unknown character, committed after it (so it is what is on disk), and
//   4. the game then reported a successful disk result for the character (Result).
// The game writes a character twice per save (its plain write and the RSSaves write), sometimes with both
// updates open at once; the commit order decides which one is on disk. Anything ambiguous leaves only that
// save unconfirmed: the next save of the character confirms again, without a restart. Without observed
// commits (ObserveCommits) there is never a receipt. Nothing here touches the store.
namespace j4s::receipt {
struct Staged {
    const void* update = nullptr;
    std::string guid;          // Empty for a character write whose GUID could not be read.
    std::int64_t generation = 0;
    std::string envelope;      // The RSSaves section envelope embedded in the staged document.
    bool closed = false;
    bool ours = true;          // False for a character save RSSaves did not stage; it confirms nothing.
    bool declined = false;     // The Xbox write of the RSSaves blob failed for this update.
    int commit = 0;            // 0 not yet observed, 1 Xbox committed this update, -1 failed, repeated or unprovable
    std::uint64_t order = 0;   // Position of the successful commit among all observed commits.
};

class GamePassTracker {
public:
    static constexpr size_t maxStaged = 32;

    // The Xbox write of an RSSaves-composed character document succeeded for this update.
    void Submitted(const void* update, std::string guid, std::int64_t generation, std::string envelope) {
        if (generation < 0 || guid.empty()) { Unknown(update); return; }
        Track({update, std::move(guid), generation, std::move(envelope), false, true});
    }
    // Any other write of a character document: declined, passed through, filtered or a transfer.
    void Observed(const void* update, std::string guid) {
        if (guid.empty()) { Unknown(update); return; }
        Track({update, std::move(guid), 0, {}, false, false});
    }
    // A character write whose GUID could not be read: it may be any character's, so if it commits after a
    // staged save, that save is not confirmed.
    void Unknown(const void* update) {
        uncertain = true;
        if (!update) { Lost(); return; }
        Track({update, {}, 0, {}, false, false});
    }
    // Commit results that cannot be matched to their updates: the saves now in flight stay unconfirmed.
    void Lost() {
        uncertain = true;
        for (auto& entry : staged) entry.commit = -1;
    }
    // The Xbox write failed. The update still holds a character save, so keep it, unconfirmable.
    void Declined(const void* update) {
        for (auto& entry : staged)
            if (entry.update == update) { entry.ours = false; entry.declined = true; entry.envelope.clear(); }
    }
    // The commit hooks are installed, so commits can be observed for this session.
    void ObserveCommits() { commits = true; }
    // Xbox finished committing this update (true = success). Updates without a character save are ignored.
    void Committed(const void* update, bool success) {
        const auto order = ++clock;
        for (auto& entry : staged)
            if (entry.update == update) {
                if (success && entry.commit == 0) { entry.commit = 1; entry.order = order; }
                else { entry.commit = -1; uncertain = true; }
            }
    }
    void Closed(const void* update) {
        for (auto& entry : staged)
            if (entry.update == update) entry.closed = true;
    }
    // The game's disk result for the character with this GUID. Returns the save to record, if any.
    std::optional<Staged> Result(std::string_view guid, bool success) {
        if (guid.empty()) return std::nullopt;
        const auto mine = [&](const Staged& entry) { return entry.guid == guid; };
        if (!std::any_of(staged.begin(), staged.end(), mine)) return std::nullopt;
        // The character's writes Xbox has finished: committed (or failed) and closed. Writes still open
        // belong to a save in progress and wait for their own result.
        const auto finished = [&](const Staged& entry) { return mine(entry) && entry.closed && entry.commit != 0; };
        const Staged* last = nullptr;
        for (const auto& entry : staged)
            if (finished(entry) && entry.commit == 1 && (!last || entry.order > last->order)) last = &entry;
        std::optional<Staged> receipt;
        const bool confirmable = success && commits && last && last->ours && !last->declined &&
            !std::any_of(staged.begin(), staged.end(), [&](const Staged& entry) {
                // A failed or unprovable commit of this character, any unknown write that committed after it,
                // or a write of this character or an unknown one still in flight could be (or become) what is on disk.
                return (finished(entry) && entry.commit == -1) ||
                       (entry.guid.empty() && entry.commit == 1 && entry.order > last->order) ||
                       ((mine(entry) || entry.guid.empty()) && !finished(entry) && entry.commit != -1 &&
                        !(entry.guid.empty() && entry.closed && entry.commit == 1));
            });
        if (confirmable) receipt = *last;
        else if (success && commits) uncertain = true;
        // This result settles the character's finished writes, and unknown writes that committed before them.
        const auto settled = last ? last->order : 0;
        std::erase_if(staged, [&](const Staged& entry) {
            return finished(entry) || (entry.guid.empty() && entry.closed && entry.commit == 1 && entry.order <= settled);
        });
        return receipt;
    }
    size_t Pending() const { return staged.size(); }
    // Whether any save this session was left unconfirmed (for the log; it does not block later receipts).
    bool Uncertain() const { return uncertain; }
    bool ObservingCommits() const { return commits; }

private:
    void Track(Staged next) {
        if (!next.update) { Lost(); return; }
        // A newer write into an update replaces its draft; a write into an update Xbox already committed or
        // the game closed is a new write the earlier commit does not cover.
        for (auto& entry : staged)
            if (entry.update == next.update && (entry.commit != 0 || entry.closed)) {
                entry.commit = -1; entry.closed = true; entry.update = nullptr; uncertain = true;
            }
        std::erase_if(staged, [&](const Staged& entry) { return entry.update == next.update; });
        // Bounded: drop the oldest finished writes first; never let an unfinished one look absent.
        while (staged.size() >= maxStaged) {
            const auto oldest = std::find_if(staged.begin(), staged.end(),
                                             [](const Staged& entry) { return entry.closed && entry.commit != 0; });
            if (oldest == staged.end()) { staged.erase(staged.begin()); uncertain = true; }
            else staged.erase(oldest);
        }
        staged.push_back(std::move(next));
    }
    std::vector<Staged> staged;
    std::uint64_t clock = 0;
    bool uncertain = false, commits = false;
};
}
