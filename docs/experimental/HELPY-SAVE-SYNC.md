---
channel: experimental
promote_to: HELPY-SAVE-SYNC.md
---

!!! info "Experimental · feature branch"
    The sync core and protocol are built and unit-tested between simulated devices, over
    loopback and over TCP on one PC. Not yet tested between two real PCs or with a phone.
    Bluetooth is built but untested, and there is no phone app for it yet.
    [Experimental overview](index.md).

# Helpy Save Sync

Save Sync keeps save files in step across your PCs and phones. It works directly between your
own devices, over your Wi-Fi or Bluetooth. Nothing goes through the internet or a cloud
service.

Every Helpy app syncs the same way. Helpy syncs your characters, and AFK Training, Grand
Exchange and other apps add their own save folders. One pairing covers them all.

## Turn it on and pair a device

1. In Helpy, open **Save Sync** and choose **Turn Save Sync on**. Do the same on the other device.
   It stays on until you turn it off.
2. Choose **Search this Wi-Fi**, then **Pair with** the other device. If it doesn't show up,
   type its address and press Enter.
3. Both screens show a six-digit code. If the codes match, choose **The codes match** on
   **both** devices. If they don't match, cancel: something else is answering.

You can pair up to 16 devices. **Forget** removes a device and its key. You can pair it again
later.

## Sync

Choose **Sync now** next to a paired device. Save Sync compares what each device has against
what the two agreed on at the end of their last sync:

| On this device | On the other | What happens |
|---|---|---|
| unchanged | changed | Their copy is copied here. |
| changed | unchanged | Your copy is sent there. |
| new | missing | Sent. A file that's new on both sides is never overwritten blindly. |
| unchanged | deleted | Removed here, after a backup. |
| changed | changed, different parts of the file | **Merged** on both devices. |
| changed | changed, the same field | **Conflict**: nothing is overwritten. |
| changed | deleted | **Conflict**: your edit is kept. |

**Merging.** Character saves are JSON. When two devices changed different parts of a character,
say Mining XP on the PC and Fishing XP on the phone, both changes are kept. Objects merge field
by field. Lists and single values are replaced as a whole.

**Conflicts.** Your copy stays in place, and the other device's copy is saved under
`save-sync\conflicts`. The Save Sync page lists the fields both devices changed. Choose **Keep
this device's copy** or **Use the other device's copy**, then sync again.

**Several devices.** Each pair of devices keeps its own record of their last sync, so changes
spread through whichever device you sync with. A change made on your phone reaches your laptop
the next time either of them syncs with a device that already has it.

## Safety

- **Backups first.** Save Sync copies every file aside before it replaces or removes it, to
  `%LOCALAPPDATA%\RSDragonwilds\RuneSchema\helpy\save-sync\backups\<time>\`.
- **Never while the game is running.** A device with the game open refuses all writes, because
  the game would overwrite the synced file. Close the game and sync again.
- **No half-written saves.** Each file is written to a temporary file, renamed into place and read
  back.
- **Checked twice.** Each write first checks that the file is still the one the sync compared. If
  it changed in the meantime, that file is skipped and you sync again.
- **Off by default.** The service accepts connections only while it's turned on, and only from
  private network addresses (home Wi-Fi, link-local or loopback).

## What syncs

| Collection | Owner | Folder |
|---|---|---|
| `helpy.characters` | Helpy | `%LOCALAPPDATA%\RSDragonwilds\Saved\SaveCharacters\*.json` (Steam and Epic) |

Game Pass keeps saves in WGS containers. Those aren't synced yet.

## For app authors: register your saves

Call the `helpy.save-sync` service from your Helpy plugin:

```json
{"Op":"register","Collection":{
  "Id":"afk.ledger","Owner":"afk","Title":"AFK Training",
  "Root":"C:\\Users\\me\\AppData\\Local\\RSDragonwilds\\RuneSchema\\core\\AFKTraining",
  "Patterns":["ledger.json","journal.json"],"Recursive":false,"JsonMerge":true}}
```

- `Id` starts with your `Owner` and a dot, and uses `[a-z0-9._-]`. Every device must use the
  same `Id` for the same data.
- `Root` must be absolute. `Patterns` are file-name globs, up to 16 of them.
- Set `JsonMerge` only if your files are JSON that can be merged field by field. Otherwise every
  edit made on both devices becomes a conflict.
- There are also `{"Op":"unregister","Id":...}`, `{"Op":"status"}` and `{"Op":"sync","Device":...}`.

Limits: 4096 files per collection, 64 MiB per file, 240-character paths. Links and redirected
folders are refused.

## Protocol HSS1 (for phone and other clients)

**Transports.**

- **Wi-Fi/LAN:** TCP port **47830**, found by UDP broadcast on **47831**. A probe `HSS1?` is
  answered with `{"Proto":"HSS1","Device":id,"Name":name,"Port":47830}`. These ports avoid
  the ones AFK (47811, 47812) and Grand Exchange (27051, 27052) use.
- **Bluetooth:** RFCOMM, service class `b7d1c0de-5a7e-4c1a-9e55-48656c707953`.

**Frames.** A 4-byte big-endian length, then the payload. A frame is at most 8 MiB.
Handshake frames are JSON with `"Proto":"HSS1"`.

**Pairing.**

1. The client sends `{"Op":"pair","Device","Name","Public","Nonce"}`. `Public` is the
   ECDH P-256 X‖Y point as 64-byte hex, and `Nonce` is 16 bytes of hex.
2. The host answers `pair-offer` with the same fields.
3. Both sides compute `Z = ECDH` (the X coordinate, big-endian) and
   `T = PubC‖PubS‖NonceC‖NonceS‖IdC‖"|"‖IdS`.
4. The code is `HKDF(Z, T, "HSS1 pair code", 8)`, read as a big-endian integer, mod 10⁶,
   shown as six digits.
5. When the user confirms, the client sends `pair-confirm` with
   `Proof = HMAC(Kc, "client")`, where `Kc = HKDF(Z, T, "HSS1 pair confirm")`.
6. The host checks the proof, then answers `pair-done` with `HMAC(Kc, "server")`.
7. Both store the device key `K = HKDF(Z, T, "HSS1 device key")`.

**Session.**

1. The client sends `hello` with `Device` and `NonceC`.
2. The host answers `hello` with `Device`, `NonceS` and
   `Proof = HMAC(K, "HSS1 server|nc|ns|idC|idS")`.
3. The client answers `auth` with the client proof.
4. The direction keys are `HKDF(K, nc‖ns, "HSS1 session c2s")` and the same with `"s2c"`.
5. From then on, every frame is `counter(8, big-endian) ‖ AES-256-GCM(key, nonce = 0⁴‖counter,
   JSON, aad = "HSS1")`. Counters start at 0 and must increase by exactly one.

**Operations.** The client sends the request and the host answers.

| Request | Reply |
|---|---|
| `list` | `Collections` |
| `manifest` `Collection` | `Manifest` {path: {Size, Sha256, Modified}} |
| `get` `Collection` `Path` `Offset` | `data` with `Size` `Sha256` `Offset` `Data`(base64, ≤2 MiB) `Final` |
| `put` `Collection` `Path` `Expect` `Sha256` `Offset` `Data` `Final` | `more` or `stored` |
| `delete` `Collection` `Path` `Expect` | `stored` |
| `commit` `Collection` `Manifest` | `committed` (host records the agreed base) |
| `bye` | `bye` |

- `Expect` is the SHA-256 the client saw on the host, or `null` for a file that wasn't there.
  The host refuses the write if the file has changed since.
- Errors are `{"Op":"error","Message"}`.
- The client plans every step. The host only checks and applies them.

## Not done yet

- Phone app support. The AFK Android app already has TCP and Bluetooth links and can add HSS1.
- Game Pass (WGS) character saves.
- Automatic background sync (today you choose **Sync now**).
- Registering AFK and Grand Exchange folders in those apps.
