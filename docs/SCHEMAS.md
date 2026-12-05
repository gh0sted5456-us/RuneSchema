# JSON schemas

Use RuneSchema's **31 published JSON schemas** for editor autocomplete, hover
hints, and quick structural checks while authoring JSON/JSONC files. Always
confirm targets in-game as well: the live object's reflected properties and row
layout decide what changes apply.

Add a `"$schema"` line at the top of any JSON/JSONC file (for example in VS Code)
to activate schema validation immediately:

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/raw.schema.json"
}
```

## Browse &amp; copy all 31 schemas

<div class="rs-table-filter" data-rs-table-filter="#rs-schema-table">
  <label class="rs-sr-only" for="rs-schema-search">Filter schemas</label>
  <div class="rs-table-filter__row">
    <input id="rs-schema-search" class="rs-table-filter__input" type="search" placeholder="Filter by schema name, loader, or purpose…" autocomplete="off">
  </div>
  <div class="rs-filter-bar" role="group" aria-label="Filter schemas by group">
    <button type="button" class="rs-chip" data-rs-filter-cat="all" aria-pressed="true">All (31)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="focused" aria-pressed="false">Focused (5)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="content" aria-pressed="false">Content (7)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="world" aria-pressed="false">World (8)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="stories" aria-pressed="false">Stories (4)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="presentation" aria-pressed="false">Presentation &amp; Skills (7)</button>
  </div>
  <p class="rs-table-filter__status" role="status" aria-live="polite"></p>
</div>

<table id="rs-schema-table">
  <thead>
    <tr>
      <th>Schema</th>
      <th>Group</th>
      <th>Purpose &amp; docs</th>
      <th>Quick copy</th>
    </tr>
  </thead>
  <tbody>
    <tr data-rs-cat="focused"><td><a href="../schemas/asset-patch-v2.schema.json"><code>asset-patch-v2.schema.json</code></a></td><td><span class="rs-badge">Focused</span></td><td>Direct DataAsset and class-default patches (<a href="../reference/loaders/assets/">assets</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/asset-patch-v2.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="focused"><td><a href="../schemas/character-customization-v1.schema.json"><code>character-customization-v1.schema.json</code></a></td><td><span class="rs-badge">Focused</span></td><td>Character customization definitions</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/character-customization-v1.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="focused"><td><a href="../schemas/cooked-registry.schema.json"><code>cooked-registry.schema.json</code></a></td><td><span class="rs-badge">Focused</span></td><td>Registry declarations cooked into a PAK (<a href="../COOKED-PAK-REGISTRY-MANIFEST/">guide</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/cooked-registry.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="focused"><td><a href="../schemas/recipe-discovery.schema.json"><code>recipe-discovery.schema.json</code></a></td><td><span class="rs-badge">Focused</span></td><td>Recipe <code>Discovery</code> unlock rules (<a href="../RECIPE-DISCOVERY/">guide</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/recipe-discovery.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="focused"><td><a href="../schemas/registry-patch-v1.schema.json"><code>registry-patch-v1.schema.json</code></a></td><td><span class="rs-badge">Focused</span></td><td>Controlled registry and DataTable patches (<a href="../reference/loaders/raw/">raw</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/registry-patch-v1.schema.json">Copy URL</button></td></tr>

    <tr data-rs-cat="content"><td><a href="../schemas/assets.schema.json"><code>assets.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Items, clones, icons, durability &amp; references (<a href="../reference/loaders/assets/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/assets.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="content"><td><a href="../schemas/blueprints.schema.json"><code>blueprints.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Blueprint properties, components, widgets &amp; UI (<a href="../reference/loaders/blueprints/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/blueprints.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="content"><td><a href="../schemas/equipment.schema.json"><code>equipment.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Equipment rules, combat behavior &amp; effects (<a href="../reference/loaders/equipment/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/equipment.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="content"><td><a href="../schemas/raw.schema.json"><code>raw.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>DataTable row edits, wildcards, <code>$Append</code> &amp; <code>$Patch</code> (<a href="../reference/loaders/raw/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/raw.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="content"><td><a href="../schemas/recipes.schema.json"><code>recipes.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Crafting, processing, station placement &amp; discovery (<a href="../reference/loaders/recipes/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/recipes.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="content"><td><a href="../schemas/registry.schema.json"><code>registry.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Native registry declarations &amp; presentation bridges (<a href="../reference/loaders/registry/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/registry.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="content"><td><a href="../schemas/strings.schema.json"><code>strings.schema.json</code></a></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>String table and text overrides (<a href="../reference/loaders/strings/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/strings.schema.json">Copy URL</button></td></tr>

    <tr data-rs-cat="world"><td><a href="../schemas/buildings.schema.json"><code>buildings.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Buildable pieces, placement, stability &amp; station fuel (<a href="../reference/loaders/buildings/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/buildings.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/courses.schema.json"><code>courses.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Course definitions and progression records (<a href="../reference/loaders/courses/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/courses.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/effects.schema.json"><code>effects.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Gameplay effects and status modifiers (<a href="../reference/loaders/effects/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/effects.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/events.schema.json"><code>events.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>World encounters and event stages (<a href="../reference/loaders/events/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/events.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/npc.schema.json"><code>npc.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Transient NPC actors, loadouts &amp; interactions (<a href="../reference/loaders/npc/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/npc.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/regions.schema.json"><code>regions.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>Custom world regions, map bounds, markers &amp; RegionBridge (<a href="../experimental/reference/loaders/regions/">1.0 regions loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/regions.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/spawns.schema.json"><code>spawns.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Enemies, resources, props &amp; world placement (<a href="../reference/loaders/spawns/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/spawns.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="world"><td><a href="../schemas/vendors.schema.json"><code>vendors.schema.json</code></a></td><td><span class="rs-badge rs-badge--ok">World</span></td><td>Shops, merchant tables &amp; offers (<a href="../reference/loaders/vendors/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/vendors.schema.json">Copy URL</button></td></tr>

    <tr data-rs-cat="stories"><td><a href="../schemas/dialogue.schema.json"><code>dialogue.schema.json</code></a></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Conversations, branches &amp; choices (<a href="../reference/loaders/dialogue/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/dialogue.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="stories"><td><a href="../schemas/journal.schema.json"><code>journal.schema.json</code></a></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Journal entries &amp; recipe discovery pages (<a href="../reference/loaders/journal/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/journal.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="stories"><td><a href="../schemas/lore.schema.json"><code>lore.schema.json</code></a></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Books, notes &amp; lore records (<a href="../reference/loaders/lore/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/lore.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="stories"><td><a href="../schemas/quests.schema.json"><code>quests.schema.json</code></a></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Quest chains, objectives &amp; rewards (<a href="../reference/loaders/quests/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/quests.schema.json">Copy URL</button></td></tr>

    <tr data-rs-cat="presentation"><td><a href="../schemas/enums.schema.json"><code>enums.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Named enum additions (<a href="../reference/loaders/enums/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/enums.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="presentation"><td><a href="../schemas/mounts.schema.json"><code>mounts.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>JSON &amp; cooked mounts, Spellbook categories, unlocker items &amp; player components (<a href="../experimental/reference/loaders/mounts/">1.0 mounts loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/mounts.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="presentation"><td><a href="../schemas/nameplates.schema.json"><code>nameplates.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>In-world nameplate displays (<a href="../reference/loaders/nameplates/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/nameplates.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="presentation"><td><a href="../schemas/niagara.schema.json"><code>niagara.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Niagara VFX parameter adjustments (<a href="../reference/loaders/niagara/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/niagara.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="presentation"><td><a href="../schemas/players.schema.json"><code>players.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Player profiles &amp; appearance rules (<a href="../reference/loaders/players/">loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/players.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="presentation"><td><a href="../schemas/skills.schema.json"><code>skills.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>Custom skills, XP triggers &amp; perks (<a href="../experimental/reference/loaders/skills/">1.0 skills loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/skills.schema.json">Copy URL</button></td></tr>
    <tr data-rs-cat="presentation"><td><a href="../schemas/spells.schema.json"><code>spells.schema.json</code></a></td><td><span class="rs-badge rs-badge--amber">1.0 Pre-release</span></td><td>UtilityMagic spells, patches, combinations &amp; detection FX (<a href="../experimental/reference/loaders/spells/">1.0 spells loader</a>)</td><td><button type="button" class="rs-copy-btn" data-rs-copy="https://gh0sted5456-us.github.io/RuneSchema/schemas/spells.schema.json">Copy URL</button></td></tr>
  </tbody>
</table>

Reflected game properties are not an exhaustive schema field database. The
GitHub Pages build keeps all loader schemas alongside the five focused schemas
above.

## Validation expectations {#validation-expectations}

- Unknown schema fields are rejected where strict schemas apply.
- Give each key one value — duplicate keys are rejected by strict readers.
- Target resolution must be unambiguous.
- Loaded object fields and row layouts are validated before applying edits.
- Strict registry ownership conflicts reject registration. Ordinary field
  overrides can intentionally replace an earlier mod's value; keep overrides
  small and document load order.

A schema check alone does not resolve a cooked object, confirm a native
property, or prove gameplay/save compatibility. Follow the
[operator guide](modders/append-and-targeted-patches.md) and
[testing checklist](modders/testing-and-compatibility.md).
