# Documentation map

Everything in the RuneSchema documentation organized by role. Start with your
role hub or search directly; use the loader reference and JSON schemas when you
need exact field names.

For upcoming **1.0 pre-release** features (UE4SS v4.0.0+, bundled RSSaves,
`skills` / `spells` / `regions` loaders, Bink `.bk2` videos, Vortex FOMOD, and Linux/Proton tooling), see the
[1.0 Pre-release hub](experimental/index.md) and
[pending changelog](experimental/PRE-RELEASE.md).

## Players: install, play &amp; manage

1. [Player hub](users/index.md)
2. [Downloads &amp; release channels](CURRENT-RELEASE.md)
3. [Install or update RuneSchema](INSTALLATION.md) · [Vortex &amp; FOMOD](experimental/VORTEX-INSTALLATION.md)
4. [Runtime folders &amp; AppData layout](RUNTIME-LAYOUT.md) · [Settings &amp; `settings.ini`](SETTINGS-INI.md)
5. [Manage enabled mods &amp; load order](users/manage-mods.md)
6. [Helpy desktop, overlay &amp; settings](HELPY-STANDALONE.md)
   - [Mod Menu 2 &amp; HUD layout](MOD-MENU-2-AND-HUD.md)
   - [Dragonwilds Wiki](HELPY-WIKI.md) · [Web browser](HELPY-BROWSER.md)
   - [Grand Exchange integration](GRAND-EXCHANGE.md) · [Mod achievements](MOD-ACHIEVEMENTS.md)
   - [Workspaces &amp; mappings](HELPY-SCHEMA-WORKSPACES.md) · [Profiles](HELPY-PROFILES.md)
   - [Inventory marks](HELPY-INVENTORY-EXTENSIONS.md) · [Cart recipients](HELPY-CART-RECIPIENTS.md) · [Map travel](HELPY-MAP-TRAVEL.md)
   - [Icons &amp; cache](HELPY-ICON-CACHE.md) · [Shared cache bundles](CACHE-BUNDLES.md)
7. [Save safety &amp; ledger](SAFE-SAVE-AND-LEDGER.md)
8. [Platforms, Game Pass, Proton &amp; co-op](COMPATIBILITY.md)
9. [Troubleshooting](TROUBLESHOOTING.md) · [Diagnostic Code Explorer](ERROR-CODES.md) · [Report a bug](HELPY-BUG-REPORTS.md)

## Creators: author &amp; package mods

### Worked tutorials (export to packaged mod)

1. [Inspect an FModel export](modders/fmodel-to-mod.md)
2. [Increase chest capacity](modders/bigger-chests.md) or [expand inventory pages](modders/bigger-inventory.md)
3. [Add a creature loot drop](modders/creature-drops.md)
4. [Patch a cooked item](modders/cooked-item-patches.md) or [clone an item variant](modders/item-clones.md)
5. [Understand `$Append`, `$Match`, and `$Patch`](modders/append-and-targeted-patches.md)
6. [Build quests &amp; Quest Boards](modders/quests-and-questboards.md) · [Craftable quest scrolls](QUEST-SCROLLS.md) · [Quest alternatives &amp; NPC equipment](QUEST-ALTERNATIVES-AND-NPC-EQUIPMENT.md)
7. [Add Utility Magic spells](modders/utility-spells.md) · [Build custom skills &amp; perks](modders/custom-skills.md) · [Create custom regions &amp; maps](modders/custom-regions.md) · [Add Bink (`.bk2`) videos &amp; movies](modders/bink-videos.md)
8. [Build an offline Helpy cache from PAKs](modders/offline-helpy-cache.md)
9. [Test &amp; package your mod](modders/testing-and-compatibility.md) · [Mod packaging guide](MOD-PACKAGING.md)

### Cooked content, loaders &amp; tooling

1. [Creator hub](modders/index.md) · [Your first mod](AUTHORING-GUIDE.md) · [First cooked item](modders/first-cooked-item.md)
2. [Interactive loader folder guide](LOADER-WALKTHROUGHS.md) · [30 JSON schemas](SCHEMAS.md) · [Examples](EXAMPLES.md)
3. [PAKs &amp; mounting](PAK-CONTENT-GUIDE.md)
4. [Weapons, ranged attacks &amp; magic](WEAPONS-AND-ITEMS.md) · [Custom armor](CUSTOM-ARMOR.md)
5. [Stations &amp; recipes](STATIONS-AND-RECIPES.md) · [Recipe discovery](RECIPE-DISCOVERY.md) · [Recipe station inspection](HELPY-RECIPE-STATIONS.md)
6. [Cooked registry declarations](COOKED-PAK-REGISTRY-MANIFEST.md) · [Native data families](COOKED-NATIVE-DATA-FAMILIES.md) · [Large registry shards](COOKED-REGISTRY-SHARDS.md) · [Shared registry bridge PAK](SHARED-REGISTRY-BRIDGE-PAK.md) · [Cooked repair-item boundary](COOKED-REPAIR-KIT.md)
7. [Blueprint &amp; Lua companions](PSEUDO-LOADERS.md) · [UE4SS Lua companions](UE4SS-LUA-COMPANIONS.md) · [Summoning authority bridge](SUMMONING-AUTHORITY-BRIDGE.md)
8. [Guided Helpy authoring tools](ADVANCED-AUTHORING-TOOLS.md)

## Servers: host &amp; maintain

1. [Server hub](servers/index.md)
2. [Dedicated-server setup](servers/dedicated-setup.md) · [Helpy on the server desktop](servers/helpy-desktop.md)
3. [Client &amp; server mod parity](servers/mod-parity.md)
4. [World save maintenance](servers/save-maintenance.md)
5. [Optional bridges](OPTIONAL-BRIDGES.md) · [Presentation transport](PRESENTATION-TRANSPORT.md) · [Bridge diagnostics](BRIDGE-DIAGNOSTICS.md)

## Reference, releases &amp; project policy

- [Ask RuneSchema (FAQ answerer)](ASK-RUNESCHEMA.md)
- [Diagnostic Code Explorer](ERROR-CODES.md)
- [All 25 loader references](LOADER-WALKTHROUGHS.md#open-the-detailed-loader-reference) and [JSON schema directory](SCHEMAS.md)
- [Cache ownership &amp; paths](HELPY-CACHE-OWNERSHIP.md) · [Character copies](CHARACTER-EDITOR-NATIVE.md) · [Combat fallback switches](COMBAT-FALLBACK-SETTINGS.md)
- [About RuneSchema &amp; package reference for Nexus/CurseForge](MOD-HOSTS-AND-GETTING-STARTED.md)
- Releases: [0.9.0.8](RELEASE-0.9.0.8.md) · [0.9.0.7HF](RELEASE-0.9.0.7HF.md) · [0.9.0.7](RELEASE-0.9.0.7.md) · [0.8.0.3](RELEASE-0.8.0.3.md) ([changelog](CHANGELOG-0.8.0.3.md)) · [0.8.0.2](RELEASE-0.8.0.2.md) · [0.8.0.1](RELEASE-0.8.0.1.md) · [0.8.0.0](RELEASE-0.8.0.0.md) · [Development history](ALPHA-CHANGELOG.md)
- [Documentation channels &amp; promotion](DOCUMENTATION-CHANNELS.md) · [Licensing &amp; ownership](LICENSING.md)

These pages describe supported public interfaces. Internal research notes,
private build logs, and unreleased proposals are excluded from public guides.
