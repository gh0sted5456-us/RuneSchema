# Downloads & release channels

RuneSchema **1.0.0.J00003** is the promoted 1.0 baseline on `main`.
**1.0.0.J00005** is the corrective candidate on `experimental`.
Both require **UE4SS v4.0.0 or newer**; install the stock UE4SS host and matching
store setup separately. Keep RuneSchema, Helpy and bundled plugins from one package.

| Channel | Version | Purpose |
| --- | --- | --- |
| [Main source](https://github.com/gh0sted5456-us/RuneSchema/tree/main) | **1.0.0.J00003** | Promoted 1.0 runtime and normal guides. |
| [Experimental source](https://github.com/gh0sted5456-us/RuneSchema/tree/experimental) | **1.0.0.J00005** | Corrective candidate: preserve historical spell badges, recover kept badges, retain J00004 mount and Vortex fixes. |

[1.0 notes](RELEASE-1.0.md) · [Install](INSTALLATION.md) ·
[Vortex](VORTEX-INSTALLATION.md) · [Manual layout](RUNTIME-LAYOUT.md)

The complete J00003 Vortex and manual packages have been verified and prepared
for distribution. Source promotion does not create a GitHub binary release or
upload a Nexus file. Check the version of the attached runtime package before
installing; automatic source archives do not contain compiled DLLs.

[Published GitHub releases](https://github.com/gh0sted5456-us/RuneSchema/releases){ .md-button .md-button--primary }

## Before updating

Close Dragonwilds and exit Helpy. Preserve add-on mods, activation keys, settings,
saves and backups. The new portable registry welcome requires updating server and
clients together. See [compatibility](COMPATIBILITY.md) for remaining Wine/Proton
acceptance limits. The Vortex installer asks Player or Server, then the applicable
store and operating system; manual users copy the complete RuneSchema folder.

## Release archive

The 0.9 line is historical: [0.9.0.8](RELEASE-0.9.0.8.md),
[0.9.0.7HF](RELEASE-0.9.0.7HF.md), [0.9.0.7](RELEASE-0.9.0.7.md).
Earlier release files retain their original versions and checksums.
