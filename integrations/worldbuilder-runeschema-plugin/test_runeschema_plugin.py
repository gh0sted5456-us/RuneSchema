"""Standalone unit tests for the WorldBuilder RuneSchema export plugin."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "bridge" / "plugins"))
import runeschema_plugin as rs  # noqa: E402


def sample_world() -> dict:
    return {
        "schema": 1,
        "id": "SunkenKeep",
        "kind": "castle",
        "title": "Sunken Keep",
        "version": 2,
        "author": "Jonesing4Space",
        "entryMode": "astralGate",
        "slot": {"x": -4_743_000, "y": 4_750_000, "z": 60_000},
        "sky": {"weather": "rain"},
        "terrain": {"sizeM": [400, 300]},
        "arrival": {"at": [0, 0, 500]},
    }


class TestWorldBuilderRuneSchemaPlugin(unittest.TestCase):
    def test_default_settings_and_validation(self):
        world = sample_world()
        cfg = rs.resolve_settings(world)
        self.assertEqual(cfg["modId"], "AstralWorldSunkenKeep")
        self.assertEqual(cfg["exportFormat"], "rawJson")
        self.assertEqual(cfg["regionBridge"]["weather"]["profile"], "rain")
        self.assertFalse(cfg["region"]["overview"])
        res = rs.validate(world, cfg)
        self.assertEqual(res["errors"], [])

    def test_negative_signed_area_polygon_enforcement(self):
        # Positive signed-area CCW square -> reversed to negative winding.
        ccw = [[0, 0], [1000, 0], [1000, 1000], [0, 1000]]
        self.assertGreater(rs.signed_area_2d(ccw), 0.0)
        fixed = rs.ensure_negative_signed_area(ccw)
        self.assertLess(rs.signed_area_2d(fixed), 0.0)

    def test_build_region_document_with_extra_markers_and_bridge(self):
        world = sample_world()
        doc = rs.build_region_document(
            world,
            extra_markers=[
                {
                    "Id": "SunkenKeep_AstralGate",
                    "Label": "Sunken Keep Gate",
                    "Kind": "AstralGate",
                    "Location": [-4_743_000, 4_750_000, 60_500],
                }
            ],
        )
        self.assertIn("SunkenKeep", doc)
        reg = doc["SunkenKeep"]
        self.assertLess(rs.signed_area_2d(reg["Polygon"]), 0.0)
        self.assertEqual(reg["RegionBridge"]["Weather"]["Profile"], "rain")
        self.assertEqual(reg["RegionBridge"]["NavMesh"]["BoundsMode"], "playerFollowing")
        self.assertEqual(len(reg["Markers"]), 1)
        self.assertEqual(reg["Markers"][0]["Kind"], "AstralGate")

    def test_cooked_config_rows_match_runeschema_contract(self):
        world = sample_world()
        world["plugins"] = {"runeSchema": {"exportFormat": "cookedPak"}}
        rows = rs.build_cooked_config_rows(
            world,
            ai_spawns=[{"Id": "guard_1", "Type": "AISpawnPoint", "Location": [-4_743_000, 4_750_000, 60_500]}],
            raw_patches={
                "AstralRealms": {
                    "/Game/Mods/AstralGate/Worlds/DT_AstralRealms.DT_AstralRealms": {
                        "SunkenKeep": {"Tag": "AstralGate.Realm.SunkenKeep", "DevComment": "v1|Sunken Keep|..."}
                    }
                }
            },
        )
        by_name = {r["Name"]: r for r in rows}
        self.assertIn("Meta", by_name)
        self.assertIn("Region_SunkenKeep", by_name)
        self.assertIn("RegionBridge_SunkenKeep", by_name)
        self.assertIn("Spawns_AI", by_name)
        self.assertIn("RawPatch_AstralRealms", by_name)
        self.assertEqual(by_name["Region_SunkenKeep"]["Tag"]["TagName"], "RuneSchema.Config.Region.SunkenKeep")
        self.assertEqual(
            by_name["RegionBridge_SunkenKeep"]["Tag"]["TagName"],
            "RuneSchema.Config.RegionBridge.SunkenKeep",
        )
        parsed_region = json.loads(by_name["Region_SunkenKeep"]["DevComment"])
        self.assertNotIn("RegionBridge", parsed_region)
        parsed_bridge = json.loads(by_name["RegionBridge_SunkenKeep"]["DevComment"])
        self.assertEqual(parsed_bridge["Weather"]["Profile"], "rain")

    def test_emit_candidate_files_for_all_three_modes(self):
        world = sample_world()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            png = root / "src.png"
            png.write_bytes(b"\x89PNG\r\n\x1a\n")

            # rawJson mode
            raw_dir = root / "raw_mod"
            emitted_raw = rs.emit_candidate_files(
                raw_dir, world, {"exportFormat": "rawJson"}, map_png_source=png
            )
            self.assertTrue((raw_dir / "regions" / "SunkenKeep.regions.jsonc").is_file())
            self.assertTrue((raw_dir / "map" / "SunkenKeep.png").is_file())
            self.assertEqual(len(emitted_raw), 2)
            mod_raw = rs.contribute_mod_json({}, world, {"exportFormat": "rawJson"})
            self.assertNotIn("cookedConfigTable", mod_raw)

            # cookedPak mode (no loose regions/ emitted; map PNG still staged; mod.json declares cookedConfigTable)
            cooked_dir = root / "cooked_mod"
            emitted_cooked = rs.emit_candidate_files(
                cooked_dir, world, {"exportFormat": "cookedPak"}, map_png_source=png
            )
            self.assertFalse((cooked_dir / "regions").exists())
            self.assertTrue((cooked_dir / "map" / "SunkenKeep.png").is_file())
            self.assertEqual(len(emitted_cooked), 1)
            mod_cooked = rs.contribute_mod_json({}, world, {"exportFormat": "cookedPak"})
            self.assertEqual(
                mod_cooked["cookedConfigTable"],
                "/Game/Mods/AstralWorldSunkenKeep/RuneSchema/DT_SunkenKeep_RuneSchemaConfig.DT_SunkenKeep_RuneSchemaConfig",
            )

            # both mode
            both_dir = root / "both_mod"
            rs.emit_candidate_files(both_dir, world, {"exportFormat": "both"}, map_png_source=png)
            self.assertTrue((both_dir / "regions" / "SunkenKeep.regions.jsonc").is_file())
            mod_both = rs.contribute_mod_json({}, world, {"exportFormat": "both"})
            self.assertIn("cookedConfigTable", mod_both)

    def test_rejects_out_of_bounds_landing(self):
        world = sample_world()
        cfg = rs.resolve_settings(world)
        cfg["region"]["landingLocation"] = [0.0, 0.0, 0.0]
        res = rs.validate(world, cfg)
        self.assertTrue(any("landingLocation" in e for e in res["errors"]))


if __name__ == "__main__":
    unittest.main()
