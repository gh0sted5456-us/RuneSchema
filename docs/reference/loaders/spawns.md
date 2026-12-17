# Spawns loader

## AI spawn point compatibility

Keep `AIClass` in `AISpawnPoint` JSON. RuneSchema selects the spawn point Blueprint first, then writes the character path to its soft `AIClassPtr` field when available. Older point classes use `AIClass`. If neither is available, registration reports the incompatible point class. Existing placement IDs and nested variant records keep their original format.

## Step-by-step workflow

Start with the example closest to your idea. Replace its sample paths and IDs
with values from your game, then use the
[testing checklist](../../modders/testing-and-compatibility.md) to try it out before sharing.

1. Select an actual compatible AI/resource actor class, not an attack asset or arbitrary Blueprint.
2. Create `spawns/10-camp-actors.jsonc`; replace the mock-up class and coordinates.
3. Choose permanent placement, EventOnly template or a supported conditional temporary resource; apply one grounding offset form.
4. Restart and verify collision, authority, lifecycle and save rules. Confirm missing streamed ground waits rather than placing at a guessed height.

**Related guides:** [Events](events.md) consumes EventOnly templates; [quests](quests.md) supplies conditions; [NPCs](npc.md) handles interactable character definitions.


**Folder:** `RuneSchema/mods/<ModName>/spawns/`

AI, actors, resources, building props, and event-only templates.

[← Loader reference](../../LOADER-WALKTHROUGHS.md)

Spawns place AI, actors, resources, and supported building props.

```jsonc
[
  {
    "Id": "night_guard",
    "Type": "AISpawnPoint",
    "AIClass": "/Game/Gameplay/AI/BP_Guard.BP_Guard_C",
    "Location": [1000, 2000, "$+10"],
    "PowerLevel": 30,
    "TimeOfDay": "Night",
    "SpawnRadiusMeters": 100
  }
]
```

Use `GroundOffset:10` or `$+10` for ten centimeters above traced ground, not
both. `AdditionalDrops` supports an item, minimum, maximum, and chance. A
quest-completed condition can latch with `PersistAfterCondition`. `EventOnly`
templates are definitions for `/events` and do not place permanent actors.

Grounded placements wait for streamed blocking collision. NPCs, spawns,
event members and authoring previews share the same simple-collision query
with a complex-collision fallback. Streamed cell height bounds can widen the
search for installed NPCs and spawns. A missing surface never permits a guessed
placement height; installed entries retry within a bounded window and can
retry again when their cell streams in. Event waves resolve every member's
ground position before constructing any actors.

For participant-anchored contract encounters, a bare `$` first tries the remote
terrain query. If terrain is missing (not a binding error or obstruction), it
can retry at that spawn's XY using the participant's native capsule-foot height
as a bounded floor reference. A mesh floor still needs a real upward-facing hit;
the player height is never used as the spawn Z. Explicit heights are not replaced.
Pending encounter logs include the member and XY and distinguish missing floor
from an exhausted collision-clear footprint search.

For stacked surfaces, the floor query starts at the reference height plus a
45 cm stair allowance, not above the highest roof. Numeric spawn Z is the
reference; a bare `$` first finds landscape beneath overhead actors. An optional
`"GroundReferenceZ": -3500` selects an approximate floor for `$` placements on
stairs, bridge decks, upper floors or mesh-only terrain. This is a search hint,
not an exact spawn height: a real upward-facing blocking hit is still required.
Helpy preserves this hint when exporting grounded placements. Event `$` members
and live placement tools use their participant/player height. Terrain probing
is bounded to 16 overlapping actors; unsupported or ambiguous collision never
permits a guessed placement. Ground offsets and the standard 10 cm spawn
clearance are applied after the hit.

## Native BuildingPiece placement

Use `Type: "BuildingPiece"` for a normal saveable, player-deconstructible station
or building piece. `Building` is its registered BuildingPieceData asset, not an
actor class. Unlike transient `BuildingProp`, this type does not require a
save-exclusion hook and does not enter RuneSchema's transient ownership cleanup.

```jsonc
[
  {
    "Id": "null_silver_furnace",
    "Type": "BuildingPiece",
    "Building": "/Game/Gameplay/BaseBuilding/Data/BuildingPieces/Structures/Crafting/BUILDPIECE_ProcessingStation_Smelter.BUILDPIECE_ProcessingStation_Smelter",
    "Location": [16897, 171907, "$"],
    "Rotation": { "Pitch": 0, "Yaw": -4.6, "Roll": 0 },
    "DuplicateRadius": 100,
    "AllowDeconstruction": true
  }
]
```

Before tracing or creating, the authority checks for any existing building at
that site and leaves it unchanged. The radius defaults to 100 cm and cannot be
zero. Grounded entries compare the XY column so a saved station's roof does not
cause a second station above it; intentional stacked placements should use
explicit heights and `GroundToSurface:false`. Native placement does not move an
existing building or bypass collision. It is attempted once per loaded placement,
not continuously respawned after demolition. A later cell/session can place it
again while its JSON remains enabled; delete/disable that definition and demolish
the piece to remove it permanently. Removing the JSON alone does not delete a
saved vanilla piece. Missing mod-owned building identities still use normal
world pruning; this is not owner-based deletion of vanilla pieces.

`QuestCompleted` may gate initial placement. Temporary quest/event conditions,
day/night switching, native respawn, `PersistAfterCondition:false`, and demolition
protection are rejected for this permanent type. Existing `BuildingProp`
definitions are not silently converted.

## Managed BuildingProp ownership

RuneSchema-managed BuildingProps are transient and excluded from SPUD storage.
Their exact mod/placement identity, canonical GUID, actor class and native
building binding are retained in runtime-local `ownership/building-props.json`.
Removed definitions remain in this ownership history so an exact legacy actor
can be retired after the complete, healthy native registration is available.

Cleanup requires all ownership proofs and world authority; a class, proximity,
numeric building index or persistence ID alone never authorizes destruction.
Unverified actors and player-built custom stations are preserved. A replacement
is not created until retirement of the proven old actor has been confirmed.
Verify a live save/reload before relying on legacy SPUD cleanup for a released
mod; this does not change unrelated permanent resource placements.

## Temporary ore and tree nodes

Use an ordinary `Actor` resource entry with **one** lifecycle condition:
`QuestActive` or `EventActive`. These fields name a RuneSchema quest or event
ID in the same mod; use `OtherMod:Id` for a cross-mod reference. The resource
class must be a cooked subclass of the game's ore-node or fellable-tree base,
including a mod-owned subclass, with `SpudGuid` and
`bSkipSpudStore` fields. It is spawned only by the world authority, excluded
from the world save, and removed when the condition stops being active.

```jsonc
[
  {
    "Id": "trial_iron",
    "Type": "Actor",
    "Class": "/Game/Gameplay/World/Mining/Ores/BP_OreNode_Iron.BP_OreNode_Iron_C",
    "Location": [1000, 2000, "$+10"],
    "QuestActive": "iron_trial"
  }
]
```

For an event, replace `QuestActive` with `EventActive` and name the event ID.
RuneSchema does not recreate a harvested node during that same event or quest;
any respawn behavior authored inside the cooked resource Blueprint remains its
own responsibility. A later event run can create a fresh node. Temporary resource
entries cannot also use `QuestCompleted`, `TimeOfDay`, or `UseNativeRespawn`.
They are not persistent world placements; do not use them for a resource you
want to remain after the event or quest.

## Simple rules

- `/spawns` places supported AI, actors, resources, and building props.
- Use either `GroundOffset` or a ground-relative Z value such as `$+10`, not both.
- `EventOnly:true` creates an event template rather than a permanent placement.

## FAQ

### FAQ-SPAWNS-001 — Does EventOnly place an actor in the world immediately? {#faq-spawns-001}

No. It defines a spawn template for `/events`; it does not create a permanent
world placement by itself.

### FAQ-SPAWNS-002 — Can I use GroundOffset and $+10 together? {#faq-spawns-002}

No. Pick one ground-offset form for the placement.

### FAQ-SPAWNS-003 — Can a spawn add extra item drops? {#faq-spawns-003}

Yes. `AdditionalDrops` supports an item plus minimum, maximum, and chance.


---

[← All loaders](../../LOADER-WALKTHROUGHS.md) · [Authoring guide](../../AUTHORING-GUIDE.md)
