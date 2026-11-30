#include "SaveReceipt.h"
#include <iostream>
#include <stdexcept>
#include <string>

// Game Pass save correlation (SaveReceipt.h): a staged save is confirmed when Xbox committed and the game
// closed its update, it is the last write of its character to commit, nothing that could still replace it
// is in flight, and the game then reports a successful disk result. Ambiguity costs only that save.
namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int u1, u2, u3, u4;
constexpr auto a = "decaf000000100020003000000000004", b = "decaf000000100020003000000000005";
// The simple cases assume Xbox committed each update successfully just before the game closed it.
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
    {   // A failed disk result confirms nothing and settles the save.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        Require(!t.Result(a, false) && t.Pending() == 0, "failed result");
    }
    {   // A result before the update closed confirms nothing; the write stays tracked.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        Require(!t.Result(a, true) && t.Pending() == 1, "result before close");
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
    {   // A newer save that committed later is what is on disk.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}");
        t.Closed(&u2);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 8 && t.Pending() == 0, "newer save is the last commit");
    }
    {   // The game's double write with both updates open: the commit order decides.
        GamePassTracker t; t.ObserveCommits();
        t.Observed(&u1, a); t.Submitted(&u2, a, 8, "{}");
        t.Committed(&u1, true); t.Closed(&u1); t.Committed(&u2, true); t.Closed(&u2);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 8, "RSSaves write committed last is confirmed");
        GamePassTracker reversed; reversed.ObserveCommits();
        reversed.Observed(&u1, a); reversed.Submitted(&u2, a, 8, "{}");
        reversed.Committed(&u2, true); reversed.Closed(&u2); reversed.Committed(&u1, true); reversed.Closed(&u1);
        Require(!reversed.Result(a, true) && reversed.Pending() == 0, "plain write committed last confirms nothing");
        reversed.Submitted(&u3, a, 9, "{}"); reversed.Committed(&u3, true); reversed.Closed(&u3);
        Require(reversed.Result(a, true)->generation == 9, "the next save confirms again without a restart");
    }
    {   // A write of the character still in flight could replace the disk copy: that save is unconfirmed.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}");
        t.Submitted(&u2, a, 8, "{}"); t.Committed(&u2, true); t.Closed(&u2);
        Require(!t.Result(a, true) && t.Uncertain() && t.Pending() == 1, "overlap with an open save");
        t.Committed(&u1, true); t.Closed(&u1);
        t.Submitted(&u3, a, 9, "later"); t.Committed(&u3, true); t.Closed(&u3);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 9 && s->envelope == "later", "once the open write finished, the next save confirms");
    }
    {   // An older save's late result while a newer one is still open confirms nothing.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}");
        t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}");
        Require(!t.Result(a, true), "late result with a newer open save");
    }
    {   // Resubmitting into the same open update replaces that update's draft.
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
    {   // Writing into an update after it closed or committed: that save is unconfirmed, the next one confirms.
        Tracker t;
        t.Submitted(&u1, a, 7, "old"); t.Closed(&u1);
        t.Submitted(&u1, a, 8, "new"); t.Closed(&u1);
        Require(!t.Result(a, true) && t.Uncertain(), "closed update reuse is ambiguous");
        t.Submitted(&u2, a, 9, "{}"); t.Closed(&u2);
        Require(t.Result(a, true)->generation == 9, "next save after a reused update");
        GamePassTracker c; c.ObserveCommits();
        c.Submitted(&u1, a, 7, "{}"); c.Committed(&u1, true);
        c.Submitted(&u1, a, 8, "{}");
        Require(c.Uncertain() && c.Pending() == 2, "write after commit");
    }
    {   // Bounded tracking drops the oldest finished writes, and confirmations continue.
        Tracker t;
        int updates[GamePassTracker::maxStaged + 1];
        for (size_t i = 0; i < GamePassTracker::maxStaged; ++i) {
            t.Submitted(&updates[i], "character-" + std::to_string(i), static_cast<std::int64_t>(i), "{}");
            t.Closed(&updates[i]);
        }
        Require(t.Pending() == GamePassTracker::maxStaged, "bounded tracking");
        t.Submitted(&updates[GamePassTracker::maxStaged], "overflow", 99, "{}");
        Require(t.Pending() == GamePassTracker::maxStaged && !t.Result("character-0", true), "oldest finished write dropped");
        t.Submitted(&u3, a, 100, "later"); t.Closed(&u3);
        Require(t.Result(a, true)->generation == 100, "confirmations continue");
    }
    {   // An unreadable write with no update leaves only the saves in flight unconfirmed.
        Tracker t;
        t.Submitted(&u2, a, 7, "{}");
        t.Submitted(nullptr, a, 7, "{}");
        t.Closed(&u2);
        Require(!t.Result(a, true) && t.Uncertain(), "save in flight during an unattributable write");
        t.Submitted(&u1, a, 8, "{}"); t.Closed(&u1);
        Require(t.Result(a, true)->generation == 8, "the next save confirms");
    }
    for (int invalid = 0; invalid < 2; ++invalid) {   // A character write whose GUID is unknown.
        Tracker t;
        if (invalid == 0) t.Submitted(&u3, "", 7, "{}");
        if (invalid == 1) t.Submitted(&u3, a, -1, "{}");
        Require(t.Uncertain() && t.Pending() == 1, "unknown write tracked");
        t.Submitted(&u1, a, 8, "{}"); t.Closed(&u1);
        Require(!t.Result(a, true), "an unknown write still open blocks the receipt");
        t.Closed(&u3);
        t.Submitted(&u2, a, 9, "{}"); t.Closed(&u2);
        Require(t.Result(a, true)->generation == 9, "an unknown write that committed earlier does not block");
        t.Submitted(&u4, a, 10, "{}"); t.Closed(&u4); t.Submitted(&u3, "", 0, "{}"); t.Closed(&u3);
        Require(!t.Result(a, true), "an unknown write that committed after the save blocks it");
    }
    {   // A character save RSSaves did not stage is tracked; its own result confirms nothing.
        Tracker t;
        t.Observed(&u1, a); t.Closed(&u1);
        Require(!t.Result(a, true) && t.Pending() == 0, "untracked save resolves");
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2);
        Require(t.Result(a, true)->generation == 8, "next staged save still confirms");
    }
    {   // The Game Pass order: the game's plain write, then the RSSaves write, then one disk result.
        Tracker t;
        t.Observed(&u1, a); t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2);
        const auto s = t.Result(a, true);
        Require(s && s->generation == 8, "the RSSaves write committed after the plain one");
    }
    {   // A declined write that committed before a newer save does not hide it.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}"); t.Declined(&u1); t.Closed(&u1);
        t.Submitted(&u2, a, 8, "{}"); t.Closed(&u2);
        Require(t.Result(a, true)->generation == 8, "newer save after a declined one");
        Tracker last;
        last.Submitted(&u1, a, 7, "{}"); last.Declined(&u1); last.Closed(&u1);
        Require(!last.Result(a, true), "a declined write on disk confirms nothing");
    }
    {   // Two characters in one update: the later write owns the update.
        Tracker t;
        t.Submitted(&u1, a, 7, "{}"); t.Observed(&u1, b);
        Require(!t.Result(a, true) && t.Pending() == 1, "two characters in one update");
        Tracker lost;
        lost.Submitted(&u2, b, 3, "{}"); lost.Lost(); lost.Closed(&u2);
        Require(!lost.Result(b, true) && lost.Uncertain(), "commit results that cannot be matched");
        lost.Submitted(&u3, b, 4, "{}"); lost.Closed(&u3);
        Require(lost.Result(b, true)->generation == 4, "the next save confirms after lost commit results");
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
    {   // A disk result before the commit is not proof for that save; the next save confirms.
        GamePassTracker t; t.ObserveCommits();
        t.Submitted(&u1, a, 7, "{}"); t.Closed(&u1);
        Require(!t.Result(a, true) && t.Uncertain(), "result before commit");
        t.Committed(&u1, true);
        t.Submitted(&u2, a, 8, "{}"); t.Committed(&u2, true); t.Closed(&u2);
        Require(t.Result(a, true)->generation == 8, "next save after an unproven order");
    }
    {   // A failed or repeated commit confirms nothing for that save.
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
        Require(!t.Result(a, true), "other update's commit");
    }
    std::cout << "PASS Game Pass save correlation: committed, closed, last write, succeeded\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
