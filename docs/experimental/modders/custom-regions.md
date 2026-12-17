---
channel: experimental
promote_to: modders/custom-regions.md
---

# RuneSchema 1.0 guide

This guide is now part of the main 1.0 documentation.

[Open the current guide](../../modders/custom-regions.md).

## Experimental change for saved island arrivals

When the saved character's feet sit just inside the streamed terrain, RuneSchema
can retry the capsule query from a higher starting point without moving the
character. The retry requires three consistent samples, a clear capsule sweep
and a blocking surface owned by the visible level declared in the region's
mainland attachment. The guard releases only its own movement hold.

Test by returning to the menu and reloading a character saved on an island.
Check movement before travelling. A successful retry writes
`[CUSTOM-ENTRY] Visible RegionBridge floor confirmed` to `RuneSchema.log`.
If the hold expires, include the preceding `Waiting` line and the mounted level
name in the report. Existing region packages need no new Blueprint or recook.

<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="creating-custom-regions-map-extensions-far-region-systems-regions-how-to"></span>
<span id="mod-folder-layout"></span>
<span id="testing-checklist"></span>
<span id="walkthrough-1-declare-a-custom-region-json-only"></span>
<span id="walkthrough-2-tuning-far-region-systems-regionbridge"></span>
<span id="walkthrough-3-stream-a-cooked-island-level-mainlandattachment"></span>
<span id="walkthrough-4-reference-your-region-across-other-loaders"></span>
<span id="what-happens-automatically"></span>
