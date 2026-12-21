---
channel: experimental
promote_to: modders/custom-regions.md
---

# Saved island arrivals

**Experimental, pending live verification.** See the [custom region guide](../../modders/custom-regions.md)
for the existing package format. This change requires no new Blueprint or recook.

## Automatic recovery on custom terrain

During initial loading, RegionBridge checks character positions and requests
nearby terrain before registering the map and weather.

If terrain loads around a character, the host or standalone game can lift
the character vertically. The automatic check covers embedded floors up to
180 cm above the feet, with an allowance for the capsule on a slope.
Full-width and narrow centre sweeps must identify the same stable,
walkable surface over three observations at least 200 ms apart. The local
level must be visible or a loaded building floor must pass the configured
grace period. The final check confirms that the character still overlaps
that surface and has room to stand.

A successful correction leaves 3 cm of clearance. RuneSchema checks the
resulting position and releases its own entry hold. Normal game saving
can persist the new position. No save file edits or region recooks are needed.

## Reset Ground Position

If your feet are still stuck in a floor, open the pause menu with **Esc**
and press **Z** once. The prompt appears beside the other position controls.
Resume to check movement. The game's **hold X** action remains available.

Z can lift your character in place on the mainland or on a custom island.
It requires an actual capsule overlap and a stable, walkable floor at most
64 cm above your feet along the centre line. A line trace and two capsule
sweeps must agree on the same surface, accounting for slope. The correction
leaves 3 cm above the highest measured contact and preserves horizontal
position and facing. If standing room is blocked or collision is unavailable,
wait for terrain to load before retrying.

In multiplayer, the host also needs this build. The client asks the host
to check its own character and supplies no coordinates. The request message
confirms dispatch only. The host measures and applies any correction.
The action shares the two-second movement recovery cooldown. It never
releases other movement locks or changes Helpy teleport permissions.

## Verify the result

Return to the main menu and reload a character saved on the island. Check
walking, inventory and Esc before teleporting. Look in `RuneSchema.log` for
the following messages under `[CUSTOM-ENTRY]`.

- `Stable embedded floor` records the measured rise, probe height and whether the host moved the character.
- `[SEATED]` with `confirmed=true` records a verified correction.
- `Saved floor readback` samples movement and collision once, about half a
  second after release. On level ground, look for `mode=1`, `hit=true` and
  `overlap=false`. If the probe misses, ignore the gap value. This check
  cannot move the player or renew the hold.
- `Visible RegionBridge floor confirmed` confirms support after a shallow retry.

If movement stays blocked, include the relevant messages, any `Waiting` and
`Terrain check expired` lines, and the mounted level name in the report.

<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="creating-custom-regions-map-extensions-far-region-systems-regions-how-to"></span>
<span id="mod-folder-layout"></span>
<span id="testing-checklist"></span>
<span id="walkthrough-1-declare-a-custom-region-json-only"></span>
<span id="walkthrough-2-tuning-far-region-systems-regionbridge"></span>
<span id="walkthrough-3-stream-a-cooked-island-level-mainlandattachment"></span>
<span id="walkthrough-4-reference-your-region-across-other-loaders"></span>
<span id="what-happens-automatically"></span>
