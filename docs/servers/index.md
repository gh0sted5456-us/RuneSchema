---
hide:
  - toc
---

<section class="rs-page-hero" aria-labelledby="servers-title">
  <span class="rs-badge">Dedicated Servers &amp; Co-op Hosts</span>
  <h1 id="servers-title">Run a RuneSchema server</h1>
  <p class="rs-hub-lead">Deploy RuneSchema on Windows dedicated hosts, keep client and server mod lists aligned, manage world saves safely, and configure optional server bridges and Helpy admin access.</p>
  <div class="rs-actions">
    <a class="md-button md-button--primary" href="dedicated-setup/">Dedicated server setup <span aria-hidden="true">→</span></a>
    <a class="md-button" href="mod-parity/">Client &amp; server parity</a>
    <a class="md-button" href="../experimental/SERVER-CONTROL/">0.9.0.9 Server control</a>
  </div>
</section>

## Server administration guides

<div class="rs-hub-links">
  <a href="dedicated-setup/">Dedicated server setup<small>Install stock UE4SS and RuneSchema in <code>Win64/ue4ss/Mods/</code> and verify startup.</small></a>
  <a href="helpy-desktop/">Helpy on the server desktop<small>Stage offline server settings and inspect live diagnostics on interactive hosts.</small></a>
  <a href="mod-parity/">Client &amp; server mod parity<small>Know which gameplay mods must match and which client assets are visual-only.</small></a>
  <a href="save-maintenance/">World save maintenance<small>Back up <code>RSDragonwilds/Saved/SaveGames</code> before changing persistent content.</small></a>
  <a href="../PRESENTATION-TRANSPORT/">Presentation transport &amp; bridges<small>How network bridge messages and optional plugins work across host and clients.</small></a>
  <a href="../BRIDGE-DIAGNOSTICS/">Bridge diagnostics<small>Trace registration mismatches, dropped messages, and connection issues.</small></a>
</div>

## A reliable first run

1. **Install RuneSchema and gameplay mods on the host** using the standard
   `Win64/ue4ss/Mods/RuneSchema/` path (same unified binary as Steam/Epic).
2. **Distribute matching PAKs and presentation files to players** before they
   join — RuneSchema does not auto-download mod files to connecting clients.
3. **Back up world and character saves** (`RSDragonwilds/Saved/SaveGames`)
   before modifying an active mod list.
4. **Verify `UE4SS.log`**, then test one client joining, using modded items or
   stations, disconnecting, and rejoining.

## Dedicated server vs. co-op host

A co-op host is also a live client and can render presentation components that a
headless dedicated server does not. See
[Platforms & multiplayer compatibility](../COMPATIBILITY.md) for storefront and
co-op rules, and the [Experimental Servers & access area](../experimental/SERVER-MOD-LIST.md)
for live server mod comparison, world PINs, Settings Menu PIN authorization, and
Item Delivery.
