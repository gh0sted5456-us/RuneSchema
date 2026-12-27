# RuneSchema 1.0.7.2

## Changes since 1.0.7

- **Unhindered first-try character entry, complete save-schema cleanup & manual-only recovery (`SaveCleanup`, `CharacterEntryRecovery`, `NativePersistenceRecovery`, `RSSaves`, `Helpy`):**
  - Eliminated the multi-attempt refusal / loadout-stripping retry loop (`AcceptPlayerState` / `LoadoutRetry`) and ensured `dom.PersistenceStrictMode = 0` applies reliably even without a local world context, so characters enter smoothly on the first try with no reject message and without stripping valid worn armor, skills, or progress.
  - Expanded character save cleanup across every remaining persistence field audited against Dominion's loader: `BuildingsUnlocked`/`BuildingPiecesNew`/`BuildingsFavourited`, dangling `Loadout` `PlayerInventoryItemIndex` refs, item `MagicalHeldEquipmentEffect`/`PhysicalHeldEquipmentEffect` (stripping only the missing effect while keeping valid armor/weapons intact), `Sustenance.FoodBuffPersistenceId`, `Hydration.DrinkBuffPersistenceId`, `Food`/`Potions` buffs & cooldowns, `UtilityMagic.Cooldowns[].Spell`, and `QuestTrackedMain`/`QuestTrackedTask`, plus live pre-cleanup refresh for Prayers, Gods, Skills, and EquipmentEffects.
  - Fixed two ways a removed building mod could still empty a base. Dedicated servers and hosted co-op listen servers now run the world preflight on their own local SPUD world load (previously skipped because `USpudSubsystem::LoadGame` sets `bClientLoadingListen` to append `?Listen`), and one broken building mod no longer switches the check off for the rest of the base; it is named in the log as `[SAVE-CLEANUP][BUILDINGS][BROKEN-MOD]`.
  - Disabled automatic re-injection of removed items, skills, unlocks, and world buildings on load (fixing the `MountsUnlockedList` retention mismatch as well): removed mod records are cleanly archived in RSSaves / Recovery Vault and only restored when you explicitly click **Restore** in Helpy > Vault > Recovery.
  - Fixed the save-file cleanup pass removing `BuildingsUnlocked`, `BuildingPiecesNew` and `BuildingsFavourited` records of installed building mods on world entry. Both character cleanup passes now add the building loader's verified IDs first; if they cannot be verified, building cleanup is skipped and logged as `[SAVE-CLEANUP][BUILDINGS][DEFERRED]`.
- **Prayer & God Save Cleanup, RSSaves Restore & Progress Retention (`SaveCleanup`, `SaveRegistrySnapshot`, `ProgressRetention`):**
  - Added certified Prayer (`PrayerDataSubsystem`) and God (`GodDataSubsystem`) cleanup covering `GameProgress.Progress.PrayersUnlocked`, `GameProgress.Prayer.EquippedPrayer`, `GameProgress.Prayer.ActivePrayer` (resetting `ActivePrayerRemainingTime = 0`), `GameProgress.Prayer.SelectedPrayers`, and `GameProgress.Prayer.AlignedGod`, preventing `Unknown id in PrayersUnlocked entry` / `Failed to apply player state` character rejections when prayer mods are removed.
  - Added RSSaves kept-progress preservation and automatic restoration for `PrayersUnlocked`, `EquippedPrayer`, `SelectedPrayers`, and `AlignedGod` when a prayer or god mod returns, and hardened `ProgressRetention.h` so removed prayers are never re-injected from `RSSaves.sqlite3`.
- **Native Prayer & God Registry Enrollment + `SkillPerkModule_Prayer` (`DragonWildsDataRegistrar`, `CookedPakRegistryManifest`, `SkillDefinitions`):**
  - Enrolled `PrayerDataAsset -> PrayerDataSubsystem` and `GodDataAsset -> GodDataSubsystem` in `RegistryBindings[]` (full `PersistenceIDToDataMap`, `InternalNameToDataMap`, `NetIdToData`, `DataToNetIdMap`, and multiplayer `NetworkIdentitySync`), and added `"Prayers"` and `"Gods"` lanes to `NativeRegistries`.
  - Added `Perks[].Prayer` (`SkillPerkModule_Prayer`) to `skills` and automatic `OwningPerk` back-linking for both JSON and cooked skill perks.
- **Full JSON Prayer Loader (`mods/<Mod>/prayers/*.json(c)`):**
  - Added `DragonWildsPrayerLoader` (`PrayerDefinitions.h`, `PrayerRuntime.h`) supporting `NewPrayers`, `Prayers` (overrides), `NewGods`, `Gods` (overrides), `AssociatedGod` (Basic vs God prayers), `GameplayEffect`, `ActivatePrayerAbility`, `PointsCost`, `Order`, `EffectsDescriptionFormatArguments`, and auto-generated `Unlock` skill perks.
- **Region-reveal `noexcept` crash fix (`RegionRevealGuard` & `PlayerControlRecovery`):**
  - Fixed the `0x40000015` (`std::terminate`) crash in `RegionRevealGuard::Detail::IsLocalFogComponent` when a fog component owner lacks a `Controller` property (e.g., remote `BP_PlayerController_C` on a Listen Server or `BP_PlayerState_C` during tutorials) by checking `GetPropertyByName` inside `try/catch`, and hardened the matching `noexcept` `GetObjectRef` sites in `PlayerControlRecovery`.

## Credits

- **Maxxfilth (SnackPacks)** — for finding the `RegionRevealGuard::IsLocalFogComponent` `noexcept` crash hole, the Prayer save-cleanup hole, the late Lua-mod registration edge case, the installed building-mod unlock/favorite cleanup bug (PR #7), and the dedicated-server/listen-flag & broken-mod base-wipe bugs (PR #8), providing root-cause analysis and reproduction logs, and contributing the patches and test coverage.

## Updating

Close Dragonwilds and exit Helpy, and stop dedicated servers before updating. Back up character and world saves, settings, activation keys, and add-ons. Update clients and servers together using `1.0.7.2` while keeping your matching UE4SS v4.0.0+ installation.
