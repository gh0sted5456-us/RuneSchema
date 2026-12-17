---
channel: experimental
promote_to: modders/region-pak-cooking-guide.md
---

# RuneSchema 1.0 guide

This guide is now part of the main 1.0 documentation.

[Open the current guide](../../modders/region-pak-cooking-guide.md).

## Experimental change to region discovery

RegionBridge now plans discovery IDs for the whole registered world before
adopting streamed actors. The native discovery field holds 64 bits. ID 0 is
reserved, and the current mainland already uses 0–33. An update can change
that roster. The bridge checks active native actors at registration.

- Give published regions stable owner keys and unique `RegionId` values between
  1 and 63. Use the same definitions on the server and clients. Leave the ID
  out for automatic assignment when identity across different rosters is unimportant.
- For a cooked reservation, declare `NativePak`, an explicit `RegionId`, the
  attached level and a unique matching `RegionTag` in that level. Keep
  `SpawnNativeRegion` off for the same actor. Unlisted cooked actors get
  the remaining slots after declared regions.
- If the game takes a mod's ID, the game keeps it. Uncontested pins stay in
  place. RegionBridge logs the replacement and uses a free slot if available.
  For example, with only mainland 0–34 and nine declared pins 34–42, pin 34
  moves to 63 and 35–42 stay put. Duplicate declared pins are resolved by
  sorted owner key. Later duplicates, invalid requests and exhausted slots
  produce diagnostics. The bridge skips the affected registration.
- Discovery and journal progress need separate verification. The game stores
  a bitmap without owner names. A moved region may require rediscovery and
  an old reveal bit may refer to a new official region. No saved bits or
  journal conditions are rewritten. Test with a disposable save on both
  storefronts and the dedicated server after an official map update.

<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="1-division-of-responsibility-cooked-pak-vs-regionbridge-glue"></span>
<span id="2-world-partition-blending-rules-prevents-temple-woods-zone-crossing-freezes"></span>
<span id="3-native-amapregion-actors-region-bounds"></span>
<span id="4-minimal-regionsjsonc-manifest-nativepak-true"></span>
<span id="5-native-ue56-content-plugin-pak-layout"></span>
<span id="6-recook-verification-checklist"></span>
<span id="external-region-pak-recooking-guide-ue56-runeschema-regionbridge-v5"></span>
<span id="required-umap-cook-rules"></span>
