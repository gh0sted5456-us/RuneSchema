# J4SSaves modder guide

## Section identity

A section belongs to a verified local character GUID and your mod ID. Use a
stable lowercase `publisher.mod` ID of up to 96 characters. Start each label
with a letter or digit. Letters, digits, underscores, and hyphens can follow.
The GUID can use 32 hex digits or the standard hyphenated form.

Use only your own section. Validate payloads before applying them. A remote
update or an editor draft without a bound local character stays in memory.

## Read and write

1. Read after the local character is ready. On `missing`, use your defaults
   or check your legacy save.
2. Decode supported schemas. Migrate older data in memory and leave unknown
   schemas alone.
3. Write on Apply or a save event. Pass the revision from the read, or `0`
   for a new section. A successful write returns the next revision.
4. On `conflict`, re-read and reconcile before retrying.

Payloads are limited to 128 KiB. Use NUL-free text in Lua and Blueprint.
Native callers can store bytes. Use a positive schema number and increase it
for incompatible changes. Writes are synchronous.

A write that returns `ok` has committed to the local database. You can
read the section by the same GUID and owner after a restart, even before
entering a world. Keep using the revision returned by the API.

The first compatible gameplay save embeds the sections when native
integration is active and companion mode is off. If the game cannot publish
the save, the local copy stays available for the next save. A same-revision
conflict between local and embedded data leaves both copies in place.

## Confirming that a write reached the character save

An `ok` write is in the local database, not yet in the native character save.
To know that a later save carried it to disk, ask for the save receipt:

~~~lua
status, embeddedRevision, saveGeneration = J4SSavesEmbeddedRevisionV1(guid, owner, #guid, #owner)
~~~

`ok` means the latest native save of that character that the game acknowledged
on this runtime (Steam or PC Game Pass) embedded your section at
`embeddedRevision`. Your write is on disk once `embeddedRevision` is at least
the revision your write returned. `saveGeneration` is the game's save count for
that save. `missing` means there is no acknowledged save yet (`saveGeneration`
0), or the latest one does not carry your section (`saveGeneration` set), for
example in companion mode or after a delete.

J4SSaves records a receipt only after the game reports a successful disk save
for the same character and J4SSaves has matched that save to the document it
composed. On Steam that is a readback of the final character file. On PC Game
Pass, Xbox must also report that exact save update committed before the game's
disk result; until that ordering is proven in real play, Game Pass records no
receipts unless the commit trace is turned on for testing. A database
commit, a queued or failed save, a companion copy, another character, another
runtime, or an older save generation never counts. Receipts persist across
restarts. Do not treat any other status as confirmation, and do not retry a
transfer automatically while it is unconfirmed.

## Interfaces

~~~lua
status, revision, schema, payload = J4SSavesReadV1(guid, owner, #guid, #owner)
status, newRevision = J4SSavesWriteV1(
    guid, owner, revision, schema, payload, #guid, #owner, #payload)
status = J4SSavesDeleteV1(guid, owner, revision, #guid, #owner)
status, listJson = J4SSavesListV1(guid, #guid)
status, embeddedRevision, saveGeneration = J4SSavesEmbeddedRevisionV1(guid, owner, #guid, #owner)
~~~

`J4SSavesDeleteV1` removes one section. Pass the newest revision you are
removing, or `0` for the stored one; a newer stored copy returns `conflict`.
The delete leaves a tombstone, so an older copy embedded in a save is not
imported again and is dropped on the next save. A later write with revision
`0` recreates the section past the tombstone. Delete only your own section;
save managers such as Helpy delete on the player's request.

`J4SSavesListV1` returns a JSON array of `owner`, `revision`, `schema` and
`size` for one character, without payloads.

Look up the Lua globals when you use them. Pass the original byte lengths.
Use the [Blueprint events](BLUEPRINT-API.md) in cooked paks; they offer the same
read, write, delete, list and receipt operations.

For C or C++, resolve exports from the exact installed J4SSaves DLL path.
Use the [native header](src/J4SSaves.h). A read with a null buffer and zero
capacity returns the size with `J4S_BUFFER_TOO_SMALL`. Use the revision and
schema from the successful read. GUIDs and owner IDs are terminated strings.
Payloads use explicit lengths.

| Status | Action |
| --- | --- |
| `ok` | Use the data or keep the returned revision. |
| `missing` | Use defaults or migrate a legacy save. |
| `conflict` | Re-read and reconcile. Check the stored schema. |
| `invalid` | Check the GUID, owner, schema, revision, and payload. |
| `busy` | Keep the draft and retry later. |
| `incompatible` | Keep the data and use a compatible version. |
| `storage_error` | Keep the draft and report the failure. |
| `unavailable` | Use your fallback or keep the draft for retry. |

## Migration

Migrate only when the new section is missing. Keep the original save until
the new data survives a restart. Pick one writer for each session if you
support both J4SSaves and a separate legacy save.
