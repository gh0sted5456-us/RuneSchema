---
hide:
  - toc
---

<section class="rs-page-hero" aria-labelledby="creators-title">
  <span class="rs-badge">Mod Creators &amp; Authors</span>
  <h1 id="creators-title">Create content for Dragonwilds</h1>
  <p class="rs-hub-lead">Start with a 10-line JSONC patch or ship full cooked Unreal PAKs, custom skills, utility spells, custom regions, quests, stations, and Lua companions. Unreal handles cooking; RuneSchema wires everything cleanly into the live game.</p>
  <div class="rs-actions">
    <a class="md-button md-button--primary" href="../AUTHORING-GUIDE/">Build your first mod <span aria-hidden="true">→</span></a>
    <a class="md-button" href="../LOADER-WALKTHROUGHS/">Choose a loader</a>
    <a class="md-button" href="../SCHEMAS/">30 JSON schemas</a>
  </div>
</section>

## Core entry points

<div class="rs-hub-links">
  <a href="../AUTHORING-GUIDE/">Your first RuneSchema mod<small>Create a clean folder layout, add one JSONC edit, and verify in-game.</small></a>
  <a href="first-cooked-item/">First cooked item walkthrough<small>Mount a PAK, resolve the asset path, register it, and verify persistence.</small></a>
  <a href="../LOADER-WALKTHROUGHS/">Interactive loader folder guide<small>Compare all 25 loaders plus <code>paks</code>, <code>logicmods</code>, and <code>ue4ss</code> companions.</small></a>
  <a href="../EXAMPLES/">Worked examples &amp; downloads<small>Inspect real mod folders, JSONC layouts, and cooked manifest samples.</small></a>
</div>

## Learn with worked tutorials {#learn-with-real-mod-patterns}

Start with [FModel export to mod](fmodel-to-mod.md) to learn how exported Unreal
properties map onto a clean RuneSchema patch.

| Goal | Walkthrough |
| --- | --- |
| Turn an FModel export into a patch | [FModel export to mod](fmodel-to-mod.md) |
| Increase chest storage capacity | [Bigger chests](bigger-chests.md) *(based on Increased Storage)* |
| Expand inventory pages &amp; show slots | [Bigger inventory](bigger-inventory.md) |
| Add a creature loot drop safely | [Creature drops](creature-drops.md) *(based on ResourcesAndLoot)* |
| Edit one field on a cooked item | [Cooked item patches](cooked-item-patches.md) |
| Create a compatible item variant | [Item clones](item-clones.md) |
| Replace, `$Append`, or `$Patch` arrays | [Append &amp; targeted patches](append-and-targeted-patches.md) |
| Build quests &amp; Quest Board contracts | [Quests &amp; Quest Boards](quests-and-questboards.md) · [Craftable quest scrolls](../QUEST-SCROLLS.md) |
| Add or patch Utility Magic spells (1.0) | [Utility spells](utility-spells.md) · [Spells loader reference](../experimental/reference/loaders/spells.md) |
| Create a custom skill, XP hooks &amp; perks (1.0) | [Custom skills &amp; perks](custom-skills.md) · [Skills loader reference](../experimental/reference/loaders/skills.md) |
| Build a custom region, map banner &amp; atlas (1.0) | [Custom regions &amp; maps](custom-regions.md) · [Regions loader reference](../experimental/reference/loaders/regions.md) |
| Play custom Bink (`.bk2`) preview &amp; intro videos (1.0) | [Bink videos &amp; movies](bink-videos.md) |
| Generate an offline Helpy cache from PAKs | [Offline cache builder](offline-helpy-cache.md) |
| Verify saves, compatibility &amp; packaging | [Testing &amp; compatibility checklist](testing-and-compatibility.md) |

Matching downloadable fixtures live in
[Walkthroughs examples](../examples/Walkthroughs/README.md).

## Cooked content, registries &amp; extensions

Work through cooked content in order: include dependencies, mount the PAK,
verify the object path, register the asset, and confirm it in a live world.

<div class="rs-hub-links">
  <a href="../PAK-CONTENT-GUIDE/">PAKs &amp; mounting<small>Container triplets (<code>.pak</code>/<code>.utoc</code>/<code>.ucas</code>) and mount rules.</small></a>
  <a href="../WEAPONS-AND-ITEMS/">Items, weapons, ranged &amp; magic<small>Combat registration, attack lanes, and equipment behavior.</small></a>
  <a href="../STATIONS-AND-RECIPES/">Stations &amp; recipes<small>Crafting, processing, fuel controls, and discovery rules.</small></a>
  <a href="../CUSTOM-ARMOR/">Custom armor &amp; appearances<small>Equipment slots, visuals, and compatibility boundaries.</small></a>
  <a href="../COOKED-PAK-REGISTRY-MANIFEST/">Cooked registry declarations<small>Native data families, large registry shards, and shared registry bridge PAKs.</small></a>
  <a href="../experimental/reference/loaders/skills/">Custom skills loader (1.0 pre-release)<small>Enroll JSON or cooked SkillData, XP hooks, and perks in the 1.0 pre-release.</small></a>
  <a href="../experimental/reference/loaders/spells/">Utility spells loader (1.0 pre-release)<small>Add or patch Utility Magic spells, spell wheel unlocks, and perk links.</small></a>
  <a href="../experimental/reference/loaders/regions/">Custom regions loader (1.0 pre-release)<small>Register custom islands, native map banners, NavMesh/weather bridges, and atlases.</small></a>
  <a href="../PSEUDO-LOADERS/">Blueprint &amp; Lua companions<small><code>logicmods/</code> ModActors and packaged <code>ue4ss/</code> Lua companions.</small></a>
  <a href="../ADVANCED-AUTHORING-TOOLS/">Helpy authoring &amp; packaging<small>Inspect live records, export JSONC, and package mods for Nexus or CurseForge.</small></a>
</div>

## Pre-release testing checklist

Before publishing, test both a **fresh character** and a **backed-up existing
character** across first world entry, menu return, world re-entry, full game
restart, and every host/client combination your mod supports. Validate JSON
against the [30 published JSON schemas](../SCHEMAS.md) and check `UE4SS.log`
against the [Diagnostic Code Explorer](../ERROR-CODES.md).
