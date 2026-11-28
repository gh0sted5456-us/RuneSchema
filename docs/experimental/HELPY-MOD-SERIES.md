---
channel: experimental
promote_to: HELPY-MOD-SERIES.md
---

!!! info "Experimental · feature branch"
    Built and unit-tested, not yet in a candidate. Not yet checked in a live Helpy session.
    [Experimental overview](index.md).

# Mod series in Helpy

Some mods come as a set, such as a pack of dye mods, one per colour. In Helpy's item
browser a **series** shows that set as one source, **Dyes (6 mods)**, rather than six
separate entries. Picking the series shows items from every mod in it.

## Mark a mod as part of a series (mod authors)

Add one line to the mod's `ID.txt`:

```ini
ModID=Dye_GoldTrim
Name=Gold Trim Dyes
Series=Dyes
```

Give every mod in the set the same `Series` name. Case, spaces and punctuation don't
matter, so `Dyes` and `dyes` are the same series. `ModSeries=` works too. A mod with a
`mod.json` can use `"series": "Dyes"` instead. If both are set, `ID.txt` wins.

- Up to 96 characters, with no control characters.
- A series needs at least two installed mods. With only one installed, that mod shows on its
  own.
- A series filter covers up to 32 mods.

Series only affect how mods are presented. Mod IDs, folders, load order and saves don't
change.

## Group or ungroup mods yourself

In Helpy, open **Mods**, right-click a mod and choose **Set nickname & series...**

- Type a **Series** name to put the mod in that series. Mods you give the same name are
  grouped, whatever their own `ID.txt` says.
- Turn on **Keep this mod out of any series** to list the mod on its own.
- Leave the field empty to use the mod's own series.

Your choices are saved with your other Helpy labels and apply only on this computer.

## In the item browser

- The **Source** list shows each series once, with how many mods are in it. Hover over it
  to see the member mods.
- To pick a single member, type its name in the source search. Members show indented under
  their series.
- `source:Dyes` in the item search selects the series, just as `source:` does for a single mod.

Mods from before `Series=` existed keep their built-in families: Dyes, Spears & Scythes,
Flintlock Pistols and Shadowmancer. A declared series or your own grouping replaces them.

## Hide a series or mod from normal search

Mods with hundreds of variants, like dye packs, can crowd every search. Right-click a series
or a mod in the **Source** list and choose **Hide from normal search**.

- While no source is picked, searches leave its items out, so pages fill with everything
  else and fill faster. The Source box shows how many mods are hidden.
- To search a hidden series or mod, pick it in the Source list. It's still marked
  "hidden" there.
- Right-click it again and choose **Show in normal search** to bring it back.
- Hiding a series hides each of its mods. The choice is saved in Helpy's personalization
  file, the same place as nicknames and series.

The game itself skips hidden mods while it searches, so they cost no search time. With an
older RuneSchema core, Helpy still hides them from the results, but the game spends time
finding them first.

## Compatibility

Filtering by a series needs a RuneSchema core with this change. Helpy sends the
member list as `__helpyowners:<mod>,<mod>`, and older cores don't understand it. Picking a
single mod works with any core.
