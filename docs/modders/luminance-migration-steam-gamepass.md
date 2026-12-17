# Pre-Luminance to Luminance: Steam, Game Pass and server migration

## Start with your mod's lane

RuneSchema has several independent lane choices. Record all of them in a test
report; “works on experimental” is not a platform or content compatibility test.

| Dimension | Lanes / roles | Migration consequence |
| --- | --- | --- |
| Native runtime | `steam-native`, `gamepass-native`, unknown `shared-safe` | Steam/Epic and Windows dedicated Win64 select the Steam native lane; Game Pass WinGDK selects its own lane. Each executable still needs separate native validation. Unknown builds keep only shared safe operations. |
| Process role | Client, listen-server authority, Windows dedicated server | Authority and presentation are separate. A dedicated process has no local HUD/player to depend on. Win64 detection alone does not verify a server function's bytes. |
| Content | Loose JSON/JSONC and `Source: Schema`; cooked native assets; explicit `NativeRegistries` declarations | Reflection compatibility can help JSON. Cooked exports, Blueprint bytecode and import IDs still need migration. |
| Content family | Items/equipment, recipes, skills/perks, abilities, regions, raw tables and supported native registries | Use the existing family adapter and its startup boundary. Registration is not proof that downstream gameplay/UI/save consumers work. |
| Release channel | `main`, `experimental`, candidate/pre-release | Branch/package provenance is separate from all runtime/content lanes. This guide belongs to experimental. |
| Host environment | Windows; Windows binaries under Wine/Proton | Proton is not a new Unreal native ABI. Its proxy override and headless setup still need testing. |

For cooked declarations, follow [cooked registration](../COOKED-PAK-REGISTRY-MANIFEST.md)
and [native data families](../COOKED-NATIVE-DATA-FAMILIES.md). Skills/SkillPerks are
not an unrestricted native enum append lane. Do not force a rejected family into
another registry to make its log disappear.

| Mod surface | Author action | Parity check |
| --- | --- | --- |
| JSON-only item/equipment | Update old fields/stock table references; inspect diagnostics | Resolve live reflected types on Steam and WinGDK; equip/use/save/reload |
| Cooked data assets | Recook against the current schema, or perform a format-aware migration | Check inherited property masks, imports and native registry identity on each target |
| Blueprint or Lua behavior | Rebind renamed classes/functions and inspect current parameters | Execute the actual action; check game-thread/authority requirements |
| Native C++ / hooks | Rebuild against the pinned UE4SS headers/exports; validate each executable | Unique function match, ABI/return contract and correct process role |
| Widgets/maps | Audit game-specific parents/bindings and capture projection | Test current game regions, orientation, world transitions and headless exclusion |
| Server content | Keep authoritative data/IDs aligned with clients; gate presentation | Real client/server join, replication, reconnect and save/restart |

## Identify the installed game, not just its storefront

The compared Steam Luminance executable reports **UE 5.6.1, CL 267676**
(`++dominion+staging-CL-267676`). The current Game Pass capture is package
**101.1.0.0** and contains the corresponding sampled Luminance schema changes.
Game Pass is not classified as pre-Luminance merely because an older handoff
used a different executable size.

| Capture | PE timestamp | PE SizeOfImage | Limit |
| --- | --- | --- | --- |
| Steam current Win64 | `0x7DD5DB8A` | `0x0DFDF000` | Identifies the sampled executable, not future patches |
| Game Pass current WinGDK | `0x219EE837` | `0x0DD6D000` | Read-only loaded-image metadata; protected on-disk version resources were unavailable |

The nine sampled core item/ability schemas matched between the current Steam and
Game Pass captures in parent, own-property count, field index, name and type.
This is structural evidence for those types, not a comparison of every class,
all Blueprint assets, native offsets, or a dedicated-server executable.
Different `.usmap` hashes alone do not prove an incompatible ABI: captures can
contain different sets of loaded classes. Keep the game build identity alongside
each mapping and never migrate with a stale mapping simply because parsing succeeds.

## Serialized item layouts changed

Counts below are **own serialized properties**, excluding inherited properties.
They are not C++ byte sizes, memory offsets or a complete flattened index table.

| Type | Pre-Luminance | Luminance | Parent / important change |
| --- | ---: | ---: | --- |
| `DominionDataAsset` | 4 | 4 | `DataAsset` |
| `ItemData` | 36 | 38 | Two inserted fields |
| `EquipmentData` | 15 | 16 | `ItemData`; new `SupportedVariants` |
| `ConsumableItemData` | 12 | 13 | `ItemData`; buffered-use flag |
| `WearableEquipmentData` | 9 | 9 | `EquipmentData`; inherited layout still changes |
| `AmmoData` | 1 | 1 | `EquipmentData`; inherited layout still changes |
| `HeldEquipmentData` | 55 | 57 | `EquipmentData`; instrument fields and curve handles |
| `ItemDropData` | 8 | 9 | New variant reference |
| Old spell / new ability base | 5 | 7 | `DominionSpellData` replaced by `ModularAbilityData` |
| `UtilitySpellData` | 37 | 38 | Parent and own fields change |

Specific changes, with zero-based **own** indices:

- `ItemData`: after `StaticMesh` at 8, insert `DropTransformOffset` at 9,
  a **`TransformNoScale` struct**, and `DropCollisionBox` at 10, a `Box` struct.
  Do not serialize an ordinary `Transform` in place of `TransformNoScale`.
- `EquipmentData`: append `SupportedVariants` at 15, an array of object references.
- `ConsumableItemData`: append Boolean `bSupportsBufferedItemUse` at 12.
- `HeldEquipmentData`: insert Boolean `bIsAMusicalInstrument` at 25 and
  byte enum `MusicalInstrumentType` of type **`EMusicalInstrument`** at 26.
  Do not substitute an enum named `EMusicalInstrumentType`.
- `ItemDropData`: insert soft-object reference `VariantData` at 1.

Because both `ItemData` and `EquipmentData` grow, old wearable/ammo own fields
move by **+3 in a flattened inherited property sequence**. Old held-equipment
own fields 0–24 also move by +3; those after its two insertions move by **+5**.
Do not apply a blanket +2 or +4 adjustment. Regenerate the unversioned property
mask and zero mask from the full current inheritance chain.

The sampled wearable mesh pointers moved from male/female `0x290` / `0x298`
to `0x318` / `0x320`. These are build-specific observations, not reusable offsets
or evidence that every item class grew by the same byte count. Prefer reflection.

## Two stock equipment DataTables became CurveTables

Both platforms retire these stock assets under
`/Game/Gameplay/Character/Player/Equipment/`:

| Removed | Replacement |
| --- | --- |
| `DT_PlayerWeaponPowerLevels` | `CT_PlayerWeaponPowerLevels` |
| `DT_PlayerDamageNegation` | `CT_PlayerDamageNegation` |

Update the package path **and** object name when a reference contains both
(for example, `.DT_PlayerWeaponPowerLevels` also becomes `.CT_PlayerWeaponPowerLevels`).
The reflected held-equipment members change too:

| Old member / own index | Current member / own index | Struct |
| --- | --- | --- |
| `BaseHeldEquipmentPowerLevelRowHandle` / 25 | `BaseHeldEquipmentPowerLevelCurveTableHandle` / 27 | `DataTableRowHandle` → `CurveTableRowHandle` |
| `BaseHeldEquipmentDamageNegationRowHandle` / 26 | `BaseHeldEquipmentDamageNegationCurveTableHandle` / 28 | `DataTableRowHandle` → `CurveTableRowHandle` |

The nested reference key changes from `DataTable` to `CurveTable`. Preserve a
valid current row name; do not invent one when lookup fails. Illustrative only:
`ROW_FROM_CURRENT_CURVE` below is a placeholder, not a deployable row.

```json
{
  "BaseHeldEquipmentPowerLevelCurveTableHandle": {
    "CurveTable": "/Game/Gameplay/Character/Player/Equipment/CT_PlayerWeaponPowerLevels.CT_PlayerWeaponPowerLevels",
    "RowName": "ROW_FROM_CURRENT_CURVE"
  }
}
```

RuneSchema's shared reflected setter supports the two old held-equipment member
aliases and the two retired stock table paths when live reflection identifies a
`CurveTableRowHandle`. It preserves custom table paths and rejects a handle that
supplies both `DataTable` and `CurveTable`. This does **not** migrate every
DataTable in the game: XP handles, for example, remain DataTable handles.

### Cooked packages need their own repair

A JSON alias cannot rewrite a cooked export, Zen package import ID, or Blueprint
reference. Audit both export values **and** import metadata. In the affected
AstralGate/Raider packages, already-current exported handles could coexist with
stale retired table imports that still triggered load attempts.

Recook from updated source where possible. If performing a surgical repair,
use tools that understand the container and version, preserve export semantics,
and validate all remaining imports. An `UnknownPackage` entry is not automatically
harmless; demonstrate that it is unused. Keep `.pak`, `.utoc` and `.ucas` from
the same verified candidate, even when only two files needed modification.

## Spells became modular abilities

The native base changes from `/Script/Dominion.DominionSpellData` to
`/Script/Dominion.ModularAbilityData`, and the registry subsystem changes from
`CombatSpellDataSubsystem` to `ModularAbilityDataSubsystem`.
This is a layout/behavior migration, not a global text replacement of “Spell”.

| Old base property | Current base property | Author action |
| --- | --- | --- |
| — | `AbilityTag` at own index 0 | Author the required gameplay tag |
| `SpecialRequirementsStrategy` | `ActivationRequirementsStrategy` at 1 | Recheck strategy type/behavior |
| `bBlockInventoryDuringCast` | `bBlockInventoryDuringExecution` at 2 | Recheck execution timing |
| `Modules` (`DominionSpellModulesContainer`) | `Modules` (`AbilityModulesContainer`) at 3 | Rebuild nested struct/module references |
| `bContinuouslyCast` | No assumed one-to-one replacement | Do not blindly copy it into `bKeepPlayerActionActiveAfterActivation` at 4 |
| `bAllowCastingWhileFalling` | `bAllowActivationWhileFalling` at 5 | Recheck activation conditions |
| — | `bAllowActivationWhileInteracting` at 6 | Choose the intended interaction behavior |

`UtilitySpellData` now inherits `ModularAbilityData`. Its own index 8 changes
from `SpellcastingAnimationEquipmentRequirements` / `ESpellcastingAnimationEquipmentRequirements`
to `PlacementAnimationEquipmentRequirements` / `EAbilityAnimationEquipmentRequirements`.
It inserts `RequiredPerkForInstantCastOverride` (object reference) at own index 11.
**`bRepeats` already existed before Luminance**; use its actual utility-repeat
behavior rather than treating the new base action-lifetime flag as repeat casting.

| Old native type / member | Current type / member |
| --- | --- |
| `DominionSpellModule` | `AbilityModule` |
| `DominionSpellModule_Static` | `AbilityModule_Static` |
| `SpellModuleTriggers` | `AbilityModuleTriggers` |
| `SpellModuleReference` | `AbilityModuleReference` |
| `DominionSpellModulesContainer` | `AbilityModulesContainer` |
| `DominionSpellModuleWrapper` | `AbilityModuleWrapper` |
| `SpellModule_Cast` | `AbilityModule_Activate` |
| `CastXpEvent` | `ActivationXpEvent` (still `DataTableRowHandle`) |
| `SpellMakesNoise` / `SpellCastLoudness` | `bActivationMakesNoise` / `ActivationLoudness` |
| `SpellModule_GameplayEffect` | `AbilityModule_GameplayEffect` |
| `GameplayEffectSpellTarget` / `EGameplayEffectSpellTarget` | `GameplayEffectAbilityTarget` / `EGameplayEffectAbilityTarget` |
| `bIgnoreSpellOwner` | `bIgnoreAbilityOwner` |
| `SpellModule_SpawnActor` | `AbilityModule_SpawnActor` |
| `bUseSpellTargetTransform` | `bUseAbilityTargetTransform` |
| `SpellModule_SpawnVFX` | `AbilityModule_SpawnVFX` |
| `SpellVFXActorClass` | `ModularAbilityVFXActorClass` |

RuneSchema's utility builder resolves supported current ability classes with
legacy fallbacks. That does not repair arbitrary cooked module exports or every
custom Blueprint subclass. Validate nested triggers, references and wrapper types,
then activate the ability on both clients and the authority.
See [utility spells](utility-spells.md).

## Other API and asset corrections

- `PlayerMagicComponent` becomes `PlayerModularAbilityComponent`.
  `Multicast_SendPayloadForSpellCasting` becomes `Multicast_SendPayloadForAbility`.
  Inspect the current UFunction's parameters; a renamed function is not proof of
  an identical call frame.
- XP event `SpellDamageXpEvent` becomes `AbilityDamageXpEvent`. Supported
  RuneSchema rule aliases do not update unrelated cooked/Lua call sites.
- `Item:SetDurability` is removed. `Item:ModifyDurability` takes a **delta**.
  To restore durability, compute maximum minus current; passing the maximum
  as a delta can produce the wrong result.
- `SkillOrderData` is removed from the old ordering route. Current registration
  uses `SkillsUIAPI.SkillsData`. `SkillsUIAPI` itself is not a new Luminance class.
- The current maple actor path is
  `/Game/Gameplay/World/Trees/Maple/BP_FellableTree_Maple.BP_FellableTree_Maple_C`.
  Audit old `/DowdunReach/` references individually; do not rewrite every DLC path.
- Current captures contain prayer/god data families. Their presence is not proof
  that a generic registry route implements every gameplay, UI or save consumer.

Corrections to broad claims in earlier notes: sampled `UserWidget`, `Widget`
and `WidgetBlueprintGeneratedClass` own field order/counts were unchanged.
Do not shift every UMG ordinal. `TeleportationSubsystem` and
`Item.NumMasterworkUpgradesApplied` existed in both sampled schemas; neither is
established here as a new rename/addition. Game-specific widget parents, bindings,
imports and bytecode still need an individual audit.

## Native hooks and falling-through-ground prevention

- Steam and WinGDK use separate build-scoped wearable evaluator and player-state
  load patterns. A function must match uniquely and satisfy its unwind/ABI/return
  checks before installation. Never copy a Steam address or pattern into WinGDK.
- The sampled Luminance player-state loader returns an enum in `AL`; rejection
  is value **2**. Pending states must not be turned blindly into success.
- `[WEARABLE-BRIDGE][INACTIVE]` means the native wearable hide-cache bridge did
  not bind. Item registration can still work. Test equip/unequip, mesh hiding,
  variants and reload separately from successful registry summaries.
- Possession can happen while the mainland is still streaming. RuneSchema
  never sets the world's loaded flag, announces cell or teleport completion,
  teleports the player, or changes damage protection to repair a stalled load.
- Normally, both the player and their surrounding world must report ready.
  With no native freeze, RuneSchema checks for walkable support within 40 cm
  of the feet using three Pawn-profile capsule sweeps at least 200 ms apart.
- A black screen, missing input mode or freeze may persist after collision
  loads. After 15 seconds, if at least one readiness signal is present, a
  temporary, non-replicated streaming source can check the player's current
  location. Both cell activation and stable support must hold for two seconds.
  Recovery may release only the current pawn's World Partition movement lock.
  Other freezes remain in force. Active teleports and detected deaths block
  recovery. The source never moves the player.
- A missing floor, penetration, a changed position or a sampling gap over one
  second resets confirmation. At 45 seconds the check ends without forcing
  movement. Persistent movement or input stalls can trigger a fresh check.
  Look for `[PLAYER-CONTROL][STALLED-ENTRY]` and `[PLAYER-CONTROL][DEFERRED]`
  in `RuneSchema.log` when testing a slow load.
- Remote movement requests require the server to independently confirm pawn
  ownership, authority, streaming readiness and ground support.
- A dedicated server must run authoritative recovery without relying on a client
  HUD/capture. Test first spawn, reconnect, teleport, streamed-region transitions
  and save reload with the relevant authority and clients. Current client schema
  parity does not constitute a server-native hook verification.

## Helpy maps, coordinates and extension boundaries

Live `MapRegion` snapshots drive the region selector, labels, outlines and bounds,
including regions beyond the old mainland extent. Registered mod region keys
must remain distinct from native region labels. Native texture captures take
priority over imported art; texture caches include build identity so an older
map is not silently accepted for a new executable. Layers are captured in
sequence and drawn using their capture projection/orientation.

Validate the actual region names/art in a current world, travel between regions,
and restart to exercise the cache. A cached image or a passing map fixture is
not live confirmation. A grey native minimap can still be a capture/material
problem even when an extracted asset decodes.

Expose raw Unreal world **X, Y, Z in centimetres**, with an explicit space and
units if displaying or exchanging coordinates. Derive map north from the map's
capture axes; do not assume world X points north. Existing mod area/marker APIs
are documented in [map registry](../MAP-REGISTRY.md). A new minimap coordinate
readout or arbitrary under-minimap text provider (such as Astral Gates' changing
rune address) is **not delivered by the compatibility/map changes described here**.
Do not document that proposed extension as a shipped API.

## UE4SS 4.0 host and dedicated-server loader

Upstream [UE4SS `v4.0`](https://github.com/UE4SS-RE/RE-UE4SS/tree/v4.0)
was checked against GitHub on 8 December 2026. Its tip and RuneSchema's pinned
source both resolve to `30afe5fff94a94c2313e220b2002059a080da9a0`.
Upstream `main` is a different development line; “latest main” is not the same
as this requested 4.0 baseline.

The standard client proxy is **`dwmapi.dll`** next to the shipping executable.
It loads **`ue4ss/UE4SS.dll`**; RuneSchema's native mod is
**`ue4ss/Mods/RuneSchema/dlls/main.dll`**. Verify the server's actual imported DLL
before choosing its proxy: the current inspected dedicated-server executable
(CL 267676) imports **`VERSION.dll`**, and its modded profile already used
**`version.dll`**. That profile needs an upstream-generated **version proxy** and
the matching **UE4SS host**, rather than an additional `dwmapi.dll`.
Do not install two UE4SS loaders into one executable directory.

There is no implied `server.dll` rename or separate upstream `Server` CMake
target: the upstream shipping configuration is `Game__Shipping__Win64`.
Use upstream's `UE4SS_PROXY_PATH` or its proxy generator with the real Windows
DLL's export contract. Renaming a DLL does not supply the required exports.

Rebuild the upstream proxy and host together, retain upstream/third-party
notices, audit every paired RuneSchema/plugin UE4SS import against the resulting
host exports, and keep the headless settings separate from client graphics.
Preserve the server's existing configuration and mods list; do not overwrite it
with a generic client bundle. For Proton, follow
[platform setup](../COMPATIBILITY.md) and its native `dwmapi` override.
A successful build/export audit still requires a real dedicated-server boot,
mod load, join and save/restart before declaring server runtime parity.

The 8 December rebuild completed all 454 steps for the unmodified pinned host
and standard proxy. All 143 declared proxy export entries matched their names/ordinals;
the core and four other built modules importing UE4SS passed the host export audit.
This is build/ABI verification; dedicated runtime acceptance remains pending.

The dedicated deployment additionally verified all 17 `version.dll` exports,
including Windows forwarders, and tested native version-size/read/query forwarding
with UE4SS injection disabled in the isolated test process. All ten installed
UE4SS-dependent server mods passed the new host's export audit. The host/proxy
pair and notices were published to the private share's optional dedicated unit
and installed into the existing modded server profile with SHA-256 readback.
Server settings, signatures, mods and saves were retained; no client payload
was changed. The server was not started as part of this rollout, so boot/join
and save/restart acceptance remain pending.

### One common loader candidate

The sampled executable import tables have this overlap:

| Direct proxy imports | Steam | Game Pass | Dedicated server |
| --- | --- | --- | --- |
| `dwmapi.dll` | Yes | Yes | No |
| `version.dll` | Yes | No | Yes |
| `winmm.dll` | Yes | Yes | Yes |

The **`winmm.dll` proxy plus normal `ue4ss/UE4SS.dll` host trial was withdrawn**
after the user reported that it did not work. The previous loader/host pairs were
restored from verified rollback copies: `dwmapi.dll` on Steam and Game Pass,
`version.dll` on the modded dedicated server. The failed preview was removed
from the private deployment manifest and its payload archived off the share.
Settings, signatures, mods and saves were preserved.

All 181 WinMM export entries, name/ordinal resolution and isolated timer
forwarding had passed, and the captured executable imports were covered.
Those checks did not establish working UE4SS startup in Dragonwilds. Do not use
this trial as a supported replacement or infer compatibility from the imported
DLL name alone. The failure's runtime cause has not been established.
Game Pass import evidence came from the prior read-only loaded-image capture.

The pinned upstream generator's direct DLL reader adds 1 to named-export indices;
the inspected Windows `winmm.dll` has ordinal base 2. Generate from an accurately
verified `.exports` manifest through upstream's supported input route to preserve
that base and the ordinal-only export. The UE4SS host remains unmodified. Verify
against each supported Windows build before distributing an export snapshot.

Any future common-loader attempt must first verify startup and
UE4SS initialization on Steam, packaged WinGDK and the dedicated server, plus the
relevant hook, multiplayer and save/restart paths. An imported DLL name alone
does not prove Windows/package loader policy or Wine/Proton behavior.

## Enable Game Pass native Dragonwilds logs

UE4SS console output and `RuneSchema.log` are not the game's native log.
From Helpy's Game Pass log panel, use **Launch Game Pass with game log**, save
its logging shortcut, or copy its PowerShell launch command after closing the
game normally. These launch paths supply:

```text
-log -FORCELOGFLUSH -ABSLOG="<absolute Game Pass log path>"
```

The launch target is the package's `gamelaunchhelper.exe` when present, otherwise
the outer `Content/RSDragonwilds.exe`; do not bypass WinGDK by launching its
protected shipping executable directly. The default isolated native log is:

```text
%LOCALAPPDATA%/RSDragonwilds/RuneSchema/WinGDK/diagnostics/RSDragonwilds.log
```

With `logsInUE4SS`, the destination is `RSDragonwilds.log` under the assigned
UE4SS root. Inspect timestamps and a new-session entry in that exact file after
launch. Normal Xbox/Steam shortcuts do not automatically inherit these flags,
and an already-running process cannot gain startup logging retroactively.
The helper/fallback and shortcut quoting can be tested without launching a game;
a fresh Game Pass launch is still needed to verify the packaged game's output.

### Silence routine async streaming output

For the corresponding platform's `Saved/Config/Windows/Engine.ini` (Steam),
`Saved/Config/WinGDK/Engine.ini` (Game Pass), or the actual dedicated configuration
root, merge this category setting into the existing section while stopped:

```ini
[Core.Log]
LogStreaming=Warning
```

This suppresses `LogStreaming: Display: FlushAsyncLoading(...)` and other routine
streaming display/log lines while retaining that category's warnings/errors,
including missing-package diagnostics. Preserve other categories and settings;
restart to verify the effective native log level. This changes verbosity only:
it does not disable async loading or remove repeated synchronous flush work.
Do not use `LogStreaming=Off` to hide unresolved package failures.

## Acceptance checklist for mod authors

1. Record game fingerprint, mapping identity, RuneSchema commit/package hash,
   UE4SS commit/hash, native lane, process role and every content family used.
2. Update source fields/types/imports and recook for the supported engine/target.
   Inspect inherited unversioned masks, zero masks, object references and Blueprint
   bytecode. Tagged serialization can reduce ordinal fragility but cannot repair
   class renames, missing assets or a wrong struct type.
3. Stage the complete runtime unit and matching cooked container set. Keep custom
   asset paths and persistence/network IDs stable. Include each mod's required
   notice at its own runtime root and retain independent third-party notices.
4. Validate registration and actual consumers: load, equip/use/activate, variants,
   XP/durability, world transition, save/reload and clean removal/reinstallation
   where supported. A summary with `errors=0` covers only work that was attempted.
5. Test Steam and Game Pass separately. For networked content, test a current
   dedicated authority with matching client content/IDs, reconnect and restart.
   Test graphical consumers on clients and headless startup on the server.
6. Capture native game logs, UE4SS logs and RuneSchema diagnostics from the same
   session. Resolve the first missing object/type/import before a later null-object
   name lookup; the final symptom may be secondary to an earlier failure.

| Symptom | First investigation |
| --- | --- |
| Removed `DT_` stock table miss, followed by object-name failure | Both handle struct/member and cooked import metadata |
| Asset decodes but properties are nonsense | Full inherited mask, correct build mapping, `TransformNoScale`, added variants/instrument fields |
| Registration works, wearable hiding fails | Native bridge binding and current evaluator ABI |
| Spell registers but does not activate | Ability base/modules/triggers, component/function signature and authority |
| Player remains locked during spawn/teleport | Collision/trace readiness and recovery diagnostics; do not force unlock |
| Regions/art look old or rotated | Live snapshot, build-specific cache, capture projection and layer completion |
| Game Pass Game tab follows stale output | Logging launcher flags, exact isolated destination and fresh timestamp |
| Dedicated server never loads RuneSchema | Proxy placement/load, matching UE4SS exports, mods.txt, headless startup log |

## Evidence and remaining limits

The schema comparisons above are first-hand comparisons of captured mappings;
private game mappings/assets are not redistributed with this guide. Implementation
references at the compatibility baseline:

- [Storefront/native lanes](https://github.com/gh0sted5456-us/RuneSchema/blob/3e1be114/source/raw/include/Runtime/Storefront.h)
- [Equipment curve compatibility](https://github.com/gh0sted5456-us/RuneSchema/blob/3e1be114/source/raw/include/Core/EquipmentCurveCompatibility.h)
- [Native hook patterns](https://github.com/gh0sted5456-us/RuneSchema/blob/3e1be114/source/raw/include/Runtime/NativeHookPatterns.h)
- [Ground recovery](https://github.com/gh0sted5456-us/RuneSchema/blob/3e1be114/source/raw/include/Runtime/PlayerControlRecovery.h)
- [Utility ability builder](https://github.com/gh0sted5456-us/RuneSchema/blob/3e1be114/source/raw/include/Loader/UtilitySpellRuntime.h)
- [Upstream proxy/installation contract](https://github.com/UE4SS-RE/RE-UE4SS/blob/30afe5fff94a94c2313e220b2002059a080da9a0/docs/installation-guide.md)

Native hook/curve/region contract checks and the focused map GPU scenarios have
passed for the compatibility work. Live current-build map acceptance is pending;
the broader UI fixture separately stopped at an Items clone-visibility assertion.
New cooked native families still need their own gameplay/network/save fixtures.
This guide does not claim every mod, schema class, native server hook or launch
path has passed in-world validation.
