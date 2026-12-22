#include "NativeCommit.h"
#include "Store.h"

namespace saves::native {
NativeCommit StageNative(const Document& current, int64_t revision, int64_t previous, std::string document) {
    const auto final = Inspect(document);
    Require(!current.rosterOnly && final.guid == current.guid && final.version == current.version &&
            final.generation == current.generation, "native save identity changed during composition");
    return {final.guid, revision, previous, final.generation,
            std::make_shared<const std::string>(std::move(document))};
}

void NativeCommit::Confirm(const char* db, std::string_view verified) const {
    Require(bytes && verified == *bytes, "native save readback differs from staged document");
    const auto final = Inspect(verified);
    Require(final.guid == guid && final.generation == generation, "native save identity changed");
    int64_t next = 0;
    Require(WriteNative(db, guid, revision, final.version, verified, next, previous >= generation) == Status::Ok,
            "native write completed but the RSSaves journal changed or is unavailable");
}
}
