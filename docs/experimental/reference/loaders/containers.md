---
channel: experimental
promote_to: reference/loaders/containers.md
---

# Containers loader (`ContainerContentDataAsset`)

The `containers` loader creates or patches `ContainerContentDataAsset` definitions — bulk liquid and fill content types (water, compost, potion fluids, fill colors, icons, and gauge materials) — from `mods/<Mod>/containers/*.json(c)`.

> **Looking for chest or enemy loot tables?** Use the [`loot` loader](loot.md) instead. `ContainerContentDataAsset` represents fluid/fill contents inside jugs, barrels, and vats.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/containers/10-liquids.jsonc
```

- **Phase:** `GameInstanceInit` (enrolls `NewContainers` into `ContainerContentDataSubsystem` with deterministic sorted NetIds).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/containers.schema.json`
- **Experimental schema download:** [containers.schema.json](../../schemas/containers.schema.json)
- **Cooked PAK lane:** `NativeRegistries.ContainerContents`
- **Config toggles:** `[loaders] containers = true`, `[loaderLogging] containers = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/containers.schema.json",
  "NewContainers": {
    "GoldenHoney": {
      "Name": "Golden Honey",
      "Description": "Thick wildflower honey harvested from apiaries.",
      "FillColor": [1.0, 0.78, 0.12, 1.0],
      "BorderColor": [0.65, 0.42, 0.05, 1.0],
      "Icon": "/MyMod/UI/T_Icon_Honey.T_Icon_Honey",
      "NoContainerNotificationTag": "Notification.Container.NoJar"
    }
  }
}
```
