# J4SSaves modder quickstart

Enable J4SSaves in UE4SS. Give your mod a stable `publisher.mod` ID and use
the GUID of the loaded local character.

## Lua

Copy the [adapter](examples/character_section.lua) and change its owner ID.
Call `section.read(guid)` when the character is ready. Keep the revision it
returns. On `missing`, use your defaults and revision `0`.

On Apply, call `section.commit(guid, revision, payload)`. Keep the new
revision on `ok`. On `conflict`, re-read and reconcile your draft.

An `ok` write is in J4SSaves' local database. To know a later game save carried
it to disk, call `J4SSavesEmbeddedRevisionV1(guid, owner, #guid, #owner)`: your
write is on disk once it returns `ok` with an embedded revision at least the one
your write returned. Anything else means not confirmed yet; don't retry a
transfer automatically on that. Remove your section with `J4SSavesDeleteV1`.

## Cooked Blueprint pak

Use the [Blueprint events](BLUEPRINT-API.md) to store a section. For a pak
that manages its own save, use an [Unreal SaveGame slot](examples/cooked_blueprint_save.md#separate-companion-slot).

A successful API write commits to local storage. Save and reload the
character to test the embedded copy. Use two disposable characters to check
that their data stays separate. The Blueprint events also delete, list and
return save receipts.

See the [modder guide](MODDER-GUIDE.md) for limits and status codes.
