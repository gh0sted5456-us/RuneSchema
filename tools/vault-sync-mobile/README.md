# RuneSchema Vault Sync — Pocket Companion

A lightweight, **zero-telemetry** mobile companion web app (PWA) for moving RuneSchema **Vault**, **World (`.sav`)**, and **Character (`.json`)** save files across multiple computers over your local Wi-Fi / LAN.

## Privacy & Security Guarantee
- **Zero data collection:** No accounts, no cloud servers, no analytics, no cookies, and no external network requests.
- **100% local:** Saves stay exclusively inside your phone browser's local IndexedDB ("Pocket Save Carrier") and travel directly over your private RFC-1918 LAN to PCs running **Helpy -> Vault -> Vault Sync**, authenticated by a random 6-digit PIN.
- **Automatic backups & Vault merging:** Every target PC backs up replaced files into `%LOCALAPPDATA%\RSDragonwilds\RuneSchema\helpy\save-sync\backups\` and merges Vault items by `VaultId` so items deposited on different PCs are never lost.

## How to Use
1. Open **Helpy -> Vault -> Vault Sync** on your PC and turn **Vault Sync** on.
2. Open the displayed LAN link (`http://<PC-LAN-IP>:47832/#pin=<PIN>`) on your phone's browser (Safari / Chrome), or open `index.html` directly.
3. Optional: tap **Add to Home Screen** on iOS or Android to keep it cached offline as a Pocket Save Carrier between rooms or houses.
