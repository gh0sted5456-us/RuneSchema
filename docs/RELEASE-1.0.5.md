# RuneSchema 1.0.5

## Changes since 1.0.4

- **Custom islands load sooner.** RegionBridge prioritizes terrain near arriving players. Once a stable floor belongs to the requested level, the player can regain control while other scenery finishes loading.
- **Recover from a buried spawn.** Automatic recovery checks for a walkable floor up to 180 cm above the feet, verifies support over three samples and checks standing room before lifting the character.
- **Reset Ground Position.** Open the pause menu with **Esc** and press **Z** once to try a vertical correction of up to 64 cm at the same horizontal position. The host validates multiplayer requests. Hold **X** still performs the original reset.
- **Helpy travel.** The landing check waits for custom levels covering the requested destination to become visible. Arrival monitoring continues across native travel from the mainland.
- **Regional weather.** Region authors can supply cooked primary and alternative profiles, set a chance and minimum day, or keep weather actors placed in the level. Dynamic matches use authored weights. Unresolved regions no longer default to Brynmoor Swamp. The parser rejects the unsupported `snow` profile.
- **Honest Playthrough.** A compatible Settings Menu provider can restrict Vault operations, item delivery, teleportation and cheats individually. Hosts recheck queued requests. Providers with shortcut and startup support can also control how Helpy opens.

[Custom region guide](modders/custom-regions.md) · [Helpy access](SETTINGS-MENU-ACCESS.md)

## Installation

Use **one** ZIP. Choose the Vortex installer for a guided setup, the Steam or Game Pass manual package for drag-and-drop installation, or the standard ZIP for either client or a dedicated server. Manual packages go in the matching `ue4ss/Mods` directory.

Install the matching UE4SS 4.0.0 or newer separately. Close the game and Helpy, stop the server, and back up saves and the existing RuneSchema folder. Update the server and players together. Preserve your settings, activation keys, add-ons and server profiles.

The binaries are unsigned. Live multiplayer joins, custom weather and character reloads still need playtesting on 1.0.5.

[Download RuneSchema 1.0.5](https://github.com/gh0sted5456-us/RuneSchema/releases/tag/v1.0.5) · [Installation guide](INSTALLATION.md)
