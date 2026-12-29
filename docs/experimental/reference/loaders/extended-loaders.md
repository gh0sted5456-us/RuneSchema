---
channel: experimental
promote_to: SCHEMAS.md
---

# Native loaders & schemas (Experimental)

**Experimental.** RuneSchema's experimental branch adds **17 new native Dragonwilds loaders** (`prayers` plus 16 newly exposed native data families), **7 new `NativeRegistries` cooked PAK lanes** (36 total lanes), and **48 validated JSON schemas** (`43` generated loader schemas + `5` focused schemas).

All 17 loaders are reflection-verified against both Steam and Game Pass builds, zero-ticking at runtime, and automatically exposed in `settings.ini`, `ModFolderLayout`, the in-game ImGui loader panel, and `LoaderSchemas`.

## New native loaders

| Loader | Native coverage | Cooked PAK lane | Experimental schema |
| --- | --- | --- | --- |
| [`prayers`](prayers.md) | PrayerDataAsset, GodDataAsset & SkillPerkModule_Prayer unlocks | — | [prayers.schema.json](../../schemas/prayers.schema.json) |
| [`farming`](farming.md) | FarmPlantDataAsset, stages, compost, water, seeds & compost charges | `NativeRegistries.FarmPlants` | [farming.schema.json](../../schemas/farming.schema.json) |
| [`trees`](trees.md) | TreeData, TreeGrowStagesDataAsset & HeldTreeSeedData | — | [trees.schema.json](../../schemas/trees.schema.json) |
| [`loot`](loot.md) | Additive merges into LootDropTableRow, LootDropEnemyTableRow, LootItemSet & LootItemSetRoll | — | [loot.schema.json](../../schemas/loot.schema.json) |
| [`containers`](containers.md) | ContainerContentDataAsset liquid/fill definitions | — | [containers.schema.json](../../schemas/containers.schema.json) |
| [`perks`](perks.md) | Standalone SkillPerkData across all 9 SkillPerkModule_* classes for any skill | — | [perks.schema.json](../../schemas/perks.schema.json) |
| [`weaponeffects`](weaponeffects.md) | HeldEquipmentEffectData (automatically save-cleanup safe) | — | [weaponeffects.schema.json](../../schemas/weaponeffects.schema.json) |
| [`abilities`](abilities.md) | ModularAbilityData + deep-cloned AbilityModule_Static ModulePatches | — | [abilities.schema.json](../../schemas/abilities.schema.json) |
| [`followers`](followers.md) | FollowerDataAsset companion/familiar definitions | `NativeRegistries.Followers` | [followers.schema.json](../../schemas/followers.schema.json) |
| [`ai`](ai.md) | AIDataAsset & AIDataAssetSubsystem enrollment | `NativeRegistries.AIDataAssets` | [ai.schema.json](../../schemas/ai.schema.json) |
| [`weather`](weather.md) | WeatherProfileDataAsset & weather conditions | `NativeRegistries.WeatherProfiles` | [weather.schema.json](../../schemas/weather.schema.json) |
| [`notifications`](notifications.md) | NotificationDataAsset, icons, sounds & Bink video hooks | — | [notifications.schema.json](../../schemas/notifications.schema.json) |
| [`hooks`](hooks.md) | Declarative event triggers (OnWorldReady, OnRegionEntered, OnPlayerSpawned, etc.) | — | [hooks.schema.json](../../schemas/hooks.schema.json) |
| [`difficulty`](difficulty.md) | DifficultySettingsDataAsset & DifficultyDataSubsystem | `NativeRegistries.DifficultySettings` | [difficulty.schema.json](../../schemas/difficulty.schema.json) |
| [`emotes`](emotes.md) | EmoteDataAsset & animation montages | `NativeRegistries.Emotes` | [emotes.schema.json](../../schemas/emotes.schema.json) |
| [`statuseffects`](statuseffects.md) | StatusEffectDataAsset buffs, debuffs & UI metadata | `NativeRegistries.StatusEffects` | [statuseffects.schema.json](../../schemas/statuseffects.schema.json) |
| [`runecrafting`](runecrafting.md) | RunecraftingAltarDataAsset altar bindings | `NativeRegistries.Runecrafting` | [runecrafting.schema.json](../../schemas/runecrafting.schema.json) |

## Updated registry & cooked PAK schemas

- [registry.schema.json](../../schemas/registry.schema.json) — updated with 7 new `NativeRegistries` lanes: `AIDataAssets`, `DifficultySettings`, `Emotes`, `Followers`, `Runecrafting`, `StatusEffects`, and `WeatherProfiles` (36 lanes total).
- [cooked-registry.schema.json](../../schemas/cooked-registry.schema.json) — inherits all 36 `NativeRegistries` lanes via `$ref`.

## Promotion note

Once `experimental` is merged into `main`, every page above promotes to `docs/reference/loaders/<loader>.md`, all 48 schemas live at `https://gh0sted5456-us.github.io/RuneSchema/schemas/<loader>.schema.json`, and `docs/SCHEMAS.md`, `docs/LOADER-WALKTHROUGHS.md`, and `docs/COOKED-NATIVE-DATA-FAMILIES.md` reflect the full set automatically.
