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
| **Tier 3: Custom Flight / Vehicle Mount** | Full 3D flight, custom physics, multi-mesh saddle/rider rigs, custom input (ascend/descend/boost) | **Yes** (`ActorComponent` runtime + proxy `UMountDataAsset`) | Flying Dragons (`DragonMounts`), Airships |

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

Because `mounts` runs before `recipes` and `raw`, your auto-generated item
`/Game/RuneSchema/MyMountMod/Mounts/ITEM_MountUnlock_AbyssalCarpet.ITEM_MountUnlock_AbyssalCarpet`
can be added directly to a crafting recipe (`recipes/10-carpet.jsonc`) or appended to a boss loot
table (`raw/10-loot.jsonc`) using `$Append` — without overwriting a single vanilla DataTable row!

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

## Tier 3 Walkthrough: Custom 3D Flight &amp; Vehicle Mounts (Dissecting `DragonMounts`)

Native `UDominionMountComponent` uses standard character ground/falling movement (`MOVE_Walking` / `MOVE_Falling`). To build true 3D flying mounts (ascend, descend, hover, banking turns, stamina burn, and landing shockwaves) that work in co-op multiplayer, use the **Proxy Mount + Replicated Player `ActorComponent` pattern** pioneered by `DragonMounts`:

```mermaid
flowchart LR
    A["DA_Mount_GreenDragon (Proxy MountDataAsset)"] -->|"Equipped in Spellbook"| B["BP_MountComponent (Native Summon/Save/Net Sync)"]
    B -->|"Active mount detected"| C["BP_DragonMountRuntime_C (Player ActorComponent)"]
    C -->|"Hides stock saddle mesh"| D["Transient DisplayDragon + DisplaySaddle + DisplayRider"]
    C -->|"Server TG_PrePhysics"| E["BP_DragonMotion_C + Replicated ST_DragonRideState"]
```

### How the Proxy + Runtime Component pattern works

1. **Proxy `UMountDataAsset` (`ProxyVisuals: true`):**
   - Keeps native summon spell (`USD_SummonMount`), mount radial/hotkey, character save persistence (`MountEquipped` / `MountsUnlockedList`), and `EquippedMountData` replication 100% vanilla.
   - Uses stock dummy visuals (`SK_Mount_Terrorbird_Saddle_01`, `ABP_Terrorbird_Mount_C`, `AttachSocketName = "Root"`, `bAttachImmediately = true`, silent `UPlayerMountFXData`) so the base mount component never plays unwanted footsteps or crashes on null meshes.
2. **Replicated Player Runtime `ActorComponent` (`PlayerComponents`):**
   - Attached to `ADominionPlayerCharacter` via `"PlayerComponents"` (`Client: true, Server: true`, `bReplicates = true` on CDO).
   - Observes `GetMountComponent()->EquippedMountData` and mount active state. When one of your custom mounts is active:
     - Hides the stock `BP_MountComponent` skeletal mesh (`SetVisibility(false)` / `SetHiddenInGame(true)`).
     - Spawns transient visual actors/components (`DisplayDragon` driven by your custom flight `UAnimInstance`, `DisplaySaddle`, and a pose-driven `DisplayRider` mesh while hiding the base player mesh, or attaches the player directly to your flight mesh socket).
3. **Server-Authoritative 3D Flight &amp; Co-Op Replication:**
   - Client reads local flight inputs (pitch/yaw camera aim, `Space` ascend, `LCtrl` descend, `LShift` boost) and sends compact input RPCs to your replicated `ActorComponent`.
   - Server ticks in `TG_PrePhysics`, drains stamina via `BP_Components_Stamina`, clamps XY against active `AMapRegion::BoundarySpline` world bounds, sweeps capsule collisions, moves the owning `ADominionPlayerCharacter`, and replicates a compact state struct (`Location`, `Velocity`, `Yaw`, `Pitch`, `Bank`, `FlightMode`, `BoostAlpha`) via `RepNotify` so remote co-op players interpolate smoothly.
   - On dismount or `EndPlay`, restores player mesh visibility, movement mode (`MOVE_Falling` / `MOVE_Walking`), camera profile, and destroys transient visual actors cleanly.

### Case Study: Making `DragonMounts` 100% Conflict-Free with RuneSchema

Standalone `DragonMounts_0.8.5` had to override **four** vanilla game packages in its `.pak`/`.utoc` because it ran without a runtime loader:

| Hard override in standalone `DragonMounts_0.8.5` | Why it broke compatibility | Conflict-free RuneSchema replacement |
| --- | --- | --- |
| `/Game/UI/InGameMenus/TopNavScreens/WBP_SpellBookScreen` | Overwrote the entire Spellbook widget Blueprint; breaks on UI updates and conflicts with any other UI or mount mod. | **`mounts/` (`Categories` / `CategoryHeader`)** injects all 4 dragon `MountListsData` rows at runtime into `WBP_SpellBookScreen_C`. **Delete the override from the PAK.** |
| `/Game/Gameplay/Items/LootDropTables/DT_LootDropTable` | Overwrote all 137 vanilla loot tables just to add 1% Red &amp; Black Dragon drops. | **`raw/` (`$Append`)** appends `ITEM_MountUnlock_RedDragon` and `ITEM_MountUnlock_BlackDragon` to `Dragon_Lesser_Red`, `Dragon_Lesser_Red_UmS_MQ`, and `SW_Raid_Dragon_Lesser_Black` non-destructively. |
| `/DowdunReach/Gameplay/Items/LootDropTables/DT_LootDropTable_DowdunReach` | Overwrote all 27 Dowdun Reach loot tables just to add a 1% Blue Dragon drop. | **`raw/` (`$Append`)** appends `ITEM_MountUnlock_BlueDragon` to `Dragon_Lesser_Blue` non-destructively. |
| `/Game/UI/JournalData/JOURNAL_SC_Know_People` | Overwrote the People journal subcategory asset just to append Hannibus. | **`journal/`** registers `JOURNAL_Know_People_Hannibus` into the People subcategory at runtime. |

#### Complete conflict-free `mounts/10-dragon-mounts.jsonc`

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json",
  "Mounts": {
    "/DragonMounts/DA_Mount_GreenDragon.DA_Mount_GreenDragon": {
      "MountType": "Mount.Type.GreenDragon",
      "CategoryHeader": "Green Dragon",
      "LockedIcon": "/DragonMounts/T_Mount_GreenDragon_Locked.T_Mount_GreenDragon_Locked"
    },
    "/DragonMounts/DA_Mount_BlueDragon.DA_Mount_BlueDragon": {
      "MountType": "Mount.Type.BlueDragon",
      "CategoryHeader": "Blue Dragon",
      "LockedIcon": "/DragonMounts/T_Mount_BlueDragon_Locked.T_Mount_BlueDragon_Locked",
      "UnlockerItem": "/DragonMounts/Items/ITEM_MountUnlock_BlueDragon.ITEM_MountUnlock_BlueDragon"
    },
    "/DragonMounts/DA_Mount_RedDragon.DA_Mount_RedDragon": {
      "MountType": "Mount.Type.RedDragon",
      "CategoryHeader": "Red Dragon",
      "LockedIcon": "/DragonMounts/T_Mount_RedDragon_Locked.T_Mount_RedDragon_Locked",
      "UnlockerItem": "/DragonMounts/Items/ITEM_MountUnlock_RedDragon.ITEM_MountUnlock_RedDragon"
    },
    "/DragonMounts/DA_Mount_BlackDragon.DA_Mount_BlackDragon": {
      "MountType": "Mount.Type.BlackDragon",
      "CategoryHeader": "Black Dragon",
      "LockedIcon": "/DragonMounts/T_Mount_BlackDragon_Locked.T_Mount_BlackDragon_Locked",
      "UnlockerItem": "/DragonMounts/Items/ITEM_MountUnlock_BlackDragon.ITEM_MountUnlock_BlackDragon"
    }
  },
  "PlayerComponents": [
    {
      "Class": "/DragonMountRuntime/BP_DragonMountRuntime.BP_DragonMountRuntime_C",
      "Client": true,
      "Server": true
    },
    {
      "Class": "/DragonMountRuntime/BP_DragonFlightWind.BP_DragonFlightWind_C",
      "Client": true,
      "Server": false
    }
  ]
}
```

#### Non-destructive dragon loot drops (`raw/10-dragon-loot.jsonc`)

```jsonc
{
  "/DowdunReach/Gameplay/Items/LootDropTables/DT_LootDropTable_DowdunReach": {
    "Dragon_Lesser_Blue": {
      "$Append": {
        "TableItemSets": [
          {
            "GuaranteedDrop": false,
            "DropChance": 0.01,
            "Items": [
              {
                "ItemData": "/DragonMounts/Items/ITEM_MountUnlock_BlueDragon.ITEM_MountUnlock_BlueDragon",
                "Weight": 1,
                "MinimumDrop": 1,
                "MaximumDrop": 1
              }
            ]
          }
        ]
      }
    }
  },
  "/Game/Gameplay/Items/LootDropTables/DT_LootDropTable": {
    "Dragon_Lesser_Red": {
      "$Append": {
        "TableItemSets": [
          {
            "GuaranteedDrop": false,
            "DropChance": 0.01,
            "Items": [
              {
                "ItemData": "/DragonMounts/Items/ITEM_MountUnlock_RedDragon.ITEM_MountUnlock_RedDragon",
                "Weight": 1,
                "MinimumDrop": 1,
                "MaximumDrop": 1
              }
            ]
          }
        ]
      }
    },
    "SW_Raid_Dragon_Lesser_Black": {
      "$Append": {
        "TableItemSets": [
          {
            "GuaranteedDrop": false,
            "DropChance": 0.01,
            "Items": [
              {
                "ItemData": "/DragonMounts/Items/ITEM_MountUnlock_BlackDragon.ITEM_MountUnlock_BlackDragon",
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

For most flying or custom-creature mounts (such as adding a single flying dragon without writing custom C++ stubs or Blueprint flight/RPC components), `RuneSchema.RegistryBridge` (`RuneSchemaMountBridge_P.{pak,utoc,ucas}`) ships `BP_RuneSchemaMountActor` and `BPC_RuneSchemaMountBridge` out of the box. Declare `"VisualRig"` (`SkeletalMesh`, optional `AnimBP`, `SaddleMesh`, `RiderSocket`, `Scale`, `MeshOffset`) and `"Flight"` (`MaxFlySpeed`, `BoostMultiplier`, `AscendSpeed`, `DescendSpeed`, `MaxBankRoll`, `HoverAllowed`) on any `NewMounts` or `Mounts` entry; your `AnimBP` can read `FlightSpeed`, `ForwardSpeed`, `VerticalSpeed`, `ClimbPitch`, `BankRoll`, `FlightMode`, `bGrounded`, `bBoosting`, and `bHovering` directly off its owning `BP_RuneSchemaMountActor`.

---

## Pre-Release Compatibility &amp; Testing Checklist

- **Zero vanilla package overrides:** Run `retoc list` / `UnrealPak -List` on your `.utoc` and `.pak` before release and verify **no** files start with `RSDragonwilds/Content/UI/` or `RSDragonwilds/Content/Gameplay/`.
- **Enable `[loaderLogging] mounts = true`** in `RuneSchema/settings/settings.ini` and check `RuneSchema.log` for:
  - `[MOUNTS][NEW]` or `[MOUNTS][COOKED] ... registered with AssetManager`
  - `[MOUNTS][UI] Injected N custom MountListsData categories into WBP_SpellBookScreen_C`
  - `[PAK-MOUNT][GAMEPLAY-TAGS] ... staged in RuneSchema.RegistryBridge co-pak trio`
- **Verify Spellbook &amp; Summoning:** Open the Spellbook (`K` -> **Mounts** tab), confirm locked/unlocked icon states, equip the mount, cast **Summon Mount**, and verify materials, rider socket alignment, audio, and dismount cleanup.
- **Verify Save Cleanup &amp; RSSaves Restore:** Equip and unlock your custom mount, save, temporarily disable your mod, load the character (confirming clean fallback to the default Terrorbird with no load error), then re-enable your mod and confirm RSSaves restores both the unlock and equipped mount automatically.
