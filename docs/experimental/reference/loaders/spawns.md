---
channel: experimental
promote_to: reference/loaders/spawns.md
---

# Creature spawns in custom regions

**Experimental.** The authority can activate installed `AISpawnPoint` entries when
a player visits a registered region, even if its streamed level never reports a
World Partition cell. Live gameplay validation is pending.

Use the existing [region definition](../../../reference/loaders/regions.md) and
[spawn entries](../../../reference/loaders/spawns.md). Use world coordinates for
both. The player and the spawn must share a region in the same world. If the
region defines a polygon, points outside it are excluded. Player height and any
specified spawn ground reference must fall within the region's vertical bounds.

The single-player game, host or dedicated server checks pending entries once per
second. A second visitor does not create a second copy. After the last player
leaves, pending placements that depend on a visit pause until another visit.
The game keeps control of existing creatures and their normal respawn rules.

## Verify a placement

1. Visit the region with the mod installed on the authority. Approach an authored
   point within its normal activation distance. Landing at the entrance may leave
   you too far from the creature.
2. With verbose logging enabled, look for `[spawns.region]` in the authority's
   RuneSchema log. This records a placed point or an existing matching creature.
   Grounded entries wait for collision. The normal placement retry budget applies.
3. Check time and quest conditions, native AI settings and cooked navigation if
   the point activates but the creature never appears.
4. Have another player arrive, then leave and return. Check for duplicate
   creatures and verify normal native respawn behavior.
