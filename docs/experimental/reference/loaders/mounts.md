---
channel: experimental
promote_to: reference/loaders/mounts.md
---

!!! info "Experimental · 1.0 Pre-release"
    This guide describes the experimental branch. For the current public package, see
    [stable downloads](../../../CURRENT-RELEASE.md). [Experimental overview](../../index.md).

# Mounts loader (`MountDataAsset` &amp; Mount Runtimes)

> **Building a custom mount?** Start with the step-by-step [Custom Mounts &amp; Cooked Mount Authoring How-To](../../modders/custom-mounts.md) for UE 5.6 cooking setups, `UNativeMountAnimInstance` locomotion modes, flight `ActorComponent` patterns, and conflict-free migration examples.

The `mounts` loader registers JSON-created mount variants (`NewMounts`), native cooked custom
`MountDataAsset` packages (`Mounts`), non-destructive Spellbook **Mounts** tab categories
(`Categories`), unlock tokens (`UnlockerItem`), server-authority unlock triggers, and player
runtime components (`PlayerComponents`) from `mods/<Mod>/mounts/*.json(c)` at `GameInstanceInit`.

Unlike `ItemData` or `RecipeData`, *RuneScape: Dragonwilds* discovers mounts through Unreal's
`UAssetManager` (`PrimaryAssetType = "MountDataAsset"`) rather than `DominionDataSubsystem`, and
forbids duplicate `MountDataAsset` scan entries in `DefaultGame.ini`. RuneSchema bypasses both
`GameFeatureData` and `AssetRegistry.bin` requirements by registering each mount directly into
the live `UDominionAssetManager` via `UAssetManager::AddDynamicAsset` and verifying readback
through `KismetSystemLibrary::GetPrimaryAssetIdList("MountDataAsset")`.

## What the `mounts` loader handles automatically

| Capability | JSON only? | How RuneSchema handles it |
| --- | --- | --- |
| Create a new mount variant or reskin | Yes | [`NewMounts`](#new-mounts-from-json-newmounts) clones `"TerrorBird"`, `"MagicCarpet"`, or any cooked `UMountDataAsset` at `/Game/RuneSchema/<Mod>/Mounts/DA_Mount_<Id>.DA_Mount_<Id>` with network-stable `RF_WasLoaded` flags. |
| Enroll a native cooked custom `UMountDataAsset` | PAK + `mounts` | [`Mounts`](#enrolling-or-patching-cooked-mounts-mounts) loads your cooked `DA_Mount_*`, preloads `MaterialOverrides`, and registers `MountDataAsset:<AssetName>` in `UAssetManager` — no `GameFeatureData` or `AssetRegistry.bin` needed. |
| Add a custom category to the Spellbook **Mounts** tab | Yes | [`Categories`](#spellbook-mount-categories-categories) (or inline `CategoryHeader` + `MountType`) upserts into `WBP_SpellBookScreen_C.MountListsData` without overriding `WBP_SpellBookScreen.uasset`. |
| Stage custom `GameplayTag` entries | Yes | Every `MountType`, `MountedTag`, `MountedTags`, `AudioMountTag`, `Categories` key, and `GameplayTags` entry is staged into `zzzz_RuneSchema_GameplayTags_999_P` during `GetPakFolders` before `GameplayTagTree` builds. |
| Generate or bind a `ConsumableMountUnlocker` item | Yes | [`UnlockerItem`](#unlocker-items-and-automatic-unlocks) either binds a cooked unlocker item or constructs `/Game/RuneSchema/<Mod>/Mounts/ITEM_MountUnlock_<Id>` with a canonical 22-character `PersistenceID` before `ItemSubsystem` runs. |
| Unlock mounts automatically, by quest, or by skill level | Yes | `UnlockByDefault`, `UnlockOnQuest`, and `UnlockOnSkill` call `UDominionMountComponent::SetMountUnlocked` on server authority. |
| Attach custom mount runtime `ActorComponent` classes to players | PAK + `mounts` | [`PlayerComponents`](#player-runtime-components-playercomponents) attaches transient components to `ADominionPlayerCharacter` in gameplay worlds (replacing `GameFeatureAction_AddComponents`), respecting `Client`/`Server` flags and replicated subobject authority. |
| Protect character saves &amp; restore via RSSaves | Automatic | Orphans in `GameProgress.Character.Mount.{MountsUnlockedList, MountEquipped}` are pruned cleanly on mod removal (falling `MountEquipped` back to `DA_Mount_Terrorbird_00_00`), stashed in `rssaves.kept-progress`, and restored when the mod returns. |

## File location and lifecycle

Place one or more `.json` / `.jsonc` files under:

```text
RuneSchema/mods/<ModName>/mounts/10-mounts.jsonc
```

- **Phase:** `GameInstanceInit` (runs *before* `assets`, `recipes`, and `DragonWildsDataRegistrar::Initialize`, so generated `ITEM_MountUnlock_*` items can be referenced in `recipes` or `raw` loot tables and enroll into `ItemSubsystem` automatically).
- **Schema:** `https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json`
- **Config toggles:** `[loaders] mounts = true` (default) and `[loaderLogging] mounts = false` in `settings.ini`.

---

## New mounts from JSON (`NewMounts`)

Each key under `NewMounts` (`1–48` ASCII letters, digits, or `_`) builds a rooted, network-stable
`UMountDataAsset` at:

```text
/Game/RuneSchema/<ModName>/Mounts/DA_Mount_<Id>.DA_Mount_<Id>
```

with `PrimaryAssetId = "MountDataAsset:DA_Mount_<Id>"`.

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json",
  "NewMounts": {
    "ShadowTerrorbird": {
      "Name": "Shadow Terrorbird",
      "Description": "A nocturnal terrorbird bred in the Umbral Sands.",
      "Template": "TerrorBird",
      "Icon": "/MyMountMod/UI/T_Mount_ShadowBird.T_Mount_ShadowBird",
      "MountType": "Mount.Type.ShadowBird",
      "CategoryHeader": "Shadow Terrorbird",
      "LockedIcon": "/MyMountMod/UI/T_Mount_ShadowBird_Locked.T_Mount_ShadowBird_Locked",
      "CarryWeight": 40.0,
      "MaterialOverrides": [
        "/MyMountMod/Materials/MI_ShadowBird_Body.MI_ShadowBird_Body"
      ],
      "Camera": {
        "ArmLength": 650.0,
        "SocketOffset": [0.0, 25.0, 80.0],
        "TransitionSpeed": 4.0
      },
      "JumpZVelocity": 900.0,
      "CanWalkOnWater": false,
      "UnlockerItem": {
        "Name": "Shadow Terrorbird Whistle",
        "Description": "Use to permanently unlock the Shadow Terrorbird in your Mounts menu."
      }
    }
  }
}
```

### Template shorthands

- `"TerrorBird"` (default): `/Game/Gameplay/Mounts/TerrorbirdVariants/DA_Mount_Terrorbird_00_00.DA_Mount_Terrorbird_00_00` (`BP_Mount_Terrorbird_C`)
- `"MagicCarpet"` / `"FlyingCarpet"`: `/UmbralSands/Gameplay/Mounts/FlyingCarpetVariants/DA_Mount_FlyingCarpet_01_01.DA_Mount_FlyingCarpet_01_01` (`BP_Mount_FlyingCarpet_C`)
- Or any cooked `UMountDataAsset` object path (`/MyMountMod/Mounts/DA_Mount_Base.DA_Mount_Base`).

---

## Enrolling or patching cooked mounts (`Mounts`)

Key `Mounts` by full cooked `UMountDataAsset` object path. Pass `{}` to register the cooked asset
with all of its Unreal Editor properties intact, or override specific fields, category headers,
unlocker items, and unlock rules:

```jsonc
{
  "Mounts": {
    "/ExampleMounts/DA_Mount_EmeraldDrake.DA_Mount_EmeraldDrake": {
      "MountType": "Mount.Type.EmeraldDrake",
      "CategoryHeader": "Emerald Drake",
      "LockedIcon": "/ExampleMounts/T_Mount_EmeraldDrake_Locked.T_Mount_EmeraldDrake_Locked",
      "UnlockOnQuest": "Quest_SkyDrake_Trial"
    },
    "/ExampleMounts/DA_Mount_AzureDrake.DA_Mount_AzureDrake": {
      "MountType": "Mount.Type.AzureDrake",
      "CategoryHeader": "Azure Drake",
      "LockedIcon": "/ExampleMounts/T_Mount_AzureDrake_Locked.T_Mount_AzureDrake_Locked",
      "UnlockerItem": "/ExampleMounts/Items/ITEM_MountUnlock_AzureDrake.ITEM_MountUnlock_AzureDrake"
    }
  }
}
```

---

## Supported mount fields (`NewMounts` &amp; `Mounts`)

| Field | Type | Reflected target &amp; behavior |
| --- | --- | --- |
| `Name` | `string` (`1..96`) | Required on `NewMounts`. Writes `UMountDataAsset.DisplayName` (`FText`). |
| `Description` | `string` (`0..1024`) | Writes `UMountDataAsset.Description` (`FText`). |
| `Template` | `string` | `NewMounts` only. `"TerrorBird"`, `"MagicCarpet"`, or a cooked `UMountDataAsset` path. |
| `Icon` | object path | Writes `UMountDataAsset.MountIcon` (`TSoftObjectPtr<UTexture2D>`). |
| `MountType` | `GameplayTag` | Writes `UMountDataAsset.MountType` (groups variants under a Spellbook Mounts category). |
| `CategoryHeader` | `string` (`1..96`) | Inline shortcut: when paired with `MountType`, registers a `Categories` entry automatically. |
| `LockedIcon` | object path | Texture shown for locked entries in `MountListsData.LockedMountVersion`. |
| `MountedTag` | `GameplayTag` | Writes `UMountDataAsset.MountedTag`. |
| `MountedTags` | `GameplayTag[]` | Writes `UMountDataAsset.MountedTags` (`FGameplayTagContainer`). |
| `CarryWeight` | `number` | Writes `UMountDataAsset.CarryWeight`. |
| `ProxyVisuals` | `boolean` | When `true`, defaults `SkeletalMesh` to stock `SK_Mount_Terrorbird_Saddle_01`, `AnimBP` to `ABP_Terrorbird_Mount_C`, `AttachSocketName` to `"Root"`, `AttachImmediately` to `true`, and `FXData` to `"Silent"` for custom actor/flight mounts. |
| `SkeletalMesh` | object path | Writes `UMountDataAsset.SkeletalMesh` (`TSoftObjectPtr<USkeletalMesh>`). |
| `AnimBP` | class path (`..._C`) | Writes `UMountDataAsset.AnimBP` (`TSoftClassPtr<UAnimInstance>`). |
| `MaterialOverrides` | `(string\|null)[]` | Writes `UMountDataAsset.MaterialOverrides` (`TArray<TSoftObjectPtr<UMaterialInterface>>`) and preloads every non-empty material at startup. |
| `AttachSocketName` | `string` | Writes `UMountDataAsset.AttachSocketName` (for example `"Socket_Mount_Player"` or `"Root"`). |
| `AttachImmediately` | `boolean` | Writes `UMountDataAsset.bAttachImmediately`. |
| `MountedBlendSpace` | object path | Player rider `UBlendSpace` (`MountedBlendSpace`). |
| `MountingSequence` / `MountingMontage` | object path | Player mounting animation sequence or montage. |
| `UnmountingSequence` / `DismountMontage` | object path | Player dismounting animation sequence or montage. |
| `Camera` | `{ArmLength, SocketOffset, TargetOffset, TransitionSpeed}` | Constructs a custom `UCameraProfile` at `/Game/RuneSchema/<Mod>/Mounts/DA_MountCamera_<Id>` and assigns it to `Idle`/`Walking`/`SprintingCameraProfile`. |
| `IdleCameraProfile` / `WalkingCameraProfile` / `SprintingCameraProfile` | object path | Explicit `UCameraProfile` asset paths. |
| `FXData` | `"Silent"` or object path | `"Silent"` constructs an empty `UPlayerMountFXData` (silencing stock Terrorbird footsteps/calls); otherwise binds a cooked `UPlayerMountFXData`. |
| `AudioMountTag` | `GameplayTag` | Writes `UMountDataAsset.AudioMountTag`. |
| `UseCustomCollision`, `CapsuleRadius`, `CapsuleHalfHeight` | `bool` / `number` | Writes `bUseCustomCollisionParams`, `CollisionCapsuleRadius`, and `CollisionCapsuleHalfHeight`. |
| `JumpZVelocity`, `GroundFriction`, `RotationRate`, `GravityScale`, `MaxAccelerationScale`, `AirControlScale`, `BrakingDecelerationScale` | `number` / `[P,Y,R]` | Overrides movement physics while mounted (`GroundFriction` and `RotationRate` automatically enable `bOverrideGroundFriction` / `bOverrideRotationRate`). |
| `CanWalkOnWater`, `WalkingToFallingMaintainsZ`, `ScorchExposureScale` | `bool` / `number` | Writes `bCanWalkOnWater`, `bWalkingToFallingMaintainsZ`, and `MountedScorchExposureRatioScale`. |
| `AppliedEffects` | class path `[]` | Array of `UDominionGameplayEffectData` (`..._C`) applied while mounted. |
| `Properties` | `object` | Additional reflected `UMountDataAsset` properties written via `PropertyHelper`. |

---

## Spellbook mount categories (`Categories`)

`WBP_SpellBookScreen_C` only displays mounts whose `MountType` tag exists in `MountListsData`.
Instead of overriding `WBP_SpellBookScreen.uasset` (which breaks game updates and conflicts with
every other UI/mount mod), declare `Categories` (or set `MountType` + `CategoryHeader` directly on
your mount):

```jsonc
{
  "Categories": {
    "Mount.Type.EmeraldDrake": {
      "HeaderText": "Emerald Drake",
      "DefaultMount": "/ExampleMounts/DA_Mount_EmeraldDrake.DA_Mount_EmeraldDrake",
      "LockedIcon": "/ExampleMounts/T_Mount_EmeraldDrake_Locked.T_Mount_EmeraldDrake_Locked"
    }
  }
}
```

`DefaultMount` accepts either a full `UMountDataAsset` object path or the short key of a `NewMounts`
entry declared by the same mod.

---

## Unlocker items and automatic unlocks

- **`UnlockerItem` (cooked path string):** Preloads a cooked `UConsumableMountUnlocker`, sets
  `MountToUnlock` to the mount, and ensures `ItemSubsystem` registers it.
- **`UnlockerItem` (inline object):** Constructs `/Game/RuneSchema/<Mod>/Mounts/ITEM_MountUnlock_<Id>.ITEM_MountUnlock_<Id>`
  with a deterministic 22-character `PersistenceID` (unless `PersistenceID` is specified), sets
  `MountToUnlock` and `CannotUseReasonTag = UI.ConsumeItem.AlreadyUnlocked`, and announces the item
  to `ItemSubsystem` so you can add it to crafting stations (`recipes/`) or loot tables (`raw/`).
- **`UnlockByDefault: true`:** Unlocks the mount on server authority when a player enters a gameplay world.
- **`UnlockOnQuest`:** Quest `PersistenceID`, `InternalName`, or asset name whose completion unlocks the mount.
- **`UnlockOnSkill`:** `{ "Skill": "/Game/.../SKILL_Runecrafting.SKILL_Runecrafting", "Level": 20 }` — unlocks the mount once the player reaches `Level`.
- When a mount has both `UnlockOnQuest` and `UnlockOnSkill`, it unlocks only once both are met. `UnlockByDefault: true` cannot be combined with either; the file is rejected and the log says why.

---

## Player runtime components (`PlayerComponents`)

Custom flight or vehicle mounts that drive movement via an `ActorComponent` on the player character
can declare `PlayerComponents` (top-level or per-mount `RuntimeComponents`) instead of shipping a
`GameFeatureData` `GameFeatureAction_AddComponents`:

```jsonc
{
  "PlayerComponents": [
    {
      "Class": "/ExampleMountRuntime/BP_ExampleMountRuntime.BP_ExampleMountRuntime_C",
      "Client": true,
      "Server": true
    },
    {
      "Class": "/ExampleMountRuntime/BP_ExampleFlightFX.BP_ExampleFlightFX_C",
      "Client": true,
      "Server": false
    }
  ]
}
```

On remote multiplayer clients (`!HasAuthority()`), RuneSchema automatically skips local construction
of components whose CDO has `bReplicates = true` and `Server = true` so the server-spawned replicated
component arrives cleanly over `ActorChannel` without creating duplicate local instances.

---

## Built-in visual rig and 3D flight (`VisualRig` &amp; `Flight`)

`RuneSchema.RegistryBridge` (`paks/MountBridge/RuneSchemaMountBridge_P.{pak,utoc,ucas}`) provides shared
pure-Engine bridge Blueprints (`BP_RuneSchemaMountActor` and `BPC_RuneSchemaMountBridge`) so a mount can
render a custom creature/dragon mesh and run server-authoritative co-op 3D flight from JSON + art alone:

```jsonc
{
  "NewMounts": {
    "SkyscaleDragon": {
      "Name": "Skyscale Dragon",
      "MountType": "Mount.Type.Dragon",
      "CategoryHeader": "Dragons",
      "VisualRig": {
        "SkeletalMesh": "/MyMod/Mounts/SkyDrake/SK_SkyDrake.SK_SkyDrake",
        "AnimBP": "/MyMod/Mounts/SkyDrake/ABP_SkyDrake.ABP_SkyDrake_C",
        "RiderSocket": "Socket_Rider",
        "Scale": 1.0,
        "MeshOffset": [0.0, 0.0, -90.0]
      },
      "Flight": {
        "Enabled": true,
        "MaxFlySpeed": 1850.0,
        "BoostMultiplier": 1.45,
        "AscendSpeed": 850.0,
        "DescendSpeed": 950.0,
        "MaxBankRoll": 35.0
      }
    }
  }
}
```

While mounted, `BP_RuneSchemaMountActor` exposes `bMountActive`, `bGrounded`, `bBoosting`, `bHovering`,
`FlightMode`, `FlightSpeed`, `ForwardSpeed`, `VerticalSpeed`, `ClimbPitch`, `BankRoll`, `BoostAlpha`,
`ForwardInput`, `RightInput`, and `VerticalInput` for `AnimBP` EventGraphs (`GetOwningActor`).
