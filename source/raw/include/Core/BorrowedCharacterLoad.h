#pragma once
#include "Core/SaveCleanup.h"
#include <list>
#include <utility>

namespace PS::SaveCleanup {
struct LoadFrame {
    const void* context;
    const void* function;
    const void* parameters;
    bool operator==(const LoadFrame&) const = default;
};

// A native event may borrow the caller's FString storage. Only the replacement
// belongs to us. Keep the original allocation intact until this frame returns.
template<class Text>
class BorrowedCharacterLoads {
    struct Entry {
        LoadFrame frame;
        Text* target;
        Text original{};
        const void* published{};
    };
    std::list<Entry> active;
public:
    template<class Read>
    void Publish(LoadFrame frame, Text& argument, Text& replacement,
                 const std::string& expected, Read read) {
        auto it = active.begin();
        while (it != active.end() && it->frame != frame) ++it;
        const bool first = it == active.end();
        if (first) it = active.emplace(active.begin(), frame, &argument);
        else if (it->target != &argument || argument.GetCharArray().GetData() != it->published)
            throw std::runtime_error("Character load argument changed during preflight");
        try {
            // Swap arrays, never copy-assign into a borrowed FString.
            CommitArgument(argument.GetCharArray(), replacement.GetCharArray(), expected,
                [&](const auto&) { return read(argument); });
        } catch (...) {
            if (first) active.erase(it);
            throw;
        }
        // Vault, recovery and cleanup may all update the same argument.
        // Only the first swap returns the caller's original buffer.
        if (first) std::swap(it->original.GetCharArray(), replacement.GetCharArray());
        it->published = argument.GetCharArray().GetData();
    }

    void Restore(LoadFrame frame) noexcept {
        for (auto it = active.begin(); it != active.end(); ++it) {
            if (it->frame != frame) continue;
            auto& current = it->target->GetCharArray();
            // If RSSaves returned its outer buffer first, it already released
            // our replacement. Retire its intermediate buffer without rewriting
            // the caller's restored argument.
            if (current.GetData() == it->published)
                std::swap(current, it->original.GetCharArray());
            active.erase(it);
            return;
        }
    }
};
}
