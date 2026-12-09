# RuneSchema 1.0.1

**1.0.1** promotes the corrected 1.0 runtime to both `main` and `experimental`.
Use one matching package for Core, Helpy and bundled plugins. UE4SS v4.0.0 or
newer remains a separate prerequisite; this release does not replace its host.

## Changes since the promoted 1.0 baseline

- **Spell NEW badges:** preserve `Progress.SpellsNew` during automatic and
  explicit cleanup, including historical IDs absent from current registries.
  RSSaves can recover canonical kept badges without unlocking or equipping
  spells, changing radial slots or duplicating badges on reload.
- **Spell registry validation:** require complete utility and combat/ability
  registries before cleaning `SpellsUnlocked` or `SelectedSpells`.
- **Equipped mounts:** treat native `MountEquipped: "None"` as an empty selection;
  retire erroneous kept sentinel records without equipping anything, and allow
  verified kept mounts to restore into an empty selection.
- **Vortex:** select ChemBoy1 extension v1.3.2's **Root Folder** mod type
  (`runescapedragonwilds-root`) and include `RSDragonwilds/Content/Paks/~mods/.keep`.
  Existing installations marked Default should be changed to Root Folder.
- **Game Pass PC Direct Connect:** restore the native **Play → Online → Direct**
  tab, address/password/world-type controls and character-selection handoff.
  Both hooks register only in the Game Pass client source lane, before any
  signature scan. Steam/Epic, dedicated-server and unknown lanes skip them.
  Native online/account checks and server authentication remain in place.
- **Build distribution:** the pinned dependency archive now lives with 1.0.1,
  replacing the removed experimental dependency release.

Existing missing-building preflight, selected-save identity checks, server-order
sync, item-ID requirements limited to item operations and portable zlib registry
welcomes remain enabled. An unresolved mod piece must not erase unrelated valid
pieces or the vanilla platform. [Save safety](SAFE-SAVE-AND-LEDGER.md) describes
the supported cleanup boundary and recovery workflow.

RSSaves source, tests, examples and notice are tracked under
[`source/rssaves`](https://github.com/gh0sted5456-us/RuneSchema/tree/main/source/rssaves).
Keep its data and pre-cleanup backups when investigating earlier cleanup.

## Verification and limits

The badge fix passed a Steam world-entry, native save and full save/reload check
with all 44 reported historical IDs preserved. The equivalent Game Pass badge
cycle remains untested. The Game Pass Direct panel passed a cold-launch check,
native empty/valid address validation and Join Server → character selection;
Public servers still populate and Direct stays out of solo mode. No live
dedicated-server connection was completed during that Direct Connect test.

The release is checked with native regression, version, ABI, package/license,
Vortex and strict website checks. Automated fixtures do not certify every
third-party mod or save. Real Wine/Proton acceptance and the additional map
region's live boundary/artwork verification remain outstanding.

[Downloads](CURRENT-RELEASE.md) · [Install](INSTALLATION.md) ·
[Vortex](VORTEX-INSTALLATION.md) · [Platforms & multiplayer](COMPATIBILITY.md)
