# RuneSchema Presentation Transport

RuneSchema can carry small, authoritative presentation events from a server to every client without loading a mod's audio or visual assets on a dedicated server. RuneSchema transports semantic metadata only. The mod remains responsible for choosing cues and playing them locally.

## Registry declaration

Place a consumer on an `AudioPresentation` or other supported registry entry:

```json
{
  "Id": "audio_transport",
  "Kind": "AudioPresentation",
  "Consumer": {
    "Connection": "audio",
    "Class": "/YourMod/Networking/BPC_YourAudioConsumer.BPC_YourAudioConsumer_C",
    "Function": "OnRuneSchemaPresentation",
    "AllowedKeys": ["cue.one", "cue.two"]
  }
}
```

The registry owner becomes `PluginId`. A consumer class must be a cooked Actor Component Blueprint. One owner and connection may be declared by several entries only when they use the same class and function; RuneSchema merges their allowed keys. A route may contain at most 256 keys, and one merged manifest may contain at most 128 routes.

## Client consumer

Create this public Blueprint event or function on the declared component:

```text
OnRuneSchemaPresentation(
    PluginId: String,
    Connection: String,
    EntityId: String,
    Payload: String,
    Revision: Int64
)
```

RuneSchema creates one non-replicated consumer component on the client's GameState. Dedicated servers return before resolving or loading this class.

## Authority publisher

On the authoritative GameState, find `/RuneSchema/Networking/Extensions/BPC_RuneSchemaPluginPresentation.BPC_RuneSchemaPluginPresentation_C` and call:

```text
MulticastRuneSchemaPluginPresentation(
    PluginId: String,
    Connection: String,
    EntityId: String,
    Payload: String,
    Revision: Int64
)
```

`PluginId` must match the registry owner. `Connection` must match the consumer declaration. `EntityId` is an opaque, stable identifier chosen by the mod. `Revision` must increase for each plugin, connection, and entity tuple.

The payload must be a JSON object no larger than 4 KiB and contain an allow-listed string `key`. Asset paths such as `/Game/...` and `/Script/...` are rejected. Send semantic values such as cue keys, position, pitch, volume, and a server timestamp.

```json
{"key":"cue.one","state":"oneshot","position":[0,0,0]}
```

For a durable loop, publish `{"key":"cue.two","state":"start","loop":true}`. Publish the same key with `"state":"stop"` to remove it. RuneSchema retains the original payload unchanged, includes active loops in world-state replay, deduplicates stale revisions, and records client acknowledgements. Include the authoritative start time in the payload when the consumer needs playback offset after resync.

RuneSchema does not resolve `EntityId` to an Actor. Use an authoritative position in the payload for spatial one-shots. A mod that needs attachment or tracking should map its own stable replicated performer identifier on the client; UObject paths must not be sent.

## General mod-data relay (experimental)

The separate `mod.data` channel uses the existing cooked player bridge's
native server request and owner-targeted client notification RPCs. Presentation
cues above keep their existing restrictions. Matching updated core and Lua
helper are required; live Steam/Game Pass/dedicated-server round trips have
not yet been verified. This is not compatibility with an unmodded endpoint.

An enabled mod registers a channel in its normal `registry/*.jsonc` declaration
(the folder/accepted cooked registry determines the owner; a payload cannot):

```json
{
  "SchemaVersion": 1,
  "Entries": [{
    "Id": "appearance_data",
    "Kind": "DataRelay",
    "Relay": {
      "Channel": "appearance",
      "Version": 1,
      "MaxBytes": 65536,
      "ClientPublish": true,
      "Broadcast": true,
      "Snapshot": true
    }
  }]
}
```

For owner `RSHC`, the full channel is `RSHC:appearance` (case-sensitive).
Version defaults to 1, maximum bytes to 65,536; the three policy flags default
to false. Snapshot requires Broadcast. ClientPublish explicitly permits a
remote player to publish their **own** opaque session state. Broadcast opts
into sharing it with every subscriber on that server: **do not put private
profile tags, credentials or permission grants in these channels**. Private
ACL-based targeting is not implemented. This is separate from native
item/building registration and never renumbers their network indexes.

### Lua client API

Nested RuneSchema Lua packages inherit `RuneSchemaRelay`. A standalone UE4SS
mod can optionally load the same helper with `pcall(dofile,
"Mods/RuneSchema/scripts/mod-data-relay.lua")`; absence must leave its existing
standalone behavior intact. Open only channels declared on the server and
supported by your local mod:

```lua
local relay = RuneSchemaRelay
relay.Open("RSHC:appearance", 1, function(sender, data, sequence)
    -- sender is an opaque server-assigned session peer, not a Steam ID.
    -- Validate/decode data using your mod's schema; never execute it.
end)
relay.Send("RSHC:appearance", serialized_look)
-- Explicit replay of latest snapshots if local state was lost:
relay.Resync("RSHC:appearance")
-- relay.Status[channel] is a transport receipt, not gameplay success.
-- relay.LastError records helper/remote rejection details.
```

The helper waits for a locally controlled player's bridge, subscribes,
paces outgoing RPCs at four per second, assembles incoming chunks and verifies
CRC32 before the callback. Shared Lua states reuse one helper/scheduler.
Separate Lua states share the server's aggregate eight-RPC/second peer limit;
rate rejection does not automatically retry or certify delivery. A failed
transfer can be sent again with a new sequence; `Resync` asks for retained
accepted snapshots. Receipts confirm packet acceptance, not that another mod
applied the completed data. Callbacks run on the game thread.

### Native transport and limits

The public envelope is `Channel="mod.data"`, `EntityId=<owner:channel>` and
`ActionKey="subscribe"|"resync"|"chunk"` on
`ServerRequestRuneSchemaAction(Channel, EntityId, ActionKey, Payload, Revision)`.
Subscribe/resync payloads contain `{"version":1}`. The helper implements the
version-1 chunk format; native consumers can observe the matching
`ClientRuneSchemaNotification`. Payload paths are opaque data, not permission
to load assets, invoke reflection, create definitions, or edit inventory.
The sender comes from the owning native component's serial-validated identity;
any claimed sender in an upload is ignored. CRC32 detects corruption, not
malicious peers; native RPC ownership and server policy provide authority.

Limits: 256 channels, 64 session peers; 1 KiB raw chunks in at most 4 KiB
JSON envelopes. Completed messages default to 64 KiB; a declaration can opt
into up to 1 MiB with `"MaxBytes": 1048576`. Assembly deadlines remain 30
seconds for ordinary messages and scale to 286 seconds at 1 MiB to accommodate
the paced transport. There are at most four incomplete transfers per sender,
8 MiB aggregate incoming reservations, 8 MiB latest-snapshot storage and a
16 MiB conservative outbound delivery budget. The Lua helper retains 4 MiB
incoming and outgoing budgets and verifies receive checksums incrementally.
The server drains at most four chunks each 250 ms, rejects stale completed
sequences and enforces per-peer rate/byte limits. Oversized or full-capacity
operations fail explicitly, not with unbounded buffering. Server-side native
services can receive complete accepted data through `ModDataReceived`; a
public dedicated-server Lua publisher API is not part of this first version.
World reset clears transfers/snapshots/subscriptions. Native component teardown
removes that peer's retained data and queued deliveries; resubscription replays
current accepted snapshots to a late joiner.

## Packaging

RuneSchema does not select individual PAKs by client/server role. Ship one download with clearly separated `Client` and `Server` installation folders:

- Shared gameplay content and the registry declaration go to both client and server.
- Audio, visuals, and the consumer component go only to the client package.
- The dedicated-server package must have no hard imports of client presentation assets.

The RuneSchema release package supplies the cooked presentation bridge. Custom consumers must be cooked with Unreal Engine 5.6.1. The RuneSchema build verifies the adapter source contract and confirms that the presentation bridge asset exists in the shipped networking PAK.

# Lua scheduling and relay teardown

The optional mod-data relay now uses `LoopInGameThreadWithDelay` directly. It
creates no timer when its file loads. The first successful `Open` creates one
250 ms game-thread timer, shared by that Lua state's open channels. It no longer
chains async `ExecuteWithDelay` into `ExecuteInGameThread`.

Call `RuneSchemaRelay.Close(channel)` when the consumer is disabled or torn down.
It removes that channel's callback and local queued/reassembly/replay state.
Closing the last channel cancels the timer. Reopening starts a new generation;
an old queued callback cannot restart a second loop. Close is local teardown,
not a new server-unsubscribe protocol. Multiple open channels retain their
existing subscription and rate budgets.

Mapping generation remains opt-in through the native nonce handoff. A valid
request schedules one `ExecuteInGameThreadWithDelay(15000, ...)`; absent or
malformed requests schedule nothing. Missing APIs and scheduling failures write
the existing unavailable result. There is no unsafe async fallback or idle
250 ms mapping loop. The timer uses UE4SS's elapsed delay, not Lua CPU time.

The opt-in Mod Menu 2 adapter also rearms directly on the game thread: 100 ms
while a page is open and one second while hidden. Missing or failed scheduling
stops its bridge and releases its shared menu state. The separate Mod Menu
guard remains in place; this adapter never hooks the original game menu.

The pinned UE4SS commit provides these APIs. Its maintainers recommend the
[game-thread delayed actions](https://docs.ue4ss.com/dev/lua-api/global-functions/delayedactions.html)
and identify the old async functions as unsafe in
[#1456](https://github.com/UE4SS-RE/RE-UE4SS/issues/1456).
The separate upstream restart/concurrency report
[#1445](https://github.com/UE4SS-RE/RE-UE4SS/issues/1445) remains outside this mod's
fix. Passing scheduler fixtures does not establish that arbitrary Lua hot
restarts or third-party async callbacks are safe.

# Network bridge capacity

The [presentation transport guide](PRESENTATION-TRANSPORT.md) describes the
bridge API. This candidate uses the same cooked RPC signatures and chunk format.

## Standalone UE4SS consumers

An enabled native UE4SS mod can declare a route in
`ue4ss/Mods/YourMod/registry/network.jsonc`. The mod folder supplies
the namespace. Declare `DataRelay` or `CharacterAppearance`.
The older `registry/appearance.jsonc` filename still works for
appearance routes. Keep the mod's data schema, UI, and saves in the mod.

The [relay protocol](PRESENTATION-TRANSPORT.md#general-mod-data-relay-experimental)
covers the Lua helper and native RPC envelope. Require an accepted authority
receipt for the route before reporting it ready. For enabled Lua-only mods,
use the [sister content registration](modders/UE4SS-SISTER-CONTENT.md) and place the
declaration under its `runeschema/registry/` directory.
## Inline messages

Generic bridge actions, presentation cues and appearance routes can carry up
to 16 KiB of UTF-8 JSON per message. Existing appearance declarations still
default to 4 KiB. Set `Appearance.MaxBytes` to `16384` to opt in. World-state
snapshots keep their existing 16 KiB aggregate limit. For larger opaque data,
declare a bulk relay channel.

## Bulk relay

Set `Relay.MaxBytes` to up to `4194304` (4 MiB). The default remains 64 KiB.
The server supports 512 mod channels and 128 peers. Each 1 KiB raw chunk fits
in a JSON envelope of at most 4 KiB.

Updated subscribers advertise their receive capacity with `maxBytes` in the
version-1 subscription. The authority returns `relay-capacity-v2:<bytes>` with
the registered channel's upload limit. Subscribers that omit `maxBytes`
retain the 1 MiB receive limit. Older authorities still accept legacy-sized
transfers and return their original receipt.

The server stores one copy of a queued message and sends its chunks in order
to each subscriber. It rotates across recipients, sending up to 16 chunks
every 250 ms and up to four per recipient in that interval. The Lua helper
sends up to three chunks every 250 ms after a capacity-aware receipt. Large
payloads take time to deliver, especially with many recipients.

Server budgets are 32 MiB each for incoming assemblies and retained snapshots,
and 64 MiB of unique queued message data across at most 8,192 deliveries. The
Lua helper reserves up to 16 MiB each for incoming and outgoing messages.
The server continues to enforce channel ownership, publish permissions,
ordering, checksums and per-peer rate limits.

Receivers update the checksum as each chunk arrives. The bridge retains packet
receipts and rejection diagnostics while omitting verbose trace rows for
successful bulk chunks.
