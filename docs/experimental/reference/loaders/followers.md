---
channel: experimental
promote_to: reference/loaders/followers.md
---

# Followers loader (`FollowerDataAsset`)

The `followers` loader creates or patches `FollowerDataAsset` definitions (summoned pets, spirit familiars, and combat companions) from `mods/<Mod>/followers/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/followers/10-pets.jsonc
```

- **Phase:** `GameInstanceInit` (constructs rooted `/Game/RuneSchema/<Mod>/Followers/FOLLOWER_<Id>.FOLLOWER_<Id>` assets before spells, items, and abilities bind them).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/followers.schema.json`
- **Experimental schema download:** [followers.schema.json](../../schemas/followers.schema.json)
- **Cooked PAK lane:** `NativeRegistries.Followers`
- **Config toggles:** `[loaders] followers = true`, `[loaderLogging] followers = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/followers.schema.json",
  "NewFollowers": {
    "SpiritWolf": {
      "FollowerClass": "/MyMod/Pets/BP_SpiritWolf.BP_SpiritWolf_C",
      "Lifetime": 180.0,
      "Cooldown": 30.0,
      "PowerLevel": 3,
      "EffectDuringSummon": "/MyMod/GE/GE_SpiritBond.GE_SpiritBond_C"
    }
  }
}
```
