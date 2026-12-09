# Blueprints loader

## Step-by-step workflow

Start with the example closest to your idea. Replace its sample paths and IDs
with values from your game, then use the
[testing checklist](../../modders/testing-and-compatibility.md) to try it out before sharing.

1. Resolve the existing class/component or widget; inspect its supported reflected fields.
2. Create `blueprints/10-camp-widget.jsonc` using the matching default-object or live-widget example below.
3. Replace the class path, property path and value together. `$RuntimeWidget` targets an existing live widget, not a new Blueprint.
4. Restart and visit the relevant screen; check missing fields/bindings and storefront gates. Keep delegates compatible with the target function.

**Related guides:** [PAK content](../../PAK-CONTENT-GUIDE.md) supplies new classes; [strings](strings.md) handles supported source-text replacement.


**Folder:** `RuneSchema/mods/<ModName>/blueprints/`

[← Loader reference](../../LOADER-WALKTHROUGHS.md)

Use `/blueprints` to change supported reflected defaults on a class or component
that is already loaded. The loader does not create Blueprint classes; cook a new
class in a PAK and mount it when your mod needs one.

```jsonc
{
  "BP_BaseBuilding_Chest_Small_C": {
    "BP_Components_WorldItemInventory": {
      "MaxSlotCount": 56,
      "bSupportsSortAndFillStacks": true
    }
  }
}
```

This is the Ash Chest pattern from Increased Storage. The outer key selects an
existing generated class; the next key selects its inventory component. Read
[Bigger chests](../../modders/bigger-chests.md) for the export-to-patch explanation
and safe rollback, or [Bigger inventory](../../modders/bigger-inventory.md) for
matching individual page entries and adjusting their UI.

Check property names and types against the live class. Restart the game after
changing class defaults.

## Existing menu widgets

`$RuntimeWidget` can apply reflected properties to an existing live widget and
bind a compatible multicast UI event to a reflected function. It does not
create new widgets or functions.

```jsonc
{
  "/Game/UI/MainMenu/WBP_MainMenu_CharacterSelect": {
    "$RuntimeWidget": {
      "Character.EditAppearanceButton": {
        "Visibility": "Visible",
        "bIsEnabled": true,
        "RenderOpacity": 1.0,
        "$Bind": {
          "Event": "OnButtonBaseClicked",
          "Target": "Character",
          "Function": "GoToEditAppearance"
        }
      }
    }
  }
}
```

Widget paths use dot-separated reflected properties starting at the live owner.
`$Bind.Target` uses the same form; omit it or use `"$Owner"` to bind a function
on the owner. The delegate and function parameter contracts must be compatible.
Runtime rules are event-driven and deduplicated by target and function.

When a rule applies to only one storefront, gate the whole block:

```jsonc
"$RuntimeWidget": {
  "$Storefront": "GamePass",
  "$SkipMessage": "This rule is only needed on Game Pass.",
  "Character.EditAppearanceButton": {
    "Visibility": "Visible"
  }
}
```

`$Storefront` accepts `"GamePass"`/`"WinGDK"`,
`"Steam"`/`"SteamEpic"`/`"Epic"`, `"Any"`, or an array of these values.
`$SkipMessage` is optional and emitted only when the running storefront is known.

## Simple rules

- Use `/blueprints` only for supported reflected defaults on loaded classes or components.
- Use `$RuntimeWidget` only for existing live widget-tree objects.
- Confirm each field, widget path, delegate, and function against live reflection.
- Restart after changes. Cook and mount a Blueprint when a new class is required.

## FAQ

### FAQ-BLUEPRINTS-001 — Can the Blueprints loader create a new Blueprint class? {#faq-blueprints-001}

No. It edits supported reflected defaults on loaded classes or components. A
new Blueprint class must be cooked and mounted separately.

### FAQ-BLUEPRINTS-002 — Do class-default changes hot-reload safely? {#faq-blueprints-002}

Treat them as restart-required.

### FAQ-BLUEPRINTS-003 — Can a Blueprint mod change a live menu button? {#faq-blueprints-003}

Yes, when the button already exists in the cooked widget tree. Use
`$RuntimeWidget` to apply reflected properties and, if needed, bind a
compatible multicast event to an existing function.

<span id="working-example"></span>

### FAQ-BLUEPRINTS-004 — Which loader changes chest slots and inventory pages? {#faq-blueprints-004}

Use `blueprints` for the inspected inventory component's defaults. Chest
`MaxSlotCount`, inventory page `NumSlots` and widget `RowCount` are separate
fields on their respective owners. Increasing visible boxes alone does not
increase storage. Follow [Bigger chests](../../modders/bigger-chests.md) and
[Bigger inventory](../../modders/bigger-inventory.md); empty extra slots before rollback.

## Downloadable example

- [Fixed Menu: character-creation labels](../../examples/FixedMenu/blueprints/character_creation_text.jsonc)

---

[← All loaders](../../LOADER-WALKTHROUGHS.md) · [Authoring guide](../../AUTHORING-GUIDE.md)

# Replacing a game effect class from a mod

Skill, perk and armour mods sometimes point a game slot at their own effect class
instead of the vanilla one, using `/blueprints`. The usual reason is to make the
vanilla bonus also raise a mod attribute. This works, but the game's UI often
reads its text and numbers straight from the effect class in that slot. A
replacement that only *runs* the vanilla effect breaks that UI.

## What went wrong once (RetiredSkills 0.8.0–0.8.1)

RetiredSkills replaced the three Heavy tiers of the armour Class Bonus:

```jsonc
{
  "BP_PlayerCharacter_C": {
    "BP_Components_PlayerArmorSets": {
      "Heavy_TierOneGE": "/Game/Mods/RetiredSkills/ArmorSets/GE_RetiredSkills_HeavySetT1.GE_RetiredSkills_HeavySetT1_C"
    }
  }
}
```

Each wrapper was an empty infinite parent whose child group ran the vanilla tier
effect plus a mod mark. In play the bonus still applied. But every heavy armour
tooltip, vanilla included, showed **CLASS BONUS 3/3** with three rows reading
`0`.

The inventory tooltip builds its Class Bonus rows from the class default of each
tier effect in `PlayerArmorSetsComponent`. For each tier it reads:

| Field on the effect's class default | Used for |
| --- | --- |
| `Data.OverrideTooltipStatName`, falling back to `Name` | Row label |
| `Data.AmountToModify.Value` | Row value (×100 for percent `StatValueType`s) |
| `Data.StatValueType` | Number formatting |

It does not look inside `ChildGEsGroups`. The wrapper had no `Name`, no
`OverrideTooltipStatName` and no amount, so every row was a bare `0`.

The wrapper also changed behaviour. The vanilla Heavy T2 effect lasts 5 s and is
applied after a block. An infinite wrapper around it no longer expires on its own.

RetiredSkills 0.8.2 fixed this by making each wrapper a **clone** of the vanilla
tier effect: the same `Name`, `AttributeToModify`, `InstanceClass` and `Data`,
with only the mod mark as a child.

## Rules for any effect-class override

1. **Clone; don't just wrap.** A replacement placed in a game slot must carry the
   vanilla effect's own `Name`, `AttributeToModify`, `InstanceClass` and the
   whole `Data` struct (duration type, duration, tooltip stat name, value type
   and amount). Add your extra behaviour as a child group, so the parent still
   *is* the vanilla effect.
2. **Keep the vanilla duration.** Never turn a `Duration` effect into an
   `Infinite` parent. The slot's owner decides when to apply it, often on an
   event such as a block.
3. **Keep text keys.** Copy the vanilla `Name`/`OverrideTooltipStatName` text
   properties as they are (namespace and key), so they stay localized. Don't
   retype them as mod strings.
4. **Copy object references through imports.** `AttributeToModify` points to a
   native attribute class, so add the matching `/Script/Dominion` import in your
   package rather than copying an index. Refuse to build if the vanilla data
   holds any other object reference you did not remap.
5. **Prefer a mark you add elsewhere.** If you only need "is wearing heavy
   armour", consider whether a separate effect (granted by your own perk or
   item) can detect that without taking over a shared game slot.
6. **One owner per slot.** `/blueprints` values for the same class and field
   conflict. The last mod loaded wins, and the other mod's change silently
   disappears. Say in your mod's description which slots you replace.

## Slots known to be read by the UI

| Slot | Reader |
| --- | --- |
| `PlayerArmorSetsComponent.Light/Medium/Heavy_TierOne/Two/ThreeGE` | Inventory tooltip Class Bonus rows; Library recipe entries (`InitializeSetBonusList`) |

Add rows here when another slot is confirmed. Until it is, treat every game
effect slot as UI-visible and follow the rules above.

## Checking a build

1. Load the game with your mod and search `RuneSchema.log` for `RS-BP-012`. Fix
   every one before release.
1. Read your cooked wrapper back as legacy packages (`retoc to-legacy` with the
   game's `global.utoc`). Dump the class default with UAssetAPI and confirm that
   `Name`, `AttributeToModify` and `Data` match the vanilla effect, field for
   field, apart from `DevName` and your child group.
2. In game, hover a vanilla piece of the affected class and one of your own. The
   Class Bonus rows must show the vanilla lines and values, such as
   "−33% Block Stamina Cost" for Heavy T1.
3. For duration effects, trigger the event (for Heavy T2, block an attack) and
   confirm that the bonus ends after its vanilla duration.

## Loader warning: RS-BP-012

The `/blueprints` loader checks every rule that puts a class into a slot whose
current class is a game effect (its class default has a `Data` struct with
`AmountToModify` or `DurationType`). After the rule applies, it compares the
replacement's class default with the original's and logs
[RS-BP-012](../../ERROR-CODES.md#rs-bp-012) when:

- `Name` and `Data.OverrideTooltipStatName` are both empty but the original had
  text;
- `Data.AmountToModify.Value` is 0 but the original's isn't;
- `Data.DurationType` differs;
- another mod already replaced the same slot. The warning names both mods.

The warning names the mod, the rule file, the target, the field and the
mismatched values. It never blocks loading: the rule still applies, so check
your tooltips in game. RetiredSkills 0.8.1's wrappers would have logged two
problems for each Heavy tier, and 0.8.2's clones log nothing.

The warning catches the empty-wrapper mistake. It doesn't prove a replacement is
right. A clone with the wrong amount, or a different `AttributeToModify`, isn't
flagged, so still follow the checklist above.
