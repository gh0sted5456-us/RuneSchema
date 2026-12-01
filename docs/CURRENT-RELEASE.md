# Downloads & release channels

Choose the channel that matches your UE4SS installation before updating. Always
keep `RuneSchema.dll`, `Helpy.exe`, and all bundled plugins from the **same**
package, and install stock UE4SS separately for your game store.

| Channel | Version | UE4SS requirement | Links |
| --- | --- | --- | --- |
| **Experimental (source)** | **0.9.0.9** *(unpublished)* | **UE4SS v4.0.0+** *(3.0.1 cannot load it)* | [Experimental changelog](experimental/PRE-RELEASE.md) · [Feature guides](experimental/index.md) |
| **Latest pre-release** | **0.9.0.8** *(Nov 26)* | UE4SS 3.0.1+ | [0.9.0.8 release notes](RELEASE-0.9.0.8.md) · [0.9.0.7HF hotfix](RELEASE-0.9.0.7HF.md) |
| **Main branch** | **0.9.0.7** *(Nov 23)* | UE4SS 3.0.1+ | [Source](https://github.com/gh0sted5456-us/RuneSchema/tree/main) · [0.9.0.7 consolidated notes](RELEASE-0.9.0.7.md) |
| **Published stable ZIP** | **0.8.0.3** *(Oct 28)* | UE4SS 3.0.1+ | [0.8.0.3 release notes](RELEASE-0.8.0.3.md) · [0.8.0.3 changelog](CHANGELOG-0.8.0.3.md) |

[Browse all GitHub Releases](https://github.com/gh0sted5456-us/RuneSchema/releases){ .md-button .md-button--primary }

!!! note "Source branches vs. installable ZIPs"
    GitHub source archives are for development only and do not contain compiled
    DLLs. Use an attached release package (or a local build) to install. Earlier
    published releases keep their original versions and files until a new stable
    release is published.

## What changed across channels

- **Experimental `0.9.0.9`** — Built against **UE4SS v4.0.0+**. Adds bundled
  [RSSaves](experimental/RSSAVES.md), the [`skills` loader](experimental/reference/loaders/skills.md),
  [world map additions](experimental/MAP-REGISTRY.md),
  [local automation channel](experimental/AUTOMATION-CHANNEL.md),
  unified Windows (Steam/Epic/Server + Game Pass WinGDK) & Linux/Proton
  [Vortex FOMOD installer](experimental/VORTEX-INSTALLATION.md), sticky startup
  intro HUD, and parallel per-page icon streaming.
- **Pre-release `0.9.0.8` & `0.9.0.7HF`** — Isolates broken registry
  declarations (`RS-RGST-016`) so one bad entry never hides the rest of a mod,
  protects refused character saves by default (`[SAVE-ENTRY][PLAYER-STATE][KEPT]`),
  and adds Settings Menu PIN → saved Helpy authorization.
- **Main `0.9.0.7`** — Consolidates the native Helpy in-game overlay, AppData
  storage layout (`Win64` / `WinGDK` / `Server`), `RuneSchema.Wiki`, optional
  Helpy browser, Grand Exchange workspace integration, Mod Menu 2, Mod
  Achievements, controller navigation, and Item Bay boolean search.
- **Published Stable `0.8.0.3`** — Selected-save cleanup, nested Lua discovery
  for Mod Menu, item-family improvements, FPS controls, and registry refinements.

## Before updating

Close Dragonwilds and choose **Exit Helpy** before replacing program files. Keep
your `mods/` folder, `runeschema.txt`, `settings/`, AppData profiles/caches,
and character/world backups intact. See [Installation](INSTALLATION.md) and
[Save safety](SAFE-SAVE-AND-LEDGER.md).

## Guides & release archive

- Role hubs: [Players](users/index.md) · [Creators](modders/index.md) · [Servers](servers/index.md) · [Experimental](experimental/index.md)
- Release notes: [0.9.0.8](RELEASE-0.9.0.8.md) · [0.9.0.7HF](RELEASE-0.9.0.7HF.md) · [0.9.0.7](RELEASE-0.9.0.7.md) · [0.8.0.3](RELEASE-0.8.0.3.md) · [0.8.0.2](RELEASE-0.8.0.2.md) · [0.8.0.1](RELEASE-0.8.0.1.md) · [0.8.0.0](RELEASE-0.8.0.0.md)

Each published release includes verification metadata and SHA-256 checksums.
Automated checks do not certify every third-party mod, platform, or damaged save.
