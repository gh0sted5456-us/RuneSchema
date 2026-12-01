---
hide:
  - toc
---

<section class="rs-page-hero" aria-labelledby="players-title">
  <span class="rs-badge">Players &amp; Community</span>
  <h1 id="players-title">Play with mods</h1>
  <p class="rs-hub-lead">Install RuneSchema once, add compatible mods in their own folders, and use Helpy's in-game overlay to browse items, manage load order, and protect your saves — no JSON editing or PAK cooking required.</p>
  <div class="rs-actions">
    <a class="md-button md-button--primary" href="../INSTALLATION/">Install or update <span aria-hidden="true">→</span></a>
    <a class="md-button" href="../CURRENT-RELEASE/">Downloads &amp; channels</a>
    <a class="md-button" href="../experimental/VORTEX-INSTALLATION/">Vortex &amp; Proton</a>
  </div>
</section>

## Start here

<div class="rs-hub-links">
  <a href="../CURRENT-RELEASE/">Downloads &amp; release channels<small>Compare Main (0.9.0.7), Pre-release (0.9.0.8), Experimental (0.9.0.9 · UE4SS v4.0.0+), and Stable (0.8.0.3).</small></a>
  <a href="../INSTALLATION/">Install or update RuneSchema<small>Platform paths for Steam, Epic, Xbox Game Pass (WinGDK), Dedicated Server, and Linux/Proton.</small></a>
  <a href="manage-mods/">Manage mods &amp; load order<small>Enable, disable, and order add-ons with <code>runeschema.txt</code> and Helpy.</small></a>
  <a href="../SAFE-SAVE-AND-LEDGER/">Save safety &amp; mod removal<small>Backups, verified cleanup, and why turning off a mod matters.</small></a>
</div>

## Helpy companion &amp; overlay

Press **F2** in-game to open Helpy's native overlay (or launch its standalone desktop window from the system tray):

<div class="rs-hub-links">
  <a href="../HELPY-STANDALONE/">Desktop, overlay, FPS &amp; Quick Settings<small>Presentation modes, shortcuts, FPS overlay, and performance tuning.</small></a>
  <a href="../MOD-MENU-2-AND-HUD/">Mod Menu 2 &amp; HUD layout<small>Configure mod settings, minimap, coordinates, and startup intro HUD.</small></a>
  <a href="../HELPY-WIKI/">Dragonwilds Wiki &amp; Browser<small>Open the Dragonwilds Wiki or optional ad-blocked browser inside Helpy.</small></a>
  <a href="../GRAND-EXCHANGE/">Grand Exchange &amp; Achievements<small>Companion workspace integration and community Mod Achievements.</small></a>
  <a href="../MOD-ACHIEVEMENTS/">Mod achievements &amp; Gamer Points<small>Track enrolled mod achievements with native unlock HUD reveals.</small></a>
  <a href="../HELPY-MAP-TRAVEL/">Map travel &amp; inventory tools<small>World atlas zones, Dragon Gates, profiles, and inventory marks.</small></a>
  <a href="../HELPY-ICON-CACHE/">Icons, profiles &amp; cache bundles<small>Source-scoped icon cache, per-page loading, and shareable cache bundles.</small></a>
</div>

## Before you change a mod list

Back up any character or world you care about before adding or removing gameplay
mods. Content can be stored in either a character or world save, and disabling
a mod does not automatically reverse its changes.

- Enable or disable **RuneSchema itself** in UE4SS `Mods/mods.txt` (`RuneSchema : 1`).
- Enable, disable, or reorder **individual add-ons** in `RuneSchema/mods/runeschema.txt`.
- Adjust framework preferences in `RuneSchema/settings/settings.ini` ([Settings & AppData](../SETTINGS-INI.md)) and bundled plugins in `RuneSchema/settings/plugins.txt` ([Runtime folders](../RUNTIME-LAYOUT.md)).

## Troubleshooting &amp; compatibility

<div class="rs-hub-links">
  <a href="../TROUBLESHOOTING/">Troubleshooting guide<small>Start with the first failed loading step in <code>UE4SS.log</code>.</small></a>
  <a href="../ERROR-CODES/">Diagnostic Code Explorer<small>Search 349 warning, error, and bridge codes with exact fixes.</small></a>
  <a href="../COMPATIBILITY/">Platforms, Game Pass &amp; co-op<small>Storefront differences, multiplayer parity, and game-update checklist.</small></a>
  <a href="../HELPY-BUG-REPORTS/">Report a bug<small>Gather clean logs, versions, and diagnostic codes before posting.</small></a>
</div>
