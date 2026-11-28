# Blueprint save API

Enable J4SSaves in UE4SS. Add both custom events to the same local actor or
component. Set replication to **Not Replicated** and leave the request body
empty. J4SSaves supplies the bridge.

| Event | Pins in order |
| --- | --- |
| `J4SSaves_SectionRequestV1` | Operation String, Request ID Integer64, Character GUID String, Owner String, Expected Revision Integer64, Schema Integer, Payload String |
| `J4SSaves_SectionResultV1` | Request ID Integer64, Status String, Revision Integer64, Schema Integer, Payload String |

| Operation | Request pins | Result |
| --- | --- | --- |
| `read` | Revision and schema `0`, empty payload | Revision, schema and payload of your section |
| `write` | Last revision (`0` for a new section), positive schema, text payload such as JSON | The new revision on `ok` |
| `delete` | The newest revision you are removing, or `0` for the stored one | Status only. A newer stored copy returns `conflict` |
| `list` | Owner is ignored | Payload: a JSON array of `owner`, `revision`, `schema` and `size` |
| `receipt` | Revision and schema `0` | Revision: the revision the character's latest acknowledged save embedded. Payload: `{"SaveGeneration":n}` |

Keep the revision returned on `ok`. A delete leaves a tombstone, so an older copy in a save
isn't imported again; a later `write` with revision `0` recreates the section. Delete only
your own section.

A `write` that returns `ok` is in the local database, not yet proof that a game save carried it
to disk. Your write is on disk once `receipt` returns `ok` with a revision at least the one your
write returned. `missing` means not confirmed yet: don't retry a transfer automatically on it.
On PC Game Pass, receipts stay off until the Xbox save order is proven; see
[Confirming that a write reached the character save](MODDER-GUIDE.md#confirming-that-a-write-reached-the-character-save).

Record the pending request ID and character before calling the event. The
bridge can respond during the call. Match the result to the same character.

See the [example](examples/cooked_blueprint_save.md) and the
[status codes](MODDER-GUIDE.md#interfaces).
