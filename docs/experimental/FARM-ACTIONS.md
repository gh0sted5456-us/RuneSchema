---
channel: experimental
promote_to: FARM-ACTIONS.md
---

# Farm plot calls for Lua mods

**Experimental.** Lua farm calls are available in builds after RuneSchema 1.0.7.3. All calls were tested on one world (Steam, game 1.1), in single player and on a dedicated server with nobody joined. Joined players have not been tested. Use a test world first.

Every UE4SS Lua mod gets a `RuneSchemaFarm` table. It reads, waters, tills, plants and composts the game's real farm plots, so a helper or settler can look after a field without a player standing there.

## Use

```lua
ExecuteInGameThread(function()
    local plotId = slot:GetPlotID()            -- slot is a FarmSlotComponent
    local plot, why = RuneSchemaFarm.Read(plotId)
    if not plot then print(why) return end
    if plot.Water == 0 then
        local ok, reason = RuneSchemaFarm.Water(plotId)
        if not ok then print(reason) end
    end
end)
```

| Call | Result |
| --- | --- |
| `RuneSchemaFarm.Read(plotId)` | A table, or `nil, reason`. Changes nothing. |
| `RuneSchemaFarm.Water(plotId[, waterType])` | `true`, or `false, reason`. Fills one plot. |
| `RuneSchemaFarm.Till(plotId)` | `true`, or `false, reason`. One finished dig on weeds or a dead plant. |
| `RuneSchemaFarm.Plant(plotId, plantNetId)` | `true`, or `false, reason`. Plants an empty tilled plot. |
| `RuneSchemaFarm.Compost(plotId[, level])` | `true`, or `false, reason`. Fills one plot. |

- Host only: single player, a co-op host or a dedicated server. A joined player gets a refusal.
- Game thread only. Use `ExecuteInGameThread`.
- One plot per call.
- No call takes an item or a tool charge, and none gives XP. The calling mod must charge for the work.
- No call checks building protection, distance or who owns the plot. The calling mod must decide who may use it.
- `Water` always fills the plot. Without a `waterType` it uses the game's own rain water. A `waterType` is a position in the game's water list, and 0 means no water.
- Check that `RuneSchemaFarm` exists before using it. Older RuneSchema builds do not have it.

## Till, plant and compost

These three run the game's own server functions, so the game sets the start values, plans the next growth step, redraws the plot and queues the change for joined players.

- **`Till`** clears a dead plant in one call. On weeds the game removes one growth step per finished dig, so weeds can need up to three calls: repeat while `Stage` is `Weeds`. Each dig on weeds drops the weeds item on the ground, as in normal play. The plot must be loaded. `Till` never digs up a living crop, although the game's own function would. Plant soon after tilling: an empty tilled plot turns back into weeds at its next update.
- **`Plant`** needs the plant's number: its position in `FarmPlantDataSubsystem.NetIdToData`, counted from 0. `Read` shows the same number as `PlantNetId` on a growing plot. Look it up in every session and never save it. The plot must be loaded. A plant that does not suit the plot's tier is planted anyway, as in the game, and `PreferredTier` is then `false`.
- **`Compost`** uses level 1, plain compost, unless a `level` is given. A level is a position in the game's compost list, and 0 means no compost. By hand, filling a plot takes 50 from the bucket; this call takes nothing.

The first of these calls in a session searches the game program once, which takes about a quarter of a second.

The game's own tools also announce the planting or composting to the plot's Blueprint events. These calls do not, so mods and quests that listen there will not notice.

## What Read returns

`Stage` is `Idle`, `Planted`, `Harvestable`, `Weeds`, `Diseased`, `Dead` or `Unknown`.

Numbers: `Growth`, `Water`, `WaterProgress`, `Compost`, `CompostProgress`, `TillingProgress`, `PlantNetId`, `NextUpdateTicks`, `YieldMultiplier`. `PlantNetId` is left out when the game stores it in another size.

True or false: `DiseasedThisStage`, `HarvestedBefore`, `PreferredTier`, `GrowthLock`.

These are the game's raw values. `PlantNetId` is a network number, not an item ID, and must not be saved. An empty plot or weeds show `65535`.

`NextUpdateTicks` is the in-game time of the plot's next update, in ticks of 0.1 microseconds, on the same clock as the game's own in-game time.

## Refusals

| Reason | Meaning |
| --- | --- |
| `farm calls must run on the game thread` | Wrap the call in `ExecuteInGameThread`. |
| `only the host can use farm plots, and only in a loaded world` | Called by a joined player or in the menu. |
| `there is no plot with this id` | The plot was removed, or the ID is wrong. |
| `this plot cannot be watered now: <stage>` | Only `Idle`, `Planted` and `Diseased` plots take water here. |
| `this plot is already watered` | Nothing to do. |
| `that water type does not exist` / `is not loaded` | Leave `waterType` out. |
| `this plot is already tilled` | Nothing to do. |
| `this plot cannot be tilled now: <stage>` | Only `Weeds` and `Dead` plots are tilled here. |
| `this plot cannot be planted now: <stage>` | Only an `Idle` plot can be planted. |
| `that plant does not exist` | Wrong plant number. |
| `the plant list is not loaded` | Try again once the world has loaded. |
| `this plot is not loaded near a player` / `is not fully loaded` | `Till` and `Plant` need the plot in the loaded world. |
| `this plot cannot be composted now: <stage>` | Only `Idle`, `Planted` and `Diseased` plots take compost here. |
| `this plot is already composted` | Nothing to do. |
| `another compost level was already started on this plot` | The game would keep the lower level, so the better compost would be lost. |
| `that compost level does not exist` / `is not loaded` | Leave `level` out. |
| `this farm call is unavailable in this game version` | A game update changed the farm data. |

In the last case RuneSchema writes one `FARM_ACTION_UNAVAILABLE` line to the log, and that call stays off until the game restarts. The other calls keep working. Nothing is written to a plot unless every check passed first.

## Saves

Water, plants and compost on a plot are normal game data. The game saves them, and they stay valid if the mod or RuneSchema is removed. Back up the world before trying an experimental build.
