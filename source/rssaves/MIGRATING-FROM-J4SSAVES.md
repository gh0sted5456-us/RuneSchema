# Moving your mod from J4SSaves to RSSaves

J4SSaves is now **RSSaves**, a plugin bundled with **RuneSchema 0.9.0.9 and newer**.
RSSaves is the same save code (J4SSaves 1.3.2) with the same data, so your
players' saved sections carry over without any action.

The last J4SSaves release, **2.0.0**, only hands over to RSSaves. It saves
nothing and no longer provides the J4SSaves API.

## What you need to change

| Your mod uses | Change needed |
| --- | --- |
| Lua functions (`J4SSavesReadV1` and the rest) | **None.** Optionally prefer the `RSSaves*` names (below). |
| Blueprint events (`J4SSaves_SectionRequestV1` / `J4SSaves_SectionResultV1`) | **None.** The event names stay the same. |
| The C header (`J4SSaves.h`), loading J4SSaves' `dlls/main.dll` | **Yes.** Load `RSSaves.dll` instead (below). |
| Your mod page or requirements | Say "requires RuneSchema 0.9.0.9 or newer (includes RSSaves)" instead of J4SSaves. |

These stay exactly as they were:

- your section owner ID (for example `publisher.mod`), revisions, schemas and payloads;
- the data on players' PCs: `%LOCALAPPDATA%\J4SSaves\J4SSaves.sqlite3`, and the
  `"J4SSaves"` section inside character saves;
- status names and codes (`ok`, `missing`, `conflict`, … / `J4S_OK`, `J4S_MISSING`, …);
- save receipts (`EmbeddedRevisionV1`): a write is on disk once a later
  acknowledged save embeds it, as before;
- Steam and PC Game Pass support. Like J4SSaves, RSSaves runs on the player's
  own game, not on dedicated servers.

## Lua

The J4SSaves functions are still registered in every UE4SS Lua mod, with the
same arguments. RSSaves also registers each one under an RSSaves name:

| J4SSaves name | RSSaves name |
| --- | --- |
| `J4SSavesReadV1(guid, owner, #guid, #owner)` | `RSSavesReadV1` |
| `J4SSavesWriteV1(guid, owner, revision, schema, payload, #guid, #owner, #payload)` | `RSSavesWriteV1` |
| `J4SSavesDeleteV1(guid, owner, revision, #guid, #owner)` | `RSSavesDeleteV1` |
| `J4SSavesListV1(guid, #guid)` | `RSSavesListV1` |
| `J4SSavesEmbeddedRevisionV1(guid, owner, #guid, #owner)` | `RSSavesEmbeddedRevisionV1` |

To work with RSSaves and with a player who still runs J4SSaves 1.3.2, look up
the RSSaves name first and fall back to the J4SSaves name. While J4SSaves 1.3.2
is installed, RSSaves stays off, and only the J4SSaves names exist.

```lua
local function savesApi(name)
    return _G["RSSaves" .. name] or _G["J4SSaves" .. name]
end

local function readSection(guid, owner)
    local read = savesApi("ReadV1")
    if type(read) ~= "function" then return "unavailable" end
    return read(guid, owner, #guid, #owner)
end
```

As before, look the functions up when you use them rather than once at load.

## Blueprint (cooked paks)

Nothing changes. Keep calling `J4SSaves_SectionRequestV1` and keep your
`J4SSaves_SectionResultV1` function. RSSaves answers them with the same
operations: read, write, delete, list and receipt. There are no RSSaves-named
Blueprint events.

## C and C++

J4SSaves told native mods to load exports from its exact
`ue4ss/Mods/J4SSaves/dlls/main.dll`. **That no longer works.** J4SSaves 2.0.0
puts an empty DLL at that path, so the old save code can't load next to RSSaves.

RSSaves is `RuneSchema/dlls/plugins/RSSaves/dll/RSSaves.dll`. Find it by its
module name. It exports both the RSSaves names (`RSSaves.h`) and the J4SSaves
names (`J4SSaves.h`), with identical signatures:

```cpp
#include "RSSaves.h"   // includes J4SSaves.h: the status codes are unchanged

using ReadV1 = int (*)(const char*, const char*, int64_t*, int32_t*, void*, uint32_t, uint32_t*);

ReadV1 FindRead() {
    if (HMODULE rssaves = GetModuleHandleW(L"RSSaves.dll"))
        if (auto read = reinterpret_cast<ReadV1>(GetProcAddress(rssaves, "RSSavesReadV1")))
            return read;
    return nullptr;  // optional: fall back to how you found J4SSaves 1.3.2
}
```

- RuneSchema loads RSSaves.dll while it starts. If your mod starts before RuneSchema,
  look the module up when you first need it (for example at `on_unreal_init`), not in
  `start_mod`.
- While a player still runs J4SSaves 1.3.2, RSSaves stays off. Its calls then return
  `J4S_UNAVAILABLE`, and the J4SSaves 1.3.2 DLL is the one to call. If you support those
  players, keep your old lookup as a fallback.

## Telling your players

> This mod saves its data through RSSaves, which comes with RuneSchema 0.9.0.9
> and newer. If you used J4SSaves: install RuneSchema, then remove
> `ue4ss/Mods/J4SSaves` (or update it to 2.0.0, which only points to RSSaves).
> Your saved data is kept. RSSaves uses the same files.

Players change RSSaves' options in **Settings Menu (F6) → RuneSchema → Saves**
or in Helpy. Their J4SSaves settings are copied over once, automatically.

## Also new in RSSaves

- When a player removes a mod that adds skills or items, RuneSchema takes those
  entries out of the character load so the character still loads. RSSaves keeps
  them with the character, and they come back when the mod is installed again.
  It keeps whole items, including equipped ones, and skill XP. Your mod needs
  nothing for this.
- Character saves written by RSSaves load with J4SSaves 1.3.2, and the other
  way round.

## Questions

Ask in the RuneSchema channels, or contact Jonesing4Space through the official
release page. RSSaves is J4SSaves by Jonesing4Space and keeps its license
(`license-jonesing4space.txt`).
