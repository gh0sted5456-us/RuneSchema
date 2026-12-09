---
channel: experimental
promote_to: COMPATIBILITY.md
---

# Game Pass PC Direct Connect

!!! info "Experimental · in development"
    Game Pass native-menu restoration. Live join acceptance is tracked separately.

**Experimental candidate: 1.0.0.J00006.** This restores the game's existing
**Play → Online → Direct** tab in the Windows Game Pass client. It does not
apply to an Xbox console, Steam/Epic, or a dedicated-server process.

The detected runtime source lane is checked **before** signature resolution or
hook registration. Only the Game Pass client lane can register the native gate
and menu observer; Steam/Epic, dedicated-server and unknown lanes return without
registering either. A matching byte signature alone cannot activate this fix in
another lane, even when the same RuneSchema package is installed there.

The current Game Pass build contains the Direct panel but collapses its tab
and explicitly rejects that tab in the native switcher. RuneSchema restores
the tab container after menu initialization and narrowly adjusts that rejection.
The native IP/port, password, world-type, character-selection and join flow
continue to run. Account sign-in, multiplayer privileges, content restrictions,
crossplay and server authentication remain game-owned.

Enter the server's address in the native Direct panel, select the appropriate
world type, and join using a compatible character. An open tab does not prove
that the destination is reachable or that the server accepts this client.

The native function must uniquely match an executable unwind entry, and its
online-check/Direct-tab branch context must match the inspected build. If it
does not, the hook stays inactive and reports `[DIRECT-CONNECT][INACTIVE]`.
`[DIRECT-CONNECT][READY]` reports that the native tab was restored; it is not a
successful connection receipt. Keep the original UE4SS host and storefront setup.

Regression checks cover client/server lane isolation, all byte-sized tab values,
preservation of other CPU flags, changed/truncated native code, and the captured
Game Pass function. Live connection acceptance is recorded separately from these
checks.
