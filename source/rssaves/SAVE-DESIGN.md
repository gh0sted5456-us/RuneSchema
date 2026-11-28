# How J4SSaves saves

Experimental 1.3.0: native primary loading is under validation.

Steam writes to the existing character file. J4SSaves adds mod sections
before the game commits that file. PC Game Pass adds sections to the game's
Xbox save transaction. Both paths keep the character GUID and native fields.

Normal saves check the live save interface and document format. Game Pass
imports wait until every roster slot has a verified GUID. A known older
roster layout can supply GUIDs that the game has yet to load.

An API write first commits to the local SQLite database. On the next game
save, J4SSaves embeds those sections unless the player enabled companion mode.
On load, J4SSaves supplies a complete native document through the game's
existing character-load callback. It uses its full local copy when that copy
is newer than the native slot, and adopts a newer native slot rather than
rolling it back. Embedded sections repopulate the mod database; current API
sections are composed into the document the native loader receives.

A failed provider read can be recovered only when the returned metadata
identifies the same character and an intact, compatible primary copy is at
least as recent. Empty or unidentifiable data, unsupported formats and
same-generation native conflicts do not select another character or an older
save. The originals remain unchanged. Load success is not a save receipt.

The engine adapter allocates a new FString through Unreal rather than writing
past the original buffer. Paired hooks keep a borrowed caller buffer alive and
restore its ownership after the native call. After a recovered load, Steam advances from the
generation actually supplied to the engine. A matched write that cannot be
composed or retained reports a save error and keeps the existing slot.

J4SSaves verifies `dom.PersistenceStrictMode=0` at startup and before native
character-load boundaries. It leaves native decoding in place. The setting
allows missing mod records; it cannot manufacture missing native bytes or
prove that a world entered successfully.

After the game acknowledges a native save on disk, J4SSaves records which
section revisions that save embedded (a save receipt, per character and
runtime). Mods confirm with `J4SSavesEmbeddedRevisionV1`; a database commit
alone is never a receipt. On PC Game Pass the game's disk result is not proof by
itself: the receipt also needs Xbox's successful commit of that same save update,
observed through `XGameSaveSubmitUpdate` or `XGameSaveSubmitUpdateResult`, before
the disk result. Those observers are opt-in (`gamepass-commit-trace.txt` beside
`gamepass-preview.txt`) while the ordering is being proven; without them, Game
Pass records no receipts.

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
