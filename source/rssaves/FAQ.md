# J4SSaves 1.3.2 FAQ

### Which ZIP do I install?

Install `J4SSave.zip`. The Modders Resource ZIP is for authors. J4SSaves
runs on Windows with UE4SS on Steam and PC Game Pass.

### Can I keep my character?

Yes. Save as usual in the same slot. An imported Steam copy keeps the same
GUID and creates a new Xbox slot. Updating an existing Xbox slot is still
under test.

### Does Steam Cloud sync to Xbox?

Each platform syncs its own native slots. To transfer a copy, export the
JSON and follow the import steps in the player ZIP. Keep the matching mods
installed. The JSON contains character data and any embedded API sections.

### Can I put exports on another drive?

With the game closed, move your exports to a dedicated folder. Create a
directory junction at `%LOCALAPPDATA%\J4SSaves\saves` that points there.
Enable **Keep a shareable character JSON** and **Allow a linked saves folder**.
For manual settings, use `{"PortableJson":true,"FollowSaveFolderLink":true}`.
Keep the target separate from live Steam and Xbox save folders.

### Can a lower save counter block a normal character save?

No. RSSaves 1.4.2 accepts the game's native counter on Steam and Game Pass,
including dedicated-server sessions. A successful native read takes priority
over the previous journal copy. See [native recovery](SAVE-DESIGN.md) for
the retained revisions and confirmation rules.

### Which copy wins if both games export the same character?

The higher save generation wins. A same-generation conflict keeps the
existing export and reports the conflict in the log. Keep dated copies if
you want history.

### What should I back up?

Back up the native character save and `%LOCALAPPDATA%\J4SSaves` with the game
closed. Include the junction's target folder if you use one. Save
`settings.json` if you want to keep your menu choices. Older
`portable-settings.txt` preferences migrate on the next launch; that file is kept.

### What happens if I remove a mod?

Its J4SSaves API section stays available if it returns. Recovery of native
items and progress removed by the game is still in development.

### Can mods share a save without sharing data?

Yes. Each mod has its own section per character. Start with the
[modder guide](MODDER-GUIDE.md).

### Does this replace native character loading?

In experimental 1.3.0, yes. J4SSaves supplies the whole native character
document and its mod sections at the existing load boundary. Saves still use
the original Steam file or Xbox slot, so platform sync keeps the same slot.

### Does it bypass every corrupt-save error?

It enables the game's relaxed persistence policy and can recover a character
from an intact matching primary copy. It cannot recover unidentifiable bytes,
roll a newer native character back silently, or repair a binary world save.
A healthy appearance section is not proof that the native character or world
loaded. RuneSchema's world cleanup and character-acceptance hooks are separate.
