# How RSSaves saves

## Native character saves in 1.4.2

Steam and PC Game Pass own character progress and the native `SaveCount`.
A multiplayer world may report 34 after a local slot reported 55. RSSaves
preserves the counter supplied by the game on both multiplayer and solo
saves. The journal uses its own revision to detect concurrent updates.

RSSaves composes mod sections before Steam replaces its character file or
Game Pass submits an Xbox save update. An API write persists locally until
the next game save embeds it, unless companion mode is enabled. The existing
progress retention and missing-mod recovery policies still apply.

The staged character becomes the journal copy after a successful Steam
replacement with matching readback, or after Xbox confirms the same update.
A valid full native read can also refresh the journal. If the native counter
decreases or repeats, the journal keeps up to four displaced revisions per
character in `native_recovery` in the same SQLite transaction. These are
recovery records, separate from the current character and portable exports.

A failed provider read can use a compatible, intact copy with the same GUID
when its counter is at least as high as the failed record. A roster entry
cannot replace a full character. Loading a character never issues a receipt.

The engine adapter allocates a new FString through Unreal when supplying
a replacement. Paired hooks preserve the borrowed caller buffer and restore
its ownership after the native call.

J4SSaves verifies `dom.PersistenceStrictMode=0` at startup and before native
character-load boundaries. It leaves native decoding in place. The setting
allows missing mod records; it cannot manufacture missing native bytes or
prove that a world entered successfully.

Receipts identify the mod sections in a confirmed game save. Steam requires
a matching game result and file readback. Game Pass requires a successful
Xbox commit, a closed update, and the matching successful game result.
`J4SSavesEmbeddedRevisionV1` returns the native generation for that receipt.
A native generation can repeat or fall. Use each mod section's own revision
to track changes. The optional Game Pass trace setting controls logging only.

Exports are separate copies. A PC Game Pass import checks the native roster,
then creates a new slot through the Xbox provider. J4SSaves confirms the
import after reading back the original JSON.

When a skill mod is removed, a character still loads. J4SSaves checks each
saved skill against the game's live skill registry. It takes unregistered
skills out of that load and keeps their XP in its `j4ssaves.kept-skills`
section. When the skill is registered again, the next load restores that XP.
The record is removed once a game save contains the skill again. Both logs
(`WinGdkPreview.log` for Game Pass, `NativeLoad.log` for Steam) name each kept
or restored skill.

Recovery of native items, recipes, journals, or quests after a mod is removed
is still in development. World saves stay with the game.
