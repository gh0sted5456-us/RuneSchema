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

## Custom projectile and magic rune ammo families

`AmmoFamilies` registers isolated projectile (`Ranged`, `Arrows`, `CrossbowBolts`)
or magic rune (`Runes`) ammo families so custom ammo fits only the weapons made
for it — without patching every vanilla, DLC, or modded bow, crossbow, staff, or wand.

```jsonc
{
  "AmmoFamilies": {
    "BallBearing": {
      "AmmoType": "Ranged",
      "Tag": "Item.Equipment.Ammo.BallBearing",
      "Ammo": ["/Game/MyMod/Guns/ITEM_BallBearing_Iron.ITEM_BallBearing_Iron"],
      "Weapons": ["/Game/MyMod/Guns/ITEM_Pistol.ITEM_Pistol"]
    },
    "WarlockGrimoire": {
      "AmmoType": "Runes",
      "Tag": "Item.Equipment.Ammo.WarlockGrimoire",
      "Ammo": ["/Game/MyMod/Grimoires/ITEM_Grimoire_Flame.ITEM_Grimoire_Flame"],
      "Weapons": ["/Game/MyMod/Staves/ITEM_WarlockStaff.ITEM_WarlockStaff"]
    }
  }
}
```

How it works:

- **Automatic GameplayTag registration:** RuneSchema automatically synthesizes
  custom `AmmoFamilies` tags (plus any tags listed in `"GameplayTags"`) into a
  startup GameplayTags pak for Steam (`Windows`), Game Pass (`WinGDK`), and
  Dedicated Server (`WindowsServer`), so `FGameplayTag::MatchesTag` works even
  for JSON-only mods that ship no `.pak` or `*GameplayTags.ini`.
- **Ranged isolation (`Arrows` / `CrossbowBolts`):** When a ranged family is
  active, every bow or crossbow with empty `RequiredAmmoCategory` receives
  `Item.Equipment.Ammo.Arrow` or `Item.Equipment.Ammo.Bolt`.
- **Magic rune isolation (`Runes`):** When a `Runes` family is active (either
  explicitly via `"AmmoType": "Runes"` or auto-detected from listed `Runes`
  weapons / `MagicAmmoData` items), every staff or wand with empty
  `RequiredAmmoCategory` receives `ItemFilter.Type.Equipment.Ammo.Rune`.
  Standard staves/wands never scroll into custom grimoires/runes, and custom
  magic weapons never scroll into vanilla elemental runes.
- **Optional `Ammo` list:** Listing `AmmoData` (`RangedAmmoData` or
  `MagicAmmoData`) paths in `"Ammo"` stamps `Category = Tag` automatically while
  leaving `ItemFilterTags` intact so inventory tabs and filters still display the items.
- Matching includes child tags (`Item.Equipment.Ammo.Arrow.Iron`,
  `ItemFilter.Type.Equipment.Ammo.Rune.Elemental`, etc.).
- Up to 32 families, each listing up to 256 weapons and 256 ammo items. Tags may
  not reuse the native `Arrow`, `Bolt`, or `Bait` roots.

## Custom runes as magic ammo (`MagicAmmo`)

To make a new rune item equippable and castable as magic ammo in standard or
custom staves and wands:

1. Clone a vanilla elemental rune (`ITEM_Rune_Fire`, `ITEM_Rune_Air`,
   `ITEM_Rune_Water`, or `ITEM_Rune_Earth`) in `assets/*.jsonc` via `"$Clone"`
   (or cook a `UMagicAmmoData` asset). Cloned elemental runes automatically
   inherit `Slot = MagicAmmo` and `Category = ItemFilter.Type.Equipment.Ammo.Rune`
   for standard staves and wands.
2. Register its starter spells in `equipment/*.jsonc` under `"MagicAmmo"` so
   `PlayerMagicAttackCollection` maps the rune to primary and secondary spells:

```jsonc
{
  "MagicAmmo": {
    "/Game/MyMod/Runes/ITEM_Rune_Blood.ITEM_Rune_Blood": {
      // Copy starter spells from Fire Rune across Staff and Wand collections,
      // and optionally override PrimarySpell / SecondarySpell or AmmoVfxElement.
      "TemplateAmmo": "/Game/Gameplay/Items/Resources/Magic/ITEM_Rune_Fire.ITEM_Rune_Fire",
      "SecondarySpell": "/Game/MyMod/Spells/DA_Spell_Blood_Secondary.DA_Spell_Blood_Secondary",
      "AmmoVfxElement": "Fire"
    }
  }
}
```

- Omit `AttackCollections` and `Weapons` to enroll the rune into every
  `PlayerMagicAttackCollection` that supports `TemplateAmmo` (standard staves,
  wands, and compatible modded staves/wands) without touching isolated custom
  magic families.
- Specify `AttackCollections` or `Weapons` (combined with `AmmoFamilies` when
  needed) to bind a custom rune or grimoire exclusively to specific staves/wands.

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
