# Cooked Blueprint save example

This example saves `{"dye":"blue"}` under `exampleauthor.my-mod` at schema `1`.
Add the two events in the [Blueprint API](../BLUEPRINT-API.md).

| Operation | Request ID | Expected revision | Schema | Payload |
| --- | --- | --- | --- | --- |
| `read` | `1` | `0` | `0` | Empty string |
| `write` | `2` | Revision from read | `1` | `{"dye":"blue"}` |

Pass the same local character GUID and owner on both calls. On `missing`,
use defaults and revision `0`. On `ok`, keep the returned revision. If a
write conflicts, re-read before retrying. Save and reload the character to
check the result.

## Separate companion slot

To manage your own save, make a SaveGame Blueprint class. Use a stable slot
name such as `exampleauthor-my-mod-<character-guid>`. Pass that name and the
same local user index to **Does Save Game Exist**, **Load Game from Slot**,
and **Save Game to Slot**. Check the loaded class and the write result before
clearing your draft. Keep your old slot naming scheme if players already use it.
