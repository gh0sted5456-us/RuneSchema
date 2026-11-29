---
channel: experimental
promote_to: reference/loaders/raw.md
---

!!! info "Experimental · 0.8.1.0"
    This guide describes the experimental branch. For the current public package, see
    [stable downloads](../../../CURRENT-RELEASE.md). [Experimental overview](../../index.md).

# Raw / DataTables loader

## Step-by-step workflow

Start with the example closest to your idea. Replace its sample paths and IDs
with values from your game, then use the
[testing checklist](../../../modders/testing-and-compatibility.md) to try it out before sharing.

1. Resolve the exact DataTable and inspect the live row struct; prefer a full path when short names are ambiguous.
2. Create `raw/10-camp-rows.jsonc` with table, row and only the fields being changed.
3. Replace all mock-up field names/types. Distinguish patching an existing row from constructing a new row with required data.
4. Restart and inspect rejected properties/read-back, then exercise the asset or station that consumes the row.

**Related guides:** [Assets](../../../reference/loaders/assets.md) references row handles; [buildings](../../../reference/loaders/buildings.md) and [recipes](../../../reference/loaders/recipes.md) connect station data.


**Folder:** `RuneSchema/mods/<ModName>/raw/`

Supported DataTable row creation and patching.

[← Loader reference](../../../LOADER-WALKTHROUGHS.md)

`/raw` creates or patches supported DataTable rows.

```jsonc
{
  "DT_WearableEquipment": {
    "mymod_legs": {
      "Defense": 20.0,
      "MagicResistance": 5.0
    }
  }
}
```

The top-level key may be a unique short name or the exact cooked DataTable
object path:

```jsonc
{
  "/Game/MyMod/Data/DT_Custom.DT_Custom": {
    "ExistingRow": {"SomeField": 10},
    "NewRow": {"SomeField": 20}
  }
}
```

Use the exact path for custom tables or whenever a short name could be
ambiguous. A registry-patch document adds stricter ownership, preconditions,
and all-or-nothing row operations. See
[`schemas/registry-patch-v1.schema.json`](../../../schemas/registry-patch-v1.schema.json)
and `examples/RegistryPatch`.

Qualified targets are resolved by their exact cooked object path and the live
object must report that same path. Composite parents are expanded only when
their `_Common` parent is unambiguous. Applying a target reserves its row range
before callbacks, preventing a serialization/reentry callback from applying
the same range twice. Short names retain legacy behavior; qualify custom or
conflicting tables instead of depending on traversal order.

A composite without a `_Common` parent is rejected (RS-RAW-002); target one
of its parent tables instead. When a parent changes after a composite built
from it has already loaded (the table loaded before RuneSchema's rules were
ready, or a live reload), RuneSchema copies the added, edited and deleted rows
into that composite, taking each row from the last parent that has it, as the
composite itself does. Several mods can therefore add rows to the same parent,
for example new player attributes in `DT_Attributes_Player`, without replacing
`DT_Composite_Attributes_Player`.

Do not guess nested layouts from a USMAP alone. RuneSchema compares the target
against live reflection before committing a row.

For a PAK-owned source table supplying missing rows to a vanilla table, see the
development [cooked-table extension guide](../../COOKED-TABLE-EXTENSIONS.md).
Those imports run before the ordinary JSON edits described here.

## Simple rules

### Keep an existing row and change only selected data

Use the existing-row envelope when a typo must not create a new row:

```jsonc
{
  "$Patch": "/Game/Gameplay/Items/LootDropTables/DT_LootDropTable.DT_LootDropTable:AbyssalDemon",
  "$Target": {
    "$Append": {
      "Resources": [
        {
          "SpawnedItemData": "/Game/Gameplay/Items/Resources/Animal/ITEM_Resources_Abyssal_Ashes.ITEM_Resources_Abyssal_Ashes",
          "MinimumDropAmount": 1,
          "MaximumDropAmount": 1,
          "DropChance": 5.625,
          "bOneInstancePerPlayerOnlyVisibleToThem": false,
          "bAutoAddToInventory": false,
          "bOnlyForPlayersThatInflictedDamage": false
        }
      ]
    }
  }
}
```

This appends a drop, without deduplicating it. A plain `Resources: [...]` replaces
the array. To change an existing drop, use a unique `$Match` inside the array's
`$Patch`, rather than appending a second copy. The [creature-drop walkthrough](../../../modders/creature-drops.md)
explains every field and the [operator guide](../../../modders/append-and-targeted-patches.md)
distinguishes the outer record selector from an array edit.

`DropChance` above is the original mod's value, not a promise that this field is
a percentage. Other drop structures use different contracts.

### Targeting rules

- Use a unique DataTable short name or an exact cooked object path as the top-level key and the row name below it.
- RuneSchema checks the target row's live reflected structure. Supplied fields that exist are written; unknown fields are reported.
- Classic raw files already accept exact cooked paths. Use a registry-patch document when you also need its stricter ownership, precondition and transaction contract.

### Wildcard rows and value checks

- A row key of `"*"` edits every row (optionally narrowed by `$Filters`); `"*": null` empties the table.
- Any other key containing `*` is a case-insensitive row-name pattern: `*` matches any run of characters and `?` exactly one. `"Axe_*"` edits only rows whose names start with `Axe_`; `"Axe_*": null` deletes only those rows. A row that fails is reported with its mod, file and row name, and the remaining matching rows continue.
- Deleting a row that does not exist is not counted as a deletion.
- `$Comment`, `$Filters`, `$Append` and `$PatchOnly` are row directives, not properties. Any other unknown key, including a mistyped `$` key, is reported as a missing property.
- `$PatchOnly` must be `true` or `false`; any other value rejects that table's definition from this file.
- Integer fields need whole numbers that fit the field: `3` and `3.0` work, while `2.5`, or `300` for a byte field, are rejected with the property's name. Enum byte fields need an enum name string.
- Unknown keys inside a nested struct or object value are not written. One warning per value lists them.
- An array object's `Action` may only be `"Clear"`; anything else is rejected.
- During live reload, a missing table is reported and the file's other tables still reload.

## FAQ

### FAQ-RAW-001 — Can /raw edit a DataTable that RuneSchema does not have a special loader for? {#faq-raw-001}

Usually yes, as long as RuneSchema can resolve the DataTable and the row/field
layout matches live Unreal reflection. The classic raw editor is generic: it
looks up each supplied property on the target row struct rather than requiring
a hard-coded implementation for every DataTable.

### FAQ-RAW-002 — Can I use a full cooked DataTable path as the top-level key? {#faq-raw-002}

Yes. Use `/Game/.../DT_Name.DT_Name`. Exact paths are recommended for modded
tables and ambiguous short names.

### FAQ-RAW-003 — What happens if I specify a field that does not exist on the row struct? {#faq-raw-003}

RuneSchema does not blindly write it. The loader checks the reflected row
property; an unknown field is reported instead of being treated as a valid
property.

### FAQ-RAW-004 — Do I need to provide every field in an existing row? {#faq-raw-004}

No. For an existing row, provide the fields you intend to change. RuneSchema
writes the matching reflected properties you supplied.

<span id="working-examples"></span>

### FAQ-RAW-005 — How do I add a creature drop without replacing its existing drops? {#faq-raw-005}

Use the raw row's case-sensitive `$Append: {"Resources": [...]}` form with a
complete typed drop entry. A plain `Resources: [...]` replaces that array.
Append does not deduplicate entries. Follow the [creature-drop lesson](../../../modders/creature-drops.md).

### FAQ-RAW-006 — How do I change one existing entry in a struct array? {#faq-raw-006}

At the array field, use `$Patch: [{"$Match": {...}, "$Target": {...}}]`.
The selector must match exactly one entry. `$Index` is zero-based and more
sensitive to inserts/reordering. This edits an existing entry rather than
appending one. See [targeted patching](../../../modders/append-and-targeted-patches.md).

## Downloadable examples

- [Capes: Attack cape override](../../../examples/Capes/raw/DT_ITEM_Cape_Attack_override.json)
- [Capes: Trimmed Magic skillcape](../../../examples/Capes/raw/DT_ITEM_Cape_Trimmed_Skillcape_Magic_override.json)

---

[← All loaders](../../../LOADER-WALKTHROUGHS.md) · [Authoring guide](../../../AUTHORING-GUIDE.md)
