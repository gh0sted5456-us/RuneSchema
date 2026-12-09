<p align="center">
  <img src="docs/assets/images/runeschema-wordmark-stacked.png" alt="RuneSchema" width="460">
</p>

# RuneSchema

A shared runtime modding framework for **RuneScape: Dragonwilds**.

RuneSchema connects JSON/JSONC definitions, cooked Unreal PAK content, and
supported Lua/Blueprint companions across **Steam, Epic, Xbox Game Pass,
Dedicated Servers, and Linux/Proton**. Its built-in **Helpy** companion provides
a native in-game overlay (and optional desktop window) with item browsing,
per-page icon caching, mod management, save recovery, world map travel, and
live diagnostics.

**[Documentation Website](https://gh0sted5456-us.github.io/RuneSchema/)** ·
**[Releases & Downloads](https://github.com/gh0sted5456-us/RuneSchema/releases)** ·
**[1.0 Release Notes](docs/RELEASE-1.0.md)** ·
**[Report a Bug](https://github.com/gh0sted5456-us/RuneSchema/issues/new/choose)**

## Get started

| I want to… | Guide |
| --- | --- |
| Install RuneSchema & use Helpy | [Player Hub](https://gh0sted5456-us.github.io/RuneSchema/users/) and [Installation Guide](https://gh0sted5456-us.github.io/RuneSchema/INSTALLATION/) |
| Install with Vortex (Windows & Linux/Proton) | [Vortex & FOMOD Guide](https://gh0sted5456-us.github.io/RuneSchema/VORTEX-INSTALLATION/) |
| Create or adapt a mod | [Creator Hub](https://gh0sted5456-us.github.io/RuneSchema/modders/), [Loader Guide](https://gh0sted5456-us.github.io/RuneSchema/LOADER-WALKTHROUGHS/), and [JSON Schemas](https://gh0sted5456-us.github.io/RuneSchema/SCHEMAS/) |
| Run a dedicated server | [Server Hub](https://gh0sted5456-us.github.io/RuneSchema/servers/) and [Dedicated Setup](https://gh0sted5456-us.github.io/RuneSchema/servers/dedicated-setup/) |
| Look up a warning or error code | [Diagnostic Code Explorer](https://gh0sted5456-us.github.io/RuneSchema/ERROR-CODES/) and [Troubleshooting](https://gh0sted5456-us.github.io/RuneSchema/TROUBLESHOOTING/) |
| Compare channels & downloads | [Downloads & Release Channels](https://gh0sted5456-us.github.io/RuneSchema/CURRENT-RELEASE/) |

Use the **GitHub Releases** archives for installable packages. Source commits
on `main` or `experimental` can be newer than the latest published ZIP.
RuneSchema **1.0.0.J00003** on `main` and `experimental` requires **UE4SS v4.0.0 or newer**.

## Branch model & documentation channels

- **`main` (`1.0.0.J00003`)** — Promoted 1.0 runtime and normal documentation.
- **`experimental` (`1.0.0.J00003`)** — Same 1.0 baseline at promotion, with future
  work and explicitly marked previews in the [Experimental area](https://gh0sted5456-us.github.io/RuneSchema/experimental/).

See [Contributing](CONTRIBUTING.md) for source contributions and
[Documentation Channels](docs/DOCUMENTATION-CHANNELS.md) for guide promotion
rules. For bug reports, include your RuneSchema version, UE4SS version, game
platform, reproduction steps, and relevant diagnostic codes.

## Community & license

Developed and maintained by the **RSDW Modding Community**. See
[community credits](AUTHORS.md).

Copyright (c) 2026 RSDW Modding Community. Covered original code and
documentation are available under the [MIT License](LICENSE). See
[license scope](LICENSING.md) and [third-party notices](THIRD_PARTY_NOTICES.md).

PalSchema foundation by Okaetsu. UE4SS and other dependencies retain their
original copyright and license notices.
