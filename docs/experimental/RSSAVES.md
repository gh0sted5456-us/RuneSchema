---
channel: experimental
promote_to: RSSAVES.md
---

!!! info "Experimental · 0.9.0.9"
    RSSaves ships in the experimental 0.9.0.9 runtime and has not been tested in game yet.
    For the current public package, see [stable downloads](../CURRENT-RELEASE.md).
    [Experimental overview](index.md).

# RSSaves character saves

RSSaves is J4SSaves by Jonesing4Space, bundled with RuneSchema as a core plugin.
It does what J4SSaves 1.3.2 does:

- supplies the complete character document when the game loads a slot, and
  combines native progress with mod sections when it saves, on Steam and PC
  Game Pass, keeping the original slot and character GUID;
- applies the game's relaxed persistence setting before characters load;
- keeps the XP of skills whose mod is removed, and restores it when the mod
  returns;
- exports a shareable character JSON and imports a Steam export on PC Game Pass;
- skips the opening cinematic on new characters (on by default).

RSSaves has its own version (1.4.0), separate from RuneSchema's.

## Where it is installed

```text
ue4ss/Mods/RuneSchema/
  dlls/plugins/RSSaves/
    plugin.json
    dll/RSSaves.dll
    scripts/            RSSaves' Lua scripts
    license-jonesing4space.txt
```

RuneSchema's plugin host loads it. It needs no `mods.txt` line. To turn it off,
set `RSSaves : 0` in `RuneSchema/settings/plugins.txt` and restart.
RSSaves does not run on dedicated servers.

## Your existing J4SSaves data

RSSaves keeps using J4SSaves' data where it already is. Nothing is moved,
copied or renamed:

| Data | Location |
| --- | --- |
| Mod sections, kept skills and full character copies | `%LOCALAPPDATA%\J4SSaves\J4SSaves.sqlite3` |
| Game Pass log and journal | `%LOCALAPPDATA%\J4SSaves\WinGdkPreview.log`, `WinGdkNative.sqlite3` |
| Steam log | `%LOCALAPPDATA%\J4SSaves\NativeLoad.log` |
| Shareable exports | `%LOCALAPPDATA%\J4SSaves\saves\` |
| Game Pass import | `%LOCALAPPDATA%\J4SSaves\import-character.json` |

Character saves keep their `"J4SSaves"` section. A character saved by RSSaves
loads with J4SSaves 1.3.2, and the other way round.

Your J4SSaves options (in `ue4ss/Mods/J4SSaves/settings.json`) are copied into
RuneSchema's settings once; see [Settings](#settings).

## If J4SSaves is still installed {#j4ssaves-installed}

J4SSaves and RSSaves hook the same load and Xbox save functions, so only one
can run. When the standalone J4SSaves is loaded, RSSaves does nothing and
logs:

```text
[RSSaves] J4SSaves is installed (...\Mods\J4SSaves\dlls\main.dll). RSSaves is standing down so that only one save mod runs. Remove ue4ss/Mods/J4SSaves to use RSSaves.
```

While it stands down, RSSaves registers no hooks or Lua functions, and its own
C exports return `J4S_UNAVAILABLE`.

J4SSaves keeps working as before. To switch to RSSaves, close the game, delete
`ue4ss/Mods/J4SSaves` (or set `J4SSaves : 0` in `ue4ss/Mods/mods.txt`), and
start the game. Your saves and `%LOCALAPPDATA%\J4SSaves` data are not touched.

## Settings {#settings}

RSSaves' options are RuneSchema settings. They have the same four options as J4SSaves:

| Option | `settings.ini` key | Default |
| --- | --- | --- |
| Keep a shareable character JSON | `portableJson` | `false` |
| Allow a linked saves folder | `followSaveFolderLink` | `false` |
| Keep mod data in a companion save | `companionSections` | `false` |
| Skip the opening cinematic on new characters | `skipNewCharacterIntro` | `true` |

Change them in any of these places:

- **Settings Menu (F6) → RuneSchema → Saves**;
- Helpy's RuneSchema settings, **Saves** tab, **RSSaves character saves**;
- by hand in `RuneSchema/settings/settings.ini`, under `[rssaves]`.

Changes apply on the next character load or save, with no restart.

When `settings.ini` has no `[rssaves]` section yet and `ue4ss/Mods/J4SSaves/settings.json`
exists, RSSaves copies its values into a new `[rssaves]` section once, at startup.
It keeps the previous file as `settings/settings.ini.before-rssaves` and logs
`Copied J4SSaves settings`. J4SSaves' own file is not changed, and later
changes to it are not copied.

## When you remove a mod {#removed-mods}

The game refuses to load a character whose save lists a skill or item that no
mod registers anymore. Before each character load, RuneSchema removes those
entries from the load. RSSaves keeps them with the character, and they come
back when you install the mod again:

| Removed | Kept in | Comes back |
| --- | --- | --- |
| A skill's XP | `j4ssaves.kept-skills` (the record J4SSaves 1.3.2 already used) | on the next load, as the skill entry with its XP |
| A bag or personal-inventory item | `rssaves.kept-items`, the whole item | in its old slot, or the first free slot if that one is taken |
| An equipped item | `rssaves.kept-items`, the whole item | in its equipment slot, or in the bag if that slot is taken |

Perks are not stored in the save. They follow the skill's level, so a kept
skill's perks return with it.

Both records are mod sections, so they travel inside the character save like any
other RSSaves section. The UE4SS log reports each load, for example:

```text
[PERSISTENCE-PRUNER][RSSAVES] kept items=2 kept skills=1 restored items=0 retired=0 still kept=2.
```

A kept item whose GUID is already in the save (you got it back another way) is
retired without changes. RuneSchema keeps only what its certified registries
prove is missing, the same rule its cleanup always used. The whole original
load is still backed up before each cleanup. Without RSSaves (turned off, or
standing down for a standalone J4SSaves), cleanup removes entries as before and
keeps nothing. J4SSaves 1.3.2 keeps skill XP on its own, but not items.

## For mod authors

The J4SSaves API keeps working unchanged, and RSSaves adds the same calls under
its own name:

| J4SSaves name (still works) | RSSaves name |
| --- | --- |
| Lua `J4SSavesReadV1`, `WriteV1`, `DeleteV1`, `ListV1`, `EmbeddedRevisionV1` | `RSSavesReadV1`, ... |
| C exports in `J4SSaves.h` | the same calls in `RSSaves.h` |
| Blueprint `J4SSaves_SectionRequestV1` / `J4SSaves_SectionResultV1` | unchanged |
| Section owners such as `jonesing4space.jbm`, `j4ssaves.kept-skills` | unchanged |

The Lua functions are registered in every UE4SS Lua mod, as before. Native
callers find the DLL with `GetModuleHandleW(L"RSSaves.dll")` instead of
looking for J4SSaves' `main.dll`. Section data, owners, revisions and receipts
are shared between the two names. The J4SSaves author guides are in
[`source/rssaves`](https://github.com/gh0sted5456-us/RuneSchema/tree/experimental/source/rssaves).

## Plugin host change

Plugins can now export an optional `RuneSchemaPlugin_OnLuaStart`. RuneSchema
calls it from its UE4SS `on_lua_start` for every Lua mod that starts. See
`RuneSchemaPluginApi.h`. RSSaves uses it to register its Lua functions and to run
its own scripts inside RuneSchema's Lua mod.

## Known limits

- Not tested in game yet.
- RSSaves runs only when RuneSchema starts. If RuneSchema stops during
  startup, RSSaves stops too, and characters load the native way.
- Log lines written by the save code still start with `[J4SSaves]`, so existing
  searches keep working.
- Only skills and items are kept. Recipes, quests and journal entries that
  RuneSchema's cleanup removes are not kept.
- An equipped item whose equipment slot is taken goes back into the bag, and only
  into a gap below the bag's highest used slot. Without a gap it stays kept and
  is tried again on the next load.
