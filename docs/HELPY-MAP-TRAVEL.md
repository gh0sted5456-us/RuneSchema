# Helpy map travel

For shared island artwork, native background calibration and named teleport destinations, see [WorldBuilder map export](experimental/modders/worldbuilder-map-export.md).

In the October 27 maintenance refresh, map action panels open in the center of Helpy. Their headings, coordinates
and mode controls are centered; search fields and player selectors fill the
available form width. Long content scrolls inside the panel, with the action
button retained below it. Dialogs and floating tools open centered and can
still be moved; hover details stay centered on the control that owns them and
context menus remain beside the clicked target.

In **Helpy → World → Map**, click a destination, choose **Teleport**, select the player,
then choose **Teleport player here**. This extends Helpy only, not the game's
normal map. Use the host's Helpy in multiplayer; remote clients do not receive a
new unauthenticated teleport command.

The destination need not already be visible or have collision loaded. A transient,
non-replicated streaming-source actor prepares the clicked area while the player
stays at the departure point. The game thread polls activated-cell readiness
without sleeping or forcing a synchronous world-streaming flush. It then checks
the landing footprint against blocking ground over the native map's full height
range. Unavailable ground, cliffs and invalid capsules prevent departure.

After preparation, RuneSchema invokes the game's reflected
`TeleportationSubsystem.TeleportWithParams` service with normal checks enabled
(`bNoCheck=false`, `bIsATest=false`) and the verified target. Every journey uses the
game's own loading screen, so destination streaming and region changes such as
weather and environment settle behind it rather than in front of the player. Mods
that follow the player's region (weather, for example) could otherwise crash the game
when a jump lands in another region. Dragon Gate travel uses it too.
This uses native travel rather than a raw `K2_TeleportTo` position jump or a fake
permanent lodestone. No named lodestone, unlock, cost item or world-save record is
created. Arrival requires both a nearby verified target position and the native
player's `IsTeleporting` state to finish; acceptance alone is not success.

Preparation has a 30-second bound; accepted native travel gets a further 60 seconds
to confirm arrival. The mutation mailbox stays occupied for the whole operation,
preventing duplicate requests. A world/generation or possession change invalidates
the job. Cancellation before departure leaves the player unmoved; after native
acceptance RuneSchema does not issue another teleport to undo an in-flight journey.
An unconfirmed arrival is reported as such, not retried automatically. Only the
owned temporary streaming helper is retired. Spawn and Build keep their existing
loaded-ground requirements.

Terrain discovery advances past one overhead obstruction per preparation slice.
Footprint checks retain completed samples, perform at most two new surface
queries per slice, and yield between queries after a cooperative 2 ms budget.
Preparation slices can resume after 20 ms; rejected candidates retain a 100 ms
backoff. A single native physics call cannot be interrupted by that budget.
The measured centre floor guides the remaining footprint rays, so each edge
does not repeat full-height terrain discovery. Streaming readiness changes
discard the partial footprint. Invalid collision contracts stop the operation
instead of retrying an unsupported call for the entire preparation timeout.

`[HELPY][MAP-TRAVEL]` phase, elapsed-time and final-result lines are written to
both UE4SS and RuneSchema logs without requiring advanced logging. Include them
when reporting a stalled journey. A native travel timeout remains unconfirmed;
RuneSchema does not clear the game's teleport state or pretend arrival succeeded.

The map displays a compact animated activity bar, current phase (Preparing,
Checking ground, Travelling) and elapsed seconds. It deliberately does not show a
percentage: native streaming exposes readiness, not a reliable completion fraction.
Cancel travel is available before departure; native travel must finish after it
has committed. Progress messages do not complete the action or release its slot.

Teleport selection skips the placement-only ground preview and building-catalog
lookup, including repeated clicks on lodestones. The travel job still performs
its own activated-cell and capsule-footprint checks before moving the player.
An already-running runtime request must finish before another mutation can start.

## Travel notices for mods

A mod whose systems follow the player's region (weather, ambience, spawners) can
hear about a Helpy map journey and pause or resync around it. Opt in by giving one
of these objects a Boolean variable `bRuneSchemaTravelListener` set to true:

- the GameState, or a component added to it;
- the travelling player's character, or one of its components;
- that player's controller, or one of its components.

Then add either or both of these Blueprint functions (or C++ `UFUNCTION`s), with
exactly these inputs and no return value:

| Function | Inputs | Called |
| --- | --- | --- |
| `RuneSchemaBeforeTravel` | `Player` (Actor), `Destination` (Vector), `LongJump` (Boolean) | On the game thread, after the landing is verified and immediately before the native teleport starts (the loading screen always shows). `LongJump` is true for a jump of 300 m or more, or Dragon Gate travel. |
| `RuneSchemaAfterTravel` | `Player` (Actor), `Destination` (Vector), `Arrived` (Boolean) | When the journey ends: `Arrived` is true on confirmed arrival, false if native travel was rejected or not confirmed. |

Every `RuneSchemaBeforeTravel` is followed by one `RuneSchemaAfterTravel`, except
when the world unloads or RuneSchema's tools reload mid-journey; a new world starts
fresh. `Player` can be None if the character is gone by then. At most 64 listeners
are notified, on the host (where travel runs). A function with any other inputs or
a return value is skipped with a `[HELPY][MAP-TRAVEL]` warning, and so is one that
fails while running; neither stops the journey. If a listener changes the player
during `RuneSchemaBeforeTravel` (removes, re-possesses or starts another teleport),
no teleport is issued and `RuneSchemaAfterTravel` reports `Arrived` false.

Each departure logs `[HELPY][MAP-TRAVEL] departing long_jump=... loading_screen=true
listeners=...`.

## Wide map and ground height

The map fills the available rectangular workspace while preserving native map
proportions. Scroll or use the zoom slider up to 32×; wheel zoom stays anchored
under the pointer. Drag to pan; Fit world shows the full map, letterboxing when
necessary. Clicking outside the artwork cannot select an out-of-bounds target.
Magnification uses the native artwork, not newly generated terrain imagery.

Pause the pointer to read X/Y and native ground Z. The selected teleport popup
also requests Z independently, without making it a prerequisite for travel.
Requests are debounced and coalesced into one read-only latest-point mailbox;
the game thread performs the same collision-ground query used for map placement.
These queries cannot reserve/release the mutation slot and yield to active travel
or queued actions. They do not load distant cells. No loaded ground hit means
ground unavailable, not Z=0 or an inferred height. Replies are correlated by
request and world generation; moving the pointer invalidates the displayed Z,
and stationary height samples expire after two seconds before refreshing.

## Compatibility and validation

The implementation uses live reflected parameter layouts and semantic enum names,
not executable offsets or storefront-specific byte patterns. Missing or changed
native functions stop this feature safely. The current native API has been checked against generated headers and the
current mapping. Use a disposable in-game test to check travel on your build
as well; automated tests cover the implementation rather than every live journey.

Before release, test Steam and Game Pass in a disposable world: loaded nearby point,
distant never-visited point, a short hop (both with the loading screen), a jump across a weather region, high/low terrain, roof/bridge, cliff/water rejection,
travel already in progress, world exit while preparing, then host-selected remote
player on a dedicated server. Confirm client loading-screen behavior and that no
streaming-helper actor persists after saving/reloading. Map bounds do not mean
every pixel is walkable: unavailable/unsafe destinations must still fail.

The temporary-source preparation pattern follows Epic's
[World Partition documentation](https://dev.epicgames.com/documentation/unreal-engine/world-partition-in-unreal-engine).
