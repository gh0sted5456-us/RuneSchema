# RuneSchema folder &amp; loader guide

Each folder inside a RuneSchema mod (`RuneSchema/mods/<MyMod>/`) owns one job.
Keeping definitions separated by folder makes mods simpler to test, update, and
remove safely.

## Choose the first loader for your goal

| Goal | Start with | Add another folder only when needed |
| --- | --- | --- |
| Adjust an item that already exists in a PAK | `assets` with its full cooked path | `recipes` to craft it; `journal` for discovery. |
| Add a new mesh, icon, sound, animation, or Blueprint | `paks` for cooked container files | `assets`, `blueprints`, or a cooked registry declaration. |
| Change a row in an existing DataTable | `raw` | `paks` if the table itself is new cooked content. |
| Add a building or crafting station | `buildings` + cooked actor/data in `paks` | `recipes` for station output; `quests` for unlocks. |
| Add a recipe to a crafting/processing station | `recipes` | `assets` only if the item also needs tuning. |
| Add a custom skill with XP hooks &amp; perks *(1.0 pre-release)* | `skills` (JSON `NewSkills` or cooked `SkillData` in `paks`) | Follow [Custom skills &amp; perks](modders/custom-skills.md); pair with `spells` for spell perks. |
| Add or tune a UtilityMagic spell, combination, or detection FX *(1.0 pre-release)* | `spells` (`NewSpells`, `UtilitySpells`, `Combinations`, `DetectionFX`, `RequirementText`) | Follow [Utility spells](modders/utility-spells.md); add `paks` only for custom cooked GEs/BPs. |
| Add a custom mount variant, cooked creature mount, or 3D flight mount *(1.0 pre-release)* | `mounts` (`NewMounts`, `Mounts`, `Categories`, `PlayerComponents`) | Follow [Custom mounts](modders/custom-mounts.md); add `paks` for custom meshes/AnimBPs/flight components. |
| Add a custom world region, map tab, or island level *(1.0 pre-release)* | `regions` (+ `RegionBridge` far-region NavMesh, weather &amp; UtilityMagic) | Follow [Custom regions &amp; maps](modders/custom-regions.md); reference in `quests`/`journal`/`spawns`. |
| Add a quest-driven character | `quests`, `npc`, and `dialogue` | `events`, `spawns`, `journal`, or `lore`. |
| Offer craftable quest contracts on a Quest Board | `quests`, `assets`, and `recipes` | Follow [Quests &amp; Quest Boards](modders/quests-and-questboards.md). |
| Change supported UI text, font, or color | `blueprints` or `strings` | `paks` only for new cooked fonts or widget classes. |
| Register a large cooked catalogue | Mod-owned cooked registry in `paks` | Ordinary loaders only for focused patches. |
| Register cooked items without a cooked manifest | Loose `registry/*.jsonc` with `NativeRegistries.Items` | Keep the cooked item provider mounted. |

For line-by-line examples, start with [FModel export to mod](modders/fmodel-to-mod.md),
[Bigger chests](modders/bigger-chests.md), [Creature drops](modders/creature-drops.md),
[Cooked item patches](modders/cooked-item-patches.md), or [Item clones](modders/item-clones.md).
Read [Append &amp; targeted patches](modders/append-and-targeted-patches.md) to choose
between replacement, `$Append`, and `$Patch`.

## Interactive loader &amp; folder directory

<div class="rs-table-filter" data-rs-table-filter="#rs-loader-table">
  <label class="rs-sr-only" for="rs-loader-search">Filter loader folders</label>
  <div class="rs-table-filter__row">
    <input id="rs-loader-search" class="rs-table-filter__input" type="search" placeholder="Filter by folder name, feature, or category…" autocomplete="off">
  </div>
  <div class="rs-filter-bar" role="group" aria-label="Filter loaders by category">
    <button type="button" class="rs-chip" data-rs-filter-cat="all" aria-pressed="true">All (29)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="content" aria-pressed="false">Content (7)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="world" aria-pressed="false">World (8)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="stories" aria-pressed="false">Stories (4)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="presentation" aria-pressed="false">Presentation &amp; Skills (7)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="companions" aria-pressed="false">Companions (3)</button>
  </div>
  <p class="rs-table-filter__status" role="status" aria-live="polite"></p>
</div>

<table id="rs-loader-table">
  <thead>
    <tr>
      <th>Folder</th>
      <th>Category</th>
      <th>Typical content</th>
      <th>Reference</th>
    </tr>
  </thead>
  <tbody>
    <tr data-rs-cat="content"><td><code>assets</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Items, item clones, icons, names, durability &amp; references</td><td><a href="../reference/loaders/assets/">Guide</a> · <a href="../schemas/assets.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>blueprints</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Blueprint properties, components, menus, fonts &amp; colors</td><td><a href="../reference/loaders/blueprints/">Guide</a> · <a href="../schemas/blueprints.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>equipment</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Supported equipment behavior &amp; slot rules</td><td><a href="../reference/loaders/equipment/">Guide</a> · <a href="../schemas/equipment.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>raw</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Rows in existing game or mod DataTables</td><td><a href="../reference/loaders/raw/">Guide</a> · <a href="../schemas/raw.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>recipes</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Crafting, processing, dismantling &amp; station placement</td><td><a href="../reference/loaders/recipes/">Guide</a> · <a href="../schemas/recipes.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>registry</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Native-registry references, presentation &amp; action declarations</td><td><a href="../reference/loaders/registry/">Guide</a> · <a href="../schemas/registry.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>strings</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Supported text &amp; localization replacements</td><td><a href="../reference/loaders/strings/">Guide</a> · <a href="../schemas/strings.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="world"><td><code>buildings</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Buildable pieces, placement rules, costs &amp; station settings</td><td><a href="../reference/loaders/buildings/">Guide</a> · <a href="../schemas/buildings.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>courses</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Supported course records</td><td><a href="../reference/loaders/courses/">Guide</a> · <a href="../schemas/courses.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>effects</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Supported gameplay effects</td><td><a href="../reference/loaders/effects/">Guide</a> · <a href="../schemas/effects.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>events</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Encounters and event stages</td><td><a href="../reference/loaders/events/">Guide</a> · <a href="../schemas/events.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>npc</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Transient NPC actors and world interactions</td><td><a href="../reference/loaders/npc/">Guide</a> · <a href="../schemas/npc.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>regions</code></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>Custom world regions, map bounds, banners, far-region NavMesh &amp; island streaming</td><td><a href="../experimental/reference/loaders/regions/">1.0 guide</a> · <a href="../modders/custom-regions/">How-to</a> · <a href="../schemas/regions.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>spawns</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Enemies, resources, props &amp; placed actors</td><td><a href="../reference/loaders/spawns/">Guide</a> · <a href="../schemas/spawns.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>vendors</code></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Shops and merchant offers</td><td><a href="../reference/loaders/vendors/">Guide</a> · <a href="../schemas/vendors.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="stories"><td><code>dialogue</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Conversations and branching choices</td><td><a href="../reference/loaders/dialogue/">Guide</a> · <a href="../schemas/dialogue.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="stories"><td><code>journal</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Journal entries and recipe pages</td><td><a href="../reference/loaders/journal/">Guide</a> · <a href="../schemas/journal.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="stories"><td><code>lore</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Books and readable lore records</td><td><a href="../reference/loaders/lore/">Guide</a> · <a href="../schemas/lore.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="stories"><td><code>quests</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Quest definitions and objectives</td><td><a href="../reference/loaders/quests/">Guide</a> · <a href="../schemas/quests.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="presentation"><td><code>enums</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Named enum value additions</td><td><a href="../reference/loaders/enums/">Guide</a> · <a href="../schemas/enums.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>mounts</code></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>JSON &amp; cooked MountDataAsset enrollment, Spellbook mount categories, unlocker items &amp; player components</td><td><a href="../experimental/reference/loaders/mounts/">1.0 guide</a> · <a href="../modders/custom-mounts/">How-to</a> · <a href="../schemas/mounts.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>nameplates</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>In-world nameplate displays</td><td><a href="../reference/loaders/nameplates/">Guide</a> · <a href="../schemas/nameplates.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>niagara</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Niagara visual-effect settings</td><td><a href="../reference/loaders/niagara/">Guide</a> · <a href="../schemas/niagara.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>players</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Player profiles and appearance rules</td><td><a href="../reference/loaders/players/">Guide</a> · <a href="../schemas/players.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>skills</code></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>JSON &amp; cooked SkillData enrollment, XP hooks, perks &amp; minor stat bands</td><td><a href="../experimental/reference/loaders/skills/">1.0 guide</a> · <a href="../modders/custom-skills/">How-to</a> · <a href="../schemas/skills.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>spells</code></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>UtilityMagic spells, skill unlocks, tuning patches, combinations &amp; detection FX</td><td><a href="../experimental/reference/loaders/spells/">1.0 guide</a> · <a href="../modders/utility-spells/">How-to</a> · <a href="../schemas/spells.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="companions"><td><code>paks</code></td><td><span class="rs-badge">Companion</span></td><td>Cooked Unreal containers (<code>.pak</code>/<code>.utoc</code>/<code>.ucas</code>)</td><td><a href="../PAK-CONTENT-GUIDE/">PAK guide</a></td></tr>
    <tr data-rs-cat="companions"><td><code>logicmods</code></td><td><span class="rs-badge">Companion</span></td><td>Cooked packages whose <code>ModActor</code> starts via RuneSchema's Lua helper</td><td><a href="../PSEUDO-LOADERS/">Companions</a></td></tr>
    <tr data-rs-cat="companions"><td><code>ue4ss</code></td><td><span class="rs-badge">Companion</span></td><td>Complete Lua-only packages at <code>ue4ss/&lt;Package&gt;/Scripts/main.lua</code></td><td><a href="../UE4SS-LUA-COMPANIONS/">Lua companions</a></td></tr>
  </tbody>
</table>

The `ue4ss` folder is not a JSON loader — RuneSchema starts packaged Lua mods
only when the parent RuneSchema mod is enabled (native DLL packages belong
directly in stock UE4SS). See [UE4SS Lua companions](UE4SS-LUA-COMPANIONS.md)
and [Blueprint and Lua companion folders](PSEUDO-LOADERS.md).

## How the folders work together

### NPC removal is safe

Actors created through `npc` are transient world actors recreated on world load
rather than saved into the character or world file. Removing an NPC mod leaves
no invisible collision shell, and RuneSchema retires legacy saved shells from
older builds without touching native game NPCs.

### Typical multi-folder patterns

- **New weapon**: `paks` (mesh, icon, Blueprint, cooked item) → `assets` (load &amp; tune) → `recipes` (craftable) → `journal` (discovery) → `equipment` (optional special behavior).
- **New station**: `paks` (station actor &amp; building data) → `buildings` (cost, placement, stability) → `recipes` (station recipes) → `strings`/`blueprints` (optional UI text).

## The `registry` folder declares references, not missing assets

Loose `registry` declarations announce exact cooked ItemData paths when a PAK
lacks a cooked registry manifest — they do not construct missing ItemData or
blindly scan a PAK. Start with the
[loose item-registration walkthrough](reference/loaders/registry.md#register-a-cooked-item-without-cooking-a-registry-declaration)
and review [cooked registry lanes &amp; limits](COOKED-PAK-REGISTRY-MANIFEST.md).

## Open the detailed loader reference {#open-the-detailed-loader-reference}

- **Content**: [assets](reference/loaders/assets.md), [blueprints](reference/loaders/blueprints.md), [equipment](reference/loaders/equipment.md), [raw tables](reference/loaders/raw.md), [recipes](reference/loaders/recipes.md), [registry](reference/loaders/registry.md), [strings](reference/loaders/strings.md).
- **World**: [buildings](reference/loaders/buildings.md), [courses](reference/loaders/courses.md), [effects](reference/loaders/effects.md), [events](reference/loaders/events.md), [NPCs](reference/loaders/npc.md), [regions (1.0 pre-release)](experimental/reference/loaders/regions.md), [spawns](reference/loaders/spawns.md), [vendors](reference/loaders/vendors.md).
- **Stories**: [dialogue](reference/loaders/dialogue.md), [journal](reference/loaders/journal.md), [lore](reference/loaders/lore.md), [quests](reference/loaders/quests.md).
- **Presentation, Mounts, Skills &amp; Spells**: [enums](reference/loaders/enums.md), [mounts (1.0 pre-release)](experimental/reference/loaders/mounts.md), [nameplates](reference/loaders/nameplates.md), [niagara](reference/loaders/niagara.md), [players](reference/loaders/players.md), [skills (1.0 pre-release)](experimental/reference/loaders/skills.md), and [spells (1.0 pre-release)](experimental/reference/loaders/spells.md).

## File order &amp; compatibility patches

Prefix filenames numerically (`10-items.jsonc`, `20-patches.jsonc`,
`90-compatibility.jsonc`) so base definitions load before adjustments inside
the same loader. Mod-folder order comes from `runeschema.txt`. For cross-mod
compatibility, ship a small separate bridge folder ordered after both base
mods rather than overwriting another mod's cooked PAK paths.
