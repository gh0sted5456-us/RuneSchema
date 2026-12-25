---
channel: experimental
promote_to: HELPY-STANDALONE.md
---

# Startup HUD version

**Experimental.** This setting is available in builds after 1.0.6.

Helpy shows the installed RuneSchema version when the startup indicator finishes loading. Leave the version field empty to follow future updates automatically. If the host cannot report a version, Helpy uses its bundled version.

For a custom label, open **Settings > RuneSchema > General**, enter a suffix in **RuneSchema version on startup HUD**, and choose **Save settings.ini**. The next startup will display the new label.

You can also close Helpy and Dragonwilds and edit the existing `[RuneSchema]` section in `RuneSchema/settings/settings.ini`.

```ini
[RuneSchema]
helpyHudVersion = "1.0.7 HF1"
```

This example displays **RuneSchema 1.0.7 HF1**. Use a single line of up to 64 UTF-8 bytes. Long labels may be shortened on screen. Set `helpyHudVersion = ""` to follow the installed version again.

The label only changes the startup HUD. [Helpy](../HELPY-STANDALONE.md) still uses the actual version for update checks, diagnostics and compatibility.
