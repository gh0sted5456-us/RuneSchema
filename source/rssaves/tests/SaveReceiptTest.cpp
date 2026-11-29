#include "SaveReceipt.h"
#include <iostream>
#include <stdexcept>

// Game Pass save correlation (SaveReceipt.h): Submitted, then Committed and Closed, then a successful
// disk result for the same character. Every other order or outcome confirms nothing.
namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int u1, u2, u3;
constexpr auto a = "decaf000000100020003000000000004", b = "decaf000000100020003000000000005";
// The earlier cases assume Xbox committed each update successfully just before the game closed it.
struct Tracker : j4s::receipt::GamePassTracker {
    Tracker() { ObserveCommits(); }
    void Closed(const void* update) { Committed(update, true); GamePassTracker::Closed(update); }
};
}

int main() try {
    using j4s::receipt::GamePassTracker;
    {   // The normal order confirms once.
        Tracker t;
        t.Submitted(&u1, a, 7, "{\"sections\":{}}");
        t.Closed(&u1);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 7 && s->guid == a && s->envelope == "{\"sections\":{}}" && t.Pending() == 0,
                "submitted, closed and succeeded");
        Require(!t.Result(a, true), "a repeated result confirms nothing");
    }
    {   // A failed disk result confirms nothing and clears the save.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        Require(!t.Result(a, false) && t.Pending() == 0, "failed result");
    }
    {   // A result before the update closed is ambiguous.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        Require(!t.Result(a, true) && t.Pending() == 0, "result before close");
    }
    {   // A declined write carries no draft.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Declined(&u1);
        t.Closed(&u1);
        Require(!t.Result(a, true), "declined write");
    }
    {   // Another character's result never confirms this character's save.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        Require(!t.Result(b, true) && t.Pending() == 1, "wrong character");
        Require(t.Result(a, true).has_value(), "own result still confirms");
    }
    {   // A newer save supersedes an older one Xbox already committed and the game closed.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}");
        t.Closed(&u2);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 8 && t.Pending() == 0 && !t.Uncertain(), "newer save supersedes a finished one");
    }
    {   // Two saves of one character while the older is still open: ambiguous, neither is confirmed.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}");
        t.Submitted(&u2, a, 8, "{}"); t.Committed(&u2, true); t.Closed(&u2);
        Require(!t.Result(a, true) && t.Uncertain(), "overlap with an open save");
        GamePassTracker uncommitted; uncommitted.ObserveCommits();
        uncommitted.Submitted(&u1, a, 7, "{}"); uncommitted.Closed(&u1);
        uncommitted.Submitted(&u2, a, 8, "{}"); uncommitted.Committed(&u2, true); uncommitted.Closed(&u2);
        Require(!uncommitted.Result(a, true) && uncommitted.Uncertain(), "overlap with a closed but uncommitted save");
    }
    {   // An older save's late result while a newer one is still open confirms nothing.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}");
        Require(!t.Result(a, true), "late result with a newer open save");
    }
    {   // An ambiguous result must not let an older callback confirm a later save.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "old");
        t.Submitted(&u2, a, 8, "overlap"); t.Committed(&u2, true); t.Closed(&u2);
        Require(!t.Result(a, true), "overlap not confirmed");
        t.Submitted(&u3, a, 9, "later"); t.Committed(&u3, true); t.Closed(&u3);
        Require(!t.Result(a, true), "late old result must not confirm generation 9");
    }
    {   // Resubmitting into the same update replaces that update's draft.
        Tracker t;
        t.Submitted(&u1, a, 7, "old");
        t.Submitted(&u1, a, 7, "new");
        t.Closed(&u1);
        const auto s = t.Result(a, true);
        Require(s && s->envelope == "new", "same update resubmitted");
    }
    {   // Characters are independent.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Submitted(&u2, b, 3, "{}");
        t.Closed(&u1);
        t.Closed(&u2);
        Require(t.Result(b, true)->generation == 3 && t.Result(a, true)->generation == 7, "two characters");
    }
    {   // A closed update handle cannot be reused to replace an unacknowledged save.
        Tracker t;
        t.Submitted(&u1, a, 7, "old"); t.Closed(&u1);
        t.Submitted(&u1, a, 8, "new"); t.Closed(&u1);
        Require(!t.Result(a, true), "closed update reuse is ambiguous");
    }
    {   // Capacity exhaustion must not evict an older save and make a late callback look current.
        Tracker t;
        int updates[GamePassTracker::maxStaged + 1];
        for (size_t i = 0; i < GamePassTracker::maxStaged; ++i) {
            t.Submitted(&updates[i], "character-" + std::to_string(i), i, "{}");
            t.Closed(&updates[i]);
        }
        Require(t.Pending() == GamePassTracker::maxStaged, "bounded tracking");
        t.Submitted(&updates[GamePassTracker::maxStaged], "overflow", 99, "{}");
        Require(t.Pending() == 0 && !t.Result("character-0", true), "overflow fails closed");
        t.Submitted(&u3, a, 100, "later"); t.Closed(&u3);
        Require(!t.Result(a, true), "no confirmations after losing correlation");
    }
    for (int invalid = 0; invalid < 3; ++invalid) {   // An unattributable character save stops receipts.
        Tracker t;
        if (invalid == 0) t.Submitted(nullptr, a, 7, "{}");
        if (invalid == 1) t.Submitted(&u3, "", 7, "{}");
        if (invalid == 2) t.Submitted(&u3, a, -1, "{}");
        Require(t.Pending() == 0 && t.Uncertain(), "invalid submission fails closed");
        t.Submitted(&u1, a, 8, "{}"); t.Closed(&u1);
        Require(!t.Result(a, true), "no receipts after an invalid submission");
    }
    {   // A character save J4SSaves did not stage is tracked; its own result confirms nothing.
        Tracker t;
        t.Observed(&u1, a); t.Closed(&u1);
        Require(!t.Result(a, true) && !t.Uncertain() && t.Pending() == 0, "untracked save resolves quietly");
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2);
        Require(t.Result(a, true)->generation == 8, "next staged save still confirms");
    }
    {   // The Game Pass order: the game's plain write, then the J4SSaves write, then one disk result.
        Tracker t;
        t.Observed(&u1, a); t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 8 && !t.Uncertain(), "a finished plain save is superseded by the J4SSaves save");
    }
    {   // A declined write stays unconfirmable, so a newer save cannot take its late result.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}"); t.Declined(&u1); t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2);
        Require(!t.Result(a, true) && t.Uncertain(), "declined overlap fails closed");
    }
    {   // One update carrying two characters is ambiguous; an unknown GUID stops receipts.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}"); t.Observed(&u1, b);
        Require(t.Uncertain() && t.Pending() == 0, "two characters in one update");
        Tracker lost;
        lost.Submitted(&u2, b, 3, "{}"); lost.Lost(); lost.Closed(&u2);
        Require(!lost.Result(b, true) && lost.Uncertain(), "unknown character save");
    }
    {   // Without observed commits there is never a receipt, and that alone is not an error.
        GamePassTracker t;
        t.Submitted(&u1, a, 7, "{}"); t.Closed(&u1);
        Require(!t.Result(a, true) && !t.Uncertain() && !t.ObservingCommits(), "no commit evidence, no receipt");
    }
    {   // Commit then close, or close then commit: both confirm once the disk result follows.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}"); t.Committed(&u1, true); t.Closed(&u1);
        Require(t.Result(a, true)->generation == 7, "commit, close, result");
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2); t.Committed(&u2, true);
        Require(t.Result(a, true)->generation == 8, "close, commit, result");
    }
    {   // A disk result before the commit is not proof: receipts stop until restart.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}"); t.Closed(&u1);
        Require(!t.Result(a, true) && t.Uncertain(), "result before commit");
        t.Committed(&u1, true);
        t.Submitted(&u2, a, 8, "{}"); t.Committed(&u2, true); t.Closed(&u2);
        Require(!t.Result(a, true), "nothing after an unproven order");
    }
    {   // A failed or repeated commit followed by a successful disk result stops receipts.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}"); t.Committed(&u1, false); t.Closed(&u1);
        Require(!t.Result(a, true) && t.Uncertain(), "failed commit");
        GamePassTracker twice; twice.ObserveCommits();
        twice.Submitted(&u1, a, 7, "{}"); twice.Committed(&u1, true); twice.Committed(&u1, true); twice.Closed(&u1);
        Require(!twice.Result(a, true) && twice.Uncertain(), "repeated commit");
    }
    {   // Commits of updates without a character save are ignored; another update's commit never counts.
        GamePassTracker t; t.ObserveCommits();
        t.Committed(&u3, true);
        t.Submitted(&u1, a, 7, "{}"); t.Committed(&u2, true); t.Closed(&u1);
        Require(!t.Result(a, true) && t.Uncertain(), "other update's commit");
    }
    {   // Writing into an update after it was committed is ambiguous.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}"); t.Committed(&u1, true);
        t.Submitted(&u1, a, 8, "{}");
        Require(t.Uncertain() && t.Pending() == 0, "write after commit");
    }
    std::cout << "PASS Game Pass save correlation: submitted, closed, succeeded, single save per character\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
