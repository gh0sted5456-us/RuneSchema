# Equipment loader

## Step-by-step workflow

Start with the example closest to your idea. Replace its sample paths and IDs
with values from your game, then use the
[testing checklist](../../modders/testing-and-compatibility.md) to try it out before sharing.

1. Resolve the worn ItemData path and verify its native equipment/slot class.
2. Create `equipment/10-camp-gear.jsonc` with only the behaviors needed by that item.
3. Replace mock-up item/effect references. Choose Append, Replace or Clear deliberately for granted effects.
4. Restart and check equip, unequip, death, respawn and reconnect on host and clients; unavailable native behavior is not a successful application.

**Related guides:** [Assets](assets.md) creates/patches the item; [effects](effects.md) and [Niagara](niagara.md) supply supported effect references.


**Folder:** `RuneSchema/mods/<ModName>/equipment/`

Wear-triggered effects and supported equipment behavior.

[← Loader reference](../../LOADER-WALKTHROUGHS.md)

Use `/equipment` to bind supported behavior to worn item paths.

```jsonc
{
  "SurgeEvadeLegs": {
    "/Game/MyMod/Items/ITEM_DashLegs.ITEM_DashLegs": true
  },
  "GrantedEffects": {
    "/Game/MyMod/Items/ITEM_DashLegs.ITEM_DashLegs": {
      "Mode": "Append",
      "Effects": ["MyMod:Effects/Movement/Dash"]
    }
  }
}
```

`GrantedEffects` supports `Replace`, `Append`, and `Clear`. Use item data paths,
not executable addresses. Validate equip, unequip, death, respawn, reconnect,
and client presentation.

The loader also accepts supported item fields for native actions, skills,
projectiles, block effects, tags, durability behavior, and other fields that
exist on the selected equipment item. Surge-style movement and
Shadowveil-style presentation use storefront-specific game support; if that
support is unavailable, RuneSchema disables only that behavior and continues
loading the remaining equipment changes.

## New ammo families

`AmmoFamilies` registers a new kind of ranged ammo, such as ball bearings, so
it fits only the weapons made for it. You no longer list every bow and crossbow.

```jsonc
{
  "AmmoFamilies": {
    "BallBearing": {
      "Tag": "Item.Equipment.Ammo.BallBearing",
      // Optional: weapons that fire this family. Leave it out if they already
      // set RequiredAmmoCategory to the tag in their own data.
      "Weapons": ["/Game/MyMod/Guns/ITEM_Pistol.ITEM_Pistol"]
    }
  }
}
```

How it works:

- Give your ammo items the family tag, or a tag under it, such as
  `Item.Equipment.Ammo.BallBearing.Iron`. Register the tag in your mod's
  gameplay tags as usual.
- A bow or crossbow that leaves `RequiredAmmoCategory` empty accepts any ranged
  ammo in its slot. Once any family is registered, RuneSchema gives each such
  weapon its native family: `Item.Equipment.Ammo.Arrow` for the arrow slot and
  `Item.Equipment.Ammo.Bolt` for the bolt slot. This covers vanilla, DLC and
  other mods' weapons, including ones that load later.
- Matching includes child tags, so `Item.Equipment.Ammo.Arrow` still accepts
  `Arrow.Iron`, `Arrow.StatusEffect` and so on.
- A weapon that already requires a category keeps it. A weapon in `Weapons`
  requires its family's tag. One weapon can be in only one family.
- Runes, fishing bait and melee weapons are not changed. With no family
  registered, nothing changes.
- Your weapons choose the slot with their own `AmmoType` (`Arrows` or
  `CrossbowBolts`); put the ammo in that slot.
- Arrows and bolts from other mods must use tags under
  `Item.Equipment.Ammo.Arrow` or `Item.Equipment.Ammo.Bolt` to keep working in
  bows and crossbows that set no category of their own.
- Up to 32 families, each listing up to 256 weapons. Tags may not reuse the
  native `Arrow`, `Bolt` or `Bait` families.

## Simple rules

- Bind supported equipment behavior to worn item data paths.
- `GrantedEffects` supports `Replace`, `Append`, and `Clear`.
- Use item data paths, not executable addresses, and test the full equip/respawn/reconnect cycle.

## FAQ

### FAQ-EQUIPMENT-001 — Can I add an effect without replacing existing granted effects? {#faq-equipment-001}

Yes. Use `GrantedEffects` with `Mode: "Append"`.

### FAQ-EQUIPMENT-002 — What path should an equipment rule target? {#faq-equipment-002}

Target the worn item's data path. Do not use executable addresses.

---

[← All loaders](../../LOADER-WALKTHROUGHS.md) · [Authoring guide](../../AUTHORING-GUIDE.md)
