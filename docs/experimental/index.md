---
channel: experimental
hide:
  - toc
---

<section class="rs-page-hero rs-page-hero--experimental" aria-labelledby="exp-title">
  <span class="rs-badge rs-badge--amber">Pre-release Channel · 1.0 · UE4SS v4.0.0+</span>
  <h1 id="exp-title">RuneSchema 1.0 Pre-release</h1>
  <p class="rs-hub-lead">Upcoming 1.0 runtime features, creator APIs, and platform improvements from the <code>experimental</code> branch. Standard <code>0.9</code> guides remain on <code>main</code> until promoted.</p>
  <div class="rs-actions">
    <a class="md-button md-button--primary" href="PRE-RELEASE/">1.0 Changelog &amp; Status <span aria-hidden="true">→</span></a>
    <a class="md-button" href="INSTALLATION/">Install 1.0 Pre-release</a>
    <a class="md-button" href="VORTEX-INSTALLATION/">Vortex &amp; Proton</a>
  </div>
</section>

!!! warning "UE4SS v4.0.0+ requirement"
    RuneSchema **1.0 pre-release** builds require **UE4SS v4.0.0 or newer** —
    UE4SS 3.0.1 cannot load `main.dll`. Always pair `RuneSchema.dll`,
    `Helpy.exe`, and bundled plugins from the same package. See
    [UE4SS compatibility](INSTALLATION.md#ue4ss-build-identity-and-compatibility).

## Highlights in `1.0` Pre-release

<div class="rs-bento">
  <article class="rs-bento__card">
    <span class="rs-badge">Platforms & Installer</span>
    <h3>Unified Vortex FOMOD & Proton Hardening</h3>
    <p>One Vortex installer handles Windows (Steam / Epic / Server &amp; Xbox Game Pass WinGDK) plus Linux/Proton with uncompressed DLLs and <code>dwmapi.dll</code> override scripts.</p>
    <a href="VORTEX-INSTALLATION/">Vortex guide →</a> · <a href="COMPATIBILITY/">Wine &amp; Proton →</a>
  </article>
  <article class="rs-bento__card">
    <span class="rs-badge">Helpy & Overlay</span>
    <h3>Parallel Per-Page Icons & Sticky Intro HUD</h3>
    <p>Batch Unreal package prefetching, non-blocking disk dispatch, and automatic timeout recovery pull whole pages of icons smoothly alongside a sticky game intro HUD.</p>
    <a href="NATIVE-OVERLAY/">Native overlay →</a> · <a href="HELPY-SUPPORT/">Helpy guide →</a>
  </article>
  <article class="rs-bento__card">
    <span class="rs-badge">Saves & Continuity</span>
    <h3>Bundled RSSaves Plugin</h3>
    <p>J4SSaves 1.3.2 integrated directly as a RuneSchema plugin so removing skill or item mods preserves character progress until the mod returns.</p>
    <a href="RSSAVES/">RSSaves guide →</a> · <a href="SAVE-RECOVERY/">Save recovery →</a>
  </article>
  <article class="rs-bento__card">
    <span class="rs-badge">Creator APIs</span>
    <h3>Skills Loader, Map Registry & Automation</h3>
    <p>Enroll cooked custom skills with XP hooks, add custom world map areas/markers to Helpy, or connect local tooling over the opt-in automation channel.</p>
    <a href="reference/loaders/skills/">Skills loader →</a> · <a href="reference/loaders/spells/">Spells loader →</a> · <a href="MAP-REGISTRY/">World map API →</a>
  </article>
</div>

## Browse experimental guides by area

<div class="rs-hub-links">
  <a href="PRE-RELEASE/">Pre-release & pending changelog<small>Full 1.0 pre-release and 0.9 integration notes and testing status.</small></a>
  <a href="INSTALLATION/">Install, Vortex & Proton<small>UE4SS v4.0.0+ requirements, Win64 vs WinGDK paths, and Linux setup.</small></a>
  <a href="HELPY-SUPPORT/">Helpy, overlay & controllers<small>Native D3D11/D3D12/Vulkan overlay, controller navigation, and Character Sheet.</small></a>
  <a href="RSSAVES/">Saves & recovery<small>RSSaves, character/world snapshots, mod-owned saves, and Save Sync.</small></a>
  <a href="SERVER-CONTROL/">Servers, multiplayer & access<small>Server mod comparison, Settings Menu PIN access, Item Delivery, and world policies.</small></a>
  <a href="reference/loaders/skills/">Cooked content & new loaders<small>Skills loader, cooked table extensions, world components, and effect overrides.</small></a>
  <a href="SHARED-HUD/">Mod, HUD & plugin APIs<small>Shared HUD, map additions, local profiles, plugin server requests, and automation.</small></a>
  <a href="../DOCUMENTATION-CHANNELS/">Documentation channel rules<small>How experimental guides are authored, audited, and promoted to main.</small></a>
</div>
