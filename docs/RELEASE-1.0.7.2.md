# RuneSchema 1.0.7.2

## Changes since 1.0.7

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

- **Maxxfilth** — for finding the `RegionRevealGuard::IsLocalFogComponent` `noexcept` crash hole and providing the root-cause analysis and patch.
- **SnackPacks** — for finding the Prayer save-cleanup and late Lua-mod registration holes, providing reproduction logs, and contributing part of the patches and test coverage.

## Updating

Close Dragonwilds and exit Helpy, and stop dedicated servers before updating. Back up character and world saves, settings, activation keys, and add-ons. Update clients and servers together using `1.0.7.2` while keeping your matching UE4SS v4.0.0+ installation.
