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
| Add enemy or chest drops without mod conflicts | `loot` (`LootTables`, `EnemyLoot`, `ItemSets`, `ItemSetRolls`) | Additive merges never clobber other mods' drops. |
| Add crops, growth stages, compost, water, or seeds | `farming` | Pair with `recipes` or `loot` for seed sources. |
| Add custom trees, sapling growth stages, or tree seeds | `trees` | Pair with `farming` or `spawns`. |
| Add a building or crafting station | `buildings` + cooked actor/data in `paks` | `recipes` for station output; `quests` for unlocks. |
| Add a recipe to a crafting/processing station | `recipes` | `assets` only if the item also needs tuning. |
| Add a standalone perk to any vanilla or mod skill | `perks` (all 9 `SkillPerkModule_*` types) | Inherently save-safe; unlocked dynamically by level. |
| Add a custom prayer or god | `prayers` (`NewPrayers`, `NewGods`, `Prayers`, `Gods`) | Auto-generates `SkillPerkModule_Prayer` unlocks and SafeSave cleanup. |
| Add a weapon oil, imbue, or enchantment | `weaponeffects` (`HeldEquipmentEffectData`) | Automatic SafeSave cleanup on removal. |
| Clone or tune a combat spell or weapon special | `abilities` (`ModularAbilityData` + `ModulePatches`) | Deep-clones targeted `AbilityModule_Static` subobjects cleanly. |
| Add a custom skill with XP hooks &amp; perks | `skills` (JSON `NewSkills` or cooked `SkillData` in `paks`) | Follow [Custom skills &amp; perks](modders/custom-skills.md); pair with `spells` / `perks`. |
| Add or tune a UtilityMagic spell, combination, or detection FX | `spells` (`NewSpells`, `UtilitySpells`, `Combinations`, `DetectionFX`, `RequirementText`) | Follow [Utility spells](modders/utility-spells.md); add `paks` only for custom cooked GEs/BPs. |
| Add a custom mount variant, cooked creature mount, or 3D flight mount | `mounts` (`NewMounts`, `Mounts`, `Categories`, `PlayerComponents`) | Follow [Custom mounts](modders/custom-mounts.md); add `paks` for custom meshes/AnimBPs/flight components. |
| Add a custom pet, familiar, or boss AI archetype | `followers` or `ai` | Pair with `spawns` or `events`. |
| Tune weather profiles, world difficulty sliders, or Runecrafting altars | `weather`, `difficulty`, or `runecrafting` | Zero runtime ticking; applied once at startup. |
| Add FTUE tutorial hints, fixed HUD text, player/world hooks, emotes, or status HUD icons | `notifications`, `hooks`, `emotes`, or `statuseffects` | Pair with `quests` or `dialogue`. |
| Add a custom world region, map tab, or island level | `regions` (+ `RegionBridge` far-region NavMesh, weather &amp; UtilityMagic) | Follow [Custom regions &amp; maps](modders/custom-regions.md); reference in `quests`/`journal`/`spawns`. |
| Add a quest-driven character | `quests`, `npc`, and `dialogue` | `events`, `spawns`, `journal`, or `lore`. |
| Offer craftable quest contracts on a Quest Board | `quests`, `assets`, and `recipes` | Follow [Quests &amp; Quest Boards](modders/quests-and-questboards.md). |
| Change supported UI text, font, or color | `blueprints` or `strings` | `paks` only for new cooked fonts or widget classes. |
| Register a large cooked catalogue | Mod-owned cooked registry in `paks` | Ordinary loaders only for focused patches. |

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
    <button type="button" class="rs-chip" data-rs-filter-cat="all" aria-pressed="true">All (46)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="content" aria-pressed="false">Content (9)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="combat" aria-pressed="false">Combat &amp; Progression (7)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="world" aria-pressed="false">World &amp; Nature (15)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="stories" aria-pressed="false">Stories (4)</button>
    <button type="button" class="rs-chip" data-rs-filter-cat="presentation" aria-pressed="false">Presentation (8)</button>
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
    <tr data-rs-cat="content"><td><code>containers</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Bulk liquid/fill container definitions (water, compost, potion fluids)</td><td><a href="../reference/loaders/containers/">Guide</a> · <a href="../schemas/containers.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>equipment</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Supported equipment behavior &amp; slot rules</td><td><a href="../reference/loaders/equipment/">Guide</a> · <a href="../schemas/equipment.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>loot</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Conflict-free additive merges for native enemy, chest &amp; item-set loot DataTables</td><td><a href="../reference/loaders/loot/">Guide</a> · <a href="../schemas/loot.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>raw</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Rows in existing game or mod DataTables</td><td><a href="../reference/loaders/raw/">Guide</a> · <a href="../schemas/raw.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>recipes</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Crafting, processing, dismantling &amp; station placement</td><td><a href="../reference/loaders/recipes/">Guide</a> · <a href="../schemas/recipes.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>registry</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Native-registry references (36 lanes), presentation &amp; action declarations</td><td><a href="../reference/loaders/registry/">Guide</a> · <a href="../schemas/registry.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="content"><td><code>strings</code></td><td><span class="rs-badge rs-badge--neutral">Content</span></td><td>Supported text &amp; localization replacements</td><td><a href="../reference/loaders/strings/">Guide</a> · <a href="../schemas/strings.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="combat"><td><code>abilities</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>ModularAbilityData combat spells, weapon specials &amp; AbilityModule_Static patches</td><td><a href="../reference/loaders/abilities/">Guide</a> · <a href="../schemas/abilities.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="combat"><td><code>perks</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>Standalone SkillPerkData for vanilla or mod skills across all 9 SkillPerkModule types</td><td><a href="../reference/loaders/perks/">Guide</a> · <a href="../schemas/perks.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="combat"><td><code>prayers</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>PrayerDataAsset, GodDataAsset &amp; auto-generated SkillPerkModule_Prayer unlocks</td><td><a href="../reference/loaders/prayers/">Guide</a> · <a href="../schemas/prayers.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="combat"><td><code>runecrafting</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>Runecrafting altar tuning, difficulty cracks, colors &amp; bonus XP multipliers</td><td><a href="../reference/loaders/runecrafting/">Guide</a> · <a href="../schemas/runecrafting.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="combat"><td><code>skills</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>JSON &amp; cooked SkillData enrollment, XP hooks, perks &amp; minor stat bands</td><td><a href="../reference/loaders/skills/">Guide</a> · <a href="../modders/custom-skills/">How-to</a> · <a href="../schemas/skills.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="combat"><td><code>spells</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>UtilityMagic spells, skill unlocks, tuning patches, combinations &amp; detection FX</td><td><a href="../reference/loaders/spells/">Guide</a> · <a href="../modders/utility-spells/">How-to</a> · <a href="../schemas/spells.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="combat"><td><code>weaponeffects</code></td><td><span class="rs-badge rs-badge--amber">Combat &amp; Progression</span></td><td>HeldEquipmentEffectData weapon oils, imbues, enchants &amp; on-hit/crit/equip GEs</td><td><a href="../reference/loaders/weaponeffects/">Guide</a> · <a href="../schemas/weaponeffects.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="world"><td><code>ai</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>AIDataAsset enemy &amp; boss archetypes, combat styles, tags &amp; scaling</td><td><a href="../reference/loaders/ai/">Guide</a> · <a href="../schemas/ai.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>buildings</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Buildable pieces, placement rules, costs &amp; station settings</td><td><a href="../reference/loaders/buildings/">Guide</a> · <a href="../schemas/buildings.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>courses</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Supported course records</td><td><a href="../reference/loaders/courses/">Guide</a> · <a href="../schemas/courses.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>difficulty</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>DifficultySettingData world sliders, toggles &amp; preset defaults</td><td><a href="../reference/loaders/difficulty/">Guide</a> · <a href="../schemas/difficulty.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>effects</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Supported gameplay effects</td><td><a href="../reference/loaders/effects/">Guide</a> · <a href="../schemas/effects.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>events</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Encounters and event stages</td><td><a href="../reference/loaders/events/">Guide</a> · <a href="../schemas/events.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>farming</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Farm crops, growth stages, compost, water &amp; seed bindings</td><td><a href="../reference/loaders/farming/">Guide</a> · <a href="../schemas/farming.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>followers</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>FollowerDataAsset pets, summons &amp; spirit familiars</td><td><a href="../reference/loaders/followers/">Guide</a> · <a href="../schemas/followers.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>hooks</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>PlayerHook &amp; WorldHook onboarding and progression triggers</td><td><a href="../reference/loaders/hooks/">Guide</a> · <a href="../schemas/hooks.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>npc</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Transient NPC actors and world interactions</td><td><a href="../reference/loaders/npc/">Guide</a> · <a href="../schemas/npc.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>regions</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Custom world regions, map bounds, banners, far-region NavMesh &amp; island streaming</td><td><a href="../reference/loaders/regions/">Guide</a> · <a href="../modders/custom-regions/">How-to</a> · <a href="../schemas/regions.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>spawns</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Enemies, resources, props &amp; placed actors</td><td><a href="../reference/loaders/spawns/">Guide</a> · <a href="../schemas/spawns.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>trees</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>TreeData, TreeGrowStagesDataAsset saplings &amp; HeldTreeSeedData bindings</td><td><a href="../reference/loaders/trees/">Guide</a> · <a href="../schemas/trees.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>vendors</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>Shops and merchant offers</td><td><a href="../reference/loaders/vendors/">Guide</a> · <a href="../schemas/vendors.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="world"><td><code>weather</code></td><td><span class="rs-badge rs-badge--ok">World &amp; Nature</span></td><td>DynamicWeatherProfile simulation entries &amp; regional weather profiles</td><td><a href="../reference/loaders/weather/">Guide</a> · <a href="../schemas/weather.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="stories"><td><code>dialogue</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Conversations and branching choices</td><td><a href="../reference/loaders/dialogue/">Guide</a> · <a href="../schemas/dialogue.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="stories"><td><code>journal</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Journal entries and recipe pages</td><td><a href="../reference/loaders/journal/">Guide</a> · <a href="../schemas/journal.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="stories"><td><code>lore</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Books and readable lore records</td><td><a href="../reference/loaders/lore/">Guide</a> · <a href="../schemas/lore.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="stories"><td><code>quests</code></td><td><span class="rs-badge rs-badge--info">Stories</span></td><td>Quest definitions and objectives</td><td><a href="../reference/loaders/quests/">Guide</a> · <a href="../schemas/quests.schema.json">Schema</a></td></tr>

    <tr data-rs-cat="presentation"><td><code>emotes</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>EmoteData player animations, icons &amp; montages</td><td><a href="../reference/loaders/emotes/">Guide</a> · <a href="../schemas/emotes.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>enums</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Named enum value additions</td><td><a href="../reference/loaders/enums/">Guide</a> · <a href="../schemas/enums.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>mounts</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>JSON &amp; cooked MountDataAsset enrollment, Spellbook mount categories, unlocker items &amp; player components</td><td><a href="../reference/loaders/mounts/">Guide</a> · <a href="../modders/custom-mounts/">How-to</a> · <a href="../schemas/mounts.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>nameplates</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>In-world nameplate displays</td><td><a href="../reference/loaders/nameplates/">Guide</a> · <a href="../schemas/nameplates.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>niagara</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Niagara visual-effect settings</td><td><a href="../reference/loaders/niagara/">Guide</a> · <a href="../schemas/niagara.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>notifications</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>FTUE tutorial popups/videos &amp; FixedTextNotificationData tag text maps</td><td><a href="../reference/loaders/notifications/">Guide</a> · <a href="../schemas/notifications.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>players</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>Player profiles and appearance rules</td><td><a href="../reference/loaders/players/">Guide</a> · <a href="../schemas/players.schema.json">Schema</a></td></tr>
    <tr data-rs-cat="presentation"><td><code>statuseffects</code></td><td><span class="rs-badge rs-badge--amber">Presentation</span></td><td>StatusEffectData HUD icons, progress bars, colors &amp; idle poses</td><td><a href="../reference/loaders/statuseffects/">Guide</a> · <a href="../schemas/statuseffects.schema.json">Schema</a></td></tr>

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

- **New weapon**: `paks` (mesh, icon, Blueprint, cooked item) → `assets` (load &amp; tune) → `recipes` (craftable) → `weaponeffects` (imbues/oils) → `journal` (discovery) → `equipment` (optional special behavior).
- **New station**: `paks` (station actor &amp; building data) → `buildings` (cost, placement, stability) → `recipes` (station recipes) → `strings`/`blueprints` (optional UI text).
- **New crop &amp; tree pack**: `farming` (crops, stages, compost, water, seeds) + `trees` (felling &amp; sapling growth) + `loot` (additive drop tables) + `perks` (standalone Farming/Woodcutting skill perks).

## Open the detailed loader reference {#open-the-detailed-loader-reference}

- **Content**: [assets](reference/loaders/assets.md), [blueprints](reference/loaders/blueprints.md), [containers](reference/loaders/containers.md), [equipment](reference/loaders/equipment.md), [loot](reference/loaders/loot.md), [raw tables](reference/loaders/raw.md), [recipes](reference/loaders/recipes.md), [registry](reference/loaders/registry.md), [strings](reference/loaders/strings.md).
- **Combat &amp; Progression**: [abilities](reference/loaders/abilities.md), [perks](reference/loaders/perks.md), [prayers](reference/loaders/prayers.md), [runecrafting](reference/loaders/runecrafting.md), [skills](reference/loaders/skills.md), [spells](reference/loaders/spells.md), [weaponeffects](reference/loaders/weaponeffects.md).
- **World &amp; Nature**: [ai](reference/loaders/ai.md), [buildings](reference/loaders/buildings.md), [courses](reference/loaders/courses.md), [difficulty](reference/loaders/difficulty.md), [effects](reference/loaders/effects.md), [events](reference/loaders/events.md), [farming](reference/loaders/farming.md), [followers](reference/loaders/followers.md), [hooks](reference/loaders/hooks.md), [NPCs](reference/loaders/npc.md), [regions](reference/loaders/regions.md), [spawns](reference/loaders/spawns.md), [trees](reference/loaders/trees.md), [vendors](reference/loaders/vendors.md), [weather](reference/loaders/weather.md).
- **Stories**: [dialogue](reference/loaders/dialogue.md), [journal](reference/loaders/journal.md), [lore](reference/loaders/lore.md), [quests](reference/loaders/quests.md).
- **Presentation**: [emotes](reference/loaders/emotes.md), [enums](reference/loaders/enums.md), [mounts](reference/loaders/mounts.md), [nameplates](reference/loaders/nameplates.md), [niagara](reference/loaders/niagara.md), [notifications](reference/loaders/notifications.md), [players](reference/loaders/players.md), [statuseffects](reference/loaders/statuseffects.md).

## File order &amp; compatibility patches

Prefix filenames numerically (`10-items.jsonc`, `20-patches.jsonc`,
`90-compatibility.jsonc`) so base definitions load before adjustments inside
the same loader. Mod-folder order comes from `runeschema.txt`. For cross-mod
compatibility, ship a small separate bridge folder ordered after both base
mods rather than overwriting another mod's cooked PAK paths.
