#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace saves {
enum class Status { Ok, Missing, Conflict, Invalid, Busy, Incompatible, StorageError, Unavailable };
inline constexpr int maxPayload = 128 * 1024;
struct Section {
    std::int64_t revision = 0;
    int schema = 0;
    std::string payload;
};
const char* Name(Status status);
Status Read(const char* database, std::string_view character, std::string_view owner, Section& result);
Status Write(const char* database, std::string_view character, std::string_view owner,
             std::int64_t expected, int schema, std::string_view payload, std::int64_t& revision);
// Removes one section and records a tombstone at its last revision, so an older embedded
// copy of the same section is not imported again. expected=0 removes any revision.
Status Delete(const char* database, std::string_view character, std::string_view owner, std::int64_t expected);
struct Listing {
    std::string owner;
    std::int64_t revision = 0;
    int schema = 0;
    std::uint32_t size = 0;
};
// Lists the stored sections of one character, ordered by owner.
Status List(const char* database, std::string_view character, std::vector<Listing>& result);

enum class SectionSync { Load, Embed, Companion };
// Imports API records. Companion removes an embedded entry only after its local copy is verified.
Status SyncSections(const char* database, std::string_view character, std::string& envelope, SectionSync mode);

// Native save receipts. RecordEmbedded is called only after the game acknowledged a native save of
// the character on disk and J4SSaves read that save back. It records which section revisions the save
// embedded, per character and runtime (1 Steam, 2 Game Pass), and replaces the previous receipt for
// that character and runtime. Only verified native completions may supersede
// a higher counter. Other receipts must still advance monotonically.
Status RecordEmbedded(const char* database, std::string_view character, int runtime,
                      std::int64_t generation, std::string_view envelope, bool verifiedNative = false);
// The revision of owner in the latest acknowledged native save of character on runtime, and that
// save's generation. Missing when there is no receipt yet (generation 0), or when the latest
// acknowledged save does not embed owner (generation set, revision 0), for example in companion mode.
Status ReadEmbedded(const char* database, std::string_view character, int runtime, std::string_view owner,
                    std::int64_t& revision, std::int64_t& generation);

// The native document is opaque. The game adapter validates its identity and version.
Status ReadNative(const char* database, std::string_view character, Section& result);
Status WriteNative(const char* database, std::string_view character, std::int64_t expected,
                   int schema, std::string_view document, std::int64_t& revision, bool preservePrevious = false);
}
