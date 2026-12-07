#include "GamePassCarry.h"
#include "NativeSaveJson.h"
#include "Store.h"

namespace saves::native {
namespace {
struct Journal {
    Section entry;
    Document previous{};
};

Journal ReadJournal(const char* database, const Document& current) {
    Journal journal;
    const auto status = ReadNative(database, current.guid, journal.entry);
    Require(status == Status::Ok || status == Status::Missing, "Game Pass journal unavailable");
    if (status == Status::Ok) {
        Require(journal.entry.schema >= minNativeVersion && journal.entry.payload.size() <= maxDocument,
                "Game Pass journal schema invalid");
        journal.previous = Inspect(journal.entry.payload);
        Require(journal.previous.guid == current.guid, "Game Pass journal GUID differs");
    }
    return journal;
}

void WriteJournal(const char* database, const Document& current, const Journal& journal, std::string_view bytes) {
    if (journal.entry.payload == bytes && journal.entry.schema == current.version) return;
    int64_t revision = 0;
    Require(WriteNative(database, current.guid, journal.entry.revision, current.version, bytes, revision) == Status::Ok,
            "cannot retain Game Pass save in the journal");
}
}

void RememberGamePassSection(const char* database, std::string_view document, const char* modDatabase) {
    Require(document.size() <= maxDocument, "Game Pass document exceeds the blob limit");
    const auto current = Inspect(document);
    if (current.section.empty()) return;
    const auto journal = ReadJournal(database, current);
    if (journal.entry.revision && current.generation < journal.previous.generation) return;
    const bool sameGeneration = journal.entry.revision && current.generation == journal.previous.generation;
    const bool differentSection = !journal.previous.section.empty() && current.section != journal.previous.section;
    Require(!sameGeneration || !differentSection ||
            (modDatabase && current.opaqueSection == journal.previous.opaqueSection),
            "Game Pass load has conflicting opaque mod data at the same generation");
    auto envelope = current.section;
    if (modDatabase) Require(SyncSections(modDatabase, current.guid, envelope, SectionSync::Load) == Status::Ok,
                             "cannot load Game Pass mod sections");
    // Xbox can reread its prior copy while the same generation's newer API revisions are being saved.
    if (sameGeneration && differentSection) return;
    WriteJournal(database, current, journal, document);
}

std::string CarryGamePassSection(const char* database, std::string_view document, const char* modDatabase, bool companion) {
    Require(document.size() <= maxDocument, "Game Pass document exceeds the blob limit");
    const auto current = Inspect(document);
    const auto journal = ReadJournal(database, current);
    Require(!journal.entry.revision || journal.previous.generation <= current.generation,
            "Game Pass journal is newer than the outgoing save");
    const bool bothTagged = !current.section.empty() && !journal.previous.section.empty();
    Require(!bothTagged || current.section == journal.previous.section ||
            (modDatabase && current.opaqueSection == journal.previous.opaqueSection), "Game Pass save has conflicting mod data");
    auto section = current.section.empty() ? journal.previous.section : current.section;
    if (modDatabase && bothTagged && current.section != journal.previous.section) {
        Require(SyncSections(modDatabase, current.guid, section, SectionSync::Load) == Status::Ok,
                "cannot load the outgoing Game Pass mod sections");
        auto previous = journal.previous.section;
        Require(SyncSections(modDatabase, current.guid, previous, SectionSync::Load) == Status::Ok,
                "cannot recover the previous Game Pass mod sections");
    }
    if (section.empty()) section = R"({"format":1,"mods":{}})";
    if (modDatabase) Require(SyncSections(modDatabase, current.guid, section,
                                         companion ? SectionSync::Companion : SectionSync::Embed) == Status::Ok,
                             "cannot merge Game Pass mod sections");
    auto merged = WithModSection(document, current, section);
    WriteJournal(database, current, journal, merged);
    return merged == document ? std::string{} : merged;
}
}
