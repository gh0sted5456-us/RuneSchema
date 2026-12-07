---
title: "RuneSchema · RuneScape: Dragonwilds Modding Framework"
hide:
  - navigation
  - toc
---

<div class="rs-home">

<section class="rs-hero" aria-labelledby="rs-home-title">
  <div class="rs-hero__content">
    <div class="rs-hero__eyebrow">
      <span class="rs-badge">RuneScape: Dragonwilds</span>
      <span class="rs-badge rs-badge--neutral">UE4SS Content Runtime</span>
    </div>
    <h1 id="rs-home-title">Your mods.<br><span class="rs-hero__accent">Your world.</span></h1>
    <p class="rs-hero__lead">A unified modding runtime and companion overlay for Dragonwilds. Load JSON definitions, cooked Unreal PAKs, and Lua companions cleanly across every platform.</p>
    <div class="rs-actions">
      <a class="md-button md-button--primary" href="INSTALLATION/">Install RuneSchema <span aria-hidden="true">→</span></a>
      <a class="md-button" href="experimental/VORTEX-INSTALLATION/">Vortex &amp; Proton</a>
      <a class="rs-text-link" href="MOD-HOSTS-AND-GETTING-STARTED/">What is RuneSchema? <span aria-hidden="true">↗</span></a>
    </div>
  </div>
  <div class="rs-hero__visual">
    <div class="rs-hero__wordmark-frame">
      <img src="assets/images/runeschema-wordmark-stacked.png" alt="RuneSchema logo" width="1024" height="341">
    </div>
    <div class="rs-hero__platforms" aria-label="Supported platforms">
      <span>Steam</span>
      <span>Epic</span>
      <span>Game Pass</span>
      <span>Dedicated Server</span>
      <span>Linux / Proton</span>
    </div>
  </div>
</section>

<section class="rs-stats" aria-label="Framework capabilities at a glance">
  <a class="rs-stat" href="LOADER-WALKTHROUGHS/">
    <span class="rs-stat__value">25</span>
    <span class="rs-stat__label">Specialized data loaders</span>
  </a>
  <a class="rs-stat" href="SCHEMAS/">
    <span class="rs-stat__value">30</span>
    <span class="rs-stat__label">Published JSON schemas</span>
  </a>
  <a class="rs-stat" href="ERROR-CODES/">
    <span class="rs-stat__value">349</span>
    <span class="rs-stat__label">Searchable diagnostic codes</span>
  </a>
  <a class="rs-stat" href="HELPY-STANDALONE/">
    <span class="rs-stat__value">Helpy</span>
    <span class="rs-stat__label">Native overlay &amp; desktop suite</span>
  </a>
</section>

<div class="rs-section-header">
  <h2>Release channels</h2>
  <p>Pick the channel matching your UE4SS installation.</p>
</div>
<div class="rs-channels" aria-label="Release channels">
  <a class="rs-channel" href="CURRENT-RELEASE/">
    <div class="rs-channel__top">
      <span class="rs-channel__ver">0.9</span>
      <span class="rs-badge rs-badge--ok">Main</span>
    </div>
    <p>Current <code>main</code> release line (UE4SS 3.0.1+) with the native Helpy overlay, Dragonwilds Wiki, Mod Menu 2, Achievements, registry isolation, and refused-save protection.</p>
    <span class="rs-channel__cta">0.9 downloads &amp; release notes →</span>
  </a>
  <a class="rs-channel rs-channel--featured" href="experimental/PRE-RELEASE/">
    <div class="rs-channel__top">
      <span class="rs-channel__ver">1.0</span>
      <span class="rs-badge rs-badge--amber">Pre-release</span>
    </div>
    <p>Built on <strong>UE4SS v4.0.0+</strong> with a shared Rust core (<code>runeschema_core</code>). Adds unified <strong>Items &amp; Vault</strong> (free quantity editing, <code>+ Add Items</code>, safe save/world deletion), in-app <strong>Help</strong> browser, pak-bundled <code>RuneSchema/</code> folders with loose override/append, <code>/movies</code> Bink <code>.bk2</code> subloader, bundled RSSaves, automatic attached-region cleanup, and low-memory trimming.</p>
    <span class="rs-channel__cta">Explore 1.0 pre-release &amp; status →</span>
  </a>
</div>

<div class="rs-section-header">
  <h2>Choose your path</h2>
  <p>Tailored documentation whether you play, build, or host.</p>
</div>
<div class="rs-paths">
  <article class="rs-path">
    <div class="rs-path__icon" aria-hidden="true">
      <svg viewBox="0 0 24 24"><path d="M6 12h4m-2-2v4m7-3h.01M18 13h.01"/><rect x="2" y="6" width="20" height="12" rx="4"/></svg>
    </div>
    <h3><a href="users/">Play with mods <span aria-hidden="true">→</span></a></h3>
    <p>Install RuneSchema once, organize add-ons in one load-order file, and use Helpy right inside the game.</p>
    <ul class="rs-path__links">
      <li><a href="INSTALLATION/">Install or update guide →</a></li>
      <li><a href="HELPY-STANDALONE/">Helpy native overlay &amp; settings →</a></li>
      <li><a href="SAFE-SAVE-AND-LEDGER/">Keep character saves safe →</a></li>
    </ul>
  </article>
  <article class="rs-path">
    <div class="rs-path__icon" aria-hidden="true">
      <svg viewBox="0 0 24 24"><polyline points="16 18 22 12 16 6"/><polyline points="8 6 2 12 8 18"/></svg>
    </div>
    <h3><a href="modders/">Create content <span aria-hidden="true">→</span></a></h3>
    <p>Patch existing DataTables in minutes or mount cooked Unreal PAKs, custom skills, quests, and stations.</p>
    <ul class="rs-path__links">
      <li><a href="modders/fmodel-to-mod/">FModel export to first mod →</a></li>
      <li><a href="LOADER-WALKTHROUGHS/">Interactive loader guide →</a></li>
      <li><a href="SCHEMAS/">30 JSON schemas directory →</a></li>
    </ul>
  </article>
  <article class="rs-path">
    <div class="rs-path__icon" aria-hidden="true">
      <svg viewBox="0 0 24 24"><rect x="2" y="3" width="20" height="8" rx="2"/><rect x="2" y="13" width="20" height="8" rx="2"/><line x1="6" y1="7" x2="6.01" y2="7"/><line x1="6" y1="17" x2="6.01" y2="17"/></svg>
    </div>
    <h3><a href="servers/">Run a server <span aria-hidden="true">→</span></a></h3>
    <p>Deploy a dedicated host, keep client mod lists aligned, and protect shared world saves.</p>
    <ul class="rs-path__links">
      <li><a href="servers/dedicated-setup/">Dedicated server setup →</a></li>
      <li><a href="servers/mod-parity/">Client &amp; server mod parity →</a></li>
      <li><a href="servers/save-maintenance/">World save maintenance →</a></li>
    </ul>
  </article>
</div>

<div class="rs-section-header">
  <h2>Quick-start install paths</h2>
  <p>One unified RuneSchema archive — choose your storefront or OS.</p>
</div>
<section class="rs-platforms" data-rs-platforms aria-label="Install path by platform">
  <div class="rs-platforms__tabs" role="tablist" aria-label="Platform">
    <button class="rs-platforms__tab" type="button" role="tab" id="rs-plat-tab-steam" aria-selected="true" aria-controls="rs-plat-panel-steam" tabindex="0">Windows · Steam / Epic</button>
    <button class="rs-platforms__tab" type="button" role="tab" id="rs-plat-tab-gp" aria-selected="false" aria-controls="rs-plat-panel-gp" tabindex="-1">Windows · Xbox Game Pass</button>
    <button class="rs-platforms__tab" type="button" role="tab" id="rs-plat-tab-srv" aria-selected="false" aria-controls="rs-plat-panel-srv" tabindex="-1">Dedicated Server</button>
    <button class="rs-platforms__tab" type="button" role="tab" id="rs-plat-tab-linux" aria-selected="false" aria-controls="rs-plat-panel-linux" tabindex="-1">Linux / Steam Deck (Proton)</button>
  </div>
  <div class="rs-platforms__panel" role="tabpanel" id="rs-plat-panel-steam" aria-labelledby="rs-plat-tab-steam">
    <span class="rs-badge rs-badge--ok">Win64 Universal</span>
    <div class="rs-platforms__path-row">
      <code>&lt;GameRoot&gt;\RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema\</code>
      <button type="button" class="rs-copy-btn" data-rs-copy="RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema\">Copy path</button>
    </div>
    <p class="rs-platforms__notes">Extract the archive (or pick <strong>Windows → Steam / Epic / Dedicated Server</strong> in Vortex), ensure <code>RuneSchema : 1</code> is in <code>Mods/mods.txt</code>, and press <strong>F2</strong> in-game for Helpy. <a href="INSTALLATION/">Full install steps →</a></p>
  </div>
  <div class="rs-platforms__panel" role="tabpanel" id="rs-plat-panel-gp" aria-labelledby="rs-plat-tab-gp" hidden>
    <span class="rs-badge rs-badge--info">WinGDK · Game Pass Signatures</span>
    <div class="rs-platforms__path-row">
      <code>&lt;XboxGames&gt;\RuneScape Dragonwilds\Content\RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema\</code>
      <button type="button" class="rs-copy-btn" data-rs-copy="Content\RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema\">Copy path</button>
    </div>
    <p class="rs-platforms__notes">Install stock UE4SS for WinGDK with Game Pass signatures, then select <strong>Windows → Xbox Game Pass (WinGDK)</strong> in the Vortex FOMOD (includes <code>Check-GamePassUE4SS.ps1</code>). <a href="experimental/VORTEX-INSTALLATION/">Game Pass FOMOD guide →</a></p>
  </div>
  <div class="rs-platforms__panel" role="tabpanel" id="rs-plat-panel-srv" aria-labelledby="rs-plat-tab-srv" hidden>
    <span class="rs-badge rs-badge--neutral">Win64 Server Host</span>
    <div class="rs-platforms__path-row">
      <code>&lt;ServerRoot&gt;\RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema\</code>
      <button type="button" class="rs-copy-btn" data-rs-copy="RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema\">Copy path</button>
    </div>
    <p class="rs-platforms__notes">Uses the exact same universal binary as Steam/Epic. Keep gameplay-changing mods identical between server and clients; interactive Windows hosts can also run Helpy on the server desktop. <a href="servers/dedicated-setup/">Dedicated setup →</a></p>
  </div>
  <div class="rs-platforms__panel" role="tabpanel" id="rs-plat-panel-linux" aria-labelledby="rs-plat-tab-linux" hidden>
    <span class="rs-badge rs-badge--amber">Proton · Uncompressed DLLs</span>
    <div class="rs-platforms__path-row">
      <code>&lt;SteamLibrary&gt;/steamapps/common/RuneScape Dragonwilds/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/</code>
      <button type="button" class="rs-copy-btn" data-rs-copy="RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/">Copy path</button>
    </div>
    <p class="rs-platforms__notes">All DLLs ship uncompressed for Wine/Proton. Select <strong>Linux (Proton)</strong> in Vortex or run <code>proton-setup.sh</code> and <code>use-ue4ss-dwmapi.sh</code> for Steam launch overrides. <a href="experimental/COMPATIBILITY/">Wine &amp; Proton guide →</a></p>
  </div>
</section>

<div class="rs-section-header">
  <h2>Inside the framework</h2>
  <p>Built for reliability, speed, and transparent diagnostics.</p>
</div>
<div class="rs-bento">
  <article class="rs-bento__card">
    <span class="rs-badge">Helpy Companion</span>
    <h3>Native Overlay &amp; Fast Icon Streaming</h3>
    <p>Browse items with boolean search, stage deliveries, inspect world map additions, open the in-game Dragonwilds Wiki, or manage Mod Menu 2 — backed by parallel per-page icon caching and full controller navigation.</p>
    <a href="HELPY-STANDALONE/">Helpy overview →</a> · <a href="MOD-MENU-2-AND-HUD/">Mod Menu 2 &amp; HUD →</a>
  </article>
  <article class="rs-bento__card">
    <span class="rs-badge rs-badge--ok">Save Continuity</span>
    <h3>Verified Cleanup &amp; Bundled RSSaves</h3>
    <p>Pre-load cleanup validates live registration before touching entries, refused saves stay protected by default, and the 1.0 pre-release bundles RSSaves so removed skill/item mod progress returns when reinstalled.</p>
    <a href="SAFE-SAVE-AND-LEDGER/">Save safety →</a> · <a href="experimental/RSSAVES/">RSSaves →</a>
  </article>
  <article class="rs-bento__card">
    <span class="rs-badge rs-badge--info">Authoring</span>
    <h3>JSONC Patches, Cooked PAKs &amp; 1.0 Loaders</h3>
    <p>Combine lightweight <code>$Append</code> / <code>$Patch</code> table edits with cooked Unreal assets, registry declarations, custom skills, utility spells, custom regions, Bink <code>.bk2</code> videos, Lua companions, and 30 editor-ready JSON schemas.</p>
    <a href="modders/">Creator hub →</a> · <a href="SCHEMAS/">JSON schemas →</a>
  </article>
  <article class="rs-bento__card">
    <span class="rs-badge rs-badge--amber">Diagnostics</span>
    <h3>349 Linked Diagnostic Codes &amp; FAQ Search</h3>
    <p>Every warning and error maps to a stable documentation anchor you can filter by severity or family, alongside Ask RuneSchema for instant FAQ lookups without guesswork.</p>
    <a href="ERROR-CODES/">Diagnostic explorer →</a> · <a href="ASK-RUNESCHEMA/">Ask RuneSchema →</a>
  </article>
</div>

<section class="rs-finder" data-rs-finder aria-labelledby="rs-finder-title">
  <h2 id="rs-finder-title">Find a guide</h2>
  <label class="rs-sr-only" for="rs-finder-input">Filter the quick guides</label>
  <div class="rs-finder__search">
    <input class="rs-finder__input" id="rs-finder-input" type="search" placeholder="Filter by task, loader, platform, or keyword…" autocomplete="off" aria-controls="rs-guide-list" aria-describedby="rs-guide-count">
    <button class="rs-finder__clear" type="button" hidden>Clear</button>
  </div>
  <div class="rs-filter-bar" role="group" aria-label="Filter guides by category">
    <button type="button" class="rs-chip" data-rs-cat="all" aria-pressed="true">All</button>
    <button type="button" class="rs-chip" data-rs-cat="players" aria-pressed="false">Players</button>
    <button type="button" class="rs-chip" data-rs-cat="creators" aria-pressed="false">Creators</button>
    <button type="button" class="rs-chip" data-rs-cat="servers" aria-pressed="false">Servers</button>
    <button type="button" class="rs-chip" data-rs-cat="reference" aria-pressed="false">Reference</button>
  </div>
  <p class="rs-finder__count" id="rs-guide-count" role="status" aria-live="polite">23 quick guides · use site search for all documentation</p>
  <ul class="rs-finder__list" id="rs-guide-list">
    <li data-rs-category="players" data-rs-keywords="download setup steam gamepass xbox epic upgrade install"><a href="INSTALLATION/">Install or update RuneSchema <span class="rs-finder__tag">Players</span></a></li>
    <li data-rs-category="players" data-rs-keywords="vortex fomod linux proton steam deck gamepass dwmapi"><a href="experimental/VORTEX-INSTALLATION/">Install with Vortex (Windows &amp; Proton) <span class="rs-finder__tag">Players</span></a></li>
    <li data-rs-category="players" data-rs-keywords="enable disable order addons settings runeschema.txt"><a href="users/manage-mods/">Manage enabled mods &amp; order <span class="rs-finder__tag">Players</span></a></li>
    <li data-rs-category="players" data-rs-keywords="helpy overlay f2 tray settings fps window"><a href="HELPY-STANDALONE/">Use Helpy overlay &amp; desktop app <span class="rs-finder__tag">Players</span></a></li>
    <li data-rs-category="players" data-rs-keywords="remove uninstall orphan cleanup prune character backup rssaves"><a href="SAFE-SAVE-AND-LEDGER/">Keep character saves safe <span class="rs-finder__tag">Players</span></a></li>
    <li data-rs-category="players" data-rs-keywords="cache bundle github icons artwork download share"><a href="CACHE-BUNDLES/">Share or download cached content <span class="rs-finder__tag">Players</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="fmodel export json raw inspect properties beginner"><a href="modders/fmodel-to-mod/">Turn an FModel export into a mod <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="chest crate storage slots capacity bigger"><a href="modders/bigger-chests/">Increase chest storage <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="inventory pages slots bigger ui"><a href="modders/bigger-inventory/">Expand inventory pages <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="creature enemy loot drop append resources"><a href="modders/creature-drops/">Add a creature drop <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="cooked item patch stack size existing"><a href="modders/cooked-item-patches/">Patch an existing cooked item <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="clone copy variant persistence identity"><a href="modders/item-clones/">Clone an item <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="append patch match index targeted array replace"><a href="modders/append-and-targeted-patches/">Choose append or a targeted patch <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="pak asset register item cooked"><a href="modders/first-cooked-item/">Add a cooked item <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="crafting processing station recipe"><a href="STATIONS-AND-RECIPES/">Connect stations and recipes <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="weapon combat spell attack"><a href="WEAPONS-AND-ITEMS/">Register attacks and spells <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="utility magic spell spells wheel unlock combination rune"><a href="experimental/modders/utility-spells/">Add a utility magic spell (1.0 pre-release) <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="skill skills xp perk minorperk custom"><a href="experimental/modders/custom-skills/">Add a custom skill &amp; perks (1.0 pre-release) <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="region regions island map atlas navmesh weather bridge"><a href="experimental/modders/custom-regions/">Add a custom region &amp; map (1.0 pre-release) <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="creators" data-rs-keywords="bink bk2 video movie perk spell unlock quest boss intro"><a href="experimental/modders/bink-videos/">Add Bink (.bk2) videos &amp; movies (1.0 pre-release) <span class="rs-finder__tag">Creators</span></a></li>
    <li data-rs-category="servers" data-rs-keywords="dedicated co-op coop host multiplayer server"><a href="servers/dedicated-setup/">Set up a dedicated server <span class="rs-finder__tag">Servers</span></a></li>
    <li data-rs-category="reference" data-rs-keywords="error warning diagnostic code log console troubleshooting"><a href="ERROR-CODES/">Look up a diagnostic code <span class="rs-finder__tag">Reference</span></a></li>
    <li data-rs-category="reference" data-rs-keywords="schema json jsonc npc quest journal lore spawn building region skill spell loader"><a href="LOADER-WALKTHROUGHS/">Choose a loader folder <span class="rs-finder__tag">Reference</span></a></li>
  </ul>
  <p class="rs-finder__empty" role="status" hidden>No matching guide here. Try clearing the category filter or using site search above.</p>
</section>

<p class="rs-home__footer">Need a specific field? Browse the <a href="DOCUMENTATION-INDEX/">complete guide map</a> or <a href="SCHEMAS/">JSON schemas</a>. Have a question? <a href="ASK-RUNESCHEMA/">Ask RuneSchema</a>.</p>

</div>
