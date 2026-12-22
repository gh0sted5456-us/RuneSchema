#pragma once
#include "NativeSaveJson.h"
#include <memory>

namespace saves::native {
// A save counter belongs to the game. Only the local database revision orders
// RSSaves writes. Staging never replaces the previous complete character.
struct NativeCommit {
    std::string guid;
    int64_t revision = 0, previous = -1, generation = 0;
    std::shared_ptr<const std::string> bytes;
    void Confirm(const char* db, std::string_view verified) const;
};
NativeCommit StageNative(const Document& current, int64_t revision, int64_t previous, std::string document);
}
