---
channel: experimental
promote_to: modders/custom-mounts.md
---

!!! info "Experimental · 1.0 Pre-release"
    This guide describes the `mounts` loader on the `experimental` branch (`1.0.0`, UE4SS v4.0.0+).
    For the full field specification, see the [Mounts loader reference](../reference/loaders/mounts.md).

# Creating &amp; Cooking Custom Mounts (`mounts` Loader Walkthrough)

This walkthrough explains how mounts work natively in *RuneScape: Dragonwilds* (UE 5.6), how to create **JSON-only mount variants** in minutes, and how to author and cook **100% compatible native custom mounts** — from custom skeletal ground/hover creatures (`UNativeMountAnimInstance`) to full server-authoritative 3D flying mounts — without overriding vanilla UI widgets or loot DataTables.

For the complete schema specification, see [Mounts loader reference](../reference/loaders/mounts.md) and [mounts.schema.json](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/docs/schemas/mounts.schema.json).

---

## How Dragonwilds Mounts Work Under the Hood

Understanding four engine facts prevents every common custom-mount pitfall:

1. **Mounts are component swaps on `BP_PlayerCharacter_C`, not separate Pawns.**
   Every `ADominionPlayerCharacter` owns `BP_MountComponent` (`UDominionMountComponent : USkeletalMeshComponent`). Summoning a mount loads the equipped `UMountDataAsset`, assigns its `SkeletalMesh` + `AnimBP` onto `BP_MountComponent`, attaches the player character mesh to `AttachSocketName` (typically `Socket_Mount_Player`), applies `Idle`/`Walking`/`SprintingCameraProfile` (`UCameraProfile`), applies `CarryWeight` + `AppliedEffects`, and tunes character capsule/movement scalars.
2. **Discovery uses `UAssetManager` (`PrimaryAssetType = "MountDataAsset"`), not `DominionDataSubsystem`.**
   Stock `DefaultGame.ini` only scans `/Game/Gameplay/Mounts`, and `UAssetManager::ScanPrimaryAssetTypesFromConfig` **rejects duplicate `PrimaryAssetType` config entries**. Standalone PAK mods had to bundle `GameFeatureData` + cooked `AssetRegistry.bin` just to be seen. With RuneSchema's `mounts/` loader, RuneSchema registers both JSON-cloned and cooked `UMountDataAsset` objects directly into `UDominionAssetManager` via `UAssetManager::AddDynamicAsset` — **no `GameFeatureData` and no `AssetRegistry.bin` required**.
3. **The Spellbook Mounts tab filters by `WBP_SpellBookScreen_C.MountListsData`.**
   `MountListsData` is a `TMap<FGameplayTag, FMountListTypeData>` mapping each `MountType` GameplayTag (such as `Mount.Type.Terrorbird` or `Mount.Type.MagicCarpet`) to `{ HeaderText, DefaultMount, LockedMountVersion }`. If a custom `MountType` tag is missing from `MountListsData` or `GameplayTagTree`, the mount never appears in the UI. RuneSchema stages your custom tags at startup and injects your category into `MountListsData` non-destructively — **never override `WBP_SpellBookScreen.uasset`**.
4. **Multiplayer replicates raw `TObjectPtr<UMountDataAsset>` pointers.**
   Both server and client must have the same `UMountDataAsset` path loaded (`RF_WasLoaded`), and every soft reference inside `MaterialOverrides` must be preloaded before mounting so `UDominionMountComponent` does not skip unapplied materials. RuneSchema handles both automatically.

---

## Choose Your Mount Tier

| Tier | What you are making | Unreal Editor cooking needed? | Examples |
| --- | --- | --- | --- |
| **Tier 1: Variant / Reskin** | New skin, material swap, carry weight, speed/jump tuning, or water-walking variant of a Terrorbird or Magic Carpet | Optional (only if shipping custom textures/materials) | Shadow Terrorbird, Frost Carpet |
| **Tier 2: Custom Ground or Hover Creature** | Brand-new creature `USkeletalMesh` + custom animations driven by native ground/hover movement | **Yes** (SkeletalMesh, `UNativeMountAnimInstance` AnimBP, icons, `UMountDataAsset`) | Dire Wolf, Unicorn, Hover Disc |
| **Tier 3: Custom Flight / Vehicle Mount** | Full 3D flight, custom physics, multi-mesh saddle/rider rigs, custom input (ascend/descend/boost) | **Optional** (`VisualRig` + `Flight` in JSON, or custom `ActorComponent` runtime + proxy `UMountDataAsset`) | Flying Sky Drakes, Airships |

---

## Tier 1 Walkthrough: JSON Variant or Material Reskin

Create `RuneSchema/mods/MyMountMod/mounts/10-mounts.jsonc`:

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json",
  "NewMounts": {
    "AbyssalCarpet": {
      "Name": "Abyssal Magic Carpet",
      "Description": "Woven with abyssal thread; glides effortlessly across water and sand.",
      "Template": "MagicCarpet",
      "MountType": "Mount.Type.MagicCarpet",
      "CarryWeight": 50.0,
      "CanWalkOnWater": true,
      "MaxAccelerationScale": 1.25,
      "JumpZVelocity": 950.0,
      "Camera": {
        "ArmLength": 550.0,
        "SocketOffset": [0.0, 0.0, 65.0],
        "TransitionSpeed": 5.0
      },
      "UnlockerItem": {
        "Name": "Abyssal Carpet Sigil",
        "Description": "Study to permanently unlock the Abyssal Magic Carpet."
      }
    }
  }
}
```

### Giving the player your generated unlocker item

Because `mounts` runs before `recipes` at `GameInstanceInit`, your auto-generated item
`/Game/RuneSchema/MyMountMod/Mounts/ITEM_MountUnlock_AbyssalCarpet.ITEM_MountUnlock_AbyssalCarpet`
can be added directly to a crafting recipe (`recipes/10-carpet.jsonc`), or referenced via soft path in loot tables (`raw/10-loot.jsonc`) using `$Append` — without overwriting a single vanilla DataTable row!

---

## Tier 2 Walkthrough: Native Cooked Ground or Hover Creature (UE 5.6)

When your mount uses standard ground running/jumping or floating hover locomotion, let Dragonwilds'
native C++ `UDominionMountComponent` + `UNativeMountAnimInstance` drive everything.

### Step 1: Prepare your UE 5.6 project &amp; C++ header stubs

1. Use **Unreal Engine 5.6** with **IoStore (`UseIoStore=True`)** and **Unversioned Property Serialization** enabled (matching Dragonwilds Shipping).
2. Create minimal `Dominion` C++ stub classes in your project's `Source/Dominion/` module mirroring the reflected layout of:
   - `UMountDataAsset : public UPrimaryDataAsset` (`DisplayName`, `Description`, `MountIcon`, `MountType`, `MountedTag`, `MountedTags`, `SkeletalMesh`, `AnimBP`, `MaterialOverrides`, `AttachSocketName`, `bAttachImmediately`, `IdleCameraProfile`, `WalkingCameraProfile`, `SprintingCameraProfile`, `MountedBlendSpace`, `MountingSequence`, `MountingMontage`, `UnmountingSequence`, `DismountMontage`, `FXData`, `CarryWeight`, etc.)
   - `UNativeMountAnimInstance : public UAnimInstance` (`LocomotionType` enum `EMountLocomotionType : uint8 { Biped = 0, Quadruped = 1, Hover = 2, None = 3 }`, `AnimsStruct_LocomotionBiped`, `AnimsStruct_LocomotionQuadruped`, `HoverOffsetConfig`, `OscillationConfig`, `Jump_Blendspace`, `Jump_Loop`, `Jump_Land`)
   - `UPlayerMountFXData : public UDataAsset` and `UCameraProfile : public UDataAsset`
   - `UConsumableMountUnlocker : public UConsumableItemData` (optional if you prefer RuneSchema's JSON `UnlockerItem` generator).
3. Place all mod assets under a clean plugin content root (`/MyMountMod/...`) or `/Game/Mods/MyMountMod/...` — **never place new assets under `/Game/UI/` or `/Game/Gameplay/` where they could collide with vanilla packages**.

### Step 2: Rig your `USkeletalMesh` &amp; Rider Socket

1. Import your creature `USkeletalMesh` and `UPhysicsAsset`.
2. On the spine/saddle bone of your creature's `USkeleton`, add a socket named **`Socket_Mount_Player`**.
3. Position and orient `Socket_Mount_Player` so the player's pelvis sits naturally in the saddle (`+X` forward, `+Z` up).
4. Set `AttachSocketName = "Socket_Mount_Player"` on your `UMountDataAsset`, and set `MountedBlendSpace` to `/Game/Art/Skeleton/Player/Male/Animations/Mounts/BS_Player_Mounted_Terrorbird.BS_Player_Mounted_Terrorbird` (or your own custom rider `BlendSpace` rigged to the vanilla player `SKEL_Human_Male` skeleton).

### Step 3: Build the `UNativeMountAnimInstance` AnimBP

Create an Animation Blueprint reparented to `UNativeMountAnimInstance`:

- **For 2-legged creatures (raptors, ostriches):** Set `LocomotionType = EMountLocomotionType::Biped` and populate `AnimsStruct_LocomotionBiped` + `Jump_Blendspace` / `Jump_Loop` / `Jump_Land`.
- **For 4-legged creatures (wolves, horses, bears, grounded dragons):** Set `LocomotionType = EMountLocomotionType::Quadruped` and populate `AnimsStruct_LocomotionQuadruped`. Optionally enable `bUseControlRig = true` with a quadruped ground-IK rig.
- **For floating discs, clouds, or carpets:** Set `LocomotionType = EMountLocomotionType::Hover` and configure `HoverOffsetConfig` + `OscillationConfig`.

### Step 4: Cook &amp; wire with `mounts/*.jsonc`

1. Cook for `Windows` (IoStore produces `.pak`, `.utoc`, `.ucas`), strip any accidental vanilla `/Game/` overrides from your staged output before packaging with `retoc` / `UnrealPak`, and place the container trio in:
   ```text
   RuneSchema/mods/MyMountMod/paks/MyMountMod_P.{pak,utoc,ucas}
   ```
2. Add `RuneSchema/mods/MyMountMod/mounts/10-mounts.jsonc`:
   ```jsonc
   {
     "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json",
     "Mounts": {
       "/MyMountMod/Mounts/DA_Mount_DireWolf.DA_Mount_DireWolf": {
         "MountType": "Mount.Type.DireWolf",
         "CategoryHeader": "Dire Wolf",
         "LockedIcon": "/MyMountMod/UI/T_Mount_DireWolf_Locked.T_Mount_DireWolf_Locked",
         "UnlockerItem": {
           "Name": "Dire Wolf Fang Whistle",
           "Description": "Summons a loyal Dire Wolf mount.",
           "Icon": "/MyMountMod/UI/T_Mount_DireWolf.T_Mount_DireWolf"
         }
       }
     }
   }
   ```

That single JSON file replaces `GameFeatureData`, `AssetRegistry.bin`, `DefaultGameplayTags.ini`, and `WBP_SpellBookScreen` widget overrides!

---

## Tier 3 Walkthrough: Custom 3D Flight &amp; Vehicle Mounts

Native `UDominionMountComponent` uses standard character ground/falling movement (`MOVE_Walking` / `MOVE_Falling`). To build true 3D flying mounts (ascend, descend, hover, banking turns, stamina burn, and landing shockwaves) that work in co-op multiplayer, either declare built-in `VisualRig` + `Flight` on your mount entry or use the **Proxy Mount + Replicated Player `ActorComponent` pattern**:

```mermaid
flowchart LR
    A["DA_Mount_SkyDrake (Proxy MountDataAsset)"] -->|"Equipped in Spellbook"| B["BP_MountComponent (Native Summon/Save/Net Sync)"]
    B -->|"Active mount event"| C["BPC_RuneSchemaMountBridge / Custom ActorComponent"]
    C -->|"Hides stock saddle mesh"| D["Transient DisplayMount + DisplaySaddle + RiderAnchor"]
    C -->|"Server + Co-op Prediction"| E["3D Flight Velocity + Replicated Flight Telemetry"]
```

### How the Proxy + Runtime Component pattern works

1. **Proxy `UMountDataAsset` (`ProxyVisuals: true`):**
   - Keeps native summon spell (`USD_SummonMount`), mount radial/hotkey, character save persistence (`MountEquipped` / `MountsUnlockedList`), and `EquippedMountData` replication 100% vanilla.
   - Uses stock dummy visuals (`SK_Mount_Terrorbird_Saddle_01`, `ABP_Terrorbird_Mount_C`, `AttachSocketName = "Root"`, `bAttachImmediately = true`, silent `UPlayerMountFXData`) so the base mount component never plays unwanted footsteps or crashes on null meshes.
2. **Replicated Player Runtime `ActorComponent` (`PlayerComponents`):**
   - Attached to `ADominionPlayerCharacter` via `"PlayerComponents"` (`Client: true, Server: true`, `bReplicates = true` on CDO).
   - Observes `UDominionMountComponent.OnMountStateChanged` and `EquippedMountData`. When one of your custom mounts is active:
     - Hides the stock `BP_MountComponent` skeletal mesh (`SetVisibility(false, false)`).
     - Spawns transient visual actors/components (`DisplayMount` driven by your custom flight `UAnimInstance` or direct `Animations`, `DisplaySaddle`, and `RiderAnchor` scene-attached to the rider).
3. **Server-Authoritative 3D Flight &amp; Co-Op Replication:**
   - Client reads local flight inputs (pitch/yaw camera aim, `Space` ascend, `LCtrl` descend, `LShift` boost) and sends compact input RPCs to your replicated `ActorComponent`.
   - Server updates movement velocity and replicates compact flight telemetry via `RepNotify` so remote co-op players interpolate smoothly.
   - On dismount or `EndPlay`, restores player mesh attachment, movement mode (`MOVE_Falling` / `MOVE_Walking`), camera profile, and destroys transient visual actors cleanly.

### Migrating Standalone Mount PAKs to Conflict-Free RuneSchema Declarations

Standalone PAK mods without a runtime loader often had to override vanilla game packages:

| Hard override in standalone PAKs | Why it broke compatibility | Conflict-free RuneSchema replacement |
| --- | --- | --- |
| `/Game/UI/InGameMenus/TopNavScreens/WBP_SpellBookScreen` | Overwrote the entire Spellbook widget Blueprint; breaks on UI updates and conflicts with any other UI or mount mod. | **`mounts/` (`Categories` / `CategoryHeader`)** injects custom `MountListsData` rows at runtime into `WBP_SpellBookScreen_C`. **Delete the override from the PAK.** |
| `/Game/Gameplay/Items/LootDropTables/DT_LootDropTable` | Overwrote all vanilla loot tables just to add custom unlocker drops. | **`raw/` (`$Append`)** appends custom `ITEM_MountUnlock_*` entries to target loot rows non-destructively. |
| `/DowdunReach/Gameplay/Items/LootDropTables/DT_LootDropTable_DowdunReach` | Overwrote regional loot tables just to add custom drops. | **`raw/` (`$Append`)** appends custom `ITEM_MountUnlock_*` entries non-destructively. |
| `/Game/UI/JournalData/JOURNAL_SC_Know_People` | Overwrote the People journal subcategory asset just to append a custom NPC entry. | **`journal/`** registers custom journal entries into the People subcategory at runtime. |

#### Complete conflict-free `mounts/10-sky-drakes.jsonc`

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json",
  "Mounts": {
    "/ExampleMounts/DA_Mount_EmeraldDrake.DA_Mount_EmeraldDrake": {
      "MountType": "Mount.Type.EmeraldDrake",
      "CategoryHeader": "Emerald Drake",
      "LockedIcon": "/ExampleMounts/T_Mount_EmeraldDrake_Locked.T_Mount_EmeraldDrake_Locked"
    },
    "/ExampleMounts/DA_Mount_AzureDrake.DA_Mount_AzureDrake": {
      "MountType": "Mount.Type.AzureDrake",
      "CategoryHeader": "Azure Drake",
      "LockedIcon": "/ExampleMounts/T_Mount_AzureDrake_Locked.T_Mount_AzureDrake_Locked",
      "UnlockerItem": "/ExampleMounts/Items/ITEM_MountUnlock_AzureDrake.ITEM_MountUnlock_AzureDrake"
    }
  },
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

#### Non-destructive mount loot drops (`raw/10-drake-loot.jsonc`)

```jsonc
{
  "/Game/Gameplay/Items/LootDropTables/DT_LootDropTable": {
    "Dragon_Lesser_Red": {
      "$Append": {
        "TableItemSets": [
          {
            "GuaranteedDrop": false,
            "DropChance": 0.01,
            "Items": [
              {
                "ItemData": "/ExampleMounts/Items/ITEM_MountUnlock_AzureDrake.ITEM_MountUnlock_AzureDrake",
                "Weight": 1,
                "MinimumDrop": 1,
                "MaximumDrop": 1
              }
            ]
          }
        ]
      }
    }
  }
}
```

---

## Built-In `RuneSchema.RegistryBridge` 3D Flight (`VisualRig` + `Flight`)

For most flying or custom-creature mounts (such as adding a custom ground or flying creature without writing custom C++ stubs or Blueprint flight/RPC components), `RuneSchema.RegistryBridge` (`RuneSchemaMountBridge_P.{pak,utoc,ucas}`) ships `/Game/RuneSchema/MountBridge/Blueprints/BP_RuneSchemaMountActor` and `BPC_RuneSchemaMountBridge` out of the box. Declare `"VisualRig"` (`SkeletalMesh`, optional `AnimBP` or direct `Animations`, `SaddleMesh`, `RiderSocket`, `RiderAnimBP`, `Scale`, `MeshOffset`) and `"Flight"` (`MaxFlySpeed`, `BoostMultiplier`, `AscendSpeed`, `DescendSpeed`, `MaxBankRoll`, `HoverAllowed`) on any `NewMounts` or `Mounts` entry; custom `AnimBP` graphs can also read `FlightSpeed`, `ForwardSpeed`, `VerticalSpeed`, `ClimbPitch`, `BankRoll`, `FlightMode`, `bGrounded`, `bBoosting`, and `bHovering` directly off the owning `BP_RuneSchemaMountActor`.

---

## Pre-Release Compatibility &amp; Testing Checklist

- **Zero vanilla package overrides:** Run `retoc list` / `UnrealPak -List` on your `.utoc` and `.pak` before release and verify **no** files start with `RSDragonwilds/Content/UI/` or `RSDragonwilds/Content/Gameplay/`.
- **Enable `[loaderLogging] mounts = true`** in `RuneSchema/settings/settings.ini` and check `RuneSchema.log` for:
  - `[MOUNTS][NEW]` or `[MOUNTS][COOKED] ... registered with AssetManager`
  - `[MOUNTS][UI] Injected N custom MountListsData categories into WBP_SpellBookScreen_C`
  - `[PAK-MOUNT][GAMEPLAY-TAGS] ... staged in RuneSchema.RegistryBridge co-pak trio`
- **Verify Spellbook &amp; Summoning:** Open the Spellbook (`K` -> **Mounts** tab), confirm locked/unlocked icon states, equip the mount, cast **Summon Mount**, and verify materials, rider socket alignment, audio, and dismount cleanup.
- **Verify Save Cleanup &amp; RSSaves Restore:** Equip and unlock your custom mount, save, temporarily disable your mod, load the character (confirming clean fallback to the default Terrorbird with no load error), then re-enable your mod and confirm RSSaves restores both the unlock and equipped mount automatically.
