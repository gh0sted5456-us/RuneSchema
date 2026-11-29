#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Correlates a Game Pass character save that J4SSaves staged into an Xbox save update with the
// game's own disk result for that character. A save counts only after:
//   1. Xbox accepted the staged blob write (Submitted),
//   2. Xbox reported that same update committed (Committed, from XGameSaveSubmitUpdate or
//      XGameSaveSubmitUpdateResult) and the game closed it (Closed), and then
//   3. the game reported a successful disk result for the same character (Result).
// The disk result alone is never proof: without observed commits (ObserveCommits) there is no
// receipt, and a successful disk result before a successful commit stops receipts until restart.
// Every other character save is tracked too (Observed), so its result can never confirm a J4SSaves
// save. A newer save of a character supersedes an older one that Xbox already committed and the game
// closed (the game saves a character twice and reports one result). Anything else ambiguous (a failed
// result, a result before the close, an overlap with an unfinished save, a character save whose GUID
// is unknown) stops all confirmations until restart. Nothing here touches
// the store.
namespace j4s::receipt {
struct Staged {
    const void* update = nullptr;
    std::string guid;
    std::int64_t generation = 0;
    std::string envelope; // The J4SSaves section envelope embedded in the staged document.
    bool closed = false;
    bool ours = true; // False for a character save J4SSaves did not stage; its result confirms nothing.
    bool declined = false; // The Xbox write of the J4SSaves blob failed for this update.
    int commit = 0;   // 0 not yet observed, 1 Xbox committed this update, -1 the commit failed or repeated
};

class GamePassTracker {
public:
    static constexpr size_t maxStaged = 16;

    // The Xbox write of a J4SSaves-composed character document succeeded for this update.
    void Submitted(const void* update, std::string guid, std::int64_t generation, std::string envelope) {
        if (generation < 0) { Lost(); return; }
        Track({update, std::move(guid), generation, std::move(envelope), false, true});
    }
    // Any other write of a character document: declined, passed through, filtered or a transfer.
    void Observed(const void* update, std::string guid) {
        Track({update, std::move(guid), 0, {}, false, false});
    }
    // A character document whose update or GUID is unknown: its result could belong to any save.
    void Lost() { uncertain = true; staged.clear(); }
    // The Xbox write failed. The update still holds a character save, so keep it, unconfirmable.
    void Declined(const void* update) {
        for (auto& entry : staged)
            if (entry.update == update) { entry.ours = false; entry.declined = true; entry.envelope.clear(); }
    }
    // The commit hooks are installed, so commits can be observed for this session.
    void ObserveCommits() { commits = true; }
    // Xbox finished committing this update (true = success). Updates without a character save are ignored.
    void Committed(const void* update, bool success) {
        for (auto& entry : staged)
            if (entry.update == update) entry.commit = success && entry.commit == 0 ? 1 : -1;
    }
    void Closed(const void* update) {
        for (auto& entry : staged)
            if (entry.update == update) entry.closed = true;
    }
    // The game's disk result for the character with this GUID. Returns the save to record, if any.
    std::optional<Staged> Result(std::string_view guid, bool success) {
        std::vector<Staged> mine;
        std::erase_if(staged, [&](Staged& entry) {
            if (entry.guid != guid) return false;
            mine.push_back(std::move(entry));
            return true;
        });
        if (mine.empty()) return std::nullopt;
        if (!success || mine.size() != 1 || !mine.front().closed) {
            uncertain = true; staged.clear(); return std::nullopt;
        }
        if (!mine.front().ours) return std::nullopt;
        if (!commits) return std::nullopt; // no commit evidence this session: never a receipt
        if (mine.front().commit != 1) { uncertain = true; staged.clear(); return std::nullopt; }
        return std::move(mine.front());
    }
    size_t Pending() const { return staged.size(); }
    bool Uncertain() const { return uncertain; }
    bool ObservingCommits() const { return commits; }

private:
    void Track(Staged next) {
        if (uncertain) return;
        if (!next.update || next.guid.empty()) { Lost(); return; }
        // Game Pass writes a character twice per save (a plain write, then the J4SSaves one) and reports
        // one disk result. An older save of the same character that Xbox already committed and the game
        // closed is complete on its own: the newer save supersedes it, and the result can only count for
        // the newer save once that one is committed and closed too. An older save still open, declined,
        // or without a successful commit keeps the overlap ambiguous.
        if (next.update && !next.guid.empty())
            std::erase_if(staged, [&](const Staged& entry) {
                return entry.guid == next.guid && entry.update != next.update && entry.closed && entry.commit == 1 &&
                       !entry.declined;
            });
        // Once callbacks are ambiguous, later results could belong to an older save. Fail closed until restart.
        const auto conflict = std::any_of(staged.begin(), staged.end(), [&](const Staged& entry) {
            return (entry.guid == next.guid && entry.update != next.update) ||
                   (entry.update == next.update && (entry.closed || entry.commit != 0 || entry.guid != next.guid));
        });
        if (conflict) { Lost(); return; }
        std::erase_if(staged, [&](const Staged& entry) { return entry.update == next.update; });
        if (staged.size() >= maxStaged) { Lost(); return; }
        staged.push_back(std::move(next));
    }
    std::vector<Staged> staged;
    bool uncertain = false, commits = false;
};
}
