# RuneSchema third-party notices

RuneSchema's own license and ownership statement do not replace upstream
copyrights or licenses. This inventory distinguishes code ancestry from
runtime/build dependencies. Preserve notices supplied with the actual
revisions used, including historical notices not reproduced in this list.

## PalSchema

- Upstream: https://github.com/Okaetsu/PalSchema
- Role: foundation for the schema framework.
- Verified upstream notice: Copyright (c) 2026 Okaetsu.
- License: MIT; complete text in `licenses/PalSchema-MIT.txt`.
- Verified license blob: `8786e078b8aff85ca35b6b573354ab98f1dd82b0`.

This is a copy of the verified upstream license, not a claim that all
RuneSchema-specific historical additions were licensed by Okaetsu.

## UE4SS / RE-UE4SS

- Upstream: https://github.com/UE4SS-RE/RE-UE4SS
- Role: runtime host and C++ build dependency.
- Current CMake default pin: `30afe5fff94a94c2313e220b2002059a080da9a0` (v4.0.0).
- Notice at that pin: Copyright (c) 2022 Narknon.
- Root license: MIT; complete text in `licenses/UE4SS-MIT.txt`.
- Verified license blob: `eee4c931619e9ae3ccf4cd4514732653939dffbc`.

The root MIT license is not a blanket license for all submodules. In
particular, UEPseudo is identified by UE4SS's contribution documentation as
subject to Epic Games' licensing terms. Preserve and review those terms
separately. A copied UE4SS license does not authorize redistribution of
otherwise restricted engine content.

Reference: https://docs.ue4ss.com/dev/contributing.html

## JSON for Modern C++ / nlohmann/json

- Upstream: https://github.com/nlohmann/json
- CMake version: `v3.11.3`.
- Notice in that version: Copyright (c) 2013-2022 Niels Lohmann.
- License: MIT; complete text in `licenses/nlohmann-json-MIT.txt`.
- Verified license blob: `1c1f7a690d815db3a79ea3d4c9138a497e2e7702`.

Preserve embedded notices in the vendored header as well. This copied notice
records the fetched version; it does not replace any different notice in a
vendored or future version.

## Community credits

Abyss (RSDW Modding Community) is credited for the initial corrupt-character
bypass work on which RuneSchema's corrupt-save bypass was based. This credit
records the implementation's origin; it does not replace applicable licenses.

RuneSchema's community member credits, including the original work by
Snorkles, are consolidated in `AUTHORS.md`. That roster is separate from
this dependency inventory. See `LICENSING.md` for the scope of the project's
grant and the treatment of existing contributions.

## Other build and runtime components

The current CMake file also references SafetyHook, Glaze, efsw, Zydis, and
Zycore (including transitive dependencies). Their own notices and terms must
accompany distributions where applicable; they are not covered by this
project's copyright statement. The packaging helper collects license and
notice files available in local build/dependency caches into
`licenses/dependencies/` and records their original relative paths and hashes
in `licenses/dependencies/manifest.json`.

UPX's existing `source/tools/upx/LICENSE`, `COPYING`, and `README` must be
retained with that tool. The UPX compression exception must be distinguished
from the obligations for redistributing the UPX executable itself. Do not
label UPX as MIT or assume that copying its GPL text alone satisfies all
binary-distribution obligations.

Game mappings, cooked containers, art, and other third-party game or engine
material retain their separate rights and terms. This document is an
inventory and notice-preservation policy, not a certification that every
historical archive or transitive component has been audited.

The RuneScape: Dragonwilds wordmark used for game identification on RSMK's Home
transition is third-party game artwork, not RuneSchema MIT-licensed artwork.
The loading-ring asset is a local PNG conversion of Dragonwilds'
`/Game/Art/UI/Loading/T_Load_Spinner`; its artwork likewise retains its original
third-party rights and is not relicensed by RuneSchema. Helpy applies its theme
tint and rotation at presentation time, without needing a runtime icon capture.
RuneScape and Dragonwilds names and marks remain with their respective owners;
this presentation does not imply affiliation or endorsement.

## Lua 5.4.9

The Helpy Mod Menu 2 plugin links Lua for offline configuration parsing.
Source: https://github.com/lua/lua/tree/v5.4.9

Copyright (C) 1994-2026 Lua.org, PUC-Rio.

Permission is hereby granted, free of charge, to any person obtaining
a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Helpy support reader

- Microsoft WebView2 Loader, SDK 1.0.3405.78. The loader uses the machine's
  WebView2 Runtime. See licenses/WebView2-Loader.txt and licenses/WebView2-NOTICE.txt.
- MD4C 0.5.2, MIT. Parses the bundled support guide. See licenses/MD4C-MIT.txt.
- miniz 3.0.2, MIT. Unpacks the browser ad blocker the player chooses to download. See licenses/MINIZ-MIT.txt.
- uBlock Origin Lite, GPL-3.0, by Raymond Hill and contributors. Not included: Helpy downloads it from https://github.com/uBlockOrigin/uBOL-home only when the player turns on ad blocking, and does not modify it.
