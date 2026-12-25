"""build_game_apk.py: edition selection and the Onimusha 3 path (no SDK needed)."""
import hashlib
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build_game_apk as apk  # noqa: E402
import editions  # noqa: E402


class EditionSelectionTest(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(apk.parse_editions(None), ["toe", "vanilla", "hof"])
        self.assertEqual(apk.parse_editions("heroes"), ["toe", "vanilla", "hof"])
        self.assertEqual(apk.parse_editions("oni3"), ["oni3"])
        self.assertEqual(apk.parse_editions("all"), ["toe", "vanilla", "hof", "oni3"])
        self.assertEqual(apk.parse_editions("hof, toe,hof"), ["toe", "hof"])
        with self.assertRaises(ValueError):
            apk.parse_editions("oni4")
        with self.assertRaises(ValueError):
            apk.parse_editions(" , ")

    def test_names_and_trees(self):
        self.assertEqual(apk.apk_name(["oni3"]), "oni3.apk")
        self.assertEqual(apk.apk_name(["toe", "vanilla", "hof"]), "heroes-v.apk")
        self.assertEqual(apk.apk_name(["toe", "oni3"]), "heroes-v.apk")
        base = Path("build/android-game")
        self.assertEqual(apk.edition_output(base, ["oni3"]), Path("build/android-game-oni3"))
        self.assertEqual(apk.edition_output(base, ["toe", "vanilla", "hof"]), base)

    def test_app_sources_overlay(self):
        heroes = apk.app_sources(["toe", "vanilla", "hof"])
        oni = apk.app_sources(["oni3"])
        names = lambda files: {f.name for f in files}
        self.assertIn("VanillaGameActivity.java", names(heroes))
        self.assertNotIn("Oni3GameActivity.java", names(heroes))
        self.assertIn("Oni3GameActivity.java", names(oni))
        for replaced in ("Games.java", "Assets.java"):
            hits = [f for f in oni if f.name == replaced]
            self.assertEqual(len(hits), 1)
            self.assertIn("app-oni3", str(hits[0]))
        self.assertEqual(apk.app_manifest(["oni3"]).name, "AndroidManifest.xml")
        self.assertIn("app-oni3", str(apk.app_manifest(["oni3"])))
        self.assertTrue(apk.default_port_json(["oni3"]).is_file())
        self.assertTrue(apk.default_port_json(["toe"]).is_file())

    def test_installed_images(self):
        self.assertEqual(editions.installed_images("toe"), editions.INSTALLED_IMAGES)
        self.assertEqual(editions.installed_images("oni3"), ("Oni3.exe", "d3dx9_27.dll"))
        with self.assertRaises(ValueError):
            editions.installed_images("nope")

    def test_patch_contract(self):
        self.assertTrue(all(apk.has_patch_contract(e) for e in editions.HEROES_EDITIONS))
        self.assertFalse(apk.has_patch_contract("oni3"))


class Oni3AssetsTest(unittest.TestCase):
    def test_stage_assets_oni3_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "config").mkdir()
            shutil.copy2(ROOT / "config/editions.json", root / "config/editions.json")
            manifest = json.loads((ROOT / "config/oni3.modules.json").read_text(encoding="utf-8"))
            for row in manifest:  # tiny stand-ins with their own hashes
                data = row["file"].encode()
                row["sha256"] = hashlib.sha256(data).hexdigest()
                target = root / "generated/oni3/input" / row["file"]
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
            (root / "config/oni3.modules.json").write_text(json.dumps(manifest), encoding="utf-8")
            for relative in apk.LICENSE_FILES.values():
                (root / relative).parent.mkdir(parents=True, exist_ok=True)
                (root / relative).write_text("license", encoding="utf-8")
            old = apk.ROOT
            apk.ROOT = root
            try:
                staged = root / "assets"
                staged.mkdir()
                receipts = apk.stage_assets(staged, ["oni3"])
            finally:
                apk.ROOT = old
            self.assertEqual(receipts, {"oni3": None})
            lifted = staged / "lifted-oni3"
            self.assertEqual(sorted(p.name for p in lifted.iterdir()), ["index.txt", "originals.txt"])
            self.assertEqual(len((lifted / "originals.txt").read_text().splitlines()), 2)
            self.assertTrue((staged / "overlay-oni3/index.txt").is_file())


if __name__ == "__main__":
    unittest.main()


class Oni3NoContractTest(unittest.TestCase):
    """oni3 has no config/oni3.patches.json: the native build must skip the Heroes V contract."""

    def test_native_tools_skip_contract(self):
        import port_patches
        import native_routes
        self.assertFalse(editions.has_patch_contract("oni3"))
        self.assertIsNone(port_patches.validate_native_inputs("oni3"))
        self.assertEqual(port_patches.native_overrides("oni3", ("sub_00A46BC0",)), ())
        self.assertEqual(port_patches.adapt_generated_source(b"x", "game", "oni3"), b"x")
        self.assertEqual(native_routes.apply_native_routes(b"x", "oni3", module="game"), (b"x", 0, 0))
