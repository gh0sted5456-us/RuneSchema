# RuneSchema 1.0.2

[Download 1.0.2](https://github.com/gh0sted5456-us/RuneSchema/releases/tag/v1.0.2) · [Installation](INSTALLATION.md) · [Vortex](VORTEX-INSTALLATION.md)

## Updating from 1.0.1

Close Dragonwilds and Helpy and stop the dedicated server. Back up saves and each profile's RuneSchema folder. Update the complete runtime on clients and server together. Keep your add-ons, settings, keys and server data. UE4SS 4.0.0 or newer is required separately.

Private testers who see **1.0.3** on an earlier build should install **1.0.2** manually. The public version number is lower, so an automatic updater may skip it.

## Dedicated servers

- Each installation stores RuneSchema state and RSSaves in `RuneSchema/server`. Native world saves stay in the game's Saved folder. [Configure a redirected Saved directory](servers/dedicated-setup.md#redirected-native-saves) for launchers with multiple profiles. Back up any legacy server data in AppData. It is not imported automatically.
- Startup skips empty generated GameplayTags companions. Real registries and legacy inventory data still load. The server can reuse an unchanged identity manifest after checking live IDs.
- The server supplies registry order before entry. Native welcome checks now cover current Steam, Game Pass and server builds. [Compatibility checks](COMPATIBILITY.md#native-registry-welcome-compatibility) stay specific to each platform.
- Clients skip reordering if the server reports a different RuneSchema release or omits its build. Before map load, the client verifies asset classes and ID assignments, including client-only entries. A failed post-alignment audit triggers rollback and stops the join.
- Bulk transfers leave room for short messages on other channels. Uploads and subscriptions have separate limits. Ordering within each channel is preserved.
- Routine traffic summaries go to `RuneSchema.log`. The console still reports large frame gaps. [Read the timing counters](COMPATIBILITY.md#reading-a-slow-server-session) to distinguish slow bridge work from a gap between engine callbacks.
- The [building material policy](BUILDING-WORLD-POLICIES.md#dedicated-building-material-scope) now covers the server's native placement call. Each request uses that world's recipe. Normal authority, collision and support checks still apply.

## Helpy and saves

- [World map](HELPY-STANDALONE.md#stable-world-map-and-selectable-zones) keeps the normal artwork when new regions appear. Choose an external zone from the dropdown.
- [Home Quick Actions](HELPY-STANDALONE.md#home-quick-actions-and-save-recovery) groups common switches and keeps all quick settings available.
- Helpy can read server metadata without consuming pending catalog search results.
- An interrupted delivery keeps the cart for review. When a saved Quick Send recipient is missing, choose a recipient explicitly.
- RSSaves preserves a valid current waypoint, including a zero reset. Recovery uses a valid XYZ vector from the same character when needed.
- Mount unlocks require a confirmed locked state. An unreadable ownership result no longer triggers repeated unlock attempts.

See the [1.0.1 notes](RELEASE-1.0.1.md) for the previous release.

## Join crash investigation

The cause of reported crashes during dedicated-server entry remains unconfirmed. If a join fails, keep the client and server RuneSchema logs from that session, the native game log and the crash report. Compare the build, planned changes and verification result before attributing the failure to a mod-version warning.
